/* test-flesh.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Flesh on the bones of examples/photoreal-game: how thick, how it swings, is pressed, takes
 * a part of falls, and all of that against what is measured of people.  How far off each
 * number may be is in lrg-flesh-numbers.h and was written down before there was any flesh.
 */

#include "lrg-flesh-numbers.h"
#include "lrg-living-scene.h"
#include "lrg-physics-check.h"

#define STEP (1.0 / 60.0)

static LrgRig *
people_rig (void)
{
	g_autofree gchar *path = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "photoreal-game", "people", "person.rig.yaml", NULL);
	g_autoptr(GError) error = NULL;
	LrgRig           *rig = lrg_rig_new_from_file (path, &error);

	g_assert_no_error (error);
	return rig;
}

static LrgFlesh *
flesh_of (gdouble mass,
          gdouble female)
{
	g_autoptr(LrgRig) rig = people_rig ();
	g_autoptr(GError) error = NULL;
	LrgFlesh         *flesh = lrg_flesh_new (rig, mass, female, &error);

	g_assert_no_error (error);
	return flesh;
}

/* all bones where they were made, @up higher and turned by @pitch about z */
static void
stand (gfloat  *palette,
       guint    n,
       gdouble  x,
       gdouble  up,
       gdouble  pitch)
{
	const gfloat c = cosf ((gfloat) pitch), s = sinf ((gfloat) pitch);
	guint        i;

	for (i = 0; i < n; i++)
	{
		gfloat *m = palette + 16 * i;

		memset (m, 0, 16 * sizeof *m);
		m[0] = c;
		m[1] = s;
		m[4] = -s;
		m[5] = c;
		m[10] = m[15] = 1.0f;
		m[12] = (gfloat) x;
		m[13] = (gfloat) up;
	}
}

static guint
bones_of (void)
{
	g_autoptr(LrgRig) rig = people_rig ();

	return lrg_rig_get_n_bones (rig);
}

/* the column of a region whose skin looks most along a way, near a height */
static guint
pad_of (LrgFlesh    *flesh,
        const gchar *region,
        gfloat       x,
        gfloat       y,
        gfloat       z,
        gfloat       height)
{
	gfloat best = -G_MAXFLOAT;
	guint  at = G_MAXUINT, i;

	for (i = 0; i < lrg_flesh_get_n_pads (flesh); i++)
	{
		LrgFleshPad pad;
		gfloat      good;

		g_assert_true (lrg_flesh_get_pad (flesh, i, &pad));
		if (!g_str_equal (pad.region, region))
			continue;
		good = pad.normal[0] * x + pad.normal[1] * y + pad.normal[2] * z - 4.0f * fabsf (pad.rest[1] - height);
		if (good > best)
		{
			best = good;
			at = i;
		}
	}
	g_assert_cmpuint (at, !=, G_MAXUINT);
	return at;
}

/* ==== what it is ==== */

static void
test_build (void)
{
	const gdouble mass[3] = { 58.0, 75.0, 110.0 };
	gfloat        last = 0.0f;
	guint         i, k;

	/* the table that it is from */
	g_assert_cmpfloat_with_epsilon (lrg_flesh_get_fat_thickness ("belly", 22.0, 1.0), 0.0175, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_flesh_get_fat_thickness ("belly", 33.0, 0.0), 0.0400, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_flesh_get_fat_thickness ("thigh", 27.5, 0.0), 0.0089, 1e-9);
	g_assert_cmpfloat (lrg_flesh_get_fat_thickness ("ear", 27.5, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_flesh_get_fat_thickness ("belly", 12.0, 0.0), >=, 0.002);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgFlesh) flesh = flesh_of (mass[i], 0.0);
		LrgFleshPad         pad;

		g_assert_cmpuint (lrg_flesh_get_n_pads (flesh), >, 200);
		/* less than half of somebody can swing */
		g_assert_cmpfloat (lrg_flesh_get_mass (flesh), >, 0.10 * mass[i]);
		g_assert_cmpfloat (lrg_flesh_get_mass (flesh), <, 0.55 * mass[i]);
		g_test_message ("%.0f kg: %u columns, %.1f kg of flesh", mass[i], lrg_flesh_get_n_pads (flesh), lrg_flesh_get_mass (flesh));
		lrg_flesh_get_pad (flesh, pad_of (flesh, "belly", 1, 0, 0, 1.1f), &pad);
		g_assert_cmpfloat (pad.fat, >, last);
		last = pad.fat;
		if (g_test_verbose ())
			for (k = 0; k < lrg_flesh_get_n_pads (flesh); k++)
			{
				lrg_flesh_get_pad (flesh, k, &pad);
				g_test_message ("%3u %-12s at %6.3f %6.3f %6.3f  fat %4.1f muscle %5.1f mm  %5.1f cm2 %5.0f g  %4.1f Hz %4.1f 1/s", k, pad.region, pad.rest[0], pad.rest[1], pad.rest[2],
				                1000.0 * pad.fat, 1000.0 * pad.muscle, 1e4 * pad.area, 1000.0 * pad.mass, pad.frequency, pad.dies);
			}
	}
	/* nothing at the front of the chest and of the pelvis */
	{
		g_autoptr(LrgFlesh) flesh = flesh_of (90.0, 1.0);

		for (i = 0; i < lrg_flesh_get_n_pads (flesh); i++)
		{
			LrgFleshPad pad;

			lrg_flesh_get_pad (flesh, i, &pad);
			if (g_str_equal (pad.region, "chest") || g_str_equal (pad.region, "hip"))
				g_assert_cmpfloat (pad.normal[0], <, 0.4f);
		}
	}
}

/* ==== how it swings ==== */

typedef struct
{
	gdouble hertz;
	gdouble dies;        /* 1/s of its power */
} Ring;

