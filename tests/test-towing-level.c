/* test-towing-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * coupling3d, tow-line3d, vehicle-winch3d and tow-anchor3d in a level: with vehicles of
 * files and plain bodies, seen, saved in both ways, and not there while nobody wants them.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

static const gchar car[] =
	"version: 1\nmass: 1500\ncenter: [0.2, 0.5, 0]\ngearbox: {kind: automatic}\ntows: {hitch: [-2.2, 0.42, 0]}\n"
	"axles:\n  - {along: 1.35, driven: true}\n  - {along: -1.35}\n";
static const gchar trailer[] =
	"version: 1\nmass: 1000\ncenter: [0.2, 0.7, 0]\ntowed: {hitch: [3.2, 0.42, 0], brake: electric}\n"
	"axles:\n  - {along: 0, brake: 1500, suspension: {kind: solid, track: 1.7}}\n";

/* what every level here has; the rest is added to it */
static const gchar begins[] =
	"type: level\n"
	"name: yard\n"
	"nodes:\n"
	"  - name: Ground\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 400, half-extent-y: 0.5, half-extent-z: 400}}\n"
	"  - name: Pickets\n"
	"    guid: b1000000-0000-4000-8000-000000000003\n"
	"    transform: {location: [14, 0.2, 0]}\n"
	"    components:\n"
	"      - {type: tow-anchor3d, props: {kind: pickets, pickets: 2}}\n"
	"  - name: Trailer\n"
	"    guid: b1000000-0000-4000-8000-000000000002\n"
	"    transform: {location: [-5.4, 0, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 77}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.8, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.9}}\n"
	"      - {type: motor-vehicle3d}\n"
	"  - name: Car\n"
	"    guid: b1000000-0000-4000-8000-000000000001\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 77}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.8}}\n"
	"      - {type: motor-vehicle3d}\n";
static const gchar coupled[] = "      - {type: coupling3d, props: {target-guid: b1000000-0000-4000-8000-000000000002}}\n";
static const gchar open_one[] = "      - {type: coupling3d, props: {target-guid: b1000000-0000-4000-8000-000000000002, locked: false}}\n";
static const gchar idle[] =
	"      - {type: tow-line3d, props: {hooked: false, to-x: 9}}\n"
	"      - {type: vehicle-winch3d, props: {to-x: 9}}\n";
static const gchar winched[] =
	"    children:\n"
	"      - name: Winch\n"
	"        transform: {location: [2.1, 0.5, 0]}\n"
	"        components:\n"
	"          - {type: mesh-renderer}\n"
	"          - {type: vehicle-winch3d, props: {hooked: true, target-guid: b1000000-0000-4000-8000-000000000003}}\n";

typedef struct
{
	LrgWorld3D               *world;
	LrgEntity3D              *car, *trailer, *pickets;
	LrgMotorVehicleComponent *drives, *follows;
	LrgCouplingComponent     *coupling;
	LrgVehicleWinchComponent *winch;
} Yard;

static LrgComponent *
part_of (Yard        *yard,
         const gchar *name,
         GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (yard->world, name);

	return entity != NULL ? lrg_entity3d_get_component (entity, type) : NULL;
}

static void
put_on_wheels (LrgMotorVehicleComponent *is,
               const gchar              *text)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (text, -1, NULL, &error);

	g_assert_no_error (error);
	lrg_motor_vehicle_component_set_def (is, def);
}

