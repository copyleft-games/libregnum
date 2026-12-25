/* lrg-change-laws.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The laws of change that come with the engine, registered like those of a
 * game.
 */

#include "config.h"

#include <math.h>

#include "lrg-change-private.h"

#define GAS_CONSTANT (8.314462618)
#define NUMBER(what, name, otherwise) lrg_change_get_number ((what)->change, (what)->step, name, otherwise)

/* The rate at a temperature: `rate` at the temperature `at`, or `factor`, with the
 * activation energy `energy`, J/mol. */
static gdouble
rate_at (const LrgChangeCase *what)
{
	const gdouble energy = MAX (NUMBER (what, "energy", 0.0), 0.0);
	const gdouble t = MAX (what->temperature, 1.0);
	const gdouble factor = NUMBER (what, "factor", NAN);
	const gdouble needs = NUMBER (what, "needs-water", 0.0);
	gdouble       rate;

	if (isfinite (factor))
		rate = factor * exp (-energy / (GAS_CONSTANT * t));
	else
		rate = NUMBER (what, "rate", 0.0) * exp (-energy / GAS_CONSTANT * (1.0 / t - 1.0 / MAX (NUMBER (what, "at", 293.15), 1.0)));
	/* what needs water goes slower with little of it, what needs dryness with much */
	if (needs > 0.0)
		rate *= MIN (what->water / needs, 1.0);
	{
		/* none above, all of it at half of that and below */
		const gdouble most = NUMBER (what, "most-water", HUGE_VAL);

		if (isfinite (most) && most > 0.0)
			rate *= CLAMP (2.0 - 2.0 * what->water / most, 0.0, 1.0);
	}
	/* what is alive dies when it gets too hot; what is wet stands still in the frost */
	if (what->temperature > NUMBER (what, "until", HUGE_VAL) || what->temperature < NUMBER (what, "from-kelvin", 0.0))
		return 0.0;
	return make_within (rate, 0.0, 1e12);
}

/* Heat and time.  Order 1: what is left dwindles by the same part each second;
 * order 2: strength over time is the hyperbola of concrete, k t / (1 + k t)
 * (Carino 1984).  `waits`: seconds at the temperature `at` before it begins. */
static gdouble
change_by_heat (const LrgChangeCase *what,
                gpointer             user_data)
{
	const gdouble order = NUMBER (what, "order", 1.0);
	const gdouble waits = NUMBER (what, "waits", 0.0);
	const gdouble rate = rate_at (what);
	gdouble       seconds = what->seconds;

	if (waits > 0.0 && what->memory != NULL)
	{
		const gdouble speed = rate / MAX (NUMBER (what, "rate", rate), 1e-300);
		const gdouble before = *what->memory;

		*what->memory = MIN (before + speed * seconds, 1e15);
		if (*what->memory <= waits)
			return 0.0;
		if (before < waits)
			seconds *= (*what->memory - waits) / (*what->memory - before);
	}
	if (order > 1.5)
	{
		const gdouble left = what->share + what->done > 0.0 ? what->share / (what->share + what->done) : 0.0;
		const gdouble x = rate * seconds * left;

		return x / (1.0 + x);
	}
	return -expm1 (-rate * seconds);
}

/* Melting, and everything that begins at a temperature and is held up by the
 * heat it takes. */
static gdouble
change_above (const LrgChangeCase *what,
              gpointer             user_data)
{
	const gdouble over = what->temperature - NUMBER (what, "at", 373.15);
	const gdouble slow = NUMBER (what, "seconds", 0.0);
	const gdouble part = slow > 0.0 ? -expm1 (-what->seconds / slow) : 1.0;

	if (over <= 0.0)
		return 0.0;
	if (what->heat > 0.0 && what->share > 0.0)
		return MIN (part, over * what->heat_capacity / (what->heat * what->share));
	return part;
}

/* A diagram of time and temperature: rows of kelvin, seconds until a hundredth is
 * changed, seconds until ninety-nine are.  Between, Avrami's law; while it cools
 * each moment adds its part (Scheil). */
static gdouble
change_by_diagram (const LrgChangeCase *what,
                   gpointer             user_data)
{
	const gdouble *rows;
	const gdouble  t = what->temperature;
	const gdouble  all = what->share + what->done;
	const gdouble  x = all > 0.0 ? CLAMP (what->done / all, 0.0, 1.0 - 1e-12) : 0.0;
	gdouble        begin = 0.0;
	gdouble        end = 0.0;
	gdouble        power;
	gdouble        k;
	gdouble        before;
	guint          n;
	guint          i;

	if (!lrg_change_get_table (what->change, what->step, &n, &rows))
		return 0.0;
	for (i = 0; i + 1u < n; i++)
	{
		const gdouble *a = rows + 3 * i;
		const gdouble *b = a + 3;
		const gdouble  s = (t - a[0]) / (b[0] - a[0]);

		if (!(s >= 0.0 && s <= 1.0))
			continue;
		begin = exp ((1.0 - s) * log (MAX (a[1], 1e-6)) + s * log (MAX (b[1], 1e-6)));
		end = exp ((1.0 - s) * log (MAX (a[2], 1e-6)) + s * log (MAX (b[2], 1e-6)));
		break;
	}
	if (begin <= 0.0 || end <= begin)
		return 0.0;             /* off the diagram nothing happens */
	/* 1 - exp (-k t^n) is 0.01 at @begin and 0.99 at @end */
	power = log (log (100.0) / -log (0.99)) / log (end / begin);
	k = -log (0.99) / pow (begin, power);
	/* how long it would have taken here to come as far as it is */
	before = pow (-log1p (-x) / k, 1.0 / power);
	return -expm1 (-k * (pow (before + what->seconds, power) - pow (before, power)));
}

