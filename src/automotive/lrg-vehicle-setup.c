/* lrg-vehicle-setup.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What there is to set follows from the vehicle: make_list () says what it has and between
 * what bounds, and tune () puts what somebody has set where it belongs.  Numbers are in the
 * units that people set cars up in, and the files too.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../graphics/lrg-terrain-asset-private.h"
#include "lrg-vehicle-setup.h"
#include "lrg-vehicle-setup-private.h"

#define DEGREES (180.0 / G_PI)

typedef struct
{
	LrgVehicleSetupItem is;         /* its strings are interned */
	gboolean            set;
	gdouble             value;
} Item;

struct _LrgVehicleSetup
{
	GObject             parent_instance;
	LrgMotorVehicleDef *def;
	gchar              *name;
	GArray             *items;
};

G_DEFINE_FINAL_TYPE (LrgVehicleSetup, lrg_vehicle_setup, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-vehicle-setup-error-quark, lrg_vehicle_setup_error)

enum
{
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static const gchar *const split_choices[] = { "open", "limited", "locked", NULL };
static const gchar *const centre_choices[] = { "open", "limited", "locked", "coupling", NULL };
static const gchar *const switch_choices[] = { "off", "on", NULL };

#define ITEM(self, i) (&g_array_index ((self)->items, Item, i))

/* ==========================================================================
 * What there is to set
 * ========================================================================== */

/* 1, 2 or 5 and noughts, about a fiftieth of @size: one click of a knob */
static gdouble
get_step (gdouble size)
{
	gdouble step = 1.0;

	size = MAX (fabs (size), 1e-6) / 50.0;
	while (step > size)
		step /= 10.0;
	while (step * 10.0 <= size)
		step *= 10.0;
	return size >= 5.0 * step ? 5.0 * step : size >= 2.0 * step ? 2.0 * step : step;
}

static void
add (LrgVehicleSetup *self,
     const gchar     *name,
     const gchar     *group,
     const gchar     *label,
     const gchar     *unit,
     gdouble          usual,
     gdouble          least,
     gdouble          most,
     gdouble          step)
{
	Item item;

	memset (&item, 0, sizeof item);
	item.is.name = g_intern_string (name);
	item.is.group = g_intern_string (group);
	item.is.label = g_intern_string (label);
	item.is.unit = g_intern_string (unit);
	item.is.usual = usual;
	/* what a file says is good, also where nobody would think of it */
	item.is.least = MIN (least, usual);
	item.is.most = MAX (most, usual);
	item.is.step = step;
	item.value = usual;
	g_array_append_val (self->items, item);
}

/* From @low to @high times what is usual. */
static void
add_share (LrgVehicleSetup *self,
           const gchar     *name,
           const gchar     *group,
           const gchar     *label,
           const gchar     *unit,
           gdouble          usual,
           gdouble          low,
           gdouble          high)
{
	const gdouble step = get_step (usual);

	/* the + 0.0 makes 0 of -0 */
	add (self, name, group, label, unit, usual, ceil (low * usual / step - 1e-9) * step + 0.0, floor (high * usual / step + 1e-9) * step, step);
}

static void
add_choice (LrgVehicleSetup    *self,
            const gchar        *name,
            const gchar        *group,
            const gchar        *label,
            const gchar *const *choices,
            guint               usual)
{
	add (self, name, group, label, "", usual, 0.0, g_strv_length ((gchar **) choices) - 1.0, 1.0);
	ITEM (self, self->items->len - 1)->is.choices = choices;
}

/* A differential.  One that is not a limited one has no numbers of that, so it gets those of
 * a common one, by the weight that drives through it: 1800 N m, 60 N m and 0.4 at 1400 kg
 * are guesses for a road car. */
static void
fill_sharing (LrgMotorSharing *sharing,
              gdouble          mass)
{
	if (sharing->kind == LRG_MOTOR_SPLIT_LIMITED)
		return;
	if (sharing->kind != LRG_MOTOR_SPLIT_COUPLING || sharing->most <= 0.0)
		sharing->most = 10.0 * floor (180.0 * mass / 1400.0 + 0.5);
	sharing->preload = 5.0 * floor (12.0 * mass / 1400.0 + 0.5);
	sharing->bias = 0.4;
}

static void
add_sharing (LrgVehicleSetup       *self,
             const gchar           *of,
             const gchar           *group,
             const LrgMotorSharing *file,
             gdouble                mass,
             const gchar *const    *choices)
{
	g_autofree gchar *kind = g_strconcat (of, "/sharing", NULL);
	g_autofree gchar *preload = g_strconcat (of, "/preload", NULL);
	g_autofree gchar *lock = g_strconcat (of, "/lock", NULL);
	g_autofree gchar *most = g_strconcat (of, "/most", NULL);
	LrgMotorSharing   is = *file, common = *file;

	fill_sharing (&is, mass);
	common.kind = LRG_MOTOR_SPLIT_OPEN;
	fill_sharing (&common, mass);
	add_choice (self, kind, group, "Differential", choices, (guint) is.kind);
	/* a limited one whose file does not say how much holds nothing: 0 stays its usual value,
	 * and the bounds are those of a common one */
	if (is.preload > 0.0)
		add_share (self, preload, group, "Lock without load", "N m", is.preload, 0.0, 8.0);
	else
		add (self, preload, group, "Lock without load", "N m", 0.0, 0.0, 8.0 * common.preload, get_step (common.preload));
	add (self, lock, group, "Lock under load", "%", 100.0 * is.bias, 0.0, 100.0, 1.0);
	if (is.most > 0.0)
		add_share (self, most, group, "Lock at most", "N m", is.most, 0.1, 3.0);
	else
		add (self, most, group, "Lock at most", "N m", 0.0, 0.0, 3.0 * common.most, get_step (common.most));
}

static const gchar *
get_axle_group (guint i,
                guint n)
{
	static const gchar *const later[] = { "Axle 1", "Axle 2", "Axle 3", "Axle 4", "Axle 5", "Axle 6", "Axle 7", "Axle 8" };

	if (n == 2)
		return i == 0 ? "Front axle" : "Rear axle";
	return later[MIN (i, G_N_ELEMENTS (later) - 1)];
}

static void
add_axle (LrgVehicleSetup        *self,
          const LrgMotorAxleSpec *axle,
          guint                   i,
          guint                   n,
          gdouble                 mass)
{
	const LrgSuspensionSpec *springs = &axle->suspension;
	const gchar             *group = get_axle_group (i, n);
	const gdouble            rate = springs->rate * 1e-3, radius = axle->tire.rim_radius + axle->tire.sidewall;
	const gdouble            pressure = axle->pressure > 0.0 ? axle->pressure : axle->tire.nominal_pressure;
	const gdouble            lower = floor (100.0 * MIN (0.2 * radius, 0.6 * springs->travel_up)) * 10.0;
	const gdouble            higher = floor (100.0 * MIN (0.2 * radius, 0.6 * springs->travel_down)) * 10.0;
	gchar                    name[32];

#define NAME(what) (g_snprintf (name, sizeof name, "axle:%u/" what, i), name)
	add_share (self, NAME ("spring"), group, "Springs", "N/mm", rate, 0.4, 3.0);
	add_share (self, NAME ("bump"), group, "Dampers, bump", "N s/m", springs->bump, 0.3, 3.0);
	add_share (self, NAME ("rebound"), group, "Dampers, rebound", "N s/m", springs->rebound, 0.3, 3.0);
	/* without a bar one can be put in, up to one as stiff as the springs */
	if (springs->anti_roll > 0.0)
		add_share (self, NAME ("bar"), group, "Anti-roll bar", "N/mm", springs->anti_roll * 1e-3, 0.0, 3.0);
	else
		add (self, NAME ("bar"), group, "Anti-roll bar", "N/mm", 0.0, 0.0, floor (rate), get_step (rate));
	add (self, NAME ("camber"), group, "Camber", "\302\260", springs->camber * DEGREES, -6.0, 3.0, 0.1);
	add (self, NAME ("toe"), group, "Toe-in", "\302\260", springs->toe * DEGREES, -1.5, 1.5, 0.05);
	add_share (self, NAME ("pressure"), group, "Tire pressure", "kPa", pressure, 0.4, 1.6);
	add (self, NAME ("height"), group, "Ride height", "mm", 0.0, -lower, higher, 5.0);
	if (axle->driven)
	{
		(void) NAME ("");
		name[strlen (name) - 1] = '\0';
		add_sharing (self, name, group, &axle->sharing, mass, split_choices);
	}
#undef NAME
}

/* What the brakes of an axle hold, both sides. */
static gdouble
get_brakes (const LrgMotorVehicleSpec *spec)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < spec->n_axles; i++)
		sum += spec->axles[i].brake;
	return sum;
}

