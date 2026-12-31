/* lrg-shot-profile.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Muzzle blasts after R. C. Maher, "Directionality of firearm muzzle blast
 * sounds", AES 159 (2025), who prints the pressure 3 m from ten guns every
 * 16 degrees at 500 kHz.  Read from the waveforms on the line of fire: the
 * height of the blast behind its first spike, the spike, how long it stays
 * above the air's pressure and how far it falls below.  The part below
 * follows from the rest: a sound carries no air away, so the areas above and
 * below are the same.
 *
 * N waves after G. B. Whitham (1952): peak 0.53 P0 (M^2 - 1)^(1/8) d /
 * (x^(3/4) l^(1/4)), duration 1.82 M x^(1/4) d / (c (M^2 - 1)^(3/8) l^(1/4)).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-shot-profile.h"
#include "lrg-impact.h"
#include "lrg-air-synth-private.h"
#include "../core/lrg-data-loader.h"
#include "../core/lrg-registry.h"
#include <yaml-glib.h>

#define MEASURED_AT  (3.0)       /* m */
#define DECAY        (0.5)       /* of the blast above the air's pressure */
#define SPIKE_TIME   (15e-6)     /* s */

typedef struct
{
	gdouble blast;           /* Pa at 3 m */
	gdouble spike;           /* Pa at 3 m */
	gdouble positive;        /* ms */
	gdouble negative;        /* Pa at 3 m */
	gdouble rear_loss;       /* dB */
	gdouble gap;             /* share of the blast that leaves at the cylinder */
	gdouble variation;       /* dB */
	gdouble bullet_mass;     /* g */
	gdouble bullet_diameter; /* mm */
	gdouble bullet_length;   /* mm */
	gdouble bullet_speed;    /* m/s */
	gdouble bullet_reach;    /* m over which it loses 1 - 1/e of its speed */
	gdouble pellets;
	gdouble spread;          /* degrees */
	gdouble casing_mass;     /* g */
	gdouble casing_diameter; /* mm */
	gdouble casing_length;   /* mm */
	gdouble casing_wall;     /* mm */
	gdouble action_mass;     /* kg */
	gdouble action_speed;    /* m/s */
	gdouble action_time;     /* ms until it is closed again */
	gdouble rate;            /* rounds a minute */
	gdouble magazine;
	gdouble bullet_strength; /* MPa */
	gdouble twist;           /* mm for one turn, to the right */
	gdouble wear;            /* 0 a good barrel, 1 one that turns nothing */
} Numbers;

struct _LrgShotProfile
{
	GObject parent_instance;
	gchar   *preset;
	Numbers  n;
	Numbers  gains_for;         /* what @gains were worked out for */
	gfloat   gains[LRG_AIR_PULSE_ANGLES * LRG_AIR_N_BANDS];
};

typedef struct
{
	const gchar *name;
	const gchar *blurb;
	gsize        offset;
	gdouble      min;
	gdouble      max;
} Field;

#define F(member) G_STRUCT_OFFSET (Numbers, member)

static const Field fields[] = {
	{ "blast", "Height of the muzzle blast 3 m ahead, in Pa", F (blast), 0.0, 1e6 },
	{ "spike", "Its first spike 3 m ahead, in Pa", F (spike), 0.0, 1e6 },
	{ "positive", "How long it stays above the air's pressure, in ms", F (positive), 0.02, 50.0 },
	{ "negative", "How far it falls below 3 m ahead, in Pa", F (negative), 0.01, 1e5 },
	{ "rear-loss", "How much less there is behind the shooter, in dB", F (rear_loss), 0.0, 60.0 },
	{ "cylinder-gap", "Share of the blast that leaves beside the cylinder", F (gap), 0.0, 1.0 },
	{ "variation", "Spread from shot to shot, in dB", F (variation), 0.0, 12.0 },
	{ "bullet-mass", "Mass of one bullet or pellet, in g", F (bullet_mass), 0.01, 1e5 },
	{ "bullet-diameter", "In mm", F (bullet_diameter), 0.1, 500.0 },
	{ "bullet-length", "In mm", F (bullet_length), 0.1, 3000.0 },
	{ "bullet-speed", "At the muzzle, in m/s", F (bullet_speed), 0.0, 3000.0 },
	{ "bullet-reach", "Distance over which it slows down to 1/e, in m", F (bullet_reach), 1.0, 1e6 },
	{ "pellets", "Bullets a shot", F (pellets), 1.0, 64.0 },
	{ "spread", "Half angle they spread in, in degrees", F (spread), 0.0, 45.0 },
	{ "casing-mass", "In g; 0 for none", F (casing_mass), 0.0, 1e4 },
	{ "casing-diameter", "In mm", F (casing_diameter), 0.1, 500.0 },
	{ "casing-length", "In mm", F (casing_length), 0.1, 2000.0 },
	{ "casing-wall", "Thickness of its wall, in mm", F (casing_wall), 0.05, 20.0 },
	{ "action-mass", "Of slide or bolt, in kg; 0 for none", F (action_mass), 0.0, 100.0 },
	{ "action-speed", "With which it hits its stop, in m/s", F (action_speed), 0.0, 50.0 },
	{ "action-time", "Until it has closed again, in ms", F (action_time), 1.0, 5000.0 },
	{ "rate", "Rounds a minute it can fire", F (rate), 1.0, 10000.0 },
	{ "magazine", "Rounds it holds", F (magazine), 1.0, 100000.0 },
	{ "bullet-strength", "At which its body begins to flow, in MPa: 100 for a jacketed lead core, 2000 for one of hard steel, 0 for one that never does", F (bullet_strength), 0.0, 1e5 },
	{ "twist", "In which its barrel turns a bullet round once, in mm; below 0 to the left, 0 for a smooth one", F (twist), -1e5, 1e5 },
	{ "barrel-wear", "Share of that turning it no longer gives: 0 for a good barrel; worn out, or bored for a wider bullet, near 1", F (wear), 0.0, 1.0 }
};

