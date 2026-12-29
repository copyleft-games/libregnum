/* test-gearbox.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGearbox: by itself, and between a real LrgCombustion and an LrgDriveTrain that has
 * a whole car as its last shaft.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#ifndef LRG_TYPE_COMBUSTION
#include "automotive/lrg-combustion.h"
#endif
#ifndef LRG_TYPE_GEARBOX
#include "automotive/lrg-gearbox.h"
#endif

#define RPM     (2.0 * G_PI / 60.0)
#define DT      (1.0 / 480.0)
#define GRAVITY 9.81

/* a sanitizer makes all of it several times as slow */
#ifdef __SANITIZE_ADDRESS__
#define FEWER 1
#else
#define FEWER 0
#endif

#define near(a, b, off) g_assert_cmpfloat_with_epsilon ((a), (b), (off))

/* ==========================================================================
 * A car
 * ========================================================================== */

typedef struct
{
	LrgCombustionSpec engine;
	LrgGearboxSpec    gearbox;
	gdouble           mass;       /* kg */
	gdouble           radius;     /* m */
	gdouble           axle;       /* turns of the output shaft for each of a wheel */
	gdouble           drag;       /* m2: its area by its drag coefficient */
	gdouble           grip;       /* N that its driven tires hold, 0 any */
} CarSpec;

typedef struct
{
	const CarSpec       *spec;
	LrgCombustion       *engine;
	LrgGearbox          *gearbox;
	LrgDriveTrain       *train;
	guint                crank, input, output, wheels, car;
	guint                clutch_link, gear_link;
	gdouble              slope;      /* its sine */
	gdouble              throttle, brake, clutch;
	LrgCombustionOutput  does;
	LrgGearboxOutput     box;
	guint                stalls;
} Car;

static guint
add_shaft (LrgDriveTrain *train,
           gdouble        inertia)
{
	g_autoptr(GError) error = NULL;
	LrgDriveShaft     shaft;
	guint             id;

	memset (&shaft, 0, sizeof shaft);
	shaft.inertia = inertia;
	id = lrg_drive_train_add_shaft (train, &shaft, &error);
	g_assert_no_error (error);
	return id;
}

static gdouble
speed_of (Car   *car,
          guint  id)
{
	LrgDriveReading now;

	g_assert_true (lrg_drive_train_read (car->train, id, &now));
	return now.speed;
}

static void
make_car (Car           *car,
          const CarSpec *spec)
{
	g_autoptr(GError) error = NULL;
	LrgDriveLink      clutch;
	LrgDriveLink      gears;
	LrgDriveLink      link;
	LrgDriveShaft     shaft;

	memset (car, 0, sizeof *car);
	car->spec = spec;
	car->engine = lrg_combustion_new (&spec->engine, &error);
	g_assert_no_error (error);
	car->gearbox = lrg_gearbox_new (&spec->gearbox, &error);
	g_assert_no_error (error);
	car->train = lrg_drive_train_new ();
	car->crank = add_shaft (car->train, spec->engine.inertia);
	car->input = add_shaft (car->train, 0.01 * spec->engine.displacement);
	car->output = add_shaft (car->train, 0.05);
	car->wheels = add_shaft (car->train, 0.002 * spec->mass * spec->radius * spec->radius * 4.0);
	car->car = add_shaft (car->train, spec->mass * spec->radius * spec->radius);
	lrg_gearbox_spec_get_links (&spec->gearbox, car->crank, car->input, car->output, &clutch, &gears);
	car->clutch_link = lrg_drive_train_add_link (car->train, &clutch, &error);
	g_assert_no_error (error);
	car->gear_link = lrg_drive_train_add_link (car->train, &gears, &error);
	g_assert_no_error (error);
	memset (&link, 0, sizeof link);
	link.kind = LRG_DRIVE_LINK_GEAR;
	link.a = car->output;
	link.b = car->wheels;
	link.ratio = 1.0 / spec->axle;
	link.efficiency = 0.97;
	link.engaged = 1.0;
	g_assert_cmpuint (lrg_drive_train_add_link (car->train, &link, &error), !=, 0);
	/* its tires */
	link.kind = LRG_DRIVE_LINK_CLUTCH;
	link.a = car->wheels;
	link.b = car->car;
	link.ratio = 1.0;
	link.efficiency = 1.0;
	link.most = spec->grip * spec->radius;
	g_assert_cmpuint (lrg_drive_train_add_link (car->train, &link, &error), !=, 0);
	/* it idles */
	g_assert_true (lrg_drive_train_get_shaft (car->train, car->crank, &shaft));
	shaft.speed = spec->engine.idle_rpm * RPM;
	g_assert_true (lrg_drive_train_set_shaft (car->train, car->crank, &shaft));
	g_assert_true (lrg_combustion_start (car->engine));
}

static void
free_car (Car *car)
{
	g_clear_object (&car->engine);
	g_clear_object (&car->gearbox);
	g_clear_object (&car->train);
}

/* m/s */
static gdouble
get_way (Car *car)
{
	return speed_of (car, car->car) * car->spec->radius;
}

static void
roll (Car     *car,
      gdouble  way)
{
	const guint   ids[] = { car->output, car->wheels, car->car };
	const gdouble by[] = { car->spec->axle, 1.0, 1.0 };
	guint         i;

	for (i = 0; i < 3; i++)
	{
		LrgDriveShaft shaft;

		g_assert_true (lrg_drive_train_get_shaft (car->train, ids[i], &shaft));
		shaft.speed = way / car->spec->radius * by[i];
		g_assert_true (lrg_drive_train_set_shaft (car->train, ids[i], &shaft));
	}
}

static void
drive (Car     *car,
       gdouble  seconds)
{
	LrgGearboxInput see;
	LrgDriveShaft   shaft;
	const CarSpec  *spec = car->spec;

	see.crank_speed = speed_of (car, car->crank);
	see.input_speed = speed_of (car, car->input);
	see.output_speed = speed_of (car, car->output);
	see.throttle = car->throttle;
	see.brake = car->brake;
	see.clutch = car->clutch;
	lrg_gearbox_step (car->gearbox, &see, seconds, &car->box);
	lrg_combustion_set_torque_cut (car->engine, car->box.cut);
	lrg_combustion_step (car->engine, car->box.throttle, see.crank_speed, seconds, &car->does);
	car->stalls += car->does.stalled ? 1 : 0;
	g_assert_true (lrg_combustion_output_feed (&car->does, car->train, car->crank));
	g_assert_true (lrg_gearbox_output_feed (&car->box, car->train, car->crank, car->clutch_link, car->input, car->gear_link));
	/* the road: rolling 0.011 of its weight, air by the square, and the hill */
	g_assert_true (lrg_drive_train_get_shaft (car->train, car->car, &shaft));
	shaft.friction = (0.011 + 0.9 * car->brake) * spec->mass * GRAVITY * spec->radius;
	shaft.law = LRG_DRIVE_LAW_FAN;
	shaft.load = 0.5 * 1.2 * spec->drag * 30.0 * 30.0 * spec->radius;
	shaft.load_speed = 30.0 / spec->radius;
	shaft.torque = -spec->mass * GRAVITY * car->slope * spec->radius;
	g_assert_true (lrg_drive_train_set_shaft (car->train, car->car, &shaft));
	g_assert_true (lrg_drive_train_step (car->train, seconds));
}

