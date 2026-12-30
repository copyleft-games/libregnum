/* test-ground-tire.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A wheel on ground that gives: beside Bekker's formulas worked out by hand.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

typedef struct
{
	guint   n;
	guint   soils[2];
	gdouble thickness[2];
	gdouble slope[2];
} Place;

static void
cover (gdouble         x,
       gdouble         z,
       LrgGroundCover *out,
       gpointer        user_data)
{
	const Place *place = user_data;
	guint        i;

	out->surface = place->slope[0] * x + place->slope[1] * z;
	out->n_layers = place->n;
	for (i = 0; i < place->n; i++)
	{
		out->soils[i] = place->soils[i];
		out->thickness[i] = place->thickness[i];
	}
}

static LrgGround *
make (Place *place)
{
	LrgGround *ground = lrg_ground_new (0.1);
	guint      i;

	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		LrgGroundSoil soil;

		lrg_ground_soil_init (&soil, i);
		g_assert_true (lrg_ground_add_soil (ground, &soil, NULL, NULL));
	}
	lrg_ground_set_cover_func (ground, cover, place, NULL);
	return ground;
}

/* A tire: its air presses on the ground, so it lies on load / air of it */
typedef struct
{
	gdouble stiffness;
	gdouble air;
	gdouble width;
} Tire;

static void
gives (gdouble   deflection,
       gdouble  *load,
       gdouble  *length,
       gdouble  *width,
       gpointer  user_data)
{
	const Tire *tire = user_data;

	*load = tire->stiffness * deflection;
	*width = tire->width;
	*length = *load / (tire->air * tire->width);
}

static const Tire road = { 200e3, 220e3, 0.2 };
static const Tire soft = { 100e3, 90e3, 0.2 };

/* Puts the hub as high as it is for a load.  Returns how it stands. */
static LrgGroundFooting
bear (LrgGround      *ground,
      LrgGroundWheel *wheel,
      const Tire     *tire,
      gdouble         load)
{
	LrgGroundFooting out;
	gdouble          low = -2.0;
	gdouble          high = 2.0;
	const gdouble    base = lrg_ground_get_height (ground, wheel->hub[0], wheel->hub[2]);
	guint            i;

	for (i = 0; i < 40u; i++)
	{
		wheel->hub[1] = base + 0.5 * (low + high);
		if (lrg_ground_feel_wheel (ground, wheel, gives, (gpointer) tire, &out) && out.load > load)
			low = 0.5 * (low + high);
		else
			high = 0.5 * (low + high);
	}
	wheel->hub[1] = base + low;
	g_assert_true (lrg_ground_feel_wheel (ground, wheel, gives, (gpointer) tire, &out));
	return out;
}

/* Rolls over @way m under a load, @step m at a time.  Returns the mean drag over the
 * second half of it, and how it stood at the end. */
static gdouble
roll (LrgGround        *ground,
      const Tire       *tire,
      gdouble           z,
      gdouble           load,
      gdouble           way,
      gdouble           step,
      LrgGroundFooting *out)
{
	LrgGroundWheel wheel = { { 0.0, 0.0, 0.0 }, { 1.0, 0.0 }, 0.33, 0.008, 0.0 };
	LrgGroundTrack track = { 0 };
	gdouble        drag = 0.0;
	gdouble        sunk = 0.0;
	gdouble        x;
	guint          n = 0;

	for (x = 0.0; x < way; x += step)
	{
		wheel.hub[0] = x;
		wheel.hub[2] = z;
		wheel.way = x > 0.0 ? step : 0.0;
		*out = bear (ground, &wheel, tire, load);
		lrg_ground_roll_wheel (ground, &wheel, out, 0.0, 0.0, 1.0 / 60.0, &track);
		if (x > 0.5 * way)
		{
			drag += track.drag;
			/* how deep it runs below what was there */
			sunk += wheel.hub[1] - wheel.radius + out->deflection;
			n++;
		}
	}
	out->sunk = -sunk / n;
	return drag / n;
}

