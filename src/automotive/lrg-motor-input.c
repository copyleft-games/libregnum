/* lrg-motor-input.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a driver does in one tick.
 *
 * Packed, little-endian: throttle, brake, clutch and hand brake (u8, 1/255), steering wheel
 * (i16, 1/32767), gear (i8), and the switches (u16): bit 0 ignition, 1 starter, 2 hazard,
 * 3 horn, 4-5 lights, 6-7 indicator (0 none, 1 left, 2 right), 8-9 wipers, 10-12 lever.
 *
 * In a snapshot: five axes in that order, then a button for each bit of the switches (13) and
 * for each bit of the gear + 4 (5), and one that is always held: it tells an input from none.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-motor-input.h"

#define N_AXES       (5u)
#define N_SWITCHES   (13u)
#define N_GEAR_BITS  (5u)
#define FIRST_SWITCH (N_AXES)
#define FIRST_GEAR   (N_AXES + N_SWITCHES)
#define THERE        (N_AXES + N_SWITCHES + N_GEAR_BITS)

G_STATIC_ASSERT (THERE + 1u == LRG_MOTOR_INPUT_ACTIONS);
G_STATIC_ASSERT (LRG_GEARBOX_FORWARD + LRG_GEARBOX_REVERSE < (1 << N_GEAR_BITS));

G_DEFINE_BOXED_TYPE (LrgMotorInput, lrg_motor_input, lrg_motor_input_copy, lrg_motor_input_free)

void
lrg_motor_input_init (LrgMotorInput *self)
{
	g_return_if_fail (self != NULL);

	memset (self, 0, sizeof *self);
	self->controls.ignition = TRUE;
	self->mode = LRG_GEARBOX_MODE_DRIVE;
}

LrgMotorInput *
lrg_motor_input_copy (const LrgMotorInput *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return (LrgMotorInput *) g_memdup2 (self, sizeof *self);
}

void
lrg_motor_input_free (LrgMotorInput *self)
{
	g_free (self);
}

gboolean
lrg_motor_input_equal (const LrgMotorInput *a,
                       const LrgMotorInput *b)
{
	guint8 of_a[LRG_MOTOR_INPUT_SIZE], of_b[LRG_MOTOR_INPUT_SIZE];

	g_return_val_if_fail (a != NULL && b != NULL, FALSE);

	lrg_motor_input_pack (a, of_a);
	lrg_motor_input_pack (b, of_b);
	return memcmp (of_a, of_b, sizeof of_a) == 0;
}

/* A share as a number of steps; no number is none. */
static gint
to_steps (gdouble value,
          gdouble low,
          gint    steps)
{
	if (!(value > low))
		value = isnan (value) ? 0.0 : low;
	return (gint) floor (MIN (value, 1.0) * steps + 0.5);
}

/* A gear that goes with where the lever stands. */
static gint
fitting_gear (LrgGearboxMode mode,
              gint           gear)
{
	if (mode == LRG_GEARBOX_MODE_REVERSE)
		return CLAMP (gear, -LRG_GEARBOX_REVERSE, 0);
	if (mode == LRG_GEARBOX_MODE_DRIVE || mode == LRG_GEARBOX_MODE_MANUAL)
		return CLAMP (gear, 0, LRG_GEARBOX_FORWARD);
	return 0;
}

static guint
pack_switches (const LrgMotorInput *self)
{
	const guint mode = MIN ((guint) self->mode, (guint) LRG_GEARBOX_MODE_MANUAL);

	return (self->controls.ignition ? 1u : 0u) | (self->controls.starter ? 2u : 0u) | (self->hazard ? 4u : 0u) | (self->horn ? 8u : 0u) |
	       MIN ((guint) self->lights, 3u) << 4 | (self->indicator < 0 ? 1u : self->indicator > 0 ? 2u : 0u) << 6 | MIN (self->wipers, 3u) << 8 | mode << 10;
}

/* FALSE: no pack_switches() makes them; what is wrong is then as if it were not set. */
static gboolean
unpack_switches (LrgMotorInput *self,
                 guint          bits)
{
	const guint side = bits >> 6 & 3u, mode = bits >> 10 & 7u;

	self->controls.ignition = (bits & 1u) != 0;
	self->controls.starter = (bits & 2u) != 0;
	self->hazard = (bits & 4u) != 0;
	self->horn = (bits & 8u) != 0;
	self->lights = (LrgCarLights) (bits >> 4 & 3u);
	self->indicator = side == 1u ? -1 : side == 2u ? 1 : 0;
	self->wipers = bits >> 8 & 3u;
	self->mode = mode <= LRG_GEARBOX_MODE_MANUAL ? (LrgGearboxMode) mode : LRG_GEARBOX_MODE_NEUTRAL;
	return side != 3u && mode <= LRG_GEARBOX_MODE_MANUAL && bits >> N_SWITCHES == 0;
}