#define N_FIELDS G_N_ELEMENTS (fields)

typedef struct
{
	const gchar *name;
	Numbers      n;
} Preset;

/*
 * Blast numbers read from Maher's figures 5, 6, 8, 9, 13 and 14, the loss to
 * the rear from their captions.  The suppressed ones are the same with 22 dB
 * less peak, in the middle of the 17 to 24 dB Murphy et al. (Int. J.
 * Audiology 57, 2018) measured at the ear, slower and rounder; their shape is
 * an estimate.  Bullets, casings and actions are the usual ones of the
 * cartridge and weapon; "bullet-reach" from the makers' tables of speed at
 * 100 m; masses and speeds of actions are estimates, and so is the strength of
 * the bullets.  Twists are the usual ones: one turn in 10, 16, 18.75, 7 and 12 inches.
 */
static const Preset presets[] = {
	{ "pistol-9mm", { 1900.0, 4300.0, 0.42, 1100.0, 15.0, 0.0, 0.7,
	    8.0, 9.01, 15.0, 360.0, 480.0, 1.0, 0.0, 3.9, 9.6, 19.0, 0.35, 0.35, 4.5, 45.0, 1100.0, 17.0, 100.0, 250.0, 0.0 } },
	{ "pistol-45", { 2700.0, 5400.0, 0.42, 900.0, 12.0, 0.0, 0.7,
	    14.9, 11.5, 17.0, 253.0, 900.0, 1.0, 0.0, 5.7, 11.9, 22.8, 0.33, 0.40, 4.5, 50.0, 900.0, 8.0, 100.0, 406.0, 0.0 } },
	{ "revolver-357", { 3500.0, 7000.0, 0.55, 1900.0, 6.0, 0.55, 0.7,
	    8.1, 9.07, 15.5, 440.0, 420.0, 1.0, 0.0, 0.0, 9.6, 33.0, 0.35, 0.0, 0.0, 100.0, 200.0, 6.0, 100.0, 476.0, 0.0 } },
	{ "rifle-556", { 4200.0, 6500.0, 0.55, 1400.0, 20.0, 0.0, 0.7,
	    4.0, 5.70, 23.0, 930.0, 950.0, 1.0, 0.0, 6.0, 9.6, 44.7, 0.45, 0.30, 5.5, 60.0, 750.0, 30.0, 100.0, 178.0, 0.0 } },
	{ "rifle-308", { 4500.0, 7500.0, 0.65, 900.0, 20.0, 0.0, 0.7,
	    11.3, 7.82, 32.0, 800.0, 1300.0, 1.0, 0.0, 11.5, 11.9, 51.2, 0.45, 0.45, 5.0, 70.0, 650.0, 20.0, 100.0, 305.0, 0.0 } },
	{ "shotgun-12", { 3300.0, 6500.0, 1.05, 1000.0, 7.0, 0.0, 0.7,
	    3.5, 8.4, 8.4, 400.0, 190.0, 9.0, 1.7, 9.0, 20.3, 60.0, 0.60, 0.0, 0.0, 400.0, 100.0, 6.0, 30.0, 0.0, 0.0 } },
	{ "pistol-9mm-suppressed", { 150.0, 210.0, 0.7, 70.0, 6.0, 0.0, 1.0,
	    9.5, 9.01, 16.5, 300.0, 900.0, 1.0, 0.0, 3.9, 9.6, 19.0, 0.35, 0.35, 4.0, 48.0, 1000.0, 17.0, 100.0, 250.0, 0.0 } },
	{ "rifle-556-suppressed", { 330.0, 480.0, 1.0, 110.0, 8.0, 0.0, 1.0,
	    4.0, 5.70, 23.0, 930.0, 950.0, 1.0, 0.0, 6.0, 9.6, 44.7, 0.45, 0.30, 6.0, 55.0, 800.0, 30.0, 100.0, 178.0, 0.0 } },
	/* the cartridge of rifle-308 out of a heavier gun with a longer barrel, whose bolt is heard */
	{ "machine-gun-762", { 4400.0, 7300.0, 0.65, 900.0, 20.0, 0.0, 1.0,
	    9.5, 7.82, 29.0, 840.0, 1100.0, 1.0, 0.0, 11.5, 11.9, 51.2, 0.45, 1.2, 8.0, 60.0, 750.0, 100.0, 100.0, 305.0, 0.0 } }
};

