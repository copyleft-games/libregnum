/* test-creature-body.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGait, gait3d and the animals that come with the engine: feet that stay where they are
 * put, on slopes and steps, which gait at which speed, heads that reach the ground, bodies
 * that are built, drawn and fall.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

#define SKIP_IF_NO_DISPLAY() \
	do { \
		if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL) \
		{ \
			g_test_skip ("No display available (headless environment)"); \
			return; \
		} \
	} while (0)

static const gchar *const animals[] = { "deer", "wolf", "dog" };
static const gfloat       runs[] = { 15.0f, 16.0f, 13.0f };

static gchar *
find_body (const gchar *name,
           const gchar *ending)
{
	g_autofree gchar *file = g_strconcat (name, ending, NULL);

	return g_build_filename (g_getenv ("LRG_CREATURE_PATH"), "bodies", file, NULL);
}

static LrgGait *
make_gait (const gchar *animal)
{
	g_autofree gchar  *path = find_body (animal, ".rig.yaml");
	g_autoptr(GError)  error = NULL;
	g_autoptr(LrgRig)  rig = lrg_rig_new_from_file (path, &error);
	LrgGait           *gait;

	g_assert_no_error (error);
	gait = lrg_gait_new (rig, &error);
	g_assert_no_error (error);
	g_assert_nonnull (gait);
	return gait;
}

/* ==========================================================================
 * Ground
 * ========================================================================== */

typedef struct
{
	gfloat slope;
	gfloat step;      /* m high, every half metre */
	guint  asked;
} Ground;

static gboolean
ground_at (const gfloat *at,
           gfloat       *out_height,
           gfloat       *out_normal,
           gpointer      user_data)
{
	Ground      *ground = user_data;
	const gfloat l = sqrtf (1.0f + ground->slope * ground->slope);

	ground->asked++;
	*out_height = ground->slope * at[0] + ground->step * floorf (2.0f * at[0]);
	out_normal[0] = -ground->slope / l;
	out_normal[1] = 1.0f / l;
	out_normal[2] = 0.0f;
	return TRUE;
}

typedef struct
{
	gfloat off;        /* m that a standing foot was from the ground, at the most */
	gfloat slips;      /* m that one went in a step */
	gfloat under;      /* m that a foot in the air was under the ground */
	guint  least;      /* feet on the ground */
	guint  most;
	gfloat duty[4];
	guint  landed[4];
	guint  order[8];   /* which foot landed */
	guint  n_order;
} Walk;

/* Goes straight ahead along x at @speed for @seconds; what the first two are like does not
 * count. */
