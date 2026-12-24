/* air-storm.c - a window breaks in a storm, on libregnum
 *
 * Copyright 2026 Zach Podbielniak
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * data/air/storm.rlevel is an ordinary level with one air-flow3d component.
 * After two seconds this program takes the panes out of the window: that is
 * all it does.  The curtains, the papers, the smoke and the door follow from
 * the air.  --tank and --space show the gas in rooms by itself.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define BREAKS 2.0f              /* s */

static const gchar license_text[] =
	"air-storm - a window breaks in a storm\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

static void
show (LrgWorld3D  *world,
      const gchar *name,
      gboolean     shown)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	if (entity != NULL)
		lrg_entity3d_set_active (entity, shown);
}

/* The panes go, and pieces of them fly in with the wind behind them. */
static void
break_window (LrgWorld3D *world)
{
	LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (world);
	g_autoptr(GRand)  rand = g_rand_new_with_seed (7);
	guint             i;

	show (world, "Pane 1", FALSE);
	show (world, "Pane 2", FALSE);
	for (i = 1; i <= 28; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Shard %u", i);

		show (world, name, TRUE);
	}
	/* bodies are made in the first step */
	lrg_world3d_fixed_update (world, 1.0f / 60.0f);
	for (i = 1; i <= 28; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Shard %u", i);
		LrgEntity3D      *shard = lrg_world3d_find_by_name (world, name);
		LrgComponent     *body = shard != NULL ? lrg_entity3d_get_component (shard, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;
		const gfloat      v[3] = { (gfloat) g_rand_double_range (rand, 2.0, 5.5), (gfloat) g_rand_double_range (rand, -0.5, 1.2),
			                       (gfloat) g_rand_double_range (rand, -1.0, 1.0) };
		const gfloat      w[3] = { (gfloat) g_rand_double_range (rand, -9.0, 9.0), (gfloat) g_rand_double_range (rand, -9.0, 9.0),
			                       (gfloat) g_rand_double_range (rand, -9.0, 9.0) };

		if (body == NULL)
			continue;
		(void) lrg_dynamics_world_set_linear_velocity (physics, lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)), v, NULL);
		(void) lrg_dynamics_world_set_angular_velocity (physics, lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)), w, NULL);
	}
}

static gfloat
door_angle (LrgWorld3D *world)
{
	LrgEntity3D *door = lrg_world3d_find_by_name (world, "Door");
	gfloat       m[16];

	if (door == NULL)
		return 0.0f;
	lrg_entity3d_get_world_matrix (door, m);
	return (gfloat) (atan2f (fabsf (m[2]), fabsf (m[0])) * 180.0 / G_PI);
}

/* What the air says, once in a while. */
static void
report (LrgWorld3D *world,
        gfloat      time)
{
	LrgAirFlowComponent *air = lrg_air_flow_component_find (world);
	LrgAirFlow          *flow = lrg_air_flow_component_get_flow (air);
	const gfloat         desk[3] = { 0.6f, 1.4f, 2.2f };
	const gfloat         room[3] = { 4.0f, 1.2f, 2.0f };
	const gfloat         hall[3] = { 2.0f, 1.2f, 5.4f };
	LrgAirSample         a;
	LrgAirSample         b;
	LrgAirSample         c;

	(void) lrg_air_flow_sample (flow, desk, &a);
	(void) lrg_air_flow_sample (flow, room, &b);
	(void) lrg_air_flow_sample (flow, hall, &c);
	g_print ("%5.2f s: behind the window %4.1f m/s, room %+6.1f Pa against the corridor, %5.1f C, soot %5.1f mg/m3, door %2.0f degrees\n",
	         (gdouble) time, sqrt (a.velocity[0] * a.velocity[0] + a.velocity[1] * a.velocity[1] + a.velocity[2] * a.velocity[2]),
	         b.pressure - c.pressure, (gdouble) b.temperature - 273.15, (gdouble) b.content[LRG_AIR_SOOT] * 1e6,
	         (gdouble) door_angle (world));
}

/* --- gas alone -------------------------------------------------------------- */

static guint
add_box (LrgAirGrid *grid,
         gfloat      x0,
         gfloat      y0,
         gfloat      z0,
         gfloat      x1,
         gfloat      y1,
         gfloat      z1)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       m[16];

	lrg_math3d_identity (m);
	m[12] = 0.5f * (x0 + x1);
	m[13] = 0.5f * (y0 + y1);
	m[14] = 0.5f * (z0 + z1);
	return lrg_air_grid_add_box (grid, half, m, 1);
}

