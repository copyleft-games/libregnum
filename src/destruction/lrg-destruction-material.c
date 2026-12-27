/* lrg-destruction-material.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructionMaterial: the physical, fracture, deformation, debris and
 * feedback settings of a destructible, the built-in presets and the
 * `.rdmat` YAML reader and writer.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <yaml-glib.h>

#include "lrg-destruction-material.h"
#include "lrg-destruction-private.h"
#include "../voxel/lrg-voxel-types.h"
#include "../voxel/lrg-voxel-yaml-private.h"

/* every field, kept as a plain struct so copy/equal/presets are simple */
typedef struct
{
	gdouble             density;
	gdouble             tensile;
	gdouble             compressive;
	gdouble             shear;
	gdouble             toughness;
	gdouble             hardness;
	gdouble             blast_resistance;
	LrgFracturePattern  pattern;
	gdouble             chunk_size;
	guint               hierarchy_depth;
	gdouble             grain[3];
	gboolean            deformable;
	gdouble             yield_strength;
	gdouble             max_deformation;
	gdouble             multipliers[LRG_DAMAGE_TYPE_COUNT];
	guint8              debris_color[4];
	guint8              dust_color[4];
	LrgDestructionSound sound;
	gdouble             debris_lifetime;
	gdouble             min_debris_volume;
	gboolean            leaves_cracks;
	gdouble             friction;
	gdouble             restitution;
} MaterialFields;

struct _LrgDestructionMaterial
{
	GObject        parent_instance;

	gchar         *name;
	MaterialFields f;
};

G_DEFINE_FINAL_TYPE (LrgDestructionMaterial, lrg_destruction_material, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_NAME,
	PROP_DENSITY,
	PROP_TENSILE_STRENGTH,
	PROP_COMPRESSIVE_STRENGTH,
	PROP_SHEAR_STRENGTH,
	PROP_TOUGHNESS,
	PROP_HARDNESS,
	PROP_BLAST_RESISTANCE,
	PROP_PATTERN,
	PROP_CHUNK_SIZE,
	PROP_HIERARCHY_DEPTH,
	PROP_DEFORMABLE,
	PROP_YIELD_STRENGTH,
	PROP_MAX_DEFORMATION,
	PROP_SOUND,
	PROP_DEBRIS_LIFETIME,
	PROP_MIN_DEBRIS_VOLUME,
	PROP_LEAVES_CRACKS,
	PROP_FRICTION,
	PROP_RESTITUTION,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* the largest value any strength / energy property accepts */
#define BIG (1.0e15)

/* ==========================================================================
 * Defaults and presets
 * ========================================================================== */

/* fields_default:
 * Generic stone, the documented defaults of lrg_destruction_material_new(). */
static void
fields_default (MaterialFields *f)
{
	guint i;

	memset (f, 0, sizeof (*f));
	f->density = 2400.0;
	f->tensile = 2.0e6;
	f->compressive = 30.0e6;
	f->shear = 4.0e6;
	f->toughness = 200.0e3;
	f->hardness = 50.0;
	f->blast_resistance = 1.0;
	f->pattern = LRG_FRACTURE_PATTERN_VORONOI;
	f->chunk_size = 0.25;
	f->hierarchy_depth = 0;
	f->grain[0] = 0.0;
	f->grain[1] = 1.0;
	f->grain[2] = 0.0;
	f->deformable = FALSE;
	f->yield_strength = 250.0e6;
	f->max_deformation = 0.1;
	for (i = 0; i < LRG_DAMAGE_TYPE_COUNT; i++)
		f->multipliers[i] = 1.0;
	f->debris_color[0] = 140; f->debris_color[1] = 138; f->debris_color[2] = 132; f->debris_color[3] = 255;
	f->dust_color[0] = 170; f->dust_color[1] = 166; f->dust_color[2] = 158; f->dust_color[3] = 150;
	f->sound = LRG_DESTRUCTION_SOUND_STONE;
	f->debris_lifetime = 20.0;
	f->min_debris_volume = 1.0e-4;
	f->leaves_cracks = TRUE;
	f->friction = 0.7;
	f->restitution = 0.1;
}

/* one preset row: everything that differs from the defaults is listed */
typedef struct
{
	const gchar        *name;
	gdouble             density;
	gdouble             tensile;
	gdouble             compressive;
	gdouble             shear;
	gdouble             toughness;
	gdouble             hardness;
	gdouble             blast_resistance;
	LrgFracturePattern  pattern;
	gdouble             chunk_size;
	guint               depth;
	gboolean            deformable;
	gdouble             yield_strength;
	gdouble             max_deformation;
	/* blunt, pierce, blast, cut, thermal, crush */
	gdouble             mult[LRG_DAMAGE_TYPE_ELECTRIC];
	guint32             debris_rgba;
	guint32             dust_rgba;
	LrgDestructionSound sound;
	gdouble             lifetime;
	gdouble             min_volume;
	gboolean            cracks;
	gdouble             friction;
	gdouble             restitution;
} Preset;

static const Preset presets[] = {
	{ "concrete", 2400.0, 3.0e6, 40.0e6, 6.0e6, 300.0e3, 200.0, 0.8,
	  LRG_FRACTURE_PATTERN_VORONOI, 0.3, 1, FALSE, 0.0, 0.0,
	  { 1.0, 0.3, 1.0, 0.4, 0.1, 1.0 }, 0x96968fffu, 0xb4afa5a0u,
	  LRG_DESTRUCTION_SOUND_STONE, 20.0, 2.0e-4, TRUE, 0.8, 0.05 },
	{ "brick", 1900.0, 1.5e6, 20.0e6, 3.0e6, 150.0e3, 100.0, 0.6,
	  LRG_FRACTURE_PATTERN_BRICK, 0.22, 1, FALSE, 0.0, 0.0,
	  { 1.0, 0.4, 1.0, 0.5, 0.1, 1.0 }, 0xa04b37ffu, 0xbe8c78a0u,
	  LRG_DESTRUCTION_SOUND_STONE, 20.0, 2.0e-4, TRUE, 0.8, 0.05 },
	{ "stone", 2600.0, 5.0e6, 100.0e6, 10.0e6, 500.0e3, 400.0, 1.0,
	  LRG_FRACTURE_PATTERN_VORONOI, 0.35, 1, FALSE, 0.0, 0.0,
	  { 1.0, 0.2, 1.0, 0.3, 0.05, 1.0 }, 0x8c8a84ffu, 0xa8a49ca0u,
	  LRG_DESTRUCTION_SOUND_STONE, 25.0, 3.0e-4, TRUE, 0.8, 0.05 },
	{ "wood", 600.0, 40.0e6, 30.0e6, 6.0e6, 80.0e3, 30.0, 0.3,
	  LRG_FRACTURE_PATTERN_SPLINTER, 0.15, 1, FALSE, 0.0, 0.0,
	  { 1.0, 0.6, 1.0, 1.5, 2.0, 1.0 }, 0x8c643cffu, 0xaa8c6490u,
	  LRG_DESTRUCTION_SOUND_WOOD, 15.0, 5.0e-5, TRUE, 0.6, 0.15 },
	{ "glass", 2500.0, 30.0e6, 300.0e6, 20.0e6, 5.0e3, 2.0, 0.05,
	  LRG_FRACTURE_PATTERN_RADIAL, 0.1, 2, FALSE, 0.0, 0.0,
	  { 2.0, 1.5, 1.5, 1.0, 0.2, 2.0 }, 0xc8e1eba0u, 0xe6f0f55au,
	  LRG_DESTRUCTION_SOUND_GLASS, 8.0, 2.0e-5, TRUE, 0.4, 0.2 },
	{ "metal", 7850.0, 400.0e6, 400.0e6, 250.0e6, 5.0e6, 2000.0, 3.0,
	  LRG_FRACTURE_PATTERN_SLICE, 0.3, 0, TRUE, 250.0e6, 0.25,
	  { 1.0, 0.5, 1.0, 0.5, 0.3, 1.0 }, 0x6e737affu, 0x8c8c8c60u,
	  LRG_DESTRUCTION_SOUND_METAL, 30.0, 1.0e-4, FALSE, 0.5, 0.2 },
	{ "ice", 917.0, 1.0e6, 5.0e6, 1.0e6, 20.0e3, 10.0, 0.2,
	  LRG_FRACTURE_PATTERN_VORONOI, 0.2, 1, FALSE, 0.0, 0.0,
	  { 1.5, 1.0, 1.0, 1.0, 4.0, 1.5 }, 0xbedcf0c8u, 0xe6f0fa70u,
	  LRG_DESTRUCTION_SOUND_GLASS, 10.0, 5.0e-5, TRUE, 0.05, 0.1 },
	{ "dirt", 1600.0, 0.05e6, 0.5e6, 0.05e6, 30.0e3, 5.0, 0.25,
	  LRG_FRACTURE_PATTERN_VORONOI, 0.3, 0, FALSE, 0.0, 0.0,
	  { 1.0, 0.5, 1.5, 0.8, 0.1, 1.0 }, 0x6e5037ffu, 0x8c6e50b0u,
	  LRG_DESTRUCTION_SOUND_DIRT, 10.0, 1.0e-3, FALSE, 0.9, 0.0 },
	{ "plaster", 1100.0, 0.5e6, 5.0e6, 0.8e6, 30.0e3, 15.0, 0.15,
	  LRG_FRACTURE_PATTERN_VORONOI, 0.2, 1, FALSE, 0.0, 0.0,
	  { 1.0, 0.8, 1.0, 0.8, 0.3, 1.0 }, 0xe6e1d7ffu, 0xf0ebe1b0u,
	  LRG_DESTRUCTION_SOUND_STONE, 15.0, 1.0e-4, TRUE, 0.7, 0.05 },
};

static const gchar *const preset_names[] = {
	"concrete", "brick", "stone", "wood", "glass", "metal", "ice", "dirt", "plaster", NULL
};

/* rgba_from_u32:
 * Splits 0xRRGGBBAA into bytes. */
static void
rgba_from_u32 (guint32  v,
               guint8  *out)
{
	out[0] = (guint8) ((v >> 24) & 0xff);
	out[1] = (guint8) ((v >> 16) & 0xff);
	out[2] = (guint8) ((v >> 8) & 0xff);
	out[3] = (guint8) (v & 0xff);
}

/* find_preset:
 * The preset row of @name, or NULL. */
static const Preset *
find_preset (const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (presets); i++)
	{
		if (g_strcmp0 (presets[i].name, name) == 0)
			return &presets[i];
	}
	return NULL;
}