static gint
find_driven (const LrgMotorVehicleSpec *spec,
             guint                     *n)
{
	gint first = -1;
	guint i;

	*n = 0;
	for (i = 0; i < spec->n_axles; i++)
		if (spec->axles[i].driven)
		{
			first = first < 0 ? (gint) i : first;
			(*n)++;
		}
	return first;
}

static gdouble
find_most_steer (const LrgMotorVehicleSpec *spec)
{
	gdouble most = 0.0;
	guint   i;

	for (i = 0; i < spec->n_axles; i++)
		most = MAX (most, fabs (spec->axles[i].steer));
	return most;
}

static void
make_list (LrgVehicleSetup *self)
{
	LrgMotorVehicleSpec spec;
	LrgDriveAidsSpec    aids;
	const gdouble       mass = lrg_motor_vehicle_def_get_mass (self->def, NULL, NULL);
	gdouble             brakes, share, steer;
	guint               i, n_driven;
	gint                driven;

	lrg_motor_vehicle_def_get_spec (self->def, &spec);
	lrg_motor_vehicle_def_get_aids (self->def, &aids);
	driven = find_driven (&spec, &n_driven);
	if (spec.power == LRG_MOTOR_POWER_COMBUSTION || spec.power == LRG_MOTOR_POWER_HYBRID)
	{
		add (self, "engine/torque", "Engine", "Torque", "%", 100.0, 50.0, 150.0, 1.0);
		add (self, "engine/low", "Engine", "Torque at low revs", "%", 100.0, 70.0, 130.0, 1.0);
		add (self, "engine/high", "Engine", "Torque at high revs", "%", 100.0, 70.0, 130.0, 1.0);
		add_share (self, "engine/limiter", "Engine", "Limiter", "rpm", spec.engine.limit_rpm, 0.8, 1.2);
	}
	if (spec.power == LRG_MOTOR_POWER_ELECTRIC || spec.power == LRG_MOTOR_POWER_HYBRID)
	{
		add (self, "motor/torque", "Motor", "Torque", "%", 100.0, 50.0, 150.0, 1.0);
		add (self, "motor/recover", "Motor", "Recovers with the brake pedal", "%", 100.0 * spec.motor.recover, 0.0, 100.0, 1.0);
		add (self, "motor/coast", "Motor", "Recovers without a pedal", "%", 100.0 * spec.motor.coast, 0.0, 60.0, 1.0);
	}
	if (driven >= 0 && spec.power != LRG_MOTOR_POWER_NONE)
	{
		add_share (self, "gearbox/final", "Gearbox", "Final drive", "", spec.axles[driven].ratio, 0.5, 2.0);
		for (i = 0; spec.gearbox.kind != LRG_GEARBOX_KIND_SINGLE && i < spec.gearbox.n_forward; i++)
		{
			g_autofree gchar *name = g_strdup_printf ("gearbox/ratio:%u", i + 1);
			g_autofree gchar *label = g_strdup_printf ("Gear %u", i + 1);

			add_share (self, name, "Gearbox", label, "", spec.gearbox.forward[i], 0.5, 2.0);
		}
		if (spec.gearbox.kind != LRG_GEARBOX_KIND_SINGLE)
			add_share (self, "gearbox/shift-time", "Gearbox", "Time to shift", "s", spec.gearbox.shift_time, 0.3, 2.0);
	}
	if (n_driven > 1)
		add_sharing (self, "centre", "Centre", &spec.centre, mass, centre_choices);
	for (i = 0; i < spec.n_axles; i++)
		add_axle (self, &spec.axles[i], i, spec.n_axles, mass);
	brakes = get_brakes (&spec);
	if (brakes > 0.0)
	{
		add (self, "brakes/force", "Brakes", "Force", "%", 100.0, 50.0, 150.0, 1.0);
		share = 100.0 * spec.axles[0].brake / brakes;
		if (spec.n_axles > 1 && share > 1.0 && share < 99.0)
			add (self, "brakes/balance", "Brakes", "Share of the first axle", "%", share, MAX (ceil (share - 25.0), 1.0), MIN (floor (share + 25.0), 99.0), 0.5);
	}
	steer = find_most_steer (&spec) * DEGREES;
	if (steer > 0.0)
	{
		add (self, "steering/angle", "Steering", "Angle at the stop", "\302\260", steer, ceil (0.5 * steer), MIN (floor (1.6 * steer), 65.0), 0.5);
		add_share (self, "steering/time", "Steering", "Time from stop to stop", "s", spec.steer_time, 0.3, 3.0);
		add (self, "steering/ackermann", "Steering", "Ackermann", "%", 100.0 * spec.ackermann, 0.0, 100.0, 5.0);
	}
	if (spec.power != LRG_MOTOR_POWER_NONE)
	{
		/* a wing on a car with fenders has 1 to 3 m2 */
		add (self, "air/front", "Air", "Pressed down in front", "m\302\262", 0.0 - spec.lift_front, -0.5, 3.0, 0.01);
		add (self, "air/rear", "Air", "Pressed down behind", "m\302\262", 0.0 - spec.lift_rear, -0.5, 3.0, 0.01);
		add_share (self, "air/drag", "Air", "Drag area", "m\302\262", spec.drag_area, 0.6, 2.5);
		add_choice (self, "aids/anti-lock", "Aids", "Anti-lock brakes", switch_choices, aids.anti_lock ? 1 : 0);
		add_choice (self, "aids/traction", "Aids", "Traction control", switch_choices, aids.traction ? 1 : 0);
		add_choice (self, "aids/stability", "Aids", "Stability control", switch_choices, aids.stability ? 1 : 0);
		add_choice (self, "aids/launch", "Aids", "Launch control", switch_choices, aids.launch ? 1 : 0);
		add (self, "aids/steer-help", "Aids", "Help with the steering", "%", 100.0 * aids.steer_help, 0.0, 100.0, 5.0);
		add (self, "aids/brake-slip", "Aids", "Slip of braked wheels", "%", 100.0 * aids.brake_slip, 3.0, 50.0, 1.0);
		add (self, "aids/drive-slip", "Aids", "Slip of driven wheels", "%", 100.0 * aids.drive_slip, 3.0, 100.0, 1.0);
		add (self, "aids/launch-rpm", "Aids", "Revs of launch control", "rpm", aids.launch_rpm, 500.0, 12000.0, 100.0);
	}
}

