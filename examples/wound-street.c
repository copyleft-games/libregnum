/* wound-street.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What wounds cost where one sees them: forty people near by, all in the picture, most of
 * them hit within some seconds.  The same scene runs without the parts "wounds" and
 * "bleeding" first, frame by frame alike, and what is printed is the difference as well as
 * both.  A scene that comes later is dearer to draw, by as much as wounds and more: what
 * --control prints, with both of them without, is to be taken off.
 * Nobody moves but by breathing.
 *
 *   wound-street [--people 40] [--frames 300] [--picture FILE.png] [--far 0] [--off PART] [--control]
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static const gchar *license_text =
	"wound-street - what wounds cost where one sees them\n"
	"Copyright (C) 2026  Zach Podbielniak\n\n"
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

extern void glFinish (void);

static gchar *without_part = NULL;

typedef enum { PHASE_QUIET, PHASE_FIRST, PHASE_HITS, PHASE_AFTER, N_PHASES } Phase;

static const gchar *const phase_names[N_PHASES] = { "before anybody is hit", "the first hit and 30 frames", "the others, one each second frame", "all of them bleed" };

/* ms of each frame: the level, what the processor does for the picture, and all of it with
 * the card at its end; then what the first two took of the processor itself, which other
 * programs do not lengthen */
typedef struct
{
	GArray *parts[N_PHASES][5];
} Times;

static gdouble
thread_ms (void)
{
	struct timespec t;

	clock_gettime (CLOCK_THREAD_CPUTIME_ID, &t);
	return 1e3 * (gdouble) t.tv_sec + 1e-6 * (gdouble) t.tv_nsec;
}

static gint
by_size (gconstpointer a,
         gconstpointer b)
{
	const gdouble x = *(const gdouble *) a;
	const gdouble y = *(const gdouble *) b;

	return (x > y) - (x < y);
}

static void
sum_up (GArray  *times,
        gdouble *mean,
        gdouble *middle,
        gdouble *worst)
{
	guint i;

	*mean = *middle = *worst = 0.0;
	if (times->len == 0)
		return;
	for (i = 0; i < times->len; i++)
		*mean += g_array_index (times, gdouble, i) / times->len;
	g_array_sort (times, by_size);
	*middle = g_array_index (times, gdouble, times->len / 2);
	*worst = g_array_index (times, gdouble, times->len - 1);
}

static Times *
run_street (LrgWorld3DRenderer *renderer,
            GrlWindow          *window,
            GrlRenderTexture   *whole,
            guint               people,
            guint               frames,
            gfloat              far,
            gboolean            on,
            const gchar        *picture)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgLevel)    level = lrg_level_load_world3d ("data/wound/tile.rlevel", world, &error);
	g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
	g_autoptr(GPtrArray)   wounds = g_ptr_array_new_with_free_func (g_object_unref);
	Times                 *times = g_new0 (Times, 1);
	const guint            row = 8;
	guint                  hit = 0;
	guint                  i;
	guint                  k;

	if (level == NULL)
	{
		g_printerr ("wound-street: %s\n", error->message);
		exit (1);
	}
	for (i = 0; i < N_PHASES; i++)
		for (k = 0; k < 5; k++)
			times->parts[i][k] = g_array_new (FALSE, FALSE, sizeof (gdouble));
	if (!on)
	{
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "wounds", LRG_SUBSTANCE_SWITCH_OFF);
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "bleeding", LRG_SUBSTANCE_SWITCH_OFF);
	}
	for (i = 0; i < people; i++)
	{
		g_autoptr(LrgEntity3D)        entity = lrg_entity3d_new_with_name ("somebody");
		g_autoptr(LrgPersonComponent) looks = lrg_person_component_new ("data/wound/shirt.person.yaml");
		LrgWoundComponent            *wound = lrg_wound_component_new ();
		const gfloat                  at[3] = { 0.9f * (gfloat) (i / row) - 1.6f, 0.0f, 0.75f * ((gfloat) (i % row) - 0.5f * (gfloat) (row - 1)) };

		g_object_set (wound, "outfit-path", "data/wound/shirt.outfit.yaml", "flinch", 0.0f, NULL);
		if (without_part != NULL)
			g_object_set (wound, without_part, LRG_WOUND_SWITCH_OFF, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (looks));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (wound));
		lrg_entity3d_set_position (entity, at);
		lrg_world3d_add_entity (world, entity);
		g_ptr_array_add (wounds, wound);
	}
	lrg_camera3d_set_position_xyz (camera, 6.2f + far, 2.6f, 0.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.8f, 0.0f);
	lrg_camera3d_set_fovy (camera, 50.0f);
	lrg_world3d_renderer_reset_history (renderer);
	for (i = 0; i < 180 + 30 + 2 * people + frames; i++)
	{
		const Phase phase = i < 180 ? PHASE_QUIET : i < 210 ? PHASE_FIRST : i < 210 + 2 * people ? PHASE_HITS : PHASE_AFTER;
		const gint64 begin = g_get_monotonic_time ();
		gint64       stepped;
		gint64       drawn;
		gdouble      ms[5];
		gdouble      cpu[3];

		cpu[0] = thread_ms ();
		if (i >= 180 && hit < people && (i == 180 || (i >= 210 && i % 2 == 0)))
		{
			/* arms, legs and chests by turns */
			static const gfloat places[3][2] = { { 1.300f, -0.282f }, { 0.740f, -0.100f }, { 1.280f, 0.050f } };
			LrgWoundComponent  *one = g_ptr_array_index (wounds, hit);
			gfloat              from[3];
			const gfloat        way[3] = { -1.0f, 0.0f, 0.0f };
			LrgLoad             load;

			lrg_entity3d_get_position (lrg_component_get_entity (LRG_COMPONENT (one)), from);
			from[0] += 3.0f;
			from[1] = places[hit % 3][0];
			from[2] += places[hit % 3][1];
			lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.008, 0.00901, 360.0, 100e6);
			load.length = 0.0155;
			(void) lrg_wound_component_strike (one, from, way, &load);
			hit++;
		}
		lrg_world3d_step (world, 1.0f / 60.0f);
		cpu[1] = thread_ms ();
		stepped = g_get_monotonic_time ();
		grl_window_begin_drawing (window);
		(void) lrg_world3d_renderer_render (renderer, world, camera, whole, 0, 0);
		cpu[2] = thread_ms ();
		drawn = g_get_monotonic_time ();
		glFinish ();
		grl_window_end_drawing (window);
		ms[0] = 1e-3 * (gdouble) (stepped - begin);
		ms[1] = 1e-3 * (gdouble) (drawn - stepped);
		ms[2] = 1e-3 * (gdouble) (g_get_monotonic_time () - begin);
		ms[3] = cpu[1] - cpu[0];
		ms[4] = cpu[2] - cpu[1];
		/* the first second is that of shaders and textures */
		for (k = 0; k < 5 && i >= 60; k++)
			g_array_append_val (times->parts[phase][k], ms[k]);
	}
	if (picture != NULL)
	{
		g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (whole);
		g_autoptr(GrlImage)   image = grl_texture_to_image (texture);

		grl_image_flip_vertical (image);
		(void) grl_image_export (image, picture);
	}
	{
		gdouble lost = 0.0;

		hit = 0;
		for (i = 0; i < people; i++)
			hit += lrg_bleeding_get_n_wounds (lrg_wound_component_get_bleeding (g_ptr_array_index (wounds, i))) > 0;
		for (i = 0; i < people; i++)
			lost += lrg_bleeding_get_loss (lrg_wound_component_get_bleeding (g_ptr_array_index (wounds, i)));
		g_print ("%s: %u people, %u hit, %.2f %% of their blood lost\n", on ? "with wounds" : "without", people, hit, 100.0 * lost / MAX (people, 1));
	}
	return times;
}

