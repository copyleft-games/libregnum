/* test-weight-off.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Nothing of weight is there until somebody switches it on; and each part of it works
 * without the others.
 */

#include <glib/gstdio.h>

#include "lrg-scene-checksum.h"
#include "lrg-test-substances.h"

#define G 9.81

#define near(a, b, room) g_assert_cmpfloat (fabs ((gdouble) (a) - (gdouble) (b)), <=, (room))

/* what the library of b6a09a1d gives, built from the same file with the same compiler */
static const gchar bodies_before[] = "6a42af36fa5a00f32441f2b4d30ba30e8ff30c5a1f8c5ff4a31891045273fabf";
static const gchar vehicle_before[] = "216c3018345a7556850d942735c5babefddf0cac5d698c330842c04d44ec39ec";
static const gchar level_before[] = "9695f8028104fa3f4d4dd778c65a549867a75735f3b92dc90ef66b5477162f63";

static void
is_as_before (gchar       *now,
              const gchar *before)
{
#if defined (__x86_64__) && defined (__GLIBC__)
	g_assert_cmpstr (now, ==, before);
#else
	/* other processors and C libraries have other last digits in the oldest parts */
	(void) before;
#endif
	g_free (now);
}

static void
test_before (void)
{
	is_as_before (scene_bodies (), bodies_before);
	is_as_before (scene_vehicle (), vehicle_before);
	is_as_before (scene_level (NULL), level_before);
}

/* everything says what it is made of, and the level has settings, but nothing is on */
static void
say_all (LrgWorld3D  *world,
         LrgEntity3D *entity,
         guint        index)
{
	g_autoptr(LrgWeightComponent) weight = lrg_weight_component_new (index % 2 == 0 ? "steel 5 mm" : "oak");

	g_object_set (weight, "filling", "water", "filling-level", 0.5, "wetness", 0.2, "ice", 0.5, "load", 3.0, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (weight));
	if (index == 3)
	{
		g_autoptr(LrgWeightSettings) settings = lrg_weight_settings_new ();

		g_object_set (settings, "weight-scale", 2.0, "friction-scale", 0.1, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (settings));
	}
	if (index % 5 == 2)
	{
		g_autoptr(LrgPusherComponent) pusher = lrg_pusher_component_new ();

		lrg_entity3d_add_component (entity, LRG_COMPONENT (pusher));
	}
	/* nailed to the world, tied to it, burnt and dug in, if that were switched on */
	if (index % 3 == 0)
	{
		g_autoptr(LrgFasteningComponent) nails = lrg_fastening_component_new ("nail");

		lrg_entity3d_add_component (entity, LRG_COMPONENT (nails));
	}
	if (index % 3 == 1)
	{
		g_autoptr(LrgStrapComponent) strap = lrg_strap_component_new ();

		g_object_set (strap, "to-y", 5.0f, "preload", 5000.0f, "shaking", 5.0f, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (strap));
	}
	if (index % 4 == 2)
	{
		g_autofree gchar             *rule = g_test_build_filename (G_TEST_DIST, "..", "data", "changes", "bread.change.yaml", NULL);
		g_autoptr(LrgChangeComponent) change = lrg_change_component_new (NULL);

		g_object_set (change, "rule-path", rule, "temperature", 500.0f, "grows", TRUE, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (change));
	}
	if (index == 1)
	{
		g_autoptr(LrgEntity3D)      pit = lrg_entity3d_new_with_name ("pit");
		g_autoptr(LrgHeapComponent) heap = lrg_heap_component_new ("sand");

		g_object_set (heap, "size-x", 20.0f, "size-z", 20.0f, "cell", 0.5f, "depth", 1.0f, NULL);
		lrg_entity3d_add_component (pit, LRG_COMPONENT (heap));
		lrg_world3d_add_entity (world, pit);
	}
}

static void
test_said (void)
{
	g_autofree gchar *without = scene_level (NULL);
	g_autofree gchar *with = scene_level (say_all);

	g_assert_cmpstr (with, ==, without);
}

/* --- one at a time --- */