static void
drive_on (Car     *car,
          gdouble  seconds)
{
	guint i = (guint) (seconds / DT + 0.5);

	while (i-- > 0)
		drive (car, DT);
}

/* VW Golf 7 GTI, manual: 162 kW at 4500 to 6200 rpm, 350 N m at 1500 to 4400 (VW press
 * kit), 1334 kg empty (2941 lb) and a driver; 0 to 100 km/h in 6.5 s.  Its axle is 3.24,
 * its area by its drag about 0.32 by 2.2 m2, and its front wheels keep some 0.55 of its
 * weight with a friction of 1 (these are guesses). */
static void
get_golf (CarSpec        *spec,
          LrgGearboxKind  kind)
{
	memset (spec, 0, sizeof *spec);
	g_assert_true (lrg_combustion_spec_from_peaks (&spec->engine, LRG_COMBUSTION_KIND_PETROL, 1.984, 350.0, 4400.0, 162e3, 6200.0, NULL));
	lrg_gearbox_spec_init (&spec->gearbox, kind);
	spec->gearbox.automatic_clutch = TRUE;
	lrg_gearbox_spec_fit (&spec->gearbox, &spec->engine);
	spec->mass = 1334.0 + 75.0;
	spec->radius = 0.316;
	spec->axle = kind == LRG_GEARBOX_KIND_AUTOMATIC ? 2.8 : 3.24;
	spec->drag = 0.7;
	spec->grip = 0.55 * spec->mass * GRAVITY;
}

/* A truck of 40 t with twelve gears that shift by themselves. */
static void
get_truck (CarSpec *spec)
{
	gdouble ratio = 14.94;
	guint   i;

	memset (spec, 0, sizeof *spec);
	g_assert_true (lrg_combustion_spec_from_peaks (&spec->engine, LRG_COMBUSTION_KIND_DIESEL, 12.8, 2600.0, 1350.0, 375e3, 1700.0, NULL));
	lrg_gearbox_spec_init (&spec->gearbox, LRG_GEARBOX_KIND_MANUAL);
	spec->gearbox.automatic_clutch = TRUE;
	spec->gearbox.n_forward = 12;
	spec->gearbox.start_gear = 3;
	for (i = 0; i < 12; i++, ratio /= 1.279)
	{
		spec->gearbox.forward[i] = ratio;
		spec->gearbox.efficiency[i] = 0.97;
	}
	spec->gearbox.n_reverse = 2;
	spec->gearbox.reverse[0] = 13.0;
	spec->gearbox.reverse[1] = 10.0;
	spec->gearbox.shift_time = 0.8;
	lrg_gearbox_spec_fit (&spec->gearbox, &spec->engine);
	spec->mass = 40000.0;
	spec->radius = 0.5;
	spec->axle = 2.6;
	spec->drag = 6.0;
}

/* ==========================================================================
 * What it is
 * ========================================================================== */

static LrgGearbox *
make (const LrgGearboxSpec *spec)
{
	g_autoptr(GError) error = NULL;
	LrgGearbox       *gearbox = lrg_gearbox_new (spec, &error);

	g_assert_no_error (error);
	g_assert_nonnull (gearbox);
	return gearbox;
}

static void
refuse (const LrgGearboxSpec *spec,
        LrgGearboxError       why)
{
	g_autoptr(GError) error = NULL;

	g_assert_false (lrg_gearbox_spec_check (spec, &error));
	g_assert_error (error, LRG_GEARBOX_ERROR, (gint) why);
	g_clear_error (&error);
	g_assert_null (lrg_gearbox_new (spec, &error));
	g_assert_error (error, LRG_GEARBOX_ERROR, (gint) why);
}

static void
test_spec (void)
{
	g_autoptr(GEnumClass) kinds = g_type_class_ref (LRG_TYPE_GEARBOX_KIND);
	g_autoptr(GEnumClass) modes = g_type_class_ref (LRG_TYPE_GEARBOX_MODE);
	g_autoptr(LrgGearbox) gearbox = NULL;
	LrgCombustionSpec     engine;
	LrgGearboxSpec        good;
	LrgGearboxSpec        spec;
	LrgDriveLink          clutch;
	LrgDriveLink          gears;
	guint                 i;

	g_assert_cmpuint (kinds->n_values, ==, 5);
	g_assert_cmpuint (modes->n_values, ==, 5);
	for (i = 0; i < 5; i++)
	{
		guint k;

		lrg_gearbox_spec_init (&good, (LrgGearboxKind) i);
		g_assert_true (lrg_gearbox_spec_check (&good, NULL));
		for (k = 0; k < 2; k++)
		{
			lrg_combustion_spec_init (&engine, (LrgCombustionKind) k);
			lrg_gearbox_spec_fit (&good, &engine);
			g_assert_true (lrg_gearbox_spec_check (&good, NULL));
			g_assert_cmpfloat (good.limit_rpm, ==, engine.limit_rpm);
			g_assert_cmpfloat (good.capacity, >, 1.2 * 200.0);
		}
		lrg_gearbox_spec_get_links (&good, 7, 8, 9, &clutch, &gears);
		g_assert_true (clutch.a == 7 && clutch.b == 8 && gears.a == 8 && gears.b == 9);
		g_assert_cmpfloat (clutch.engaged, ==, 0.0);
		g_assert_cmpfloat (gears.engaged, ==, 0.0);
	}
	lrg_gearbox_spec_init (&good, LRG_GEARBOX_KIND_AUTOMATIC);
	g_assert_cmpfloat (lrg_gearbox_spec_get_ratio (&good, 1), ==, 4.714);
	g_assert_cmpfloat (lrg_gearbox_spec_get_ratio (&good, 8), ==, 0.667);
	g_assert_cmpfloat (lrg_gearbox_spec_get_ratio (&good, -1), ==, -3.295);
	g_assert_cmpfloat (lrg_gearbox_spec_get_ratio (&good, 0), ==, 0.0);
	g_assert_cmpfloat (lrg_gearbox_spec_get_ratio (&good, 9), ==, 0.0);
	g_assert_cmpfloat (lrg_gearbox_spec_get_ratio (&good, -2), ==, 0.0);
	g_assert_cmpfloat (lrg_gearbox_spec_get_ratio (&good, G_MININT), ==, 0.0);

	spec = good;
	spec.capacity = NAN;
	refuse (&spec, LRG_GEARBOX_ERROR_VALUE);
	spec = good;
	spec.up_rpm[0] = spec.down_rpm[0];
	refuse (&spec, LRG_GEARBOX_ERROR_VALUE);
	spec = good;
	spec.forward[3] = spec.forward[2];
	refuse (&spec, LRG_GEARBOX_ERROR_RATIOS);
	spec = good;
	spec.n_forward = 19;
	refuse (&spec, LRG_GEARBOX_ERROR_RATIOS);
	spec = good;
	spec.start_gear = 9;
	refuse (&spec, LRG_GEARBOX_ERROR_RATIOS);
	spec = good;
	spec.slip_k[2] = 0.9;
	refuse (&spec, LRG_GEARBOX_ERROR_CONVERTER);
	/* more out of it than into it */
	spec = good;
	spec.torque_ratio[4] = spec.torque_ratio[3];
	spec.torque_ratio[5] = 1.2;
	refuse (&spec, LRG_GEARBOX_ERROR_CONVERTER);

	/* other gears while it is there */
	gearbox = make (&good);
	lrg_gearbox_set_mode (gearbox, LRG_GEARBOX_MODE_MANUAL);
	lrg_gearbox_step (gearbox, &(LrgGearboxInput) { 0 }, DT, NULL);
	g_assert_true (lrg_gearbox_select_gear (gearbox, 7));
	spec = good;
	spec.n_forward = 4;
	g_assert_true (lrg_gearbox_set_spec (gearbox, &spec, NULL));
	g_assert_false (lrg_gearbox_select_gear (gearbox, 5));
	spec.shift_time = -1.0;
	g_assert_false (lrg_gearbox_set_spec (gearbox, &spec, NULL));
	lrg_gearbox_get_spec (gearbox, &spec);
	g_assert_cmpuint (spec.n_forward, ==, 4);
	g_assert_cmpfloat (spec.shift_time, ==, good.shift_time);
}

