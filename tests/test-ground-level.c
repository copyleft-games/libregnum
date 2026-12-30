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
/* loose stones: the field's own soil bears less, the others as ever */
static void
test_firmness (void)
{
	g_auto(GStrv)     cut = g_strsplit (level, "depth: 0.4", 2);
	g_autofree gchar *text = g_strjoinv ("depth: 0.4, firmness: 0.05", cut);
	LrgGroundSoil     usual, is;
	Field             f;
	gfloat            firmness = 0.0f;

	open_text (&f, text);
	play (&f, 2);
	g_object_get (f.field, "firmness", &firmness, NULL);
	g_assert_cmpfloat_with_epsilon (firmness, 0.05f, 1e-6f);
	lrg_ground_soil_init (&usual, LRG_GROUND_SOIL_LOAM);
	g_assert_true (lrg_ground_get_soil (ground_of (&f), LRG_GROUND_SOIL_LOAM, &is));
	g_assert_cmpfloat_with_epsilon (is.k_phi, 0.05 * usual.k_phi, 1e-4 * usual.k_phi);
	g_assert_cmpfloat (is.n, ==, usual.n);
	/* under the same tire it goes deeper by the law of Bekker */
	g_assert_cmpfloat (lrg_ground_soil_get_sinkage (&is, 0.2, 1e5), >, 5.0 * lrg_ground_soil_get_sinkage (&usual, 0.2, 1e5));
	lrg_ground_soil_init (&usual, LRG_GROUND_SOIL_MUD);
	g_assert_true (lrg_ground_get_soil (ground_of (&f), LRG_GROUND_SOIL_MUD, &is));
	g_assert_cmpfloat (is.k_phi, ==, usual.k_phi);
	g_object_unref (f.world);
}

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

/* ==== weather ==== */

/* only the ground, with a bed of clay and one of snow; @more goes into its properties */
static LrgWorld3D *
open_yard (const gchar         *more,
           const gchar         *nodes,
           LrgGroundComponent **out)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = NULL;
	LrgWorld3D                   *world = lrg_world3d_new ();
	g_autofree gchar             *text = g_strdup_printf (
		"type: level\n"
		"name: yard\n"
		"nodes:\n"
		"  - name: Field\n"
		"    guid: a1000000-0000-4000-8000-000000000002\n"
		"    components:\n"
		"      - {type: ground3d, props: {size-x: 24, size-z: 12, soil: loam, depth: 0.4%s}}\n"
		"  - name: Bed\n"
		"    transform: {location: [6, 0, 0]}\n"
		"    components:\n"
		"      - {type: ground-patch3d, props: {soil: clay, depth: 0.3, size-x: 5, size-z: 6, blend: 1}}\n"
		"  - name: Drift\n"
		"    transform: {location: [-9, 0, 0]}\n"
		"    components:\n"
		"      - {type: ground-patch3d, props: {soil: snow, depth: 0.2, size-x: 4, size-z: 6, blend: 1}}\n"
		"%s", more, nodes);

	from = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (from, world, NULL, &error));
	g_assert_no_error (error);
	*out = (LrgGroundComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Field"), LRG_TYPE_GROUND_COMPONENT);
	g_assert_nonnull (*out);
	return world;
}

/* two ruts along x, all the way */
static void
rut (LrgGroundComponent *field)
{
	LrgGround *ground = lrg_ground_component_get_ground (field);
	gint       i;

	for (i = -110; i <= 110; i++)
	{
		(void) lrg_ground_press (ground, 0.1 * i, 0.8, 0.1, 0.1, 0.0, 90e3);
		(void) lrg_ground_press (ground, 0.1 * i, -0.8, 0.1, 0.1, 0.0, 90e3);
	}
}

static void
run (LrgWorld3D *world,
     guint       steps)
{
	while (steps-- > 0)
		lrg_world3d_step (world, STEP);
}

static GBytes *
state_of (LrgGroundComponent *field)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (field), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
put_state (LrgGroundComponent *field,
           GBytes             *bytes)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
	g_autoptr(GError)         error = NULL;
	const gboolean            done = lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (field), buffer, &error);

	g_assert_true (done == (error == NULL));
	return done;
}

