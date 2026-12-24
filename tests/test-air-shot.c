/* test-air-shot.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shots, blasts, impacts and microphones against published numbers.  Every
 * expected value names its source; the tolerances are what those sources
 * scatter, not what the code gives.  --verbose prints what was found.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#define RATE LRG_AIR_SOUND_RATE

static gdouble
db (gdouble pascal)
{
	return 20.0 * log10 (MAX (pascal, 1e-12) / 20e-6);
}

static gdouble
peak_of (const gfloat *p,
         guint         n)
{
	gdouble peak = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
		peak = MAX (peak, fabs (p[i]));
	return peak;
}

/* effective value of the loudest @ms */
static gdouble
loudest (const gfloat *p,
         guint         n,
         gdouble       ms)
{
	guint   k = MIN ((guint) (ms * 1e-3 * RATE), n);
	gdouble sum = 0.0;
	gdouble best = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		sum += (gdouble) p[i] * p[i];
		if (i >= k)
			sum -= (gdouble) p[i - k] * p[i - k];
		best = MAX (best, sum);
	}
	return sqrt (best / (ms * 1e-3 * RATE));
}

/* strength of one frequency */
static gdouble
at_frequency (const gfloat *p,
              guint         n,
              gdouble       hz)
{
	gdouble re = 0.0;
	gdouble im = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		gdouble a = 2.0 * G_PI * hz * i / RATE;

		re += p[i] * cos (a);
		im += p[i] * sin (a);
	}
	return hypot (re, im);
}

/* where the energy has its middle */
static gdouble
brightness (const gfloat *p,
            guint         n)
{
	gdouble sum = 0.0;
	gdouble by = 0.0;
	gdouble f;

	for (f = 100.0; f < 20000.0; f *= 1.03)
	{
		gdouble e = at_frequency (p, n, f);

		e *= e * f;              /* the same width in octaves */
		sum += e;
		by += e * log (f);
	}
	return exp (by / sum);
}

/* ==========================================================================
 * Muzzle blasts
 * ========================================================================== */

static void
test_muzzle_level (void)
{
	/* effective pressure over 10 ms, 3 m ahead: R. C. Maher, AES 159 (2025):
	 * 600 Pa for the AR-15 (149.5 dB), about 150 dB for the .308 and the
	 * 12 gauge; the others read off its polar plots (figures 9, 13, 14) */
	static const struct { const gchar *name; gdouble level; gdouble within; } guns[] = {
		{ "rifle-556", 149.5, 1.0 }, { "rifle-308", 150.0, 1.5 }, { "shotgun-12", 150.0, 1.5 },
		{ "pistol-9mm", 143.0, 2.0 }, { "pistol-45", 144.0, 2.0 }, { "revolver-357", 148.0, 2.0 }
	};
	guint g;

	for (g = 0; g < G_N_ELEMENTS (guns); g++)
	{
		g_autoptr(LrgShotProfile) gun = lrg_shot_profile_new_preset (guns[g].name);
		gdouble                   sum = 0.0;
		gdouble                   level;
		guint                     shot;

		for (shot = 0; shot < 10; shot++)
		{
			guint              n;
			g_autofree gfloat *p = lrg_shot_profile_make_muzzle (gun, 0.0, shot, &n);

			sum += db (loudest (p, n, 10.0) / 3.0);
		}
		level = sum / 10.0;
		g_test_message ("%s: %.1f dB, published %.1f", guns[g].name, level, guns[g].level);
		g_assert_cmpfloat_with_epsilon (level, guns[g].level, guns[g].within);
	}
}

static void
test_muzzle_duration (void)
{
	/* Routh and Maher, AES 141 (2016): a Sig 239's blasts last 0.45 to
	 * 1.895 ms from crossing to crossing over ten shots; the time to 93 % of
	 * the energy is 0.844 to 1.248 ms round the pistol */
	g_autoptr(LrgShotProfile) gun = lrg_shot_profile_new_preset ("pistol-9mm");
	guint                     shot;

	for (shot = 0; shot < 10; shot++)
	{
		guint              n;
		g_autofree gfloat *p = lrg_shot_profile_make_muzzle (gun, 0.0, shot, &n);
		gdouble            all = 0.0;
		gdouble            sum = 0.0;
		guint              begin;
		guint              i;
		gdouble            ms;

		for (i = 0; i < n; i++)
			all += p[i] * p[i];
		for (begin = 0; fabs (p[begin]) < 0.02 * peak_of (p, n); begin++)
			;
		for (i = 0; i < n && sum < 0.93 * all; i++)
			sum += p[i] * p[i];
		ms = (gdouble) (i - begin) * 1000.0 / RATE;
		g_test_message ("shot %u: 93 %% of the energy in %.2f ms", shot, ms);
		g_assert_cmpfloat (ms, >=, 0.45);
		g_assert_cmpfloat (ms, <=, 1.9);
	}
}

static void
test_muzzle_direction (void)
{
	/* front to back over 10 ms, Maher (2025), captions of figures 5 to 14 */
	static const struct { const gchar *name; gdouble loss; } guns[] = {
		{ "rifle-556", 20.0 }, { "rifle-308", 20.0 }, { "shotgun-12", 7.0 }, { "pistol-9mm", 15.0 }, { "pistol-45", 12.0 }
	};
	gfloat gains[LRG_AIR_SOUND_ANGLES * LRG_AIR_N_BANDS];
	guint  g;

	for (g = 0; g < G_N_ELEMENTS (guns); g++)
	{
		g_autoptr(LrgShotProfile) gun = lrg_shot_profile_new_preset (guns[g].name);
		gdouble                   last = 1e9;
		gdouble                   front = 0.0;
		gdouble                   level = 0.0;
		guint                     a;

		lrg_shot_profile_set (gun, "variation", 0.0);
		for (a = 0; a <= 12; a++)
		{
			guint              n;
			g_autofree gfloat *p = lrg_shot_profile_make_muzzle (gun, a * G_PI / 12.0, 1, &n);

			level = db (loudest (p, n, 10.0));
			if (a == 0)
				front = level;
			g_assert_cmpfloat (level, <=, last + 0.3);
			last = level;
		}
		g_test_message ("%s: %.1f dB less behind, published %.0f", guns[g].name, front - level, guns[g].loss);
		g_assert_cmpfloat_with_epsilon (front - level, guns[g].loss, 1.5);

		/* the same as octave gains: high notes bend less */
		lrg_shot_profile_get_directivity (gun, gains);
		g_assert_cmpfloat_with_epsilon (gains[0], 1.0f, 1e-4f);
		g_assert_cmpfloat (gains[12 * LRG_AIR_N_BANDS + 7], <=, gains[12 * LRG_AIR_N_BANDS + 3] + 1e-3f);
	}
}

static void
test_muzzle_varies (void)
{
	g_autoptr(LrgShotProfile) gun = lrg_shot_profile_new ();
	guint                     n;
	guint                     m;
	g_autofree gfloat        *a = lrg_shot_profile_make_muzzle (gun, 0.0, 1, &n);
	g_autofree gfloat        *b = lrg_shot_profile_make_muzzle (gun, 0.0, 1, &m);
	g_autofree gfloat        *c = lrg_shot_profile_make_muzzle (gun, 0.0, 2, &m);
	gdouble                   sum = 0.0;
	gdouble                   all = 0.0;
	guint                     i;

	for (i = 0; i < n; i++)
	{
		g_assert_true (a[i] == b[i]);
		sum += a[i];
		all += fabsf (a[i]);
	}
	g_assert_cmpfloat (fabs (peak_of (c, m) - peak_of (a, n)), >, 1.0);
	/* a sound carries no air away */
	g_assert_cmpfloat (fabs (sum), <, 0.06 * all);
}