/* ==========================================================================
 * Driving off
 * ========================================================================== */

static void
test_standstill (void)
{
	static const gdouble pedals[] = { 0.12, 0.3, 0.6, 1.0 };
	guint                which;
	guint                i;

	for (which = 0; which < 5; which++)
		for (i = 0; i < 2 * G_N_ELEMENTS (pedals); i++)
		{
			const gboolean uphill = i >= G_N_ELEMENTS (pedals);
			const gdouble  pedal = pedals[i % G_N_ELEMENTS (pedals)];
			CarSpec        spec;
			Car            car;
			gdouble        least = 1e9;
			gdouble        hardest = 0.0;
			gdouble        was = 0.0;
			gdouble        pull = 0.0;
			guint          k;

			if (which < 4)
				get_golf (&spec, (LrgGearboxKind) which);
			else
				get_truck (&spec);
			make_car (&car, &spec);
			lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
			car.slope = uphill ? 0.05 : 0.0;
			/* held by the brake it idles on */
			car.brake = 1.0;
			drive_on (&car, 1.0);
			near (get_way (&car), 0.0, 1e-3);
			car.brake = 0.0;
			car.throttle = pedal;
			for (k = 0; k < 480 * 6; k++)
			{
				drive (&car, DT);
				least = MIN (least, speed_of (&car, car.crank));
				/* its pull over a tenth of a second */
				pull += (get_way (&car) - was - pull) * DT / 0.1;
				hardest = MAX (hardest, pull / DT);
				was = get_way (&car);
			}
			g_test_message ("%u, pedal %.2f%s: %.1f km/h after 6 s, least %.0f rpm, gear %d", which, pedal, uphill ? " uphill" : "", 3.6 * get_way (&car), least / RPM,
			                car.box.gear);
			g_assert_cmpuint (car.stalls, ==, 0);
			g_assert_cmpfloat (least, >, 0.6 * spec.engine.idle_rpm * RPM);
			/* what the pedal asks for may not be enough for the hill */
			if (!uphill || pedal >= 0.6)
				g_assert_cmpfloat (get_way (&car), >, which == 4 || pedal < 0.2 ? 0.7 : 2.5);
			g_assert_cmpfloat (hardest, <, 12.0);
			/* and to a stop again, still running */
			car.throttle = 0.0;
			car.brake = 0.6;
			drive_on (&car, 9.0);
			near (get_way (&car), 0.0, 0.01);
			g_assert_cmpuint (car.stalls, ==, 0);
			g_assert_true (lrg_combustion_is_running (car.engine));
			g_assert_cmpint (car.box.gear, <=, (gint) spec.gearbox.start_gear);
			free_car (&car);
		}
}

static void
test_hundred (void)
{
	guint kind;

	/* VW says 6.5 s for the manual and for the one with two clutches */
	for (kind = 0; kind < 4; kind++)
	{
		CarSpec spec;
		Car     car;
		gdouble t;

		get_golf (&spec, (LrgGearboxKind) kind);
		make_car (&car, &spec);
		lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
		car.brake = 1.0;
		drive_on (&car, 1.0);
		car.brake = 0.0;
		car.throttle = 1.0;
		for (t = 0.0; t < 30.0 && get_way (&car) < 100.0 / 3.6; t += DT)
			drive (&car, DT);
		g_test_message ("0 to 100 km/h with kind %u: %.2f s, in gear %d", kind, t, car.box.gear);
		g_assert_cmpfloat (t, >, 5.7);
		g_assert_cmpfloat (t, <, 7.4);
		g_assert_cmpuint (car.stalls, ==, 0);
		free_car (&car);
	}
}

/* ==========================================================================
 * Shifting
 * ========================================================================== */

/* A car that rolls with this gear in and everything turning as it should. */
static void
cruise (Car            *car,
        const CarSpec  *spec,
        gint            gear,
        gdouble         way)
{
	make_car (car, spec);
	roll (car, way);
	drive (car, DT);
	g_assert_true (lrg_gearbox_select_gear (car->gearbox, gear));
	car->throttle = 0.25;
	drive_on (car, 2.0);
	g_assert_cmpint (car->box.gear, ==, gear);
	g_assert_false (car->box.shifting);
	g_assert_true (car->box.locked);
	g_assert_cmpfloat (car->box.clutch, ==, 1.0);
}