/* the way that saved games go */
static void
hand_over (LrgGroundComponent *from,
           LrgGroundComponent *to)
{
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) back = NULL;
	g_autofree gchar         *text = NULL;
	g_autoptr(GError)         error = NULL;

	lrg_save_context_begin_section (context, "field");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (from), context, &error));
	lrg_save_context_end_section (context);
	text = lrg_save_context_to_string (context, &error);
	back = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (back, "field"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (to), back, &error));
	g_assert_no_error (error);
}

static void
check_same (LrgGroundComponent *a,
            LrgGroundComponent *b,
            gboolean            same)
{
	g_autoptr(GBytes) one = state_of (a);
	g_autoptr(GBytes) two = state_of (b);

	g_assert_true (g_bytes_equal (one, two) == same);
}

static void
check_yard (LrgGroundComponent *field)
{
	LrgGround *ground = lrg_ground_component_get_ground (field);

	g_assert_true (lrg_ground_balances (ground));
	g_assert_true (lrg_ground_water_balances (ground));
}

/* off, it is as if there were none, whatever is said of it */
static void
test_weather_off (void)
{
	LrgGroundComponent    *a, *b;
	g_autoptr(LrgWorld3D)  one = open_yard ("", "", &a);
	g_autoptr(LrgWorld3D)  two = open_yard (", rain: 100, snowfall: 50, temperature: 260, wind: 9, sun: 500, weather-speed: 100",
	                                        "  - name: Life\n    components:\n      - {type: life3d, props: {date: \"2026-01-15\", climate: arctic}}\n", &b);
	LrgGroundDamp          damp;

	rut (a);
	rut (b);
	run (one, 120);
	run (two, 120);
	check_same (a, b, TRUE);
	g_assert_false (lrg_ground_has_weather (lrg_ground_component_get_ground (b)));
	g_assert_false (lrg_ground_get_damp (lrg_ground_component_get_ground (b), 0.0, 0.8, &damp));
}

static void
test_weather_rain (void)
{
	LrgGroundComponent   *field;
	g_autoptr(LrgWorld3D) world = open_yard (", weather: true, rain: 60, weather-speed: 60", "", &field);
	LrgGround            *ground = lrg_ground_component_get_ground (field);
	LrgGroundWaterLedger  books;
	LrgGroundDamp         damp;
	gdouble               wet;
	gdouble               stood;

	rut (field);
	/* an hour and a half of heavy rain, 90 mm */
	run (world, 5400);
	check_yard (field);
	/* it stands in the rut and not beside it */
	g_test_message ("%.1f mm in loam, %.1f mm in clay", 1e3 * lrg_ground_get_water (ground, 0.0, 0.8), 1e3 * lrg_ground_get_water (ground, 6.0, 0.8));
	g_assert_cmpfloat (lrg_ground_get_water (ground, 0.0, 0.8), >, 0.005);
	g_assert_cmpfloat (lrg_ground_get_water (ground, 6.0, 0.8), >, 0.005);
	g_assert_cmpfloat (lrg_ground_get_water (ground, 0.0, 2.5), <, 0.006);
	g_assert_true (lrg_ground_get_water_ledger (ground, &books));
	/* each tile had 90 mm but for its last turn */
	g_assert_cmpfloat_with_epsilon (books.rained / (lrg_ground_get_n_tiles (ground) * 10.24), 90.0, 3.0);
	g_assert_true (lrg_ground_get_damp (ground, 0.0, 2.5, &damp));
	wet = damp.wetness;
	stood = lrg_ground_get_water (ground, 0.0, 0.8);
	/* five days of sun and wind while the game runs */
	g_object_set (field, "rain", 0.0f, "sun", 400.0f, "temperature", 300.0f, "wind", 6.0f, "humidity", 0.3f, "weather-speed", 7200.0f, NULL);
	run (world, 3600);
	check_yard (field);
	g_assert_true (lrg_ground_get_damp (ground, 0.0, 2.5, &damp));
	g_test_message ("wet %.2f, five days later %.2f; %.1f mm in the rut", wet, damp.wetness, 1e3 * lrg_ground_get_water (ground, 0.0, 0.8));
	g_assert_cmpfloat (damp.wetness, <, 0.7 * wet);
	g_assert_cmpfloat (damp.water, ==, 0.0);
	g_assert_cmpfloat (lrg_ground_get_water (ground, 0.0, 0.8), <, 0.7 * stood);
	/* and made whole: all of it begins anew */
	lrg_ground_component_reset (field);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
	g_assert_false (lrg_ground_has_weather (ground));
	run (world, 2);
	g_assert_true (lrg_ground_has_weather (ground));
	/* switched off ruts stay */
	rut (field);
	run (world, 60);
	wet = lrg_ground_get_height (ground, 0.0, 0.8);
	g_object_set (field, "weather", FALSE, NULL);
	run (world, 60);
	g_assert_false (lrg_ground_has_weather (ground));
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.8), wet, 0.005);
	g_assert_true (lrg_ground_balances (ground));
}

