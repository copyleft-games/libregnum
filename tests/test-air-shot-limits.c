/* test-air-shot-limits.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shots, blasts, contacts, microphones: broken and extreme input, objects
 * that go away in their own signals, clocks that begin anew, thousands of
 * contacts, bullets through things.  Each case runs in a child process with a
 * limit of time and memory: what is guarded against took gigabytes or never
 * came back.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <glib/gstdio.h>
#ifdef G_OS_UNIX
#include <sys/resource.h>
#endif

#define MAX_BYTES ((rlim_t) 1536 * 1024 * 1024)
/* for what hangs, not for what is slow beside other programs */
#define TIMEOUT   (900 * G_USEC_PER_SEC)
#define RATE      LRG_AIR_PULSE_RATE

typedef struct
{
	const gchar *path;
	void       (*run) (void);
} Case;

static void
run_case (gconstpointer data)
{
	const Case *self = data;

	if (!g_test_subprocess ())
	{
		/* memory nobody wrote to is 1.3e7 as a float: it is heard */
		(void) g_setenv ("MALLOC_PERTURB_", "180", TRUE);
		g_test_trap_subprocess (NULL, TIMEOUT, G_TEST_SUBPROCESS_INHERIT_STDERR);
		g_test_trap_assert_passed ();
		return;
	}
#if defined (G_OS_UNIX) && !defined (__SANITIZE_ADDRESS__) && !defined (__SANITIZE_THREAD__)
	{
		struct rlimit limit = { MAX_BYTES, MAX_BYTES };

		g_assert_cmpint (setrlimit (RLIMIT_DATA, &limit), ==, 0);
	}
#endif
	self->run ();
}

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static gdouble
energy_of (const gfloat *p,
           guint         n)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		g_assert_true (isfinite (p[i]));
		sum += (gdouble) p[i] * p[i];
	}
	return sum / RATE;
}

static gdouble
peak_of (const gfloat *p,
         guint         n)
{
	gdouble most = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		g_assert_true (isfinite (p[i]));
		most = MAX (most, fabs (p[i]));
	}
	return most;
}

static gdouble
energy_of_blow (const LrgImpact *blow)
{
	guint              n;
	g_autofree gfloat *p = lrg_impact_synthesize (blow, &n);

	return energy_of (p, n);
}

static LrgWorld3D *
make_level (const gchar *nodes)
{
	g_autofree gchar   *text = g_strconcat ("type: level\nname: limits\ndefault_view: 3d\nnodes:\n", nodes, NULL);
	g_autofree gchar   *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar   *path = g_build_filename (dir, "limits.rlevel", NULL);
	g_autoptr(GError)   error = NULL;
	g_autoptr(LrgLevel) level = NULL;
	LrgWorld3D         *world = lrg_world3d_new ();

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	(void) g_remove (path);
	(void) g_rmdir (dir);
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
}

static gpointer
find (LrgWorld3D  *world,
      const gchar *name,
      GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return lrg_entity3d_get_component (entity, type);
}

static void
count (gpointer  instance,
       gpointer  sound,
       guint    *n)
{
	(*n)++;
}

/* ==========================================================================
 * Impacts
 * ========================================================================== */

static void
test_impact_heavy (void)
{
	/* a mountain on a carpet: they touch for an hour, which was made sample
	 * by sample */
	LrgImpact          blow;
	guint              n;
	g_autofree gfloat *p = NULL;

	lrg_impact_init (&blow, LRG_IMPACT_BODY_BLOCK, LRG_IMPACT_MATERIAL_CONCRETE, LRG_IMPACT_MATERIAL_CARPET);
	blow.mass = 1e14;
	blow.size = 1.0;
	p = lrg_impact_synthesize (&blow, &n);
	g_assert_cmpuint (n, <=, 2 * RATE);
	(void) energy_of (p, n);
}

static void
test_impact_broken (void)
{
	static const gdouble values[] = { NAN, INFINITY, -INFINITY, 0.0, -1.0, 1e-300, 1e300 };
	guint                body;
	guint                surface;
	guint                v;
	guint                what;

	for (body = 0; body <= LRG_IMPACT_BODY_BULLET; body++)
		for (surface = 0; surface <= LRG_IMPACT_MATERIAL_LEAD; surface++)
			for (v = 0; v < G_N_ELEMENTS (values); v++)
				for (what = 0; what < 5; what++)
				{
					LrgImpact          blow;
					guint              n = 0;
					g_autofree gfloat *p = NULL;
					g_autofree gfloat *q = NULL;

					lrg_impact_init (&blow, body, LRG_IMPACT_MATERIAL_BRASS, surface);
					if (what == 0) blow.speed = values[v];
					if (what == 1) blow.length = values[v];
					if (what == 2) blow.wall = values[v];
					/* these two are refused when they are nothing */
					if (what == 3 && values[v] > 0.0) blow.mass = values[v];
					if (what == 4 && values[v] > 0.0) blow.size = values[v];
					p = lrg_impact_synthesize (&blow, &n);
					g_assert_nonnull (p);
					g_assert_cmpuint (n, <=, 2 * RATE);
					(void) energy_of (p, n);
					g_assert_true (isfinite (lrg_impact_get_contact_time (&blow)));
					g_assert_true (isfinite (lrg_impact_get_ring_frequency (&blow)));
					q = lrg_impact_make_ricochet (&blow, values[v], &n);
					(void) energy_of (q, n);
				}
}

/* The sound an ISO tapping machine makes of a floor, per blow, in joules:
 * hammers of 0.5 kg that fall 4 cm, ten a second, and the reference floor of
 * ISO 717-2 with this sum of its third octaves, normalised to 10 m2. */
static gdouble
of_reference (const gdouble *thirds)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < 16; i++)
		sum += pow (10.0, thirds[i] / 10.0);
	return 1e-12 * sum * 10.0 / 4.0 / 10.0;
}

static void
test_impact_floor (void)
{
	/* ISO 717-2, light reference floors 1 and 2, which have a ceiling below.
	 * One without is some 10 to 16 dB louder (ratings of 85 to 90 dB, not 72,
	 * are usual for bare joists).  Above it, where the hammer is, there is no
	 * ceiling: between the two. */
	static const gdouble light[] = { 78, 78, 78, 78, 78, 78, 76, 74, 72, 69, 66, 63, 60, 57, 54, 51 };
	LrgImpact            hammer;
	gdouble              sent;
	gdouble              share;

	lrg_impact_init (&hammer, LRG_IMPACT_BODY_BLOCK, LRG_IMPACT_MATERIAL_METAL, LRG_IMPACT_MATERIAL_WOOD_FLOOR);
	hammer.mass = 0.5;
	hammer.size = 0.03;
	hammer.speed = sqrt (2.0 * 9.81 * 0.04);
	/* half a sphere of 1 m */
	sent = 2.0 * G_PI * energy_of_blow (&hammer) / 413.0;
	share = 10.0 * log10 (sent / of_reference (light));
	g_test_message ("a blow of an ISO hammer on boards: %.2g J of sound, %.1f dB over the reference floor with a ceiling", sent, share);
	g_assert_cmpfloat (share, >, 0.0);
	g_assert_cmpfloat (share, <, 13.0);
}

