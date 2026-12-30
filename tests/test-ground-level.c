/* test-ground-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * ground3d and ground-patch3d: a car and boxes on ground that gives in a level, over a
 * terrain, switched off, reset, and saved in each way.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

static const gchar car[] =
	"name: Test car\n"
	"mass: 1200\n"
	"center: [0.0, 0.5, 0]\n"
	"gearbox: {kind: automatic}\n"
	"axles:\n"
	"  - {along: 1.3, driven: true}\n"
	"  - {along: -1.3, driven: true}\n";

/* a field of loam with a bed of mud from 6 to 14 m */
static const gchar level[] =
	"type: level\n"
	"name: field\n"
	"nodes:\n"
	"  - name: Field\n"
	"    guid: a1000000-0000-4000-8000-000000000002\n"
	"    transform: {location: [5, 0, 0]}\n"
	"    components:\n"
	"      - {type: ground3d, props: {size-x: 30, size-z: 16, soil: loam, depth: 0.4}}\n"
	"  - name: Bed\n"
	"    transform: {location: [10, 0, 0]}\n"
	"    components:\n"
	"      - {type: ground-patch3d, props: {soil: mud, depth: 0.3, size-x: 8, size-z: 6, blend: 1}}\n"
	"  - name: Car\n"
	"    guid: a1000000-0000-4000-8000-000000000001\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 77}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.9}}\n"
	"      - {type: motor-vehicle3d}\n"
	"  - name: Box\n"
	"    guid: a1000000-0000-4000-8000-000000000003\n"
	"    transform: {location: [-5, 0.45, 5]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 100}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.4, half-extent-y: 0.4, half-extent-z: 0.4}}\n";

typedef struct
{
	LrgWorld3D               *world;
	LrgEntity3D              *car;
	LrgEntity3D              *box;
	LrgGroundComponent       *field;
	LrgMotorVehicleComponent *is;
} Field;