/* fields_from_preset:
 * Defaults, then the preset's row on top. */
static void
fields_from_preset (MaterialFields *f,
                    const Preset   *p)
{
	guint i;

	fields_default (f);
	f->density = p->density;
	f->tensile = p->tensile;
	f->compressive = p->compressive;
	f->shear = p->shear;
	f->toughness = p->toughness;
	f->hardness = p->hardness;
	f->blast_resistance = p->blast_resistance;
	f->pattern = p->pattern;
	f->chunk_size = p->chunk_size;
	f->hierarchy_depth = p->depth;
	f->deformable = p->deformable;
	if (p->deformable)
	{
		f->yield_strength = p->yield_strength;
		f->max_deformation = p->max_deformation;
	}
	/* current counts as it is given: 1, from the defaults */
	for (i = 0; i < G_N_ELEMENTS (p->mult); i++)
		f->multipliers[i] = p->mult[i];
	rgba_from_u32 (p->debris_rgba, f->debris_color);
	rgba_from_u32 (p->dust_rgba, f->dust_color);
	f->sound = p->sound;
	f->debris_lifetime = p->lifetime;
	f->min_debris_volume = p->min_volume;
	f->leaves_cracks = p->cracks;
	f->friction = p->friction;
	f->restitution = p->restitution;
	/* wood splinters along its length, which is Y for posts and beams */
	f->grain[0] = 0.0;
	f->grain[1] = 1.0;
	f->grain[2] = 0.0;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_destruction_material_finalize (GObject *object)
{
	LrgDestructionMaterial *self = LRG_DESTRUCTION_MATERIAL (object);

	g_clear_pointer (&self->name, g_free);
	G_OBJECT_CLASS (lrg_destruction_material_parent_class)->finalize (object);
}

static void
lrg_destruction_material_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgDestructionMaterial *self = LRG_DESTRUCTION_MATERIAL (object);

	switch (prop_id)
	{
	case PROP_NAME:                 g_value_set_string (value, self->name); break;
	case PROP_DENSITY:              g_value_set_double (value, self->f.density); break;
	case PROP_TENSILE_STRENGTH:     g_value_set_double (value, self->f.tensile); break;
	case PROP_COMPRESSIVE_STRENGTH: g_value_set_double (value, self->f.compressive); break;
	case PROP_SHEAR_STRENGTH:       g_value_set_double (value, self->f.shear); break;
	case PROP_TOUGHNESS:            g_value_set_double (value, self->f.toughness); break;
	case PROP_HARDNESS:             g_value_set_double (value, self->f.hardness); break;
	case PROP_BLAST_RESISTANCE:     g_value_set_double (value, self->f.blast_resistance); break;
	case PROP_PATTERN:              g_value_set_enum (value, self->f.pattern); break;
	case PROP_CHUNK_SIZE:           g_value_set_double (value, self->f.chunk_size); break;
	case PROP_HIERARCHY_DEPTH:      g_value_set_uint (value, self->f.hierarchy_depth); break;
	case PROP_DEFORMABLE:           g_value_set_boolean (value, self->f.deformable); break;
	case PROP_YIELD_STRENGTH:       g_value_set_double (value, self->f.yield_strength); break;
	case PROP_MAX_DEFORMATION:      g_value_set_double (value, self->f.max_deformation); break;
	case PROP_SOUND:                g_value_set_enum (value, self->f.sound); break;
	case PROP_DEBRIS_LIFETIME:      g_value_set_double (value, self->f.debris_lifetime); break;
	case PROP_MIN_DEBRIS_VOLUME:    g_value_set_double (value, self->f.min_debris_volume); break;
	case PROP_LEAVES_CRACKS:        g_value_set_boolean (value, self->f.leaves_cracks); break;
	case PROP_FRICTION:             g_value_set_double (value, self->f.friction); break;
	case PROP_RESTITUTION:          g_value_set_double (value, self->f.restitution); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destruction_material_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgDestructionMaterial *self = LRG_DESTRUCTION_MATERIAL (object);

	switch (prop_id)
	{
	case PROP_NAME:
		{
			const gchar *n = g_value_get_string (value);

			/* an empty or missing name keeps the old one */
			if (n != NULL && *n != '\0')
			{
				g_free (self->name);
				self->name = g_strdup (n);
			}
		}
		break;
	case PROP_DENSITY:              self->f.density = g_value_get_double (value); break;
	case PROP_TENSILE_STRENGTH:     self->f.tensile = g_value_get_double (value); break;
	case PROP_COMPRESSIVE_STRENGTH: self->f.compressive = g_value_get_double (value); break;
	case PROP_SHEAR_STRENGTH:       self->f.shear = g_value_get_double (value); break;
	case PROP_TOUGHNESS:            self->f.toughness = g_value_get_double (value); break;
	case PROP_HARDNESS:             self->f.hardness = g_value_get_double (value); break;
	case PROP_BLAST_RESISTANCE:     self->f.blast_resistance = g_value_get_double (value); break;
	case PROP_PATTERN:              self->f.pattern = g_value_get_enum (value); break;
	case PROP_CHUNK_SIZE:           self->f.chunk_size = g_value_get_double (value); break;
	case PROP_HIERARCHY_DEPTH:      self->f.hierarchy_depth = g_value_get_uint (value); break;
	case PROP_DEFORMABLE:           self->f.deformable = g_value_get_boolean (value); break;
	case PROP_YIELD_STRENGTH:       self->f.yield_strength = g_value_get_double (value); break;
	case PROP_MAX_DEFORMATION:      self->f.max_deformation = g_value_get_double (value); break;
	case PROP_SOUND:                self->f.sound = g_value_get_enum (value); break;
	case PROP_DEBRIS_LIFETIME:      self->f.debris_lifetime = g_value_get_double (value); break;
	case PROP_MIN_DEBRIS_VOLUME:    self->f.min_debris_volume = g_value_get_double (value); break;
	case PROP_LEAVES_CRACKS:        self->f.leaves_cracks = g_value_get_boolean (value); break;
	case PROP_FRICTION:             self->f.friction = g_value_get_double (value); break;
	case PROP_RESTITUTION:          self->f.restitution = g_value_get_double (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

/* double_pspec:
 * A double property in [@min, @max] with the stone default. */
static GParamSpec *
double_pspec (const gchar *name,
              const gchar *nick,
              const gchar *blurb,
              gdouble      min,
              gdouble      max,
              gdouble      def)
{
	return g_param_spec_double (name, nick, blurb, min, max, def,
	                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
}

static void
lrg_destruction_material_class_init (LrgDestructionMaterialClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_destruction_material_finalize;
	object_class->get_property = lrg_destruction_material_get_property;
	object_class->set_property = lrg_destruction_material_set_property;

	/**
	 * LrgDestructionMaterial:name:
	 *
	 * The material's name (shown in tools, written to `.rdmat`). Setting
	 * an empty name is ignored.
	 *
	 * Since: 0.16
	 */
	properties[PROP_NAME] =
		g_param_spec_string ("name", "Name", "Material name", "material",
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionMaterial:density:
	 *
	 * Density in kg/m³ (2D: kg/m²). Sets the mass of pieces and the
	 * gravity load the stress solver carries.
	 *
	 * Since: 0.16
	 */
	properties[PROP_DENSITY] =
		double_pspec ("density", "Density", "kg per cubic metre", 1.0, 100000.0, 2400.0);

	/**
	 * LrgDestructionMaterial:tensile-strength:
	 *
	 * Stress in Pa a bond survives when pulled apart.
	 *
	 * Since: 0.16
	 */
	properties[PROP_TENSILE_STRENGTH] =
		double_pspec ("tensile-strength", "Tensile strength", "Pa", 0.0, BIG, 2.0e6);

	/**
	 * LrgDestructionMaterial:compressive-strength:
	 *
	 * Stress in Pa a bond survives when pushed together.
	 *
	 * Since: 0.16
	 */
	properties[PROP_COMPRESSIVE_STRENGTH] =
		double_pspec ("compressive-strength", "Compressive strength", "Pa", 0.0, BIG, 30.0e6);

	/**
	 * LrgDestructionMaterial:shear-strength:
	 *
	 * Stress in Pa a bond survives sideways.
	 *
	 * Since: 0.16
	 */
	properties[PROP_SHEAR_STRENGTH] =
		double_pspec ("shear-strength", "Shear strength", "Pa", 0.0, BIG, 4.0e6);

	/**
	 * LrgDestructionMaterial:toughness:
	 *
	 * Energy in J/m³ (2D: J/m²) needed to break a volume off; a piece's
	 * health is toughness times its volume.
	 *
	 * Since: 0.16
	 */
	properties[PROP_TOUGHNESS] =
		double_pspec ("toughness", "Toughness", "J per cubic metre", 0.0, BIG, 200.0e3);

	/**
	 * LrgDestructionMaterial:hardness:
	 *
	 * Energy in J an event must exceed (after its multiplier) to do
	 * anything.
	 *
	 * Since: 0.16
	 */
	properties[PROP_HARDNESS] =
		double_pspec ("hardness", "Hardness", "J", 0.0, BIG, 50.0);

	/**
	 * LrgDestructionMaterial:blast-resistance:
	 *
	 * Blast energy one metre of material absorbs, as a fraction of its
	 * toughness, for ray-propagated explosions.
	 *
	 * Since: 0.16
	 */
	properties[PROP_BLAST_RESISTANCE] =
		double_pspec ("blast-resistance", "Blast resistance", "Absorption factor", 0.0, 1000.0, 1.0);

	/**
	 * LrgDestructionMaterial:pattern:
	 *
	 * How the material fractures.
	 *
	 * Since: 0.16
	 */
	properties[PROP_PATTERN] =
		g_param_spec_enum ("pattern", "Pattern", "Fracture pattern",
		                   LRG_TYPE_FRACTURE_PATTERN, LRG_FRACTURE_PATTERN_VORONOI,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionMaterial:chunk-size:
	 *
	 * Typical edge length in m of a first-level chunk.
	 *
	 * Since: 0.16
	 */
	properties[PROP_CHUNK_SIZE] =
		double_pspec ("chunk-size", "Chunk size", "m", 0.001, 1000.0, 0.25);

	/**
	 * LrgDestructionMaterial:hierarchy-depth:
	 *
	 * How many times a chunk may fracture again.
	 *
	 * Since: 0.16
	 */
	properties[PROP_HIERARCHY_DEPTH] =
		g_param_spec_uint ("hierarchy-depth", "Hierarchy depth", "Re-fracture levels", 0, 4, 0,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionMaterial:deformable:
	 *
	 * Whether hits dent the material before they break it.
	 *
	 * Since: 0.16
	 */
	properties[PROP_DEFORMABLE] =
		g_param_spec_boolean ("deformable", "Deformable", "Dents before breaking", FALSE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionMaterial:yield-strength:
	 *
	 * Stress in Pa past which a deformable material dents permanently.
	 *
	 * Since: 0.16
	 */
	properties[PROP_YIELD_STRENGTH] =
		double_pspec ("yield-strength", "Yield strength", "Pa", 0.0, BIG, 250.0e6);

	/**
	 * LrgDestructionMaterial:max-deformation:
	 *
	 * Deepest dent in m before the material tears.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_DEFORMATION] =
		double_pspec ("max-deformation", "Max deformation", "m", 0.0, 1000.0, 0.1);

	/**
	 * LrgDestructionMaterial:sound:
	 *
	 * The family of hit and break sounds.
	 *
	 * Since: 0.16
	 */
	properties[PROP_SOUND] =
		g_param_spec_enum ("sound", "Sound", "Sound family",
		                   LRG_TYPE_DESTRUCTION_SOUND, LRG_DESTRUCTION_SOUND_STONE,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionMaterial:debris-lifetime:
	 *
	 * Seconds a debris piece lives before fading (0 = until the budget
	 * needs it).
	 *
	 * Since: 0.16
	 */
	properties[PROP_DEBRIS_LIFETIME] =
		double_pspec ("debris-lifetime", "Debris lifetime", "s", 0.0, 1.0e6, 20.0);

	/**
	 * LrgDestructionMaterial:min-debris-volume:
	 *
	 * Pieces smaller than this (m³, m² in 2D) become dust instead of
	 * bodies.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MIN_DEBRIS_VOLUME] =
		double_pspec ("min-debris-volume", "Min debris volume", "m³", 0.0, 1.0e6, 1.0e-4);

	/**
	 * LrgDestructionMaterial:leaves-cracks:
	 *
	 * Whether hits that do not break the material leave crack decals.
	 *
	 * Since: 0.16
	 */
	properties[PROP_LEAVES_CRACKS] =
		g_param_spec_boolean ("leaves-cracks", "Leaves cracks", "Crack decals on hits", TRUE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionMaterial:friction:
	 *
	 * Friction coefficient of debris bodies.
	 *
	 * Since: 0.16
	 */
	properties[PROP_FRICTION] =
		double_pspec ("friction", "Friction", "Coefficient", 0.0, 10.0, 0.7);

	/**
	 * LrgDestructionMaterial:restitution:
	 *
	 * Bounciness of debris bodies.
	 *
	 * Since: 0.16
	 */
	properties[PROP_RESTITUTION] =
		double_pspec ("restitution", "Restitution", "0 .. 1", 0.0, 1.0, 0.1);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_destruction_material_init (LrgDestructionMaterial *self)
{
	self->name = g_strdup ("material");
	fields_default (&self->f);
}

/* ==========================================================================
 * Construction
 * ========================================================================== */

LrgDestructionMaterial *
lrg_destruction_material_new (const gchar *name)
{
	g_return_val_if_fail (name != NULL && *name != '\0', NULL);

	return g_object_new (LRG_TYPE_DESTRUCTION_MATERIAL, "name", name, NULL);
}

LrgDestructionMaterial *
lrg_destruction_material_new_preset (const gchar  *preset,
                                     GError      **error)
{
	LrgDestructionMaterial *self;
	const Preset *p;

	g_return_val_if_fail (preset != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	p = find_preset (preset);
	if (p == NULL)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND,
		             "no destruction material preset named '%s'", preset);
		return NULL;
	}
	self = g_object_new (LRG_TYPE_DESTRUCTION_MATERIAL, "name", p->name, NULL);
	fields_from_preset (&self->f, p);
	return self;
}

const gchar * const *
lrg_destruction_material_list_presets (void)
{
	return preset_names;
}

LrgDestructionMaterial *
lrg_destruction_material_copy (LrgDestructionMaterial *self)
{
	LrgDestructionMaterial *copy;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), NULL);

	copy = g_object_new (LRG_TYPE_DESTRUCTION_MATERIAL, "name", self->name, NULL);
	copy->f = self->f;
	return copy;
}

gboolean
lrg_destruction_material_equal (LrgDestructionMaterial *a,
                                LrgDestructionMaterial *b)
{
	guint i;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (a), FALSE);
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (b), FALSE);

	/* field by field: the struct has padding, so no memcmp */
	if (g_strcmp0 (a->name, b->name) != 0 ||
	    a->f.density != b->f.density ||
	    a->f.tensile != b->f.tensile ||
	    a->f.compressive != b->f.compressive ||
	    a->f.shear != b->f.shear ||
	    a->f.toughness != b->f.toughness ||
	    a->f.hardness != b->f.hardness ||
	    a->f.blast_resistance != b->f.blast_resistance ||
	    a->f.pattern != b->f.pattern ||
	    a->f.chunk_size != b->f.chunk_size ||
	    a->f.hierarchy_depth != b->f.hierarchy_depth ||
	    a->f.deformable != b->f.deformable ||
	    a->f.yield_strength != b->f.yield_strength ||
	    a->f.max_deformation != b->f.max_deformation ||
	    a->f.sound != b->f.sound ||
	    a->f.debris_lifetime != b->f.debris_lifetime ||
	    a->f.min_debris_volume != b->f.min_debris_volume ||
	    a->f.leaves_cracks != b->f.leaves_cracks ||
	    a->f.friction != b->f.friction ||
	    a->f.restitution != b->f.restitution)
		return FALSE;
	for (i = 0; i < 3; i++)
	{
		if (a->f.grain[i] != b->f.grain[i])
			return FALSE;
	}
	for (i = 0; i < LRG_DAMAGE_TYPE_COUNT; i++)
	{
		if (a->f.multipliers[i] != b->f.multipliers[i])
			return FALSE;
	}
	return memcmp (a->f.debris_color, b->f.debris_color, 4) == 0 &&
	       memcmp (a->f.dust_color, b->f.dust_color, 4) == 0;
}

/* ==========================================================================
 * Getters and setters
 * ========================================================================== */

const gchar *
lrg_destruction_material_get_name (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), NULL);
	return self->name;
}

gdouble
lrg_destruction_material_get_density (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.density;
}

gdouble
lrg_destruction_material_get_tensile_strength (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.tensile;
}

gdouble
lrg_destruction_material_get_compressive_strength (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.compressive;
}

gdouble
lrg_destruction_material_get_shear_strength (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.shear;
}

gdouble
lrg_destruction_material_get_toughness (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.toughness;
}

gdouble
lrg_destruction_material_get_hardness (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.hardness;
}

gdouble
lrg_destruction_material_get_blast_resistance (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.blast_resistance;
}

LrgFracturePattern
lrg_destruction_material_get_pattern (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), LRG_FRACTURE_PATTERN_VORONOI);
	return self->f.pattern;
}

gdouble
lrg_destruction_material_get_chunk_size (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.chunk_size;
}

guint
lrg_destruction_material_get_hierarchy_depth (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0);
	return self->f.hierarchy_depth;
}

void
lrg_destruction_material_get_grain_axis (LrgDestructionMaterial *self,
                                         gdouble                *out)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self));
	g_return_if_fail (out != NULL);

	out[0] = self->f.grain[0];
	out[1] = self->f.grain[1];
	out[2] = self->f.grain[2];
}

