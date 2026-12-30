/* test-glass-pane.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGlassPane, LrgWiper and LrgCarGlass: fog by the dew point, frost by the sky, what
 * melts first, what a blade sweeps, and that no water is made or lost.
 */

#include "lrg-test-car.h"

#define DT   (1.0 / 60.0)
#define ZERO 273.15

static LrgGlassPane *
make (gdouble temperature,
      guint   vents,
      guint   wires)
{
	g_autoptr(GError) error = NULL;
	LrgGlassSpec      spec;
	LrgGlassPane     *it;

	g_assert_true (lrg_glass_spec_init (&spec, 1.4, 0.8));
	spec.columns = 48;
	spec.rows = 24;
	spec.vents = vents;
	spec.wires = wires;
	it = lrg_glass_pane_new (&spec, temperature + ZERO, &error);
	g_assert_no_error (error);
	return it;
}

static void
play (LrgGlassPane        *it,
      const LrgGlassInput *in,
      gdouble              seconds,
      LrgGlassOutput      *out)
{
	guint n = (guint) (seconds / 0.1 + 0.5);

	while (n-- > 0)
		lrg_glass_pane_step (it, in, 0.1, out);
}

static gdouble
all_water (LrgGlassPane *it)
{
	gdouble all = 0.0;
	guint   i;

	for (i = 0; i < LRG_GLASS_LAYER_DIRT; i++)
		all += lrg_glass_pane_get_total (it, i);
	return all;
}

static void
check_water (LrgGlassPane *it)
{
	gdouble gained, lost;

	lrg_glass_pane_get_flows (it, &gained, &lost);
	g_assert_cmpfloat_with_epsilon (gained - lost, all_water (it), 1e-8 * (1.0 + gained + lost));
}

static gdouble
vapour (gdouble celsius,
        gdouble humidity)
{
	const gdouble over = 610.94 * exp (17.625 * celsius / (celsius + 243.04));

	return humidity * over / (461.5 * (celsius + ZERO));
}

static void
test_spec (void)
{
	LrgGlassSpec           spec, is;
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgGlassPane) it = NULL;
	GEnumClass            *names;

	g_assert_false (lrg_glass_spec_init (&spec, -1.0, 1.0));
	g_assert_false (lrg_glass_spec_init (&spec, 1.0, NAN));
	g_assert_true (lrg_glass_spec_init (&spec, 1.0, 1.0));
	g_assert_true (lrg_glass_spec_check (&spec, NULL));
	spec.rows = 200;
	g_assert_false (lrg_glass_spec_check (&spec, &error));
	g_assert_error (error, LRG_GLASS_ERROR, LRG_GLASS_ERROR_VALUE);
	g_assert_nonnull (strstr (error->message, "rows"));
	g_clear_error (&error);
	g_assert_null (lrg_glass_pane_new (&spec, 280.0, &error));
	g_clear_error (&error);
	spec.rows = 20;
	spec.top = 0.5;
	it = lrg_glass_pane_new (&spec, 280.0, &error);
	lrg_glass_pane_get_spec (it, &is);
	g_assert_cmpmem (&is, sizeof is, &spec, sizeof spec);
	/* a trapezoid */
	g_assert_cmpfloat_with_epsilon (lrg_glass_pane_get_area (it), 0.75, 0.03);
	g_assert_cmpfloat (lrg_glass_pane_get_temperature_at (it, 0.0, 0.5), >, 279.99);
	g_assert_cmpfloat (lrg_glass_pane_get_temperature_at (it, 0.45, 0.95), ==, 0.0);
	g_assert_cmpfloat (lrg_glass_pane_get_clearness_at (it, 0.0, 0.5), ==, 1.0);
	names = g_type_class_ref (LRG_TYPE_GLASS_LAYER);
	g_assert_nonnull (g_enum_get_value_by_nick (names, "frost-inside"));
	g_type_class_unref (names);
}

/* Heat through a pane by hand: ends at the mean of both sides by their films. */
static void
test_heat (void)
{
	g_autoptr(LrgGlassPane) it = make (20.0, 0, 0);
	LrgGlassInput           in;
	LrgGlassOutput          out;
	gdouble                 outside, inside, wants, flows;

	lrg_glass_input_init (&in);
	in.temperature = ZERO;
	in.humidity = 0.0;
	in.inside = 20.0 + ZERO;
	in.vapour = 0.0;
	in.wind = 5.0;
	play (it, &in, 2400.0, &out);
	outside = cbrt (pow (2.8, 3.0) + pow (6.47 * pow (5.0, 0.78), 3.0)) + 4.0 * 0.84 * 5.670374e-8 * pow (273.15, 3.0);
	inside = 3.0 + 4.0 * 0.84 * 5.670374e-8 * pow (293.15, 3.0);
	wants = 20.0 * inside / (inside + outside);
	g_test_message ("glass at %.2f C, by hand %.2f", out.temperature - ZERO, wants);
	g_assert_cmpfloat_with_epsilon (out.temperature - ZERO, wants, 0.02);
	/* and what went through it in this last step */
	flows = inside * (20.0 - wants) * lrg_glass_pane_get_area (it) * 0.1;
	g_assert_cmpfloat_with_epsilon (out.joules, flows, 0.01 * flows);
}