static void
test_firm (void)
{
	Place place = { 0, { 0, 0 }, { 0.0, 0.0 }, { 0.2, 0.1 } };
	g_autoptr(LrgGround) ground = make (&place);
	LrgGroundWheel   wheel = { { 1.0, 0.0, 2.0 }, { 0.6, 0.8 }, 0.33, 0.008, 0.0 };
	LrgGroundFooting out;
	LrgGroundTrack   track = { 0 };
	const gdouble    size = sqrt (1.0 + 0.04 + 0.01);

	/* on a firm slope it stands as it is, whichever way it points */
	wheel.hub[1] = 0.4 + 0.33 - 0.02;
	g_assert_true (lrg_ground_feel_wheel (ground, &wheel, gives, (gpointer) &road, &out));
	g_assert_cmpfloat_with_epsilon (out.deflection, 0.02, 1e-4);
	g_assert_cmpfloat_with_epsilon (out.load, 4000.0, 20.0);
	g_assert_cmpfloat (out.sunk, <, 1e-4);
	g_assert_cmpuint (out.soil, ==, G_MAXUINT);
	g_assert_cmpfloat (out.give, ==, 0.0);
	g_assert_cmpfloat_with_epsilon (out.normal[0], -0.2 / size, 1e-3);
	g_assert_cmpfloat_with_epsilon (out.normal[1], 1.0 / size, 1e-3);
	g_assert_cmpfloat_with_epsilon (out.normal[2], -0.1 / size, 1e-3);
	lrg_ground_roll_wheel (ground, &wheel, &out, -20.0, 0.0, 1.0 / 60.0, &track);
	g_assert_cmpfloat (track.drag, ==, 0.0);
	g_assert_cmpfloat (track.thrown, ==, 0.0);
	g_assert_true (track.on);
	/* in the air */
	wheel.hub[1] += 0.03;
	g_assert_false (lrg_ground_feel_wheel (ground, &wheel, gives, (gpointer) &road, &out));
	g_assert_cmpfloat (out.deflection, <, 0.0);
	lrg_ground_roll_wheel (ground, &wheel, NULL, 0.0, 0.0, 1.0 / 60.0, &track);
	g_assert_false (track.on);
	wheel.hub[0] = NAN;
	g_assert_false (lrg_ground_feel_wheel (ground, &wheel, gives, (gpointer) &road, &out));
}

static void
test_sinks (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_LOAM, 0 }, { 50.0, 0.0 }, { 0.0, 0.0 } };
	g_autoptr(LrgGround) ground = make (&place);
	LrgGroundWheel   wheel = { { 0.0, 0.0, 0.0 }, { 1.0, 0.0 }, 0.33, 0.008, 0.0 };
	LrgGroundFooting out = bear (ground, &wheel, &road, 4000.0);
	LrgGroundSoil    loam;
	guint            i;

	lrg_ground_soil_init (&loam, LRG_GROUND_SOIL_LOAM);
	g_test_message ("loam: %.1f mm under %.0f kPa", 1e3 * out.sunk, 1e-3 * out.pressure);
	g_assert_cmpfloat_with_epsilon (out.load, 4000.0, 10.0);
	/* tire and ground agree on one pressure */
	g_assert_cmpfloat_with_epsilon (out.sunk, lrg_ground_soil_get_sinkage (&loam, 0.2, out.pressure), 0.05 * out.sunk);
	g_assert_cmpuint (out.soil, ==, LRG_GROUND_SOIL_LOAM);
	g_assert_cmpfloat_with_epsilon (out.shear, tan (loam.angle) + loam.cohesion / out.pressure, 1e-6);
	g_assert_cmpfloat (out.give, ==, loam.shear);
	/* asked a hundred times nothing has changed */
	for (i = 0; i < 100u; i++)
		lrg_ground_feel_wheel (ground, &wheel, gives, (gpointer) &road, &out);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
}

/* Bekker: what it takes to press a rut, b k z^(n + 1) / (n + 1), slows the wheel.  Fast
 * or slow is the same, and the second time there is little left to press. */