/* ==========================================================================
 * Putting it in
 * ========================================================================== */

/* Whether @name is set, and to what. */
static gboolean
has (LrgVehicleSetup *self,
     const gchar     *name,
     gdouble         *value)
{
	const gint i = lrg_vehicle_setup_find (self, name);

	if (i < 0)
		return FALSE;
	*value = ITEM (self, i)->value;
	return ITEM (self, i)->set;
}

static void
tune_engine (LrgVehicleSetup     *self,
             LrgMotorVehicleSpec *spec)
{
	LrgCombustionSpec *engine = &spec->engine;
	LrgGearboxSpec    *gearbox = &spec->gearbox;
	gdouble            all = 100.0, low = 100.0, high = 100.0, value, was = 0.0, is = 0.0;
	gboolean           any;
	guint              i;

	any = has (self, "engine/torque", &all);
	any = has (self, "engine/low", &low) || any;
	any = has (self, "engine/high", &high) || any;
	for (i = 0; any && i < engine->n_points; i++)
	{
		const gdouble from = engine->curve_rpm[0], to = engine->curve_rpm[engine->n_points - 1];
		const gdouble way = (engine->curve_rpm[i] - from) / (to - from);

		was = MAX (was, engine->curve_torque[i]);
		engine->curve_torque[i] *= all / 100.0 * (low + (high - low) * way) / 100.0;
		is = MAX (is, engine->curve_torque[i]);
	}
	/* a clutch that holds it comes with it */
	if (is > was)
		gearbox->capacity *= is / was;
	if (has (self, "engine/limiter", &value))
	{
		gearbox->limit_rpm *= value / engine->limit_rpm;
		engine->limit_rpm = value;
		/* a gearbox that shifts by itself does so before that */
		gearbox->up_rpm[1] = MIN (gearbox->up_rpm[1], 0.96 * gearbox->limit_rpm);
		gearbox->down_rpm[1] = MIN (gearbox->down_rpm[1], 0.9 * gearbox->up_rpm[1]);
		gearbox->launch_rpm = MIN (gearbox->launch_rpm, gearbox->limit_rpm);
	}
}