static void
test_weather_saved (void)
{
	const gchar *const    more = ", weather: true, rain: 40, weather-speed: 60";
	LrgGroundComponent   *a, *b, *c, *dry;
	g_autoptr(LrgWorld3D) one = open_yard (more, "", &a);
	g_autoptr(LrgWorld3D) two = open_yard (more, "", &b);
	g_autoptr(LrgWorld3D) three = open_yard (more, "", &c);
	g_autoptr(LrgWorld3D) off = open_yard ("", "", &dry);
	g_autoptr(GBytes)     early = NULL;
	gint                  i;

	rut (a);
	/* what was saved without weather begins to have some */
	early = state_of (a);
	run (one, 613);
	/* in the middle of the turn of a tile, most likely */
	for (i = 0; i < 3; i++)
	{
		g_autoptr(GBytes) bytes = state_of (a);

		g_assert_true (put_state (b, bytes));
		check_same (a, b, TRUE);
		hand_over (a, c);
		g_object_set (a, "temperature", i == 0 ? 263.0f : 288.0f, "rain", 0.0f, "snowfall", i == 0 ? 20.0f : 0.0f, NULL);
		g_object_set (b, "temperature", i == 0 ? 263.0f : 288.0f, "rain", 0.0f, "snowfall", i == 0 ? 20.0f : 0.0f, NULL);
		g_object_set (c, "temperature", i == 0 ? 263.0f : 288.0f, "rain", 0.0f, "snowfall", i == 0 ? 20.0f : 0.0f, NULL);
		/* and all go on as one that never stopped */
		run (one, 307);
		run (two, 307);
		run (three, 307);
		check_same (a, b, TRUE);
		check_same (a, c, TRUE);
		check_yard (c);
	}

	/* into a level without weather: ruts and snow stay, and are at rest */
	{
		g_autoptr(GBytes) bytes = state_of (a);
		const gdouble     high = lrg_ground_get_height (lrg_ground_component_get_ground (a), 0.0, 0.8);

		run (off, 2);
		g_assert_true (put_state (dry, bytes));
		g_assert_false (lrg_ground_has_weather (lrg_ground_component_get_ground (dry)));
		g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (lrg_ground_component_get_ground (dry), 0.0, 0.8), high, 1e-6);
		run (off, 120);
		g_assert_true (lrg_ground_balances (lrg_ground_component_get_ground (dry)));
		hand_over (a, dry);
		run (off, 10);
		g_assert_false (lrg_ground_has_weather (lrg_ground_component_get_ground (dry)));
		g_assert_true (lrg_ground_balances (lrg_ground_component_get_ground (dry)));
	}
	/* and the other way round */
	g_assert_true (put_state (b, early));
	g_assert_false (lrg_ground_has_weather (lrg_ground_component_get_ground (b)));
	run (two, 200);
	g_assert_true (lrg_ground_has_weather (lrg_ground_component_get_ground (b)));
	check_yard (b);
	/* half of a state changes nothing */
	{
		g_autoptr(GBytes) all = state_of (a);
		g_autoptr(GBytes) half = g_bytes_new_from_bytes (all, 0, g_bytes_get_size (all) / 2);
		g_autoptr(GBytes) was = state_of (b);
		g_autoptr(GBytes) is = NULL;

		g_assert_false (put_state (b, half));
		is = state_of (b);
		g_assert_true (g_bytes_equal (was, is));
	}
}