/* A tap on a column of somebody whose bones stand still; @across: into it, else along it */
static Ring
tap (LrgFlesh *flesh,
     guint     at,
     gboolean  across)
{
	const guint        n = bones_of ();
	g_autofree gfloat *palette = g_new (gfloat, 16 * n);
	const gdouble      dt = 1.0 / 960.0;
	gfloat             impulse[3];
	gdouble            seen[960], crossings[16], peaks[16];
	guint              n_crossings = 0, n_peaks = 0, i, k;
	LrgFleshPad        pad;
	Ring               ring = { 0.0, 0.0 };

	stand (palette, n, 0.0, 0.0, 0.0);
	lrg_flesh_settle (flesh);
	for (i = 0; i < 4; i++)
		lrg_flesh_step (flesh, palette, n, NULL, dt);
	lrg_flesh_get_pad (flesh, at, &pad);
	for (k = 0; k < 3; k++)
		impulse[k] = across ? -0.02f * pad.normal[k] : k == 1 ? -0.02f : 0.0f;
	lrg_flesh_hit (flesh, pad.rest, impulse);
	for (i = 0; i < G_N_ELEMENTS (seen); i++)
	{
		lrg_flesh_step (flesh, palette, n, NULL, dt);
		lrg_flesh_get_pad (flesh, at, &pad);
		seen[i] = across ? pad.moved[0] * pad.normal[0] + pad.moved[1] * pad.normal[1] + pad.moved[2] * pad.normal[2] : pad.moved[1];
		if (i > 0 && seen[i] * seen[i - 1] < 0.0 && n_crossings < 16)
			crossings[n_crossings++] = i - seen[i] / (seen[i] - seen[i - 1]);
		if (i > 1 && fabs (seen[i - 1]) > fabs (seen[i]) && fabs (seen[i - 1]) >= fabs (seen[i - 2]) && n_peaks < 16)
			peaks[n_peaks++] = fabs (seen[i - 1]);
	}
	g_assert_cmpuint (n_crossings, >=, 2);
	g_assert_cmpuint (n_peaks, >=, 2);
	ring.hertz = 0.5 / ((crossings[1] - crossings[0]) * dt);
	/* from one side to the other it lost this much; power goes with the square */
	ring.dies = 2.0 * log (peaks[0] / peaks[1]) * 2.0 * ring.hertz;
	return ring;
}

/* What the calf does after a heel strike: all of the leg gets a jolt along the shank of 30 ms
 * and 5 g, and rings.  (In the source it is running people.) */
static Ring
jolt (LrgFlesh *flesh,
      guint     at)
{
	const guint        n = bones_of ();
	g_autofree gfloat *palette = g_new (gfloat, 16 * n);
	const gdouble      dt = 1.0 / 960.0;
	gdouble            up = 0.0, v = 0.0, was = 0.0, crossings[4], peak = 0.0, peaks[4] = { 0.0, 0.0, 0.0, 0.0 };
	guint              n_crossings = 0, i;
	Ring               ring;

	lrg_flesh_settle (flesh);
	for (i = 0; i < 1200 && n_crossings < 4; i++)
	{
		const gdouble t = i * dt;
		const gdouble a = t < 0.03 ? 5.0 * 9.81 * sin (G_PI * t / 0.03) : 0.0;
		LrgFleshPad   pad;

		v += a * dt;
		up += v * dt;
		stand (palette, n, 0.0, up, 0.0);
		lrg_flesh_step (flesh, palette, n, NULL, dt);
		lrg_flesh_get_pad (flesh, at, &pad);
		if (t > 0.03)
		{
			if (pad.moved[1] * was < 0.0)
			{
				crossings[n_crossings] = t;
				peaks[n_crossings++] = peak;
				peak = 0.0;
			}
			peak = MAX (peak, fabs (pad.moved[1]));
		}
		was = pad.moved[1];
	}
	g_assert_cmpuint (n_crossings, >=, 3);
	ring.hertz = 0.5 / (crossings[1] - crossings[0]);
	ring.dies = 2.0 * log (peaks[1] / peaks[2]) * 2.0 * ring.hertz;
	return ring;
}

static void
test_numbers_swing (void)
{
	g_autoptr(LrgFlesh) flesh = flesh_of (75.0, 0.0);
	const guint         thigh = pad_of (flesh, "thigh.L", 1, 0, 0, 0.70f);
	const guint         calf = pad_of (flesh, "calf.L", -1, 0, 0, 0.36f);
	Ring                relaxed, tensed, below, along;

	relaxed = tap (flesh, thigh, TRUE);
	along = tap (flesh, thigh, FALSE);
	below = jolt (flesh, calf);
	lrg_flesh_set_tension (flesh, "thigh.*", 1.0);
	tensed = tap (flesh, thigh, TRUE);
	g_test_message ("thigh %.2f Hz across, %.2f along, tensed %.2f; calf %.2f Hz, dies %.1f 1/s", relaxed.hertz, along.hertz, tensed.hertz, below.hertz, below.dies);
	physics_check ("flesh", "a relaxed thigh swings after a tap", "Gavronski et al. 2007, told by Front Bioeng 2025", "Hz", FLESH_THIGH_RELAXED, relaxed.hertz, FLESH_THIGH_RELAXED_ALLOWED);
	physics_off ("flesh", "a tensed thigh swings after a tap", "Gavronski et al. 2007, told by Front Bioeng 2025", "Hz", FLESH_THIGH_TENSED, tensed.hertz, FLESH_THIGH_TENSED_ALLOWED, 14.0);
	physics_check ("flesh", "a calf swings after the heel strikes", "Behling et al. 2021", "Hz", FLESH_CALF, below.hertz, FLESH_CALF_ALLOWED);
	physics_off ("flesh", "power of that dies away (goes in as swing-loss)", "Behling et al. 2021", "1/s", FLESH_CALF_DIES, below.dies, FLESH_CALF_DIES_ALLOWED, 30.0);
}

/* ==== pressed, with bones that stay where they are ==== */

static void
place (gfloat *m,
       gfloat  x,
       gfloat  y,
       gfloat  z)
{
	memset (m, 0, 16 * sizeof *m);
	m[0] = m[5] = m[10] = m[15] = 1.0f;
	m[12] = x;
	m[13] = y;
	m[14] = z;
}

/* the largest share of its thickness any column of a region has lost */
static gdouble
pressed_most (LrgFlesh    *flesh,
              const gchar *region)
{
	gdouble most = 0.0;
	guint   i;

	for (i = 0; i < lrg_flesh_get_n_pads (flesh); i++)
	{
		LrgFleshPad pad;

		lrg_flesh_get_pad (flesh, i, &pad);
		if (g_str_equal (pad.region, region))
			most = MAX (most, pad.pressed);
	}
	return most;
}

