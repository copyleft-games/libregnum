/* lrg-gearbox.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Changing gear goes through three parts of the time it takes: the torque goes away, the
 * other gear goes in, and the torque comes back.  What happens in each is what tells the
 * kinds of gearboxes apart.  A clutch that works itself closes by the speed of the
 * engine while it drives off, as a centrifugal one does: an engine that comes near its
 * idle is let go, so it cannot be stalled by it.
 *
 * Which gear is best is seen at the speed that the engine would have in it, by the
 * output shaft and not by the engine, which slips.  It shifts up only where it would not
 * shift down again, and what it had to take back soon it does not try again for a while.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-gearbox.h"
#include "lrg-vehicle-setup-private.h"

#define STATE_VERSION 1
#define RPM           (2.0 * G_PI / 60.0)
#define MOST_SPEED    1e6
#define MOST_STEP     0.1

/* rad/s of the output shaft below which it changes between forward and back: about
 * 5 km/h of a car (a guess) */
#define SLOW          15.0
/* the parts of changing gear, of its whole time (guesses) */
#define LET_GO        0.2
#define BETWEEN       0.5
#define BETWEEN_RACE  0.4
#define MATCHED       0.7     /* as long as two clutches wait for the engine */
/* what clutches still hold while they change under load */
#define EASED         0.45
#define GEARS_EASED   0.35
/* s: how long a gear that was asked for is kept, the least between two shifts, how soon
 * a gear that is taken back was a mistake, and how long it is not tried again then */
#define KEEP          6.0
#define REST          0.7
#define SOON          12.0
#define LEAVE_LEAST   10.0
#define LEAVE         20.0
#define LEAVE_MOST    160.0
#define KICK          0.9     /* the pedal down that far wants all there is */

typedef enum
{
	STAYS,
	LETS_GO,
	CHANGES,
	COMES_BACK
} Phase;

typedef struct
{
	/* numbers that are saved, first to last */
	gdouble time;       /* s in this shift */
	gdouble clutch;
	gdouble gears;
	gdouble load;       /* the pedal, which it forgets slowly */
	gdouble rest;       /* s since the last shift */
	gdouble keep;       /* s that it still keeps the gear that was asked for */
	gdouble since_up;   /* s since it shifted up by itself */
	gdouble leave;      /* s that it still leaves `left` alone */
	gdouble leave_for;  /* s that it did so the last time */
	gdouble leave_load; /* the load that made it do so: with less it may try again */
	gdouble output;     /* rad/s of the output shaft when it last looked */
	gint    gear;
	gint    coming;
	gint    left;
	Phase   phase;
	LrgGearboxMode mode;
	gboolean moved;     /* the lever, since the last step */
	gboolean locked;
	gboolean launching;
	gboolean protects;
	gboolean grinds;
} Now;

struct _LrgGearbox
{
	GObject          parent_instance;

	LrgGearboxSpec   spec;
	Now              now;
	LrgGearboxOutput last;
};

static void lrg_gearbox_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGearbox, lrg_gearbox, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_gearbox_stateful_init))

G_DEFINE_QUARK (lrg-gearbox-error-quark, lrg_gearbox_error)

GType
lrg_gearbox_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GEARBOX_KIND_MANUAL, "LRG_GEARBOX_KIND_MANUAL", "manual" },
			{ LRG_GEARBOX_KIND_AUTOMATIC, "LRG_GEARBOX_KIND_AUTOMATIC", "automatic" },
			{ LRG_GEARBOX_KIND_DUAL_CLUTCH, "LRG_GEARBOX_KIND_DUAL_CLUTCH", "dual-clutch" },
			{ LRG_GEARBOX_KIND_SEQUENTIAL, "LRG_GEARBOX_KIND_SEQUENTIAL", "sequential" },
			{ LRG_GEARBOX_KIND_SINGLE, "LRG_GEARBOX_KIND_SINGLE", "single" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgGearboxKind", values));
	}
	return type;
}

