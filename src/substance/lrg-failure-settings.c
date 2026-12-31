/* lrg-failure-settings.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-failure-settings-private.h"
#include "lrg-substance-parts.h"
#include "lrg-substance-private.h"

#define N_PARTS   (6u)
#define N_FACTORS (3u)

struct _LrgFailureSettings
{
	GObject          parent_instance;
	LrgFailureSwitch parts[N_PARTS];
	gdouble          factors[N_FACTORS];         /* 0: as above */
	gdouble          constants[N_FAILURE_K];     /* NaN: as above */
	guint            serial;
	guint            stamp[5];                   /* what it was found from, for the next time */
};

G_DEFINE_FINAL_TYPE (LrgFailureSettings, lrg_failure_settings, G_TYPE_OBJECT)

static const struct
{
	const gchar *name;
	gdouble      value;
	gdouble      low;
	gdouble      high;
	const gchar *meaning;
} constants[] = {
	{ "flatten-most", 3.0, 1.0, 10.0, "how much larger the face of a soft bullet gets at most (a guess, some 1.7 times as wide)" },
	{ "flat-bounce", 3.0, 0.0, 100.0, "how fast a bullet that flattened loses its bounce (a guess)" },
	{ "sheet-until", 0.25, 0.0, 10.0, "thickness by calibre up to which a metal is a sheet that tears (Woodward 1978)" },
	{ "plate-from", 0.5, 0.0, 10.0, "and from which on it is a plate that is squeezed aside; between them between (a guess)" },
	{ "rate-most", 1000.0, 0.0, 1e9, "1/s from which on heat takes back what haste gives a sheet (a guess)" },
	{ "wood-speed-strength", 1.8, 0.01, 100.0, "what wood bears of a bullet, by its hardness (Sanborn et al. 2019)" },
	{ "wood-blow", 3.0, 1.0, 100.0, "what it takes to break wood through, by what its first fibre takes (a guess)" },
	{ "cloth-curve", 1.193, 0.01, 100.0, "of Cunniff's curve for cloth (fitted to a bullet and a fragment of US patent 7968475)" },
	{ "cloth-curve-power", 0.146, 0.0, 3.0, "the same, its power" },
	{ "cloth-point", 0.7, 0.01, 1.0, "how much less cloth stops a point (a guess)" },
	{ "thread-by-cloth", 2.5, 0.1, 100.0, "strength of a thread by that of its cloth, by weight: half lie along, a fifth goes in weaving (a guess)" },
	{ "cloth-reach", 1.0, 0.0, 100.0, "calibres of a thread to each side that a fast bullet stretches until it breaks (a guess)" },
	{ "bone-strength", 0.94, 0.01, 100.0, "what compact bone bears of a bullet, by its compressive strength (from the law in Di Mizio et al. 2012)" },
	{ "bone-breaks-in", 60.0, 0.0, 1000.0, "m/s below which nothing gets into bone (the same; Griffiths and Clasper have 61)" },
	{ "bone-drag", 0.3, 0.0, 100.0, "how much of the push of what is thrown aside a bullet feels in bone (fitted to pig ribs, PMC7295711)" },
	{ "bone-bevel", 1.0, 0.0, 3.0, "how much wider bone breaks out behind on each side, by its thickness (a guess)" },
	{ "rubber-closes", 1.1, 0.0, 1.5, "how much of a hole what stretches takes back (a guess)" },
	{ "rubber-cut", 0.6, 0.0, 10.0, "length of the cut that stays in rubber, in calibres (a guess)" },
	{ "glass-crushed", 0.5, 0.001, 10.0, "what broken glass bears, by whole glass (after Osnes et al. 2021)" },
	{ "glass-hole", 2.4, 1.0, 100.0, "widest hole in glass in calibres (Waghmare et al. 2004)" },
	{ "glass-cone", 1.5, 0.0, 100.0, "how the cone in glass widens, by its depth" },
	{ "crack-count", 4.0, 0.0, 100.0, "of cracks in glass by the root of the speed (Vandenberghe et al. 2013)" },
	{ "crack-most", 24.0, 0.0, 48.0, "most cracks of one hit" },
	{ "crack-speed", 0.29, 0.0, 1.0, "of cracks by that of sound (Rayleigh waves, some half of theirs)" },
	{ "crumb-size", 0.0079, 1e-4, 1.0, "m, a crumb of glass with 100 MPa locked in (EN 12150-1)" },
	{ "shard-share", 1.0 / 6.0, 0.0, 1.0, "weight of a shard that swings at its edge, felt at its tip (a triangle)" },
	{ "ndrc", 3.8e-5, 1e-9, 1.0, "of the NDRC's rule for concrete (1946)" },
	{ "crater-slope", 1.7320508075688772, 0.0, 100.0, "of craters in stone: 60 degrees off the axis" },
	{ "crater-depth", 2.0, 0.0, 100.0, "of the crater in front, in calibres (Forrestal et al. 1994)" },
	{ "concrete-rest", 0.733, 0.01, 10.0, "power of the speed that is left behind concrete (UFC 4-023-07, 5-9)" },
	{ "scab-share", 0.65, 0.0, 1.0, "of what is left of a slab that breaks off behind (a guess)" },
	{ "blast-dent", 0.48, 0.0, 100.0, "of plates under a blast (Nurick and Martin 1989)" },
	{ "blast-dent-rest", 0.277, 0.0, 100.0, "the same, what is there at nothing" },
	{ "tear-share", 0.35, 0.001, 1.0, "of its stretch at which a plate tears at its edge (a guess)" },
	{ "char-rate", 0.65e-3 / 60.0, 0.0, 1.0, "m/s, of softwood in a fire (EN 1995-1-2)" },
	{ "buckle-held", 6.97, 0.01, 100.0, "of a plate that is held at its edges (Bryan 1891)" },
	{ "buckle-free", 4.0, 0.01, 100.0, "of one that lies on them" },
	{ "dust-of-craters", 0.05, 0.0, 1.0, "of what breaks out of stone hangs in the air (a guess)" },
	{ "dust-of-splinters", 0.02, 0.0, 1.0, "of what breaks out of wood and glass (a guess)" },
	{ "body-hole", 0.02, 1e-3, 100.0, "m, radius of a hole that bodies fall through" },
	{ "wood-drag", 0.55, 0.0, 100.0, "how much of the push of what is thrown aside a bullet feels in wood (Sanborn et al. 2019)" },
	{ "soft-drag", 1.0, 0.0, 100.0, "the same in what is soft (a guess)" },
	{ "tumble-neck", 19.0, 0.0, 1e6, "calibres a slender pointed bullet goes nose first in gelatine (Fackler 1988: 15 cm of 7.62 mm)" },
	{ "tumble-turn", 0.5, 0.0, 1e6, "of that way it takes to turn sideways (a guess)" },
	{ "tumble-slender", 2.5, 0.0, 1e6, "length by calibre from which on one tumbles (a guess)" },
	{ "petal-share", 1.0 / 3.0, 0.0, 1.0, "of the weight of petals and plugs that a bullet brings to its speed (Lambert and Jonas 1976)" },
	{ "backed", 1.5, 1.0, 100.0, "how much more metal bears with something solid behind it (a guess)" },
	{ "rim-share", 0.05, 0.0, 1.0, "of a hole in metal that breaks off its rim (a guess)" },
	{ "weak-below", 14e6, 0.0, 1e12, "Pa, compressive strength below which stone is weaker than any concrete the NDRC shot at" },
	{ "weak-strength", 6.5, 0.01, 1000.0, "what weak stone bears of a bullet, by that strength (as concrete that just stops 9 mm, UFC 4-023-07)" },
	{ "weak-drag", 0.55, 0.0, 100.0, "how much of the push of what is thrown aside a bullet feels in it (as in wood)" },
	{ "nose-flat", 0.72, 0.01, 100.0, "of the NDRC's rule" },
	{ "nose-round", 0.84, 0.01, 100.0, "of the NDRC's rule" },
	{ "nose-pointed", 1.14, 0.01, 100.0, "of the NDRC's rule" },
	{ "through-rise", 3.19, 0.01, 1000.0, "thickness a bullet gets through by its depth, both in calibres: this times the depth" },
	{ "through-bend", 0.718, 0.0, 1.1, "less this times its square, up to a depth of 1.35" },
	{ "through-from", 1.32, 0.0, 1000.0, "after it this" },
	{ "through-slope", 1.24, 0.01, 1000.0, "and this times the depth (Army Corps of Engineers 1946)" },
	{ "scab-rise", 7.91, 0.01, 1000.0, "the same for the thickness nothing breaks off behind, up to 0.65" },
	{ "scab-bend", 5.06, 0.0, 1000.0, "less this times its square" },
	{ "scab-from", 2.12, 0.0, 1000.0, "after it this" },
	{ "scab-slope", 1.36, 0.01, 1000.0, "and this times the depth" },
	{ "slide-rubs", 0.3, 0.0, 10.0, "friction of a bullet that slides off (a guess)" },
	{ "bounce-metal", 0.1, 0.0, 1.0, "speed that comes back, by that a bullet came with, of metal (a guess, as all of these)" },
	{ "bounce-rubber", 0.5, 0.0, 1.0, "of what is soft" },
	{ "bounce-wood", 0.1, 0.0, 1.0, "of wood" },
	{ "bounce-cloth", 0.05, 0.0, 1.0, "of cloth" },
	{ "bounce-glass", 0.6, 0.0, 1.0, "of glass that stays whole" },
	{ "bounce-stone", 0.3, 0.0, 1.0, "of stone that stays whole" },
	{ "bounce-broken", 0.1, 0.0, 1.0, "of glass and stone that broke" },
	{ "blow-backed", 0.3, 0.0, 1.0, "the same after a blow on what lies on something solid" },
	{ "blow-bent", 0.2, 0.0, 1.0, "on what stayed bent" },
	{ "blow-whole", 0.6, 0.0, 1.0, "on what only sprang" },
	{ "blow-stiff", 0.5, 0.0, 1.0, "on what is brittle and stayed whole" },
	{ "blow-cracked", 0.2, 0.0, 1.0, "on what cracked" },
	{ "chip-speed", 0.05, 0.0, 1.0, "of chips of wood and glass that jump back, by that of the bullet (a guess)" },
	{ "stone-chip-speed", 0.03, 0.0, 1.0, "of chips of stone (a guess)" },
	{ "drag-flat", 2.0, 0.0, 100.0, "how much of the push of what is thrown aside a flat front feels in thick metal, sand and glass (a face)" },
	{ "drag-round", 1.0, 0.0, 100.0, "a round one (half a ball; Forrestal and Warren)" },
	{ "drag-pointed", 0.2, 0.0, 100.0, "a pointed one (an ogive of three calibres)" },
	{ "loose-strength", 1.0 / 3.0, 0.0, 100.0, "what sand and earth bear of a bullet, by their stiffness (cone tests, Robertson and Campanella 1983)" },
	{ "shell-holds", 1.2, 0.0, 100.0, "how much more than it bears itself has to press on a bullet until its core goes on alone (a guess)" },
	{ "core-breaks", 1.0, 0.0, 100.0, "hardness of a face by that of a hard core from which on the core breaks at 800 m/s (a guess)" },
	{ "core-crumbles", 1.8, 0.0, 100.0, "and from which on nothing of it stays whole (a guess: hard steel on alumina)" },
	{ "ceramic-spacing", 0.05, 0.0, 1.0, "m round a hit within which armour of ceramic is broken and bears a third (a guess; NIJ 0101.06 keeps shots 5 cm apart)" }
};

