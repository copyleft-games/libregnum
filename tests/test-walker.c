/* test-walker.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `walker3d` in levels: what is underfoot, where the bones of a person really are on stairs,
 * a slope and rubble, signals, and the switch.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define DT  (1.0f / 60.0f)
#define SAM "../examples/data/photoreal-game/people/sam.person.yaml"

typedef struct
{
	LrgWorld3D         *world;
	LrgLevel           *level;
	LrgEntity3D        *who;
	LrgWalkerComponent *walker;
	LrgPersonComponent *person;
} Course;

/* Nodes of a floor of @more and somebody on it, with a body when @person says so. */
static void
open_course (Course      *course,
             gboolean     person,
             const gchar *walker,
             const gchar *more)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *yaml = g_strdup_printf (
		"type: level\n"
		"name: course\n"
		"nodes:\n"
		"  - name: Who\n"
		"    components:\n"
		"%s"
		"      - {type: walker3d, props: {%s}}\n"
		"%s",
		person ? "      - {type: person3d, props: {person-path: " SAM ", look-weight: 0}}\n" : "", walker, more);

	memset (course, 0, sizeof *course);
	course->level = lrg_level_serializer_load_from_data (serializer, yaml, -1, &error);
	g_assert_no_error (error);
	course->world = lrg_world3d_new ();
	(void) lrg_world3d_ensure_physics (course->world);
	g_assert_true (lrg_level_instantiate_3d (course->level, course->world, NULL, &error));
	g_assert_no_error (error);
	course->who = lrg_world3d_find_by_name (course->world, "Who");
	course->walker = LRG_WALKER_COMPONENT (lrg_entity3d_get_component (course->who, LRG_TYPE_WALKER_COMPONENT));
	course->person = person ? LRG_PERSON_COMPONENT (lrg_entity3d_get_component (course->who, LRG_TYPE_PERSON_COMPONENT)) : NULL;
}

static void
close_course (Course *course)
{
	g_clear_object (&course->world);
	g_clear_object (&course->level);
}

/* a box that stands with its top at @top */
static void
add_box (GString     *out,
         const gchar *name,
         gdouble      x,
         gdouble      top,
         gdouble      half,
         gdouble      wide,
         const gchar *more)
{
	g_string_append_printf (out,
	                        "  - name: %s\n"
	                        "    transform: {location: [%.4f, %.4f, 0]}\n"
	                        "    physics: {body: static, shapes: [{kind: box, half_extents: [%.4f, 1, %.4f]}]}\n"
	                        "%s",
	                        name, x, top - 1.0, half, wide, more);
}

static void
move_to (Course *course,
         gfloat  x,
         gfloat  y)
{
	lrg_entity3d_set_position_xyz (course->who, x, y, 0.0f);
	lrg_world3d_step (course->world, DT);
}

static void
count_side (LrgWalkerComponent *walker,
            guint               side,
            guint              *counts)
{
	(void) walker;
	g_assert_cmpuint (side, <=, 1);
	counts[side]++;
}

static void
count_fall (LrgWalkerComponent *walker,
            guint              *falls)
{
	(void) walker;
	(*falls)++;
}

/* The friction of a floor is that of what it is made of, wet or dry, and of ice. */
static void
test_ground (void)
{
	static const struct { const gchar *more; gdouble least; gdouble most; } floors[] = {
		{ "", 0.6, 1.0 },
		{ "    components:\n      - {type: weight3d, props: {made-of: concrete}}\n", 0.8, 1.1 },
		{ "    components:\n      - {type: weight3d, props: {made-of: ice}}\n", 0.0, 0.2 },
		{ "    components:\n      - {type: drive-surface3d, props: {friction: 0.4}}\n", 0.3, 0.4 },
	};
	guint i, t;

	for (i = 0; i < G_N_ELEMENTS (floors); i++)
	{
		g_autoptr(GString) nodes = g_string_new (NULL);
		Course             course;
		LrgStrideFoot      foot;

		add_box (nodes, "Floor", 0.0, 0.0, 50.0, 50.0, floors[i].more);
		open_course (&course, FALSE, "footwear: tennis, mass: 80", nodes->str);
		for (t = 0; t < 30; t++)
			move_to (&course, 0.0f, 0.0f);
		g_assert_true (lrg_stride_get_foot (lrg_walker_component_get_stride (course.walker), 0, &foot));
		g_test_message ("floor %u holds with %.2f of the load", i, foot.holds / foot.load);
		g_assert_true (foot.down);
		g_assert_cmpfloat_with_epsilon (foot.load, 40.0 * 9.80665, 1e-3);
		g_assert_cmpfloat (foot.holds / foot.load, >, floors[i].least);
		g_assert_cmpfloat (foot.holds / foot.load, <, floors[i].most);
		close_course (&course);
	}
}