/* Koistinen and Marburger (1959): below `at` each kelvin colder changes the same
 * part, `per-kelvin`, of what is left, at once; warming up changes nothing. */
static gdouble
change_by_cooling (const LrgChangeCase *what,
                   gpointer             user_data)
{
	const gdouble from = MIN (NUMBER (what, "at", 273.15), what->coldest);

	return what->temperature < from ? -expm1 (-NUMBER (what, "per-kelvin", 0.011) * (from - what->temperature)) : 0.0;
}

/* Kneading and stirring: `energy` J/kg do most of it. */
static gdouble
change_by_mixing (const LrgChangeCase *what,
                  gpointer             user_data)
{
	return -expm1 (-what->mixing * what->seconds / MAX (NUMBER (what, "energy", 1e4), 1e-9));
}

static gdouble
change_by_pressure (const LrgChangeCase *what,
                    gpointer             user_data)
{
	const gdouble over = what->pressure / MAX (NUMBER (what, "at", 1e6), 1e-9);

	return over > 1.0 ? -expm1 (-what->seconds * (over - 1.0) / MAX (NUMBER (what, "seconds", 1.0), 1e-9)) : 0.0;
}

/* What becomes something else for having less water than `at`; more brings it
 * back when a second step says so with `wets: 1`. */
static gdouble
change_by_drying (const LrgChangeCase *what,
                  gpointer             user_data)
{
	const gdouble at = NUMBER (what, "at", 0.05);
	const gboolean wets = NUMBER (what, "wets", 0.0) > 0.5;

	return (wets ? what->water > at : what->water < at) ? -expm1 (-what->seconds / MAX (NUMBER (what, "seconds", 60.0), 1e-9)) : 0.0;
}

/* Hollomon and Jaffe (1945): ripeness is T (C + log10 of the hours) / 1000, and
 * time at one temperature counts at another as the time that gives the same. */
static gdouble
ripen_by_tempering (const LrgChangeCase *what,
                    gpointer             user_data)
{
	const gdouble c = NUMBER (what, "constant", 20.0);
	const gdouble t = MAX (what->temperature, 1.0) / 1000.0;
	const gdouble was = pow (10.0, CLAMP (what->ripeness / t - c, -300.0, 30.0));
	const gdouble hours = was + what->seconds / 3600.0;

	return hours > 0.0 ? MAX (t * (c + log10 (hours)) - what->ripeness, 0.0) : 0.0;
}

static gdouble
flaw_by_strain (const LrgFlawCase *what,
                gpointer           user_data)
{
	return what->strength > 0.0 ? what->stress / what->strength : 0.0;
}

/* Steam that has to find its way out: Darcy, with the depth and `lets-out`, the
 * permeability in m2; steam of 1.2e-5 Pa s and 0.6 kg/m3. */
static gdouble
flaw_by_steam (const LrgFlawCase *what,
               gpointer           user_data)
{
	const gdouble permeability = MAX (lrg_change_get_flaw_number (what->change, what->flaw, "lets-out", 1e-14), 1e-30);
	const gdouble pressure = what->steam * 1.2e-5 * what->depth * what->depth / (2.0 * permeability * 0.6);

	return what->strength > 0.0 ? pressure / what->strength : 0.0;
}

/* Water that freezes in what is not strong yet bursts it: concrete is safe from one
 * night of frost once it holds `needs`, 3.5 MPa (Powers 1962, ACI 306). */
static gdouble
flaw_by_frost (const LrgFlawCase *what,
               gpointer           user_data)
{
	const gdouble needs = MAX (lrg_change_get_flaw_number (what->change, what->flaw, "needs", 3.5e6), 1e-9);
	const gdouble half = 0.5 * what->water;

	return what->ice > 0.0 && what->compression < needs ? what->ice / MAX (half, 1e-9) : 0.0;
}

void
_lrg_change_register_built_in (void)
{
	static gboolean done = FALSE;

	if (done)
		return;
	done = TRUE;
	lrg_change_register_law ("arrhenius", change_by_heat, NULL, NULL);
	lrg_change_register_law ("above", change_above, NULL, NULL);
	lrg_change_register_law ("nose", change_by_diagram, NULL, NULL);
	lrg_change_register_law ("cooling", change_by_cooling, NULL, NULL);
	lrg_change_register_law ("mixing", change_by_mixing, NULL, NULL);
	lrg_change_register_law ("pressing", change_by_pressure, NULL, NULL);
	lrg_change_register_law ("drying", change_by_drying, NULL, NULL);
	lrg_change_register_law ("tempering", ripen_by_tempering, NULL, NULL);
	lrg_change_register_flaw ("strain", flaw_by_strain, NULL, NULL);
	lrg_change_register_flaw ("steam", flaw_by_steam, NULL, NULL);
	lrg_change_register_flaw ("frost", flaw_by_frost, NULL, NULL);
}
