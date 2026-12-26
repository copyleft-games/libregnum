/* test-weight-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * weight3d in levels, what people can move, what a shelf bears, and everybody else
 * who weighs something: vehicles, structures, cloth, ropes, ragdolls.
 */

#include <glib/gstdio.h>

#include "lrg-physics-check.h"
#include "lrg-test-substances.h"

#define G 9.80665

#define near(a, b, room) g_assert_cmpfloat (fabs ((gdouble) (a) - (gdouble) (b)), <=, (room))

static const gchar text[] =
	"type: level\n"
	"name: store\n"
	"materials: {weight: on, friction: on, fillings: on}\n"
	"nodes:\n"
	"  - name: Floor\n"
	"    guid: e1000000-0000-4000-8000-000000000001\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 20, half-extent-y: 0.5, half-extent-z: 20}}\n"
	"      - {type: weight3d, props: {made-of: oak 30 mm}}\n"
	"  - name: Old\n"
	"    guid: e1000000-0000-4000-8000-000000000002\n"
	"    transform: {location: [-4, 0.5, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.5, half-extent-y: 0.5, half-extent-z: 0.5}}\n"
	"  - name: Cube\n"
	"    guid: e1000000-0000-4000-8000-000000000003\n"
	"    transform: {location: [0, 0.1, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.1, half-extent-y: 0.1, half-extent-z: 0.1}}\n"
	"      - {type: weight3d, props: {made-of: steel}}\n"
	"  - name: Typed\n"
	"    guid: e1000000-0000-4000-8000-000000000004\n"
	"    transform: {location: [2, 0.1, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 1}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.1, half-extent-y: 0.1, half-extent-z: 0.1}}\n"
	"      - {type: weight3d, props: {made-of: steel}}\n"
	"  - name: Hammer\n"
	"    guid: e1000000-0000-4000-8000-000000000005\n"
	"    transform: {location: [4, 0.05, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.05, half-extent-y: 0.02, half-extent-z: 0.02, offset-x: 0.2}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.15, half-extent-y: 0.015, half-extent-z: 0.015}}\n"
	"      - {type: weight3d, props: {made-of: steel; oak}}\n"
	"  - name: Drum\n"
	"    guid: e1000000-0000-4000-8000-000000000006\n"
	"    transform: {location: [6, 0.45, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
	"      - {type: collider3d, props: {kind: cylinder, radius: 0.3, half-height: 0.45}}\n"
	"      - {type: weight3d, props: {made-of: steel 1 mm, filling: water, filling-level: 0.5}}\n";

static LrgLevel *
load (LrgWorld3D **out_world)
{
	g_autofree gchar *dir = g_dir_make_tmp ("weight-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename (dir, "store.rlevel", NULL);
	g_autoptr(GError) error = NULL;
	LrgLevel         *level;

	g_assert_true (g_file_set_contents (path, text, -1, &error));
	*out_world = lrg_world3d_new ();
	level = lrg_level_load_world3d (path, *out_world, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (*out_world);
	g_unlink (path);
	g_rmdir (dir);
	return level;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0); i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
}

static LrgWeightComponent *
weight_of (LrgWorld3D  *world,
           const gchar *name)
{
	return LRG_WEIGHT_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, name), LRG_TYPE_WEIGHT_COMPONENT));
}

static gdouble
body_mass (LrgWorld3D  *world,
           const gchar *name)
{
	LrgRigidBodyComponent *body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, name), LRG_TYPE_RIGID_BODY_COMPONENT));

	return lrg_dynamics_world_get_mass (lrg_world3d_get_physics (world), lrg_rigid_body_component_get_body_id (body));
}

static void
test_file (void)
{
	g_autoptr(LrgWorld3D) world = NULL;
	g_autoptr(LrgLevel)   level = load (&world);
	g_autofree gchar     *why = NULL;
	g_autofree gchar     *typed = NULL;
	const gdouble         head = 7850.0 * 0.1 * 0.04 * 0.04, handle = 700.0 * 0.3 * 0.03 * 0.03;
	const gdouble         room = G_PI * 0.299 * 0.299 * 0.898;
	LrgMass               m;

	run (world, 1.0);
	near (body_mass (world, "Old"), 1.0, 0.0);
	physics_check ("weight", "A steel cube of 20 cm in a level", "volume by density", "kg", 62.8, body_mass (world, "Cube"), 1e-3);
	near (body_mass (world, "Typed"), 1.0, 0.0);
	near (lrg_weight_component_get_mass (weight_of (world, "Typed")), 1.0, 0.0);
	typed = lrg_weight_component_explain (weight_of (world, "Typed"));
	g_assert_nonnull (strstr (typed, "typed in"));
	g_assert_nonnull (strstr (typed, "less than half"));

	near (body_mass (world, "Hammer"), head + handle, 1e-4);
	lrg_weight_get_mass (lrg_weight_component_get_weight (weight_of (world, "Hammer")), &m);
	physics_check ("weight", "A hammer balances near its head", "sum of steel and oak", "mm", 200.0 * head / (head + handle), 1000.0 * m.center[0], 0.01);

	/* the drum: the world has the shell, the link all of it */
	g_assert_cmpuint (lrg_weight_link_get_n_fillings (lrg_weight_component_get_link (weight_of (world, "Drum"))), ==, 1);
	near (lrg_weight_link_get_mass (lrg_weight_component_get_link (weight_of (world, "Drum"))), 0.5 * room * 998.2 + 7850.0 * (G_PI * 0.09 * 0.9 - room), 0.1);
	why = lrg_weight_component_explain (weight_of (world, "Drum"));
	g_test_message ("%s", why);
	g_assert_nonnull (strstr (why, "water"));
	{
		gdouble           mass;
		g_autofree gchar *same = NULL;

		g_object_get (weight_of (world, "Drum"), "mass", &mass, "explanation", &same, NULL);
		near (mass, lrg_weight_component_get_mass (weight_of (world, "Drum")), 1e-9);
		g_assert_cmpstr (same, ==, why);
	}
}