/* Where the bones of Sam really are.  The ankle of the rig is 8.5 cm over a flat sole. */
static void
test_contact (void)
{
	g_autoptr(GString) nodes = g_string_new (NULL);
	Course             course;
	gfloat             x = 0.0f, y = 0.0f;
	gdouble            worst = 0.0, moved = 0.0;
	gfloat             last[2][3];
	gboolean           was[2] = { FALSE, FALSE };
	guint              i, k, t, n = 0;

	add_box (nodes, "Floor", 0.0, 0.0, 50.0, 50.0, "");
	for (i = 0; i < 6; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Step%u", i);

		add_box (nodes, name, 2.0 + 0.32 * i + (i == 5 ? 3.0 : 0.16), 0.17 * (i + 1), i == 5 ? 3.0 : 0.16, 1.0, "");
	}
	open_course (&course, TRUE, "footwear: boot, mass: 80", nodes->str);
	for (t = 0; t < 900; t++)
	{
		const gfloat want = x < 1.9f ? 0.0f : MIN ((x - 1.84f) / 0.32f, 6.0f) * 0.17f;

		x += (t < 60 ? 0.0f : x > 1.4f && x < 4.0f ? 0.6f : 1.2f) * DT;
		y += (want - y) * 0.2f;
		move_to (&course, x, y);
		for (k = 0; k < 2 && t > 90; k++)
		{
			LrgStrideFoot foot;
			gfloat        ankle[3];

			(void) lrg_stride_get_foot (lrg_walker_component_get_stride (course.walker), k, &foot);
			g_assert_true (lrg_person_component_get_bone_position (course.person, k == 0 ? "foot.L" : "foot.R", ankle));
			if (foot.down && foot.part > 0.2 && foot.part < 0.5)
			{
				worst = MAX (worst, fabs (ankle[1] - foot.at[1] - 0.085));
				if (was[k])
					moved = MAX (moved, hypot (ankle[0] - last[k][0], ankle[2] - last[k][2]));
				n++;
				was[k] = TRUE;
			}
			else
				was[k] = FALSE;
			memcpy (last[k], ankle, sizeof ankle);
		}
	}
	g_test_message ("%u looks at feet that are flat: ankle at most %.1f mm off, moves at most %.2f mm a step", n, 1e3 * worst, 1e3 * moved);
	g_assert_cmpuint (n, >, 200);
	g_assert_cmpfloat (worst, <, 0.004);
	g_assert_cmpfloat (moved, <, 0.002);
	close_course (&course);
}

/* Off, the animation has the legs, to the bit as without a walker. */
static void
test_off (void)
{
	guint i, t;
	gfloat ankles[3][3];

	for (i = 0; i < 3; i++)
	{
		g_autoptr(GString) nodes = g_string_new (NULL);
		Course             course;

		add_box (nodes, "Floor", 0.0, 0.0, 50.0, 50.0, "");
		open_course (&course, TRUE, "footwear: boot", nodes->str);
		if (i == 1)
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (course.who)), LRG_FOOT_SYSTEM_FOOTING, LRG_SUBSTANCE_SWITCH_OFF);
		else if (i == 2)
			lrg_entity3d_remove_component (course.who, LRG_COMPONENT (course.walker));
		for (t = 0; t < 137; t++)
			move_to (&course, 1.3f * t * DT, 0.0f);
		if (i == 1)
			g_assert_null (lrg_walker_component_get_stride (course.walker));
		g_assert_true (lrg_person_component_get_bone_position (course.person, "foot.L", ankles[i]));
		close_course (&course);
	}
	g_assert_cmpmem (ankles[1], sizeof ankles[1], ankles[2], sizeof ankles[2]);
	g_assert_true (memcmp (ankles[0], ankles[1], sizeof ankles[0]) != 0);
}

