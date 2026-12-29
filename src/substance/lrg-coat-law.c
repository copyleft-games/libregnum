/* lrg-coat-law.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every law is a few lines and has its source beside it; what is a guess says so.
 * docs/modules/groom/research.org has the papers and how they were read.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-coat-law.h"
#include "lrg-coat-private.h"
#include "lrg-sessile.h"
#include "lrg-substance.h"
#include "lrg-substance-library.h"

#define WATER_TENSION (0.0728)   /* N/m at 20 C */
#define SOAP_TENSION  (0.030)    /* of water with plenty of soap */
#define WATER_DENSITY (998.0)
#define GRAVITY       (9.81)
#define DEGREES       (G_PI / 180.0)

GType
lrg_coat_manner_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_COAT_ROLLS, "LRG_COAT_ROLLS", "rolls" },
			{ LRG_COAT_STANDS, "LRG_COAT_STANDS", "stands" },
			{ LRG_COAT_HANGS, "LRG_COAT_HANGS", "hangs" },
			{ LRG_COAT_DRINKS, "LRG_COAT_DRINKS", "drinks" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCoatManner", values));
	}
	return type;
}

static gdouble
share_of (gdouble value,
          gdouble otherwise)
{
	return isfinite (value) ? CLAMP (value, 0.0, 1.0) : otherwise;
}

gboolean
lrg_coat_traits_init (LrgCoatTraits       *traits,
                      LrgSubstanceAskFunc  ask,
                      gpointer             substance)
{
	enum { RADIUS, COUNT, LENGTH, DEPTH, WET_DEPTH, MASS, DENSITY, SPACING, GAP, ANGLE, SPREAD, BARE, BARE_SPREAD, SOAKS, DIFFUSES, SWELLS, STIFF, WET_STIFF, N };
	/* where nobody says anything: a dog.  Diffusivity: J. Cosmet. Sci. 71 (2020) 313 */
	static const struct
	{
		const gchar *name;
		gdouble      otherwise;
		gdouble      least;
		gdouble      most;
	} asked[N] = {
		{ "fibre-radius", 20e-6, 1e-8, 1e-2 }, { "fibre-count", 0.0, 0.0, 1e12 }, { "fibre-length", 0.03, 1e-5, 100.0 },
		{ "coat-depth", 0.02, 1e-5, 10.0 }, { "coat-wet-depth", 0.5, 0.01, 1.0 }, { "coat-mass", 0.0, 0.0, 1e3 },
		{ "fibre-density", 1320.0, 100.0, 1e5 }, { "fibre-spacing", 0.0, 0.0, 1e5 }, { "coat-gap", 0.0, 0.0, 1.0 },
		{ "water-angle", 95.0, 0.0, 180.0 }, { "water-angle-spread", 30.0, 0.0, 180.0 }, { "water-angle-bare", 72.0, 0.0, 180.0 },
		{ "water-angle-bare-spread", 40.0, 0.0, 180.0 }, { "fibre-soaks", 0.31, 0.0, 10.0 }, { "water-diffusivity", 4.5e-13, 1e-20, 1.0 },
		{ "swelling", 0.32, 0.0, 100.0 }, { "fibre-stiffness", 4e9, 1.0, 1e13 }, { "fibre-stiffness-wet", 0.0, 0.0, 1e13 }
	};
	gdouble  v[N], fill;
	gboolean said[N];
	guint    i;

	g_return_val_if_fail (traits != NULL, FALSE);

	if (ask == NULL && substance != NULL)
	{
		substance = lrg_substance_library_get (lrg_substance_library_get_default (), substance, NULL);
		ask = substance != NULL ? lrg_substance_ask : NULL;
	}
	for (i = 0; i < N; i++)
	{
		v[i] = ask != NULL ? ask (substance, asked[i].name, 293.15, 0.0, 0.0) : NAN;
		said[i] = isfinite (v[i]);
		v[i] = said[i] ? CLAMP (v[i], asked[i].least, asked[i].most) : asked[i].otherwise;
	}
	memset (traits, 0, sizeof *traits);
	traits->radius = v[RADIUS];
	traits->count = v[COUNT];
	traits->length = v[LENGTH];
	traits->depth = v[DEPTH];
	traits->wet_depth = v[WET_DEPTH];
	traits->density = v[DENSITY];
	traits->mass = v[MASS] > 0.0 ? v[MASS] : v[COUNT] * G_PI * v[RADIUS] * v[RADIUS] * v[LENGTH] * v[DENSITY];
	if (!(traits->mass > 0.0))
		traits->mass = 0.5;
	/* what does not fit into the depth is not in it */
	fill = CLAMP (traits->mass / traits->density / traits->depth, 1e-6, 0.9);
	traits->mass = fill * traits->density * traits->depth;
	/* rows of cylinders, as Srinivasan and others have them: the middle of one to that of
	 * the next, by their thickness */
	traits->spacing = v[SPACING] > 0.0 ? MAX (v[SPACING], 1.0) : MAX (0.5 * sqrt (G_PI / fill), 1.0);
	/* the open area between fibres by the length of their edges */
	traits->gap = v[GAP] > 0.0 ? v[GAP] : traits->radius * (1.0 - fill) / fill;
	traits->layers = v[SPACING] > 0.0 ? 1.0 : MAX (traits->depth / (2.0 * traits->radius * traits->spacing), 1.0);
	traits->angle = v[ANGLE];
	traits->receding = MAX (v[ANGLE] - v[SPREAD], 0.0);
	traits->bare_angle = MIN (v[BARE], v[ANGLE]);
	traits->bare_receding = MIN (MAX (v[BARE] - v[BARE_SPREAD], 0.0), traits->receding);
	traits->soaks = v[SOAKS];
	traits->diffusivity = v[DIFFUSES];
	traits->swelling = v[SWELLS];
	traits->stiffness = v[STIFF];
	/* two to three times as stiff dry (J. Cosmet. Sci. 72 (2021) 673) */
	traits->wet_stiffness = v[WET_STIFF] > 0.0 ? v[WET_STIFF] : traits->stiffness / 2.5;
	traits->packing = 0.6;
	return said[RADIUS] && said[DEPTH];
}