void
lrg_destruction_material_set_grain_axis (LrgDestructionMaterial *self,
                                         const gdouble          *axis)
{
	gdouble len;

	g_return_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self));
	g_return_if_fail (axis != NULL);

	if (!lrg_destruction_all_finite (axis, 3))
		return;
	len = sqrt (axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
	if (!(len > 1.0e-12))
		return;
	self->f.grain[0] = axis[0] / len;
	self->f.grain[1] = axis[1] / len;
	self->f.grain[2] = axis[2] / len;
}

gboolean
lrg_destruction_material_get_deformable (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), FALSE);
	return self->f.deformable;
}

gdouble
lrg_destruction_material_get_yield_strength (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.yield_strength;
}

gdouble
lrg_destruction_material_get_max_deformation (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.max_deformation;
}

gdouble
lrg_destruction_material_get_damage_multiplier (LrgDestructionMaterial *self,
                                                LrgDamageType           type)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);

	if ((guint) type >= LRG_DAMAGE_TYPE_COUNT)
		return 0.0;
	return self->f.multipliers[type];
}

void
lrg_destruction_material_set_damage_multiplier (LrgDestructionMaterial *self,
                                                LrgDamageType           type,
                                                gdouble                 multiplier)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self));

	if ((guint) type >= LRG_DAMAGE_TYPE_COUNT || !isfinite (multiplier) || multiplier < 0.0)
		return;
	self->f.multipliers[type] = multiplier;
}