/* Two compartments of 4 x 2.5 x 4 m with a door between them and a hatch to
 * the outside in the second. */
static LrgAirGrid *
make_cabin (guint *out_door,
            guint *out_hatch)
{
	const gfloat min[3] = { -2.0f, -1.0f, -2.0f };
	const gfloat size[3] = { 14.0f, 5.0f, 8.0f };
	LrgAirGrid  *grid = lrg_air_grid_new (min, size, 0.125f);

	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_ALL);
	add_box (grid, -0.25f, -0.25f, -0.25f, 8.5f, 0.0f, 4.25f);
	add_box (grid, -0.25f, 2.5f, -0.25f, 8.5f, 2.75f, 4.25f);
	add_box (grid, -0.25f, 0.0f, -0.25f, 8.5f, 2.5f, 0.0f);
	add_box (grid, -0.25f, 0.0f, 4.0f, 8.5f, 2.5f, 4.25f);
	add_box (grid, -0.25f, 0.0f, 0.0f, 0.0f, 2.5f, 4.0f);
	add_box (grid, 4.0f, 0.0f, 0.0f, 4.25f, 2.5f, 1.5f);
	add_box (grid, 4.0f, 0.0f, 2.5f, 4.25f, 2.5f, 4.0f);
	add_box (grid, 4.0f, 2.0f, 1.5f, 4.25f, 2.5f, 2.5f);
	add_box (grid, 8.25f, 0.0f, 0.0f, 8.5f, 2.5f, 1.75f);
	add_box (grid, 8.25f, 0.0f, 2.25f, 8.5f, 2.5f, 4.0f);
	add_box (grid, 8.25f, 0.0f, 1.75f, 8.5f, 1.0f, 2.25f);
	add_box (grid, 8.25f, 1.5f, 1.75f, 8.5f, 2.5f, 2.25f);
	*out_door = add_box (grid, 4.0f, 0.0f, 1.5f, 4.25f, 2.0f, 2.5f);
	*out_hatch = add_box (grid, 8.25f, 1.0f, 1.75f, 8.5f, 1.5f, 2.25f);
	while (lrg_air_grid_update (grid))
		;
	return grid;
}

static void
print_rooms (LrgAirFlow  *flow,
             gdouble      time,
             const gchar *what)
{
	const gfloat at[2][3] = { { 2.0f, 1.25f, 2.0f }, { 6.5f, 1.25f, 2.0f } };
	guint        i;

	g_print ("%6.1f s ", time);
	for (i = 0; i < 2; i++)
	{
		LrgAirSample air;
		gboolean     rich;
		gdouble      near;

		(void) lrg_air_flow_sample (flow, at[i], &air);
		near = lrg_air_sample_get_flammability (&air, &rich);
		g_print (" | %8.1f hPa %6.1f C  oxygen %4.1f %%", air.pressure / 100.0, (gdouble) air.temperature - 273.15,
		         100.0 * lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN));
		if (near > 0.0)
			g_print ("  propane %4.1f %%%s", 100.0 * lrg_air_sample_get_fraction (&air, LRG_AIR_PROPANE),
			         rich ? " (too rich to burn)" : near >= 1.0 ? " (BURNS)" : "");
		g_print ("  sound %3.0f m/s", lrg_air_sample_get_speed_of_sound (&air));
	}
	g_print ("%s%s\n", what[0] != '\0' ? "  <- " : "", what);
}

/* A bottle with 5 kg of propane leaks in the first room; later the door opens. */
static int
leaking_tank (void)
{
	guint                  door;
	guint                  hatch;
	g_autoptr(LrgAirGrid)  grid = make_cabin (&door, &hatch);
	g_autoptr(LrgAirFlow)  flow = lrg_air_flow_new (grid);
	LrgAirGas             *gas = lrg_air_flow_get_gas (flow);
	const gfloat           at[3] = { 1.0f, 0.4f, 1.0f };
	guint                  source;
	guint                  i;

	g_print ("            the room with the bottle                                       | the room next to it\n");
	source = lrg_air_gas_add_source (gas, at, LRG_AIR_PROPANE, 0.015, 285.0, 0.0);
	for (i = 0; i <= 240 * 60; i++)
	{
		if (i == 120 * 60)
		{
			lrg_air_gas_remove (gas, source);
			lrg_air_grid_set_shape_enabled (grid, door, FALSE);
			while (lrg_air_grid_update (grid))
				;
		}
		if (i % (20 * 60) == 0)
			print_rooms (flow, i / 60.0, i == 120 * 60 ? "the leak is closed and the door opened" : "");
		lrg_air_flow_step (flow, 1.0 / 60.0);
	}
	return 0;
}

