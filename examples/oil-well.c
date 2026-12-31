/* oil-well.c - a well that blows out, burns for hours, and is blown out
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The program lights a blowout3d, lets hours go by, cools its steel, and sets off two air-charge3d:
 * a small one that is not enough, and what a wheelbarrow holds.  Whether the flames go out is
 * worked out by the engine.
 */

#include <math.h>

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define LIGHTS     (9.0)      /* s of the film */
#define LATER      (22.0)     /* it gets dark for a moment, and hours go by */
#define SMALL      (33.0)     /* the charge that is too small */
#define ROLLS      (41.0)     /* the barrow goes to the well */
#define STANDS     (50.0)
#define BIG        (56.0)
#define SLOW       (8.0f)

typedef struct
{
	LrgBlowoutComponent   *well;
	LrgAirChargeComponent *small;
	LrgAirChargeComponent *big;
	LrgEntity3D           *barrow;
	LrgEntity3D           *wheel;
	gboolean               lit;
	gboolean               later;
	guint                  went[2];
	guint                  outs;           /* times that the flames went out */
	guint                  again;          /* and that steel lit them again */
	gboolean               lit_after_small;
	gboolean               lit_after_big;
	gdouble                bang;           /* s in the level */
	LrgSnuffing            shows[2];
} Well;

static void
on_out (LrgBlowoutComponent *well,
        gpointer             user_data)
{
	(void) well;
	((Well *) user_data)->outs++;
}

static void
on_caught (LrgBlowoutComponent *well,
           gboolean             again,
           gpointer             user_data)
{
	(void) well;
	((Well *) user_data)->again += again ? 1u : 0u;
}

static void
open_well (ExampleDrive *drive)
{
	Well *well = (Well *) drive->own;

	well->well = LRG_BLOWOUT_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Well"), LRG_TYPE_BLOWOUT_COMPONENT));
	well->small = LRG_AIR_CHARGE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "SmallCharge"), LRG_TYPE_AIR_CHARGE_COMPONENT));
	well->big = LRG_AIR_CHARGE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Charge"), LRG_TYPE_AIR_CHARGE_COMPONENT));
	well->barrow = lrg_world3d_find_by_name (drive->world, "Barrow");
	well->wheel = lrg_world3d_find_by_name (drive->world, "Wheel");
	g_signal_connect (well->well, "went-out", G_CALLBACK (on_out), well);
	g_signal_connect (well->well, "caught", G_CALLBACK (on_caught), well);
	lrg_flame_component_set_offline (drive->world, TRUE);
}

static gfloat
ease (gdouble t)
{
	const gfloat x = (gfloat) CLAMP (t, 0.0, 1.0);

	return x * x * (3.0f - 2.0f * x);
}

/* What @kg do to it from @far m: for the words on the picture. */
static void
ask (Well        *well,
     gdouble      kg,
     gdouble      far,
     LrgSnuffing *out)
{
	LrgBlowoutSpec  spec;
	LrgBlowoutState state;
	LrgBlowoutJet   jet;
	LrgSnuffFire    fire;

	lrg_blowout_component_get_spec (well->well, &spec);
	lrg_blowout_component_get_state (well->well, &state);
	lrg_blowout_get_jet (&spec, &state, &jet);
	lrg_snuff_fire_init (&fire, jet.watts, spec.bore);
	fire.hottest = state.kelvin;
	fire.lights = spec.lights;
	(void) lrg_snuff_blast (&fire, kg, far, LRG_BLAST_BURST_GROUND, out);
}

/* Two water cannons on the steel, or none: nobody stands there when it goes off. */
static void
set_hoses (ExampleDrive *drive,
           gboolean      on)
{
	guint i;

	for (i = 0; i < 2u; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Nozzle%u", i);

		g_object_set (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, name), LRG_TYPE_SPRAYER_COMPONENT), "on", on, NULL);
	}
}

