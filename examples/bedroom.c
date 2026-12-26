/* bedroom.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Plays a level with soft things in it, by itself and without a window that anybody sees, and
 * makes a film or a picture of it.
 *
 *   bedroom                                   data/soft/first.rlevel, in words
 *   bedroom --film FILE.mp4                   as a film (needs ffmpeg)
 *   bedroom --level data/soft/skin.rlevel --picture FILE.png --at 6
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const gchar *license_text =
	"bedroom - plays a level with soft things in it\n"
	"Copyright (C) 2026  Ben Doty\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define STEP (1.0f / 60.0f)

/* what became of everybody, once a second */
static void
tell (LrgWorld3D *world,
      gdouble     time)
{
	static const gchar *const states[] = { "stands", "steps", "flies", "falls", "lies", "gets up", "is limp" };
	g_autoptr(GPtrArray)      people = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIVING_COMPONENT);
	guint                     i;

	for (i = 0; i < people->len; i++)
	{
		LrgLivingComponent *living = g_ptr_array_index (people, i);
		LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (living));
		LrgLivingBody      *body = lrg_living_component_get_body (living);
		LrgComponent       *person = lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT);
		gfloat              head[3] = { 0.0f, 0.0f, 0.0f };

		if (person != NULL)
			(void) lrg_person_component_get_bone_position (LRG_PERSON_COMPONENT (person), "head", head);
		g_print ("%4.1f s  %s %s; head at %.2f %.2f %.2f\n", time, lrg_entity3d_get_name (entity),
		         body != NULL ? states[MIN (lrg_living_body_get_state (body), G_N_ELEMENTS (states) - 1u)] : "is animated", head[0], head[1], head[2]);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext)     context = g_option_context_new ("- plays a level with soft things in it");
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *film = NULL, *picture = NULL, *file = NULL, *folder = NULL;
	gdouble                       seconds = 8.0, at = 4.0, took = 0.0;
	gint                          width = 1280, height = 720;
	gboolean                      license = FALSE;
	const GOptionEntry            entries[] = {
		{ "level", 0, 0, G_OPTION_ARG_FILENAME, &file, "Which one (default: data/soft/first.rlevel)", "FILE" },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film (needs ffmpeg)", "FILE" },
		{ "picture", 'p', 0, G_OPTION_ARG_FILENAME, &picture, "Write a picture", "FILE" },
		{ "at", 0, 0, G_OPTION_ARG_DOUBLE, &at, "Of that second (default: 4)", "SECONDS" },
		{ "seconds", 's', 0, G_OPTION_ARG_DOUBLE, &seconds, "How long (default: 8)", "SECONDS" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "In pixels (default: 1280)", "PIXELS" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "In pixels (default: 720)", "PIXELS" },
		{ "license", 'l', 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GrlRenderTexture)   whole = NULL;
	FILE                         *pipe = NULL;
	guint                         i, n;
	gint                          result = 0;

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context, "Run it from the examples directory.\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("bedroom: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (file == NULL)
		file = g_strdup ("data/soft/first.rlevel");
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("bedroom: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	if (film != NULL || picture != NULL)
	{
		window = grl_window_new (320, 180, "bedroom");
		if (window == NULL)
		{
			g_printerr ("bedroom: no window\n");
			return 1;
		}
		whole = grl_render_texture_new (width, height);
		renderer = lrg_world3d_renderer_new ();
		folder = g_path_get_dirname (file);
		lrg_world3d_renderer_set_base_dir (renderer, folder);
	}
	level = lrg_level_load_world3d (file, world, &error);
	if (level == NULL)
	{
		g_printerr ("bedroom: %s\n", error->message);
		return 1;
	}
	lrg_world3d_ensure_physics (world);
	{
		g_autoptr(GPtrArray) people = lrg_world3d_get_components_of_type (world, LRG_TYPE_PERSON_COMPONENT);

		for (i = 0; i < people->len; i++)
			g_object_set (g_ptr_array_index (people, i), "wait", TRUE, NULL);
	}
	if (film != NULL)
	{
		g_autofree gchar *quoted = g_shell_quote (film);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -vf vflip -c:v libx264 -preset veryfast -crf 21 "
		                                             "-pix_fmt yuv420p -movflags +faststart %s", width, height, quoted);

		pipe = popen (command, "w");
	}
	n = (guint) (seconds / STEP + 0.5);
	for (i = 0; i < n; i++)
	{
		const gint64 begun = g_get_monotonic_time ();

		lrg_world3d_step (world, STEP);
		took += (g_get_monotonic_time () - begun) / 1000.0;
		if (i % 60 == 0)
			tell (world, i * STEP);
		if (renderer == NULL)
			continue;
		grl_window_begin_drawing (window);
		(void) lrg_world3d_renderer_render (renderer, world, NULL, whole, 0, 0);
		if (pipe != NULL || (picture != NULL && i == (guint) (at / STEP)))
		{
			g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (whole);
			Image                 image = LoadImageFromTexture (*(const Texture2D *) grl_texture_get_handle (texture));

			if (pipe != NULL)
				(void) fwrite (image.data, 4, (gsize) image.width * (gsize) image.height, pipe);
			if (picture != NULL && i == (guint) (at / STEP))
			{
				ImageFlipVertical (&image);
				if (!ExportImage (image, picture))
					result = 1;
			}
			UnloadImage (image);
		}
		grl_window_end_drawing (window);
	}
	g_print ("%.2f ms a step on average, all of the level\n", took / MAX (n, 1u));
	if (pipe != NULL)
		(void) pclose (pipe);
	if (renderer != NULL)
		lrg_world3d_renderer_release (renderer);
	g_clear_object (&renderer);
	g_clear_object (&whole);
	g_clear_object (&level);
	g_clear_object (&world);
	g_clear_object (&window);
	lrg_engine_shutdown (lrg_engine_get_default ());
	return result;
}