static void
tune_sharing (LrgVehicleSetup *self,
              const gchar     *of,
              LrgMotorSharing *sharing,
              gdouble          mass)
{
	g_autofree gchar *kind = g_strconcat (of, "/sharing", NULL);
	g_autofree gchar *preload = g_strconcat (of, "/preload", NULL);
	g_autofree gchar *lock = g_strconcat (of, "/lock", NULL);
	g_autofree gchar *most = g_strconcat (of, "/most", NULL);
	gdouble           value;

	if (has (self, kind, &value) && value != (gdouble) sharing->kind)
	{
		fill_sharing (sharing, mass);
		sharing->kind = (LrgMotorSplit) (gint) value;
	}
	if (has (self, preload, &value))
		sharing->preload = value;
	if (has (self, lock, &value))
		sharing->bias = value / 100.0;
	if (has (self, most, &value))
		sharing->most = value;
}

static void
tune_axle (LrgVehicleSetup  *self,
           LrgMotorAxleSpec *axle,
           guint             i,
           gdouble           mass)
{
	g_autofree gchar *of = g_strdup_printf ("axle:%u", i);
	const struct
	{
		const gchar *what;
		gdouble     *number;
		gdouble      unit;
	} rows[] = {
		{ "spring", &axle->suspension.rate, 1e3 },
		{ "bump", &axle->suspension.bump, 1.0 },
		{ "rebound", &axle->suspension.rebound, 1.0 },
		{ "bar", &axle->suspension.anti_roll, 1e3 },
		{ "camber", &axle->suspension.camber, 1.0 / DEGREES },
		{ "toe", &axle->suspension.toe, 1.0 / DEGREES },
		{ "pressure", &axle->pressure, 1.0 }
	};
	guint k;

	for (k = 0; k < G_N_ELEMENTS (rows); k++)
	{
		g_autofree gchar *name = g_strconcat (of, "/", rows[k].what, NULL);
		gdouble           value;

		if (has (self, name, &value))
			*rows[k].number = value * rows[k].unit;
	}
	if (axle->driven)
		tune_sharing (self, of, &axle->sharing, mass);
}

/* Hubs that sit higher in the body let it down.  Where they are is only known of a vehicle
 * that was made, as it follows from its tires. */