static void
test_impact_crate (void)
{
	/* A crate of 4 kg is boards, no block: it gives way for milliseconds.
	 * What a clamped plate 0.0056 F a^2 / D and half a swing say. */
	LrgImpact crate;
	LrgImpact block;
	gdouble   d = 1.0e10 * pow (0.0095, 3.0) / (12.0 * 0.91);
	gdouble   half = G_PI * sqrt (4.0 * 0.0056 * 0.35 * 0.35 / d);
	guint     n;
	guint     m;

	lrg_impact_init (&crate, LRG_IMPACT_BODY_BLOCK, LRG_IMPACT_MATERIAL_WOOD, LRG_IMPACT_MATERIAL_WOOD_FLOOR);
	crate.mass = 4.0;
	crate.size = 0.35;
	crate.speed = 4.43;
	block = crate;
	crate.wall = 0.0095;
	g_assert_cmpfloat_with_epsilon (lrg_impact_get_contact_time (&crate), half, 0.02 * half);
	{
		g_autofree gfloat *p = lrg_impact_synthesize (&crate, &n);
		g_autofree gfloat *q = lrg_impact_synthesize (&block, &m);
		gdouble            loud = 20.0 * log10 (peak_of (p, n) / 20e-6);
		gdouble            solid = 20.0 * log10 (peak_of (q, m) / 20e-6);

		g_test_message ("a crate of 4 kg from 1 m on boards: %.1f dB peak at 1 m, a solid block %.1f", loud, solid);
		g_assert_cmpfloat (loud, <, solid - 6.0);
		/* no more than one part in twenty of what it had is sound */
		g_assert_cmpfloat (2.0 * G_PI * energy_of (p, n) / 413.0, <, 0.05 * 0.5 * 4.0 * 4.43 * 4.43);
	}
}

static void
test_impact_through (void)
{
	LrgImpact bullet;
	gdouble   v;

	/* US Army FM 23-35 (1940): .45 ball at 25 yards, 788 feet a second: 6 in
	 * of white pine, about 10 in of moist loam.  Pine is lighter and softer
	 * than the wood here: that stops it in less. */
	lrg_impact_init (&bullet, LRG_IMPACT_BODY_BULLET, LRG_IMPACT_MATERIAL_LEAD, LRG_IMPACT_MATERIAL_SOIL);
	bullet.mass = 0.0149;
	bullet.size = 0.0115;
	bullet.speed = 240.2;
	g_test_message (".45 into soil: %.1f cm, measured 25; into wood", 100.0 * lrg_impact_get_depth (&bullet));
	g_assert_cmpfloat_with_epsilon (lrg_impact_get_depth (&bullet), 0.254, 0.05);
	bullet.surface = LRG_IMPACT_MATERIAL_WOOD;
	g_test_message ("%.1f cm, pine measured 15", 100.0 * lrg_impact_get_depth (&bullet));
	g_assert_cmpfloat (lrg_impact_get_depth (&bullet), >, 0.09);
	g_assert_cmpfloat (lrg_impact_get_depth (&bullet), <, 0.152);

	/* "wood and vinyl siding caused about 15 % loss of velocity" (Canadian
	 * Police Research Centre, TR-11-98): two boards of 11 mm and plaster board
	 * of 12.7 mm, 9 mm at 360 m/s */
	lrg_impact_init (&bullet, LRG_IMPACT_BODY_BULLET, LRG_IMPACT_MATERIAL_LEAD, LRG_IMPACT_MATERIAL_WOOD);
	bullet.speed = lrg_impact_get_speed_through (&bullet, 0.022);
	bullet.surface = LRG_IMPACT_MATERIAL_GYPSUM;
	v = lrg_impact_get_speed_through (&bullet, 0.0127);
	g_test_message ("9 mm through the wall of a house: %.1f %% slower, measured about 15", 100.0 * (1.0 - v / 360.0));
	g_assert_cmpfloat_with_epsilon (1.0 - v / 360.0, 0.15, 0.04);

	/* and what stops it: the depth is where nothing is left */
	bullet.speed = 360.0;
	bullet.surface = LRG_IMPACT_MATERIAL_BRICK;
	g_assert_cmpfloat (lrg_impact_get_speed_through (&bullet, 0.1), ==, 0.0);
	g_assert_cmpfloat (lrg_impact_get_speed_through (&bullet, 0.99 * lrg_impact_get_depth (&bullet)), >, 0.0);
	g_assert_cmpfloat (lrg_impact_get_speed_through (&bullet, 1.01 * lrg_impact_get_depth (&bullet)), ==, 0.0);
	g_assert_cmpfloat (lrg_impact_get_speed_through (&bullet, 0.0), ==, 360.0);
	g_assert_cmpfloat (lrg_impact_get_speed_through (&bullet, NAN), ==, 360.0);
}

/* ==========================================================================
 * Pulses, the field, microphones
 * ========================================================================== */

static void
test_pulse_broken (void)
{
	const gfloat           at[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                 samples[4] = { 1.0f, NAN, INFINITY, -1.0f };
	g_autoptr(LrgAirPulse) pulse = lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, samples, 4, at, 0.0);
	const gfloat          *p;
	guint                  n;

	p = lrg_air_pulse_get_samples (pulse, &n);
	g_assert_cmpuint (n, ==, 4);
	(void) energy_of (p, n);
	g_assert_cmpfloat (p[0], ==, 1.0f);
	g_assert_cmpfloat (p[3], ==, -1.0f);
}

static void
test_field_far (void)
{
	/* high over the ground its echo is hours later: that was given memory for
	 * each of its samples */
	g_autoptr(LrgAirFreeField) field = lrg_air_free_field_new ();
	g_autoptr(LrgAirMaterial)  ground = lrg_air_material_new_preset ("concrete");
	const gfloat               up[3] = { 0.0f, 2e7f, 0.0f };
	const gfloat               away[3] = { 1e30f, 2e7f, 0.0f };
	gfloat                     samples[64] = { 1.0f };
	gfloat                     frames[256];
	guint                      k;

	g_assert_nonnull (ground);
	lrg_air_free_field_set_ground (field, 0.0f, ground);
	lrg_air_free_field_set_listener (field, up);
	{
		g_autoptr(LrgAirPulse) here = lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, samples, 64, up, 0.0);
		g_autoptr(LrgAirPulse) there = lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, samples, 64, away, 0.0);

		g_assert_true (lrg_air_free_field_play (field, here));
		(void) lrg_air_free_field_play (field, there);
	}
	for (k = 0; k < 16; k++)
	{
		memset (frames, 0, sizeof frames);
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (field), frames, 256, 1, 48000);
		(void) energy_of (frames, 256);
	}
}

static void
test_field_new_rate (void)
{
	/* A device that changes its rate leaves the clock between two samples.
	 * A short sound that begins and ends in one block was then read one sample
	 * past its end, where memory is that nobody wrote to. */
	g_autoptr(LrgAirFreeField) field = lrg_air_free_field_new ();
	const gfloat               at[3] = { 0.0f, 0.0f, 1.0f };
	gfloat                     samples[64] = { 1.0f, 1.0f, 1.0f };
	g_autofree gfloat         *frames = g_new (gfloat, 2049);
	guint                      k;

	lrg_air_free_field_set_listener (field, at);
	for (k = 0; k < 40; k++)
	{
		g_autoptr(LrgAirPulse) pulse = lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, samples, 64, at, k * 0.037);

		g_assert_true (lrg_air_free_field_play (field, pulse));
	}
	for (k = 0; k < 40; k++)
	{
		memset (frames, 0, sizeof (gfloat) * 2049);
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (field), frames, 2049, 1, k % 2 != 0 ? 48000 : 44100);
		g_assert_cmpfloat (peak_of (frames, 2049), <, 1000.0);
	}
}