static void
test_shift_time (void)
{
	guint kind;
	gint  way;

	for (kind = 0; kind < 4; kind++)
		for (way = -1; way <= 1; way += 2)
		{
			CarSpec spec;
			Car     car;
			gdouble took;
			gdouble settled;
			gdouble without = 0.0;
			gdouble before;

			get_golf (&spec, (LrgGearboxKind) kind);
			cruise (&car, &spec, 3, 16.0);
			car.throttle = 0.6;
			drive_on (&car, 1.0);
			before = get_way (&car);
			g_assert_true (lrg_gearbox_shift (car.gearbox, way));
			for (took = 0.0, settled = -1.0; took < 5.0; took += DT)
			{
				drive (&car, DT);
				without += car.box.gears <= 0.0 || (kind != LRG_GEARBOX_KIND_AUTOMATIC && car.box.clutch < 0.1) ? DT : 0.0;
				if (!car.box.shifting)
				{
					settled = settled < 0.0 ? took : settled;
					if (car.box.locked && car.box.clutch >= 1.0)
						break;
				}
			}
			g_test_message ("kind %u %s: %.3f s, %.3f until all turns as one, %.3f without torque", kind, way > 0 ? "up" : "down", settled, took, without);
			near (settled, spec.gearbox.shift_time, 0.02);
			g_assert_cmpint (car.box.gear, ==, 3 + way);
			if (kind == LRG_GEARBOX_KIND_AUTOMATIC || kind == LRG_GEARBOX_KIND_DUAL_CLUTCH)
				g_assert_cmpfloat (without, ==, 0.0);
			else
				g_assert_cmpfloat (without, >, 0.3 * spec.gearbox.shift_time);
			g_assert_cmpfloat (took, <, spec.gearbox.shift_time + 1.2);
			g_assert_cmpfloat (get_way (&car), >, before - 0.6);
			g_assert_cmpuint (car.stalls, ==, 0);
			free_car (&car);
		}
}

static void
test_pedal (void)
{
	CarSpec spec;
	Car     car;
	guint   i;
	gboolean ground = FALSE;

	get_golf (&spec, LRG_GEARBOX_KIND_MANUAL);
	spec.gearbox.automatic_clutch = FALSE;
	make_car (&car, &spec);
	/* the lever into first without the clutch: it does not go in */
	car.brake = 1.0;
	drive_on (&car, 0.5);
	g_assert_true (lrg_gearbox_select_gear (car.gearbox, 1));
	for (i = 0; i < 480; i++)
	{
		drive (&car, DT);
		ground = ground || car.box.grinds;
	}
	g_assert_true (ground);
	g_assert_cmpint (car.box.gear, ==, 0);
	g_assert_cmpint (car.box.coming, ==, 1);
	/* with it, and it drives off by a slow foot */
	car.clutch = 1.0;
	drive_on (&car, 0.1);
	g_assert_cmpint (car.box.gear, ==, 1);
	g_assert_false (car.box.grinds);
	car.brake = 0.0;
	car.throttle = 0.35;
	drive_on (&car, 0.5);
	for (i = 0; i < 960; i++)
	{
		car.clutch = 1.0 - i / 959.0;
		drive (&car, DT);
	}
	drive_on (&car, 1.0);
	g_assert_cmpuint (car.stalls, ==, 0);
	g_assert_cmpfloat (get_way (&car), >, 2.0);
	g_assert_true (car.box.locked);
	/* in drive it still waits for its driver */
	lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
	drive_on (&car, 3.0);
	g_assert_cmpint (car.box.gear, ==, 1);
	/* let go of at once in third it stalls */
	car.throttle = 0.0;
	car.brake = 1.0;
	car.clutch = 1.0;
	drive_on (&car, 3.0);
	g_assert_true (lrg_gearbox_select_gear (car.gearbox, 3));
	drive_on (&car, 1.0);
	g_assert_cmpint (car.box.gear, ==, 3);
	car.clutch = 0.0;
	drive_on (&car, 1.0);
	g_assert_cmpuint (car.stalls, ==, 1);
	/* and in first it holds the car on a hill, by its friction */
	car.clutch = 1.0;
	g_assert_true (lrg_gearbox_select_gear (car.gearbox, 1));
	drive_on (&car, 1.0);
	car.clutch = 0.0;
	car.brake = 0.0;
	car.slope = 0.04;
	drive_on (&car, 2.0);
	near (get_way (&car), 0.0, 0.01);
	free_car (&car);
}

static void
test_modes (void)
{
	CarSpec spec;
	Car     car;
	guint   kind;

	for (kind = 0; kind < 5; kind++)
	{
		get_golf (&spec, (LrgGearboxKind) kind);
		make_car (&car, &spec);
		g_assert_cmpint (lrg_gearbox_get_mode (car.gearbox), ==, LRG_GEARBOX_MODE_NEUTRAL);
		drive_on (&car, 0.5);
		g_assert_cmpfloat (car.box.ratio, ==, 0.0);
		g_assert_cmpfloat (car.box.gears, ==, 0.0);
		g_assert_false (car.box.park);
		g_assert_false (lrg_gearbox_shift (car.gearbox, 1));
		lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_PARK);
		drive (&car, DT);
		g_assert_true (car.box.park);
		g_assert_cmpint (car.box.gear, ==, 0);
		g_assert_cmpint (car.box.mode, ==, LRG_GEARBOX_MODE_PARK);
		lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_REVERSE);
		if (kind == LRG_GEARBOX_KIND_SINGLE)
		{
			/* an electric motor would turn the other way */
			drive (&car, DT);
			g_assert_true (car.box.backwards);
			g_assert_cmpfloat (car.box.ratio, >, 0.0);
			g_assert_cmpfloat (car.box.clutch, ==, 1.0);
			g_assert_false (lrg_gearbox_shift (car.gearbox, 1));
			lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
			drive (&car, DT);
			g_assert_false (car.box.backwards);
			g_assert_cmpint (car.box.gear, ==, 1);
			free_car (&car);
			continue;
		}
		car.throttle = 0.3;
		drive_on (&car, 5.0);
		g_assert_cmpint (car.box.gear, ==, -1);
		g_assert_cmpfloat (car.box.ratio, <, 0.0);
		g_assert_cmpfloat (get_way (&car), <, -1.5);
		g_assert_cmpuint (car.stalls, ==, 0);
		/* forward only once it is slow */
		g_assert_false (lrg_gearbox_select_gear (car.gearbox, 1));
		lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
		car.throttle = 0.0;
		drive_on (&car, 0.2);
		g_assert_cmpint (car.box.gear, ==, 0);
		g_assert_cmpint (car.box.coming, >, 0);
		g_assert_true (car.box.shifting);
		car.brake = 0.5;
		drive_on (&car, 5.0);
		g_assert_cmpint (car.box.gear, ==, 1);
		/* rolling fast in neutral, the lever at drive takes a gear that suits */
		car.brake = 0.0;
		g_assert_true (lrg_gearbox_select_gear (car.gearbox, 0));
		drive (&car, DT);
		roll (&car, 25.0);
		car.throttle = 0.2;
		drive (&car, DT);
		lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
		drive_on (&car, 2.0);
		g_assert_cmpint (car.box.gear, >=, 3);
		g_assert_cmpfloat (speed_of (&car, car.crank), <, spec.engine.limit_rpm * RPM);
		g_assert_false (lrg_gearbox_select_gear (car.gearbox, -1));
		lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_PARK);
		drive_on (&car, 0.1);
		g_assert_false (car.box.park);
		free_car (&car);
	}
}

