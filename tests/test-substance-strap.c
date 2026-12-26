/* test-substance-strap.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgStrap: load, stretch, sag, notes, fraying, snapping, whipping back.
 */

#include "lrg-physics-check.h"
#include "substance-numbers.h"

static const gdouble weightless[3] = { 0.0, 0.0, 0.0 };

/* Webbing of 35 x 2 mm, 2 m long. */
static LrgStrap *
make_strap (void)
{
	g_autoptr(LrgStuff) polyester = test_stuff ("polyester", NULL);
	LrgStrap           *strap = lrg_strap_new (polyester, 2.0, 0.035, 0.002);

	lrg_strap_set_make (strap, 0.4, 0.4, 0.7);
	lrg_strap_set_segments (strap, 24);
	return strap;
}

static void
set_span (LrgStrap *strap,
          gdouble   span)
{
	const gdouble a[3] = { 0.0, 0.0, 0.0 };
	const gdouble b[3] = { span, 0.0, 0.0 };

	lrg_strap_set_ends (strap, a, b);
}

#define SECTION  (11e9 * 0.4 * 7e-5)          /* E A, N */
#define STRENGTH (1.1e9 * 0.4 * 7e-5)         /* 30.8 kN */
#define MASS     (1380.0 * 0.7 * 7e-5)        /* kg/m */

static void
test_pull (void)
{
	g_autoptr(LrgStrap) strap = make_strap ();
	g_autoptr(LrgStuff) steel = test_stuff ("steel", NULL);
	g_autoptr(LrgStrap) cable = lrg_strap_new (steel, 100.2, 0.02, 0.02);
	gdouble             stiffness;
	gdouble             low = 1.0;
	gdouble             high = 1e6;
	gdouble             weight;
	const gdouble       a[3] = { 0.0, 0.0, 0.0 };
	const gdouble       b[3] = { 100.0, 0.0, 0.0 };
	guint               i;

	g_assert_cmpfloat_with_epsilon (lrg_strap_get_length (strap), 2.0, 1e-12);
	lrg_strap_set_gravity (strap, weightless);
	physics_check ("straps", "webbing stretched by 2 %", "E A times strain", "kN", 0.02 * SECTION / 1e3, lrg_strap_get_pull (strap, 2.04, &stiffness) / 1e3, 1e-3);
	g_assert_cmpfloat_with_epsilon (stiffness, SECTION / 2.0, 100.0);
	g_assert_cmpfloat (lrg_strap_get_pull (strap, 1.99, &stiffness), ==, 0.0);
	g_assert_cmpfloat (stiffness, ==, 0.0);
	g_assert_cmpfloat (lrg_strap_get_pull (strap, NAN, NULL), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_strap_get_strength (strap), STRENGTH, 1.0);

	/* a cable that hangs over 100 m: the catenary, 2 H / w sinh (w l / 2 H) long,
	 * with the stretch E A gives it, solved here on its own */
	weight = 7850.0 * 0.25 * G_PI * 4e-4 * 9.80665;
	for (i = 0; i < 100; i++)
	{
		const gdouble h = 0.5 * (low + high);
		const gdouble arc = 2.0 * h / weight * sinh (0.5 * weight * 100.0 / h);

		if (arc - h * 100.2 / (210e9 * 0.25 * G_PI * 4e-4) > 100.2)
			low = h;
		else
			high = h;
	}
	lrg_strap_set_ends (cable, a, b);
	physics_check ("straps", "a cable of 100.2 m over 100 m pulls with", "elastic catenary (Irvine 1981), solved apart", "kN", low / 1e3, lrg_strap_get_pull (cable, 100.0, NULL) / 1e3, 0.005 * low / 1e3);
}