typedef struct
{
	LrgWorld3D            *world;
	LrgWeightSettings     *settings;
	LrgEntity3D           *floor;
	LrgEntity3D           *thing;
	LrgWeightComponent    *weight;
	LrgRigidBodyComponent *body;
} Stage;

static LrgEntity3D *
stage_add (Stage               *stage,
           LrgDynamicsBodyKind  kind,
           gfloat               x,
           gfloat               y,
           gfloat               half_x,
           gfloat               half_y,
           const gchar         *made_of)
{
	LrgEntity3D                      *entity = lrg_entity3d_new ();
	g_autoptr(LrgColliderComponent3D) shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "half-extent-x", half_x, "half-extent-y", half_y, "half-extent-z", half_x, NULL);
	g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (kind);
	g_autoptr(LrgWeightComponent)     weight = lrg_weight_component_new (made_of);
	const gfloat                      p[3] = { x, y, 0 };

	lrg_entity3d_add_component (entity, LRG_COMPONENT (shape));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (weight));
	lrg_entity3d_set_position (entity, p);
	lrg_world3d_add_entity (stage->world, entity);
	return entity;
}

/* one place for all switches: on for the level, or for a thing */
static void
turn (gpointer            thing,
      const gchar        *part,
      LrgSubstanceSwitch  state)
{
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (thing)), part, state);
}

#define ON     LRG_SUBSTANCE_SWITCH_ON
#define OFF    LRG_SUBSTANCE_SWITCH_OFF
#define UNSAID LRG_SUBSTANCE_SWITCH_UNSAID

static void
stage_open (Stage       *stage,
            const gchar *made_of)
{
	g_autoptr(LrgEntity3D) rules = lrg_entity3d_new ();

	memset (stage, 0, sizeof *stage);
	stage->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (stage->world);
	stage->settings = lrg_weight_settings_new ();
	lrg_entity3d_add_component (rules, LRG_COMPONENT (stage->settings));
	lrg_world3d_add_entity (stage->world, rules);
	stage->floor = stage_add (stage, LRG_DYNAMICS_BODY_STATIC, 0, -0.5f, 30.0f, 0.5f, "oak");
	stage->thing = stage_add (stage, LRG_DYNAMICS_BODY_DYNAMIC, 0, 0.25f, 0.25f, 0.25f, made_of);
	stage->weight = LRG_WEIGHT_COMPONENT (lrg_entity3d_get_component (stage->thing, LRG_TYPE_WEIGHT_COMPONENT));
	stage->body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (stage->thing, LRG_TYPE_RIGID_BODY_COMPONENT));
}

static void
stage_close (Stage *stage)
{
	g_clear_object (&stage->thing);
	g_clear_object (&stage->floor);
	g_clear_object (&stage->settings);
	g_clear_object (&stage->world);
}

static void
stage_run (Stage   *stage,
           gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (stage->world, 1.0f / 60.0f);
}

static gdouble
stage_mass (Stage *stage)
{
	return lrg_dynamics_world_get_mass (lrg_world3d_get_physics (stage->world), lrg_rigid_body_component_get_body_id (stage->body));
}

/* how much of 5 m/s is left after half a second on the floor */
static gdouble
stage_slide (Stage *stage)
{
	const gfloat fast[3] = { 5.0f, 0, 0 };
	gfloat       v[3];

	lrg_rigid_body_component_set_linear_velocity (stage->body, fast);
	stage_run (stage, 0.5);
	lrg_rigid_body_component_get_linear_velocity (stage->body, v);
	return v[0];
}