static void
open_yard (Yard        *yard,
           const gchar *with,
           const gchar *more)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *text = g_strconcat (begins, with, more, NULL);
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, text, -1, &error);

	g_assert_no_error (error);
	memset (yard, 0, sizeof *yard);
	yard->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (yard->world);
	g_assert_true (lrg_level_instantiate_3d (from, yard->world, NULL, &error));
	g_assert_no_error (error);
	yard->car = lrg_world3d_find_by_name (yard->world, "Car");
	yard->trailer = lrg_world3d_find_by_name (yard->world, "Trailer");
	yard->pickets = lrg_world3d_find_by_name (yard->world, "Pickets");
	yard->drives = (LrgMotorVehicleComponent *) part_of (yard, "Car", LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	yard->follows = (LrgMotorVehicleComponent *) part_of (yard, "Trailer", LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	yard->coupling = (LrgCouplingComponent *) part_of (yard, "Car", LRG_TYPE_COUPLING_COMPONENT);
	yard->winch = (LrgVehicleWinchComponent *) part_of (yard, "Winch", LRG_TYPE_VEHICLE_WINCH_COMPONENT);
	g_assert_nonnull (yard->car);
	g_assert_nonnull (yard->trailer);
	g_assert_nonnull (yard->pickets);
	g_assert_nonnull (yard->drives);
	g_assert_nonnull (yard->follows);
	put_on_wheels (yard->drives, car);
	put_on_wheels (yard->follows, trailer);
}

static void
play (Yard  *yard,
      guint  steps)
{
	while (steps-- > 0)
		lrg_world3d_step (yard->world, STEP);
}

static gfloat
get_number (gpointer     of,
            const gchar *name)
{
	gfloat out;

	g_object_get (of, name, &out, NULL);
	return out;
}

static gboolean
is_so (gpointer     of,
       const gchar *name)
{
	gboolean out;

	g_object_get (of, name, &out, NULL);
	return out;
}

static gfloat
get_x (LrgEntity3D *entity)
{
	gfloat at[3];

	lrg_entity3d_get_world_position (entity, at);
	return at[0];
}

static void
on_broken (LrgCouplingComponent *coupling,
           guint                *times)
{
	(void) coupling;
	(*times)++;
}

static void
on_torn_out (LrgVehicleWinchComponent *winch,
             gdouble                   tension,
             gdouble                   energy,
             guint                    *times)
{
	(void) winch;
	(void) energy;
	g_assert_cmpfloat (tension, >, 0.0);
	(*times)++;
}

/* by their files: it closes, pulls, brakes, lights up behind, opens at speed and closes again */
static void
test_rig (void)
{
	Yard           yard;
	LrgCarSwitches lit;
	guint          i;
	gfloat         apart;

	open_yard (&yard, coupled, "");
	g_assert_nonnull (yard.coupling);
	g_assert_null (lrg_coupling_component_get_coupling (yard.coupling));
	play (&yard, 120);
	g_assert_true (is_so (yard.coupling, "holds"));
	g_assert_true (lrg_coupling_is_locked (lrg_coupling_component_get_coupling (yard.coupling)));
	/* 1000 kg with its middle 0.2 m before an axle that is 3.2 m behind the ball */
	g_assert_cmpfloat_with_epsilon (get_number (yard.coupling, "nose-load"), 1000.0f * 9.81f * 0.2f / 3.2f, 130.0f);
	/* the engine of a trailer does not run */
	g_assert_cmpfloat (get_number (yard.follows, "rpm"), ==, 0.0f);
	g_assert_cmpfloat (get_number (yard.drives, "rpm"), >, 500.0f);
	g_assert_true (lrg_motor_vehicle_get_feels_others (lrg_motor_vehicle_component_get_vehicle (yard.drives)));
	g_assert_true (lrg_motor_vehicle_get_feels_others (lrg_motor_vehicle_component_get_vehicle (yard.follows)));

	g_object_set (yard.drives, "throttle", 1.0f, "lights", LRG_CAR_LIGHTS_LOW, "indicator", 1, NULL);
	play (&yard, 300);
	g_assert_cmpfloat (get_x (yard.car), >, 8.0f);
	apart = get_x (yard.car) - get_x (yard.trailer);
	g_assert_cmpfloat_with_epsilon (apart, 5.4f, 0.03f);
	g_assert_cmpfloat (get_number (yard.coupling, "pull"), >, 100.0f);
	g_assert_cmpfloat (fabsf (get_number (yard.coupling, "angle")), <, 2.0f);
	lrg_motor_vehicle_component_get_switches (yard.follows, &lit);
	g_assert_cmpint (lit.lights, ==, LRG_CAR_LIGHTS_LOW);
	g_assert_cmpint (lit.indicator, ==, 1);

	g_object_set (yard.drives, "throttle", 0.0f, "brake", 0.6f, NULL);
	play (&yard, 30);
	g_assert_cmpfloat_with_epsilon (get_number (yard.coupling, "trailer-brake"), 0.6f, 0.02f);
	g_assert_cmpfloat_with_epsilon (get_number (yard.follows, "brake"), 0.6f, 0.02f);

	/* let go: it stops, and is dark */
	g_object_set (yard.drives, "throttle", 1.0f, "brake", 0.0f, NULL);
	play (&yard, 60);
	g_object_set (yard.coupling, "locked", FALSE, NULL);
	play (&yard, 300);
	g_assert_false (is_so (yard.coupling, "holds"));
	g_assert_cmpfloat (get_number (yard.follows, "brake"), ==, 1.0f);
	g_assert_cmpfloat (fabsf (get_number (yard.follows, "speed")), <, 0.05f);
	g_assert_cmpfloat (get_x (yard.car) - get_x (yard.trailer), >, 15.0f);
	lrg_motor_vehicle_component_get_switches (yard.follows, &lit);
	g_assert_cmpint (lit.lights, ==, LRG_CAR_LIGHTS_OFF);
	g_assert_false (lrg_motor_vehicle_get_feels_others (lrg_motor_vehicle_component_get_vehicle (yard.drives)));

	/* wanted, but too far away: it waits, until somebody puts the car before it */
	g_object_set (yard.coupling, "locked", TRUE, NULL);
	g_object_set (yard.drives, "throttle", 0.0f, "brake", 1.0f, NULL);
	play (&yard, 300);
	g_assert_false (is_so (yard.coupling, "holds"));
	{
		static const gfloat level_one[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		gfloat              at[3];

		/* its nose lies on the ground, as it has no jockey wheel: somebody lifts it */
		lrg_entity3d_get_world_position (yard.trailer, at);
		at[1] = 0.0f;
		lrg_entity3d_set_world_position (yard.trailer, at);
		lrg_entity3d_set_world_rotation (yard.trailer, level_one);
		at[0] += 5.42f;
		at[1] += 0.02f;
		lrg_entity3d_set_world_position (yard.car, at);
		lrg_entity3d_set_world_rotation (yard.car, level_one);
	}
	for (i = 0; i < 60 && !is_so (yard.coupling, "holds"); i++)
		play (&yard, 1);
	g_assert_true (is_so (yard.coupling, "holds"));
	g_object_unref (yard.world);
}

/* what it bears is little: it breaks, says so once, and is mended by hand */
/* m above its own origin that the lowest of the body of the trailer is */
static gfloat
get_lowest (Yard *yard)
{
	LrgRigidBodyComponent *body = (LrgRigidBodyComponent *) part_of (yard, "Trailer", LRG_TYPE_RIGID_BODY_COMPONENT);
	LrgPhysicsShape       *shape = lrg_dynamics_world_get_shape (lrg_world3d_get_physics (yard->world), lrg_rigid_body_component_get_body_id (body));
	gfloat                 least[3] = { 0.0f, 0.0f, 0.0f }, most[3];

	g_assert_nonnull (shape);
	lrg_physics_shape_get_local_bounds (shape, least, most);
	return least[1];
}

/* a trailer stands on its legs alone, and drives without them on the ground */
static void
test_legs (void)
{
	Yard                    yard;
	LrgEntity3D            *feet = lrg_entity3d_new_with_name ("landing-legs");
	LrgColliderComponent3D *leg = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_BOX, "half-extent-x", 0.1f, "half-extent-y", 0.3f,
	                                            "half-extent-z", 0.4f, "offset-x", 2.9f, "offset-y", 0.35f, NULL);
	gfloat                  at[3];
	guint                   i;

	open_yard (&yard, coupled, "");
	lrg_entity3d_add_component (yard.trailer, LRG_COMPONENT (leg));
	lrg_entity3d_add_child (yard.trailer, feet);
	put_on_wheels (yard.follows,
	               "version: 1\nmass: 1000\ncenter: [0.2, 0.7, 0]\ntowed: {hitch: [3.2, 0.42, 0], brake: electric, legs: {shapes: [1], up: 0.25}}\n"
	               "axles:\n  - {along: 0, brake: 1500, suspension: {kind: solid, track: 1.7}}\n");
	g_object_set (yard.drives, "brake", 1.0f, NULL);
	play (&yard, 60);
	g_assert_true (is_so (yard.coupling, "holds"));
	g_assert_cmpfloat_with_epsilon (get_lowest (&yard), 0.30f, 1e-3f);
	lrg_entity3d_get_position (feet, at);
	g_assert_cmpfloat (at[1], ==, 0.0f);
	/* the mass is that of its file still */
	g_assert_cmpfloat_with_epsilon (lrg_dynamics_world_get_mass (lrg_world3d_get_physics (yard.world), lrg_rigid_body_component_get_body_id ((LrgRigidBodyComponent *) part_of (&yard, "Trailer", LRG_TYPE_RIGID_BODY_COMPONENT))), 1000.0f, 0.1f);
	for (i = 0; i < 2; i++)
	{
		g_object_set (yard.coupling, "locked", FALSE, NULL);
		play (&yard, 60);
		g_assert_cmpfloat_with_epsilon (get_lowest (&yard), 0.05f, 1e-3f);
		lrg_entity3d_get_position (feet, at);
		g_assert_cmpfloat_with_epsilon (at[1], -0.25f, 1e-5f);
		/* its nose is still up there, so it can be hung on again */
		lrg_entity3d_get_world_position (yard.trailer, at);
		g_assert_cmpfloat (at[1], >, -0.12f);
		g_object_set (yard.coupling, "locked", TRUE, NULL);
		play (&yard, 60);
		g_assert_true (is_so (yard.coupling, "holds"));
		g_assert_cmpfloat_with_epsilon (get_lowest (&yard), 0.30f, 1e-3f);
		lrg_entity3d_get_position (feet, at);
		g_assert_cmpfloat_with_epsilon (at[1], 0.0f, 1e-5f);
	}
	/* a body that is made anew has them down, and up again a step later */
	g_object_set (leg, "half-extent-z", 0.5f, NULL);
	play (&yard, 60);
	g_assert_cmpfloat_with_epsilon (get_lowest (&yard), 0.30f, 1e-3f);
	g_object_unref (leg);
	g_object_unref (feet);
	g_object_unref (yard.world);
}

static void
test_breaks (void)
{
	LrgCouplingSpec usual, more;
	Yard            yard;
	guint           times = 0;

	open_yard (&yard, coupled, "");
	g_object_set (yard.coupling, "plug", FALSE, NULL);
	g_signal_connect (yard.coupling, "broken", G_CALLBACK (on_broken), &times);
	play (&yard, 120);
	/* it is of the whole of it: what bends it off goes with what tears it off */
	lrg_coupling_get_spec (lrg_coupling_component_get_coupling (yard.coupling), &usual);
	g_object_set (yard.coupling, "strength", (gfloat) (3.0 * usual.strength), NULL);
	play (&yard, 1);
	lrg_coupling_get_spec (lrg_coupling_component_get_coupling (yard.coupling), &more);
	g_assert_cmpfloat_with_epsilon (more.strength, 3.0 * usual.strength, 1.0);
	g_assert_cmpfloat_with_epsilon (more.moment, 3.0 * usual.moment, 1.0);
	g_object_set (yard.coupling, "strength", 1500.0f, NULL);
	play (&yard, 60);
	g_assert_true (is_so (yard.coupling, "holds"));
	g_object_set (yard.drives, "throttle", 1.0f, NULL);
	play (&yard, 300);
	g_assert_cmpuint (times, ==, 1);
	g_assert_true (is_so (yard.coupling, "broken"));
	g_assert_false (is_so (yard.coupling, "holds"));
	g_assert_cmpfloat (get_number (yard.follows, "brake"), ==, 1.0f);
	g_object_set (yard.coupling, "locked", FALSE, NULL);
	play (&yard, 1);
	g_assert_false (is_so (yard.coupling, "broken"));
	g_object_unref (yard.world);
}

static void
on_line_snapped (LrgTowLineComponent *line,
                 gdouble              tension,
                 gdouble              energy,
                 gdouble             *out)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (line));

	out[0] = tension;
	out[1] = energy;
	out[2] += 1.0;
	/* somebody clears it away at once */
	lrg_world3d_remove_entity (lrg_entity3d_get_world (entity), entity);
}