static void
open_text (Field       *f,
           const gchar *text)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	g_autoptr(LrgMotorVehicleDef) def = NULL;

	g_assert_no_error (error);
	f->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (f->world);
	g_assert_true (lrg_level_instantiate_3d (from, f->world, NULL, &error));
	g_assert_no_error (error);
	f->car = lrg_world3d_find_by_name (f->world, "Car");
	f->box = lrg_world3d_find_by_name (f->world, "Box");
	f->is = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (f->car, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	f->field = (LrgGroundComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (f->world, "Field"), LRG_TYPE_GROUND_COMPONENT);
	g_assert_nonnull (f->field);
	def = lrg_motor_vehicle_def_new_from_data (car, -1, NULL, &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_component_set_def (f->is, def);
}

static void
open_field (Field *f)
{
	open_text (f, level);
}

static void
play (Field *f,
      guint  steps)
{
	while (steps-- > 0)
		lrg_world3d_step (f->world, STEP);
}

static LrgGround *
ground_of (Field *f)
{
	return lrg_ground_component_get_ground (f->field);
}

static gfloat
height_of (LrgEntity3D *entity)
{
	gfloat at[3];

	lrg_entity3d_get_world_position (entity, at);
	return at[1];
}

/* the height that a body would meet there */
static gfloat
hit_down (LrgWorld3D *world,
          gfloat      x,
          gfloat      z)
{
	const gfloat from[3] = { x, 30.0f, z }, down[3] = { 0.0f, -1.0f, 0.0f };
	LrgRayHit    hit;

	if (!lrg_dynamics_world_raycast (lrg_world3d_get_physics (world), from, down, 100.0f, 0xffffffffu, G_MAXUINT, &hit))
		return NAN;
	return hit.point[1];
}

/* every column that was touched is as high for bodies as it is */
static void
check_bodies (Field *f)
{
	LrgGround *ground = ground_of (f);
	gint       column, row;
	guint      i, k;

	for (i = 0; lrg_ground_get_tile (ground, i, &column, &row, NULL); i++)
		for (k = 0; k < 32u * 32u; k += 37u)
		{
			const gdouble x = 0.1 * (column + (gint) (k % 32u)), z = 0.1 * (row + (gint) (k / 32u));

			if (x > -9.9 && x < 19.9 && z > -7.9 && z < 7.9 && fabs (x) > 0.0)
			{
				const gfloat from[3] = { (gfloat) x, -0.9f, (gfloat) z }, up[3] = { 0.0f, 1.0f, 0.0f };
				LrgRayHit    hit;

				/* from below: the car and the box are above */
				g_assert_true (lrg_dynamics_world_raycast (lrg_world3d_get_physics (f->world), from, up, 3.0f, 0xffffffffu, G_MAXUINT, &hit));
				g_assert_cmpfloat_with_epsilon (hit.point[1], lrg_ground_get_height (ground, x, z), 2e-3);
			}
		}
}

static void
test_field (void)
{
	Field          f;
	LrgGround     *ground;
	LrgGroundLayer layers[4];
	LrgMotorWheel  wheel;
	gdouble        area[4];
	gfloat         at[3];

	open_field (&f);
	play (&f, 60);
	ground = ground_of (&f);
	g_assert_true (lrg_ground_component_get_area (f.field, &area[0], &area[1], &area[2], &area[3]));
	g_assert_cmpfloat_with_epsilon (area[0], -10.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (area[3], 8.0, 1e-9);
	/* the bed is filled into the field and does not stand on it */
	g_assert_cmpuint (lrg_ground_get_layers (ground, 10.0, 0.0, layers), ==, 2);
	g_assert_cmpuint (layers[1].soil, ==, LRG_GROUND_SOIL_MUD);
	g_assert_cmpfloat_with_epsilon (layers[1].thickness, 0.3, 1e-4);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 10.0, 0.0), 0.0, 1e-6);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 6.5, 0.0, layers), ==, 2);
	g_assert_cmpfloat_with_epsilon (layers[1].thickness, 0.15, 0.01);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 2.0, 0.0, layers), ==, 1);
	/* and there is none outside */
	g_assert_cmpuint (lrg_ground_get_layers (ground, 25.0, 0.0, layers), ==, 0);

	/* the car stands in it */
	g_assert_true (lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (f.is), 0, 0, &wheel));
	g_assert_cmpuint (wheel.soil, ==, LRG_GROUND_SOIL_LOAM);
	g_assert_cmpfloat (height_of (f.car), <, -0.01f);
	/* a box lies on it */
	g_assert_cmpfloat_with_epsilon (height_of (f.box), 0.4f, 0.01f);
	g_object_set (f.is, "throttle", 0.5f, NULL);
	play (&f, 240);
	lrg_entity3d_get_world_position (f.car, at);
	g_test_message ("after 4 s at %.1f m, %.0f mm deep, %u tiles", at[0], -1e3 * at[1], lrg_ground_get_n_tiles (ground));
	g_assert_cmpfloat (at[0], >, 2.0f);
	g_assert_cmpfloat (lrg_ground_get_height (ground, 0.6, 0.72), <, -0.005);
	g_assert_true (lrg_ground_balances (ground));
	check_bodies (&f);

	/* a hole under the box lets it fall in */
	(void) lrg_ground_dig (ground, -5.0, 5.0, 1.0, -0.3, NULL);
	play (&f, 120);
	g_assert_cmpfloat (height_of (f.box), <, 0.2f);
	check_bodies (&f);

	/* and as it was */
	lrg_ground_component_reset (f.field);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
	play (&f, 1);
	g_assert_cmpfloat_with_epsilon (hit_down (f.world, 1.1f, 0.72f), 0.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (hit_down (f.world, -5.0f, 6.2f), 0.0f, 1e-5f);
	g_object_unref (f.world);
}

/* "ground: off" for a car: it drives on top.  For the level: there is no such ground. */
static void
test_off (void)
{
	Field         f;
	LrgMotorWheel wheel;

	open_field (&f);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (f.car)), LRG_VEHICLE_SYSTEM_GROUND, LRG_SUBSTANCE_SWITCH_OFF);
	play (&f, 120);
	g_assert_true (lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (f.is), 0, 0, &wheel));
	g_assert_true (wheel.on_ground);
	g_assert_cmpuint (wheel.soil, ==, G_MAXUINT);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground_of (&f)), ==, 0);
	/* while the game runs */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (f.car)), LRG_VEHICLE_SYSTEM_GROUND, LRG_SUBSTANCE_SWITCH_ON);
	play (&f, 30);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground_of (&f)), >, 0);
	/* the preset says no too */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (f.car)), LRG_VEHICLE_SYSTEM_GROUND, LRG_SUBSTANCE_SWITCH_UNSAID);
	g_object_set (f.is, "systems", LRG_VEHICLE_PRESET_SIMPLE, NULL);
	play (&f, 5);
	g_assert_true (lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (f.is), 0, 0, &wheel));
	g_assert_cmpuint (wheel.soil, ==, G_MAXUINT);

	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (f.world)), LRG_VEHICLE_SYSTEM_GROUND, LRG_SUBSTANCE_SWITCH_OFF);
	play (&f, 2);
	g_assert_null (ground_of (&f));
	g_assert_true (isnan (hit_down (f.world, -5.0f, -5.0f)));
	g_object_unref (f.world);
}