static gboolean
tune_height (LrgVehicleSetup      *self,
             LrgMotorVehicleSpec  *spec,
             GError              **error)
{
	g_autoptr(LrgMotorVehicle) made = NULL;
	LrgMotorVehicleSpec        is;
	guint                      i;

	for (i = 0; i < spec->n_axles; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("axle:%u/height", i);
		gdouble           value;

		if (!has (self, name, &value))
			continue;
		if (made == NULL)
		{
			made = lrg_motor_vehicle_new (spec, error);
			if (made == NULL)
				return FALSE;
			lrg_motor_vehicle_get_spec (made, &is);
		}
		spec->axles[i].height = MAX (is.axles[i].height - value * 1e-3, 1e-3);
	}
	return TRUE;
}

static void
tune_aids (LrgVehicleSetup  *self,
           LrgDriveAidsSpec *aids)
{
	const struct
	{
		const gchar *name;
		gboolean    *on;
	} switches[] = {
		{ "aids/anti-lock", &aids->anti_lock },
		{ "aids/traction", &aids->traction },
		{ "aids/stability", &aids->stability },
		{ "aids/launch", &aids->launch }
	};
	const struct
	{
		const gchar *name;
		gdouble     *number;
		gdouble      unit;
	} numbers[] = {
		{ "aids/steer-help", &aids->steer_help, 0.01 },
		{ "aids/brake-slip", &aids->brake_slip, 0.01 },
		{ "aids/drive-slip", &aids->drive_slip, 0.01 },
		{ "aids/launch-rpm", &aids->launch_rpm, 1.0 }
	};
	gdouble value;
	guint   i;

	for (i = 0; i < G_N_ELEMENTS (switches); i++)
		if (has (self, switches[i].name, &value))
			*switches[i].on = value != 0.0;
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		if (has (self, numbers[i].name, &value))
			*numbers[i].number = value * numbers[i].unit;
}

static gboolean
tune (LrgVehicleSetup      *self,
      LrgMotorVehicleSpec  *spec,
      LrgDriveAidsSpec     *aids,
      GError              **error)
{
	const gdouble mass = lrg_motor_vehicle_def_get_mass (self->def, NULL, NULL);
	gdouble       value;
	guint         i, n_driven;
	const gint    driven = find_driven (spec, &n_driven);

	tune_engine (self, spec);
	if (has (self, "motor/torque", &value))
	{
		spec->motor.peak_torque *= value / 100.0;
		spec->motor.peak_power *= value / 100.0;
	}
	if (has (self, "motor/recover", &value))
		spec->motor.recover = value / 100.0;
	if (has (self, "motor/coast", &value))
		spec->motor.coast = value / 100.0;
	if (has (self, "gearbox/final", &value))
	{
		const gdouble by = value / spec->axles[driven].ratio;

		/* they all belong to one shaft */
		for (i = 0; i < spec->n_axles; i++)
			if (spec->axles[i].driven)
				spec->axles[i].ratio *= by;
	}
	for (i = 0; i < spec->gearbox.n_forward; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("gearbox/ratio:%u", i + 1);

		if (has (self, name, &value))
			spec->gearbox.forward[i] = value;
	}
	if (has (self, "gearbox/shift-time", &value))
		spec->gearbox.shift_time = value;
	if (n_driven > 1)
		tune_sharing (self, "centre", &spec->centre, mass);
	for (i = 0; i < spec->n_axles; i++)
		tune_axle (self, &spec->axles[i], i, mass);
	if (has (self, "brakes/force", &value))
		for (i = 0; i < spec->n_axles; i++)
			spec->axles[i].brake *= value / 100.0;
	/* together they hold what they held */
	if (has (self, "brakes/balance", &value))
	{
		const gdouble before = 100.0 * spec->axles[0].brake / get_brakes (spec);

		for (i = 0; i < spec->n_axles; i++)
			spec->axles[i].brake *= i == 0 ? value / before : (100.0 - value) / (100.0 - before);
	}
	if (has (self, "steering/angle", &value))
	{
		const gdouble by = value / (find_most_steer (spec) * DEGREES);

		for (i = 0; i < spec->n_axles; i++)
			spec->axles[i].steer *= by;
	}
	if (has (self, "steering/time", &value))
		spec->steer_time = value;
	if (has (self, "steering/ackermann", &value))
		spec->ackermann = value / 100.0;
	if (has (self, "air/front", &value))
		spec->lift_front = -value;
	if (has (self, "air/rear", &value))
		spec->lift_rear = -value;
	if (has (self, "air/drag", &value))
		spec->drag_area = value;
	tune_aids (self, aids);
	return tune_height (self, spec, error);
}