static void
step_well (ExampleDrive *drive)
{
	Well         *well = (Well *) drive->own;
	const gdouble time = drive->time;

	if (!well->lit && time >= LIGHTS)
		well->lit = lrg_blowout_component_light (well->well);
	if (!well->later && time >= LATER)
	{
		LrgBlowoutState state;

		/* its steel is as hot as it gets, until water comes */
		lrg_blowout_component_get_state (well->well, &state);
		state.kelvin = 1180.0;
		state.out += 160.0;
		lrg_blowout_component_set_state (well->well, &state);
		set_hoses (drive, TRUE);
		well->later = TRUE;
	}
	if (well->went[0] == 0 && time >= SMALL)
	{
		ask (well, 6.0, 4.7, &well->shows[0]);
		(void) lrg_air_charge_component_detonate (well->small, 0.0);
		well->went[0] = 1;
	}
	if (time > SMALL + 5.0 && time < SMALL + 5.1)
	{
		LrgBlowoutState state;

		lrg_blowout_component_get_state (well->well, &state);
		well->lit_after_small = state.lit;
	}
	/* 17 m in nine seconds, as fast as somebody walks who does not like it there */
	if (time >= ROLLS && well->went[1] == 0)
	{
		const gfloat by = ease ((time - ROLLS) / (STANDS - ROLLS));
		const gfloat at[3] = { -17.0f + 14.0f * by, 0.004f * sinf (40.0f * by), 0.4f * (1.0f - by) };
		gfloat       roll[4], stand[4], all[4];
		const gfloat across[3] = { 0.0f, 0.0f, 1.0f }, ahead[3] = { 1.0f, 0.0f, 0.0f };

		lrg_entity3d_set_position (well->barrow, at);
		lrg_math3d_quat_from_axis_angle (across, -14.0f * by / 0.196f, roll);
		lrg_math3d_quat_from_axis_angle (ahead, 1.5708f, stand);
		lrg_math3d_quat_multiply (roll, stand, all);
		lrg_entity3d_set_rotation (well->wheel, all);
	}
	if (well->went[1] == 0 && time >= BIG)
	{
		ask (well, 110.0, 3.0, &well->shows[1]);
		(void) lrg_air_charge_component_detonate (well->big, 0.0);
		lrg_entity3d_set_visible (well->barrow, FALSE);
		well->went[1] = 1;
		set_hoses (drive, FALSE);
		well->bang = drive->clock;
	}
	drive->slow = well->went[1] != 0 && drive->clock < well->bang + 0.55 ? SLOW : 1.0f;
	{
		LrgBlowoutState state;

		lrg_blowout_component_get_state (well->well, &state);
		well->lit_after_big = well->went[1] != 0 && state.lit;
	}
}

static gboolean
well_is_gone (ExampleDrive *drive)
{
	return ((const Well *) drive->own)->went[1] != 0;
}

static void
look_well (ExampleDrive *drive,
           gfloat       *eye,
           gfloat       *target,
           gfloat       *fov)
{
	/* eye, target, view: near the pipe; far off; over the barrow; far off again; low, at the oil that runs */
	static const gfloat views[][7] = {
		{ 7.0f, 1.7f, 9.5f, 0.0f, 3.4f, 0.0f, 52.0f }, { 24.0f, 3.2f, 44.0f, 0.0f, 13.5f, 0.0f, 50.0f }, { 34.0f, 2.4f, 38.0f, 0.0f, 15.5f, 0.0f, 50.0f },
		{ -21.0f, 1.9f, 6.4f, -9.5f, 2.6f, 0.0f, 54.0f }, { -15.0f, 1.9f, 27.0f, 0.0f, 8.0f, 0.0f, 54.0f }, { 6.0f, 1.5f, 11.5f, 0.0f, 2.6f, 0.0f, 54.0f }
	};
	static const struct { gdouble from, till; guint a, b; } cuts[] = {
		{ 0.0, 5.0, 0, 0 }, { 5.0, 9.0, 0, 1 }, { 9.0, LATER, 1, 1 }, { LATER, 40.0, 2, 2 }, { 40.0, 52.5, 3, 3 }, { 52.5, 78.0, 4, 4 }, { 78.0, 84.0, 4, 5 }, { 84.0, 1000.0, 5, 5 }
	};
	const gdouble time = drive->time;
	guint         i, k;
	gfloat        by;

	for (i = 0; i + 1u < G_N_ELEMENTS (cuts) && time >= cuts[i].till; i++)
		;
	by = ease ((time - cuts[i].from) / (cuts[i].till - cuts[i].from));
	for (k = 0; k < 3; k++)
	{
		eye[k] = views[cuts[i].a][k] + by * (views[cuts[i].b][k] - views[cuts[i].a][k]);
		target[k] = views[cuts[i].a][3 + k] + by * (views[cuts[i].b][3 + k] - views[cuts[i].a][3 + k]);
	}
	*fov = views[cuts[i].a][6] + by * (views[cuts[i].b][6] - views[cuts[i].a][6]);
	/* it goes along with the barrow */
	if (cuts[i].a == 3)
	{
		const gfloat on = 14.0f * ease ((time - ROLLS) / (STANDS - ROLLS));

		eye[0] += 0.62f * on;
		target[0] += 0.72f * on;
		target[1] += 0.12f * on;
	}
	/* the ground shakes when it goes off */
	if (well_is_gone (drive))
	{
		const gfloat t = (gfloat) (drive->clock - ((const Well *) drive->own)->bang - 0.12);

		if (t > 0.0f && t < 0.8f)
		{
			eye[1] += 0.07f * expf (-5.0f * t) * sinf (62.0f * t);
			eye[0] += 0.05f * expf (-5.0f * t) * sinf (47.0f * t + 1.0f);
		}
	}
}

