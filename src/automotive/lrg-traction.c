/* lrg-traction.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A motor behind an inverter gives what is asked up to its most torque, and from the
 * speed on where that is its most power, that power.  What it loses goes by torque
 * squared (winding), speed (iron) and speed cubed (wind), after Larminie and Lowry,
 * "Electric Vehicle Technology Explained", whose numbers for a motor of 100 kW are
 * taken and scaled.  The battery is a source behind a resistance.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-traction.h"

#define RPM        (2.0 * G_PI / 60.0)
#define MOST_SPEED 1e6      /* rad/s, that of an LrgDriveTrain */
#define TAPER      0.05     /* of its most speed: over that much its torque goes to 0 */
#define FADES      0.03     /* of its most speed: slower than that it brakes less; a guess */
#define LAST       0.03     /* of the charge: from there on it gets weaker; a guess */
#define FULL       0.02     /* of the charge: so near to full it takes less; a guess */

/* the motor of the book: W, N m, rad/s */
#define BOOK_POWER  100e3
#define BOOK_TORQUE 250.0
#define BOOK_SPEED  (BOOK_POWER / BOOK_TORQUE)

G_DEFINE_QUARK (lrg-traction-error-quark, lrg_traction_error)

gboolean
lrg_traction_spec_init (LrgTractionSpec  *spec,
                        gdouble           torque,
                        gdouble           power,
                        gdouble           limit_rpm,
                        gdouble           energy,
                        GError          **error)
{
	gdouble size, speed;

	g_return_val_if_fail (spec != NULL, FALSE);

	memset (spec, 0, sizeof *spec);
	spec->peak_torque = torque;
	spec->peak_power = power;
	spec->limit_rpm = limit_rpm;
	spec->energy = energy;
	/* so that at the same share of its torque and speed it loses the same share */
	size = power / BOOK_POWER;
	speed = torque > 0.0 ? power / torque / BOOK_SPEED : 0.0;
	if (torque > 0.0 && speed > 0.0)
	{
		spec->loss_torque = 0.3 * size / (torque / BOOK_TORQUE) / (torque / BOOK_TORQUE);
		spec->loss_speed = 0.01 * size / speed;
		spec->loss_wind = 5e-6 * size / (speed * speed * speed);
		spec->loss_still = 600.0 * size;
	}
	spec->inertia = 2e-4 * torque;          /* a guess: 0.06 kg m2 for 300 N m */
	spec->coast = 0.15;
	spec->recover = 0.8;
	spec->volts = 370.0;
	spec->charge_power = 0.6 * power;
	/* 0.1 ohm for 60 kWh, or so little that its most power costs 7 %; both guesses */
	if (energy > 0.0 && power > 0.0)
		spec->ohms = MIN (0.1 * 60.0 / energy, spec->volts * spec->volts / (16.0 * power));
	return lrg_traction_spec_check (spec, error);
}

gboolean
lrg_traction_spec_check (const LrgTractionSpec  *spec,
                         GError                **error)
{
	const gchar *wrong = NULL;

	g_return_val_if_fail (spec != NULL, FALSE);

	/* each asked so that what is no number fails too */
	if (!(spec->peak_torque > 0.0 && spec->peak_torque <= 1e6))
		wrong = "peak_torque";
	else if (!(spec->peak_power > 0.0 && spec->peak_power <= 1e8))
		wrong = "peak_power";
	else if (!(spec->limit_rpm >= 10.0 && spec->limit_rpm <= 1e6) || spec->peak_power / spec->peak_torque >= spec->limit_rpm * RPM)
		wrong = "limit_rpm";
	else if (!(spec->inertia > 0.0 && spec->inertia <= 1e4))
		wrong = "inertia";
	else if (!(spec->loss_torque >= 0.0 && spec->loss_torque <= 1e6))
		wrong = "loss_torque";
	else if (!(spec->loss_speed >= 0.0 && spec->loss_speed <= 1e6))
		wrong = "loss_speed";
	else if (!(spec->loss_wind >= 0.0 && spec->loss_wind <= 1e6))
		wrong = "loss_wind";
	else if (!(spec->loss_still >= 0.0 && spec->loss_still <= 1e6))
		wrong = "loss_still";
	else if (!(spec->coast >= 0.0 && spec->coast <= 1.0))
		wrong = "coast";
	else if (!(spec->recover >= 0.0 && spec->recover <= 1.0))
		wrong = "recover";
	else if (!(spec->energy > 0.0 && spec->energy <= 1e5))
		wrong = "energy";
	else if (!(spec->volts >= 1.0 && spec->volts <= 1e5))
		wrong = "volts";
	else if (!(spec->ohms >= 0.0 && spec->ohms <= 1e3))
		wrong = "ohms";
	else if (!(spec->charge_power >= 0.0 && spec->charge_power <= 1e8))
		wrong = "charge_power";
	if (wrong == NULL)
		return TRUE;
	g_set_error (error, LRG_TRACTION_ERROR, LRG_TRACTION_ERROR_VALUE, "There is no electric drive with such a \"%s\"", wrong);
	return FALSE;
}

