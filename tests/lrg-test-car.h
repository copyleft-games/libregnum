/* lrg-test-car.h - a car on a flat road, for tests of what is in a car
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define TEST_CAR_STEP (1.0f / 60.0f)

typedef struct
{
	LrgWorld3D               *world;
	LrgEntity3D              *entity;
	LrgMotorVehicleComponent *is;
	LrgMotorVehicle          *vehicle;
} TestCar;

/* A car of 1200 kg with the engine running and nothing pressed.  @more is YAML that goes
 * into its vehicle file, @parts the switches as a material-parts3d has them
 * ("cabin, glass: off"); each may be NULL. */
static inline void
test_car_open (TestCar     *car,
               const gchar *more,
               const gchar *parts)
{
	static const gchar level[] =
		"type: level\n"
		"name: road\n"
		"nodes:\n"
		"  - name: Ground\n"
		"    transform: {location: [0, -0.5, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: static}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 4000, half-extent-y: 0.5, half-extent-z: 4000}}\n"
		"      - {type: drive-surface3d}\n"
		"  - name: Car\n"
		"    guid: a1000000-0000-4000-8000-000000000001\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 77}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.8}}\n"
		"      - {type: motor-vehicle3d, props: {systems: simple}}\n"
		"      - {type: material-parts3d, props: {parts: \"%s\"}}\n";
	static const gchar file[] =
		"name: Test car\n"
		"mass: 1200\n"
		"center: [0.2, 0.5, 0]\n"
		"tank: 45\n"
		"gearbox: {kind: automatic}\n"
		"%s"
		"axles:\n"
		"  - {along: 1.3, driven: true, steer: 0.6}\n"
		"  - {along: -1.3}\n";
	g_autofree gchar             *yaml = g_strdup_printf (level, parts != NULL ? parts : "");
	g_autofree gchar             *text = g_strdup_printf (file, more != NULL ? more : "");
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, yaml, -1, &error);
	g_autoptr(LrgMotorVehicleDef) def = NULL;

	g_assert_no_error (error);
	car->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (car->world);
	g_assert_true (lrg_level_instantiate_3d (from, car->world, NULL, &error));
	g_assert_no_error (error);
	car->entity = lrg_world3d_find_by_name (car->world, "Car");
	car->is = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (car->entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	g_assert_nonnull (car->is);
	def = lrg_motor_vehicle_def_new_from_data (text, -1, NULL, &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_component_set_def (car->is, def);
	car->vehicle = lrg_motor_vehicle_component_get_vehicle (car->is);
	g_assert_nonnull (car->vehicle);
}

static inline void
test_car_close (TestCar *car)
{
	g_clear_object (&car->world);
	memset (car, 0, sizeof *car);
}

static inline void
test_car_play (TestCar *car,
               guint    steps)
{
	while (steps-- > 0)
		lrg_world3d_step (car->world, TEST_CAR_STEP);
}

static inline void
test_car_read (TestCar       *car,
               LrgCarReading *out)
{
	g_assert_true (lrg_motor_vehicle_component_read_car (car->is, out));
}

static inline GBytes *
test_car_save (TestCar *car)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (car->is), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static inline gboolean
test_car_load (TestCar  *car,
               GBytes   *state,
               GError  **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (state);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (car->is), buffer, error);
}