static void
test_protected (void)
{
	CarSpec spec;
	Car     car;
	gdouble most = 0.0;
	guint   i;

	get_golf (&spec, LRG_GEARBOX_KIND_MANUAL);
	cruise (&car, &spec, 5, 45.0);
	g_assert_true (lrg_gearbox_get_protected (car.gearbox));
	g_assert_false (lrg_gearbox_shift (car.gearbox, -3));
	g_assert_false (lrg_gearbox_select_gear (car.gearbox, 1));
	g_assert_false (lrg_gearbox_shift (car.gearbox, 2));
	g_assert_false (lrg_gearbox_shift (car.gearbox, -5));
	g_assert_false (lrg_gearbox_shift (car.gearbox, 0));
	g_assert_true (lrg_gearbox_shift (car.gearbox, -1));
	/* twice is two, while the first is still on its way */
	g_assert_true (lrg_gearbox_shift (car.gearbox, -1));
	drive_on (&car, 1.0);
	g_assert_cmpint (car.box.gear, ==, 3);
	/* without it the engine pays */
	lrg_gearbox_set_protected (car.gearbox, FALSE);
	g_assert_false (lrg_gearbox_get_protected (car.gearbox));
	g_assert_true (lrg_gearbox_select_gear (car.gearbox, 2));
	for (i = 0; i < 480; i++)
	{
		drive (&car, DT);
		most = MAX (most, speed_of (&car, car.crank));
	}
	g_assert_cmpfloat (most, >, 1.05 * spec.engine.limit_rpm * RPM);
	free_car (&car);
}

static void
test_keeps (void)
{
	CarSpec spec;
	Car     car;

	/* one that picks its gears keeps for a while to the one that was asked for */
	get_golf (&spec, LRG_GEARBOX_KIND_DUAL_CLUTCH);
	make_car (&car, &spec);
	roll (&car, 20.0);
	drive (&car, DT);
	lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
	car.throttle = 0.15;
	drive_on (&car, 4.0);
	g_assert_cmpint (car.box.gear, >=, 4);
	g_assert_true (lrg_gearbox_select_gear (car.gearbox, 2));
	drive_on (&car, 4.0);
	g_assert_cmpint (car.box.gear, ==, 2);
	drive_on (&car, 6.0);
	g_assert_cmpint (car.box.gear, >=, 4);
	/* all of the pedal, and it goes down more than one at once */
	car.throttle = 1.0;
	drive_on (&car, 0.8);
	g_assert_cmpint (car.box.gear, ==, 2);
	/* by hand it shifts up only when it is told, and lives at the limiter */
	lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_MANUAL);
	drive_on (&car, 5.0);
	g_assert_cmpint (car.box.gear, ==, 2);
	near (speed_of (&car, car.crank), spec.engine.limit_rpm * RPM, 0.05 * spec.engine.limit_rpm * RPM);
	/* and down by itself before it stalls */
	car.throttle = 0.0;
	car.brake = 0.5;
	drive_on (&car, 8.0);
	g_assert_cmpint (car.box.gear, ==, 1);
	g_assert_cmpuint (car.stalls, ==, 0);
	free_car (&car);
}

/* ==========================================================================
 * The converter
 * ========================================================================== */

static void
test_converter (void)
{
	g_autoptr(LrgGearbox) gearbox = NULL;
	LrgGearboxSpec        spec;
	LrgGearboxInput       see;
	LrgGearboxOutput      out;
	gdouble               best = 0.0;
	gdouble               was = 1e9;
	guint                 i;

	lrg_gearbox_spec_init (&spec, LRG_GEARBOX_KIND_AUTOMATIC);
	gearbox = make (&spec);
	memset (&see, 0, sizeof see);
	see.crank_speed = 200.0;
	/* what is held gets the most: 2.232 of what goes in */
	lrg_gearbox_step (gearbox, &see, DT, &out);
	near (out.pump_torque, 200.0 * 200.0 / (spec.converter_k * spec.converter_k), 1e-9);
	near (out.turbine_torque / out.pump_torque, 2.232, 1e-9);
	near (out.converter_heat, out.pump_torque * 200.0, 1e-9);
	/* at each of its points, and in between it never gives more than it takes */
	for (i = 0; i < spec.n_points; i++)
	{
		see.input_speed = 200.0 * spec.speed_ratio[i];
		lrg_gearbox_step (gearbox, &see, DT, &out);
		near (out.turbine_torque / out.pump_torque, spec.torque_ratio[i], 1e-6);
		near (200.0 / sqrt (out.pump_torque), spec.converter_k * spec.slip_k[i], 1e-6 * spec.converter_k);
	}
	for (i = 0; i <= 1500; i++)
	{
		const gdouble    h = 1e-4;
		LrgGearboxOutput more;
		LrgGearboxOutput less;
		gdouble          there;

		see.input_speed = 0.2 * i + 0.0371;
		lrg_gearbox_step (gearbox, &see, 0.0, &out);
		g_assert_cmpfloat (out.converter_heat, >=, -1e-9);
		if (see.input_speed <= 200.0 * spec.speed_ratio[spec.n_points - 1])
			best = MAX (best, out.turbine_torque * see.input_speed / (out.pump_torque * 200.0));
		g_assert_cmpfloat (out.turbine_torque, <=, was + 1e-9);
		was = out.turbine_torque;
		/* the slopes it gives are those of its torques, or flatter where those rise */
		there = see.input_speed;
		see.input_speed = there + h;
		lrg_gearbox_step (gearbox, &see, 0.0, &more);
		see.input_speed = there - h;
		lrg_gearbox_step (gearbox, &see, 0.0, &less);
		see.input_speed = there;
		if (fabs ((more.turbine_slope - less.turbine_slope)) < 1e-3)
			near (out.turbine_slope, MIN ((more.turbine_torque - less.turbine_torque) / (2.0 * h), 0.0), 1e-3 * (1.0 + fabs (out.turbine_slope)));
		see.crank_speed = 200.0 + h;
		lrg_gearbox_step (gearbox, &see, 0.0, &more);
		see.crank_speed = 200.0 - h;
		lrg_gearbox_step (gearbox, &see, 0.0, &less);
		see.crank_speed = 200.0;
		if (fabs (more.pump_slope - less.pump_slope) < 1e-3)
			near (out.pump_slope, MAX ((more.pump_torque - less.pump_torque) / (2.0 * h), 0.0), 1e-3 * (1.0 + out.pump_slope));
	}
	g_test_message ("best efficiency of the converter: %.3f", best);
	g_assert_cmpfloat (best, >, 0.93);
	g_assert_cmpfloat (best, <, 0.98);
	/* driven by the car it turns the engine */
	see.input_speed = 300.0;
	lrg_gearbox_step (gearbox, &see, DT, &out);
	g_assert_cmpfloat (out.pump_torque, <, 0.0);
	g_assert_cmpfloat (out.turbine_torque, <, 0.0);
}

