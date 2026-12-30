/* lrg-drive-aids.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * They are told the true speed over ground.  A real car guesses it from its wheels; what
 * goes wrong with that guess is not here.  Rates and limits below are guesses that work
 * with the tires of LrgTire, unless something else is said.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-drive-aids.h"
#include "lrg-vehicle-setup-private.h"
#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"

#define STATE_VERSION 1u
#define GRAVITY 9.80665

/* a wheel that is slower than that may lock: the car stands in a hand's breadth */
#define LOCKS_BELOW 1.5
/* shares of the brake per second: valves open faster than a pump fills */
#define LETS_GO 25.0
#define TAKES_UP 8.0
/* m/s that a tread may be faster than the ground beside its share */
#define SPINS_FREE 0.6
/* m/s: slower, a car is not turned by single brakes */
#define STEADY_FROM 5.0
/* rad/s and rad that are left to the driver */
#define TURNS_FREE 0.08
#define SLIDES_FREE 0.10
/* rad that front tires can use; the peak of a road tire is at 0.10 to 0.17 */
#define USEFUL 0.15

struct _LrgDriveAids
{
	GObject          parent_instance;
	LrgDriveAidsSpec spec;
	gdouble          share[LRG_DRIVE_AIDS_WHEELS];
	gdouble          cut;
};

static void lrg_drive_aids_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDriveAids, lrg_drive_aids, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_drive_aids_stateful_init))

G_DEFINE_QUARK (lrg-drive-aids-error-quark, lrg_drive_aids_error)

static void
lrg_drive_aids_class_init (LrgDriveAidsClass *klass)
{
}

static void
lrg_drive_aids_init (LrgDriveAids *self)
{
	lrg_drive_aids_spec_init (&self->spec, FALSE);
	lrg_drive_aids_reset (self);
}

void
lrg_drive_aids_spec_init (LrgDriveAidsSpec *spec,
                          gboolean          on)
{
	g_return_if_fail (spec != NULL);

	memset (spec, 0, sizeof *spec);
	spec->anti_lock = spec->traction = spec->stability = spec->launch = on != FALSE;
	spec->steer_help = on ? 0.6 : 0.0;
	spec->brake_slip = 0.12;
	spec->drive_slip = 0.10;
	spec->strength = 1.5;
	spec->steady_speed = 25.0;
	spec->launch_rpm = 3500.0;
}

static gboolean
is_between (gdouble value,
            gdouble least,
            gdouble most)
{
	return value >= least && value <= most;
}

static const gchar *
find_wrong (const LrgDriveAidsSpec *spec)
{
	if (!is_between (spec->steer_help, 0.0, 1.0))
		return "steer_help is from 0 to 1";
	if (!is_between (spec->brake_slip, 0.03, 0.5))
		return "brake_slip is from 0.03 to 0.5";
	if (!is_between (spec->drive_slip, 0.03, 1.0))
		return "drive_slip is from 0.03 to 1";
	if (!is_between (spec->strength, 0.0, 100.0))
		return "strength is from 0 to 100";
	if (!is_between (spec->steady_speed, 5.0, 200.0))
		return "steady_speed is from 5 to 200 m/s";
	if (!is_between (spec->launch_rpm, 500.0, 20000.0))
		return "launch_rpm is from 500 to 20000";
	return NULL;
}

