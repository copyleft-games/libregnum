/* lrg-auto-exposure.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Automatic exposure for the post chain.  Two targets of one pixel take
 * turns holding the exposure in stops: each frame one is drawn from a grid
 * of samples of the picture and from the other, which is the exposure of the
 * frame before.  The picture is then multiplied by it.  The engine's
 * pictures hold colours encoded with gamma 2.2, so a factor of 2^ev in light
 * is a factor of 2^(ev / 2.2) in them.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#ifndef LIBREGNUM_COMPILATION
#define LIBREGNUM_COMPILATION
#endif
#include "postprocess/effects/lrg-auto-exposure.h"
#include "core/lrg-prewarm.h"
#include "graphics/lrg-glsl-private.h"

/* what is darker or brighter than this counts as this: a night sky does not
 * pull the average to nothing, a lamp in view does not blind the camera */
#define METER_DARKEST   (0.02f)
#define METER_BRIGHTEST (1.2f)

/* the same in the shader's text */
#define METER_RANGE_GLSL "0.02, 1.2"

/* params: key, strength, 1: no exposure before; bounds: stops; rate: the
 * share of the way gone this frame, towards the light and the dark */
static const gchar meter_fs[] =
	LRG_GLSL_HEADER
	"in vec2 fragTexCoord;\n"
	"uniform sampler2D texture0;\n"
	"uniform sampler2D beforeMap;\n"
	"uniform vec3 params;\n"
	"uniform vec2 bounds;\n"
	"uniform vec2 rate;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    float sum = 0.0;\n"
	"    float all = 0.0;\n"
	"    for (int y = 0; y < 14; y++)\n"
	"        for (int x = 0; x < 24; x++) {\n"
	"            vec2 at = (vec2(float(x), float(y)) + 0.5) / vec2(24.0, 14.0);\n"
	"            vec3 c = max(textureLod(texture0, at, 0.0).rgb, 0.0);\n"
	"            float l = dot(c, vec3(0.299, 0.587, 0.114));\n"
	/* a not-a-number would stay in the exposure for ever */
	"            if (!(l >= 0.0)) continue;\n"
	"            vec2 d = at - 0.5;\n"
	"            float w = exp(-4.0 * dot(d, d));\n"
	"            sum += w * log2(clamp(l, " METER_RANGE_GLSL "));\n"
	"            all += w;\n"
	"        }\n"
	"    if (all <= 0.0) { finalColor = vec4(0.0); return; }\n"
	"    float want = clamp(params.y * 2.2 * (log2(params.x) - sum / all), bounds.x, bounds.y);\n"
	"    float ev = texelFetch(beforeMap, ivec2(0), 0).r;\n"
	"    ev = params.z > 0.5 ? want : ev + (want - ev) * (want < ev ? rate.x : rate.y);\n"
	"    finalColor = vec4(ev, 0.0, 0.0, 1.0);\n"
	"}\n";

static const gchar expose_fs[] =
	LRG_GLSL_HEADER
	"in vec2 fragTexCoord;\n"
	"uniform sampler2D texture0;\n"
	"uniform sampler2D meterMap;\n"
	"uniform float intensity;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    vec4 c = texture(texture0, fragTexCoord);\n"
	"    float ev = texelFetch(meterMap, ivec2(0), 0).r * intensity;\n"
	"    finalColor = vec4(c.rgb * exp2(ev / 2.2), c.a);\n"
	"}\n";

struct _LrgAutoExposure
{
	LrgPostEffect    parent_instance;

	gfloat           key;
	gfloat           strength;
	gfloat           min_exposure;
	gfloat           max_exposure;
	gfloat           speed_to_light;
	gfloat           speed_to_dark;

	GrlShader       *meter;
	GrlShader       *expose;
	gboolean         tried;
	gint             loc_before;
	gint             loc_params;
	gint             loc_bounds;
	gint             loc_rate;
	gint             loc_meter;
	gint             loc_intensity;

	RenderTexture2D  held[2];     /* one pixel each: the exposure in stops */
	guint            now;         /* the one in use */
	gboolean         has;         /* it holds an exposure */
};

