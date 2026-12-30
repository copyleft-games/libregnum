/* lrg-depth-prepass.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDepthPrepass: an offscreen framebuffer with a sampleable depth
 * texture and an RGBA8 colour texture that the prepass shader fills with
 * view-space normals.  The caller draws its opaque geometry between
 * begin() and end() (or through record()); begin() records the camera's
 * projection and view matrices so consumers can rebuild view-space
 * positions from depth (LrgSsao) without knowing the camera.
 *
 * GPU objects are made lazily in begin() (a window must exist) and
 * remade when the size changes; everything else works headless.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-depth-prepass.h"
#include "lrg-depth-prepass-private.h"
#include "lrg-camera.h"
#include "../core/lrg-math3d.h"
#include "lrg-lod-group.h"
#include "graphics/lrg-glsl-private.h"
#include "ground/lrg-ground-renderer.h"

/* raylib's PIXELFORMAT_DEPTH_COMPONENT_24BIT (not in rlgl's enum names
 * we use elsewhere); only stored in the Texture struct for bookkeeping */
#define PREPASS_DEPTH_FORMAT (19)

struct _LrgDepthPrepass
{
	GObject    parent_instance;

	/* requested size and options */
	gint       width;
	gint       height;
	gboolean   normals;
	gboolean   precise;
	gfloat     alpha_cutoff;

	/* GPU objects (0: not made) and the size they were made at */
	guint      fbo;
	guint      color_tex;
	guint      depth_tex;
	gint       gpu_width;
	gint       gpu_height;
	gboolean   gpu_precise;

	/* prepass shader, compiled on first use */
	GrlShader *shader;
	gboolean   shader_tried;
	gint       loc_cutoff;

	/* the camera between begin() and end() (borrowed) */
	LrgCamera *recording;
	gboolean   valid;

	/* sized formats: of depth_tex, the one the next is made in (0: the
	 * driver's choice), one the driver would not copy to all the same */
	guint      depth_format;
	guint      want_format;
	guint      refused_format;

	/* matrices of the last recording, column-major */
	gfloat     projection[16];
	gfloat     view[16];
};