/* A pane fogs when it is colder than the dew point of the room, and not before. */
static void
test_fog (void)
{
	const gdouble dew = lrg_cabin_get_dew_point (20.0 + ZERO, 0.6);
	guint         k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgGlassPane) it = make (dew - ZERO + (k == 0 ? 0.5 : -0.5), 0, 0);
		LrgGlassInput           in;
		LrgGlassOutput          out;

		lrg_glass_input_init (&in);
		in.inside = 20.0 + ZERO;
		in.vapour = vapour (20.0, 0.6);
		lrg_glass_pane_step (it, &in, 0.1, &out);
		if (k == 0)
		{
			g_assert_cmpfloat (lrg_glass_pane_get_total (it, LRG_GLASS_LAYER_FOG), ==, 0.0);
			g_assert_cmpfloat (out.clearness, ==, 1.0);
			g_assert_cmpfloat (out.vapour, ==, 0.0);
		}
		else
		{
			g_assert_cmpfloat (lrg_glass_pane_get_total (it, LRG_GLASS_LAYER_FOG), >, 0.0);
			g_assert_cmpfloat (out.vapour, >, 0.0);
		}
	}
	/* how fast: the film law of lrg_surface_drops_get_vapour_difference(), by hand: 3
	 * W/m2K over 1.204 kg/m3, 1006 J/kgK and 0.911 */
	{
		g_autoptr(LrgGlassPane) it = make (5.0, 0, 0);
		LrgGlassInput           in;
		LrgGlassOutput          out;
		gdouble                 wants;

		lrg_glass_input_init (&in);
		in.vapour = vapour (20.0, 0.6);
		lrg_glass_pane_step (it, &in, 0.1, &out);
		/* it says how much more there is over the glass than in the air */
		wants = -lrg_surface_drops_get_vapour_difference (278.15, 293.15, 0.6);
		wants *= 3.0 / (1.204 * 1006.0 * 0.911) * lrg_glass_pane_get_area (it) * 0.1;
		g_assert_cmpfloat_with_epsilon (out.vapour, wants, 0.01 * wants);
	}
}

/* Fog on a cold pane goes again when dry air blows on it, near the vents first. */
static void
test_defog (void)
{
	g_autoptr(LrgGlassPane) it = make (5.0, 2, 0);
	LrgGlassInput           in;
	LrgGlassOutput          out;
	gdouble                 fogged, low, high;

	lrg_glass_input_init (&in);
	in.temperature = 5.0 + ZERO;
	in.wind = 10.0;
	in.inside = 20.0 + ZERO;
	in.vapour = vapour (20.0, 0.8);
	play (it, &in, 300.0, &out);
	fogged = out.clearness;
	g_test_message ("fogged: clear by %.3f, %.4f kg/m2", fogged, lrg_glass_pane_get_at (it, LRG_GLASS_LAYER_FOG, 0.0, 0.4));
	g_assert_cmpfloat (fogged, <, 0.3);
	in.vapour = vapour (20.0, 0.5);
	in.vent_temperature = 40.0 + ZERO;
	in.vent_vapour = vapour (5.0, 0.6);
	in.vent_flow = 0.07;
	play (it, &in, 120.0, &out);
	low = lrg_glass_pane_get_clearness_at (it, -0.35, 0.08);
	high = lrg_glass_pane_get_clearness_at (it, -0.35, 0.75);
	g_test_message ("after two minutes: at the vent %.2f, at the top %.2f", low, high);
	g_assert_cmpfloat (low, >, 0.95);
	g_assert_cmpfloat (high, <, low - 0.2);
	play (it, &in, 400.0, &out);
	g_test_message ("after 7 min: %.3f", out.clearness);
	g_assert_cmpfloat (out.clearness, >, 0.9);
	check_water (it);
}

/* On a clear night a pane that lies flat gets colder than the air, and frosts though that
 * is above freezing; under clouds it does not, and hardly when it is upright. */
static void
test_frost (void)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		LrgGlassSpec            spec;
		g_autoptr(LrgGlassPane) it = NULL;
		LrgGlassInput           in;
		LrgGlassOutput          out;

		(void) lrg_glass_spec_init (&spec, 1.4, 0.8);
		spec.tilt = k == 2 ? 0.5 * G_PI : 0.5;
		spec.columns = 12;
		spec.rows = 8;
		it = lrg_glass_pane_new (&spec, 275.15, NULL);
		lrg_glass_input_init (&in);
		in.temperature = in.inside = 275.15;
		in.humidity = 0.9;
		in.clouds = k == 1 ? 1.0 : 0.0;
		in.vapour = vapour (2.0, 0.7);
		play (it, &in, 4.0 * 3600.0, &out);
		g_test_message ("night %u: glass at %.2f C, frost %.3f kg/m2, clear %.2f", k, out.temperature - ZERO, lrg_glass_pane_get_at (it, LRG_GLASS_LAYER_FROST, 0, 0.4), out.clearness);
		if (k == 0)
		{
			g_assert_cmpfloat (out.temperature, <, ZERO - 1.0);
			g_assert_cmpfloat (lrg_glass_pane_get_at (it, LRG_GLASS_LAYER_FROST, 0.0, 0.4), >, 0.02);
			/* a night gives 0.5 mm of dew at the very most */
			g_assert_cmpfloat (lrg_glass_pane_get_at (it, LRG_GLASS_LAYER_FROST, 0.0, 0.4), <, 0.5);
			g_assert_cmpfloat (out.clearness, <, 0.4);
		}
		else if (k == 1)
			g_assert_cmpfloat (lrg_glass_pane_get_total (it, LRG_GLASS_LAYER_FROST), ==, 0.0);
		else
			g_assert_cmpfloat (lrg_glass_pane_get_at (it, LRG_GLASS_LAYER_FROST, 0.0, 0.4), <, 0.01);
		check_water (it);
	}
}