static void
test_suppressor (void)
{
	/* 17 to 24 dB of peak less at the ear: Murphy et al., Int. J. Audiology
	 * 57 (2018) */
	g_autoptr(LrgShotProfile) loud = lrg_shot_profile_new_preset ("rifle-556");
	g_autoptr(LrgShotProfile) quiet = lrg_shot_profile_new_preset ("rifle-556-suppressed");
	guint                     n;
	guint                     m;
	g_autofree gfloat        *a = lrg_shot_profile_make_muzzle (loud, G_PI / 2.0, 1, &n);
	g_autofree gfloat        *b = lrg_shot_profile_make_muzzle (quiet, G_PI / 2.0, 1, &m);
	gdouble                   less = db (peak_of (a, n)) - db (peak_of (b, m));

	g_test_message ("suppressor: %.1f dB", less);
	g_assert_cmpfloat (less, >, 16.0);
	g_assert_cmpfloat (less, <, 25.0);
}

/* ==========================================================================
 * Cracks
 * ========================================================================== */

static void
test_crack_times (void)
{
	/* Maher's test recording ("Summary of gun shot acoustics", 2006): .308 at
	 * 831.5 m/s, sound at 328 m/s, 6.3 m down the line and 3.7 m beside it:
	 * the bullet flies 4.75 m, the crack is there after 18.0 ms, 4.39 ms
	 * (measured) before the blast */
	g_autoptr(LrgShotProfile) gun = lrg_shot_profile_new_preset ("rifle-308");
	const gfloat              muzzle[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              ahead[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat              ear[3] = { 6.3f, 0.0f, 3.7f };
	const gfloat              behind[3] = { -5.0f, 0.0f, 2.0f };
	const gfloat              far_out[3] = { 2.0f, 0.0f, 60.0f };
	LrgShotCrack              crack;
	gdouble                   blast = sqrt (6.3 * 6.3 + 3.7 * 3.7) / 328.0;

	lrg_shot_profile_set (gun, "bullet-speed", 831.5);
	g_assert_true (lrg_shot_profile_find_crack (gun, muzzle, ahead, 100.0, ear, 328.0, &crack));
	g_test_message ("crack from %.2f m after %.2f ms, %.2f ms before the blast", crack.position[0], crack.arrival * 1e3,
	                (blast - crack.arrival) * 1e3);
	g_assert_cmpfloat_with_epsilon (crack.position[0], 4.75, 0.05);
	g_assert_cmpfloat_with_epsilon (crack.arrival, 0.0180, 0.0001);
	g_assert_cmpfloat_with_epsilon (blast - crack.arrival, 0.00439, 0.0001);

	/* none behind, none beside the muzzle outside the cone, none past the
	 * wall that stops the bullet */
	g_assert_false (lrg_shot_profile_find_crack (gun, muzzle, ahead, 100.0, behind, 328.0, &crack));
	g_assert_false (lrg_shot_profile_find_crack (gun, muzzle, ahead, 100.0, far_out, 328.0, &crack));
	g_assert_false (lrg_shot_profile_find_crack (gun, muzzle, ahead, 4.0, ear, 328.0, &crack));
	lrg_shot_profile_set (gun, "bullet-speed", 300.0);
	g_assert_false (lrg_shot_profile_find_crack (gun, muzzle, ahead, 100.0, ear, 328.0, &crack));
}

static void
test_crack_shape (void)
{
	g_autoptr(LrgShotProfile) gun = lrg_shot_profile_new_preset ("rifle-308");
	const gfloat              muzzle[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              ahead[3] = { 1.0f, 0.0f, 0.0f };
	gfloat                    ear[3] = { 60.0f, 0.0f, 1.0f };
	LrgShotCrack              near_by;
	LrgShotCrack              off;
	guint                     n;
	g_autofree gfloat        *p = NULL;
	gdouble                   sum = 0.0;
	gdouble                   up = 0.0;
	guint                     i;

	g_assert_true (lrg_shot_profile_find_crack (gun, muzzle, ahead, 500.0, ear, 343.2, &near_by));
	ear[2] = 16.0f;
	ear[0] = 90.0f;
	g_assert_true (lrg_shot_profile_find_crack (gun, muzzle, ahead, 500.0, ear, 343.2, &off));
	g_test_message ("1 m off: %.0f Pa (%.1f dB) for %.0f us; 16 m off: %.0f Pa for %.0f us", near_by.peak, db (near_by.peak),
	                near_by.duration * 1e6, off.peak, off.duration * 1e6);
	/* DuMond et al. (JASA 18, 1946) measured: pressure falls as the distance
	 * to the power 3/4, duration grows as its fourth root; 16 m: 1/8 and 2 */
	g_assert_cmpfloat_with_epsilon (off.peak / near_by.peak, 0.125, 0.004);
	g_assert_cmpfloat_with_epsilon (off.duration / near_by.duration, 2.0, 0.05);
	/* less than 200 us near a rifle bullet: Maher (2006) */
	g_assert_cmpfloat (near_by.duration, >, 50e-6);
	g_assert_cmpfloat (near_by.duration, <, 200e-6);

	/* the N: up first, as much below as above, at 1/r the peak asked for */
	p = lrg_shot_profile_make_crack (gun, &off, &n);
	for (i = 0; i < n; i++)
	{
		sum += p[i];
		up += MAX (p[i], 0.0f);
	}
	g_assert_cmpfloat (fabs (sum), <, 0.05 * up);
	/* what 21 kHz leave of a peak without width */
	g_assert_cmpfloat (peak_of (p, n) / off.distance, >, 0.6 * off.peak);
	g_assert_cmpfloat (peak_of (p, n) / off.distance, <, 1.1 * off.peak);
}

/* ==========================================================================
 * Impacts
 * ========================================================================== */

static void
test_impact_hertz (void)
{
	/* a steel ball on steel: t = 2.87 (m^2 / (R E*^2 v))^(1/5).  A ball of
	 * 10 mm and 4.11 g at 0.1 m/s on a massive block: E* = 206 GPa / 1.82
	 * gives 47 us by hand */
	LrgImpact blow;
	gdouble   expected = 2.87 * pow (0.00411 * 0.00411 / (0.005 * pow (2.0e11 / 1.84, 2.0) * 0.1), 0.2);
	gdouble   touch;

	lrg_impact_init (&blow, LRG_IMPACT_BODY_BLOCK, LRG_IMPACT_MATERIAL_METAL, LRG_IMPACT_MATERIAL_METAL);
	blow.mass = 0.00411;
	blow.size = 0.05;                /* the corner of a block is a tenth of it */
	blow.speed = 0.1;
	touch = lrg_impact_get_contact_time (&blow);
	g_test_message ("steel on steel: %.1f us, Hertz %.1f", touch * 1e6, expected * 1e6);
	g_assert_cmpfloat_with_epsilon (touch, expected, 0.01 * expected);
}

static gfloat *
casing_on (LrgImpactMaterial  floor_of,
           gdouble            speed,
           guint             *n)
{
	LrgImpact blow;

	lrg_impact_init (&blow, LRG_IMPACT_BODY_CASING, LRG_IMPACT_MATERIAL_BRASS, floor_of);
	blow.speed = speed;
	blow.seed = 5;
	return lrg_impact_synthesize (&blow, n);
}

static void
test_impact_casings (void)
{
	LrgImpact          nine;
	LrgImpact          fat;
	guint              n;
	guint              m;
	guint              k;
	guint              s;
	g_autofree gfloat *tile = casing_on (LRG_IMPACT_MATERIAL_TILE, 5.0, &n);
	g_autofree gfloat *carpet = casing_on (LRG_IMPACT_MATERIAL_CARPET, 5.0, &m);
	g_autofree gfloat *wood = casing_on (LRG_IMPACT_MATERIAL_WOOD_FLOOR, 5.0, &k);
	g_autofree gfloat *slow = casing_on (LRG_IMPACT_MATERIAL_TILE, 1.0, &s);
	gdouble            f;
	gdouble            best = 0.0;
	gdouble            note = 0.0;

	/* Rayleigh's ring: n = 2, h = 0.35 mm, R = 4.625 mm, c = 3430 m/s */
	lrg_impact_init (&nine, LRG_IMPACT_BODY_CASING, LRG_IMPACT_MATERIAL_BRASS, LRG_IMPACT_MATERIAL_TILE);
	f = lrg_impact_get_ring_frequency (&nine);
	g_assert_cmpfloat_with_epsilon (f, 6.0 / sqrt (5.0) * 0.35e-3 / (sqrt (12.0) * 4.625e-3 * 4.625e-3) * 3430.0 / (2.0 * G_PI), 0.01 * f);

	/* the tail rings there: late in the sound that is the strongest note */
	{
		gdouble hz;

		for (hz = 0.8 * f; hz < 1.3 * f; hz *= 1.002)
		{
			gdouble e = at_frequency (tile + 1500, n - 1500, hz);

			if (e > best)
			{
				best = e;
				note = hz;
			}
		}
	}
	g_test_message ("9 mm: %.0f Hz by the formula, %.0f Hz in the sound; tile %.1f dB peak at 1 m, wood %.1f, carpet %.1f",
	                f, note, db (peak_of (tile, n)), db (peak_of (wood, k)), db (peak_of (carpet, m)));
	g_assert_cmpfloat_with_epsilon (note, f, 0.06 * f);

	/* larger calibre, lower note */
	fat = nine;
	fat.size = 0.0119;
	fat.wall = 0.00033;
	g_assert_cmpfloat (lrg_impact_get_ring_frequency (&fat), <, 0.8 * f);

	/* carpet swallows it, and what is left is dull */
	g_assert_cmpfloat (db (loudest (tile, n, 20.0)), >, db (loudest (carpet, m, 20.0)) + 20.0);
	g_test_message ("brightness: tile %.0f Hz, wood %.0f Hz, carpet %.0f Hz", brightness (tile, n), brightness (wood, k),
	                brightness (carpet, m));
	g_assert_cmpfloat (brightness (carpet, m), <, 0.3 * brightness (tile, n));
	g_assert_cmpfloat (brightness (wood, k), <, brightness (tile, n));
	g_assert_cmpfloat (peak_of (slow, s), <, 0.4 * peak_of (tile, n));
}

static void
test_impact_materials (void)
{
	guint material;

	/* every pair makes a sound that ends */
	for (material = 0; material <= LRG_IMPACT_MATERIAL_LEAD; material++)
	{
		guint body;

		for (body = 0; body <= LRG_IMPACT_BODY_BULLET; body++)
		{
			LrgImpact          blow;
			guint              n;
			guint              i;
			g_autofree gfloat *p = NULL;

			lrg_impact_init (&blow, body, body == LRG_IMPACT_BODY_BULLET ? LRG_IMPACT_MATERIAL_LEAD : LRG_IMPACT_MATERIAL_BRICK, material);
			p = lrg_impact_synthesize (&blow, &n);
			for (i = 0; i < n; i++)
				g_assert_true (isfinite (p[i]));
			if (body == LRG_IMPACT_BODY_BULLET)
				g_test_message ("bullet into material %u: %.1f dB peak at 1 m", material, db (peak_of (p, n)));
			g_assert_cmpfloat (db (peak_of (p, n)), >, 20.0);
			g_assert_cmpfloat (db (peak_of (p, n)), <, 160.0);
			g_assert_cmpfloat (fabsf (p[n - 1]), <=, 1e-3 * peak_of (p, n));
		}
	}
	g_assert_cmpint (lrg_impact_material_from_name ("wood-floor"), ==, LRG_IMPACT_MATERIAL_WOOD_FLOOR);
	g_assert_cmpint (lrg_impact_material_from_name ("Oak plank"), ==, LRG_IMPACT_MATERIAL_WOOD);
	g_assert_cmpint (lrg_impact_material_from_name ("gypsum-board"), ==, LRG_IMPACT_MATERIAL_GYPSUM);
	g_assert_cmpint (lrg_impact_material_from_name ("concrete-block"), ==, LRG_IMPACT_MATERIAL_CONCRETE);
	g_assert_cmpint (lrg_impact_material_from_name (NULL), ==, LRG_IMPACT_MATERIAL_CONCRETE);
}

static void
test_impact_ricochet (void)
{
	LrgImpact          blow;
	g_autoptr(LrgImpact) copy = NULL;
	guint              n;
	g_autofree gfloat *p = NULL;

	lrg_impact_init (&blow, LRG_IMPACT_BODY_BULLET, LRG_IMPACT_MATERIAL_LEAD, LRG_IMPACT_MATERIAL_CONCRETE);
	g_assert_true (lrg_impact_can_ricochet (&blow, 0.2));
	g_assert_false (lrg_impact_can_ricochet (&blow, 1.2));
	blow.surface = LRG_IMPACT_MATERIAL_CARPET;
	g_assert_false (lrg_impact_can_ricochet (&blow, 0.1));
	copy = lrg_impact_copy (&blow);
	p = lrg_impact_make_ricochet (copy, 250.0, &n);
	g_test_message ("ricochet: %.1f dB peak 1 m from the bullet", db (peak_of (p, n)));
	/* it slows down, so its whine falls */
	g_assert_cmpfloat (brightness (p, 4800), >, brightness (p + n - 9600, 4800));
}

/* ==========================================================================
 * Blast waves
 * ========================================================================== */

static void
test_blast_table (void)
{
	/* Swisdak (1994), the table of his report for 10 t on the ground: scaled
	 * distance; arrival, duration in ms/kg^(1/3); incident, reflected in kPa;
	 * impulses in kPa ms/kg^(1/3) */
	static const gdouble rows[][7] = {
		{ 0.5, 0.143, 4888.0, 39422.0, 0.281, 166.2, 2371.0 },
		{ 1.0, 0.467, 1354.0, 8152.0, 1.72, 236.3, 884.7 },
		{ 2.0, 1.693, 283.7, 1058.0, 2.053, 134.6, 363.8 },
		{ 5.0, 8.242, 43.23, 100.9, 3.793, 59.31, 125.6 },
		{ 10.0, 21.66, 14.89, 31.54, 4.779, 31.04, 59.33 },
		{ 20.0, 49.93, 6.102, 12.44, 5.94, 15.89, 28.67 },
		{ 40.0, 107.8, 2.375, 4.775, 7.162, 7.885, 13.85 }
	};
	const gdouble mass = 10000.0;
	const gdouble w = cbrt (mass);
	gdouble       worst = 0.0;
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		LrgBlastWave wave;
		gdouble      sum = 0.0;
		guint        k;

		g_assert_true (lrg_blast_wave_init (&wave, mass, rows[i][0] * w, LRG_BLAST_BURST_GROUND));
#define NEAR(got, column) G_STMT_START { \
		gdouble off = fabs ((got) / rows[i][column] - 1.0); \
		worst = MAX (worst, off); \
		g_assert_cmpfloat (off, <, 0.005); } G_STMT_END
		NEAR (wave.arrival * 1e3 / w, 1);
		NEAR (wave.peak * 1e-3, 2);
		NEAR (wave.reflected * 1e-3, 3);
		NEAR (wave.duration * 1e3 / w, 4);
		NEAR (wave.impulse / w, 5);
		NEAR (wave.reflected_impulse / w, 6);
#undef NEAR
		/* the curve has the impulse it says */
		for (k = 0; k < 10000; k++)
			sum += lrg_blast_wave_get_pressure (&wave, (k + 0.5) * wave.duration / 10000.0) * wave.duration / 10000.0;
		g_assert_cmpfloat_with_epsilon (sum / wave.impulse, 1.0, 0.002);
	}
	g_test_message ("worst difference from the table: %.2f %%", worst * 100.0);
}

static void
test_blast_shape (void)
{
	LrgBlastWave wave;
	LrgBlastWave ground;
	LrgBlastWave far_off;
	gdouble      slope;

	/* Rankine and Hugoniot against Swisdak's front speeds: 361 m/s at Z = 10,
	 * 1196 m/s at Z = 1 (within 3 %: he has another day's air) */
	g_assert_true (lrg_blast_wave_init (&wave, 1.0, 10.0, LRG_BLAST_BURST_GROUND));
	g_assert_cmpfloat_with_epsilon (wave.speed, 361.0, 4.0);
	g_assert_true (lrg_blast_wave_init (&wave, 1.0, 1.0, LRG_BLAST_BURST_GROUND));
	g_assert_cmpfloat_with_epsilon (wave.speed, 1196.0, 36.0);

	/* a charge in the air against MCEER-14-0006 (AUTODYN, spherical), table
	 * 4-2 at Z = 5: log10 P from its polynomial = 24.8 kPa.  The 1.8 rule and
	 * another set of data: within 20 % */
	{
		static const gdouble c[] = { 3.266397, -1.505, -0.7112, -0.02506, 1.842, -1.865, 0.742, -0.114, 0.002556 };
		gdouble              u = 0.165 + 1.339 * log10 (5.0);
		gdouble              y = 0.0;
		gint                 i;

		for (i = 8; i >= 0; i--)
			y = y * u + c[i];
		g_assert_true (lrg_blast_wave_init (&wave, 1.0, 5.0, LRG_BLAST_BURST_AIR));
		(void) lrg_blast_wave_init (&ground, 1.0, 5.0, LRG_BLAST_BURST_GROUND);
		g_test_message ("in the air at 5 m/kg^1/3: %.1f kPa, MCEER %.1f", wave.peak * 1e-3, pow (10.0, y));
		g_assert_cmpfloat (wave.peak, <, ground.peak);
		g_assert_cmpfloat_with_epsilon (wave.peak * 1e-3 / pow (10.0, y), 1.0, 0.2);
	}

	/* far off */
	g_assert_false (lrg_blast_wave_init (&far_off, 0.001, 100.0, LRG_BLAST_BURST_GROUND));
	(void) lrg_blast_wave_init (&wave, 0.001, 50.0, LRG_BLAST_BURST_GROUND);
	slope = log (far_off.peak / wave.peak) / log (2.0);
	g_assert_cmpfloat_with_epsilon (slope, -1.4066, 0.01);
	g_assert_false (lrg_blast_wave_init (&wave, 1.0, 0.1, LRG_BLAST_BURST_GROUND));
	g_assert_true (isfinite (wave.peak) && wave.peak > 17.0e6);
	g_assert_cmpfloat_with_epsilon (lrg_blast_get_equivalence ("c4"), 1.37, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_blast_get_equivalence ("custard"), 1.0, 1e-9);
}

static void
test_blast_push (void)
{
	LrgBlastWave wave;
	gdouble      wall;
	gdouble      block;
	gdouble      small;

	(void) lrg_blast_wave_init (&wave, 1.0, 3.0, LRG_BLAST_BURST_GROUND);
	wall = lrg_blast_wave_get_impulse_on (&wave, 1.0, 1.0, 0.1, TRUE);
	block = lrg_blast_wave_get_impulse_on (&wave, 1.0, 1.0, 1.0, FALSE);
	small = lrg_blast_wave_get_impulse_on (&wave, 0.1, 0.1, 0.1, FALSE);
	/* a square metre of wall gets the reflected impulse of the table: 224.3 */
	g_assert_cmpfloat_with_epsilon (wall, 224.3, 1.2);
	g_assert_cmpfloat (block, <, wall);
	/* pressure gets round small things quickly: less for each area */
	g_assert_cmpfloat (small / 0.01, <, block);
	g_assert_cmpfloat (small, >, 0.0);
	g_test_message ("1 kg at 3 m: %.0f N s on a square metre of wall, %.0f on a block of 1 m, %.2f on one of 10 cm", wall, block, small);
}

static void
test_blast_windows (void)
{
	guint                 n;
	guint                 i;
	const LrgBlastEffect *effects = lrg_blast_list_effects (&n);
	gdouble               last = 0.0;
	gdouble               psi;

	/* DDESB TP 20 for 0.98 m2: all break at 0.36 psi, by its formula half at
	 * 0.2 psi; Clancey's 0.15 psi "typical pressure for glass failure" */
	g_assert_cmpfloat_with_epsilon (lrg_blast_get_window_probability (0.36 * 6894.757, 0.98), 1.0, 0.01);
	g_assert_cmpfloat_with_epsilon (lrg_blast_get_window_probability (0.20 * 6894.757, 0.98), 0.51, 0.02);
	g_assert_cmpfloat (lrg_blast_get_window_probability (0.02 * 6894.757, 0.98), <, 0.001);
	for (psi = 0.02; psi < 1.0; psi *= 1.1)
	{
		gdouble p = lrg_blast_get_window_probability (psi * 6894.757, 0.98);

		g_assert_cmpfloat (p, >=, last - 0.002);
		last = p;
	}
	g_assert_cmpfloat (lrg_blast_get_window_probability (1500.0, 0.37), <, lrg_blast_get_window_probability (1500.0, 0.98));
	for (last = 0.0, i = 0; i < n; i++)
	{
		g_assert_cmpfloat (effects[i].peak, >, last);
		last = effects[i].peak;
		g_assert_cmpfloat (lrg_blast_get_effect_pressure (effects[i].name), ==, last);
	}
	g_assert_cmpfloat_with_epsilon (lrg_blast_get_effect_pressure ("eardrum-1"), 16547.0, 10.0);
}

/* two rooms of 6 x 3 x 6 m with a door of 1 x 2 m between them */
static LrgAirSnapshot *
two_rooms (void)
{
	const gfloat              min[3] = { -1.0f, -1.0f, -1.0f };
	const gfloat              size[3] = { 16.0f, 6.0f, 8.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirMaterial) hard = lrg_air_material_new_preset ("concrete");
	guint                     material = lrg_air_grid_add_material (grid, hard);
	static const gfloat       boxes[][6] = {
		{ -0.5f, -0.5f, -0.5f, 13.0f, 0.0f, 6.5f }, { -0.5f, 3.0f, -0.5f, 13.0f, 3.5f, 6.5f },
		{ -0.5f, 0.0f, -0.5f, 0.0f, 3.0f, 6.5f }, { 12.5f, 0.0f, -0.5f, 13.0f, 3.0f, 6.5f },
		{ 0.0f, 0.0f, -0.5f, 12.5f, 3.0f, 0.0f }, { 0.0f, 0.0f, 6.0f, 12.5f, 3.0f, 6.5f },
		{ 6.0f, 0.0f, 0.0f, 6.5f, 3.0f, 4.0f }, { 6.0f, 0.0f, 5.0f, 6.5f, 3.0f, 6.0f }, { 6.0f, 2.0f, 4.0f, 6.5f, 3.0f, 5.0f }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (boxes); i++)
	{
		gfloat half[3];
		gfloat matrix[16];
		guint  k;

		lrg_math3d_identity (matrix);
		for (k = 0; k < 3; k++)
		{
			half[k] = 0.5f * (boxes[i][k + 3] - boxes[i][k]);
			matrix[12 + k] = 0.5f * (boxes[i][k + 3] + boxes[i][k]);
		}
		(void) lrg_air_grid_add_box (grid, half, matrix, material);
	}
	lrg_air_grid_update (grid);
	return lrg_air_grid_ref_snapshot (grid);
}

static void
test_blast_rooms (void)
{
	g_autoptr(LrgAirSnapshot) snapshot = two_rooms ();
	g_autoptr(LrgBlastField)  inside = lrg_blast_field_new (snapshot);
	g_autoptr(LrgBlastField)  open = lrg_blast_field_new (NULL);
	const gfloat              charge[3] = { 2.0f, 1.0f, 1.5f };
	const gfloat              same[3] = { 4.5f, 1.2f, 1.5f };
	const gfloat              next_door[3] = { 11.0f, 1.2f, 1.5f };
	g_autoptr(GPtrArray)      here = NULL;
	g_autoptr(GPtrArray)      free_here = NULL;
	g_autoptr(GPtrArray)      there = NULL;
	g_autoptr(GPtrArray)      free_there = NULL;
	const LrgBlastWave       *w;
	const LrgBlastWave       *f;
	gdouble                   stays;

	lrg_blast_field_add_charge (inside, charge, 0.1, LRG_BLAST_BURST_AIR, 0.0);
	lrg_blast_field_add_charge (open, charge, 0.1, LRG_BLAST_BURST_AIR, 0.0);
	here = lrg_blast_field_get_waves (inside, same);
	free_here = lrg_blast_field_get_waves (open, same);
	there = lrg_blast_field_get_waves (inside, next_door);
	free_there = lrg_blast_field_get_waves (open, next_door);

	/* in sight: the same first wave, then floor, ceiling and walls */
	g_assert_cmpuint (free_here->len, ==, 1);
	g_assert_cmpuint (here->len, >=, 5);
	w = g_ptr_array_index (here, 0);
	f = g_ptr_array_index (free_here, 0);
	g_assert_cmpfloat_with_epsilon (w->peak / f->peak, 1.0, 1e-6);
	/* the floor's mirror: 1 m below it, sqrt (2.5^2 + 2.2^2) m away */
	{
		gboolean found = FALSE;
		guint    i;

		for (i = 0; i < here->len; i++)
			found |= fabs (((LrgBlastWave *) g_ptr_array_index (here, i))->distance - sqrt (2.5 * 2.5 + 2.2 * 2.2)) < 0.05;
		g_assert_true (found);
	}

	/* through the door: longer, later, weaker than through no wall */
	g_assert_cmpuint (there->len, >=, 1);
	w = g_ptr_array_index (there, 0);
	f = g_ptr_array_index (free_there, 0);
	g_test_message ("next door: %.2f kPa after %.1f m, without walls %.2f kPa after %.1f m", w->peak * 1e-3, w->distance,
	                f->peak * 1e-3, f->distance);
	g_assert_cmpfloat (w->distance, >, f->distance);
	g_assert_cmpfloat (w->arrival, >, f->arrival);
	g_assert_cmpfloat (w->peak, <, 0.5 * f->peak);
	/* p0 sqrt (A / 2 pi) / r by hand: door in the middle at (6.25, 1, 4.5) */
	{
		LrgBlastWave door;
		gdouble      expected;

		(void) lrg_blast_wave_init (&door, 0.1, sqrt (4.25 * 4.25 + 3.0 * 3.0), LRG_BLAST_BURST_AIR);
		expected = door.peak * sqrt (2.0 / (2.0 * G_PI)) / sqrt (4.75 * 4.75 + 3.0 * 3.0 + 0.04);
		g_assert_cmpfloat_with_epsilon (w->peak / expected, 1.0, 0.12);
	}

	/* Weibull (1968): 2.25 MPa (0.1 / 108)^0.72 = 14.8 kPa */
	stays = lrg_blast_field_get_room_pressure (inside, same);
	g_test_message ("the room keeps %.1f kPa", stays * 1e-3);
	g_assert_cmpfloat_with_epsilon (stays, 2.25e6 * pow (0.1 / 108.0, 0.72), 700.0);
	g_assert_cmpfloat (lrg_blast_field_get_room_pressure (inside, next_door), ==, 0.0);
	g_assert_cmpfloat (lrg_blast_field_get_pressure (inside, same, 0.05), >, lrg_blast_field_get_pressure (open, same, 0.05));
	g_assert_cmpfloat (fabs (lrg_blast_field_get_pressure (inside, same, 5.0)), <, 1.0);
}

static void
test_blast_several (void)
{
	g_autoptr(LrgBlastField) field = lrg_blast_field_new (NULL);
	const gfloat             left[3] = { -10.0f, 0.0f, 0.0f };
	const gfloat             right[3] = { 10.0f, 0.0f, 0.0f };
	const gfloat             middle[3] = { 0.0f, 0.0f, 0.0f };
	LrgBlastWave             one;
	g_autoptr(GPtrArray)     waves = NULL;
	g_autoptr(GPtrArray)     sounds = NULL;
	guint                    n;
	const gfloat            *p;

	lrg_blast_field_add_charge (field, left, 1.0, LRG_BLAST_BURST_GROUND, 0.0);
	lrg_blast_field_add_charge (field, right, 1.0, LRG_BLAST_BURST_GROUND, 0.1);
	waves = lrg_blast_field_get_waves (field, middle);
	(void) lrg_blast_wave_init (&one, 1.0, 10.0, LRG_BLAST_BURST_GROUND);
	g_assert_cmpuint (waves->len, ==, 2);
	g_assert_cmpfloat_with_epsilon (((LrgBlastWave *) g_ptr_array_index (waves, 1))->arrival, one.arrival + 0.1, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_blast_field_get_pressure (field, middle, one.arrival + 1e-7), one.peak, 0.001 * one.peak);

	/* the sound has the pressure of the data where the listener is */
	sounds = lrg_blast_field_make_sounds (field, middle);
	g_assert_cmpuint (sounds->len, ==, 2);
	p = lrg_air_sound_get_samples (g_ptr_array_index (sounds, 0), &n);
	g_assert_cmpfloat_with_epsilon (peak_of (p, n) / 10.0 / one.peak, 1.0, 0.1);
	g_assert_cmpint (lrg_air_sound_get_kind (g_ptr_array_index (sounds, 0)), ==, LRG_AIR_SOUND_BLAST);
}

static void
test_blast_bodies (void)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgBlastField)    field = lrg_blast_field_new (NULL);
	g_autoptr(LrgPhysicsShape)  box = lrg_physics_shape_new_box (0.25f, 0.25f, 0.25f);
	const gfloat                near_by[3] = { 3.0f, 0.25f, 0.0f };
	const gfloat                far_off[3] = { 0.0f, 0.25f, 12.0f };
	const gfloat                charge[3] = { 0.0f, 0.25f, 0.0f };
	gfloat                      v[3];
	gfloat                      u[3];
	guint                       a;
	guint                       b;
	LrgBlastWave                wave;
	gdouble                     expected;

	g_assert_true (lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_DYNAMIC, 20.0f, near_by, NULL, &a, NULL));
	g_assert_true (lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_DYNAMIC, 20.0f, far_off, NULL, &b, NULL));
	lrg_blast_field_add_charge (field, charge, 1.0, LRG_BLAST_BURST_GROUND, 0.0);
	g_assert_cmpuint (lrg_blast_field_push_bodies (field, world), ==, 2);
	g_assert_true (lrg_dynamics_world_get_linear_velocity (world, a, v, NULL));
	g_assert_true (lrg_dynamics_world_get_linear_velocity (world, b, u, NULL));
	(void) lrg_blast_wave_init (&wave, 1.0, 3.0, LRG_BLAST_BURST_GROUND);
	expected = lrg_blast_wave_get_impulse_on (&wave, 0.5, 0.5, 0.5, FALSE) / 20.0;
	g_test_message ("1 kg at 3 m throws a 20 kg box at %.2f m/s", v[0]);
	g_assert_cmpfloat_with_epsilon (v[0], expected, 0.05 * expected);
	g_assert_cmpfloat (fabsf (v[1]) + fabsf (v[2]), <, 0.01f * v[0]);
	g_assert_cmpfloat (u[2], >, 0.0f);
	g_assert_cmpfloat (u[2], <, 0.5f * v[0]);
}

