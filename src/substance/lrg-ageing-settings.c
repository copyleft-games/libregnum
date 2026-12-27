/* lrg-ageing-settings.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The constants of time and heat, as settings of the parts "decay" and "heat" of
 * LrgSubstanceParts.  What counts for a thing is worked out once after a change into a
 * row of numbers.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ageing-settings-private.h"
#include "lrg-substance-parts.h"

/* Each with its part.  The first SET_N_PARTS are speeds of single laws, or say with 0
 * that something of a part that is on is not wanted. */
static const struct
{
	const gchar *part;
	const gchar *name;
	const gchar *unit;
	gdouble      real;
	const gchar *meaning;
} table[SET_N] = {
	{ "decay", "corrosion", "1", 1.0, "metals rust in the air and under water" },
	{ "decay", "pitting", "1", 1.0, "stainless steel and aluminium get pits from salt" },
	{ "decay", "rot", "1", 1.0, "wood and cloth rot where it is damp and warm" },
	{ "decay", "sun", "1", 1.0, "sunlight makes plastic and rubber brittle" },
	{ "decay", "warmth", "1", 1.0, "warmth and air make them brittle" },
	{ "decay", "fading", "1", 1.0, "sunlight bleaches colours" },
	{ "decay", "chalking", "1", 1.0, "sunlight takes the face off paint and bare wood" },
	{ "decay", "rain", "1", 1.0, "rain dissolves marble and takes off grease" },
	{ "decay", "frost", "1", 1.0, "frost flakes stone and concrete that is full of water" },
	{ "decay", "carbonation", "1", 1.0, "air takes from concrete what keeps steel in it from rusting" },
	{ "decay", "salting", "1", 1.0, "salt goes into concrete and lets that steel rust" },
	{ "decay", "borers", "1", 1.0, "shipworms eat wood in the warm sea" },
	{ "decay", "rubbing", "1", 1.0, "what rubs on a thing wears it (lrg_ageing_rub())" },
	{ "decay", "coats", "1", 1.0, "paint, zinc and grease keep off what is under them; not a speed: on or off" },
	{ "decay", "creep", "1", 1.0, "rust goes under paint from a scratch" },
	{ "decay", "galvanic", "1", 1.0, "the baser of two metals in one water is eaten for both; the speed is how much more" },
	{ "heat", "heat", "1", 0.0, "the part itself: its factor, or 0 while it is off" },
	{ "heat", "melting", "1", 1.0, "things melt and run off; not a speed: on or off" },
	{ "heat", "charring", "1", 1.0, "heat takes wood, plastic and paper apart into char, ash and gas" },
	{ "heat", "burning", "1", 1.0, "that gas burns; not a speed: on or off" },
	{ "heat", "glowing", "1", 1.0, "char glows away in the air" },
	{ "heat", "heat-cracks", "1", 1.0, "glass and stone crack by uneven warmth; not a speed: on or off" },
	{ "heat", "scale", "1", 1.0, "heat grows oxide on bare metal, and its colours" },
	{ "heat", "heat-to-fire", "1", 1.0, "lrg_heating_join_fire(): a fire heats things, and burning things light it; on or off" },
	{ "heat", "heat-to-air", "1", 1.0, "lrg_heating_join_air(): the air of a room gets heat, smoke and gas and gives oxygen; on or off" },
	{ "heat", "heat-to-liquid", "1", 1.0, "lrg_heating_pour(): what melts becomes a liquid that runs; on or off" },
	{ "decay", "to-condition", "1", 1.0, "an LrgCondition is told what became of its thing; on or off" },
	{ "decay", "weakens", "1", 0.0, "a shelf3d beside an ageing3d bears and bends by what years have left of it, a weight3d weighs that; off until it is said; the power by which it does" },
	{ "decay", "own-condition", "1", 0.0, "an ageing3d goes by how wet and warm the condition3d beside it is, and that rusts as fast as it; on or off, off until it is said" },
	{ "heat", "heat-weakens", "1", 0.0, "the same by what heat has left: hot steel gives, a charred beam breaks; off until it is said" },
	{ "heat", "fires", "1", 0.0, "the fire of a level (fire3d) heats an ageing3d, and that lights it; on or off, off until it is said" },
	{ "heat", "neighbours", "1", 0.0, "ageing3d that touch or stand close warm each other; how much, off until it is said" },
	{ "heat", "melt-runs", "1", 0.0, "what melts off an ageing3d runs into the liquid-particles3d below it; on or off, off until it is said" },
	{ "heat", "pools", "1", 0.0, "what melts off lies below in a pool that burns on or sets, where no liquid takes it; on or off, off until it is said" },
	{ "decay", "water-warm", "1/K", 0.0231, "rust under water by each degree: doubles in 30 (Uhlig)" },
	{ "decay", "water-splash", "1", 4.2, "so much more rust where it is wet and dry by turns" },
	{ "decay", "water-flow", "1", 0.7, "more rust in moving water, by the root of its speed" },
	{ "decay", "pit-slowing", "1", 1.0 / 3.0, "pits grow with time to that power (Aziz and Godard)" },
	{ "decay", "rot-least", "1", 0.2, "no rot in wood with less water" },
	{ "decay", "rot-full", "1", 0.3, "full speed from this much on" },
	{ "decay", "rot-warm", "K", 30.0, "degrees C at which it is fastest" },
	{ "decay", "rot-reference", "K", 20.0, "degrees C, wet through, that rot-rate stands for: the 15 to 25 of a post in the earth" },
	{ "decay", "rot-strength", "1", 5.1, "strength falls with the exponential of that times the mass lost (Winandy)" },
	{ "decay", "frost-full", "1", 0.75, "how full of water stone must be for frost to break it (Fagerlund)" },
	{ "decay", "frost-salt", "1", 4.0, "so much worse with a lot of salt" },
	{ "decay", "salt-limit", "1", 0.05, "% of chloride by concrete at which steel in it rusts" },
	{ "decay", "salt-face", "1", 0.8, "% of chloride at a face in the spray" },
	{ "decay", "crack-first", "um", 7.53, "loss of a bar at which concrete cracks (Alonso and others 1998)" },
	{ "decay", "crack-cover", "um", 9.32, "and more by cover over diameter" },
	{ "decay", "crack-opens", "1", 10.0, "how much wider the crack gets by what the bar loses (DuraCrete 2000)" },
	{ "decay", "coat-spread", "1", 0.22, "how unevenly coats are put on: deviation by thickness" },
	{ "decay", "coat-pinholes", "1", 0.0001, "share of a new coat that is holes" },
	{ "decay", "creep-loss", "um", 25.0, "what bare metal loses in its first year where rust creeps by a paint's creep-rate; it is as much faster as it loses more" },
	{ "decay", "creep-spread", "1", 2.0, "how much faster it goes under poor paint than under ordinary, and that than under good: two thirds of them are within it" },
	{ "decay", "creep-quality", "1", 0.5, "how good this paint is: 0 poor, 0.5 as most, 1 good" },
	{ "decay", "creep-zinc", "1", 0.35, "speed that zinc under the paint leaves of it: 0.28 and 0.43 after six years, a tenth in the first two" },
	{ "decay", "galvanic-low", "V", 0.03, "two metals so close do not mind each other" },
	{ "decay", "galvanic-full", "V", 0.2, "apart by so much they do entirely" },
	{ "decay", "galvanic-spared", "1", 0.95, "share of its rust the nobler one is spared" },
	{ "heat", "oxygen-heat", "J/kg", 13100000.0, "heat of flames for a kg of oxygen (Huggett)" },
	{ "heat", "fire-point", "kg/(m2 s)", 0.0025, "gas that a flame needs to begin" },
	{ "heat", "fire-end", "kg/(m2 s)", 0.0015, "and to stay" },
	{ "heat", "flame-air", "1", 0.62, "share of the oxygen of fresh air that flames need: 13 %" },
	{ "heat", "flame-shine", "1", 0.045, "share of the heat of flames that shines back at what burns" },
	{ "heat", "flame-most", "W/m2", 30000.0, "and at most" },
	{ "heat", "glow-rate", "kg/(m2 s)", 1390000.0, "how fast char takes oxygen, before Arrhenius' exponential" },
	{ "heat", "glow-energy", "K", 15000.0, "and the energy in that, by the gas constant" },
	{ "heat", "melt-film", "m", 4e-05, "melt that stays on a face" },
	{ "heat", "fire-transfer", "W/(m2 K)", 25.0, "between a thing and the gas of a fire (EN 1991-1-2)" },
	{ "heat", "touching", "W/(m2 K)", 300.0, "between two neighbours that touch: 200 to 5000 for metal on metal, less for what is rough" },
	{ "heat", "reach", "m", 1.0, "how far neighbours shine at each other" },
	{ "heat", "flame-share", "1", 0.3, "share of the heat of flames that shines away (SFPE handbook: 0.2 to 0.4)" },
	{ "heat", "flame-hot", "K", 1100.0, "flames of a thing that light a fire system" }
};

