/* lrg-world3d-frame-renderer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWorld3DFrameRenderer: offscreen drawing with LrgWorld3DRenderer,
 * depth of field, reading back and averaging down.
 */

#include "config.h"

#include <math.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-world3d-frame-renderer.h"
#include "lrg-cinematic-renderer.h"
#include "lrg-cinematic-color-private.h"
#include "../photomode/lrg-photo-depth-target.h"
#include "../photomode/lrg-photo-dof.h"
#include "../world3d/lrg-world3d-renderer-private.h"

#define MAX_SUPERSAMPLING (8)
#define MAX_TARGET (16384)

struct _LrgWorld3DFrameRenderer
{
	GObject parent_instance;

	LrgWorld3DRenderer  *renderer;
	LrgPhotoDof         *photo_dof;
	guint                supersampling;
	LrgFrameDof          dof;

	/* between begin() and end() */
	gint                 width;
	gint                 height;
	guint                factor;
	LrgFrameDof          run_dof;
	LrgPhotoDepthTarget *depth_target;   /* LRG_FRAME_DOF_POST */
	RenderTexture2D      target;
	RenderTexture2D      float_target;   /* made when first needed */
	gboolean             float_failed;   /* there is no such target here */
};

static void frame_renderer_iface_init (LrgFrameRendererInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgWorld3DFrameRenderer, lrg_world3d_frame_renderer, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_FRAME_RENDERER, frame_renderer_iface_init))

enum
{
	PROP_0,
	PROP_RENDERER,
	PROP_SUPERSAMPLING,
	PROP_DOF,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

GType
lrg_frame_dof_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_FRAME_DOF_OFF, "LRG_FRAME_DOF_OFF", "off" },
			{ LRG_FRAME_DOF_POST, "LRG_FRAME_DOF_POST", "post" },
			{ LRG_FRAME_DOF_LENS, "LRG_FRAME_DOF_LENS", "lens" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgFrameDof", values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * The interface
 * ========================================================================== */

static void
free_targets (LrgWorld3DFrameRenderer *self)
{
	g_clear_object (&self->depth_target);
	if (self->target.id != 0)
	{
		if (IsWindowReady ())
			UnloadRenderTexture (self->target);
		self->target.id = 0;
	}
	if (self->float_target.id != 0)
	{
		if (IsWindowReady ())
			UnloadRenderTexture (self->float_target);
		self->float_target.id = 0;
	}
	self->float_failed = FALSE;
	self->width = self->height = 0;
}

static void
clamp_texture (guint id)
{
	rlTextureParameters (id, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (id, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
}

static gboolean
frame_renderer_begin (LrgFrameRenderer  *iface,
                      gint               width,
                      gint               height,
                      GError           **error)
{
	LrgWorld3DFrameRenderer *self = LRG_WORLD3D_FRAME_RENDERER (iface);
	gint                     w = width * (gint) self->supersampling;
	gint                     h = height * (gint) self->supersampling;

	free_targets (self);
	if (!IsWindowReady ())
	{
		g_set_error_literal (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER,
		                     "No window: drawing with LrgWorld3DRenderer needs a GL context (a hidden window will do)");
		return FALSE;
	}
	/* raylib reads back less than 2 GB (and hands out an empty buffer for
	 * more, which GL would write past): count in half-float pixels */
	if (w > MAX_TARGET || h > MAX_TARGET || (gint64) w * (gint64) h * 8 >= (gint64) G_MAXINT)
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER,
		             "%d x %d pixels with %u x supersampling is larger than a render target can be",
		             width, height, self->supersampling);
		return FALSE;
	}

	if (self->dof == LRG_FRAME_DOF_POST)
	{
		self->depth_target = lrg_photo_depth_target_new (w, h, error);
		if (self->depth_target == NULL)
			return FALSE;
		/* The blur looks past the edges of the picture: at the edge
		 * itself, not at the opposite side */
		clamp_texture (lrg_photo_depth_target_get_color_id (self->depth_target));
		clamp_texture (lrg_photo_depth_target_get_depth_id (self->depth_target));
	}
	self->target = LoadRenderTexture (w, h);
	if (self->target.id == 0 || self->target.texture.id == 0)
	{
		free_targets (self);
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER,
		             "Could not create a %d x %d render target", w, h);
		return FALSE;
	}
	self->width = width;
	self->height = height;
	self->factor = self->supersampling;
	self->run_dof = self->dof;
	return TRUE;
}

/* Whether a render quality is in force: it draws into its own image too. */
static gboolean
has_quality (LrgWorld3DFrameRenderer *self,
             LrgWorld3D              *world)
{
	LrgEnvironment *env = lrg_world3d_renderer_get_environment (self->renderer);

	if (lrg_world3d_renderer_get_quality (self->renderer) != NULL)
		return TRUE;
	if (env == NULL)
		env = lrg_world3d_get_environment (world);
	return env != NULL && lrg_environment_get_render_quality (env) != NULL;
}