GType
lrg_gearbox_mode_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GEARBOX_MODE_PARK, "LRG_GEARBOX_MODE_PARK", "park" },
			{ LRG_GEARBOX_MODE_REVERSE, "LRG_GEARBOX_MODE_REVERSE", "reverse" },
			{ LRG_GEARBOX_MODE_NEUTRAL, "LRG_GEARBOX_MODE_NEUTRAL", "neutral" },
			{ LRG_GEARBOX_MODE_DRIVE, "LRG_GEARBOX_MODE_DRIVE", "drive" },
			{ LRG_GEARBOX_MODE_MANUAL, "LRG_GEARBOX_MODE_MANUAL", "manual" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgGearboxMode", values));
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

static gdouble
mix (gdouble a,
     gdouble b,
     gdouble by)
{
	return a + (b - a) * by;
}

/* A number that a caller gives; what is none is 0. */
static gdouble
get_from (gdouble value,
          gdouble least,
          gdouble most)
{
	return isfinite (value) ? CLAMP (value, least, most) : 0.0;
}

static gboolean
works_clutch (const LrgGearboxSpec *spec)
{
	return spec->kind == LRG_GEARBOX_KIND_DUAL_CLUTCH ||
	       ((spec->kind == LRG_GEARBOX_KIND_MANUAL || spec->kind == LRG_GEARBOX_KIND_SEQUENTIAL) && spec->automatic_clutch);
}

/* Whether it can change gear without anybody. */
static gboolean
picks_gears (const LrgGearboxSpec *spec)
{
	return spec->kind == LRG_GEARBOX_KIND_AUTOMATIC || works_clutch (spec);
}

gboolean
lrg_gearbox_spec_check (const LrgGearboxSpec  *spec,
                        GError               **error)
{
	gboolean sane;
	guint    i;

	g_return_val_if_fail (spec != NULL, FALSE);

	if ((guint) spec->kind > LRG_GEARBOX_KIND_SINGLE || !is_from (spec->efficiency_reverse, 0.5, 1.0) || !is_from (spec->shift_time, 0.0, 10.0) ||
	    !is_from (spec->capacity, 0.1, 1e7) || !is_from (spec->idle_rpm, 10.0, 1e4) || !is_from (spec->limit_rpm, 1.2 * spec->idle_rpm, 1e6) ||
	    !is_from (spec->launch_rpm, 1.1 * spec->idle_rpm, spec->limit_rpm) || !is_from (spec->lockup_rpm, 0.0, 1e6) ||
	    spec->lockup_gear > LRG_GEARBOX_FORWARD || !is_from (spec->down_rpm[0], 1.0, 1e6) || !is_from (spec->down_rpm[1], spec->down_rpm[0], 1e6) ||
	    !is_from (spec->up_rpm[0], 1.05 * spec->down_rpm[0], 1e6) || !is_from (spec->up_rpm[1], MAX (spec->up_rpm[0], 1.05 * spec->down_rpm[1]), 1e6))
	{
		g_set_error (error, LRG_GEARBOX_ERROR, LRG_GEARBOX_ERROR_VALUE, "A number of a gearbox is out of its range");
		return FALSE;
	}
	sane = spec->n_forward >= 1 && spec->n_forward <= LRG_GEARBOX_FORWARD && spec->n_reverse <= LRG_GEARBOX_REVERSE && spec->start_gear >= 1 &&
	       spec->start_gear <= spec->n_forward;
	for (i = 0; sane && i < spec->n_forward; i++)
		sane = is_from (spec->forward[i], 0.01, 1000.0) && (i == 0 || spec->forward[i] < spec->forward[i - 1]) && is_from (spec->efficiency[i], 0.5, 1.0);
	for (i = 0; sane && i < spec->n_reverse; i++)
		sane = is_from (spec->reverse[i], 0.01, 1000.0) && (i == 0 || spec->reverse[i] < spec->reverse[i - 1]);
	if (!sane)
	{
		g_set_error (error, LRG_GEARBOX_ERROR, LRG_GEARBOX_ERROR_RATIOS,
		             "The gears of a gearbox cannot be: 1 to %d, each with a smaller ratio than the one before, and one of them to start in", LRG_GEARBOX_FORWARD);
		return FALSE;
	}
	if (spec->kind != LRG_GEARBOX_KIND_AUTOMATIC)
		return TRUE;
	sane = is_from (spec->converter_k, 0.01, 1e4) && spec->n_points >= 2 && spec->n_points <= LRG_GEARBOX_POINTS;
	for (i = 0; sane && i < spec->n_points; i++)
	{
		sane = is_from (spec->speed_ratio[i], 0.0, 0.999) && is_from (spec->slip_k[i], 1.0, 100.0) && is_from (spec->torque_ratio[i], 0.5, 6.0) &&
		       spec->speed_ratio[i] * spec->torque_ratio[i] <= 1.0;
		if (i == 0)
			sane = sane && spec->speed_ratio[0] <= 0.0 && spec->slip_k[0] <= 1.0;
		else
			sane = sane && spec->speed_ratio[i] >= spec->speed_ratio[i - 1] + 1e-3 && spec->slip_k[i] >= spec->slip_k[i - 1] &&
			       spec->torque_ratio[i] <= spec->torque_ratio[i - 1];
	}
	if (!sane)
		g_set_error (error, LRG_GEARBOX_ERROR, LRG_GEARBOX_ERROR_CONVERTER,
		             "The curves of a torque converter cannot be: they begin at standstill, and give no more than they take");
	return sane;
}

void
lrg_gearbox_spec_init (LrgGearboxSpec *spec,
                       LrgGearboxKind  kind)
{
	/* the manual of a VW Golf 7 GTI, whose last two gears have an axle of their own (2.62 for 3.24):
	 * here as if all had the same */
	static const gdouble by_hand[] = { 3.77, 2.09, 1.47, 1.09, 0.89, 0.74 };
	/* ZF 8HP45, by its data sheet */
	static const gdouble by_itself[] = { 4.714, 3.143, 2.106, 1.667, 1.285, 1.0, 0.839, 0.667 };
	/* the converter that MathWorks' Torque Converter block begins with, its k over that at
	 * standstill (12.29) */
	static const gdouble speed_ratio[] = { 0.0, 0.5, 0.6, 0.7, 0.8, 0.87, 0.92, 0.94, 0.96, 0.97 };
	static const gdouble slip_k[] = { 1.0, 1.04596, 1.06925, 1.10857, 1.18892, 1.32323, 1.57399, 1.79803, 2.44014, 4.06709 };
	static const gdouble torque_ratio[] = { 2.232, 1.5462, 1.4058, 1.2746, 1.1528, 1.0732, 1.0192, 0.9983, 0.9983, 0.9983 };
	LrgCombustionSpec    engine;
	const gdouble       *ratios = by_hand;
	guint                i;

	g_return_if_fail (spec != NULL);

	memset (spec, 0, sizeof *spec);
	spec->kind = kind;
	spec->n_forward = G_N_ELEMENTS (by_hand);
	spec->n_reverse = 1;
	spec->reverse[0] = 3.6;
	spec->automatic_clutch = TRUE;
	spec->start_gear = 1;
	spec->shift_time = 0.5;
	if (kind == LRG_GEARBOX_KIND_AUTOMATIC)
	{
		ratios = by_itself;
		spec->n_forward = G_N_ELEMENTS (by_itself);
		spec->reverse[0] = 3.295;
		spec->shift_time = 0.35;
		spec->n_points = G_N_ELEMENTS (speed_ratio);
		memcpy (spec->speed_ratio, speed_ratio, sizeof speed_ratio);
		memcpy (spec->slip_k, slip_k, sizeof slip_k);
		memcpy (spec->torque_ratio, torque_ratio, sizeof torque_ratio);
		spec->lockup_gear = 2;
	}
	else if (kind == LRG_GEARBOX_KIND_DUAL_CLUTCH)
		spec->shift_time = 0.2;
	else if (kind == LRG_GEARBOX_KIND_SEQUENTIAL)
		spec->shift_time = 0.08;
	else if (kind == LRG_GEARBOX_KIND_SINGLE)
	{
		spec->n_forward = 1;
		spec->n_reverse = 0;
		spec->reverse[0] = 0.0;
		spec->shift_time = 0.0;
	}
	for (i = 0; i < spec->n_forward; i++)
	{
		spec->forward[i] = ratios[i];
		spec->efficiency[i] = 0.96;
	}
	if (kind == LRG_GEARBOX_KIND_SINGLE)
		spec->forward[0] = 1.0;
	spec->efficiency_reverse = 0.94;
	lrg_combustion_spec_init (&engine, LRG_COMBUSTION_KIND_PETROL);
	lrg_gearbox_spec_fit (spec, &engine);
}

void
lrg_gearbox_spec_fit (LrgGearboxSpec          *spec,
                      const LrgCombustionSpec *engine)
{
	const gboolean diesel = engine != NULL && engine->kind == LRG_COMBUSTION_KIND_DIESEL;
	gdouble        most = 0.0;
	gdouble        most_power = 0.0;
	gdouble        power_rpm = 0.0;
	gdouble        stall;
	guint          i;

	g_return_if_fail (spec != NULL);
	g_return_if_fail (engine != NULL);
	g_return_if_fail (engine->n_points >= 2 && engine->n_points <= LRG_COMBUSTION_POINTS);

	for (i = 0; i < engine->n_points; i++)
	{
		most = MAX (most, engine->curve_torque[i]);
		if (engine->curve_torque[i] * engine->curve_rpm[i] > most_power)
		{
			most_power = engine->curve_torque[i] * engine->curve_rpm[i];
			power_rpm = engine->curve_rpm[i];
		}
	}
	/* where drivers and gearboxes of common cars shift: guesses, by turns of the idle */
	spec->idle_rpm = engine->idle_rpm;
	spec->limit_rpm = engine->limit_rpm;
	spec->capacity = 1.6 * most;
	spec->down_rpm[0] = 1.4 * spec->idle_rpm;
	spec->up_rpm[0] = (diesel ? 2.2 : 2.5) * spec->idle_rpm;
	spec->up_rpm[1] = MAX (MIN (power_rpm, 0.96 * spec->limit_rpm), 1.1 * spec->up_rpm[0]);
	spec->down_rpm[1] = CLAMP (0.52 * spec->up_rpm[1], 1.2 * spec->down_rpm[0], 0.9 * spec->up_rpm[1]);
	spec->launch_rpm = MAX (spec->idle_rpm + 0.33 * (spec->limit_rpm - spec->idle_rpm), 1.2 * spec->idle_rpm);
	spec->lockup_rpm = 1.6 * spec->idle_rpm;
	/* held at a standstill with the pedal down the engine comes to about that */
	stall = (diesel ? 2.4 : 2.7) * spec->idle_rpm;
	spec->converter_k = stall * RPM / sqrt (MAX (lrg_combustion_spec_get_torque (engine, stall), 1e-3));
}

gdouble
lrg_gearbox_spec_get_ratio (const LrgGearboxSpec *spec,
                            gint                  gear)
{
	g_return_val_if_fail (spec != NULL, 0.0);

	if (gear >= 1 && gear <= (gint) MIN (spec->n_forward, LRG_GEARBOX_FORWARD))
		return spec->forward[gear - 1];
	if (gear <= -1 && gear >= -(gint) MIN (spec->n_reverse, LRG_GEARBOX_REVERSE))
		return -spec->reverse[-gear - 1];
	return 0.0;
}

void
lrg_gearbox_spec_get_links (const LrgGearboxSpec *spec,
                            guint                 crank,
                            guint                 input,
                            guint                 output,
                            LrgDriveLink         *clutch_link,
                            LrgDriveLink         *gear_link)
{
	g_return_if_fail (spec != NULL);
	g_return_if_fail (clutch_link != NULL);
	g_return_if_fail (gear_link != NULL);

	memset (clutch_link, 0, sizeof *clutch_link);
	memset (gear_link, 0, sizeof *gear_link);
	clutch_link->kind = LRG_DRIVE_LINK_CLUTCH;
	clutch_link->a = crank;
	clutch_link->b = input;
	clutch_link->ratio = 1.0;
	clutch_link->most = spec->kind == LRG_GEARBOX_KIND_SINGLE ? 0.0 : spec->capacity;
	gear_link->kind = LRG_DRIVE_LINK_GEAR;
	gear_link->a = input;
	gear_link->b = output;
	gear_link->ratio = 1.0 / MAX (spec->forward[0], 1e-6);
	/* what an automatic holds its gears with bears all that its converter makes */
	if (spec->kind == LRG_GEARBOX_KIND_AUTOMATIC)
		gear_link->most = 1.25 * spec->capacity * MAX (spec->torque_ratio[0], 1.0);
}

/* The ratio of a gear as its shafts have it; a motor turns the other way by itself. */
static gdouble
get_ratio (const LrgGearboxSpec *spec,
           gint                  gear)
{
	if (gear == -1 && spec->n_reverse == 0 && spec->kind == LRG_GEARBOX_KIND_SINGLE)
		return spec->forward[0];
	return lrg_gearbox_spec_get_ratio (spec, gear);
}

/* ==========================================================================
 * Which gear
 * ========================================================================== */

/* The engine's rpm at this speed of the output shaft with a gear in. */
static gdouble
get_rpm (const LrgGearbox *self,
         gint              gear)
{
	return self->now.output * get_ratio (&self->spec, gear) / RPM;
}

/* Up by itself, or down. */
static void
pick (LrgGearbox *self,
      gint        gear,
      gdouble     load,
      gboolean    pulls)
{
	Now       *now = &self->now;
	const gint was = now->gear;

	if (gear > was)
	{
		now->since_up = 0.0;
		now->left = gear;
	}
	else if (pulls)
	{
		/* a gear that it could not hold it leaves alone for a while, and longer each time
		 * when it had only just taken it */
		if (now->left == was && now->since_up < SOON)
			now->leave_for = CLAMP (2.0 * now->leave_for, LEAVE, LEAVE_MOST);
		now->leave = MAX (now->leave_for, LEAVE_LEAST);
		now->leave_load = load;
		now->left = was;
	}
	now->coming = gear;
}

static void
look_for_gear (LrgGearbox            *self,
               const LrgGearboxInput *see)
{
	const LrgGearboxSpec *spec = &self->spec;
	Now                  *now = &self->now;
	const gint            last = (gint) spec->n_forward;
	const gboolean        kick = see->throttle > KICK;
	const gdouble         load = kick ? 1.0 : now->load;
	const gdouble         up = mix (spec->up_rpm[0], spec->up_rpm[1], load);
	const gdouble         down = mix (spec->down_rpm[0], spec->down_rpm[1], load);
	const gdouble         rpm = get_rpm (self, now->gear);
	gint                  gear;
	gint                  found = 0;

	/* as good as standing */
	if (rpm < 0.5 * spec->idle_rpm)
	{
		if (now->gear > (gint) spec->start_gear)
			now->coming = (gint) spec->start_gear;
		return;
	}
	/* where somebody else picks the gears it only keeps the engine alive */
	if (now->mode != LRG_GEARBOX_MODE_DRIVE || now->keep > 0.0)
	{
		if (now->gear > 1 && rpm < 1.1 * spec->idle_rpm && now->rest >= REST)
			now->coming = now->gear - 1;
		else if (now->mode == LRG_GEARBOX_MODE_DRIVE && now->gear < last && rpm > 0.99 * spec->limit_rpm)
			now->coming = now->gear + 1;
		return;
	}
	if (now->gear < last && see->brake < 0.05 && now->rest >= REST && rpm > up)
	{
		/* with a light foot over one gear when that is not too low */
		for (gear = now->gear + 1; gear <= MIN (last, now->gear + (load < 0.5 ? 2 : 1)); gear++)
			if (get_rpm (self, gear) > 1.1 * down)
				found = gear;
		if (found != 0 && now->leave > 0.0 && found >= now->left)
			found = now->left - 1 > now->gear ? now->left - 1 : 0;
		/* no farther in this one */
		if (found == 0 && rpm > spec->up_rpm[1] && get_rpm (self, now->gear + 1) > 1.2 * spec->idle_rpm)
			found = now->gear + 1;
		if (found != 0)
			pick (self, found, load, FALSE);
	}
	else if (now->gear > 1 && rpm < down && !(now->launching && now->gear <= (gint) spec->start_gear) && now->rest >= (kick ? 0.3 : REST))
	{
		/* only as far as it would not shift up again at once; with the pedal down as far
		 * as that goes */
		for (gear = now->gear - 1; gear >= 1 && get_rpm (self, gear) < 0.92 * up; gear--)
		{
			found = gear;
			if (!kick && get_rpm (self, gear) > 1.1 * down)
				break;
		}
		if (found == 0 && rpm < 1.15 * spec->idle_rpm)
			found = now->gear - 1;
		if (found != 0)
			pick (self, found, load, see->throttle > 0.1 && see->brake < 0.05);
	}
}

/* The gear to begin in at the speed it has. */
static gint
get_first (LrgGearbox *self)
{
	const gint last = (gint) self->spec.n_forward;
	gint       gear = (gint) self->spec.start_gear;

	while (gear < last && get_rpm (self, gear) > self->spec.up_rpm[0] && get_rpm (self, gear + 1) > 1.1 * self->spec.down_rpm[0])
		gear++;
	return gear;
}

/* ==========================================================================
 * Changing it
 * ========================================================================== */

/* Whether the engine is driven or drives against the way it rolls. */
static gboolean
is_against (const LrgGearbox *self,
            gint              gear)
{
	return (gear > 0 && self->now.output < -SLOW) || (gear < 0 && self->now.output > SLOW);
}

static void
put_in (LrgGearbox *self,
        gdouble     from)
{
	Now *now = &self->now;

	now->gear = now->coming;
	now->phase = COMES_BACK;
	now->time = from * self->spec.shift_time;
	now->locked = FALSE;
	now->launching = works_clutch (&self->spec) && get_rpm (self, now->gear) < 0.95 * self->spec.idle_rpm;
}

static void
change (LrgGearbox            *self,
        const LrgGearboxInput *see,
        gdouble                seconds)
{
	const LrgGearboxSpec *spec = &self->spec;
	Now                  *now = &self->now;
	const gboolean        by_hand = !works_clutch (spec) && (spec->kind == LRG_GEARBOX_KIND_MANUAL || spec->kind == LRG_GEARBOX_KIND_SEQUENTIAL);
	const gboolean        under_load = spec->kind == LRG_GEARBOX_KIND_AUTOMATIC || spec->kind == LRG_GEARBOX_KIND_DUAL_CLUTCH;
	const gdouble         whole = spec->shift_time;
	const gdouble         wanted = now->output * get_ratio (spec, now->coming);
	gdouble               until;

	now->grinds = FALSE;
	if (now->coming == 0 || is_against (self, now->coming))
	{
		/* no gear: at once, and what is against the way it rolls waits */
		now->gear = 0;
		now->phase = STAYS;
		now->time = 0.0;
		return;
	}
	if (spec->kind == LRG_GEARBOX_KIND_SINGLE)
	{
		now->gear = now->coming;
		return;
	}
	if (now->coming != now->gear && (now->phase == STAYS || now->phase == COMES_BACK))
	{
		now->phase = by_hand ? CHANGES : LETS_GO;
		now->time = 0.0;
	}
	else if (now->coming == now->gear && now->phase == LETS_GO)
		now->phase = STAYS;
	if (now->phase == STAYS)
	{
		now->rest += seconds;
		return;
	}
	now->time += seconds;
	if (now->phase == LETS_GO)
	{
		const gboolean down = now->gear != 0 && ABS (now->coming) < ABS (now->gear);

		if (now->time < LET_GO * whole)
			return;
		if (under_load)
		{
			/* two clutches bring the engine up before the lower gear is taken */
			if (spec->kind == LRG_GEARBOX_KIND_DUAL_CLUTCH && down && see->crank_speed < 0.96 * wanted && now->time < MATCHED * whole)
				return;
			put_in (self, whole > 0.0 ? now->time / whole : 1.0);
			if (spec->kind == LRG_GEARBOX_KIND_DUAL_CLUTCH)
				now->clutch = MIN (now->clutch, EASED);
			return;
		}
		now->phase = CHANGES;
	}
	if (now->phase == CHANGES)
	{
		until = by_hand ? 1.0 : LET_GO + (spec->kind == LRG_GEARBOX_KIND_SEQUENTIAL ? BETWEEN_RACE : BETWEEN);
		now->gear = 0;
		if (now->time < until * whole)
			return;
		if (by_hand && see->clutch < 0.5 && fabs (see->input_speed - wanted) > 3.0 + 0.05 * fabs (wanted))
		{
			now->grinds = TRUE;
			now->time = until * whole;
			return;
		}
		put_in (self, until);
	}
	if (now->phase == COMES_BACK && now->time >= whole)
	{
		now->phase = STAYS;
		now->rest = 0.0;
	}
}

/* ==========================================================================
 * Clutch and converter
 * ========================================================================== */

static gdouble
go_to (gdouble value,
       gdouble target,
       gdouble most)
{
	return value < target ? MIN (value + most, target) : MAX (value - most, target);
}

static void
work_clutch (LrgGearbox            *self,
             const LrgGearboxInput *see,
             gdouble                seconds)
{
	const LrgGearboxSpec *spec = &self->spec;
	Now                  *now = &self->now;
	const gdouble         idle = spec->idle_rpm * RPM;
	const gdouble         slip = see->crank_speed - see->input_speed;
	const gdouble         whole = MAX (spec->shift_time, 1e-3);

	if (spec->kind == LRG_GEARBOX_KIND_SINGLE)
	{
		now->clutch = 1.0;
		now->locked = TRUE;
		return;
	}
	if (spec->kind == LRG_GEARBOX_KIND_AUTOMATIC)
	{
		/* its lock-up, never in the way of a shift, and open when all is wanted that the
		 * converter can add */
		const gboolean can = spec->lockup_gear > 0 && now->gear >= (gint) spec->lockup_gear && (now->phase == STAYS || now->phase == COMES_BACK) &&
		                     see->throttle < 0.98;

		if (!can || see->input_speed < 0.85 * spec->lockup_rpm * RPM)
			now->locked = FALSE;
		else if (see->input_speed > spec->lockup_rpm * RPM && see->input_speed > 0.8 * see->crank_speed)
			now->locked = TRUE;
		now->clutch = go_to (now->clutch, now->locked ? 1.0 : 0.0, seconds / (now->locked ? 0.5 : 0.05));
		return;
	}
	if (!works_clutch (spec))
	{
		/* a pedal: it bites from 0.8 of its way to 0.2 */
		const gdouble closed = CLAMP ((0.8 - see->clutch) / 0.6, 0.0, 1.0);

		now->clutch = closed * closed * (3.0 - 2.0 * closed);
		now->locked = now->clutch > 0.0 && fabs (slip) < 1.0;
		return;
	}
	if (now->gear == 0)
	{
		/* a race car shifts with it closed; others let go, or stay open */
		now->locked = FALSE;
		now->clutch = spec->kind == LRG_GEARBOX_KIND_SEQUENTIAL && now->phase != STAYS ? 1.0 : go_to (now->clutch, 0.0, seconds / (LET_GO * whole));
		return;
	}
	if (now->phase == LETS_GO && spec->kind != LRG_GEARBOX_KIND_SEQUENTIAL)
	{
		const gdouble target = spec->kind == LRG_GEARBOX_KIND_MANUAL ? 0.0 : ABS (now->coming) < ABS (now->gear) ? GEARS_EASED : 1.0;

		if (target < now->clutch)
			now->clutch = go_to (now->clutch, target, seconds / (LET_GO * whole));
		return;
	}

	if (see->input_speed < 0.85 * idle)
	{
		now->locked = FALSE;
		now->launching = TRUE;
	}
	else if (see->input_speed >= 0.95 * idle && (now->launching ? slip <= 1.0 + 0.03 * see->crank_speed : fabs (slip) <= 1.0 + 0.03 * see->crank_speed))
	{
		now->locked = TRUE;
		now->launching = FALSE;
	}
	if (now->launching)
	{
		/* closed by the speed of the engine: it lets go of one that comes near its idle.
		 * The more pedal the faster that is let turn */
		const gdouble from = 1.03 * idle;
		const gdouble to = MAX (mix (1.3 * idle, spec->launch_rpm * RPM, see->throttle), 1.08 * idle);
		const gdouble way = CLAMP ((see->crank_speed - from) / (to - from), 0.0, 1.0);

		now->clutch = MIN (way * way, now->clutch + seconds / 0.2);
	}
	else
		now->clutch = go_to (now->clutch, 1.0, seconds / (now->locked ? 0.1 : MAX ((1.0 - LET_GO - BETWEEN) * whole, 0.02)));
}

/* How much its pump takes for each (rad/s)^2 by the speed ratio, and how much more its
 * turbine has, each with what it changes by. */
static void
look_up (const LrgGearboxSpec *spec,
         gdouble               ratio,
         gdouble              *takes,
         gdouble              *takes_slope,
         gdouble              *more,
         gdouble              *more_slope)
{
	const guint   last = spec->n_points - 1;
	const gdouble one = 1.0 / (spec->converter_k * spec->converter_k);
	guint         i;

	ratio = CLAMP (ratio, 0.0, 1.0);
	if (ratio >= spec->speed_ratio[last])
	{
		/* from there to where nothing passes any more */
		const gdouble at_last = one / (spec->slip_k[last] * spec->slip_k[last]);

		*takes_slope = -at_last / (1.0 - spec->speed_ratio[last]);
		*takes = (ratio - 1.0) * *takes_slope;
		*more = MIN (spec->torque_ratio[last], 1.0);
		*more_slope = 0.0;
		return;
	}
	for (i = 1; ratio > spec->speed_ratio[i]; i++)
		;
	{
		const gdouble way = spec->speed_ratio[i] - spec->speed_ratio[i - 1];
		const gdouble a = one / (spec->slip_k[i - 1] * spec->slip_k[i - 1]);
		const gdouble b = one / (spec->slip_k[i] * spec->slip_k[i]);

		*takes_slope = (b - a) / way;
		*takes = a + *takes_slope * (ratio - spec->speed_ratio[i - 1]);
		*more_slope = (spec->torque_ratio[i] - spec->torque_ratio[i - 1]) / way;
		*more = spec->torque_ratio[i - 1] + *more_slope * (ratio - spec->speed_ratio[i - 1]);
	}
}

static void
work_converter (const LrgGearboxSpec  *spec,
                const LrgGearboxInput *see,
                LrgGearboxOutput      *is)
{
	const gdouble pump = MAX (see->crank_speed, 0.0);
	const gdouble turbine = MAX (see->input_speed, 0.0);
	gdouble       takes;
	gdouble       takes_slope;
	gdouble       more;
	gdouble       more_slope;

	if (pump <= 0.0 && turbine <= 0.0)
		return;
	if (pump >= turbine)
	{
		look_up (spec, turbine / pump, &takes, &takes_slope, &more, &more_slope);
		is->pump_torque = takes * pump * pump;
		is->pump_slope = MAX (2.0 * takes * pump - takes_slope * turbine, 0.0);
		is->turbine_torque = more * is->pump_torque;
		is->turbine_slope = see->input_speed > 0.0 ? MIN (pump * (more_slope * takes + more * takes_slope), 0.0) : 0.0;
	}
	else
	{
		/* driven by the car it is a plain coupling that takes as much the other way (a
		 * guess: it is somewhat looser) */
		look_up (spec, pump / turbine, &takes, &takes_slope, &more, &more_slope);
		is->pump_torque = -takes * turbine * turbine;
		is->pump_slope = MAX (-takes_slope * turbine, 0.0);
		is->turbine_torque = is->pump_torque;
		is->turbine_slope = MIN (-(2.0 * takes * turbine - takes_slope * pump), 0.0);
	}
	is->converter_heat = is->pump_torque * see->crank_speed - is->turbine_torque * see->input_speed;
}

/* What it asks of the engine while it changes gear. */
static void
ask_engine (const LrgGearbox      *self,
            const LrgGearboxInput *see,
            LrgGearboxOutput      *is)
{
	const LrgGearboxSpec *spec = &self->spec;
	const Now            *now = &self->now;
	const gdouble         wanted = now->output * get_ratio (spec, now->coming);
	const gboolean        up = now->phase == COMES_BACK ? see->crank_speed > 1.03 * wanted : ABS (now->coming) > ABS (now->gear);

	/* somebody who works the clutch works the pedal as well */
	if (now->phase == STAYS || !picks_gears (spec) || now->launching)
		return;
	if (now->phase == COMES_BACK)
	{
		if (up && spec->kind != LRG_GEARBOX_KIND_MANUAL)
			is->cut = 0.3;
		return;
	}
	if (spec->kind == LRG_GEARBOX_KIND_AUTOMATIC || (spec->kind == LRG_GEARBOX_KIND_DUAL_CLUTCH && (up || now->gear == 0)))
		return;
	if (now->phase == LETS_GO && spec->kind != LRG_GEARBOX_KIND_DUAL_CLUTCH)
	{
		is->cut = now->gear != 0 ? 1.0 : 0.0;
		return;
	}
	/* nothing is joined: to the speed of the gear that comes */
	if (wanted < 1.1 * spec->idle_rpm * RPM)
		is->throttle = 0.0;
	else if (see->crank_speed > 1.01 * wanted)
	{
		is->throttle = 0.0;
		is->cut = 1.0;
	}
	else
		is->throttle = CLAMP ((wanted - see->crank_speed) / (0.1 * wanted), 0.0, 1.0);
}

void
lrg_gearbox_step (LrgGearbox            *self,
                  const LrgGearboxInput *input,
                  gdouble                seconds,
                  LrgGearboxOutput      *out)
{
	const LrgGearboxSpec *spec;
	Now                  *now;
	LrgGearboxInput       see;
	LrgGearboxOutput      is;

	g_return_if_fail (LRG_IS_GEARBOX (self));
	g_return_if_fail (input != NULL);

	spec = &self->spec;
	now = &self->now;
	see.crank_speed = get_from (input->crank_speed, -MOST_SPEED, MOST_SPEED);
	see.input_speed = get_from (input->input_speed, -MOST_SPEED, MOST_SPEED);
	see.output_speed = get_from (input->output_speed, -MOST_SPEED, MOST_SPEED);
	see.throttle = get_from (input->throttle, 0.0, 1.0);
	see.brake = get_from (input->brake, 0.0, 1.0);
	see.clutch = get_from (input->clutch, 0.0, 1.0);
	seconds = isfinite (seconds) ? CLAMP (seconds, 0.0, MOST_STEP) : 0.0;

	now->output = see.output_speed;
	/* more pedal counts at once, less of it only after a second */
	now->load = see.throttle > now->load ? see.throttle : now->load + (see.throttle - now->load) * seconds / (1.0 + seconds);
	now->keep = MAX (now->keep - seconds, 0.0);
	now->leave = MAX (now->leave - seconds, 0.0);
	if (see.throttle < now->leave_load - 0.15)
		now->leave = 0.0;
	now->since_up = MIN (now->since_up + seconds, 1e6);
	/* after a minute without a mistake it trusts itself again */
	if (now->leave <= 0.0 && now->since_up > 60.0)
		now->leave_for = 0.0;

	if (now->moved)
	{
		now->moved = FALSE;
		if (now->mode == LRG_GEARBOX_MODE_REVERSE)
			now->coming = now->coming < 0 ? now->coming : spec->n_reverse > 0 || spec->kind == LRG_GEARBOX_KIND_SINGLE ? -1 : 0;
		else if (now->mode == LRG_GEARBOX_MODE_DRIVE || now->mode == LRG_GEARBOX_MODE_MANUAL)
			now->coming = now->coming > 0 ? now->coming : get_first (self);
		else
			now->coming = 0;
	}
	if (now->phase == STAYS && now->gear > 0 && now->coming == now->gear && picks_gears (spec) &&
	    (now->mode == LRG_GEARBOX_MODE_DRIVE ||
	     (now->mode == LRG_GEARBOX_MODE_MANUAL && (spec->kind == LRG_GEARBOX_KIND_AUTOMATIC || spec->kind == LRG_GEARBOX_KIND_DUAL_CLUTCH))))
		look_for_gear (self, &see);
	change (self, &see, seconds);
	work_clutch (self, &see, seconds);

	memset (&is, 0, sizeof is);
	is.crank_speed = see.crank_speed;
	is.input_speed = see.input_speed;
	is.throttle = see.throttle;
	is.ratio = get_ratio (spec, now->gear);
	is.efficiency = now->gear > 0 ? spec->efficiency[now->gear - 1] : now->gear < 0 ? spec->efficiency_reverse : 1.0;
	is.clutch = now->clutch;
	now->gears = now->gear == 0 ? 0.0 : 1.0;
	if (spec->kind == LRG_GEARBOX_KIND_AUTOMATIC)
	{
		if (now->phase == COMES_BACK && spec->shift_time > 0.0)
			now->gears = mix (GEARS_EASED, 1.0, CLAMP ((now->time / spec->shift_time - LET_GO) / (1.0 - LET_GO), 0.0, 1.0));
		work_converter (spec, &see, &is);
	}
	is.gears = now->gears;
	ask_engine (self, &see, &is);
	is.gear = now->gear;
	is.coming = now->coming;
	is.mode = now->mode;
	is.shifting = now->gear != now->coming || now->phase != STAYS;
	is.locked = now->locked;
	is.grinds = now->grinds;
	is.park = now->mode == LRG_GEARBOX_MODE_PARK && fabs (see.output_speed) < SLOW;
	is.backwards = now->gear < 0 && spec->n_reverse == 0;
	self->last = is;
	if (out != NULL)
		*out = is;
}

void
lrg_gearbox_read (LrgGearbox       *self,
                  LrgGearboxOutput *out)
{
	g_return_if_fail (LRG_IS_GEARBOX (self));
	g_return_if_fail (out != NULL);

	*out = self->last;
}

gboolean
lrg_gearbox_output_feed (const LrgGearboxOutput *output,
                         LrgDriveTrain          *train,
                         guint                   crank,
                         guint                   clutch_link,
                         guint                   input,
                         guint                   gear_link)
{
	LrgDriveShaft   shaft;
	LrgDriveReading gears;

	g_return_val_if_fail (output != NULL, FALSE);
	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (train), FALSE);

	if (!lrg_drive_train_set_engaged (train, clutch_link, output->clutch) || !lrg_drive_train_set_engaged (train, gear_link, output->gears) ||
	    !lrg_drive_train_read (train, gear_link, &gears) || (output->ratio != 0.0 && !lrg_drive_train_set_ratio (train, gear_link, 1.0 / output->ratio)))
		return FALSE;
	if (!lrg_drive_train_get_shaft (train, crank, &shaft))
		return FALSE;
	shaft.torque = -(output->pump_torque - output->pump_slope * output->crank_speed);
	shaft.drag = output->pump_slope;
	if (!lrg_drive_train_set_shaft (train, crank, &shaft) || !lrg_drive_train_get_shaft (train, input, &shaft))
		return FALSE;
	shaft.torque = output->turbine_torque - output->turbine_slope * output->input_speed;
	shaft.drag = -output->turbine_slope;
	/* what the teeth lose goes by what they carried in the last step, as in the train */
	shaft.friction = output->gears > 0.0 ? (1.0 / MAX (output->efficiency, 0.5) - 1.0) * fabs (gears.torque) : 0.0;
	return lrg_drive_train_set_shaft (train, input, &shaft);
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_gearbox_class_init (LrgGearboxClass *klass)
{
	(void) klass;
}

static void
lrg_gearbox_init (LrgGearbox *self)
{
	lrg_gearbox_spec_init (&self->spec, LRG_GEARBOX_KIND_MANUAL);
	self->now.mode = LRG_GEARBOX_MODE_NEUTRAL;
	self->now.protects = TRUE;
	self->now.launching = TRUE;
	self->now.since_up = 1e6;
	self->last.mode = LRG_GEARBOX_MODE_NEUTRAL;
	self->last.efficiency = 1.0;
}

/* Takes a spec that was checked; what it does not use is nothing. */
static void
take_spec (LrgGearbox           *self,
           const LrgGearboxSpec *spec)
{
	guint i;

	self->spec = *spec;
	self->spec.automatic_clutch = spec->automatic_clutch != FALSE;
	for (i = spec->n_forward; i < LRG_GEARBOX_FORWARD; i++)
		self->spec.forward[i] = self->spec.efficiency[i] = 0.0;
	for (i = spec->n_reverse; i < LRG_GEARBOX_REVERSE; i++)
		self->spec.reverse[i] = 0.0;
	if (spec->kind != LRG_GEARBOX_KIND_AUTOMATIC)
	{
		self->spec.n_points = 0;
		self->spec.converter_k = 0.0;
	}
	for (i = self->spec.n_points; i < LRG_GEARBOX_POINTS; i++)
		self->spec.speed_ratio[i] = self->spec.slip_k[i] = self->spec.torque_ratio[i] = 0.0;
}

LrgGearbox *
lrg_gearbox_new (const LrgGearboxSpec  *spec,
                 GError               **error)
{
	LrgGearbox *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_gearbox_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_GEARBOX, NULL);
	take_spec (self, spec);
	return self;
}

