/* lrg-combustion.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What burns pushes the crank, and friction and pumping resist it: the curve that is
 * printed of an engine is what is left with the pedal down.  So the torque that burns is
 * known at any speed, a pedal asks for a share of it, and with none of it the engine
 * brakes by what resists.
 *
 * What it burns goes by a line (Willans): so much for each joule that pushes the crank,
 * and so much for keeping it warm.  The two are found from two numbers that are measured
 * of engines: the best consumption and that at idle.  All else follows: at little load
 * friction eats most of it, and the consumption by kWh rises.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-combustion.h"
#include "lrg-vehicle-setup-private.h"

#define STATE_VERSION 1
#define RPM           (2.0 * G_PI / 60.0)
#define MOST_SPEED    1e6     /* rad/s, that of an LrgDriveTrain */
#define MOST_STEP     0.1     /* s: a longer one counts as that for what follows slowly */
#define N_FACTORS     4

/* of its idling: all guesses that hold the band which the tests say */
#define IDLE_GAIN_PETROL 1.2  /* share of its torque for a speed that is wrong by all of it */
#define IDLE_GAIN_DIESEL 3.0
#define IDLE_MOST_PETROL 0.5  /* no more than that by itself */
#define IDLE_AGAIN       1.5  /* 1/s: how fast it makes up for what is still wrong */
#define STALL            0.5  /* of the idle speed: below that it dies */
#define PUSHED           0.6  /* of the idle speed: from there it catches without a starter */
#define FIRST_BIT        0.05 /* of its way a pedal needs to make up for friction */
#define CATCH_RPM        120.0
#define CATCH_TIME       0.4  /* s above that until it catches */
#define COME_UP          1.5  /* s it has to come to where it does not stall */
#define COLD_FRICTION    1.5  /* so much more of it with no strength left by the cold */
/* W for each l that a petrol engine burns only to keep warm: that of the engine which
 * the EPA measured, by its idling */
#define WARMTH           700.0

typedef struct
{
	/* all that is known beforehand, in rad/s */
	gdouble idle;
	gdouble limit;
	gdouble best;
	gdouble by_pressure;  /* N m for each kPa of mean pressure */
	gdouble idle_share;   /* how much of all it could burn it idles with */
	gdouble best_share;
	gdouble burn;         /* J of fuel for each J that pushes */
	gdouble warm;         /* W of fuel more, whatever it does */
} Known;

typedef struct
{
	gdouble air;          /* the pedal as the air follows it, 0 to 1 */
	gdouble boost;        /* kPa */
	gdouble idling;       /* what the idling makes up for */
	gdouble catching;     /* s that it has been turned fast enough */
	gdouble coming;       /* s that it has been coming up; less than 0: it is up */
	gdouble used;         /* kg */
	gdouble cranking;
	gdouble cut;
	gdouble strength[N_FACTORS];
	gboolean running;
	gboolean limited;
	gboolean ignition;
	gboolean fuel;
} Now;

struct _LrgCombustion
{
	GObject             parent_instance;

	LrgCombustionSpec   spec;
	Known               known;
	Now                 now;
	LrgCombustionOutput last;
};

static void lrg_combustion_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCombustion, lrg_combustion, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_combustion_stateful_init))

G_DEFINE_QUARK (lrg-combustion-error-quark, lrg_combustion_error)

GType
lrg_combustion_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_COMBUSTION_KIND_PETROL, "LRG_COMBUSTION_KIND_PETROL", "petrol" },
			{ LRG_COMBUSTION_KIND_DIESEL, "LRG_COMBUSTION_KIND_DIESEL", "diesel" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCombustionKind", values));
	}
	return type;
}

GType
lrg_combustion_factor_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_COMBUSTION_FACTOR_WEAR, "LRG_COMBUSTION_FACTOR_WEAR", "wear" },
			{ LRG_COMBUSTION_FACTOR_HEAT, "LRG_COMBUSTION_FACTOR_HEAT", "heat" },
			{ LRG_COMBUSTION_FACTOR_AIR, "LRG_COMBUSTION_FACTOR_AIR", "air" },
			{ LRG_COMBUSTION_FACTOR_COLD, "LRG_COMBUSTION_FACTOR_COLD", "cold" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCombustionFactor", values));
	}
	return type;
}

/* ==========================================================================
 * What it is
 * ========================================================================== */

static gboolean
is_from (gdouble value,
         gdouble least,
         gdouble most)
{
	return isfinite (value) && value >= least && value <= most;
}

/* A share that a caller gives: what is no number is @other. */
static gdouble
get_share (gdouble value,
           gdouble other)
{
	return isfinite (value) ? CLAMP (value, 0.0, 1.0) : other;
}

/* The torque with the pedal down, and how it changes for each rpm. */
static gdouble
get_full (const LrgCombustionSpec *spec,
          gdouble                  rpm,
          gdouble                 *slope)
{
	const guint last = spec->n_points - 1;
	guint       i;

	*slope = 0.0;
	/* below its curve it loses half of that until it stands (a guess), and above it has
	 * the power of the end */
	if (rpm <= spec->curve_rpm[0])
		return spec->curve_torque[0] * (0.5 + 0.5 * MAX (rpm, 0.0) / spec->curve_rpm[0]);
	if (rpm >= spec->curve_rpm[last])
	{
		const gdouble torque = spec->curve_torque[last] * spec->curve_rpm[last] / rpm;

		*slope = -torque / rpm;
		return torque;
	}
	for (i = 1; rpm > spec->curve_rpm[i]; i++)
		;
	*slope = (spec->curve_torque[i] - spec->curve_torque[i - 1]) / (spec->curve_rpm[i] - spec->curve_rpm[i - 1]);
	return spec->curve_torque[i - 1] + *slope * (rpm - spec->curve_rpm[i - 1]);
}