static void
test_signals (void)
{
	g_autoptr(GString) nodes = g_string_new (NULL);
	Course             course;
	guint              steps[2] = { 0, 0 }, slips[2] = { 0, 0 }, falls = 0;
	guint              t;
	LrgStrideReading   now;

	add_box (nodes, "Floor", 0.0, 0.0, 50.0, 50.0, "    components:\n      - {type: weight3d, props: {made-of: ice}}\n");
	open_course (&course, FALSE, "footwear: dress, mass: 80, leg: 0.9", nodes->str);
	g_signal_connect (course.walker, "stepped", G_CALLBACK (count_side), steps);
	g_signal_connect (course.walker, "slipped", G_CALLBACK (count_side), slips);
	g_signal_connect (course.walker, "fell", G_CALLBACK (count_fall), &falls);
	for (t = 0; t < 600; t++)
		move_to (&course, 1.5f * t * DT, 0.0f);
	g_test_message ("%u and %u steps, %u and %u slips, %u falls", steps[0], steps[1], slips[0], slips[1], falls);
	g_assert_cmpuint (steps[0], >=, 9);
	g_assert_cmpuint (steps[1], >=, 9);
	g_assert_cmpuint (slips[0] + slips[1], >, 5);
	g_assert_cmpuint (falls, ==, 1);
	lrg_walker_component_get_up (course.walker);
	lrg_stride_read (lrg_walker_component_get_stride (course.walker), &now);
	g_assert_false (now.falls);
	/* points on the feet, and it goes well */
	g_object_set (course.walker, "footwear", "crampon", NULL);
	slips[0] = slips[1] = 0;
	for (t = 600; t < 1200; t++)
		move_to (&course, 1.5f * t * DT, 0.0f);
	g_assert_cmpuint (slips[0] + slips[1], ==, 0);
	g_assert_cmpuint (falls, ==, 1);
	close_course (&course);
}

/* In ground that gives, and what is on the feet by name, by file, or wrong. */
static void
test_soft (void)
{
	Course           course;
	LrgStrideFoot    foot;
	LrgFootwearSpec  spec;
	g_autofree gchar *folder = g_dir_make_tmp ("walker-XXXXXX", NULL);
	g_autofree gchar *file = g_build_filename (folder, "old.footwear.yaml", NULL);
	g_autoptr(GError) error = NULL;
	gdouble          deepest = 0.0;
	gfloat           care, mass, leg;
	guint            t, mask;

	open_course (&course, FALSE, "mass: 80, care: 0.25, leg: 0.8, ground-mask: 1",
	             "  - name: Field\n"
	             "    components:\n"
	             "      - {type: ground3d, props: {size-x: 8, size-z: 4, soil: loam, depth: 0.5}}\n");
	for (t = 0; t < 120; t++)
	{
		move_to (&course, 0.8f * t * DT, 0.0f);
		(void) lrg_stride_get_foot (lrg_walker_component_get_stride (course.walker), 0, &foot);
		deepest = MAX (deepest, foot.sunk);
	}
	g_test_message ("bare feet go %.1f mm into loam", 1e3 * deepest);
	g_assert_cmpfloat (deepest, >, 0.001);
	g_assert_cmpfloat (deepest, <, 0.05);
	g_object_get (course.walker, "care", &care, "mass", &mass, "leg", &leg, "ground-mask", &mask, NULL);
	g_assert_cmpfloat (care, ==, 0.25f);
	g_assert_cmpfloat (mass, ==, 80.0f);
	g_assert_cmpfloat (leg, ==, 0.8f);
	g_assert_cmpuint (mask, ==, 1);
	g_object_set (course.walker, "care", 0.5f, "mass", 90.0f, NULL);

	g_assert_true (g_file_set_contents (file, "like: boot\ndepth: 0.002\n", -1, &error));
	g_assert_no_error (error);
	g_object_set (course.walker, "footwear", file, NULL);
	move_to (&course, 1.6f, 0.0f);
	lrg_footwear_get_spec (lrg_stride_get_footwear (lrg_walker_component_get_stride (course.walker)), &spec);
	g_assert_cmpfloat_with_epsilon (spec.depth, 0.002, 1e-8);
	/* by its name in a folder of footwear */
	g_setenv ("LRG_FOOTWEAR_PATH", folder, TRUE);
	g_object_set (course.walker, "footwear", "old", NULL);
	move_to (&course, 1.6f, 0.0f);
	lrg_footwear_get_spec (lrg_stride_get_footwear (lrg_walker_component_get_stride (course.walker)), &spec);
	g_assert_cmpfloat_with_epsilon (spec.depth, 0.002, 1e-8);
	/* there is none: told once, and barefoot */
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*no footwear \"clogs\"*");
	g_object_set (course.walker, "footwear", "clogs", NULL);
	move_to (&course, 1.6f, 0.0f);
	move_to (&course, 1.6f, 0.0f);
	g_test_assert_expected_messages ();
	lrg_footwear_get_spec (lrg_stride_get_footwear (lrg_walker_component_get_stride (course.walker)), &spec);
	g_assert_cmpint (spec.tread, ==, LRG_FOOTWEAR_TREAD_TOES);
	(void) g_unlink (file);
	(void) g_rmdir (folder);
	close_course (&course);
	{
		g_autoptr(LrgWalkerComponent) alone = lrg_walker_component_new ();

		g_assert_null (lrg_walker_component_get_stride (alone));
		lrg_walker_component_get_up (alone);
	}
}

/* Ground that takes the place of a landscape is what one stands on, though the hill still
 * tells its height there; and after a reset nobody has walked on it. */