/* Moves by itself and comes to rest where the numbers say. */
static void
test_rest (void)
{
	g_autoptr(LrgStrap) strap = make_strap ();
	gdouble             p[3];
	gdouble             v[3];
	gdouble             lowest = 0.0;
	guint               i;

	g_assert_cmpuint (lrg_strap_get_n_points (strap), ==, 25);
	g_assert_false (lrg_strap_step (strap, 0.01));              /* its ends are nowhere yet */
	set_span (strap, 2.0);
	for (i = 1; i <= 60; i++)
	{
		set_span (strap, 2.0 + 0.05 * i / 60.0);
		g_assert_false (lrg_strap_step (strap, 1.0 / 60.0));
	}
	for (i = 0; i < 300; i++)
		lrg_strap_step (strap, 1.0 / 60.0);
	physics_check ("straps", "webbing stretched by 2.5 %, as it moves", "E A times strain", "kN", 0.025 * SECTION / 1e3, lrg_strap_get_tension (strap) / 1e3, 0.02);
	for (i = 0; i <= 24; i++)
	{
		lrg_strap_get_point (strap, i, p, v);
		lowest = MIN (lowest, p[1]);
	}
	/* m g l2 / 8 T */
	physics_check ("straps", "it sags by", "m g l2 / 8 T", "mm", 1e3 * MASS * 9.80665 * 2.05 * 2.05 / (8.0 * 0.025 * SECTION) / 1.025, -1e3 * lowest, 0.005);
	physics_check ("straps", "the note it has under 7.7 kN", "root (T / m) / 2 l", "Hz", sqrt (0.025 * SECTION / MASS) / (2.0 * 2.05), lrg_strap_get_note (strap, 1), 0.2);
	/* half of k x2 */
	g_assert_cmpfloat_with_epsilon (lrg_strap_get_energy (strap), 0.5 * SECTION / 2.0 * 0.05 * 0.05, 2.0);
	/* the same from afar */
	lrg_strap_set_lively (strap, FALSE);
	set_span (strap, 2.05);
	lrg_strap_step (strap, 0.5);
	g_assert_cmpfloat_with_epsilon (lrg_strap_get_tension (strap), 0.025 * SECTION, 20.0);
	/* winding it in pulls harder */
	lrg_strap_set_length (strap, 1.98);
	lrg_strap_step (strap, 0.5);
	g_assert_cmpfloat (lrg_strap_get_tension (strap), >, 0.03 * SECTION);
}

/* Struck, it swings with the note of a string. */
static void
test_note (void)
{
	g_autoptr(LrgStrap) strap = make_strap ();
	const gdouble       a[3] = { 0.0, 0.0, 0.0 };
	const gdouble       b[3] = { 2.04, 0.0, 0.0 };
	const gdouble       push[3] = { 0.0, 400.0, 0.0 };
	gdouble             before = 0.0;
	gdouble             first = 0.0;
	gdouble             last = 0.0;
	gdouble             note;
	guint               crossings = 0;
	guint               i;

	lrg_strap_set_air (strap, 0.0);
	lrg_strap_set_gravity (strap, weightless);
	lrg_strap_set_ends (strap, a, b);
	for (i = 0; i < 10; i++)
		lrg_strap_step (strap, 0.01);
	lrg_strap_set_gravity (strap, push);                        /* an even push all along it */
	for (i = 0; i < 10; i++)
		lrg_strap_step (strap, 0.0001);
	lrg_strap_set_gravity (strap, weightless);
	for (i = 0; i < 4000; i++)
	{
		gdouble p[3];

		lrg_strap_step (strap, 0.00005);
		lrg_strap_get_point (strap, 12, p, NULL);
		if (before < 0.0 && p[1] >= 0.0)
		{
			last = i * 0.00005;
			if (crossings++ == 0)
				first = last;
		}
		before = p[1];
	}
	g_assert_cmpuint (crossings, >, 5);
	note = (crossings - 1.0) / (last - first);
	physics_check ("straps", "webbing under 6.2 kN swings with", "root (T / m) / 2 l", "Hz", sqrt (0.02 * SECTION / MASS) / (2.0 * 2.04), note, 1.0);
}

/* Pulled ever harder it goes at its strength; frayed, at that much less. */
static gdouble
pull_apart (gdouble cut)
{
	g_autoptr(LrgStrap) strap = make_strap ();
	gdouble             most = 0.0;
	gdouble             span = 2.0;

	lrg_strap_set_lively (strap, FALSE);
	lrg_strap_cut (strap, 0.3, cut);
	set_span (strap, span);
	for (;;)
	{
		gboolean snapped;

		span += 0.0002;
		set_span (strap, span);
		snapped = lrg_strap_step (strap, 10.0);     /* slowly */
		if (snapped)
			return most;
		most = MAX (most, lrg_strap_get_tension (strap));
		g_assert_cmpfloat (span, <, 3.0);
	}
}