/* of a drop on rows of cylinders (Cassie and Baxter 1944), as cosine */
static gdouble
cassie (gdouble angle,
        gdouble spacing)
{
	return ((G_PI - angle) * lrg_det_cos (angle) + lrg_det_sin (angle)) / spacing - 1.0;
}

/* What it costs to fill the coat, by 2 R g for each fibre: below 0 it stays filled.  For one
 * row this is the energy of Srinivasan and others 2014; each further row only adds its
 * own faces, and the skin below comes last. */
static gdouble
cost_of_filling (gdouble angle,
                 gdouble spacing,
                 gdouble layers)
{
	const gdouble c = lrg_det_cos (angle);

	return -angle * c - (spacing - lrg_det_sin (angle)) - (layers - 1.0) * G_PI * c - spacing * c;
}

static gdouble
mix_angles (gdouble a,
            gdouble b,
            gdouble t)
{
	return lrg_det_acos (CLAMP (lrg_det_cos (a) + (lrg_det_cos (b) - lrg_det_cos (a)) * t, -1.0, 1.0));
}

/* The angle of a liquid of another tension on the same thing (Girifalco and Good 1957):
 * what draws it on grows with the root of its tension. */
static gdouble
with_tension (gdouble angle,
              gdouble tension)
{
	return lrg_det_acos (CLAMP ((1.0 + lrg_det_cos (angle)) * sqrt (WATER_TENSION / tension) - 1.0, -1.0, 1.0));
}

