/* lrg-wound-settings.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <gio/gio.h>
#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-wound-settings.h"
#include "lrg-wound-settings-private.h"

#define N_PARTS   (6u)
#define N_FACTORS (2u)

struct _LrgWoundSettings
{
	GObject        parent_instance;

	LrgWoundSwitch parts[N_PARTS];
	LrgWoundLevel  level;
	gchar         *color;
	gdouble        factors[N_FACTORS];
	guint          limits[N_WOUND_LIMITS];
	gdouble        constants[N_WOUND_K];
	guint          serial;
};

G_DEFINE_FINAL_TYPE (LrgWoundSettings, lrg_wound_settings, G_TYPE_OBJECT)

static const struct
{
	const gchar *name;
	gdouble      value;
	gdouble      low;
	gdouble      high;
	const gchar *meaning;
} constants[] = {
	{ "tissue-drag", 0.30, 0.01, 10.0, "drag of a round front in soft tissue; with tissue-stress it takes a 4.5 mm steel ball at 180 m/s 85 mm deep into 10 % gelatine (Fackler's calibration)" },
	{ "tissue-stress", 2.35e6, 0.0, 1e9, "Pa soft tissue bears before it parts; see tissue-drag" },
	{ "side-drag", 0.8, 0.01, 10.0, "drag of a bullet that goes sideways (a guess: a cylinder with a hole behind it)" },
	{ "neck-round", 0.15, 0.001, 10.0, "m a pistol bullet goes into tissue until it lies at 45 degrees (a guess)" },
	{ "neck-pointed", 0.12, 0.001, 10.0, "m a rifle bullet goes until then (a guess, about what is told of the M193)" },
	{ "break-speed", 823.0, 1.0, 1e5, "m/s from which on a rifle bullet that turns breaks up (2700 feet per second, told of Fackler's tests)" },
	{ "break-share", 0.4, 0.0, 1.0, "of its mass that it loses then (a guess)" },
	{ "skin-speed", 184.6, 0.0, 1e4, "m/s that go through skin, for 1 kg/m2 (porcine limbs, 2024: 184.6 S^-0.385)" },
	{ "skin-power", 0.385, 0.0, 2.0, "power of the mass by area in it" },
	{ "bone-strength", 1.0, 0.0, 100.0, "what bone bears of a bullet, by its compressive strength in the library (a guess)" },
	{ "graze-depth", 0.006, 0.0, 1.0, "m below the skin up to which a shot along it is a graze (a guess)" },
	{ "artery-spasm", 0.132, 0.0, 1.0, "of the opening of a cut artery that stays open (fitted: pigs of 37 kg lost 18.8 % of their blood in 45 s through 6 mm)" },
	{ "vein-pressure", 1300.0, 0.0, 1e5, "Pa in large veins of somebody who stands or lies (10 mmHg)" },
	{ "seep", 8.0e-5, 0.0, 1.0, "m3/(m2 s) out of torn muscle and its small vessels (a guess: 15 ml a minute from a way through an arm)" },
	{ "clot-time", 180.0, 1.0, 1e6, "s until half of the small vessels are shut (bleeding time after Ivy: over within 2 to 9 minutes)" },
	{ "clot-time-vein", 600.0, 1.0, 1e6, "s, the same for a vein (a guess)" },
	{ "clot-power", 3.0, 0.5, 10.0, "how suddenly they shut (a guess)" },
	{ "gel-time", 300.0, 1.0, 1e6, "s after which blood outside of the body sets and runs no more (2 to 8 minutes; Smith et al. 2020)" },
	{ "outside-limb", 0.7, 0.0, 1.0, "of the blood of a limb that comes out; the rest stays under the skin (a guess)" },
	{ "outside-trunk", 0.15, 0.0, 1.0, "of the blood of organs that comes out; the rest stays in chest and belly (a guess)" },
	{ "solids", 0.23, 0.0, 0.9, "of the mass of blood that is left when it has dried (Smith et al. 2020)" },
	{ "pool-angle", 36.0, 1.0, 179.0, "degrees at which a pool stands on a smooth floor: 1.44 mm deep (Smith et al. 2020, 30 pools)" },
	{ "pool-drying", 1.0, 0.0, 1e4, "how fast it dries, by the air of a room" },
	{ "back-speed", 24.0, 0.0, 1000.0, "m/s of the fastest drops back to the shooter (Comiskey, Yarin and Attinger 2017)" },
	{ "forward-speed", 47.0, 0.0, 1000.0, "m/s of the fastest drops behind (the same)" },
	{ "spatter-volume", 0.5e-6, 0.0, 1e-3, "m3 of drops behind a way out of 1 cm2, for a loss of 100 J; a quarter of it back (a guess)" },
	{ "drop-share", 0.6, 0.01, 1.0, "of what hangs that falls (Harkins and Brown 1919)" },
	{ "fade-fast", 2.9e-4, 0.0, 1.0, "1/s, of the part of the red that goes fast (Bremmer et al. 2011, at 22 degrees)" },
	{ "fade-slow", 2.2e-6, 0.0, 1.0, "1/s, of the rest" },
	{ "fade-share", 0.30, 0.0, 1.0, "how much goes fast" }
};

G_STATIC_ASSERT (G_N_ELEMENTS (constants) == N_WOUND_K);

static const gchar *const part_names[N_PARTS] = { "wounds", "bleeding", "drops", "soaking", "pools", "smears" };
static const gchar *const factor_names[N_FACTORS] = { "amount", "speed" };
static const gchar *const limit_names[N_WOUND_LIMITS] = { "most-drops", "most-stains", "most-pools", "most-people" };
static const guint        limit_values[N_WOUND_LIMITS] = { 512, 4096, 64, 12 };
static const gchar *const switch_names[] = { "as-above", "off", "on" };
static const gchar *const level_names[] = { "as-above", "none", "little", "full" };

/* no two states of any two settings have the same number: caches know them by it */
static void
touch (LrgWoundSettings *self)
{
	static gint last = 0;

	self->serial = (guint) g_atomic_int_add (&last, 1) + 1u;
}

