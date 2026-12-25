/* lrg-ageing-laws.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The laws of the engine, each with where it is from.  None of them knows a
 * material by name: what is not told of one is taken as for the material the
 * formula was fitted to, as said beside it.
 */

#include "config.h"

#include <string.h>

#include "lrg-ageing-private.h"
#include "lrg-ageing-law.h"

#define GAS     (8.314462618)
#define DAY     (86400.0)

/* Most laws are two functions and a row of names. */
typedef void (*RateFunc) (LrgAgeing             *thing,
                          const gdouble         *numbers,
                          const LrgSurroundings *around,
                          LrgAgeingRate         *out);
typedef gdouble (*ChangeFunc) (LrgAgeing     *thing,
                               const gdouble *numbers,
                               gdouble        amount,
                               const gchar   *property,
                               gdouble        value);

#define LRG_TYPE_AGEING_BUILTIN (lrg_ageing_builtin_get_type ())
G_DECLARE_FINAL_TYPE (LrgAgeingBuiltin, lrg_ageing_builtin, LRG, AGEING_BUILTIN, LrgAgeingLaw)

struct _LrgAgeingBuiltin
{
	LrgAgeingLaw parent_instance;

	RateFunc     rate;
	ChangeFunc   change;
};

G_DEFINE_FINAL_TYPE (LrgAgeingBuiltin, lrg_ageing_builtin, LRG_TYPE_AGEING_LAW)

static void
builtin_get_rate (LrgAgeingLaw          *self,
                  LrgAgeing             *thing,
                  const gdouble         *numbers,
                  guint                  n_numbers,
                  const LrgSurroundings *around,
                  gdouble                amount,
                  LrgAgeingRate         *out)
{
	LRG_AGEING_BUILTIN (self)->rate (thing, numbers, around, out);
}

static gdouble
builtin_change (LrgAgeingLaw  *self,
                LrgAgeing     *thing,
                const gdouble *numbers,
                guint          n_numbers,
                gdouble        amount,
                const gchar   *property,
                gdouble        value)
{
	return LRG_AGEING_BUILTIN (self)->change (thing, numbers, amount, property, value);
}

static void
lrg_ageing_builtin_class_init (LrgAgeingBuiltinClass *klass)
{
	LRG_AGEING_LAW_CLASS (klass)->get_rate = builtin_get_rate;
	LRG_AGEING_LAW_CLASS (klass)->change = builtin_change;
}

static void
lrg_ageing_builtin_init (LrgAgeingBuiltin *self)
{
}

/* red, green or blue: 0, 1 or 2; -1 for anything else */
static gint
channel (const gchar *property)
{
	return strcmp (property, "red") == 0 ? 0 : strcmp (property, "green") == 0 ? 1 : strcmp (property, "blue") == 0 ? 2 : -1;
}

static gdouble
mix (gdouble a,
     gdouble b,
     gdouble share)
{
	return a + (b - a) * share;
}

/* ==========================================================================
 * Corrosion, in m
 *
 * In the air: ISO 9223:2012, equations 1 to 4, for the first year, and ISO
 * 9224:2012 for the ones after, evenly from the 20th on (its equation 3).
 * "corrosion-rate" is the sum of both parts in the reference surroundings; what
 * tells one metal from another there are eight numbers more, those of steel when
 * they are not known.  The formulas are for the means of a year, and are taken for
 * each moment here.  They know no dry room: below some 60 % humidity (Vernon), and
 * less with salt, there is no water on a metal, and it does not rust.
 *
 * Under water: EN 1993-5:2007, table 4-2.  0.25, 0.90, 1.75, 2.60 and 3.50 mm of
 * steel after 5 to 100 years in the sea are 0.1 mm times the square root of years,
 * not slower than 0.035 mm a year; twice that where it is wet and dry by turns;
 * in fresh water 0.045 mm times years^0.75.  Warmth doubles it in 30 K, as Uhlig
 * has it for a given oxygen; moving water brings more of that.
 * ========================================================================== */