void
_lrg_coat_law_get_wetting (const LrgCoatTraits *traits,
                           gdouble              grease,
                           gdouble              soap,
                           gdouble              oil,
                           gdouble              oil_opens,
                           LrgCoatWetting      *w)
{
	const gdouble oiled = 85.0 * DEGREES, oiled_receding = 40.0 * DEGREES;   /* crude oil under water: guesses */
	gdouble       radius, spacing, gap, angle, receding, low, high, pore;
	guint         i;

	grease = share_of (grease, 1.0);
	soap = share_of (soap, 0.0);
	oil = share_of (oil, 0.0);
	w->tension = WATER_TENSION + (SOAP_TENSION - WATER_TENSION) * soap;
	/* a fibre with patches of grease (Cassie 1948) */
	angle = mix_angles (traits->bare_angle * DEGREES, traits->angle * DEGREES, grease);
	receding = mix_angles (traits->bare_receding * DEGREES, traits->receding * DEGREES, grease);
	angle = with_tension (mix_angles (angle, oiled, oil), w->tension);
	receding = with_tension (mix_angles (receding, MIN (oiled_receding, receding), oil), w->tension);
	/* oil glues fibres into clumps: thicker, with wider gaps */
	radius = traits->radius * (1.0 + 0.3 * oil_opens * oil);
	gap = traits->gap * (1.0 + oil_opens * oil);
	spacing = traits->spacing * (1.0 + 0.2 * oil_opens * oil);

	w->angle = angle / DEGREES;
	w->receding = receding / DEGREES;
	w->apparent = lrg_det_acos (CLAMP (cassie (angle, spacing), -1.0, 1.0)) / DEGREES;
	w->apparent_receding = lrg_det_acos (CLAMP (cassie (receding, spacing), -1.0, 1.0)) / DEGREES;

	/* the line on which it costs nothing to be full */
	low = 0.0;
	high = G_PI;
	for (i = 0; i < 40; i++)
	{
		const gdouble t = 0.5 * (low + high);

		if (cost_of_filling (t, spacing, traits->layers) < 0.0)
			low = t;
		else
			high = t;
	}
	w->critical = high / DEGREES;

	/* between two cylinders the surface bulges, held at @v round them; the most it bears:
	 * g sin (t - v) / (R (D* - sin v)) */
	low = 0.0;
	high = 0.0;
	for (i = 0; i < 200; i++)
	{
		const gdouble v = angle * (gdouble) i / 200.0;

		high = MAX (high, lrg_det_sin (MIN (angle - v, 0.5 * G_PI)) / MAX (spacing - lrg_det_sin (v), 1e-3));
	}
	w->fibre_pressure = w->tension / radius * high;
	/* and at the weak places a pore with straight walls */
	pore = -2.0 * w->tension * lrg_det_cos (angle) / gap;
	w->pressure = pore > 0.0 ? MIN (pore, w->fibre_pressure) : pore;
	/* full is the worse state, and the edge of the water lets go */
	w->returns = w->angle > w->critical && w->receding >= 90.0;
}

void
lrg_coat_law_get_wetting (const LrgCoatTraits *traits,
                          gdouble              grease,
                          gdouble              soap,
                          gdouble              oil,
                          LrgCoatWetting      *wetting)
{
	g_return_if_fail (traits != NULL && wetting != NULL);
	_lrg_coat_law_get_wetting (traits, grease, soap, oil, COAT_OIL_OPENS, wetting);
}

gdouble
lrg_coat_law_get_tilt (const LrgCoatWetting *wetting,
                       gdouble               volume)
{
	gdouble radius = 0.0, height = 0.0, grip, weight;

	g_return_val_if_fail (wetting != NULL, 90.0);
	volume = isfinite (volume) ? CLAMP (volume, 1e-15, 1.0) : 30e-9;
	lrg_sessile_get_shape (volume, wetting->apparent, sqrt (wetting->tension / (WATER_DENSITY * GRAVITY)), &radius, &height);
	grip = lrg_sessile_get_grip (wetting->tension, 2.0 * radius, wetting->apparent_receding, wetting->apparent);
	weight = WATER_DENSITY * volume * GRAVITY;
	return grip >= weight ? 90.0 : lrg_det_asin (grip / weight) / DEGREES;
}