/* Frost melts from the vents outward. */
static void
test_defrost (void)
{
	g_autoptr(LrgGlassPane) it = make (-8.0, 2, 0);
	LrgGlassInput           in;
	LrgGlassOutput          out;
	gdouble                 at[4] = { -1.0, -1.0, -1.0, -1.0 };
	guint                   i, k;

	lrg_glass_input_init (&in);
	in.temperature = -8.0 + ZERO;
	in.inside = -2.0 + ZERO;
	in.vapour = vapour (-8.0, 0.8);
	in.vent_temperature = 45.0 + ZERO;
	in.vent_vapour = vapour (-8.0, 0.8);
	in.vent_flow = 0.08;
	lrg_glass_pane_add (it, LRG_GLASS_LAYER_FROST, 0.08);
	for (i = 1; i <= 60; i++)
	{
		play (it, &in, 30.0, &out);
		for (k = 0; k < 4; k++)
			if (at[k] < 0.0 && lrg_glass_pane_get_at (it, LRG_GLASS_LAYER_FROST, 0.35, 0.06 + 0.22 * k) <= 0.0)
				at[k] = 0.5 * i;
	}
	g_test_message ("free of frost at the vent, higher up and at the top after %.1f, %.1f, %.1f, %.1f min", at[0], at[1], at[2], at[3]);
	g_assert_cmpfloat (at[0], >, 0.0);
	g_assert_cmpfloat (at[0], <, 6.0);
	g_assert_true (at[1] > at[0] && at[2] > at[1] && (at[3] > at[2] || at[3] < 0.0));
	/* the law of the USA asks for the view of the driver to be free after 20 to 30 min
	 * (FMVSS 103) */
	g_assert_cmpfloat (at[2], <, 25.0);
	check_water (it);
}

/* Heated wires free lines first. */
static void
test_wires (void)
{
	g_autoptr(LrgGlassPane) it = make (-5.0, 0, 6);
	LrgGlassInput           in;
	LrgGlassOutput          out;
	guint                   lines = 0, r;
	gboolean                was = FALSE;

	lrg_glass_input_init (&in);
	in.temperature = in.inside = -5.0 + ZERO;
	in.vapour = vapour (-5.0, 0.6);
	in.wire_watts = 450.0;
	lrg_glass_pane_add (it, LRG_GLASS_LAYER_FROST_INSIDE, 0.03);
	for (r = 0; r < 200 && lines < 3; r++)
	{
		guint i;

		play (it, &in, 5.0, &out);
		lines = 0;
		was = FALSE;
		for (i = 0; i < 24; i++)
		{
			const gboolean clear = lrg_glass_pane_get_at (it, LRG_GLASS_LAYER_FROST_INSIDE, 0.0, (i + 0.5) * 0.8 / 24.0) <= 0.0;

			lines += clear && !was;
			was = clear;
		}
	}
	g_test_message ("%u lines are free after %u s", lines, r * 5);
	g_assert_cmpuint (lines, >=, 3);
	play (it, &in, 1200.0, &out);
	g_test_message ("after 20 min: %.4f kg are left", lrg_glass_pane_get_total (it, LRG_GLASS_LAYER_FROST_INSIDE));
	/* it is an area by the sides, where no wire is, that keeps some */
	g_assert_cmpfloat (lrg_glass_pane_get_total (it, LRG_GLASS_LAYER_FROST_INSIDE), <, 0.01);
	check_water (it);
}

/* Rain runs down a pane that stands, up a windscreen at speed, and freezes on cold glass. */
static void
test_rain (void)
{
	g_autoptr(LrgGlassPane) it = make (10.0, 0, 0);
	LrgGlassInput           in;
	LrgGlassOutput          out;
	gdouble                 gained, wants;

	lrg_glass_input_init (&in);
	in.rain = 10.0 / 3600.0;
	/* upright and out of the wind it gets none */
	play (it, &in, 10.0, &out);
	g_assert_cmpfloat (lrg_glass_pane_get_total (it, LRG_GLASS_LAYER_WATER), <, 1e-9);
	in.drive = in.wind = 20.0;
	play (it, &in, 60.0, &out);
	lrg_glass_pane_get_flows (it, &gained, NULL);
	wants = in.rain * 60.0 * (20.0 / 6.5) * lrg_glass_pane_get_area (it);
	g_assert_cmpfloat_with_epsilon (gained, wants, 0.02 * wants);
	check_water (it);
	g_assert_cmpfloat (out.clearness, <, 0.75);
	/* snow instead of rain */
	in.temperature = ZERO - 5.0;
	in.drive = 0.0;
	{
		LrgGlassSpec            spec;
		g_autoptr(LrgGlassPane) flat = NULL;

		(void) lrg_glass_spec_init (&spec, 1.0, 1.0);
		spec.tilt = 0.4;
		flat = lrg_glass_pane_new (&spec, ZERO - 5.0, NULL);
		in.wind = 0.0;
		in.inside = in.temperature;
		in.vapour = 0.0;
		play (flat, &in, 3600.0, &out);
		wants = 10.0 * cos (0.4);
		g_assert_cmpfloat_with_epsilon (lrg_glass_pane_get_at (flat, LRG_GLASS_LAYER_SNOW, 0.0, 0.5), wants, 0.02 * wants);
		g_assert_cmpfloat (out.clearness, <, 0.01);
		/* a fast road blows it off */
		in.rain = 0.0;
		in.wind = 25.0;
		play (flat, &in, 60.0, &out);
		g_assert_cmpfloat (lrg_glass_pane_get_total (flat, LRG_GLASS_LAYER_SNOW), <, 0.05);
		check_water (flat);
	}
}

/* Water of the washer freezes on glass of -10 °C, and with alcohol it does not. */
static void
test_washer_freezes (void)
{
	guint k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgGlassPane) it = make (-10.0, 0, 0);
		LrgGlassInput           in;
		LrgGlassOutput          out;
		gdouble                 stays;

		lrg_glass_input_init (&in);
		in.temperature = in.inside = -10.0 + ZERO;
		in.vapour = 0.0;
		stays = lrg_glass_pane_spray (it, 0.02, k == 0 ? 0.0 : 0.35, 0.0, 0.4, 0.2);
		g_assert_cmpfloat_with_epsilon (stays, 0.02, 1e-3);
		play (it, &in, 20.0, &out);
		if (k == 0)
			g_assert_cmpfloat (lrg_glass_pane_get_total (it, LRG_GLASS_LAYER_ICE), >, 0.01);
		else
			g_assert_cmpfloat (lrg_glass_pane_get_total (it, LRG_GLASS_LAYER_ICE), ==, 0.0);
		check_water (it);
	}
	/* beside the pane there is nothing to wet */
	{
		g_autoptr(LrgGlassPane) it = make (10.0, 0, 0);

		g_assert_cmpfloat (lrg_glass_pane_spray (it, 1.0, 0.0, 5.0, 5.0, 0.1), ==, 0.0);
	}
}