enum
{
	C_RATE, C_SEA, C_SLOWING, C_SALT_SHARE, C_SULPHUR_POWER, C_SULPHUR_DAMP, C_SALT_POWER, C_SALT_DAMP, C_SALT_WARM, C_COLD,
	C_HOT, C_WASHES, C_GAIN, C_DENSITY, C_TURNS, C_NEW_RED, C_NEW_GREEN, C_NEW_BLUE, C_OLD_RED, C_OLD_GREEN, C_OLD_BLUE
};

static const gchar * const corrosion_numbers[] = {
	"corrosion-rate", "corrosion-rate-sea", "corrosion-slowing", "corrosion-salt-share", "corrosion-sulphur-power",
	"corrosion-sulphur-damp", "corrosion-salt-power", "corrosion-salt-damp", "corrosion-salt-warm", "corrosion-cold",
	"corrosion-hot", "rust-washes", "rust-gain", "density", "rust-turns", "rust-red", "rust-green", "rust-blue",
	"old-rust-red", "old-rust-green", "old-rust-blue", NULL
};

static void
corrosion_rate (LrgAgeing             *thing,
                const gdouble         *n,
                const LrgSurroundings *a,
                LrgAgeingRate         *out)
{
	const gdouble *set = _lrg_ageing_get_values (thing);
	const gdouble year = n[C_RATE] * LRG_YEAR;
	const gdouble t = ageing_within (a->temperature - AGEING_ICE, -40.0, 60.0);
	const gdouble h = 100.0 * a->humidity;
	const gdouble b = ageing_within (ageing_or (n[C_SLOWING], 0.523), 0.05, 1.0);
	const gdouble in = a->immersion;
	gdouble       air = 0.0;
	gdouble       water = 0.0;
	gdouble       water_b = 0.5;
	gdouble       water_least = 0.0;

	if (in < 1.0)
	{
		const gdouble salt_share = ageing_within (ageing_or (n[C_SALT_SHARE], 0.1632), 0.0, 1.0);
		const gdouble warm = t - 10.0;
		const gdouble f = warm <= 0.0 ? ageing_or (n[C_COLD], 0.150) * warm : -ageing_or (n[C_HOT], 0.054) * warm;
		/* what is on it: water, or brine that stays wet in drier air */
		const gdouble brine = a->salt / (a->salt + 60.0);
		const gdouble damp = ageing_ramp (a->humidity, 0.50 - 0.15 * brine, 0.70 - 0.10 * brine);

		air = (1.0 - salt_share) * pow (a->sulphur / 5.0, ageing_or (n[C_SULPHUR_POWER], 0.52)) *
		      exp (ageing_or (n[C_SULPHUR_DAMP], 0.020) * (h - 75.0) + f) +
		      salt_share * pow (a->salt / 3.0, ageing_or (n[C_SALT_POWER], 0.62)) *
		      exp (ageing_or (n[C_SALT_DAMP], 0.033) * (h - 75.0) + ageing_or (n[C_SALT_WARM], 0.040) * warm);
		air *= year * damp * MIN (a->oxygen, 1.0) * (1.0 - in);
	}
	if (in > 0.0)
	{
		const gdouble sea = ageing_within (a->salinity / 0.035, 0.0, 1.0);
		const gdouble frozen = ageing_ramp (t, -3.0, -1.0);

		water = ageing_or (n[C_SEA], 4.5 * n[C_RATE]) * LRG_YEAR * mix (0.45, 1.0, sea);
		water *= a->oxygen * exp (set[SET_WATER_WARM] * (t - 11.0)) * frozen;
		/* wet and dry by turns is worst; there the waves are in it already */
		if (in < 1.0)
			water *= in * (1.0 + set[SET_WATER_SPLASH] * (1.0 - in));
		else
			water *= 1.0 + set[SET_WATER_FLOW] * sqrt (MIN (a->flow, 10.0));
		water_b = mix (0.75, 0.5, sea);
		water_least = 0.35 * sea * water;
	}
	out->first = air + water;
	if (out->first <= 0.0)
		return;
	out->slowing = (air * b + water * water_b) / out->first;
	out->least = air * b * pow (20.0, b - 1.0) + water_least;
}