/* ==========================================================================
 * Carrying sound over open ground
 * ========================================================================== */

static void
test_field_decay (void)
{
	g_autoptr(LrgAirFreeField) field = lrg_air_free_field_new ();
	const gfloat               here[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                     tone[4800];
	guint                      i;
	/* ISO 9613-1, table 1, 20 degrees, 50 %: dB in a kilometre */
	static const struct { gdouble hz; gdouble loss; } iso[] = { { 1000.0, 4.66 }, { 4000.0, 29.4 }, { 8000.0, 104.0 } };

	for (i = 0; i < G_N_ELEMENTS (iso); i++)
	{
		gdouble got[2];
		guint   k;

		for (k = 0; k < G_N_ELEMENTS (tone); k++)
			tone[k] = (gfloat) (sin (2.0 * G_PI * iso[i].hz * k / RATE) * sin (G_PI * k / 4800.0));
		for (k = 0; k < 2; k++)
		{
			g_autoptr(LrgAirSound) sound = lrg_air_sound_new (LRG_AIR_SOUND_OTHER, tone, G_N_ELEMENTS (tone), here, 0.0);
			gfloat                 ear[3] = { k == 0 ? 1.0f : 200.0f, 0.0f, 0.0f };
			g_autofree gfloat     *p = NULL;
			gdouble                delay;
			guint                  n;

			lrg_air_free_field_set_listener (field, ear);
			p = lrg_air_free_field_receive (field, sound, &delay, &n);
			g_assert_cmpfloat_with_epsilon (delay, ear[0] / 343.2, 1e-6);
			got[k] = db (at_frequency (p, n, iso[i].hz));
		}
		g_test_message ("%.0f Hz: air takes %.2f dB in 199 m, ISO 9613-1 %.2f", iso[i].hz, got[0] - got[1] - 20.0 * log10 (200.0),
		                iso[i].loss * 0.199);
		g_assert_cmpfloat_with_epsilon (got[0] - got[1] - 20.0 * log10 (200.0), iso[i].loss * 0.199, 0.05 * iso[i].loss * 0.199 + 0.05);
	}
}

static void
test_field_blocks (void)
{
	/* the same in blocks of any size, and nothing lost of a burst */
	g_autoptr(LrgAirFreeField) one = lrg_air_free_field_new ();
	g_autoptr(LrgAirFreeField) two = lrg_air_free_field_new ();
	g_autoptr(LrgAirMaterial)  grass = lrg_air_material_new_preset ("grass");
	g_autoptr(LrgShotProfile)  gun = lrg_shot_profile_new_preset ("rifle-556");
	const gfloat               muzzle[3] = { 0.0f, 1.5f, 0.0f };
	const gfloat               ahead[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat               ear[3] = { 3.0f, 1.6f, 10.0f };
	const guint                n = 2 * RATE;
	g_autofree gfloat         *a = g_new0 (gfloat, n);
	g_autofree gfloat         *b = g_new0 (gfloat, n);
	guint                      shot;
	guint                      i;
	guint                      cracks = 0;

	lrg_air_free_field_set_listener (one, ear);
	lrg_air_free_field_set_listener (two, ear);
	lrg_air_free_field_set_ground (one, 0.0f, grass);
	lrg_air_free_field_set_ground (two, 0.0f, grass);
	for (shot = 0; shot < 12; shot++)
	{
		g_autoptr(GPtrArray) sounds = lrg_shot_profile_make_sounds (gun, muzzle, ahead, 100.0, ear, 0.02 + shot * 0.08, shot);
		guint                s;

		for (s = 0; s < sounds->len; s++)
		{
			cracks += lrg_air_sound_get_kind (g_ptr_array_index (sounds, s)) == LRG_AIR_SOUND_CRACK;
			g_assert_true (lrg_air_free_field_play (one, g_ptr_array_index (sounds, s)));
			g_assert_true (lrg_air_free_field_play (two, g_ptr_array_index (sounds, s)));
		}
	}
	g_assert_cmpuint (cracks, ==, 12);
	lrg_audio_effect_process (LRG_AUDIO_EFFECT (one), a, n, 1, RATE);
	for (i = 0; i < n;)
	{
		guint k = MIN (1 + (i * 7) % 511, n - i);

		lrg_audio_effect_process (LRG_AUDIO_EFFECT (two), b + i, k, 1, RATE);
		i += k;
	}
	for (i = 0; i < n; i++)
		g_assert_cmpfloat_with_epsilon (a[i], b[i], 1e-3f);
	for (shot = 0; shot < 12; shot++)
		g_assert_cmpfloat (peak_of (a + (guint) ((0.02 + shot * 0.08 + 0.02) * RATE), (guint) (0.03 * RATE)), >, 500.0);
	g_assert_cmpfloat_with_epsilon (lrg_air_free_field_get_time (one), 2.0, 0.001);
	lrg_audio_effect_reset (LRG_AUDIO_EFFECT (one));
	g_assert_cmpfloat (lrg_air_free_field_get_time (one), ==, 0.0);
}

/* ==========================================================================
 * Microphones
 * ========================================================================== */

/* shot @metres to the side of a pistol, casings on tile 1 m away after it */
static gfloat *
scene (gdouble  metres,
       gboolean shot,
       gboolean casing,
       guint   *out_n)
{
	g_autoptr(LrgAirFreeField) field = lrg_air_free_field_new ();
	g_autoptr(LrgShotProfile)  gun = lrg_shot_profile_new ();
	g_autoptr(LrgAirMaterial)  ground = lrg_air_material_new_preset ("concrete");
	const gfloat               muzzle[3] = { 0.0f, 1.5f, 0.0f };
	const gfloat               ahead[3] = { 0.0f, 0.0f, 1.0f };
	gfloat                     ear[3] = { 0.0f, 1.4f, 0.0f };
	const guint                n = 4 * RATE;
	gfloat                    *p = g_new0 (gfloat, n);

	ear[0] = (gfloat) metres;
	lrg_air_free_field_set_listener (field, ear);
	lrg_air_free_field_set_ground (field, 0.0f, ground);
	if (shot)
	{
		g_autoptr(GPtrArray) sounds = lrg_shot_profile_make_sounds (gun, muzzle, ahead, 100.0, ear, 1.0, 1);
		guint                s;

		for (s = 0; s < sounds->len; s++)
			g_assert_true (lrg_air_free_field_play (field, g_ptr_array_index (sounds, s)));
	}
	if (casing)
	{
		const gfloat           floor_at[3] = { ear[0] + 1.0f, 0.01f, 0.0f };
		guint                  m;
		g_autofree gfloat     *ting = casing_on (LRG_IMPACT_MATERIAL_TILE, 5.0, &m);
		g_autoptr(LrgAirSound) sound = lrg_air_sound_new (LRG_AIR_SOUND_CONTACT, ting, m, floor_at, 3.0);

		g_assert_true (lrg_air_free_field_play (field, sound));
	}
	lrg_audio_effect_process (LRG_AUDIO_EFFECT (field), p, n, 1, RATE);
	*out_n = n;
	return p;
}

static void
test_microphone_measuring (void)
{
	g_autoptr(LrgAirMicrophone) mic = lrg_air_microphone_new (LRG_AIR_MICROPHONE_MEASURING);
	guint                       n;
	g_autofree gfloat          *p = scene (10.0, TRUE, FALSE, &n);
	g_autofree gfloat          *q = g_memdup2 (p, sizeof (gfloat) * n);
	gdouble                     full = lrg_air_microphone_get_full_scale (mic);

	g_assert_cmpfloat_with_epsilon (db (full), 180.0, 0.01);
	lrg_audio_effect_process (LRG_AUDIO_EFFECT (mic), q, n, 1, RATE);
	g_assert_cmpfloat_with_epsilon (db (peak_of (q, n) * full), db (peak_of (p, n)), 0.3);
	g_assert_cmpfloat (lrg_air_microphone_get_latency (mic), ==, 0.0);
}

static void
test_microphone_overload (void)
{
	/* 10 % distortion at the level the property says (IEC 61094-4 and MEMS
	 * data sheets: the overload point) */
	g_autoptr(LrgAirMicrophone) mic = lrg_air_microphone_new (LRG_AIR_MICROPHONE_BODY_CAMERA);
	g_autofree gfloat          *p = g_new (gfloat, RATE);
	gdouble                     first;
	gdouble                     rest = 0.0;
	guint                       i;

	g_object_set (mic, "max-gain", 0.0f, "cover", 0.0f, "noise", -20.0f, "high-cut", 90000.0f, "full-scale", 150.0f, NULL);
	for (i = 0; i < RATE; i++)
		p[i] = (gfloat) (20e-6 * pow (10.0, 135.0 / 20.0) * G_SQRT2 * sin (2.0 * G_PI * 1000.0 * i / RATE));
	lrg_audio_effect_process (LRG_AUDIO_EFFECT (mic), p, RATE, 1, RATE);
	first = at_frequency (p + RATE / 2, RATE / 2, 1000.0);
	for (i = 2; i < 12; i++)
		rest += pow (at_frequency (p + RATE / 2, RATE / 2, 1000.0 * i), 2.0);
	g_test_message ("distortion at 135 dB: %.1f %%", 100.0 * sqrt (rest) / first);
	g_assert_cmpfloat_with_epsilon (sqrt (rest) / first, 0.10, 0.015);
}

static void
test_microphone_distance (void)
{
	/* near shots slam, far ones are clearly quieter: what the listener asked
	 * for, at one gain for all */
	static const gdouble metres[] = { 1.0, 10.0, 100.0 };
	gdouble              level[3];
	guint                i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgAirMicrophone) mic = lrg_air_microphone_new (LRG_AIR_MICROPHONE_BODY_CAMERA);
		guint                       n;
		g_autofree gfloat          *p = scene (metres[i], TRUE, FALSE, &n);

		lrg_audio_effect_process (LRG_AUDIO_EFFECT (mic), p, n, 1, RATE);
		level[i] = 20.0 * log10 (loudest (p, n, 50.0));
		g_test_message ("body camera, %.0f m: %.1f dB of full scale over 50 ms, peak %.2f", metres[i], level[i], peak_of (p, n));
		g_assert_cmpfloat (peak_of (p, n), <=, 1.0);
	}
	g_assert_cmpfloat (level[0], >, level[1] + 3.0);
	g_assert_cmpfloat (level[1], >, level[2] + 6.0);
}