static void
test_drag (void)
{
	const LrgGroundSoilKind kinds[3] = { LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_SAND, LRG_GROUND_SOIL_SNOW };
	/* on snow a light one: the formula knows no wheel that is in to its hub */
	const gdouble loads[3] = { 4000.0, 4000.0, 700.0 };
	guint k;

	for (k = 0; k < 3u; k++)
	{
		Place place = { 1, { kinds[k], 0 }, { 20.0, 0.0 }, { 0.0, 0.0 } };
		g_autoptr(LrgGround) ground = make (&place);
		LrgGroundFooting out;
		LrgGroundFooting again;
		LrgGroundSoil    soil;
		gdouble          slow;
		gdouble          fast;
		gdouble          second;
		gdouble          by_hand;

		lrg_ground_soil_init (&soil, kinds[k]);
		slow = roll (ground, &road, 0.05, loads[k], 8.0, 0.02, &out);
		fast = roll (ground, &road, 6.05, loads[k], 16.0, 0.4, &again);
		by_hand = 0.2 * (soil.k_c / 0.2 + soil.k_phi) * pow (out.sunk, soil.n + 1.0) / (soil.n + 1.0);
		second = roll (ground, &road, 0.05, loads[k], 8.0, 0.02, &again);
		g_test_message ("%u: rut %.0f mm, drag %.0f N slow, %.0f fast, %.0f by hand, %.0f in the rut (%.1f mm deep)",
		                kinds[k], 1e3 * out.sunk, slow, fast, by_hand, second, 1e3 * again.sunk);
		g_assert_cmpfloat_with_epsilon (slow, by_hand, 0.3 * by_hand);
		g_assert_cmpfloat_with_epsilon (fast, slow, 0.2 * slow);
		/* it was 0.55: what lies beside a rut stays there now, and on snow the wheel leans on
		 * a bit more of it */
		g_assert_cmpfloat (second, <, 0.6 * slow);
		g_assert_true (lrg_ground_balances (ground));
		g_assert_cmpfloat (lrg_ground_get_height (ground, 5.0, 0.05), <, -0.6 * out.sunk);
	}
}

/* With less air the same car stands on more ground, and sinks and drags less. */
static void
test_less_air (void)
{
	const LrgGroundSoilKind kinds[2] = { LRG_GROUND_SOIL_SAND, LRG_GROUND_SOIL_SNOW };
	guint k;

	for (k = 0; k < 2u; k++)
	{
		Place place = { 1, { kinds[k], 0 }, { 5.0, 0.0 }, { 0.0, 0.0 } };
		g_autoptr(LrgGround) ground = make (&place);
		LrgGroundFooting hard;
		LrgGroundFooting less;
		const gdouble    a = roll (ground, &road, 0.05, 4000.0, 6.0, 0.05, &hard);
		const gdouble    b = roll (ground, &soft, 5.05, 4000.0, 6.0, 0.05, &less);

		g_test_message ("%u: 2.2 bar sinks %.0f mm and drags %.0f N, 0.9 bar %.0f mm and %.0f N", kinds[k], 1e3 * hard.sunk, a, 1e3 * less.sunk, b);
		g_assert_cmpfloat (less.sunk, <, 0.9 * hard.sunk);
		g_assert_cmpfloat (b, <, 0.8 * a);
	}
}

