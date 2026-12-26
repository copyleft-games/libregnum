/* lrg-air-material.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirMaterial and the built-in table.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-material.h"

struct _LrgAirMaterial
{
	GObject parent_instance;

	gchar  *name;
	gfloat  absorption[LRG_AIR_N_BANDS];
	gfloat  scattering[LRG_AIR_N_BANDS];
	gfloat  mass;
	gfloat  leakage;
	gfloat  conductivity;
	gfloat  density;
	gfloat  heat_capacity;
	gfloat  transmission[LRG_AIR_N_BANDS];     /* when it is @known */
	gboolean known;
};

G_DEFINE_FINAL_TYPE (LrgAirMaterial, lrg_air_material, G_TYPE_OBJECT)

/*
 * Absorption at 125 Hz .. 4 kHz: https://sengpielaudio.com/calculator-RT60Coeff.htm,
 * the table most books on room acoustics print.  "grass" and "soil" are not
 * in it: they are the outdoor rows of the same family of tables (Everest,
 * Master Handbook of Acoustics).  Scattering is an estimate of ours at 1 kHz
 * by how rough the surface is.  Mass is that of a usual wall or pane; heat
 * values are the usual ones of building physics (EN ISO 10456).
 */
typedef struct
{
	const gchar *name;
	gfloat       absorption[6];
	gfloat       scattering;
	gfloat       mass;             /* kg/m2 */
	gfloat       leakage;
	gfloat       heat[3];          /* W/(m K), kg/m3, J/(kg K) */
	const gchar *synonyms;
} Preset;

static const Preset presets[] = {
	{ "plaster", { 0.013f, 0.015f, 0.02f, 0.03f, 0.04f, 0.05f }, 0.05f, 250.0f, 0.0f, { 0.57f, 1300.0f, 1000.0f },
	  "stucco wall" },
	{ "tile", { 0.01f, 0.01f, 0.01f, 0.01f, 0.02f, 0.02f }, 0.05f, 250.0f, 0.0f, { 1.3f, 2300.0f, 840.0f },
	  "marble ceramic porcelain bathroom" },
	{ "concrete", { 0.01f, 0.01f, 0.015f, 0.02f, 0.02f, 0.02f }, 0.10f, 460.0f, 0.0f, { 2.0f, 2400.0f, 1000.0f },
	  "cement asphalt road stone rock granite cobble" },
	{ "concrete-block", { 0.36f, 0.44f, 0.31f, 0.29f, 0.39f, 0.25f }, 0.20f, 200.0f, 0.0f, { 0.8f, 1400.0f, 1000.0f },
	  "cinder" },
	{ "brick", { 0.03f, 0.03f, 0.03f, 0.04f, 0.05f, 0.07f }, 0.20f, 240.0f, 0.0f, { 0.77f, 1700.0f, 840.0f },
	  "masonry clay" },
	{ "gypsum-board", { 0.29f, 0.10f, 0.05f, 0.04f, 0.07f, 0.09f }, 0.05f, 20.0f, 0.0f, { 0.25f, 900.0f, 1000.0f },
	  "drywall sheetrock plasterboard gypsum" },
	{ "wood", { 0.28f, 0.22f, 0.17f, 0.09f, 0.10f, 0.11f }, 0.10f, 20.0f, 0.0f, { 0.13f, 500.0f, 1600.0f },
	  "plywood plank oak pine timber door crate log furniture" },
	{ "wood-floor", { 0.15f, 0.11f, 0.10f, 0.07f, 0.06f, 0.07f }, 0.10f, 60.0f, 0.0f, { 0.13f, 500.0f, 1600.0f },
	  "parquet floorboard" },
	{ "linoleum", { 0.02f, 0.03f, 0.03f, 0.03f, 0.03f, 0.02f }, 0.05f, 460.0f, 0.0f, { 0.17f, 1200.0f, 1400.0f },
	  "vinyl plastic rubber" },
	{ "carpet", { 0.02f, 0.06f, 0.14f, 0.37f, 0.60f, 0.65f }, 0.20f, 460.0f, 0.0f, { 0.06f, 200.0f, 1300.0f },
	  "rug" },
	{ "curtain", { 0.07f, 0.31f, 0.49f, 0.75f, 0.70f, 0.60f }, 0.30f, 0.5f, 0.05f, { 0.06f, 200.0f, 1300.0f },
	  "fabric cloth velour drape" },
	{ "glass", { 0.35f, 0.25f, 0.18f, 0.12f, 0.07f, 0.04f }, 0.02f, 10.0f, 0.0f, { 1.0f, 2500.0f, 750.0f },
	  "window pane" },
	{ "plate-glass", { 0.18f, 0.06f, 0.04f, 0.03f, 0.02f, 0.02f }, 0.02f, 15.0f, 0.0f, { 1.0f, 2500.0f, 750.0f },
	  "" },
	{ "acoustic-tile", { 0.70f, 0.66f, 0.72f, 0.92f, 0.88f, 0.75f }, 0.20f, 5.0f, 0.02f, { 0.05f, 300.0f, 1000.0f },
	  "acoustic foam" },
	{ "mineral-wool", { 0.22f, 0.82f, 0.99f, 0.99f, 0.99f, 0.99f }, 0.30f, 2.5f, 0.3f, { 0.04f, 50.0f, 1030.0f },
	  "insulation fiberglass wool" },
	{ "metal", { 0.01f, 0.01f, 0.01f, 0.02f, 0.02f, 0.02f }, 0.05f, 12.0f, 0.0f, { 50.0f, 7800.0f, 450.0f },
	  "steel iron alumin copper car" },
	{ "water", { 0.008f, 0.008f, 0.013f, 0.015f, 0.02f, 0.025f }, 0.05f, 1000.0f, 0.0f, { 0.6f, 1000.0f, 4180.0f },
	  "ice" },
	{ "grass", { 0.11f, 0.26f, 0.60f, 0.69f, 0.92f, 0.99f }, 0.50f, 1000.0f, 0.0f, { 1.0f, 1600.0f, 1500.0f },
	  "lawn meadow leaves foliage hedge snow" },
	{ "soil", { 0.15f, 0.25f, 0.40f, 0.55f, 0.60f, 0.60f }, 0.40f, 1000.0f, 0.0f, { 1.5f, 1800.0f, 1000.0f },
	  "dirt earth ground mud sand gravel terrain" },
	{ "grille", { 0.0f, 0.0f, 0.0f, 0.0f, 0.01f, 0.02f }, 0.10f, 4.0f, 0.7f, { 50.0f, 7800.0f, 450.0f },
	  "vent fence grate mesh" },
	/* a leaf in its frame: 0.01 m2 of cracks round 0.8 x 2.0 m, EN 12101-6
	 * table A.3.  "Oak door" stays wood; levels ask for this one by name. */
	{ "door", { 0.28f, 0.22f, 0.17f, 0.09f, 0.10f, 0.11f }, 0.10f, 20.0f, 0.006f, { 0.13f, 500.0f, 1600.0f },
	  "" }
};