static void
test_weight (void)
{
	Stage             stage;
	g_autofree gchar *why = NULL;
	const gdouble     kg = 7850.0 * 0.125;
	gdouble           before;

	stage_open (&stage, "steel");
	stage_run (&stage, 0.2);
	near (stage_mass (&stage), 1.0, 0.0);
	why = lrg_weight_component_explain (stage.weight);
	g_assert_nonnull (strstr (why, "switched off"));
	before = stage_slide (&stage);

	/* the level */
	turn (stage.world, "weight", ON);
	stage_run (&stage, 0.1);
	near (stage_mass (&stage), kg, 0.01);
	/* friction is still that of the rigid bodies */
	g_assert_null (lrg_touches_get_body (lrg_touches_get (lrg_world3d_get_physics (stage.world)), lrg_rigid_body_component_get_body_id (stage.body)));
	near (stage_slide (&stage), before, 0.05);
	/* half of it */
	g_object_set (stage.settings, "weight-scale", 0.5, NULL);
	stage_run (&stage, 0.1);
	near (stage_mass (&stage), kg / 2, 0.01);
	near (lrg_weight_component_get_mass (stage.weight), kg / 2, 0.01);
	/* not this one */
	turn (stage.thing, "weight", OFF);
	stage_run (&stage, 0.1);
	near (stage_mass (&stage), 1.0, 0.0);
	/* only this one */
	turn (stage.world, "weight", UNSAID);
	g_object_set (stage.settings, "weight-scale", 1.0, NULL);
	turn (stage.thing, "weight", ON);
	stage_run (&stage, 0.1);
	near (stage_mass (&stage), kg, 0.01);
	turn (stage.thing, "weight", UNSAID);
	stage_run (&stage, 0.1);
	near (stage_mass (&stage), 1.0, 0.0);
	stage_close (&stage);
}

static void
test_touching (void)
{
	Stage   stage;
	gdouble v;

	stage_open (&stage, "steel");
	turn (stage.world, "friction", ON);
	stage_run (&stage, 0.2);
	near (stage_mass (&stage), 1.0, 0.0);
	/* steel on oak: 0.35 by the materials of this test, with the damping bodies have */
	v = stage_slide (&stage);
	near (v, 5.0 - 0.35 * G * 0.5, 0.15);
	g_object_set (stage.settings, "friction-scale", 2.0, NULL);
	near (stage_slide (&stage), 5.0 - 0.7 * G * 0.5, 0.15);
	turn (stage.world, "friction", UNSAID);
	near (stage_slide (&stage), 5.0 - 0.5 * G * 0.5, 0.15);
	/* one of two is not enough, both are */
	turn (stage.thing, "friction", ON);
	near (stage_slide (&stage), 5.0 - 0.5 * G * 0.5, 0.15);
	g_object_set (stage.settings, "friction-scale", 1.0, NULL);
	turn (stage.floor, "friction", ON);
	near (stage_slide (&stage), v, 0.15);
	stage_close (&stage);
}

static void
slippery (const LrgTouchSide *a,
          const LrgTouchSide *b,
          LrgTouch           *touch,
          gpointer            user_data)
{
	(void) a;
	(void) b;
	touch->friction = touch->friction_at_rest = 0.0;
	(*(guint *) user_data)++;
}

/* a law of the game's own, and one bounce scaled */
static void
test_law (void)
{
	Stage stage;
	guint asked = 0;

	stage_open (&stage, "steel");
	turn (stage.world, "friction", ON);
	stage_run (&stage, 0.2);
	lrg_touches_set_law (lrg_touches_get (lrg_world3d_get_physics (stage.world)), slippery, &asked, NULL);
	near (stage_slide (&stage), 5.0, 0.2);
	g_assert_cmpuint (asked, >, 0);
	lrg_touches_set_law (lrg_touches_get (lrg_world3d_get_physics (stage.world)), NULL, NULL, NULL);
	near (stage_slide (&stage), 5.0 - 0.35 * G * 0.5, 0.15);
	stage_close (&stage);
}

/* settings by hand, for bodies without components */
static void
test_by_hand (void)
{
	Stage                        stage;
	g_autoptr(LrgWeightSettings) half = lrg_weight_settings_new ();

	stage_open (&stage, "steel");
	turn (stage.world, "friction", ON);
	stage_run (&stage, 0.2);
	g_object_set (half, "friction-scale", 0.5, NULL);
	lrg_touches_set_settings (lrg_touches_get (lrg_world3d_get_physics (stage.world)), half);
	near (stage_slide (&stage), 5.0 - 0.175 * G * 0.5, 0.15);
	stage_close (&stage);
}