/* kPa of friction. */
static gdouble
get_friction (const LrgCombustionSpec *spec,
              gdouble                  rpm)
{
	const gdouble thousands = fabs (rpm) / 1000.0;

	return spec->friction + thousands * (spec->friction_1 + thousands * spec->friction_2);
}

/* N m for each kPa of mean pressure: four strokes are two turns. */
static gdouble
get_by_pressure (const LrgCombustionSpec *spec)
{
	return spec->displacement / (4.0 * G_PI);
}

static gdouble
get_speed_rise (const LrgCombustionSpec *spec,
                gdouble                  rpm)
{
	const gdouble off = (rpm - spec->best_rpm) / (spec->limit_rpm - spec->best_rpm);

	return 1.0 + spec->speed_rise * off * off;
}

/* kPa of boost at this speed once it is there. */
static gdouble
get_full_boost (const LrgCombustionSpec *spec,
                gdouble                  rpm)
{
	if (spec->boost <= 0.0)
		return 0.0;
	return spec->boost * CLAMP ((rpm - spec->boost_wake_rpm) / (spec->boost_full_rpm - spec->boost_wake_rpm), 0.0, 1.0);
}

/* The share of what could burn that leaves @torque at the crank, and the torque of all
 * that could. */
static gdouble
get_share_for (const LrgCombustionSpec *spec,
               gdouble                  rpm,
               gdouble                  torque,
               gdouble                 *all)
{
	const gdouble by = get_by_pressure (spec);
	const gdouble friction = by * get_friction (spec, rpm);
	gdouble       slope;

	*all = get_full (spec, rpm, &slope) + friction;
	return (torque + friction + by * spec->pumping) / (*all + by * spec->pumping);
}

/* What follows from a spec whose numbers are each sane.  FALSE when its consumption
 * cannot be. */
static gboolean
get_known (const LrgCombustionSpec *spec,
           Known                   *out)
{
	const gdouble value = spec->heating_value * 1e6;
	gdouble       slope;
	gdouble       all;
	gdouble       best_push;
	gdouble       best_fuel;
	gdouble       torque;

	out->idle = spec->idle_rpm * RPM;
	out->limit = spec->limit_rpm * RPM;
	out->best = spec->best_rpm * RPM;
	out->by_pressure = get_by_pressure (spec);

	torque = spec->best_load * get_full (spec, spec->best_rpm, &slope);
	out->best_share = get_share_for (spec, spec->best_rpm, torque, &all);
	best_push = out->best_share * all * out->best;
	/* g/kWh are 1/3.6e9 kg/J */
	best_fuel = spec->best_consumption / 3.6e9 * value * torque * out->best;

	out->idle_share = get_share_for (spec, spec->idle_rpm, 0.0, &all);
	if (spec->idle_consumption > 0.0)
	{
		const gdouble idle_push = out->idle_share * all * out->idle * get_speed_rise (spec, spec->idle_rpm);
		const gdouble idle_fuel = spec->idle_consumption / 3600.0 * value;

		if (best_push <= idle_push)
			return FALSE;
		out->burn = (best_fuel - idle_fuel) / (best_push - idle_push);
		out->warm = idle_fuel - out->burn * idle_push;
	}
	else
	{
		out->warm = WARMTH * spec->displacement;
		out->burn = (best_fuel - out->warm) / best_push;
	}
	/* no engine makes more than 0.65 of its fuel into work on its pistons */
	return out->idle_share < 1.0 && out->burn >= 1.0 / 0.65 && out->burn <= 50.0 && out->warm >= 0.0;
}

