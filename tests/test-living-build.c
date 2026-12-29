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
#include "lrg-living-scene.h"
#include "lrg-test-substances.h"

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
	lrg_body_build_free (g_steal_pointer (&other));
}

/* a ragdoll of somebody else's bones, and one whose bones say nothing */
static void
test_other_bones (void)
{
	g_autoptr(LrgPhysicsAsset) asset = lrg_physics_asset_new ();
	LrgBodyBuild               build;
	static const gchar *const  names[] = { "Hips", "Chest", "LeftThigh", "RightThigh", "tail" };
	gfloat                     sum = 0.0f;
	guint                      i;

	g_assert_true (lrg_body_build_init (&build, 1.76, 110.0, 0.0));
	for (i = 0; i < 5; i++)
	{
		g_autoptr(LrgPhysicsAssetPart) part = lrg_physics_asset_part_new (names[i]);

		part->shape = LRG_PHYSICS_ASSET_SHAPE_CAPSULE;
		part->radius = 0.08f;
		part->half_height = 0.12f;
		if (i == 4)
		{
			g_assert_true (lrg_physics_asset_set_person_build (asset, &build));
			for (i = 0; i < 4; i++)
				sum += lrg_physics_asset_get_part (asset, i)->mass;
			g_assert_cmpfloat (lrg_physics_asset_get_part (asset, 2)->radius, >, 0.085f);
			g_assert_cmpint (lrg_physics_asset_add_part (asset, part, NULL), >=, 0);
			break;
		}
		g_assert_cmpint (lrg_physics_asset_add_part (asset, part, NULL), >=, 0);
	}
	/* what is missing goes to all others, as with lrg_physics_asset_set_person_mass () */
	g_assert_cmpfloat_with_epsilon (sum, 110.0f, 0.01f);
	g_assert_false (lrg_physics_asset_set_person_build (asset, &build));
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

/* kg m2/s about the balance point of all of it, and N s */
static void
spin_of (Somebody *who,
         gdouble  *spin,
         gdouble  *momentum)
{
	gfloat center[3];
	gfloat velocity[3];
	guint  i;
	guint  k;

	lrg_living_body_get_balance (who->body, center, velocity, NULL);
	memset (spin, 0, 3 * sizeof *spin);
	memset (momentum, 0, 3 * sizeof *momentum);
	for (i = 0; i < lrg_ragdoll_get_part_count (who->ragdoll); i++)
	{
		const guint id = lrg_ragdoll_get_body (who->ragdoll, i);
		gdouble     mass;
		gfloat      at[3], v[3], w[3], m[16], own[3];
		gdouble     r[3], p[3];

		g_assert_true (lrg_dynamics_world_get_center_of_mass (who->world, id, at, NULL));
		g_assert_true (lrg_dynamics_world_get_linear_velocity (who->world, id, v, NULL));
		g_assert_true (lrg_dynamics_world_get_angular_velocity (who->world, id, w, NULL));
		g_assert_true (lrg_dynamics_world_get_transform (who->world, id, m, NULL));
		g_assert_true (lrg_dynamics_world_get_inertia (who->world, id, own, NULL));
		mass = lrg_dynamics_world_get_mass (who->world, id);
		for (k = 0; k < 3; k++)
		{
			r[k] = at[k] - center[k];
			p[k] = mass * (v[k] - velocity[k]);
			momentum[k] += mass * v[k];
		}
		spin[0] += r[1] * p[2] - r[2] * p[1];
		spin[1] += r[2] * p[0] - r[0] * p[2];
		spin[2] += r[0] * p[1] - r[1] * p[0];
		for (k = 0; k < 3; k++)
		{
			const gdouble about = own[k] * (w[0] * m[4 * k] + w[1] * m[4 * k + 1] + w[2] * m[4 * k + 2]);
			guint         j;

			for (j = 0; j < 3; j++)
				spin[j] += about * m[4 * k + j];
		}
	}
}

/* In the air nobody can turn or carry themselves on, whatever arms and legs do: spin and momentum
 * of all of it stay, but for the weight. */
static void
test_books_in_the_air (void)
{
	const Build *all[] = { &mean, &stout, &lanky, &strong };
	guint        i;
	guint        k;

	for (i = 0; i < G_N_ELEMENTS (all); i++)
	{
		Somebody     who;
		gdouble      was[3], p_was[3], is[3], p_is[3];
		gdouble      off = 0.0, p_off = 0.0, all_spin = 0.0;
		const gfloat still[3] = { 0.0f, 0.0f, 0.0f };

		somebody_begin (&who, all[i], 0.8, 60.0);
		lrg_dynamics_world_set_gravity (who.world, still, NULL);
		for (k = 0; k < 12; k++)
		{
			const gfloat chest[3] = { (gfloat) (0.05 * all[i]->mass), 0.0f, (gfloat) (0.04 * all[i]->mass) };
			const gfloat leg[3] = { 0.0f, 0.0f, (gfloat) (0.004 * all[i]->mass) };
			const gfloat arm[3] = { 0.0f, 0.0f, (gfloat) (0.002 * all[i]->mass) };

			/* turned over, one leg against the other and an arm against the ribs */
			g_assert_true (lrg_living_body_push (who.body, "chest", chest, NULL));
			g_assert_true (lrg_living_body_push (who.body, "lower_leg.L", leg, NULL));
			g_assert_true (lrg_living_body_push (who.body, "lower_arm.L", arm, NULL));
			somebody_step (&who);
		}
		spin_of (&who, was, p_was);
		for (k = 0; k < 90; k++)
		{
			guint j;

			somebody_step (&who);
			spin_of (&who, is, p_is);
			for (j = 0; j < 3; j++)
			{
				off = MAX (off, fabs (is[j] - was[j]));
				p_off = MAX (p_off, fabs (p_is[j] - p_was[j]));
			}
		}
		all_spin = sqrt (was[0] * was[0] + was[1] * was[1] + was[2] * was[2]);
		g_test_message ("%s: spin %.2f kg m2/s, off by %.3f after 1.5 s of moving limbs; momentum off by %.3f N s", all[i]->name, all_spin, off, p_off);
		g_assert_cmpfloat (all_spin, >, 1.0);
		g_assert_cmpfloat (off, <, 0.05 * all_spin);
		g_assert_cmpfloat (p_off, <, 0.005 * all[i]->mass);
		somebody_end (&who);
	}
}

/* A floor that gives nothing along itself: they slip, step and fall on it, and all of them goes
 * on as it went, for limbs that swing carry nobody. */
static void
test_books_on_ice (void)
{
	const Build *all[] = { &mean, &stout, &lanky, &strong };
	guint        i;
	guint        k;

	for (i = 0; i < G_N_ELEMENTS (all); i++)
	{
		const gfloat one[3] = { (gfloat) (0.3 * all[i]->mass / 12.0), 0.0f, (gfloat) (0.2 * all[i]->mass / 12.0) };
		Somebody     who;
		gdouble      spin[3], was[3], is[3], off = 0.0;

		somebody_begin (&who, all[i], 0.0, 0.0);
		for (k = 0; k < 12; k++)
		{
			g_assert_true (lrg_living_body_push (who.body, "chest", one, NULL));
			somebody_step (&who);
		}
		spin_of (&who, spin, was);
		for (k = 0; k < 150; k++)
		{
			somebody_step (&who);
			spin_of (&who, spin, is);
			off = MAX (off, hypot (is[0] - was[0], is[2] - was[2]));
		}
		g_test_message ("%s on ice: %.1f N s along the floor, off by %.3f after 2.5 s; %u steps", all[i]->name, hypot (was[0], was[2]), off, lrg_living_body_get_n_steps (who.body));
		g_assert_cmpfloat (off, <, 0.01 * hypot (was[0], was[2]));
		somebody_end (&who);
	}
}

/* Pushed about, falling and getting up: no two limbs of theirs stay in each other. */
static void
test_limbs (void)
{
	static const struct { const gchar *one, *other; gdouble skip; } pairs[] = {
		{ "upper_arm.L", "chest", 0.45 }, { "upper_arm.R", "chest", 0.45 }, { "upper_leg.L", "upper_leg.R", 0.0 }, { "lower_leg.L", "lower_leg.R", 0.0 },
		{ "lower_arm.L", "chest", 0.0 }, { "lower_arm.R", "chest", 0.0 }, { "lower_arm.L", "spine", 0.0 }, { "hand.L", "spine", 0.0 }, { "hand.R", "upper_leg.R", 0.0 }
	};
	const Build *all[] = { &mean, &stout, &strong };
	guint        i;

	for (i = 0; i < G_N_ELEMENTS (all); i++)
	{
		gdouble deepest[G_N_ELEMENTS (pairs)] = { 0.0 };
		guint   deep = 0, n = 0, way, p, k;

		for (way = 0; way < 8; way++)
		{
			const gdouble hard = way % 2 == 0 ? 0.5 : 1.0, turned = 0.25 * G_PI * way + 0.1;
			const gfloat  one[3] = { (gfloat) (hard * all[i]->mass / 12.0 * cos (turned)), 0.0f, (gfloat) (hard * all[i]->mass / 12.0 * sin (turned)) };
			Somebody      who;

			somebody_begin (&who, all[i], 0.8, 0.0);
			g_object_set (who.body, "rise-help", 0.3f, NULL);
			somebody_wait (&who, 0.5);
			for (k = 0; k < 360; k++)
			{
				if (k < 12)
					g_assert_true (lrg_living_body_push (who.body, "chest", one, NULL));
				somebody_step (&who);
				for (p = 0; p < G_N_ELEMENTS (pairs); p++)
				{
					const gdouble in = somebody_depth (&who, (guint) lrg_physics_asset_find_part (who.asset, pairs[p].one), (guint) lrg_physics_asset_find_part (who.asset, pairs[p].other), pairs[p].skip);

					deepest[p] = MAX (deepest[p], in);
					deep += in > 0.04;
					n++;
				}
			}
			somebody_end (&who);
		}
		for (p = 0; p < G_N_ELEMENTS (pairs); p++)
		{
			g_test_message ("%s: %s in %s, %.0f mm at most", all[i]->name, pairs[p].one, pairs[p].other, 1000.0 * deepest[p]);
			/* flesh is flat after 3 cm */
			g_assert_cmpfloat (deepest[p], <, 0.065);
		}
		g_assert_cmpfloat ((gdouble) deep / n, <, 0.01);
	}
}

/* m over the floor of the balance point of somebody in a level as physics gets them, with something
 * of steel at @at of theirs; its kg into @kg */
static gdouble
with_something (const gfloat *at,
                gfloat        body_mass,
                gfloat        belly,
                gdouble      *kg)
{
	gchar                        *dir = living_write_person ();
	g_autofree gchar             *path = g_build_filename (dir, "p.person.yaml", NULL);
	g_autoptr(LrgDynamicsWorld)   physics = lrg_dynamics_world_new ();
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)        entity = lrg_entity3d_new ();
	g_autoptr(LrgPersonComponent) person = lrg_person_component_new (path);
	g_autoptr(LrgLivingComponent) living = lrg_living_component_new ();
	const gfloat                  gravity[3] = { 0.0f, (gfloat) -G, 0.0f };
	gfloat                        center[3];
	gfloat                        is;

	lrg_dynamics_world_set_gravity (physics, gravity, NULL);
	(void) living_ground (physics);
	lrg_world3d_set_physics (world, physics);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "living", LRG_SUBSTANCE_SWITCH_ON);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "weight", LRG_SUBSTANCE_SWITCH_ON);
	g_object_set (person, "body-mass", body_mass, "belly", belly, "hips", 1.0f, "shoulders", 1.0f, "muscle", 0.0f, "wait", TRUE, NULL);
	g_object_get (person, "belly", &is, NULL);
	g_assert_cmpfloat (is, ==, belly);
	g_object_set (living, "female", 0.0f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (person));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (living));
	if (at != NULL)
	{
		g_autoptr(LrgEntity3D)              thing = lrg_entity3d_new ();
		g_autoptr(LrgColliderComponent3D)   seen = lrg_collider_component3d_new_box (0.06f, 0.06f, 0.06f);
		g_autoptr(LrgWeightComponent)       weight = lrg_weight_component_new ("steel");

		lrg_entity3d_set_position (thing, at);
		lrg_entity3d_add_component (thing, LRG_COMPONENT (seen));
		lrg_entity3d_add_component (thing, LRG_COMPONENT (weight));
		lrg_entity3d_add_child (entity, thing);
		lrg_world3d_add_entity (world, entity);
		*kg = lrg_weight_component_get_mass (weight);
	}
	else
		lrg_world3d_add_entity (world, entity);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_true (lrg_living_component_wake (living));
	lrg_living_body_get_balance (lrg_living_component_get_body (living), center, NULL, NULL);
	living_remove_person (dir);
	return center[1];
}