/* ids of the properties */
enum
{
	PROP_0,
	PROP_PART,
	PROP_LEVEL = PROP_PART + N_PARTS,
	PROP_COLOR,
	PROP_FACTOR,
	PROP_LIMIT = PROP_FACTOR + N_FACTORS,
	PROP_CONSTANTS = PROP_LIMIT + N_WOUND_LIMITS,
	N_PROPS
};

G_STATIC_ASSERT (N_PROPS - 1u == N_WOUND_SETTINGS_PROPS);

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

DEFINE_ENUM (lrg_wound_switch_get_type, "LrgWoundSwitch",
             { LRG_WOUND_SWITCH_AS_ABOVE, "LRG_WOUND_SWITCH_AS_ABOVE", "as-above" },
             { LRG_WOUND_SWITCH_OFF, "LRG_WOUND_SWITCH_OFF", "off" },
             { LRG_WOUND_SWITCH_ON, "LRG_WOUND_SWITCH_ON", "on" })
DEFINE_ENUM (lrg_wound_level_get_type, "LrgWoundLevel",
             { LRG_WOUND_LEVEL_AS_ABOVE, "LRG_WOUND_LEVEL_AS_ABOVE", "as-above" },
             { LRG_WOUND_LEVEL_NONE, "LRG_WOUND_LEVEL_NONE", "none" },
             { LRG_WOUND_LEVEL_LITTLE, "LRG_WOUND_LEVEL_LITTLE", "little" },
             { LRG_WOUND_LEVEL_FULL, "LRG_WOUND_LEVEL_FULL", "full" })
DEFINE_ENUM (lrg_wound_part_get_type, "LrgWoundPart",
             { LRG_WOUND_PART_WOUNDS, "LRG_WOUND_PART_WOUNDS", "wounds" },
             { LRG_WOUND_PART_BLEEDING, "LRG_WOUND_PART_BLEEDING", "bleeding" },
             { LRG_WOUND_PART_DROPS, "LRG_WOUND_PART_DROPS", "drops" },
             { LRG_WOUND_PART_SOAKING, "LRG_WOUND_PART_SOAKING", "soaking" },
             { LRG_WOUND_PART_POOLS, "LRG_WOUND_PART_POOLS", "pools" },
             { LRG_WOUND_PART_SMEARS, "LRG_WOUND_PART_SMEARS", "smears" })

/* ==========================================================================
 * Numbers
 * ========================================================================== */