static gdouble
corrosion_change (LrgAgeing     *thing,
                  const gdouble *n,
                  gdouble        amount,
                  const gchar   *property,
                  gdouble        value)
{
	gint c;

	if (strcmp (property, "thickness") == 0)
		return value - amount;
	if (strcmp (property, "crust-metal") == 0)
		return value + amount * ageing_or (n[C_DENSITY], 1000.0) * (1.0 - ageing_within (ageing_or (n[C_WASHES], 0.3), 0.0, 1.0));
	if (strcmp (property, "crust") == 0)
		return value + amount * ageing_or (n[C_DENSITY], 1000.0) * (1.0 - ageing_within (ageing_or (n[C_WASHES], 0.3), 0.0, 1.0)) *
		       MAX (ageing_or (n[C_GAIN], 1.0), 1.0);
	c = channel (property);
	if (c >= 0)
	{
		/* a few micrometres cover it, and thicker crust is another one: orange rust turns
		 * brown, brown copper turns green */
		const gdouble turns = MAX (ageing_or (n[C_TURNS], 5e-5), 1e-9);
		const gdouble fresh = ageing_or (n[C_NEW_RED + c], 0.62 + 0.01 * c);
		const gdouble old = ageing_or (n[C_OLD_RED + c], fresh);
		const gdouble share = amount * amount / (amount * amount + turns * turns);

		return mix (value, mix (fresh, old, share), 1.0 - exp (-amount / MIN (4e-6, 0.4 * turns)));
	}
	return value;
}

/* ==========================================================================
 * Pits, in m: the deepest
 *
 * They grow with the cube root of time (Aziz and Godard).  "pitting-rate" is their
 * depth after a year in the warm sea; in the air some of that ("pitting-air-share", a
 * half when it is not known), by the salt that lies there: 6061 had pits of 0.13 mm after
 * seven years at two shores.  Below its "pitting-point" a stainless steel
 * has none (ASTM G48 measures it).
 * ========================================================================== */

static const gchar * const pitting_numbers[] = { "pitting-rate", "pitting-point", "pitting-air-share", NULL };

static void
pitting_rate (LrgAgeing             *thing,
              const gdouble         *n,
              const LrgSurroundings *a,
              LrgAgeingRate         *out)
{
	const gdouble *set = _lrg_ageing_get_values (thing);
	const gdouble sea = a->immersion * ageing_within (a->salinity / 0.01, 0.0, 1.0);
	const gdouble air = (1.0 - a->immersion) * ageing_within (ageing_or (n[2], 0.5), 0.0, 1.0) * a->salt / (a->salt + 300.0) * ageing_ramp (a->humidity, 0.35, 0.65);
	const gdouble warm = isfinite (n[1]) ? ageing_ramp (a->temperature, n[1] - 5.0, n[1] + 5.0) : 1.0;

	out->first = n[0] * LRG_YEAR * (sea + air) * warm * MIN (a->oxygen, 1.0);
	out->slowing = set[SET_PIT_SLOWING];
}

static gdouble
pitting_change (LrgAgeing     *thing,
                const gdouble *n,
                gdouble        amount,
                const gchar   *property,
                gdouble        value)
{
	return strcmp (property, "pit-depth") == 0 ? value + amount : value;
}