static void
test_microphone_recovers (void)
{
	/* a casing 1 m away, 2 s after a shot 1 m away: some 70 dB apart in the
	 * air.  The recorder has turned itself up again by then. */
	g_autoptr(LrgAirMicrophone) mic = lrg_air_microphone_new (LRG_AIR_MICROPHONE_BODY_CAMERA);
	guint                       n;
	g_autofree gfloat          *p = scene (1.0, TRUE, TRUE, &n);
	const guint                 at = (guint) (3.0 * RATE);
	const guint                 lead = (guint) (0.5 * RATE);
	gdouble                     air = db (peak_of (p, at)) - db (peak_of (p + at, n - at));
	gdouble                     taped;
	gdouble                     floor_level;
	gdouble                     gain;
	guint                       i;

	for (i = 0; i < n; i += 480)
	{
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (mic), p + i, 480, 1, RATE);
		gain = lrg_air_microphone_get_gain (mic);
		if (i == (guint) (1.02 * RATE) / 480 * 480)
			g_assert_cmpfloat (gain, <, 1.0);                       /* right after the shot */
		if (i == (guint) (2.9 * RATE) / 480 * 480)
			g_assert_cmpfloat (gain, >, 25.0);                      /* two seconds on */
	}
	taped = 20.0 * log10 (peak_of (p, at) / peak_of (p + at, n - at));
	floor_level = 20.0 * log10 (peak_of (p + at, n - at) / peak_of (p + at - lead, lead / 2));
	g_test_message ("casing under the shot: %.0f dB in the air, %.0f dB on the recording, %.0f dB over its noise", air, taped, floor_level);
	g_assert_cmpfloat (taped, <, air - 40.0);
	g_assert_cmpfloat (taped, <, 30.0);
	g_assert_cmpfloat (floor_level, >, 15.0);
}