static gint
find_constant (const gchar *name)
{
	guint i;

	for (i = 0; name != NULL && i < N_WOUND_K; i++)
		if (strcmp (constants[i].name, name) == 0)
			return (gint) i;
	return -1;
}

gdouble
_lrg_wound_settings_k (LrgWoundSettings *self,
                       WoundK            k)
{
	return self != NULL && !isnan (self->constants[k]) ? self->constants[k] : constants[k].value;
}

gdouble
_lrg_wound_settings_amount (LrgWoundSettings *self)
{
	const gdouble by = self != NULL && self->factors[0] > 0.0 ? self->factors[0] : 1.0;

	return self != NULL && self->level == LRG_WOUND_LEVEL_LITTLE ? 0.25 * by : by;
}

gdouble
_lrg_wound_settings_speed (LrgWoundSettings *self)
{
	return self != NULL && self->factors[1] > 0.0 ? self->factors[1] : 1.0;
}

guint
_lrg_wound_settings_limit (LrgWoundSettings *self,
                           WoundLimit        limit)
{
	return self != NULL && self->limits[limit] > 0 ? self->limits[limit] : limit_values[limit];
}

guint
_lrg_wound_settings_serial (LrgWoundSettings *self)
{
	return self != NULL ? self->serial : 0u;
}

gboolean
_lrg_wound_settings_any (LrgWoundSettings *self)
{
	guint i;

	for (i = 0; self != NULL && i < N_PARTS; i++)
		if (self->parts[i] == LRG_WOUND_SWITCH_ON)
			return TRUE;
	return FALSE;
}

/* "#rrggbb" */
static gboolean
read_color (const gchar *text,
            gfloat      *out)
{
	guint i;

	if (text == NULL || text[0] != '#' || strlen (text) != 7)
		return FALSE;
	for (i = 0; i < 6; i++)
		if (!g_ascii_isxdigit (text[1 + i]))
			return FALSE;
	for (i = 0; out != NULL && i < 3; i++)
	{
		const gfloat v = (gfloat) (16 * g_ascii_xdigit_value (text[1 + 2 * i]) + g_ascii_xdigit_value (text[2 + 2 * i])) / 255.0f;

		out[i] = v <= 0.04045f ? v / 12.92f : powf ((v + 0.055f) / 1.055f, 2.4f);
	}
	return TRUE;
}

gboolean
_lrg_wound_settings_paint (LrgWoundSettings *self,
                           gfloat           *out_rgb)
{
	return self != NULL && read_color (self->color, out_rgb);
}

gboolean
_lrg_wound_settings_dusty (LrgWoundSettings *self)
{
	return self != NULL && g_strcmp0 (self->color, "dust") == 0;
}

gchar **
lrg_wound_settings_list_constants (void)
{
	gchar **out = g_new0 (gchar *, N_WOUND_K + 1u);
	guint   i;

	for (i = 0; i < N_WOUND_K; i++)
		out[i] = g_strdup (constants[i].name);
	return out;
}

const gchar *
lrg_wound_settings_describe_constant (const gchar *name,
                                      gdouble     *value)
{
	const gint i = find_constant (name);

	if (value != NULL)
		*value = i >= 0 ? constants[i].value : NAN;
	return i >= 0 ? constants[i].meaning : NULL;
}

gboolean
lrg_wound_settings_set_constant (LrgWoundSettings *self,
                                 const gchar      *name,
                                 gdouble           value)
{
	const gint i = find_constant (name);

	g_return_val_if_fail (LRG_IS_WOUND_SETTINGS (self), FALSE);
	if (i < 0 || (!isnan (value) && !(value >= constants[i].low && value <= constants[i].high)))
		return FALSE;
	self->constants[i] = value;
	touch (self);
	return TRUE;
}

gdouble
lrg_wound_settings_get_constant (LrgWoundSettings *self,
                                 const gchar      *name)
{
	const gint i = find_constant (name);

	g_return_val_if_fail (self == NULL || LRG_IS_WOUND_SETTINGS (self), NAN);
	return i >= 0 ? _lrg_wound_settings_k (self, (WoundK) i) : NAN;
}

