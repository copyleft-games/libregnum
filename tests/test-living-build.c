/* test-living-build.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How somebody is built: where their weight sits, how strong they are, and what push that
 * bears.  Every bound was written down before the first run.
 */

#include "lrg-build-scene.h"

static const Build mean = { "1.76 m, 75 kg", 1.76, 75.0, 0.0, 1.0, 1.0, 1.0, 0.0, 0.0, FALSE };
static const Build stout = { "1.55 m, 95 kg", 1.55, 95.0, 0.0, 1.0, 1.0, 1.0, 0.0, 0.0, FALSE };
static const Build lanky = { "1.95 m, 65 kg", 1.95, 65.0, 0.0, 1.0, 1.0, 1.0, 0.0, 0.0, FALSE };
static const Build strong = { "1.80 m, 100 kg, muscle above", 1.80, 100.0, 0.0, 1.0, 1.0, 1.5, 1.0, 0.0, FALSE };
static const Build laden = { "the same with 25 kg on the shoulders", 1.80, 100.0, 0.0, 1.0, 1.0, 1.5, 1.0, 25.0, FALSE };

static gdouble
share (const LrgBodyBuild *build,
       LrgBodySegment      segment)
{
	return 100.0 * lrg_body_build_get_segment_mass (build, segment) / build->mass;
}

static void
test_shares (void)
{
	LrgBodyBuild one;
	LrgBodyBuild other;
	guint        sex;
	guint        i;

	for (sex = 0; sex < 2; sex++)
	{
		gdouble sum = 0.0;

		/* the mean body is that of de Leva */
		g_assert_true (lrg_body_build_init (&one, 1.76, 75.0, sex));
		for (i = 0; i < 8; i++)
		{
			g_assert_cmpfloat_with_epsilon (share (&one, (LrgBodySegment) i), 100.0 * lrg_body_segment_get_share ((LrgBodySegment) i, sex), 1e-9);
			g_assert_cmpfloat_with_epsilon (lrg_body_build_get_thickness (&one, (LrgBodySegment) i), 1.0, 1e-9);
		}
		/* From not obese to obese, Chambers et al. 2010, table 3, both ages: of all they weigh the
		 * trunk has 0.8 to 5.3 per cent more, the head 1.1 to 1.6 less, a shank 0.1 to 1.2 less, a
		 * thigh 0.9 less to 0.4 more, an upper arm 0 to 0.2 more.  Twice as far off is allowed. */
		g_assert_true (lrg_body_build_init (&one, 1.65, 25.7 * 1.65 * 1.65, sex));
		g_assert_true (lrg_body_build_init (&other, 1.65, 34.1 * 1.65 * 1.65, sex));
		g_test_message ("%s, from 25.7 to 34.1 kg/m2: trunk %+.1f, head %+.1f, shank %+.2f, thigh %+.2f, upper arm %+.2f per cent of the weight", sex ? "woman" : "man",
		                share (&other, LRG_BODY_SEGMENT_TRUNK) - share (&one, LRG_BODY_SEGMENT_TRUNK), share (&other, LRG_BODY_SEGMENT_HEAD) - share (&one, LRG_BODY_SEGMENT_HEAD),
		                share (&other, LRG_BODY_SEGMENT_SHANK) - share (&one, LRG_BODY_SEGMENT_SHANK), share (&other, LRG_BODY_SEGMENT_THIGH) - share (&one, LRG_BODY_SEGMENT_THIGH),
		                share (&other, LRG_BODY_SEGMENT_UPPER_ARM) - share (&one, LRG_BODY_SEGMENT_UPPER_ARM));
		g_assert_cmpfloat (share (&other, LRG_BODY_SEGMENT_TRUNK) - share (&one, LRG_BODY_SEGMENT_TRUNK), >, 0.4);
		g_assert_cmpfloat (share (&other, LRG_BODY_SEGMENT_TRUNK) - share (&one, LRG_BODY_SEGMENT_TRUNK), <, 8.0);
		g_assert_cmpfloat (share (&other, LRG_BODY_SEGMENT_HEAD) - share (&one, LRG_BODY_SEGMENT_HEAD), <, -0.5);
		g_assert_cmpfloat (share (&other, LRG_BODY_SEGMENT_HEAD) - share (&one, LRG_BODY_SEGMENT_HEAD), >, -3.2);
		g_assert_cmpfloat (share (&other, LRG_BODY_SEGMENT_SHANK) - share (&one, LRG_BODY_SEGMENT_SHANK), <, 0.0);
		g_assert_cmpfloat (share (&other, LRG_BODY_SEGMENT_SHANK) - share (&one, LRG_BODY_SEGMENT_SHANK), >, -2.4);
		g_assert_cmpfloat (fabs (share (&other, LRG_BODY_SEGMENT_THIGH) - share (&one, LRG_BODY_SEGMENT_THIGH)), <, 1.8);
		g_assert_cmpfloat (fabs (share (&other, LRG_BODY_SEGMENT_UPPER_ARM) - share (&one, LRG_BODY_SEGMENT_UPPER_ARM)), <, 0.5);
		/* everything of them is somewhere, however thin or heavy */
		for (i = 0; i < 40; i++)
		{
			guint k;

			g_assert_true (lrg_body_build_init (&one, 1.5 + 0.015 * i, 40.0 + 4.0 * i, sex));
			one.belly = 1.0 + 0.1 * (i % 5);
			one.shoulders = 0.5 * (i % 4);
			for (sum = 0.0, k = 0; k < 8; k++)
				sum += lrg_body_build_get_segment_mass (&one, (LrgBodySegment) k) * (k < 2 ? 1.0 : 2.0);
			g_assert_cmpfloat_with_epsilon (sum, one.mass, 1e-9 * one.mass);
		}
	}
	g_assert_false (lrg_body_build_init (&one, NAN, 75.0, 0.0));
	g_assert_cmpfloat (one.height, ==, 1.76);
	g_assert_cmpfloat_with_epsilon (lrg_body_build_get_mean_mass (1.76), 75.0, 1e-9);
}