static void
test_microphone_wind (void)
{
	gdouble level[3];
	guint   i;

	/* four times the pressure for twice the wind: 12 dB (it is a dynamic
	 * pressure) */
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgAirMicrophone) mic = lrg_air_microphone_new (LRG_AIR_MICROPHONE_MEASURING);
		g_autofree gfloat          *p = g_new0 (gfloat, 8 * RATE);

		g_object_set (mic, "wind", i == 0 ? 0.0f : i == 1 ? 5.0f : 10.0f, NULL);
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (mic), p, 8 * RATE, 1, RATE);
		level[i] = db (loudest (p + RATE, 7 * RATE, 6000.0) * lrg_air_microphone_get_full_scale (mic));
	}
	g_test_message ("bare microphone: %.0f dB still, %.0f dB at 5 m/s, %.0f dB at 10 m/s", level[0], level[1], level[2]);
	g_assert_cmpfloat_with_epsilon (level[0], 40.0, 2.0);
	g_assert_cmpfloat (level[2] - level[1], >, 9.0);
	g_assert_cmpfloat (level[2] - level[1], <, 16.0);
}

static void
test_microphone_shadow (void)
{
	g_autoptr(LrgAirMicrophone) front = lrg_air_microphone_new (LRG_AIR_MICROPHONE_BODY_CAMERA);
	g_autoptr(LrgAirMicrophone) back = lrg_air_microphone_new (LRG_AIR_MICROPHONE_BODY_CAMERA);
	g_autofree gfloat          *p = g_new0 (gfloat, 4096);
	g_autofree gfloat          *q = g_new0 (gfloat, 4096);

	p[100] = q[100] = 1.0f;
	g_object_set (front, "max-gain", 0.0f, "noise", -20.0f, NULL);
	g_object_set (back, "max-gain", 0.0f, "noise", -20.0f, "facing", 1.0f, NULL);
	lrg_audio_effect_reset (LRG_AUDIO_EFFECT (front));
	lrg_audio_effect_reset (LRG_AUDIO_EFFECT (back));
	lrg_audio_effect_process (LRG_AUDIO_EFFECT (front), p, 4096, 1, RATE);
	lrg_audio_effect_process (LRG_AUDIO_EFFECT (back), q, 4096, 1, RATE);
	g_assert_cmpfloat_with_epsilon (20.0 * log10 (at_frequency (p, 4096, 200.0) / at_frequency (q, 4096, 200.0)), 0.5, 1.0);
	g_assert_cmpfloat_with_epsilon (20.0 * log10 (at_frequency (p, 4096, 6000.0) / at_frequency (q, 4096, 6000.0)), 12.0, 1.0);
}

