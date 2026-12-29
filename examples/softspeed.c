/* softspeed.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How long a step of a level with soft things takes, second by second: by the clock, by the
 * processor time of the thread that the level runs on and of all threads, and in instructions,
 * which stay the same beside other work.  Without --seen it opens no window; then hair and skin
 * that nobody sees do less.
 *
 *   softspeed                                 five levels, one line for each
 *   softspeed --each data/soft/first.rlevel   one of them, second by second
 *   softspeed --seconds 10 people:5 crate     five people on five beds; a crate on foam
 */

#include <libregnum.h>
#include <graylib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef __linux__
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

static const gchar *license_text =
	"softspeed - how long a step with soft things takes\n"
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
#define MOST (120u)     /* s */

typedef struct
{
	gdouble clock, own, all;      /* ms */
	gdouble count;                /* millions of instructions, of all threads */
} Cost;

/* a processor with two kinds of cores counts for each of them */
static gint counters[2] = { -1, -1 };

/* before any thread is made, or those are not counted */
static void
open_counters (void)
{
#ifdef __linux__
	static const gchar *const kinds[2] = { "/sys/bus/event_source/devices/cpu_core/type", "/sys/bus/event_source/devices/cpu_atom/type" };
	guint i;

	for (i = 0; i < 2; i++)
	{
		struct perf_event_attr what;
		g_autofree gchar      *kind = NULL;
		const gboolean         mixed = g_file_get_contents (kinds[i], &kind, NULL, NULL);

		if (!mixed && i > 0)
			break;
		memset (&what, 0, sizeof what);
		what.type = PERF_TYPE_HARDWARE;
		what.size = sizeof what;
		what.config = PERF_COUNT_HW_INSTRUCTIONS | (mixed ? g_ascii_strtoull (kind, NULL, 10) << 32 : 0);
		what.exclude_kernel = 1;
		what.exclude_hv = 1;
		what.inherit = 1;
		counters[i] = (gint) syscall (SYS_perf_event_open, &what, 0, -1, -1, 0);
	}
#endif
}

static gdouble
read_time (clockid_t which)
{
	struct timespec t;

	clock_gettime (which, &t);
	return 1e3 * (gdouble) t.tv_sec + 1e-6 * (gdouble) t.tv_nsec;
}

static void
look (Cost *out)
{
	guint64 n = 0;

#ifdef __linux__
	guint i;

	for (i = 0; i < 2; i++)
	{
		guint64 one = 0;

		if (counters[i] >= 0 && read (counters[i], &one, sizeof one) == (gssize) sizeof one)
			n += one;
	}
#endif
	out->clock = read_time (CLOCK_MONOTONIC);
	out->own = read_time (CLOCK_THREAD_CPUTIME_ID);
	out->all = read_time (CLOCK_PROCESS_CPUTIME_ID);
	out->count = 1e-6 * (gdouble) n;
}

/* the nodes of first.rlevel from the bedstead on, once more for each of @n, 4 m apart */
static LrgLevel *
open_people (LrgWorld3D  *world,
             guint        n,
             GError     **error)
{
	g_autofree gchar             *text = NULL;
	g_autoptr(GString)            all = NULL;
	g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
	g_auto(GStrv)                 lines = NULL;
	LrgLevel                     *level;
	gchar                        *begins;
	guint                         i, k;

	if (!g_file_get_contents ("data/soft/first.rlevel", &text, NULL, error))
		return NULL;
	begins = strstr (text, "  - name: Bedstead\n");
	g_return_val_if_fail (begins != NULL, NULL);
	all = g_string_new_len (text, begins - text);
	g_string_replace (all, "half_extents: [4, 0.1, 4]", "half_extents: [4, 0.1, 40]", 0);
	lines = g_strsplit (begins, "\n", -1);
	for (i = 0; i < n; i++)
		for (k = 0; lines[k] != NULL; k++)
		{
			gdouble x, y, z;
			gchar   *place = strstr (lines[k], "location: [");

			if (g_str_has_prefix (lines[k], "  - name: Robin"))
				g_string_append_printf (all, "  - name: Robin%u\n    transform: {location: [0, 0, %u]}\n", i, 4u * i);
			else if (g_str_has_prefix (lines[k], "  - name: "))
				g_string_append_printf (all, "%s%u\n", lines[k], i);
			else if (place != NULL && sscanf (place, "location: [%lf, %lf, %lf]", &x, &y, &z) == 3)
			{
				const gchar *rest = strchr (place, ']') + 1;
				gchar        a[2][G_ASCII_DTOSTR_BUF_SIZE];

				g_string_append_len (all, lines[k], place - lines[k]);
				g_string_append_printf (all, "location: [%s, %s, %g]%s\n", g_ascii_formatd (a[0], sizeof a[0], "%g", x), g_ascii_formatd (a[1], sizeof a[1], "%g", y), z + 4.0 * i, rest);
			}
			else
				g_string_append_printf (all, "%s\n", lines[k]);
		}
	level = lrg_level_serializer_load_from_data (reader, all->str, -1, error);
	if (level != NULL && !lrg_level_instantiate_3d_with_base_dir (level, world, NULL, "data/soft", error))
		g_clear_object (&level);
	return level;
}