LrgCoatManner
lrg_coat_law_get_manner (const LrgCoatWetting *wetting,
                         gdouble               volume)
{
	gdouble pushes, radius;

	g_return_val_if_fail (wetting != NULL, LRG_COAT_DRINKS);
	volume = isfinite (volume) ? CLAMP (volume, 1e-15, 1.0) : 30e-9;
	if (wetting->pressure <= 0.0)
		return LRG_COAT_DRINKS;
	/* what bends the skin of a drop presses under it, and its height */
	radius = lrg_det_cbrt (0.75 * volume / G_PI);
	pushes = 2.0 * wetting->tension / radius + WATER_DENSITY * GRAVITY * MIN (2.0 * radius, 5e-3);
	if (pushes > wetting->pressure && !wetting->returns)
		return LRG_COAT_HANGS;
	return lrg_coat_law_get_tilt (wetting, volume) <= 20.0 ? LRG_COAT_ROLLS : LRG_COAT_STANDS;
}

/* Guggenheim, Anderson and de Boer's law, fitted to human hair at 21 C (J. Soc. Cosmet.
 * Chem. 33 (1982) 89, table IV; 0.6 % off in the mean); other keratin by its own most */
static gdouble
isotherm (gdouble a)
{
	const gdouble one = 0.0969129, c = 3.43593, k = 0.669758;

	return one * c * k * a / ((1.0 - k * a) * (1.0 - k * a + c * k * a));
}

gdouble
lrg_coat_law_get_regain (const LrgCoatTraits *traits,
                         gdouble              humidity)
{
	g_return_val_if_fail (traits != NULL, 0.0);
	return isotherm (share_of (humidity, 0.5)) * traits->soaks / 0.312;
}

/* Diffusion into a round fibre (Crank): 16/pi D t / r2 of the square at first, the slowest
 * wave with 5.78 D / r2 at last.  One line goes through both within 3 % of the whole. */
#define SOAK_RATE (5.3)

gdouble
lrg_coat_law_get_soaked (const LrgCoatTraits *traits,
                         gdouble              seconds)
{
	g_return_val_if_fail (traits != NULL, 0.0);
	if (!(seconds > 0.0))
		return 0.0;
	return sqrt (1.0 - lrg_det_exp (-SOAK_RATE * traits->diffusivity * seconds / (traits->radius * traits->radius)));
}

/* The share @soaked after @seconds more. */
gdouble
_lrg_coat_law_soak_on (const LrgCoatTraits *traits,
                       gdouble              soaked,
                       gdouble              seconds)
{
	soaked = CLAMP (soaked, 0.0, 1.0);
	return sqrt (1.0 - (1.0 - soaked * soaked) * lrg_det_exp (-SOAK_RATE * traits->diffusivity * seconds / (traits->radius * traits->radius)));
}

gdouble
lrg_coat_law_get_room (const LrgCoatTraits *traits)
{
	g_return_val_if_fail (traits != NULL, 0.0);
	return MAX (traits->depth - traits->mass / traits->density, 0.0) * WATER_DENSITY;
}

gdouble
lrg_coat_law_get_held (const LrgCoatTraits *traits)
{
	g_return_val_if_fail (traits != NULL, 0.0);
	return MIN (traits->mass / traits->density * (1.0 - traits->packing) / MAX (traits->packing, 0.01) * WATER_DENSITY, lrg_coat_law_get_room (traits));
}