static void
test_scrape (void)
{
	g_autoptr(LrgGlassPane) it = make (-5.0, 0, 0);
	gdouble                 off;

	lrg_glass_pane_add (it, LRG_GLASS_LAYER_FROST, 0.1);
	lrg_glass_pane_add (it, LRG_GLASS_LAYER_ICE, 0.2);
	off = lrg_glass_pane_scrape (it, -0.5, 0.4, 0.5, 0.4, 0.12);
	/* 1.0 m by 0.12 m of 0.1 and nine tenths of 0.2 kg/m2 */
	g_assert_cmpfloat_with_epsilon (off, 0.12 * 0.28, 0.003);
	g_assert_cmpfloat (lrg_glass_pane_get_at (it, LRG_GLASS_LAYER_FROST, 0.0, 0.4), <, 1e-6);
	g_assert_cmpfloat (lrg_glass_pane_get_at (it, LRG_GLASS_LAYER_FROST, 0.0, 0.6), >, 0.09);
	g_assert_cmpfloat (lrg_glass_pane_scrape (it, 0.0, 0.0, 0.0, 0.0, 0.1), ==, 0.0);
	check_water (it);
	lrg_glass_pane_clean (it);
	g_assert_cmpfloat (all_water (it), ==, 0.0);
	check_water (it);
}

/* What a blade sweeps is the sector of a ring that its length and angle say, whatever the
 * steps are. */
static void
test_wipe_sector (void)
{
	const guint steps[] = { 1, 7, 60, 300 };
	guint       k;

	for (k = 0; k < G_N_ELEMENTS (steps); k++)
	{
		g_autoptr(LrgGlassPane) it = make (10.0, 0, 0);
		const gdouble           cell = 1.4 / 48.0 * 0.8 / 24.0;
		const gdouble           inner = 0.2, outer = 0.65, sweep = 1.8;
		gdouble                 swept = 0.0, wants, ahead = 0.0;
		guint                   i, r, c;

		lrg_glass_pane_add (it, LRG_GLASS_LAYER_WATER, 0.05);
		for (i = 0; i < steps[k]; i++)
			(void) lrg_glass_pane_wipe (it, 0.0, -0.02, inner, outer, 0.3 + sweep * i / steps[k], 0.3 + sweep * (i + 1) / steps[k], 0.0);
		for (r = 0; r < 24; r++)
			for (c = 0; c < 48; c++)
			{
				const gdouble x = (c + 0.5) * 1.4 / 48.0 - 0.7, y = (r + 0.5) * 0.8 / 24.0;
				const gdouble is = lrg_glass_pane_get_at (it, LRG_GLASS_LAYER_WATER, x, y);

				if (is < 0.05)
					swept += cell * (0.05 - is) / (0.05 - 0.0015);
				/* all of it is pushed to where the blade is */
				if (is > 0.0501)
				{
					const gdouble angle = atan2 (y + 0.02, x), far = hypot (x, y + 0.02);

					ahead += (is - 0.05) * cell;
					/* or it left the blade at one of its ends, as a line */
					if (far > inner + 0.03 && far < outer - 0.03)
						g_assert_cmpfloat_with_epsilon (angle, 2.1, 0.35);
				}
			}
		wants = 0.5 * sweep * (outer * outer - inner * inner);
		g_test_message ("%u steps: swept %.4f m2, by hand %.4f, pushed ahead %.4f kg", steps[k], swept, wants, ahead);
		if (k > 0)
		{
			/* the lines that it leaves at its two ends cover some of it */
			g_assert_cmpfloat_with_epsilon (swept, wants, 0.05 * wants);
			g_assert_cmpfloat (ahead, >, 0.8 * wants * 0.0485);
		}
		check_water (it);
	}
	{
		g_autoptr(LrgGlassPane) it = make (10.0, 0, 0);

		lrg_glass_pane_add (it, LRG_GLASS_LAYER_WATER, 0.05);
		g_assert_cmpfloat (lrg_glass_pane_wipe (it, 0.0, 0.0, 0.2, 0.1, 0.0, 1.0, 0.0), ==, 0.0);
		g_assert_cmpfloat (lrg_glass_pane_wipe (it, 0.0, 0.0, 0.1, 0.2, NAN, 1.0, 0.0), ==, 0.0);
	}
}

/* A worn blade leaves streaks: some rings keep much of their water, others none. */
static void
test_worn (void)
{
	g_autoptr(LrgGlassPane) it = make (10.0, 0, 0);
	gdouble                 least = 1.0, most = 0.0;
	guint                   i;

	lrg_glass_pane_add (it, LRG_GLASS_LAYER_WATER, 0.05);
	for (i = 0; i < 60; i++)
		(void) lrg_glass_pane_wipe (it, 0.0, 0.0, 0.05, 0.7, 0.2 + i * 0.03, 0.23 + i * 0.03, 1.0);
	for (i = 4; i < 20; i++)
	{
		const gdouble is = lrg_glass_pane_get_at (it, LRG_GLASS_LAYER_WATER, 0.01, i * 0.8 / 24.0 + 0.01);

		least = MIN (least, is);
		most = MAX (most, is);
	}
	g_assert_cmpfloat (least, <, 0.012);
	g_assert_cmpfloat (most, >, 0.025);
	check_water (it);
}