/* A wheel that spins on the spot digs itself in, and what it digs lies behind it. */
static void
test_spin (void)
{
	Place place = { 1, { LRG_GROUND_SOIL_SAND, 0 }, { 2.0, 0.0 }, { 0.0, 0.0 } };
	g_autoptr(LrgGround) ground = make (&place);
	LrgGroundWheel   wheel = { { 0.0, 0.0, 0.0 }, { 1.0, 0.0 }, 0.33, 0.012, 0.0 };
	LrgGroundTrack   track = { 0 };
	LrgGroundFooting out;
	gdouble          start;
	gdouble          thrown = 0.0;
	guint            i;

	out = bear (ground, &wheel, &road, 4000.0);
	lrg_ground_roll_wheel (ground, &wheel, &out, 0.0, 0.0, 1.0 / 60.0, &track);
	start = wheel.hub[1];
	for (i = 0; i < 120u; i++)
	{
		out = bear (ground, &wheel, &road, 4000.0);
		lrg_ground_roll_wheel (ground, &wheel, &out, -10.0, 0.0, 1.0 / 60.0, &track);
		lrg_ground_step (ground, 1.0 / 60.0);
		thrown += track.thrown;
	}
	g_test_message ("%.0f mm deeper after 2 s at 10 m/s, %.1f kg thrown", 1e3 * (start - wheel.hub[1]), thrown);
	g_assert_cmpfloat (start - wheel.hub[1], >, 0.04);
	g_assert_cmpfloat (start - wheel.hub[1], <, 0.3);
	g_assert_cmpfloat (thrown, >, 2.0);
	g_assert_cmpfloat (lrg_ground_get_height (ground, -0.8, 0.0), >, 0.005);
	g_assert_cmpfloat (lrg_ground_get_height (ground, 1.0, 0.0), <, 0.005);
	g_assert_true (lrg_ground_balances (ground));
	/* on ice cold rock below thin sand it comes through to the rock */
	{
		Place thin = { 1, { LRG_GROUND_SOIL_SAND, 0 }, { 0.02, 0.0 }, { 0.0, 0.0 } };

		lrg_ground_set_cover_func (ground, cover, &thin, NULL);
		memset (&track, 0, sizeof track);
		for (i = 0; i < 240u; i++)
		{
			out = bear (ground, &wheel, &road, 4000.0);
			lrg_ground_roll_wheel (ground, &wheel, &out, -10.0, 0.0, 1.0 / 60.0, &track);
		}
		g_assert_cmpuint (out.soil, ==, G_MAXUINT);
	}
}

/* A car body on a wheel, soft snow below: it comes to rest and does not hop. */
static void
test_rests (void)
{
	const LrgGroundSoilKind kinds[4] = { LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_MUD, LRG_GROUND_SOIL_SNOW, LRG_GROUND_SOIL_CLAY };
	guint k;

	for (k = 0; k < 4u; k++)
	{
		Place place = { 1, { kinds[k], 0 }, { 0.6, 0.0 }, { 0.0, 0.0 } };
		g_autoptr(LrgGround) ground = make (&place);
		LrgGroundWheel   wheel = { { 0.0, 0.34, 0.0 }, { 1.0, 0.0 }, 0.33, 0.008, 0.0 };
		LrgGroundTrack   track = { 0 };
		LrgGroundFooting out;
		gdouble          speed = 0.0;
		gdouble          least = 0.0;
		guint            i;

		for (i = 0; i < 240u; i++)
		{
			const gboolean on = lrg_ground_feel_wheel (ground, &wheel, gives, (gpointer) &road, &out);

			lrg_ground_roll_wheel (ground, &wheel, on ? &out : NULL, 0.0, 0.0, 1.0 / 60.0, &track);
			/* 400 kg, and some damping as a tire and a spring have */
			speed += ((on ? out.load : 0.0) / 400.0 - 9.81 - 12.0 * speed) / 60.0;
			wheel.hub[1] += speed / 60.0;
			if (i > 180u)
				least = MAX (least, fabs (speed));
		}
		g_test_message ("%u: rests %.0f mm deep, moves by %.2g m/s", kinds[k], -1e3 * lrg_ground_get_height (ground, 0.0, 0.0), least);
		g_assert_cmpfloat (least, <, 0.002);
		g_assert_cmpfloat_with_epsilon (out.load, 400.0 * 9.81, 60.0);
	}
}

/* m from the line that a wheel took to the wall of its rut, at half of its depth */
static gdouble
find_wall (LrgGround     *ground,
           const gdouble *at,
           const gdouble *ahead,
           gdouble        side,
           gdouble        half)
{
	gdouble off;

	for (off = 0.03; off < 0.3; off += 0.002)
		if (lrg_ground_get_height (ground, at[0] - side * off * ahead[1], at[1] + side * off * ahead[0]) > half)
			break;
	return off;
}

/* At a small angle to the columns the wall of a rut is a line and no stairs, and a second and
 * a third wheel in it leave it where it is.  It was half a cell off, one step for each column. */