/* snow lifts what nothing touched, and bodies stand on it */
static void
test_weather_snow (void)
{
	LrgGroundComponent   *field, *later;
	g_autoptr(LrgWorld3D) world = open_yard (", weather: true, temperature: 265, snowfall: 20, weather-speed: 60", "", &field);
	g_autoptr(LrgWorld3D) other = open_yard (", weather: true, temperature: 265", "", &later);
	LrgGround            *ground = lrg_ground_component_get_ground (field);
	g_autoptr(GBytes)     bytes = NULL;
	gdouble               high;

	rut (field);
	run (world, 2400);
	high = lrg_ground_get_height (ground, 0.0, 4.0);
	g_test_message ("%.3f m of snow", high);
	g_assert_cmpfloat (high, >, 0.08);
	g_assert_cmpfloat_with_epsilon (hit_down (world, 0.0f, 4.0f), high, 0.012);
	g_assert_cmpfloat_with_epsilon (hit_down (world, 11.5f, -5.5f), high, 0.012);
	g_assert_cmpfloat_with_epsilon (hit_down (world, 0.0f, 0.8f), lrg_ground_get_height (ground, 0.0, 0.8), 0.012);
	/* loaded, at once */
	run (other, 2);
	bytes = state_of (field);
	g_assert_true (put_state (later, bytes));
	g_assert_cmpfloat_with_epsilon (hit_down (other, 0.0f, 4.0f), high, 1e-4);
	/* it thaws */
	g_object_set (field, "temperature", 285.0f, "snowfall", 0.0f, "sun", 300.0f, "weather-speed", 1000.0f, NULL);
	run (world, 3600);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 4.0), 0.0, 1e-3);
	g_assert_cmpfloat_with_epsilon (hit_down (world, 0.0f, 4.0f), 0.0, 0.012);
	check_yard (field);
}

/* by the hour and the season of the level */
static void
test_weather_level (void)
{
	const gchar *const    life = "  - name: Life\n    components:\n      - {type: life3d, props: {date: \"2026-01-15\", hour: 2, day-length: 240, climate: arctic, changing: true, seed: 3}}\n";
	LrgGroundComponent   *field, *own;
	g_autoptr(LrgWorld3D) world = open_yard (", weather: true", life, &field);
	g_autoptr(LrgWorld3D) other = open_yard (", weather: true, outdoors: false", life, &own);
	LrgWorldClock        *clock;
	LrgGroundDamp         damp;
	guint64               work;

	rut (field);
	rut (own);
	/* a quarter of a day in a minute */
	run (world, 3600);
	run (other, 3600);
	g_assert_true (lrg_ground_get_damp (lrg_ground_component_get_ground (field), 0.0, 0.8, &damp));
	g_test_message ("%.3f m of frost", damp.frost);
	g_assert_cmpfloat (damp.frost, >, 0.02);
	g_assert_true (lrg_ground_get_damp (lrg_ground_component_get_ground (own), 0.0, 0.8, &damp));
	g_assert_cmpfloat (damp.frost, ==, 0.0);
	check_yard (field);
	/* when the clock stands nothing goes on */
	clock = lrg_life_component_get_clock (lrg_life_component_find (world));
	lrg_world_clock_set_paused (clock, TRUE);
	run (world, 300);
	work = lrg_ground_get_weather_work (lrg_ground_component_get_ground (field));
	run (world, 600);
	g_assert_cmpuint (lrg_ground_get_weather_work (lrg_ground_component_get_ground (field)), ==, work);
}

/* nothing that is said breaks it */
static void
test_weather_wrong (void)
{
	static const gchar *const names[] = { "temperature", "humidity", "rain", "snowfall", "sun", "wind", "weather-speed" };
	LrgGroundComponent       *field;
	g_autoptr(LrgWorld3D)     world = open_yard (", weather: true", "", &field);
	guint                     i, k;

	rut (field);
	run (world, 5);
	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		const gfloat values[] = { -1e30f, -1.0f, 1e30f, INFINITY, -INFINITY, NAN };
		gfloat       was;

		g_object_get (field, names[i], &was, NULL);
		for (k = 0; k < G_N_ELEMENTS (values); k++)
		{
			gfloat is;

			/* refused, all of them */
			g_test_expect_message ("GLib-GObject", G_LOG_LEVEL_CRITICAL, "*out of range*");
			g_object_set (field, names[i], values[k], NULL);
			g_test_assert_expected_messages ();
			g_object_get (field, names[i], &is, NULL);
			g_assert_cmpfloat (is, ==, was);
			run (world, 3);
			check_yard (field);
		}
		g_object_set (field, names[i], was, NULL);
	}
	run (world, 60);
	check_yard (field);
	g_assert_true (isfinite (lrg_ground_get_height (lrg_ground_component_get_ground (field), 0.0, 0.8)));
}