static void
test_wiper (void)
{
	LrgGlassSpec        pane;
	LrgWiperSpec        spec, is;
	LrgWiperOutput      out;
	g_autoptr(GError)   error = NULL;
	g_autoptr(LrgWiper) it = NULL;
	gdouble             most = 0.0;
	guint               i, began = 0;
	gboolean            moved = FALSE;

	(void) lrg_glass_spec_init (&pane, 1.4, 0.8);
	g_assert_true (lrg_wiper_spec_init (&spec, &pane, TRUE));
	g_assert_cmpfloat (spec.arms[0].sweep * spec.arms[1].sweep, <, 0.0);
	g_assert_true (lrg_wiper_spec_init (&spec, &pane, FALSE));
	g_assert_cmpfloat (spec.arms[0].sweep * spec.arms[1].sweep, >, 0.0);
	g_assert_true (lrg_wiper_spec_check (&spec, NULL));
	spec.rate = 0.0;
	g_assert_null (lrg_wiper_new (&spec, &error));
	g_assert_error (error, LRG_GLASS_ERROR, LRG_GLASS_ERROR_VALUE);
	spec.rate = 70.0 / 60.0;
	it = lrg_wiper_new (&spec, NULL);
	lrg_wiper_get_spec (it, &is);
	g_assert_cmpmem (&is, sizeof is, &spec, sizeof spec);
	/* 70 a minute at full speed */
	for (i = 0; i < 3600; i++)
	{
		lrg_wiper_step (it, NULL, 3, 1.0, DT, &out);
		most = MAX (most, lrg_wiper_get_swing (it));
	}
	g_assert_cmpfloat_with_epsilon (out.wipes, 70.0, 2.0);
	g_assert_cmpfloat (most, >, 0.99);
	/* off, it goes on to where it parks, and without current it stays */
	for (i = 0; i < 20 && lrg_wiper_get_swing (it) < 0.3; i++)
		lrg_wiper_step (it, NULL, 3, 1.0, DT, &out);
	most = lrg_wiper_get_angle (it, 0);
	lrg_wiper_step (it, NULL, 0, 0.0, 1.0, &out);
	g_assert_cmpfloat (lrg_wiper_get_angle (it, 0), ==, most);
	g_assert_false (lrg_wiper_is_parked (it));
	for (i = 0; i < 200; i++)
		lrg_wiper_step (it, NULL, 0, 0.65, DT, &out);
	g_assert_true (lrg_wiper_is_parked (it));
	g_assert_cmpfloat (lrg_wiper_get_angle (it, 0), ==, spec.arms[0].park);
	g_assert_false (out.moving);
	/* now and then: at once, and then every 4 s and what a wipe takes */
	began = out.wipes;
	for (i = 0; i < 60 * 30; i++)
	{
		lrg_wiper_step (it, NULL, 1, 0.65, DT, &out);
		moved |= i < 5 && out.moving;
	}
	g_assert_true (moved);
	g_assert_cmpuint (out.wipes - began, ==, 6);
	lrg_wiper_set_wear (it, 0.4);
	g_assert_cmpfloat (lrg_wiper_get_wear (it), ==, 0.4);
}

/* frozen on, under snow, and free again */
static void
test_stuck (void)
{
	g_autoptr(LrgGlassPane) it = make (-5.0, 0, 0);
	g_autoptr(LrgWiper)     wiper = NULL;
	LrgGlassSpec            pane;
	LrgWiperSpec            spec;
	LrgWiperOutput          out;
	guint                   i;

	lrg_glass_pane_get_spec (it, &pane);
	(void) lrg_wiper_spec_init (&spec, &pane, FALSE);
	/* where the blade lies there is glass */
	spec.arms[0].park = spec.arms[1].park = 0.25;
	wiper = lrg_wiper_new (&spec, NULL);
	lrg_glass_pane_add (it, LRG_GLASS_LAYER_ICE, 0.5);
	for (i = 0; i < 60; i++)
		lrg_wiper_step (wiper, it, 2, 0.65, DT, &out);
	g_assert_true (out.stuck);
	g_assert_true (lrg_wiper_is_parked (wiper));
	lrg_glass_pane_clean (it);
	lrg_wiper_step (wiper, it, 2, 0.65, DT, &out);
	g_assert_true (out.moving && !out.stuck);
	/* 1 cm of snow it pushes, 15 cm it does not */
	lrg_glass_pane_add (it, LRG_GLASS_LAYER_SNOW, 1.0);
	lrg_wiper_step (wiper, it, 2, 0.65, DT, &out);
	g_assert_false (out.stuck);
	lrg_glass_pane_add (it, LRG_GLASS_LAYER_SNOW, 15.0);
	for (i = 0; i < 60; i++)
		lrg_wiper_step (wiper, it, 2, 0.65, DT, &out);
	g_assert_true (out.stuck);
	check_water (it);
}

/* Whatever happens, no water is made or lost. */
static void
test_mass (void)
{
	g_autoptr(GRand)        dice = g_rand_new_with_seed (11);
	g_autoptr(LrgGlassPane) it = make (0.0, 2, 4);
	guint                   i;

	for (i = 0; i < 400; i++)
	{
		LrgGlassInput  in;
		LrgGlassOutput out;
		gdouble        was, gained[2], lost[2];

		lrg_glass_input_init (&in);
		in.temperature = ZERO + g_rand_double_range (dice, -25.0, 30.0);
		in.humidity = g_rand_double (dice);
		in.wind = g_rand_double_range (dice, 0.0, 40.0);
		in.drive = g_rand_double_range (dice, -20.0, 30.0);
		in.rain = g_rand_int_range (dice, 0, 2) * g_rand_double_range (dice, 0.0, 0.01);
		in.sun = g_rand_double_range (dice, 0.0, 900.0);
		in.clouds = g_rand_double (dice);
		in.dust = 1e-6;
		in.inside = ZERO + g_rand_double_range (dice, -10.0, 40.0);
		in.vapour = g_rand_double_range (dice, 0.0, 0.03);
		in.vent_temperature = ZERO + g_rand_double_range (dice, 0.0, 70.0);
		in.vent_flow = g_rand_double_range (dice, 0.0, 0.1);
		in.wire_watts = g_rand_int_range (dice, 0, 2) * 300.0;
		play (it, &in, 5.0, NULL);
		was = all_water (it);
		lrg_glass_pane_get_flows (it, &gained[0], &lost[0]);
		lrg_glass_pane_step (it, &in, 0.1, &out);
		lrg_glass_pane_get_flows (it, &gained[1], &lost[1]);
		/* what the room gave it is in the sum */
		g_assert_cmpfloat (gained[1] - gained[0], >=, out.vapour - 1e-12);
		g_assert_cmpfloat_with_epsilon (all_water (it) - was, gained[1] - gained[0] - lost[1] + lost[0], 1e-10 * (1.0 + was));
		(void) lrg_glass_pane_wipe (it, g_rand_double_range (dice, -0.7, 0.7), 0.0, 0.1, 0.6, g_rand_double_range (dice, 0.0, 3.0), g_rand_double_range (dice, 0.0, 3.0),
		                            g_rand_double (dice));
		if (i % 7 == 0)
			(void) lrg_glass_pane_spray (it, 0.02, g_rand_double (dice), 0.2, 0.4, 0.2);
		if (i % 11 == 0)
			(void) lrg_glass_pane_scrape (it, -0.5, 0.3, 0.6, 0.6, 0.1);
		g_assert_true (out.temperature > 200.0 && out.temperature < 400.0);
		g_assert_true (out.clearness >= 0.0 && out.clearness <= 1.0);
		check_water (it);
	}
}