G_DEFINE_FINAL_TYPE (LrgDepthPrepass, lrg_depth_prepass, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_WIDTH,
	PROP_HEIGHT,
	PROP_NORMALS,
	PROP_ALPHA_CUTOFF,
	PROP_HIGH_PRECISION,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* GLSL 330 with raylib's default attribute and matrix names, so DrawMesh()
 * feeds mvp, matModel, matView and matNormal. */
static const gchar prepass_vs[] =
	LRG_GLSL_HEADER
	"in vec3 vertexPosition;\n"
	"in vec2 vertexTexCoord;\n"
	"in vec3 vertexNormal;\n"
	"uniform mat4 mvp;\n"
	"uniform mat4 matView;\n"
	"uniform mat4 matModel;\n"
	"uniform mat4 matNormal;\n"
	"out vec2 fragTexCoord;\n"
	"out vec3 fragPosition;\n"
	"out vec3 fragViewNormal;\n"
	"void main() {\n"
	"    fragTexCoord = vertexTexCoord;\n"
	"    fragPosition = vec3(matModel * vec4(vertexPosition, 1.0));\n"
	"    vec3 wn = vec3(matNormal * vec4(vertexNormal, 0.0));\n"
	"    fragViewNormal = mat3(matView) * wn;\n"
	"    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
	"}\n";

/* Writes the view normal (towards the viewer on back faces) and applies
 * the alpha cutoff to the albedo map times the material colour. */
static const gchar prepass_fs[] =
	LRG_GLSL_HEADER
	"in vec2 fragTexCoord;\n"
	"in vec3 fragViewNormal;\n"
	"in vec3 fragPosition;\n"
	"uniform sampler2D texture0;\n"
	"uniform vec4 colDiffuse;\n"
	"uniform float alphaCutoff;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    if (alphaCutoff > 0.0 && texture(texture0, fragTexCoord).a * colDiffuse.a < alphaCutoff) discard;\n"
	"    float len = length(fragViewNormal);\n"
	"    vec3 n = len > 0.0 ? fragViewNormal / len : vec3(0.0, 0.0, 1.0);\n"
	"    if (!gl_FrontFacing) n = -n;\n"
	"    finalColor = vec4(n * 0.5 + 0.5, 1.0);\n"
	"}\n";


/*
 * The fragment source @fs with the LOD cross-fade spliced in: the
 * lrg_lod_get_glsl() snippet (the lodFade uniform and
 * lrg_lod_fade_discard()) before main() and the discard as main()'s
 * first statement, so items fading between LOD levels dither out here
 * exactly like in the other passes (lrg_lod_bind_fade() sets lodFade;
 * 0, the default, keeps every fragment).  Terrain that ground of its own
 * lies in is cut in the same way (lrg_ground_renderer_bind_cut()).
 */
static gchar *
prepass_fs_with_lod (const gchar *fs)
{
	const gchar *main_start = strstr (fs, "void main() {\n");

	if (main_start == NULL)
		return g_strdup (fs);
	return g_strdup_printf ("%.*s%s%svoid main() {\n    lrg_lod_fade_discard ();\n"
	                        "    if (lrg_ground_cut (fragPosition)) discard;\n%s", (gint) (main_start - fs), fs,
	                        lrg_lod_get_glsl (), lrg_ground_renderer_get_cut_glsl (), main_start + strlen ("void main() {\n"));
}

/* ==========================================================================
 * GPU objects
 * ========================================================================== */

/* A sized depth format and what glTexImage2D() wants beside it. */
static const struct
{
	guint sized;
	gint  bits;
	gint  stencil;
	guint component;    /* GL_FLOAT, or GL_UNSIGNED_NORMALIZED */
	guint format;
	guint type;
} depth_formats[] = {
	{ 0x81A5, 16, 0, 0x8C17, 0x1902, 0x1403 },    /* DEPTH_COMPONENT16, UNSIGNED_SHORT */
	{ 0x81A6, 24, 0, 0x8C17, 0x1902, 0x1405 },    /* DEPTH_COMPONENT24, UNSIGNED_INT */
	{ 0x81A7, 32, 0, 0x8C17, 0x1902, 0x1405 },    /* DEPTH_COMPONENT32 */
	{ 0x8CAC, 32, 0, 0x1406, 0x1902, 0x1406 },    /* DEPTH_COMPONENT32F, FLOAT */
	{ 0x88F0, 24, 8, 0x8C17, 0x84F9, 0x84FA },    /* DEPTH24_STENCIL8, UNSIGNED_INT_24_8 */
	{ 0x8CAD, 32, 8, 0x1406, 0x84F9, 0x8DAD }     /* DEPTH32F_STENCIL8, FLOAT_32_UNSIGNED_INT_24_8_REV */
};

guint
_lrg_depth_format_of (guint fbo)
{
	typedef void (*GetAttachmentFn) (guint target, guint attachment, guint name, gint *out);
	GetAttachmentFn get = (GetAttachmentFn) rlGetProcAddress ("glGetFramebufferAttachmentParameteriv");
	const guint     depth = fbo == 0 ? 0x1801 : 0x8D00;      /* GL_DEPTH, GL_DEPTH_ATTACHMENT */
	const guint     stencil = fbo == 0 ? 0x1802 : 0x8D20;    /* GL_STENCIL, GL_STENCIL_ATTACHMENT */
	gint            type = 0, bits = 0, stencil_bits = 0, component = 0;
	guint           i;

	if (get == NULL)
		return 0;
	rlBindFramebuffer (RL_READ_FRAMEBUFFER, fbo);
	get (RL_READ_FRAMEBUFFER, depth, 0x8CD0, &type);              /* OBJECT_TYPE */
	if (type == 0)
		return 0;
	get (RL_READ_FRAMEBUFFER, depth, 0x8216, &bits);              /* DEPTH_SIZE */
	get (RL_READ_FRAMEBUFFER, depth, 0x8211, &component);         /* COMPONENT_TYPE */
	type = 0;
	get (RL_READ_FRAMEBUFFER, stencil, 0x8CD0, &type);
	if (type != 0)
		get (RL_READ_FRAMEBUFFER, stencil, 0x8217, &stencil_bits);    /* STENCIL_SIZE */
	for (i = 0; i < G_N_ELEMENTS (depth_formats); i++)
		if (depth_formats[i].bits == bits && depth_formats[i].stencil == stencil_bits &&
		    (depth_formats[i].component == 0x1406) == (component == 0x1406))
			return depth_formats[i].sized;
	return 0;
}

guint
_lrg_depth_texture_new (guint format,
                        gint  width,
                        gint  height)
{
	typedef void (*TexImage2DFn) (guint target, gint level, gint internal, gint width, gint height, gint border,
	                              guint format, guint type, gconstpointer data);
	TexImage2DFn tex_image = (TexImage2DFn) rlGetProcAddress ("glTexImage2D");
	guint        id = rlLoadTextureDepth (width, height, false);
	guint        i;

	if (id == 0)
		return 0;
	/* raylib leaves the format to the driver; say which one */
	for (i = 0; tex_image != NULL && i < G_N_ELEMENTS (depth_formats); i++)
		if (depth_formats[i].sized == format)
		{
			rlEnableTexture (id);
			tex_image (0x0DE1, 0, (gint) format, width, height, 0, depth_formats[i].format, depth_formats[i].type, NULL);
			rlDisableTexture ();
		}
	rlTextureParameters (id, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (id, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (id, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (id, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
	return id;
}

gboolean
_lrg_depth_blit (guint from,
                 guint to,
                 gint  width,
                 gint  height)
{
	typedef guint (*GetErrorFn) (void);
	GetErrorFn get_error = (GetErrorFn) rlGetProcAddress ("glGetError");
	guint      i;

	if (get_error == NULL)
		return FALSE;
	/* errors of earlier calls are not this one's */
	for (i = 0; i < 16 && get_error () != 0; i++)
		;
	rlBindFramebuffer (RL_READ_FRAMEBUFFER, from);
	rlBindFramebuffer (RL_DRAW_FRAMEBUFFER, to);
	rlBlitFramebuffer (0, 0, width, height, 0, 0, width, height, 0x0100);    /* GL_DEPTH_BUFFER_BIT */
	return get_error () == 0;
}

/* free_targets:
 * Drops the framebuffer and its textures (only with a live context; the
 * driver frees them with the context otherwise). */
static void
free_targets (LrgDepthPrepass *self)
{
	if (self->fbo != 0 && IsWindowReady ())
	{
		rlUnloadFramebuffer (self->fbo);
		if (self->color_tex != 0)
			rlUnloadTexture (self->color_tex);
		if (self->depth_tex != 0)
			rlUnloadTexture (self->depth_tex);
	}
	self->fbo = 0;
	self->color_tex = 0;
	self->depth_tex = 0;
	self->gpu_width = 0;
	self->gpu_height = 0;
}

/* ensure_targets:
 * Makes the framebuffer at the requested size (remaking it after a
 * resize).  The depth attachment is a texture, not a renderbuffer, so it
 * can be sampled; both textures are point sampled and clamped. */
static gboolean
ensure_targets (LrgDepthPrepass *self)
{
	if (self->fbo != 0 && self->gpu_width == self->width && self->gpu_height == self->height &&
	    self->gpu_precise == self->precise && (self->want_format == 0 || self->want_format == self->depth_format))
		return TRUE;
	free_targets (self);

	self->fbo = rlLoadFramebuffer ();
	if (self->fbo == 0)
		return FALSE;
	self->color_tex = rlLoadTexture (NULL, self->width, self->height,
	                                 self->precise ? RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16
	                                               : RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
	self->depth_tex = _lrg_depth_texture_new (self->want_format, self->width, self->height);
	if (self->color_tex == 0 || self->depth_tex == 0)
	{
		free_targets (self);
		return FALSE;
	}
	rlTextureParameters (self->color_tex, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (self->color_tex, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (self->color_tex, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (self->color_tex, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
	rlFramebufferAttach (self->fbo, self->color_tex, RL_ATTACHMENT_COLOR_CHANNEL0,
	                     RL_ATTACHMENT_TEXTURE2D, 0);
	rlFramebufferAttach (self->fbo, self->depth_tex, RL_ATTACHMENT_DEPTH,
	                     RL_ATTACHMENT_TEXTURE2D, 0);
	if (!rlFramebufferComplete (self->fbo))
	{
		if (self->want_format != 0)
		{
			/* not a format to draw to: back to the driver's choice */
			rlDisableFramebuffer ();
			free_targets (self);
			self->refused_format = self->want_format;
			self->want_format = 0;
			return ensure_targets (self);
		}
		if (self->precise)
		{
			/* no half-float targets here: the normals keep 8 bits */
			rlDisableFramebuffer ();
			free_targets (self);
			self->precise = FALSE;
			return ensure_targets (self);
		}
		g_warning ("LrgDepthPrepass: a %d x %d depth target is not renderable",
		           self->width, self->height);
		rlDisableFramebuffer ();
		free_targets (self);
		return FALSE;
	}
	self->depth_format = _lrg_depth_format_of (self->fbo);
	/* a driver that calls it something else is not asked every frame */
	if (self->want_format != 0)
		self->want_format = self->depth_format;
	rlDisableFramebuffer ();
	self->gpu_width = self->width;
	self->gpu_height = self->height;
	self->gpu_precise = self->precise;
	return TRUE;
}

/* render_texture:
 * The framebuffer as raylib's RenderTexture2D, for BeginTextureMode(). */
static RenderTexture2D
render_texture (LrgDepthPrepass *self)
{
	RenderTexture2D rt;

	memset (&rt, 0, sizeof rt);
	rt.id = self->fbo;
	rt.texture.id = self->color_tex;
	rt.texture.width = self->gpu_width;
	rt.texture.height = self->gpu_height;
	rt.texture.mipmaps = 1;
	rt.texture.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	rt.depth.id = self->depth_tex;
	rt.depth.width = self->gpu_width;
	rt.depth.height = self->gpu_height;
	rt.depth.mipmaps = 1;
	rt.depth.format = PREPASS_DEPTH_FORMAT;
	return rt;
}

/* matrix_to_floats:
 * raylib's Matrix fields are named by their column-major storage index,
 * so m0 .. m15 copy to out[0 .. 15] by name (never memcpy, see
 * AGENTS.md). */
static void
matrix_to_floats (Matrix  m,
                  gfloat *out)
{
	out[0] = m.m0;   out[1] = m.m1;   out[2] = m.m2;   out[3] = m.m3;
	out[4] = m.m4;   out[5] = m.m5;   out[6] = m.m6;   out[7] = m.m7;
	out[8] = m.m8;   out[9] = m.m9;   out[10] = m.m10; out[11] = m.m11;
	out[12] = m.m12; out[13] = m.m13; out[14] = m.m14; out[15] = m.m15;
}

/* floats_to_matrix: the inverse of matrix_to_floats(). */
static Matrix
floats_to_matrix (const gfloat *in)
{
	Matrix m;

	m.m0 = in[0];   m.m1 = in[1];   m.m2 = in[2];   m.m3 = in[3];
	m.m4 = in[4];   m.m5 = in[5];   m.m6 = in[6];   m.m7 = in[7];
	m.m8 = in[8];   m.m9 = in[9];   m.m10 = in[10]; m.m11 = in[11];
	m.m12 = in[12]; m.m13 = in[13]; m.m14 = in[14]; m.m15 = in[15];
	return m;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_depth_prepass_finalize (GObject *object)
{
	LrgDepthPrepass *self = LRG_DEPTH_PREPASS (object);

	free_targets (self);
	g_clear_object (&self->shader);

	G_OBJECT_CLASS (lrg_depth_prepass_parent_class)->finalize (object);
}

static void
lrg_depth_prepass_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
	LrgDepthPrepass *self = LRG_DEPTH_PREPASS (object);

	switch (prop_id)
	{
	case PROP_WIDTH:
		g_value_set_int (value, self->width);
		break;
	case PROP_HEIGHT:
		g_value_set_int (value, self->height);
		break;
	case PROP_NORMALS:
		g_value_set_boolean (value, self->normals);
		break;
	case PROP_ALPHA_CUTOFF:
		g_value_set_float (value, self->alpha_cutoff);
		break;
	case PROP_HIGH_PRECISION:
		g_value_set_boolean (value, self->precise);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_depth_prepass_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
	LrgDepthPrepass *self = LRG_DEPTH_PREPASS (object);

	switch (prop_id)
	{
	case PROP_WIDTH:
		lrg_depth_prepass_resize (self, g_value_get_int (value), self->height);
		break;
	case PROP_HEIGHT:
		lrg_depth_prepass_resize (self, self->width, g_value_get_int (value));
		break;
	case PROP_NORMALS:
		lrg_depth_prepass_set_normals (self, g_value_get_boolean (value));
		break;
	case PROP_ALPHA_CUTOFF:
		lrg_depth_prepass_set_alpha_cutoff (self, g_value_get_float (value));
		break;
	case PROP_HIGH_PRECISION:
		lrg_depth_prepass_set_high_precision (self, g_value_get_boolean (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_depth_prepass_class_init (LrgDepthPrepassClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_depth_prepass_finalize;
	object_class->get_property = lrg_depth_prepass_get_property;
	object_class->set_property = lrg_depth_prepass_set_property;

	/**
	 * LrgDepthPrepass:width:
	 *
	 * Target width in pixels.
	 */
	properties[PROP_WIDTH] =
		g_param_spec_int ("width", NULL, "Target width in pixels", 1, 16384, 1,
		                  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgDepthPrepass:height:
	 *
	 * Target height in pixels.
	 */
	properties[PROP_HEIGHT] =
		g_param_spec_int ("height", NULL, "Target height in pixels", 1, 16384, 1,
		                  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgDepthPrepass:normals:
	 *
	 * Whether the colour texture holds view-space normals that consumers
	 * may read (see lrg_depth_prepass_set_normals()).
	 */
	properties[PROP_NORMALS] =
		g_param_spec_boolean ("normals", NULL, "Normal texture is valid", TRUE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgDepthPrepass:alpha-cutoff:
	 *
	 * The prepass shader's alpha test (0: off).
	 */
	properties[PROP_ALPHA_CUTOFF] =
		g_param_spec_float ("alpha-cutoff", NULL, "Alpha test threshold", 0.0f, 1.0f, 0.0f,
		                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgDepthPrepass:high-precision:
	 *
	 * Whether the normals are stored as half floats.
	 *
	 * Since: 0.34
	 */
	properties[PROP_HIGH_PRECISION] =
		g_param_spec_boolean ("high-precision", NULL, "Half-float normals", FALSE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_depth_prepass_init (LrgDepthPrepass *self)
{
	self->width = 1;
	self->height = 1;
	self->normals = TRUE;
	self->loc_cutoff = -1;
	lrg_math3d_identity (self->projection);
	lrg_math3d_identity (self->view);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgDepthPrepass *
lrg_depth_prepass_new (gint width,
                       gint height)
{
	g_return_val_if_fail (width >= 1 && height >= 1, NULL);

	return (LrgDepthPrepass *) g_object_new (LRG_TYPE_DEPTH_PREPASS,
	                                         "width", width, "height", height, NULL);
}

void
lrg_depth_prepass_resize (LrgDepthPrepass *self,
                          gint             width,
                          gint             height)
{
	gboolean w_changed;
	gboolean h_changed;

	g_return_if_fail (LRG_IS_DEPTH_PREPASS (self));
	g_return_if_fail (width >= 1 && height >= 1);

	w_changed = self->width != width;
	h_changed = self->height != height;
	if (!w_changed && !h_changed)
		return;
	self->width = width;
	self->height = height;
	self->valid = FALSE;
	if (w_changed)
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_WIDTH]);
	if (h_changed)
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_HEIGHT]);
}

gint
lrg_depth_prepass_get_width (LrgDepthPrepass *self)
{
	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), 0);

	return self->width;
}

gint
lrg_depth_prepass_get_height (LrgDepthPrepass *self)
{
	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), 0);

	return self->height;
}

void
lrg_depth_prepass_set_normals (LrgDepthPrepass *self,
                               gboolean         normals)
{
	g_return_if_fail (LRG_IS_DEPTH_PREPASS (self));

	normals = !!normals;
	if (self->normals == normals)
		return;
	self->normals = normals;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_NORMALS]);
}

gboolean
lrg_depth_prepass_get_normals (LrgDepthPrepass *self)
{
	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), FALSE);

	return self->normals;
}

void
lrg_depth_prepass_set_high_precision (LrgDepthPrepass *self,
                                      gboolean         precise)
{
	g_return_if_fail (LRG_IS_DEPTH_PREPASS (self));

	precise = !!precise;
	if (self->precise == precise)
		return;
	self->precise = precise;
	self->valid = FALSE;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_HIGH_PRECISION]);
}

gboolean
lrg_depth_prepass_get_high_precision (LrgDepthPrepass *self)
{
	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), FALSE);

	return self->precise;
}

void
lrg_depth_prepass_set_alpha_cutoff (LrgDepthPrepass *self,
                                    gfloat           cutoff)
{
	g_return_if_fail (LRG_IS_DEPTH_PREPASS (self));

	cutoff = CLAMP (cutoff, 0.0f, 1.0f);
	if (self->alpha_cutoff == cutoff)
		return;
	self->alpha_cutoff = cutoff;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ALPHA_CUTOFF]);
}

gfloat
lrg_depth_prepass_get_alpha_cutoff (LrgDepthPrepass *self)
{
	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), 0.0f);

	return self->alpha_cutoff;
}

GrlShader *
lrg_depth_prepass_get_shader (LrgDepthPrepass *self)
{
	g_autoptr(GError) error = NULL;
	Shader *handle;

	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), NULL);

	if (self->shader != NULL || self->shader_tried)
		return self->shader;
	if (!IsWindowReady ())
		return NULL;
	self->shader_tried = TRUE;

	/* On a compile failure raylib hands back its default shader. */
	{
		g_autofree gchar *fs = prepass_fs_with_lod (prepass_fs);

		self->shader = lrg_glsl_shader_new_from_memory (prepass_vs, fs, &error);
	}
	if (self->shader == NULL)
	{
		g_warning ("LrgDepthPrepass: shader: %s", error != NULL ? error->message : "failed");
		return NULL;
	}
	handle = (Shader *) grl_shader_get_handle (self->shader);
	if (handle->id == 0 || handle->id == rlGetShaderIdDefault ())
	{
		g_clear_object (&self->shader);
		return NULL;
	}
	self->loc_cutoff = GetShaderLocation (*handle, "alphaCutoff");
	return self->shader;
}