struct _LrgAgeingSettings
{
	GObject   parent_instance;

	GWeakRef  thing;           /* who is asked; nobody: this object itself */
	gboolean  of_game;
	gdouble   values[SET_N];
	gboolean  ages;            /* whether the part "decay" is on */
	gdouble   factor;          /* of it */
	guint     generation;      /* of the parts, that all this is for */
	gboolean  asked;
};

G_DEFINE_FINAL_TYPE (LrgAgeingSettings, lrg_ageing_settings, G_TYPE_OBJECT)

/* tells the parts what can be set, once */
static void
learn (void)
{
	static gsize done = 0;

	if (g_once_init_enter (&done))
	{
		guint i;

		for (i = 0; i < SET_N; i++)
			if (i != SET_HEAT)
				lrg_substance_part_register_setting (table[i].part, table[i].name, table[i].unit, table[i].real, table[i].meaning);
		g_once_init_leave (&done, 1);
	}
}

void
_lrg_ageing_settings_learn (void)
{
	learn ();
}

static gint
find (const gchar *name)
{
	guint i;

	for (i = 0; i < SET_N; i++)
		if (i != SET_HEAT && strcmp (table[i].name, name) == 0)
			return (gint) i;
	return -1;
}

static void
lrg_ageing_settings_finalize (GObject *object)
{
	g_weak_ref_clear (&LRG_AGEING_SETTINGS (object)->thing);
	G_OBJECT_CLASS (lrg_ageing_settings_parent_class)->finalize (object);
}