static void
write_well (ExampleDrive *drive)
{
	const Well       *well = (const Well *) drive->own;
	const Color       white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	const gdouble     time = drive->time;
	g_autofree gchar *second = NULL;
	const gchar      *first = NULL;
	LrgBlowoutSpec    spec;
	LrgBlowoutState   state;
	LrgBlowoutJet     jet;

	{
		const gfloat dark = 1.0f - fabsf ((gfloat) (time - LATER)) / 1.2f;

		if (dark > 0.0f)
			DrawRectangle (0, 0, 7680, 4320, Fade (BLACK, CLAMP (1.5f * dark, 0.0f, 1.0f)));
	}
	if (drive->frame < 3)
		return;
	lrg_blowout_component_get_spec (well->well, &spec);
	lrg_blowout_component_get_state (well->well, &state);
	lrg_blowout_get_jet (&spec, &state, &jet);
	if (time > LATER && time < LATER + 5.0)
		example_drive_write (drive, TRUE, 80.0f, 80.0f, white, "Four hours later");
	if (time < LIGHTS)
	{
		first = "A well blows out";
		second = g_strdup_printf ("%.0f kg/s of oil and gas, %.0f m/s at the pipe", jet.oil + jet.gas, jet.speed);
	}
	else if (time < LATER)
	{
		first = "Lit";
		second = g_strdup_printf ("%.0f MW", 1e-6 * jet.watts);
	}
	else if (time < SMALL)
	{
		first = "Water on the steel";
		second = g_strdup_printf ("%.0f C at the pipe", state.kelvin - 273.15);
	}
	else if (time < SMALL + 7.0)
	{
		first = "6 kg of TNT";
		second = g_strdup_printf ("moves the flames %.1f m, it takes %.1f", well->shows[0].way, well->shows[0].needs_way);
	}
	else if (time > ROLLS + 1.0 && time < BIG)
	{
		first = "110 kg of TNT";
		second = g_strdup ("in a wheelbarrow");
	}
	else if (well->went[1] != 0 && time < 86.0)
	{
		first = state.lit ? "110 kg of TNT" : "The flames are off their fuel";
		second = drive->slow > 1.0f ? g_strdup_printf ("%.0f times slower", (gdouble) drive->slow)
		                            : g_strdup_printf ("moved %.1f m, it takes %.1f", well->shows[1].way, well->shows[1].needs_way);
	}
	else if (time >= 86.0)
	{
		first = "The oil still comes";
		second = g_strdup_printf ("%.0f kg/s", jet.oil + jet.gas);
	}
	if (first == NULL)
		return;
	example_drive_panel (drive, 50.0f, 896.0f, 900.0f, 130.0f);
	example_drive_write (drive, FALSE, 80.0f, 910.0f, amber, first);
	example_drive_write (drive, FALSE, 80.0f, 962.0f, white, second);
}

static gboolean
check_well (ExampleDrive *drive)
{
	const Well     *well = (const Well *) drive->own;
	LrgBlowoutState state;

	lrg_blowout_component_get_state (well->well, &state);
	g_print ("6 kg: %.0f m/s and %.2f m of %.2f, the fire %s; 110 kg: %.0f m/s and %.2f m of %.2f, the fire %s; out %u times, lit again by its steel %u times (%.0f C in the end)\n", well->shows[0].speed,
	         well->shows[0].way, well->shows[0].needs_way, well->lit_after_small ? "burns on" : "is out", well->shows[1].speed, well->shows[1].way, well->shows[1].needs_way,
	         state.lit ? "burns on" : "is out", well->outs, well->again, state.kelvin - 273.15);
	return well->lit && well->lit_after_small && !state.lit && well->outs == 1u && well->again == 0;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"oil-well", "A well that blows out, burns for hours, and is blown out.",
		"oil-well.rlevel", 96.0, sizeof (Well), open_well, step_well, look_well, write_well, check_well
	};

	return example_drive_main (argc, argv, &show);
}