static void
test_microphone_huge (void)
{
	/* the largest number a float can be, once, was a dead ear for good */
	guint kind;

	for (kind = 0; kind <= LRG_AIR_MICROPHONE_EAR; kind++)
	{
		g_autoptr(LrgAirMicrophone) mic = lrg_air_microphone_new (kind);
		gfloat                      p[480];
		gdouble                     loud = 0.0;
		guint                       i;
		guint                       k;

		g_object_set (mic, "full-scale", 1.0f, "sensitivity", 0.0f, NULL);
		for (k = 0; k < 300; k++)
		{
			for (i = 0; i < 480; i++)
				p[i] = k == 2 ? (i % 2 == 0 ? G_MAXFLOAT : -G_MAXFLOAT) : 0.2f * sinf (0.13f * (k * 480 + i));
			lrg_audio_effect_process (LRG_AUDIO_EFFECT (mic), p, 480, 1, 48000);
			loud = peak_of (p, 480);
			g_assert_cmpfloat (loud, <=, 1.0);
		}
		g_assert_cmpfloat (loud, >, 1e-6);
	}
}

static void
test_microphone_scale (void)
{
	/* neither an overload nor a full scale: some scale, not 20 uPa */
	g_autoptr(LrgAirMicrophone) mic = lrg_air_microphone_new (LRG_AIR_MICROPHONE_MEASURING);

	g_object_set (mic, "full-scale", 0.0f, NULL);
	g_assert_cmpfloat (lrg_air_microphone_get_full_scale (mic), >, 1.0);
}

static gpointer
change_kinds (gpointer data)
{
	gint *stop = g_object_get_data (G_OBJECT (data), "stop");
	guint k;

	for (k = 0; !g_atomic_int_get (stop); k++)
		lrg_air_microphone_set_kind (data, k % 2 != 0 ? LRG_AIR_MICROPHONE_EAR : LRG_AIR_MICROPHONE_MEASURING);
	return NULL;
}

static void
test_microphone_threads (void)
{
	/* The game changes all numbers while the audio thread works: it has the
	 * old ones or the new, no mixture.  The measuring microphone makes 0.01
	 * of 200 Pa, the ear 1; an ear with the other's scale would be neither. */
	g_autoptr(LrgAirMicrophone) mic = lrg_air_microphone_new (LRG_AIR_MICROPHONE_MEASURING);
	gint                        stop = 0;
	GThread                    *thread;
	gfloat                      p[64];
	guint                       k;
	guint                       i;

	g_object_set_data (G_OBJECT (mic), "stop", &stop);
	thread = g_thread_new ("game", change_kinds, mic);
	for (k = 0; k < 20000; k++)
	{
		for (i = 0; i < 64; i++)
			p[i] = 0.0f;
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (mic), p, 64, 1, 48000);
		g_assert_cmpfloat (peak_of (p, 64), <, 0.01);
		(void) lrg_air_microphone_get_gain (mic);
	}
	g_atomic_int_set (&stop, 1);
	g_thread_join (thread);
}

/* ==========================================================================
 * Weapons
 * ========================================================================== */

static void
test_shell_crack (void)
{
	/* the N wave of a tank's shell takes 3 ms and more: both its fronts are
	 * there, and it sums up to nothing */
	g_autoptr(LrgShotProfile) gun = lrg_shot_profile_new ();
	const gfloat              muzzle[3] = { 0.0f, 2.0f, 0.0f };
	const gfloat              ahead[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat              ear[3] = { 60.0f, 2.0f, 400.0f };
	LrgShotCrack              crack;
	g_autofree gfloat        *p = NULL;
	guint                     n;
	guint                     i;
	gdouble                   high = 0.0;
	gdouble                   low = 0.0;
	gdouble                   sum = 0.0;
	gdouble                   size = 0.0;

	lrg_shot_profile_set (gun, "bullet-diameter", 120.0);
	lrg_shot_profile_set (gun, "bullet-length", 600.0);
	lrg_shot_profile_set (gun, "bullet-speed", 1100.0);
	lrg_shot_profile_set (gun, "bullet-reach", 10000.0);
	g_assert_true (lrg_shot_profile_find_crack (gun, muzzle, ahead, 2000.0, ear, 343.2, &crack));
	g_assert_cmpfloat (crack.duration, >, 2.6e-3);
	p = lrg_shot_profile_make_crack (gun, &crack, &n);
	(void) energy_of (p, n);
	for (i = 0; i < n; i++)
	{
		high = MAX (high, p[i]);
		low = MIN (low, p[i]);
		sum += p[i];
		size += fabs (p[i]);
	}
	g_assert_cmpfloat_with_epsilon (-low / high, 1.0, 0.1);
	g_assert_cmpfloat (fabs (sum), <, 0.01 * size);
}

static LrgShotProfile *
from_text (const gchar  *text,
           gssize        length,
           GError      **error)
{
	g_autofree gchar *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename (dir, "gun.yaml", NULL);
	LrgShotProfile   *self;

	g_assert_true (g_file_set_contents (path, text, length, NULL));
	self = lrg_shot_profile_new_from_file (path, error);
	(void) g_remove (path);
	(void) g_rmdir (dir);
	return self;
}

static void
test_weapon_files (void)
{
	static const gchar *const broken[] = {
		"", "x", "- a\n- b\n", "type: other\nblast: 5\n", "type: shot-profile\npreset: nosuch\n",
		"type: shot-profile\npreset: [1, 2]\n", "type: shot-profile\nblast: loud\n", "type: shot-profile\nblast: 12 Pa\n",
		"type: shot-profile\nblast: -5\n", "type: shot-profile\nbullet-speed: .nan\n", "type: shot-profile\nbullet-speed: 1e999\n",
		"type: shot-profile\nmagazine: 1e30\n", "type: shot-profile\nblast: {a: 1}\n", "type: shot-profile\npreset: \"rif"
	};
	static const gchar *const whole =
		"type: shot-profile\nbullet-speed: 750\npreset: rifle-308\nblast: 4100   # Pa\ncasing_mass: 11\n";
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (broken); i++)
	{
		g_autoptr(GError)         error = NULL;
		g_autoptr(LrgShotProfile) gun = from_text (broken[i], -1, &error);

		g_test_message ("%u: %s", i, error != NULL ? error->message : "taken");
		g_assert_null (gun);
		g_assert_nonnull (error);
	}
	/* cut off anywhere: a weapon or an error */
	for (i = 0; i <= strlen (whole); i++)
	{
		g_autoptr(GError)         error = NULL;
		g_autoptr(LrgShotProfile) gun = NULL;

		if (i < strlen (whole))
			g_test_log_set_fatal_handler (NULL, NULL);
		g_log_set_always_fatal (G_LOG_FATAL_MASK);
		gun = from_text (whole, i, &error);
		g_assert_true ((gun == NULL) == (error != NULL));
		if (i == strlen (whole))
		{
			/* in any order the preset comes first */
			g_assert_cmpfloat (lrg_shot_profile_get (gun, "bullet-speed"), ==, 750.0);
			g_assert_cmpfloat (lrg_shot_profile_get (gun, "blast"), ==, 4100.0);
			g_assert_cmpfloat (lrg_shot_profile_get (gun, "magazine"), ==, 20.0);
		}
	}
}

/* One without a blast, as a toy or an air gun has it, is quiet and still made of
 * numbers. */