static gboolean
is_limb (guint bone)
{
	static const gchar *const names[] = { "upper_leg", "lower_leg", "foot", "toes", "upper_arm", "lower_arm", "hand", "lower_arm_twist" };
	g_autoptr(LrgRig)         rig = people_rig ();
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autofree gchar *left = g_strconcat (names[i], ".L", NULL);
		g_autofree gchar *right = g_strconcat (names[i], ".R", NULL);

		if (lrg_rig_find_bone (rig, left) == (gint) bone || lrg_rig_find_bone (rig, right) == (gint) bone)
			return TRUE;
	}
	return FALSE;
}

/* A plate comes up below somebody until it bears @load N; how flat that makes the seat. */
static gdouble
sit_on (LrgFlesh *flesh,
        gdouble   load)
{
	g_autoptr(LrgPhysicsShape) plate = lrg_physics_shape_new_box (0.2f, 0.02f, 0.3f);
	const guint                n = bones_of ();
	g_autofree gfloat         *palette = g_new (gfloat, 16 * n);
	gdouble                    low = 0.70, high = 0.86;
	gfloat                     m[16], push[3];
	guint                      presser, i, k;

	/* legs and arms are out of the way: ahead, as of somebody who sits, and off the plate */
	stand (palette, n, 0.0, 0.0, 0.0);
	for (i = 0; i < n; i++)
		if (is_limb (i))
			palette[16 * i + 12] = 3.0f;
	place (m, 0.0f, (gfloat) low, 0.0f);
	lrg_flesh_settle (flesh);
	presser = lrg_flesh_add_presser (flesh, plate, m);
	for (i = 0; i < 20; i++)
	{
		const gdouble middle = 0.5 * (low + high);

		place (m, 0.0f, (gfloat) middle - 0.02f, 0.0f);
		g_assert_true (lrg_flesh_move_presser (flesh, presser, m));
		for (k = 0; k < 4; k++)
			lrg_flesh_step (flesh, palette, n, NULL, 0.05);
		g_assert_true (lrg_flesh_get_presser_push (flesh, presser, push));
		if (-push[1] > load)
			high = middle;
		else
			low = middle;
	}
	g_assert_true (lrg_flesh_remove_presser (flesh, presser));
	return pressed_most (flesh, "hip");
}

static void
test_numbers_seat (void)
{
	g_autoptr(LrgFlesh) flesh = flesh_of (75.0, 0.5);
	const gdouble       some = 100.0 * sit_on (flesh, 21.0 * 9.81);
	/* trunk, head and arms are some 60 % of a body, and the seat bears most of them */
	const gdouble       all = 100.0 * sit_on (flesh, 0.6 * 75.0 * 9.81);

	physics_off ("flesh", "thickness a seat loses under 21 kg", "Mogale et al. 2023", "%", FLESH_SEAT_21, some, FLESH_SEAT_21_ALLOWED, 25.0);
	physics_check ("flesh", "thickness a seat loses sitting upright", "Mogale et al. 2023", "%", FLESH_SEAT_SITS, all, FLESH_SEAT_SITS_ALLOWED);
}

/* ==== with the bones in physics ==== */

typedef struct
{
	LrgRig           *rig;
	LrgPhysicsAsset  *asset;
	LrgDynamicsWorld *world;
	LrgSkeleton      *skeleton;
	LrgRagdoll       *ragdoll;
	LrgLivingBody    *body;       /* nullable */
	LrgFlesh         *flesh;      /* nullable */
	guint             floor;
} Man;

typedef struct
{
	gdouble  mass;
	gdouble  high;                /* m */
	gdouble  turn[3];             /* rad about z, then about x */
	gboolean lives;
	gboolean flesh;
	gboolean floor;
} Setup;

/* both arms straight ahead, so that nobody lies on them */
static void
arms_ahead (LrgSkeleton *skeleton)
{
	static const gchar *const arms[2] = { "upper_arm.L", "upper_arm.R" };
	guint i, k;

	for (i = 0; i < 2; i++)
	{
		LrgBone     *bone = lrg_skeleton_get_bone_by_name (skeleton, arms[i]);
		LrgBonePose  pose = *lrg_bone_get_local_pose (bone);
		/* from where they hang to x */
		const gfloat hangs[3] = { 0.0f, -0.82f, i == 0 ? -0.57f : 0.57f };
		gfloat       q[4] = { 0.0f, hangs[2], -hangs[1], 1.0f }, l = 0.0f;

		for (k = 0; k < 4; k++)
			l += q[k] * q[k];
		pose.rotation_x = q[0] / sqrtf (l);
		pose.rotation_y = q[1] / sqrtf (l);
		pose.rotation_z = q[2] / sqrtf (l);
		pose.rotation_w = q[3] / sqrtf (l);
		lrg_bone_set_local_pose (bone, &pose);
	}
	lrg_skeleton_calculate_world_poses (skeleton);
}

static void
man_begin (Man         *man,
           const Setup *how)
{
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (20.0f, 0.5f, 20.0f);
	const gfloat               gravity[3] = { 0.0f, -9.81f, 0.0f }, under[3] = { 0.0f, -0.5f, 0.0f };
	const gfloat               a = 0.5f * (gfloat) how->turn[0], b = 0.5f * (gfloat) how->turn[1];
	LrgBonePose                root;

	memset (man, 0, sizeof *man);
	man->rig = people_rig ();
	man->asset = lrg_physics_asset_new_for_person (man->rig, how->mass, 0.0, &error);
	g_assert_no_error (error);
	man->world = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (man->world, gravity, NULL);
	if (how->floor)
	{
		lrg_dynamics_world_add_body (man->world, box, LRG_DYNAMICS_BODY_STATIC, 0.0f, under, NULL, &man->floor, NULL);
		lrg_dynamics_world_set_body_material (man->world, man->floor, 0.8f, 0.0f, NULL);
	}
	man->skeleton = lrg_rig_create_skeleton (man->rig);
	if (!how->lives && how->floor)
		arms_ahead (man->skeleton);
	man->ragdoll = lrg_ragdoll_new (man->asset, man->skeleton, &error);
	g_assert_no_error (error);
	lrg_bone_pose_set_identity (&root);
	root.position_y = (gfloat) how->high;
	root.rotation_x = sinf (b) * cosf (a);
	root.rotation_y = -sinf (b) * sinf (a);
	root.rotation_z = cosf (b) * sinf (a);
	root.rotation_w = cosf (b) * cosf (a);
	lrg_ragdoll_set_root_transform (man->ragdoll, &root);
	g_assert_true (lrg_ragdoll_add_to_world (man->ragdoll, man->world, &error));
	if (how->lives)
	{
		man->body = lrg_living_body_new (man->ragdoll, &error);
		g_assert_no_error (error);
	}
	if (how->flesh)
	{
		man->flesh = lrg_flesh_new (man->rig, how->mass, 0.0, &error);
		g_assert_no_error (error);
		lrg_flesh_set_ragdoll (man->flesh, man->ragdoll);
	}
}