static const gchar *const preset_names[] = {
	"pistol-9mm", "pistol-45", "revolver-357", "rifle-556", "rifle-308", "shotgun-12", "pistol-9mm-suppressed",
	"rifle-556-suppressed", "machine-gun-762", NULL
};

enum
{
	PROP_0,
	PROP_PRESET,
	PROP_NUMBERS
};

G_DEFINE_FINAL_TYPE (LrgShotProfile, lrg_shot_profile, G_TYPE_OBJECT)
G_DEFINE_BOXED_TYPE (LrgShotCrack, lrg_shot_crack, lrg_shot_crack_copy, lrg_shot_crack_free)

static gdouble *
number (LrgShotProfile *self,
        guint           i)
{
	return (gdouble *) ((guint8 *) &self->n + fields[i].offset);
}

static gboolean
use_preset (LrgShotProfile *self,
            const gchar    *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (presets); i++)
	{
		if (g_strcmp0 (presets[i].name, name) != 0)
			continue;
		self->n = presets[i].n;
		g_free (self->preset);
		self->preset = g_strdup (name);
		return TRUE;
	}
	return FALSE;
}

static void
lrg_shot_profile_finalize (GObject *object)
{
	g_free (LRG_SHOT_PROFILE (object)->preset);
	G_OBJECT_CLASS (lrg_shot_profile_parent_class)->finalize (object);
}