static void
test_microphone_ear (void)
{
	g_autoptr(LrgAirMicrophone) ear = lrg_air_microphone_new (LRG_AIR_MICROPHONE_EAR);
	guint                       n;
	g_autofree gfloat          *p = scene (1.0, TRUE, FALSE, &n);
	g_autofree gfloat          *q = g_new0 (gfloat, 10 * RATE);
	gdouble                     shift;
	gdouble                     after;
	gdouble                     rings;

	lrg_audio_effect_process (LRG_AUDIO_EFFECT (ear), p, n, 1, RATE);
	shift = lrg_air_microphone_get_threshold_shift (ear);
	/* it rings in the silence */
	rings = db (loudest (p + 3 * RATE, RATE, 500.0) * lrg_air_microphone_get_full_scale (ear));
	g_test_message ("one shot at 1 m without protection: %.0f dB lost, rings with %.0f dB", shift, rings);
	g_assert_cmpfloat (shift, >, 5.0);
	g_assert_cmpfloat (shift, <, 60.0);
	g_assert_cmpfloat (rings, >, 25.0);
	/* an hour at 360 times the speed: less, but not gone; 16 hours: gone */
	g_object_set (ear, "recovery", 360.0f, NULL);
	lrg_audio_effect_process (LRG_AUDIO_EFFECT (ear), q, 10 * RATE, 1, RATE);
	after = lrg_air_microphone_get_threshold_shift (ear);
	g_assert_cmpfloat (after, <, 0.7 * shift);
	g_assert_cmpfloat (after, >, 0.2 * shift);
	g_object_set (ear, "recovery", 6000.0f, NULL);
	memset (q, 0, sizeof (gfloat) * 10 * RATE);
	lrg_audio_effect_process (LRG_AUDIO_EFFECT (ear), q, 10 * RATE, 1, RATE);
	g_assert_cmpfloat (lrg_air_microphone_get_threshold_shift (ear), <, 0.5);
	/* a shot 300 m off does no harm */
	{
		g_autoptr(LrgAirMicrophone) safe = lrg_air_microphone_new (LRG_AIR_MICROPHONE_EAR);
		g_autofree gfloat          *r = scene (300.0, TRUE, FALSE, &n);

		lrg_audio_effect_process (LRG_AUDIO_EFFECT (safe), r, n, 1, RATE);
		g_assert_cmpfloat (lrg_air_microphone_get_threshold_shift (safe), ==, 0.0);
	}
}