void
lrg_gearbox_get_spec (LrgGearbox     *self,
                      LrgGearboxSpec *out)
{
	g_return_if_fail (LRG_IS_GEARBOX (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

static gboolean
is_there (const LrgGearboxSpec *spec,
          gint                  gear)
{
	return gear == 0 || get_ratio (spec, gear) != 0.0;
}

gboolean
lrg_gearbox_set_spec (LrgGearbox            *self,
                      const LrgGearboxSpec  *spec,
                      GError               **error)
{
	Now *now;

	g_return_val_if_fail (LRG_IS_GEARBOX (self), FALSE);
	g_return_val_if_fail (spec != NULL, FALSE);

	if (!lrg_gearbox_spec_check (spec, error))
		return FALSE;
	take_spec (self, spec);
	now = &self->now;
	if (!is_there (&self->spec, now->gear) || !is_there (&self->spec, now->coming))
	{
		now->gear = now->coming = 0;
		now->phase = STAYS;
		now->time = 0.0;
		now->moved = TRUE;
	}
	return TRUE;
}

void
lrg_gearbox_set_mode (LrgGearbox     *self,
                      LrgGearboxMode  mode)
{
	g_return_if_fail (LRG_IS_GEARBOX (self));
	g_return_if_fail ((guint) mode <= LRG_GEARBOX_MODE_MANUAL);

	if (self->now.mode == mode)
		return;
	self->now.mode = mode;
	self->now.moved = TRUE;
	self->now.keep = 0.0;
}

LrgGearboxMode
lrg_gearbox_get_mode (LrgGearbox *self)
{
	g_return_val_if_fail (LRG_IS_GEARBOX (self), LRG_GEARBOX_MODE_NEUTRAL);

	return self->now.mode;
}

static gboolean
would_break (LrgGearbox *self,
             gint        gear)
{
	return self->now.protects && fabs (get_rpm (self, gear)) > self->spec.limit_rpm;
}

gboolean
lrg_gearbox_select_gear (LrgGearbox *self,
                         gint        gear)
{
	Now *now;

	g_return_val_if_fail (LRG_IS_GEARBOX (self), FALSE);

	now = &self->now;
	if (gear == 0)
	{
		lrg_gearbox_set_mode (self, LRG_GEARBOX_MODE_NEUTRAL);
		return TRUE;
	}
	if (!is_there (&self->spec, gear) || is_against (self, gear) || would_break (self, gear))
		return FALSE;
	if (gear < 0)
		now->mode = LRG_GEARBOX_MODE_REVERSE;
	else if (now->mode != LRG_GEARBOX_MODE_DRIVE)
		now->mode = LRG_GEARBOX_MODE_MANUAL;
	else
		now->keep = KEEP;
	now->moved = FALSE;
	now->coming = gear;
	return TRUE;
}

gboolean
lrg_gearbox_shift (LrgGearbox *self,
                   gint        gears)
{
	gint from;
	gint to;

	g_return_val_if_fail (LRG_IS_GEARBOX (self), FALSE);

	from = self->now.coming;
	/* the lever stands at a gear that no step has seen yet */
	if (self->now.moved || from == 0 || gears == 0 || gears < -LRG_GEARBOX_FORWARD || gears > LRG_GEARBOX_FORWARD)
		return FALSE;
	to = from > 0 ? from + gears : from - gears;
	/* not through neutral */
	if (to == 0 || (to > 0) != (from > 0))
		return FALSE;
	return lrg_gearbox_select_gear (self, to);
}

void
lrg_gearbox_set_protected (LrgGearbox *self,
                           gboolean    on)
{
	g_return_if_fail (LRG_IS_GEARBOX (self));

	self->now.protects = on != FALSE;
}

gboolean
lrg_gearbox_get_protected (LrgGearbox *self)
{
	g_return_val_if_fail (LRG_IS_GEARBOX (self), FALSE);

	return self->now.protects;
}

/* ==========================================================================
 * State
 * ========================================================================== */

#define N_NUMBERS 128
#define N_FLAGS   12
#define N_COUNTS  14

static const gchar *
lrg_gearbox_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "gearbox";
}

/* All numbers that are kept, one after the other. */
static guint
list_numbers (LrgGearboxSpec    *spec,
              Now               *now,
              LrgGearboxOutput  *last,
              gdouble          **out)
{
	guint n = 0;
	guint i;

	for (i = 0; i < LRG_GEARBOX_FORWARD; i++)
	{
		out[n++] = &spec->forward[i];
		out[n++] = &spec->efficiency[i];
	}
	for (i = 0; i < LRG_GEARBOX_REVERSE; i++)
		out[n++] = &spec->reverse[i];
	for (i = 0; i < LRG_GEARBOX_POINTS; i++)
	{
		out[n++] = &spec->speed_ratio[i];
		out[n++] = &spec->slip_k[i];
		out[n++] = &spec->torque_ratio[i];
	}
	for (i = 0; i < 2; i++)
	{
		out[n++] = &spec->up_rpm[i];
		out[n++] = &spec->down_rpm[i];
	}
	out[n++] = &spec->efficiency_reverse;
	out[n++] = &spec->shift_time;
	out[n++] = &spec->capacity;
	out[n++] = &spec->idle_rpm;
	out[n++] = &spec->limit_rpm;
	out[n++] = &spec->launch_rpm;
	out[n++] = &spec->converter_k;
	out[n++] = &spec->lockup_rpm;
	out[n++] = &now->time;
	out[n++] = &now->clutch;
	out[n++] = &now->gears;
	out[n++] = &now->load;
	out[n++] = &now->rest;
	out[n++] = &now->keep;
	out[n++] = &now->since_up;
	out[n++] = &now->leave;
	out[n++] = &now->leave_for;
	out[n++] = &now->leave_load;
	out[n++] = &now->output;
	out[n++] = &last->ratio;
	out[n++] = &last->efficiency;
	out[n++] = &last->clutch;
	out[n++] = &last->gears;
	out[n++] = &last->pump_torque;
	out[n++] = &last->pump_slope;
	out[n++] = &last->turbine_torque;
	out[n++] = &last->turbine_slope;
	out[n++] = &last->crank_speed;
	out[n++] = &last->input_speed;
	out[n++] = &last->converter_heat;
	out[n++] = &last->throttle;
	out[n++] = &last->cut;
	g_assert (n <= N_NUMBERS);
	return n;
}

static guint
list_flags (LrgGearboxSpec    *spec,
            Now               *now,
            LrgGearboxOutput  *last,
            gboolean         **out)
{
	guint n = 0;

	out[n++] = &spec->automatic_clutch;
	out[n++] = &now->moved;
	out[n++] = &now->locked;
	out[n++] = &now->launching;
	out[n++] = &now->protects;
	out[n++] = &now->grinds;
	out[n++] = &last->shifting;
	out[n++] = &last->locked;
	out[n++] = &last->grinds;
	out[n++] = &last->park;
	out[n++] = &last->backwards;
	g_assert (n <= N_FLAGS);
	return n;
}

static void
lrg_gearbox_save_state (LrgSimStateful *stateful,
                        LrgStateBuffer *buffer)
{
	LrgGearbox  *self = LRG_GEARBOX (stateful);
	const gint32 counts[N_COUNTS] = {
		(gint32) self->spec.kind, (gint32) self->spec.n_forward, (gint32) self->spec.n_reverse, (gint32) self->spec.start_gear, (gint32) self->spec.n_points,
		(gint32) self->spec.lockup_gear, self->now.gear, self->now.coming, self->now.left, (gint32) self->now.phase, (gint32) self->now.mode,
		self->last.gear, self->last.coming, (gint32) self->last.mode
	};
	gdouble     *numbers[N_NUMBERS];
	gboolean    *flags[N_FLAGS];
	const guint  n = list_numbers (&self->spec, &self->now, &self->last, numbers);
	const guint  n_flags = list_flags (&self->spec, &self->now, &self->last, flags);
	guint32      bits = 0;
	guint        i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	for (i = 0; i < n_flags; i++)
		bits |= *flags[i] ? 1u << i : 0;
	lrg_state_buffer_write_uint32 (buffer, bits);
	for (i = 0; i < N_COUNTS; i++)
		lrg_state_buffer_write_int32 (buffer, counts[i]);
	for (i = 0; i < n; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
}

static gboolean
is_now_sane (const LrgGearboxSpec *spec,
             const Now            *now)
{
	return is_there (spec, now->gear) && is_there (spec, now->coming) && now->left >= 0 && now->left <= LRG_GEARBOX_FORWARD &&
	       (guint) now->phase <= COMES_BACK && (guint) now->mode <= LRG_GEARBOX_MODE_MANUAL && is_from (now->time, 0.0, 1e6) &&
	       is_from (now->clutch, 0.0, 1.0) && is_from (now->gears, 0.0, 1.0) && is_from (now->load, 0.0, 1.0) && is_from (now->rest, 0.0, 1e12) &&
	       is_from (now->keep, 0.0, KEEP) && is_from (now->since_up, 0.0, 1e6) && is_from (now->leave, 0.0, LEAVE_MOST) &&
	       is_from (now->leave_for, 0.0, LEAVE_MOST) && is_from (now->leave_load, 0.0, 1.0) && is_from (now->output, -MOST_SPEED, MOST_SPEED);
}

static gboolean
lrg_gearbox_load_state (LrgSimStateful  *stateful,
                        LrgStateBuffer  *buffer,
                        GError         **error)
{
	LrgGearbox       *self = LRG_GEARBOX (stateful);
	LrgGearboxSpec    spec;
	LrgGearboxOutput  last;
	Now               now;
	gint32            counts[N_COUNTS] = { 0 };
	gdouble          *numbers[N_NUMBERS];
	gboolean         *flags[N_FLAGS];
	guint32           version;
	guint32           bits;
	gboolean          sane;
	guint             n;
	guint             i;

	/* all of it is read and looked at before any of it counts */
	memset (&spec, 0, sizeof spec);
	memset (&last, 0, sizeof last);
	memset (&now, 0, sizeof now);
	version = lrg_state_buffer_read_uint32 (buffer);
	bits = lrg_state_buffer_read_uint32 (buffer);
	n = list_flags (&spec, &now, &last, flags);
	for (i = 0; i < n; i++)
		*flags[i] = (bits >> i & 1u) != 0;
	sane = bits >> n == 0;
	for (i = 0; i < N_COUNTS; i++)
	{
		counts[i] = lrg_state_buffer_read_int32 (buffer);
		sane = sane && counts[i] >= -LRG_GEARBOX_REVERSE && counts[i] <= LRG_GEARBOX_FORWARD;
	}
	n = list_numbers (&spec, &now, &last, numbers);
	for (i = 0; i < n; i++)
	{
		*numbers[i] = lrg_state_buffer_read_double (buffer);
		sane = sane && fabs (*numbers[i]) <= 1e60;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	/* the first of them are never below 0 */
	for (i = 0; i < 6; i++)
		sane = sane && counts[i] >= 0;
	sane = sane && counts[9] >= 0 && counts[10] >= 0 && counts[13] >= 0 && counts[13] <= LRG_GEARBOX_MODE_MANUAL;
	if (sane)
	{
		spec.kind = (LrgGearboxKind) counts[0];
		spec.n_forward = (guint) counts[1];
		spec.n_reverse = (guint) counts[2];
		spec.start_gear = (guint) counts[3];
		spec.n_points = (guint) counts[4];
		spec.lockup_gear = (guint) counts[5];
		now.gear = counts[6];
		now.coming = counts[7];
		now.left = counts[8];
		now.phase = (Phase) counts[9];
		now.mode = (LrgGearboxMode) counts[10];
		last.gear = counts[11];
		last.coming = counts[12];
		last.mode = (LrgGearboxMode) counts[13];
		sane = lrg_gearbox_spec_check (&spec, NULL) && is_now_sane (&spec, &now);
	}
	if (!sane || version != STATE_VERSION)
	{
		g_set_error (error, LRG_GEARBOX_ERROR, LRG_GEARBOX_ERROR_STATE, "The state of a gearbox is damaged, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	self->spec = spec;
	self->now = now;
	self->last = last;
	return TRUE;
}

static void
lrg_gearbox_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_gearbox_get_state_id;
	iface->save_state = lrg_gearbox_save_state;
	iface->load_state = lrg_gearbox_load_state;
}

/* ==========================================================================
 * Another setup
 * ========================================================================== */

/* A setup changes no number of gears, so the one that is in is there too. */
void
_lrg_gearbox_take_over (LrgGearbox *self,
                        LrgGearbox *was)
{
	self->now = was->now;
	self->last = was->last;
}