static void
man_step (Man *man)
{
	if (man->flesh != NULL)
		lrg_flesh_step (man->flesh, NULL, 0, NULL, STEP);
	lrg_dynamics_world_step (man->world, (gfloat) STEP, NULL, NULL);
}

static void
man_end (Man *man)
{
	g_clear_object (&man->flesh);
	g_clear_object (&man->body);
	g_clear_object (&man->ragdoll);
	g_clear_object (&man->skeleton);
	g_clear_object (&man->world);
	g_clear_object (&man->asset);
	g_clear_object (&man->rig);
}

/* momentum of all bodies of the world, and the mass of them */
static gdouble
momentum_of (Man     *man,
             gdouble *out)
{
	gdouble mass = 0.0;
	guint   i, k;

	out[0] = out[1] = out[2] = 0.0;
	for (i = 0; i < lrg_ragdoll_get_part_count (man->ragdoll); i++)
	{
		const guint  id = lrg_ragdoll_get_body (man->ragdoll, i);
		const gfloat m = lrg_dynamics_world_get_mass (man->world, id);
		gfloat       v[3];

		lrg_dynamics_world_get_linear_velocity (man->world, id, v, NULL);
		mass += m;
		for (k = 0; k < 3; k++)
			out[k] += m * v[k];
	}
	return mass;
}

/* N that the ground gives: what the momentum of bodies does beside gravity, over a time */
static gdouble
fall (const Setup *how,
      guint        steps,
      gdouble     *out_rest,
      gdouble     *out_deep,
      gdouble     *out_speed)
{
	Man     man;
	gdouble before[3], now[3], mass, most = 0.0, sum = 0.0;
	guint   i;

	man_begin (&man, how);
	mass = momentum_of (&man, before);
	*out_deep = 0.0;
	*out_speed = 0.0;
	for (i = 0; i < steps; i++)
	{
		gdouble push;

		man_step (&man);
		(void) momentum_of (&man, now);
		push = (now[1] - before[1]) / STEP + mass * 9.81;
		most = MAX (most, push);
		if (i + 60 >= steps)
			sum += push / 60.0;
		*out_speed = sqrt (now[0] * now[0] + now[1] * now[1] + now[2] * now[2]) / mass;
		if (man.flesh != NULL)
			*out_deep = MAX (*out_deep, pressed_most (man.flesh, "hip"));
		memcpy (before, now, sizeof before);
	}
	*out_rest = sum;
	man_end (&man);
	return most;
}

/* Limp people on their side, back and front: they come to rest on their flesh, and all of it
 * bears what they weigh, no more and no less. */
static void
test_lie (void)
{
	static const gdouble turns[3][2] = { { 0.0, G_PI / 2.0 }, { G_PI / 2.0, 0.0 }, { -G_PI / 2.0, 0.0 } };
	static const gchar *const names[3] = { "side", "back", "front" };
	guint i, k;

	for (i = 0; i < 3; i++)
		for (k = 0; k < 2; k++)
		{
			const Setup how = { 75.0, i == 0 ? 0.45 : 0.30, { turns[i][0], turns[i][1], 0.0 }, FALSE, k == 1, TRUE };
			gdouble     rest, deep, speed, most;

			most = fall (&how, 360, &rest, &deep, &speed);
			g_test_message ("on the %s, %s flesh: at most %.0f N, at rest %.1f N, seat %.0f %%, %.4f m/s", names[i], k == 1 ? "with" : "without", most, rest, 100.0 * deep, speed);
			g_assert_cmpfloat (fabs (rest - 75.0 * 9.81), <, 0.03 * 75.0 * 9.81);
			g_assert_cmpfloat (speed, <, 0.03);
		}
}

/* How far the belly goes up and down against the spine in a jump of 35 cm out of the knees:
 * down with 6 m/s2 for 0.2 s, up with 15, 0.53 s in the air, and down onto legs that brake with
 * 26 m/s2. */
static gdouble
jump (LrgFlesh *flesh,
      guint     at)
{
	const guint        n = bones_of ();
	g_autofree gfloat *palette = g_new (gfloat, 16 * n);
	gdouble            up = 0.0, v = 0.0, low = 0.0, high = 0.0;
	guint              i;

	lrg_flesh_settle (flesh);
	for (i = 0; i < 240 * 2; i++)
	{
		const gdouble dt = 1.0 / 240.0, t = i * dt;
		const gdouble a = t < 0.2 ? -6.0 : t < 0.455 ? 15.0 : t < 0.989 ? -9.81 : v < 0.0 ? 26.0 : 0.0;
		LrgFleshPad   pad;

		v = t > 0.989 && v >= 0.0 ? 0.0 : v + a * dt;
		up += v * dt;
		stand (palette, n, 0.0, up, 0.0);
		lrg_flesh_step (flesh, palette, n, NULL, dt);
		lrg_flesh_get_pad (flesh, at, &pad);
		low = MIN (low, pad.moved[1]);
		high = MAX (high, pad.moved[1]);
	}
	return high - low;
}

static void
test_numbers_belly (void)
{
	g_autoptr(LrgFlesh) flesh = flesh_of (75.0, 0.0);
	const guint         at = pad_of (flesh, "belly", 1, 0, 0, 1.10f);
	const Ring          ring = jolt (flesh, at);
	const gdouble       far = 1000.0 * jump (flesh, at);

	physics_off ("flesh", "a belly goes up and down", "Matsumoto 1999: standing people, 4 to 6 Hz", "Hz", FLESH_BELLY, ring.hertz, FLESH_BELLY_ALLOWED, 2.0);
	physics_check ("flesh", "way of the belly in a jump of 0.35 m", "Cazzola et al.: bowels", "mm", FLESH_BOWELS, far, FLESH_BOWELS_ALLOWED);
}

/* The hip of somebody limp who lies on the side and is let fall by 5 cm: what the pelvis gets
 * from below, and how deep the flesh goes. */