static void lrg_auto_exposure_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgAutoExposure, lrg_auto_exposure, LRG_TYPE_POST_EFFECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE,
                                                      lrg_auto_exposure_prewarmable_init))

enum
{
	PROP_0,
	PROP_KEY,
	PROP_STRENGTH,
	PROP_MIN_EXPOSURE,
	PROP_MAX_EXPOSURE,
	PROP_SPEED_TO_LIGHT,
	PROP_SPEED_TO_DARK,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * GPU
 * ========================================================================== */

/* The two shaders, compiled once with a window; FALSE when they cannot be. */
static gboolean
ensure_shaders (LrgAutoExposure *self)
{
	g_autoptr(GError) error = NULL;

	if (self->tried || !IsWindowReady ())
		return self->meter != NULL && self->expose != NULL;
	self->tried = TRUE;
	self->meter = lrg_post_effect_compile_shader (meter_fs, &error);
	if (self->meter != NULL)
		self->expose = lrg_post_effect_compile_shader (expose_fs, &error);
	if (self->expose == NULL)
	{
		g_warning ("auto exposure: %s", error->message);
		g_clear_object (&self->meter);
		return FALSE;
	}
	self->loc_before = grl_shader_get_location (self->meter, "beforeMap");
	self->loc_params = grl_shader_get_location (self->meter, "params");
	self->loc_bounds = grl_shader_get_location (self->meter, "bounds");
	self->loc_rate = grl_shader_get_location (self->meter, "rate");
	self->loc_meter = grl_shader_get_location (self->expose, "meterMap");
	self->loc_intensity = grl_shader_get_location (self->expose, "intensity");
	return TRUE;
}

/* The two pixels.  Without float targets there is no automatic exposure:
 * stops do not fit into eight bits. */
static gboolean
ensure_targets (LrgAutoExposure *self)
{
	guint i;

	if (self->held[0].id != 0)
		return TRUE;
	for (i = 0; i < 2; i++)
	{
		self->held[i] = LoadRenderTextureEx (1, 1, PIXELFORMAT_UNCOMPRESSED_R16G16B16A16);
		if (self->held[i].id == 0 || !rlFramebufferComplete (self->held[i].id))
		{
			g_warning ("auto exposure: this card draws no float targets");
			return FALSE;
		}
	}
	self->has = FALSE;
	return TRUE;
}

static void
release_gpu (LrgAutoExposure *self)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		if (self->held[i].id != 0 && IsWindowReady ())
			UnloadRenderTexture (self->held[i]);
		memset (&self->held[i], 0, sizeof self->held[i]);
	}
	self->has = FALSE;
	g_clear_object (&self->meter);
	g_clear_object (&self->expose);
	self->tried = FALSE;
}

static void
lrg_auto_exposure_real_shutdown (LrgPostEffect *effect)
{
	release_gpu (LRG_AUTO_EXPOSURE (effect));
}