/* what they weigh more sits where they say */
static void
test_places (void)
{
	LrgBodyBuild               people;
	g_autoptr(LrgBodyBuild)    other = NULL;

	g_assert_true (lrg_body_build_init (&people, 1.76, 110.0, 0.5));
	other = lrg_body_build_copy (&people);
	other->belly = 3.0;
	g_assert_cmpfloat (share (other, LRG_BODY_SEGMENT_TRUNK), >, share (&people, LRG_BODY_SEGMENT_TRUNK) + 2.0);
	other->belly = 1.0;
	other->hips = 3.0;
	g_assert_cmpfloat (share (other, LRG_BODY_SEGMENT_THIGH), >, share (&people, LRG_BODY_SEGMENT_THIGH) + 1.0);
	g_assert_cmpfloat (lrg_body_build_get_thickness (other, LRG_BODY_SEGMENT_THIGH), >, lrg_body_build_get_thickness (&people, LRG_BODY_SEGMENT_THIGH));
	other->hips = 1.0;
	other->shoulders = 3.0;
	g_assert_cmpfloat (share (other, LRG_BODY_SEGMENT_UPPER_ARM), >, share (&people, LRG_BODY_SEGMENT_UPPER_ARM) + 0.5);
}

/* Maffiuletti et al. 2007, as Tomlinson et al. 2016 have it (PMC4889641): obese men 16 to 20
 * per cent more torque in the knee, 33 to 35 less for each kg, no difference for each kg that is
 * no fat.  Those two say that they weighed 1.76 times as much. */
static void
test_strength (void)
{
	LrgBodyBuild heavy;
	LrgBodyBuild muscular;
	gdouble      more;

	g_assert_true (lrg_body_build_init (&heavy, 1.76, 1.76 * 75.0, 0.0));
	more = lrg_body_build_get_muscle_mass (&heavy) / 75.0;
	g_test_message ("1.76 times the weight: %.2f times as strong (measured 1.16 to 1.20), %.2f for each kg (0.65 to 0.67); %.0f of %.0f kg are no fat", more, more / 1.76,
	                lrg_body_build_get_fat_free_mass (&heavy), heavy.mass);
	g_assert_cmpfloat (more, >, 1.10);
	g_assert_cmpfloat (more, <, 1.35);
	muscular = heavy;
	muscular.muscle = 1.0;
	g_assert_cmpfloat (lrg_body_build_get_muscle_mass (&muscular), >, 1.3 * lrg_body_build_get_muscle_mass (&heavy));
	g_assert_true (lrg_body_build_init (&heavy, 1.76, 75.0, 0.0));
	g_assert_cmpfloat (lrg_body_build_get_muscle_mass (&heavy), ==, 75.0);
}