static void
test_rim (void)
{
	const LrgGroundSoilKind kinds[2] = { LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_CLAY };
	const gdouble           turns[4] = { 3.0, 7.0, 15.0, 40.0 };
	guint                   k;
	guint                   t;

	for (k = 0; k < 2u; k++)
		for (t = 0; t < 4u; t++)
		{
			Place place = { 1, { kinds[k], 0 }, { 0.5, 0.0 }, { 0.0, 0.0 } };
			g_autoptr(LrgGround) ground = make (&place);
			const gdouble ahead[2] = { cos (turns[t] * G_PI / 180.0), sin (turns[t] * G_PI / 180.0) };
			gdouble       first[2] = { 0.0, 0.0 };
			guint         pass;

			for (pass = 0; pass < 3u; pass++)
			{
				LrgGroundWheel   wheel = { { 0.0, 0.0, 0.0 }, { ahead[0], ahead[1] }, 0.33, 0.008, 0.02 };
				LrgGroundTrack   track = { 0 };
				LrgGroundFooting out;
				gdouble          bottom = 0.0;
				guint            side;
				guint            i;

				for (i = 0; i < 300u; i++)
				{
					wheel.hub[0] = 0.02 * i * ahead[0];
					wheel.hub[2] = 0.02 * i * ahead[1] + 0.013;
					out = bear (ground, &wheel, &road, 4000.0);
					lrg_ground_roll_wheel (ground, &wheel, &out, 0.0, 0.0, 1.0 / 60.0, &track);
					lrg_ground_step (ground, 1.0 / 60.0);
				}
				for (i = 0; i < 400u; i++)
					bottom += lrg_ground_get_height (ground, (1.0 + 0.01 * i) * ahead[0], (1.0 + 0.01 * i) * ahead[1] + 0.013) / 400.0;
				/* it goes a little deeper: nothing ahead of it bears it any more */
				for (side = 0; side < 2u; side++)
				{
					gdouble walls[200];
					gdouble mean = 0.0;
					gdouble worst = 0.0;

					for (i = 0; i < 200u; i++)
					{
						const gdouble at[2] = { (1.0 + 0.02 * i) * ahead[0], (1.0 + 0.02 * i) * ahead[1] + 0.013 };

						walls[i] = find_wall (ground, at, ahead, side == 0 ? -1.0 : 1.0, 0.5 * bottom);
						mean += walls[i] / 200.0;
					}
					for (i = 0; i < 200u; i++)
						worst = MAX (worst, fabs (walls[i] - mean));
					g_test_message ("%u at %.0f degrees, time %u: %.0f mm deep, wall at %.0f mm, at most %.2f cells off", kinds[k], turns[t],
					                pass + 1u, -1e3 * bottom, 1e3 * mean, worst / 0.1);
					g_assert_cmpfloat (worst, <, 0.2 * 0.1);
					if (pass == 0)
						first[side] = mean;
					g_assert_cmpfloat_with_epsilon (mean, first[side], 0.1 * 0.1);
				}
			}
			g_assert_true (lrg_ground_balances (ground));
		}
}

/* Where a car stands between the columns decides nothing: a rut is as wide as the tire.  It
 * was up to half more drag than by hand. */
static void
test_between (void)
{
	const gdouble offs[4] = { 0.05, 0.03, 0.0, -0.02 };
	guint k;
	guint i;

	for (k = LRG_GROUND_SOIL_SAND; k <= LRG_GROUND_SOIL_CLAY; k++)
		for (i = 0; i < 4u; i++)
		{
			Place place = { 1, { k, 0 }, { 20.0, 0.0 }, { 0.0, 0.0 } };
			g_autoptr(LrgGround) ground = make (&place);
			LrgGroundFooting out;
			LrgGroundSoil    soil;
			const gdouble    drag = roll (ground, &road, offs[i], 4000.0, 8.0, 0.02, &out);
			gdouble          by_hand;

			lrg_ground_soil_init (&soil, k);
			by_hand = 0.2 * (soil.k_c / 0.2 + soil.k_phi) * pow (out.sunk, soil.n + 1.0) / (soil.n + 1.0);
			g_test_message ("%u, %.0f mm off: rut %.0f mm, drag %.0f N, %.0f by hand", k, 1e3 * offs[i], 1e3 * out.sunk, drag, by_hand);
			g_assert_cmpfloat_with_epsilon (drag, by_hand, 0.12 * by_hand);
		}
}