/* A terrain has its own body cut out where the ground is, and gets it back. */
static void
test_terrain (void)
{
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgTerrainAsset) asset = lrg_terrain_asset_new (4, 4, 16.0f, 16);
	LrgEntity3D               *hills = lrg_entity3d_new_with_name ("Hills");
	LrgEntity3D               *place = lrg_entity3d_new_with_name ("Place");
	LrgGroundComponent        *field = lrg_ground_component_new (20.5f, 10.0f);
	LrgTerrainComponent       *terrain = lrg_terrain_component_new_with_asset (asset);
	LrgGround                 *ground;
	gdouble                    area[4];
	const gfloat               at_place[3] = { 30.0f, 0.0f, 30.0f };
	gfloat                     high;
	guint                      x, z;

	for (z = 0; z <= 64; z++)
		for (x = 0; x <= 64; x++)
			lrg_terrain_asset_set_height (asset, x, z, 0.1f * x + 0.5f * sinf (0.3f * z));
	lrg_world3d_ensure_physics (world);
	lrg_entity3d_add_component (hills, LRG_COMPONENT (terrain));
	lrg_entity3d_set_position (place, at_place);
	lrg_entity3d_add_component (place, LRG_COMPONENT (field));
	g_object_set (field, "terrain", "Hills", "soil", LRG_GROUND_SOIL_SAND, NULL);
	lrg_world3d_add_entity (world, hills);
	lrg_world3d_add_entity (world, place);
	lrg_world3d_step (world, STEP);
	lrg_world3d_step (world, STEP);
	ground = lrg_ground_component_get_ground (field);
	g_assert_nonnull (ground);
	/* it ends where cells of the terrain do */
	g_assert_true (lrg_ground_component_get_area (field, &area[0], &area[1], &area[2], &area[3]));
	g_assert_cmpfloat_with_epsilon (area[0], 19.0, 1e-6);
	g_assert_cmpfloat_with_epsilon (area[2], 41.0, 1e-6);
	/* nobody sees a seam */
	for (x = 0; x < 300; x++)
	{
		const gfloat at = 15.03f + 0.1f * x;

		g_assert_true (lrg_terrain_component_height_at (terrain, at, 30.4f, &high));
		g_assert_cmpfloat_with_epsilon (hit_down (world, at, 30.4f), high, 0.03f);
	}
	/* a hole in it is a hole for bodies: the terrain is not in the way */
	high = hit_down (world, 30.0f, 30.0f);
	(void) lrg_ground_dig (ground, 30.0, 30.0, 0.8, high - 0.3, NULL);
	lrg_world3d_step (world, STEP);
	g_assert_cmpfloat (hit_down (world, 30.0f, 30.0f), <, high - 0.25f);
	/* it goes, and the terrain is whole */
	lrg_component_set_enabled (LRG_COMPONENT (field), FALSE);
	lrg_world3d_step (world, STEP);
	lrg_world3d_step (world, STEP);
	g_assert_true (lrg_terrain_component_height_at (terrain, 30.0f, 30.0f, &high));
	g_assert_cmpfloat_with_epsilon (hit_down (world, 30.0f, 30.0f), high, 0.01f);
}