/* it keeps up, through changes, saves and things that come and go */
static void
test_keeps_up (void)
{
	g_autoptr(LrgWorld3D)     world = NULL;
	g_autoptr(LrgLevel)       level = load (&world);
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	LrgWeightComponent       *drum = weight_of (world, "Drum");
	LrgWeightComponent       *cube = weight_of (world, "Cube");
	const gfloat              rain[3] = { 0, -8, 0 };
	gdouble                   before;

	run (world, 0.5);
	before = lrg_weight_component_get_mass (drum);
	lrg_weight_pour (lrg_weight_component_get_weight (drum), 0, -20.0);
	g_object_set (cube, "load", 5.0, "lost", 0.001, NULL);
	lrg_weight_component_joins (cube, rain);
	run (world, 0.1);
	near (lrg_weight_link_get_mass (lrg_weight_component_get_link (drum)), before - 20.0, 0.2);
	near (body_mass (world, "Cube"), 7850.0 * 0.198 * 0.198 * 0.198 + 5.0, 0.01);

	/* a save in the middle, into a level that is new */
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (drum), out, NULL));
	{
		g_autoptr(LrgWorld3D) other = NULL;
		g_autoptr(LrgLevel)   again = load (&other);
		g_autoptr(LrgSaveContext) in = NULL;
		g_autofree gchar         *kept = lrg_save_context_to_string (out, NULL);
		g_autoptr(GError)         error = NULL;
		gdouble               level_was, level_is;

		run (other, 0.2);
		in = lrg_save_context_new_for_load (kept, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (weight_of (other, "Drum")), in, &error));
		g_object_get (drum, "filling-level", &level_was, NULL);
		g_assert_cmpfloat (level_was, <, 0.5);
		run (other, 0.1);
		g_object_get (weight_of (other, "Drum"), "filling-level", &level_is, NULL);
		near (level_is, level_was, 1e-12);
		near (lrg_weight_link_get_mass (lrg_weight_component_get_link (weight_of (other, "Drum"))), before - 20.0, 0.2);
	}

	/* emptied: nothing swings in it any more */
	g_object_set (drum, "filling-level", 0.0, NULL);
	run (world, 0.1);
	g_assert_cmpuint (lrg_weight_link_get_n_fillings (lrg_weight_component_get_link (drum)), ==, 0);
	g_object_set (drum, "filling-level", 1.0, NULL);
	run (world, 0.1);
	g_assert_cmpuint (lrg_weight_link_get_n_fillings (lrg_weight_component_get_link (drum)), ==, 0);
	near (body_mass (world, "Drum"), lrg_weight_component_get_mass (drum), 0.5);

	/* another material, another size, away and back */
	g_object_set (cube, "made-of", "oak", "load", 0.0, "lost", 0.0, NULL);
	run (world, 0.1);
	near (body_mass (world, "Cube"), 5.6, 1e-3);
	lrg_entity3d_set_active (lrg_world3d_find_by_name (world, "Cube"), FALSE);
	run (world, 0.1);
	lrg_entity3d_set_active (lrg_world3d_find_by_name (world, "Cube"), TRUE);
	run (world, 0.1);
	near (body_mass (world, "Cube"), 5.6, 1e-3);
	g_object_set (cube, "made-of", NULL, NULL);
	run (world, 0.1);
	g_object_set (cube, "made-of", "oak 5", NULL);
	g_test_expect_message ("Libregnum-World3D", G_LOG_LEVEL_WARNING, "*thickness needs a unit*");
	run (world, 0.1);
	g_test_assert_expected_messages ();
	lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "Drum"));
	run (world, 0.1);
}