static void
walk (LrgGait *gait,
      Ground  *ground,
      gfloat   speed,
      gfloat   seconds,
      Walk    *out)
{
	const gfloat rotation[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const guint  n = (guint) (seconds / STEP);
	gfloat       last[4][3];
	gboolean     was[4] = { FALSE, FALSE, FALSE, FALSE };
	guint        i;
	guint        k;

	memset (last, 0, sizeof last);
	memset (out, 0, sizeof *out);
	out->least = 4;
	for (i = 0; i < n; i++)
	{
		gfloat at[3] = { (gfloat) i * STEP * speed, 0.0f, 0.0f };
		gfloat normal[3];
		gfloat height;
		guint  down = 0;

		(void) ground_at (at, &at[1], normal, ground);
		lrg_gait_step (gait, at, rotation, STEP);
		for (k = 0; k < 4; k++)
		{
			gfloat         foot[3];
			const gboolean stands = lrg_gait_get_foot (gait, k, foot);

			g_assert_true (isfinite (foot[0]) && isfinite (foot[1]) && isfinite (foot[2]));
			(void) ground_at (foot, &height, normal, ground);
			if (i * STEP > 2.0f)
			{
				if (stands)
				{
					down++;
					out->duty[k] += 1.0f;
					out->off = MAX (out->off, fabsf (foot[1] - height));
					if (was[k])
						out->slips = MAX (out->slips, hypotf (foot[0] - last[k][0], foot[2] - last[k][2]));
					else
					{
						out->landed[k]++;
						if (out->n_order < G_N_ELEMENTS (out->order))
							out->order[out->n_order++] = k;
					}
				}
				else
					out->under = MAX (out->under, height - foot[1]);
			}
			was[k] = stands;
			memcpy (last[k], foot, sizeof last[k]);
		}
		if (i * STEP > 2.0f)
		{
			out->least = MIN (out->least, down);
			out->most = MAX (out->most, down);
		}
	}
	for (k = 0; k < 4; k++)
		out->duty[k] /= (gfloat) n - 2.0f / STEP;
}

/* ==========================================================================
 * Feet
 * ========================================================================== */

/* A foot that stands is on the ground and stays there: within 1 mm up to a fast trot, on
 * the flat, up and down 30 in 100, within 2 cm at full gallop. */
static void
test_feet_slopes (void)
{
	static const gfloat slopes[] = { 0.0f, 0.3f, -0.3f, 0.1f };
	static const gfloat speeds[] = { 0.3f, 0.8f, 1.4f, 2.5f, 4.0f };
	guint               a;
	guint               s;
	guint               v;

	for (a = 0; a < G_N_ELEMENTS (animals); a++)
		for (s = 0; s < G_N_ELEMENTS (slopes); s++)
		{
			for (v = 0; v < G_N_ELEMENTS (speeds); v++)
			{
				g_autoptr(LrgGait) gait = make_gait (animals[a]);
				Ground             ground = { 0.0f, 0.0f, 0 };
				Walk               w;

				ground.slope = slopes[s];
				lrg_gait_set_ground (gait, ground_at, &ground, NULL);
				walk (gait, &ground, speeds[v], 12.0f, &w);
				g_test_message ("%s %.1f m/s on %.1f: off %.2f mm, slips %.2f mm", animals[a], speeds[v], slopes[s], 1e3 * w.off, 1e3 * w.slips);
				g_assert_cmpfloat (w.off, <, 0.001f);
				g_assert_cmpfloat (w.slips, <, 0.001f);
				g_assert_cmpfloat (w.under, <, 0.001f);
			}
			{
				g_autoptr(LrgGait) gait = make_gait (animals[a]);
				Ground             ground = { 0.0f, 0.0f, 0 };
				Walk               w;

				ground.slope = slopes[s];
				lrg_gait_set_ground (gait, ground_at, &ground, NULL);
				walk (gait, &ground, runs[a], 12.0f, &w);
				g_assert_cmpfloat (w.off, <, 0.02f);
				g_assert_cmpfloat (w.slips, <, 0.02f);
			}
		}
}

/* Stairs of 12 cm every half metre: within 1 cm of a tread (the dog going down: 7 mm).
 * They crouch for it: without that the wolf's foot hung 23 mm over the step. */
static void
test_feet_steps (void)
{
	guint a;
	gint  up;

	for (a = 0; a < G_N_ELEMENTS (animals); a++)
		for (up = -1; up <= 1; up += 2)
		{
			g_autoptr(LrgGait) gait = make_gait (animals[a]);
			Ground             ground = { 0.0f, 0.0f, 0 };
			gfloat             off = 0.0f;
			guint              i;
			guint              k;

			ground.step = 0.12f * (gfloat) up;
			lrg_gait_set_ground (gait, ground_at, &ground, NULL);
			for (i = 0; i < 900; i++)
			{
				const gfloat rotation[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
				gfloat       at[3] = { (gfloat) i * STEP * 0.8f, 0.0f, 0.0f };
				gfloat       normal[3];

				(void) ground_at (at, &at[1], normal, &ground);
				lrg_gait_step (gait, at, rotation, STEP);
				for (k = 0; k < 4 && i > 120; k++)
				{
					gfloat foot[3];
					gfloat tread;

					if (!lrg_gait_get_foot (gait, k, foot))
						continue;
					tread = 0.12f * roundf (foot[1] / 0.12f);
					off = MAX (off, fabsf (foot[1] - tread));
				}
			}
			g_test_message ("%s on stairs: %.1f mm", animals[a], 1e3 * off);
			g_assert_cmpfloat (off, <, 0.01f);
		}
}

/* It turns on the spot: its feet go along, and none is left behind. */
static void
test_feet_turn (void)
{
	guint a;

	for (a = 0; a < G_N_ELEMENTS (animals); a++)
	{
		g_autoptr(LrgGait) gait = make_gait (animals[a]);
		const gfloat       at[3] = { 5.0f, 0.0f, -3.0f };
		guint              landed = 0;
		gboolean           was[4] = { TRUE, TRUE, TRUE, TRUE };
		gfloat             hoof[3];
		gfloat             leg;
		guint              i;
		guint              k;

		lrg_gait_step (gait, at, (const gfloat[4]) { 0.0f, 0.0f, 0.0f, 1.0f }, STEP);
		g_assert_true (lrg_gait_get_bone (gait, "back_upper.L", hoof));
		leg = hoof[1];
		for (i = 0; i < 480; i++)
		{
			const gfloat angle = MIN ((gfloat) i * STEP, 6.0f) * 1.2f;
			const gfloat rotation[4] = { 0.0f, sinf (0.5f * angle), 0.0f, cosf (0.5f * angle) };

			lrg_gait_step (gait, at, rotation, STEP);
			for (k = 0; k < 4; k++)
			{
				gfloat         foot[3];
				gfloat         home[3];
				const gboolean stands = lrg_gait_get_foot (gait, k, foot);

				landed += stands && !was[k];
				was[k] = stands;
				g_assert_true (lrg_gait_get_bone (gait, (const gchar *[]) { "front_upper.L", "front_upper.R", "back_upper.L", "back_upper.R" }[k], home));
				g_assert_cmpfloat (hypotf (foot[0] - home[0], foot[2] - home[2]), <, 0.75f * leg);
			}
		}
		g_assert_cmpuint (landed, >=, 8);
		g_assert_cmpint (lrg_gait_get_kind (gait), ==, LRG_GAIT_KIND_STAND);
		for (k = 0; k < 4; k++)
			g_assert_true (lrg_gait_get_foot (gait, k, NULL));
	}
}

/* ==========================================================================
 * Gaits
 * ========================================================================== */

static void
test_gait_speeds (void)
{
	guint a;

	for (a = 0; a < G_N_ELEMENTS (animals); a++)
	{
		g_autoptr(LrgGait) gait = make_gait (animals[a]);
		Ground             flat = { 0.0f, 0.0f, 0 };
		gfloat             hip[3];
		gfloat             leg;
		Walk               w;

		g_assert_cmpint (lrg_gait_get_kind (gait), ==, LRG_GAIT_KIND_STAND);
		g_assert_cmpfloat (lrg_gait_get_stride (gait), ==, 0.0f);
		g_assert_true (lrg_gait_get_bone (gait, "back_upper.R", hip));
		leg = hip[1];

		/* a walk: one after the other, two or more on the ground; the front foot of a
		 * side after the back one */
		walk (gait, &flat, 0.35f * sqrtf (9.81f * leg), 14.0f, &w);
		g_assert_cmpint (lrg_gait_get_kind (gait), ==, LRG_GAIT_KIND_WALK);
		g_assert_cmpuint (w.least, >=, 2);
		g_assert_cmpfloat (w.duty[0], >, 0.55f);
		{
			static const guint after[4] = { 3, 2, 0, 1 };     /* FL BR, FR BL, BL FL, BR FR */
			guint              i;

			g_assert_cmpuint (w.n_order, ==, 8);
			for (i = 1; i < 8; i++)
				g_assert_cmpuint (w.order[i], ==, after[w.order[i - 1]]);
		}

		/* a trot: two and two across, and a moment in the air */
		walk (gait, &flat, sqrtf (1.3f * 9.81f * leg), 8.0f, &w);
		g_assert_cmpint (lrg_gait_get_kind (gait), ==, LRG_GAIT_KIND_TROT);
		g_assert_cmpuint (w.most, <=, 2);
		g_assert_cmpfloat (fabsf (w.duty[0] - w.duty[3]), <, 0.03f);

		/* a gallop: in the air for most of it */
		walk (gait, &flat, sqrtf (8.0f * 9.81f * leg), 8.0f, &w);
		g_assert_cmpint (lrg_gait_get_kind (gait), ==, LRG_GAIT_KIND_GALLOP);
		g_assert_cmpuint (w.least, ==, 0);
		/* 2.4 F^0.34 legs: Alexander and Jayes 1983 */
		g_assert_cmpfloat_with_epsilon (lrg_gait_get_stride (gait), 2.4f * powf (8.0f, 0.34f) * leg, 0.02f * leg);

		/* and it stands again */
		walk (gait, &flat, 0.0f, 4.0f, &w);
		g_assert_cmpint (lrg_gait_get_kind (gait), ==, LRG_GAIT_KIND_STAND);
		g_assert_cmpuint (w.least, ==, 4);
	}
}

/* Between two gaits it does not go back and forth. */
static void
test_gait_border (void)
{
	g_autoptr(LrgGait) gait = make_gait ("deer");
	const gfloat       rotation[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat             at[3] = { 0.0f, 0.0f, 0.0f };
	gfloat             hip[3];
	gfloat             border;
	LrgGaitKind        last = LRG_GAIT_KIND_STAND;
	guint              changes = 0;
	guint              i;

	g_assert_true (lrg_gait_get_bone (gait, "back_upper.L", hip));
	border = sqrtf (0.5f * 9.81f * hip[1]);
	for (i = 0; i < 1800; i++)
	{
		at[0] += STEP * border * (1.0f + 0.04f * sinf (0.1f * (gfloat) i));
		lrg_gait_step (gait, at, rotation, STEP);
		changes += lrg_gait_get_kind (gait) != last;
		last = lrg_gait_get_kind (gait);
	}
	g_assert_cmpuint (changes, <=, 2);
}

/* One of four times the size at twice the speed goes the same way: Froude. */
static void
test_gait_sizes (void)
{
	static const gfloat scales[] = { 0.05f, 0.25f, 4.0f, 30.0f };
	guint               i;

	for (i = 0; i < G_N_ELEMENTS (scales); i++)
	{
		g_autoptr(LrgGait) one = make_gait ("wolf");
		g_autoptr(LrgGait) other = make_gait ("wolf");
		Ground             flat = { 0.0f, 0.0f, 0 };
		Walk               w;
		Walk               v;
		gfloat             a[3];
		gfloat             b[3];

		lrg_gait_set_scale (other, scales[i]);
		g_assert_cmpfloat (lrg_gait_get_scale (other), ==, scales[i]);
		walk (one, &flat, 1.0f, 8.0f, &w);
		walk (other, &flat, sqrtf (scales[i]), 8.0f, &v);
		g_assert_cmpint (lrg_gait_get_kind (one), ==, lrg_gait_get_kind (other));
		g_assert_cmpfloat_with_epsilon (lrg_gait_get_stride (other), scales[i] * lrg_gait_get_stride (one), 0.01f * scales[i]);
		g_assert_cmpfloat (v.off, <, 0.001f * MAX (scales[i], 1.0f));
		g_assert_true (lrg_gait_get_bone (one, "head", a));
		g_assert_true (lrg_gait_get_bone (other, "head", b));
		g_assert_cmpfloat_with_epsilon (b[1], scales[i] * a[1], 0.05f * scales[i]);
	}
}

/* A lame leg stands for a shorter time, and the others for as long as before. */
static void
test_gait_limp (void)
{
	guint foot;

	for (foot = 0; foot < LRG_GAIT_FEET; foot++)
	{
		g_autoptr(LrgGait) gait = make_gait ("deer");
		Ground             flat = { 0.0f, 0.0f, 0 };
		Walk               w;
		Walk               lame;
		guint              k;

		walk (gait, &flat, 1.0f, 12.0f, &w);
		lrg_gait_set_limp (gait, foot, 1.0f);
		walk (gait, &flat, 1.0f, 12.0f, &lame);
		for (k = 0; k < 4; k++)
			if (k == foot)
				g_assert_cmpfloat (lame.duty[k], <, 0.65f * w.duty[k]);
			else
				g_assert_cmpfloat (lame.duty[k], >, 0.9f * w.duty[k]);
	}
}

/* ==========================================================================
 * What it does standing
 * ========================================================================== */

static void
stand (LrgGait        *gait,
       Ground         *ground,
       LrgGaitPosture  posture,
       gfloat          seconds)
{
	const gfloat rotation[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const gfloat at[3] = { 0.0f, 0.0f, 0.0f };
	guint        i;

	(void) ground;
	lrg_gait_set_posture (gait, posture);
	for (i = 0; i < seconds / STEP; i++)
		lrg_gait_step (gait, at, rotation, STEP);
}

/* The joint of the head, by how high the rest of it is over the ground. */
static void
test_postures (void)
{
	static const gfloat slopes[] = { 0.0f, 0.15f, -0.15f };
	guint               a;
	guint               s;

	for (a = 0; a < G_N_ELEMENTS (animals); a++)
		for (s = 0; s < G_N_ELEMENTS (slopes); s++)
		{
			g_autoptr(LrgGait) gait = make_gait (animals[a]);
			Ground             ground = { 0.0f, 0.0f, 0 };
			gfloat             up[3];
			gfloat             chest[3];
			gfloat             now[3];
			guint              k;

			ground.slope = slopes[s];
			lrg_gait_set_ground (gait, ground_at, &ground, NULL);
			stand (gait, &ground, LRG_GAIT_POSTURE_UP, 1.0f);
			g_assert_true (lrg_gait_get_bone (gait, "head", up));
			g_assert_true (lrg_gait_get_bone (gait, "chest", chest));

			stand (gait, &ground, LRG_GAIT_POSTURE_WATCH, 2.0f);
			g_assert_true (lrg_gait_get_bone (gait, "head", now));
			g_assert_cmpfloat (now[1], >, up[1] + 0.005f);

			/* the head is no longer than 28 cm, so its joint is not higher than that */
			stand (gait, &ground, LRG_GAIT_POSTURE_GRAZE, 6.0f);
			g_assert_true (lrg_gait_get_bone (gait, "head", now));
			g_test_message ("%s grazes on %.2f: the joint of its head is %.2f m up", animals[a], slopes[s], now[1] - slopes[s] * now[0]);
			g_assert_cmpfloat (now[1] - slopes[s] * now[0], <, 0.33f);
			g_assert_cmpfloat (now[1] - slopes[s] * now[0], >, 0.03f);
			for (k = 0; k < 4; k++)
			{
				gfloat foot[3];

				g_assert_true (lrg_gait_get_foot (gait, k, foot));
				g_assert_cmpfloat_with_epsilon (foot[1], slopes[s] * foot[0], 0.002f);
			}

			stand (gait, &ground, LRG_GAIT_POSTURE_LIE, 5.0f);
			g_assert_true (lrg_gait_get_bone (gait, "chest", now));
			g_assert_cmpfloat (now[1], <, 0.55f * chest[1]);
			g_assert_false (lrg_gait_get_foot (gait, 0, NULL));
			g_assert_true (lrg_gait_get_bone (gait, "head", up));
			stand (gait, &ground, LRG_GAIT_POSTURE_SLEEP, 5.0f);
			g_assert_true (lrg_gait_get_bone (gait, "head", now));
			g_assert_cmpfloat (now[1], <, up[1] - 0.1f);

			stand (gait, &ground, LRG_GAIT_POSTURE_DEAD, 4.0f);
			g_assert_true (lrg_gait_get_bone (gait, "chest", now));
			g_assert_cmpfloat (now[1], <, 0.45f * chest[1]);

			/* and up again */
			stand (gait, &ground, LRG_GAIT_POSTURE_UP, 5.0f);
			g_assert_true (lrg_gait_get_bone (gait, "chest", now));
			g_assert_cmpfloat_with_epsilon (now[1], chest[1], 0.02f);
			for (k = 0; k < 4; k++)
				g_assert_true (lrg_gait_get_foot (gait, k, NULL));
		}
}

/* One that is asleep when it is made does not lie down first; one that has to run is up. */
static void
test_posture_first (void)
{
	g_autoptr(LrgGait) gait = make_gait ("deer");
	Ground             flat = { 0.0f, 0.0f, 0 };
	gfloat             chest[3];
	gfloat             now[3];
	Walk               w;

	g_assert_true (lrg_gait_get_bone (gait, "chest", chest));
	stand (gait, &flat, LRG_GAIT_POSTURE_SLEEP, 0.02f);
	g_assert_true (lrg_gait_get_bone (gait, "chest", now));
	g_assert_cmpfloat (now[1], <, 0.55f * chest[1]);
	walk (gait, &flat, 9.0f, 4.0f, &w);
	g_assert_cmpint (lrg_gait_get_kind (gait), ==, LRG_GAIT_KIND_GALLOP);
	g_assert_true (lrg_gait_get_bone (gait, "chest", now));
	g_assert_cmpfloat (now[1], >, 0.8f * chest[1]);
}

/* ==========================================================================
 * Wrong
 * ========================================================================== */

static void
test_wrong (void)
{
	static const gchar text[] =
		"version: 1\n"
		"name: stick\n"
		"bones:\n"
		"  - {name: hips, at: [0, 1, 0], to: [0, 1.2, 0]}\n";
	g_autoptr(GError)  error = NULL;
	g_autoptr(LrgRig)  rig = lrg_rig_new_from_data (text, -1, &error);
	g_autoptr(LrgGait) none = NULL;
	g_autoptr(LrgGait) gait = make_gait ("dog");
	const gfloat       rotation[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const gfloat       zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	const gfloat       bad[3] = { NAN, 0.0f, 0.0f };
	const gfloat       far_away[3] = { 5000.0f, 40.0f, -900.0f };
	gfloat             at[3] = { 0.0f, 0.0f, 0.0f };
	gfloat             foot[3];
	gfloat             before[3];
	guint              k;

	g_assert_no_error (error);
	none = lrg_gait_new (rig, &error);
	g_assert_null (none);
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
	g_assert_nonnull (strstr (error->message, "front_foot.L"));

	g_assert_false (lrg_gait_get_bone (gait, "wing", foot));
	lrg_gait_step (gait, at, rotation, STEP);
	g_assert_true (lrg_gait_get_foot (gait, 0, before));
	/* no place, no turn, no time */
	lrg_gait_step (gait, bad, rotation, STEP);
	lrg_gait_step (gait, at, zero, STEP);
	lrg_gait_step (gait, at, rotation, 0.0f);
	lrg_gait_step (gait, at, rotation, -1.0f);
	lrg_gait_step (gait, at, rotation, NAN);
	g_assert_true (lrg_gait_get_foot (gait, 0, foot));
	for (k = 0; k < 3; k++)
		g_assert_cmpfloat_with_epsilon (foot[k], before[k], 1e-3f);
	lrg_gait_set_limp (gait, 0, NAN);
	lrg_gait_set_limp (gait, 0, 7.0f);
	lrg_gait_set_limp (gait, 0, 0.0f);

	/* put somewhere else it stands there at once */
	lrg_gait_step (gait, far_away, rotation, STEP);
	g_assert_cmpint (lrg_gait_get_kind (gait), ==, LRG_GAIT_KIND_STAND);
	for (k = 0; k < 4; k++)
	{
		g_assert_true (lrg_gait_get_foot (gait, k, foot));
		g_assert_cmpfloat (fabsf (foot[0] - 5000.0f), <, 1.0f);
		g_assert_cmpfloat_with_epsilon (foot[1], 40.0f, 0.01f);
	}
}

/* Any way about, at any speed and in any posture: numbers stay numbers, legs stay legs. */
static void
test_random (void)
{
	const guint32 seed = (guint32) g_test_rand_int ();
	GRand        *dice = g_rand_new_with_seed (seed);
	guint         round;

	g_test_message ("seed %u", seed);
	for (round = 0; round < 60; round++)
	{
		g_autoptr(LrgGait) gait = make_gait (animals[round % 3]);
		Ground             ground = { 0.0f, 0.0f, 0 };
		gfloat             at[3] = { 0.0f, 0.0f, 0.0f };
		gfloat             turn = 0.0f;
		gfloat             speed = 0.0f;
		guint              i;
		guint              k;

		ground.slope = (gfloat) g_rand_double_range (dice, -0.6, 0.6);
		lrg_gait_set_ground (gait, ground_at, &ground, NULL);
		for (i = 0; i < 1200; i++)
		{
			const gfloat dt = (gfloat) g_rand_double_range (dice, 0.001, 0.05);
			gfloat       rotation[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
			gfloat       normal[3];
			gfloat       hip[3];

			if (i % 50 == 0)
			{
				speed = g_rand_boolean (dice) ? 0.0f : (gfloat) g_rand_double_range (dice, -3.0, 16.0);
				lrg_gait_set_posture (gait, (LrgGaitPosture) g_rand_int_range (dice, 0, 6));
				lrg_gait_set_limp (gait, (guint) g_rand_int_range (dice, 0, 4), (gfloat) g_rand_double (dice));
			}
			turn += dt * (gfloat) g_rand_double_range (dice, -4.0, 4.0);
			at[0] += dt * speed * cosf (turn);
			at[2] -= dt * speed * sinf (turn);
			(void) ground_at (at, &at[1], normal, &ground);
			rotation[1] = sinf (0.5f * turn);
			rotation[3] = cosf (0.5f * turn);
			lrg_gait_step (gait, at, rotation, dt);
			for (k = 0; k < 4; k++)
			{
				gfloat foot[3];

				(void) lrg_gait_get_foot (gait, k, foot);
				g_assert_true (lrg_gait_get_bone (gait, (const gchar *[]) { "front_upper.L", "front_upper.R", "back_upper.L", "back_upper.R" }[k], hip));
				g_assert_true (isfinite (foot[0]) && isfinite (foot[1]) && isfinite (foot[2]));
				g_assert_cmpfloat (sqrtf ((foot[0] - hip[0]) * (foot[0] - hip[0]) + (foot[1] - hip[1]) * (foot[1] - hip[1]) + (foot[2] - hip[2]) * (foot[2] - hip[2])), <, 1.1f);
			}
		}
	}
	g_rand_free (dice);
}

/* Drawn four times as often as it is moved, a galloping animal gallops; set down elsewhere
 * it stands. */
static void
test_gait_fixed_steps (void)
{
	g_autoptr(LrgGait) gait = make_gait ("deer");
	const gfloat       rotation[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat             at[3] = { 0.0f, 0.0f, 0.0f };
	guint              i;

	for (i = 0; i < 960; i++)
	{
		if (i % 4 == 0)
			at[0] += 17.0f / 60.0f;
		lrg_gait_step (gait, at, rotation, 1.0f / 240.0f);
		if (i > 480)
			g_assert_cmpint (lrg_gait_get_kind (gait), ==, LRG_GAIT_KIND_GALLOP);
	}
	at[0] += 50.0f;
	lrg_gait_step (gait, at, rotation, 1.0f / 240.0f);
	g_assert_cmpint (lrg_gait_get_kind (gait), ==, LRG_GAIT_KIND_STAND);
}

/* ==========================================================================
 * In a level
 * ========================================================================== */

static LrgWorld3D *
make_level (const gchar *nodes)
{
	g_autofree gchar             *text = g_strconcat (
		"type: level\n"
		"name: body-test\n"
		"nodes:\n"
		"  - name: Ground\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: static}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 500, half-extent-y: 1, half-extent-z: 500, offset-y: -1}}\n",
		nodes, NULL);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	return world;
}

static void
go_on (LrgWorld3D *world,
       guint       steps)
{
	guint i;

	for (i = 0; i < steps; i++)
		lrg_world3d_step (world, STEP);
}

static gpointer
get_part (LrgWorld3D  *world,
          const gchar *entity,
          GType        type)
{
	LrgEntity3D *e = lrg_world3d_find_by_name (world, entity);

	g_assert_nonnull (e);
	return lrg_entity3d_get_component (e, type);
}

/* All three are built from their files, at three sizes, and stand on the ground. */
static void
test_level_bodies (void)
{
	guint a;

	for (a = 0; a < G_N_ELEMENTS (animals); a++)
	{
		g_autofree gchar     *nodes = g_strdup_printf (
			"  - name: Usual\n"
			"    components:\n"
			"      - {type: gait3d}\n"
			"      - {type: person3d, props: {person-path: %s}}\n"
			"  - name: Tiny\n"
			"    transform: {location: [5, 0, 0], scale: [0.05, 0.05, 0.05]}\n"
			"    components:\n"
			"      - {type: person3d, props: {person-path: %s}}\n"
			"      - {type: gait3d}\n"
			"  - name: Huge\n"
			"    transform: {location: [80, 0, 0], scale: [20, 20, 20]}\n"
			"    components:\n"
			"      - {type: gait3d}\n"
			"      - {type: person3d, props: {person-path: %s}}\n", animals[a], animals[a], animals[a]);
		g_autoptr(LrgWorld3D) world = make_level (nodes);
		static const gchar *const names[] = { "Usual", "Tiny", "Huge" };
		static const gfloat       sizes[] = { 1.0f, 0.05f, 20.0f };
		guint                 i;
		guint                 k;

		go_on (world, 5);
		for (i = 0; i < 3; i++)
		{
			LrgGaitComponent   *gait = get_part (world, names[i], LRG_TYPE_GAIT_COMPONENT);
			LrgPersonComponent *person = get_part (world, names[i], LRG_TYPE_PERSON_COMPONENT);

			g_assert_nonnull (lrg_gait_component_get_gait (gait));
			g_assert_cmpfloat (lrg_gait_get_scale (lrg_gait_component_get_gait (gait)), ==, sizes[i]);
			g_assert_nonnull (lrg_person_component_get_person (person));
			for (k = 0; k < 4; k++)
			{
				gfloat foot[3];

				g_assert_true (lrg_gait_get_foot (lrg_gait_component_get_gait (gait), k, foot));
				g_assert_cmpfloat_with_epsilon (foot[1], 0.0f, 0.002f * sizes[i]);
			}
		}
	}
}

/* Shrunk to nothing for a moment, it stands on its ground again afterwards. */
static void
test_level_shrunk (void)
{
	g_autoptr(LrgWorld3D) world = make_level (
		"  - name: Usual\n"
		"    components:\n"
		"      - {type: gait3d}\n"
		"      - {type: person3d, props: {person-path: deer}}\n");
	LrgEntity3D          *entity = lrg_world3d_find_by_name (world, "Usual");
	const gfloat          nothing[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat          whole[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat          up[3] = { 0.0f, 0.3f, 0.0f };
	LrgGait              *gait;
	gfloat                foot[3];
	guint                 k;

	go_on (world, 5);
	lrg_entity3d_set_scale (entity, nothing);
	go_on (world, 5);
	lrg_entity3d_set_scale (entity, whole);
	lrg_entity3d_set_position (entity, up);
	go_on (world, 60);
	gait = lrg_gait_component_get_gait (get_part (world, "Usual", LRG_TYPE_GAIT_COMPONENT));
	g_assert_cmpfloat (lrg_gait_get_scale (gait), ==, 1.0f);
	/* it still finds the ground that far under it */
	for (k = 0; k < 4; k++)
	{
		g_assert_true (lrg_gait_get_foot (gait, k, foot));
		g_assert_cmpfloat_with_epsilon (foot[1], 0.0f, 0.01f);
	}
}

/* On the hills of a landscape, which are no bodies, each foot has its own height. */
static void
test_level_land (void)
{
	g_autofree gchar      *dir = g_dir_make_tmp ("lrg-body-XXXXXX", NULL);
	g_autofree gchar      *file = g_build_filename (dir, "hills.landscape.yaml", NULL);
	g_autofree gchar      *nodes = g_strdup_printf (
		"  - name: Land\n"
		"    components:\n"
		"      - {type: landscape3d, props: {landscape-path: '%s'}}\n"
		"  - name: Stag\n"
		"    components:\n"
		"      - {type: gait3d}\n"
		"      - {type: person3d, props: {person-path: deer}}\n", file);
	g_autoptr(LrgWorld3D)  world = NULL;
	LrgLandscapeComponent *land;
	LrgEntity3D           *stag;
	gfloat                 apart = 0.0f;
	guint                  i;
	guint                  k;

	g_assert_true (g_file_set_contents (file, "type: landscape\nseed: 5\ncells: 256\ncell-size: 4\nhills: 40\nhill-size: 160\nrim: 0\ncalm: 0\n"
	                                          "calm-border: 1\nclearing: 0\nwoods: 0\nfield-size: 0\ngrass: 0\n", -1, NULL));
	world = make_level (nodes);
	g_assert_true (lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "Ground")));
	land = get_part (world, "Land", LRG_TYPE_LANDSCAPE_COMPONENT);
	stag = lrg_world3d_find_by_name (world, "Stag");
	for (i = 0; i < 20; i++)
	{
		const gfloat x = 17.0f * (gfloat) i - 170.0f;
		gfloat       lowest = G_MAXFLOAT;
		gfloat       highest = -G_MAXFLOAT;
		gfloat       steepest = 0.0f;
		gfloat       off = 0.0f;
		gfloat       y;

		g_assert_true (lrg_landscape_component_height_at (land, x, 40.0f, &y));
		lrg_entity3d_set_position_xyz (stag, x, y, 40.0f);
		go_on (world, 60);
		for (k = 0; k < 4; k++)
		{
			gfloat foot[3];
			gfloat east;
			gfloat south;

			g_assert_true (lrg_gait_get_foot (lrg_gait_component_get_gait (get_part (world, "Stag", LRG_TYPE_GAIT_COMPONENT)), k, foot));
			g_assert_true (lrg_landscape_component_height_at (land, foot[0], foot[2], &y));
			/* its legs give up where the land is steeper than 40 degrees */
			g_assert_true (lrg_landscape_component_height_at (land, foot[0] + 0.1f, foot[2], &east));
			g_assert_true (lrg_landscape_component_height_at (land, foot[0], foot[2] + 0.1f, &south));
			steepest = MAX (steepest, hypotf (east - y, south - y) / 0.1f);
			off = MAX (off, fabsf (foot[1] - y));
			lowest = MIN (lowest, y);
			highest = MAX (highest, y);
		}
		if (steepest > 0.84f)
			continue;
		g_assert_cmpfloat (off, <, 0.002f);
		apart = MAX (apart, highest - lowest);
	}
	g_test_message ("feet up to %.2f m apart in height", (gdouble) apart);
	g_assert_cmpfloat (apart, >, 0.1f);
	(void) g_unlink (file);
	(void) g_rmdir (dir);
}

/* Comes and goes with the person beside it. */
static void
test_level_beside (void)
{
	g_autoptr(LrgWorld3D)         world = make_level ("  - name: Alone\n    components:\n      - {type: gait3d, props: {posture: lie}}\n");
	LrgEntity3D                  *entity = lrg_world3d_find_by_name (world, "Alone");
	LrgGaitComponent             *gait = get_part (world, "Alone", LRG_TYPE_GAIT_COMPONENT);
	g_autoptr(LrgPersonComponent) person = lrg_person_component_new ("deer");
	g_autoptr(LrgGaitComponent)   second = lrg_gait_component_new ();
	LrgGaitPosture                posture;

	go_on (world, 3);
	g_assert_null (lrg_gait_component_get_gait (gait));
	g_object_get (gait, "posture", &posture, NULL);
	g_assert_cmpint (posture, ==, LRG_GAIT_POSTURE_LIE);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (person));
	go_on (world, 3);
	g_assert_nonnull (lrg_gait_component_get_gait (gait));
	lrg_entity3d_remove_component (entity, LRG_COMPONENT (person));
	go_on (world, 3);
	g_assert_null (lrg_gait_component_get_gait (gait));

	/* the gait goes first */
	lrg_entity3d_add_component (entity, LRG_COMPONENT (person));
	go_on (world, 3);
	lrg_entity3d_remove_component (entity, LRG_COMPONENT (gait));
	go_on (world, 3);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (second));
	go_on (world, 3);
	g_assert_nonnull (lrg_gait_component_get_gait (second));
}

/* A person has no four legs: it is said once, and they stand as they did. */
static void
test_level_two_legs (void)
{
	g_autofree gchar     *here = g_canonicalize_filename (g_getenv ("LRG_CREATURE_PATH"), NULL);
	g_autofree gchar     *path = g_canonicalize_filename ("../examples/data/photoreal-game/people/alex.person.yaml", here);
	g_autofree gchar     *file = g_file_test (path, G_FILE_TEST_EXISTS) ? g_strdup (path) : g_canonicalize_filename ("../../examples/data/photoreal-game/people/alex.person.yaml", here);
	g_autoptr(LrgWorld3D) world = NULL;
	LrgEntity3D          *entity;
	g_autoptr(LrgPersonComponent) person = NULL;
	g_autoptr(LrgGaitComponent)   gait = lrg_gait_component_new ();

	if (!g_file_test (file, G_FILE_TEST_EXISTS) || g_getenv ("LRG_TEST_MEMCHECK") != NULL)
	{
		g_test_skip ("without the examples, or too slow here");
		return;
	}
	world = make_level ("  - name: Alex\n");
	entity = lrg_world3d_find_by_name (world, "Alex");
	person = lrg_person_component_new (file);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (person));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (gait));
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*front_foot.L*");
	go_on (world, 4);
	g_test_assert_expected_messages ();
	g_assert_null (lrg_gait_component_get_gait (gait));
}

static const gchar meadow[] =
	"  - name: Life\n"
	"    components:\n"
	"      - {type: life3d, props: {hour: 10, day-length: 86400, wind: '0 0', deterministic: true}}\n"
	"  - name: Deer\n"
	"    components:\n"
	"      - {type: creature3d, props: {species: deer, facing: 90}}\n"
	"      - {type: gait3d, props: {falls: %s}}\n"
	"      - {type: person3d, props: {person-path: deer, body-mass: 60}}\n";

/* Where it goes it looks, and its feet with it: a rig that looks along +X on a creature
 * that looks along -Z needs "facing: 90". */
static void
test_level_facing (void)
{
	g_autofree gchar     *nodes = g_strdup_printf (meadow, "true");
	g_autoptr(LrgWorld3D) world = make_level (nodes);
	LrgLifeComponent     *life = lrg_life_component_find (world);
	LrgCreatureComponent *deer = get_part (world, "Deer", LRG_TYPE_CREATURE_COMPONENT);
	LrgGait              *gait;
	static const gdouble  from[3] = { 12.0, 0.0, 9.0 };
	LrgLifeReading        reading;
	gfloat                chest[3];
	gfloat                head[3];
	gfloat                l;
	guint                 i;
	guint                 gone = 0;

	go_on (world, 3);
	(void) lrg_life_hurt (lrg_life_component_get_life (life), lrg_creature_component_get_id (deer), 0.01, "shot", 0, from);
	gait = lrg_gait_component_get_gait (get_part (world, "Deer", LRG_TYPE_GAIT_COMPONENT));
	for (i = 0; i < 240; i++)
	{
		go_on (world, 1);
		gone += lrg_gait_get_kind (gait) == LRG_GAIT_KIND_GALLOP;
	}
	g_assert_true (lrg_creature_component_read (deer, &reading));
	g_assert_cmpuint (gone, >, 60);
	g_assert_true (lrg_gait_get_bone (gait, "chest", chest));
	g_assert_true (lrg_gait_get_bone (gait, "head", head));
	l = hypotf (head[0] - chest[0], head[2] - chest[2]);
	g_assert_cmpfloat ((head[0] - chest[0]) / l * reading.heading[0] + (head[2] - chest[2]) / l * reading.heading[2], >, 0.97);
}

/* It dies on its feet and lies there: as physics has it, and without. */
static void
test_level_falls (void)
{
	guint falls;

	for (falls = 0; falls < 2; falls++)
	{
		g_autofree gchar     *nodes = g_strdup_printf (meadow, falls ? "true" : "false");
		g_autoptr(LrgWorld3D) world = make_level (nodes);
		LrgLifeComponent     *life = lrg_life_component_find (world);
		LrgCreatureComponent *deer = get_part (world, "Deer", LRG_TYPE_CREATURE_COMPONENT);
		LrgPersonComponent   *person = get_part (world, "Deer", LRG_TYPE_PERSON_COMPONENT);
		LrgRagdoll           *ragdoll;
		gfloat                strength;
		guint                 i;

		go_on (world, 30);
		g_assert_null (lrg_person_component_get_ragdoll (person));
		(void) lrg_life_hurt (lrg_life_component_get_life (life), lrg_creature_component_get_id (deer), 1.0, "shot", 0, NULL);
		go_on (world, 300);
		g_object_get (person, "strength", &strength, NULL);
		ragdoll = lrg_person_component_get_ragdoll (person);
		if (!falls)
		{
			gfloat chest[3];

			g_assert_null (ragdoll);
			g_assert_cmpfloat (strength, ==, 1.0f);
			g_assert_true (lrg_gait_get_bone (lrg_gait_component_get_gait (get_part (world, "Deer", LRG_TYPE_GAIT_COMPONENT)), "chest", chest));
			g_assert_cmpfloat (chest[1], <, 0.35f);
			continue;
		}
		g_assert_cmpfloat (strength, ==, 0.0f);
		g_assert_nonnull (ragdoll);
		g_assert_cmpuint (lrg_ragdoll_get_part_count (ragdoll), ==, 18);
		{
			LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
			gdouble           mass = 0.0;

			for (i = 0; i < 18; i++)
			{
				gfloat at[3];

				g_assert_true (lrg_dynamics_world_get_position (physics, lrg_ragdoll_get_body (ragdoll, i), at, NULL));
				g_assert_cmpfloat (at[1], >, -0.05f);
				g_assert_cmpfloat (at[1], <, 0.55f);
				mass += lrg_dynamics_world_get_mass (physics, lrg_ragdoll_get_body (ragdoll, i));
			}
			g_assert_cmpfloat_with_epsilon (mass, 60.0, 0.1);
		}
	}
}

/* The animals of a region look like those that come with the engine. */
static void
test_level_region (void)
{
	g_autoptr(LrgWorld3D) world = make_level (
		"  - name: Life\n"
		"    components:\n"
		"      - {type: life3d, props: {hour: 10, day-length: 1200, wind: '0 0', deterministic: true, eyes: Player, bodies: 'deer; wolf = '}}\n"
		"  - name: Player\n"
		"  - name: Meadow\n"
		"    components:\n"
		"      - {type: region3d, props: {radius: 60, animals: 'deer: 3; dog: 1'}}\n");
	g_autoptr(GPtrArray) people = NULL;
	guint                i;

	go_on (world, 8);
	people = lrg_world3d_find_with_component (world, LRG_TYPE_PERSON_COMPONENT);
	/* nobody asked for the body of the dog */
	g_assert_cmpuint (people->len, ==, 3);
	for (i = 0; i < people->len; i++)
	{
		g_autofree gchar *path = NULL;

		g_object_get (lrg_entity3d_get_component (g_ptr_array_index (people, i), LRG_TYPE_PERSON_COMPONENT), "person-path", &path, NULL);
		g_assert_cmpstr (path, ==, "deer");
		g_assert_nonnull (lrg_entity3d_get_component (g_ptr_array_index (people, i), LRG_TYPE_GAIT_COMPONENT));
	}
}

/* Its coat has the colours of its skin, and all of it is drawn. */
static void
test_draw (void)
{
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	guint                         a;

	SKIP_IF_NO_DISPLAY ();
	window = grl_window_new (320, 240, "test-creature-body");
	if (window == NULL || !grl_window_is_ready (window))
	{
		g_test_skip ("No window");
		return;
	}
	world = make_level (
		"  - {name: Sun, transform: {rotation: [-0.8, 0.6, 0]}, visual: {kind: light, params: {light_type: directional, intensity: 1.5}}}\n"
		"  - name: deer\n    components:\n      - {type: gait3d}\n      - {type: person3d, props: {person-path: deer}}\n"
		"  - name: wolf\n    transform: {location: [0, 0, -40]}\n    components:\n      - {type: gait3d}\n      - {type: person3d, props: {person-path: wolf}}\n"
		"  - name: dog\n    transform: {location: [0, 0, -80]}\n    components:\n      - {type: gait3d}\n      - {type: person3d, props: {person-path: dog}}\n");
	go_on (world, 3);
	renderer = lrg_world3d_renderer_new ();
	camera = lrg_camera3d_new ();
	for (a = 0; a < 3; a++)
	{
		const gfloat              z = -40.0f * (gfloat) a;
		const gfloat              middle[] = { 0.75f, 0.62f, 0.45f };
		g_autoptr(GrlRenderTexture) target = grl_render_texture_new (320, 240);
		g_autoptr(GrlImage)       image = NULL;
		g_autoptr(GrlColor)       color = NULL;
		guint                     x;
		guint                     coat = 0;

		lrg_camera3d_set_position_xyz (camera, 0.0f, middle[a], z + 2.0f);
		lrg_camera3d_set_target_xyz (camera, 0.0f, middle[a], z);
		lrg_camera3d_set_fovy (camera, 45.0f);
		g_assert_true (lrg_world3d_renderer_render (renderer, world, camera, target, 320, 240));
		image = grl_texture_to_image (grl_render_texture_get_texture (target));
		g_assert_nonnull (image);
		/* across the flank: neither black, as a coat without colours, nor the sky */
		for (x = 140; x < 180; x++)
		{
			g_autoptr(GrlColor) here = grl_image_get_pixel (image, (gint) x, 120);

			coat += grl_color_get_r (here) > 40 && grl_color_get_r (here) > grl_color_get_b (here) + 4;
		}
		g_test_message ("%s: %u of 40", animals[a], coat);
		g_assert_cmpuint (coat, >, 32);
	}
	lrg_world3d_renderer_release (renderer);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	if (g_getenv ("LRG_CREATURE_PATH") == NULL)
		(void) g_setenv ("LRG_CREATURE_PATH", g_file_test ("data/creatures", G_FILE_TEST_IS_DIR) ? "data/creatures" : "../data/creatures", TRUE);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);

	g_test_add_func ("/creature-body/feet/slopes", test_feet_slopes);
	g_test_add_func ("/creature-body/feet/steps", test_feet_steps);
	g_test_add_func ("/creature-body/feet/turn", test_feet_turn);
	g_test_add_func ("/creature-body/gait/speeds", test_gait_speeds);
	g_test_add_func ("/creature-body/gait/border", test_gait_border);
	g_test_add_func ("/creature-body/gait/sizes", test_gait_sizes);
	g_test_add_func ("/creature-body/gait/limp", test_gait_limp);
	g_test_add_func ("/creature-body/posture/all", test_postures);
	g_test_add_func ("/creature-body/posture/first", test_posture_first);
	g_test_add_func ("/creature-body/wrong", test_wrong);
	g_test_add_func ("/creature-body/random", test_random);
	g_test_add_func ("/creature-body/gait/fixed-steps", test_gait_fixed_steps);
	g_test_add_func ("/creature-body/level/shrunk", test_level_shrunk);
	g_test_add_func ("/creature-body/level/bodies", test_level_bodies);
	g_test_add_func ("/creature-body/level/beside", test_level_beside);
	g_test_add_func ("/creature-body/level/land", test_level_land);
	g_test_add_func ("/creature-body/level/two-legs", test_level_two_legs);
	g_test_add_func ("/creature-body/level/facing", test_level_facing);
	g_test_add_func ("/creature-body/level/falls", test_level_falls);
	g_test_add_func ("/creature-body/level/region", test_level_region);
	g_test_add_func ("/creature-body/draw", test_draw);
	return g_test_run ();
}