/* a strap from car to car, without any coupling: it draws the other along, is seen, and
 * snaps */
static void
test_strap (void)
{
	Yard                 yard;
	LrgTowLineComponent *line;
	LrgEntity3D         *entity;
	gdouble              said[3] = { 0.0, 0.0, 0.0 };
	g_autoptr(LrgComponent) renderer = NULL;
	guint                i;

	open_yard (&yard, "", "");
	entity = lrg_entity3d_new ();
	lrg_entity3d_set_name (entity, "Strap");
	line = lrg_tow_line_component_new ();
	renderer = LRG_COMPONENT (lrg_mesh_renderer_component_new ());
	g_object_set (line, "kind", LRG_TOW_LINE_KIND_STRAP, "target-guid", "b1000000-0000-4000-8000-000000000002", "from-x", -2.0f, "from-y", 0.5f, "to-x", 1.9f, "to-y", 0.5f, "length", 4.0f,
	              "strength", 9000.0f, "stretch", 0.1f, "radius", 0.02f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (line));
	lrg_entity3d_add_component (entity, renderer);
	lrg_entity3d_add_child (yard.car, entity);
	g_signal_connect (line, "snapped", G_CALLBACK (on_line_snapped), said);
	play (&yard, 60);
	g_assert_nonnull (lrg_tow_line_component_get_line (line));
	g_assert_cmpfloat (get_number (line, "tension"), ==, 0.0f);
	lrg_world3d_late_update (yard.world, STEP);
	{
		const LrgMeshData *mesh = lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer));

		g_assert_nonnull (mesh);
		g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), >, 100);
		/* slack, it would hang 60 cm into the ground: it lies there instead.  Its end is at the
		 * nose of the trailer, which lies on the ground too */
		{
			const gfloat *m = lrg_entity3d_peek_world_matrix (entity);
			guint         n;
			const gfloat *at = lrg_mesh_data_get_vertices (mesh, &n);
			gfloat        lowest = 1.0f;

			for (i = 0; i < n; i++)
				lowest = MIN (lowest, m[1] * at[3 * i] + m[5] * at[3 * i + 1] + m[9] * at[3 * i + 2] + m[13]);
			g_test_message ("the slack strap is seen down to %.3f m", (gdouble) lowest);
			{
				gfloat end[3], other[3];

				lrg_tow_line_get_ends (lrg_tow_line_component_get_line (line), end, other);
				g_assert_cmpfloat (lowest, >, MIN (other[1], 0.0f) - 0.025f);
				g_assert_cmpfloat (lowest, <, 0.05f);
			}
		}
	}
	g_object_set (yard.drives, "throttle", 0.1f, NULL);
	for (i = 0; i < 900 && get_x (yard.trailer) < -4.4f; i++)
		play (&yard, 1);
	g_assert_cmpfloat (get_x (yard.trailer), >=, -4.4f);
	g_assert_cmpfloat (said[2], ==, 0.0);
	g_assert_false (is_so (line, "snapped"));
	g_object_set (yard.follows, "brake", 1.0f, NULL);
	g_object_set (yard.drives, "throttle", 1.0f, NULL);
	for (i = 0; i < 600 && said[2] == 0.0; i++)
		play (&yard, 1);
	g_assert_cmpfloat (said[2], ==, 1.0);
	g_assert_cmpfloat_with_epsilon (said[0], 9000.0, 1.0);
	g_assert_cmpfloat (said[1], >, 1000.0);
	play (&yard, 60);
	g_assert_null (lrg_world3d_find_by_name (yard.world, "Strap"));
	g_object_unref (yard.world);
}

