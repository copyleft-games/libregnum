/* lrg-render-quality.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRenderQuality: a table of named values with one column per level, the
 * overrides on top of it, and the YAML of both.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-render-quality.h"
#include "lrg-render-quality-private.h"
#include "../postprocess/lrg-post-effect.h"
#include "../postprocess/effects/lrg-tonemap.h"
#include "../settings/lrg-graphics-settings.h"

#define N_LEVELS (LRG_RENDER_QUALITY_LEVEL_PHOTOREAL + 1)

typedef enum
{
	KIND_SWITCH,
	KIND_COUNT,
	KIND_NUMBER,
	KIND_CHOICE
} ValueKind;

typedef struct
{
	const gchar *name;
	ValueKind    kind;
	gdouble      min;
	gdouble      max;
	gdouble      levels[N_LEVELS];   /* off, low, medium, high, ultra, photoreal */
} ValueInfo;

/* in the order of LrgQualityValue */
static const ValueInfo infos[LRG_QUALITY_N_VALUES] = {
	{ "shadows", KIND_SWITCH, 0.0, 1.0, { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "shadow-resolution", KIND_COUNT, 0.0, 4096.0, { 0.0, 1024.0, 2048.0, 2048.0, 2048.0, 2048.0 } },
	{ "shadow-cascades", KIND_COUNT, 0.0, 4.0, { 0.0, 2.0, 3.0, 3.0, 4.0, 4.0 } },
	{ "shadow-distance", KIND_NUMBER, 0.0, 100000.0, { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 } },
	{ "shadow-strength", KIND_NUMBER, -1.0, 1.0, { -1.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "sun-angle", KIND_NUMBER, 0.0, 90.0, { 0.0, 0.0, 0.0, 1.0, 1.0, 0.53 } },
	{ "shadow-samples", KIND_COUNT, 4.0, 64.0, { 16.0, 8.0, 12.0, 12.0, 16.0, 20.0 } },
	{ "far-shadow-interval", KIND_COUNT, 1.0, 8.0, { 1.0, 3.0, 2.0, 2.0, 2.0, 2.0 } },
	{ "foliage-density", KIND_NUMBER, 0.0, 1.0, { 1.0, 0.3, 0.6, 0.85, 1.0, 1.0 } },
	{ "foliage-distance", KIND_NUMBER, 0.1, 4.0, { 1.0, 0.45, 0.65, 0.85, 1.0, 1.0 } },
	{ "contact-shadows", KIND_SWITCH, 0.0, 1.0, { 0.0, 0.0, 0.0, 1.0, 1.0, 1.0 } },
	{ "contact-length", KIND_NUMBER, 0.0, 100.0, { 0.25, 0.25, 0.25, 0.25, 0.25, 0.25 } },
	{ "hdr-lighting", KIND_SWITCH, 0.0, 1.0, { 0.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "layered-materials", KIND_SWITCH, 0.0, 1.0, { 0.0, 0.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "specular-antialiasing", KIND_SWITCH, 0.0, 1.0, { 0.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "ambient-occlusion", KIND_CHOICE, 0.0, 2.0, { 0.0, 0.0, 1.0, 2.0, 2.0, 2.0 } },
	{ "occlusion-radius", KIND_NUMBER, 0.01, 1000.0, { 1.5, 1.5, 1.5, 1.5, 1.5, 1.5 } },
	{ "occlusion-intensity", KIND_NUMBER, 0.0, 4.0, { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "indirect-light", KIND_NUMBER, 0.0, 4.0, { 0.0, 0.0, 0.0, 1.0, 1.0, 1.0 } },
	{ "indirect-samples", KIND_COUNT, 1.0, 8.0, { 2.0, 2.0, 2.0, 2.0, 2.0, 3.0 } },
	{ "indirect-half-resolution", KIND_SWITCH, 0.0, 1.0, { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "reflections", KIND_NUMBER, 0.0, 1.0, { 0.0, 0.0, 0.0, 1.0, 1.0, 1.0 } },
	{ "reflection-steps", KIND_COUNT, 8.0, 128.0, { 32.0, 24.0, 32.0, 32.0, 40.0, 48.0 } },
	{ "reflection-distance", KIND_NUMBER, 0.1, 10000.0, { 40.0, 40.0, 40.0, 40.0, 60.0, 80.0 } },
	{ "reflection-thickness", KIND_NUMBER, 0.001, 100.0, { 0.35, 0.35, 0.35, 0.35, 0.35, 0.35 } },
	{ "reflection-roughness", KIND_NUMBER, 0.0, 1.0, { 0.6, 0.6, 0.6, 0.6, 0.6, 0.6 } },
	{ "ray-tracing", KIND_SWITCH, 0.0, 1.0, { 0.0, 0.0, 0.0, 0.0, 1.0, 1.0 } },
	{ "ray-resolution", KIND_NUMBER, 0.25, 1.0, { 0.5, 0.5, 0.5, 0.5, 0.5, 1.0 } },
	{ "ray-roughness", KIND_NUMBER, 0.0, 1.0, { 0.6, 0.6, 0.6, 0.6, 0.6, 0.6 } },
	{ "ray-bounces", KIND_COUNT, 1.0, 4.0, { 1.0, 1.0, 1.0, 1.0, 1.0, 2.0 } },
	{ "ray-distance", KIND_NUMBER, 1.0, 100000.0, { 200.0, 200.0, 200.0, 200.0, 200.0, 200.0 } },
	{ "ray-triangles", KIND_COUNT, 1000.0, 1000000.0, { 200000.0, 200000.0, 200000.0, 200000.0, 200000.0, 200000.0 } },
	{ "ray-screen", KIND_SWITCH, 0.0, 1.0, { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "temporal-antialiasing", KIND_SWITCH, 0.0, 1.0, { 0.0, 0.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "temporal-blend", KIND_NUMBER, 0.01, 1.0, { 0.1, 0.1, 0.1, 0.1, 0.08, 0.06 } },
	{ "fxaa", KIND_SWITCH, 0.0, 1.0, { 0.0, 1.0, 0.0, 0.0, 0.0, 0.0 } },
	{ "render-scale", KIND_NUMBER, 0.25, 1.0, { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "dynamic-resolution", KIND_SWITCH, 0.0, 1.0, { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 } },
	{ "min-render-scale", KIND_NUMBER, 0.25, 1.0, { 0.5, 0.5, 0.5, 0.5, 0.6, 0.6 } },
	{ "target-frame-time", KIND_NUMBER, 1.0, 1000.0, { 16.67, 16.67, 16.67, 16.67, 16.67, 16.67 } },
	{ "motion-blur", KIND_SWITCH, 0.0, 1.0, { 1.0, 0.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "motion-blur-samples", KIND_COUNT, 4.0, 64.0, { 12.0, 8.0, 10.0, 12.0, 14.0, 16.0 } },
	{ "depth-of-field", KIND_SWITCH, 0.0, 1.0, { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "effect-quality", KIND_CHOICE, 0.0, 3.0, { 2.0, 0.0, 1.0, 2.0, 3.0, 3.0 } },
	{ "auto-exposure", KIND_SWITCH, 0.0, 1.0, { 0.0, 0.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "exposure-compensation", KIND_NUMBER, -16.0, 16.0, { 0.0, 0.0, 0.0, 0.0, 0.0, 0.7 } },
	{ "min-exposure", KIND_NUMBER, -16.0, 16.0, { -3.0, -3.0, -3.0, -3.0, -3.0, -3.0 } },
	{ "max-exposure", KIND_NUMBER, -16.0, 16.0, { 3.0, 3.0, 3.0, 3.0, 3.0, 3.0 } },
	{ "adaptation-to-light", KIND_NUMBER, 0.01, 100.0, { 3.0, 3.0, 3.0, 3.0, 3.0, 3.0 } },
	{ "adaptation-to-dark", KIND_NUMBER, 0.01, 100.0, { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "bloom", KIND_NUMBER, 0.0, 5.0, { 0.0, 0.0, 0.25, 0.3, 0.3, 0.25 } },
	{ "bloom-threshold", KIND_NUMBER, 0.0, 10.0, { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "tone-map", KIND_CHOICE, 0.0, 4.0, { 0.0, 3.0, 3.0, 3.0, 3.0, 4.0 } },
	{ "sharpen", KIND_NUMBER, 0.0, 2.0, { 0.0, 0.0, 0.15, 0.2, 0.2, 0.15 } },
	{ "glass", KIND_SWITCH, 0.0, 1.0, { 0.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "glass-layers", KIND_COUNT, 1.0, 64.0, { 8.0, 2.0, 4.0, 8.0, 12.0, 16.0 } },
	{ "wet-surfaces", KIND_SWITCH, 0.0, 1.0, { 0.0, 1.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "rain-ripples", KIND_SWITCH, 0.0, 1.0, { 0.0, 0.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "rain-beads", KIND_SWITCH, 0.0, 1.0, { 0.0, 0.0, 1.0, 1.0, 1.0, 1.0 } },
	{ "rain-amount", KIND_NUMBER, 0.0, 1.0, { 1.0, 0.4, 0.7, 1.0, 1.0, 1.0 } },
	{ "rain-cover-resolution", KIND_COUNT, 0.0, 4096.0, { 512.0, 256.0, 512.0, 512.0, 1024.0, 1024.0 } },
	{ "rain-cover-interval", KIND_COUNT, 1.0, 64.0, { 4.0, 8.0, 6.0, 4.0, 4.0, 4.0 } },
	{ "light-streaks", KIND_NUMBER, 0.0, 10.0, { 0.0, 0.0, 0.0, 0.0, 0.05, 0.05 } },
};

struct _LrgRenderQuality
{
	GObject               parent_instance;

	LrgRenderQualityLevel level;
	gdouble               own[LRG_QUALITY_N_VALUES];
	gboolean              set[LRG_QUALITY_N_VALUES];
};

G_DEFINE_FINAL_TYPE (LrgRenderQuality, lrg_render_quality, G_TYPE_OBJECT)
G_DEFINE_QUARK (lrg-render-quality-error-quark, lrg_render_quality_error)

enum
{
	PROP_0,
	PROP_LEVEL,
	PROP_VALUE,   /* PROP_VALUE + LrgQualityValue */
	N_PROPS = PROP_VALUE + LRG_QUALITY_N_VALUES
};

static GParamSpec *properties[N_PROPS];

GType
lrg_render_quality_level_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_RENDER_QUALITY_LEVEL_OFF, "LRG_RENDER_QUALITY_LEVEL_OFF", "off" },
			{ LRG_RENDER_QUALITY_LEVEL_LOW, "LRG_RENDER_QUALITY_LEVEL_LOW", "low" },
			{ LRG_RENDER_QUALITY_LEVEL_MEDIUM, "LRG_RENDER_QUALITY_LEVEL_MEDIUM", "medium" },
			{ LRG_RENDER_QUALITY_LEVEL_HIGH, "LRG_RENDER_QUALITY_LEVEL_HIGH", "high" },
			{ LRG_RENDER_QUALITY_LEVEL_ULTRA, "LRG_RENDER_QUALITY_LEVEL_ULTRA", "ultra" },
			{ LRG_RENDER_QUALITY_LEVEL_PHOTOREAL, "LRG_RENDER_QUALITY_LEVEL_PHOTOREAL", "photoreal" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static (g_intern_static_string ("LrgRenderQualityLevel"), values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

GType
lrg_ambient_occlusion_mode_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_AMBIENT_OCCLUSION_OFF, "LRG_AMBIENT_OCCLUSION_OFF", "off" },
			{ LRG_AMBIENT_OCCLUSION_SSAO, "LRG_AMBIENT_OCCLUSION_SSAO", "ssao" },
			{ LRG_AMBIENT_OCCLUSION_GROUND_TRUTH, "LRG_AMBIENT_OCCLUSION_GROUND_TRUTH", "ground-truth" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static (g_intern_static_string ("LrgAmbientOcclusionMode"), values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

/* The enumeration of a KIND_CHOICE value. */
static GType
choice_type (LrgQualityValue value)
{
	switch (value)
	{
	case LRG_QUALITY_AMBIENT_OCCLUSION: return LRG_TYPE_AMBIENT_OCCLUSION_MODE;
	case LRG_QUALITY_EFFECT_QUALITY: return LRG_TYPE_POST_QUALITY;
	case LRG_QUALITY_TONE_MAP: return LRG_TYPE_TONEMAP_OPERATOR;
	default: return G_TYPE_INVALID;
	}
}

/* ==========================================================================
 * Values
 * ========================================================================== */

gdouble
_lrg_render_quality_get (LrgRenderQuality *self,
                         LrgQualityValue   value)
{
	if (self == NULL)
		return infos[value].levels[LRG_RENDER_QUALITY_LEVEL_OFF];
	return self->set[value] ? self->own[value] : infos[value].levels[self->level];
}

gboolean
_lrg_render_quality_is_off (LrgRenderQuality *self)
{
	guint i;

	if (self == NULL)
		return TRUE;
	for (i = 0; i < LRG_QUALITY_N_VALUES; i++)
		if (_lrg_render_quality_get (self, (LrgQualityValue) i) != infos[i].levels[LRG_RENDER_QUALITY_LEVEL_OFF])
			return FALSE;
	return TRUE;
}

/* The index of a property name (dashes or underscores), or -1. */
static gint
find_value (const gchar *name)
{
	guint i;

	for (i = 0; i < LRG_QUALITY_N_VALUES; i++)
	{
		const gchar *a = infos[i].name;
		const gchar *b = name;

		while (*a != '\0' && (*a == *b || (*a == '-' && *b == '_')))
		{
			a++;
			b++;
		}
		if (*a == '\0' && *b == '\0')
			return (gint) i;
	}
	return -1;
}

/* Overrides a value; what is no number is left out. */
static void
set_value (LrgRenderQuality *self,
           LrgQualityValue   value,
           gdouble           v)
{
	gdouble before = _lrg_render_quality_get (self, value);

	if (!isfinite (v))
		return;
	v = CLAMP (v, infos[value].min, infos[value].max);
	if (infos[value].kind != KIND_NUMBER)
		v = floor (v + 0.5);
	self->own[value] = v;
	self->set[value] = TRUE;
	if (v != before)
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_VALUE + value]);
}

static void
lrg_render_quality_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgRenderQuality *self = LRG_RENDER_QUALITY (object);
	gdouble           v;

	if (prop_id == PROP_LEVEL)
	{
		g_value_set_enum (value, (gint) self->level);
		return;
	}
	if (prop_id < PROP_VALUE || prop_id >= N_PROPS)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	v = _lrg_render_quality_get (self, (LrgQualityValue) (prop_id - PROP_VALUE));
	switch (infos[prop_id - PROP_VALUE].kind)
	{
	case KIND_SWITCH:
		g_value_set_boolean (value, v != 0.0);
		break;
	case KIND_COUNT:
		g_value_set_uint (value, (guint) v);
		break;
	case KIND_CHOICE:
		g_value_set_enum (value, (gint) v);
		break;
	case KIND_NUMBER:
	default:
		g_value_set_float (value, (gfloat) v);
		break;
	}
}

static void
lrg_render_quality_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgRenderQuality *self = LRG_RENDER_QUALITY (object);
	LrgQualityValue   which;

	if (prop_id == PROP_LEVEL)
	{
		lrg_render_quality_set_level (self, (LrgRenderQualityLevel) g_value_get_enum (value));
		return;
	}
	if (prop_id < PROP_VALUE || prop_id >= N_PROPS)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	which = (LrgQualityValue) (prop_id - PROP_VALUE);
	switch (infos[which].kind)
	{
	case KIND_SWITCH:
		set_value (self, which, g_value_get_boolean (value) ? 1.0 : 0.0);
		break;
	case KIND_COUNT:
		set_value (self, which, (gdouble) g_value_get_uint (value));
		break;
	case KIND_CHOICE:
		set_value (self, which, (gdouble) g_value_get_enum (value));
		break;
	case KIND_NUMBER:
	default:
		set_value (self, which, (gdouble) g_value_get_float (value));
		break;
	}
}

static void
lrg_render_quality_class_init (LrgRenderQualityClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = (GParamFlags) (G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	guint             i;

	object_class->get_property = lrg_render_quality_get_property;
	object_class->set_property = lrg_render_quality_set_property;

	/**
	 * LrgRenderQuality:level:
	 *
	 * The preset below the overrides.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LEVEL] = g_param_spec_enum ("level", NULL, "The preset", LRG_TYPE_RENDER_QUALITY_LEVEL,
	                                            LRG_RENDER_QUALITY_LEVEL_OFF, flags);

	/**
	 * LrgRenderQuality:shadows:
	 *
	 * Whether lights cast shadows. Off wins over the renderer's flag; on, the flag
	 * decides.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:shadow-resolution:
	 *
	 * Texels along one side of a shadow cascade of the sun; 0 keeps the shadow
	 * renderer's own.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:shadow-cascades:
	 *
	 * Cascades of the sun's shadow; 0 keeps the shadow renderer's own.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:shadow-distance:
	 *
	 * How far from the eye the sun casts shadows, in world units; 0 keeps the
	 * shadow renderer's own.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:shadow-strength:
	 *
	 * How dark shadows are: 1 lets none of the light through, below 0 keeps the
	 * shadow renderer's own.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:sun-angle:
	 *
	 * The angle in degrees the sun is seen under; above 0 its shadows are sharp at
	 * the contact and widen with the distance
	 * (lrg_shadow_renderer_set_sun_softness()).
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:shadow-samples:
	 *
	 * Samples of one soft shadow lookup.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:far-shadow-interval:
	 *
	 * The frames between two drawings of the sun's third and further shadow
	 * cascades.  Shadows of moving things far away follow in these steps.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:foliage-density:
	 *
	 * How much of the grass of a landscape is drawn
	 * (#LrgLandscapeComponent).
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:foliage-distance:
	 *
	 * How far away a landscape still has grass, and trees that are meshes and
	 * not pictures, as a share of what they are made for.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:contact-shadows:
	 *
	 * Whether short shadows the shadow map misses are searched on the screen.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:contact-length:
	 *
	 * How far from the caster a contact shadow reaches, in world units.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:hdr-lighting:
	 *
	 * Whether a directional light above intensity 1 shines brighter than white, as
	 * in #LrgPathTracer, instead of being cut off.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:layered-materials:
	 *
	 * Whether clear coat, sheen, index of refraction, anisotropy and subsurface
	 * scattering of the materials are drawn (%LRG_LIGHT_SHADING_LAYERS).
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:specular-antialiasing:
	 *
	 * Whether highlights smaller than a pixel are roughened
	 * (%LRG_LIGHT_SHADING_SPECULAR_AA).
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:ambient-occlusion:
	 *
	 * How corners darken.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:occlusion-radius:
	 *
	 * How far away something still occludes and lights a point, in world units
	 * (ground truth occlusion and the bounce of light).
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:occlusion-intensity:
	 *
	 * How much darker the occlusion is than it should be; 1 is right.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:indirect-light:
	 *
	 * The strength of the light bounced once more by what is on the screen; 1 is
	 * right, 0 switches it off. Needs ground truth occlusion.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:indirect-samples:
	 *
	 * Directions searched per pixel for occlusion and bounced light.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:indirect-half-resolution:
	 *
	 * Whether occlusion and bounced light are searched at half the resolution.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:reflections:
	 *
	 * The strength of reflections of what is on the screen; probes and the
	 * environment fill in where the screen has no answer.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:reflection-steps:
	 *
	 * Steps a reflected ray is followed for.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:reflection-distance:
	 *
	 * The longest reflected ray, in world units.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:reflection-thickness:
	 *
	 * How thick what is on the screen is taken to be, in world units.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:reflection-roughness:
	 *
	 * The roughness from which on surfaces only reflect probes and the environment.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:ray-tracing:
	 *
	 * Whether reflections are found with rays through the scene, so that they show
	 * what is hidden, behind the camera or out of the picture too. Needs
	 * #LrgRenderQuality:reflections above 0.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:ray-resolution:
	 *
	 * The share of the picture's width and height reflections are searched at: 1 is
	 * a ray for every pixel, 0.5 one for every four, the frames put together.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:ray-roughness:
	 *
	 * The roughness from which on surfaces get no rays, only what is on the screen
	 * (up to #LrgRenderQuality:reflection-roughness).
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:ray-bounces:
	 *
	 * How often a ray is reflected: 2 shows mirrors in mirrors.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:ray-distance:
	 *
	 * The longest ray, and how far from the eye things are still found, in world
	 * units.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:ray-triangles:
	 *
	 * Triangles of all meshes together that rays look for; finer meshes are
	 * simplified.  Another number builds the scene again.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:ray-screen:
	 *
	 * Whether a ray that hits nothing is looked for on the screen, which has the
	 * grass, leaves and fur rays do not find.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:temporal-antialiasing:
	 *
	 * Whether edges are smoothed, and noise removed, by averaging frames.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:temporal-blend:
	 *
	 * The share of the new frame in that average.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:fxaa:
	 *
	 * Whether #LrgFxaa smooths edges while #LrgRenderQuality:temporal-antialiasing
	 * is off.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:render-scale:
	 *
	 * The size the scene is drawn at, as a share of the picture's width and height.
	 * Temporal antialiasing puts the details of several frames together again.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:dynamic-resolution:
	 *
	 * Whether the size the scene is drawn at follows the frame time, between
	 * #LrgRenderQuality:min-render-scale and #LrgRenderQuality:render-scale.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:min-render-scale:
	 *
	 * The smallest share #LrgRenderQuality:dynamic-resolution goes down to.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:target-frame-time:
	 *
	 * The frame time in milliseconds #LrgRenderQuality:dynamic-resolution keeps.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:motion-blur:
	 *
	 * Whether a camera's shutter blurs motion. The shutter angle comes from its
	 * #LrgPhysicalCamera or #LrgCameraShot; without one nothing blurs.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:motion-blur-samples:
	 *
	 * Samples along the way of a moving pixel.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:depth-of-field:
	 *
	 * Whether a camera's lens blurs what is out of focus.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:effect-quality:
	 *
	 * The tier of the depth of field and the bloom.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:auto-exposure:
	 *
	 * Whether the picture brightens and darkens to suit the scene, as an eye does.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:exposure-compensation:
	 *
	 * Stops the picture is brighter than automatic exposure (or none) makes it.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:min-exposure:
	 *
	 * The most automatic exposure darkens, in stops.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:max-exposure:
	 *
	 * The most automatic exposure brightens, in stops.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:adaptation-to-light:
	 *
	 * How fast the eye gets used to more light: the share per second is 1 - exp (-x).
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:adaptation-to-dark:
	 *
	 * How fast the eye gets used to less light.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:bloom:
	 *
	 * The strength of the glow around what is brighter than white; not used when
	 * the post stack has a bloom.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:bloom-threshold:
	 *
	 * The brightness (display encoded, after the exposure) the glow starts at.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:tone-map:
	 *
	 * The curve that brings the light into what a screen shows; not used when the
	 * post stack has a tone map.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:sharpen:
	 *
	 * How much is sharpened after temporal antialiasing.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:glass:
	 *
	 * Whether materials with a transmission (#LrgMaterial:transmission) are
	 * see-through: tinted, reflecting, bending and blurring what is behind them.
	 * Off, they are drawn as the solid surface of their base colour.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:glass-layers:
	 *
	 * How many times in a frame the picture behind glass is taken anew: once
	 * for all, then for each of the nearest pieces. Those further away show the
	 * solid things behind them, but no other glass.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:wet-surfaces:
	 *
	 * Whether surfaces get wet and puddles stand on them under an
	 * #LrgWetWeather. Needs a driver with more than 16 texture units.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:rain-ripples:
	 *
	 * Whether drops draw rings on puddles.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:rain-beads:
	 *
	 * Whether drops sit on and run down materials with #LrgMaterial:rain-drops.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:rain-amount:
	 *
	 * The share of the falling drops and splashes that is drawn.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:rain-cover-resolution:
	 *
	 * Texels along one side of the map that says what stands under a roof; 0
	 * lets it rain through everything, without splashes.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:rain-cover-interval:
	 *
	 * The frames between two drawings of that map. What moves keeps the rain off
	 * in these steps.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgRenderQuality:light-streaks:
	 *
	 * The strength of the streaks lamps leave in the lens (#LrgBloom:streaks);
	 * drawn with the bloom.
	 *
	 * Since: 0.34
	 */

	for (i = 0; i < LRG_QUALITY_N_VALUES; i++)
	{
		const ValueInfo *info = &infos[i];
		const gdouble    def = info->levels[LRG_RENDER_QUALITY_LEVEL_OFF];
		GParamSpec      *spec;

		switch (info->kind)
		{
		case KIND_SWITCH:
			spec = g_param_spec_boolean (info->name, NULL, NULL, def != 0.0, flags);
			break;
		case KIND_COUNT:
			spec = g_param_spec_uint (info->name, NULL, NULL, (guint) info->min, (guint) info->max, (guint) def, flags);
			break;
		case KIND_CHOICE:
			spec = g_param_spec_enum (info->name, NULL, NULL, choice_type ((LrgQualityValue) i), (gint) def, flags);
			break;
		case KIND_NUMBER:
		default:
			spec = g_param_spec_float (info->name, NULL, NULL, (gfloat) info->min, (gfloat) info->max, (gfloat) def, flags);
			break;
		}
		properties[PROP_VALUE + i] = spec;
	}
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_render_quality_init (LrgRenderQuality *self)
{
	(void) self;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgRenderQuality *
lrg_render_quality_new (LrgRenderQualityLevel level)
{
	g_return_val_if_fail ((guint) level < N_LEVELS, NULL);

	return (LrgRenderQuality *) g_object_new (LRG_TYPE_RENDER_QUALITY, "level", level, NULL);
}

LrgRenderQuality *
lrg_render_quality_new_from_settings (LrgGraphicsSettings *settings)
{
	LrgRenderQualityLevel level = LRG_RENDER_QUALITY_LEVEL_HIGH;
	LrgRenderQuality     *self;
	gboolean              custom;
	gint                  shadows;

	g_return_val_if_fail (LRG_IS_GRAPHICS_SETTINGS (settings), NULL);

	custom = lrg_graphics_settings_get_quality_preset (settings) == LRG_QUALITY_CUSTOM;

	switch (lrg_graphics_settings_get_quality_preset (settings))
	{
	case LRG_QUALITY_LOW:
		level = LRG_RENDER_QUALITY_LEVEL_LOW;
		break;
	case LRG_QUALITY_MEDIUM:
		level = LRG_RENDER_QUALITY_LEVEL_MEDIUM;
		break;
	case LRG_QUALITY_ULTRA:
		level = LRG_RENDER_QUALITY_LEVEL_ULTRA;
		break;
	case LRG_QUALITY_HIGH:
	case LRG_QUALITY_CUSTOM:
	default:
		break;
	}
	shadows = CLAMP (lrg_graphics_settings_get_shadow_quality (settings), 0, 3);
	if (custom)
	{
		/* one switch thrown in a preset makes it a custom one: the texture
		 * quality still tells which it was, so that a slow machine does not
		 * get the high level for switching something off */
		level = (LrgRenderQualityLevel) (LRG_RENDER_QUALITY_LEVEL_LOW +
		                                 CLAMP (lrg_graphics_settings_get_texture_quality (settings), 0, 3));
	}
	self = lrg_render_quality_new (level);

	/* motion blur is a matter of comfort: the player's word is final, and no
	 * shadows are no shadows */
	set_value (self, LRG_QUALITY_MOTION_BLUR, lrg_graphics_settings_get_motion_blur_enabled (settings) ? 1.0 : 0.0);
	if (shadows == 0)
		set_value (self, LRG_QUALITY_SHADOWS, 0.0);
	if (!custom)
		return self;

	if (shadows != 0 && LRG_RENDER_QUALITY_LEVEL_LOW + shadows != (gint) level)
	{
		static const LrgQualityValue values[] = {
			LRG_QUALITY_SHADOW_RESOLUTION, LRG_QUALITY_SHADOW_CASCADES, LRG_QUALITY_SUN_ANGLE, LRG_QUALITY_SHADOW_SAMPLES
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS (values); i++)
			set_value (self, values[i], infos[values[i]].levels[LRG_RENDER_QUALITY_LEVEL_LOW + shadows]);
	}
	if (!lrg_graphics_settings_get_bloom_enabled (settings))
		set_value (self, LRG_QUALITY_BLOOM, 0.0);
	else if (_lrg_render_quality_get (self, LRG_QUALITY_BLOOM) == 0.0)
		set_value (self, LRG_QUALITY_BLOOM, infos[LRG_QUALITY_BLOOM].levels[LRG_RENDER_QUALITY_LEVEL_MEDIUM]);
	if (!lrg_graphics_settings_get_ambient_occlusion_enabled (settings))
		set_value (self, LRG_QUALITY_AMBIENT_OCCLUSION, LRG_AMBIENT_OCCLUSION_OFF);
	else if (_lrg_render_quality_get (self, LRG_QUALITY_AMBIENT_OCCLUSION) == LRG_AMBIENT_OCCLUSION_OFF)
		set_value (self, LRG_QUALITY_AMBIENT_OCCLUSION, LRG_AMBIENT_OCCLUSION_SSAO);
	if (lrg_graphics_settings_get_anti_aliasing (settings) == LRG_AA_NONE)
	{
		set_value (self, LRG_QUALITY_TEMPORAL_ANTIALIASING, 0.0);
		set_value (self, LRG_QUALITY_FXAA, 0.0);
	}
	return self;
}

LrgRenderQuality *
lrg_render_quality_copy (LrgRenderQuality *self)
{
	LrgRenderQuality *copy;

	g_return_val_if_fail (LRG_IS_RENDER_QUALITY (self), NULL);

	copy = lrg_render_quality_new (self->level);
	memcpy (copy->own, self->own, sizeof copy->own);
	memcpy (copy->set, self->set, sizeof copy->set);
	return copy;
}

LrgRenderQualityLevel
lrg_render_quality_get_level (LrgRenderQuality *self)
{
	g_return_val_if_fail (LRG_IS_RENDER_QUALITY (self), LRG_RENDER_QUALITY_LEVEL_OFF);

	return self->level;
}

void
lrg_render_quality_set_level (LrgRenderQuality      *self,
                              LrgRenderQualityLevel  level)
{
	LrgRenderQualityLevel old;
	guint                 i;

	g_return_if_fail (LRG_IS_RENDER_QUALITY (self));
	g_return_if_fail ((guint) level < N_LEVELS);

	if (self->level == level)
		return;
	old = self->level;
	self->level = level;
	g_object_freeze_notify (G_OBJECT (self));
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_LEVEL]);
	for (i = 0; i < LRG_QUALITY_N_VALUES; i++)
		if (!self->set[i] && infos[i].levels[old] != infos[i].levels[level])
			g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_VALUE + i]);
	g_object_thaw_notify (G_OBJECT (self));
}

gboolean
lrg_render_quality_is_overridden (LrgRenderQuality *self,
                                  const gchar      *name)
{
	gint i;

	g_return_val_if_fail (LRG_IS_RENDER_QUALITY (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);

	i = find_value (name);
	return i >= 0 && self->set[i];
}

gboolean
lrg_render_quality_revert (LrgRenderQuality *self,
                           const gchar      *name)
{
	gint     which = -1;
	gboolean any = FALSE;
	guint    i;

	g_return_val_if_fail (LRG_IS_RENDER_QUALITY (self), FALSE);

	if (name != NULL)
	{
		which = find_value (name);
		if (which < 0)
			return FALSE;
	}
	for (i = 0; i < LRG_QUALITY_N_VALUES; i++)
	{
		if (!self->set[i] || (which >= 0 && (guint) which != i))
			continue;
		self->set[i] = FALSE;
		any = TRUE;
		if (self->own[i] != infos[i].levels[self->level])
			g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_VALUE + i]);
	}
	return any;
}

gchar **
lrg_render_quality_list_overrides (LrgRenderQuality *self)
{
	GPtrArray *names;
	guint      i;

	g_return_val_if_fail (LRG_IS_RENDER_QUALITY (self), NULL);

	names = g_ptr_array_new ();
	for (i = 0; i < LRG_QUALITY_N_VALUES; i++)
		if (self->set[i])
			g_ptr_array_add (names, g_strdup (infos[i].name));
	g_ptr_array_add (names, NULL);
	return (gchar **) g_ptr_array_free (names, FALSE);
}

/* ==========================================================================
 * YAML
 * ========================================================================== */

/* A nick of @type with either kind of dash. */
static gboolean
parse_nick (GType        type,
            const gchar *text,
            gint        *out)
{
	g_autofree gchar *nick = g_strdelimit (g_ascii_strdown (text, -1), "_ ", '-');
	GEnumClass       *klass = g_type_class_ref (type);
	GEnumValue       *v = g_enum_get_value_by_nick (klass, nick);

	if (v != NULL)
		*out = v->value;
	g_type_class_unref (klass);
	return v != NULL;
}

static gboolean
parse_value (LrgQualityValue  value,
             YamlNode        *node,
             gdouble         *out)
{
	const gchar *text;
	gchar       *end = NULL;
	gint         choice = 0;

	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SCALAR)
		return FALSE;
	text = yaml_node_get_scalar (node);
	if (text == NULL)
		return FALSE;
	if (infos[value].kind == KIND_CHOICE)
	{
		if (!parse_nick (choice_type (value), text, &choice))
			return FALSE;
		*out = choice;
		return TRUE;
	}
	if (infos[value].kind == KIND_SWITCH)
	{
		static const gchar *const on[] = { "true", "yes", "on", "1", NULL };
		static const gchar *const off[] = { "false", "no", "off", "0", NULL };
		g_autofree gchar         *low = g_ascii_strdown (text, -1);

		if (!g_strv_contains (on, low) && !g_strv_contains (off, low))
			return FALSE;
		*out = g_strv_contains (on, low) ? 1.0 : 0.0;
		return TRUE;
	}
	*out = g_ascii_strtod (text, &end);
	return end != text && *end == '\0' && isfinite (*out);
}

LrgRenderQuality *
_lrg_render_quality_from_node (YamlNode  *node,
                               GError   **error)
{
	g_autoptr(LrgRenderQuality) self = lrg_render_quality_new (LRG_RENDER_QUALITY_LEVEL_OFF);
	YamlMapping                *map;
	const gchar                *level = NULL;
	gint                        parsed = 0;
	guint                       i;

	if (node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SCALAR)
	{
		level = yaml_node_get_scalar (node);
		map = NULL;
	}
	else if (node != NULL && yaml_node_get_node_type (node) == YAML_NODE_MAPPING)
	{
		YamlNode *l;

		map = yaml_node_get_mapping (node);
		l = yaml_mapping_get_member (map, "level");
		if (l != NULL && yaml_node_get_node_type (l) == YAML_NODE_SCALAR)
			level = yaml_node_get_scalar (l);
		else if (l != NULL)
			level = "";
	}
	else
	{
		g_set_error_literal (error, LRG_RENDER_QUALITY_ERROR, LRG_RENDER_QUALITY_ERROR_INVALID,
		                     "A render quality is a level's name or a mapping");
		return NULL;
	}
	if (level != NULL)
	{
		if (!parse_nick (LRG_TYPE_RENDER_QUALITY_LEVEL, level, &parsed))
		{
			g_set_error (error, LRG_RENDER_QUALITY_ERROR, LRG_RENDER_QUALITY_ERROR_INVALID,
			             "Unknown render quality '%s' (off, low, medium, high, ultra, photoreal)", level);
			return NULL;
		}
		self->level = (LrgRenderQualityLevel) parsed;
	}
	for (i = 0; map != NULL && i < yaml_mapping_get_size (map); i++)
	{
		const gchar *key = yaml_mapping_get_key (map, i);
		gdouble      v = 0.0;
		gint         which;

		if (g_strcmp0 (key, "level") == 0)
			continue;
		which = key != NULL ? find_value (key) : -1;
		if (which < 0)
		{
			g_set_error (error, LRG_RENDER_QUALITY_ERROR, LRG_RENDER_QUALITY_ERROR_INVALID,
			             "Unknown render quality setting '%s'", key != NULL ? key : "");
			return NULL;
		}
		if (!parse_value ((LrgQualityValue) which, yaml_mapping_get_value (map, i), &v))
		{
			g_set_error (error, LRG_RENDER_QUALITY_ERROR, LRG_RENDER_QUALITY_ERROR_INVALID,
			             "Render quality setting '%s' has a value it cannot take", key);
			return NULL;
		}
		set_value (self, (LrgQualityValue) which, v);
	}
	return g_steal_pointer (&self);
}

YamlNode *
_lrg_render_quality_to_node (LrgRenderQuality *self)
{
	g_autoptr(YamlMapping) map = yaml_mapping_new ();
	GEnumClass            *klass = g_type_class_ref (LRG_TYPE_RENDER_QUALITY_LEVEL);
	const gchar           *level = g_enum_get_value (klass, (gint) self->level)->value_nick;
	gboolean               any = FALSE;
	guint                  i;

	yaml_mapping_set_string_member (map, "level", level);
	for (i = 0; i < LRG_QUALITY_N_VALUES; i++)
	{
		g_autofree gchar *key = NULL;

		if (!self->set[i])
			continue;
		any = TRUE;
		key = g_strdelimit (g_strdup (infos[i].name), "-", '_');
		if (infos[i].kind == KIND_SWITCH)
			yaml_mapping_set_boolean_member (map, key, self->own[i] != 0.0);
		else if (infos[i].kind == KIND_COUNT)
			yaml_mapping_set_int_member (map, key, (gint64) self->own[i]);
		else if (infos[i].kind == KIND_CHOICE)
		{
			GEnumClass *choices = g_type_class_ref (choice_type ((LrgQualityValue) i));

			yaml_mapping_set_string_member (map, key, g_enum_get_value (choices, (gint) self->own[i])->value_nick);
			g_type_class_unref (choices);
		}
		else
			yaml_mapping_set_double_member (map, key, self->own[i]);
	}
	g_type_class_unref (klass);
	return any ? yaml_node_new_mapping (map) : yaml_node_new_string (level);
}

LrgRenderQuality *
lrg_render_quality_new_from_data (const gchar  *data,
                                  gssize        length,
                                  GError      **error)
{
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError)     local = NULL;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	parser = yaml_parser_new ();
	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_RENDER_QUALITY_ERROR, LRG_RENDER_QUALITY_ERROR_PARSE, "%s", local->message);
		return NULL;
	}
	return _lrg_render_quality_from_node (yaml_parser_get_root (parser), error);
}

LrgRenderQuality *
lrg_render_quality_new_from_file (const gchar  *path,
                                  GError      **error)
{
	g_autofree gchar *text = NULL;
	g_autoptr(GError) local = NULL;
	gsize             length = 0;
	LrgRenderQuality *self;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &text, &length, &local))
	{
		g_set_error (error, LRG_RENDER_QUALITY_ERROR, LRG_RENDER_QUALITY_ERROR_IO, "%s", local->message);
		return NULL;
	}
	self = lrg_render_quality_new_from_data (text, (gssize) length, error);
	if (self == NULL)
		g_prefix_error (error, "%s: ", path);
	return self;
}

gchar *
lrg_render_quality_save_to_data (LrgRenderQuality *self)
{
	g_autoptr(YamlNode)      node = NULL;
	g_autoptr(YamlDocument)  doc = NULL;
	g_autoptr(YamlGenerator) gen = NULL;

	g_return_val_if_fail (LRG_IS_RENDER_QUALITY (self), NULL);

	node = _lrg_render_quality_to_node (self);
	doc = yaml_document_new_with_root (node);
	gen = yaml_generator_new ();
	yaml_generator_set_document (gen, doc);
	return yaml_generator_to_data (gen, NULL, NULL);
}

gboolean
lrg_render_quality_save_to_file (LrgRenderQuality  *self,
                                 const gchar       *path,
                                 GError           **error)
{
	g_autofree gchar *text = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail (LRG_IS_RENDER_QUALITY (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	text = lrg_render_quality_save_to_data (self);
	if (text == NULL || !g_file_set_contents (path, text, -1, &local))
	{
		g_set_error (error, LRG_RENDER_QUALITY_ERROR, LRG_RENDER_QUALITY_ERROR_IO, "%s",
		             local != NULL ? local->message : "cannot write YAML");
		return FALSE;
	}
	return TRUE;
}