static void
lrg_ageing_settings_class_init (LrgAgeingSettingsClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_ageing_settings_finalize;
	learn ();
}

static void
lrg_ageing_settings_init (LrgAgeingSettings *self)
{
	g_weak_ref_init (&self->thing, NULL);
}

LrgAgeingSettings *
lrg_ageing_settings_get_default (void)
{
	static LrgAgeingSettings *settings = NULL;

	if (g_once_init_enter_pointer (&settings))
	{
		LrgAgeingSettings *made = g_object_new (LRG_TYPE_AGEING_SETTINGS, NULL);

		made->of_game = TRUE;
		g_once_init_leave_pointer (&settings, made);
	}
	return settings;
}

LrgAgeingSettings *
lrg_ageing_settings_new (GObject *thing)
{
	LrgAgeingSettings *self;

	g_return_val_if_fail (thing == NULL || G_IS_OBJECT (thing), NULL);
	self = g_object_new (LRG_TYPE_AGEING_SETTINGS, NULL);
	g_weak_ref_set (&self->thing, thing);
	return self;
}

/* (transfer full) (nullable): whom the parts are asked for */
static GObject *
thing_of (LrgAgeingSettings *self)
{
	GObject *thing;

	if (self->of_game)
		return NULL;
	thing = g_weak_ref_get (&self->thing);
	return thing != NULL ? thing : g_object_ref (G_OBJECT (self));
}

static LrgSubstanceParts *
parts_of (LrgAgeingSettings *self,
          GObject           *thing)
{
	return self->of_game ? lrg_substance_parts_get_default () : lrg_substance_parts_ensure (thing);
}

static gboolean
is_part (const gchar *name)
{
	return strcmp (name, "decay") == 0 || strcmp (name, "heat") == 0;
}