/* "seep 1e-4, gel-time 200": all others are as above again */
static void
read_constants (LrgWoundSettings *self,
                const gchar      *text)
{
	g_autofree gchar *plain = g_strdelimit (g_strdup (text != NULL ? text : ""), ",;:=\n\t", ' ');
	g_auto(GStrv)     words = g_strsplit (plain, " ", -1);
	const gchar      *name = NULL;
	guint             i;

	for (i = 0; i < N_WOUND_K; i++)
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
		if (end == words[i] || *end != '\0' || !isfinite (value) || !lrg_wound_settings_set_constant (self, name, value))
			g_warning ("LrgWoundSettings: \"%s %s\" is no constant with a sensible value", name, words[i]);
		name = NULL;
	}
	if (name != NULL)
		g_warning ("LrgWoundSettings: %s has no value", name);
}

static gchar *
write_constants (LrgWoundSettings *self)
{
	GString *out = g_string_new (NULL);
	gchar    number[G_ASCII_DTOSTR_BUF_SIZE];
	guint    i;

	for (i = 0; i < N_WOUND_K; i++)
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
lrg_wound_settings_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgWoundSettings *self = LRG_WOUND_SETTINGS (object);

	if (prop_id >= PROP_PART && prop_id < PROP_LEVEL)
		g_value_set_enum (value, self->parts[prop_id - PROP_PART]);
	else if (prop_id == PROP_LEVEL)
		g_value_set_enum (value, self->level);
	else if (prop_id == PROP_COLOR)
		g_value_set_string (value, self->color);
	else if (prop_id >= PROP_FACTOR && prop_id < PROP_LIMIT)
		g_value_set_double (value, self->factors[prop_id - PROP_FACTOR]);
	else if (prop_id >= PROP_LIMIT && prop_id < PROP_CONSTANTS)
		g_value_set_uint (value, self->limits[prop_id - PROP_LIMIT]);
	else if (prop_id == PROP_CONSTANTS)
		g_value_take_string (value, write_constants (self));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_wound_settings_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgWoundSettings *self = LRG_WOUND_SETTINGS (object);

	if (prop_id >= PROP_PART && prop_id < PROP_LEVEL)
		self->parts[prop_id - PROP_PART] = g_value_get_enum (value);
	else if (prop_id == PROP_LEVEL)
		self->level = g_value_get_enum (value);
	else if (prop_id == PROP_COLOR)
	{
		if (!lrg_wound_settings_set_color (self, g_value_get_string (value)))
			g_warning ("LrgWoundSettings: \"%s\" is no colour", g_value_get_string (value));
	}
	else if (prop_id >= PROP_FACTOR && prop_id < PROP_LIMIT)
		self->factors[prop_id - PROP_FACTOR] = g_value_get_double (value);
	else if (prop_id >= PROP_LIMIT && prop_id < PROP_CONSTANTS)
		self->limits[prop_id - PROP_LIMIT] = g_value_get_uint (value);
	else if (prop_id == PROP_CONSTANTS)
		read_constants (self, g_value_get_string (value));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	touch (self);
}

void
_lrg_wound_settings_install (GObjectClass *klass,
                             guint         first)
{
	static const gchar *const about_parts[N_PARTS] = {
		"Bullets go through clothes and body layer by layer, and leave holes", "Wounds bleed by what was hit",
		"Spatter at the hit, drops that fall, stains where they land", "Clothes soak, stain and dry; streaks on skin",
		"What gathers on the floor", "Soles, hands and bodies smear it and carry prints"
	};
	static const gchar *const about_factors[N_FACTORS] = {
		"How much blood is shown, by the real amount; 0: as above, else 1",
		"How fast it bleeds, spreads, sets and dries, by the real speed; 0: as above, else 1"
	};
	static const gchar *const about_limits[N_WOUND_LIMITS] = {
		"Most drops in the air; 0: as above, else 512", "Most stains of single drops, the oldest go first; 0: as above, else 4096",
		"Most pools, the oldest are kept as a flat stain; 0: as above, else 64",
		"Most people whose clothes are worked out finely, the oldest wounds are kept as they are; 0: as above, else 12"
	};
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	guint             i;

	for (i = 0; i < N_PARTS; i++)
		g_object_class_install_property (klass, first + i, g_param_spec_enum (part_names[i], NULL, about_parts[i], LRG_TYPE_WOUND_SWITCH,
		                                                                     LRG_WOUND_SWITCH_AS_ABOVE, rw));
	first += N_PARTS;
	g_object_class_install_property (klass, first++, g_param_spec_enum ("level", NULL, "How much is shown; nobody says anything: full", LRG_TYPE_WOUND_LEVEL,
	                                                                    LRG_WOUND_LEVEL_AS_ABOVE, rw));
	g_object_class_install_property (klass, first++, g_param_spec_string ("color", NULL, "\"#rrggbb\", \"dust\", or \"real\"; none: as above", NULL, rw));
	for (i = 0; i < N_FACTORS; i++)
		g_object_class_install_property (klass, first++, g_param_spec_double (factor_names[i], NULL, about_factors[i], 0.0, 1000.0, 0.0, rw));
	for (i = 0; i < N_WOUND_LIMITS; i++)
		g_object_class_install_property (klass, first++, g_param_spec_uint (limit_names[i], NULL, about_limits[i], 0, 65536, 0, rw));
	g_object_class_install_property (klass, first,
	                                 g_param_spec_string ("constants", NULL, "Constants of the laws that are not the real ones: \"seep 1e-4, gel-time 200\"", NULL, rw));
}