static void
test_no_blast (void)
{
	static const gdouble spikes[] = { 0.0, 4300.0 };
	guint                i;
	guint                k;

	for (i = 0; i < G_N_ELEMENTS (spikes); i++)
	{
		g_autoptr(LrgShotProfile) gun = lrg_shot_profile_new ();
		gfloat                    gains[LRG_AIR_PULSE_ANGLES * LRG_AIR_N_BANDS];
		guint                     angle;

		lrg_shot_profile_set (gun, "blast", 0.0);
		lrg_shot_profile_set (gun, "spike", spikes[i]);
		for (angle = 0; angle < 3; angle++)
		{
			guint              n;
			g_autofree gfloat *p = lrg_shot_profile_make_muzzle (gun, 0.5 * G_PI * angle, 1, &n);

			for (k = 0; k < n; k++)
				g_assert_true (isfinite (p[k]));
		}
		lrg_shot_profile_get_directivity (gun, gains);
		for (k = 0; k < G_N_ELEMENTS (gains); k++)
			g_assert_true (isfinite (gains[k]));
	}
}

#define GUN \
	"  - name: Gun\n" \
	"    transform: {location: [0, 1.5, 0]}\n" \
	"    components:\n" \
	"      - {type: air-gun3d, props: {profile: pistol-9mm, damage: 0, max-casings: 4, penetrates: %s}}\n"
#define SLAB(name, z, half) \
	"  - name: " name "\n" \
	"    transform: {location: [0, 1.5, " z "]}\n" \
	"    physics: {body: static, shapes: [{kind: box, half_extents: [2, 1.5, " half "]}]}\n"

typedef struct
{
	guint             n;
	LrgImpactMaterial surface[16];
	gdouble           speed[16];
	gdouble           time[16];
} Hits;

static void
on_hit (LrgAirGunComponent *gun,
        const LrgImpact    *blow,
        const gfloat       *point,
        const gfloat       *normal,
        guint               body,
        gdouble             time,
        Hits               *hits)
{
	g_assert_cmpuint (hits->n, <, 16);
	hits->surface[hits->n] = blow->surface;
	hits->speed[hits->n] = blow->speed;
	hits->time[hits->n++] = time;
}

static void
test_gun_through (void)
{
	guint on;

	for (on = 0; on < 2; on++)
	{
		g_autofree gchar     *text = g_strdup_printf (GUN SLAB ("Plywood", "-5", "0.006") SLAB ("Gypsum board", "-5.2", "0.00625")
		                                              SLAB ("Brick wall", "-9", "0.1") SLAB ("Steel plate", "-12", "0.1"), on != 0 ? "true" : "false");
		g_autoptr(LrgWorld3D) world = make_level (text);
		LrgAirGunComponent   *gun = find (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT);
		Hits                  hits;

		memset (&hits, 0, sizeof hits);
		g_signal_connect (gun, "hit", G_CALLBACK (on_hit), &hits);
		run (world, 0.1);
		g_assert_true (lrg_air_gun_component_fire (gun, 1, 0.0));
		run (world, 0.1);
		if (on == 0)
		{
			g_assert_cmpuint (hits.n, ==, 1);
			continue;
		}
		g_test_message ("plywood at %.0f m/s, plaster board at %.0f, brick at %.0f", hits.speed[0], hits.speed[1], hits.speed[2]);
		g_assert_cmpuint (hits.n, ==, 3);
		g_assert_cmpint (hits.surface[0], ==, LRG_IMPACT_MATERIAL_WOOD);
		g_assert_cmpint (hits.surface[1], ==, LRG_IMPACT_MATERIAL_GYPSUM);
		g_assert_cmpint (hits.surface[2], ==, LRG_IMPACT_MATERIAL_BRICK);
		{
			LrgImpact bullet;

			lrg_impact_init (&bullet, LRG_IMPACT_BODY_BULLET, LRG_IMPACT_MATERIAL_LEAD, LRG_IMPACT_MATERIAL_WOOD);
			bullet.size = 0.00901;
			bullet.speed = hits.speed[0];
			/* the air takes less than half a metre a second over 20 cm */
			g_assert_cmpfloat_with_epsilon (hits.speed[1], lrg_impact_get_speed_through (&bullet, 0.012), 1.0);
		}
		g_assert_cmpfloat (hits.time[1], >, hits.time[0]);
		g_assert_cmpfloat (hits.time[2], >, hits.time[1]);
	}
}

static void
test_gun_spent (void)
{
	/* a pellet that is slowed to 1/e in a metre does not get to a wall 400 m
	 * away, least of all in 10^150 years */
	g_autofree gchar         *text = g_strdup_printf (GUN SLAB ("Brick wall", "-400", "0.1"), "false");
	g_autoptr(LrgWorld3D)     world = make_level (text);
	LrgAirGunComponent       *gun = find (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT);
	guint                     hits = 0;

	lrg_shot_profile_set (lrg_air_gun_component_get_shot_profile (gun), "bullet-reach", 1.0);
	g_signal_connect_swapped (gun, "hit", G_CALLBACK (g_atomic_int_inc), &hits);
	run (world, 0.1);
	g_assert_true (lrg_air_gun_component_fire (gun, 1, 0.0));
	run (world, 0.1);
	g_assert_cmpuint (hits, ==, 0);
}

static void
test_gun_next_level (void)
{
	/* the entity goes over to a level whose clock begins at 0 */
	g_autofree gchar      *text = g_strdup_printf (GUN, "false");
	g_autoptr(LrgWorld3D)  one = make_level (text);
	g_autoptr(LrgWorld3D)  two = lrg_world3d_new ();
	g_autoptr(LrgEntity3D) entity = g_object_ref (lrg_world3d_find_by_name (one, "Gun"));
	LrgAirGunComponent    *gun = find (one, "Gun", LRG_TYPE_AIR_GUN_COMPONENT);
	guint                  shots = 0;

	g_signal_connect_swapped (gun, "shot", G_CALLBACK (g_atomic_int_inc), &shots);
	run (one, 20.0);
	g_assert_true (lrg_air_gun_component_fire (gun, 1, 0.0));
	run (one, 0.1);
	g_assert_cmpuint (shots, ==, 1);
	g_assert_true (lrg_world3d_remove_entity (one, entity));
	lrg_world3d_add_entity (two, entity);
	run (two, 0.1);
	g_assert_true (lrg_air_gun_component_fire (gun, 1, 0.0));
	run (two, 0.2);
	g_assert_cmpuint (shots, ==, 2);
}

static void
take_away (LrgComponent *component)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);

	if (entity != NULL && lrg_entity3d_get_world (entity) != NULL)
		(void) lrg_world3d_remove_entity (lrg_entity3d_get_world (entity), entity);
}

static void
test_gun_gone (void)
{
	/* whoever hears of the hit, the shot, the smoke, a sound takes the gun
	 * out of the level */
	static const gchar *const signals[] = { "hit", "shot", "smoke", "sound" };
	guint                     s;

	for (s = 0; s < G_N_ELEMENTS (signals); s++)
	{
		g_autofree gchar     *text = g_strdup_printf (GUN SLAB ("Brick wall", "-9", "0.1"), "true");
		g_autoptr(LrgWorld3D) world = make_level (text);
		LrgAirGunComponent   *gun = find (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT);
		LrgAirSoundBus       *bus = lrg_air_sound_bus_get (world);
		guint                 entities;
		gpointer              gone = gun;

		run (world, 0.1);
		entities = lrg_world3d_get_entity_count (world);
		g_object_add_weak_pointer (G_OBJECT (gun), &gone);
		if (s < 3)
			g_signal_connect (gun, signals[s], G_CALLBACK (take_away), NULL);
		else
			g_signal_connect_swapped (bus, signals[s], G_CALLBACK (take_away), gun);
		g_assert_true (lrg_air_gun_component_fire (gun, 0, 0.0));
		run (world, 0.05);
		/* it is gone, and left no casing behind if it went before */
		g_assert_null (gone);
		if (s == 0 || s == 3)
			g_assert_cmpuint (lrg_world3d_get_entity_count (world), ==, entities - 1);
		g_signal_handlers_disconnect_by_func (bus, take_away, gun);
		run (world, 0.5);
	}
}