gdouble
lrg_destruction_material_effective_damage (LrgDestructionMaterial *self,
                                           LrgDamageType           type,
                                           gdouble                 energy)
{
	gdouble d;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);

	if (!isfinite (energy) || energy <= 0.0 || (guint) type >= LRG_DAMAGE_TYPE_COUNT)
		return 0.0;
	d = energy * self->f.multipliers[type] - self->f.hardness;
	return d > 0.0 ? d : 0.0;
}

gdouble
lrg_destruction_material_health_for_volume (LrgDestructionMaterial *self,
                                            gdouble                 volume)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);

	if (!isfinite (volume) || volume <= 0.0)
		return 0.0;
	return self->f.toughness * volume;
}

void
lrg_destruction_material_get_debris_color (LrgDestructionMaterial *self,
                                           guint8                 *out)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self));
	g_return_if_fail (out != NULL);
	memcpy (out, self->f.debris_color, 4);
}

void
lrg_destruction_material_set_debris_color (LrgDestructionMaterial *self,
                                           const guint8           *rgba)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self));
	g_return_if_fail (rgba != NULL);
	memcpy (self->f.debris_color, rgba, 4);
}

void
lrg_destruction_material_get_dust_color (LrgDestructionMaterial *self,
                                         guint8                 *out)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self));
	g_return_if_fail (out != NULL);
	memcpy (out, self->f.dust_color, 4);
}