static void
test_converter_car (void)
{
	CarSpec spec;
	Car     car;
	gdouble took = 0.0;
	gdouble gave = 0.0;
	gdouble stall;
	guint   i;

	get_golf (&spec, LRG_GEARBOX_KIND_AUTOMATIC);
	spec.grip = 0.0;
	make_car (&car, &spec);
	lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
	/* it creeps by itself, slowly */
	drive_on (&car, 8.0);
	g_test_message ("creeps with %.1f km/h", 3.6 * get_way (&car));
	g_assert_cmpfloat (3.6 * get_way (&car), >, 3.0);
	g_assert_cmpfloat (3.6 * get_way (&car), <, 14.0);
	free_car (&car);
	/* one so heavy that its brakes hold against it, with the pedal down, the engine comes to its stall speed and no farther */
	spec.mass = 6000.0;
	make_car (&car, &spec);
	lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
	car.brake = 1.0;
	car.throttle = 1.0;
	drive_on (&car, 5.0);
	stall = speed_of (&car, car.crank);
	near (get_way (&car), 0.0, 0.01);
	g_test_message ("stall speed %.0f rpm", stall / RPM);
	near (stall, 2.7 * spec.engine.idle_rpm * RPM, 0.03 * stall);
	near (car.does.torque, car.box.pump_torque, 0.02 * car.box.pump_torque);
	/* locked up at speed it loses nothing */
	car.brake = 0.0;
	drive_on (&car, 15.0);
	car.throttle = 0.3;
	drive_on (&car, 4.0);
	g_assert_true (car.box.locked);
	for (i = 0; i < 480; i++)
	{
		drive (&car, DT);
		took += car.does.power * DT;
		gave += car.box.converter_heat * DT;
	}
	g_assert_cmpfloat (gave, <, 0.002 * took);
	free_car (&car);
}

/* ==========================================================================
 * Not hunting
 * ========================================================================== */

typedef struct
{
	gint    gear[3];
	gdouble at[3];
} Shifts;

static void
test_hunting (void)
{
	const guint       traces = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 30 : FEWER ? 200 : 1000;
	const gdouble     step = 1.0 / 60.0;
	g_autoptr(GRand)  lot = g_rand_new_with_seed (20261229);
	CarSpec           specs[3];
	guint             back = 0;
	guint             shifts = 0;
	guint             worst = 0;
	guint             trace;

	get_golf (&specs[0], LRG_GEARBOX_KIND_AUTOMATIC);
	get_golf (&specs[1], LRG_GEARBOX_KIND_DUAL_CLUTCH);
	get_truck (&specs[2]);
	for (trace = 0; trace < traces; trace++)
	{
		Car     car;
		Shifts  last;
		gint    gear;
		gdouble t;
		gdouble still = 0.0;
		guint   mine = 0;

		make_car (&car, &specs[trace % 3]);
		roll (&car, trace % 3 == 2 ? 5.0 + 15.0 * g_rand_double (lot) : 5.0 + 25.0 * g_rand_double (lot));
		drive (&car, step);
		lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
		drive (&car, step);
		memset (&last, 0, sizeof last);
		gear = car.box.coming;
		for (t = 0.0; t < 30.0; t += step)
		{
			/* a hill and a foot that stay as they are for 15 s; a foot is never quite still */
			if (still <= 0.0)
			{
				still = 15.0;
				car.slope = (trace % 3 == 2 ? 0.03 : 0.12) * g_rand_double (lot);
				car.throttle = 0.15 + 0.85 * g_rand_double (lot);
				memset (&last, 0, sizeof last);
			}
			still -= step;
			car.throttle = CLAMP (car.throttle + 0.002 * (g_rand_double (lot) - 0.5), 0.0, 1.0);
			drive (&car, step);
			if (car.box.coming != gear)
			{
				last.gear[0] = last.gear[1];
				last.at[0] = last.at[1];
				last.gear[1] = last.gear[2];
				last.at[1] = last.at[2];
				last.gear[2] = car.box.coming;
				last.at[2] = t;
				/* up, down and up again to the same gear, or the other way round */
				if (last.gear[0] != 0 && last.gear[0] == last.gear[2] && last.gear[1] != last.gear[2] && t - last.at[0] < 10.0)
				{
					mine++;
					g_test_message ("trace %u: %d %d %d at %.2f %.2f %.2f, pedal %.2f, hill %.3f", trace, last.gear[0], last.gear[1], last.gear[2], last.at[0], last.at[1],
					                last.at[2], car.throttle, car.slope);
				}
				gear = car.box.coming;
				shifts++;
			}
		}
		g_assert_cmpuint (car.stalls, ==, 0);
		back += mine;
		worst = MAX (worst, mine);
		free_car (&car);
	}
	g_test_message ("%u traces, %u shifts, %u to and fro and to again within 10 s, at most %u in one", traces, shifts, back, worst);
	g_assert_cmpuint (shifts, >, traces);
	g_assert_cmpuint (back, ==, 0);
}

/* ==========================================================================
 * State and bad numbers
 * ========================================================================== */

static LrgStateBuffer *
save (gpointer object)
{
	LrgStateBuffer *buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (object), buffer);
	return buffer;
}