/* The hatch blows off in space; the door stands open, then a crew member shuts
 * it. */
static int
lost_air (void)
{
	guint                  door;
	guint                  hatch;
	g_autoptr(LrgAirGrid)  grid = make_cabin (&door, &hatch);
	g_autoptr(LrgAirFlow)  flow = NULL;
	LrgAirSample           nothing;
	const gfloat           near[3] = { 7.0f, 1.25f, 2.0f };
	guint                  i;

	lrg_air_grid_set_shape_enabled (grid, door, FALSE);
	while (lrg_air_grid_update (grid))
		;
	flow = lrg_air_flow_new (grid);
	memset (&nothing, 0, sizeof nothing);
	g_object_set (lrg_air_flow_get_gas (flow), "gravity", 0.0, NULL);
	lrg_air_gas_set_outside (lrg_air_flow_get_gas (flow), &nothing);
	g_print ("            far room                                         | room with the hatch\n");
	for (i = 0; i <= 12 * 60; i++)
	{
		if (i == 60)
			lrg_air_grid_set_shape_enabled (grid, hatch, FALSE);
		if (i == 180)
			lrg_air_grid_set_shape_enabled (grid, door, TRUE);
		if (i == 60 || i == 180)
			while (lrg_air_grid_update (grid))
				;
		if (i % 60 == 0 || (i > 60 && i < 180 && i % 20 == 0))
			print_rooms (flow, i / 60.0, i == 60 ? "the hatch goes" : i == 180 ? "the door is shut" : "");
		if (i == 65)
		{
			gfloat       v[3];
			gfloat       force[3];
			LrgAirSample air;

			lrg_air_flow_get_velocity (near, v, flow);
			(void) lrg_air_flow_sample (flow, near, &air);
			lrg_air_drag_on_person (air.density, v, force);
			g_print ("          a person 1.25 m before the hatch is drawn to it with %.0f N\n", (gdouble) force[0]);
		}
		lrg_air_flow_step (flow, 1.0 / 60.0);
	}
	return 0;
}

/* --- the storm --------------------------------------------------------------- */