int
main (int   argc,
      char *argv[])
{
	static const gchar *const parts[5] = { "level", "picture, processor", "whole frame with the card", "level, of the processor", "picture, of the processor" };
	g_autoptr(GOptionContext) context = g_option_context_new ("- what wounds cost where one sees them");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *picture = NULL;
	gint                      people = 40;
	gint                      frames = 300;
	gdouble                   far = 0.0;
	gboolean                  control = FALSE;
	gboolean                  license = FALSE;
	const GOptionEntry        entries[] = {
		{ "people", 'n', 0, G_OPTION_ARG_INT, &people, "How many (default: 40)", "N" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &frames, "Frames after the last hit (default: 300)", "N" },
		{ "picture", 'o', 0, G_OPTION_ARG_FILENAME, &picture, "Write the last picture", "FILE" },
		{ "control", 0, 0, G_OPTION_ARG_NONE, &control, "Both scenes without wounds", NULL },
		{ "off", 0, 0, G_OPTION_ARG_STRING, &without_part, "One of drops, soaking, pools, smears that is not shown", "PART" },
		{ "far", 0, 0, G_OPTION_ARG_DOUBLE, &far, "Metres further away (default: 0)", "M" },
		{ "license", 'l', 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	GrlWindow          *window;
	GrlRenderTexture   *whole;
	LrgWorld3DRenderer *renderer;
	Times              *without;
	Times              *with;
	guint               i;
	guint               k;

	g_option_context_set_description (context,
	                                  "Examples:\n"
	                                  "  wound-street                            forty people, three hundred frames\n"
	                                  "  wound-street --people 80 --far 20       more of them, further away\n"
	                                  "  wound-street --off pools                without the pools\n");
	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("wound-street: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("wound-street: %s\n", error->message);
		return 1;
	}
	people = CLAMP (people, 1, 200);
	frames = CLAMP (frames, 1, 100000);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	window = grl_window_new (320, 180, "wound-street");
	whole = grl_render_texture_new (1280, 720);
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (renderer, "data/wound");
	/* the first is only there to warm up: what comes after it finds shaders and pictures ready */
	(void) run_street (renderer, window, whole, (guint) people, 1, (gfloat) far, FALSE, NULL);
	without = run_street (renderer, window, whole, (guint) people, (guint) frames, (gfloat) far, FALSE, NULL);
	with = run_street (renderer, window, whole, (guint) people, (guint) frames, (gfloat) far, !control, picture);
	g_print ("ms a frame: mean, middle, worst; without | with | more by\n");
	for (i = 0; i < N_PHASES; i++)
		for (k = 0; k < 5; k++)
		{
			gdouble a[3];
			gdouble b[3];

			sum_up (without->parts[i][k], &a[0], &a[1], &a[2]);
			sum_up (with->parts[i][k], &b[0], &b[1], &b[2]);
			g_print ("%-34s %-26s %6.2f %6.2f %6.2f | %6.2f %6.2f %6.2f | %+6.2f %+6.2f %+6.2f\n", phase_names[i], parts[k], a[0], a[1], a[2], b[0], b[1], b[2],
			         b[0] - a[0], b[1] - a[1], b[2] - a[2]);
		}
	lrg_world3d_renderer_release (renderer);
	g_object_unref (renderer);
	g_object_unref (whole);
	g_object_unref (window);
	return 0;
}