void
lrg_motor_input_pack (const LrgMotorInput *self,
                      guint8              *out)
{
	guint   mode, switches;
	guint16 steer;

	g_return_if_fail (self != NULL);
	g_return_if_fail (out != NULL);

	switches = pack_switches (self);
	mode = switches >> 10;
	steer = (guint16) (gint16) to_steps (self->controls.steer, -1.0, 32767);
	out[0] = (guint8) to_steps (self->controls.throttle, 0.0, 255);
	out[1] = (guint8) to_steps (self->controls.brake, 0.0, 255);
	out[2] = (guint8) to_steps (self->controls.clutch, 0.0, 255);
	out[3] = (guint8) to_steps (self->controls.hand_brake, 0.0, 255);
	out[4] = (guint8) (steer & 0xffu);
	out[5] = (guint8) (steer >> 8);
	out[6] = (guint8) (gint8) fitting_gear ((LrgGearboxMode) mode, self->gear);
	out[7] = (guint8) (switches & 0xffu);
	out[8] = (guint8) (switches >> 8);
}

gboolean
lrg_motor_input_unpack (LrgMotorInput *self,
                        const guint8  *data)
{
	const gint    steer = (gint) (gint16) (guint16) (data[4] | data[5] << 8);
	const gint    gear = (gint) (gint8) data[6];
	LrgMotorInput is;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (data != NULL, FALSE);

	memset (&is, 0, sizeof is);
	if (!unpack_switches (&is, (guint) (data[7] | data[8] << 8)) || steer < -32767 || gear != fitting_gear (is.mode, gear))
		return FALSE;
	is.controls.throttle = data[0] / 255.0;
	is.controls.brake = data[1] / 255.0;
	is.controls.clutch = data[2] / 255.0;
	is.controls.hand_brake = data[3] / 255.0;
	is.controls.steer = steer / 32767.0;
	is.gear = gear;
	*self = is;
	return TRUE;
}

void
lrg_motor_input_round (LrgMotorInput *self)
{
	guint8 data[LRG_MOTOR_INPUT_SIZE];

	g_return_if_fail (self != NULL);

	lrg_motor_input_pack (self, data);
	(void) lrg_motor_input_unpack (self, data);
}

void
lrg_motor_input_to_snapshot (const LrgMotorInput *self,
                             LrgInputSnapshot    *snapshot,
                             guint                first)
{
	LrgMotorInput is;
	guint         bits, i;

	g_return_if_fail (self != NULL);
	g_return_if_fail (snapshot != NULL);
	g_return_if_fail (first <= LRG_INPUT_SNAPSHOT_MAX_ACTIONS - LRG_MOTOR_INPUT_ACTIONS);

	is = *self;
	lrg_motor_input_round (&is);
	/* buttons first: what an axis is without a value goes by its button */
	bits = pack_switches (&is) | (guint) (is.gear + LRG_GEARBOX_REVERSE) << N_SWITCHES | 1u << (N_SWITCHES + N_GEAR_BITS);
	for (i = 0; i < LRG_MOTOR_INPUT_ACTIONS; i++)
	{
		const gboolean down = i >= FIRST_SWITCH && (bits >> (i - FIRST_SWITCH) & 1u) != 0;

		lrg_input_snapshot_set_down (snapshot, first + i, down);
		lrg_input_snapshot_set_axis (snapshot, first + i, down ? 1.0f : 0.0f);
	}
	lrg_input_snapshot_set_axis (snapshot, first, (gfloat) is.controls.throttle);
	lrg_input_snapshot_set_axis (snapshot, first + 1u, (gfloat) is.controls.brake);
	lrg_input_snapshot_set_axis (snapshot, first + 2u, (gfloat) is.controls.clutch);
	lrg_input_snapshot_set_axis (snapshot, first + 3u, (gfloat) is.controls.hand_brake);
	/* 0 / 32767 has no sign, so it takes no room */
	lrg_input_snapshot_set_axis (snapshot, first + 4u, (gfloat) is.controls.steer);
}