static void
lrg_wound_settings_finalize (GObject *object)
{
	g_free (LRG_WOUND_SETTINGS (object)->color);
	G_OBJECT_CLASS (lrg_wound_settings_parent_class)->finalize (object);
}

static void
lrg_wound_settings_class_init (LrgWoundSettingsClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_wound_settings_finalize;
	object_class->get_property = lrg_wound_settings_get_property;
	object_class->set_property = lrg_wound_settings_set_property;
	_lrg_wound_settings_install (object_class, PROP_PART);
}

static void
lrg_wound_settings_init (LrgWoundSettings *self)
{
	guint i;

	touch (self);
	for (i = 0; i < N_WOUND_K; i++)
		self->constants[i] = NAN;
}

LrgWoundSettings *
lrg_wound_settings_new (void)
{
	return g_object_new (LRG_TYPE_WOUND_SETTINGS, NULL);
}

static void
copy_values (LrgWoundSettings       *to,
             const LrgWoundSettings *from)
{
	memcpy (to->parts, from->parts, sizeof to->parts);
	to->level = from->level;
	g_free (to->color);
	to->color = g_strdup (from->color);
	memcpy (to->factors, from->factors, sizeof to->factors);
	memcpy (to->limits, from->limits, sizeof to->limits);
	memcpy (to->constants, from->constants, sizeof to->constants);
}

LrgWoundSettings *
lrg_wound_settings_new_resolved (LrgWoundSettings *person,
                                 LrgWoundSettings *level,
                                 LrgWoundSettings *project)
{
	LrgWoundSettings *const from[3] = { person, level, project };
	LrgWoundSettings       *out = lrg_wound_settings_new ();
	guint                   i;
	guint                   k;

	for (k = 0; k < 3; k++)
	{
		if (from[k] == NULL)
			continue;
		for (i = 0; i < N_PARTS; i++)
			if (out->parts[i] == LRG_WOUND_SWITCH_AS_ABOVE)
				out->parts[i] = from[k]->parts[i];
		if (out->level == LRG_WOUND_LEVEL_AS_ABOVE)
			out->level = from[k]->level;
		if (out->color == NULL)
			out->color = g_strdup (from[k]->color);
		for (i = 0; i < N_FACTORS; i++)
			if (!(out->factors[i] > 0.0))
				out->factors[i] = from[k]->factors[i];
		for (i = 0; i < N_WOUND_LIMITS; i++)
			if (out->limits[i] == 0)
				out->limits[i] = from[k]->limits[i];
		for (i = 0; i < N_WOUND_K; i++)
			if (isnan (out->constants[i]))
				out->constants[i] = from[k]->constants[i];
	}
	for (i = 0; i < N_PARTS; i++)
		if (out->parts[i] == LRG_WOUND_SWITCH_AS_ABOVE)
			out->parts[i] = LRG_WOUND_SWITCH_OFF;
	if (out->level == LRG_WOUND_LEVEL_AS_ABOVE)
		out->level = LRG_WOUND_LEVEL_FULL;
	if (out->color == NULL)
		out->color = g_strdup ("real");
	for (i = 0; i < N_FACTORS; i++)
		if (!(out->factors[i] > 0.0))
			out->factors[i] = 1.0;
	for (i = 0; i < N_WOUND_LIMITS; i++)
		if (out->limits[i] == 0)
			out->limits[i] = limit_values[i];
	return out;
}