static void
test_landscape (void)
{
	g_autofree gchar   *path = g_build_filename (g_get_tmp_dir (), "lrg-test-walker.landscape.yaml", NULL);
	g_autofree gchar   *nodes = NULL;
	g_autoptr(GError)   error = NULL;
	Course              course;
	LrgGroundComponent *field;
	LrgSoleState        sole;
	guint               t;

	g_assert_true (g_file_set_contents (path, "type: landscape\nname: test\nseed: 5\ncells: 256\ncell-size: 1\nhills: 8\nhill-size: 90\nrim: 0\ncalm: 0\n", -1, &error));
	g_assert_no_error (error);
	nodes = g_strdup_printf ("  - name: Land\n"
	                         "    components:\n"
	                         "      - {type: landscape3d, props: {landscape-path: %s, solid: true}}\n"
	                         "  - name: Field\n"
	                         "    transform: {location: [40, 0, 0]}\n"
	                         "    components:\n"
	                         "      - {type: ground3d, props: {size-x: 20, size-z: 6, soil: mud, depth: 0.3, terrain: Land}}\n", path);
	open_course (&course, FALSE, "mass: 80, footwear: boot", nodes);
	for (t = 0; t < 420; t++)
	{
		const gfloat x = 36.0f + 1.0f * t * DT;
		gfloat       height;

		g_assert_true (lrg_landscape_component_height_at (LRG_LANDSCAPE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (course.world, "Land"),
		                                                                                                      LRG_TYPE_LANDSCAPE_COMPONENT)), x, 0.0f, &height));
		move_to (&course, x, height);
	}
	/* mud all the way: they never got clean between two steps */
	g_assert_true (lrg_stride_get_sole (lrg_walker_component_get_stride (course.walker), 0, &sole));
	g_test_message ("%.2f of the tread is full", sole.packed);
	g_assert_cmpfloat (sole.packed, >, 0.45);
	g_assert_cmpfloat (sole.mud, ==, 1.0);
	field = LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (course.world, "Field"), LRG_TYPE_GROUND_COMPONENT));
	g_assert_nonnull (lrg_ground_component_get_soles (field));
	lrg_ground_component_reset (field);
	g_assert_null (lrg_ground_component_get_soles (field));
	for (t = 0; t < 60; t++)
		move_to (&course, 43.0f + 1.0f * t * DT, 0.0f);
	close_course (&course);
	(void) g_remove (path);
}

/* Prints lie where the feet were, in columns of their own; the ground of the wheels is as it
 * was, and what a tool does to it wipes them out. */
static void
test_prints (void)
{
	Course              course;
	LrgGroundComponent *field;
	LrgGround          *ground, *soles;
	LrgStrideFoot       foot;
	gdouble             places[32][2];
	guint               n = 0, i, t;
	gboolean            down = FALSE;

	open_course (&course, FALSE, "mass: 80, footwear: boot",
	             "  - name: Field\n"
	             "    components:\n"
	             "      - {type: ground3d, props: {size-x: 12, size-z: 4, soil: loam, depth: 0.5}}\n");
	field = LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (course.world, "Field"), LRG_TYPE_GROUND_COMPONENT));
	g_assert_null (lrg_ground_component_get_soles (field));
	for (t = 0; t < 420; t++)
	{
		move_to (&course, -3.0f + 1.2f * MAX (t * DT - 1.0f, 0.0f), 0.0f);
		(void) lrg_stride_get_foot (lrg_walker_component_get_stride (course.walker), 1, &foot);
		if (foot.down && foot.part > 0.9 && !down && t > 90 && n < G_N_ELEMENTS (places))
		{
			places[n][0] = foot.at[0];
			places[n++][1] = foot.at[2];
		}
		down = foot.down && foot.part > 0.9;
	}
	ground = lrg_ground_component_get_ground (field);
	soles = lrg_ground_component_get_soles (field);
	g_assert_nonnull (soles);
	g_assert_cmpfloat (lrg_ground_get_cell (soles), ==, 0.005);
	g_test_message ("%u prints of the right foot, %u fine tiles", n, lrg_ground_get_n_tiles (soles));
	g_assert_cmpuint (n, >=, 4);
	g_assert_cmpuint (lrg_ground_get_n_tiles (soles), <, 36 * n);
	g_assert_true (lrg_ground_balances (soles));
	for (i = 0; i < n; i++)
	{
		/* the ball of the foot, and between two steps */
		g_assert_cmpfloat (lrg_ground_get_height (soles, places[i][0] + 0.07, places[i][1]), <, -0.003);
		g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (soles, places[i][0] + 0.32, places[i][1]), 0.0, 1e-6);
		g_assert_cmpfloat (lrg_ground_get_height (ground, places[i][0] + 0.07, places[i][1]), ==, 0.0);
	}
	/* something heavy goes over the first of them */
	(void) lrg_ground_press (ground, places[0][0], places[0][1], 0.5, 0.4, 0.0, 60e3);
	move_to (&course, 5.0f, 0.0f);
	move_to (&course, 5.0f, 0.0f);
	g_assert_cmpfloat (lrg_ground_get_height (ground, places[0][0] + 0.07, places[0][1]), <, -0.01);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (soles, places[0][0] + 0.07, places[0][1]), lrg_ground_get_height (ground, places[0][0] + 0.07, places[0][1]), 2e-3);
	g_assert_cmpfloat (lrg_ground_get_height (soles, places[n - 1][0] + 0.07, places[n - 1][1]), <, -0.003);
	close_course (&course);

	/* none are wanted */
	open_course (&course, FALSE, "mass: 80",
	             "  - name: Field\n"
	             "    components:\n"
	             "      - {type: ground3d, props: {size-x: 12, size-z: 4, soil: mud, depth: 0.5, sole-cell: 0}}\n");
	for (t = 0; t < 120; t++)
		move_to (&course, 1.2f * t * DT, 0.0f);
	field = LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (course.world, "Field"), LRG_TYPE_GROUND_COMPONENT));
	g_assert_null (lrg_ground_component_get_soles (field));
	close_course (&course);
}

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *pulse,
          guint          *n)
{
	(void) bus;
	if (lrg_air_pulse_get_kind (pulse) == LRG_AIR_PULSE_FOOTSTEP)
		(*n)++;
}