void
lrg_destruction_material_set_dust_color (LrgDestructionMaterial *self,
                                         const guint8           *rgba)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self));
	g_return_if_fail (rgba != NULL);
	memcpy (self->f.dust_color, rgba, 4);
}

LrgDestructionSound
lrg_destruction_material_get_sound (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), LRG_DESTRUCTION_SOUND_NONE);
	return self->f.sound;
}

gdouble
lrg_destruction_material_get_debris_lifetime (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.debris_lifetime;
}

gdouble
lrg_destruction_material_get_min_debris_volume (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.min_debris_volume;
}

gboolean
lrg_destruction_material_get_leaves_cracks (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), FALSE);
	return self->f.leaves_cracks;
}

gdouble
lrg_destruction_material_get_friction (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.friction;
}

gdouble
lrg_destruction_material_get_restitution (LrgDestructionMaterial *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), 0.0);
	return self->f.restitution;
}

/* ==========================================================================
 * .rdmat reader
 * ========================================================================== */

static const gchar *const damage_type_keys[LRG_DAMAGE_TYPE_COUNT] = {
	"blunt", "pierce", "blast", "cut", "thermal", "crush", "electric"
};

/* parse_enum:
 * Reads a scalar that must be a nick of @type. */
static gboolean
parse_enum (YamlNode     *node,
            GType         type,
            const gchar  *what,
            gint         *out,
            GError      **error)
{
	g_autoptr(GEnumClass) klass = NULL;
	const gchar *s = lrg_voxel_yaml_scalar (node);
	GEnumValue *v;

	klass = g_type_class_ref (type);
	v = s != NULL ? g_enum_get_value_by_nick (klass, s) : NULL;
	if (v == NULL)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
		             "%s: '%s' is not a valid value", what, s != NULL ? s : "(not a scalar)");
		return FALSE;
	}
	*out = v->value;
	return TRUE;
}