static void
lrg_auto_exposure_real_apply (LrgPostEffect *effect,
                              guint          source_texture_id,
                              guint          target_texture_id,
                              guint          width,
                              guint          height,
                              gfloat         delta_time)
{
	LrgAutoExposure *self = LRG_AUTO_EXPOSURE (effect);
	gfloat           dt = isfinite (delta_time) ? CLAMP (delta_time, 0.0f, 0.25f) : 0.0f;
	guint            bound = rlGetActiveFramebuffer ();

	(void) target_texture_id;

	if (!ensure_shaders (self) || (self->held[0].id == 0 && !ensure_targets (self)))
	{
		lrg_post_effect_bind_framebuffer (bound, width, height);
		lrg_post_effect_draw_fullscreen (source_texture_id, width, height);
		return;
	}

	/* 1. the exposure of this frame, from the one before */
	{
		const Texture2D *before = &self->held[self->now].texture;
		gfloat           params[3];
		gfloat           bounds[2];
		gfloat           rate[2];
		Shader          *shader = grl_shader_get_handle (self->meter);

		params[0] = MAX (self->key, 0.01f);
		params[1] = self->strength;
		params[2] = self->has ? 0.0f : 1.0f;
		bounds[0] = MIN (self->min_exposure, self->max_exposure);
		bounds[1] = MAX (self->min_exposure, self->max_exposure);
		rate[0] = 1.0f - expf (-dt * self->speed_to_light);
		rate[1] = 1.0f - expf (-dt * self->speed_to_dark);
		lrg_post_effect_bind_framebuffer (self->held[1 - self->now].id, 1, 1);
		SetShaderValue (*shader, self->loc_params, params, SHADER_UNIFORM_VEC3);
		SetShaderValue (*shader, self->loc_bounds, bounds, SHADER_UNIFORM_VEC2);
		SetShaderValue (*shader, self->loc_rate, rate, SHADER_UNIFORM_VEC2);
		grl_shader_begin (self->meter);
		SetShaderValueTexture (*shader, self->loc_before, *before);
		lrg_post_effect_draw_fullscreen (source_texture_id, 1, 1);
		grl_shader_end (self->meter);
		self->now = 1 - self->now;
		self->has = TRUE;
	}

	/* 2. the picture times it */
	{
		Shader *shader = grl_shader_get_handle (self->expose);
		gfloat  k = lrg_post_effect_get_intensity (effect);

		lrg_post_effect_bind_framebuffer (bound, width, height);
		SetShaderValue (*shader, self->loc_intensity, &k, SHADER_UNIFORM_FLOAT);
		grl_shader_begin (self->expose);
		SetShaderValueTexture (*shader, self->loc_meter, self->held[self->now].texture);
		lrg_post_effect_draw_fullscreen (source_texture_id, width, height);
		grl_shader_end (self->expose);
	}
}

static const gchar *
lrg_auto_exposure_real_get_name (LrgPostEffect *effect)
{
	(void) effect;
	return "auto-exposure";
}

/* compiles the shaders behind a loading screen */
static gboolean
lrg_auto_exposure_prewarm (LrgPrewarmable *prewarmable)
{
	ensure_shaders (LRG_AUTO_EXPOSURE (prewarmable));
	return TRUE;
}

static void
lrg_auto_exposure_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = lrg_auto_exposure_prewarm;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

/* the field behind a property */
static gfloat *
field (LrgAutoExposure *self,
       guint            prop_id)
{
	switch (prop_id)
	{
	case PROP_KEY:
		return &self->key;
	case PROP_STRENGTH:
		return &self->strength;
	case PROP_MIN_EXPOSURE:
		return &self->min_exposure;
	case PROP_MAX_EXPOSURE:
		return &self->max_exposure;
	case PROP_SPEED_TO_LIGHT:
		return &self->speed_to_light;
	case PROP_SPEED_TO_DARK:
		return &self->speed_to_dark;
	default:
		return NULL;
	}
}

static void
lrg_auto_exposure_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
	gfloat *f = field (LRG_AUTO_EXPOSURE (object), prop_id);

	if (f == NULL)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	g_value_set_float (value, *f);
}

static void
lrg_auto_exposure_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
	gfloat *f = field (LRG_AUTO_EXPOSURE (object), prop_id);

	if (f == NULL)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	if (*f == g_value_get_float (value))
		return;
	*f = g_value_get_float (value);
	g_object_notify_by_pspec (object, pspec);
}

static void
lrg_auto_exposure_finalize (GObject *object)
{
	release_gpu (LRG_AUTO_EXPOSURE (object));

	G_OBJECT_CLASS (lrg_auto_exposure_parent_class)->finalize (object);
}