/* a filling that moves in a body that keeps the mass somebody gave it */
static void
test_moving (void)
{
	Stage          stage;
	LrgWeightLink *link;

	stage_open (&stage, "steel 2 mm");
	lrg_rigid_body_component_set_mass (stage.body, 40.0f);
	g_object_set (stage.weight, "filling", "water", "filling-level", 0.5, NULL);
	stage_run (&stage, 0.2);
	near (stage_mass (&stage), 40.0, 0.0);
	g_assert_null (lrg_weight_component_get_link (stage.weight));
	turn (stage.world, "fillings", ON);
	stage_run (&stage, 0.1);
	link = lrg_weight_component_get_link (stage.weight);
	g_assert_nonnull (link);
	g_assert_cmpuint (lrg_weight_link_get_n_fillings (link), ==, 1);
	near (lrg_weight_link_get_mass (link), 40.0, 0.01);
	g_assert_cmpfloat (stage_mass (&stage), <, 20.0);
	/* weight without moving: it is all there and stays where it is */
	turn (stage.world, "fillings", UNSAID);
	stage_run (&stage, 0.1);
	near (stage_mass (&stage), 40.0, 0.0);
	stage_close (&stage);

	stage_open (&stage, "steel 2 mm");
	g_object_set (stage.weight, "filling", "water", "filling-level", 0.5, NULL);
	turn (stage.world, "weight", ON);
	stage_run (&stage, 0.2);
	g_assert_cmpuint (lrg_weight_link_get_n_fillings (lrg_weight_component_get_link (stage.weight)), ==, 0);
	near (stage_mass (&stage), lrg_weight_component_get_mass (stage.weight), 0.05);
	g_assert_cmpfloat (stage_mass (&stage), >, 60.0);
	stage_close (&stage);
}

/* who walks pushes, when that is on; the safe stays */
static void
test_pushing (void)
{
	guint n;

	for (n = 0; n < 4; n++)
	{
		/* off, on for a box, on for a safe, on for a safe by somebody a hundred times as strong */
		Stage                         stage;
		g_autoptr(LrgEntity3D)        man = lrg_entity3d_new ();
		g_autoptr(LrgPusherComponent) hands = lrg_pusher_component_new ();
		const gfloat                  from[3] = { -0.6f, 0, 0 }, walk[3] = { 1.0f, 0, 0 };
		gfloat                        p[3], force;

		stage_open (&stage, n <= 1 ? "oak 10 mm" : "steel 60 mm");
		turn (stage.world, "weight", ON);
		turn (stage.world, "pushing", n > 0 ? ON : UNSAID);
		g_object_set (stage.settings, "push-scale", n == 3 ? 100.0 : 1.0, NULL);
		g_object_set (hands, "hands", 0.2, "reach", 2.0, NULL);
		lrg_entity3d_add_component (man, LRG_COMPONENT (hands));
		lrg_entity3d_set_position (man, from);
		lrg_world3d_add_entity (stage.world, man);
		lrg_pusher_component_walk (hands, walk);
		stage_run (&stage, 0.4);
		g_assert_true ((lrg_pusher_component_get_body (hands, &force) != LRG_PHYSICS_NO_BODY) == (n > 0));
		lrg_entity3d_get_world_position (stage.thing, p);
		if (n == 0 || n == 2)
			g_assert_cmpfloat (fabsf (p[0]), <, 0.01f);
		else
			g_assert_cmpfloat (p[0], >, 0.1f);
		if (n == 2)
			near (force, 200.0, 0.5);
		lrg_pusher_component_walk (hands, NULL);
		stage_run (&stage, 0.1);
		g_assert_cmpuint (lrg_pusher_component_get_body (hands, NULL), ==, LRG_PHYSICS_NO_BODY);
		stage_close (&stage);
	}
}