static LrgLevel *
open_crate (LrgWorld3D  *world,
            GError     **error)
{
	static const gchar text[] =
		"type: level\nname: crate\nmaterials: {soft: on}\nnodes:\n"
		"  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [5, 0.5, 5]}]}\n"
		"  - name: Foam\n    transform: {location: [0, 0.1, 0]}\n    components:\n    - {type: mesh-renderer, props: {}}\n"
		"    - {type: softbody3d, props: {material: soft-foam, size-x: 0.4, size-y: 0.2, size-z: 0.4, cell: 0.0667}}\n"
		"  - name: Crate\n    transform: {location: [0, 0.6, 0]}\n    physics: {body: dynamic, mass: 10, shapes: [{kind: box, half_extents: [0.15, 0.1, 0.15]}]}\n";
	g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
	LrgLevel                     *level = lrg_level_serializer_load_from_data (reader, text, -1, error);

	if (level != NULL && !lrg_level_instantiate_3d_with_base_dir (level, world, NULL, ".", error))
		g_clear_object (&level);
	return level;
}

/* what somebody would see it with; NULL: nobody does */
typedef struct
{
	GrlWindow        *window;
	GrlRenderTexture *whole;
} Eye;

static gint
compare (gconstpointer a,
         gconstpointer b)
{
	const gdouble x = *(const gdouble *) a, y = *(const gdouble *) b;

	return x < y ? -1 : x > y;
}

static gboolean
measure (const gchar *what,
         guint        seconds,
         gint         threads,
         gboolean     each,
         const Eye   *eye,
         FILE        *times,
         GError     **error)
{
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(LrgLevel)   level = NULL;
	g_autoptr(GPtrArray)  people = NULL;
	g_autofree gdouble   *clocks = g_new0 (gdouble, 60u * seconds), *owns = g_new0 (gdouble, 60u * seconds);
	Cost                  by_second[MOST], before, after;
	Cost                  mean = { 0.0, 0.0, 0.0, 0.0 }, worst = { 0.0, 0.0, 0.0, 0.0 };
	guint                 i, k;

	if (g_str_has_prefix (what, "people:"))
		level = open_people (world, CLAMP ((guint) g_ascii_strtoull (what + 7, NULL, 10), 1u, 40u), error);
	else if (strcmp (what, "crate") == 0)
		level = open_crate (world, error);
	else
		level = lrg_level_load_world3d (what, world, error);
	if (level == NULL)
		return FALSE;
	lrg_world3d_ensure_physics (world);
	people = lrg_world3d_get_components_of_type (world, LRG_TYPE_PERSON_COMPONENT);
	for (i = 0; i < people->len; i++)
		g_object_set (g_ptr_array_index (people, i), "wait", TRUE, NULL);
	memset (by_second, 0, sizeof by_second);
	if (eye != NULL)
	{
		renderer = lrg_world3d_renderer_new ();
		lrg_world3d_renderer_set_base_dir (renderer, "data/soft");
	}
	/* making it all is not the question here */
	lrg_world3d_step (world, STEP);
	if (threads >= 0 && lrg_soft_world_get_for_level (world) != NULL)
		lrg_soft_world_set_threads (lrg_soft_world_get_for_level (world), (guint) threads);
	for (i = 0; i < 60u * seconds; i++)
	{
		Cost *c = &by_second[i / 60u];

		look (&before);
		lrg_world3d_step (world, STEP);
		look (&after);
		clocks[i] = after.clock - before.clock;
		owns[i] = after.own - before.own;
		if (times != NULL)
			fprintf (times, "%.6f %.6f\n", 1e-3 * before.clock, 1e-3 * after.clock);
		c->clock += clocks[i] / 60.0;
		c->own += owns[i] / 60.0;
		c->all += (after.all - before.all) / 60.0;
		c->count += (after.count - before.count) / 60.0;
		if (eye != NULL)
		{
			grl_window_begin_drawing (eye->window);
			(void) lrg_world3d_renderer_render (renderer, world, NULL, eye->whole, 0, 0);
			grl_window_end_drawing (eye->window);
		}
	}
	for (k = 0; k < seconds; k++)
	{
		mean.clock += by_second[k].clock / seconds;
		mean.own += by_second[k].own / seconds;
		mean.all += by_second[k].all / seconds;
		mean.count += by_second[k].count / seconds;
		worst.clock = MAX (worst.clock, by_second[k].clock);
		worst.own = MAX (worst.own, by_second[k].own);
		worst.all = MAX (worst.all, by_second[k].all);
		worst.count = MAX (worst.count, by_second[k].count);
		if (each)
			g_print ("  second %2u  clock %7.2f  own %7.2f  all %7.2f ms  %8.2f M\n", k + 1u, by_second[k].clock, by_second[k].own, by_second[k].all, by_second[k].count);
	}
	if (renderer != NULL)
		lrg_world3d_renderer_release (renderer);
	qsort (clocks, 60u * seconds, sizeof *clocks, compare);
	qsort (owns, 60u * seconds, sizeof *owns, compare);
	g_print ("%-28s mean %6.2f %6.2f %6.2f %8.2f | worst second %6.2f %6.2f %6.2f %8.2f | worst frame %6.2f %6.2f | last second %6.2f %6.2f %6.2f %8.2f\n",
	         strrchr (what, '/') != NULL ? strrchr (what, '/') + 1 : what, mean.clock, mean.own, mean.all, mean.count, worst.clock, worst.own, worst.all, worst.count, clocks[60u * seconds - 1u],
	         owns[60u * seconds - 1u], by_second[seconds - 1u].clock, by_second[seconds - 1u].own, by_second[seconds - 1u].all, by_second[seconds - 1u].count);
	return TRUE;
}

