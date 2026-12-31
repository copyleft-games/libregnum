/* lrg-effort.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Powers are what a body burns, not what it does: a fifth to a quarter of that is work.
 */

#include "config.h"

#include <math.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-effort.h"
#include "lrg-footwear.h"

#define STATE_VERSION (1u)
#define FEET          (5.0)     /* kg on the back cost what one on the feet does: 4.2 to 6.3 by speed (Soule and Goldman 1969) */
#define RUNS          (2.1)     /* m/s: faster than that it costs less to run */
#define JOULES        (348.0)   /* W for a litre of oxygen a minute: 20.9 kJ a litre */
#define LASTS         (0.80)    /* of the most: critical power is 0.75 to 0.85 of it (Poole et al. 2016) */
#define RESERVE       (1100.0)  /* J for each kg beyond that: 15 to 25 kJ of work of 80 kg, by 4.5 */
#define COMES_BACK    (380.0)   /* s: the reserve comes back by that (Skiba et al. 2012 have 380 for easy rest) */
#define FOLLOWS       (35.0)    /* s that heart and lungs are behind (Whipp 1971: 30 to 45) */
#define SITS          (1.2)     /* W/kg at rest */

struct _LrgEffort
{
	GObject parent_instance;
	gdouble body;
	gdouble fitness;
	gdouble power;
	gdouble felt;           /* the same as heart and lungs know it */
	gdouble left;           /* J of the reserve */
	gdouble spent;
};

static void lrg_effort_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgEffort, lrg_effort, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_effort_stateful_init))

gdouble
lrg_effort_get_terrain (LrgFootstepGround ground,
                        gdouble           sunk)
{
	sunk = sunk > 0.0 ? MIN (sunk, 0.6) : 0.0;
	switch (ground)
	{
	case LRG_FOOTSTEP_GROUND_GRASS:
	case LRG_FOOTSTEP_GROUND_SOIL:
		return 1.1;
	/* between a dirt road and light brush: guesses */
	case LRG_FOOTSTEP_GROUND_LEAVES:
	case LRG_FOOTSTEP_GROUND_GRAVEL:
		return 1.2;
	case LRG_FOOTSTEP_GROUND_MUD:
		return 1.8;
	case LRG_FOOTSTEP_GROUND_SAND:
		return 2.1;
	case LRG_FOOTSTEP_GROUND_SNOW:
		return 1.3 + 8.2 * sunk;
	default:
		return 1.0;
	}
}

static gdouble
walk (gdouble body,
      gdouble load,
      gdouble speed,
      gdouble slope,
      gdouble terrain)
{
	const gdouble all = body + load;
	const gdouble percent = 100.0 * slope;
	gdouble       power = 1.5 * body + 2.0 * all * lrg_det_square (load / body) + terrain * all * 1.5 * speed * speed;

	if (slope >= 0.0)
		return power + terrain * all * 0.35 * speed * percent;
	/* going down saves until 10 % or so, and then costs again; who stands saves nothing */
	power += terrain * all * 0.35 * speed * percent;
	power -= MIN (speed / 0.5, 1.0) * terrain * (percent * all * speed / 3.5 - all * lrg_det_square (percent + 6.0) / body + (25.0 - speed * speed));
	return MAX (power, 1.5 * body);
}

static gdouble
run (gdouble body,
     gdouble load,
     gdouble speed,
     gdouble slope,
     gdouble terrain)
{
	const gdouble i = slope;

	/* J/kg/m, measured between 0.45 down and 0.45 up */
	return 1.5 * body + (body + load) * terrain * speed * ((((155.4 * i - 30.4) * i - 43.3) * i + 46.3) * i * i + 19.5 * i + 3.6);
}

gdouble
lrg_effort_get_power (gdouble body,
                      gdouble load,
                      gdouble shoes,
                      gdouble speed,
                      gdouble slope,
                      gdouble terrain)
{
	gdouble slow;

	g_return_val_if_fail (body > 0.0 && isfinite (body), 0.0);

	load = (load > 0.0 ? load : 0.0) + FEET * (shoes > 0.0 ? shoes : 0.0);
	load = MIN (load, 5.0 * body);
	speed = speed > 0.0 ? MIN (speed, 12.0) : 0.0;
	slope = isfinite (slope) ? CLAMP (slope, -0.45, 0.45) : 0.0;
	terrain = terrain >= 1.0 ? MIN (terrain, 10.0) : 1.0;
	slow = walk (body, load, speed, slope, terrain);
	if (speed <= RUNS)
		return slow;
	/* over a tenth of a metre a second one goes over into the other */
	return slow + (run (body, load, speed, slope, terrain) - slow) * MIN ((speed - RUNS) / 0.1, 1.0);
}

static gdouble
get_most (const LrgEffort *self)
{
	return self->fitness * self->body * 1e-3 * JOULES;
}

void
lrg_effort_step (LrgEffort *self,
                 gdouble    power,
                 gdouble    seconds)
{
	const gdouble whole = LRG_IS_EFFORT (self) ? RESERVE * self->body : 0.0;
	gdouble       lasting;

	g_return_if_fail (LRG_IS_EFFORT (self));
	if (!(seconds > 0.0) || !isfinite (seconds) || !isfinite (power))
		return;
	seconds = MIN (seconds, 3600.0);
	power = MAX (power, SITS * self->body);
	lasting = LASTS * get_most (self);
	self->power = power;
	self->felt += (power - self->felt) * -lrg_det_expm1 (-seconds / FOLLOWS);
	self->spent += power * seconds;
	if (power > lasting)
		self->left = MAX (self->left - (power - lasting) * seconds, 0.0);
	else
		/* the more so the easier it goes */
		self->left += (whole - self->left) * -lrg_det_expm1 (-seconds / COMES_BACK * (lasting - power) / (lasting - SITS * self->body));
}