/* what people can do */
static void
test_handling (void)
{
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.4f, 0.9f, 0.3f);
	const gdouble              low[3] = { -0.4, -0.9, -0.3 }, high[3] = { 0.4, 0.9, 0.3 };
	const gdouble              side[3] = { 0, 0, 1 };
	LrgHandling                h;
	LrgMass                    m;
	gdouble                    sum[2];
	guint                      i, k;

	/* a wardrobe of 1.8 m, pushed at 1.5 m over its narrow side */
	lrg_mass_init_shape (&m, box, 700.0, 0.018);
	g_assert_true (lrg_handling_init (&h, &m, low, high, side, 1.5, 0.45, 0.35, G));
	physics_check ("weight", "Push at 1.5 m that tips a wardrobe 0.6 m deep", "m g b / h", "N", m.mass * G * 0.3 / 1.5, h.tip, 1e-3);
	physics_check ("weight", "Slope on which it falls by itself", "atan (b / h)", "degrees", atan (0.3 / 0.9) * 180.0 / G_PI, h.steepest * 180.0 / G_PI, 1e-6);
	near (h.push, 0.45 * m.mass * G, 1e-9);
	g_assert_true (h.tips);
	g_assert_true (lrg_handling_init (&h, &m, low, high, side, 0.3, 0.45, 0.35, G));
	g_assert_false (h.tips);

	physics_check ("weight", "Load anybody may lift at its best", "NIOSH 1993: 23 kg", "kg", 23.0, lrg_handling_get_lift_limit (0.25, 0.75, 0.25, 0.0), 1e-9);
	physics_check ("weight", "The same from the floor, at arm's length, to 1.2 m", "NIOSH 1993", "kg", 23.0 * 0.5 * (1.0 - 0.003 * 75.0) * (0.82 + 4.5 / 120.0),
	               lrg_handling_get_lift_limit (0.5, 0.0, 1.2, 0.0), 1e-9);
	g_assert_cmpfloat (lrg_handling_get_lift_limit (NAN, 0, 0, 0), ==, 0.0);
	near (lrg_handling_get_shift (75.0, 25.0, 0.4), 0.1, 1e-12);
	near (lrg_handling_get_push_force (0.6, FALSE, 75.0), 200.0, 1e-9);
	near (lrg_handling_get_push_force (0.05, TRUE, 75.0), 0.05 * 75.0 * G, 1e-9);
	for (k = 0; k < 2; k++)
	{
		sum[k] = 0.0;
		for (i = 0; i < 8; i++)
			sum[k] += (i < 2 ? 1.0 : 2.0) * lrg_body_segment_get_share ((LrgBodySegment) i, k);
	}
	physics_check ("weight", "All parts of a man", "de Leva 1996", "%", 100.0, 100.0 * sum[0], 0.05);
	physics_check ("weight", "All parts of a woman", "de Leva 1996", "%", 100.0, 100.0 * sum[1], 0.05);
}

/* the same push: a cardboard box goes along, a safe does not */
static void
test_push (void)
{
	static const struct
	{
		const gchar *made_of;
		gboolean     goes;
	} things[3] = { { "cardboard 5 mm", TRUE }, { "oak 12 mm", TRUE }, { "steel 20 mm", FALSE } };
	guint i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		g_autoptr(LrgPhysicsShape)  floor = lrg_physics_shape_new_box (20.0f, 0.5f, 20.0f);
		g_autoptr(LrgPhysicsShape)  box = lrg_physics_shape_new_box (0.4f, 0.4f, 0.4f);
		g_autoptr(LrgWeight)        weight = lrg_weight_new_simple (box, things[i].made_of, NULL);
		g_autoptr(LrgLayers)        oak = lrg_layers_new_from_text ("oak", NULL);
		g_autoptr(LrgPusher)        man = lrg_pusher_new (world);
		g_autoptr(LrgWeightLink)    link = NULL;
		const gfloat                at[3] = { 0, 0.4f, 0 }, under[3] = { 0, -0.5f, 0 }, g[3] = { 0, (gfloat) -G, 0 }, walk[3] = { 1.2f, 0, 0 };
		const gdouble               force = lrg_handling_get_push_force (0.6, FALSE, 75.0);
		guint                       ground, body, n;
		gfloat                      p[3] = { 0, 0, 0 };

		lrg_dynamics_world_set_gravity (world, g, NULL);
		lrg_dynamics_world_add_body (world, floor, LRG_DYNAMICS_BODY_STATIC, 0, under, NULL, &ground, NULL);
		lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_DYNAMIC, 1, at, NULL, &body, NULL);
		link = lrg_weight_link_new (weight, world, body);
		g_assert_true (lrg_touches_set_body_layers (lrg_touches_get (world), ground, oak, 293.15, 0, 0));
		g_assert_true (lrg_touches_set_body_layers (lrg_touches_get (world), body, lrg_weight_get_layers (weight, 0), 293.15, 0, 0));
		for (n = 0; n < 180; n++)
		{
			gfloat hands[3];

			lrg_dynamics_world_get_position (world, body, p, NULL);
			hands[0] = p[0] - 0.4f;
			hands[1] = p[1];
			hands[2] = 0;
			lrg_pusher_push (man, body, hands, walk, (gfloat) force);
			lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
		}
		g_assert_cmpfloat (lrg_pusher_get_force (man), <=, force * 1.0001);
		g_test_message ("%s: %.0f kg, went %.2f m by %.0f N", things[i].made_of, (gdouble) lrg_dynamics_world_get_mass (world, body), (gdouble) p[0], (gdouble) lrg_pusher_get_force (man));
		if (things[i].goes)
			g_assert_cmpfloat (p[0], >, 3.0f);
		else
			g_assert_cmpfloat (fabsf (p[0]), <, 0.01f);
		lrg_pusher_release (man);
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
		g_assert_cmpfloat (lrg_pusher_get_force (man), ==, 0.0f);
	}
}