/* the car winches itself to two rows of pickets with its brakes off, and with them on it draws
 * the pickets to itself until they come out */
static void
test_winch (void)
{
	Yard                   yard;
	LrgTowAnchorComponent *anchor;
	gfloat                 x, bears;
	guint                  out = 0, i;

	open_yard (&yard, open_one, winched);
	anchor = (LrgTowAnchorComponent *) part_of (&yard, "Pickets", LRG_TYPE_TOW_ANCHOR_COMPONENT);
	g_assert_nonnull (yard.winch);
	g_object_set (yard.drives, "running", FALSE, "mode", LRG_GEARBOX_MODE_NEUTRAL, NULL);
	g_signal_connect (yard.winch, "torn-out", G_CALLBACK (on_torn_out), &out);
	bears = get_number (anchor, "strength");
	g_assert_cmpfloat (bears, >, 4000.0f);
	play (&yard, 60);
	x = get_x (yard.car);
	g_object_set (yard.winch, "drive", 1.0f, NULL);
	play (&yard, 600);
	g_assert_cmpfloat (get_x (yard.car) - x, >, 0.8f);
	g_assert_cmpfloat (get_number (yard.winch, "rope-speed"), >, 0.1f);
	g_assert_cmpfloat (get_number (yard.winch, "amps"), >, 75.0f);
	g_assert_cmpfloat (get_number (yard.winch, "out"), <, 11.2f);
	g_assert_false (is_so (yard.winch, "stalled"));
	g_assert_cmpfloat (get_number (anchor, "dragged"), ==, 0.0f);
	g_assert_cmpfloat (get_x (yard.pickets), ==, 14.0f);
	g_assert_nonnull (lrg_vehicle_winch_component_get_winch (yard.winch));

	g_object_set (yard.drives, "brake", 1.0f, NULL);
	for (i = 0; i < 1200 && out == 0; i++)
	{
		play (&yard, 1);
		g_assert_cmpfloat (get_number (yard.winch, "tension"), <, 1.03f * bears);
	}
	g_assert_cmpuint (out, ==, 1);
	g_assert_true (is_so (anchor, "out"));
	g_assert_cmpfloat (get_number (anchor, "strength"), ==, 0.0f);
	/* and is where the rope drew it to */
	g_assert_cmpfloat_with_epsilon (14.0f - get_x (yard.pickets), get_number (anchor, "dragged"), 0.01f);
	g_assert_cmpfloat (get_x (yard.pickets), <, 13.9f);
	lrg_tow_anchor_reset (lrg_tow_anchor_component_get_anchor (anchor));
	g_assert_false (is_so (anchor, "out"));
	/* on and off again: a new one, at the same anchor */
	g_object_set (yard.winch, "hooked", FALSE, "drive", 0.0f, NULL);
	play (&yard, 1);
	g_assert_cmpfloat (get_number (yard.winch, "out"), ==, 0.0f);
	g_object_set (yard.winch, "hooked", TRUE, NULL);
	play (&yard, 1);
	g_assert_cmpfloat (get_number (yard.winch, "out"), >, 5.0f);
	g_object_unref (yard.world);
}