/* a charge in ground that is frozen, and in ground under water */
static void
test_weather_blast (void)
{
	static const gchar *const skies[] = { ", weather: true, temperature: 255, weather-speed: 600", ", weather: true, rain: 60, weather-speed: 60",
	                                      ", weather: true, temperature: 262, snowfall: 30, weather-speed: 60" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (skies); i++)
	{
		LrgGroundComponent   *field, *again;
		g_autoptr(LrgWorld3D) world = open_yard (skies[i], "", &field);
		g_autoptr(LrgWorld3D) other = open_yard (skies[i], "", &again);
		LrgGround            *ground = lrg_ground_component_get_ground (field);
		const gdouble         at[3] = { 0.0, 0.0, 0.0 };
		g_autoptr(GBytes)     bytes = NULL;
		LrgGroundDamp         damp;
		LrgGroundCrater       crater;

		rut (field);
		run (world, 600);
		g_assert_true (lrg_ground_component_blast (field, at, 1.0, &crater));
		g_assert_true (lrg_ground_get_damp (ground, 0.0, 0.0, &damp));
		if (i == 0)
			g_assert_cmpfloat (damp.frozen, <, 0.01);
		run (world, 90);
		check_yard (field);
		bytes = state_of (field);
		g_assert_true (put_state (again, bytes));
		run (world, 300);
		run (other, 300);
		check_yard (field);
		check_same (field, again, TRUE);
	}
}

/* no step stands out, also when days go by in minutes */
static void
test_weather_cost (void)
{
	static const gchar *const skies[] = { "", ", weather: true, rain: 10", ", weather: true, rain: 10, weather-speed: 72", ", weather: true, snowfall: 5, temperature: 268, weather-speed: 72" };
	GTimer                   *timer = g_timer_new ();
	guint                     i, k;

	for (i = 0; i < G_N_ELEMENTS (skies); i++)
	{
		LrgGroundComponent   *field;
		g_autoptr(LrgWorld3D) world = open_yard (skies[i], "", &field);
		gdouble               sum = 0.0, worst = 0.0;
		guint64               work = 0, most = 0;

		rut (field);
		run (world, 300);
		for (k = 0; k < 1200u; k++)
		{
			const guint64 was = lrg_ground_get_weather_work (lrg_ground_component_get_ground (field));
			gdouble       took;

			g_timer_start (timer);
			run (world, 1);
			took = g_timer_elapsed (timer, NULL) * 1e3;
			sum += took;
			worst = MAX (worst, took);
			work = lrg_ground_get_weather_work (lrg_ground_component_get_ground (field)) - was;
			most = MAX (most, work);
		}
		g_test_message ("'%s': %.3f ms a step, %.2f at worst; %" G_GUINT64_FORMAT " columns at worst", skies[i], sum / 1200.0, worst, most);
		/* a row, a pass of mud and a pass of water may each begin just before the end */
		g_assert_cmpuint (most, <, 192u + 8u * 32u + 1024u + 192u + 1024u + 8u * 34u);
	}
	g_timer_destroy (timer);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));

	g_test_add_func ("/ground-level/field", test_field);
	g_test_add_func ("/ground-level/firmness", test_firmness);
	g_test_add_func ("/ground-level/off", test_off);
	g_test_add_func ("/ground-level/terrain", test_terrain);
	g_test_add_func ("/ground-level/saved", test_saved);
	g_test_add_func ("/ground-level/made", test_made);
	g_test_add_func ("/ground-level/blast", test_blast);
	g_test_add_func ("/ground-level/charge", test_charge);
	g_test_add_func ("/ground-level/dirt", test_dirt);
	g_test_add_func ("/ground-level/cost", test_cost);
	g_test_add_func ("/ground-level/weather/off", test_weather_off);
	g_test_add_func ("/ground-level/weather/rain", test_weather_rain);
	g_test_add_func ("/ground-level/weather/saved", test_weather_saved);
	g_test_add_func ("/ground-level/weather/snow", test_weather_snow);
	g_test_add_func ("/ground-level/weather/level", test_weather_level);
	g_test_add_func ("/ground-level/weather/wrong", test_weather_wrong);
	g_test_add_func ("/ground-level/weather/blast", test_weather_blast);
	g_test_add_func ("/ground-level/weather/cost", test_weather_cost);
	return g_test_run ();
}