static void
test_shelf (void)
{
	g_autoptr(LrgLayers) oak = lrg_layers_new_from_text ("oak", NULL);
	LrgShelf             s;
	const gdouble        w = 40.0 + 700.0 * 0.8 * 0.25 * 0.018, inertia = 0.25 * pow (0.018, 3) / 12.0;
	const gdouble        chain = lrg_handling_get_rope_pull (2.0, 10.0, 8.0, 0.0, G);
	gdouble              low = 0.1, high = 100.0;
	guint                i;

	g_assert_true (lrg_shelf_init (&s, oak, 0.8, 0.25, 0.018, 40.0, G));
	physics_check ("weight", "Oak shelf of 0.8 m, 18 mm thick, under 40 kg of books", "5 w L4 / (384 E I)", "mm", 1000.0 * 5.0 / 384.0 * w * G * pow (0.8, 3) / (1.2e10 * inertia),
	               1000.0 * s.sag, 1e-9);
	g_assert_true (s.holds);
	/* a chain: H = w a with 2 a sinh (d / 2 a) = L, and at its end w a cosh (d / 2 a) */
	for (i = 0; i < 100; i++)
	{
		const gdouble a = 0.5 * (low + high);

		if (2.0 * a * sinh (4.0 / a) > 10.0)
			low = a;
		else
			high = a;
	}
	physics_check ("weight", "Pull at the end of a chain of 10 m and 20 kg over 8 m", "catenary", "N", 2.0 * G * low * cosh (4.0 / low), chain, 1e-4);
	near (lrg_handling_get_rope_pull (2.0, 10.0, 0.0, 10.0 - 1e-9, G), 20.0 * G, 1e-3);
	near (lrg_handling_get_rope_pull (2.0, 10.0, 0.0, 0.0, G), 10.0 * G, 1e-9);
	/* level ends are half the weight each, a tight one pulls more */
	g_assert_true (isinf (lrg_handling_get_rope_pull (2.0, 7.0, 8.0, 0.0, G)));
	g_assert_cmpfloat (lrg_handling_get_rope_pull (2.0, 8.01, 8.0, 0.0, G), >, 5.0 * chain);
	{
		/* uneven ends: the difference of the pulls is w times the height */
		const gdouble t = lrg_handling_get_rope_pull (2.0, 12.0, 8.0, 3.0, G);

		g_assert_true (isfinite (t) && t > 0.5 * 24.0 * G);
	}
}

/* everybody else who weighs something */
static void
test_others (void)
{
	/* a truck: the same engine, twice the mass, half the start */
	g_autoptr(LrgVehicle)      empty = lrg_vehicle_new ();
	g_autoptr(LrgVehicle)      full = lrg_vehicle_new ();
	g_autoptr(LrgStressSolver) beam = lrg_stress_solver_new ();
	g_autoptr(LrgCloth)        towel = lrg_cloth_new_grid (8, 8, 1.0f, 0.5f);
	g_autoptr(LrgLayers)       cotton = lrg_layers_new_from_text ("cotton 1 mm", NULL);
	g_autoptr(LrgLayers)       steel = lrg_layers_new_from_text ("steel", NULL);
	g_autoptr(LrgDestructionMaterial) material = lrg_destruction_material_new ("steel");
	g_autoptr(LrgPhysicsAsset) asset = lrg_physics_asset_new ();
	const gdouble              a[3] = { 0, 0, 0 }, b[3] = { 0, -1, 0 }, face[3] = { 0, -0.5, 0 }, down[3] = { 0, -1, 0 };
	gdouble                    f[3];
	const gchar               *bones[] = { "pelvis", "head", "upperarm_l", "lowerarm_l", "hand_l", "upperarm_r", "lowerarm_r", "hand_r", "thigh_l", "calf_l", "foot_l", "thigh_r", "calf_r", "foot_r" };
	gdouble                    sum = 0.0;
	guint                      i;

	lrg_vehicle_set_load (full, lrg_vehicle_get_mass (full));
	near (lrg_vehicle_get_load (full), lrg_vehicle_get_mass (full), 0);
	lrg_vehicle_set_throttle (empty, 1.0f);
	lrg_vehicle_set_throttle (full, 1.0f);
	lrg_vehicle_update (empty, 0.1f);
	lrg_vehicle_update (full, 0.1f);
	g_assert_cmpfloat (lrg_vehicle_get_speed (full), <, 0.55f * lrg_vehicle_get_speed (empty));
	g_assert_cmpfloat (lrg_vehicle_get_speed (full), >, 0.3f * lrg_vehicle_get_speed (empty));

	/* what hangs on a bond, dry and soaked */
	lrg_stress_solver_add_node (beam, a, 10.0, 1.0, TRUE);
	lrg_stress_solver_add_node (beam, b, 10.0, 1.0, FALSE);
	lrg_stress_solver_add_bond (beam, 0, 1, face, down, 0.01, 1e6, 1e6, 1e6);
	lrg_stress_solver_solve (beam);
	lrg_stress_solver_get_bond_force (beam, 0, f, NULL);
	near (f[1], 98.1, 0.1);
	lrg_stress_solver_set_node_mass (beam, 1, 16.0);
	near (lrg_stress_solver_get_node_mass (beam, 1), 16.0, 0);
	lrg_stress_solver_solve (beam);
	lrg_stress_solver_get_bond_force (beam, 0, f, NULL);
	near (f[1], 157.0, 0.2);
	lrg_stress_solver_set_node_mass (beam, 1, NAN);
	near (lrg_stress_solver_get_node_mass (beam, 1), 16.0, 0);

	/* a towel by its layers */
	g_object_set (towel, "density", (gfloat) lrg_layers_get_area_mass (cotton), NULL);
	lrg_cloth_step (towel, 1.0f / 60.0f);
	near (lrg_cloth_get_total_mass (towel), 0.2, 1e-4);

	g_assert_true (lrg_layers_fill_destruction_material (steel, 0, material));
	near (lrg_destruction_material_get_density (material), 7850.0, 1e-3);

	for (i = 0; i < G_N_ELEMENTS (bones); i++)
	{
		g_autoptr(LrgPhysicsAssetPart) part = lrg_physics_asset_part_new (bones[i]);

		part->radius = 0.05f;
		part->half_height = 0.1f;
		g_assert_cmpint (lrg_physics_asset_add_part (asset, part, NULL), >=, 0);
	}
	g_assert_true (lrg_physics_asset_set_person_mass (asset, 80.0, 0.0));
	for (i = 0; i < G_N_ELEMENTS (bones); i++)
		sum += lrg_physics_asset_get_part (asset, i)->mass;
	near (sum, 80.0, 1e-3);
	physics_check ("weight", "Thigh of a man of 80 kg in a ragdoll", "de Leva 1996: 14.16 %", "kg", 80.0 * 0.1416, lrg_physics_asset_get_part (asset, 8)->mass, 0.01);
	{
		LrgBodySegment s;

		g_assert_true (lrg_body_segment_from_bone ("mixamorig:LeftForeArm", &s));
		g_assert_cmpint (s, ==, LRG_BODY_SEGMENT_FOREARM);
		g_assert_false (lrg_body_segment_from_bone ("tail", &s));
	}
}