LrgMotorVehicleDef *
lrg_vehicle_setup_apply (LrgVehicleSetup  *self,
                         GError          **error)
{
	g_autoptr(GError)   local = NULL;
	LrgMotorVehicleDef *made;
	LrgMotorVehicleSpec spec;
	LrgDriveAidsSpec    aids;

	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (lrg_vehicle_setup_get_n_set (self) == 0)
		return g_object_ref (self->def);
	lrg_motor_vehicle_def_get_spec (self->def, &spec);
	lrg_motor_vehicle_def_get_aids (self->def, &aids);
	made = tune (self, &spec, &aids, &local) ? _lrg_motor_vehicle_def_tune (self->def, &spec, &aids, &local) : NULL;
	if (made == NULL)
		g_set_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_VEHICLE, "These values make no vehicle together: %s", local->message);
	return made;
}

/* ==========================================================================
 * Values
 * ========================================================================== */

guint
lrg_vehicle_setup_get_n_items (LrgVehicleSetup *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), 0);

	return self->items->len;
}

gboolean
lrg_vehicle_setup_get_item (LrgVehicleSetup     *self,
                            guint                i,
                            LrgVehicleSetupItem *out)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	if (i >= self->items->len)
		return FALSE;
	*out = ITEM (self, i)->is;
	return TRUE;
}

gint
lrg_vehicle_setup_find (LrgVehicleSetup *self,
                        const gchar     *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), -1);
	g_return_val_if_fail (name != NULL, -1);

	for (i = 0; i < self->items->len; i++)
		if (g_str_equal (ITEM (self, i)->is.name, name))
			return (gint) i;
	return -1;
}

static Item *
look_up (LrgVehicleSetup  *self,
         const gchar      *name,
         GError          **error)
{
	const gint i = lrg_vehicle_setup_find (self, name);

	if (i >= 0)
		return ITEM (self, i);
	g_set_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_KEY, "This vehicle has no \"%s\" that can be set", name);
	return NULL;
}

gdouble
lrg_vehicle_setup_get_value (LrgVehicleSetup *self,
                             const gchar     *name)
{
	const gint i = lrg_vehicle_setup_find (self, name);

	return i >= 0 ? ITEM (self, i)->value : 0.0;
}

gboolean
lrg_vehicle_setup_set_value (LrgVehicleSetup  *self,
                             const gchar      *name,
                             gdouble           value,
                             GError          **error)
{
	Item   *item;
	gdouble slack;

	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	item = look_up (self, name, error);
	if (item == NULL)
		return FALSE;
	/* three tenths are no tenth three times */
	slack = 1e-9 * (item->is.most - item->is.least);
	if (!(value >= item->is.least - slack && value <= item->is.most + slack))
	{
		g_set_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_VALUE, "%s is %g, and has to be %g to %g%s%s", name, value, item->is.least,
		             item->is.most, *item->is.unit != '\0' ? " " : "", item->is.unit);
		return FALSE;
	}
	if (item->is.choices != NULL && value != floor (value))
	{
		g_set_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_VALUE, "%s is %g, and has to be the number of a choice", name, value);
		return FALSE;
	}
	value = CLAMP (value, item->is.least, item->is.most);
	if (value == item->value)
		return TRUE;
	item->value = value;
	item->set = value != item->is.usual;
	g_signal_emit (self, signals[SIGNAL_CHANGED], 0, item->is.name);
	return TRUE;
}

/* As few digits as bring the same number back. */
static gchar *
write_number (gdouble value)
{
	gchar text[G_ASCII_DTOSTR_BUF_SIZE], format[8];
	guint digits;

	for (digits = 4; digits <= 17; digits++)
	{
		g_snprintf (format, sizeof format, "%%.%ug", digits);
		(void) g_ascii_formatd (text, sizeof text, format, value);
		if (g_ascii_strtod (text, NULL) == value)
			break;
	}
	return g_strdup (text);
}

gchar *
lrg_vehicle_setup_get_text (LrgVehicleSetup *self,
                            const gchar     *name)
{
	const gint  i = lrg_vehicle_setup_find (self, name);
	const Item *item;

	if (i < 0)
		return NULL;
	item = ITEM (self, i);
	return item->is.choices != NULL ? g_strdup (item->is.choices[(guint) item->value]) : write_number (item->value);
}

gboolean
lrg_vehicle_setup_set_text (LrgVehicleSetup  *self,
                            const gchar      *name,
                            const gchar      *text,
                            GError          **error)
{
	Item   *item;
	gchar  *end = NULL;
	gdouble value;
	guint   i;

	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);
	g_return_val_if_fail (text != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	item = look_up (self, name, error);
	if (item == NULL)
		return FALSE;
	if (item->is.choices == switch_choices)
	{
		if (g_str_equal (text, "true") || g_str_equal (text, "yes"))
			text = switch_choices[1];
		else if (g_str_equal (text, "false") || g_str_equal (text, "no"))
			text = switch_choices[0];
	}
	for (i = 0; item->is.choices != NULL && item->is.choices[i] != NULL; i++)
		if (g_str_equal (item->is.choices[i], text))
			return lrg_vehicle_setup_set_value (self, name, i, error);
	if (item->is.choices != NULL)
	{
		g_autofree gchar *all = g_strjoinv (", ", (gchar **) item->is.choices);

		g_set_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_VALUE, "%s is \"%s\", and has to be one of %s", name, text, all);
		return FALSE;
	}
	value = g_ascii_strtod (text, &end);
	if (end == text || *end != '\0')
	{
		g_set_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_VALUE, "%s is \"%s\", and has to be a number", name, text);
		return FALSE;
	}
	return lrg_vehicle_setup_set_value (self, name, value, error);
}