static void
test_microphone_robust (void)
{
	guint kind;

	for (kind = 0; kind <= LRG_AIR_MICROPHONE_EAR; kind++)
	{
		g_autoptr(LrgAirMicrophone) mic = lrg_air_microphone_new (kind);
		gfloat                      p[2 * 256];
		guint                       i;
		guint                       k;

		g_assert_cmpint (lrg_air_microphone_get_kind (mic), ==, kind);
		for (k = 0; k < 200; k++)
		{
			for (i = 0; i < G_N_ELEMENTS (p); i++)
				p[i] = k == 3 ? NAN : k == 7 ? INFINITY : k == 11 ? 1e9f : 0.0f;
			lrg_audio_effect_process (LRG_AUDIO_EFFECT (mic), p, 256, 2, k % 50 < 25 ? 44100 : 96000);
			for (i = 0; i < G_N_ELEMENTS (p); i++)
				g_assert_true (isfinite (p[i]) && fabsf (p[i]) <= 1.0f);
		}
	}
}

static void
test_profile_file (void)
{
	g_autofree gchar         *path = g_build_filename (g_get_tmp_dir (), "lrg-shot-profile-test.yaml", NULL);
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgShotProfile) gun = NULL;
	g_autoptr(LrgShotProfile) none = NULL;
	const gchar *const       *names;

	g_assert_true (g_file_set_contents (path, "type: shot-profile\npreset: rifle-308\nbullet-speed: 750\n", -1, NULL));
	gun = lrg_shot_profile_new_from_file (path, &error);
	(void) g_unlink (path);
	g_assert_no_error (error);
	g_assert_nonnull (gun);
	g_assert_cmpfloat (lrg_shot_profile_get (gun, "bullet-speed"), ==, 750.0);
	g_assert_cmpfloat (lrg_shot_profile_get (gun, "blast"), ==, 4500.0);
	none = lrg_shot_profile_new_preset ("banana");
	g_assert_null (none);
	for (names = lrg_shot_profile_list_presets (); *names != NULL; names++)
	{
		g_autoptr(LrgShotProfile) one = lrg_shot_profile_new_preset (*names);

		g_assert_nonnull (one);
	}
}