gboolean
lrg_combustion_spec_check (const LrgCombustionSpec  *spec,
                           GError                  **error)
{
	Known known;
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);

	if (spec->n_points < 2 || spec->n_points > LRG_COMBUSTION_POINTS)
	{
		g_set_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_CURVE, "A torque curve has 2 to %d points and not %u", LRG_COMBUSTION_POINTS,
		             spec->n_points);
		return FALSE;
	}
	for (i = 0; i < spec->n_points; i++)
		if (!is_from (spec->curve_rpm[i], 1.0, 1e5) || !is_from (spec->curve_torque[i], 1e-3, 1e7) ||
		    (i > 0 && spec->curve_rpm[i] < spec->curve_rpm[i - 1] + 1.0))
		{
			g_set_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_CURVE,
			             "Point %u of a torque curve cannot be: each needs a torque, and more turns a minute than the one before", i);
			return FALSE;
		}
	if ((guint) spec->kind > LRG_COMBUSTION_KIND_DIESEL || spec->cylinders < 1 || spec->cylinders > 24 || !is_from (spec->displacement, 0.01, 1000.0) ||
	    !is_from (spec->inertia, 1e-6, 1e6) || !is_from (spec->idle_rpm, 50.0, 1e4) || !is_from (spec->limit_rpm, 1.2 * spec->idle_rpm, 1e5) ||
	    !is_from (spec->limiter_band, 1.0, 0.5 * spec->limit_rpm) || !is_from (spec->friction, 0.0, 1000.0) || !is_from (spec->friction_1, 0.0, 1000.0) ||
	    !is_from (spec->friction_2, 0.0, 1000.0) || !is_from (spec->pumping, 0.0, 100.0) || !is_from (spec->boost, 0.0, 1000.0) ||
	    (spec->boost > 0.0 && (!is_from (spec->boost_wake_rpm, 0.0, 1e5) || !is_from (spec->boost_full_rpm, spec->boost_wake_rpm + 1.0, 2e5))) ||
	    !is_from (spec->boost_wake_rpm, 0.0, 1e5) || !is_from (spec->boost_full_rpm, 0.0, 2e5) || !is_from (spec->spool_time, 0.0, 60.0) ||
	    !is_from (spec->best_consumption, 100.0, 2000.0) || !is_from (spec->best_rpm, spec->idle_rpm, 0.95 * spec->limit_rpm) ||
	    !is_from (spec->best_load, 0.3, 1.0) || !is_from (spec->speed_rise, 0.0, 5.0) || !is_from (spec->load_rise, 0.0, 5.0) ||
	    !is_from (spec->idle_consumption, 0.0, 1e4) || !is_from (spec->heating_value, 1.0, 200.0) || !is_from (spec->coolant_share, 0.0, 1.0) ||
	    !is_from (spec->starter_torque, 0.0, 1e6) || !is_from (spec->starter_rpm, 1.0, 1e4))
	{
		g_set_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_VALUE, "A number of an engine is out of its range");
		return FALSE;
	}
	if (!get_known (spec, &known))
	{
		g_set_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_VALUE,
		             "An engine cannot burn %g g/kWh at best and %g kg/h at idle with such a friction", spec->best_consumption, spec->idle_consumption);
		return FALSE;
	}
	return TRUE;
}

/* What is the same for all of a kind and size. */
static void
guess (LrgCombustionSpec *spec,
       LrgCombustionKind  kind,
       gdouble            displacement)
{
	const gboolean diesel = kind == LRG_COMBUSTION_KIND_DIESEL;
	const gboolean truck = displacement > 6.0 && diesel;

	memset (spec, 0, sizeof *spec);
	spec->kind = kind;
	spec->displacement = displacement;
	spec->cylinders = displacement < 0.7 ? 1 : displacement < 1.3 ? 3 : displacement < 2.8 ? 4 : displacement < 4.0 || truck ? 6 : 8;
	/* 0.1 for the 2.0 l of the EPA is the engine alone; a flywheel is as much again */
	spec->inertia = diesel ? 0.1 * lrg_det_pow (displacement, 1.3) : 0.08 * displacement;
	spec->idle_rpm = truck ? 600.0 : 800.0;
	spec->limiter_band = 150.0;
	/* with the pumping the closed throttle curve of the EPA's 2.0 l, to 5 kPa */
	spec->friction = diesel ? 80.0 : 50.0;
	spec->friction_1 = diesel ? 30.0 : 20.0;
	spec->friction_2 = 1.0;
	spec->pumping = diesel ? 10.0 : 50.0;
	spec->spool_time = 1.0;
	spec->best_consumption = truck ? 190.0 : diesel ? 205.0 : 235.0;
	spec->best_load = diesel ? 0.85 : 0.8;
	spec->speed_rise = 0.05;
	spec->load_rise = diesel ? 0.04 : 0.15;
	spec->heating_value = diesel ? 42.8 : 42.9;
	spec->coolant_share = 0.45;
	/* four times what it takes to turn it slowly */
	spec->starter_torque = 4.0 * (spec->friction + spec->pumping) * get_by_pressure (spec);
	spec->starter_rpm = truck ? 220.0 : 300.0;
}

void
lrg_combustion_spec_init (LrgCombustionSpec *spec,
                          LrgCombustionKind  kind)
{
	/* 2014 Mazda SKYACTIV 2.0 l with Tier 2 fuel: U.S. EPA, "Process for Generating
	 * Engine Fuel Consumption Map", version 11-28-2016 */
	static const gdouble rpm[] = { 907.6, 1500.9, 1699.5, 2000.3, 2250.6, 2448.4, 2700.0, 2999.8, 3400.6, 4100.1, 6000.0 };
	static const gdouble torque[] = { 134.6, 164.9, 167.8, 187.9, 188.3, 182.3, 188.2, 201.4, 197.4, 200.1, 184.0 };

	g_return_if_fail (spec != NULL);

	if (kind == LRG_COMBUSTION_KIND_DIESEL)
	{
		lrg_combustion_spec_from_peaks (spec, kind, 1.968, 340.0, 3000.0, 110e3, 4000.0, NULL);
		/* the range of its torque begins there */
		spec->boost_wake_rpm = 1000.0;
		spec->boost_full_rpm = 1750.0;
		return;
	}
	guess (spec, LRG_COMBUSTION_KIND_PETROL, 1.998);
	spec->n_points = G_N_ELEMENTS (rpm);
	memcpy (spec->curve_rpm, rpm, sizeof rpm);
	memcpy (spec->curve_torque, torque, sizeof torque);
	spec->limit_rpm = 6500.0;
	spec->best_rpm = 2000.0;
	/* 0.11 g/s for no torque at 800 rpm; the best of the map is 227 to 231 g/kWh, and with
	 * these the whole of it is met best */
	spec->best_consumption = 226.0;
	spec->idle_consumption = 0.41;
	spec->speed_rise = 0.0;
	spec->load_rise = 0.2;
}