gboolean
lrg_vehicle_setup_is_set (LrgVehicleSetup *self,
                          const gchar     *name)
{
	const gint i = lrg_vehicle_setup_find (self, name);

	return i >= 0 && ITEM (self, i)->set;
}

guint
lrg_vehicle_setup_get_n_set (LrgVehicleSetup *self)
{
	guint i, n = 0;

	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), 0);

	for (i = 0; i < self->items->len; i++)
		n += ITEM (self, i)->set ? 1 : 0;
	return n;
}

void
lrg_vehicle_setup_reset (LrgVehicleSetup *self,
                         const gchar     *name)
{
	gboolean any = FALSE;
	guint    i;

	g_return_if_fail (LRG_IS_VEHICLE_SETUP (self));

	for (i = 0; i < self->items->len; i++)
	{
		Item *item = ITEM (self, i);

		if (!item->set || (name != NULL && !g_str_equal (item->is.name, name)))
			continue;
		item->set = FALSE;
		item->value = item->is.usual;
		any = TRUE;
	}
	if (any)
		g_signal_emit (self, signals[SIGNAL_CHANGED], 0, name);
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static gboolean
read_values (LrgVehicleSetup *self,
             TerrainReader   *rd,
             YamlNode        *node)
{
	YamlMapping *map;
	guint        i;

	if (!_lrg_terrain_rd_mapping (rd, node, "/values", &map))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		g_autofree gchar *path = g_strdup_printf ("/values/%s", key);
		g_autoptr(GError) wrong = NULL;
		const gchar      *text;

		if (!_lrg_terrain_rd_string (rd, yaml_mapping_get_value (map, i), path, &text))
			return FALSE;
		if (!lrg_vehicle_setup_set_text (self, key, text, &wrong))
		{
			rd->code = wrong->code;
			return _lrg_terrain_rd_fail (rd, path, "%s", wrong->message);
		}
	}
	return TRUE;
}

static gboolean
read_setup (LrgVehicleSetup *self,
            TerrainReader   *rd,
            YamlNode        *root)
{
	g_autoptr(LrgMotorVehicleDef) makes = NULL;
	g_autoptr(GError)             wrong = NULL;
	const gchar                  *text, *is = lrg_motor_vehicle_def_get_name (self->def);
	YamlMapping                  *map;
	guint                         i, version;

	if (!_lrg_terrain_rd_mapping (rd, root, "", &map))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *node = yaml_mapping_get_value (map, i);
		g_autofree gchar *path = g_strconcat ("/", key, NULL);

		if (g_str_equal (key, "version"))
		{
			if (!_lrg_terrain_rd_uint (rd, node, path, 1, LRG_VEHICLE_SETUP_FORMAT_VERSION, &version))
				return FALSE;
		}
		else if (g_str_equal (key, "name"))
		{
			if (!_lrg_terrain_rd_string (rd, node, path, &text))
				return FALSE;
			lrg_vehicle_setup_set_name (self, text);
		}
		else if (g_str_equal (key, "vehicle"))
		{
			if (!_lrg_terrain_rd_string (rd, node, path, &text))
				return FALSE;
			if (g_strcmp0 (text, is) == 0)
				continue;
			rd->code = LRG_VEHICLE_SETUP_ERROR_VEHICLE;
			return _lrg_terrain_rd_fail (rd, path, "it is for \"%s\", and this is \"%s\"; without this key it is for any", text, is != NULL ? is : "");
		}
		else if (g_str_equal (key, "values"))
		{
			if (!read_values (self, rd, node))
				return FALSE;
		}
		else
			return _lrg_terrain_rd_fail (rd, path, "unknown key");
	}
	makes = lrg_vehicle_setup_apply (self, &wrong);
	if (makes != NULL)
		return TRUE;
	rd->code = LRG_VEHICLE_SETUP_ERROR_VEHICLE;
	return _lrg_terrain_rd_fail (rd, "/values", "%s", wrong->message);
}