gboolean
lrg_depth_prepass_begin (LrgDepthPrepass *self,
                         LrgCamera       *camera)
{
	GrlShader *shader;

	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), FALSE);
	g_return_val_if_fail (LRG_IS_CAMERA (camera), FALSE);
	g_return_val_if_fail (self->recording == NULL, FALSE);

	if (!IsWindowReady () || !ensure_targets (self))
		return FALSE;

	/* the alpha test of this recording */
	shader = lrg_depth_prepass_get_shader (self);
	if (shader != NULL && self->loc_cutoff >= 0)
	{
		Shader *handle = (Shader *) grl_shader_get_handle (shader);

		SetShaderValue (*handle, self->loc_cutoff, &self->alpha_cutoff, SHADER_UNIFORM_FLOAT);
	}

	/* clear: far depth, normal facing the viewer */
	BeginTextureMode (render_texture (self));
	ClearBackground ((Color){ 128, 128, 255, 255 });
	lrg_camera_begin (camera);

	/* the camera's matrices, for consumers rebuilding positions */
	matrix_to_floats (rlGetMatrixProjection (), self->projection);
	matrix_to_floats (rlGetMatrixModelview (), self->view);
	self->recording = camera;
	return TRUE;
}

void
lrg_depth_prepass_end (LrgDepthPrepass *self)
{
	g_return_if_fail (LRG_IS_DEPTH_PREPASS (self));
	g_return_if_fail (self->recording != NULL);

	lrg_camera_end (self->recording);
	EndTextureMode ();
	self->recording = NULL;
	self->valid = TRUE;
}