/* ==========================================================================
 * Contacts
 * ========================================================================== */

typedef struct
{
	guint   n;
	gdouble energy;
	gdouble peak;
} Sounds;

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *pulse,
          Sounds         *sounds)
{
	guint         n;
	const gfloat *p = lrg_air_pulse_get_samples (pulse, &n);

	sounds->n++;
	sounds->energy += energy_of (p, n);
	sounds->peak = MAX (sounds->peak, peak_of (p, n));
}

/* Contacts come from the physics: a heap of blocks that all land at once. */
static void
land (guint             side,
      guint             most,
      Sounds           *out,
      LrgImpactMaterial floor)
{
	g_autoptr(LrgDynamicsWorld) physics = lrg_dynamics_world_new ();
	g_autoptr(LrgAirSoundBus)   bus = lrg_air_sound_bus_new ();
	g_autoptr(LrgContactSounds) contacts = lrg_contact_sounds_new (physics, bus);
	g_autoptr(LrgPhysicsShape)  ground = lrg_physics_shape_new_box (50.0f, 0.5f, 50.0f);
	g_autoptr(LrgPhysicsShape)  block = lrg_physics_shape_new_box (0.05f, 0.05f, 0.05f);
	const gfloat                below[3] = { 0.0f, -0.5f, 0.0f };
	const gfloat                gravity[3] = { 0.0f, -9.81f, 0.0f };
	LrgImpact                   as;
	guint                       id;
	guint                       i;

	memset (out, 0, sizeof *out);
	g_signal_connect (bus, "sound", G_CALLBACK (on_sound), out);
	lrg_contact_sounds_set_limits (contacts, 0.25, most);
	g_assert_true (lrg_dynamics_world_set_gravity (physics, gravity, NULL));
	g_assert_true (lrg_dynamics_world_add_body (physics, ground, LRG_DYNAMICS_BODY_STATIC, 0.0f, below, NULL, &id, NULL));
	lrg_impact_init (&as, LRG_IMPACT_BODY_BLOCK, floor, floor);
	lrg_contact_sounds_set_body (contacts, id, &as);
	for (i = 0; i < side * side; i++)
	{
		const gfloat at[3] = { 0.3f * (gfloat) (i % side), 0.5f, 0.3f * (gfloat) (i / side) };

		g_assert_true (lrg_dynamics_world_add_body (physics, block, LRG_DYNAMICS_BODY_DYNAMIC, 0.5f, at, NULL, &id, NULL));
	}
	for (i = 0; i < 24; i++)
	{
		lrg_contact_sounds_set_time (contacts, i / 60.0);
		g_assert_true (lrg_dynamics_world_step (physics, 1.0f / 60.0f, NULL, NULL));
		(void) lrg_contact_sounds_flush (contacts);
	}
}

static void
test_contacts_heap (void)
{
	/* 400 blocks land in one step.  Eight sounds stand for them, as loud as
	 * all: the energy of 400, not of 8, which is 17 dB less. */
	Sounds  few;
	Sounds  all;
	gdouble off;

	land (5, 400, &all, LRG_IMPACT_MATERIAL_CONCRETE);
	g_assert_cmpuint (all.n, >=, 25);
	land (20, 8, &few, LRG_IMPACT_MATERIAL_CONCRETE);
	off = 10.0 * log10 (few.energy / (16.0 * all.energy));
	g_test_message ("%u sounds for 25 blocks, %u for 400: %.1f dB from 16 times as much", all.n, few.n, off);
	g_assert_cmpuint (few.n, <=, 24 * 8);
	/* it is eight draws of a sound that varies by some 3 dB */
	g_assert_cmpfloat (fabs (off), <, 3.0);
	/* ringing panes are dearer: fewer, but as loud */
	land (10, 100, &all, LRG_IMPACT_MATERIAL_GLASS);
	g_test_message ("on glass: %u", all.n);
	g_assert_cmpuint (all.n, <=, 24 * 4);
}

/* a blow at @speed, whatever the clock says */
static void
strike (LrgDynamicsWorld *physics,
        LrgContactSounds *contacts,
        guint             id,
        gfloat            speed)
{
	const gfloat none[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	guint        i;

	for (i = 0; i < 30; i++)
	{
		const gfloat at[3] = { 0.0f, i < 10 ? 1.0f : 0.11f, 0.0f };
		const gfloat v[3] = { 0.0f, i < 10 ? 0.0f : -speed, 0.0f };

		if (i == 0 || i == 10)
		{
			g_assert_true (lrg_dynamics_world_set_pose (physics, id, at, none, NULL));
			g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, id, v, NULL));
		}
		g_assert_true (lrg_dynamics_world_step (physics, 0.004f, NULL, NULL));
	}
	(void) lrg_contact_sounds_flush (contacts);
}

static void
test_contacts_time (void)
{
	/* a light touch does not hide the blow right after it, and a clock that
	 * begins anew does not silence a level until it is as late as it was */
	g_autoptr(LrgDynamicsWorld) physics = lrg_dynamics_world_new ();
	g_autoptr(LrgAirSoundBus)   bus = lrg_air_sound_bus_new ();
	g_autoptr(LrgContactSounds) contacts = lrg_contact_sounds_new (physics, bus);
	g_autoptr(LrgPhysicsShape)  ground = lrg_physics_shape_new_box (5.0f, 0.5f, 5.0f);
	g_autoptr(LrgPhysicsShape)  block = lrg_physics_shape_new_box (0.1f, 0.1f, 0.1f);
	const gfloat                below[3] = { 0.0f, -0.5f, 0.0f };
	const gfloat                start[3] = { 0.0f, 1.0f, 0.0f };
	Sounds                      heard;
	guint                       floor_id;
	guint                       id;

	memset (&heard, 0, sizeof heard);
	g_signal_connect (bus, "sound", G_CALLBACK (on_sound), &heard);
	g_assert_true (lrg_dynamics_world_add_body (physics, ground, LRG_DYNAMICS_BODY_STATIC, 0.0f, below, NULL, &floor_id, NULL));
	g_assert_true (lrg_dynamics_world_add_body (physics, block, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, start, NULL, &id, NULL));
	/* a light one at 100 s, a hard one 10 ms later, then none that is as hard
	 * again, and one at the beginning of the next clock */
	lrg_contact_sounds_set_time (contacts, 100.0);
	strike (physics, contacts, id, 0.5f);
	g_assert_cmpuint (heard.n, ==, 1);
	lrg_contact_sounds_set_time (contacts, 100.01);
	strike (physics, contacts, id, 6.0f);
	g_assert_cmpuint (heard.n, ==, 2);
	lrg_contact_sounds_set_time (contacts, 100.015);
	strike (physics, contacts, id, 6.0f);
	g_assert_cmpuint (heard.n, ==, 2);
	lrg_contact_sounds_set_time (contacts, 0.0);
	strike (physics, contacts, id, 0.5f);
	g_assert_cmpuint (heard.n, ==, 3);
}