LrgVehicleSetup *
lrg_vehicle_setup_new_from_data (LrgMotorVehicleDef  *def,
                                 const gchar         *data,
                                 gssize               length,
                                 const gchar         *source,
                                 GError             **error)
{
	g_autoptr(LrgVehicleSetup) self = NULL;
	g_autoptr(YamlParser)      parser = yaml_parser_new ();
	g_autoptr(GError)          local = NULL;
	TerrainReader              rd;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (def), NULL);
	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	rd.source = source != NULL ? source : "<data>";
	rd.domain = LRG_VEHICLE_SETUP_ERROR;
	rd.code = LRG_VEHICLE_SETUP_ERROR_FILE;
	rd.error = error;
	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_FILE, "%s: %s", rd.source, local->message);
		return NULL;
	}
	self = lrg_vehicle_setup_new (def);
	if (!read_setup (self, &rd, yaml_parser_get_root (parser)))
		return NULL;
	return g_steal_pointer (&self);
}

LrgVehicleSetup *
lrg_vehicle_setup_new_from_file (LrgMotorVehicleDef  *def,
                                 const gchar         *path,
                                 GError             **error)
{
	g_autofree gchar *data = NULL;
	gsize             length;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (def), NULL);
	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, &length, error))
		return NULL;
	return lrg_vehicle_setup_new_from_data (def, data, (gssize) length, path, error);
}

/* "@text" between quotes, on one line */
static void
write_text (GString     *out,
            const gchar *key,
            const gchar *text)
{
	g_string_append_printf (out, "%s: \"", key);
	for (; *text != '\0'; text++)
	{
		if (*text == '"' || *text == '\\')
			g_string_append_c (out, '\\');
		g_string_append_c (out, (guchar) *text < 0x20 ? ' ' : *text);
	}
	g_string_append (out, "\"\n");
}

gchar *
lrg_vehicle_setup_write (LrgVehicleSetup *self)
{
	GString     *out;
	const gchar *vehicle;
	guint        i;

	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), NULL);

	out = g_string_new ("version: 1\n");
	if (self->name != NULL)
		write_text (out, "name", self->name);
	vehicle = lrg_motor_vehicle_def_get_name (self->def);
	if (vehicle != NULL)
		write_text (out, "vehicle", vehicle);
	if (lrg_vehicle_setup_get_n_set (self) == 0)
		g_string_append (out, "values: {}\n");
	else
		g_string_append (out, "values:\n");
	for (i = 0; i < self->items->len; i++)
		if (ITEM (self, i)->set)
		{
			g_autofree gchar *text = lrg_vehicle_setup_get_text (self, ITEM (self, i)->is.name);

			g_string_append_printf (out, "  %s: %s\n", ITEM (self, i)->is.name, text);
		}
	return g_string_free (out, FALSE);
}

gboolean
lrg_vehicle_setup_save (LrgVehicleSetup  *self,
                        const gchar      *path,
                        GError          **error)
{
	g_autofree gchar *text = NULL;

	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	text = lrg_vehicle_setup_write (self);
	return g_file_set_contents (path, text, -1, error);
}

/* ==========================================================================
 * The class
 * ========================================================================== */

LrgMotorVehicleDef *
lrg_vehicle_setup_get_def (LrgVehicleSetup *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), NULL);

	return self->def;
}

const gchar *
lrg_vehicle_setup_get_name (LrgVehicleSetup *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), NULL);

	return self->name;
}

void
lrg_vehicle_setup_set_name (LrgVehicleSetup *self,
                            const gchar     *name)
{
	gchar *next;

	g_return_if_fail (LRG_IS_VEHICLE_SETUP (self));

	next = g_strdup (name);
	g_free (self->name);
	self->name = next;
}

LrgVehicleSetup *
lrg_vehicle_setup_new (LrgMotorVehicleDef *def)
{
	LrgVehicleSetup *self;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (def), NULL);

	self = g_object_new (LRG_TYPE_VEHICLE_SETUP, NULL);
	self->def = g_object_ref (_lrg_motor_vehicle_def_get_base (def));
	make_list (self);
	return self;
}

LrgVehicleSetup *
lrg_vehicle_setup_copy (LrgVehicleSetup *self)
{
	LrgVehicleSetup *next;
	guint            i;

	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (self), NULL);

	next = lrg_vehicle_setup_new (self->def);
	next->name = g_strdup (self->name);
	for (i = 0; i < self->items->len; i++)
		*ITEM (next, i) = *ITEM (self, i);
	return next;
}

static void
lrg_vehicle_setup_finalize (GObject *object)
{
	LrgVehicleSetup *self = LRG_VEHICLE_SETUP (object);

	g_clear_object (&self->def);
	g_free (self->name);
	g_array_unref (self->items);
	G_OBJECT_CLASS (lrg_vehicle_setup_parent_class)->finalize (object);
}

static void
lrg_vehicle_setup_class_init (LrgVehicleSetupClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_vehicle_setup_finalize;

	/**
	 * LrgVehicleSetup::changed:
	 * @self: the setup
	 * @name: (nullable): the item that has another value, or %NULL for any of them
	 *
	 * Since: 0.50
	 */
	signals[SIGNAL_CHANGED] = g_signal_new ("changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lrg_vehicle_setup_init (LrgVehicleSetup *self)
{
	self->items = g_array_new (FALSE, FALSE, sizeof (Item));
}