gboolean
lrg_combustion_spec_from_peaks (LrgCombustionSpec  *spec,
                                LrgCombustionKind   kind,
                                gdouble             displacement,
                                gdouble             torque,
                                gdouble             torque_rpm,
                                gdouble             watts,
                                gdouble             power_rpm,
                                GError            **error)
{
	gdouble at_power;
	gdouble bend;
	gdouble alone;
	guint   i;

	g_return_val_if_fail (spec != NULL, FALSE);

	memset (spec, 0, sizeof *spec);
	at_power = isfinite (watts) && isfinite (power_rpm) && power_rpm > 0.0 ? watts / (power_rpm * RPM) : 0.0;
	if ((guint) kind > LRG_COMBUSTION_KIND_DIESEL || !is_from (displacement, 0.01, 1000.0) || !is_from (torque, 0.1, 1e6) ||
	    !is_from (torque_rpm, 100.0, 5e4) || !is_from (power_rpm, 1.02 * torque_rpm, 5e4) || at_power <= 0.05 * torque || at_power > torque * 1.001 ||
	    torque * torque_rpm * RPM > 1.02 * watts)
	{
		g_set_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_VALUE,
		             "No engine has %g N m at %g rpm at most and %g W at %g rpm at most", torque, torque_rpm, watts, power_rpm);
		return FALSE;
	}
	guess (spec, kind, displacement);
	at_power = MIN (at_power, torque);
	spec->limit_rpm = 1.08 * power_rpm;
	spec->idle_rpm = MIN (spec->idle_rpm, 0.5 * torque_rpm);
	spec->limiter_band = MIN (150.0, 0.05 * spec->limit_rpm);
	spec->best_rpm = MAX (0.7 * torque_rpm, 1.2 * spec->idle_rpm);
	/* what it can have without a turbo: 100 N m a litre with petrol, 75 with diesel */
	alone = (kind == LRG_COMBUSTION_KIND_DIESEL ? 75.0 : 100.0) * displacement;
	if (torque > 1.15 * alone)
	{
		spec->boost = MIN (100.0 * (torque / alone - 1.0), 400.0);
		spec->boost_wake_rpm = 0.35 * torque_rpm;
		spec->boost_full_rpm = 0.6 * torque_rpm;
	}
	/* a curve that has its most power where it is said: above its most torque it loses
	 * by a power of the way, which follows from the top of torque by speed. Where that
	 * would break at once it is the power that goes on to its top, as with a turbo that
	 * is held back */
	bend = torque - at_power > 1e-3 * torque ? at_power * (power_rpm - torque_rpm) / (power_rpm * (torque - at_power)) : 20.0;
	bend = MIN (bend, 20.0);
	spec->n_points = LRG_COMBUSTION_POINTS;
	for (i = 0; i < LRG_COMBUSTION_POINTS; i++)
	{
		if (i < 6)
		{
			/* below its most torque: the shape of the 2.0 l that the EPA measured, for one
			 * with a turbo flat from where that is all there */
			const gdouble whole = spec->boost > 0.0 ? spec->boost_full_rpm : torque_rpm;
			const gdouble rpm = torque_rpm * (0.25 + 0.75 * (gdouble) i / 5.0);
			const gdouble off = MAX (0.0, 1.0 - rpm / whole);

			spec->curve_rpm[i] = rpm;
			spec->curve_torque[i] = torque * (1.0 - 0.68 * off * off);
		}
		else
		{
			const gdouble way = i <= 13 ? (gdouble) (i - 5) / 8.0 : 1.0 + (gdouble) (i - 13) * 0.5 * (0.08 * power_rpm) / (power_rpm - torque_rpm);

			spec->curve_rpm[i] = torque_rpm + way * (power_rpm - torque_rpm);
			if (bend >= 1.0)
				spec->curve_torque[i] = MAX (torque - (torque - at_power) * lrg_det_pow (way, bend), 0.3 * at_power);
			else
			{
				const gdouble begin = torque * torque_rpm * RPM;
				const gdouble left = way - 1.0;

				spec->curve_torque[i] = (begin + (watts - begin) * (1.0 - left * left)) / (spec->curve_rpm[i] * RPM);
			}
		}
	}
	return lrg_combustion_spec_check (spec, error);
}

gdouble
lrg_combustion_spec_get_torque (const LrgCombustionSpec *spec,
                                gdouble                  rpm)
{
	gdouble slope;

	g_return_val_if_fail (spec != NULL, 0.0);
	g_return_val_if_fail (spec->n_points >= 2 && spec->n_points <= LRG_COMBUSTION_POINTS, 0.0);

	return isfinite (rpm) && rpm >= 0.0 ? get_full (spec, rpm, &slope) : 0.0;
}

gdouble
lrg_combustion_spec_get_drag (const LrgCombustionSpec *spec,
                              gdouble                  rpm)
{
	g_return_val_if_fail (spec != NULL, 0.0);

	return isfinite (rpm) ? get_by_pressure (spec) * (get_friction (spec, rpm) + spec->pumping) : 0.0;
}

/* ==========================================================================
 * Running
 * ========================================================================== */

static gdouble
get_strength (const Now *now)
{
	return now->strength[LRG_COMBUSTION_FACTOR_WEAR] * now->strength[LRG_COMBUSTION_FACTOR_HEAT] * now->strength[LRG_COMBUSTION_FACTOR_AIR] *
	       now->strength[LRG_COMBUSTION_FACTOR_COLD];
}

static gboolean
can_run (const Now *now)
{
	return now->ignition && now->fuel && get_strength (now) > 0.0;
}