/* get_double:
 * Reads @key of @m into @out when present; @out is untouched otherwise. */
static gboolean
get_double (YamlMapping  *m,
            const gchar  *key,
            const gchar  *what,
            gdouble       min,
            gdouble       max,
            gdouble      *out,
            GError      **error)
{
	g_autofree gchar *path = NULL;

	if (!yaml_mapping_has_member (m, key))
		return TRUE;
	path = g_strdup_printf ("%s.%s", what, key);
	if (!lrg_voxel_yaml_double (yaml_mapping_get_member (m, key), path, min, max, out, error))
	{
		lrg_destruction_rewrap_error (error, LRG_DESTRUCTION_ERROR_PARSE, NULL);
		return FALSE;
	}
	return TRUE;
}

/* get_bool:
 * Reads boolean @key of @m into @out when present. */
static gboolean
get_bool (YamlMapping  *m,
          const gchar  *key,
          const gchar  *what,
          gboolean     *out,
          GError      **error)
{
	g_autofree gchar *path = NULL;

	if (!yaml_mapping_has_member (m, key))
		return TRUE;
	path = g_strdup_printf ("%s.%s", what, key);
	if (!lrg_voxel_yaml_bool (yaml_mapping_get_member (m, key), path, out, error))
	{
		lrg_destruction_rewrap_error (error, LRG_DESTRUCTION_ERROR_PARSE, NULL);
		return FALSE;
	}
	return TRUE;
}

/* get_color:
 * Reads colour @key of @m into @out when present. */
static gboolean
get_color (YamlMapping  *m,
           const gchar  *key,
           const gchar  *what,
           guint8       *out,
           GError      **error)
{
	g_autofree gchar *path = NULL;

	if (!yaml_mapping_has_member (m, key))
		return TRUE;
	path = g_strdup_printf ("%s.%s", what, key);
	if (!lrg_voxel_yaml_color (yaml_mapping_get_member (m, key), path, out, error))
	{
		lrg_destruction_rewrap_error (error, LRG_DESTRUCTION_ERROR_PARSE, NULL);
		return FALSE;
	}
	return TRUE;
}

/* sub_mapping:
 * The mapping under @key with only @allowed keys; NULL with no error when
 * absent, NULL with an error when malformed. */
static YamlMapping *
sub_mapping (YamlMapping        *root,
             const gchar        *key,
             const gchar *const *allowed,
             gboolean           *failed,
             GError            **error)
{
	YamlMapping *m;

	*failed = FALSE;
	if (!yaml_mapping_has_member (root, key))
		return NULL;
	m = lrg_voxel_yaml_mapping (yaml_mapping_get_member (root, key), key, error);
	if (m == NULL || !lrg_voxel_yaml_check_keys (m, allowed, key, error))
	{
		lrg_destruction_rewrap_error (error, LRG_DESTRUCTION_ERROR_PARSE, NULL);
		*failed = TRUE;
		return NULL;
	}
	return m;
}

/* parse_document:
 * Fills @f and @name from the root mapping; nothing is applied to a
 * material until the whole document passed. */