/* an LrgCondition says what a thing has been through, and it weighs that */
static void
test_condition (void)
{
	g_autoptr(LrgWorld3D)        world = NULL;
	g_autoptr(LrgLevel)          level = load (&world);
	g_autoptr(LrgConditionKinds) kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgCondition)      was = lrg_condition_new (kinds, 0.24, 0.0);
	LrgWeightComponent          *cube = weight_of (world, "Cube");
	const guint                  rust = (guint) lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_RUST);
	const guint                  water = (guint) lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_WATER);
	const guint                  mud = (guint) lrg_condition_kinds_find_layer (kinds, "mud");
	const gdouble                left = 7850.0 * 0.1999 * 0.1999 * 0.1999;

	lrg_condition_set (was, rust, 5e-5);
	lrg_condition_set (was, water, 0.1);
	lrg_condition_add_layer (was, mud, NULL, 0.0, 0.5, 0.0);
	lrg_weight_component_set_condition (cube, kinds, was);
	run (world, 0.1);
	physics_check ("weight", "The cube, 0.05 mm rusted, wet and with 0.5 kg of mud on it", "sum", "kg", left + 0.024 + 0.5, lrg_weight_component_get_mass (cube), 2e-3);
	{
		g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.1f, 0.1f, 0.1f);
		g_autoptr(LrgWeight)       w = lrg_weight_new_simple (box, "steel", NULL);
		LrgMass                    m;

		lrg_weight_set_condition (w, 0, kinds, was);
		lrg_weight_get_mass (w, &m);
		near (m.mass, lrg_weight_component_get_mass (cube), 1e-6);
		/* and what stands on it, besides */
		lrg_condition_set (was, (guint) lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_FILM), 0.05);
		lrg_weight_set_condition (w, 0, kinds, was);
		lrg_weight_get_mass (w, &m);
		physics_check ("weight", "The same with 0.05 kg/m2 of water standing on it", "sum", "kg", left + 0.024 + 0.012 + 0.5, m.mass, 2e-3);
	}
}

static gdouble
ask_seven (gpointer     substance,
           const gchar *property,
           gdouble      temperature,
           gdouble      wetness,
           gdouble      rate)
{
	(void) substance;
	(void) temperature;
	(void) wetness;
	(void) rate;
	return g_str_equal (property, "density") ? 700.0 : NAN;
}