static gdouble
hip_falls (gboolean  flesh,
           gdouble   dt,
           gdouble   high,
           gdouble  *out_share)
{
	/* the widest place of somebody on the side is the shoulder; level, by a limp body */
	const Setup how = { 75.0, 0.225 + high, { 0.0, G_PI / 2.0, 0.0 }, FALSE, flesh, TRUE };
	Man         man;
	gfloat      before[3], now[3], mass;
	gdouble     most = 0.0;
	guint       i, hips;

	man_begin (&man, &how);
	g_assert_true (lrg_dynamics_world_set_step_limits (man.world, (gfloat) dt, 4, NULL));
	hips = lrg_ragdoll_get_body (man.ragdoll, (guint) lrg_physics_asset_find_part (man.asset, "hips"));
	mass = lrg_dynamics_world_get_mass (man.world, hips);
	*out_share = 0.0;
	lrg_dynamics_world_get_linear_velocity (man.world, hips, before, NULL);
	for (i = 0; i * dt < 0.6; i++)
	{
		if (man.flesh != NULL)
			lrg_flesh_step (man.flesh, NULL, 0, NULL, dt);
		lrg_dynamics_world_step (man.world, (gfloat) dt, NULL, NULL);
		lrg_dynamics_world_get_linear_velocity (man.world, hips, now, NULL);
		most = MAX (most, mass * ((now[1] - before[1]) / dt + 9.81));
		memcpy (before, now, sizeof before);
		if (man.flesh != NULL)
			*out_share = MAX (*out_share, pressed_most (man.flesh, "hip"));
	}
	man_end (&man);
	return most;
}

/* N on a plate that comes against the side of the hip as fast as after a fall of 5 cm, and
 * stops @deep m in it */
static gdouble
hip_pressed (LrgFlesh *flesh,
             gdouble   deep)
{
	g_autoptr(LrgPhysicsShape) plate = lrg_physics_shape_new_box (0.3f, 0.15f, 0.02f);
	const guint                n = bones_of ();
	g_autofree gfloat         *palette = g_new (gfloat, 16 * n);
	const gdouble              speed = sqrt (2.0 * 9.81 * 0.05), time = 0.5 * G_PI * deep / speed, dt = 1.0 / 480.0;
	gdouble                    most = 0.0, t, out = 0.0;
	gfloat                     m[16], push[3];
	guint                      presser, i;

	for (i = 0; i < lrg_flesh_get_n_pads (flesh); i++)
	{
		LrgFleshPad pad;

		lrg_flesh_get_pad (flesh, i, &pad);
		if (g_str_equal (pad.region, "hip"))
			out = MAX (out, pad.rest[2]);
	}
	stand (palette, n, 0.0, 0.0, 0.0);
	for (i = 0; i < n; i++)
		if (is_limb (i))
			palette[16 * i + 12] = 3.0f;
	place (m, 0.0f, 0.95f, (gfloat) out + 0.0201f);
	lrg_flesh_settle (flesh);
	presser = lrg_flesh_add_presser (flesh, plate, m);
	lrg_flesh_step (flesh, palette, n, NULL, dt);
	for (t = dt; t <= time; t += dt)
	{
		place (m, 0.0f, 0.95f, (gfloat) (out + 0.02 - deep * sin (0.5 * G_PI * t / time)));
		lrg_flesh_move_presser (flesh, presser, m);
		lrg_flesh_step (flesh, palette, n, NULL, dt);
		lrg_flesh_get_presser_push (flesh, presser, push);
		most = MAX (most, push[2]);
	}
	lrg_flesh_remove_presser (flesh, presser);
	return most;
}

static void
test_numbers_hip (void)
{
	g_autoptr(LrgFlesh) flesh = flesh_of (75.0, 0.5);
	gdouble             pushes[3][2];
	guint               i, k;

	physics_off ("flesh", "side of the hip, 26.3 mm deep after a fall of 5 cm", "Pubmed 20398905", "N", FLESH_HIP, hip_pressed (flesh, FLESH_HIP_DEEP), FLESH_HIP_ALLOWED, 3500.0);
	for (i = 0; i < 3; i++)
		for (k = 0; k < 2; k++)
		{
			const gdouble dt = i == 0 ? 1.0 / 60.0 : i == 1 ? 1.0 / 240.0 : 1.0 / 960.0;
			gdouble       share;
			const gdouble push = pushes[i][k] = hip_falls (k == 1, dt, 0.0, &share);

			g_test_message ("hip, %s, steps of 1/%.0f: %.0f N, %.0f %%", k == 1 ? "flesh" : "bare", 1.0 / dt, push, 100.0 * share);
		}
	/* bone on a floor stops in one step, whatever that is: ten times the steps, ten times the
	 * force.  Flesh takes its time, and the force is one of the fall. */
	g_assert_cmpfloat (pushes[2][0], >, 5.0 * pushes[0][0]);
	g_assert_cmpfloat (pushes[2][1], <, 1.6 * pushes[0][1]);
	g_assert_cmpfloat (pushes[2][1], <, 0.25 * pushes[2][0]);
}

/* Landings on both feet, as test-living.c has them. */
static gdouble
land (gdouble  high,
      gboolean flesh,
      gboolean *out_stood)
{
	const Setup how = { 75.0, high, { 0.0, 0.0, 0.0 }, TRUE, flesh, TRUE };
	Man         man;
	gdouble     before[3], now[3], mass, most = 0.0;
	guint       i;

	man_begin (&man, &how);
	mass = momentum_of (&man, before);
	for (i = 0; i < 300; i++)
	{
		man_step (&man);
		(void) momentum_of (&man, now);
		most = MAX (most, (now[1] - before[1]) / STEP / mass + 9.81);
		memcpy (before, now, sizeof before);
	}
	*out_stood = lrg_living_body_get_state (man.body) == LRG_LIVING_STANDS || lrg_living_body_get_state (man.body) == LRG_LIVING_STEPS;
	man_end (&man);
	return most;
}