/* What it has at rad/s, and how that changes with them. */
static gdouble
find_most (const LrgTractionSpec *spec,
           gdouble                speed,
           gdouble               *slope)
{
	const gdouble limit = spec->limit_rpm * RPM;
	const gdouble rest = (limit - speed) / (TAPER * limit);
	gdouble       most = spec->peak_torque, falls = 0.0;

	if (most * speed > spec->peak_power)
	{
		most = spec->peak_power / speed;
		falls = -most / speed;
	}
	if (rest <= 0.0)
	{
		falls = 0.0;
		most = 0.0;
	}
	else if (rest < 1.0)
	{
		falls = falls * rest - most / (TAPER * limit);
		most *= rest;
	}
	if (slope != NULL)
		*slope = falls;
	return most;
}

gdouble
lrg_traction_spec_get_torque (const LrgTractionSpec *spec,
                              gdouble                rpm)
{
	g_return_val_if_fail (spec != NULL, 0.0);

	return find_most (spec, fabs (rpm) * RPM, NULL);
}

void
lrg_traction_spec_work (const LrgTractionSpec  *spec,
                        const LrgTractionInput *input,
                        LrgTractionOutput      *out)
{
	const gdouble way = input != NULL && !input->ahead ? -1.0 : 1.0;
	gdouble       fast, most, slope, idles, push, brakes, volts, watts;

	g_return_if_fail (spec != NULL);
	g_return_if_fail (input != NULL);
	g_return_if_fail (out != NULL);

	memset (out, 0, sizeof *out);
	out->speed = input->speed;
	if (!input->on)
		return;
	fast = fabs (input->speed);
	most = find_most (spec, fast, &slope);
	volts = spec->volts * (0.9 + 0.2 * CLAMP (input->charge, 0.0, 1.0));
	idles = spec->loss_speed * fast + spec->loss_wind * fast * fast * fast + spec->loss_still;

	/* pushing: no more than the battery has */
	push = CLAMP (input->throttle, 0.0, 1.0) * most * CLAMP (input->charge / LAST, 0.0, 1.0);
	slope *= most > 0.0 ? push / most : 0.0;
	if (push > 0.0 && spec->ohms > 0.0)
	{
		const gdouble has = 0.95 * volts * volts / (4.0 * spec->ohms) - spec->loss_torque * push * push - idles;

		if (push * fast > has)
		{
			push = MAX (has, 0.0) / fast;
			slope = -push / fast;
		}
	}
	/* one that still turns the other way is braked by it, and does not weaken on the way */
	if (input->speed * way < 0.0)
		slope = 0.0;

	/* braking: less when it is slow, and no more than the battery takes */
	brakes = MAX (input->brake, 0.0) + spec->coast * most * CLAMP (1.0 - input->throttle / 0.05, 0.0, 1.0);
	brakes = MIN (brakes, most) * MIN (fast / (FADES * spec->limit_rpm * RPM), 1.0) * CLAMP ((1.0 - input->charge) / FULL, 0.0, 1.0);
	if (brakes * fast > spec->charge_power)
		brakes = spec->charge_power / fast;

	out->drive = way * push;
	out->slope = slope;
	out->friction = brakes;
	out->torque = out->drive - (input->speed > 0.0 ? brakes : input->speed < 0.0 ? -brakes : 0.0);
	out->power = out->torque * input->speed;

	/* the amps that give what is needed behind the resistance of the battery */
	watts = out->power + idles + spec->loss_torque * out->torque * out->torque;
	if (spec->ohms > 0.0)
		watts = volts * (volts - sqrt (MAX (volts * volts - 4.0 * spec->ohms * watts, 0.0))) / (2.0 * spec->ohms);
	out->battery_power = watts;
	out->heat = watts - out->power;
}

gdouble
lrg_traction_spec_use (const LrgTractionSpec *spec,
                       gdouble                charge,
                       gdouble                watts,
                       gdouble                seconds)
{
	g_return_val_if_fail (spec != NULL, charge);

	return CLAMP (charge - watts * seconds / (spec->energy * 3.6e6), 0.0, 1.0);
}

gboolean
lrg_traction_output_feed (const LrgTractionOutput *output,
                          LrgDriveTrain           *train,
                          guint                    rotor)
{
	LrgDriveShaft shaft;
	gdouble       stands;

	g_return_val_if_fail (output != NULL, FALSE);
	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (train), FALSE);

	if (!lrg_drive_train_get_shaft (train, rotor, &shaft))
		return FALSE;
	/* a line by its value at standstill and the speed where it is 0, as for an engine */
	stands = output->drive - output->slope * output->speed;
	shaft.drive = output->drive;
	shaft.drive_speed = 0.0;
	if (output->slope < 0.0 && fabs (stands) >= -1e-3 * output->slope && fabs (stands) <= -MOST_SPEED * output->slope)
	{
		shaft.drive = stands;
		shaft.drive_speed = fabs (stands) / -output->slope;
	}
	shaft.friction += output->friction;
	return lrg_drive_train_set_shaft (train, rotor, &shaft);
}