/* ==========================================================================
 * Rot, in seconds of the best conditions for it
 *
 * The dose of Thelandersson and others (2011; VTT W181, equation 5), a simpler form
 * of Brischke and Rapp's (2008): the square of the moisture by 0.30, times the
 * temperature by 30 degrees; none below 20 to 25 % of water, as they say it should
 * be, and none in the heat of more than 40 degrees.  "rot-rate" is that of a post in the
 * earth, at some 20 degrees and wet through ("rot-reference"), where the dose goes on at
 * two thirds of the best speed.  "rot-delay" is the dose until
 * it begins to show, 325 days for spruce (Isaksson and others 2013), and from there
 * on "rot-rate" is the share of its mass that goes; Viitanen's 0.0068 % an hour for
 * pine in wet warm air are 1.9e-8 a second.  A hundredth of the mass costs four of
 * the bending strength (Winandy and others 2000).
 * ========================================================================== */

static const gchar * const rot_numbers[] = { "rot-rate", "rot-delay", NULL };

static void
rot_rate (LrgAgeing             *thing,
          const gdouble         *n,
          const LrgSurroundings *a,
          LrgAgeingRate         *out)
{
	const gdouble *set = _lrg_ageing_get_values (thing);
	const gdouble t = a->temperature - AGEING_ICE;
	const gdouble u = lrg_surroundings_get_wood_wetness (a);
	const gdouble full = ageing_within (u / MAX (set[SET_ROT_FULL], 1e-3), 0.0, 1.0);

	out->first = LRG_YEAR * full * full * ageing_ramp (u, set[SET_ROT_LEAST], set[SET_ROT_LEAST] + 0.05) * ageing_within (t / MAX (set[SET_ROT_WARM], 0.1), 0.0, 1.0) *
	             (1.0 - ageing_ramp (t, set[SET_ROT_WARM] + 8.0, set[SET_ROT_WARM] + 15.0)) * MIN (a->oxygen, 1.0) * (1.0 - 0.9 * a->immersion);
}

static gdouble
rot_lost (LrgAgeing     *thing,
          const gdouble *n,
          gdouble        amount)
{
	const gdouble *set = _lrg_ageing_get_values (thing);
	const gdouble  there = ageing_within (set[SET_ROT_REFERENCE] / MAX (set[SET_ROT_WARM], 0.1), 1e-3, 1.0);

	return 1.0 - exp (-n[0] / there * MAX (amount - ageing_or (n[1], 325.0 * DAY), 0.0));
}

static gdouble
rot_change (LrgAgeing     *thing,
            const gdouble *n,
            gdouble        amount,
            const gchar   *property,
            gdouble        value)
{
	const gdouble lost = rot_lost (thing, n, amount);
	gint          c;

	if (lost <= 0.0)
		return value;
	if (strcmp (property, "density") == 0)
		return value * (1.0 - lost);
	if (g_str_has_suffix (property, "-strength") || strcmp (property, "stiffness") == 0 || strcmp (property, "hardness") == 0)
		return value * exp (-_lrg_ageing_get_values (thing)[SET_ROT_STRENGTH] * lost);
	if (strcmp (property, "toughness") == 0 || strcmp (property, "strain-at-break") == 0)
		return value * exp (-8.0 * lost);
	c = channel (property);
	if (c >= 0)
		return mix (value, 0.17 - 0.035 * c, 1.0 - exp (-6.0 * lost));
	return value;
}

/* ==========================================================================
 * Sun, in halvings of how far it stretches
 *
 * "sun-dose" is the sunlight in J/m2 after which it stretches half as far before it
 * breaks, at 25 degrees; warmth helps by "sun-energy", 30 kJ/mol when not known.
 * ========================================================================== */

static gdouble
arrhenius (gdouble energy,
           gdouble temperature,
           gdouble reference)
{
	return exp (ageing_within (-energy / GAS * (1.0 / MAX (temperature, 50.0) - 1.0 / reference), -200.0, 60.0));
}

static const gchar * const sun_numbers[] = { "sun-dose", "sun-energy", NULL };