/* A step is told with what it sounds like, and is heard where there is air that carries it. */
static void
test_steps_sound (void)
{
	static const struct { const gchar *more; LrgFootstepGround sounds; } floors[] = {
		{ "    components:\n      - {type: weight3d, props: {made-of: concrete}}\n", LRG_FOOTSTEP_GROUND_STONE },
		{ "    components:\n      - {type: weight3d, props: {made-of: oak}}\n", LRG_FOOTSTEP_GROUND_BOARDS },
		{ "    components:\n      - {type: weight3d, props: {made-of: mild-steel}}\n", LRG_FOOTSTEP_GROUND_METAL },
		{ "    components:\n      - {type: weight3d, props: {made-of: fresh-snow}}\n", LRG_FOOTSTEP_GROUND_SNOW },
		{ "    components:\n      - {type: weight3d, props: {made-of: ice}}\n", LRG_FOOTSTEP_GROUND_ICE },
	};
	guint i, t;

	for (i = 0; i < G_N_ELEMENTS (floors) + 1; i++)
	{
		g_autoptr(GString) nodes = g_string_new ("  - name: Air\n    components:\n      - {type: air-sound3d, props: {size-x: 8, size-y: 4, size-z: 8, cell: 0.5}}\n");
		Course             course;
		LrgFootstep        step;
		guint              steps[2] = { 0, 0 }, heard = 0;

		add_box (nodes, "Floor", 0.0, 0.0, 50.0, 50.0, floors[i % G_N_ELEMENTS (floors)].more);
		open_course (&course, FALSE, "footwear: dress, mass: 90, care: 0.1", nodes->str);
		if (i == G_N_ELEMENTS (floors))
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (course.who)), LRG_FOOT_SYSTEM_FOOTSTEPS, LRG_SUBSTANCE_SWITCH_OFF);
		g_assert_false (lrg_walker_component_get_step (course.walker, &step));
		g_signal_connect (course.walker, "stepped", G_CALLBACK (count_side), steps);
		g_signal_connect (lrg_air_sound_bus_get (course.world), "sound", G_CALLBACK (on_sound), &heard);
		for (t = 0; t < 150; t++)
			move_to (&course, 0.5f * t * DT, 0.0f);
		g_assert_cmpuint (steps[0] + steps[1], >=, 2);
		g_assert_true (lrg_walker_component_get_step (course.walker, &step));
		g_assert_cmpint (step.ground, ==, floors[i % G_N_ELEMENTS (floors)].sounds);
		g_assert_cmpfloat (step.hardness, ==, 90.0);
		g_assert_cmpfloat_with_epsilon (step.weight, 90.0 * 9.80665, 1e-3);
		g_assert_cmpuint (heard, ==, i == G_N_ELEMENTS (floors) ? 0 : steps[0] + steps[1]);
		close_course (&course);
	}
}