static void
test_values (void)
{
	/* what is handed about survives copies and says what it was given */
	g_autoptr(LrgShotProfile)   gun = lrg_shot_profile_new_preset ("pistol-9mm");
	g_autoptr(LrgAirMicrophone) mic = lrg_air_microphone_new (LRG_AIR_MICROPHONE_MEASURING);
	const gfloat                one[2] = { 1.0f, -1.0f };
	const gfloat                at[3] = { 1.0f, 2.0f, 3.0f };
	const gfloat                up[3] = { 0.0f, 5.0f, 0.0f };
	const gfloat                above[3] = { 1.0f, 9.0f, 3.0f };
	const gfloat                beside[3] = { 7.0f, 2.0f, 3.0f };
	gfloat                      gains[LRG_AIR_SOUND_ANGLES * LRG_AIR_N_BANDS];
	gfloat                      got[LRG_AIR_N_BANDS];
	gfloat                      p[3];
	LrgAirSound                *sound = lrg_air_sound_new (LRG_AIR_SOUND_OTHER, one, 2, at, 4.5);
	LrgAirSound                *again = lrg_air_sound_ref (sound);
	LrgShotCrack                crack = { { 1.0f, 2.0f, 3.0f }, 0.1, 0.2, 3.0, 2.0, 1.5, 100.0, 1e-4 };
	LrgShotCrack               *crack_copy = lrg_shot_crack_copy (&crack);
	LrgBlastWave                wave;
	LrgBlastWave               *wave_copy;
	LrgImpact                   blow;
	LrgImpact                  *blow_copy;
	guint                       n;
	g_autofree gfloat          *action = lrg_shot_profile_make_action (gun, 1, &n);
	guint                       i;

	g_assert_false (lrg_air_sound_get_direction (sound, p));
	g_assert_cmpfloat (lrg_air_sound_get_gain (sound, 2.0f, 3), ==, 1.0f);
	for (i = 0; i < G_N_ELEMENTS (gains); i++)
		gains[i] = 1.0f - (gfloat) (i / LRG_AIR_N_BANDS) / 12.0f;
	lrg_air_sound_set_directivity (sound, up, gains);
	lrg_air_sound_unref (sound);
	lrg_air_sound_get_position (again, p);
	g_assert_cmpfloat (p[1], ==, 2.0f);
	g_assert_cmpfloat (lrg_air_sound_get_time (again), ==, 4.5);
	lrg_air_sound_get_gains_to (again, above, got);
	g_assert_cmpfloat_with_epsilon (got[2], 1.0f, 1e-4f);
	lrg_air_sound_get_gains_to (again, beside, got);
	g_assert_cmpfloat_with_epsilon (got[2], 0.5f, 1e-4f);
	lrg_air_sound_unref (again);

	g_assert_cmpfloat (crack_copy->peak, ==, 100.0);
	lrg_shot_crack_free (crack_copy);
	(void) lrg_blast_wave_init (&wave, 1.0, 5.0, LRG_BLAST_BURST_GROUND);
	wave_copy = lrg_blast_wave_copy (&wave);
	g_assert_cmpfloat (wave_copy->peak, ==, wave.peak);
	lrg_blast_wave_free (wave_copy);
	lrg_impact_init (&blow, LRG_IMPACT_BODY_SHARD, LRG_IMPACT_MATERIAL_GLASS, LRG_IMPACT_MATERIAL_TILE);
	blow_copy = lrg_impact_copy (&blow);
	g_assert_cmpfloat (blow_copy->mass, ==, blow.mass);
	lrg_impact_free (blow_copy);

	/* the slide stops, then closes, 45 ms after the shot */
	g_assert_nonnull (action);
	g_test_message ("slide: %.1f dB peak at 1 m", db (peak_of (action, n)));
	g_assert_cmpfloat (peak_of (action + (guint) (0.044 * RATE), n - (guint) (0.044 * RATE)), >, 0.1 * peak_of (action, n));
	g_assert_cmpfloat (peak_of (action, (guint) (0.01 * RATE)), <, 0.01 * peak_of (action, n));

	lrg_air_microphone_set_kind (mic, LRG_AIR_MICROPHONE_PHONE);
	g_assert_cmpint (lrg_air_microphone_get_kind (mic), ==, LRG_AIR_MICROPHONE_PHONE);
	g_assert_cmpfloat_with_epsilon (lrg_air_microphone_get_latency (mic), 0.006, 1e-6);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air/shot/muzzle-level", test_muzzle_level);
	g_test_add_func ("/air/shot/muzzle-duration", test_muzzle_duration);
	g_test_add_func ("/air/shot/muzzle-direction", test_muzzle_direction);
	g_test_add_func ("/air/shot/varies", test_muzzle_varies);
	g_test_add_func ("/air/shot/suppressor", test_suppressor);
	g_test_add_func ("/air/shot/crack-times", test_crack_times);
	g_test_add_func ("/air/shot/crack-shape", test_crack_shape);
	g_test_add_func ("/air/shot/file", test_profile_file);
	g_test_add_func ("/air/shot/values", test_values);
	g_test_add_func ("/air/impact/hertz", test_impact_hertz);
	g_test_add_func ("/air/impact/casings", test_impact_casings);
	g_test_add_func ("/air/impact/materials", test_impact_materials);
	g_test_add_func ("/air/impact/ricochet", test_impact_ricochet);
	g_test_add_func ("/air/blast/table", test_blast_table);
	g_test_add_func ("/air/blast/shape", test_blast_shape);
	g_test_add_func ("/air/blast/push", test_blast_push);
	g_test_add_func ("/air/blast/windows", test_blast_windows);
	g_test_add_func ("/air/blast/rooms", test_blast_rooms);
	g_test_add_func ("/air/blast/several", test_blast_several);
	g_test_add_func ("/air/blast/bodies", test_blast_bodies);
	g_test_add_func ("/air/field/decay", test_field_decay);
	g_test_add_func ("/air/field/blocks", test_field_blocks);
	g_test_add_func ("/air/microphone/measuring", test_microphone_measuring);
	g_test_add_func ("/air/microphone/overload", test_microphone_overload);
	g_test_add_func ("/air/microphone/distance", test_microphone_distance);
	g_test_add_func ("/air/microphone/recovers", test_microphone_recovers);
	g_test_add_func ("/air/microphone/wind", test_microphone_wind);
	g_test_add_func ("/air/microphone/shadow", test_microphone_shadow);
	g_test_add_func ("/air/microphone/ear", test_microphone_ear);
	g_test_add_func ("/air/microphone/robust", test_microphone_robust);
	return g_test_run ();
}