static void
test_nonsense (void)
{
	g_autoptr(LrgGlassPane) it = make (20.0, 2, 3);
	LrgGlassInput           in;
	LrgGlassOutput          out;
	guint                   i;

	memset (&in, 0xff, sizeof in);
	for (i = 0; i < 50; i++)
		lrg_glass_pane_step (it, &in, 1.0, &out);
	g_assert_true (isfinite (out.temperature) && isfinite (out.joules) && isfinite (out.clearness));
	lrg_glass_pane_step (it, &in, NAN, &out);
	g_assert_cmpfloat (out.joules, ==, 0.0);
	lrg_glass_pane_add (it, LRG_GLASS_LAYER_FOG, NAN);
	lrg_glass_pane_add (it, LRG_GLASS_LAYER_SNOW, -5.0);
	g_assert_cmpfloat (lrg_glass_pane_get_total (it, LRG_GLASS_LAYER_SNOW), ==, 0.0);
	g_assert_cmpfloat (lrg_glass_pane_get_hold (it, NAN, 0.0, 0.1, 0.5, 1.0, 0.0), ==, 0.0);
	check_water (it);
	lrg_glass_pane_read (it, &out);
	g_assert_cmpfloat (out.vapour, ==, 0.0);
}

/* ==========================================================================
 * All of a car
 * ========================================================================== */

static GBytes *
save (gpointer it)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (it), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (gpointer   it,
      GBytes    *state,
      GError   **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (state);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (it), buffer, error);
}

static LrgCarGlass *
make_car (gdouble temperature)
{
	g_autoptr(GError) error = NULL;
	LrgCarGlassSpec   spec;
	LrgCarGlass      *it;

	g_assert_true (lrg_car_glass_spec_init (&spec, 1.4));
	it = lrg_car_glass_new (&spec, temperature + ZERO, &error);
	g_assert_no_error (error);
	return it;
}

static void
test_car_glass (void)
{
	g_autoptr(LrgCarGlass) it = make_car (10.0);
	LrgCarGlassSpec        spec;
	LrgCarGlassInput       in;
	LrgCarGlassOutput      out;
	g_autoptr(GError)      error = NULL;
	gdouble                washed = 0.0, wet, wiped;
	guint                  i, wipes;

	g_assert_false (lrg_car_glass_spec_init (&spec, 0.0));
	(void) lrg_car_glass_spec_init (&spec, 1.4);
	spec.antifreeze = 2.0;
	g_assert_null (lrg_car_glass_new (&spec, 280.0, &error));
	g_assert_error (error, LRG_GLASS_ERROR, LRG_GLASS_ERROR_VALUE);

	/* rain on the road: without wipers one sees less */
	lrg_car_glass_input_init (&in);
	in.speed = 20.0;
	in.air.rain = 5.0 / 3600.0;
	for (i = 0; i < 1200; i++)
		lrg_car_glass_step (it, &in, DT, &out);
	wet = out.clearness;
	in.wipers = 3;
	in.wiper_power = 1.0;
	for (i = 0; i < 600; i++)
		lrg_car_glass_step (it, &in, DT, &out);
	wiped = out.clearness;
	g_test_message ("in the rain: clear by %.2f, with wipers %.2f", wet, wiped);
	g_assert_cmpfloat (wet, <, 0.7);
	g_assert_cmpfloat (wiped, >, 0.85);

	/* the washer wipes three times more, and empties its tank */
	in.air.rain = 0.0;
	in.wipers = 0;
	for (i = 0; i < 600; i++)
		lrg_car_glass_step (it, &in, DT, &out);
	g_assert_false (lrg_car_glass_is_wiping (it));
	wipes = out.wiper.wipes;
	in.washer = 1.0;
	for (i = 0; i < 60; i++)
	{
		lrg_car_glass_step (it, &in, DT, &out);
		washed += out.washed;
	}
	in.washer = 0.0;
	g_assert_true (lrg_car_glass_is_wiping (it));
	for (i = 0; i < 900; i++)
		lrg_car_glass_step (it, &in, DT, &out);
	g_assert_false (lrg_car_glass_is_wiping (it));
	g_assert_cmpuint (out.wiper.wipes - wipes, >=, 3);
	g_assert_cmpuint (out.wiper.wipes - wipes, <=, 5);
	g_assert_cmpfloat_with_epsilon (washed, 0.03, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_car_glass_get_washer (it), 3.0 - washed, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_car_glass_fill_washer (it, 5.0, 1.0), washed, 1e-9);
	g_assert_cmpfloat (lrg_car_glass_get_antifreeze (it), >, 0.2);
	lrg_car_glass_read (it, &out);
	g_assert_cmpfloat (out.washed, ==, 0.0);
	g_assert_cmpfloat (out.clearness, >, 0.5);
}