gdouble
lrg_coat_law_get_lock (const LrgCoatTraits  *traits,
                       const LrgCoatWetting *wetting,
                       gdouble              *radius,
                       gdouble              *apart)
{
	gdouble r, l4, bends, hangs, hairs, between, saves;

	g_return_val_if_fail (traits != NULL, 1.0);
	r = traits->radius;
	hairs = 1.0;
	/* feathers are held by their shafts; their barbules stick, which the gaps know */
	if (traits->count > 0.0)
	{
		between = 1.0 / sqrt (traits->count);
		l4 = traits->length * traits->length * traits->length * traits->length;
		bends = traits->wet_stiffness * 0.25 * G_PI * r * r * r * r;
		/* what draws them: how willingly water goes between two of them */
		saves = wetting != NULL ? wetting->tension * CLAMP (0.5 * (1.0 + lrg_det_cos (wetting->receding * DEGREES)), 0.0, 1.0) : WATER_TENSION;
		/* research.org: two bundles of half the hairs become a round one */
		saves *= r * 2.0 * G_PI * (G_SQRT2 - 1.0) / sqrt (traits->packing);
		/* long hair hangs, and its weight holds it apart as well: one way or the other is
		 * the harder, and what they cost adds up */
		hangs = 16.0 * saves * traits->length / (traits->density * G_PI * r * r * GRAVITY * between * between);
		bends = l4 * saves / (2.25 * bends * between * between);
		hairs = lrg_det_pow (traits->density > 0.0 ? 1.0 / (1.0 / MAX (bends, 1e-30) + 1.0 / MAX (hangs, 1e-30)) : bends, 2.0 / 3.0);
		hairs = CLAMP (hairs, 1.0, 1e7);
	}
	else
		between = 2.0 * r * traits->spacing;
	if (radius != NULL)
		*radius = r * sqrt (hairs / (hairs > 1.0 ? traits->packing : 1.0));
	if (apart != NULL)
		*apart = between * sqrt (hairs);
	return hairs;
}

gdouble
lrg_coat_law_get_stiffness (const LrgCoatTraits *traits,
                            gdouble              regain)
{
	gdouble room, t;

	g_return_val_if_fail (traits != NULL, 0.0);
	room = lrg_coat_law_get_regain (traits, 0.5);
	t = (regain - room) / MAX (traits->soaks - room, 1e-6);
	/* evenly with the water; drier than a room it goes on, by the same line */
	return traits->stiffness + (traits->wet_stiffness - traits->stiffness) * CLAMP (isfinite (t) ? t : 0.0, -1.0, 1.0);
}

gdouble
lrg_coat_law_get_insulation (const LrgCoatTraits *traits,
                             gdouble              depth,
                             gdouble              water)
{
	gdouble fill, deep, k;

	g_return_val_if_fail (traits != NULL, 0.0);
	deep = traits->depth * MAX (share_of (depth, 1.0), 1e-3);
	water = share_of (water, 0.0);
	fill = MIN (traits->mass / traits->density / deep, 0.9);
	/* the geometric mean of what is mixed without order (Woodside and Messmer 1961):
	 * keratin 0.2, water 0.6, air 0.026 W/(m K) */
	k = lrg_det_pow (0.2, fill) * lrg_det_pow (0.6, (1.0 - fill) * water) * lrg_det_pow (0.026, (1.0 - fill) * (1.0 - water));
	return deep / k;
}

gdouble
lrg_coat_law_get_shake (gdouble  mass,
                        gdouble *acceleration)
{
	gdouble f, w;

	mass = isfinite (mass) ? CLAMP (mass, 1e-3, 1e5) : 30.0;
	/* M^-0.22 is theirs (R2 0.95); 11.65 Hz and the 3.46 cm of a chest that goes with
	 * M^3/8 are fitted here to all 25 of their table */
	f = 11.65 * lrg_det_pow (mass, -0.22);
	w = 2.0 * G_PI * f;
	/* the skin swings by a quarter of a turn to each side */
	if (acceleration != NULL)
		*acceleration = 0.0346 * lrg_det_pow (mass, 0.375) * 0.5 * G_PI * w * w;
	return f;
}

gdouble
lrg_coat_law_get_shaken (const LrgCoatWetting *wetting,
                         gdouble               acceleration)
{
	acceleration = isfinite (acceleration) ? MAX (acceleration, 0.0) : 0.0;
	/* what no shaking gets out is water that has gone into rough faces; where it does not
	 * stick there is none */
	return CLAMP (14.2 / MAX (acceleration, 1e-6) + (wetting != NULL && wetting->receding >= 90.0 ? 0.0 : 0.3), 0.0, 1.0);
}