int
main (int   argc,
      char *argv[])
{
	static const gchar *const usual[] = { "data/soft/first.rlevel", "data/soft/jelly.rlevel", "data/soft/skin.rlevel", "people:5", "crate", NULL };
	g_autoptr(GOptionContext) context = g_option_context_new ("[LEVEL | people:N | crate]... - how long a step with soft things takes");
	g_autoptr(GError)         error = NULL;
	g_auto(GStrv)             which = NULL;
	g_autofree gchar         *when = NULL;
	FILE                     *times = NULL;
	gint                      seconds = 10, threads = -1;
	gboolean                  each = FALSE, license = FALSE, seen = FALSE;
	Eye                       eye = { NULL, NULL };
	const GOptionEntry        entries[] = {
		{ "seconds", 's', 0, G_OPTION_ARG_INT, &seconds, "Of the level (default: 10)", "SECONDS" },
		{ "threads", 't', 0, G_OPTION_ARG_INT, &threads, "That soft things may use (0: as many as they like)", "COUNT" },
		{ "each", 'e', 0, G_OPTION_ARG_NONE, &each, "Every second", NULL },
		{ "times", 0, 0, G_OPTION_ARG_FILENAME, &when, "Write when each step began and ended, for perf -k CLOCK_MONOTONIC", "FILE" },
		{ "seen", 0, 0, G_OPTION_ARG_NONE, &seen, "Draw it as well; that is not counted", NULL },
		{ "license", 'l', 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_STRING_ARRAY, &which, NULL, NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	gint i;

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context, "Run it from the examples directory.  Milliseconds and millions of instructions for each step of 1/60 s.\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("softspeed: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	seconds = CLAMP (seconds, 1, (gint) MOST);
	open_counters ();
	if (when != NULL && (times = fopen (when, "w")) == NULL)
	{
		g_printerr ("softspeed: cannot write %s\n", when);
		return 1;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("softspeed: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	if (seen)
	{
		eye.window = grl_window_new (320, 180, "softspeed");
		if (eye.window == NULL)
		{
			g_printerr ("softspeed: no window\n");
			return 1;
		}
		eye.whole = grl_render_texture_new (1280, 720);
	}
	g_print ("each: ms by the clock, of the level's thread, of all threads, millions of instructions%s\n", counters[0] < 0 && counters[1] < 0 ? " (these cannot be counted here)" : "");
	for (i = 0; which != NULL ? which[i] != NULL : usual[i] != NULL; i++)
		if (!measure (which != NULL ? which[i] : usual[i], (guint) seconds, threads, each, seen ? &eye : NULL, times, &error))
		{
			g_printerr ("softspeed: %s\n", error != NULL ? error->message : "that is no level");
			return 1;
		}
	if (times != NULL)
		(void) fclose (times);
	g_clear_object (&eye.whole);
	g_clear_object (&eye.window);
	lrg_engine_shutdown (lrg_engine_get_default ());
	return 0;
}