gfloat
lrg_air_band_frequency (guint band)
{
	g_return_val_if_fail (band < LRG_AIR_N_BANDS, 0.0f);
	/* 63 is the usual name of the band at 62.5 */
	return 62.5f * (gfloat) (1u << band);
}

static void
lrg_air_material_finalize (GObject *object)
{
	g_free (LRG_AIR_MATERIAL (object)->name);
	G_OBJECT_CLASS (lrg_air_material_parent_class)->finalize (object);
}

static void
lrg_air_material_class_init (LrgAirMaterialClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_material_finalize;
}

static void
lrg_air_material_init (LrgAirMaterial *self)
{
	guint i;

	for (i = 0; i < LRG_AIR_N_BANDS; i++)
	{
		self->absorption[i] = 0.02f;
		self->scattering[i] = 0.10f;
	}
	self->mass = 100.0f;
	self->conductivity = 0.57f;
	self->density = 1300.0f;
	self->heat_capacity = 1000.0f;
}

LrgAirMaterial *
lrg_air_material_new (const gchar *name)
{
	LrgAirMaterial *self;

	g_return_val_if_fail (name != NULL, NULL);
	self = g_object_new (LRG_TYPE_AIR_MATERIAL, NULL);
	self->name = g_strdup (name);
	return self;
}

static LrgAirMaterial *
from_preset (const Preset *p)
{
	LrgAirMaterial *self = lrg_air_material_new (p->name);
	guint           i;

	for (i = 0; i < LRG_AIR_N_BANDS; i++)
	{
		self->absorption[i] = p->absorption[CLAMP ((gint) i - 1, 0, 5)];
		/* a roughness is felt by waves that are not much longer than it:
		 * half as much an octave below 1 kHz, twice an octave above */
		self->scattering[i] = MIN (p->scattering * exp2f (0.5f * ((gfloat) i - 4.0f)), 0.9f);
	}
	self->mass = p->mass;
	self->leakage = p->leakage;
	self->conductivity = p->heat[0];
	self->density = p->heat[1];
	self->heat_capacity = p->heat[2];
	return self;
}