static void
test_state (void)
{
	g_autoptr(LrgCarGlass) it = make_car (-3.0);
	g_autoptr(LrgCarGlass) other = make_car (20.0);
	g_autoptr(GBytes)      middle = NULL;
	g_autoptr(GBytes)      first = NULL;
	g_autoptr(GBytes)      again = NULL;
	g_autoptr(GRand)       dice = g_rand_new_with_seed (5);
	LrgCarGlassInput       in;
	LrgCarGlassOutput      out;
	const guint8          *data;
	gsize                  size;
	guint                  i, refused = 0;

	lrg_car_glass_input_init (&in);
	in.air.temperature = ZERO - 3.0;
	in.air.rain = 0.002;
	in.speed = 12.0;
	in.wipers = 1;
	in.wiper_power = 0.65;
	in.screen_flow = 0.05;
	in.rear_heater = 1.0;
	for (i = 0; i < 500; i++)
		lrg_car_glass_step (it, &in, DT, &out);
	middle = save (it);
	for (i = 0; i < 500; i++)
		lrg_car_glass_step (it, &in, DT, &out);
	first = save (it);
	g_assert_true (load (other, middle, NULL));
	for (i = 0; i < 500; i++)
		lrg_car_glass_step (other, &in, DT, &out);
	again = save (other);
	g_assert_true (g_bytes_equal (first, again));
	data = g_bytes_get_data (first, &size);
	g_test_message ("a state takes %" G_GSIZE_FORMAT " bytes", size);
	for (i = 0; i < 300; i++)
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		g_autoptr(GBytes)  piece = NULL;
		g_autoptr(GBytes)  before = save (other);
		g_autoptr(GBytes)  after = NULL;
		g_autoptr(GError)  error = NULL;
		const gsize        ends = i % 3 == 0 ? (gsize) g_rand_int_range (dice, 0, (gint32) size) : size;
		const gsize        reach = i % 3 == 1 ? 140 : size;

		bad[g_rand_int_range (dice, 0, (gint32) reach)] = (guint8) g_rand_int_range (dice, 0, 256);
		piece = g_bytes_new (bad, ends);
		if (!load (other, piece, &error))
		{
			g_assert_nonnull (error);
			after = save (other);
			g_assert_true (g_bytes_equal (before, after));
			refused++;
		}
		else
			lrg_car_glass_step (other, &in, 0.1, &out);
		g_assert_true (isfinite (out.clearness));
	}
	g_assert_cmpuint (refused, >, 100);
	/* each of its own */
	{
		g_autoptr(LrgGlassPane) pane = make (10.0, 0, 0);
		g_autoptr(GBytes)       good = save (pane);
		g_autofree guint8      *bad = g_memdup2 (g_bytes_get_data (good, NULL), g_bytes_get_size (good));
		g_autoptr(GBytes)       piece = NULL;
		g_autoptr(GError)       error = NULL;

		bad[0] = 77;
		piece = g_bytes_new (bad, g_bytes_get_size (good));
		g_assert_false (load (pane, piece, &error));
		g_assert_error (error, LRG_GLASS_ERROR, LRG_GLASS_ERROR_STATE);
	}
}

/* ==========================================================================
 * In a motor-vehicle3d
 * ========================================================================== */

static void
test_in_car (void)
{
	TestCar        car;
	LrgCarReading  now;
	LrgCarGlass   *glass;
	LrgGlassPane  *screen;
	gdouble        frosted;
	guint          i;

	/* a cold morning: frost on all, and the driver starts it, warms and dries */
	test_car_open (&car, "glass: {windscreen: {width: 1.4, height: 0.84, top: 0.8, tilt: 31, vents: 3}, driver: left, washer: 2.5}\ncabin: {begin: -6, humidity: 0.8}\n",
	               "cabin, glass");
	g_object_set (car.is, "air-temperature", 267.15f, "ignition", TRUE, NULL);
	test_car_play (&car, 2);
	glass = LRG_CAR_GLASS (lrg_motor_vehicle_component_get_system (car.is, "glass"));
	screen = lrg_car_glass_get_pane (glass, LRG_CAR_PANE_WINDSCREEN);
	g_assert_cmpfloat (lrg_car_glass_get_washer (glass), ==, 2.5);
	lrg_glass_pane_add (screen, LRG_GLASS_LAYER_FROST, 0.05);
	test_car_play (&car, 60);
	test_car_read (&car, &now);
	frosted = now.clearness;
	g_assert_cmpfloat (frosted, <, 0.3);
	g_object_set (car.is, "blower", 1.0f, "warmth", 1.0f, "screen", 1.0f, "rear-heater", TRUE, "wipers", 2, NULL);
	for (i = 0; i < 12; i++)
	{
		test_car_play (&car, 3600);
		test_car_read (&car, &now);
		g_test_message ("%2u min: cabin %5.1f C, %2.0f %%, clear by %.2f", i + 1, now.cabin_temperature, 100.0 * now.cabin_humidity, now.clearness);
	}
	g_assert_cmpfloat (now.clearness, >, 0.9);
	/* the arms park when they are switched off */
	g_object_set (car.is, "wipers", 0, NULL);
	test_car_play (&car, 240);
	g_assert_true (lrg_wiper_is_parked (lrg_car_glass_get_wiper (glass)));
	test_car_close (&car);

	/* glass without a cabin takes the usual one */
	test_car_open (&car, "glass: {rear: none, side: none, wipers: [{pivot: [0, -0.05], blade: [0.1, 0.7], park: 10, sweep: 160}]}\n", "glass");
	test_car_play (&car, 30);
	glass = LRG_CAR_GLASS (lrg_motor_vehicle_component_get_system (car.is, "glass"));
	g_assert_null (lrg_car_glass_get_pane (glass, LRG_CAR_PANE_REAR));
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.clearness, >, 0.99);
	test_car_close (&car);
	/* and without the system it is clear */
	test_car_open (&car, NULL, NULL);
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.clearness, ==, 1.0);
	test_car_close (&car);
}

