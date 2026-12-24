/* lrg-path-tracer-frame-renderer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPathTracerFrameRenderer: reading the world once per moment, one short
 * path traced picture per sample, exposure and tone curve.
 */

#include "config.h"

#include <math.h>

#include "lrg-path-tracer-frame-renderer.h"
#include "lrg-cinematic-renderer.h"
#include "../lighting/lrg-path-tracer-private.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "../graphics/lrg-sky-dome.h"

struct _LrgPathTracerFrameRenderer
{
	GObject parent_instance;

	LrgPathTracerSettings *settings;
	LrgPathTracer         *tracer;
	LrgEnvironment        *environment;  /* of worlds without one, nullable */
	LrgTonemapOperator     tonemap;

	/* between begin() and end() */
	gint                   width;
	gint                   height;
	gboolean               loaded;       /* the tracer holds the moment below */
	guint                  frame;
	gdouble                time;
	gconstpointer          world;        /* compared only */
};

static void frame_renderer_iface_init (LrgFrameRendererInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgPathTracerFrameRenderer, lrg_path_tracer_frame_renderer, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_FRAME_RENDERER, frame_renderer_iface_init))

enum
{
	PROP_0,
	PROP_SETTINGS,
	PROP_TONEMAP,
	PROP_ENVIRONMENT,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * The interface
 * ========================================================================== */

static gboolean
frame_renderer_begin (LrgFrameRenderer  *iface,
                      gint               width,
                      gint               height,
                      GError           **error)
{
	LrgPathTracerFrameRenderer *self = LRG_PATH_TRACER_FRAME_RENDERER (iface);

	if (width > (gint) LRG_HDR_CANVAS_MAX_SIZE || height > (gint) LRG_HDR_CANVAS_MAX_SIZE)
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER,
		             "%d x %d pixels are more than the path tracer renders", width, height);
		return FALSE;
	}
	self->width = width;
	self->height = height;
	self->loaded = FALSE;
	return TRUE;
}

/* The tone curve over linear light, which it leaves linear. */
static void
develop (LrgPathTracerFrameRenderer *self,
         LrgHdrCanvas               *canvas,
         gfloat                      gain,
         LrgHdrImage                *out)
{
	const gfloat *src = lrg_hdr_canvas_get_data (canvas, NULL);
	gfloat       *dst = lrg_hdr_image_get_data (out, NULL);
	gsize         n = (gsize) self->width * (gsize) self->height;
	gsize         i;

	for (i = 0; i < n; i++, src += 4, dst += 3)
	{
		guint k;

		for (k = 0; k < 3; k++)
			dst[k] = MAX (src[k] * gain, 0.0f);
		/* without a curve nothing is cut: the film averages first */
		if (self->tonemap != LRG_TONEMAP_OPERATOR_NONE)
			lrg_tonemap_operator_apply_rgb (self->tonemap, LRG_HDR_CANVAS_WHITE_POINT, dst, dst);
	}
}

static gboolean
frame_renderer_render (LrgFrameRenderer      *iface,
                       LrgWorld3D            *world,
                       const LrgCameraShot   *shot,
                       const LrgFrameSample  *sample,
                       LrgHdrImage           *out,
                       GError               **error)
{
	LrgPathTracerFrameRenderer       *self = LRG_PATH_TRACER_FRAME_RENDERER (iface);
	g_autoptr(LrgPathTracerSettings)  settings = NULL;
	g_autoptr(GError)                 local = NULL;
	guint                             count = MAX (sample->count, 1u);
	guint                             samples = 1;
	guint                             seed = 0;

	if (self->width == 0 || (gint) lrg_hdr_image_get_width (out) != self->width ||
	    (gint) lrg_hdr_image_get_height (out) != self->height)
	{
		g_set_error_literal (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER,
		                     "The frame renderer was not started for pictures of this size");
		return FALSE;
	}

	/* the samples of one moment see the same world */
	lrg_path_tracer_set_shot (self->tracer, shot, NULL);
	if (!self->loaded || self->world != world || self->frame != sample->frame || self->time != sample->time)
	{
		lrg_path_tracer_clear (self->tracer);
		lrg_path_tracer_add_world (self->tracer, world);
		if (lrg_world3d_get_environment (world) == NULL)
			lrg_path_tracer_set_environment (self->tracer, self->environment);
		self->loaded = TRUE;
		self->world = world;
		self->frame = sample->frame;
		self->time = sample->time;
	}

	settings = lrg_path_tracer_settings_copy (self->settings);
	g_object_get (settings, "samples", &samples, "seed", &seed, NULL);
	seed = lrg_hash_mix (seed ^ lrg_hash_mix (sample->frame ^ lrg_hash_mix (sample->index)));
	lrg_path_tracer_settings_set_size (settings, (guint) self->width, (guint) self->height);
	g_object_set (settings, "samples", samples / count + (samples % count != 0 ? 1u : 0u), "seed", seed,
	              "transparent-background", FALSE, NULL);
	lrg_path_tracer_set_settings (self->tracer, settings);
	if (!lrg_path_tracer_render (self->tracer, NULL, &local))
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER, "Path tracing: %s", local->message);
		return FALSE;
	}
	develop (self, lrg_path_tracer_get_canvas (self->tracer, LRG_PATH_TRACER_OUTPUT_COLOR), exp2f (shot->exposure), out);
	return TRUE;
}