static void
test_state (void)
{
	guint kind;

	for (kind = 0; kind < 5; kind++)
	{
		g_autoptr(GRand)          lot = g_rand_new_with_seed (kind);
		g_autoptr(GRand)          again = NULL;
		g_autoptr(LrgStateBuffer) kept = NULL;
		g_autoptr(LrgStateBuffer) engine = NULL;
		g_autoptr(LrgStateBuffer) train = NULL;
		g_autoptr(LrgStateBuffer) end = NULL;
		g_autoptr(LrgStateBuffer) other_end = NULL;
		g_autoptr(GError)         error = NULL;
		const guint8             *data;
		CarSpec                   spec;
		CarSpec                   other_spec;
		Car                       car;
		Car                       other;
		gsize                     size;
		gsize                     k;
		guint64                   before;
		guint                     i;

		/* a car that is driven somehow, and one of another kind that takes its state in the
		 * middle of a shift */
		get_golf (&spec, (LrgGearboxKind) kind);
		get_golf (&other_spec, (LrgGearboxKind) kind);
		make_car (&car, &spec);
		make_car (&other, &other_spec);
		lrg_gearbox_spec_init (&other_spec.gearbox, (LrgGearboxKind) ((kind + 1) % 5));
		g_assert_true (lrg_gearbox_set_spec (other.gearbox, &other_spec.gearbox, NULL));
		g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (car.gearbox)), ==, "gearbox");
		lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
		car.throttle = 0.7;
		drive_on (&car, 5.0);
		for (i = 0; i < 480 * 20 && !(car.box.shifting && car.box.gear != car.box.coming); i++)
			drive (&car, DT);
		if (kind != LRG_GEARBOX_KIND_SINGLE)
			g_assert_true (car.box.shifting);
		kept = save (car.gearbox);
		engine = save (car.engine);
		train = save (car.train);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other.gearbox), kept, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_state_buffer_get_remaining (kept), ==, 0);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other.engine), engine, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other.train), train, &error));
		g_assert_no_error (error);
		again = g_rand_copy (lot);
		for (i = 0; i < 480 * 10; i++)
		{
			if (i % 700 == 0)
			{
				car.throttle = g_rand_double (lot);
				other.throttle = g_rand_double (again);
				lrg_gearbox_shift (car.gearbox, i % 1400 == 0 ? 1 : -1);
				lrg_gearbox_shift (other.gearbox, i % 1400 == 0 ? 1 : -1);
			}
			drive (&car, DT);
			drive (&other, DT);
			g_assert_true (memcmp (&car.box, &other.box, sizeof car.box) == 0);
		}
		lrg_gearbox_read (car.gearbox, &other.box);
		g_assert_true (memcmp (&car.box, &other.box, sizeof car.box) == 0);
		end = save (car.gearbox);
		other_end = save (other.gearbox);
		g_assert_cmpuint (lrg_state_buffer_checksum (end), ==, lrg_state_buffer_checksum (other_end));
		g_assert_cmpfloat (speed_of (&car, car.car), ==, speed_of (&other, other.car));

		/* cut short anywhere, or of another version, it is refused and nothing changes */
		before = lrg_state_buffer_checksum (end);
		data = lrg_state_buffer_get_data (kept, &size);
		for (k = 0; k < size; k++)
		{
			g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (data, k);

			g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other.gearbox), cut, NULL));
		}
		{
			g_autofree guint8        *copy = g_memdup2 (data, size);
			g_autoptr(LrgStateBuffer) bad = NULL;

			copy[0] ^= 2;
			bad = lrg_state_buffer_new_from_data (copy, size);
			g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other.gearbox), bad, &error));
			g_assert_error (error, LRG_GEARBOX_ERROR, LRG_GEARBOX_ERROR_STATE);
		}
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (other.gearbox)), ==, before);
		/* with any bits turned it is refused or can be lived with */
		for (i = 0; i < 4000; i++)
		{
			g_autofree guint8        *copy = g_memdup2 (data, size);
			g_autoptr(LrgStateBuffer) bad = NULL;
			LrgGearboxInput           see = { 300.0, 250.0, 60.0, 0.5, 0.0, 0.0 };
			LrgGearboxOutput          out;
			guint                     n = (guint) g_rand_int_range (lot, 1, 4);

			while (n-- > 0)
				copy[g_rand_int_range (lot, 0, i % 2 == 0 ? 64 : (gint32) size)] ^= (guint8) (1u << g_rand_int_range (lot, 0, 8));
			bad = lrg_state_buffer_new_from_data (copy, size);
			if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other.gearbox), bad, NULL))
				continue;
			for (n = 0; n < 20; n++)
				lrg_gearbox_step (other.gearbox, &see, 0.05, &out);
			g_assert_true (isfinite (out.ratio) && isfinite (out.pump_torque) && isfinite (out.turbine_slope) && isfinite (out.clutch) && isfinite (out.throttle));
		}
		free_car (&car);
		free_car (&other);
	}
}

static void
test_nonsense (void)
{
	static const gdouble bad[] = { NAN, INFINITY, -INFINITY, 1e300, -1e300, -1.0, 0.0, 0.5, 200.0, 1e-300 };
	guint                kind;
	guint                i;

	for (kind = 0; kind < 5; kind++)
	{
		g_autoptr(GRand)      lot = g_rand_new_with_seed (kind);
		g_autoptr(LrgGearbox) gearbox = NULL;
		LrgGearboxSpec        spec;
		LrgGearboxOutput      out;

		lrg_gearbox_spec_init (&spec, (LrgGearboxKind) kind);
		gearbox = make (&spec);
		for (i = 0; i < 20000; i++)
		{
			gdouble         any[7];
			LrgGearboxInput see;
			guint           k;

			for (k = 0; k < G_N_ELEMENTS (any); k++)
				any[k] = bad[g_rand_int_range (lot, 0, G_N_ELEMENTS (bad))];
			see.crank_speed = any[0];
			see.input_speed = any[1];
			see.output_speed = any[2];
			see.throttle = any[3];
			see.brake = any[4];
			see.clutch = any[5];
			switch (g_rand_int_range (lot, 0, 12))
			{
			case 0:
				lrg_gearbox_set_mode (gearbox, (LrgGearboxMode) g_rand_int_range (lot, 0, 5));
				break;
			case 1:
				lrg_gearbox_shift (gearbox, g_rand_int (lot) % 2 == 0 ? G_MININT : G_MAXINT);
				lrg_gearbox_shift (gearbox, g_rand_int_range (lot, -3, 4));
				break;
			case 2:
				lrg_gearbox_select_gear (gearbox, g_rand_int_range (lot, -3, 10));
				lrg_gearbox_select_gear (gearbox, G_MININT);
				break;
			default:
				break;
			}
			lrg_gearbox_step (gearbox, &see, any[6], &out);
			g_assert_true (isfinite (out.ratio) && out.clutch >= 0.0 && out.clutch <= 1.0 && out.gears >= 0.0 && out.gears <= 1.0);
			g_assert_true (out.throttle >= 0.0 && out.throttle <= 1.0 && out.cut >= 0.0 && out.cut <= 1.0);
			g_assert_true (isfinite (out.pump_torque) && isfinite (out.turbine_torque) && isfinite (out.converter_heat));
			g_assert_true (out.pump_slope >= 0.0 && isfinite (out.pump_slope) && out.turbine_slope <= 0.0 && isfinite (out.turbine_slope));
			if (i % 50 == 0)
			{
				g_autoptr(LrgStateBuffer) kept = save (gearbox);

				g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (gearbox), kept, NULL));
			}
		}
	}
}