/* with car-electric it empties the battery, and pulls slower as that gives in */
static void
test_current (void)
{
	Yard          yard;
	LrgCarReading was, is, after;
	gfloat        fast, slow;

	open_yard (&yard, open_one, winched);
	g_object_set (yard.winch, "target-guid", "", "to-x", 26.0f, "to-y", 0.5f, "rope-length", 40.0f, NULL);
	g_object_set (yard.drives, "running", FALSE, "ignition", FALSE, "mode", LRG_GEARBOX_MODE_NEUTRAL, "systems", LRG_VEHICLE_PRESET_FULL, "hand-brake", 0.0f, NULL);
	play (&yard, 60);
	g_assert_true (lrg_motor_vehicle_component_read_car (yard.drives, &was));
	g_object_set (yard.winch, "drive", 1.0f, NULL);
	play (&yard, 300);
	g_assert_true (lrg_motor_vehicle_component_read_car (yard.drives, &is));
	fast = get_number (yard.winch, "rope-speed");
	g_test_message ("%.2f V without, %.2f V with %.0f A", was.volts, is.volts, get_number (yard.winch, "amps"));
	g_assert_cmpfloat (is.volts, <, was.volts - 0.3);
	{
		LrgCarElectrics *electrics = LRG_CAR_ELECTRICS (lrg_motor_vehicle_component_get_system (yard.drives, LRG_VEHICLE_SYSTEM_ELECTRIC));

		g_assert_cmpfloat_with_epsilon (-lrg_car_electrics_get_jump_amps (electrics), get_number (yard.winch, "amps"), 8.0);
		/* a battery that is all but empty */
		lrg_car_electrics_set_charge (electrics, 0.15);
	}
	play (&yard, 60);
	slow = get_number (yard.winch, "rope-speed");
	g_test_message ("%.3f m/s, then %.3f", fast, slow);
	g_assert_cmpfloat (slow, <, 0.95f * fast);
	g_object_set (yard.winch, "drive", 0.0f, NULL);
	play (&yard, 120);
	g_assert_true (lrg_motor_vehicle_component_read_car (yard.drives, &after));
	g_assert_cmpfloat (after.volts, >, is.volts - 1.5);
	g_assert_cmpfloat (get_number (yard.winch, "amps"), ==, 0.0f);
	g_object_unref (yard.world);
}