/*
 * Draws the scene into the depth target, then blurs it into the target.
 *
 * With a post chain the renderer draws into its own image and copies the
 * finished colours, so the bound target gets no depth: the scene is then
 * drawn once without the chain for its depth, and again for its colours
 * (the copy leaves the depth alone).
 */
static gboolean
draw_with_photo_dof (LrgWorld3DFrameRenderer *self,
                     LrgWorld3D              *world,
                     const LrgWorld3DView    *view)
{
	LrgWorld3DRenderFlags flags = lrg_world3d_renderer_get_flags (self->renderer);
	GrlRectangle          dest;
	gboolean              drawn = TRUE;

	lrg_photo_depth_target_begin (self->depth_target);
	ClearBackground (BLACK);
	if ((flags & LRG_WORLD3D_RENDER_FLAG_POST) || has_quality (self, world))
	{
		lrg_world3d_renderer_set_flags (self->renderer, flags & ~LRG_WORLD3D_RENDER_FLAG_POST);
		_lrg_world3d_renderer_set_sampling (self->renderer, TRUE, TRUE);
		drawn = lrg_world3d_renderer_render_view (self->renderer, world, view);
		_lrg_world3d_renderer_set_sampling (self->renderer, TRUE, FALSE);
		lrg_world3d_renderer_set_flags (self->renderer, flags);
	}
	drawn = drawn && lrg_world3d_renderer_render_view (self->renderer, world, view);
	lrg_photo_depth_target_end (self->depth_target);

	dest.x = 0.0f;
	dest.y = 0.0f;
	dest.width = view->width;
	dest.height = view->height;
	BeginTextureMode (self->target);
	ClearBackground (BLACK);
	drawn = drawn && lrg_photo_dof_draw_target (self->photo_dof, self->depth_target, &dest);
	EndTextureMode ();
	return drawn;
}

/*
 * The half-float target, in which colours brighter than white survive until
 * they are averaged; NULL where the driver has none or cannot read it back.
 */
static RenderTexture2D *
get_float_target (LrgWorld3DFrameRenderer *self)
{
	gint w = self->width * (gint) self->factor, h = self->height * (gint) self->factor;
	gint gl = rlGetVersion ();

	if (self->float_target.id != 0)
		return &self->float_target;
	if (self->float_failed)
		return NULL;
	/* GLES reads every texture back as 8-bit */
	if (gl == RL_OPENGL_33 || gl == RL_OPENGL_43)
	{
		self->float_target = LoadRenderTextureEx (w, h, PIXELFORMAT_UNCOMPRESSED_R16G16B16A16);
		if (self->float_target.id != 0 && self->float_target.texture.id != 0 &&
		    rlFramebufferComplete (self->float_target.id))
			return &self->float_target;
		if (self->float_target.id != 0 || self->float_target.texture.id != 0)
			UnloadRenderTexture (self->float_target);
		self->float_target.id = 0;
	}
	self->float_failed = TRUE;
	return NULL;
}

/* Averages the target down into @out: linear light, rows from the top. */
static gboolean
read_target (LrgWorld3DFrameRenderer *self,
             const RenderTexture2D   *target,
             gfloat                   gain,
             LrgHdrImage             *out)
{
	gboolean      wide = (target->texture.format == PIXELFORMAT_UNCOMPRESSED_R16G16B16A16);
	const gfloat *to_linear = wide ? lrg_cinematic_half_table () : lrg_cinematic_srgb_table ();
	gint          f = (gint) self->factor;
	gint          tw = self->width * f, th = self->height * f;
	gfloat        scale = gain / (gfloat) (f * f);
	gfloat       *dst = lrg_hdr_image_get_data (out, NULL);
	gpointer      pixels;
	gint          x, y, i, j;

	pixels = rlReadTexturePixels (target->texture.id, tw, th, target->texture.format);
	if (pixels == NULL)
		return FALSE;
	for (y = 0; y < self->height; y++)
	{
		for (x = 0; x < self->width; x++)
		{
			gfloat r = 0.0f, g = 0.0f, b = 0.0f;

			for (j = 0; j < f; j++)
			{
				/* GL's first row is the bottom one */
				const gsize at = (gsize) 4 * ((gsize) (th - 1 - (y * f + j)) * (gsize) tw + (gsize) (x * f));

				if (wide)
				{
					const guint16 *p = (const guint16 *) pixels + at;

					for (i = 0; i < f; i++, p += 4)
					{
						r += to_linear[p[0]];
						g += to_linear[p[1]];
						b += to_linear[p[2]];
					}
				}
				else
				{
					const guint8 *p = (const guint8 *) pixels + at;

					for (i = 0; i < f; i++, p += 4)
					{
						r += to_linear[p[0]];
						g += to_linear[p[1]];
						b += to_linear[p[2]];
					}
				}
			}
			*dst++ = r * scale;
			*dst++ = g * scale;
			*dst++ = b * scale;
		}
	}
	RL_FREE (pixels);
	return TRUE;
}