/* values that are copied, asked and put together by hand */
static void
test_by_hand (void)
{
	g_autoptr(LrgLayers)          l = lrg_layers_new ();
	g_autoptr(LrgLayers)          same = NULL;
	g_autoptr(LrgLayers)          mine = lrg_layers_new ();
	g_autoptr(LrgPhysicsShape)    box = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	g_autoptr(LrgWeight)          w = lrg_weight_new ();
	g_autoptr(LrgMass)            m = lrg_mass_new ();
	g_autoptr(LrgMass)            twin = NULL;
	g_autoptr(GPtrArray)          lines = NULL;
	g_autoptr(LrgWeightComponent) alone = lrg_weight_component_new ("oak");
	g_autoptr(LrgDynamicsWorld)   world = lrg_dynamics_world_new ();
	g_autoptr(LrgWorld3D)         level_world = NULL;
	g_autoptr(LrgLevel)           level = load (&level_world);
	const gfloat                  way[3] = { 1, 0, 0 }, q[4] = { 0, 0, 0, 1 }, p[3] = { 0, 0, 0 };
	LrgHandling                   h, *h2;
	LrgShelf                      shelf, *shelf2;
	LrgTouchSide                  side, *side2;
	LrgTouch                      touch, *touch2;
	LrgWeightLine                *line;
	LrgMass                       part;
	guint                         a, b, floor_body;

	lrg_layers_add (l, "steel", 0.001, 1.0);
	lrg_layers_add (l, "nothing-of-the-kind", LRG_LAYERS_REST, 0.5);
	same = lrg_layers_ref (l);
	g_assert_true (same == l);
	near (lrg_layers_get_thickness (l, 0), 0.001, 0);
	g_assert_true (isinf (lrg_layers_get_thickness (l, 1)));
	g_assert_true (lrg_layers_is_known (l, 0));
	g_assert_false (lrg_layers_is_known (l, 1));
	g_assert_false (lrg_layers_is_known (l, 7));
	near (lrg_layers_ask (l, 0, "density", 293.15, 0, 0), 7850.0, 0);
	g_assert_true (isnan (lrg_layers_ask (l, 1, "density", 293.15, 0, 0)));
	g_assert_null (lrg_layers_get_substance (l, 0));

	lrg_layers_add_asking (mine, "mine", LRG_LAYERS_REST, 1.0, ask_seven, NULL, NULL);
	g_assert_cmpuint (lrg_weight_add_part (w, "block", box, mine, NULL, NULL), ==, 0);
	lrg_mass_init_point (m, 10.0, NULL);
	a = lrg_weight_add_item (w, "stone", m);
	lrg_mass_scale (m, 2.0);
	lrg_weight_set_item (w, a, m);
	g_assert_cmpuint (lrg_weight_get_n_parts (w), ==, 2);
	g_assert_true (lrg_weight_get_part_mass (w, 0, &part));
	near (part.mass, 700.0, 1e-9);
	g_assert_true (lrg_weight_get_part_mass (w, a, &part));
	near (part.mass, 20.0, 1e-9);
	g_assert_false (lrg_weight_get_part_mass (w, 9, &part));
	twin = lrg_mass_copy (m);
	near (twin->mass, 20.0, 0);
	lrg_mass_free (lrg_mass_copy (m));
	lrg_layers_unref (lrg_layers_ref (l));
	lrg_weight_set_filling_layers (w, 0, mine, 0.5, LRG_WEIGHT_FILLING_FIXED);
	g_assert_false (lrg_weight_get_filling (w, 0, &part));       /* it is solid */
	lines = lrg_weight_explain (w);
	line = lrg_weight_line_copy (g_ptr_array_index (lines, 0));
	g_assert_cmpstr (line->text, ==, "block");
	lrg_weight_line_free (line);

	/* belongs to nothing yet */
	near (lrg_weight_component_get_mass (alone), 0.0, 0);
	g_assert_null (lrg_weight_component_get_weight (alone));

	run (level_world, 0.1);
	g_assert_true (lrg_weight_component_get_handling (weight_of (level_world, "Cube"), way, 0.1, -1.0, &h));
	near (h.push, 62.8 * G * 0.55, 0.01);
	near (h.tip, 62.8 * G * 0.1 / 0.1, 0.01);
	h2 = lrg_handling_copy (&h);
	near (h2->weight, h.weight, 0);
	lrg_handling_free (h2);
	g_assert_true (lrg_rigid_body_component_get_mass_given (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (level_world, "Typed"), LRG_TYPE_RIGID_BODY_COMPONENT))));
	g_assert_false (lrg_rigid_body_component_get_mass_given (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (level_world, "Cube"), LRG_TYPE_RIGID_BODY_COMPONENT))));

	g_assert_false (lrg_shelf_init (&shelf, mine, 1.0, 0.2, 0.02, 1.0, G));
	shelf2 = lrg_shelf_copy (&shelf);
	lrg_shelf_free (shelf2);
	lrg_touch_side_init (&side, l, 293.15, 0, 0);
	side2 = lrg_touch_side_copy (&side);
	lrg_touch_init (&touch, &side, side2);
	lrg_touch_side_free (side2);
	touch2 = lrg_touch_copy (&touch);
	touch2->friction = touch2->friction_at_rest = 0.0;
	/* a pair of which somebody has measured that it slips */
	lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_STATIC, 0, p, q, &floor_body, NULL);
	lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_DYNAMIC, 5, (const gfloat[3]) { 0, 1, 0 }, q, &b, NULL);
	lrg_touches_set_body (lrg_touches_get (world), floor_body, &side, 0);
	lrg_touches_set_body (lrg_touches_get (world), b, &side, 0);
	lrg_touches_set_pair (lrg_touches_get (world), floor_body, b, touch2);
	lrg_touch_free (touch2);
	{
		const gfloat g[3] = { 0, (gfloat) -G, 0 }, v[3] = { 0.2f, 0, 0 };
		gfloat       now[3];
		guint        i;

		lrg_dynamics_world_set_gravity (world, g, NULL);
		lrg_dynamics_world_set_damping (world, b, 0, 0, NULL);
		lrg_dynamics_world_set_linear_velocity (world, b, v, NULL);
		for (i = 0; i < 60; i++)
			lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
		lrg_dynamics_world_get_linear_velocity (world, b, now, NULL);
		near (now[0], 0.2, 1e-3);
		lrg_touches_set_pair (lrg_touches_get (world), floor_body, b, NULL);
		for (i = 0; i < 60; i++)
			lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
		lrg_dynamics_world_get_linear_velocity (world, b, now, NULL);
		near (now[0], 0.0, 1e-3);
	}
}

