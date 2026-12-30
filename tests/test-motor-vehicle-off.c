/* test-motor-vehicle-off.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What was there before src/automotive/ is as it was in 0.45.0, to the bit: the arcade
 * LrgVehicle with its controller and its camera, people who stand and reach, bodies and
 * levels.  "test-motor-vehicle-off --print" prints the sums.
 */

#include "lrg-scene-checksum.h"

#define STEP (1.0f / 60.0f)

/* what the library of v0.45.0 gives, built from this file with the same compiler */
static const gchar arcade_before[] = "76c8eeed9384610a256a3c20eb8124d9469f8dfba8f70a3e73995bc02d268bf3";
static const gchar person_before[] = "67e0d743d01f6fd0186b8afb68b37e7cb7c899e44a5ddc29a0e4eb9efdb8ed63";
static const gchar bodies_before[] = "6a42af36fa5a00f32441f2b4d30ba30e8ff30c5a1f8c5ff4a31891045273fabf";

static gchar *
finish (GChecksum *sum)
{
	gchar *text = g_strdup (g_checksum_get_string (sum));

	g_checksum_free (sum);
	return text;
}

/* a pad that is played with for a minute, and a camera in each of its places */
static gchar *
sum_arcade (void)
{
	g_autoptr(LrgVehicle)           car = lrg_vehicle_new ();
	g_autoptr(LrgVehicleController) pad = lrg_vehicle_controller_new ();
	g_autoptr(LrgVehicleCamera)     camera = lrg_vehicle_camera_new ();
	g_autoptr(GRand)                rand = g_rand_new_with_seed (45);
	GChecksum                      *sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint                           i;

	lrg_vehicle_setup_standard_wheels (car, 2.6f, 1.5f, 0.32f);
	lrg_vehicle_enter (car);
	lrg_vehicle_controller_set_vehicle (pad, car);
	lrg_vehicle_controller_set_auto_reverse (pad, TRUE);
	lrg_vehicle_camera_set_vehicle (camera, car);
	for (i = 0; i < 3600; i++)
	{
		gfloat now[13];

		if (i % 45 == 0)
		{
			lrg_vehicle_controller_set_throttle_input (pad, (gfloat) g_rand_double (rand));
			lrg_vehicle_controller_set_brake_input (pad, g_rand_double (rand) > 0.7 ? 1.0f : 0.0f);
			lrg_vehicle_controller_set_steering_input (pad, (gfloat) g_rand_double_range (rand, -1.0, 1.0));
			lrg_vehicle_controller_set_handbrake_input (pad, g_rand_double (rand) > 0.9);
		}
		if (i % 400 == 399)
			lrg_vehicle_camera_cycle_mode (camera);
		lrg_vehicle_controller_update (pad, STEP);
		lrg_vehicle_update (car, STEP);
		lrg_vehicle_camera_update (camera, STEP);
		lrg_vehicle_get_position (car, &now[0], &now[1], &now[2]);
		lrg_vehicle_get_rotation (car, &now[3], &now[4], &now[5]);
		now[6] = lrg_vehicle_get_speed (car);
		{
			g_autoptr(GrlVector3) eye = lrg_camera3d_get_position (LRG_CAMERA3D (camera));
			g_autoptr(GrlVector3) at = lrg_camera3d_get_target (LRG_CAMERA3D (camera));

			now[7] = eye->x;
			now[8] = eye->y;
			now[9] = eye->z;
			now[10] = at->x;
			now[11] = at->y;
			now[12] = at->z;
		}
		scene_add (sum, now, G_N_ELEMENTS (now));
	}
	return finish (sum);
}

/* somebody stands, reaches, lays a hand on something and lets go */
static gchar *
sum_person (void)
{
	static const gchar *const     bones[] = { "head", "upperarm.L", "hand.L", "hand.R", "index3.L", "index3.R", "thumb3.L", "foot.L", "foot.R" };
	g_autofree gchar             *who = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "life", "people", "bruno.person.yaml", NULL);
	g_autofree gchar             *text = g_strdup_printf ("type: level\nname: room\nnodes:\n  - name: Who\n    components:\n"
	                                                      "      - {type: person3d, props: {person-path: %s}}\n", who);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, NULL);
	const gfloat                  cup[3] = { 0.35f, 1.1f, -0.2f }, wall[3] = { 0.45f, 1.3f, 0.2f }, ahead[3] = { 1.0f, 0.0f, 0.0f };
	GChecksum                    *sum = g_checksum_new (G_CHECKSUM_SHA256);
	LrgPersonComponent           *person;
	guint                         i, k, found = 0;

	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, NULL));
	person = (LrgPersonComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Who"), LRG_TYPE_PERSON_COMPONENT);
	for (i = 0; i < 180; i++)
	{
		if (i == 30)
			g_assert_true (lrg_person_component_reach (person, "hand.L", cup, 0.5f));
		if (i == 60)
			g_assert_true (lrg_person_component_lay_hand (person, "hand.R", wall, ahead, 0.5f));
		if (i == 120)
			g_assert_true (lrg_person_component_reach (person, "hand.L", NULL, 0.5f));
		lrg_world3d_step (world, STEP);
		for (k = 0; k < G_N_ELEMENTS (bones); k++)
		{
			gfloat at[3] = { 0.0f, 0.0f, 0.0f };

			found += lrg_person_component_get_bone_position (person, bones[k], at) ? 1 : 0;
			scene_add (sum, at, 3);
		}
	}
	/* sums of nothing would always be the same */
	g_assert_cmpuint (found, >, 170 * 6);
	return finish (sum);
}

static const struct
{
	const gchar *name;
	const gchar *before;
	gchar       *(*make) (void);
} sums[] = {
	{ "arcade", arcade_before, sum_arcade },
	{ "person", person_before, sum_person },
	{ "bodies", bodies_before, scene_bodies }
};

static void
test_before (gconstpointer data)
{
	const guint       i = GPOINTER_TO_UINT (data);
	g_autofree gchar *now = sums[i].make ();

#ifdef __x86_64__
	g_assert_cmpstr (now, ==, sums[i].before);
#else
	g_test_skip ("the sums are those of x86-64: other processors have other last digits in the oldest parts");
#endif
}

int
main (int    argc,
      char **argv)
{
	const gboolean print = argc > 1 && g_str_equal (argv[1], "--print");
	guint          i;

	(void) scene_vehicle;
	(void) scene_level;
	g_test_init (&argc, &argv, NULL);
	if (!lrg_engine_startup (lrg_engine_get_default (), NULL))
		return 1;
	if (print)
	{
		for (i = 0; i < G_N_ELEMENTS (sums); i++)
			g_print ("%s %s\n", sums[i].name, sums[i].make ());
		return 0;
	}
	for (i = 0; i < G_N_ELEMENTS (sums); i++)
	{
		g_autofree gchar *path = g_strconcat ("/motor-vehicle-off/", sums[i].name, NULL);

		g_test_add_data_func (path, GUINT_TO_POINTER (i), test_before);
	}
	return g_test_run ();
}