/* the mean body has the parts it always had, to the bit; others weigh what they are to weigh */
static void
test_parts (void)
{
	g_autoptr(LrgRig)          rig = somebody_rig (1.76);
	g_autoptr(LrgPhysicsAsset) was = NULL;
	g_autoptr(LrgPhysicsAsset) is = NULL;
	g_autoptr(LrgPhysicsAsset) fat = NULL;
	g_autoptr(GError)          error = NULL;
	LrgBodyBuild               build;
	gdouble                    sum = 0.0;
	guint                      i;

	g_assert_true (lrg_body_build_init (&build, 1.76, 75.0, 0.0));
	was = lrg_physics_asset_new_for_person (rig, 75.0, 0.0, &error);
	g_assert_no_error (error);
	is = lrg_physics_asset_new_for_build (rig, &build, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_physics_asset_get_part_count (was), ==, lrg_physics_asset_get_part_count (is));
	build.mass = 120.0;
	fat = lrg_physics_asset_new_for_build (rig, &build, &error);
	g_assert_no_error (error);
	for (i = 0; i < lrg_physics_asset_get_part_count (was); i++)
	{
		const LrgPhysicsAssetPart *a = lrg_physics_asset_get_part (was, i);
		const LrgPhysicsAssetPart *b = lrg_physics_asset_get_part (is, i);
		const LrgPhysicsAssetPart *c = lrg_physics_asset_get_part (fat, i);

		g_assert_cmpfloat (a->mass, ==, b->mass);
		g_assert_cmpfloat (a->radius, ==, b->radius);
		g_assert_cmpfloat (a->offset[0], ==, b->offset[0]);
		g_assert_cmpmem (a->half_extents, sizeof a->half_extents, b->half_extents, sizeof b->half_extents);
		g_assert_cmpfloat (c->mass, >, a->mass);
		sum += c->mass;
	}
	g_assert_cmpfloat_with_epsilon (sum, 120.0, 1e-3);
	/* a belly goes ahead */
	i = (guint) lrg_physics_asset_find_part (fat, "spine");
	g_assert_cmpfloat (lrg_physics_asset_get_part (fat, i)->offset[0], >, lrg_physics_asset_get_part (was, i)->offset[0] + 0.005f);
}

/* Flesh knows how thick fat is by another measurement: thighs and upper arms that got thicker by
 * their weight should be so by 0.5 to 2.5 times what flesh says of the fat alone (men get muscle as
 * well). */
static void
test_agrees_with_flesh (void)
{
	static const struct { LrgBodySegment segment; const gchar *place; gdouble radius; } limbs[] = {
		{ LRG_BODY_SEGMENT_THIGH, "thigh", 0.074 }, { LRG_BODY_SEGMENT_UPPER_ARM, "arm", 0.046 }, { LRG_BODY_SEGMENT_SHANK, "calf", 0.047 }
	};
	guint i;
	guint sex;

	for (sex = 0; sex < 2; sex++)
		for (i = 0; i < G_N_ELEMENTS (limbs); i++)
		{
			LrgBodyBuild build;
			gdouble      thick;
			gdouble      fat;

			g_assert_true (lrg_body_build_init (&build, 1.76, 33.0 * 1.76 * 1.76, sex));
			thick = limbs[i].radius * (lrg_body_build_get_thickness (&build, limbs[i].segment) - 1.0);
			fat = lrg_flesh_get_fat_thickness (limbs[i].place, 33.0, sex) - lrg_flesh_get_fat_thickness (limbs[i].place, 24.2, sex);
			g_test_message ("%s, %s at 33 kg/m2: %.1f mm thicker by weight, %.1f mm of fat by flesh", sex ? "woman" : "man", limbs[i].place, 1000.0 * thick, 1000.0 * fat);
			g_assert_cmpfloat (thick, >, 0.5 * fat);
			g_assert_cmpfloat (thick, <, 2.5 * fat);
		}
}

static gdouble
stands_at (const Build *how)
{
	Somebody who;
	gdouble  high;

	somebody_begin (&who, how, 0.8, 0.0);
	somebody_wait (&who, 2.0);
	high = somebody_high (&who);
	g_assert_cmpint (lrg_living_body_get_state (who.body), ==, LRG_LIVING_STANDS);
	somebody_end (&who);
	return high;
}

/* Where the balance point is.  Of two of one height the heavy one's is no lower: it went down as
 * obese men lost weight (Matrangola et al. 2008), by one per cent of the length of trunk and legs. */
static void
test_heights (void)
{
	Build         heavy = mean;
	const gdouble own = stands_at (&mean);

	heavy.mass = 110.0;
	g_test_message ("balance point: %.3f m; 110 kg %.3f; %s %.3f; %s %.3f; %s %.3f; %s %.3f", own, stands_at (&heavy), stout.name, stands_at (&stout), lanky.name, stands_at (&lanky),
	                strong.name, stands_at (&strong), laden.name, stands_at (&laden));
	g_assert_cmpfloat (stands_at (&heavy), >, own - 0.010);
	g_assert_cmpfloat (stands_at (&heavy), <, own + 0.040);
	g_assert_cmpfloat (stands_at (&stout), <, own - 0.05);
	g_assert_cmpfloat (stands_at (&lanky), >, own + 0.05);
	g_assert_cmpfloat (stands_at (&strong) / 1.80, >, own / 1.76);
	g_assert_cmpfloat (stands_at (&laden), >, stands_at (&strong) + 0.05);
}