/* What a wheel presses aside comes from what it goes through, from the top on.  Loam below
 * snow came up beside the rut and lay on it. */
static void
test_covered (void)
{
	const struct { guint below; guint above; gdouble thick; gboolean comes_up; } cases[3] = {
		{ LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_SNOW, 0.45, FALSE },
		{ LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_MUD, 0.4, FALSE },
		{ LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_SNOW, 0.02, TRUE },
	};
	guint k;

	for (k = 0; k < 3u; k++)
	{
		Place place = { 2, { cases[k].below, cases[k].above }, { 0.7, cases[k].thick }, { 0.0, 0.0 } };
		g_autoptr(LrgGround) ground = make (&place);
		LrgGroundWheel   wheel = { { 0.0, 0.0, 0.0 }, { 1.0, 0.0 }, 0.4, 0.012, 0.02 };
		LrgGroundTrack   track = { 0 };
		LrgGroundFooting out;
		LrgGroundLayer   layers[LRG_GROUND_LAYERS];
		LrgGroundLedger  ledger;
		gdouble          highest = -1.0;
		gdouble          up = 0.0;
		guint            i;
		gint             z;

		for (i = 0; i < 200u; i++)
		{
			wheel.hub[0] = 0.02 * i;
			out = bear (ground, &wheel, &soft, 3000.0);
			/* it slips a little */
			lrg_ground_roll_wheel (ground, &wheel, &out, -0.3, 0.0, 1.0 / 60.0, &track);
			lrg_ground_step (ground, 1.0 / 60.0);
			if (i > 100u)
				g_assert_cmpuint (out.soil, ==, cases[k].comes_up ? cases[k].below : cases[k].above);
		}
		for (z = -8; z <= 8; z++)
		{
			const guint n = lrg_ground_get_layers (ground, 2.0, 0.1 * z, layers);
			gdouble     top = lrg_ground_get_floor (ground, 2.0, 0.1 * z);

			for (i = 0; i < n; i++)
			{
				top += layers[i].thickness;
				if (layers[i].soil != cases[k].below)
					continue;
				highest = MAX (highest, top);
				if (i > 0)
					up += layers[i].mass;
			}
			if (z == 0 && !cases[k].comes_up)
				g_assert_cmpuint (layers[n - 1u].soil, ==, cases[k].above);
		}
		g_test_message ("%.2f m of %u on %u: %.0f mm deep, what is below up to %.0f mm, %.1f kg/m2 of it came up", cases[k].thick, cases[k].above,
		                cases[k].below, -1e3 * lrg_ground_get_height (ground, 2.0, 0.0), 1e3 * highest, up);
		if (cases[k].comes_up)
			g_assert_cmpfloat (up, >, 0.5);
		else
		{
			g_assert_cmpfloat (up, ==, 0.0);
			g_assert_cmpfloat (highest, <=, -cases[k].thick + 1e-4);
		}
		g_assert_true (lrg_ground_balances (ground));
		g_assert_true (lrg_ground_get_ledger (ground, cases[k].below, &ledger));
		/* some of one may be mixed into the other for want of a layer, but none is lost */
		{
			const gdouble gained = ledger.present - ledger.natural;

			g_assert_true (lrg_ground_get_ledger (ground, cases[k].above, &ledger));
			g_assert_cmpfloat_with_epsilon (ledger.present + gained, ledger.natural, 1e-6);
		}
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ground-tire/firm", test_firm);
	g_test_add_func ("/ground-tire/sinks", test_sinks);
	g_test_add_func ("/ground-tire/drag", test_drag);
	g_test_add_func ("/ground-tire/rim", test_rim);
	g_test_add_func ("/ground-tire/between", test_between);
	g_test_add_func ("/ground-tire/covered", test_covered);
	g_test_add_func ("/ground-tire/less-air", test_less_air);
	g_test_add_func ("/ground-tire/spin", test_spin);
	g_test_add_func ("/ground-tire/rests", test_rests);
	return g_test_run ();
}