void
lrg_wound_settings_set_switch (LrgWoundSettings *self,
                               LrgWoundPart      part,
                               LrgWoundSwitch    state)
{
	g_return_if_fail (LRG_IS_WOUND_SETTINGS (self) && (guint) part < N_PARTS && (guint) state <= LRG_WOUND_SWITCH_ON);
	self->parts[part] = state;
	touch (self);
}

LrgWoundSwitch
lrg_wound_settings_get_switch (LrgWoundSettings *self,
                               LrgWoundPart      part)
{
	g_return_val_if_fail (LRG_IS_WOUND_SETTINGS (self) && (guint) part < N_PARTS, LRG_WOUND_SWITCH_AS_ABOVE);
	return self->parts[part];
}

void
lrg_wound_settings_set_all (LrgWoundSettings *self,
                            LrgWoundSwitch    state)
{
	guint i;

	for (i = 0; i < N_PARTS; i++)
		lrg_wound_settings_set_switch (self, (LrgWoundPart) i, state);
}

gboolean
lrg_wound_settings_is_on (LrgWoundSettings *self,
                          LrgWoundPart      part)
{
	g_return_val_if_fail ((guint) part < N_PARTS, FALSE);
	return self != NULL && self->parts[part] == LRG_WOUND_SWITCH_ON;
}

gboolean
lrg_wound_settings_is_shown (LrgWoundSettings *self,
                             LrgWoundPart      part)
{
	return lrg_wound_settings_is_on (self, part) && self->level != LRG_WOUND_LEVEL_NONE;
}

void
lrg_wound_settings_set_level (LrgWoundSettings *self,
                              LrgWoundLevel     level)
{
	g_return_if_fail (LRG_IS_WOUND_SETTINGS (self) && (guint) level <= LRG_WOUND_LEVEL_FULL);
	self->level = level;
	touch (self);
}

LrgWoundLevel
lrg_wound_settings_get_level (LrgWoundSettings *self)
{
	g_return_val_if_fail (LRG_IS_WOUND_SETTINGS (self), LRG_WOUND_LEVEL_AS_ABOVE);
	return self->level;
}

gboolean
lrg_wound_settings_set_color (LrgWoundSettings *self,
                              const gchar      *color)
{
	g_return_val_if_fail (LRG_IS_WOUND_SETTINGS (self), FALSE);

	if (color != NULL && *color == '\0')
		color = NULL;
	if (color != NULL && strcmp (color, "real") != 0 && strcmp (color, "dust") != 0 && !read_color (color, NULL))
		return FALSE;
	if (color != self->color)
	{
		g_free (self->color);
		self->color = g_strdup (color);
	}
	touch (self);
	return TRUE;
}

/**
 * lrg_wound_settings_get_color:
 * @self: an #LrgWoundSettings
 *
 * Returns: (transfer none) (nullable): what was set
 *
 * Since: 0.36
 */
const gchar *
lrg_wound_settings_get_color (LrgWoundSettings *self)
{
	g_return_val_if_fail (LRG_IS_WOUND_SETTINGS (self), NULL);
	return self->color;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static gboolean
wrong (GError     **error,
       const gchar *name)
{
	g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "wounds: %s makes no sense", name);
	return FALSE;
}

static const gchar *
scalar (YamlNode *node)
{
	return node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SCALAR ? yaml_node_get_string (node) : NULL;
}

static gboolean
read_number (YamlNode *node,
             gdouble  *out)
{
	const gchar *text = scalar (node);
	gchar       *end = NULL;

	if (text == NULL || *text == '\0')
		return FALSE;
	*out = g_ascii_strtod (text, &end);
	return end != text && *end == '\0' && isfinite (*out);
}

static gboolean
read_word (YamlNode           *node,
           const gchar *const *words,
           guint               n,
           gint               *out)
{
	const gchar *text = scalar (node);
	guint        i;

	if (text == NULL)
		return FALSE;
	/* YAML has more than one word for on */
	if (words == switch_names && g_ascii_strcasecmp (text, "true") == 0)
		text = "on";
	else if (words == switch_names && g_ascii_strcasecmp (text, "false") == 0)
		text = "off";
	for (i = 0; i < n; i++)
		if (g_ascii_strcasecmp (text, words[i]) == 0)
		{
			*out = (gint) i;
			return TRUE;
		}
	return FALSE;
}