static gboolean
frame_renderer_render (LrgFrameRenderer      *iface,
                       LrgWorld3D            *world,
                       const LrgCameraShot   *shot,
                       const LrgFrameSample  *sample,
                       LrgHdrImage           *out,
                       GError               **error)
{
	LrgWorld3DFrameRenderer *self = LRG_WORLD3D_FRAME_RENDERER (iface);
	LrgWorld3DView           view;
	LrgCameraShot            large;
	RenderTexture2D         *target = &self->target;
	gboolean                 lens = (self->run_dof == LRG_FRAME_DOF_LENS);
	gboolean                 drawn;

	if (self->target.id == 0 || (gint) lrg_hdr_image_get_width (out) != self->width ||
	    (gint) lrg_hdr_image_get_height (out) != self->height)
	{
		g_set_error_literal (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER,
		                     "The frame renderer was not started for pictures of this size");
		return FALSE;
	}

	large = *shot;
	large.view.width = (gfloat) (self->width * (gint) self->factor);
	large.view.height = (gfloat) (self->height * (gint) self->factor);
	if (sample->count > 1)
		lrg_camera_shot_jitter (&large, lens ? sample->lens_x : 0.0f, lens ? sample->lens_y : 0.0f,
		                        sample->pixel_x * (gfloat) self->factor, sample->pixel_y * (gfloat) self->factor, &view);
	else
		view = large.view;
	/* lens, shutter and exposure are ours; the game goes on undisturbed */
	_lrg_world3d_renderer_set_sampling (self->renderer, TRUE, FALSE);

	if (self->depth_target != NULL)
	{
		lrg_camera_shot_configure_dof (&large, self->photo_dof);
		drawn = draw_with_photo_dof (self, world, &view);
	}
	else
	{
		/* What is only shown as it is needs no more than 8 bits; what is
		 * averaged or exposed must not have been clipped before */
		if (sample->count > 1 || self->factor > 1 || shot->exposure != 0.0f)
		{
			target = get_float_target (self);
			if (target == NULL)
				target = &self->target;
		}
		BeginTextureMode (*target);
		ClearBackground (BLACK);
		drawn = lrg_world3d_renderer_render_view (self->renderer, world, &view);
		EndTextureMode ();
	}
	_lrg_world3d_renderer_set_sampling (self->renderer, FALSE, FALSE);
	if (!drawn)
	{
		g_set_error_literal (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER,
		                     "The world could not be drawn (a headless renderer, or a shader that did not compile)");
		return FALSE;
	}
	if (!read_target (self, target, exp2f (shot->exposure), out))
	{
		g_set_error_literal (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER,
		                     "The picture could not be read back");
		return FALSE;
	}
	return TRUE;
}

static void
frame_renderer_end (LrgFrameRenderer *iface)
{
	LrgWorld3DFrameRenderer *self = LRG_WORLD3D_FRAME_RENDERER (iface);

	free_targets (self);
	if (IsWindowReady ())
		lrg_photo_dof_release_gpu (self->photo_dof);
}

