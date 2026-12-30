/* crash-lab.c - cars run against walls and into each other, and their fronts take it up
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Six crashes in one hall. Each is seen at its own speed until just before the blow, and
 * then slower: not a film that is stretched, but a world that takes smaller steps, so there
 * is a new picture of the metal every half a millisecond.
 *
 * Nothing of how a car folds is written down here. The program gives them their speed.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define CARS   8
#define TAKES  6
#define INSIDE 4                /* from this take on the camera looks at who sits in it */
#define CURVE  600
#define SHOWN  0.14             /* s of a curve */

typedef struct
{
	const gchar *name;
	const gchar *who;
	const gchar *says;
	gfloat       kmh;               /* towards where it points */
	guint        take;
} Runner;

typedef struct
{
	const gchar *title;
	gdouble      begins;            /* s of the film, when they get their speed */
	gdouble      quick;             /* s of the film from when it is no longer slow */
	gfloat       slow;
	gfloat       meets;             /* X where they are when it begins to be slow */
} Take;

static const Runner runners[CARS] = {
	{ "First", "bruno", "coupe", 56.0f, 0 },
	{ "Yields", "bruno", "with crumple", 56.0f, 1 },
	{ "Stiff", "bruno", "without", 56.0f, 1 },
	{ "Offset", "ada", "hatchback", 50.0f, 2 },
	{ "East", "bruno", "coupe", 50.0f, 3 },
	{ "West", "ada", "hatchback", 50.0f, 3 },
	{ "Belted", "tom", "with a belt", 56.0f, 4 },
	{ "Loose", "tom", "without a belt", 56.0f, 5 }
};

static const Take takes[TAKES] = {
	{ "56 km/h against a wall", 0.0, 0.0, 1.0f, -2.4f },
	{ "The same, with and without a frame that yields", 4.0, 10.6, 24.0f, -2.4f },
	{ "50 km/h, two fifths of the front", 12.0, 19.0, 24.0f, -2.4f },
	{ "Two cars at 50 km/h", 22.0, 29.0, 24.0f, -2.5f },
	{ "56 km/h, with a belt", 31.0, 39.0, 24.0f, -2.4f },
	{ "56 km/h, without a belt", 40.5, 48.5, 24.0f, -2.4f }
};

typedef struct
{
	ExampleCar cars[CARS];
	gboolean   pulled[CARS];        /* by the cable */
	gfloat     before[CARS];        /* m/s ahead */
	gfloat     pull[CARS];          /* g now, over some ms */
	gfloat     hardest[CARS];
	gfloat     curve[CARS][CURVE];
	gdouble    hit[CARS];           /* s of the level's clock, 0: not yet */
	guint      take;
	gdouble    left;                /* s that the doors have been tried */
	gboolean   tried;
	gboolean   opened[2];
	GString   *broken;              /* what the crash of now has broken */
	guint      lines;
	guint      seen;                /* the take whose car was opened */
} Lab;

static gfloat
get_ahead (const ExampleCar *car)
{
	return car->speed[0] * car->m[0] + car->speed[1] * car->m[1] + car->speed[2] * car->m[2];
}

static void
on_broke (LrgMotorVehicleComponent *motor,
          const gchar              *name,
          Lab                      *lab)
{
	const gchar *found;

	(void) motor;
	/* there are many bulbs in a car */
	if (g_str_has_prefix (name, "electric/bulb:"))
		name = "electric/lamps";
	found = strstr (lab->broken->str, name);
	if (found != NULL || lab->lines > 9)
		return;
	g_string_append_printf (lab->broken, "%s\n", name);
	lab->lines++;
}

static void
open_lab (ExampleDrive *drive)
{
	Lab  *lab = (Lab *) drive->own;
	guint i;

	lab->broken = g_string_new (NULL);
	lab->take = TAKES;
	for (i = 0; i < CARS; i++)
	{
		example_drive_find (drive, &lab->cars[i], runners[i].name, runners[i].who);
		if (runners[i].take < INSIDE && i != 2 && i != 5)
			g_signal_connect (lab->cars[i].motor, "broke", G_CALLBACK (on_broke), lab);
	}
	g_object_set (lab->cars[7].motor, "unbelted", "driver", NULL);
	/* a picture takes 16 ms, and a car is stopped within 80 */
	lrg_world3d_set_fixed_step (drive->world, 1.0f / 480.0f);
	lrg_world3d_set_max_substeps (drive->world, 16);
}