/* A full car in the rain fogs; air conditioning clears it. */
static void
test_fogs_and_clears (void)
{
	TestCar       car;
	LrgCarReading now;
	LrgCabin     *cabin;
	LrgCabinWater water;
	gdouble       fogged;
	guint         i;

	test_car_open (&car, "cabin: {people: 4, begin: 18, humidity: 0.7}\n", "cabin, glass");
	g_object_set (car.is, "air-temperature", 281.15f, "air-humidity", 0.95f, "recirculate", TRUE, "ignition", TRUE, NULL);
	test_car_play (&car, 2);
	cabin = LRG_CABIN (lrg_motor_vehicle_component_get_system (car.is, "cabin"));
	lrg_cabin_add_water (cabin, 0.4);
	test_car_play (&car, 60 * 300);
	test_car_read (&car, &now);
	fogged = now.clearness;
	g_test_message ("four people, wet coats, 5 min: %.1f C, %.0f %%, clear by %.2f", now.cabin_temperature, 100.0 * now.cabin_humidity, fogged);
	g_assert_cmpfloat (fogged, <, 0.5);
	/* what is on the panes is not in the air any more */
	lrg_cabin_get_water (cabin, &water);
	g_assert_cmpfloat (water.panes, >, 0.001);
	g_object_set (car.is, "recirculate", FALSE, "cooler", TRUE, "blower", 0.8f, "warmth", 0.6f, "screen", 1.0f, NULL);
	for (i = 1; i <= 5; i++)
	{
		test_car_play (&car, 60 * 60);
		test_car_read (&car, &now);
		g_test_message ("%u min of dry warm air: %.0f %%, clear by %.2f", i, 100.0 * now.cabin_humidity, now.clearness);
	}
	g_assert_cmpfloat (now.clearness, >, 0.9);
	test_car_close (&car);
}

static void
test_files (void)
{
	static const struct
	{
		const gchar *text;
		const gchar *place;
	} bad[] = {
		{ "glass: 3\n", "/glass" },
		{ "glass: {sunroof: 1}\n", "/glass/sunroof" },
		{ "glass: {windscreen: {width: -1}}\n", "/glass/windscreen/width" },
		{ "glass: {windscreen: {rows: 2}}\n", "/glass/windscreen/rows" },
		{ "glass: {driver: back}\n", "/glass/driver" },
		{ "glass: {wipers: [{blade: [0.5, 0.1]}]}\n", "/glass" },
		{ "glass: {wipers: []}\n", "/glass/wipers" },
		{ "glass: {wipers: [{length: 3}]}\n", "/glass/wipers/0/length" },
		{ "cabin: []\n", "/cabin" },
		{ "cabin: {volume: 0}\n", "/cabin/volume" },
		{ "cabin: {colour: red}\n", "/cabin/colour" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autofree gchar             *text = g_strconcat ("mass: 900\ncenter: [0, 0.5, 0]\naxles: [{along: 1, driven: true}, {along: -1}]\n", bad[i].text, NULL);
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (text, -1, NULL, &error);

		g_assert_null (def);
		g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_FILE);
		if (strstr (error->message, bad[i].place) == NULL)
			g_error ("%s: %s", bad[i].place, error->message);
	}
}

static void
test_cost (void)
{
	g_autoptr(LrgCarGlass) it = make_car (0.0);
	LrgCarGlassInput       in;
	LrgCarGlassOutput      out;
	gint64                 began, one, worst = 0;
	guint                  i;

	lrg_car_glass_input_init (&in);
	in.air.rain = 0.002;
	in.speed = 20.0;
	in.wipers = 3;
	in.wiper_power = 1.0;
	began = g_get_monotonic_time ();
	for (i = 0; i < 6000; i++)
	{
		one = g_get_monotonic_time ();
		lrg_car_glass_step (it, &in, DT, &out);
		worst = MAX (worst, g_get_monotonic_time () - one);
	}
	g_test_message ("a step of all panes, wiping in the rain: %.1f us, the longest %d us", (g_get_monotonic_time () - began) / 6000.0, (gint) worst);
	in.wipers = 0;
	in.air.rain = 0.0;
	in.speed = 0.0;
	for (i = 0; i < 600; i++)
		lrg_car_glass_step (it, &in, DT, &out);
	began = g_get_monotonic_time ();
	for (i = 0; i < 6000; i++)
		lrg_car_glass_step (it, &in, DT, &out);
	g_test_message ("parked: %.1f us", (g_get_monotonic_time () - began) / 6000.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);

	g_test_add_func ("/glass-pane/spec", test_spec);
	g_test_add_func ("/glass-pane/heat", test_heat);
	g_test_add_func ("/glass-pane/fog", test_fog);
	g_test_add_func ("/glass-pane/defog", test_defog);
	g_test_add_func ("/glass-pane/frost", test_frost);
	g_test_add_func ("/glass-pane/defrost", test_defrost);
	g_test_add_func ("/glass-pane/wires", test_wires);
	g_test_add_func ("/glass-pane/rain", test_rain);
	g_test_add_func ("/glass-pane/washer-freezes", test_washer_freezes);
	g_test_add_func ("/glass-pane/scrape", test_scrape);
	g_test_add_func ("/glass-pane/wipe-sector", test_wipe_sector);
	g_test_add_func ("/glass-pane/worn", test_worn);
	g_test_add_func ("/glass-pane/mass", test_mass);
	g_test_add_func ("/glass-pane/nonsense", test_nonsense);
	g_test_add_func ("/wiper/moves", test_wiper);
	g_test_add_func ("/wiper/stuck", test_stuck);
	g_test_add_func ("/car-glass/all", test_car_glass);
	g_test_add_func ("/car-glass/state", test_state);
	g_test_add_func ("/car-glass/in-car", test_in_car);
	g_test_add_func ("/car-glass/fogs-and-clears", test_fogs_and_clears);
	g_test_add_func ("/car-glass/files", test_files);
	g_test_add_func ("/car-glass/cost", test_cost);
	return g_test_run ();
}