static void
sun_rate (LrgAgeing             *thing,
          const gdouble         *n,
          const LrgSurroundings *a,
          LrgAgeingRate         *out)
{
	out->first = a->sun * (1.0 - 0.9 * a->immersion) * LRG_YEAR / n[0] * arrhenius (ageing_or (n[1], 30e3), a->temperature, 298.15) *
	             MIN (a->oxygen, 1.0);
}

static gdouble
brittle_change (LrgAgeing     *thing,
                const gdouble *n,
                gdouble        amount,
                const gchar   *property,
                gdouble        value)
{
	const gdouble left = exp2 (-amount);

	if (strcmp (property, "strain-at-break") == 0)
		return value * left;
	if (strcmp (property, "toughness") == 0)
		return value * (0.1 + 0.9 * left);
	if (strcmp (property, "tensile-strength") == 0 || strcmp (property, "bending-strength") == 0)
		return value * (0.3 + 0.7 * sqrt (left));
	return value;
}

/* ==========================================================================
 * Warmth, in halvings as well
 *
 * "ageing-life" is how long that takes in the air at 23 degrees and "ageing-energy"
 * what Arrhenius needs, 90 kJ/mol when not known, as for most rubbers.
 * ========================================================================== */

static const gchar * const warmth_numbers[] = { "ageing-life", "ageing-energy", NULL };

static void
warmth_rate (LrgAgeing             *thing,
             const gdouble         *n,
             const LrgSurroundings *a,
             LrgAgeingRate         *out)
{
	out->first = LRG_YEAR / n[0] * arrhenius (ageing_or (n[1], 90e3), a->temperature, 296.15) * MIN (a->oxygen, 1.0);
}

/* ==========================================================================
 * Fading, in doses of sunlight: to 1/e of the way to its faded colour, which is a
 * pale grey of its own brightness when it is not known.
 * ========================================================================== */

static const gchar * const fading_numbers[] = { "fade-dose", "faded-red", "faded-green", "faded-blue", NULL };

static void
fading_rate (LrgAgeing             *thing,
             const gdouble         *n,
             const LrgSurroundings *a,
             LrgAgeingRate         *out)
{
	out->first = a->sun * (1.0 - 0.9 * a->immersion) * LRG_YEAR / n[0];
}

static gdouble
fading_change (LrgAgeing     *thing,
               const gdouble *n,
               gdouble        amount,
               const gchar   *property,
               gdouble        value)
{
	const gint c = channel (property);

	return c < 0 ? value : mix (value, ageing_or (n[1 + c], 0.30 + 0.55 * value), 1.0 - exp (-amount));
}

/* ==========================================================================
 * Chalking, in m: sunlight takes the face off a paint, "chalking-rate" in m/s under
 * a full sun of 1000 W/m2.
 * ========================================================================== */

static const gchar * const chalking_numbers[] = { "chalking-rate", NULL };

static void
chalking_rate (LrgAgeing             *thing,
               const gdouble         *n,
               const LrgSurroundings *a,
               LrgAgeingRate         *out)
{
	out->first = n[0] * LRG_YEAR * a->sun / 1000.0 * (1.0 - 0.9 * a->immersion);
}

static gdouble
thinner (LrgAgeing     *thing,
         const gdouble *n,
         gdouble        amount,
         const gchar   *property,
         gdouble        value)
{
	return strcmp (property, "thickness") == 0 ? value - amount : value;
}

/* ==========================================================================
 * Rain, in m: "rain-loss" is what a metre of clean rain takes, 18.8 um of marble and
 * limestone, more by its acid, 0.016 um for each umol/l, and by sulphur dioxide that
 * settled there (Lipfert 1989).  Oil goes the same way, faster.
 * ========================================================================== */

static const gchar * const rain_numbers[] = { "rain-loss", NULL };