G_STATIC_ASSERT (G_N_ELEMENTS (constants) == N_FAILURE_K);

static const gchar *const part_names[N_PARTS] = { "outcomes", "scars", "through", "splinters", "dust", "everything" };
static const gchar *const factor_names[N_FACTORS] = { "strength", "splinter-amount", "dust-amount" };

/* no two states of any two settings have the same number: caches know them by it */
static void
touch (LrgFailureSettings *self)
{
	static gint last = 0;

	self->serial = (guint) g_atomic_int_add (&last, 1) + 1u;
}

/* ids of the properties: parts, factors, constants */
enum { PROP_0, PROP_PART, PROP_FACTOR = PROP_PART + N_PARTS, PROP_CONSTANTS = PROP_FACTOR + N_FACTORS, N_PROPS };

G_STATIC_ASSERT (N_PROPS - 1u == N_FAILURE_SETTINGS_PROPS);

#define DEFINE_ENUM(function, name, ...) \
GType \
function (void) \
{ \
	static gsize type = 0; \
\
	if (g_once_init_enter (&type)) \
	{ \
		static const GEnumValue values[] = { __VA_ARGS__, { 0, NULL, NULL } }; \
\
		g_once_init_leave (&type, g_enum_register_static (name, values)); \
	} \
	return (GType) type; \
}