static void
begin_running (LrgCombustion *self)
{
	self->now.running = TRUE;
	self->now.limited = FALSE;
	self->now.air = 0.0;
	self->now.idling = 0.0;
	self->now.catching = 0.0;
	self->now.coming = 0.0;
}

/* Whether it runs, by how it is turned.  Returns whether it died. */
static gboolean
live (LrgCombustion *self,
      gdouble        speed,
      gdouble        seconds)
{
	Now           *now = &self->now;
	const gdouble  stall = STALL * self->known.idle;

	if (!can_run (now))
	{
		const gboolean was = now->running;

		now->running = FALSE;
		now->catching = 0.0;
		return was;
	}
	if (!now->running)
	{
		const gdouble from = now->cranking > 0.0 ? MIN (CATCH_RPM * RPM, stall) : PUSHED * self->known.idle;

		now->catching = speed >= from ? now->catching + seconds : 0.0;
		/* cold it takes longer */
		if (now->catching * now->strength[LRG_COMBUSTION_FACTOR_COLD] >= CATCH_TIME)
			begin_running (self);
		return FALSE;
	}
	if (speed >= stall)
		now->coming = -1.0;
	else if (now->coming >= 0.0 && (now->coming <= COME_UP || now->cranking > 0.0))
		now->coming += seconds;
	else
	{
		now->running = FALSE;
		now->catching = 0.0;
		return TRUE;
	}
	return FALSE;
}

/* What it gives itself so that it does not die with nobody on the pedal; @slope how that
 * changes for each rad/s. */
static gdouble
idle (LrgCombustion *self,
      gdouble        pedal,
      gdouble        speed,
      gdouble        seconds,
      gdouble       *slope)
{
	Now           *now = &self->now;
	const gboolean diesel = self->spec.kind == LRG_COMBUSTION_KIND_DIESEL;
	const gdouble  gain = diesel ? IDLE_GAIN_DIESEL : IDLE_GAIN_PETROL;
	const gdouble  most = diesel ? 1.0 : IDLE_MOST_PETROL;
	const gdouble  off = 1.0 - speed / self->known.idle;
	const gdouble  share = self->known.idle_share + gain * off + now->idling;

	/* what it learns holds only for idling: driven by the car it forgets it */
	if (off < -0.15 || pedal > 0.02)
		now->idling -= now->idling * seconds / (0.5 + seconds);
	else if ((share < most || off < 0.0) && (share > 0.0 || off > 0.0))
		now->idling = CLAMP (now->idling + gain * IDLE_AGAIN * off * seconds, -1.0, 1.0);
	*slope = share > 0.0 && share < most ? -gain / self->known.idle : 0.0;
	return CLAMP (share, 0.0, most);
}