static void
rain_rate (LrgAgeing             *thing,
           const gdouble         *n,
           const LrgSurroundings *a,
           LrgAgeingRate         *out)
{
	const gdouble acid = 1e6 * pow (10.0, -a->acidity);
	const gdouble frozen = ageing_ramp (a->temperature, AGEING_ICE - 1.0, AGEING_ICE + 1.0);

	out->first = n[0] / 18.8 * ((18.8 + 0.016 * acid) * a->rain * LRG_YEAR + 0.208 * MIN (a->rain * LRG_YEAR, 1.0) * a->sulphur) * frozen;
}

/* ==========================================================================
 * Frost, in m: "frost-loss" is what comes off when it freezes and thaws full of
 * water.  Below some eight tenths full there is room for the ice (Fagerlund's
 * critical saturation), and salt makes it several times worse, which is a rule of
 * thumb.
 * ========================================================================== */

static const gchar * const frost_numbers[] = { "frost-loss", "water-capacity", NULL };

static void
frost_rate (LrgAgeing             *thing,
            const gdouble         *n,
            const LrgSurroundings *a,
            LrgAgeingRate         *out)
{
	const gdouble *set = _lrg_ageing_get_values (thing);
	const gdouble days = 1.0 - (1.0 - a->immersion) * exp (-a->rain * DAY / 2e-3);
	const gdouble full = isfinite (a->wetness) && n[1] > 0.0 ? a->wetness / n[1] : 0.0;
	const gdouble soaked = full > 0.0 ? ageing_ramp (full, set[SET_FROST_FULL], set[SET_FROST_FULL] + 0.17) : days;

	out->first = n[0] * a->thaws * LRG_YEAR * soaked * (1.0 + set[SET_FROST_SALT] * a->salt / (a->salt + 300.0));
}

/* ==========================================================================
 * Carbonation, in m: how deep the air has taken the lye out of concrete that keeps
 * steel in it from rusting.  "carbonation-rate" is that after a year under a roof at
 * 65 % humidity; the humidity as in the fib Model Code for Service Life Design (2006).
 * ========================================================================== */

static const gchar * const carbonation_numbers[] = { "carbonation-rate", NULL };

static void
carbonation_rate (LrgAgeing             *thing,
                  const gdouble         *n,
                  const LrgSurroundings *a,
                  LrgAgeingRate         *out)
{
	const gdouble dry = MAX (1.0 - pow (ageing_within (a->humidity, 0.0, 1.0), 5.0), 0.0) / (1.0 - pow (0.65, 5.0));
	const gdouble days = 1.0 - exp (-a->rain * DAY / 2e-3);

	/* very dry: there is no water to dissolve it in */
	out->first = n[0] * pow (dry, 1.25) * ageing_ramp (a->humidity, 0.10, 0.45) * (1.0 - 0.5 * days) * (1.0 - a->immersion);
	out->slowing = 0.5;
}

static gdouble
deeper (LrgAgeing     *thing,
        const gdouble *n,
        gdouble        amount,
        const gchar   *property,
        gdouble        value)
{
	return strcmp (property, "crust-depth") == 0 ? MAX (value, amount) : value;
}

/* ==========================================================================
 * Salting, in m: how deep there is as much chloride as steel in concrete bears, by
 * Fick's law with "chloride-diffusivity".  0.05 % of the concrete are too much, and
 * up to 0.8 % are at its face in the spray; warmth as in Life-365.
 * ========================================================================== */

static const gchar * const salting_numbers[] = { "chloride-diffusivity", NULL };

static gdouble
inverse_erfc (gdouble y)
{
	gdouble low = 0.0;
	gdouble high = 6.0;
	guint   i;

	for (i = 0; i < 50; i++)
	{
		const gdouble middle = 0.5 * (low + high);

		if (erfc (middle) > y)
			low = middle;
		else
			high = middle;
	}
	return 0.5 * (low + high);
}