static gboolean
parse_document (YamlMapping     *root,
                MaterialFields  *f,
                gchar          **name,
                GError         **error)
{
	static const gchar *const root_keys[] = {
		"format", "version", "name", "preset", "density", "strength", "toughness",
		"hardness", "blast_resistance", "fracture", "deformation", "damage_multipliers",
		"debris", "effects", NULL
	};
	static const gchar *const strength_keys[] = { "tensile", "compressive", "shear", NULL };
	static const gchar *const fracture_keys[] = {
		"pattern", "chunk_size", "hierarchy_depth", "grain_axis", NULL
	};
	static const gchar *const deform_keys[] = { "deformable", "yield_strength", "max_deformation", NULL };
	static const gchar *const debris_keys[] = {
		"lifetime", "min_volume", "color", "friction", "restitution", NULL
	};
	static const gchar *const effects_keys[] = { "dust_color", "sound", "leaves_cracks", NULL };
	const gchar *format;
	const gchar *nm;
	guint64      version = 0;
	YamlMapping *m;
	gboolean     failed;
	guint        i;

	if (!lrg_voxel_yaml_check_keys (root, root_keys, "material", error))
	{
		lrg_destruction_rewrap_error (error, LRG_DESTRUCTION_ERROR_PARSE, NULL);
		return FALSE;
	}

	/* header: format and version are required */
	format = lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "format"));
	if (g_strcmp0 (format, "rdmat") != 0)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
		                     "format: expected 'rdmat'");
		return FALSE;
	}
	if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (root, "version"), "version",
	                          G_MAXUINT32, &version, error))
	{
		lrg_destruction_rewrap_error (error, LRG_DESTRUCTION_ERROR_PARSE, NULL);
		return FALSE;
	}
	if (version != LRG_DESTRUCTION_FORMAT_VERSION)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_VERSION,
		             "version %" G_GUINT64_FORMAT " is not supported (expected %d)",
		             version, LRG_DESTRUCTION_FORMAT_VERSION);
		return FALSE;
	}

	/* a preset seeds every field before the document's own keys */
	fields_default (f);
	if (yaml_mapping_has_member (root, "preset"))
	{
		const gchar  *pn = lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "preset"));
		const Preset *p = find_preset (pn);

		if (p == NULL)
		{
			g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND,
			             "preset: no preset named '%s'", pn != NULL ? pn : "(not a scalar)");
			return FALSE;
		}
		fields_from_preset (f, p);
	}

	nm = lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "name"));
	if (nm == NULL || *nm == '\0' || !g_utf8_validate (nm, -1, NULL))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
		                     "name: missing or not UTF-8 text");
		return FALSE;
	}

	/* physical */
	if (!get_double (root, "density", "material", 1.0, 100000.0, &f->density, error) ||
	    !get_double (root, "toughness", "material", 0.0, BIG, &f->toughness, error) ||
	    !get_double (root, "hardness", "material", 0.0, BIG, &f->hardness, error) ||
	    !get_double (root, "blast_resistance", "material", 0.0, 1000.0, &f->blast_resistance, error))
		return FALSE;
	m = sub_mapping (root, "strength", strength_keys, &failed, error);
	if (failed)
		return FALSE;
	if (m != NULL &&
	    (!get_double (m, "tensile", "strength", 0.0, BIG, &f->tensile, error) ||
	     !get_double (m, "compressive", "strength", 0.0, BIG, &f->compressive, error) ||
	     !get_double (m, "shear", "strength", 0.0, BIG, &f->shear, error)))
		return FALSE;

	/* fracture */
	m = sub_mapping (root, "fracture", fracture_keys, &failed, error);
	if (failed)
		return FALSE;
	if (m != NULL)
	{
		if (yaml_mapping_has_member (m, "pattern"))
		{
			gint v;

			if (!parse_enum (yaml_mapping_get_member (m, "pattern"), LRG_TYPE_FRACTURE_PATTERN,
			                 "fracture.pattern", &v, error))
				return FALSE;
			f->pattern = (LrgFracturePattern) v;
		}
		if (!get_double (m, "chunk_size", "fracture", 0.001, 1000.0, &f->chunk_size, error))
			return FALSE;
		if (yaml_mapping_has_member (m, "hierarchy_depth"))
		{
			guint64 d;

			if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (m, "hierarchy_depth"),
			                          "fracture.hierarchy_depth", 4, &d, error))
			{
				lrg_destruction_rewrap_error (error, LRG_DESTRUCTION_ERROR_PARSE, NULL);
				return FALSE;
			}
			f->hierarchy_depth = (guint) d;
		}
		if (yaml_mapping_has_member (m, "grain_axis"))
		{
			YamlSequence *seq;
			gdouble       axis[3];
			gdouble       len;

			seq = lrg_voxel_yaml_sequence (yaml_mapping_get_member (m, "grain_axis"),
			                               "fracture.grain_axis", error);
			if (seq == NULL)
			{
				lrg_destruction_rewrap_error (error, LRG_DESTRUCTION_ERROR_PARSE, NULL);
				return FALSE;
			}
			if (yaml_sequence_get_length (seq) != 3)
			{
				g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
				                     "fracture.grain_axis: expected [x, y, z]");
				return FALSE;
			}
			for (i = 0; i < 3; i++)
			{
				if (!lrg_voxel_yaml_double (yaml_sequence_get_element (seq, i),
				                            "fracture.grain_axis[]", -1.0e6, 1.0e6, &axis[i], error))
				{
					lrg_destruction_rewrap_error (error, LRG_DESTRUCTION_ERROR_PARSE, NULL);
					return FALSE;
				}
			}
			len = sqrt (axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
			if (!(len > 1.0e-12))
			{
				g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE,
				                     "fracture.grain_axis: must not be zero");
				return FALSE;
			}
			for (i = 0; i < 3; i++)
				f->grain[i] = axis[i] / len;
		}
	}

	/* deformation */
	m = sub_mapping (root, "deformation", deform_keys, &failed, error);
	if (failed)
		return FALSE;
	if (m != NULL &&
	    (!get_bool (m, "deformable", "deformation", &f->deformable, error) ||
	     !get_double (m, "yield_strength", "deformation", 0.0, BIG, &f->yield_strength, error) ||
	     !get_double (m, "max_deformation", "deformation", 0.0, 1000.0, &f->max_deformation, error)))
		return FALSE;

	/* damage multipliers */
	{
		static const gchar *const mult_keys[] = {
			"blunt", "pierce", "blast", "cut", "thermal", "crush", "electric", NULL
		};

		m = sub_mapping (root, "damage_multipliers", mult_keys, &failed, error);
		if (failed)
			return FALSE;
		for (i = 0; m != NULL && i < LRG_DAMAGE_TYPE_COUNT; i++)
		{
			if (!get_double (m, damage_type_keys[i], "damage_multipliers", 0.0, 1.0e6,
			                 &f->multipliers[i], error))
				return FALSE;
		}
	}

	/* debris */
	m = sub_mapping (root, "debris", debris_keys, &failed, error);
	if (failed)
		return FALSE;
	if (m != NULL &&
	    (!get_double (m, "lifetime", "debris", 0.0, 1.0e6, &f->debris_lifetime, error) ||
	     !get_double (m, "min_volume", "debris", 0.0, 1.0e6, &f->min_debris_volume, error) ||
	     !get_color (m, "color", "debris", f->debris_color, error) ||
	     !get_double (m, "friction", "debris", 0.0, 10.0, &f->friction, error) ||
	     !get_double (m, "restitution", "debris", 0.0, 1.0, &f->restitution, error)))
		return FALSE;

	/* effects */
	m = sub_mapping (root, "effects", effects_keys, &failed, error);
	if (failed)
		return FALSE;
	if (m != NULL)
	{
		if (!get_color (m, "dust_color", "effects", f->dust_color, error) ||
		    !get_bool (m, "leaves_cracks", "effects", &f->leaves_cracks, error))
			return FALSE;
		if (yaml_mapping_has_member (m, "sound"))
		{
			gint v;

			if (!parse_enum (yaml_mapping_get_member (m, "sound"), LRG_TYPE_DESTRUCTION_SOUND,
			                 "effects.sound", &v, error))
				return FALSE;
			f->sound = (LrgDestructionSound) v;
		}
	}

	*name = g_strdup (nm);
	return TRUE;
}