static void
frame_renderer_iface_init (LrgFrameRendererInterface *iface)
{
	iface->begin = frame_renderer_begin;
	iface->render = frame_renderer_render;
	iface->end = frame_renderer_end;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_world3d_frame_renderer_dispose (GObject *object)
{
	LrgWorld3DFrameRenderer *self = LRG_WORLD3D_FRAME_RENDERER (object);

	free_targets (self);
	g_clear_object (&self->renderer);
	g_clear_object (&self->photo_dof);

	G_OBJECT_CLASS (lrg_world3d_frame_renderer_parent_class)->dispose (object);
}

static void
lrg_world3d_frame_renderer_get_property (GObject    *object,
                                         guint       prop_id,
                                         GValue     *value,
                                         GParamSpec *pspec)
{
	LrgWorld3DFrameRenderer *self = LRG_WORLD3D_FRAME_RENDERER (object);

	switch (prop_id)
	{
	case PROP_RENDERER:
		g_value_set_object (value, self->renderer);
		break;
	case PROP_SUPERSAMPLING:
		g_value_set_uint (value, self->supersampling);
		break;
	case PROP_DOF:
		g_value_set_enum (value, (gint) self->dof);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_world3d_frame_renderer_set_property (GObject      *object,
                                         guint         prop_id,
                                         const GValue *value,
                                         GParamSpec   *pspec)
{
	LrgWorld3DFrameRenderer *self = LRG_WORLD3D_FRAME_RENDERER (object);

	switch (prop_id)
	{
	case PROP_RENDERER:
		self->renderer = g_value_dup_object (value);
		if (self->renderer == NULL)
			self->renderer = lrg_world3d_renderer_new ();
		break;
	case PROP_SUPERSAMPLING:
		lrg_world3d_frame_renderer_set_supersampling (self, g_value_get_uint (value));
		break;
	case PROP_DOF:
		lrg_world3d_frame_renderer_set_dof (self, (LrgFrameDof) g_value_get_enum (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_world3d_frame_renderer_class_init (LrgWorld3DFrameRendererClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_world3d_frame_renderer_dispose;
	object_class->get_property = lrg_world3d_frame_renderer_get_property;
	object_class->set_property = lrg_world3d_frame_renderer_set_property;

	/**
	 * LrgWorld3DFrameRenderer:renderer:
	 *
	 * The renderer it draws with.
	 *
	 * Since: 0.34
	 */
	properties[PROP_RENDERER] =
		g_param_spec_object ("renderer", NULL, "The renderer", LRG_TYPE_WORLD3D_RENDERER,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgWorld3DFrameRenderer:supersampling:
	 *
	 * The factor each side is drawn larger by.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SUPERSAMPLING] =
		g_param_spec_uint ("supersampling", NULL, "Factor each side is drawn larger by", 1, MAX_SUPERSAMPLING, 1,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgWorld3DFrameRenderer:dof:
	 *
	 * How what is out of focus is blurred.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DOF] =
		g_param_spec_enum ("dof", NULL, "Depth of field", LRG_TYPE_FRAME_DOF, LRG_FRAME_DOF_LENS,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_world3d_frame_renderer_init (LrgWorld3DFrameRenderer *self)
{
	self->supersampling = 1;
	self->dof = LRG_FRAME_DOF_LENS;
	self->photo_dof = lrg_photo_dof_new ();
	/* The photo mode exaggerates; the shot's lens is the real one */
	lrg_photo_dof_set_max_blur (self->photo_dof, 64.0f);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgWorld3DFrameRenderer *
lrg_world3d_frame_renderer_new (LrgWorld3DRenderer *renderer)
{
	g_return_val_if_fail (renderer == NULL || LRG_IS_WORLD3D_RENDERER (renderer), NULL);

	return (LrgWorld3DFrameRenderer *) g_object_new (LRG_TYPE_WORLD3D_FRAME_RENDERER, "renderer", renderer, NULL);
}

LrgWorld3DRenderer *
lrg_world3d_frame_renderer_get_renderer (LrgWorld3DFrameRenderer *self)
{
	g_return_val_if_fail (LRG_IS_WORLD3D_FRAME_RENDERER (self), NULL);

	return self->renderer;
}

guint
lrg_world3d_frame_renderer_get_supersampling (LrgWorld3DFrameRenderer *self)
{
	g_return_val_if_fail (LRG_IS_WORLD3D_FRAME_RENDERER (self), 1);

	return self->supersampling;
}

void
lrg_world3d_frame_renderer_set_supersampling (LrgWorld3DFrameRenderer *self,
                                              guint                    factor)
{
	g_return_if_fail (LRG_IS_WORLD3D_FRAME_RENDERER (self));

	factor = CLAMP (factor, 1, MAX_SUPERSAMPLING);
	if (self->supersampling == factor)
		return;
	self->supersampling = factor;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SUPERSAMPLING]);
}

LrgFrameDof
lrg_world3d_frame_renderer_get_dof (LrgWorld3DFrameRenderer *self)
{
	g_return_val_if_fail (LRG_IS_WORLD3D_FRAME_RENDERER (self), LRG_FRAME_DOF_OFF);

	return self->dof;
}

void
lrg_world3d_frame_renderer_set_dof (LrgWorld3DFrameRenderer *self,
                                    LrgFrameDof              dof)
{
	g_return_if_fail (LRG_IS_WORLD3D_FRAME_RENDERER (self));
	g_return_if_fail ((guint) dof <= LRG_FRAME_DOF_LENS);

	if (self->dof == dof)
		return;
	self->dof = dof;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_DOF]);
}

LrgPhotoDof *
lrg_world3d_frame_renderer_get_photo_dof (LrgWorld3DFrameRenderer *self)
{
	g_return_val_if_fail (LRG_IS_WORLD3D_FRAME_RENDERER (self), NULL);

	return self->photo_dof;
}