static void
test_strength (void)
{
	const gdouble       whole = pull_apart (0.0);
	const gdouble       frayed = pull_apart (0.45);
	g_autoptr(LrgStrap) strap = make_strap ();
	gdouble             lasted = 0.0;
	gdouble             place;

	physics_check ("straps", "webbing pulled slowly tears at", "its strength", "kN", STRENGTH / 1e3, whole / 1e3, 0.03 * STRENGTH / 1e3);
	physics_check ("straps", "with 45 % of its strands cut", "the rest of its strands", "", 35.0 / 64.0, frayed / whole, 0.02);
	/* the longer it hangs the less it bears */
	lrg_strap_set_lively (strap, FALSE);
	set_span (strap, 2.0 * (1.0 + 0.7 * STRENGTH / SECTION));
	while (!lrg_strap_get_snapped (strap, NULL) && lasted < 1e9)
	{
		lrg_strap_step (strap, 600.0);
		lasted += 600.0;
	}
	g_assert_cmpfloat (lasted, >, 3600.0);
	g_assert_cmpfloat (lasted, <, 1e9);
	g_assert_cmpfloat (lrg_strap_get_whole (strap), ==, 0.0);
	g_assert_cmpfloat (lrg_strap_get_strength (strap), ==, 0.0);
	lrg_strap_repair (strap);
	g_assert_cmpfloat (lrg_strap_get_whole (strap), ==, 1.0);
	lrg_strap_cut (strap, 0.25, 1.0);
	g_assert_true (lrg_strap_get_snapped (strap, &place));
	g_assert_cmpfloat (place, ==, 0.25);
}

/* Bundles: Daniels' strength of many threads with Weibull's spread. */
static void
test_bundle (void)
{
	g_autoptr(LrgStuff) loose = test_stuff ("polyester", NULL);
	g_autoptr(LrgStrap) strap = NULL;
	const gdouble       rho = 5.0;
	gdouble             span = 2.0;
	gdouble             peak = 0.0;
	gdouble             left = 0.0;

	/* The strain at which the bundle bears most: that of the characteristic thread
	 * times (1 / rho)^(1 / rho), when exp (-1 / rho) of them are left. */
	lrg_stuff_set_number (loose, "strength-scatter", rho);
	lrg_stuff_set_number (loose, "strength-by-decade", 0.0);
	strap = lrg_strap_new (loose, 2.0, 0.035, 0.002);
	lrg_strap_set_make (strap, 0.4, 0.4, 0.7);
	lrg_strap_set_lively (strap, FALSE);
	lrg_strap_set_gravity (strap, weightless);
	set_span (strap, span);
	while (!lrg_strap_get_snapped (strap, NULL))
	{
		if (lrg_strap_get_tension (strap) > peak)
		{
			peak = lrg_strap_get_tension (strap);
			left = lrg_strap_get_whole (strap);
		}
		span += 0.0001;
		set_span (strap, span);
		lrg_strap_step (strap, 0.01);
	}
	physics_check ("straps", "threads left when a bundle bears most", "Daniels (1945), Weibull 5: exp (-1/5)", "", exp (-1.0 / rho), left, 0.06);
}