/* one that is turned by oil pulls while the engine runs, and holds when it does not */
static void
test_oil (void)
{
	Yard   yard;
	gfloat out;

	open_yard (&yard, open_one, winched);
	g_object_set (yard.winch, "target-guid", "", "to-x", 26.0f, "to-y", 0.5f, "rope-length", 40.0f, "hydraulic", TRUE, NULL);
	g_object_set (yard.drives, "running", TRUE, "mode", LRG_GEARBOX_MODE_NEUTRAL, "hand-brake", 0.0f, "brake", 0.0f, NULL);
	play (&yard, 60);
	out = get_number (yard.winch, "out");
	g_object_set (yard.winch, "drive", 1.0f, NULL);
	play (&yard, 180);
	g_test_message ("%.2f m of rope, then %.2f", out, get_number (yard.winch, "out"));
	g_assert_cmpfloat (get_number (yard.winch, "out"), <, out - 0.15f);
	g_assert_cmpfloat (get_number (yard.winch, "rope-speed"), >, 0.05f);
	g_assert_cmpfloat (get_number (yard.winch, "amps"), ==, 0.0f);
	g_object_set (yard.drives, "ignition", FALSE, NULL);
	play (&yard, 120);
	out = get_number (yard.winch, "out");
	play (&yard, 60);
	g_assert_cmpfloat_with_epsilon (get_number (yard.winch, "out"), out, 1e-4f);
	g_object_unref (yard.world);
}

/* ==== saving ==== */

static guint
list_parts (Yard            *yard,
            LrgSimStateful **out)
{
	guint n = 0;

	out[n++] = LRG_SIM_STATEFUL (part_of (yard, "Pickets", LRG_TYPE_TOW_ANCHOR_COMPONENT));
	out[n++] = LRG_SIM_STATEFUL (yard->follows);
	out[n++] = LRG_SIM_STATEFUL (yard->drives);
	out[n++] = LRG_SIM_STATEFUL (yard->coupling);
	out[n++] = LRG_SIM_STATEFUL (yard->winch);
	return n;
}

static void
run (Yard  *yard,
     guint  from,
     guint  to)
{
	guint i;

	for (i = from; i < to; i++)
	{
		g_object_set (yard->drives, "brake", i % 97 > 70 ? 0.5f : 0.0f, "steer", (gfloat) sin (i * 0.05) * 0.3f, "throttle", i % 97 < 40 ? 0.3f : 0.0f, NULL);
		play (yard, 1);
	}
}

static guint64
sum_up (Yard *yard)
{
	g_autoptr(LrgStateBuffer) all = lrg_state_buffer_new ();
	LrgSimStateful           *parts[5];
	const guint               n = list_parts (yard, parts);
	guint                     i;

	for (i = 0; i < n; i++)
		lrg_sim_stateful_save_state (parts[i], all);
	return lrg_state_buffer_checksum (all);
}

/* taken back and gone on, and taken over by another level: to the bit; and what is cut off is
 * refused and changes nothing */