static YamlNode *
find_block (YamlNode *root)
{
	YamlMapping *map;
	YamlNode    *project;
	guint        i;

	if (root == NULL || yaml_node_get_node_type (root) != YAML_NODE_MAPPING)
		return NULL;
	map = yaml_node_get_mapping (root);
	if (yaml_mapping_has_member (map, "wounds"))
	{
		YamlNode *node = yaml_mapping_get_member (map, "wounds");

		/* "wounds: on" is a switch of the block itself */
		return scalar (node) != NULL ? root : node;
	}
	project = yaml_mapping_get_member (map, "project");
	if (project != NULL && yaml_node_get_node_type (project) == YAML_NODE_MAPPING)
		return yaml_mapping_get_member (yaml_node_get_mapping (project), "wounds");
	/* the block itself: one of its names is one of ours */
	for (i = 0; i < N_PARTS; i++)
		if (yaml_mapping_has_member (map, part_names[i]))
			return root;
	return yaml_mapping_has_member (map, "level") || yaml_mapping_has_member (map, "constants") || yaml_mapping_has_member (map, "color")
	       || yaml_mapping_has_member (map, "amount") || yaml_mapping_has_member (map, "speed") ? root : NULL;
}

static gboolean
read_constant_map (LrgWoundSettings *self,
                   YamlNode         *node,
                   GError          **error)
{
	YamlMapping *map;
	guint        i;

	if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		return wrong (error, "constants");
	map = yaml_node_get_mapping (node);
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		gdouble value;

		if (!read_number (yaml_mapping_get_value (map, i), &value)
		    || !lrg_wound_settings_set_constant (self, yaml_mapping_get_key (map, i), value))
			return wrong (error, yaml_mapping_get_key (map, i));
	}
	return TRUE;
}

gboolean
lrg_wound_settings_load_from_data (LrgWoundSettings  *self,
                                   const gchar       *data,
                                   gssize             length,
                                   GError           **error)
{
	g_autoptr(YamlParser)       parser = yaml_parser_new ();
	g_autoptr(LrgWoundSettings) read = NULL;
	YamlNode                   *block;
	YamlMapping                *map;
	guint                       i;
	guint                       k;

	g_return_val_if_fail (LRG_IS_WOUND_SETTINGS (self) && data != NULL, FALSE);
	if (!yaml_parser_load_from_data (parser, data, length, error))
		return FALSE;
	block = find_block (yaml_parser_get_root (parser));
	if (block == NULL || yaml_node_get_node_type (block) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type (block) != YAML_NODE_MAPPING)
		return wrong (error, "the block");
	map = yaml_node_get_mapping (block);
	read = lrg_wound_settings_new ();
	copy_values (read, self);
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar *name = yaml_mapping_get_key (map, i);
		YamlNode    *node = yaml_mapping_get_value (map, i);
		gboolean     good = FALSE;
		gint         word = 0;
		gdouble      number = 0.0;

		if (strcmp (name, "constants") == 0)
		{
			if (!read_constant_map (read, node, error))
				return FALSE;
			continue;
		}
		if (strcmp (name, "level") == 0)
		{
			good = read_word (node, level_names, G_N_ELEMENTS (level_names), &word);
			read->level = (LrgWoundLevel) word;
		}
		else if (strcmp (name, "color") == 0)
			good = scalar (node) != NULL && lrg_wound_settings_set_color (read, scalar (node));
		for (k = 0; k < N_PARTS; k++)
			if (strcmp (name, part_names[k]) == 0)
			{
				good = read_word (node, switch_names, G_N_ELEMENTS (switch_names), &word);
				read->parts[k] = (LrgWoundSwitch) word;
			}
		for (k = 0; k < N_FACTORS; k++)
			if (strcmp (name, factor_names[k]) == 0)
				good = read_number (node, &read->factors[k]) && read->factors[k] >= 0.0 && read->factors[k] <= 1000.0;
		for (k = 0; k < N_WOUND_LIMITS; k++)
			if (strcmp (name, limit_names[k]) == 0)
			{
				good = read_number (node, &number) && number >= 0.0 && number <= 65536.0;
				read->limits[k] = good ? (guint) number : 0;
			}
		if (!good)
			return wrong (error, name);
	}
	copy_values (self, read);
	touch (self);
	return TRUE;
}