gdouble
lrg_effort_get_speed (LrgEffort *self,
                      gdouble    wanted,
                      gdouble    load,
                      gdouble    shoes,
                      gdouble    slope,
                      gdouble    terrain)
{
	gdouble share;
	gdouble can;
	gdouble low = 0.0;
	gdouble high;
	guint   i;

	g_return_val_if_fail (LRG_IS_EFFORT (self), 0.0);
	if (!(wanted > 0.0))
		return 0.0;
	high = MIN (wanted, 12.0);
	/* the last tenth of the reserve is not given gladly */
	share = CLAMP (self->left / (0.1 * RESERVE * self->body), 0.0, 1.0);
	can = get_most (self) * (LASTS + (1.0 - LASTS) * share);
	/* for some minutes there is more than oxygen gives, and for a sprint twice that */
	can *= 1.0 + share * (0.2 + 1.6 * CLAMP (self->left / (RESERVE * self->body) - 0.5, 0.0, 0.5));
	if (lrg_effort_get_power (self->body, load, shoes, high, slope, terrain) <= can)
		return high;
	for (i = 0; i < 24u; i++)
	{
		const gdouble middle = 0.5 * (low + high);

		if (lrg_effort_get_power (self->body, load, shoes, middle, slope, terrain) <= can)
			low = middle;
		else
			high = middle;
	}
	/* however steep it is, one gets on */
	return MAX (low, MIN (0.15, wanted));
}

void
lrg_effort_read (LrgEffort        *self,
                 LrgEffortReading *out)
{
	gdouble oxygen;
	gdouble share;

	g_return_if_fail (LRG_IS_EFFORT (self));
	g_return_if_fail (out != NULL);

	out->power = self->power;
	out->most = get_most (self);
	out->lasting = LASTS * out->most;
	out->reserve = self->left / (RESERVE * self->body);
	out->spent = self->spent;
	/* 22 litres of air for one of oxygen, and more once the reserve is used */
	oxygen = MIN (self->felt, 1.05 * out->most) / JOULES;
	share = CLAMP (self->felt / out->most, 0.0, 1.0);
	out->breath = oxygen * (22.0 + 12.0 * lrg_det_square (MAX (share - 0.6, 0.0) / 0.4) + 6.0 * (1.0 - out->reserve));
	/* first deeper, then faster */
	out->breaths = 12.0 + 38.0 * lrg_det_pow (share, 1.6);
	out->pulse = 65.0 + 125.0 * share;
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_effort_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "effort";
}

static void
lrg_effort_save_state (LrgSimStateful *stateful,
                       LrgStateBuffer *buffer)
{
	LrgEffort *self = LRG_EFFORT (stateful);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_double (buffer, self->body);
	lrg_state_buffer_write_double (buffer, self->fitness);
	lrg_state_buffer_write_double (buffer, self->power);
	lrg_state_buffer_write_double (buffer, self->felt);
	lrg_state_buffer_write_double (buffer, self->left);
	lrg_state_buffer_write_double (buffer, self->spent);
}

static gboolean
lrg_effort_load_state (LrgSimStateful  *stateful,
                       LrgStateBuffer  *buffer,
                       GError         **error)
{
	LrgEffort    *self = LRG_EFFORT (stateful);
	const guint32 version = lrg_state_buffer_read_uint32 (buffer);
	gdouble       is[6];
	gboolean      good = version == STATE_VERSION;
	guint         i;

	for (i = 0; i < 6u; i++)
	{
		is[i] = lrg_state_buffer_read_double (buffer);
		good = good && isfinite (is[i]) && is[i] >= 0.0;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!good || !(is[0] > 0.0) || !(is[1] > 0.0) || is[4] > RESERVE * is[0] * 1.000001)
	{
		g_set_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_FILE, "this is no state of an effort");
		return FALSE;
	}
	self->body = is[0];
	self->fitness = is[1];
	self->power = is[2];
	self->felt = is[3];
	self->left = is[4];
	self->spent = is[5];
	return TRUE;
}

static void
lrg_effort_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_effort_get_state_id;
	iface->save_state = lrg_effort_save_state;
	iface->load_state = lrg_effort_load_state;
}

static void
lrg_effort_class_init (LrgEffortClass *klass)
{
	(void) klass;
}

static void
lrg_effort_init (LrgEffort *self)
{
	self->body = 75.0;
	self->fitness = 45.0;
}

LrgEffort *
lrg_effort_new (gdouble body,
                gdouble fitness)
{
	LrgEffort *self;

	g_return_val_if_fail (body > 0.0 && isfinite (body), NULL);

	self = g_object_new (LRG_TYPE_EFFORT, NULL);
	self->body = body;
	self->fitness = isfinite (fitness) ? CLAMP (fitness, 15.0, 95.0) : 45.0;
	self->power = self->felt = SITS * body;
	self->left = RESERVE * body;
	return self;
}