static void
test_numbers_landings (void)
{
	static const gdouble high[3] = { 0.30, 0.60, 1.28 };
	static const gdouble people[3] = { FLESH_LAND_30, FLESH_LAND_60, FLESH_LAND_128 };
	gdouble              pushes[3][2];
	guint                i, k;

	for (i = 0; i < 3; i++)
	{
		for (k = 0; k < 2; k++)
		{
			gboolean stood;

			pushes[i][k] = land (high[i], k == 1, &stood);
			g_test_message ("landing from %.2f m, %s: %.1f N/kg of %.1f, stands %d", high[i], k == 1 ? "flesh" : "bare", pushes[i][k], people[i], stood);
			g_assert_true (stood || i == 2);
		}
		/* The legs of a living body bend as published peaks have it, with the flesh of the people
		 * who jumped in them: flesh must not make them softer once more.  On its feet nobody has
		 * a column, so what it does here is its swing, and that is little. */
		g_assert_cmpfloat (fabs (pushes[i][1] - pushes[i][0]), <, 0.1 * pushes[i][0]);
	}
	physics_check ("flesh", "peak force of a landing from 0.30 m, with flesh", "Hou et al. 2005, table 1", "N/kg", FLESH_LAND_30, pushes[0][1], 0.25 * FLESH_LAND_30);
	physics_check ("flesh", "peak force of a landing from 0.60 m, with flesh", "Hou et al. 2005, table 1", "N/kg", FLESH_LAND_60, pushes[1][1], 0.25 * FLESH_LAND_60);
	/* they were gymnasts and kept their feet; ours falls from there, and who falls gives way */
	physics_off ("flesh", "peak force of a landing from 1.28 m, with flesh", "McNitt-Gray, in Niu et al. 2014", "N/kg", FLESH_LAND_128, pushes[2][1], 0.25 * FLESH_LAND_128, 35.0);
}

/* ==== a wave, a dent, a ball ==== */

/* A blow on the thigh is seen beside it later than where it was, and farther away later still. */
static void
test_wave (void)
{
	g_autoptr(LrgFlesh) flesh = flesh_of (110.0, 1.0);
	const guint         n = bones_of (), at = pad_of (flesh, "thigh.L", -1, 0, 0, 0.81f);
	g_autofree gfloat  *palette = g_new (gfloat, 16 * n);
	const gfloat        heights[3] = { 0.756f, 0.698f, 0.641f };
	guint               beside[3], when[3] = { 0, 0, 0 }, i, k;
	gdouble             most[3] = { 0.0, 0.0, 0.0 };
	LrgFleshPad         pad;
	gfloat              blow[3];

	for (k = 0; k < 3; k++)
		beside[k] = pad_of (flesh, "thigh.L", -1, 0, 0, heights[k]);
	stand (palette, n, 0.0, 0.0, 0.0);
	lrg_flesh_step (flesh, palette, n, NULL, 0.001);
	lrg_flesh_get_pad (flesh, at, &pad);
	for (k = 0; k < 3; k++)
		blow[k] = -0.1f * pad.normal[k];
	lrg_flesh_hit (flesh, pad.rest, blow);
	g_assert_false (lrg_flesh_is_quiet (flesh));
	for (i = 0; i < 120; i++)
	{
		lrg_flesh_step (flesh, palette, n, NULL, 0.001);
		for (k = 0; k < 3; k++)
		{
			gdouble far;

			lrg_flesh_get_pad (flesh, beside[k], &pad);
			far = sqrt (pad.moved[0] * pad.moved[0] + pad.moved[1] * pad.moved[1] + pad.moved[2] * pad.moved[2]);
			if (far > most[k])
			{
				most[k] = far;
				when[k] = i;
			}
		}
	}
	g_test_message ("a wave: %.2f mm after %u ms, %.2f after %u, %.2f after %u", 1000.0 * most[0], when[0], 1000.0 * most[1], when[1], 1000.0 * most[2], when[2]);
	for (k = 1; k < 3; k++)
	{
		g_assert_cmpuint (when[k], >, when[k - 1]);
		g_assert_cmpfloat (most[k], <, most[k - 1]);
		g_assert_cmpfloat (most[k], >, 0.0);
	}
	for (i = 0; i < 180; i++)
		lrg_flesh_step (flesh, palette, n, NULL, STEP);
	g_assert_true (lrg_flesh_is_quiet (flesh));
}

/* A fist against the belly: less deep and harder when that is tensed; the skin is never in
 * the fist, comes out beside it, and all of it comes back. */