static guint
get_take (gdouble time)
{
	guint take = 0;

	while (take + 1 < TAKES && time >= takes[take + 1].begins)
		take++;
	return take;
}

/* A cable pulls a car to the wall, as fast as it should be. */
static void
pull (Lab  *lab,
      guint i)
{
	ExampleCar  *car = &lab->cars[i];
	const gfloat fast = runners[i].kmh / 3.6f;
	const gfloat to[3] = { fast * car->m[0], car->speed[1], fast * car->m[2] };

	lrg_rigid_body_component_set_linear_velocity (car->body, to);
	lab->before[i] = fast;
}

static void
begin_take (Lab  *lab,
            guint take)
{
	guint i;

	lab->take = take;
	g_string_truncate (lab->broken, 0);
	lab->lines = 0;
	for (i = 0; i < CARS; i++)
		if (runners[i].take == take)
			lab->pulled[i] = TRUE;
}

/* Leaves out what is between the camera and the seats. */
static void
open_body (Lab  *lab,
           guint take)
{
	static const gchar *const out[] = { "body-trim", "lining", "windscreen", "side-window-left", "side-window-right", "door-left", "door-right", "rear-window",
		                                "mirror-inside", "wiper-left", "wiper-right", "bonnet", "gear-lever" };
	LrgEntity3D              *car = lab->cars[take + 2].entity, *body = lrg_entity3d_find_child (car, "body", TRUE);
	LrgComponent             *skin = body != NULL ? lrg_entity3d_get_component (body, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	guint                     i;

	/* everything else hangs on it: only its own sheet goes */
	lab->seen = take;
	if (skin != NULL)
		lrg_component_set_enabled (skin, FALSE);
	for (i = 0; i < G_N_ELEMENTS (out); i++)
	{
		LrgEntity3D *part = lrg_entity3d_find_child (car, out[i], TRUE);

		if (part != NULL)
			lrg_entity3d_set_visible (part, FALSE);
	}
}

static void
step_lab (ExampleDrive *drive)
{
	Lab         *lab = (Lab *) drive->own;
	const guint  take = get_take (drive->time);
	const Take  *is = &takes[take];
	const gfloat seconds = DRIVE_STEP / MAX (drive->slow, 1.0f);
	guint        i;
	gfloat       slow = 1.0f;
	gboolean     within = FALSE;

	/* they stand on their wheels first */
	if (take != lab->take && drive->time >= is->begins + 0.2)
		begin_take (lab, take);
	/* the cables let go of all of them just before the first one gets there */
	for (i = 0; i < CARS; i++)
		within = within || (runners[i].take == lab->take && fabsf (lab->cars[i].m[12]) < fabsf (is->meets) + 0.1f);
	if (within && take >= INSIDE && lab->take == take && lab->seen != take)
		open_body (lab, take);
	for (i = 0; i < CARS; i++)
	{
		ExampleCar *car = &lab->cars[i];
		gfloat      now, g;

		example_drive_read (car);
		now = get_ahead (car);
		if (runners[i].take != lab->take)
		{
			/* in gear it would creep away */
			g_object_set (car->motor, "brake", 1.0f, NULL);
			continue;
		}
		if (lab->pulled[i])
		{
			lab->pulled[i] = !within;
			if (lab->pulled[i])
				pull (lab, i);
			else
				lab->before[i] = now;
			now = lab->before[i];
		}
		g = (lab->before[i] - now) / seconds / 9.81f;
		lab->before[i] = now;
		lab->pull[i] += (g - lab->pull[i]) * (1.0f - expf (-seconds / 0.004f));
		if (lab->hit[i] <= 0.0 && lab->pull[i] > 3.0f)
			lab->hit[i] = drive->clock;
		if (lab->hit[i] > 0.0)
		{
			const gdouble since = (drive->clock - lab->hit[i]) / SHOWN * CURVE;
			guint         n;

			for (n = (guint) MAX (since, 0.0); n < CURVE && n < (guint) (since + seconds / SHOWN * CURVE + 1.0); n++)
				lab->curve[i][n] = lab->pull[i];
			lab->hardest[i] = MAX (lab->hardest[i], lab->pull[i]);
		}
		if (is->slow > 1.0f && drive->time < is->quick && within)
			slow = is->slow;
		/* everybody brakes once it is over */
		g_object_set (car->motor, "brake", lab->hit[i] > 0.0 ? 1.0f : 0.0f, NULL);
	}
	if (fabsf (slow - drive->slow) > 0.01f)
	{
		drive->slow = slow;
		lrg_world3d_set_fixed_step (drive->world, slow > 1.0f ? DRIVE_STEP / slow : 1.0f / 480.0f);
	}
	/* somebody wants to get out */
	if (lab->take == 2 && drive->time > takes[2].quick + 0.6 && !lab->tried)
	{
		lab->tried = TRUE;
		lab->opened[0] = lrg_motor_vehicle_component_open_door (lab->cars[3].motor, "door-left", 1.0);
		lab->opened[1] = lrg_motor_vehicle_component_open_door (lab->cars[3].motor, "door-right", 1.0);
	}
}

static void
look_lab (ExampleDrive *drive,
          gfloat       *eye,
          gfloat       *target,
          gfloat       *fov)
{
	/* from where, at what, and how wide; the lanes are 30 m apart */
	static const gfloat views[TAKES][7] = {
		{ -1.5f, 1.3f, 6.2f, -1.2f, 0.7f, 0.0f, 42.0f },
		{ -6.0f, 4.6f, 0.0f, -1.3f, 0.2f, 0.0f, 50.0f },
		{ -2.2f, 3.4f, -4.4f, -1.2f, 0.6f, -0.2f, 42.0f },
		{ 0.4f, 3.4f, 5.6f, 0.2f, 0.25f, 0.0f, 48.0f },
		{ -3.4f, 1.5f, -5.6f, -2.4f, 0.6f, 0.0f, 46.0f },
		{ -3.4f, 1.5f, -5.6f, -2.4f, 0.6f, 0.0f, 46.0f }
	};
	const guint   take = get_take (drive->time);
	const gfloat *view = views[take];
	const gfloat  lane = 30.0f * (gfloat) take;
	/* it moves a little all the time */
	const gfloat  goes = (gfloat) (drive->time - takes[take].begins) * 0.05f;

	eye[0] = view[0] + goes;
	eye[1] = view[1];
	eye[2] = view[2] + lane - goes;
	target[0] = view[3];
	target[1] = view[4];
	target[2] = view[5] + lane;
	*fov = view[6];
	if (take >= INSIDE && ((const Lab *) drive->own)->seen == take)
	{
		ExampleCar *car = &((Lab *) drive->own)->cars[take + 2];

		example_drive_place (car, 0.75f, 1.25f, -2.1f, eye);
		example_drive_place (car, -0.18f, 0.66f, 0.0f, target);
		*fov = 40.0f;
	}
	if (take == 2 && drive->time > takes[2].quick)
	{
		const gfloat turn = 0.9f + 0.28f * (gfloat) (drive->time - takes[2].quick);

		eye[0] = target[0] - 5.2f * sinf (turn) - 1.0f;
		eye[1] = 2.3f;
		eye[2] = target[2] - 5.6f * cosf (turn);
		target[0] -= 0.9f;
	}
}

/* How hard the cars of a take are stopped, over time. */
static void
write_curves (ExampleDrive *drive,
              guint         take)
{
	static const Color colors[2] = { { 255, 196, 61, 255 }, { 110, 200, 255, 255 } };
	const Lab         *lab = (const Lab *) drive->own;
	const gfloat       unit = (gfloat) drive->height / 1080.0f;
	const gfloat       left = 1360.0f, low = 1020.0f, wide = 500.0f, high = 170.0f;
	gfloat             top = 40.0f;
	guint              i, n, row = 0;

	for (i = 0; i < CARS; i++)
		if (runners[i].take == take)
			top = MAX (top, 1.1f * lab->hardest[i]);
	example_drive_panel (drive, left - 30.0f, low - high - 90.0f, wide + 60.0f, high + 130.0f);
	for (i = 0; i < CARS; i++)
	{
		g_autofree gchar *text = NULL;
		const Color       color = colors[row % 2];

		if (runners[i].take != take)
			continue;
		text = g_strdup_printf ("%s: %.0f g", runners[i].says, (gdouble) lab->hardest[i]);
		example_drive_write (drive, FALSE, left + (gfloat) row * 270.0f, low - high - 70.0f, color, text);
		for (n = 1; n < CURVE && lab->hit[i] > 0.0 && (gdouble) n / CURVE * SHOWN < drive->clock - lab->hit[i]; n++)
			DrawLineEx ((Vector2) { (left + wide * (gfloat) (n - 1) / CURVE) * unit, (low - high * CLAMP (lab->curve[i][n - 1] / top, 0.0f, 1.0f)) * unit },
			            (Vector2) { (left + wide * (gfloat) n / CURVE) * unit, (low - high * CLAMP (lab->curve[i][n] / top, 0.0f, 1.0f)) * unit }, 4.0f * unit, color);
		row++;
	}
	DrawLineEx ((Vector2) { left * unit, low * unit }, (Vector2) { (left + wide) * unit, low * unit }, 2.0f * unit, (Color) { 200, 200, 200, 200 });
}

static void
write_lab (ExampleDrive *drive)
{
	const Lab        *lab = (const Lab *) drive->own;
	const guint       take = get_take (drive->time);
	g_autofree gchar *text = NULL;
	guint             i, row = 0;

	/* the walls are bright */
	example_drive_panel (drive, 40.0f, 36.0f, MAX (620.0f, 60.0f + 24.0f * (gfloat) strlen (takes[take].title)), take == 1 || take == 3 ? 230.0f : 188.0f);
	example_drive_write (drive, TRUE, 60.0f, 50.0f, RAYWHITE, takes[take].title);
	if (drive->slow > 1.0f)
		text = g_strdup_printf ("1/%.0f of the speed", (gdouble) drive->slow);
	example_drive_write (drive, FALSE, 60.0f, 122.0f, (Color) { 255, 196, 61, 255 }, text != NULL ? text : "as fast as it is");
	write_curves (drive, take);
	for (i = 0; i < CARS; i++)
	{
		g_autofree gchar *is = NULL;
		LrgCrumple       *frame = lrg_motor_vehicle_component_get_crumple (lab->cars[i].motor);

		if (runners[i].take != take)
			continue;
		is = g_strdup_printf ("%s  %.0f km/h, %.2f m shorter", runners[i].says, (gdouble) MAX (3.6f * fabsf (get_ahead (&lab->cars[i])), 0.0f),
		                      frame != NULL ? lrg_crumple_get_crush (frame, 0) : 0.0);
		example_drive_write (drive, FALSE, 60.0f, 172.0f + 42.0f * (gfloat) row++, RAYWHITE, is);
	}
	if (take >= INSIDE && lab->hit[take + 2] > 0.0)
	{
		LrgOccupantLoads  loads;
		LrgOccupantRisks  risks;
		g_autofree gchar *head = NULL, *chest = NULL, *risk = NULL;

		lrg_occupant_get_loads (lrg_motor_vehicle_component_get_occupant (lab->cars[take + 2].motor, LRG_OCCUPANT_SEAT_DRIVER), &loads);
		lrg_occupant_loads_get_risks (&loads, &risks);
		head = g_strdup_printf ("head: HIC %.0f", loads.hic15);
		chest = g_strdup_printf ("chest: %.0f g, %.0f mm in", loads.chest, 1000.0 * loads.deflection);
		risk = g_strdup_printf ("serious injury: %.0f %%", 100.0 * risks.any);
		example_drive_panel (drive, 40.0f, 860.0f, 480.0f, 160.0f);
		example_drive_write (drive, FALSE, 60.0f, 875.0f, RAYWHITE, head);
		example_drive_write (drive, FALSE, 60.0f, 921.0f, RAYWHITE, chest);
		example_drive_write (drive, FALSE, 60.0f, 967.0f, risks.any > 0.2 ? (Color) { 255, 120, 90, 255 } : (Color) { 150, 230, 140, 255 }, risk);
	}
	if (lab->broken->len > 0)
	{
		g_auto(GStrv) names = g_strsplit (lab->broken->str, "\n", -1);

		example_drive_panel (drive, 40.0f, 610.0f, 330.0f, 60.0f + 38.0f * (gfloat) lab->lines);
		example_drive_write (drive, FALSE, 60.0f, 620.0f, (Color) { 255, 120, 90, 255 }, "Broken");
		for (i = 0; names[i] != NULL && names[i][0] != '\0'; i++)
			example_drive_write (drive, FALSE, 60.0f, 660.0f + 38.0f * (gfloat) i, RAYWHITE, names[i]);
	}
	if (lab->tried)
	{
		g_autofree gchar *doors = g_strdup_printf ("door-left %s, door-right %s", lab->opened[0] ? "opens" : "is jammed", lab->opened[1] ? "opens" : "is jammed");

		if (take == 2)
			example_drive_write (drive, FALSE, 60.0f, 260.0f, (Color) { 110, 200, 255, 255 }, doors);
	}
}

/* How far a corner of the front of the car of the third take went back. */
static gdouble
get_corner (const Lab *lab,
            gdouble    side)
{
	const gdouble at[3] = { 1.85, 0.65, side };
	gdouble       moved[3] = { 0.0, 0.0, 0.0 };
	LrgCrumple   *frame = lrg_motor_vehicle_component_get_crumple (lab->cars[3].motor);

	if (frame != NULL)
		lrg_crumple_follow (frame, at, moved);
	return -moved[0];
}

static gboolean
check_lab (ExampleDrive *drive)
{
	const Lab *lab = (const Lab *) drive->own;
	gdouble    shorter[CARS];
	gdouble    corner, other;
	guint      i;

	corner = get_corner (lab, -0.65);
	other = get_corner (lab, 0.65);
	g_print ("the front of the hatchback went back by %.2f m on the left, %.2f m on the right\n", corner, other);
	for (i = 0; i < CARS; i++)
	{
		LrgCrumple *frame = lrg_motor_vehicle_component_get_crumple (lab->cars[i].motor);

		shorter[i] = frame != NULL ? lrg_crumple_get_crush (frame, 0) : 0.0;
		g_print ("%-7s %3.0f g, %.2f m shorter\n", runners[i].name, (gdouble) lab->hardest[i], shorter[i]);
	}
	g_print ("doors: left %s, right %s\n", lab->opened[0] ? "opens" : "jammed", lab->opened[1] ? "opens" : "jammed");
	/* a frame that yields is what makes the difference */
	if (lab->hardest[1] > 45.0f || lab->hardest[2] < 1.8f * lab->hardest[1] || shorter[1] < 0.3 || shorter[2] > 0.0)
		return FALSE;
	for (i = 0; i < 2; i++)
	{
		LrgOccupantLoads loads;
		LrgOccupantRisks risks;

		lrg_occupant_get_loads (lrg_motor_vehicle_component_get_occupant (lab->cars[6 + i].motor, LRG_OCCUPANT_SEAT_DRIVER), &loads);
		lrg_occupant_loads_get_risks (&loads, &risks);
		g_print ("%-7s HIC %.0f, chest %.0f g, risk %.2f\n", runners[6 + i].name, loads.hic15, loads.chest, risks.any);
		/* the belt is what saves them */
		if (i == 0 ? risks.any > 0.1 : risks.any < 0.3)
			return FALSE;
	}
	/* the same crash in steps of another length */
	if (fabs (shorter[0] - shorter[1]) > 0.08)
		return FALSE;
	/* two fifths of the front fold further than all of it, and hold the door that is behind them */
	return corner > 0.5 && corner > other + 0.4 && shorter[4] > 0.15 && shorter[5] > 0.15 && !lab->opened[0] && lab->opened[1];
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"crash-lab", "Cars run against walls and into each other: the systems crumple and occupants of motor-vehicle3d.",
		"crash-lab.rlevel", 50.5, sizeof (Lab), open_lab, step_lab, look_lab, write_lab, check_lab
	};

	return example_drive_main (argc, argv, &show);
}