static void
salting_rate (LrgAgeing             *thing,
              const gdouble         *n,
              const LrgSurroundings *a,
              LrgAgeingRate         *out)
{
	const gdouble *set = _lrg_ageing_get_values (thing);
	const gdouble sea = MAX (a->salt / (a->salt + 200.0), MIN (a->immersion * a->salinity / 0.035, 1.0));
	const gdouble face = set[SET_SALT_FACE] * sea;

	if (face <= set[SET_SALT_LIMIT])
		return;
	out->first = 2.0 * inverse_erfc (set[SET_SALT_LIMIT] / face) * sqrt (n[0] * LRG_YEAR * arrhenius (35e3, a->temperature, 293.15));
	out->slowing = 0.5;
}

/* ==========================================================================
 * Shipworms and gribble, in seconds of the best conditions for them
 *
 * Wood in the warm sea is not rotted but eaten: "borer-rate" is the share of what is there
 * that goes in a second.  Panels of pine in the Black Sea were bored through more than half
 * after seven months at three places (Can and Sivrikaya 2020, BioResources 15, 4271).  Below 8
 * parts of salt in a thousand there are none, which is why there are old ships in the Baltic
 * (Lippert and others 2017), and none in the cold or without oxygen; from there up to full
 * speed at 15 parts and 15 degrees it is a guess.  It is a law of its own as nothing of that
 * is so in the earth.
 * ========================================================================== */

static const gchar * const borer_numbers[] = { "borer-rate", NULL };

static void
borer_rate (LrgAgeing             *thing,
            const gdouble         *n,
            const LrgSurroundings *a,
            LrgAgeingRate         *out)
{
	out->first = LRG_YEAR * ageing_ramp (a->immersion, 0.0, 0.5) * ageing_ramp (a->salinity, 0.008, 0.015) * ageing_ramp (a->temperature - AGEING_ICE, 5.0, 15.0) *
	             ageing_ramp (a->oxygen, 0.05, 0.4);
}

static gdouble
borer_change (LrgAgeing     *thing,
              const gdouble *n,
              gdouble        amount,
              const gchar   *property,
              gdouble        value)
{
	const gdouble left = exp (-n[0] * amount);

	/* tunnels: less wood in each section, and what is left is sound */
	if (strcmp (property, "density") == 0 || g_str_has_suffix (property, "-strength") || strcmp (property, "stiffness") == 0 || strcmp (property, "hardness") == 0 ||
	    strcmp (property, "toughness") == 0)
		return value * left;
	return value;
}

/* ==========================================================================
 * All of them
 * ========================================================================== */

static const struct
{
	const gchar         *name;
	const gchar         *unit;
	const gchar * const *numbers;
	RateFunc             rate;
	ChangeFunc           change;
} laws[] = {
	{ "corrosion", "m", corrosion_numbers, corrosion_rate, corrosion_change },
	{ "pitting", "m", pitting_numbers, pitting_rate, pitting_change },
	{ "rot", "s", rot_numbers, rot_rate, rot_change },
	{ "sun", "1", sun_numbers, sun_rate, brittle_change },
	{ "warmth", "1", warmth_numbers, warmth_rate, brittle_change },
	{ "fading", "1", fading_numbers, fading_rate, fading_change },
	{ "chalking", "m", chalking_numbers, chalking_rate, thinner },
	{ "rain", "m", rain_numbers, rain_rate, thinner },
	{ "frost", "m", frost_numbers, frost_rate, thinner },
	{ "carbonation", "m", carbonation_numbers, carbonation_rate, deeper },
	{ "salting", "m", salting_numbers, salting_rate, deeper },
	{ "borers", "s", borer_numbers, borer_rate, borer_change }
};

void
_lrg_ageing_register_builtins (void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (laws); i++)
	{
		g_autoptr(LrgAgeingBuiltin) law = g_object_new (LRG_TYPE_AGEING_BUILTIN, "name", laws[i].name, "unit", laws[i].unit,
		                                                "properties", laws[i].numbers, NULL);

		law->rate = laws[i].rate;
		law->change = laws[i].change;
		lrg_ageing_law_register (LRG_AGEING_LAW (law));
	}
}