gboolean
lrg_depth_prepass_record (LrgDepthPrepass         *self,
                          LrgCamera               *camera,
                          LrgDepthPrepassDrawFunc  func,
                          gpointer                 user_data)
{
	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), FALSE);
	g_return_val_if_fail (func != NULL, FALSE);

	if (!lrg_depth_prepass_begin (self, camera))
		return FALSE;
	func (self, self->shader, user_data);
	lrg_depth_prepass_end (self);
	return TRUE;
}

void
lrg_depth_prepass_draw_model (LrgDepthPrepass *self,
                              GrlModel        *model,
                              const gfloat    *transform)
{
	Model  *handle;
	Shader *shader;
	gfloat  own[16];
	gfloat  world[16];
	Matrix  matrix;
	gint    i;

	g_return_if_fail (LRG_IS_DEPTH_PREPASS (self));
	g_return_if_fail (GRL_IS_MODEL (model));

	if (lrg_depth_prepass_get_shader (self) == NULL)
		return;
	handle = (Model *) grl_model_get_handle (model);
	if (handle == NULL)
		return;
	shader = (Shader *) grl_shader_get_handle (self->shader);

	/* raylib applies the model's transform first, then the caller's:
	 * column-major world = transform * model.transform */
	matrix_to_floats (handle->transform, own);
	if (transform != NULL)
		lrg_math3d_multiply (transform, own, world);
	else
		memcpy (world, own, sizeof world);
	matrix = floats_to_matrix (world);

	/* each mesh with a copy of its material whose shader is ours, so the
	 * albedo map and colour still drive the alpha test */
	for (i = 0; i < handle->meshCount; i++)
	{
		Material mat;
		gint     mi = (handle->meshMaterial != NULL) ? handle->meshMaterial[i] : 0;

		if (handle->materials == NULL || mi < 0 || mi >= handle->materialCount)
			continue;
		mat = handle->materials[mi];
		mat.shader = *shader;
		DrawMesh (handle->meshes[i], mat, matrix);
	}
}