LrgDestructionMaterial *
lrg_destruction_material_new_from_data (const gchar  *data,
                                        gssize        length,
                                        GError      **error)
{
	g_autoptr(YamlParser) parser = NULL;
	g_autofree gchar     *name = NULL;
	LrgDestructionMaterial *self;
	MaterialFields        f;
	YamlMapping          *root;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	parser = yaml_parser_new ();
	root = lrg_voxel_yaml_load_root (parser, data, length, "material", error);
	if (root == NULL)
	{
		lrg_destruction_rewrap_error (error, LRG_DESTRUCTION_ERROR_PARSE, NULL);
		return NULL;
	}
	if (!parse_document (root, &f, &name, error))
		return NULL;

	self = g_object_new (LRG_TYPE_DESTRUCTION_MATERIAL, "name", name, NULL);
	self->f = f;
	return self;
}

LrgDestructionMaterial *
lrg_destruction_material_new_from_file (const gchar  *path,
                                        GError      **error)
{
	g_autoptr(GError) local = NULL;
	g_autofree gchar *data = NULL;
	gsize             len = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, &len, &local))
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_IO,
		             "%s: %s", path, local->message);
		return NULL;
	}
	return lrg_destruction_material_new_from_data (data, (gssize) len, error);
}

/* ==========================================================================
 * .rdmat writer
 * ========================================================================== */

/* append_kv:
 * "<indent><key>: <double>\n" */
static void
append_kv (GString     *s,
           const gchar *indent,
           const gchar *key,
           gdouble      v)
{
	g_string_append_printf (s, "%s%s: ", indent, key);
	lrg_destruction_append_double (s, v);
	g_string_append_c (s, '\n');
}

/* append_color:
 * "<indent><key>: \"#rrggbbaa\"\n" */
static void
append_color (GString      *s,
              const gchar  *indent,
              const gchar  *key,
              const guint8 *c)
{
	g_string_append_printf (s, "%s%s: \"#%02x%02x%02x%02x\"\n", indent, key, c[0], c[1], c[2], c[3]);
}

/* enum_nick:
 * The nick of @value in enum @type. */
static const gchar *
enum_nick (GType type,
           gint  value)
{
	g_autoptr(GEnumClass) klass = g_type_class_ref (type);
	GEnumValue *v = g_enum_get_value (klass, value);

	return v != NULL ? v->value_nick : "?";
}

gchar *
lrg_destruction_material_to_data (LrgDestructionMaterial *self)
{
	GString *s;
	guint    i;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), NULL);

	s = g_string_new ("# libregnum destruction material\n");
	g_string_append (s, "format: rdmat\n");
	g_string_append_printf (s, "version: %d\n", LRG_DESTRUCTION_FORMAT_VERSION);
	g_string_append (s, "name: ");
	lrg_destruction_append_yaml_string (s, self->name);
	g_string_append_c (s, '\n');
	append_kv (s, "", "density", self->f.density);
	g_string_append (s, "strength:\n");
	append_kv (s, "  ", "tensile", self->f.tensile);
	append_kv (s, "  ", "compressive", self->f.compressive);
	append_kv (s, "  ", "shear", self->f.shear);
	append_kv (s, "", "toughness", self->f.toughness);
	append_kv (s, "", "hardness", self->f.hardness);
	append_kv (s, "", "blast_resistance", self->f.blast_resistance);

	g_string_append (s, "fracture:\n");
	g_string_append_printf (s, "  pattern: %s\n", enum_nick (LRG_TYPE_FRACTURE_PATTERN, self->f.pattern));
	append_kv (s, "  ", "chunk_size", self->f.chunk_size);
	g_string_append_printf (s, "  hierarchy_depth: %u\n", self->f.hierarchy_depth);
	g_string_append (s, "  grain_axis: [");
	for (i = 0; i < 3; i++)
	{
		if (i > 0)
			g_string_append (s, ", ");
		lrg_destruction_append_double (s, self->f.grain[i]);
	}
	g_string_append (s, "]\n");

	g_string_append (s, "deformation:\n");
	g_string_append_printf (s, "  deformable: %s\n", self->f.deformable ? "true" : "false");
	append_kv (s, "  ", "yield_strength", self->f.yield_strength);
	append_kv (s, "  ", "max_deformation", self->f.max_deformation);

	g_string_append (s, "damage_multipliers:\n");
	/* files from before there was current stay as they are */
	for (i = 0; i < LRG_DAMAGE_TYPE_COUNT; i++)
		if (i != LRG_DAMAGE_TYPE_ELECTRIC || self->f.multipliers[i] != 1.0)
			append_kv (s, "  ", damage_type_keys[i], self->f.multipliers[i]);

	g_string_append (s, "debris:\n");
	append_kv (s, "  ", "lifetime", self->f.debris_lifetime);
	append_kv (s, "  ", "min_volume", self->f.min_debris_volume);
	append_color (s, "  ", "color", self->f.debris_color);
	append_kv (s, "  ", "friction", self->f.friction);
	append_kv (s, "  ", "restitution", self->f.restitution);

	g_string_append (s, "effects:\n");
	append_color (s, "  ", "dust_color", self->f.dust_color);
	g_string_append_printf (s, "  sound: %s\n", enum_nick (LRG_TYPE_DESTRUCTION_SOUND, self->f.sound));
	g_string_append_printf (s, "  leaves_cracks: %s\n", self->f.leaves_cracks ? "true" : "false");

	return g_string_free (s, FALSE);
}

gboolean
lrg_destruction_material_save_to_file (LrgDestructionMaterial  *self,
                                       const gchar             *path,
                                       GError                 **error)
{
	g_autoptr(GError) local = NULL;
	g_autofree gchar *data = NULL;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	data = lrg_destruction_material_to_data (self);
	if (!g_file_set_contents (path, data, -1, &local))
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_IO,
		             "%s: %s", path, local->message);
		return FALSE;
	}
	return TRUE;
}