void
lrg_combustion_step (LrgCombustion       *self,
                     gdouble              throttle,
                     gdouble              crank_speed,
                     gdouble              seconds,
                     LrgCombustionOutput *out)
{
	const LrgCombustionSpec *spec;
	const Known             *known;
	Now                     *now;
	LrgCombustionOutput      is;
	gdouble                  speed;
	gdouble                  slowly;
	gdouble                  resist;
	gdouble                  all;
	gdouble                  all_slope;
	gdouble                  push = 0.0;
	gdouble                  fuel = 0.0;

	g_return_if_fail (LRG_IS_COMBUSTION (self));

	spec = &self->spec;
	known = &self->known;
	now = &self->now;
	throttle = get_share (throttle, 0.0);
	speed = isfinite (crank_speed) ? CLAMP (crank_speed, -MOST_SPEED, MOST_SPEED) : 0.0;
	seconds = isfinite (seconds) && seconds > 0.0 ? seconds : 0.0;
	slowly = MIN (seconds, MOST_STEP);

	memset (&is, 0, sizeof is);
	is.speed = speed;
	is.rpm = speed / RPM;
	is.stalled = live (self, speed, slowly);
	is.running = now->running;

	/* what resists: friction, more of it when cold, and pumping by a closed throttle */
	resist = known->by_pressure * get_friction (spec, is.rpm) * (1.0 + COLD_FRICTION * (1.0 - now->strength[LRG_COMBUSTION_FACTOR_COLD]));
	all = get_full (spec, MAX (is.rpm, 0.0), &all_slope) + known->by_pressure * get_friction (spec, is.rpm);

	if (now->running)
	{
		const gdouble full_boost = get_full_boost (spec, is.rpm);
		gdouble       idle_slope;
		gdouble       share;
		gdouble       floor_share;
		gdouble       follow;

		/* air fills the pipes behind the throttle, which are about as large as the
		 * cylinders that empty them every second turn; diesel follows the pedal */
		follow = spec->kind == LRG_COMBUSTION_KIND_DIESEL ? 0.02 : 4.0 * G_PI / (0.9 * MAX (speed, STALL * known->idle));
		now->air += (throttle - now->air) * slowly / (follow + slowly);
		share = idle (self, throttle, speed, slowly, &idle_slope);
		/* a pedal asks for torque at the flywheel: its first bit makes up for what resists */
		floor_share = (resist + known->by_pressure * spec->pumping) / (all + known->by_pressure * spec->pumping) * MIN (now->air / FIRST_BIT, 1.0);
		if (floor_share > share)
		{
			share = MIN (floor_share, 1.0);
			idle_slope = 0.0;
		}
		idle_slope *= 1.0 - now->air;
		share += (1.0 - share) * now->air;

		if (speed > known->limit)
			now->limited = TRUE;
		else if (speed < known->limit - spec->limiter_band * RPM)
			now->limited = FALSE;
		if (now->limited)
			share = 0.0;
		else if (share < 0.005)
		{
			is.overrun = TRUE;
			share = 0.0;
		}
		share *= 1.0 - now->cut;

		/* no more burns than there is air for */
		if (spec->boost > 0.0)
		{
			const gdouble most = MIN (1.0, (100.0 + now->boost) / (100.0 + full_boost));
			const gdouble wanted = full_boost * share;

			if (share > most)
			{
				share = most;
				idle_slope = 0.0;
			}
			now->boost += (wanted - now->boost) * slowly / (spec->spool_time / 2.302585093 + slowly);
		}
		is.load = share;
		resist += known->by_pressure * spec->pumping * (1.0 - share);

		if (share > 0.0)
		{
			const gdouble burns = share * now->strength[LRG_COMBUSTION_FACTOR_AIR];
			const gdouble works = now->strength[LRG_COMBUSTION_FACTOR_WEAR] * now->strength[LRG_COMBUSTION_FACTOR_HEAT] * now->strength[LRG_COMBUSTION_FACTOR_COLD];
			const gdouble rich = 1.0 + spec->load_rise * MAX (0.0, share - known->best_share) / MAX (1.0 - known->best_share, 0.01);

			push = burns * works * all;
			is.slope = MIN (0.0, burns * works * all_slope / RPM) + MIN (0.0, idle_slope) * (1.0 - now->cut) * now->strength[LRG_COMBUSTION_FACTOR_AIR] * works * all;
			fuel = burns * all * MAX (speed, 0.0) * known->burn * get_speed_rise (spec, is.rpm) * rich + known->warm * (1.0 - now->cut);
		}
	}
	else
	{
		now->air = 0.0;
		now->boost -= now->boost * slowly / (spec->spool_time / 2.302585093 + slowly);
		resist += known->by_pressure * spec->pumping;
	}
	is.limited = now->limited && now->running;
	is.boost = now->boost;
	/* a throttle that lets next to nothing in leaves about 30 kPa behind it */
	is.manifold = spec->kind == LRG_COMBUSTION_KIND_DIESEL || !now->running ? 100.0 + now->boost : 30.0 + (70.0 + now->boost) * is.load;

	/* its starter, which lets the crank run ahead */
	if (now->cranking > 0.0 && spec->starter_torque > 0.0)
	{
		const gdouble end = now->cranking * spec->starter_rpm * RPM;
		const gdouble stands = now->cranking * spec->starter_torque;

		if (speed < end)
		{
			const gdouble torque = stands * (1.0 - speed / end);

			is.starter_power = torque * speed;
			is.slope -= stands / end;
			push += torque;
		}
	}

	is.drive = push;
	is.friction = resist;
	/* what stands is held as far as it takes to stand */
	is.torque = speed > 0.0 ? push - resist : speed < 0.0 ? push + resist : MAX (push - resist, 0.0);
	is.fuel_rate = fuel / (spec->heating_value * 1e6);
	is.power = is.torque * speed;
	is.heat_exhaust = (1.0 - spec->coolant_share) * (fuel - (is.power + resist * fabs (speed) - is.starter_power));
	is.heat_coolant = fuel + is.starter_power - is.power - is.heat_exhaust;
	now->used += is.fuel_rate * seconds;
	self->last = is;
	if (out != NULL)
		*out = is;
}

void
lrg_combustion_read (LrgCombustion       *self,
                     LrgCombustionOutput *out)
{
	g_return_if_fail (LRG_IS_COMBUSTION (self));
	g_return_if_fail (out != NULL);

	*out = self->last;
}

gboolean
lrg_combustion_output_feed (const LrgCombustionOutput *output,
                            LrgDriveTrain             *train,
                            guint                      crank)
{
	LrgDriveShaft shaft;
	gdouble       stands;

	g_return_val_if_fail (output != NULL, FALSE);
	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (train), FALSE);

	if (!lrg_drive_train_get_shaft (train, crank, &shaft))
		return FALSE;
	/* a line by its value where the crank stands and the speed where it is 0; one that
	 * cannot be said so is as good as level */
	stands = output->drive - output->slope * output->speed;
	shaft.drive = output->drive;
	shaft.drive_speed = 0.0;
	if (output->slope < 0.0 && fabs (stands) >= -1e-3 * output->slope && fabs (stands) <= -MOST_SPEED * output->slope)
	{
		shaft.drive = stands;
		shaft.drive_speed = fabs (stands) / -output->slope;
	}
	shaft.friction = output->friction;
	return lrg_drive_train_set_shaft (train, crank, &shaft);
}

/* ==========================================================================
 * Object
 * ========================================================================== */

/* Takes a spec that was checked; what it does not use of its curve is nothing. */
static void
take_spec (LrgCombustion           *self,
           const LrgCombustionSpec *spec)
{
	guint i;

	self->spec = *spec;
	for (i = spec->n_points; i < LRG_COMBUSTION_POINTS; i++)
		self->spec.curve_rpm[i] = self->spec.curve_torque[i] = 0.0;
	get_known (spec, &self->known);
}

static void
lrg_combustion_class_init (LrgCombustionClass *klass)
{
	(void) klass;
}

static void
lrg_combustion_init (LrgCombustion *self)
{
	guint i;

	lrg_combustion_spec_init (&self->spec, LRG_COMBUSTION_KIND_PETROL);
	get_known (&self->spec, &self->known);
	self->now.ignition = TRUE;
	self->now.fuel = TRUE;
	for (i = 0; i < N_FACTORS; i++)
		self->now.strength[i] = 1.0;
}