DEFINE_ENUM (lrg_failure_switch_get_type, "LrgFailureSwitch",
             { LRG_FAILURE_SWITCH_AS_ABOVE, "LRG_FAILURE_SWITCH_AS_ABOVE", "as-above" },
             { LRG_FAILURE_SWITCH_OFF, "LRG_FAILURE_SWITCH_OFF", "off" },
             { LRG_FAILURE_SWITCH_ON, "LRG_FAILURE_SWITCH_ON", "on" })
DEFINE_ENUM (lrg_failure_part_get_type, "LrgFailurePart",
             { LRG_FAILURE_PART_OUTCOMES, "LRG_FAILURE_PART_OUTCOMES", "outcomes" },
             { LRG_FAILURE_PART_SCARS, "LRG_FAILURE_PART_SCARS", "scars" },
             { LRG_FAILURE_PART_THROUGH, "LRG_FAILURE_PART_THROUGH", "through" },
             { LRG_FAILURE_PART_SPLINTERS, "LRG_FAILURE_PART_SPLINTERS", "splinters" },
             { LRG_FAILURE_PART_DUST, "LRG_FAILURE_PART_DUST", "dust" },
             { LRG_FAILURE_PART_EVERYTHING, "LRG_FAILURE_PART_EVERYTHING", "everything" })

/* ==========================================================================
 * Constants
 * ========================================================================== */

static gint
find_constant (const gchar *name)
{
	guint i;

	for (i = 0; name != NULL && i < N_FAILURE_K; i++)
		if (strcmp (constants[i].name, name) == 0)
			return (gint) i;
	return -1;
}

gdouble
_lrg_failure_settings_k (LrgFailureSettings *self,
                         FailureK            k)
{
	return self != NULL && !isnan (self->constants[k]) ? self->constants[k] : constants[k].value;
}

static gdouble
factor (LrgFailureSettings *self,
        guint               i)
{
	return self != NULL && self->factors[i] > 0.0 ? self->factors[i] : 1.0;
}

gdouble
_lrg_failure_settings_strength (LrgFailureSettings *self)
{
	return factor (self, 0);
}

gdouble
_lrg_failure_settings_splinter_amount (LrgFailureSettings *self)
{
	return factor (self, 1);
}

gdouble
_lrg_failure_settings_dust_amount (LrgFailureSettings *self)
{
	return factor (self, 2);
}

guint
_lrg_failure_settings_serial (LrgFailureSettings *self)
{
	return self != NULL ? self->serial : 0u;
}