/* Both ways of saving give the same ruts, for wheels and for bodies. */
static void
test_saved (void)
{
	Field                     f, g, h;
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) again = NULL;
	g_autoptr(LrgStateBuffer) bad = NULL;
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) from = NULL;
	g_autofree gchar         *text = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GBytes)         part = NULL;
	g_autoptr(GError)         error = NULL;
	gint                      i;

	open_field (&f);
	open_field (&g);
	open_field (&h);
	g_object_set (f.is, "throttle", 0.5f, NULL);
	play (&f, 150);
	play (&g, 3);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (f.field), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	again = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (g.field), again, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground_of (&g)), ==, lrg_ground_get_n_tiles (ground_of (&f)));
	check_bodies (&g);
	part = g_bytes_new_from_bytes (bytes, 0, g_bytes_get_size (bytes) / 2);
	bad = lrg_state_buffer_new_from_bytes (part);
	g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (g.field), bad, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);

	lrg_save_context_begin_section (context, "field");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (f.field), context, &error));
	lrg_save_context_end_section (context);
	text = lrg_save_context_to_string (context, &error);
	from = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (from, "field"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (h.field), from, &error));
	/* before its first step: the ruts are there at once */
	play (&h, 1);
	for (i = -20; i < 60; i++)
	{
		g_assert_cmpfloat (lrg_ground_get_height (ground_of (&g), 0.1 * i, 0.72), ==, lrg_ground_get_height (ground_of (&f), 0.1 * i, 0.72));
		/* that one has gone on for a step: its own car presses, and what slid slides on */
		if (i > 22)
			g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground_of (&h), 0.1 * i, 0.72), lrg_ground_get_height (ground_of (&f), 0.1 * i, 0.72), 0.01);
	}
	g_object_unref (f.world);
	g_object_unref (g.world);
	g_object_unref (h.world);
}

/* Made in code, and that a second one stays out. */
static void
test_made (void)
{
	g_autoptr(LrgWorld3D)   world = lrg_world3d_new ();
	LrgEntity3D            *entity = lrg_entity3d_new_with_name ("Yard");
	LrgGroundComponent     *yard = lrg_ground_component_new (10.0f, 12.0f);
	LrgGroundComponent     *other = lrg_ground_component_new (4.0f, 4.0f);
	LrgEntity3D            *beside = lrg_entity3d_new_with_name ("Other");
	LrgGroundPatchComponent *patch = lrg_ground_patch_component_new (LRG_GROUND_SOIL_SNOW, 0.2f);
	LrgGroundSoilKind        soil;
	LrgGroundLayer           layers[LRG_GROUND_LAYERS];
	gfloat                   depth;

	g_object_get (patch, "soil", &soil, "depth", &depth, NULL);
	g_assert_cmpint (soil, ==, LRG_GROUND_SOIL_SNOW);
	g_assert_cmpfloat (depth, ==, 0.2f);
	/* in no level there is none */
	g_assert_null (lrg_ground_component_get_ground (yard));
	g_assert_false (lrg_ground_component_get_area (yard, NULL, NULL, NULL, NULL));
	lrg_ground_component_reset (yard);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (yard));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (patch));
	lrg_entity3d_add_component (beside, LRG_COMPONENT (other));
	g_object_set (patch, "blend", 0.0f, "size-x", 2.0f, NULL);
	lrg_world3d_add_entity (world, entity);
	lrg_world3d_add_entity (world, beside);
	g_assert_nonnull (lrg_ground_component_get_ground (yard));
	g_assert_cmpuint (lrg_ground_get_layers (lrg_ground_component_get_ground (yard), 0.9, 0.0, layers), ==, 2);
	g_assert_cmpuint (lrg_ground_get_layers (lrg_ground_component_get_ground (yard), 1.1, 0.0, layers), ==, 1);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*has one already*");
	g_assert_null (lrg_ground_component_get_ground (other));
	g_test_assert_expected_messages ();
	/* and says so only once */
	g_assert_null (lrg_ground_component_get_ground (other));
}

/* What it costs; only printed. */
static void
test_cost (void)
{
	Field   f;
	GTimer *timer = g_timer_new ();
	gdouble with, without;

	open_field (&f);
	play (&f, 60);
	g_object_set (f.is, "throttle", 0.5f, NULL);
	g_timer_start (timer);
	play (&f, 200);
	with = g_timer_elapsed (timer, NULL) * 1e3 / 200.0;
	g_object_unref (f.world);
	open_field (&f);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (f.car)), LRG_VEHICLE_SYSTEM_GROUND, LRG_SUBSTANCE_SWITCH_OFF);
	play (&f, 60);
	g_object_set (f.is, "throttle", 0.5f, NULL);
	g_timer_start (timer);
	play (&f, 200);
	without = g_timer_elapsed (timer, NULL) * 1e3 / 200.0;
	g_test_message ("%.3f ms a step with ruts, %.3f ms without", with, without);
	g_object_unref (f.world);
	g_timer_destroy (timer);
}