/* the materials of the library, without anybody who says otherwise */
static void
test_library (void)
{
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	g_autoptr(LrgWeight)       w = NULL;
	g_autoptr(LrgLayers)       oak = NULL;
	g_auto(GStrv)              names = NULL;
	LrgMass                    m;
	guint                      i;

	lrg_layers_set_finder (NULL, NULL, NULL, NULL, NULL);
	w = lrg_weight_new_simple (box, "mild-steel", NULL);
	lrg_weight_get_mass (w, &m);
	near (m.mass, 7850.0, 1e-6);
	oak = lrg_layers_new_from_text ("oak", NULL);
	g_assert_cmpstr (lrg_substance_get_name (lrg_layers_get_substance (oak, 0)), ==, "oak");
	/* every one of them can be weighed and touched */
	names = lrg_substance_library_list (lrg_substance_library_get_default ());
	g_assert_cmpuint (g_strv_length (names), >, 100);
	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(LrgLayers) l = lrg_layers_new ();
		LrgTouchSide         a, b;
		LrgTouch             t;
		gdouble              e;

		if (g_str_equal (names[i], "none"))
			continue;
		lrg_layers_add (l, names[i], LRG_LAYERS_REST, 1.0);
		lrg_weight_set_layers (w, 0, l);
		g_assert_true (lrg_weight_get_mass (w, &m));
		g_assert_true (lrg_touch_side_init (&a, l, 293.15, 0, 0));
		g_assert_true (lrg_touch_side_init (&b, oak, 293.15, 0, 0));
		lrg_touch_init (&t, &a, &b);
		e = lrg_touch_get_restitution (&t, 3.0, m.mass, 0.6);
		if (!(e >= 0.0 && e <= 1.0) || !(t.friction >= 0.0 && t.friction < 3.0))
			g_error ("%s: bounce %g, friction %g", names[i], e, t.friction);
	}
	/* sliding on ice is what is known of the pair, not a mean of two numbers */
	{
		static const struct
		{
			const gchar *of;
			gdouble      ice;
			gdouble      want;
			const gchar *what;
			const gchar *source;
		} slides[3] = {
			{ "rubber", 1.0, 0.10, "Rubber slides on asphalt under ice at -5 C and loses", "0.1 g, pair rubber on ice" },
			{ "mild-steel", 1.0, 0.02, "Steel does and loses", "0.02 g, pair metal on ice" },
			{ "rubber", 0.0, 0.75, "Rubber slides on the asphalt itself and loses", "0.75 g, pair rubber on asphalt" }
		};

		for (i = 0; i < 3; i++)
		{
			g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
			g_autoptr(LrgPhysicsShape)  road = lrg_physics_shape_new_box (50.0f, 0.5f, 50.0f);
			g_autoptr(LrgPhysicsShape)  block = lrg_physics_shape_new_box (0.2f, 0.05f, 0.2f);
			g_autoptr(LrgLayers)        asphalt = lrg_layers_new_from_text ("asphalt", NULL);
			g_autoptr(LrgLayers)        stuff = lrg_layers_new_from_text (slides[i].of, NULL);
			const gfloat                g[3] = { 0, (gfloat) -G, 0 }, under[3] = { 0, -0.5f, 0 }, on[3] = { 0, 0.05f, 0 }, fast[3] = { 8.0f, 0, 0 };
			gfloat                      v[3];
			guint                       ground, body, n;

			lrg_dynamics_world_set_gravity (world, g, NULL);
			lrg_dynamics_world_add_body (world, road, LRG_DYNAMICS_BODY_STATIC, 0, under, NULL, &ground, NULL);
			lrg_dynamics_world_add_body (world, block, LRG_DYNAMICS_BODY_DYNAMIC, 5, on, NULL, &body, NULL);
			lrg_dynamics_world_set_damping (world, body, 0, 0, NULL);
			g_assert_true (lrg_touches_set_body_layers (lrg_touches_get (world), ground, asphalt, 268.15, 0, slides[i].ice));
			g_assert_true (lrg_touches_set_body_layers (lrg_touches_get (world), body, stuff, 268.15, 0, 0));
			/* it is at rest at first and is then thrown */
			for (n = 0; n < 10; n++)
				lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
			lrg_dynamics_world_set_linear_velocity (world, body, fast, NULL);
			for (n = 0; n < 60; n++)
				lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
			lrg_dynamics_world_get_linear_velocity (world, body, v, NULL);
			physics_check ("weight", slides[i].what, slides[i].source, "m/s2", slides[i].want * G, 8.0 - v[0], 0.03 * slides[i].want * G);
		}
	}
	test_substances_use ();
}

/* long and short steps, and nothing for nothing */
static void
test_steps (void)
{
	const gfloat steps[] = { 0.001f, 0.0167f, 0.1f, 0.5f };
	guint        i;

	for (i = 0; i < G_N_ELEMENTS (steps); i++)
	{
		g_autoptr(LrgWorld3D) world = NULL;
		g_autoptr(LrgLevel)   level = load (&world);
		gfloat                p[3];
		guint                 n;

		for (n = 0; n < 60; n++)
		{
			lrg_weight_pour (lrg_weight_component_get_weight (weight_of (world, "Drum")), 0, -1.0);
			lrg_world3d_step (world, steps[i]);
		}
		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "Drum"), p);
		g_assert_true (isfinite (p[0] + p[1] + p[2]));
		near (p[1], 0.45, 0.03);
	}
}

static const LrgTouchSide *
known (LrgWorld3D  *world,
       const gchar *name)
{
	LrgRigidBodyComponent *body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, name), LRG_TYPE_RIGID_BODY_COMPONENT));

	return lrg_touches_get_body (lrg_touches_get (lrg_world3d_get_physics (world)), lrg_rigid_body_component_get_body_id (body));
}

/* A body that is made of nothing any more, by any of three ways, weighs and touches as
 * if it had never been said. */