/* Cut under load its ends fly back with T / root (E A m). */
static void
test_snap (void)
{
	g_autoptr(LrgStuff) springy = test_stuff ("polyester", NULL);
	g_autoptr(LrgStrap) strap = NULL;
	const gdouble       tension = 0.03 * SECTION;
	gdouble             stored;
	gdouble             left;
	gdouble             fastest;
	gdouble             from;
	gdouble             p[3];
	gdouble             v[3];
	guint               at;
	guint               i;

	/* one that loses next to nothing in itself */
	lrg_stuff_set_number (springy, "damping", 1e-4);
	strap = lrg_strap_new (springy, 2.0, 0.035, 0.002);
	lrg_strap_set_make (strap, 0.4, 0.4, 0.7);
	lrg_strap_set_segments (strap, 24);
	lrg_strap_set_air (strap, 0.0);
	lrg_strap_set_gravity (strap, weightless);
	set_span (strap, 2.06);
	for (i = 0; i < 20; i++)
		lrg_strap_step (strap, 0.01);
	stored = lrg_strap_get_energy (strap);
	lrg_strap_cut (strap, 0.5, 1.0);
	at = lrg_strap_get_break (strap);
	lrg_strap_get_point (strap, at + 1u, p, NULL);
	from = p[0];
	/* before the waves come back from the ends: 1 m at 2100 m/s */
	for (i = 0; i < 4; i++)
	{
		lrg_strap_step (strap, 0.0001);
		lrg_strap_get_point (strap, at + 1u, p, v);
	}
	fastest = (p[0] - from) / 0.0004;
	physics_check ("straps", "speed of a torn end", "elastic wave: T / root (E A m)", "m/s", tension / sqrt (SECTION * MASS), fastest, 0.05 * tension / sqrt (SECTION * MASS));
	left = lrg_strap_get_energy (strap);
	physics_check ("straps", "energy 0.4 ms after it", "none is made or lost, but for the torn segment", "J", stored * 23.0 / 24.0, left, 0.03 * stored);
	for (i = 0; i < 600; i++)
	{
		lrg_strap_step (strap, 1.0 / 600.0);
		left = lrg_strap_get_energy (strap);
		g_assert_cmpfloat (left, <=, stored);           /* nothing comes from nothing */
	}
	g_assert_cmpfloat (lrg_strap_get_tension (strap), ==, 0.0);
	g_assert_cmpfloat (lrg_strap_get_pull (strap, 2.06, NULL), ==, 0.0);
}

/* The same whatever the steps are. */
static void
test_steps (void)
{
	static const gdouble steps[] = { 0.001, 1.0 / 60.0, 0.1, 0.5 };
	guint                s;

	for (s = 0; s < G_N_ELEMENTS (steps); s++)
	{
		g_autoptr(LrgStrap) strap = make_strap ();
		gdouble             time = 0.0;
		gdouble             snapped = 0.0;

		lrg_strap_cut (strap, 0.4, 0.4);
		set_span (strap, 2.0);
		while (time < 4.0 && snapped <= 0.0)
		{
			time += steps[s];
			set_span (strap, 2.0 + 0.05 * time);
			if (lrg_strap_step (strap, steps[s]))
				snapped = time;
		}
		g_test_message ("steps of %.4f s: snapped after %.3f s", steps[s], snapped);
		g_assert_cmpfloat (snapped, >, 2.0);
		g_assert_cmpfloat (snapped, <, 3.4 + steps[s]);
	}
}

static void
test_sound (void)
{
	g_autoptr(LrgStrap) strap = make_strap ();
	LrgSoundingPlate    plate;
	const gdouble       square[3] = { 0.6, 0.8, 0.0 };
	gdouble             loud[3] = { 0.0, 0.0, 0.0 };
	guint               part;
	guint               i;

	lrg_sounding_plate_init (&plate, NULL, 1.0, 1.0, 0.02);
	lrg_strap_set_plate (strap, 1, &plate);
	lrg_strap_set_normal (strap, 1, square);
	set_span (strap, 2.03);
	for (i = 0; i < 60; i++)
		lrg_strap_step (strap, 1.0 / 60.0);
	g_clear_pointer (&(LrgAirPulse *){ lrg_strap_make_sound (strap, 1, 0.0) }, lrg_air_pulse_unref);
	g_assert_null (lrg_strap_make_sound (strap, 0, 0.0));       /* nothing is there */
	/* at rest, shaken by an engine, snapped */
	for (part = 0; part < 3; part++)
	{
		if (part == 1)
			lrg_strap_set_shaking (strap, 5.0, 30.0, 120.0);
		else if (part == 2)
			lrg_strap_cut (strap, 0.7, 1.0);
		for (i = 0; i < 60; i++)
		{
			g_autoptr(LrgAirPulse) sound = NULL;
			const gfloat          *s;
			guint                  n;
			guint                  k;

			lrg_strap_step (strap, 1.0 / 60.0);
			sound = lrg_strap_make_sound (strap, 1, i / 60.0);
			if (sound == NULL)
				continue;
			s = lrg_air_pulse_get_samples (sound, &n);
			g_assert_cmpuint (n, >=, 799);
			g_assert_cmpuint (n, <=, 801);
			for (k = 0; k < n; k++)
			{
				g_assert_true (isfinite (s[k]));
				loud[part] = MAX (loud[part], fabs (s[k]));
			}
		}
	}
	g_test_message ("at rest %.2g Pa, shaken %.2g Pa, snapped %.2g Pa", loud[0], loud[1], loud[2]);
	g_assert_cmpfloat (loud[0], <, 0.05);
	g_assert_cmpfloat (loud[1], >, 10.0 * loud[0]);
	g_assert_cmpfloat (loud[1], <, 20.0);
	g_assert_cmpfloat (loud[2], >, 3.0 * loud[1]);
	g_assert_cmpfloat (loud[2], <, 2000.0);
	lrg_strap_set_plate (strap, 1, NULL);
	g_assert_null (lrg_strap_make_sound (strap, 1, 0.0));
}