LrgCombustion *
lrg_combustion_new (const LrgCombustionSpec  *spec,
                    GError                  **error)
{
	LrgCombustion *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_combustion_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_COMBUSTION, NULL);
	take_spec (self, spec);
	return self;
}

void
lrg_combustion_get_spec (LrgCombustion     *self,
                         LrgCombustionSpec *out)
{
	g_return_if_fail (LRG_IS_COMBUSTION (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

gboolean
lrg_combustion_set_spec (LrgCombustion            *self,
                         const LrgCombustionSpec  *spec,
                         GError                  **error)
{
	g_return_val_if_fail (LRG_IS_COMBUSTION (self), FALSE);
	g_return_val_if_fail (spec != NULL, FALSE);

	if (!lrg_combustion_spec_check (spec, error))
		return FALSE;
	take_spec (self, spec);
	return TRUE;
}

gboolean
lrg_combustion_start (LrgCombustion *self)
{
	g_return_val_if_fail (LRG_IS_COMBUSTION (self), FALSE);

	if (!can_run (&self->now))
		return FALSE;
	if (!self->now.running)
		begin_running (self);
	return TRUE;
}

gboolean
lrg_combustion_is_running (LrgCombustion *self)
{
	g_return_val_if_fail (LRG_IS_COMBUSTION (self), FALSE);

	return self->now.running;
}

void
lrg_combustion_set_ignition (LrgCombustion *self,
                             gboolean       on)
{
	g_return_if_fail (LRG_IS_COMBUSTION (self));

	self->now.ignition = on != FALSE;
}

gboolean
lrg_combustion_get_ignition (LrgCombustion *self)
{
	g_return_val_if_fail (LRG_IS_COMBUSTION (self), FALSE);

	return self->now.ignition;
}

void
lrg_combustion_set_cranking (LrgCombustion *self,
                             gdouble        strength)
{
	g_return_if_fail (LRG_IS_COMBUSTION (self));

	strength = get_share (strength, 0.0);
	/* one that has next to nothing does not turn */
	self->now.cranking = strength < 1e-3 ? 0.0 : strength;
}

gdouble
lrg_combustion_get_cranking (LrgCombustion *self)
{
	g_return_val_if_fail (LRG_IS_COMBUSTION (self), 0.0);

	return self->now.cranking;
}

void
lrg_combustion_set_fuel (LrgCombustion *self,
                         gboolean       there)
{
	g_return_if_fail (LRG_IS_COMBUSTION (self));

	self->now.fuel = there != FALSE;
}

gboolean
lrg_combustion_get_fuel (LrgCombustion *self)
{
	g_return_val_if_fail (LRG_IS_COMBUSTION (self), FALSE);

	return self->now.fuel;
}

void
lrg_combustion_set_strength (LrgCombustion       *self,
                             LrgCombustionFactor  which,
                             gdouble              strength)
{
	g_return_if_fail (LRG_IS_COMBUSTION (self));
	g_return_if_fail ((guint) which < N_FACTORS);

	self->now.strength[which] = get_share (strength, self->now.strength[which]);
}

gdouble
lrg_combustion_get_strength (LrgCombustion       *self,
                             LrgCombustionFactor  which)
{
	g_return_val_if_fail (LRG_IS_COMBUSTION (self), 0.0);
	g_return_val_if_fail ((guint) which < N_FACTORS, 0.0);

	return self->now.strength[which];
}

void
lrg_combustion_set_torque_cut (LrgCombustion *self,
                               gdouble        cut)
{
	g_return_if_fail (LRG_IS_COMBUSTION (self));

	self->now.cut = get_share (cut, 0.0);
}

gdouble
lrg_combustion_get_torque_cut (LrgCombustion *self)
{
	g_return_val_if_fail (LRG_IS_COMBUSTION (self), 0.0);

	return self->now.cut;
}

gdouble
lrg_combustion_get_used (LrgCombustion *self)
{
	g_return_val_if_fail (LRG_IS_COMBUSTION (self), 0.0);

	return self->now.used;
}

/* ==========================================================================
 * State
 * ========================================================================== */

#define N_NUMBERS 96

static const gchar *
lrg_combustion_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "combustion";
}

/* All numbers that are kept, one after the other. */
static guint
list_numbers (LrgCombustionSpec    *spec,
              Now                  *now,
              LrgCombustionOutput  *last,
              gdouble             **out)
{
	guint n = 0;
	guint i;

	out[n++] = &spec->displacement;
	out[n++] = &spec->inertia;
	out[n++] = &spec->idle_rpm;
	out[n++] = &spec->limit_rpm;
	out[n++] = &spec->limiter_band;
	for (i = 0; i < LRG_COMBUSTION_POINTS; i++)
	{
		out[n++] = &spec->curve_rpm[i];
		out[n++] = &spec->curve_torque[i];
	}
	out[n++] = &spec->friction;
	out[n++] = &spec->friction_1;
	out[n++] = &spec->friction_2;
	out[n++] = &spec->pumping;
	out[n++] = &spec->boost;
	out[n++] = &spec->boost_wake_rpm;
	out[n++] = &spec->boost_full_rpm;
	out[n++] = &spec->spool_time;
	out[n++] = &spec->best_consumption;
	out[n++] = &spec->best_rpm;
	out[n++] = &spec->best_load;
	out[n++] = &spec->speed_rise;
	out[n++] = &spec->load_rise;
	out[n++] = &spec->idle_consumption;
	out[n++] = &spec->heating_value;
	out[n++] = &spec->coolant_share;
	out[n++] = &spec->starter_torque;
	out[n++] = &spec->starter_rpm;
	out[n++] = &now->air;
	out[n++] = &now->boost;
	out[n++] = &now->idling;
	out[n++] = &now->catching;
	out[n++] = &now->coming;
	out[n++] = &now->used;
	out[n++] = &now->cranking;
	out[n++] = &now->cut;
	for (i = 0; i < N_FACTORS; i++)
		out[n++] = &now->strength[i];
	out[n++] = &last->torque;
	out[n++] = &last->drive;
	out[n++] = &last->slope;
	out[n++] = &last->friction;
	out[n++] = &last->speed;
	out[n++] = &last->rpm;
	out[n++] = &last->load;
	out[n++] = &last->boost;
	out[n++] = &last->manifold;
	out[n++] = &last->fuel_rate;
	out[n++] = &last->power;
	out[n++] = &last->starter_power;
	out[n++] = &last->heat_coolant;
	out[n++] = &last->heat_exhaust;
	g_assert (n <= N_NUMBERS);
	return n;
}

static guint
list_flags (Now                  *now,
            LrgCombustionOutput  *last,
            gboolean            **out)
{
	guint n = 0;

	out[n++] = &now->running;
	out[n++] = &now->limited;
	out[n++] = &now->ignition;
	out[n++] = &now->fuel;
	out[n++] = &last->running;
	out[n++] = &last->stalled;
	out[n++] = &last->limited;
	out[n++] = &last->overrun;
	return n;
}

static void
lrg_combustion_save_state (LrgSimStateful *stateful,
                           LrgStateBuffer *buffer)
{
	LrgCombustion *self = LRG_COMBUSTION (stateful);
	gdouble       *numbers[N_NUMBERS];
	gboolean      *flags[8];
	const guint    n = list_numbers (&self->spec, &self->now, &self->last, numbers);
	const guint    n_flags = list_flags (&self->now, &self->last, flags);
	guint8         bits = 0;
	guint          i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->spec.kind);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->spec.cylinders);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->spec.n_points);
	for (i = 0; i < n_flags; i++)
		bits |= *flags[i] ? (guint8) (1u << i) : 0;
	lrg_state_buffer_write_uint8 (buffer, bits);
	for (i = 0; i < n; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
}