static void
test_contacts_speed (void)
{
	/* A body that falls is heard with the speed it fell to, sqrt (2 g h),
	 * wherever in a step it lands.  One in four was braked by the physics a
	 * step before it touched and sounded as if from 5 mm. */
	const gfloat below[3] = { 0.0f, -0.5f, 0.0f };
	const gfloat gravity[3] = { 0.0f, -9.81f, 0.0f };
	guint        k;
	gdouble      worst = 0.0;

	for (k = 0; k < 60; k++)
	{
		g_autoptr(LrgDynamicsWorld) physics = lrg_dynamics_world_new ();
		g_autoptr(LrgAirSoundBus)   bus = lrg_air_sound_bus_new ();
		g_autoptr(LrgContactSounds) contacts = lrg_contact_sounds_new (physics, bus);
		g_autoptr(LrgPhysicsShape)  ground = lrg_physics_shape_new_box (5.0f, 0.5f, 5.0f);
		g_autoptr(LrgPhysicsShape)  ball = lrg_physics_shape_new_box (0.1f, 0.1f, 0.1f);
		const gdouble               height = 0.1 * pow (1.06, k);
		const gfloat                at[3] = { 0.0f, 0.1f + (gfloat) height, 0.0f };
		Sounds                      heard;
		LrgImpact                   as;
		guint                       id;
		guint                       i;
		gdouble                     expected = 0.0;

		memset (&heard, 0, sizeof heard);
		g_signal_connect (bus, "sound", G_CALLBACK (on_sound), &heard);
		g_assert_true (lrg_dynamics_world_set_gravity (physics, gravity, NULL));
		g_assert_true (lrg_dynamics_world_add_body (physics, ground, LRG_DYNAMICS_BODY_STATIC, 0.0f, below, NULL, &id, NULL));
		g_assert_true (lrg_dynamics_world_add_body (physics, ball, LRG_DYNAMICS_BODY_DYNAMIC, 8.0f, at, NULL, &id, NULL));
		lrg_impact_init (&as, LRG_IMPACT_BODY_BLOCK, LRG_IMPACT_MATERIAL_CONCRETE, LRG_IMPACT_MATERIAL_CONCRETE);
		as.size = 0.2;
		for (i = 0; i < 90 && heard.n == 0; i++)
		{
			lrg_contact_sounds_set_time (contacts, i / 60.0);
			g_assert_true (lrg_dynamics_world_step (physics, 1.0f / 60.0f, NULL, NULL));
			(void) lrg_contact_sounds_flush (contacts);
		}
		g_assert_cmpuint (heard.n, ==, 1);
		as.mass = 8.0;
		as.speed = sqrt (2.0 * 9.81 * height);
		for (i = 0; i < 16; i++)
		{
			as.seed = 100 + i;
			expected += energy_of_blow (&as) / 16.0;
		}
		worst = MAX (worst, fabs (10.0 * log10 (heard.energy / expected)));
	}
	/* 0.5 to 0.9 of it goes to the listener by chance, and the step of the
	 * physics is 0.16 m/s */
	g_test_message ("falls of 0.1 to 3 m: at worst %.1f dB off", worst);
	g_assert_cmpfloat (worst, <, 6.0);
}

static void
flush_again (LrgAirSoundBus   *bus,
             LrgAirPulse      *pulse,
             LrgContactSounds *contacts)
{
	(void) lrg_contact_sounds_flush (contacts);
	(void) energy_of (lrg_air_pulse_get_samples (pulse, NULL), 1);
}

static void
test_contacts_again (void)
{
	/* a handler that flushes, and sounds that outlive their level */
	LrgWorld3D                 *world = make_level (SLAB ("Floor", "-3", "3")
	                                                "  - name: Crate\n"
	                                                "    transform: {location: [0, 3.6, -3]}\n"
	                                                "    physics: {body: dynamic, mass: 4, shapes: [{kind: box, half_extents: [0.2, 0.2, 0.2]}]}\n");
	g_autoptr(LrgContactSounds) contacts = g_object_ref (lrg_contact_sounds_get (world));
	guint                       heard = 0;

	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (flush_again), contacts);
	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (count), &heard);
	run (world, 1.0);
	g_assert_cmpuint (heard, >, 0);
	g_object_unref (world);
	g_assert_cmpuint (lrg_contact_sounds_flush (contacts), ==, 0);
}

/* ==========================================================================
 * Blasts
 * ========================================================================== */

static void
test_blast_broken (void)
{
	LrgBlastWave wave;
	gdouble      mass;
	gdouble      distance;

	/* any size, any distance: numbers, and less further off */
	for (mass = 1e-12; mass < 1e13; mass *= 1e3)
		for (distance = 1e-3; distance < 1e9; distance *= 10.0)
		{
			(void) lrg_blast_wave_init (&wave, mass, distance, LRG_BLAST_BURST_GROUND);
			g_assert_true (isfinite (wave.peak) && wave.peak >= 0.0);
			g_assert_true (isfinite (wave.arrival) && isfinite (wave.duration) && isfinite (wave.decay));
			g_assert_true (isfinite (lrg_blast_wave_get_impulse_on (&wave, 1.0, 1.0, 1.0, FALSE)));
			g_assert_true (isfinite (lrg_blast_wave_get_pressure (&wave, 0.3 * wave.duration)));
		}
}

/* Rows of houses 4 m apart from side to side, and a charge in front. */
static LrgAirSnapshot *
make_town (void)
{
	const gfloat          min[3] = { -20.0f, 0.0f, -20.0f };
	const gfloat          size[3] = { 40.0f, 6.0f, 40.0f };
	const gfloat          half[3] = { 2.5f, 2.0f, 2.0f };
	g_autoptr(LrgAirGrid) grid = lrg_air_grid_new (min, size, 0.25f);
	guint                 x;
	guint                 z;

	for (z = 0; z < 4; z++)
		for (x = 0; x < 4; x++)
		{
			gfloat at[16] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 2.0f, 0.0f, 1.0f };

			at[12] = -13.5f + 8.0f * (gfloat) x;
			at[14] = -12.0f + 8.0f * (gfloat) z;
			(void) lrg_air_grid_add_box (grid, half, at, 1);
		}
	(void) lrg_air_grid_update (grid);
	return lrg_air_grid_ref_snapshot (grid);
}

static void
test_blast_corners (void)
{
	/* What is remembered of one place helps the next, and may not make it
	 * worse than a field that never looked before. */
	g_autoptr(LrgAirSnapshot) town = make_town ();
	g_autoptr(LrgBlastField)  used = lrg_blast_field_new (town);
	const gfloat              charge[3] = { -18.0f, 0.5f, -18.0f };
	guint                     i;
	guint                     hidden = 0;
	guint                     far_off = 0;
	gdouble                   worst = 0.0;
	gdouble                   sum = 0.0;

	lrg_blast_field_add_charge (used, charge, 1.0, LRG_BLAST_BURST_GROUND, 0.0);
	for (i = 0; i < 200; i++)
	{
		const gfloat             at[3] = { -19.0f + 2.7f * (gfloat) (i % 14), 0.4f, -15.0f + 2.31f * (gfloat) (i / 14) };
		g_autoptr(LrgBlastField) fresh = lrg_blast_field_new (town);
		g_autoptr(GPtrArray)     a = NULL;
		g_autoptr(GPtrArray)     b = NULL;
		const LrgBlastWave      *x;
		const LrgBlastWave      *y;

		lrg_blast_field_add_charge (fresh, charge, 1.0, LRG_BLAST_BURST_GROUND, 0.0);
		a = lrg_blast_field_get_waves (used, at);
		b = lrg_blast_field_get_waves (fresh, at);
		if (b->len == 0)
			continue;
		g_assert_cmpuint (a->len, >, 0);
		x = g_ptr_array_index (a, 0);
		y = g_ptr_array_index (b, 0);
		hidden += x->peak < 0.9 * y->peak || x->distance > hypot (at[0] - charge[0], at[2] - charge[2]) + 0.1;
		sum += 20.0 * log10 (y->peak / x->peak);
		worst = MAX (worst, 20.0 * log10 (y->peak / x->peak));
		far_off += 20.0 * log10 (y->peak / x->peak) > 3.0;
	}
	g_test_message ("%u hidden places; at worst %.1f dB weaker than looked for anew, %.2f dB in the mean, %u by more than 3 dB",
	                hidden, worst, sum / 200.0, far_off);
	g_assert_cmpuint (hidden, >, 60);
	/* both look with rays that may miss the best edge */
	g_assert_cmpfloat (sum, <, 0.0);
	/* the rules for corners are good to a factor of two; few differ by more
	 * than half of that */
	g_assert_cmpuint (far_off, <, hidden / 20);
}

