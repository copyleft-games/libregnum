/* house-fire.c - a sofa catches fire, and two minutes later there is no house to be saved
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The program only holds a flame to the sofa.  What burns next, when the window breaks and when
 * the room flashes over follows from the materials, the smoke and the air of the level.
 */

#include <math.h>
#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include "lrg-example-drive.h"

typedef struct
{
	LrgAirFlow *flow;
	gboolean    lit;
	gfloat      ceiling;        /* C, in the living room */
	gfloat      floor_;         /* C, half a metre over the floor */
	gfloat      oxygen;         /* %, at 1.5 m */
	gdouble     watts;
	gdouble     most;
	gdouble     window;         /* s when it broke */
	gdouble     flashover;      /* s when 20 kW/m2 fell on the chair */
	guint       burning;
} House;

static LrgFlameComponent *
fire_of (ExampleDrive *drive,
         const gchar  *name)
{
	return LRG_FLAME_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, name), LRG_TYPE_FLAME_COMPONENT));
}

static void
on_broke (LrgAirPaneComponent *pane,
          gdouble              pressure,
          ExampleDrive        *drive)
{
	(void) pane;
	(void) pressure;
	((House *) drive->own)->window = drive->time;
}

static void
open_house (ExampleDrive *drive)
{
	lrg_flame_component_set_offline (drive->world, TRUE);
	/* the smoke that is seen decides nothing, and without a graphics card it takes minutes */
	if (!drive->draws)
		g_object_set (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Wind"), LRG_TYPE_AIR_FLOW_COMPONENT), "smoke", FALSE, NULL);
	g_signal_connect (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Window"), LRG_TYPE_AIR_PANE_COMPONENT), "broke", G_CALLBACK (on_broke), drive);
}

static void
step_house (ExampleDrive *drive)
{
	static const gchar *const things[] = { "SofaFire", "ArmchairFire", "TableFire", "ShelfFire", "BedFire", "WardrobeFire", "CurtainLFire", "CurtainRFire" };
	static const gfloat       places[3][3] = { { -2.5f, 2.35f, -2.0f }, { -2.5f, 0.5f, -2.0f }, { -2.5f, 1.5f, -2.0f } };
	House                    *house = (House *) drive->own;
	LrgAirFlowComponent      *air = lrg_air_flow_component_find (drive->world);
	LrgAirSample              sample[3];
	gdouble                   flux = 0.0;
	guint                     i;
	gboolean                  good = TRUE;

	if (!house->lit && drive->time > 4.0)
		house->lit = lrg_flame_component_light (fire_of (drive, "SofaFire"));
	house->flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	house->watts = 0.0;
	house->burning = 0;
	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		LrgFlameComponent *fire = fire_of (drive, things[i]);

		house->watts += lrg_flame_component_get_heat (fire, NULL, NULL, NULL);
		house->burning += lrg_flame_component_get_phase (fire) == LRG_BURN_PHASE_BURNING ? 1u : 0u;
	}
	house->most = MAX (house->most, house->watts);
	(void) lrg_flame_component_get_heat (fire_of (drive, "ArmchairFire"), &flux, NULL, NULL);
	if (house->flashover == 0.0 && flux > 20e3)
		house->flashover = drive->time;
	/* the lamps of a room do not live long at 200 C */
	for (i = 0; i < 3 && good; i++)
		good = house->flow != NULL && lrg_air_flow_sample (house->flow, places[i], &sample[i]) && lrg_air_flow_get_layers (house->flow) != NULL
		       /* the room itself, and not the smoke that is only seen */
		       && lrg_air_layers_get_at (lrg_air_flow_get_layers (house->flow), sample[i].room, (gdouble) places[i][1], &sample[i]);
	if (!good)
		return;
	house->ceiling = sample[0].temperature - 273.15f;
	house->floor_ = sample[1].temperature - 273.15f;
	house->oxygen = (gfloat) (100.0 * lrg_air_sample_get_fraction (&sample[2], LRG_AIR_OXYGEN));
	if (house->ceiling > 230.0f)
		lrg_entity3d_set_active (lrg_world3d_find_by_name (drive->world, "Lamp"), FALSE);
}

static void
look_house (ExampleDrive *drive,
            gfloat       *eye,
            gfloat       *target,
            gfloat       *fov)
{
	/* close to the sofa, then the whole house */
	const gfloat t = (gfloat) drive->time;
	const gfloat a = CLAMP ((t - 28.0f) / 34.0f, 0.0f, 1.0f), by = a * a * (3.0f - 2.0f * a);

	eye[0] = -2.2f + 1.6f * by;
	eye[1] = 1.55f + 0.35f * by;
	eye[2] = 1.6f + 5.6f * by;
	target[0] = -3.0f + 2.3f * by;
	target[1] = 0.95f + 0.35f * by;
	target[2] = -2.4f;
	*fov = 55.0f;
}

static void
write_house (ExampleDrive *drive)
{
	const House      *house = (const House *) drive->own;
	const Color       white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	g_autofree gchar *clock = g_strdup_printf ("%u:%02u", (guint) MAX (drive->time - 4.0, 0.0) / 60u, (guint) MAX (drive->time - 4.0, 0.0) % 60u);
	g_autofree gchar *high = g_strdup_printf ("%.0f C under the ceiling", (gdouble) house->ceiling);
	g_autofree gchar *low = g_strdup_printf ("%.0f C near the floor", (gdouble) house->floor_);
	g_autofree gchar *air = g_strdup_printf ("%.0f %% oxygen", (gdouble) house->oxygen);
	g_autofree gchar *heat = g_strdup_printf (house->watts > 1e6 ? "%.1f MW" : "%.0f kW", house->watts > 1e6 ? 1e-6 * house->watts : 1e-3 * house->watts);
	const gchar      *said = NULL;

	example_drive_panel (drive, 50.0f, 896.0f, 1240.0f, 130.0f);
	example_drive_write (drive, TRUE, 80.0f, 926.0f, amber, clock);
	example_drive_write (drive, FALSE, 270.0f, 912.0f, white, high);
	example_drive_write (drive, FALSE, 270.0f, 964.0f, white, low);
	example_drive_write (drive, FALSE, 780.0f, 912.0f, white, air);
	example_drive_write (drive, FALSE, 780.0f, 964.0f, amber, heat);
	if (house->flashover > 0.0 && drive->time < house->flashover + 6.0)
		said = "Flashover: all that can burn does";
	else if (house->window > 0.0 && drive->time < house->window + 4.0 && house->flashover == 0.0)
		said = "The window breaks";
	if (said != NULL)
	{
		example_drive_panel (drive, 1320.0f, 916.0f, 550.0f, 90.0f);
		example_drive_write (drive, FALSE, 1345.0f, 940.0f, white, said);
	}
}

static gboolean
check_house (ExampleDrive *drive)
{
	const House *house = (const House *) drive->own;

	g_print ("the window broke at %.0f s, flashover at %.0f s, up to %.1f MW; %.0f C under the ceiling, %u things burn\n", house->window, house->flashover, 1e-6 * house->most,
	         (gdouble) house->ceiling, house->burning);
	return house->window > 50.0 && house->flashover > 60.0 && house->flashover < 130.0 && house->most > 2.5e6 && house->most < 1.2e7 && house->ceiling > 700.0f && house->ceiling < 1300.0f && house->burning >= 3;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"house-fire", "A sofa catches fire in a house whose front door stands open.",
		"house-fire.rlevel", 135.0, sizeof (House), open_house, step_house, look_house, write_house, check_house
	};

	return example_drive_main (argc, argv, &show);
}