gboolean
_lrg_failure_settings_any (LrgFailureSettings *self)
{
	guint i;

	for (i = 0; self != NULL && i < LRG_FAILURE_PART_EVERYTHING; i++)
		if (self->parts[i] == LRG_FAILURE_SWITCH_ON)
			return TRUE;
	return FALSE;
}

gchar **
lrg_failure_settings_list_constants (void)
{
	gchar **out = g_new0 (gchar *, N_FAILURE_K + 1u);
	guint   i;

	for (i = 0; i < N_FAILURE_K; i++)
		out[i] = g_strdup (constants[i].name);
	return out;
}

const gchar *
lrg_failure_settings_describe_constant (const gchar *name,
                                        gdouble     *value)
{
	const gint i = find_constant (name);

	if (value != NULL)
		*value = i >= 0 ? constants[i].value : NAN;
	return i >= 0 ? constants[i].meaning : NULL;
}

gboolean
lrg_failure_settings_set_constant (LrgFailureSettings *self,
                                   const gchar        *name,
                                   gdouble             value)
{
	const gint i = find_constant (name);

	g_return_val_if_fail (LRG_IS_FAILURE_SETTINGS (self), FALSE);
	if (i < 0 || (!isnan (value) && !(value >= constants[i].low && value <= constants[i].high)))
		return FALSE;
	self->constants[i] = value;
	touch (self);
	return TRUE;
}

gdouble
lrg_failure_settings_get_constant (LrgFailureSettings *self,
                                   const gchar        *name)
{
	const gint i = find_constant (name);

	g_return_val_if_fail (self == NULL || LRG_IS_FAILURE_SETTINGS (self), NAN);
	return i >= 0 ? _lrg_failure_settings_k (self, (FailureK) i) : NAN;
}

/* "wood-blow 2, crack-most 12": all others are as above again */
static void
read_constants (LrgFailureSettings *self,
                const gchar        *text)
{
	g_autofree gchar *plain = g_strdelimit (g_strdup (text != NULL ? text : ""), ",;:=\n\t", ' ');
	g_auto(GStrv)     words = g_strsplit (plain, " ", -1);
	const gchar      *name = NULL;
	guint             i;

	for (i = 0; i < N_FAILURE_K; i++)
		self->constants[i] = NAN;
	for (i = 0; words[i] != NULL; i++)
	{
		gchar  *end = NULL;
		gdouble value;

		if (*words[i] == '\0')
			continue;
		if (name == NULL)
		{
			name = words[i];
			continue;
		}
		value = g_ascii_strtod (words[i], &end);
		if (end == words[i] || *end != '\0' || !isfinite (value) || !lrg_failure_settings_set_constant (self, name, value))
			g_warning ("LrgFailureSettings: \"%s %s\" is no constant with a sensible value", name, words[i]);
		name = NULL;
	}
	if (name != NULL)
		g_warning ("LrgFailureSettings: %s has no value", name);
}

static gchar *
write_constants (LrgFailureSettings *self)
{
	GString *out = g_string_new (NULL);
	gchar    number[G_ASCII_DTOSTR_BUF_SIZE];
	guint    i;

	for (i = 0; i < N_FAILURE_K; i++)
		if (!isnan (self->constants[i]))
			g_string_append_printf (out, "%s%s %s", out->len > 0 ? ", " : "", constants[i].name,
			                        g_ascii_dtostr (number, sizeof number, self->constants[i]));
	if (out->len == 0)
	{
		g_string_free (out, TRUE);
		return NULL;
	}
	return g_string_free (out, FALSE);
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_failure_settings_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgFailureSettings *self = LRG_FAILURE_SETTINGS (object);

	if (prop_id >= PROP_PART && prop_id < PROP_FACTOR)
		g_value_set_enum (value, self->parts[prop_id - PROP_PART]);
	else if (prop_id >= PROP_FACTOR && prop_id < PROP_CONSTANTS)
		g_value_set_double (value, self->factors[prop_id - PROP_FACTOR]);
	else if (prop_id == PROP_CONSTANTS)
		g_value_take_string (value, write_constants (self));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_failure_settings_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgFailureSettings *self = LRG_FAILURE_SETTINGS (object);

	if (prop_id >= PROP_PART && prop_id < PROP_FACTOR)
		self->parts[prop_id - PROP_PART] = g_value_get_enum (value);
	else if (prop_id >= PROP_FACTOR && prop_id < PROP_CONSTANTS)
		self->factors[prop_id - PROP_FACTOR] = g_value_get_double (value);
	else if (prop_id == PROP_CONSTANTS)
		read_constants (self, g_value_get_string (value));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	touch (self);
}