static void
test_dent (void)
{
	g_autoptr(LrgFlesh)        flesh = flesh_of (75.0, 0.0);
	g_autoptr(LrgPhysicsShape) fist = lrg_physics_shape_new_sphere (0.05f);
	const guint                n = bones_of (), at = pad_of (flesh, "belly", 1, 0, 0, 1.13f);
	g_autofree gfloat         *palette = g_new (gfloat, 16 * n);
	gfloat                     m[16], push[2][3], rest[3 * 441], moved[3 * 441];
	guint                      presser, i, k, a, b;
	gdouble                    beyond = 0.0, beside = 0.0;
	LrgFleshPad                pad;

	stand (palette, n, 0.0, 0.0, 0.0);
	lrg_flesh_get_pad (flesh, at, &pad);
	for (k = 0; k < 2; k++)
	{
		lrg_flesh_set_tension (flesh, "belly", k);
		lrg_flesh_settle (flesh);
		place (m, pad.rest[0] + 0.05f - 0.04f, pad.rest[1], pad.rest[2]);
		presser = lrg_flesh_add_presser (flesh, fist, m);
		for (i = 0; i < 60; i++)
			lrg_flesh_step (flesh, palette, n, NULL, STEP);
		g_assert_true (lrg_flesh_get_presser_push (flesh, presser, push[k]));
		if (k == 0)
		{
			/* the skin of the belly, as a grid */
			for (a = 0; a < 21; a++)
				for (b = 0; b < 21; b++)
				{
					gfloat *p = rest + 3 * (21 * a + b);

					p[1] = pad.rest[1] - 0.06f + 0.006f * a;
					p[2] = pad.rest[2] - 0.06f + 0.006f * b;
					p[0] = pad.rest[0] - 0.107f + 0.107f * sqrtf (MAX (1.0f - p[2] * p[2] / (0.149f * 0.149f), 0.0f));
				}
			lrg_flesh_move_points (flesh, rest, moved, G_N_ELEMENTS (rest), 0.0);
			for (i = 0; i < 441; i++)
			{
				const gfloat d[3] = { moved[3 * i] - m[12], moved[3 * i + 1] - m[13], moved[3 * i + 2] - m[14] };

				beyond = MAX (beyond, 0.05 - sqrt (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
			}
			lrg_flesh_get_pad (flesh, at + 1, &pad);
			beside = pad.moved[0] * pad.normal[0] + pad.moved[2] * pad.normal[2];
			/* without what is pressed out of the way */
			lrg_flesh_set_setting (flesh, "bulges", 0.0);
			for (i = 0; i < 60; i++)
				lrg_flesh_step (flesh, palette, n, NULL, STEP);
			lrg_flesh_get_pad (flesh, at + 1, &pad);
			beside -= pad.moved[0] * pad.normal[0] + pad.moved[2] * pad.normal[2];
			lrg_flesh_set_setting (flesh, "bulges", 1.0);
			lrg_flesh_get_pad (flesh, at, &pad);
			g_test_message ("a fist 40 mm deep: %.0f N; the skin is %.1f mm in it at most, and comes out by %.1f mm beside it", push[0][0], 1000.0 * beyond, 1000.0 * beside);
			g_assert_cmpfloat (beyond, <, 0.004);
			g_assert_cmpfloat (beside, >, 0.0005);
		}
		g_assert_true (lrg_flesh_remove_presser (flesh, presser));
	}
	g_test_message ("tensed: %.0f N", push[1][0]);
	g_assert_cmpfloat (push[0][0], >, 1.0);
	g_assert_cmpfloat (push[1][0], >, 2.0 * push[0][0]);
	for (i = 0; i < 300; i++)
		lrg_flesh_step (flesh, palette, n, NULL, STEP);
	g_assert_true (lrg_flesh_is_quiet (flesh));
	g_assert_false (lrg_flesh_remove_presser (flesh, presser));
	g_assert_false (lrg_flesh_move_presser (flesh, presser, m));
	g_assert_false (lrg_flesh_get_presser_push (flesh, presser, push[0]));
}

/* A ball against the belly of somebody who floats: both together keep the momentum the ball
 * came with, and it comes back slower than from bones. */
static void
test_ball (void)
{
	const Setup how = { 75.0, 0.0, { 0.0, 0.0, 0.0 }, FALSE, TRUE, FALSE };
	const gfloat still[3] = { 0.0f, 0.0f, 0.0f }, at[3] = { 0.6f, 1.12f, 0.0f }, v[3] = { -6.0f, 0.0f, 0.0f };
	g_autoptr(LrgPhysicsShape) round = lrg_physics_shape_new_sphere (0.11f);
	Man     man;
	gdouble all[3], deep = 0.0;
	gfloat  now[3];
	guint   ball, i;

	man_begin (&man, &how);
	lrg_dynamics_world_set_gravity (man.world, still, NULL);
	g_assert_true (lrg_dynamics_world_add_body (man.world, round, LRG_DYNAMICS_BODY_DYNAMIC, 3.0f, at, NULL, &ball, NULL));
	lrg_dynamics_world_set_linear_velocity (man.world, ball, v, NULL);
	/* bodies lose some of their speed by themselves: not here */
	for (i = 0; i < lrg_ragdoll_get_part_count (man.ragdoll); i++)
		lrg_dynamics_world_set_damping (man.world, lrg_ragdoll_get_body (man.ragdoll, i), 0.0f, 0.0f, NULL);
	lrg_dynamics_world_set_damping (man.world, ball, 0.0f, 0.0f, NULL);
	for (i = 0; i < 90; i++)
	{
		man_step (&man);
		deep = MAX (deep, pressed_most (man.flesh, "belly"));
	}
	(void) momentum_of (&man, all);
	lrg_dynamics_world_get_linear_velocity (man.world, ball, now, NULL);
	g_test_message ("a ball of 3 kg at 6 m/s: %.0f %% deep, goes on with %.2f m/s; momentum %.2f of -18", 100.0 * deep, now[0], all[0] + 3.0 * now[0]);
	g_assert_cmpfloat (deep, >, 0.1);
	g_assert_cmpfloat (now[0], >, -1.5);
	g_assert_cmpfloat (now[0], <, 4.0);
	g_assert_cmpfloat (fabs (all[0] + 3.0 * now[0] + 18.0), <, 0.9);
	man_end (&man);
}

/* Who lives stands on his own feet with flesh too, and catches himself after a push. */
static void
test_stands (void)
{
	guint n, k, i, stood[2] = { 0, 0 };

	for (n = 0; n < 8; n++)
		for (k = 0; k < 2; k++)
		{
			const Setup  how = { n % 2 == 0 ? 75.0 : 95.0, 0.0, { 0.0, 0.0, 0.0 }, TRUE, k == 1, TRUE };
			const gfloat much = 10.0f * (gfloat) (n / 2u + 1u) * (gfloat) (how.mass / 75.0);
			const gfloat push[3] = { much, 0.0f, 0.0f };
			Man          man;
			gfloat       at[3];
			gboolean     up;

			man_begin (&man, &how);
			for (i = 0; i < 480; i++)
			{
				if (i == 120)
				{
					lrg_living_body_get_balance (man.body, at, NULL, NULL);
					g_assert_cmpfloat (at[1], >, 0.8f);
					g_assert_true (lrg_living_body_push (man.body, "chest", push, NULL));
				}
				man_step (&man);
			}
			lrg_living_body_get_balance (man.body, at, NULL, NULL);
			up = at[1] > 0.75f;
			stood[k] += up;
			g_test_message ("%.0f kg, %.0f N s, %s: %s, %u steps", how.mass, much, k == 1 ? "flesh" : "bare", up ? "stands" : "down", lrg_living_body_get_n_steps (man.body));
			man_end (&man);
		}
	g_assert_cmpuint (stood[1] + 1u, >=, stood[0]);
}

/* A block of rubber beside somebody who is not in physics: it presses them, for the looks. */
static void
test_soft (void)
{
	g_autoptr(LrgFlesh)     flesh = flesh_of (75.0, 0.0);
	g_autoptr(LrgSoftWorld) world = lrg_soft_world_new ();
	g_autoptr(LrgStuff)     rubber = lrg_stuff_find ("soft-rubber");
	const gfloat            size[3] = { 0.1f, 0.15f, 0.15f };
	g_autoptr(LrgSoftBody)  block = lrg_soft_body_new_box (rubber, size, 0.1);
	const guint             n = bones_of ();
	g_autofree gfloat      *palette = g_new (gfloat, 16 * n);
	gfloat                  m[16];
	guint                   i;

	g_assert_nonnull (block);
	place (m, 0.19f, 1.10f, 0.0f);
	lrg_soft_body_place (block, m);
	lrg_soft_world_add (world, LRG_SOFT_THING (block));
	stand (palette, n, 0.0, 0.0, 0.0);
	lrg_flesh_step (flesh, palette, n, NULL, STEP);
	g_assert_cmpfloat (pressed_most (flesh, "belly"), <, 0.001);
	lrg_flesh_set_soft_world (flesh, world);
	for (i = 0; i < 10; i++)
		lrg_flesh_step (flesh, palette, n, NULL, STEP);
	g_assert_cmpfloat (pressed_most (flesh, "belly"), >, 0.05);
	lrg_flesh_set_soft_world (flesh, NULL);
	for (i = 0; i < 200; i++)
		lrg_flesh_step (flesh, palette, n, NULL, STEP);
	g_assert_true (lrg_flesh_is_quiet (flesh));
}

/* ==== bytes, settings ==== */

static void
test_save (void)
{
	g_autoptr(LrgFlesh) one = flesh_of (90.0, 0.0), two = flesh_of (90.0, 0.0), other = flesh_of (60.0, 0.0);
	const guint         n = bones_of ();
	g_autofree gfloat  *palette = g_new (gfloat, 16 * n);
	g_autoptr(GBytes)   half = NULL, a = NULL, b = NULL, cut = NULL;
	g_autoptr(GError)   error = NULL;
	guint               i;

	for (i = 0; i < 60; i++)
	{
		if (i == 30)
		{
			half = lrg_flesh_save (one);
			g_assert_true (lrg_flesh_load (two, half, &error));
			g_assert_no_error (error);
		}
		stand (palette, n, 0.0, 0.1 * sin (0.4 * i), 0.0);
		lrg_flesh_step (one, palette, n, NULL, STEP);
		if (i >= 30)
			lrg_flesh_step (two, palette, n, NULL, STEP);
	}
	a = lrg_flesh_save (one);
	b = lrg_flesh_save (two);
	g_assert_true (g_bytes_equal (a, b));
	cut = g_bytes_new_from_bytes (a, 0, g_bytes_get_size (a) - 3);
	g_assert_false (lrg_flesh_load (other, cut, &error));
	g_assert_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_FORMAT);
}

static void
test_settings (void)
{
	g_autoptr(LrgFlesh)       flesh = flesh_of (75.0, 0.5);
	const gchar *const       *names = lrg_flesh_list_settings ();
	const guint               at = pad_of (flesh, "thigh.L", 1, 0, 0, 0.70f);
	LrgFleshPad               pad;
	LrgFleshPad              *copy;
	gfloat                    before;
	guint                     i;

	for (i = 0; names[i] != NULL; i++)
	{
		const gchar *unit, *meaning;
		gdouble      real;

		meaning = lrg_flesh_describe_setting (names[i], &unit, &real);
		g_assert_nonnull (meaning);
		g_assert_nonnull (unit);
		g_assert_cmpfloat (lrg_flesh_get_setting (flesh, names[i]), ==, real);
	}
	g_assert_null (lrg_flesh_describe_setting ("smell", NULL, NULL));
	g_assert_true (isnan (lrg_flesh_get_setting (flesh, "smell")));
	g_assert_false (lrg_flesh_set_setting (flesh, "smell", 1.0));
	lrg_flesh_get_pad (flesh, at, &pad);
	copy = lrg_flesh_pad_copy (&pad);
	g_assert_cmpstr (copy->region, ==, "thigh.L");
	lrg_flesh_pad_free (copy);
	before = pad.frequency;
	g_assert_cmpuint (lrg_flesh_find_pad (flesh, pad.rest), ==, at);
	g_assert_true (lrg_flesh_set_setting (flesh, "stiffness", 4.0));
	lrg_flesh_get_pad (flesh, at, &pad);
	g_assert_cmpfloat (pad.frequency, >, 1.9f * before);
	g_assert_false (lrg_flesh_get_pad (flesh, 100000, &pad));
}

/* What it costs: somebody who lies, and somebody who walks. */
static void
test_cost (void)
{
	const Setup         how = { 75.0, 0.30, { G_PI / 2.0, 0.0, 0.0 }, FALSE, TRUE, TRUE };
	g_autoptr(LrgFlesh) flesh = flesh_of (75.0, 0.0);
	const guint         n = bones_of ();
	g_autofree gfloat  *palette = g_new (gfloat, 16 * n);
	Man                 man;
	gint64              t;
	gdouble             lies, moves;
	guint               i;

	man_begin (&man, &how);
	for (i = 0; i < 120; i++)
		man_step (&man);
	t = g_get_monotonic_time ();
	for (i = 0; i < 300; i++)
		lrg_flesh_step (man.flesh, NULL, 0, NULL, STEP);
	lies = (g_get_monotonic_time () - t) / 300.0;
	man_end (&man);
	t = g_get_monotonic_time ();
	for (i = 0; i < 300; i++)
	{
		stand (palette, n, 0.0, 0.02 * sin (0.2 * i), 0.0);
		lrg_flesh_step (flesh, palette, n, NULL, STEP);
	}
	moves = (g_get_monotonic_time () - t) / 300.0;
	g_test_message ("a step: %.0f us lying on a floor, %.0f us moving", lies, moves);
	/* what it costs is told, not asserted: another machine, or valgrind, is no failure */
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/flesh/build", test_build);
	g_test_add_func ("/flesh/numbers/swing", test_numbers_swing);
	g_test_add_func ("/flesh/numbers/seat", test_numbers_seat);
	g_test_add_func ("/flesh/numbers/belly", test_numbers_belly);
	g_test_add_func ("/flesh/numbers/hip", test_numbers_hip);
	g_test_add_func ("/flesh/numbers/landings", test_numbers_landings);
	g_test_add_func ("/flesh/lie", test_lie);
	g_test_add_func ("/flesh/wave", test_wave);
	g_test_add_func ("/flesh/dent", test_dent);
	g_test_add_func ("/flesh/ball", test_ball);
	g_test_add_func ("/flesh/stands", test_stands);
	g_test_add_func ("/flesh/soft", test_soft);
	g_test_add_func ("/flesh/save", test_save);
	g_test_add_func ("/flesh/settings", test_settings);
	g_test_add_func ("/flesh/cost", test_cost);
	return g_test_run ();
}