gboolean
lrg_drive_aids_spec_check (const LrgDriveAidsSpec  *spec,
                           GError                 **error)
{
	const gchar *wrong;

	g_return_val_if_fail (spec != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	wrong = find_wrong (spec);
	if (wrong == NULL)
		return TRUE;
	g_set_error (error, LRG_DRIVE_AIDS_ERROR, LRG_DRIVE_AIDS_ERROR_VALUE, "Aids cannot be like that: %s", wrong);
	return FALSE;
}

LrgDriveAids *
lrg_drive_aids_new (void)
{
	return g_object_new (LRG_TYPE_DRIVE_AIDS, NULL);
}

gboolean
lrg_drive_aids_set_spec (LrgDriveAids            *self,
                         const LrgDriveAidsSpec  *spec,
                         GError                 **error)
{
	guint i;

	g_return_val_if_fail (LRG_IS_DRIVE_AIDS (self), FALSE);
	g_return_val_if_fail (spec != NULL, FALSE);

	if (!lrg_drive_aids_spec_check (spec, error))
		return FALSE;
	self->spec = *spec;
	if (!spec->anti_lock)
		for (i = 0; i < LRG_DRIVE_AIDS_WHEELS; i++)
			self->share[i] = 1.0;
	if (!spec->traction)
		self->cut = 0.0;
	return TRUE;
}

void
lrg_drive_aids_get_spec (LrgDriveAids     *self,
                         LrgDriveAidsSpec *spec)
{
	g_return_if_fail (LRG_IS_DRIVE_AIDS (self));
	g_return_if_fail (spec != NULL);

	*spec = self->spec;
}

void
lrg_drive_aids_reset (LrgDriveAids *self)
{
	guint i;

	g_return_if_fail (LRG_IS_DRIVE_AIDS (self));

	for (i = 0; i < LRG_DRIVE_AIDS_WHEELS; i++)
		self->share[i] = 1.0;
	self->cut = 0.0;
}

/* Where to steer: no further than front tires can use, and into a slide. */
static gdouble
help_to_steer (LrgDriveAids            *self,
               const LrgDriveAidsInput *input)
{
	const gdouble help = self->spec.steer_help;
	gdouble       wants = input->steer * input->most_steer, goes, slides, useful;

	if (help <= 0.0 || input->most_steer <= 0.0 || input->speed < STEADY_FROM)
		return input->steer;

	/* the bend at 1 g, and the angle at which the tires pull most; seen from where the
	 * car goes, not from where it points */
	goes = lrg_det_atan2 (input->aside, input->speed);
	useful = USEFUL + input->wheelbase * GRAVITY / (input->speed * input->speed);
	if (fabs (wants) > useful)
		wants += help * (copysign (useful, wants) - wants);
	slides = fabs (goes) - 0.5 * SLIDES_FREE;
	if (slides > 0.0)
		wants += help * copysign (slides, goes);
	return CLAMP (wants / input->most_steer, -1.0, 1.0);
}

/* Lets go of each wheel that slips more than it should, and takes hold again. */
static void
keep_from_locking (LrgDriveAids            *self,
                   const LrgDriveAidsInput *input,
                   gdouble                  seconds,
                   LrgDriveAidsOutput      *output)
{
	const gdouble most = self->spec.brake_slip;
	guint         i;

	for (i = 0; i < input->n_wheels; i++)
	{
		const LrgDriveAidsWheel *wheel = &input->wheels[i];
		const gdouble            fast = fabs (wheel->over_ground);
		gdouble                  slip;

		if (input->brake + output->more[i] <= 0.0 || fast < LOCKS_BELOW || !wheel->on_ground)
		{
			self->share[i] = 1.0;
			continue;
		}
		slip = 1.0 - wheel->rolls * (wheel->over_ground > 0.0 ? 1.0 : -1.0) / fast;
		if (slip > most)
			self->share[i] -= LETS_GO * seconds * MIN ((slip - most) / most, 1.0);
		else
			self->share[i] += TAKES_UP * seconds * (most - slip) / most;
		self->share[i] = CLAMP (self->share[i], 0.0, 1.0);
		output->share[i] = self->share[i];
		output->anti_lock = output->anti_lock || self->share[i] < 0.98;
	}
}

/* One wheel that spins is braked, and the other one gets the torque; when both do, the
 * engine gives less. */
static void
keep_from_spinning (LrgDriveAids            *self,
                    const LrgDriveAidsInput *input,
                    gdouble                  seconds,
                    LrgDriveAidsOutput      *output)
{
	gdouble worst = -G_MAXDOUBLE;
	guint   i, k;

	for (i = 0; i + 1 < input->n_wheels; i += 2)
	{
		gdouble over[2];

		if (!input->wheels[i].driven)
			continue;
		for (k = 0; k < 2; k++)
		{
			const LrgDriveAidsWheel *wheel = &input->wheels[i + k];
			const gdouble            way = wheel->rolls >= 0.0 ? 1.0 : -1.0;

			over[k] = fabs (wheel->rolls) - MAX (way * wheel->over_ground, 0.0) * (1.0 + self->spec.drive_slip) - SPINS_FREE;
		}
		worst = MAX (worst, MIN (over[0], over[1]));
		for (k = 0; k < 2; k++)
			if (over[k] > 0.0 && over[k] > over[1 - k] && input->throttle > 0.0)
			{
				output->more[i + k] = MAX (output->more[i + k], MIN (0.12 * (over[k] - MAX (over[1 - k], 0.0)), 0.4));
				output->traction = TRUE;
			}
	}
	if (worst > 0.0 && input->throttle > 0.0)
		self->cut += seconds * 6.0 * MIN (worst, 1.0);
	else
		self->cut -= seconds * 1.5;
	/* a little is left, or an engine would stall under a clutch that is closed */
	self->cut = CLAMP (self->cut, 0.0, 0.95);
	output->cut = MAX (output->cut, self->cut);
	output->traction = output->traction || self->cut > 0.02;
}

/* What a car should turn by its wheels and speed, against what it does. */
static void
keep_steady (LrgDriveAids            *self,
             const LrgDriveAidsInput *input,
             LrgDriveAidsOutput      *output)
{
	const gdouble speed = input->speed;
	const gdouble faster = speed / self->spec.steady_speed;
	gdouble       should, most, wrong, slides, amount;
	gboolean      too_much;
	guint         wheel;

	if (speed < STEADY_FROM || input->n_wheels < 4)
		return;
	should = speed * lrg_det_tan (CLAMP (input->steer * input->most_steer, -1.2, 1.2)) / (MAX (input->wheelbase, 0.1) * (1.0 + faster * faster));
	/* no more than the ground gives, as far as that has been seen */
	most = (MAX (fabs (input->pull), 2.0) + 1.5) / speed;
	should = CLAMP (should, -most, most);
	wrong = input->turns - should;
	too_much = fabs (input->turns) > fabs (should) || input->turns * should < 0.0;
	wrong -= CLAMP (wrong, -TURNS_FREE, TURNS_FREE);
	/* and it does not go too far to the side of where it points */
	slides = lrg_det_atan2 (input->aside, speed);
	slides -= CLAMP (slides, -SLIDES_FREE, SLIDES_FREE);
	if (slides != 0.0)
	{
		wrong -= 2.0 * slides;
		too_much = TRUE;
	}
	amount = MIN (self->spec.strength * fabs (wrong), 1.0);
	if (amount <= 0.0)
		return;
	/* a brake on the left turns it to the left: in front when it turns too much, else at
	 * the back */
	wheel = (too_much ? 0 : input->n_wheels - 2) + (wrong > 0.0 ? 0 : 1);
	output->more[wheel] = MAX (output->more[wheel], amount);
	output->cut = MAX (output->cut, 0.7 * amount);
	output->stability = TRUE;
}

void
lrg_drive_aids_step (LrgDriveAids            *self,
                     const LrgDriveAidsInput *input,
                     gdouble                  seconds,
                     LrgDriveAidsOutput      *output)
{
	guint i;

	g_return_if_fail (LRG_IS_DRIVE_AIDS (self));
	g_return_if_fail (input != NULL && output != NULL);
	g_return_if_fail (input->n_wheels <= LRG_DRIVE_AIDS_WHEELS && input->n_wheels % 2 == 0);
	g_return_if_fail (seconds > 0.0);

	memset (output, 0, sizeof *output);
	for (i = 0; i < LRG_DRIVE_AIDS_WHEELS; i++)
		output->share[i] = 1.0;
	output->steer = help_to_steer (self, input);
	if (self->spec.stability)
		keep_steady (self, input, output);
	if (self->spec.traction)
		keep_from_spinning (self, input, seconds, output);
	if (self->spec.launch && input->throttle > 0.9 && input->brake > 0.3 && fabs (input->speed) < 1.0)
	{
		/* the engine is held by its spark, a third of a thousand turns wide */
		output->cut = MAX (output->cut, CLAMP ((input->rpm - self->spec.launch_rpm) / 300.0, 0.0, 1.0));
		output->launch = TRUE;
	}
	/* last: it also keeps from locking what the others brake */
	if (self->spec.anti_lock)
		keep_from_locking (self, input, seconds, output);
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_drive_aids_get_state_id (LrgSimStateful *stateful)
{
	return "drive-aids";
}

#define NUMBERS 6

static void
list_numbers (LrgDriveAidsSpec *spec,
              gdouble         **out)
{
	out[0] = &spec->steer_help;
	out[1] = &spec->brake_slip;
	out[2] = &spec->drive_slip;
	out[3] = &spec->strength;
	out[4] = &spec->steady_speed;
	out[5] = &spec->launch_rpm;
}

static void
lrg_drive_aids_save_state (LrgSimStateful *stateful,
                           LrgStateBuffer *buffer)
{
	LrgDriveAids *self = LRG_DRIVE_AIDS (stateful);
	gdouble      *numbers[NUMBERS];
	guint         i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, (guint8) ((self->spec.anti_lock ? 1 : 0) | (self->spec.traction ? 2 : 0) |
	                                                (self->spec.stability ? 4 : 0) | (self->spec.launch ? 8 : 0)));
	list_numbers (&self->spec, numbers);
	for (i = 0; i < NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	lrg_state_buffer_write_double (buffer, self->cut);
	for (i = 0; i < LRG_DRIVE_AIDS_WHEELS; i++)
		lrg_state_buffer_write_double (buffer, self->share[i]);
}

static gboolean
lrg_drive_aids_load_state (LrgSimStateful  *stateful,
                           LrgStateBuffer  *buffer,
                           GError         **error)
{
	LrgDriveAids    *self = LRG_DRIVE_AIDS (stateful);
	const guint32    version = lrg_state_buffer_read_uint32 (buffer);
	const guint8     bits = lrg_state_buffer_read_uint8 (buffer);
	LrgDriveAidsSpec spec;
	gdouble         *numbers[NUMBERS];
	gdouble          share[LRG_DRIVE_AIDS_WHEELS], cut;
	gboolean         sane;
	guint            i;

	memset (&spec, 0, sizeof spec);
	spec.anti_lock = (bits & 1) != 0;
	spec.traction = (bits & 2) != 0;
	spec.stability = (bits & 4) != 0;
	spec.launch = (bits & 8) != 0;
	list_numbers (&spec, numbers);
	for (i = 0; i < NUMBERS; i++)
		*numbers[i] = lrg_state_buffer_read_double (buffer);
	cut = lrg_state_buffer_read_double (buffer);
	sane = version == STATE_VERSION && bits < 16 && find_wrong (&spec) == NULL && is_between (cut, 0.0, 1.0);
	for (i = 0; i < LRG_DRIVE_AIDS_WHEELS; i++)
	{
		share[i] = lrg_state_buffer_read_double (buffer);
		sane = sane && is_between (share[i], 0.0, 1.0);
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!sane)
	{
		g_set_error (error, LRG_DRIVE_AIDS_ERROR, LRG_DRIVE_AIDS_ERROR_STATE, "The state of drive aids is damaged, or of version %u and not %u",
		             version, STATE_VERSION);
		return FALSE;
	}
	self->spec = spec;
	self->cut = cut;
	memcpy (self->share, share, sizeof share);
	return TRUE;
}

static void
lrg_drive_aids_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_drive_aids_get_state_id;
	iface->save_state = lrg_drive_aids_save_state;
	iface->load_state = lrg_drive_aids_load_state;
}

/* ==========================================================================
 * Another setup
 * ========================================================================== */

/* What is switched off now lets go. */
void
_lrg_drive_aids_take_over (LrgDriveAids *self,
                           LrgDriveAids *was)
{
	guint i;

	self->cut = self->spec.traction ? was->cut : 0.0;
	for (i = 0; i < LRG_DRIVE_AIDS_WHEELS; i++)
		self->share[i] = self->spec.anti_lock ? was->share[i] : 1.0;
}