/* N s within 0.2 s that somebody bears without a step */
static gdouble
bears (const Build *how,
       gdouble      x,
       gdouble      z)
{
	gdouble low = 5.0;
	gdouble high = 120.0;
	guint   i;
	guint   k;

	for (i = 0; i < 6; i++)
	{
		const gdouble push = 0.5 * (low + high);
		const gfloat  one[3] = { (gfloat) (x * push / 12.0), 0.0f, (gfloat) (z * push / 12.0) };
		Somebody      who;
		gdouble       was;

		somebody_begin (&who, how, 0.8, 0.0);
		somebody_wait (&who, 0.75);
		was = somebody_high (&who);
		for (k = 0; k < 12; k++)
		{
			g_assert_true (lrg_living_body_push (who.body, "hips", one, NULL));
			somebody_step (&who);
		}
		somebody_wait (&who, 2.0);
		if (lrg_living_body_get_n_steps (who.body) == 0 && somebody_high (&who) > 0.8 * was)
			low = push;
		else
			high = push;
		somebody_end (&who);
	}
	return low;
}

/* What a pendulum bears that stands on a foot @length long, 0.6 of that ahead of the balance
 * point: mass times that times the root of g / h.  The heavy one needs a harder push, as somebody
 * who watched them said; and how much harder is the pendulum's to say, to a third. */
static void
test_pushes (void)
{
	const Build *all[] = { &mean, &stout, &lanky, &strong, &laden };
	gdouble      push[G_N_ELEMENTS (all)];
	gdouble      by[G_N_ELEMENTS (all)];
	guint        i;

	for (i = 0; i < G_N_ELEMENTS (all); i++)
	{
		const gdouble mass = all[i]->mass + all[i]->load;

		push[i] = bears (all[i], 1.0, 0.0);
		by[i] = mass * 0.6 * 0.150 * all[i]->height * sqrt (G / stands_at (all[i]));
		g_test_message ("%s: %.0f N s ahead without a step, %.2f for each kg; a pendulum %.0f", all[i]->name, push[i], push[i] / mass, by[i]);
	}
	g_assert_cmpfloat (push[1], >, push[0]);
	g_assert_cmpfloat (push[0], >, push[2]);
	for (i = 1; i < G_N_ELEMENTS (all); i++)
	{
		g_assert_cmpfloat (push[i] / by[i], >, push[0] / by[0] / 1.33);
		g_assert_cmpfloat (push[i] / by[i], <, push[0] / by[0] * 1.33);
	}
}

/* the same bones, smaller */
static void
test_rig (void)
{
	g_autoptr(LrgRig)      rig = somebody_rig (1.76);
	g_autoptr(LrgRig)      small = lrg_rig_new_scaled (rig, 0.5);
	g_autoptr(LrgSkeleton) one = lrg_rig_create_skeleton (rig);
	g_autoptr(LrgSkeleton) other = lrg_rig_create_skeleton (small);
	guint                  i;

	g_assert_cmpuint (lrg_rig_get_n_bones (rig), ==, lrg_rig_get_n_bones (small));
	lrg_skeleton_calculate_world_poses (one);
	lrg_skeleton_calculate_world_poses (other);
	for (i = 0; i < lrg_rig_get_n_bones (rig); i++)
	{
		const LrgBonePose *a = lrg_bone_get_world_pose (lrg_skeleton_get_bone (one, (gint) i));
		const LrgBonePose *b = lrg_bone_get_world_pose (lrg_skeleton_get_bone (other, (gint) i));

		g_assert_cmpstr (lrg_rig_get_bone_name (rig, i), ==, lrg_rig_get_bone_name (small, i));
		g_assert_cmpfloat_with_epsilon (0.5f * a->position_y, b->position_y, 1e-5);
		g_assert_cmpfloat_with_epsilon (0.5f * a->position_z, b->position_z, 1e-5);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/living-build/shares", test_shares);
	g_test_add_func ("/living-build/places", test_places);
	g_test_add_func ("/living-build/strength", test_strength);
	g_test_add_func ("/living-build/parts", test_parts);
	g_test_add_func ("/living-build/agrees-with-flesh", test_agrees_with_flesh);
	g_test_add_func ("/living-build/rig", test_rig);
	g_test_add_func ("/living-build/heights", test_heights);
	g_test_add_func ("/living-build/pushes", test_pushes);
	return g_test_run ();
}