void
_lrg_failure_settings_install (GObjectClass *klass,
                               guint         first)
{
	static const gchar *const about_parts[N_PARTS] = {
		"Bullets and blows fare as the material lets them", "It keeps dents, holes, craters and cracks, and can fall to pieces",
		"Bullets go on through it with what is left of them", "Pieces fly off, with weight", "What crumbles makes dust",
		"Things without a failure-panel3d take part when their weight3d says what they are made of"
	};
	static const gchar *const about_factors[N_FACTORS] = {
		"What it bears, by what it really bears; 0: as above, else 1", "How many pieces, by the usual number; 0: as above, else 1",
		"How much dust, by the real amount; 0: as above, else 1"
	};
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	guint             i;

	for (i = 0; i < N_PARTS; i++)
		g_object_class_install_property (klass, first + i, g_param_spec_enum (part_names[i], NULL, about_parts[i], LRG_TYPE_FAILURE_SWITCH,
		                                                                     LRG_FAILURE_SWITCH_AS_ABOVE, rw));
	for (i = 0; i < N_FACTORS; i++)
		g_object_class_install_property (klass, first + N_PARTS + i, g_param_spec_double (factor_names[i], NULL, about_factors[i], 0.0, 1000.0, 0.0, rw));
	g_object_class_install_property (klass, first + N_PARTS + N_FACTORS,
	                                 g_param_spec_string ("constants", NULL, "Constants of the laws that are not the real ones: \"wood-blow 2, crack-most 12\"", NULL, rw));
}

static void
lrg_failure_settings_class_init (LrgFailureSettingsClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	_lrg_failure_settings_learn ();
	object_class->get_property = lrg_failure_settings_get_property;
	object_class->set_property = lrg_failure_settings_set_property;
	_lrg_failure_settings_install (object_class, PROP_PART);
}

static void
lrg_failure_settings_init (LrgFailureSettings *self)
{
	guint i;

	touch (self);
	for (i = 0; i < N_FAILURE_K; i++)
		self->constants[i] = NAN;
}

LrgFailureSettings *
lrg_failure_settings_new (void)
{
	return g_object_new (LRG_TYPE_FAILURE_SETTINGS, NULL);
}

/* of each value the first that is said */
static LrgFailureSettings *
resolve (LrgFailureSettings *const *from,
         guint                      n)
{
	LrgFailureSettings *out = lrg_failure_settings_new ();
	guint               i;
	guint               k;

	for (i = 0; i < N_PARTS; i++)
	{
		for (k = 0; k < n && out->parts[i] == LRG_FAILURE_SWITCH_AS_ABOVE; k++)
			if (from[k] != NULL)
				out->parts[i] = from[k]->parts[i];
		if (out->parts[i] == LRG_FAILURE_SWITCH_AS_ABOVE)
			out->parts[i] = LRG_FAILURE_SWITCH_OFF;
	}
	for (i = 0; i < N_FACTORS; i++)
	{
		for (k = 0; k < n && !(out->factors[i] > 0.0); k++)
			if (from[k] != NULL)
				out->factors[i] = from[k]->factors[i];
		if (!(out->factors[i] > 0.0))
			out->factors[i] = 1.0;
	}
	for (i = 0; i < N_FAILURE_K; i++)
		for (k = 0; k < n && isnan (out->constants[i]); k++)
			if (from[k] != NULL)
				out->constants[i] = from[k]->constants[i];
	return out;
}

LrgFailureSettings *
lrg_failure_settings_new_resolved (LrgFailureSettings *thing,
                                   LrgFailureSettings *level,
                                   LrgFailureSettings *project)
{
	LrgFailureSettings *const from[3] = { thing, level, project };

	return resolve (from, 3);
}

/* ==========================================================================
 * The switch all parts of materials share
 * ========================================================================== */

#define PART "breaking"

void
_lrg_failure_settings_learn (void)
{
	static const gchar *const meanings[N_PARTS] = {
		"1: bullets and blows fare as the material lets them", "1: things keep dents, holes, craters and cracks", "1: bullets go on through",
		"1: pieces fly off", "1: what crumbles makes dust", "1: all things take part whose weight3d says what they are made of"
	};
	static gsize once = 0;
	guint        i;

	if (!g_once_init_enter (&once))
		return;
	for (i = 0; i < N_PARTS; i++)
		lrg_substance_part_register_setting (PART, part_names[i], NULL, 1.0, meanings[i]);
	lrg_substance_part_register_setting (PART, factor_names[1], NULL, 1.0, "how many pieces, by the usual number");
	lrg_substance_part_register_setting (PART, factor_names[2], NULL, 1.0, "how much dust, by the real amount");
	for (i = 0; i < N_FAILURE_K; i++)
		lrg_substance_part_register_setting (PART, constants[i].name, NULL, constants[i].value, constants[i].meaning);
	g_once_init_leave (&once, 1);
}

/* What the settings of the part say at @thing and not at those above it, @above; NULL is
 * the game, and @is_top that there is nobody above that. */
static LrgFailureSettings *
said_at (GObject  *thing,
         GObject  *above,
         gboolean  is_top)
{
	LrgFailureSettings *out = lrg_failure_settings_new ();
	guint               i;

	for (i = 0; i < N_PARTS; i++)
	{
		const gboolean own = lrg_substance_part_get_setting (thing, PART, part_names[i]) >= 0.5;
		const gboolean other = is_top || lrg_substance_part_get_setting (above, PART, part_names[i]) >= 0.5;

		if (own != other)
			out->parts[i] = own ? LRG_FAILURE_SWITCH_ON : LRG_FAILURE_SWITCH_OFF;
	}
	for (i = 0; i < N_FACTORS; i++)
	{
		/* its factor is how strong things are */
		const gdouble own = i == 0 ? lrg_substance_part_get_factor (thing, PART) : lrg_substance_part_get_setting (thing, PART, factor_names[i]);
		const gdouble other = is_top ? 1.0 : i == 0 ? lrg_substance_part_get_factor (above, PART) : lrg_substance_part_get_setting (above, PART, factor_names[i]);

		if (own != other && own >= 0.0 && own <= 1000.0)
			out->factors[i] = MAX (own, 1e-6);
	}
	for (i = 0; i < N_FAILURE_K; i++)
	{
		const gdouble own = lrg_substance_part_get_setting (thing, PART, constants[i].name);
		const gdouble other = is_top ? constants[i].value : lrg_substance_part_get_setting (above, PART, constants[i].name);

		if (own != other && own >= constants[i].low && own <= constants[i].high)
			out->constants[i] = own;
	}
	return out;
}