/* Up a slope with a load: slower and slower, and never without the switch. */
static void
test_effort (void)
{
	gdouble  speeds[2] = { 0.0, 0.0 };
	guint    on, t;

	for (on = 0; on < 2; on++)
	{
		Course           course;
		LrgEffortReading now;
		gdouble          x = 0.0, speed = 0.0;
		gfloat           load, fitness;

		/* land that rises by a third */
		open_course (&course, FALSE, "footwear: boot, mass: 110, load: 30, fitness: 35, leg: 0.9",
		             "  - name: Hill\n"
		             "    transform: {rotation: [0, 0, 0.32175]}\n"
		             "    physics: {body: static, shapes: [{kind: box, half_extents: [900, 0.001, 5]}]}\n");
		if (on)
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (course.who)), LRG_FOOT_SYSTEM_EFFORT, LRG_SUBSTANCE_SWITCH_ON);
		g_assert_cmpfloat (lrg_walker_component_get_speed (course.walker, 1.5), ==, 1.5);
		for (t = 0; t < 7200; t++)
		{
			speed = lrg_walker_component_get_speed (course.walker, 1.5);
			x += speed * DT;
			move_to (&course, (gfloat) x, (gfloat) (x / 3.0));
		}
		speeds[on] = speed;
		g_object_get (course.walker, "load", &load, "fitness", &fitness, NULL);
		g_assert_cmpfloat (load, ==, 30.0f);
		g_assert_cmpfloat (fitness, ==, 35.0f);
		if (!on)
			g_assert_null (lrg_walker_component_get_effort (course.walker));
		else
		{
			lrg_effort_read (lrg_walker_component_get_effort (course.walker), &now);
			g_test_message ("two minutes uphill: %.0f m, now %.2f m/s, pulse %.0f, %.2f left", x, speed, now.pulse, now.reserve);
			g_assert_cmpfloat (now.pulse, >, 140.0);
			g_assert_cmpfloat (now.reserve, <, 0.5);
		}
		close_course (&course);
	}
	g_assert_cmpfloat (speeds[0], >, 1.45);
	g_assert_cmpfloat (speeds[1], <, 0.7);
}

/* Out of mud onto a floor: marks that get fainter with each step; water dries. */
static void
test_marks (void)
{
	Course      course;
	LrgSoleMark mark, other;
	LrgSoleState sole;
	guint       n, i, t, most;
	gdouble     last[2] = { 2.0, 2.0 };

	open_course (&course, FALSE, "mass: 80, footwear: boot, max-marks: 12",
	             "  - name: Field\n"
	             "    transform: {location: [-3, 0, 0]}\n"
	             "    components:\n"
	             "      - {type: ground3d, props: {size-x: 6, size-z: 4, soil: mud, depth: 0.5}}\n"
	             "  - name: Floor\n"
	             "    transform: {location: [10, -1, 0]}\n"
	             "    physics: {body: static, shapes: [{kind: box, half_extents: [9.94, 1, 4]}]}\n");
	for (t = 0; t < 120; t++)
		move_to (&course, -3.6f + 1.2f * t * DT, 0.0f);
	g_assert_cmpuint (lrg_walker_component_get_n_marks (course.walker), ==, 0);
	g_assert_false (lrg_walker_component_get_mark (course.walker, 0, &mark));
	g_assert_true (lrg_stride_get_sole (lrg_walker_component_get_stride (course.walker), 0, &sole));
	g_assert_cmpfloat (sole.mud, >, 0.9);
	for (; t < 420; t++)
		move_to (&course, -3.6f + 1.2f * t * DT, 0.0f);
	n = lrg_walker_component_get_n_marks (course.walker);
	g_test_message ("%u marks", n);
	g_assert_cmpuint (n, >=, 5);
	g_assert_cmpuint (n, <=, 12);
	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_walker_component_get_mark (course.walker, i, &mark));
		g_test_message ("mark %u at %.2f m: mud %.2f, water %.2f", i, mark.at[0], mark.mud, mark.water);
		g_assert_cmpfloat (mark.at[0], >, 0.0);
		g_assert_cmpfloat (mark.at[1], ==, 0.0);
		g_assert_cmpfloat (mark.mud, <, last[mark.side]);
		g_assert_cmpfloat (mark.color[0], >, mark.color[2]);
		g_assert_cmpfloat (mark.length, ==, 0.31);
		last[mark.side] = mark.mud;
	}
	/* stands still: the water dries and the mud stays */
	g_assert_true (lrg_walker_component_get_mark (course.walker, n - 1, &mark));
	for (t = 0; t < 3600; t++)
		move_to (&course, 4.8f, 0.0f);
	g_assert_true (lrg_walker_component_get_mark (course.walker, n - 1, &other));
	g_assert_cmpfloat (other.mud, ==, mark.mud);
	g_assert_cmpfloat (other.water, <, 0.6 * mark.water);
	g_object_get (course.walker, "max-marks", &most, NULL);
	g_assert_cmpuint (most, ==, 12);
	g_object_set (course.walker, "max-marks", 2, NULL);
	g_assert_cmpuint (lrg_walker_component_get_n_marks (course.walker), ==, 2);
	g_object_set (course.walker, "max-marks", 0, NULL);
	g_assert_cmpuint (lrg_walker_component_get_n_marks (course.walker), ==, 0);
	close_course (&course);
}