/* The deepest place within 2 m of a point. */
static gdouble
lowest (Field   *f,
        gdouble  x,
        gdouble  z)
{
	gdouble low = 0.0;
	gint    i;
	gint    k;

	for (k = -20; k <= 20; k++)
		for (i = -20; i <= 20; i++)
			low = MIN (low, lrg_ground_get_height (ground_of (f), x + 0.1 * i, z + 0.1 * k));
	return low;
}

/* A charge of the game: a crater, what flies is saved too, and a reset takes it all back. */
static void
test_blast (void)
{
	const gdouble             at[3] = { 0.0, -0.2, -4.0 };
	const gdouble             high[3] = { 0.0, 30.0, -4.0 };
	Field                     f, g;
	LrgGroundCrater           crater;
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) again = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;
	gint                      i;

	open_field (&f);
	open_field (&g);
	play (&f, 2);
	play (&g, 2);
	g_assert_null (lrg_ground_component_get_ejecta (f.field));
	g_assert_false (lrg_ground_component_blast (f.field, high, 1.0, &crater));
	g_assert_cmpfloat (crater.radius, <=, 0.0);
	g_assert_true (lrg_ground_component_blast (f.field, at, 1.0, &crater));
	g_assert_cmpfloat (lowest (&f, 0.0, -4.0), <, -0.15);
	g_assert_cmpfloat (crater.thrown, >, 20.0);
	g_assert_cmpuint (lrg_ground_ejecta_get_n_clods (lrg_ground_component_get_ejecta (f.field)), ==, crater.clods);
	play (&f, 10);
	g_assert_cmpuint (lrg_ground_ejecta_get_n_clods (lrg_ground_component_get_ejecta (f.field)), >, 0);

	/* in the middle of it to another one, which then has the same come down */
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (f.field), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	for (i = 1; i < 16; i++)
	{
		g_autoptr(GBytes)         part = g_bytes_new_from_bytes (bytes, 0, g_bytes_get_size (bytes) * (gsize) i / 16u);
		g_autoptr(LrgStateBuffer) bad = lrg_state_buffer_new_from_bytes (part);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (g.field), bad, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		g_assert_null (lrg_ground_component_get_ejecta (g.field));
	}
	again = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (g.field), again, &error));
	g_assert_no_error (error);
	play (&f, 300);
	play (&g, 300);
	g_assert_cmpuint (lrg_ground_ejecta_get_n_clods (lrg_ground_component_get_ejecta (f.field)), ==, 0);
	for (i = -40; i <= 40; i++)
		g_assert_cmpfloat (lrg_ground_get_height (ground_of (&g), 0.1 * i, -4.0), ==, lrg_ground_get_height (ground_of (&f), 0.1 * i, -4.0));
	g_assert_true (lrg_ground_balances (ground_of (&f)));
	check_bodies (&f);

	lrg_ground_component_reset (f.field);
	g_assert_null (lrg_ground_component_get_ejecta (f.field));
	g_assert_cmpfloat (lowest (&f, 0.0, -4.0), >, -1e-6);
	g_object_unref (f.world);
	g_object_unref (g.world);
}

/* air-charge3d digs too, and what is buried is less of a wave. */
static void
test_charge (void)
{
	gdouble pushes[3];
	gdouble depths[3];
	guint   i;

	for (i = 0; i < 3; i++)
	{
		/* in the air, on the ground, in it */
		const gfloat                     at[3] = { 0.0f, i == 0 ? 3.0f : i == 1 ? 0.0f : -0.3f, -4.0f };
		const gfloat                     beside[3] = { 3.0f, 0.42f, -4.0f };
		LrgRigidBodyComponent           *body;
		g_autoptr(LrgEntity3D)           entity = lrg_entity3d_new ();
		g_autoptr(LrgAirChargeComponent) charge = lrg_air_charge_component_new (1.0, "tnt");
		Field                            f;
		guint                            k;

		open_field (&f);
		body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (f.box, LRG_TYPE_RIGID_BODY_COMPONENT));
		lrg_entity3d_set_position (f.box, beside);
		lrg_entity3d_set_name (entity, "Charge");
		lrg_entity3d_set_position (entity, at);
		g_object_set (charge, "on-ground", i != 0, "walls", 0.0, NULL);
		(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (charge));
		lrg_world3d_add_entity (f.world, entity);
		play (&f, 2);
		g_assert_true (lrg_air_charge_component_detonate (charge, 0.0));
		pushes[i] = 0.0;
		for (k = 0; k < 6; k++)
		{
			gfloat v[3];

			play (&f, 1);
			lrg_rigid_body_component_get_linear_velocity (body, v);
			pushes[i] = MAX (pushes[i], (gdouble) hypotf (v[0], v[2]));
		}
		depths[i] = -lowest (&f, 0.0, -4.0);
		g_object_unref (f.world);
	}
	g_test_message ("in the air %.2f m and %.2f m/s, on the ground %.2f m and %.2f m/s, in it %.2f m and %.2f m/s",
	                depths[0], pushes[0], depths[1], pushes[1], depths[2], pushes[2]);
	g_assert_cmpfloat (depths[0], <, 1e-6);
	g_assert_cmpfloat (depths[1], >, 0.05);
	g_assert_cmpfloat (depths[2], >, 1.5 * depths[1]);
	g_assert_cmpfloat (pushes[1], >, 0.0);
	g_assert_cmpfloat (pushes[2], <, 0.8 * pushes[1]);
}