/* It does not go through a floor, and comes to lie on it. */
static void
test_floor (void)
{
	g_autoptr(LrgStrap) strap = make_strap ();
	gfloat              matrix[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1.5f, 0, 1 };
	const gfloat        half[3] = { 5.0f, 1.0f, 5.0f };
	gdouble             p[3];
	gdouble             v[3];
	guint               i;
	guint               k;

	lrg_strap_set_box (strap, 0, matrix, half);
	set_span (strap, 2.05);
	for (i = 0; i < 30; i++)
		lrg_strap_step (strap, 1.0 / 60.0);
	lrg_strap_cut (strap, 0.5, 1.0);
	for (i = 0; i < 1200; i++)
	{
		lrg_strap_step (strap, 1.0 / 60.0);
		for (k = 1; k < 24; k++)
		{
			lrg_strap_get_point (strap, k, p, NULL);
			g_assert_cmpfloat (p[1], >, -0.501);
		}
	}
	lrg_strap_get_point (strap, lrg_strap_get_break (strap), p, v);
	g_assert_cmpfloat (p[1], <, -0.45);
	g_assert_cmpfloat (fabs (v[0]) + fabs (v[1]) + fabs (v[2]), <, 0.3);
	matrix[0] = NAN;
	lrg_strap_set_box (strap, 1, matrix, half);
	lrg_strap_set_box (strap, 0, NULL, NULL);
	lrg_strap_step (strap, 0.1);
}