/* What they wear or hold up is in the balance point where it is, and what says nothing of where
 * is on the back, at the height of the chest. */
static void
test_things_worn (void)
{
	static const struct { const gchar *name; gfloat at[3]; } things[] = {
		{ "a helmet", { 0.0f, 1.72f, 0.0f } }, { "held up", { 0.10f, 2.0f, 0.0f } }, { "at the ankle", { 0.0f, 0.15f, 0.10f } }, { "nowhere", { 0.0f, 0.0f, 0.0f } }
	};
	gdouble own, kg = 0.0;
	guint   i;

	test_substances_use ();
	own = with_something (NULL, 75.0f, 1.0f, NULL);
	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		const gdouble with = with_something (things[i].at, 75.0f, 1.0f, &kg);
		const gdouble high = i < 3 ? things[i].at[1] : 1.31;
		const gdouble wants = (75.0 * own + kg * high) / (75.0 + kg);

		g_test_message ("%.1f kg %s: balance point %.3f m, by the lever %.3f, without %.3f", kg, things[i].name, with, wants, own);
		g_assert_cmpfloat (kg, >, 3.0);
		g_assert_cmpfloat_with_epsilon (with, wants, 0.02);
	}
	/* a heavier one, and where that sits, get here from a level */
	g_assert_cmpfloat (fabs (with_something (NULL, 110.0f, 1.0f, NULL) - own), <, 0.04);
	g_assert_cmpfloat (with_something (NULL, 110.0f, 4.0f, NULL), >, with_something (NULL, 110.0f, 1.0f, NULL));
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "living", LRG_SUBSTANCE_SWITCH_OFF);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "weight", LRG_SUBSTANCE_SWITCH_OFF);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/living-build/shares", test_shares);
	g_test_add_func ("/living-build/places", test_places);
	g_test_add_func ("/living-build/other-bones", test_other_bones);
	g_test_add_func ("/living-build/strength", test_strength);
	g_test_add_func ("/living-build/parts", test_parts);
	g_test_add_func ("/living-build/agrees-with-flesh", test_agrees_with_flesh);
	g_test_add_func ("/living-build/rig", test_rig);
	g_test_add_func ("/living-build/heights", test_heights);
	g_test_add_func ("/living-build/pushes", test_pushes);
	g_test_add_func ("/living-build/books-in-the-air", test_books_in_the_air);
	g_test_add_func ("/living-build/books-on-ice", test_books_on_ice);
	g_test_add_func ("/living-build/limbs", test_limbs);
	g_test_add_func ("/living-build/things-worn", test_things_worn);
	return g_test_run ();
}