LrgAirMaterial *
lrg_air_material_new_preset (const gchar *preset)
{
	guint i;

	g_return_val_if_fail (preset != NULL, NULL);
	for (i = 0; i < G_N_ELEMENTS (presets); i++)
		if (g_ascii_strcasecmp (presets[i].name, preset) == 0)
			return from_preset (&presets[i]);
	return NULL;
}

/* The preset the longest word in @hint stands for: "gypsum-board" over
 * "board". */
static const Preset *
find_preset (const gchar *hint)
{
	const Preset     *best = NULL;
	gsize             length = 0;
	g_autofree gchar *low = NULL;
	guint             i;
	guint             k;

	if (hint == NULL)
		return NULL;
	low = g_ascii_strdown (hint, -1);
	for (i = 0; i < G_N_ELEMENTS (presets); i++)
	{
		g_auto(GStrv) words = g_strsplit (presets[i].synonyms, " ", -1);

		if (strlen (presets[i].name) > length && strstr (low, presets[i].name) != NULL)
		{
			best = &presets[i];
			length = strlen (presets[i].name);
		}
		for (k = 0; words[k] != NULL; k++)
			if (strlen (words[k]) > length && strstr (low, words[k]) != NULL)
			{
				best = &presets[i];
				length = strlen (words[k]);
			}
	}
	return best;
}

const gchar *
lrg_air_material_find_preset (const gchar *hint)
{
	const Preset *found = find_preset (hint);

	return found != NULL ? found->name : NULL;
}

LrgAirMaterial *
lrg_air_material_new_guess (const gchar *hint)
{
	const Preset *found = find_preset (hint);

	return from_preset (found != NULL ? found : &presets[0]);
}

const gchar * const *
lrg_air_material_list_presets (void)
{
	static const gchar *names[G_N_ELEMENTS (presets) + 1];
	static gsize        once = 0;

	if (g_once_init_enter (&once))
	{
		guint i;

		for (i = 0; i < G_N_ELEMENTS (presets); i++)
			names[i] = presets[i].name;
		g_once_init_leave (&once, 1);
	}
	return names;
}

LrgAirMaterial *
lrg_air_material_copy (LrgAirMaterial *self)
{
	LrgAirMaterial *copy;

	g_return_val_if_fail (LRG_IS_AIR_MATERIAL (self), NULL);
	copy = lrg_air_material_new (self->name);
	memcpy (copy->absorption, self->absorption, sizeof self->absorption);
	memcpy (copy->scattering, self->scattering, sizeof self->scattering);
	copy->mass = self->mass;
	copy->leakage = self->leakage;
	copy->conductivity = self->conductivity;
	copy->density = self->density;
	copy->heat_capacity = self->heat_capacity;
	copy->known = self->known;
	memcpy (copy->transmission, self->transmission, sizeof self->transmission);
	return copy;
}

gboolean
lrg_air_material_equal (LrgAirMaterial *self,
                        LrgAirMaterial *other)
{
	g_return_val_if_fail (LRG_IS_AIR_MATERIAL (self) && LRG_IS_AIR_MATERIAL (other), FALSE);

	return self == other
	       || (strcmp (self->name, other->name) == 0
	           && memcmp (self->absorption, other->absorption, sizeof self->absorption) == 0
	           && memcmp (self->scattering, other->scattering, sizeof self->scattering) == 0
	           && self->mass == other->mass && self->leakage == other->leakage
	           && self->conductivity == other->conductivity && self->density == other->density
	           && self->heat_capacity == other->heat_capacity && self->known == other->known
	           && (!self->known || memcmp (self->transmission, other->transmission, sizeof self->transmission) == 0));
}

const gchar *
lrg_air_material_get_name (LrgAirMaterial *self)
{
	g_return_val_if_fail (LRG_IS_AIR_MATERIAL (self), NULL);
	return self->name;
}

gfloat
lrg_air_material_get_absorption (LrgAirMaterial *self,
                                 guint           band)
{
	g_return_val_if_fail (LRG_IS_AIR_MATERIAL (self) && band < LRG_AIR_N_BANDS, 0.0f);
	return self->absorption[band];
}