/* what a world and what is above it say, the same for all in it */
typedef struct
{
	guint               generation;
	LrgFailureSettings *level;
	LrgFailureSettings *game;
} Above;

static void
above_free (gpointer data)
{
	g_clear_object (&((Above *) data)->level);
	g_clear_object (&((Above *) data)->game);
	g_free (data);
}

/* The five and "everything" are finer choices beneath the one switch: with it off nothing is
 * on, with it on all that nobody says no to. */
static LrgFailureSettings *
beneath (LrgFailureSettings *const *from,
         guint                      n,
         gboolean                   on)
{
	LrgFailureSettings *out = resolve (from, n);
	guint               i;
	guint               k;

	for (i = 0; i < N_PARTS; i++)
	{
		gboolean said = FALSE;

		for (k = 0; k < n && !said; k++)
			said = from[k] != NULL && from[k]->parts[i] != LRG_FAILURE_SWITCH_AS_ABOVE;
		if (!on)
			out->parts[i] = LRG_FAILURE_SWITCH_OFF;
		else if (!said)
			out->parts[i] = LRG_FAILURE_SWITCH_ON;
	}
	return out;
}

static Above *
above_of (LrgWorld3D *world)
{
	Above      *above = g_object_get_data (G_OBJECT (world), "lrg-failure-above");
	const guint generation = lrg_substance_parts_get_generation ();

	if (above != NULL && above->generation == generation)
		return above;
	above = g_new0 (Above, 1);
	above->generation = generation;
	above->level = said_at (G_OBJECT (world), NULL, FALSE);
	above->game = said_at (NULL, NULL, TRUE);
	g_object_set_data_full (G_OBJECT (world), "lrg-failure-above", above, above_free);
	return above;
}

LrgFailureSettings *
_lrg_failure_settings_find_world (LrgWorld3D *world)
{
	Above                    *above = above_of (world);
	LrgFailureSettings *const from[4] = { lrg_failure_settings_get_level (world), above->level, lrg_failure_settings_get_project (world), above->game };

	return beneath (from, 4, lrg_substance_part_is_on (G_OBJECT (world), PART));
}

LrgFailureSettings *
_lrg_failure_settings_find (LrgEntity3D        *entity,
                            LrgFailureSettings *own,
                            LrgFailureSettings *before)
{
	LrgWorld3D                   *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	LrgFailureSettings           *level = world != NULL ? lrg_failure_settings_get_level (world) : NULL;
	LrgFailureSettings           *project = world != NULL ? lrg_failure_settings_get_project (world) : NULL;
	g_autoptr(LrgFailureSettings) here = NULL;
	Above                        *above = NULL;
	LrgFailureSettings           *out;
	guint                         stamp[5];

	stamp[0] = _lrg_failure_settings_serial (own);
	stamp[1] = _lrg_failure_settings_serial (level);
	stamp[2] = _lrg_failure_settings_serial (project);
	stamp[3] = lrg_substance_parts_get_generation ();
	stamp[4] = world != NULL ? 1u : 0u;
	if (before != NULL && memcmp (stamp, before->stamp, sizeof stamp) == 0)
		return g_object_ref (before);
	if (world != NULL)
	{
		LrgEntity3D *it;

		above = above_of (world);
		/* nearly no thing says anything of its own */
		for (it = entity; it != NULL && here == NULL; it = lrg_entity3d_get_parent (it))
			if (lrg_substance_parts_peek (G_OBJECT (it)) != NULL || _lrg_substance_parts_get_of_file (G_OBJECT (it)) != NULL)
				here = said_at (G_OBJECT (entity), G_OBJECT (world), FALSE);
	}
	{
		LrgFailureSettings *const from[6] = { own, here, level, above != NULL ? above->level : NULL, project, above != NULL ? above->game : NULL };

		out = beneath (from, 6, lrg_substance_part_is_on (entity != NULL ? G_OBJECT (entity) : NULL, PART));
	}
	memcpy (out->stamp, stamp, sizeof stamp);
	return out;
}

void
lrg_failure_settings_set_switch (LrgFailureSettings *self,
                                 LrgFailurePart      part,
                                 LrgFailureSwitch    state)
{
	g_return_if_fail (LRG_IS_FAILURE_SETTINGS (self) && (guint) part < N_PARTS && (guint) state <= LRG_FAILURE_SWITCH_ON);
	self->parts[part] = state;
	touch (self);
}