static void
test_feed (void)
{
	CarSpec          spec;
	Car              car;
	LrgGearboxOutput out;
	LrgDriveShaft    shaft;
	LrgDriveLink     link;

	get_golf (&spec, LRG_GEARBOX_KIND_AUTOMATIC);
	make_car (&car, &spec);
	memset (&out, 0, sizeof out);
	out.efficiency = 0.96;
	out.ratio = -3.6;
	out.clutch = 0.25;
	out.gears = 0.5;
	out.pump_torque = 90.0;
	out.pump_slope = 0.5;
	out.crank_speed = 200.0;
	out.turbine_torque = 150.0;
	out.turbine_slope = -0.75;
	out.input_speed = 80.0;
	g_assert_true (lrg_drive_train_get_shaft (car.train, car.crank, &shaft));
	shaft.drive = 123.0;
	shaft.friction = 11.0;
	g_assert_true (lrg_drive_train_set_shaft (car.train, car.crank, &shaft));
	g_assert_true (lrg_gearbox_output_feed (&out, car.train, car.crank, car.clutch_link, car.input, car.gear_link));
	g_assert_true (lrg_drive_train_get_shaft (car.train, car.crank, &shaft));
	near (shaft.torque - shaft.drag * 200.0, -90.0, 1e-9);
	near (shaft.drag, 0.5, 1e-12);
	g_assert_cmpfloat (shaft.drive, ==, 123.0);
	g_assert_cmpfloat (shaft.friction, ==, 11.0);
	g_assert_true (lrg_drive_train_get_shaft (car.train, car.input, &shaft));
	near (shaft.torque - shaft.drag * 80.0, 150.0, 1e-9);
	near (shaft.drag, 0.75, 1e-12);
	g_assert_true (lrg_drive_train_get_link (car.train, car.gear_link, &link));
	near (link.ratio, -1.0 / 3.6, 1e-12);
	g_assert_cmpfloat (link.engaged, ==, 0.5);
	/* no gear: open, and the ratio stays */
	out.ratio = 0.0;
	out.gears = 0.0;
	g_assert_true (lrg_gearbox_output_feed (&out, car.train, car.crank, car.clutch_link, car.input, car.gear_link));
	g_assert_true (lrg_drive_train_get_link (car.train, car.gear_link, &link));
	near (link.ratio, -1.0 / 3.6, 1e-12);
	g_assert_cmpfloat (link.engaged, ==, 0.0);
	g_assert_false (lrg_gearbox_output_feed (&out, car.train, 9999, car.clutch_link, car.input, car.gear_link));
	g_assert_false (lrg_gearbox_output_feed (&out, car.train, car.crank, 9999, car.input, car.gear_link));
	g_assert_false (lrg_gearbox_output_feed (&out, car.train, car.crank, car.clutch_link, 9999, car.gear_link));
	g_assert_false (lrg_gearbox_output_feed (&out, car.train, car.crank, car.clutch_link, car.input, 9999));
	free_car (&car);
}

/* What the teeth lose is what the spec says. */
static void
test_efficiency (void)
{
	CarSpec spec;
	Car     car;
	gdouble in = 0.0;
	gdouble out = 0.0;
	guint   i;

	get_golf (&spec, LRG_GEARBOX_KIND_MANUAL);
	spec.gearbox.efficiency[3] = 0.9;
	cruise (&car, &spec, 4, 25.0);
	car.throttle = 0.5;
	drive_on (&car, 1.0);
	for (i = 0; i < 480; i++)
	{
		LrgDriveReading clutch;
		LrgDriveReading gears;

		drive (&car, DT);
		g_assert_true (lrg_drive_train_read (car.train, car.clutch_link, &clutch));
		g_assert_true (lrg_drive_train_read (car.train, car.gear_link, &gears));
		in += clutch.watts;
		out += gears.watts;
	}
	g_test_message ("%.4f of it comes out", out / in);
	near (out / in, 0.9, 0.004);
	free_car (&car);
}

static void
test_cost (void)
{
	CarSpec          spec;
	Car              car;
	LrgGearboxInput  see = { 200.0, 180.0, 60.0, 0.4, 0.0, 0.0 };
	LrgGearboxOutput out;
	gint64           from;
	guint            i;

	get_golf (&spec, LRG_GEARBOX_KIND_AUTOMATIC);
	make_car (&car, &spec);
	lrg_gearbox_set_mode (car.gearbox, LRG_GEARBOX_MODE_DRIVE);
	from = g_get_monotonic_time ();
	for (i = 0; i < 200000; i++)
	{
		see.input_speed = 150.0 + (i & 63);
		lrg_gearbox_step (car.gearbox, &see, DT, &out);
	}
	g_test_message ("a step costs %.0f ns", (g_get_monotonic_time () - from) / 200.0);
	car.throttle = 0.4;
	from = g_get_monotonic_time ();
	drive_on (&car, 40.0);
	g_test_message ("engine, gearbox and a train of five shafts together %.1f us", (g_get_monotonic_time () - from) / 19200.0);
	free_car (&car);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/gearbox/spec", test_spec);
	g_test_add_func ("/gearbox/converter", test_converter);
	g_test_add_func ("/gearbox/feed", test_feed);
	g_test_add_func ("/gearbox/cost", test_cost);
	g_test_add_func ("/gearbox/standstill", test_standstill);
	g_test_add_func ("/gearbox/hundred", test_hundred);
	g_test_add_func ("/gearbox/shift-time", test_shift_time);
	g_test_add_func ("/gearbox/pedal", test_pedal);
	g_test_add_func ("/gearbox/modes", test_modes);
	g_test_add_func ("/gearbox/protected", test_protected);
	g_test_add_func ("/gearbox/keeps", test_keeps);
	g_test_add_func ("/gearbox/converter-car", test_converter_car);
	g_test_add_func ("/gearbox/efficiency", test_efficiency);
	g_test_add_func ("/gearbox/state", test_state);
	g_test_add_func ("/gearbox/nonsense", test_nonsense);
	g_test_add_func ("/gearbox/hunting", test_hunting);
	return g_test_run ();
}