static void
test_blast_crowd (void)
{
	/* 150 crates behind houses, all due at once: they are pushed over some
	 * steps, each once, and as hard as when all time is given */
	g_autoptr(LrgAirSnapshot)   town = make_town ();
	g_autoptr(LrgBlastField)    slow = lrg_blast_field_new (town);
	g_autoptr(LrgBlastField)    once = lrg_blast_field_new (town);
	g_autoptr(LrgDynamicsWorld) a = lrg_dynamics_world_new ();
	g_autoptr(LrgDynamicsWorld) b = lrg_dynamics_world_new ();
	g_autoptr(LrgPhysicsShape)  crate = lrg_physics_shape_new_box (0.2f, 0.2f, 0.2f);
	const gfloat                charge[3] = { -18.0f, 0.5f, -18.0f };
	guint                       ids[2][150];
	guint                       i;
	guint                       step;
	guint                       moved[2] = { 0, 0 };
	gdouble                     sum[2] = { 0.0, 0.0 };
	guint                       most = 0;

	for (i = 0; i < 150; i++)
	{
		const gfloat at[3] = { -18.0f + 2.7f * (gfloat) (i % 14), 0.4f, -15.0f + 3.2f * (gfloat) (i / 14) };

		g_assert_true (lrg_dynamics_world_add_body (a, crate, LRG_DYNAMICS_BODY_DYNAMIC, 4.0f, at, NULL, &ids[0][i], NULL));
		g_assert_true (lrg_dynamics_world_add_body (b, crate, LRG_DYNAMICS_BODY_DYNAMIC, 4.0f, at, NULL, &ids[1][i], NULL));
	}
	lrg_blast_field_add_charge (slow, charge, 1.0, LRG_BLAST_BURST_GROUND, 0.0);
	lrg_blast_field_add_charge (once, charge, 1.0, LRG_BLAST_BURST_GROUND, 0.0);
	(void) lrg_blast_field_push_bodies (once, b);
	for (step = 1; step < 600 && lrg_blast_field_advance (slow, a, NULL, step / 60.0, 1.0, 1); step++)
	{
		guint now = 0;

		for (i = 0; i < 150; i++)
		{
			gfloat v[3];

			g_assert_true (lrg_dynamics_world_get_linear_velocity (a, ids[0][i], v, NULL));
			now += v[0] != 0.0f || v[2] != 0.0f;
		}
		most = now > moved[0] ? step : most;
		moved[0] = now;
	}
	g_assert_cmpuint (step, <, 600);
	for (i = 0; i < 150; i++)
	{
		gfloat v[2][3];

		g_assert_true (lrg_dynamics_world_get_linear_velocity (a, ids[0][i], v[0], NULL));
		g_assert_true (lrg_dynamics_world_get_linear_velocity (b, ids[1][i], v[1], NULL));
		sum[0] += sqrt (v[0][0] * v[0][0] + v[0][1] * v[0][1] + v[0][2] * v[0][2]);
		sum[1] += sqrt (v[1][0] * v[1][0] + v[1][1] * v[1][1] + v[1][2] * v[1][2]);
		moved[1] += v[1][0] != 0.0f || v[1][2] != 0.0f;
	}
	g_test_message ("%u crates pushed, the last in step %u, %u in one go; %.1f and %.1f m/s in all", moved[0], most, moved[1], sum[0], sum[1]);
	g_assert_cmpuint (moved[0], ==, moved[1]);
	g_assert_cmpuint (moved[0], >, 100);
	/* sound takes 0.15 s over the town by itself */
	g_assert_cmpuint (most, <=, 20);
	g_assert_cmpfloat_with_epsilon (sum[0] / sum[1], 1.0, 0.05);
}

static void
test_blast_list (void)
{
	/* 40 blocks in a row, and the first five are taken out of the world after
	 * the wave has begun: each of the 40 is met once.  Told apart by their
	 * places in the list, five others were left out. */
	g_autoptr(GString)       nodes = g_string_new (NULL);
	g_autoptr(LrgWorld3D)    world = NULL;
	g_autoptr(LrgBlastField) field = lrg_blast_field_new (NULL);
	const gfloat             at[3] = { 0.0f, 0.1f, 0.0f };
	LrgDestructionWorld     *things;
	guint                    before;
	guint                    i;

	for (i = 0; i < 40; i++)
		g_string_append_printf (nodes, "  - name: Block %u\n"
		                               "    transform: {location: [%u, 0.5, 0]}\n"
		                               "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.5, size_y: 1, size_z: 1}}\n"
		                               "    destructible: {material: brick, pattern: brick, chunks: 4}\n", i, 20 + 2 * i);
	world = make_level (nodes->str);
	run (world, 0.1);
	things = lrg_world3d_get_destruction (world);
	g_assert_cmpuint (lrg_destruction_world_get_count (things), ==, 40);
	before = lrg_destruction_world_get_pending_count (things);
	lrg_blast_field_add_charge (field, at, 5.0, LRG_BLAST_BURST_GROUND, 0.0);
	(void) lrg_blast_field_advance (field, NULL, things, 0.001, 1.0, 1);
	for (i = 0; i < 5; i++)
		g_assert_true (lrg_destruction_world_remove (things, lrg_destruction_world_get_nth (things, 0)));
	for (i = 1; i < 200; i++)
		(void) lrg_blast_field_advance (field, NULL, things, i * 0.01, 1.0, 1);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (things) - before, ==, 40);
}