static void
test_taken_back (void)
{
	gdouble without;
	guint   i;

	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgWorld3D) world = NULL;
		g_autoptr(LrgLevel)   level = load (&world);
		LrgWeightComponent   *weight = weight_of (world, "Cube");

		if (i == 0)
		{
			/* what it is without */
			g_object_set (weight, "made-of", NULL, NULL);
			run (world, 0.1);
			without = body_mass (world, "Cube");
			g_assert_cmpfloat (without, <, 30.0);
			continue;
		}
		run (world, 0.1);
		near (body_mass (world, "Cube"), 7850.0 * 0.008, 0.5);
		g_assert_nonnull (known (world, "Cube"));
		if (i == 1)
			g_object_set (weight, "made-of", NULL, NULL);
		else if (i == 2)
			lrg_component_set_enabled (LRG_COMPONENT (weight), FALSE);
		else
			g_assert_true (lrg_entity3d_remove_component (lrg_world3d_find_by_name (world, "Cube"), LRG_COMPONENT (weight)));
		run (world, 0.1);
		near (body_mass (world, "Cube"), without, 1e-6 * without);
		g_assert_null (known (world, "Cube"));
		if (i == 3)
			continue;
		/* and it comes back */
		if (i == 1)
			g_object_set (weight, "made-of", "steel", NULL);
		else
			lrg_component_set_enabled (LRG_COMPONENT (weight), TRUE);
		run (world, 0.1);
		near (body_mass (world, "Cube"), 7850.0 * 0.008, 0.5);
		g_assert_nonnull (known (world, "Cube"));
	}
}

/* Of two settings in a level the first counts, and when that is gone the other. */
static void
test_two_settings (void)
{
	g_autoptr(LrgWorld3D)        world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)       entity = lrg_entity3d_new_with_name ("settings");
	g_autoptr(LrgWeightSettings) one = lrg_weight_settings_new ();
	g_autoptr(LrgWeightSettings) two = lrg_weight_settings_new ();

	lrg_world3d_add_entity (world, entity);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (one));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (two));
	g_assert_true (lrg_weight_settings_get (world) == one);
	g_assert_true (lrg_entity3d_remove_component (entity, LRG_COMPONENT (one)));
	g_assert_true (lrg_weight_settings_get (world) == two);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (one));
	g_assert_true (lrg_weight_settings_get (world) == two);
	lrg_world3d_remove_entity (world, entity);
	g_assert_true (lrg_weight_settings_get (world) == lrg_weight_settings_get_project ());
}

static void
hear (const gchar    *domain,
      GLogLevelFlags  level,
      const gchar    *message,
      gpointer        user_data)
{
	guint *heard = user_data;

	(void) domain;
	(void) level;
	g_assert_nonnull (strstr (message, "weight block ignored"));
	(*heard)++;
}

/* A project whose constants cannot be read has those of nature, not of the one before. */
static void
test_project (void)
{
	static const gchar *const blocks[] = { "weight: {weight-scale: 3}\n", "weight: {weight-scale: 2, no-such-thing: 1}\n" };
	g_autofree gchar         *dir = g_dir_make_tmp ("weight-XXXXXX", NULL);
	g_autofree gchar         *manifest = g_build_filename (dir, "project.ryaml", NULL);
	g_autofree gchar         *path = g_build_filename (dir, "store.rlevel", NULL);
	GLogLevelFlags            fatal = g_log_set_always_fatal (G_LOG_FATAL_MASK);
	guint                     heard = 0;
	guint                     handler;
	guint                     i;

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	/* a level says other things too while it loads, which an expected message has no room for */
	handler = g_log_set_handler (NULL, G_LOG_LEVEL_WARNING, hear, &heard);
	for (i = 0; i < G_N_ELEMENTS (blocks); i++)
	{
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(LrgLevel)   level = NULL;
		g_autoptr(GError)     error = NULL;
		g_autofree gchar     *said = g_strconcat ("name: P\n", blocks[i], NULL);
		gdouble               scale;

		g_assert_true (g_file_set_contents (manifest, said, -1, NULL));
		level = lrg_level_load_world3d (path, world, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (heard, ==, i);
		g_object_get (lrg_weight_settings_get_project (), "weight-scale", &scale, NULL);
		g_assert_cmpfloat (scale, ==, i == 0 ? 3.0 : 1.0);
	}
	g_log_remove_handler (NULL, handler);
	g_log_set_always_fatal (fatal);
	lrg_weight_settings_reset (lrg_weight_settings_get_project ());
	g_unlink (path);
	g_unlink (manifest);
	g_rmdir (dir);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* the names of components in files */
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	test_substances_use ();
	g_test_add_func ("/weight-level/file", test_file);
	g_test_add_func ("/weight-level/keeps-up", test_keeps_up);
	g_test_add_func ("/weight-level/handling", test_handling);
	g_test_add_func ("/weight-level/push", test_push);
	g_test_add_func ("/weight-level/shelf", test_shelf);
	g_test_add_func ("/weight-level/others", test_others);
	g_test_add_func ("/weight-level/condition", test_condition);
	g_test_add_func ("/weight-level/by-hand", test_by_hand);
	g_test_add_func ("/weight-level/taken-back", test_taken_back);
	g_test_add_func ("/weight-level/two-settings", test_two_settings);
	g_test_add_func ("/weight-level/project", test_project);
	g_test_add_func ("/weight-level/library", test_library);
	g_test_add_func ("/weight-level/steps", test_steps);
	return g_test_run ();
}