static void
test_state (void)
{
	Yard                      yard, next;
	g_autoptr(LrgStateBuffer) was = lrg_state_buffer_new ();
	LrgSimStateful           *parts[5];
	g_autoptr(GError)         error = NULL;
	guint64                   straight;
	guint                     n, i, k;

	open_yard (&yard, coupled, winched);
	g_object_set (yard.winch, "drive", 1.0f, NULL);
	run (&yard, 0, 200);
	n = list_parts (&yard, parts);
	for (i = 0; i < n; i++)
		lrg_sim_stateful_save_state (parts[i], was);
	run (&yard, 200, 420);
	straight = sum_up (&yard);
	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_sim_stateful_load_state (parts[i], was, &error));
		g_assert_no_error (error);
	}
	run (&yard, 200, 420);
	g_assert_cmpuint (sum_up (&yard), ==, straight);

	/* it was let go in the meantime, and the rope too */
	g_object_set (yard.coupling, "locked", FALSE, NULL);
	g_object_set (yard.winch, "hooked", FALSE, NULL);
	run (&yard, 420, 480);
	lrg_state_buffer_rewind (was);
	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_sim_stateful_load_state (parts[i], was, &error));
		g_assert_no_error (error);
	}
	g_assert_true (is_so (yard.coupling, "holds"));
	g_assert_true (is_so (yard.winch, "hooked"));
	run (&yard, 200, 420);
	g_assert_cmpuint (sum_up (&yard), ==, straight);

	open_yard (&next, coupled, winched);
	play (&next, 1);
	n = list_parts (&next, parts);
	lrg_state_buffer_rewind (was);
	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_sim_stateful_load_state (parts[i], was, &error));
		g_assert_no_error (error);
	}
	run (&next, 200, 420);
	/* the contacts of another world begin cold, so this is near and not to the bit */
	g_assert_cmpfloat_with_epsilon (get_x (next.car), get_x (yard.car), 0.02f);
	g_assert_cmpfloat_with_epsilon (get_x (next.trailer), get_x (yard.trailer), 0.02f);

	for (k = 0; k < n; k++)
	{
		g_autoptr(LrgStateBuffer) whole = lrg_state_buffer_new ();
		const guint64             before = sum_up (&next);
		const guint8             *data;
		gsize                     size;

		if (LRG_IS_MOTOR_VEHICLE_COMPONENT (parts[k]))
			continue;
		lrg_sim_stateful_save_state (parts[k], whole);
		data = lrg_state_buffer_get_data (whole, &size);
		for (i = 0; i < size; i += 3)
		{
			g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (data, i);

			g_assert_false (lrg_sim_stateful_load_state (parts[k], cut, &error));
			g_assert_nonnull (error);
			g_clear_error (&error);
		}
		g_assert_cmpuint (sum_up (&next), ==, before);
	}
	g_object_unref (next.world);
	g_object_unref (yard.world);
}

/* a saved game, loaded into a level where nothing has begun yet */
static void
test_save (void)
{
	Yard                      yard, next;
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save (), from = NULL;
	LrgSimStateful           *parts[5];
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	guint                     n, i;

	open_yard (&yard, coupled, winched);
	g_object_set (yard.winch, "drive", 1.0f, NULL);
	run (&yard, 0, 260);
	n = list_parts (&yard, parts);
	g_assert_true (g_str_has_prefix (lrg_saveable_get_save_id (LRG_SAVEABLE (yard.coupling)), "coupling-b1000000"));
	for (i = 0; i < n; i++)
	{
		lrg_save_context_begin_section (context, lrg_saveable_get_save_id (LRG_SAVEABLE (parts[i])));
		g_assert_true (lrg_saveable_save (LRG_SAVEABLE (parts[i]), context, &error));
		lrg_save_context_end_section (context);
	}
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);

	open_yard (&next, coupled, winched);
	from = lrg_save_context_new_for_load (text, &error);
	n = list_parts (&next, parts);
	for (i = 0; i < n; i++)
	{
		/* the winch is on an entity without a GUID in the file, which has another in each level */
		if (i == 4)
			g_assert_true (lrg_save_context_enter_section (from, lrg_saveable_get_save_id (LRG_SAVEABLE (yard.winch))));
		else
			g_assert_true (lrg_save_context_enter_section (from, lrg_saveable_get_save_id (LRG_SAVEABLE (parts[i]))));
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (parts[i]), from, &error));
		lrg_save_context_leave_section (from);
	}
	run (&next, 260, 400);
	run (&yard, 260, 400);
	g_assert_true (is_so (next.coupling, "holds"));
	g_assert_cmpfloat (get_number (next.winch, "drive"), ==, 1.0f);
	g_assert_cmpfloat_with_epsilon (get_number (next.winch, "out"), get_number (yard.winch, "out"), 0.03f);
	g_assert_cmpfloat_with_epsilon (get_x (next.car), get_x (yard.car), 0.03f);
	g_assert_cmpfloat_with_epsilon (get_x (next.trailer), get_x (yard.trailer), 0.03f);
	g_object_unref (next.world);
	g_object_unref (yard.world);
}