static void
lrg_auto_exposure_class_init (LrgAutoExposureClass *klass)
{
	GObjectClass       *object_class = G_OBJECT_CLASS (klass);
	LrgPostEffectClass *effect_class = LRG_POST_EFFECT_CLASS (klass);
	GParamFlags         flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->finalize = lrg_auto_exposure_finalize;
	object_class->get_property = lrg_auto_exposure_get_property;
	object_class->set_property = lrg_auto_exposure_set_property;
	effect_class->shutdown = lrg_auto_exposure_real_shutdown;
	effect_class->apply = lrg_auto_exposure_real_apply;
	effect_class->get_name = lrg_auto_exposure_real_get_name;

	/**
	 * LrgAutoExposure:key:
	 *
	 * The average brightness, as displayed, that needs no correction.
	 *
	 * Since: 0.36
	 */
	properties[PROP_KEY] =
		g_param_spec_float ("key", "Key", "The brightness that needs no correction", 0.01f, 1.0f, 0.45f, flags);

	/**
	 * LrgAutoExposure:strength:
	 *
	 * How much of the difference is made up for: 0 nothing, 1 every
	 * picture ends up as bright as the key.  A game wants less than 1, or
	 * its nights are as bright as its days.
	 *
	 * Since: 0.36
	 */
	properties[PROP_STRENGTH] =
		g_param_spec_float ("strength", "Strength", "The share of the difference made up for", 0.0f, 1.0f, 0.5f, flags);

	/**
	 * LrgAutoExposure:min-exposure:
	 *
	 * The most it darkens, in stops.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MIN_EXPOSURE] =
		g_param_spec_float ("min-exposure", "Least exposure", "The most it darkens, in stops", -8.0f, 8.0f, -1.0f, flags);

	/**
	 * LrgAutoExposure:max-exposure:
	 *
	 * The most it brightens, in stops.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MAX_EXPOSURE] =
		g_param_spec_float ("max-exposure", "Most exposure", "The most it brightens, in stops", -8.0f, 8.0f, 1.0f, flags);

	/**
	 * LrgAutoExposure:speed-to-light:
	 *
	 * How fast it follows when the picture gets brighter: each 1 / speed
	 * seconds two thirds of what is left.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SPEED_TO_LIGHT] =
		g_param_spec_float ("speed-to-light", "Speed to the light", "How fast it follows into the light, per second",
		                    0.0f, 100.0f, 1.5f, flags);

	/**
	 * LrgAutoExposure:speed-to-dark:
	 *
	 * How fast it follows when the picture gets darker.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SPEED_TO_DARK] =
		g_param_spec_float ("speed-to-dark", "Speed to the dark", "How fast it follows into the dark, per second",
		                    0.0f, 100.0f, 0.7f, flags);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_auto_exposure_init (LrgAutoExposure *self)
{
	self->key = 0.45f;
	self->strength = 0.5f;
	self->min_exposure = -1.0f;
	self->max_exposure = 1.0f;
	self->speed_to_light = 1.5f;
	self->speed_to_dark = 0.7f;
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgAutoExposure *
lrg_auto_exposure_new (void)
{
	return g_object_new (LRG_TYPE_AUTO_EXPOSURE, NULL);
}

gfloat
lrg_auto_exposure_stops_for (LrgAutoExposure *self,
                             gfloat           brightness)
{
	gfloat lo;
	gfloat hi;

	g_return_val_if_fail (LRG_IS_AUTO_EXPOSURE (self), 0.0f);

	lo = MIN (self->min_exposure, self->max_exposure);
	hi = MAX (self->min_exposure, self->max_exposure);
	brightness = isfinite (brightness) ? CLAMP (brightness, METER_DARKEST, METER_BRIGHTEST) : self->key;
	return CLAMP (self->strength * 2.2f * (log2f (MAX (self->key, 0.01f)) - log2f (brightness)), lo, hi);
}

gfloat
lrg_auto_exposure_read (LrgAutoExposure *self)
{
	guint16 *half;
	gfloat   out = 0.0f;

	g_return_val_if_fail (LRG_IS_AUTO_EXPOSURE (self), 0.0f);

	if (!self->has || !IsWindowReady ())
		return 0.0f;
	half = (guint16 *) rlReadTexturePixels (self->held[self->now].texture.id, 1, 1,
	                                        RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16);
	if (half != NULL)
	{
		/* a half float: sign, 5 bits of exponent, 10 of mantissa */
		guint  e = (guint) (half[0] >> 10) & 31u;
		gfloat m = (gfloat) (half[0] & 1023u) / 1024.0f;

		out = (e == 0) ? ldexpf (m, -14) : ldexpf (1.0f + m, (gint) e - 15);
		if ((half[0] & 0x8000u) != 0)
			out = -out;
		MemFree (half);
	}
	return out;
}

void
lrg_auto_exposure_reset (LrgAutoExposure *self)
{
	g_return_if_fail (LRG_IS_AUTO_EXPOSURE (self));

	self->has = FALSE;
}