gboolean
lrg_depth_prepass_is_valid (LrgDepthPrepass *self)
{
	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), FALSE);

	return self->valid && self->fbo != 0;
}

guint
lrg_depth_prepass_get_depth_texture_id (LrgDepthPrepass *self)
{
	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), 0);

	return self->depth_tex;
}

guint
lrg_depth_prepass_get_normal_texture_id (LrgDepthPrepass *self)
{
	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), 0);

	return self->color_tex;
}

void
lrg_depth_prepass_get_projection (LrgDepthPrepass *self,
                                  gfloat          *out_matrix)
{
	g_return_if_fail (LRG_IS_DEPTH_PREPASS (self));
	g_return_if_fail (out_matrix != NULL);

	memcpy (out_matrix, self->projection, sizeof self->projection);
}

void
lrg_depth_prepass_get_view (LrgDepthPrepass *self,
                            gfloat          *out_matrix)
{
	g_return_if_fail (LRG_IS_DEPTH_PREPASS (self));
	g_return_if_fail (out_matrix != NULL);

	memcpy (out_matrix, self->view, sizeof self->view);
}

gfloat
lrg_depth_prepass_linearize_depth (LrgDepthPrepass *self,
                                   gfloat           depth)
{
	const gfloat *p;
	gdouble       ndc;
	gdouble       w;

	g_return_val_if_fail (LRG_IS_DEPTH_PREPASS (self), 0.0f);

	/*
	 * Window depth d -> NDC z = 2d - 1.  For a projection whose third and
	 * fourth rows are (0 0 A B) and (0 0 C D), a view point at z gives
	 * clip z = A z + B and w = C z + D, so NDC = (A z + B) / (C z + D)
	 * and z = (B - NDC D) / (NDC C - A).  Column-major: A = p[10],
	 * B = p[14], C = p[11], D = p[15].  This covers perspective
	 * (C = -1, D = 0) and orthographic (C = 0, D = 1) projections.
	 */
	p = self->projection;
	ndc = 2.0 * (gdouble) depth - 1.0;
	w = ndc * (gdouble) p[11] - (gdouble) p[10];
	if (fabs (w) < 1e-12)
		return 0.0f;
	return (gfloat) -(((gdouble) p[14] - ndc * (gdouble) p[15]) / w);
}