LrgFailureSwitch
lrg_failure_settings_get_switch (LrgFailureSettings *self,
                                 LrgFailurePart      part)
{
	g_return_val_if_fail (LRG_IS_FAILURE_SETTINGS (self) && (guint) part < N_PARTS, LRG_FAILURE_SWITCH_AS_ABOVE);
	return self->parts[part];
}

gboolean
lrg_failure_settings_is_on (LrgFailureSettings *self,
                            LrgFailurePart      part)
{
	g_return_val_if_fail ((guint) part < N_PARTS, FALSE);
	return self != NULL && self->parts[part] == LRG_FAILURE_SWITCH_ON;
}

void
lrg_failure_settings_set_all (LrgFailureSettings *self,
                              LrgFailureSwitch    state)
{
	guint i;

	for (i = 0; i < LRG_FAILURE_PART_EVERYTHING; i++)
		lrg_failure_settings_set_switch (self, (LrgFailurePart) i, state);
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static gboolean
wrong (GError     **error,
       const gchar *name)
{
	g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "failure: %s makes no sense", name);
	return FALSE;
}

static gboolean
read_number (YamlNode *node,
             gdouble  *out)
{
	const gchar *text = yaml_node_get_node_type (node) == YAML_NODE_SCALAR ? yaml_node_get_string (node) : NULL;
	gchar       *end = NULL;

	if (text == NULL || *text == '\0')
		return FALSE;
	*out = g_ascii_strtod (text, &end);
	return end != text && *end == '\0' && isfinite (*out);
}

static gboolean
read_switch (YamlNode         *node,
             LrgFailureSwitch *out)
{
	const gchar *text = yaml_node_get_node_type (node) == YAML_NODE_SCALAR ? yaml_node_get_string (node) : NULL;

	if (text == NULL)
		return FALSE;
	if (g_ascii_strcasecmp (text, "on") == 0 || g_ascii_strcasecmp (text, "true") == 0)
		*out = LRG_FAILURE_SWITCH_ON;
	else if (g_ascii_strcasecmp (text, "off") == 0 || g_ascii_strcasecmp (text, "false") == 0)
		*out = LRG_FAILURE_SWITCH_OFF;
	else if (g_ascii_strcasecmp (text, "as-above") == 0)
		*out = LRG_FAILURE_SWITCH_AS_ABOVE;
	else
		return FALSE;
	return TRUE;
}

static YamlNode *
find_block (YamlNode *root)
{
	YamlMapping *map;
	YamlNode    *project;

	if (root == NULL || yaml_node_get_node_type (root) != YAML_NODE_MAPPING)
		return NULL;
	map = yaml_node_get_mapping (root);
	if (yaml_mapping_has_member (map, "failure"))
		return yaml_mapping_get_member (map, "failure");
	project = yaml_mapping_get_member (map, "project");
	if (project != NULL && yaml_node_get_node_type (project) == YAML_NODE_MAPPING)
		return yaml_mapping_get_member (yaml_node_get_mapping (project), "failure");
	return NULL;
}

gboolean
lrg_failure_settings_load_from_data (LrgFailureSettings  *self,
                                     const gchar         *data,
                                     gssize               length,
                                     GError             **error)
{
	g_autoptr(YamlParser)         parser = yaml_parser_new ();
	g_autoptr(LrgFailureSettings) read = NULL;
	YamlNode                     *root;
	YamlNode                     *block;
	YamlMapping                  *map;
	guint                         i;
	guint                         k;

	g_return_val_if_fail (LRG_IS_FAILURE_SETTINGS (self) && data != NULL, FALSE);
	if (!yaml_parser_load_from_data (parser, data, length, error))
		return FALSE;
	root = yaml_parser_get_root (parser);
	block = find_block (root);
	/* the block itself: its first name is one of ours */
	if (block == NULL && root != NULL && yaml_node_get_node_type (root) == YAML_NODE_MAPPING)
		for (i = 0; block == NULL && i < N_PARTS + N_FACTORS + 1u; i++)
			if (yaml_mapping_has_member (yaml_node_get_mapping (root), i < N_PARTS ? part_names[i] : i < N_PARTS + N_FACTORS ? factor_names[i - N_PARTS] : "constants"))
				block = root;
	if (block == NULL || yaml_node_get_node_type (block) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type (block) != YAML_NODE_MAPPING)
		return wrong (error, "the block");
	map = yaml_node_get_mapping (block);
	read = lrg_failure_settings_new ();
	memcpy (read->parts, self->parts, sizeof read->parts);
	memcpy (read->factors, self->factors, sizeof read->factors);
	memcpy (read->constants, self->constants, sizeof read->constants);
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar *name = yaml_mapping_get_key (map, i);
		YamlNode    *node = yaml_mapping_get_value (map, i);
		gboolean     good = FALSE;

		if (strcmp (name, "constants") == 0)
		{
			YamlMapping *inner;

			if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
				return wrong (error, name);
			inner = yaml_node_get_mapping (node);
			for (k = 0; k < yaml_mapping_get_size (inner); k++)
			{
				gdouble value;

				if (!read_number (yaml_mapping_get_value (inner, k), &value)
				    || !lrg_failure_settings_set_constant (read, yaml_mapping_get_key (inner, k), value))
					return wrong (error, yaml_mapping_get_key (inner, k));
			}
			continue;
		}
		for (k = 0; k < N_PARTS; k++)
			if (strcmp (name, part_names[k]) == 0)
				good = read_switch (node, &read->parts[k]);
		for (k = 0; k < N_FACTORS; k++)
			if (strcmp (name, factor_names[k]) == 0)
				good = read_number (node, &read->factors[k]) && read->factors[k] >= 0.0 && read->factors[k] <= 1000.0;
		if (!good)
			return wrong (error, name);
	}
	memcpy (self->parts, read->parts, sizeof read->parts);
	memcpy (self->factors, read->factors, sizeof read->factors);
	memcpy (self->constants, read->constants, sizeof read->constants);
	touch (self);
	return TRUE;
}