/* Somebody with a living body who slips on ice falls by physics, gets up, and walks on. */
static void
fall_on (const gchar *floor)
{
	Course              course;
	LrgLivingComponent *living;
	LrgStrideReading    now;
	guint               falls = 0, t, held = 0;
	gfloat              hips[3], lowest = 2.0f, x = 0.0f;
	LrgSubstanceParts  *parts;

	open_course (&course, TRUE, "footwear: dress, mass: 80",
	             floor);
	living = lrg_living_component_new ();
	lrg_entity3d_add_component (course.who, LRG_COMPONENT (living));
	parts = lrg_substance_parts_ensure (G_OBJECT (course.world));
	lrg_substance_parts_set (parts, "living", LRG_SUBSTANCE_SWITCH_ON);
	g_signal_connect (course.walker, "fell", G_CALLBACK (count_fall), &falls);
	for (t = 0; t < 1200 && falls == 0; t++)
		move_to (&course, x = 1.7f * t * DT, 0.0f);
	g_assert_cmpuint (falls, ==, 1);
	g_assert_cmpfloat (lrg_walker_component_get_speed (course.walker, 1.0), ==, 0.0);
	for (t = 0; t < 1800; t++)
	{
		lrg_world3d_step (course.world, DT);
		held += lrg_living_component_get_body (living) != NULL;
		g_assert_true (lrg_person_component_get_bone_position (course.person, "hips", hips));
		lowest = MIN (lowest, hips[1]);
		if (t > 60 && lrg_living_component_get_body (living) == NULL)
			break;
	}
	g_test_message ("fell at %.1f m, %u steps in physics, hips at %.2f m at the lowest", (gdouble) x, held, (gdouble) lowest);
	g_assert_cmpuint (held, >, 30);
	g_assert_cmpfloat (lowest, <, 0.6f);
	lrg_world3d_step (course.world, DT);
	if (lrg_living_component_get_body (living) == NULL)
	{
		lrg_stride_read (lrg_walker_component_get_stride (course.walker), &now);
		g_assert_false (now.falls);
		g_assert_cmpfloat (lrg_walker_component_get_speed (course.walker, 0.3), >, 0.1);
	}
	g_object_unref (living);
	close_course (&course);
}

static void
test_falls (void)
{
	fall_on ("  - name: Floor\n"
	         "    transform: {location: [0, -1, 0]}\n"
	         "    physics: {body: static, shapes: [{kind: box, half_extents: [50, 1, 50]}]}\n"
	         "    components:\n"
	         "      - {type: weight3d, props: {made-of: ice}}\n");
	/* only the feet know that this one is slick; who falls keeps that for a moment */
	fall_on ("  - name: Floor\n"
	         "    transform: {location: [0, -1, 0]}\n"
	         "    physics: {body: static, shapes: [{kind: box, half_extents: [50, 1, 50]}]}\n"
	         "    components:\n"
	         "      - {type: drive-surface3d, props: {friction: 0.12, wetness: 1}}\n");
}

static const gchar save_nodes[] =
	"  - name: Field\n"
	"    guid: 51000000-0000-4000-8000-000000000001\n"
	"    transform: {location: [-3, 0, 0]}\n"
	"    components:\n"
	"      - {type: ground3d, props: {size-x: 6, size-z: 4, soil: mud, depth: 0.5}}\n"
	"  - name: Floor\n"
	"    transform: {location: [10, -1, 0]}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [9.94, 1, 4]}]}\n";

static void
walk_on (Course *course,
         guint   from,
         guint   to)
{
	guint t;

	for (t = from; t < to; t++)
		move_to (course, -3.6f + 1.2f * t * DT, 0.0f);
}

static GBytes *
state_of (gpointer stateful)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (stateful), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

/* Saved, loaded into another level and gone on with is the same as never having stopped, by
 * both ways to save; prints and marks come back with a saved game. */