void
lrg_depth_prepass_release (LrgDepthPrepass *self)
{
	g_return_if_fail (LRG_IS_DEPTH_PREPASS (self));

	free_targets (self);
	if (IsWindowReady ())
		g_clear_object (&self->shader);
	self->shader_tried = FALSE;
	self->valid = FALSE;
}

/* Private (lrg-depth-prepass-private.h): copies the depth into @fbo.  The
 * scene images are raylib's, whose format the driver chose. */
gboolean
_lrg_depth_prepass_copy_depth (LrgDepthPrepass *self,
                               guint            fbo,
                               gint             width,
                               gint             height)
{
	guint format;

	if (!self->valid || self->fbo == 0 || self->gpu_width != width || self->gpu_height != height)
		return FALSE;
	format = _lrg_depth_format_of (fbo);
	if (format != 0 && format == self->refused_format)
		return FALSE;
	if (format != self->depth_format)
	{
		/* record in that one from now on, but not in 16 bits: the ambient
		 * occlusion and the fog read this depth too */
		if (format != 0 && format != 0x81A5)
			self->want_format = format;
		return FALSE;
	}
	if (_lrg_depth_blit (self->fbo, fbo, width, height))
		return TRUE;
	self->refused_format = format;
	return FALSE;
}

guint
_lrg_depth_prepass_get_format (LrgDepthPrepass *self)
{
	return self->fbo != 0 ? self->depth_format : 0;
}