int
main (int   argc,
      char *argv[])
{
	static gchar                 *film = NULL;
	static gchar                 *pictures = NULL;
	static gchar                 *level_path = NULL;
	static gchar                 *still = NULL;
	static gdouble                seconds = 9.0;
	static gint                   width = 1280;
	static gint                   height = 720;
	static gboolean               tank = FALSE;
	static gboolean               space = FALSE;
	static gboolean               license = FALSE;
	const GOptionEntry            entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film to PATH.mp4 (needs ffmpeg)", "PATH" },
		{ "pictures", 'p', 0, G_OPTION_ARG_FILENAME, &pictures, "Write a picture a second to DIR", "DIR" },
		{ "still", 0, 0, G_OPTION_ARG_FILENAME, &still, "Path trace the last moment to PATH.png", "PATH" },
		{ "seconds", 's', 0, G_OPTION_ARG_DOUBLE, &seconds, "How long (default 9)", "S" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of the image", "PX" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of the image", "PX" },
		{ "level", 'l', 0, G_OPTION_ARG_FILENAME, &level_path, "Another level", "PATH" },
		{ "tank", 0, 0, G_OPTION_ARG_NONE, &tank, "Gas from a bottle in two rooms, as text", NULL },
		{ "space", 0, 0, G_OPTION_ARG_NONE, &space, "A cabin that loses its air, as text", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license and exit", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext)     context = g_option_context_new ("- a window breaks in a storm");
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgLevel)           level = NULL;
	g_autofree gchar             *directory = NULL;
	FILE                         *pipe = NULL;
	gdouble                       spent[2] = { 0.0, 0.0 };
	gboolean                      broken = FALSE;
	gboolean                      live;
	guint                         frame;

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  air-storm                              # in a window\n"
		"  air-storm --film /tmp/storm.mp4\n"
		"  air-storm --tank\n"
		"  air-storm --space\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("air-storm: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (tank)
		return leaking_tank ();
	if (space)
		return lost_air ();
	live = film == NULL && pictures == NULL && still == NULL;

	SetTraceLogLevel (LOG_WARNING);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	window = grl_window_new (width, height, "air-storm");
	if (!IsWindowReady ())
	{
		g_printerr ("air-storm: no window\n");
		return 1;
	}
	if (live)
		grl_window_set_target_fps (window, 60);
	if (level_path == NULL)
		level_path = g_strdup (g_file_test ("data/air/storm.rlevel", G_FILE_TEST_EXISTS) ? "data/air/storm.rlevel"
		                                                                                : "examples/data/air/storm.rlevel");
	world = lrg_world3d_new ();
	level = lrg_level_load_world3d (level_path, world, &error);
	if (level == NULL)
	{
		g_printerr ("air-storm: %s\n", error->message);
		return 1;
	}
	directory = g_path_get_dirname (level_path);
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (renderer, directory);
	for (frame = 1; frame <= 28; frame++)
	{
		g_autofree gchar *name = g_strdup_printf ("Shard %u", frame);

		show (world, name, FALSE);
	}
	lrg_air_flow_finish (lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world)));
	if (pictures != NULL)
		g_mkdir_with_parents (pictures, 0755);
	for (frame = 0; live ? !grl_window_should_close (window) : (gdouble) frame < seconds * 60.0; frame++)
	{
		const gfloat time = (gfloat) frame / 60.0f;
		gint64       start = g_get_monotonic_time ();

		if (!broken && time >= BREAKS)
		{
			break_window (world);
			broken = TRUE;
		}
		lrg_world3d_step (world, 1.0f / 60.0f);
		spent[0] += (gdouble) (g_get_monotonic_time () - start) / 1000.0;
		start = g_get_monotonic_time ();
		grl_window_begin_drawing (window);
		lrg_world3d_renderer_render (renderer, world, NULL, NULL, 0, 0);
		if (film != NULL || (pictures != NULL && frame % 30u == 0))
		{
			Image shot;

			rlDrawRenderBatchActive ();
			shot = LoadImageFromScreen ();
			ImageFormat (&shot, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
			if (film != NULL && pipe == NULL)
			{
				/* the window may be smaller than what was asked for */
				g_autofree gchar *quoted = g_shell_quote (film);
				g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - "
				                                             "-vf 'crop=trunc(iw/2)*2:trunc(ih/2)*2' -c:v libx264 -crf 18 "
				                                             "-pix_fmt yuv420p %s", shot.width, shot.height, quoted);

				pipe = popen (command, "w");
			}
			if (pipe != NULL)
				(void) fwrite (shot.data, 4, (gsize) shot.width * (gsize) shot.height, pipe);
			if (pictures != NULL && frame % 30u == 0)
			{
				g_autofree gchar *path = g_strdup_printf ("%s/storm-%04.1f.png", pictures, (gdouble) time);

				ExportImage (shot, path);
			}
			UnloadImage (shot);
		}
		grl_window_end_drawing (window);
		spent[1] += (gdouble) (g_get_monotonic_time () - start) / 1000.0;
		if (frame % 30u == 0)
			report (world, time);
	}
	if (pipe != NULL)
		pclose (pipe);
	if (still != NULL)
	{
		g_autoptr(LrgPathTracer) tracer = lrg_path_tracer_new ();
		LrgPathTracerSettings   *settings = lrg_path_tracer_get_settings (tracer);

		lrg_path_tracer_set_base_dir (tracer, directory);
		lrg_path_tracer_settings_set_size (settings, 960, 540);
		g_object_set (settings, "samples", 96u, NULL);
		(void) lrg_path_tracer_add_world (tracer, world);
		if (!lrg_path_tracer_render (tracer, NULL, &error))
		{
			g_printerr ("air-storm: %s\n", error->message);
			return 1;
		}
		{
			g_autoptr(GrlImage) image = lrg_path_tracer_develop (tracer);

			if (image == NULL || !grl_image_export (image, still))
				g_printerr ("air-storm: cannot write %s\n", still);
		}
	}
	if (frame > 0)
		g_print ("%u frames: world %.2f ms, drawing %.2f ms\n", frame, spent[0] / frame, spent[1] / frame);
	lrg_world3d_renderer_release (renderer);
	g_clear_object (&renderer);
	g_clear_object (&world);
	return 0;
}