/* From 0 to 1; what is no number is nothing. */
static gfloat
share_of (gfloat v)
{
	return v > 0.0f ? MIN (v, 1.0f) : 0.0f;
}

static void
set_bands (gfloat       *to,
           const gfloat *from)
{
	guint i;

	for (i = 0; i < LRG_AIR_N_BANDS; i++)
		to[i] = share_of (from[i]);
}

void
lrg_air_material_set_absorption (LrgAirMaterial *self,
                                 const gfloat   *bands)
{
	g_return_if_fail (LRG_IS_AIR_MATERIAL (self) && bands != NULL);
	set_bands (self->absorption, bands);
}

gfloat
lrg_air_material_get_reflection (LrgAirMaterial *self,
                                 guint           band)
{
	return 1.0f - lrg_air_material_get_absorption (self, band);
}

gfloat
lrg_air_material_get_scattering (LrgAirMaterial *self,
                                 guint           band)
{
	g_return_val_if_fail (LRG_IS_AIR_MATERIAL (self) && band < LRG_AIR_N_BANDS, 0.0f);
	return self->scattering[band];
}

void
lrg_air_material_set_scattering (LrgAirMaterial *self,
                                 const gfloat   *bands)
{
	g_return_if_fail (LRG_IS_AIR_MATERIAL (self) && bands != NULL);
	set_bands (self->scattering, bands);
}

gfloat
lrg_air_material_get_transmission (LrgAirMaterial *self,
                                   guint           band)
{
	gfloat loss;

	g_return_val_if_fail (LRG_IS_AIR_MATERIAL (self) && band < LRG_AIR_N_BANDS, 0.0f);
	if (self->known)
		return MIN (self->leakage + self->transmission[band], 1.0f);
	loss = 20.0f * log10f (self->mass * lrg_air_band_frequency (band)) - 47.0f;
	/* what leaks passes whatever the mass */
	return MIN (self->leakage + powf (10.0f, -0.1f * MAX (loss, 0.0f)), 1.0f);
}

void
lrg_air_material_set_transmission (LrgAirMaterial *self,
                                   const gfloat   *bands)
{
	g_return_if_fail (LRG_IS_AIR_MATERIAL (self));
	self->known = bands != NULL;
	if (bands != NULL)
		set_bands (self->transmission, bands);
}

gfloat
lrg_air_material_get_wall_mass (LrgAirMaterial *self)
{
	g_return_val_if_fail (LRG_IS_AIR_MATERIAL (self), 0.0f);
	return self->mass;
}

void
lrg_air_material_set_wall_mass (LrgAirMaterial *self,
                                gfloat          mass)
{
	g_return_if_fail (LRG_IS_AIR_MATERIAL (self));
	g_return_if_fail (mass > 0.0f);
	self->mass = mass;
}

gfloat
lrg_air_material_get_leakage (LrgAirMaterial *self)
{
	g_return_val_if_fail (LRG_IS_AIR_MATERIAL (self), 0.0f);
	return self->leakage;
}

void
lrg_air_material_set_leakage (LrgAirMaterial *self,
                              gfloat          leakage)
{
	g_return_if_fail (LRG_IS_AIR_MATERIAL (self));
	self->leakage = share_of (leakage);
}

void
lrg_air_material_get_thermal (LrgAirMaterial *self,
                              gfloat         *out_conductivity,
                              gfloat         *out_density,
                              gfloat         *out_heat_capacity)
{
	g_return_if_fail (LRG_IS_AIR_MATERIAL (self));
	if (out_conductivity != NULL)
		*out_conductivity = self->conductivity;
	if (out_density != NULL)
		*out_density = self->density;
	if (out_heat_capacity != NULL)
		*out_heat_capacity = self->heat_capacity;
}

void
lrg_air_material_set_thermal (LrgAirMaterial *self,
                              gfloat          conductivity,
                              gfloat          density,
                              gfloat          heat_capacity)
{
	g_return_if_fail (LRG_IS_AIR_MATERIAL (self));
	g_return_if_fail (isfinite (conductivity) && conductivity >= 0.0f);
	g_return_if_fail (isfinite (density) && density > 0.0f && isfinite (heat_capacity) && heat_capacity > 0.0f);
	self->conductivity = conductivity;
	self->density = density;
	self->heat_capacity = heat_capacity;
}