static gboolean
is_now_sane (const Now *now)
{
	guint i;

	for (i = 0; i < N_FACTORS; i++)
		if (!is_from (now->strength[i], 0.0, 1.0))
			return FALSE;
	return is_from (now->air, 0.0, 1.0) && is_from (now->boost, 0.0, 1000.0) && is_from (now->idling, -1.0, 1.0) && is_from (now->catching, 0.0, 1e9) &&
	       is_from (now->coming, -1.0, 1e9) && is_from (now->used, 0.0, 1e30) && is_from (now->cranking, 0.0, 1.0) && is_from (now->cut, 0.0, 1.0);
}

static gboolean
lrg_combustion_load_state (LrgSimStateful  *stateful,
                           LrgStateBuffer  *buffer,
                           GError         **error)
{
	LrgCombustion       *self = LRG_COMBUSTION (stateful);
	LrgCombustionSpec    spec;
	LrgCombustionOutput  last;
	Now                  now;
	gdouble             *numbers[N_NUMBERS];
	gboolean            *flags[8];
	guint32              version;
	guint8               bits;
	gboolean             sane = TRUE;
	guint                n;
	guint                i;

	/* all of it is read and looked at before any of it counts */
	memset (&spec, 0, sizeof spec);
	memset (&last, 0, sizeof last);
	memset (&now, 0, sizeof now);
	version = lrg_state_buffer_read_uint32 (buffer);
	spec.kind = (LrgCombustionKind) lrg_state_buffer_read_uint8 (buffer);
	spec.cylinders = lrg_state_buffer_read_uint8 (buffer);
	spec.n_points = lrg_state_buffer_read_uint8 (buffer);
	bits = lrg_state_buffer_read_uint8 (buffer);
	n = list_flags (&now, &last, flags);
	for (i = 0; i < n; i++)
		*flags[i] = (bits >> i & 1u) != 0;
	n = list_numbers (&spec, &now, &last, numbers);
	for (i = 0; i < n; i++)
	{
		*numbers[i] = lrg_state_buffer_read_double (buffer);
		sane = sane && fabs (*numbers[i]) <= 1e60;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!sane || version != STATE_VERSION || !is_now_sane (&now) || !lrg_combustion_spec_check (&spec, NULL))
	{
		g_set_error (error, LRG_COMBUSTION_ERROR, LRG_COMBUSTION_ERROR_STATE, "The state of an engine is damaged, or of version %u and not %u", version,
		             STATE_VERSION);
		return FALSE;
	}
	self->spec = spec;
	self->now = now;
	self->last = last;
	get_known (&spec, &self->known);
	return TRUE;
}

static void
lrg_combustion_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_combustion_get_state_id;
	iface->save_state = lrg_combustion_save_state;
	iface->load_state = lrg_combustion_load_state;
}

/* ==========================================================================
 * Another setup
 * ========================================================================== */

void
_lrg_combustion_take_over (LrgCombustion *self,
                           LrgCombustion *was)
{
	self->now = was->now;
	self->last = was->last;
}