static void
count_sounds (LrgAirSoundBus *bus,
              LrgAirPulse    *pulse,
              gpointer        user_data)
{
	guint         n, i;
	const gfloat *x = lrg_air_pulse_get_samples (pulse, &n);

	(void) bus;
	for (i = 0; i < n; i++)
		*(gdouble *) user_data += (gdouble) x[i] * x[i];
}

/* the same blow, heard as the name of the thing says, or as its material does */
static void
test_impacts (void)
{
	gdouble heard[2] = { 0.0, 0.0 };
	guint   n;

	lrg_layers_set_finder (NULL, NULL, NULL, NULL, NULL);
	for (n = 0; n < 2; n++)
	{
		Stage        stage;
		const gfloat up[3] = { 0, 1.5f, 0 };

		stage_open (&stage, "wool");
		(void) lrg_contact_sounds_get (stage.world);
		g_signal_connect (lrg_air_sound_bus_get (stage.world), "sound", G_CALLBACK (count_sounds), &heard[n]);
		lrg_entity3d_set_position (stage.thing, up);
		turn (stage.world, "impacts", n == 1 ? ON : UNSAID);
		stage_run (&stage, 1.5);
		near (stage_mass (&stage), 1.0, 0.0);
		stage_close (&stage);
	}
	g_assert_cmpfloat (heard[0], >, 0.0);
	g_assert_cmpfloat (heard[1], !=, heard[0]);
	test_substances_use ();
}

/* --- where settings come from --- */

static void
test_text (void)
{
	g_autoptr(LrgWeightSettings) s = lrg_weight_settings_new ();
	g_autoptr(LrgWeightSettings) again = lrg_weight_settings_new ();
	g_autoptr(GError)            error = NULL;
	g_autofree gchar            *text = NULL;
	gdouble                      number;
	guint                        i, n;
	g_autofree GParamSpec      **all = NULL;
	const gchar                 *wrong[] = { "weight: 3", "weight: {wieght: 2}", "weight: {weight: on}", "weight: {on: true}", "weight: {push-scale: -1}", "weight: {push-scale: 1x}", "weight: {name: x}", "weight: {" };

	/* they are constants and switch nothing: that is said in one place */
	all = g_object_class_list_properties (G_OBJECT_GET_CLASS (s), &n);
	for (i = 0; i < n; i++)
		g_assert_false (all[i]->owner_type == LRG_TYPE_WEIGHT_SETTINGS && !G_IS_PARAM_SPEC_DOUBLE (all[i]));
	g_assert_true (lrg_weight_settings_load (s, "project:\n  name: a\n  weight:\n    bears: 3\n    push-scale: 2.5\n", -1, &error));
	g_assert_no_error (error);
	g_object_get (s, "push-scale", &number, NULL);
	near (number, 2.5, 0);
	near (lrg_weight_settings_get_push_force (s, 0.6, FALSE, 75.0), 500.0, 1e-9);
	near (lrg_weight_settings_get_push_force (NULL, 0.6, FALSE, 75.0), 200.0, 1e-9);
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_assert_false (lrg_weight_settings_load (s, wrong[i], -1, &error));
		g_assert_nonnull (error);
		g_assert_true (error->domain == LRG_WEIGHT_SETTINGS_ERROR);
		g_clear_error (&error);
	}
	g_object_get (s, "push-scale", &number, NULL);
	near (number, 2.5, 0);
	text = lrg_weight_settings_to_text (s);
	g_assert_true (lrg_weight_settings_load (again, text, -1, &error));
	g_object_get (again, "push-scale", &number, NULL);
	near (number, 2.5, 0);
	g_object_get (again, "bears", &number, NULL);
	near (number, 3.0, 0);
	/* a file without the block has them as they are in nature */
	g_assert_true (lrg_weight_settings_load (again, "project: {name: b}\n", -1, &error));
	g_object_get (again, "push-scale", &number, NULL);
	near (number, 1.0, 0);
	lrg_weight_settings_reset (s);
	g_object_get (s, "push-scale", &number, NULL);
	near (number, 1.0, 0);
}