/* A car that spins in mud gets it on its skin, where that remembers; nothing else changes. */
static void
test_dirt (void)
{
	static const gchar skin[] =
		"      - {type: motor-vehicle3d}\n"
		"    children:\n"
		"      - name: Skin\n"
		"        transform: {location: [0, 0.9, 0]}\n"
		"        visual: {kind: primitive, primitive: cube, params: {size_x: 3.8, size_y: 0.8, size_z: 1.6}}\n"
		"        components:\n"
		"          - {type: condition3d, props: {material: mild-steel, thickness: 0.001, kinds: mud}}\n";
	gdouble went[3];
	gdouble mud[3];
	guint   turn;

	/* off; on a box; where no shape is known */
	for (turn = 0; turn < 3u; turn++)
	{
		Field                 f = { 0 };
		g_autofree gchar     *text = NULL;
		GString              *all = g_string_new (level);
		LrgConditionComponent *is;
		const LrgCondition   *now;
		gfloat                at[3];

		g_string_replace (all, "      - {type: motor-vehicle3d}\n", skin, 1);
		if (turn == 2u)
			g_string_replace (all, "        visual: {kind: primitive, primitive: cube, params: {size_x: 3.8, size_y: 0.8, size_z: 1.6}}\n", "", 1);
		if (turn > 0)
			g_string_replace (all, "nodes:\n", "materials: {soaking: on}\nnodes:\n", 1);
		text = g_string_free (all, FALSE);
		open_text (&f, text);
		is = LRG_CONDITION_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (f.world, "Skin"), LRG_TYPE_CONDITION_COMPONENT));
		g_object_set (f.is, "throttle", 0.7, NULL);
		play (&f, 480);
		lrg_entity3d_get_world_position (f.car, at);
		went[turn] = (gdouble) at[0];
		now = lrg_condition_component_get_condition (is);
		mud[turn] = now != NULL ? lrg_condition_get_added_mass (now, 0.0) : -1.0;
		g_object_unref (f.world);
	}
	g_test_message ("%.2f m, %.3f kg of mud, %.3f without a shape", went[1], mud[1], mud[2]);
	g_assert_cmpfloat (went[0], ==, went[2]);
	g_assert_cmpfloat (mud[2], >, 0.3 * mud[1]);
	g_assert_cmpfloat (mud[2], <, 3.0 * mud[1]);
	g_assert_cmpfloat (went[0], ==, went[1]);
	g_assert_cmpfloat (mud[0], ==, -1.0);
	g_assert_cmpfloat (mud[1], >, 0.01);
	g_assert_cmpfloat (mud[1], <, 5.0);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));

	g_test_add_func ("/ground-level/field", test_field);
	g_test_add_func ("/ground-level/off", test_off);
	g_test_add_func ("/ground-level/terrain", test_terrain);
	g_test_add_func ("/ground-level/saved", test_saved);
	g_test_add_func ("/ground-level/made", test_made);
	g_test_add_func ("/ground-level/blast", test_blast);
	g_test_add_func ("/ground-level/charge", test_charge);
	g_test_add_func ("/ground-level/dirt", test_dirt);
	g_test_add_func ("/ground-level/cost", test_cost);
	return g_test_run ();
}