static void
test_saved (void)
{
	g_autoptr(LrgStrap)       strap = make_strap ();
	g_autoptr(LrgStrap)       again = make_strap ();
	g_autoptr(LrgStrap)       other = make_strap ();
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) empty = lrg_state_buffer_new ();
	g_autoptr(GError)         error = NULL;
	guint                     i;

	lrg_strap_cut (strap, 0.6, 0.3);
	set_span (strap, 2.0);
	for (i = 0; i < 120; i++)
	{
		set_span (strap, 2.0 + 0.0008 * i);
		lrg_strap_step (strap, 1.0 / 60.0);
	}
	lrg_strap_save_state (strap, buffer);
	lrg_state_buffer_rewind (buffer);
	g_assert_true (lrg_strap_load_state (again, buffer, &error));
	g_assert_no_error (error);
	for (i = 120; i < 300; i++)
	{
		gdouble p[2][3];

		set_span (strap, 2.0 + 0.0008 * i);
		set_span (again, 2.0 + 0.0008 * i);
		g_assert_cmpint (lrg_strap_step (strap, 1.0 / 60.0), ==, lrg_strap_step (again, 1.0 / 60.0));
		lrg_strap_get_point (strap, 9, p[0], NULL);
		lrg_strap_get_point (again, 9, p[1], NULL);
		g_assert_cmpfloat (p[0][1], ==, p[1][1]);
	}
	g_assert_true (lrg_strap_get_snapped (again, NULL));
	lrg_strap_set_segments (other, 10);
	lrg_state_buffer_rewind (buffer);
	g_assert_false (lrg_strap_load_state (other, buffer, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_false (lrg_strap_load_state (other, empty, &error));
	g_assert_nonnull (error);
}

static void
test_extremes (void)
{
	guint64 seed = 3;
	guint   i;

	for (i = 0; i < 250; i++)
	{
		g_autoptr(LrgStuff) stuff = lrg_stuff_new ();
		g_autoptr(LrgStrap) strap = NULL;
		LrgSoundingPlate    plate;
		gdouble             a[3];
		gdouble             b[3];
		guint               k;

		lrg_stuff_set_number (stuff, "stiffness", test_pick (&seed));
		lrg_stuff_set_number (stuff, "tensile-strength", test_pick (&seed));
		lrg_stuff_set_number (stuff, "density", test_pick (&seed));
		lrg_stuff_set_number (stuff, "damping", test_pick (&seed));
		strap = lrg_strap_new (stuff, test_pick (&seed), test_pick (&seed), test_pick (&seed));
		lrg_strap_set_make (strap, test_pick (&seed), test_pick (&seed), test_pick (&seed));
		lrg_strap_set_segments (strap, i);
		lrg_strap_set_lively (strap, i % 3 != 0);
		lrg_strap_set_shaking (strap, test_pick (&seed), test_pick (&seed), test_pick (&seed));
		lrg_sounding_plate_init (&plate, stuff, test_pick (&seed), 1.0, test_pick (&seed));
		lrg_strap_set_plate (strap, 0, &plate);
		for (k = 0; k < 3; k++)
		{
			a[k] = test_pick (&seed);
			b[k] = test_pick (&seed);
		}
		lrg_strap_set_gravity (strap, a);
		lrg_strap_set_ends (strap, a, b);
		lrg_strap_step (strap, 0.001);
		b[1] = test_pick (&seed);
		lrg_strap_set_ends (strap, a, b);
		lrg_strap_step (strap, i % 7 == 0 ? test_pick (&seed) : 0.004);
		g_assert_true (isfinite (lrg_strap_get_tension (strap)));
		g_assert_true (isfinite (lrg_strap_get_pull (strap, test_pick (&seed), NULL)));
		g_assert_true (isfinite (lrg_strap_get_note (strap, 1)));
		for (k = 0; k < lrg_strap_get_n_points (strap); k++)
		{
			lrg_strap_get_point (strap, k, a, NULL);
			g_assert_true (isfinite (a[0]) && isfinite (a[1]) && isfinite (a[2]));
		}
		g_clear_pointer (&(LrgAirPulse *){ lrg_strap_make_sound (strap, 0, 0.0) }, lrg_air_pulse_unref);
	}
}

/* Drawn tight, it creaks: a knock each time its pull has grown by a hundredth.  What
 * it does is the same. */
static gdouble
draw_tight (gdouble  creaks,
            gdouble *tension)
{
	g_autoptr(LrgStrap) strap = make_strap ();
	g_autoptr(LrgStuff) steel = test_stuff ("steel", NULL);
	LrgSoundingPlate    plate;
	gdouble             sum = 0.0;
	guint               i;

	lrg_sounding_plate_init (&plate, steel, 1.2, 0.8, 0.004);
	lrg_strap_set_creaks (strap, creaks);
	lrg_strap_set_gravity (strap, weightless);
	lrg_strap_set_plate (strap, 1, &plate);
	for (i = 0; i <= 120; i++)
	{
		LrgAirPulse *sound;

		set_span (strap, 2.004 + 0.036 * i / 120.0);
		g_assert_false (lrg_strap_step (strap, 1.0 / 60.0));
		sound = lrg_strap_make_sound (strap, 1, i / 60.0);
		if (sound != NULL && i >= 30)
		{
			const gfloat *s;
			guint         n;
			guint         j;

			s = lrg_air_pulse_get_samples (sound, &n);
			/* what is above the slow pull: from sample to sample */
			for (j = 1; j < n; j++)
				sum += (s[j] - s[j - 1u]) * (s[j] - s[j - 1u]);
		}
		g_clear_pointer (&sound, lrg_air_pulse_unref);
	}
	*tension = lrg_strap_get_tension (strap);
	return sum;
}

static void
test_creaks (void)
{
	gdouble       tension[3];
	const gdouble quiet = draw_tight (0.0, &tension[0]);
	const gdouble loud = draw_tight (0.02, &tension[1]);
	const gdouble odd = draw_tight (NAN, &tension[2]);

	g_test_message ("drawn tight: %g without creaking, %g with it", quiet, loud);
	g_assert_cmpfloat (tension[0], ==, tension[1]);
	g_assert_cmpfloat (tension[0], ==, tension[2]);
	g_assert_cmpfloat (loud, >, 10.0 * quiet);
	g_assert_cmpfloat (odd, ==, quiet);
}

/* fewer pieces than it has edges: it hangs free, until it is led over them again */
static void
test_fewer (void)
{
	g_autoptr(LrgStrap) strap = make_strap ();
	gdouble             bends[12][3];
	gdouble             p[3];
	guint               i;

	for (i = 0; i < G_N_ELEMENTS (bends); i++)
	{
		bends[i][0] = 0.15 * (i + 1u);
		bends[i][1] = 0.1;
		bends[i][2] = 0.0;
	}
	set_span (strap, 2.0);
	lrg_strap_set_bends (strap, bends[0], G_N_ELEMENTS (bends));
	lrg_strap_step (strap, 0.01);
	lrg_strap_set_segments (strap, 4);
	set_span (strap, 1.99);
	lrg_strap_step (strap, 0.01);
	g_assert_cmpuint (lrg_strap_get_n_points (strap), ==, 5);
	for (i = 0; i < 5; i++)
	{
		lrg_strap_get_point (strap, i, p, NULL);
		g_assert_true (isfinite (p[0]) && isfinite (p[1]) && isfinite (p[2]));
		g_assert_cmpfloat (p[0], >=, -1e-6);
		g_assert_cmpfloat (p[0], <=, 2.0);
	}
	lrg_strap_set_bends (strap, bends[0], 2);
	lrg_strap_step (strap, 0.01);
	g_assert_true (isfinite (lrg_strap_get_tension (strap)));
}

/* no strap is as long as that, whatever a file says */
static void
test_odd_state (void)
{
	static const gdouble lengths[] = { 1e-4, 1e6, 1e300 };
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (lengths); i++)
	{
		g_autoptr(LrgStrap)       strap = make_strap ();
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) odd = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) got = NULL;
		g_autoptr(GError)         error = NULL;
		g_autofree guint8        *bytes = NULL;
		const guint8             *data;
		const guint8             *length;
		gsize                     size;
		gsize                     n;

		set_span (strap, 2.0);
		lrg_strap_save_state (strap, buffer);
		data = lrg_state_buffer_get_data (buffer, &size);
		bytes = g_memdup2 (data, size);
		/* it is said after the number of pieces */
		lrg_state_buffer_write_double (odd, lengths[i]);
		length = lrg_state_buffer_get_data (odd, &n);
		memcpy (bytes + 4, length, n);
		got = lrg_state_buffer_new_from_data (bytes, size);
		g_assert_false (lrg_strap_load_state (strap, got, &error));
		g_assert_error (error, LRG_FASTENING_ERROR, LRG_FASTENING_ERROR_INVALID);
		g_assert_cmpfloat (lrg_strap_get_length (strap), ==, 2.0);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/substance/strap/pull", test_pull);
	g_test_add_func ("/substance/strap/rest", test_rest);
	g_test_add_func ("/substance/strap/note", test_note);
	g_test_add_func ("/substance/strap/creaks", test_creaks);
	g_test_add_func ("/substance/strap/strength", test_strength);
	g_test_add_func ("/substance/strap/bundle", test_bundle);
	g_test_add_func ("/substance/strap/snap", test_snap);
	g_test_add_func ("/substance/strap/steps", test_steps);
	g_test_add_func ("/substance/strap/sound", test_sound);
	g_test_add_func ("/substance/strap/floor", test_floor);
	g_test_add_func ("/substance/strap/saved", test_saved);
	g_test_add_func ("/substance/strap/fewer", test_fewer);
	g_test_add_func ("/substance/strap/odd-state", test_odd_state);
	g_test_add_func ("/substance/strap/extremes", test_extremes);
	return g_test_run ();
}