static gdouble
load_level (const gchar *dir,
            const gchar *head,
            const gchar *rules)
{
	g_autofree gchar     *path = g_build_filename (dir, "one.rlevel", NULL);
	g_autofree gchar     *text = g_strconcat ("type: level\nname: one\n", head, "nodes:\n", rules,
	                                          "  - name: Cube\n    guid: e2000000-0000-4000-8000-000000000001\n    components:\n"
	                                          "      - {type: rigid-body3d, props: {body-kind: dynamic}}\n      - {type: collider3d}\n"
	                                          "      - {type: weight3d, props: {made-of: oak}}\n", NULL);
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(LrgLevel)   level = NULL;
	g_autoptr(GError)     error = NULL;
	LrgRigidBodyComponent *body;

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_unlink (path);
	body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Cube"), LRG_TYPE_RIGID_BODY_COMPONENT));
	return lrg_dynamics_world_get_mass (lrg_world3d_get_physics (world), lrg_rigid_body_component_get_body_id (body));
}

#define RULES "  - name: Rules\n    guid: e2000000-0000-4000-8000-000000000002\n    components:\n" \
              "      - {type: weight-settings3d, props: {weight-scale: 0.1}}\n"

/* a project switches it on for its levels, a level for itself, another project has it off */
static void
test_places (void)
{
	g_autofree gchar *with = g_dir_make_tmp ("weight-on-XXXXXX", NULL);
	g_autofree gchar *without = g_dir_make_tmp ("weight-off-XXXXXX", NULL);
	g_autofree gchar *file = g_build_filename (with, "project.ryaml", NULL);
	g_autofree gchar *other = g_build_filename (without, "project.ryaml", NULL);
	g_autoptr(GError) error = NULL;

	g_assert_true (g_file_set_contents (file, "project:\n  name: on\n  weight:\n    weight-scale: 0.5\nmaterials:\n  weight: on\n", -1, NULL));
	g_assert_true (g_file_set_contents (other, "project:\n  name: off\n", -1, NULL));
	near (load_level (without, "", ""), 1.0, 0.0);
	near (load_level (with, "", ""), 350.0, 0.01);
	near (load_level (without, "", ""), 1.0, 0.0);
	/* constants alone switch nothing on, wherever they are */
	near (load_level (without, "", RULES), 1.0, 0.0);
	near (load_level (without, "materials: {weight: on}\n", RULES), 70.0, 0.01);
	near (load_level (with, "materials: {weight: off}\n", RULES), 1.0, 0.0);
	/* what stands beside the switch goes with what stands apart */
	near (load_level (without, "materials: {weight: 2}\n", RULES), 140.0, 0.01);
	/* by hand, as code and scripts do */
	g_assert_true (lrg_weight_settings_load_project (file, &error));
	near (load_level (without, "", ""), 1.0, 0.0);
	/* the constants of that file (half the weight) were loaded by hand and stay */
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "weight", ON);
	near (load_level (without, "", ""), 350.0, 0.01);
	lrg_weight_settings_reset (lrg_weight_settings_get_project ());
	near (load_level (without, "", ""), 700.0, 0.01);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "weight", UNSAID);
	g_assert_true (lrg_weight_settings_get (NULL) == lrg_weight_settings_get_project ());
	lrg_weight_settings_reset (lrg_weight_settings_get_project ());
	g_unlink (file);
	g_unlink (other);
	g_rmdir (with);
	g_rmdir (without);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	test_substances_use ();
	g_test_add_func ("/weight-off/before", test_before);
	g_test_add_func ("/weight-off/said", test_said);
	g_test_add_func ("/weight-off/weight", test_weight);
	g_test_add_func ("/weight-off/touching", test_touching);
	g_test_add_func ("/weight-off/law", test_law);
	g_test_add_func ("/weight-off/by-hand", test_by_hand);
	g_test_add_func ("/weight-off/moving", test_moving);
	g_test_add_func ("/weight-off/pushing", test_pushing);
	g_test_add_func ("/weight-off/impacts", test_impacts);
	g_test_add_func ("/weight-off/text", test_text);
	g_test_add_func ("/weight-off/places", test_places);
	return g_test_run ();
}