static void
test_charge_gone (void)
{
	/* taken out of the level by whoever hears of the explosion or of the
	 * first pane; twice at once, with walls as far as it goes */
	static const gchar *const nodes =
		"  - name: Air\n"
		"    components:\n"
		"      - {type: air-flow3d, props: {size-x: 20, size-y: 6, size-z: 20, cell: 0.5}}\n"
		"  - name: Bomb\n"
		"    components:\n"
		"      - {type: air-charge3d, props: {mass: 1, walls: 8}}\n"
		"  - name: Pane 1\n"
		"    transform: {location: [4, 1, 0]}\n"
		"    components:\n"
		"      - {type: air-pane3d, props: {size-x: 0.02, size-y: 1.0, size-z: 1.0}}\n"
		"  - name: Pane 2\n"
		"    transform: {location: [-4, 1, 0]}\n"
		"    components:\n"
		"      - {type: air-pane3d, props: {size-x: 0.02, size-y: 1.0, size-z: 1.0}}\n"
		"  - name: Pane 3\n"
		"    transform: {location: [0, 1, 4]}\n"
		"    components:\n"
		"      - {type: air-pane3d, props: {size-x: 1.0, size-y: 1.0, size-z: 0.02}}\n";
	guint k;

	for (k = 0; k < 4; k++)
	{
		g_autoptr(LrgWorld3D)  world = make_level (nodes);
		LrgAirChargeComponent *charge = find (world, "Bomb", LRG_TYPE_AIR_CHARGE_COMPONENT);
		gpointer               gone = charge;
		guint                  i;

		g_object_add_weak_pointer (G_OBJECT (charge), &gone);
		run (world, 0.1);
		if (k == 0)
			g_signal_connect (charge, "exploded", G_CALLBACK (take_away), NULL);
		for (i = 1; k > 0 && i <= 3; i++)
		{
			g_autofree gchar *name = g_strdup_printf ("Pane %u", i);

			/* 2 and 3 break in the same step */
			if (k < 3 || i == 1)
				g_signal_connect_swapped (find (world, name, LRG_TYPE_AIR_PANE_COMPONENT), "broke", G_CALLBACK (take_away), charge);
		}
		g_assert_true (lrg_air_charge_component_detonate (charge, 0.0));
		run (world, 0.5);
		g_assert_null (gone);
	}
}

/* entries of a folder of /proc/self: threads, open files; 0 where there is
 * none, and on Windows: Wine shows the host's, where "self" is the server that
 * all programs share */
static guint
count_own (const gchar *what)
{
#ifdef G_OS_WIN32
	return 0;
#else
	g_autofree gchar *path = g_build_filename ("/proc/self", what, NULL);
	g_autoptr(GDir)   dir = g_dir_open (path, 0, NULL);
	guint             n = 0;

	while (dir != NULL && g_dir_read_name (dir) != NULL)
		n++;
	return n;
#endif
}

static void
test_levels (void)
{
	/* Two levels at a time, begun, shot to pieces and dropped again
	 * and again, at frames of 1 ms to half a second: no thread, file or level
	 * stays, every sound is numbers. */
	static const gfloat frames[] = { 0.001f, 0.016f, 0.0f, 0.5f, 0.033f, 0.1f, 0.007f };
	g_autofree gchar   *nodes = g_strdup_printf (GUN SLAB ("Glass wall", "-5", "0.01") SLAB ("Floor", "0", "8")
	                                             "  - name: Air\n"
	                                             "    components:\n"
	                                             "      - {type: air-flow3d, props: {size-x: 12, size-y: 4, size-z: 12, cell: 0.5}}\n"
	                                             "      - {type: air-contacts3d}\n"
	                                             "  - name: Bomb\n"
	                                             "    transform: {location: [3, 3.1, 3]}\n"
	                                             "    components:\n"
	                                             "      - {type: air-charge3d, props: {mass: 0.2, walls: 6}}\n"
	                                             "  - name: Crate\n"
	                                             "    transform: {location: [2, 5, 1]}\n"
	                                             "    physics: {body: dynamic, mass: 4, shapes: [{kind: box, half_extents: [0.2, 0.2, 0.2]}]}\n", "true");
	guint               threads = 0;
	guint               files = 0;
	guint               k;

	for (k = 0; k < 17; k++)
	{
		LrgWorld3D *worlds[2];
		Sounds      heard;
		guint       w;
		guint       i;

		memset (&heard, 0, sizeof heard);
		for (w = 0; w < 2; w++)
		{
			worlds[w] = make_level (nodes);
			g_signal_connect (lrg_air_sound_bus_get (worlds[w]), "sound", G_CALLBACK (on_sound), &heard);
			g_object_add_weak_pointer (G_OBJECT (worlds[w]), (gpointer *) &worlds[w]);
		}
		for (i = 0; i < 21; i++)
			for (w = 0; w < 2; w++)
			{
				LrgAirGunComponent *gun = find (worlds[w], "Gun", LRG_TYPE_AIR_GUN_COMPONENT);

				if (i == 2 + w)
					(void) lrg_air_gun_component_fire (gun, 0, 0.0);
				if (i == 6)
					lrg_component_set_enabled (LRG_COMPONENT (gun), FALSE);
				if (i == 9)
					lrg_component_set_enabled (LRG_COMPONENT (gun), TRUE);
				/* some levels end while their wave is under way */
				if (i == 4 + k % 17)
					(void) lrg_air_charge_component_detonate (find (worlds[w], "Bomb", LRG_TYPE_AIR_CHARGE_COMPONENT), 0.0);
				lrg_world3d_step (worlds[w], frames[(i + k) % G_N_ELEMENTS (frames)]);
			}
		g_assert_cmpuint (heard.n, >, 0);
		for (w = 0; w < 2; w++)
			g_object_unref (worlds[w]);
		g_assert_null (worlds[0]);
		g_assert_null (worlds[1]);
		if (k == 4)
		{
			threads = count_own ("task");
			files = count_own ("fd");
		}
	}
	g_test_message ("%u threads and %u files after 5 rounds, %u and %u after 17", threads, files, count_own ("task"), count_own ("fd"));
	/* threads that GLib keeps for a while come and go; what a level leaves behind
	 * does not */
	for (k = 0; k < 3000 && count_own ("task") > threads + 1; k++)
		g_usleep (10000);
	g_assert_cmpuint (count_own ("task"), <=, threads + 1);
	g_assert_cmpuint (count_own ("fd"), <=, files + 1);
}

static const Case cases[] = {
	{ "/air/limits/impact/heavy", test_impact_heavy },
	{ "/air/limits/impact/broken", test_impact_broken },
	{ "/air/limits/impact/floor", test_impact_floor },
	{ "/air/limits/impact/crate", test_impact_crate },
	{ "/air/limits/impact/through", test_impact_through },
	{ "/air/limits/pulse/broken", test_pulse_broken },
	{ "/air/limits/field/far", test_field_far },
	{ "/air/limits/field/new-rate", test_field_new_rate },
	{ "/air/limits/microphone/huge", test_microphone_huge },
	{ "/air/limits/microphone/scale", test_microphone_scale },
	{ "/air/limits/microphone/threads", test_microphone_threads },
	{ "/air/limits/shell/crack", test_shell_crack },
	{ "/air/limits/weapon/files", test_weapon_files },
	{ "/air/limits/weapon/no-blast", test_no_blast },
	{ "/air/limits/gun/through", test_gun_through },
	{ "/air/limits/gun/spent", test_gun_spent },
	{ "/air/limits/gun/next-level", test_gun_next_level },
	{ "/air/limits/gun/gone", test_gun_gone },
	{ "/air/limits/contacts/heap", test_contacts_heap },
	{ "/air/limits/contacts/time", test_contacts_time },
	{ "/air/limits/contacts/speed", test_contacts_speed },
	{ "/air/limits/contacts/again", test_contacts_again },
	{ "/air/limits/blast/broken", test_blast_broken },
	{ "/air/limits/blast/corners", test_blast_corners },
	{ "/air/limits/blast/crowd", test_blast_crowd },
	{ "/air/limits/blast/list", test_blast_list },
	{ "/air/limits/charge/gone", test_charge_gone },
	{ "/air/limits/levels", test_levels }
};

int
main (int    argc,
      char **argv)
{
	guint i;

	g_test_init (&argc, &argv, NULL);
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
		g_test_add_data_func (cases[i].path, &cases[i], run_case);
	return g_test_run ();
}