gboolean
lrg_wound_settings_load_from_file (LrgWoundSettings  *self,
                                   const gchar       *path,
                                   GError           **error)
{
	g_autofree gchar *data = NULL;
	gsize             length = 0;

	g_return_val_if_fail (LRG_IS_WOUND_SETTINGS (self) && path != NULL, FALSE);
	return g_file_get_contents (path, &data, &length, error) && lrg_wound_settings_load_from_data (self, data, (gssize) length, error);
}

gchar *
lrg_wound_settings_to_data (LrgWoundSettings *self)
{
	GString *out;
	gchar    number[G_ASCII_DTOSTR_BUF_SIZE];
	gboolean any = FALSE;
	guint    i;

	g_return_val_if_fail (LRG_IS_WOUND_SETTINGS (self), NULL);
	out = g_string_new ("wounds:\n");
	for (i = 0; i < N_PARTS; i++)
		if (self->parts[i] != LRG_WOUND_SWITCH_AS_ABOVE)
			g_string_append_printf (out, "  %s: %s\n", part_names[i], switch_names[self->parts[i]]);
	if (self->level != LRG_WOUND_LEVEL_AS_ABOVE)
		g_string_append_printf (out, "  level: %s\n", level_names[self->level]);
	if (self->color != NULL)
		g_string_append_printf (out, "  color: \"%s\"\n", self->color);
	for (i = 0; i < N_FACTORS; i++)
		if (self->factors[i] > 0.0)
			g_string_append_printf (out, "  %s: %s\n", factor_names[i], g_ascii_dtostr (number, sizeof number, self->factors[i]));
	for (i = 0; i < N_WOUND_LIMITS; i++)
		if (self->limits[i] > 0)
			g_string_append_printf (out, "  %s: %u\n", limit_names[i], self->limits[i]);
	for (i = 0; i < N_WOUND_K; i++)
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
set_for (LrgWorld3D       *world,
         const gchar      *key,
         LrgWoundSettings *settings)
{
	g_object_set_data_full (G_OBJECT (world), key, settings != NULL ? g_object_ref (settings) : NULL, g_object_unref);
}

void
lrg_wound_settings_set_project_of (LrgWorld3D       *world,
                                   LrgWoundSettings *settings)
{
	g_return_if_fail (LRG_IS_WORLD3D (world) && (settings == NULL || LRG_IS_WOUND_SETTINGS (settings)));
	set_for (world, "lrg-wound-project", settings);
}

/**
 * lrg_wound_settings_get_project_of:
 * @world: a world
 *
 * Returns: (transfer none) (nullable): those of its project
 *
 * Since: 0.36
 */
LrgWoundSettings *
lrg_wound_settings_get_project_of (LrgWorld3D *world)
{
	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	return g_object_get_data (G_OBJECT (world), "lrg-wound-project");
}

void
lrg_wound_settings_set_level_of (LrgWorld3D       *world,
                                 LrgWoundSettings *settings)
{
	g_return_if_fail (LRG_IS_WORLD3D (world) && (settings == NULL || LRG_IS_WOUND_SETTINGS (settings)));
	set_for (world, "lrg-wound-level", settings);
}

/**
 * lrg_wound_settings_get_level_of:
 * @world: a world
 *
 * Returns: (transfer none) (nullable): those of the level
 *
 * Since: 0.36
 */
LrgWoundSettings *
lrg_wound_settings_get_level_of (LrgWorld3D *world)
{
	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	return g_object_get_data (G_OBJECT (world), "lrg-wound-level");
}

void
_lrg_wound_settings_load_project (LrgWorld3D  *world,
                                  const gchar *manifest)
{
	g_autofree gchar           *data = NULL;
	g_autoptr(LrgWoundSettings) settings = NULL;
	g_autoptr(GError)           error = NULL;

	/* most projects say nothing of it */
	if (manifest == NULL || lrg_wound_settings_get_project_of (world) != NULL || !g_file_get_contents (manifest, &data, NULL, NULL)
	    || strstr (data, "wounds:") == NULL)
		return;
	settings = lrg_wound_settings_new ();
	if (lrg_wound_settings_load_from_data (settings, data, -1, &error))
		lrg_wound_settings_set_project_of (world, settings);
	else
		g_warning ("%s: wounds block ignored: %s", manifest, error->message);
}