void
lrg_ageing_settings_set (LrgAgeingSettings *self,
                         const gchar       *name,
                         gdouble            value)
{
	g_autoptr(GObject)  thing = NULL;
	g_autoptr(GError)   error = NULL;
	LrgSubstanceParts  *parts;
	gchar               number[G_ASCII_DTOSTR_BUF_SIZE];
	gint                known;

	g_return_if_fail (LRG_IS_AGEING_SETTINGS (self));
	g_return_if_fail (name != NULL && *name != '\0');
	if (isnan (value))
		return;
	value = CLAMP (value, 0.0, 1e12);
	thing = thing_of (self);
	parts = parts_of (self, thing);
	if (is_part (name))
	{
		lrg_substance_parts_set (parts, name, value > 0.0 ? LRG_SUBSTANCE_SWITCH_ON : LRG_SUBSTANCE_SWITCH_OFF);
		if (value > 0.0)
			lrg_substance_parts_set_factor (parts, name, value);
		return;
	}
	known = find (name);
	if (!lrg_substance_parts_set_setting (parts, known >= 0 ? table[known].part : "decay", name, g_ascii_dtostr (number, sizeof number, value), &error))
		g_warning ("lrg_ageing_settings_set: %s", error->message);
}

void
lrg_ageing_settings_unset (LrgAgeingSettings *self,
                           const gchar       *name)
{
	g_autoptr(GObject)  thing = NULL;
	LrgSubstanceParts  *parts;
	gint                known;

	g_return_if_fail (LRG_IS_AGEING_SETTINGS (self));
	g_return_if_fail (name != NULL);
	thing = thing_of (self);
	parts = parts_of (self, thing);
	if (is_part (name))
	{
		lrg_substance_parts_set (parts, name, LRG_SUBSTANCE_SWITCH_UNSAID);
		lrg_substance_parts_set_factor (parts, name, (gdouble) NAN);
		return;
	}
	known = find (name);
	(void) lrg_substance_parts_set_setting (parts, known >= 0 ? table[known].part : "decay", name, NULL, NULL);
}

gdouble
lrg_ageing_settings_get (LrgAgeingSettings *self,
                         const gchar       *name)
{
	g_autoptr(GObject) thing = NULL;
	gdouble            value;
	gint               known;

	g_return_val_if_fail (LRG_IS_AGEING_SETTINGS (self), 0.0);
	g_return_val_if_fail (name != NULL, 0.0);
	learn ();
	thing = thing_of (self);
	if (is_part (name))
		return lrg_substance_part_is_on (thing, name) ? lrg_substance_part_get_factor (thing, name) : 0.0;
	known = find (name);
	value = lrg_substance_part_get_setting (thing, known >= 0 ? table[known].part : "decay", name);
	if (!isfinite (value) && known < 0)
		value = lrg_substance_part_get_setting (thing, "heat", name);
	/* a law of a game's own is wanted when its part is, or why was it registered */
	return isfinite (value) ? MAX (value, 0.0) : 1.0;
}

guint
_lrg_ageing_settings_get_stamp (void)
{
	return lrg_substance_parts_get_generation ();
}

void
_lrg_ageing_settings_look (LrgAgeingSettings *self,
                           gdouble           *out)
{
	const gboolean ages = lrg_ageing_settings_get (self, "decay") > 0.0;
	guint          i;

	for (i = 0; i < SET_N; i++)
		out[i] = lrg_ageing_settings_get (self, table[i].name);
	/* what a part that is off would do */
	for (i = 0; i < SET_N_PARTS; i++)
		if (!(strcmp (table[i].part, "decay") == 0 ? ages : out[SET_HEAT] > 0.0))
			out[i] = 0.0;
}

const gdouble *
_lrg_ageing_settings_get_values (LrgAgeingSettings *self)
{
	const guint generation = lrg_substance_parts_get_generation ();

	if (self->asked && self->generation == generation)
		return self->values;
	self->generation = generation;
	self->asked = TRUE;
	self->factor = lrg_ageing_settings_get (self, "decay");
	self->ages = self->factor > 0.0;
	_lrg_ageing_settings_look (self, self->values);
	return self->values;
}

/* Its thing is in another world, where other parts may be on. */
void
_lrg_ageing_settings_ask_again (LrgAgeingSettings *self)
{
	self->asked = FALSE;
}

gboolean
_lrg_ageing_settings_ages (LrgAgeingSettings *self)
{
	(void) _lrg_ageing_settings_get_values (self);
	return self->ages;
}

gdouble
_lrg_ageing_settings_get_law (LrgAgeingSettings *self,
                              const gchar       *law)
{
	(void) _lrg_ageing_settings_get_values (self);
	return self->ages ? self->factor * lrg_ageing_settings_get (self, law) : 0.0;
}