static void
test_save (void)
{
	const guint half = 230, whole = 420;
	Course      one, two;
	guint       way, i;

	for (way = 0; way < 2; way++)
	{
		LrgGroundComponent *field[2];

		open_course (&one, FALSE, "mass: 100, load: 20, footwear: tennis", save_nodes);
		open_course (&two, FALSE, "mass: 100, load: 20, footwear: tennis", save_nodes);
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (one.who)), LRG_FOOT_SYSTEM_EFFORT, LRG_SUBSTANCE_SWITCH_ON);
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (two.who)), LRG_FOOT_SYSTEM_EFFORT, LRG_SUBSTANCE_SWITCH_ON);
		field[0] = LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (one.world, "Field"), LRG_TYPE_GROUND_COMPONENT));
		field[1] = LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (two.world, "Field"), LRG_TYPE_GROUND_COMPONENT));
		walk_on (&one, 0, half);
		if (way == 0)
		{
			g_autoptr(GBytes)         bytes = state_of (one.walker);
			g_autoptr(LrgStateBuffer) from = lrg_state_buffer_new_from_bytes (bytes);
			g_autoptr(GError)         error = NULL;

			g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (one.walker)), ==, "walker3d");
			/* the first step makes its feet, and all of that is written over */
			walk_on (&two, half - 1, half);
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (two.walker), from, &error));
			g_assert_no_error (error);
		}
		else
		{
			LrgSaveable *from[2] = { LRG_SAVEABLE (one.walker), LRG_SAVEABLE (field[0]) }, *to[2] = { LRG_SAVEABLE (two.walker), LRG_SAVEABLE (field[1]) };

			for (i = 0; i < 2; i++)
			{
				g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save (), in = NULL;
				g_autoptr(GError)         error = NULL;
				g_autofree gchar         *text = NULL;

				lrg_save_context_begin_section (out, "x");
				g_assert_true (lrg_saveable_save (from[i], out, &error));
				g_assert_no_error (error);
				lrg_save_context_end_section (out);
				text = lrg_save_context_to_string (out, &error);
				g_assert_no_error (error);
				in = lrg_save_context_new_for_load (text, &error);
				g_assert_no_error (error);
				g_assert_true (lrg_save_context_enter_section (in, "x"));
				g_assert_true (lrg_saveable_load (to[i], in, &error));
				g_assert_no_error (error);
			}
		}
		walk_on (&one, half, whole);
		walk_on (&two, half, whole);
		{
			g_autoptr(GBytes) a = state_of (one.walker), b = state_of (two.walker);

			g_assert_cmpmem (g_bytes_get_data (a, NULL), g_bytes_get_size (a), g_bytes_get_data (b, NULL), g_bytes_get_size (b));
		}
		if (way == 1)
		{
			LrgGround  *prints[2] = { lrg_ground_component_get_soles (field[0]), lrg_ground_component_get_soles (field[1]) };
			LrgSoleMark a, b;

			g_assert_nonnull (prints[0]);
			g_assert_nonnull (prints[1]);
			g_assert_cmpuint (lrg_ground_get_n_tiles (prints[0]), >, 20);
			{
				g_autoptr(GBytes) x = state_of (prints[0]), y = state_of (prints[1]);

				g_assert_cmpmem (g_bytes_get_data (x, NULL), g_bytes_get_size (x), g_bytes_get_data (y, NULL), g_bytes_get_size (y));
			}
			g_assert_cmpuint (lrg_walker_component_get_n_marks (one.walker), >, 4);
			g_assert_cmpuint (lrg_walker_component_get_n_marks (one.walker), ==, lrg_walker_component_get_n_marks (two.walker));
			for (i = 0; lrg_walker_component_get_mark (one.walker, i, &a); i++)
			{
				g_assert_true (lrg_walker_component_get_mark (two.walker, i, &b));
				g_assert_cmpmem (a.at, sizeof a.at, b.at, sizeof b.at);
				g_assert_cmpfloat (a.mud, ==, b.mud);
				g_assert_cmpfloat (a.water, ==, b.water);
			}
		}
		else
		{
			/* cut off anywhere it changes nothing */
			g_autoptr(GBytes) whole_state = state_of (one.walker), after = NULL;

			for (i = 0; i < g_bytes_get_size (whole_state); i += 5)
			{
				g_autoptr(GBytes)         part = g_bytes_new_from_bytes (whole_state, 0, i);
				g_autoptr(LrgStateBuffer) from = lrg_state_buffer_new_from_bytes (part);
				g_autoptr(GError)         error = NULL;

				g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (one.walker), from, &error));
				g_assert_nonnull (error);
			}
			after = state_of (one.walker);
			g_assert_true (g_bytes_equal (whole_state, after));
		}
		close_course (&one);
		close_course (&two);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/walker/ground", test_ground);
	g_test_add_func ("/walker/contact", test_contact);
	g_test_add_func ("/walker/off", test_off);
	g_test_add_func ("/walker/signals", test_signals);
	g_test_add_func ("/walker/soft", test_soft);
	g_test_add_func ("/walker/landscape", test_landscape);
	g_test_add_func ("/walker/prints", test_prints);
	g_test_add_func ("/walker/steps-sound", test_steps_sound);
	g_test_add_func ("/walker/effort", test_effort);
	g_test_add_func ("/walker/marks", test_marks);
	g_test_add_func ("/walker/save", test_save);
	g_test_add_func ("/walker/falls", test_falls);
	return g_test_run ();
}