/* nobody wants them: a level with them is to the bit one without, and so is its save */
static void
test_off (void)
{
	Yard                      with, without;
	g_autoptr(LrgStateBuffer) a = lrg_state_buffer_new (), b = lrg_state_buffer_new ();
	g_autofree gchar         *more = g_strconcat (open_one, idle, NULL);

	open_yard (&with, more, "");
	open_yard (&without, "", "");
	run (&with, 0, 300);
	run (&without, 0, 300);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (with.drives), a);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (without.drives), b);
	g_assert_cmpuint (lrg_state_buffer_checksum (a), ==, lrg_state_buffer_checksum (b));
	g_assert_cmpfloat (get_x (with.trailer), ==, get_x (without.trailer));
	g_assert_cmpfloat (get_number (with.follows, "brake"), ==, 0.0f);

	/* and for a load on its bed anybody can ask for that alone */
	g_assert_false (is_so (without.drives, "feels-others"));
	g_object_set (without.drives, "feels-others", TRUE, NULL);
	g_assert_true (is_so (without.drives, "feels-others"));
	g_assert_true (lrg_motor_vehicle_get_feels_others (lrg_motor_vehicle_component_get_vehicle (without.drives)));
	g_object_unref (with.world);
	g_object_unref (without.world);
}

/* its body is made anew while it tows: the trailer hangs on that one too */
static void
test_new_body (void)
{
	Yard yard;

	open_yard (&yard, coupled, winched);
	play (&yard, 120);
	lrg_rigid_body_component_rebuild ((LrgRigidBodyComponent *) part_of (&yard, "Car", LRG_TYPE_RIGID_BODY_COMPONENT));
	g_object_set (yard.drives, "throttle", 0.5f, NULL);
	play (&yard, 240);
	g_assert_true (is_so (yard.coupling, "holds"));
	g_assert_cmpfloat (get_x (yard.car), >, 2.0f);
	g_assert_cmpfloat_with_epsilon (get_x (yard.car) - get_x (yard.trailer), 5.4f, 0.03f);
	/* without its trailer it drives on alone */
	lrg_world3d_remove_entity (yard.world, yard.trailer);
	play (&yard, 60);
	g_assert_false (is_so (yard.coupling, "holds"));
	g_object_unref (yard.world);
}

/* what they say of themselves, and what cannot be is said once */
static void
test_properties (void)
{
	g_autoptr(LrgTowAnchorComponent)    anchor = lrg_tow_anchor_component_new ();
	g_autoptr(LrgTowLineComponent)      line = lrg_tow_line_component_new ();
	g_autoptr(LrgVehicleWinchComponent) winch = lrg_vehicle_winch_component_new ();
	g_autoptr(LrgCouplingComponent)     coupling = lrg_coupling_component_new ();
	gpointer                            all[4];
	guint                               i, k;

	all[0] = anchor;
	all[1] = line;
	all[2] = winch;
	all[3] = coupling;
	for (i = 0; i < 4; i++)
	{
		g_autofree GParamSpec **specs = NULL;
		guint                   n;

		specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (all[i]), &n);
		for (k = 0; k < n; k++)
		{
			g_auto(GValue) is = G_VALUE_INIT;

			g_value_init (&is, specs[k]->value_type);
			g_object_get_property (all[i], specs[k]->name, &is);
			if (specs[k]->owner_type != G_OBJECT_TYPE (all[i]) || (specs[k]->flags & G_PARAM_WRITABLE) == 0)
				continue;
			g_assert_true (g_param_value_defaults (specs[k], &is));
			g_object_set_property (all[i], specs[k]->name, &is);
		}
	}
	g_object_set (anchor, "kind", LRG_TOW_ANCHOR_KIND_ROCK, "mass", 500.0f, NULL);
	g_assert_cmpfloat_with_epsilon (get_number (anchor, "strength"), 0.6f * 500.0f * 9.80665f, 1.0f);
	{
		Yard                 yard;
		LrgTowLineComponent *bad;

		open_yard (&yard, idle, "");
		bad = (LrgTowLineComponent *) part_of (&yard, "Car", LRG_TYPE_TOW_LINE_COMPONENT);
		g_object_set (bad, "hooked", TRUE, "strength", 1000.0f, "tighten", 5000.0f, NULL);
		g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*tow-line3d*cannot be tightened*");
		play (&yard, 3);
		g_test_assert_expected_messages ();
		g_object_unref (yard.world);
	}
}

int
main (int   argc,
      char *argv[])
{
	int failed;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));

	g_test_add_func ("/towing-level/rig", test_rig);
	g_test_add_func ("/towing-level/legs", test_legs);
	g_test_add_func ("/towing-level/breaks", test_breaks);
	g_test_add_func ("/towing-level/strap", test_strap);
	g_test_add_func ("/towing-level/winch", test_winch);
	g_test_add_func ("/towing-level/current", test_current);
	g_test_add_func ("/towing-level/oil", test_oil);
	g_test_add_func ("/towing-level/state", test_state);
	g_test_add_func ("/towing-level/save", test_save);
	g_test_add_func ("/towing-level/off", test_off);
	g_test_add_func ("/towing-level/new-body", test_new_body);
	g_test_add_func ("/towing-level/properties", test_properties);
	failed = g_test_run ();
	lrg_engine_shutdown (lrg_engine_get_default ());
	return failed;
}