static void
lrg_shot_profile_get_property (GObject    *object,
                               guint       prop_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
	LrgShotProfile *self = LRG_SHOT_PROFILE (object);

	if (prop_id == PROP_PRESET)
		g_value_set_string (value, self->preset);
	else if (prop_id >= PROP_NUMBERS && prop_id < PROP_NUMBERS + N_FIELDS)
		g_value_set_double (value, *number (self, prop_id - PROP_NUMBERS));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_shot_profile_set_property (GObject      *object,
                               guint         prop_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
	LrgShotProfile *self = LRG_SHOT_PROFILE (object);

	if (prop_id == PROP_PRESET)
	{
		const gchar *name = g_value_get_string (value);

		if (name != NULL && *name != '\0' && !use_preset (self, name))
			g_warning ("LrgShotProfile: no preset is called \"%s\"", name);
	}
	else if (prop_id >= PROP_NUMBERS && prop_id < PROP_NUMBERS + N_FIELDS)
		*number (self, prop_id - PROP_NUMBERS) = g_value_get_double (value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_shot_profile_class_init (LrgShotProfileClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	guint         i;

	object_class->finalize = lrg_shot_profile_finalize;
	object_class->get_property = lrg_shot_profile_get_property;
	object_class->set_property = lrg_shot_profile_set_property;

	/**
	 * LrgShotProfile:preset:
	 *
	 * The preset it began with.  Setting it sets every number.
	 *
	 * Since: 0.36
	 */
	g_object_class_install_property (object_class, PROP_PRESET,
		g_param_spec_string ("preset", NULL, "The preset it began with", "pistol-9mm",
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
	for (i = 0; i < N_FIELDS; i++)
		g_object_class_install_property (object_class, PROP_NUMBERS + i,
			g_param_spec_double (fields[i].name, NULL, fields[i].blurb, fields[i].min, fields[i].max,
			                     *(const gdouble *) ((const guint8 *) &presets[0].n + fields[i].offset),
			                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
lrg_shot_profile_init (LrgShotProfile *self)
{
	(void) use_preset (self, "pistol-9mm");
}

LrgShotCrack *
lrg_shot_crack_copy (const LrgShotCrack *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_shot_crack_free (LrgShotCrack *self)
{
	g_free (self);
}

LrgShotProfile *
lrg_shot_profile_new (void)
{
	return g_object_new (LRG_TYPE_SHOT_PROFILE, NULL);
}

LrgShotProfile *
lrg_shot_profile_new_preset (const gchar *name)
{
	LrgShotProfile *self = lrg_shot_profile_new ();

	if (!use_preset (self, name))
		g_clear_object (&self);
	return self;
}

/* What the loader would take without a word: words for numbers are 0 to it, a
 * wrong preset is another weapon, and a misspelt property is nothing. */
static gboolean
check_file (const gchar  *path,
            GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	YamlNode             *root;
	YamlMapping          *mapping;
	guint                 k;

	if (!yaml_parser_load_from_file (parser, path, error))
		return FALSE;
	root = yaml_parser_get_root (parser);
	mapping = root != NULL && yaml_node_get_node_type (root) == YAML_NODE_MAPPING ? yaml_node_get_mapping (root) : NULL;
	if (mapping == NULL)
	{
		g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PARSE, "%s: no shot profile in it", path);
		return FALSE;
	}
	for (k = 0; k < yaml_mapping_get_size (mapping); k++)
	{
		const gchar      *key = yaml_mapping_get_key (mapping, k);
		YamlNode         *node = yaml_mapping_get_value (mapping, k);
		const gchar      *value = node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SCALAR ? yaml_node_get_scalar (node) : NULL;
		g_autofree gchar *name = g_strdelimit (g_strdup (key != NULL ? key : ""), "_", '-');
		gchar            *end = NULL;
		gdouble           x;
		guint             i;

		if (g_str_equal (name, "type") || g_str_equal (name, "preset"))
		{
			gboolean known = g_strcmp0 (value, "shot-profile") == 0;

			if (name[0] == 'p')
				known = value != NULL && g_strv_contains (preset_names, value);
			if (known)
				continue;
			g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: %s: \"%s\" is none", path, key,
			             value != NULL ? value : "");
			return FALSE;
		}
		for (i = 0; i < N_FIELDS && !g_str_equal (fields[i].name, name); i++)
			;
		if (i == N_FIELDS)
		{
			g_warning ("%s: a shot profile has no \"%s\"", path, key != NULL ? key : "");
			continue;
		}
		x = value != NULL ? g_ascii_strtod (value, &end) : 0.0;
		if (value == NULL || end == value || *end != '\0' || !(x >= fields[i].min && x <= fields[i].max))
		{
			g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: %s: \"%s\" is no number from %g to %g", path,
			             key, value != NULL ? value : "", fields[i].min, fields[i].max);
			return FALSE;
		}
	}
	return TRUE;
}

LrgShotProfile *
lrg_shot_profile_new_from_file (const gchar  *path,
                                GError      **error)
{
	g_autoptr(LrgDataLoader) loader = NULL;
	g_autoptr(LrgRegistry)   registry = NULL;

	g_return_val_if_fail (path != NULL, NULL);

	if (!check_file (path, error))
		return NULL;

	registry = lrg_registry_new ();
	lrg_registry_register (registry, "shot-profile", LRG_TYPE_SHOT_PROFILE);
	loader = lrg_data_loader_new ();
	lrg_data_loader_set_registry (loader, registry);
	return (LrgShotProfile *) lrg_data_loader_load_typed (loader, LRG_TYPE_SHOT_PROFILE, path, error);
}

const gchar * const *
lrg_shot_profile_list_presets (void)
{
	return preset_names;
}

gdouble
lrg_shot_profile_get (LrgShotProfile *self,
                      const gchar    *property)
{
	guint i;

	g_return_val_if_fail (LRG_IS_SHOT_PROFILE (self) && property != NULL, 0.0);
	for (i = 0; i < N_FIELDS; i++)
		if (g_str_equal (fields[i].name, property))
			return *number (self, i);
	return 0.0;
}

void
lrg_shot_profile_set (LrgShotProfile *self,
                      const gchar    *property,
                      gdouble         value)
{
	guint i;

	g_return_if_fail (LRG_IS_SHOT_PROFILE (self) && property != NULL);
	for (i = 0; i < N_FIELDS; i++)
		if (g_str_equal (fields[i].name, property))
			g_object_set (self, property, CLAMP (value, fields[i].min, fields[i].max), NULL);
}

/* ==========================================================================
 * The muzzle blast
 * ========================================================================== */

/* How much of the loss to the rear there is at an angle: read from the
 * heights of the blasts in Maher's figures 5 (.308) and 9 (9 mm), which agree
 * when each is divided by its loss at 180 degrees. */
static gdouble
rear_share (gdouble degrees)
{
	static const gdouble at[] = { 0.0, 30.0, 50.0, 65.0, 82.0, 98.0, 114.0, 131.0, 147.0, 164.0, 180.0 };
	static const gdouble share[] = { 0.0, 0.03, 0.08, 0.17, 0.28, 0.37, 0.56, 0.75, 0.88, 0.97, 1.0 };
	guint                i;

	for (i = 1; i < G_N_ELEMENTS (at) - 1 && degrees > at[i]; i++)
		;
	return share[i - 1] + (share[i] - share[i - 1]) * CLAMP ((degrees - at[i - 1]) / (at[i] - at[i - 1]), 0.0, 1.0);
}

/* One blast into @fine, which begins with it, from @start on. */
static void
add_blast (gdouble *fine,
           guint    n,
           gdouble  start,
           gdouble  blast,
           gdouble  spike,
           gdouble  positive,
           gdouble  negative)
{
	/* the area above, and the time the part below needs for the same */
	gdouble area = blast * positive * (1.0 / DECAY - (1.0 - exp (-DECAY)) / (DECAY * DECAY)) + spike * SPIKE_TIME;
	gdouble below = area / (negative * G_E);
	guint   i;

	for (i = 0; i < n; i++)
	{
		gdouble t = (gdouble) i / LRG_SYNTH_FINE - start;
		gdouble p = 0.0;

		if (t < 0.0)
			continue;
		if (t < positive)
			p = blast * (1.0 - t / positive) * exp (-DECAY * t / positive);
		else if (below > 0.0)       /* nothing above needs nothing below */
			p = -negative * (t - positive) / below * exp (1.0 - (t - positive) / below);
		p += spike * exp (-t / SPIKE_TIME);
		fine[i] += p;
	}
}

/* the energy of a blast */
static gdouble
energy_of (gdouble blast,
           gdouble spike,
           gdouble positive,
           gdouble negative)
{
	const guint         n = (guint) (positive * 12.0 * LRG_SYNTH_FINE);
	g_autofree gdouble *p = g_new0 (gdouble, n);
	gdouble             sum = 0.0;
	guint               i;

	add_blast (p, n, 0.0, blast, spike, positive, negative);
	for (i = 0; i < n; i++)
		sum += p[i] * p[i];
	return sum;
}

static gfloat *
make_muzzle (LrgShotProfile *self,
             gdouble         azimuth,
             guint64         seed,
             gboolean        vary,
             guint          *out_n)
{
	const Numbers    *n = &self->n;
	guint64           rng = lrg_dsp_rng_seed (seed);
	gdouble           degrees = CLAMP (fabs (azimuth) * 180.0 / G_PI, 0.0, 180.0);
	gdouble           share = rear_share (degrees);
	gdouble           gain = pow (10.0, -n->rear_loss * share / 20.0) * MEASURED_AT;
	gdouble           spike = MAX (n->spike - n->blast, 0.0) * gain;
	gdouble           positive = n->positive * 1e-3;
	gdouble           blast = n->blast * gain;
	gdouble           negative = n->negative * gain;
	guint             n_fine;
	g_autofree gdouble *fine = NULL;
	gfloat           *out;
	guint             length;
	guint             i;

	/* the spike does not bend round the shooter: gone at 180 degrees */
	spike *= 1.0 - share * share;
	/* "rear-loss" is one of the level, spike and all */
	if (share > 0.0 && blast > 0.0)
	{
		gdouble want = energy_of (n->blast, MAX (n->spike - n->blast, 0.0), positive, n->negative) * gain * gain;
		gdouble fit = sqrt (want / energy_of (blast, spike, positive, negative));

		blast *= fit;
		spike *= fit;
		negative *= fit;
	}
	if (vary)
	{
		gdouble level = pow (10.0, n->variation * lrg_synth_gauss (&rng) / 20.0);
		gdouble longer = exp (0.05 * lrg_synth_gauss (&rng));

		blast *= level;
		negative *= level;
		spike *= level * exp (0.2 * lrg_synth_gauss (&rng));
		positive *= longer;
	}
	length = (guint) (positive * 24.0 * LRG_SYNTH_RATE) + 4u * LRG_AIR_PULSE_LEAD;
	n_fine = length * LRG_SYNTH_OVER;
	fine = g_new0 (gdouble, n_fine);
	add_blast (fine, n_fine, 0.0, blast, spike, positive, negative);

	/* a revolver has a second muzzle beside its cylinder, 76 mm further back
	 * and a little earlier; it is seen from the side */
	if (n->gap > 0.0 && degrees > 60.0)
	{
		gdouble gap = n->blast * MEASURED_AT * n->gap * sin (azimuth) * sin (azimuth) * MIN ((degrees - 60.0) / 20.0, 1.0);

		if (gap > 1.0)
		{
			/* how much earlier than the muzzle it is heard */
			guint               early = (guint) ((0.0003 - 0.076 * cos (azimuth) / LRG_AIR_C) * LRG_SYNTH_FINE);
			g_autofree gdouble *both = g_new0 (gdouble, n_fine);

			add_blast (both, n_fine, 0.0, gap, gap, positive * 0.6, gap * 0.4);
			for (i = early; i < n_fine; i++)
				both[i] += fine[i - early];
			memcpy (fine, both, sizeof (gdouble) * n_fine);
		}
	}

	/* the turbulent jet behind the blast: the ripple on every waveform */
	if (vary)
	{
		gdouble low = 0.0;
		gdouble high = 0.0;

		for (i = 0; i < n_fine; i++)
		{
			gdouble t = (gdouble) i / LRG_SYNTH_FINE;
			gdouble w = lrg_dsp_rng_noise (&rng);

			low += (w - low) * 0.25;
			high += (low - high) * 0.012;
			fine[i] += 0.16 * blast * (low - high) * (1.0 - exp (-t / (0.5 * positive))) * exp (-t / (3.0 * positive));
		}
	}
	/* ends in silence */
	for (i = n_fine - n_fine / 8; i < n_fine; i++)
		fine[i] *= (gdouble) (n_fine - i) / (n_fine / 8);

	out = g_new0 (gfloat, length);
	lrg_synth_decimate (fine, n_fine, out, length);
	*out_n = length;
	return out;
}

gfloat *
lrg_shot_profile_make_muzzle (LrgShotProfile *self,
                              gdouble         azimuth,
                              guint           shot,
                              guint          *out_n_samples)
{
	g_return_val_if_fail (LRG_IS_SHOT_PROFILE (self) && out_n_samples != NULL, NULL);
	return make_muzzle (self, azimuth, shot, TRUE, out_n_samples);
}

/* Twenty soldiers have the same rifle, and its directivity takes 5 ms: the
 * last ones are kept for all. */
#define KEPT (16)

static struct
{
	GMutex  lock;
	guint   next;
	Numbers of[KEPT];
	gfloat  gains[KEPT][LRG_AIR_PULSE_ANGLES * LRG_AIR_N_BANDS];
} kept;

static gboolean
find_gains (const Numbers *n,
            gfloat        *out_gains)
{
	gboolean found = FALSE;
	guint    i;

	g_mutex_lock (&kept.lock);
	for (i = 0; i < KEPT && !found; i++)
		if (memcmp (&kept.of[i], n, sizeof *n) == 0)
		{
			memcpy (out_gains, kept.gains[i], sizeof kept.gains[i]);
			found = TRUE;
		}
	g_mutex_unlock (&kept.lock);
	return found;
}

static void
keep_gains (const Numbers *n,
            const gfloat  *gains)
{
	g_mutex_lock (&kept.lock);
	kept.of[kept.next] = *n;
	memcpy (kept.gains[kept.next], gains, sizeof kept.gains[0]);
	kept.next = (kept.next + 1u) % KEPT;
	g_mutex_unlock (&kept.lock);
}

void
lrg_shot_profile_get_directivity (LrgShotProfile *self,
                                  gfloat         *out_gains)
{
	enum { LOG2 = 11, SIZE = 1 << LOG2 };
	g_autofree gdouble *re = g_new (gdouble, SIZE);
	g_autofree gdouble *im = g_new (gdouble, SIZE);
	gdouble             front[LRG_AIR_N_BANDS] = { 0.0 };
	guint               a;
	guint               b;
	guint               i;

	g_return_if_fail (LRG_IS_SHOT_PROFILE (self) && out_gains != NULL);

	if (memcmp (&self->gains_for, &self->n, sizeof self->n) == 0)
	{
		memcpy (out_gains, self->gains, sizeof self->gains);
		return;
	}
	if (find_gains (&self->n, out_gains))
	{
		memcpy (self->gains, out_gains, sizeof self->gains);
		self->gains_for = self->n;
		return;
	}
	for (a = 0; a < LRG_AIR_PULSE_ANGLES; a++)
	{
		guint              n;
		g_autofree gfloat *p = make_muzzle (self, G_PI * a / (LRG_AIR_PULSE_ANGLES - 1), 0, FALSE, &n);

		for (i = 0; i < SIZE; i++)
		{
			re[i] = i < n ? p[i] : 0.0;
			im[i] = 0.0;
		}
		lrg_synth_fft (re, im, LOG2, FALSE);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
		{
			gdouble f = lrg_air_band_frequency (b);
			guint   lo = MAX ((guint) (f * G_SQRT2 * 0.5 * SIZE / LRG_SYNTH_RATE + 0.5), 1u);
			guint   hi = MAX ((guint) (f * G_SQRT2 * SIZE / LRG_SYNTH_RATE + 0.5), lo + 1);
			gdouble e = 0.0;

			for (i = lo; i < hi; i++)
				e += re[i] * re[i] + im[i] * im[i];
			if (a == 0)
				front[b] = e;
			out_gains[a * LRG_AIR_N_BANDS + b] = (gfloat) sqrt (e / MAX (front[b], 1e-30));
		}
	}
	keep_gains (&self->n, out_gains);
	memcpy (self->gains, out_gains, sizeof self->gains);
	self->gains_for = self->n;
}

/* ==========================================================================
 * The crack
 * ========================================================================== */

gboolean
lrg_shot_profile_find_crack (LrgShotProfile *self,
                             const gfloat   *muzzle,
                             const gfloat   *direction,
                             gdouble         range,
                             const gfloat   *listener,
                             gdouble         speed_of_sound,
                             LrgShotCrack   *out_crack)
{
	gdouble d[3];
	gdouble length;
	gdouble along = 0.0;
	gdouble square = 0.0;
	gdouble miss;
	gdouble v0;
	gdouble reach;
	gdouble lo = 0.0;
	gdouble hi;
	gdouble s;
	gdouble m;
	gdouble caliber;
	gdouble bullet;
	guint   i;

	g_return_val_if_fail (LRG_IS_SHOT_PROFILE (self), FALSE);
	g_return_val_if_fail (muzzle != NULL && direction != NULL && listener != NULL && out_crack != NULL, FALSE);
	g_return_val_if_fail (speed_of_sound > 0.0, FALSE);

	v0 = self->n.bullet_speed;
	reach = self->n.bullet_reach;
	length = sqrt ((gdouble) direction[0] * direction[0] + (gdouble) direction[1] * direction[1] +
	               (gdouble) direction[2] * direction[2]);
	if (length < 1e-9 || v0 <= speed_of_sound)
		return FALSE;
	for (i = 0; i < 3; i++)
	{
		d[i] = (gdouble) listener[i] - muzzle[i];
		along += d[i] * direction[i] / length;
		square += d[i] * d[i];
	}
	miss = sqrt (MAX (square - along * along, 0.0));

	/* It is heard from where sound and bullet come nearer at the same speed:
	 * c / v = cos of the angle to the listener.  v falls and the angle grows
	 * along the flight, so there is one such place at most. */
	hi = MIN (range, reach * log (v0 / speed_of_sound));
#define TOWARDS(x) (speed_of_sound / (v0 * exp (-(x) / reach)) - (along - (x)) / sqrt ((along - (x)) * (along - (x)) + miss * miss + 1e-12))
	if (hi <= 0.0 || TOWARDS (0.0) > 0.0 || TOWARDS (hi) < 0.0)
		return FALSE;
	for (i = 0; i < 60; i++)
	{
		s = 0.5 * (lo + hi);
		if (TOWARDS (s) > 0.0)
			hi = s;
		else
			lo = s;
	}
#undef TOWARDS
	s = 0.5 * (lo + hi);
	m = v0 * exp (-s / reach) / speed_of_sound;
	caliber = self->n.bullet_diameter * 1e-3;
	bullet = self->n.bullet_length * 1e-3;
	for (i = 0; i < 3; i++)
		out_crack->position[i] = (gfloat) (muzzle[i] + direction[i] / length * s);
	out_crack->delay = reach / v0 * (exp (s / reach) - 1.0);
	out_crack->distance = MAX (sqrt ((along - s) * (along - s) + miss * miss), 0.05);
	out_crack->arrival = out_crack->delay + out_crack->distance / speed_of_sound;
	out_crack->miss = miss;
	out_crack->mach = m;
	miss = MAX (miss, 0.05);     /* the far field begins some calibres off */
	m = MAX (m * m - 1.0, 1e-3);
	out_crack->peak = 0.53 * LRG_AIR_P0 * pow (m, 0.125) * caliber / (pow (miss, 0.75) * pow (bullet, 0.25));
	out_crack->duration = 1.82 * out_crack->mach * pow (miss, 0.25) * caliber /
	                      (speed_of_sound * pow (m, 0.375) * pow (bullet, 0.25));
	return TRUE;
}

gfloat *
lrg_shot_profile_make_crack (LrgShotProfile     *self,
                             const LrgShotCrack *crack,
                             guint              *out_n_samples)
{
	guint               n;
	g_autofree gdouble *fine = NULL;
	gdouble             peak;
	gdouble             length;
	gfloat             *out;
	guint               i;
	guint               k;

	g_return_val_if_fail (LRG_IS_SHOT_PROFILE (self) && crack != NULL && out_n_samples != NULL, NULL);

	/* all of it: that of a large shell takes some milliseconds */
	n = MAX ((guint) (CLAMP (crack->duration, 0.0, 0.1) * LRG_SYNTH_RATE) + 4u * LRG_AIR_PULSE_LEAD, 128u);
	fine = g_new0 (gdouble, n * LRG_SYNTH_OVER);
	peak = crack->peak * crack->distance;
	length = CLAMP (crack->duration, 0.0, 0.1) * LRG_SYNTH_FINE;
	for (i = 0; i < n * LRG_SYNTH_OVER; i++)
	{
		gdouble sum = 0.0;

		/* the mean over the sample: both fronts are steeper than one */
		for (k = 0; k < 8; k++)
		{
			gdouble t = i + (k + 0.5) / 8.0;

			if (t < length)
				sum += peak * (1.0 - 2.0 * t / length);
		}
		fine[i] = sum / 8.0;
	}
	out = g_new0 (gfloat, n);
	lrg_synth_decimate (fine, n * LRG_SYNTH_OVER, out, n);
	*out_n_samples = n;
	return out;
}

/* ==========================================================================
 * The action, and all together
 * ========================================================================== */

gfloat *
lrg_shot_profile_make_action (LrgShotProfile *self,
                              guint           shot,
                              guint          *out_n_samples)
{
	const Numbers *n;
	gfloat        *out;
	guint          length;
	guint          i;
	guint          k;

	g_return_val_if_fail (LRG_IS_SHOT_PROFILE (self) && out_n_samples != NULL, NULL);

	*out_n_samples = 0;
	n = &self->n;
	if (n->action_mass <= 0.0 || n->action_speed <= 0.0)
		return NULL;
	length = (guint) ((n->action_time * 1e-3 + 0.05) * LRG_SYNTH_RATE);
	out = g_new0 (gfloat, length);
	for (k = 0; k < 2; k++)
	{
		/* on something hard that is no sheet: a frame neither rings nor
		 * shakes much air */
		LrgImpact          blow;
		g_autofree gfloat *part = NULL;
		guint              n_part;
		guint              at = (guint) (n->action_time * 1e-3 * (k == 0 ? 0.35 : 1.0) * LRG_SYNTH_RATE);

		lrg_impact_init (&blow, LRG_IMPACT_BODY_BLOCK, LRG_IMPACT_MATERIAL_METAL, LRG_IMPACT_MATERIAL_CONCRETE);
		/* the frame gives way: about as heavy as what hits it */
		blow.mass = 0.5 * n->action_mass;
		blow.speed = n->action_speed * (k == 0 ? 1.0 : 0.7);
		blow.size = 0.15;
		blow.seed = shot * 2u + k + 1u;
		part = lrg_impact_synthesize (&blow, &n_part);
		for (i = 0; i < n_part && at + i < length; i++)
			out[at + i] += part[i];
	}
	*out_n_samples = length;
	return out;
}

GPtrArray *
lrg_shot_profile_make_sounds (LrgShotProfile *self,
                              const gfloat   *muzzle,
                              const gfloat   *direction,
                              gdouble         range,
                              const gfloat   *listener,
                              gdouble         time,
                              guint           shot)
{
	const gdouble lead = (gdouble) LRG_AIR_PULSE_LEAD / LRG_AIR_PULSE_RATE;
	GPtrArray    *sounds;
	gfloat        gains[LRG_AIR_PULSE_ANGLES * LRG_AIR_N_BANDS];
	gfloat       *p;
	guint         n;
	LrgAirPulse  *sound;
	LrgShotCrack  crack;

	g_return_val_if_fail (LRG_IS_SHOT_PROFILE (self), NULL);
	g_return_val_if_fail (muzzle != NULL && direction != NULL, NULL);

	sounds = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_air_pulse_unref);
	p = lrg_shot_profile_make_muzzle (self, 0.0, shot, &n);
	sound = lrg_air_pulse_new (LRG_AIR_PULSE_MUZZLE, p, n, muzzle, time - lead);
	lrg_shot_profile_get_directivity (self, gains);
	lrg_air_pulse_set_directivity (sound, direction, gains);
	g_ptr_array_add (sounds, sound);
	g_free (p);

	if (listener != NULL && lrg_shot_profile_find_crack (self, muzzle, direction, range, listener, LRG_AIR_C, &crack))
	{
		p = lrg_shot_profile_make_crack (self, &crack, &n);
		g_ptr_array_add (sounds, lrg_air_pulse_new (LRG_AIR_PULSE_CRACK, p, n, crack.position, time + crack.delay - lead));
		g_free (p);
	}
	p = lrg_shot_profile_make_action (self, shot, &n);
	if (p != NULL)
		g_ptr_array_add (sounds, lrg_air_pulse_new (LRG_AIR_PULSE_ACTION, p, n, muzzle, time - lead));
	g_free (p);
	return sounds;
}