void
lrg_motor_input_from_snapshot (LrgMotorInput          *self,
                               const LrgInputSnapshot *snapshot,
                               guint                   first)
{
	guint bits = 0, i;

	g_return_if_fail (self != NULL);
	g_return_if_fail (snapshot != NULL);
	g_return_if_fail (first <= LRG_INPUT_SNAPSHOT_MAX_ACTIONS - LRG_MOTOR_INPUT_ACTIONS);

	memset (self, 0, sizeof *self);
	self->mode = LRG_GEARBOX_MODE_NEUTRAL;
	if (!lrg_input_snapshot_get_down (snapshot, first + THERE))
		return;
	for (i = 0; i < N_SWITCHES + N_GEAR_BITS; i++)
		if (lrg_input_snapshot_get_down (snapshot, first + FIRST_SWITCH + i))
			bits |= 1u << i;
	(void) unpack_switches (self, bits & ((1u << N_SWITCHES) - 1u));
	self->gear = fitting_gear (self->mode, (gint) (bits >> N_SWITCHES) - LRG_GEARBOX_REVERSE);
	self->controls.throttle = (gdouble) lrg_input_snapshot_get_axis (snapshot, first);
	self->controls.brake = (gdouble) lrg_input_snapshot_get_axis (snapshot, first + 1u);
	self->controls.clutch = (gdouble) lrg_input_snapshot_get_axis (snapshot, first + 2u);
	self->controls.hand_brake = (gdouble) lrg_input_snapshot_get_axis (snapshot, first + 3u);
	self->controls.steer = (gdouble) lrg_input_snapshot_get_axis (snapshot, first + 4u);
	/* a float is not the double it was; the step it stands for is */
	lrg_motor_input_round (self);
}

void
lrg_motor_input_apply (const LrgMotorInput      *self,
                       LrgMotorVehicleComponent *vehicle)
{
	LrgMotorInput    is;
	LrgCarSwitches   switches;
	LrgMotorVehicle *motor;

	g_return_if_fail (self != NULL);
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (vehicle));

	is = *self;
	lrg_motor_input_round (&is);
	g_object_set (vehicle,
	              "throttle", (gfloat) is.controls.throttle,
	              "brake", (gfloat) is.controls.brake,
	              "clutch", (gfloat) is.controls.clutch,
	              "steer", (gfloat) is.controls.steer,
	              "hand-brake", (gfloat) is.controls.hand_brake,
	              "ignition", is.controls.ignition,
	              "starter", is.controls.starter,
	              "mode", is.mode,
	              NULL);
	lrg_motor_vehicle_component_get_switches (vehicle, &switches);
	switches.lights = is.lights;
	switches.indicator = is.indicator;
	switches.hazard = is.hazard;
	switches.horn = is.horn;
	switches.wipers = is.wipers;
	lrg_motor_vehicle_component_set_switches (vehicle, &switches);

	motor = is.gear != 0 ? lrg_motor_vehicle_component_get_vehicle (vehicle) : NULL;
	if (motor != NULL && lrg_motor_vehicle_get_gearbox (motor) != NULL)
	{
		LrgGearbox       *box = lrg_motor_vehicle_get_gearbox (motor);
		LrgGearboxOutput  now;

		/* it may say no, as when that would break the engine: then it is asked again */
		lrg_gearbox_read (box, &now);
		if (now.coming != is.gear)
			(void) lrg_gearbox_select_gear (box, is.gear);
	}
}

void
lrg_motor_input_take (LrgMotorInput            *self,
                      LrgMotorVehicleComponent *vehicle)
{
	LrgCarSwitches   switches;
	LrgMotorVehicle *motor;
	gfloat           throttle, brake, clutch, steer, hand_brake;
	gboolean         ignition, starter;
	LrgGearboxMode   mode;

	g_return_if_fail (self != NULL);
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (vehicle));

	g_object_get (vehicle, "throttle", &throttle, "brake", &brake, "clutch", &clutch, "steer", &steer, "hand-brake", &hand_brake,
	              "ignition", &ignition, "starter", &starter, "mode", &mode, NULL);
	lrg_motor_vehicle_component_get_switches (vehicle, &switches);
	memset (self, 0, sizeof *self);
	self->controls.throttle = (gdouble) throttle;
	self->controls.brake = (gdouble) brake;
	self->controls.clutch = (gdouble) clutch;
	self->controls.steer = (gdouble) steer;
	self->controls.hand_brake = (gdouble) hand_brake;
	self->controls.ignition = ignition;
	self->controls.starter = starter;
	self->mode = mode;
	self->lights = switches.lights;
	self->indicator = switches.indicator;
	self->hazard = switches.hazard;
	self->horn = switches.horn;
	self->wipers = switches.wipers;
	motor = lrg_motor_vehicle_component_get_vehicle (vehicle);
	if (motor != NULL && lrg_motor_vehicle_get_gearbox (motor) != NULL)
	{
		LrgGearboxOutput now;

		/* the lever may have been moved at the gearbox itself */
		self->mode = lrg_gearbox_get_mode (lrg_motor_vehicle_get_gearbox (motor));
		lrg_gearbox_read (lrg_motor_vehicle_get_gearbox (motor), &now);
		if (self->mode == LRG_GEARBOX_MODE_MANUAL || self->mode == LRG_GEARBOX_MODE_REVERSE)
			self->gear = now.coming;
	}
	lrg_motor_input_round (self);
}