gboolean
lrg_failure_settings_load_from_file (LrgFailureSettings  *self,
                                     const gchar         *path,
                                     GError             **error)
{
	g_autofree gchar *data = NULL;
	gsize             length = 0;

	g_return_val_if_fail (LRG_IS_FAILURE_SETTINGS (self) && path != NULL, FALSE);
	return g_file_get_contents (path, &data, &length, error) && lrg_failure_settings_load_from_data (self, data, (gssize) length, error);
}

gchar *
lrg_failure_settings_to_data (LrgFailureSettings *self)
{
	static const gchar *const states[] = { "as-above", "off", "on" };
	GString *out = g_string_new ("failure:\n");
	gchar    number[G_ASCII_DTOSTR_BUF_SIZE];
	gboolean any = FALSE;
	guint    i;

	g_return_val_if_fail (LRG_IS_FAILURE_SETTINGS (self), g_string_free (out, FALSE));
	for (i = 0; i < N_PARTS; i++)
		if (self->parts[i] != LRG_FAILURE_SWITCH_AS_ABOVE)
			g_string_append_printf (out, "  %s: %s\n", part_names[i], states[self->parts[i]]);
	for (i = 0; i < N_FACTORS; i++)
		if (self->factors[i] > 0.0)
			g_string_append_printf (out, "  %s: %s\n", factor_names[i], g_ascii_dtostr (number, sizeof number, self->factors[i]));
	for (i = 0; i < N_FAILURE_K; i++)
		if (!isnan (self->constants[i]))
		{
			g_string_append_printf (out, "%s    %s: %s\n", any ? "" : "  constants:\n", constants[i].name,
			                        g_ascii_dtostr (number, sizeof number, self->constants[i]));
			any = TRUE;
		}
	return g_string_free (out, FALSE);
}

/* ==========================================================================
 * Levels and projects
 * ========================================================================== */

static void
set_for (LrgWorld3D         *world,
         const gchar        *key,
         LrgFailureSettings *settings)
{
	g_object_set_data_full (G_OBJECT (world), key, settings != NULL ? g_object_ref (settings) : NULL, g_object_unref);
}

void
lrg_failure_settings_set_project (LrgWorld3D         *world,
                                  LrgFailureSettings *settings)
{
	g_return_if_fail (LRG_IS_WORLD3D (world) && (settings == NULL || LRG_IS_FAILURE_SETTINGS (settings)));
	set_for (world, "lrg-failure-project", settings);
}

/**
 * lrg_failure_settings_get_project:
 * @world: a world
 *
 * Returns: (transfer none) (nullable): those of its project
 *
 * Since: 0.38
 */
LrgFailureSettings *
lrg_failure_settings_get_project (LrgWorld3D *world)
{
	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	return g_object_get_data (G_OBJECT (world), "lrg-failure-project");
}

void
lrg_failure_settings_set_level (LrgWorld3D         *world,
                                LrgFailureSettings *settings)
{
	g_return_if_fail (LRG_IS_WORLD3D (world) && (settings == NULL || LRG_IS_FAILURE_SETTINGS (settings)));
	set_for (world, "lrg-failure-level", settings);
}

/**
 * lrg_failure_settings_get_level:
 * @world: a world
 *
 * Returns: (transfer none) (nullable): those of the level
 *
 * Since: 0.38
 */
LrgFailureSettings *
lrg_failure_settings_get_level (LrgWorld3D *world)
{
	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	return g_object_get_data (G_OBJECT (world), "lrg-failure-level");
}

/* what a project file said, only to compare: code that sets others keeps them */
#define READ_KEY "lrg-failure-project-read"

void
_lrg_failure_settings_enter_project (LrgWorld3D  *world,
                                     const gchar *text,
                                     const gchar *called)
{
	g_autoptr(LrgFailureSettings) settings = NULL;
	g_autoptr(GError)             error = NULL;

	if (lrg_failure_settings_get_project (world) != g_object_get_data (G_OBJECT (world), READ_KEY))
		return;
	/* most projects say nothing of it */
	if (text != NULL && strstr (text, "failure:") != NULL)
	{
		settings = lrg_failure_settings_new ();
		if (!lrg_failure_settings_load_from_data (settings, text, -1, &error))
		{
			g_warning ("%s: failure block ignored: %s", called, error->message);
			g_clear_object (&settings);
		}
	}
	lrg_failure_settings_set_project (world, settings);
	g_object_set_data (G_OBJECT (world), READ_KEY, settings);
}
