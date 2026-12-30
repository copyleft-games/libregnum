/* winter-start.c - a cold morning: a weak battery, a white windscreen, and ten minutes
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A car stood outside at -9 °C. This program turns the key, works the switches of the
 * dashboard and, at the end, drives off. How slowly the starter turns, how the lamps get
 * dim, when the engine catches, how the coolant gets warm and where the frost melts first
 * is what battery, engine, cabin and glass of the vehicle make of it.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define COLD    264.15f         /* K */
#define KEY     7.0             /* s of the film */
#define SECOND  13.0            /* a second try, with lamps and blower switched off */
#define FAN     25.0
#define LAPSE   27.0            /* from here to there time goes by quickly */
#define ENOUGH  47.0
#define WIPE    48.0
#define LEAVE   54.0
#define FASTER  60u

typedef struct
{
	ExampleCar    car;
	LrgCarReading now;
	gdouble       started;      /* s of the film; 0: it does not run yet */
	gdouble       least_volts;
	gdouble       at_first;     /* how clear the windscreen was, 0 to 1 */
	gdouble       after;
} Winter;

/* A night of frost on every pane, and a battery that has seen better days. */
static void
open_winter (ExampleDrive *drive)
{
	Winter          *winter = (Winter *) drive->own;
	LrgCarElectrics *electrics;
	LrgCarGlass     *glass;
	guint            i;

	example_drive_find (drive, &winter->car, "Hatchback", "ada");
	g_object_set (winter->car.motor, "running", FALSE, "ignition", FALSE, "air-temperature", COLD, "air-humidity", 0.85f, NULL);
	/* the systems are made in the first step */
	lrg_world3d_step (drive->world, DRIVE_STEP);
	electrics = (LrgCarElectrics *) lrg_motor_vehicle_component_get_system (winter->car.motor, LRG_VEHICLE_SYSTEM_ELECTRIC);
	glass = (LrgCarGlass *) lrg_motor_vehicle_component_get_system (winter->car.motor, LRG_VEHICLE_SYSTEM_GLASS);
	if (electrics == NULL || glass == NULL)
		g_error ("winter-start: the car has no battery or no glass");
	lrg_car_electrics_set_charge (electrics, 0.5);
	lrg_car_electrics_set_worn (electrics, 0.7);
	for (i = 0; i < LRG_CAR_PANE_LAST; i++)
	{
		LrgGlassPane *pane = lrg_car_glass_get_pane (glass, (LrgCarPane) i);

		if (pane != NULL)
			lrg_glass_pane_add (pane, LRG_GLASS_LAYER_FROST, 0.04);
	}
	winter->least_volts = 99.0;
}

static void
step_winter (ExampleDrive *drive)
{
	Winter        *winter = (Winter *) drive->own;
	const gdouble  t = drive->time;
	const gboolean on = t >= KEY + 0.7 && t < SECOND - 1.0;    /* all left on last night, until it is switched off */
	const gboolean fan = on || t >= FAN;
	gboolean       turns, running;

	example_drive_read (&winter->car);
	(void) lrg_motor_vehicle_component_read_car (winter->car.motor, &winter->now);
	running = winter->now.motor.running;
	if (running && winter->started == 0.0)
		winter->started = t;
	if (t < 1.0)
		winter->at_first = winter->now.clearness;
	if (t < LEAVE)
		winter->after = winter->now.clearness;
	/* two tries of the starter; the second lasts until the engine runs */
	turns = !running && ((t >= KEY + 1.5 && t < SECOND - 1.5) || (t >= SECOND && t < SECOND + 9.0));
	if (turns)
		winter->least_volts = MIN (winter->least_volts, winter->now.volts);
	g_object_set (winter->car.motor,
	              "ignition", t >= KEY, "starter", turns,
	              "lights", on || t >= FAN - 5.0 ? LRG_CAR_LIGHTS_LOW : LRG_CAR_LIGHTS_OFF,
	              "blower", fan ? 1.0f : 0.0f, "warmth", 1.0f, "screen", t < ENOUGH ? 1.0f : 0.5f,
	              "rear-heater", fan,
	              "wipers", t >= WIPE ? 2 : 0, "washer", t >= WIPE + 0.3 && t < WIPE + 1.4, NULL);
	drive->lapse = t >= LAPSE && t < ENOUGH ? FASTER : 1u;
	if (t >= LEAVE)
	{
		const gfloat v = winter->car.now.speed;

		g_object_set (winter->car.motor, "throttle", v < 7.0f ? 0.32f : 0.12f,
		              "steer", t < LEAVE + 4.0 ? 0.0f : 0.22f, "hand-brake", 0.0f, "brake", 0.0f, NULL);
	}
	else
		g_object_set (winter->car.motor, "hand-brake", 1.0f, "brake", 0.4f, NULL);
}