static void
frame_renderer_end (LrgFrameRenderer *iface)
{
	LrgPathTracerFrameRenderer *self = LRG_PATH_TRACER_FRAME_RENDERER (iface);

	/* twice: the meshes kept for a next frame go too */
	lrg_path_tracer_clear (self->tracer);
	lrg_path_tracer_clear (self->tracer);
	self->loaded = FALSE;
	self->world = NULL;
	self->width = self->height = 0;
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
lrg_path_tracer_frame_renderer_dispose (GObject *object)
{
	LrgPathTracerFrameRenderer *self = LRG_PATH_TRACER_FRAME_RENDERER (object);

	g_clear_object (&self->settings);
	g_clear_object (&self->tracer);
	g_clear_object (&self->environment);

	G_OBJECT_CLASS (lrg_path_tracer_frame_renderer_parent_class)->dispose (object);
}

static void
lrg_path_tracer_frame_renderer_get_property (GObject    *object,
                                             guint       prop_id,
                                             GValue     *value,
                                             GParamSpec *pspec)
{
	LrgPathTracerFrameRenderer *self = LRG_PATH_TRACER_FRAME_RENDERER (object);

	switch (prop_id)
	{
	case PROP_SETTINGS:
		g_value_set_object (value, self->settings);
		break;
	case PROP_TONEMAP:
		g_value_set_enum (value, (gint) self->tonemap);
		break;
	case PROP_ENVIRONMENT:
		g_value_set_object (value, self->environment);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_path_tracer_frame_renderer_set_property (GObject      *object,
                                             guint         prop_id,
                                             const GValue *value,
                                             GParamSpec   *pspec)
{
	LrgPathTracerFrameRenderer *self = LRG_PATH_TRACER_FRAME_RENDERER (object);

	switch (prop_id)
	{
	case PROP_SETTINGS:
		self->settings = g_value_dup_object (value);
		if (self->settings == NULL)
			self->settings = lrg_path_tracer_settings_new ();
		break;
	case PROP_TONEMAP:
		lrg_path_tracer_frame_renderer_set_tonemap (self, (LrgTonemapOperator) g_value_get_enum (value));
		break;
	case PROP_ENVIRONMENT:
		lrg_path_tracer_frame_renderer_set_environment (self, g_value_get_object (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_path_tracer_frame_renderer_class_init (LrgPathTracerFrameRendererClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_path_tracer_frame_renderer_dispose;
	object_class->get_property = lrg_path_tracer_frame_renderer_get_property;
	object_class->set_property = lrg_path_tracer_frame_renderer_set_property;

	/**
	 * LrgPathTracerFrameRenderer:settings:
	 *
	 * The quality; its samples are those of a whole frame.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SETTINGS] =
		g_param_spec_object ("settings", NULL, "Quality of a frame", LRG_TYPE_PATH_TRACER_SETTINGS,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgPathTracerFrameRenderer:tonemap:
	 *
	 * The curve that fits the light into the picture.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TONEMAP] =
		g_param_spec_enum ("tonemap", NULL, "Tone curve", LRG_TYPE_TONEMAP_OPERATOR, LRG_TONEMAP_OPERATOR_ACES,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgPathTracerFrameRenderer:environment:
	 *
	 * The sky of worlds without one.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ENVIRONMENT] =
		g_param_spec_object ("environment", NULL, "Sky of worlds without one", LRG_TYPE_ENVIRONMENT,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_path_tracer_frame_renderer_init (LrgPathTracerFrameRenderer *self)
{
	g_autoptr(LrgSkyDome) dome = lrg_sky_dome_new ();

	self->tonemap = LRG_TONEMAP_OPERATOR_ACES;
	self->environment = lrg_environment_new ();
	lrg_environment_set_sky_source (self->environment, LRG_ENVIRONMENT_SKY_DOME);
	lrg_environment_set_sky_dome (self->environment, dome);
	self->tracer = lrg_path_tracer_new ();
	_lrg_path_tracer_keep_meshes (self->tracer);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgPathTracerFrameRenderer *
lrg_path_tracer_frame_renderer_new (LrgPathTracerSettings *settings)
{
	g_return_val_if_fail (settings == NULL || LRG_IS_PATH_TRACER_SETTINGS (settings), NULL);

	return (LrgPathTracerFrameRenderer *) g_object_new (LRG_TYPE_PATH_TRACER_FRAME_RENDERER,
	                                                    "settings", settings, NULL);
}

LrgPathTracerSettings *
lrg_path_tracer_frame_renderer_get_settings (LrgPathTracerFrameRenderer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER_FRAME_RENDERER (self), NULL);

	return self->settings;
}

LrgPathTracer *
lrg_path_tracer_frame_renderer_get_tracer (LrgPathTracerFrameRenderer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER_FRAME_RENDERER (self), NULL);

	return self->tracer;
}

LrgEnvironment *
lrg_path_tracer_frame_renderer_get_environment (LrgPathTracerFrameRenderer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER_FRAME_RENDERER (self), NULL);

	return self->environment;
}

void
lrg_path_tracer_frame_renderer_set_environment (LrgPathTracerFrameRenderer *self,
                                                LrgEnvironment             *environment)
{
	g_return_if_fail (LRG_IS_PATH_TRACER_FRAME_RENDERER (self));
	g_return_if_fail (environment == NULL || LRG_IS_ENVIRONMENT (environment));

	if (g_set_object (&self->environment, environment))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ENVIRONMENT]);
}

LrgTonemapOperator
lrg_path_tracer_frame_renderer_get_tonemap (LrgPathTracerFrameRenderer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER_FRAME_RENDERER (self), LRG_TONEMAP_OPERATOR_NONE);

	return self->tonemap;
}

void
lrg_path_tracer_frame_renderer_set_tonemap (LrgPathTracerFrameRenderer *self,
                                            LrgTonemapOperator          op)
{
	g_return_if_fail (LRG_IS_PATH_TRACER_FRAME_RENDERER (self));
	g_return_if_fail ((guint) op <= LRG_TONEMAP_OPERATOR_AGX);

	if (self->tonemap == op)
		return;
	self->tonemap = op;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_TONEMAP]);
}