static void
look_winter (ExampleDrive *drive,
             gfloat       *eye,
             gfloat       *target,
             gfloat       *fov)
{
	const Winter     *winter = (const Winter *) drive->own;
	const ExampleCar *car = &winter->car;
	const gfloat      t = (gfloat) drive->time;

	if (g_getenv ("TOP") != NULL) { sscanf (g_getenv ("TOP"), "%f,%f,%f,%f,%f,%f", &eye[0], &eye[1], &eye[2], &target[0], &target[1], &target[2]); *fov = 50.0f; return; }
	if (t < (gfloat) KEY)
	{
		example_drive_place (car, 5.2f - 0.12f * t, 1.55f, -3.6f + 0.18f * t, eye);
		example_drive_place (car, 0.3f, 0.75f, 0.0f, target);
		*fov = 40.0f;
	}
	else if (t < 17.5f)
	{
		/* over the wheel at the dials */
		example_drive_place (car, 0.10f, 1.13f, -0.36f, eye);
		example_drive_place (car, 0.72f, 0.93f, -0.38f, target);
		*fov = 48.0f;
	}
	else if (t < (gfloat) FAN)
	{
		/* its first breath */
		example_drive_place (car, -4.6f, 0.8f, 2.6f, eye);
		example_drive_place (car, -1.4f, 0.65f, 0.0f, target);
		*fov = 42.0f;
	}
	else if (t < (gfloat) LEAVE)
	{
		example_drive_place (car, 0.05f, 1.22f, -0.35f, eye);
		example_drive_place (car, 0.75f, 1.0f, -0.27f, target);
		*fov = 76.0f;
	}
	else if (t < (gfloat) LEAVE + 5.0f)
	{
		eye[0] = 13.0f; eye[1] = 0.7f; eye[2] = -4.0f;
		example_drive_place (car, 0.0f, 0.7f, 0.0f, target);
		*fov = 38.0f;
	}
	else
	{
		eye[0] = 2.0f; eye[1] = 2.4f; eye[2] = -5.0f;
		example_drive_place (car, 0.0f, 0.3f, 0.0f, target);
		*fov = 42.0f;
	}
}

static void
write_winter (ExampleDrive *drive)
{
	const Winter      *winter = (const Winter *) drive->own;
	const Color        white = { 236, 238, 240, 255 };
	const Color        amber = { 246, 176, 66, 255 };
	const gboolean     low = winter->now.volts < 11.0;
	const guint        clock = 6u * 3600u + 52u * 60u + (guint) drive->clock;
	g_autofree gchar  *hour = g_strdup_printf ("%u:%02u:%02u", clock / 3600u, clock / 60u % 60u, clock % 60u);
	g_autofree gchar  *volts = g_strdup_printf ("%.1f V", winter->now.volts);
	g_autofree gchar  *revs = g_strdup_printf ("%.0f rpm", winter->now.motor.rpm);
	g_autofree gchar  *water = g_strdup_printf ("%.0f\302\260C", winter->now.coolant);
	g_autofree gchar  *cabin = g_strdup_printf ("%.0f\302\260C", winter->now.cabin_temperature);
	g_autofree gchar  *clear = g_strdup_printf ("%.0f %%", 100.0 * winter->now.clearness);
	const struct { const gchar *name; const gchar *is; gfloat x; Color color; } rows[] = {
		{ "Battery", volts, 330.0f, low ? amber : white }, { "Engine", revs, 560.0f, white },
		{ "Coolant", water, 800.0f, white }, { "Cabin", cabin, 1010.0f, white }, { "Windscreen", clear, 1200.0f, white }
	};
	/* at the top, or it would hide the hands and the dials */
	const gfloat       y = 40.0f;
	guint              i;

	example_drive_panel (drive, 50.0f, y, 1370.0f, 110.0f);
	example_drive_write (drive, FALSE, 80.0f, y + 15.0f, white, "-9\302\260C outside");
	example_drive_write (drive, FALSE, 80.0f, y + 58.0f, drive->lapse > 1u ? amber : white, hour);
	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		example_drive_write (drive, FALSE, rows[i].x, y + 15.0f, white, rows[i].name);
		example_drive_write (drive, FALSE, rows[i].x, y + 58.0f, rows[i].color, rows[i].is);
	}
}

static gboolean
check_winter (ExampleDrive *drive)
{
	const Winter *winter = (const Winter *) drive->own;

	g_print ("the starter pulled the battery down to %.1f V; the engine ran at %.1f s\n", winter->least_volts, winter->started);
	g_print ("windscreen %.0f %% clear at first, %.0f %% after %.0f minutes; coolant %.0f, cabin %.0f degrees\n",
	         100.0 * winter->at_first, 100.0 * winter->after, drive->clock / 60.0, winter->now.coolant, winter->now.cabin_temperature);
	g_print ("%.0f m driven\n", (gdouble) hypotf (winter->car.m[12], winter->car.m[14]));
	return winter->started > SECOND && winter->least_volts < 10.5 && winter->at_first < 0.2 && winter->after > 0.7 &&
	       winter->now.coolant > 40.0 && hypotf (winter->car.m[12], winter->car.m[14]) > 15.0f;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"winter-start", "A cold morning: a weak battery, a frozen windscreen, and how both get better.",
		"winter.rlevel", 66.0, sizeof (Winter), open_winter, step_winter, look_winter, write_winter, check_winter
	};

	return example_drive_main (argc, argv, &show);
}
