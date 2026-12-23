/* cinematic-render.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Films a sequence (.rseq) in a level (.rlevel): to numbered images that a
 * later run can finish, to a GIF or to a video with the sequence's sound.
 *
 * All the film making is data: the level (examples/data/levels/
 * cinematic-demo.rlevel) gives its cameras a lens (physical-camera) and rigs
 * (dolly, framing, focus, orbit, dolly zoom, handheld), the sequence beside
 * it keys their settings and cuts between them. This program only loads the
 * two and hands them to LrgCinematicRenderer.
 *
 * It draws on the GPU, in a hidden window. On a machine without a display
 * run it under Xvfb (build-aux/xrun.sh).
 */

#include <libregnum.h>
#include <raylib.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

#define DEFAULT_LEVEL    "data/levels/cinematic-demo.rlevel"
#define DEFAULT_SEQUENCE "data/levels/cinematic-demo.rseq"

static const gchar *license_text =
	"cinematic-render - films a libregnum sequence\n"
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

/* ==========================================================================
 * Stopping and reporting
 * ========================================================================== */

/* Ctrl+C: finish the picture being drawn, close the file, leave */
static volatile sig_atomic_t interrupted = 0;

static void
on_interrupt (int sig)
{
	(void) sig;
	interrupted = 1;
}

typedef struct
{
	GCancellable *cancellable;
	GTimer       *timer;
	gboolean      quiet;
} Report;

static void
on_progress (LrgCinematicRenderer *film,
             guint                 done,
             guint                 total,
             Report               *report)
{
	gdouble seconds = g_timer_elapsed (report->timer, NULL);

	(void) film;
	if (interrupted)
		g_cancellable_cancel (report->cancellable);
	if (!report->quiet)
		g_printerr ("\rframe %u of %u  %.1f s, %.1f s to go   %s", done, total, seconds,
		            seconds / (gdouble) done * (gdouble) (total - done), done == total ? "\n" : "");
}

/* ==========================================================================
 * Files and options
 * ========================================================================== */

/*
 * The bundled file, whether the working directory is the repository root,
 * examples/, or anywhere else (found beside this binary, which lives in
 * examples/build/<config>/examples/). Falls back to @rel so the error names
 * what was looked for.
 */
static gchar *
bundled_path (const gchar *rel)
{
	g_autofree gchar *from_root = g_build_filename ("examples", rel, NULL);
	g_autofree gchar *exe = g_file_read_link ("/proc/self/exe", NULL);

	if (g_file_test (from_root, G_FILE_TEST_IS_REGULAR))
		return g_canonicalize_filename (from_root, NULL);
	if (g_file_test (rel, G_FILE_TEST_IS_REGULAR))
		return g_canonicalize_filename (rel, NULL);
	if (exe != NULL)
	{
		g_autofree gchar *dir = g_path_get_dirname (exe);
		g_autofree gchar *beside = g_build_filename (dir, "..", "..", "..", rel, NULL);

		if (g_file_test (beside, G_FILE_TEST_IS_REGULAR))
			return g_canonicalize_filename (beside, NULL);
	}
	return g_strdup (rel);
}

/* An enum value by its nick ("lens"); lists the choices when it is none. */
static gboolean
parse_nick (GType        type,
            const gchar *option,
            const gchar *text,
            gint        *out)
{
	GEnumClass *klass = g_type_class_ref (type);
	GEnumValue *value = g_enum_get_value_by_nick (klass, text);
	guint       i;

	if (value != NULL)
		*out = value->value;
	else
	{
		g_printerr ("cinematic-render: --%s '%s' is none of:", option, text);
		for (i = 0; i < klass->n_values; i++)
			g_printerr (" %s", klass->values[i].value_nick);
		g_printerr ("\n");
	}
	g_type_class_unref (klass);
	return value != NULL;
}

/* Raylib aborts when there is no display at all: ask first. */
static gboolean
open_hidden_window (void)
{
#ifdef __linux__
	const gchar *x = g_getenv ("DISPLAY"), *wayland = g_getenv ("WAYLAND_DISPLAY");

	if ((x == NULL || *x == '\0') && (wayland == NULL || *wayland == '\0'))
		return FALSE;
#endif
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "cinematic-render");
	return IsWindowReady ();
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext)          ctx = NULL;
	g_autoptr(GError)                  error = NULL;
	g_autoptr(LrgWorld3D)              world = NULL;
	g_autoptr(LrgLevel)                level = NULL;
	g_autoptr(LrgSequence)             sequence = NULL;
	g_autoptr(LrgWorld3DRenderer)      renderer = NULL;
	g_autoptr(LrgWorld3DFrameRenderer) pictures = NULL;
	g_autoptr(LrgPathTracerFrameRenderer) traced = NULL;
	g_autoptr(LrgCinematicRenderer)    film = NULL;
	g_autoptr(GCancellable)            cancellable = g_cancellable_new ();
	g_autoptr(GTimer)                  timer = g_timer_new ();
	g_autofree gchar                  *opt_level = NULL;
	g_autofree gchar                  *opt_sequence = NULL;
	g_autofree gchar                  *opt_output = NULL;
	g_autofree gchar                  *opt_size = NULL;
	g_autofree gchar                  *opt_dof = NULL;
	g_autofree gchar                  *opt_look = NULL;
	g_autofree gchar                  *opt_audio = NULL;
	g_autofree gchar                  *level_dir = NULL;
	gdouble                            opt_fps = 0.0, opt_from = 0.0, opt_to = 0.0, opt_letterbox = 0.0;
	gint                               opt_motion = 8, opt_lens = 4, opt_super = 1, opt_still = -1;
	gint                               opt_paths = 0;
	gboolean                           opt_resume = FALSE, opt_post = FALSE, opt_safe = FALSE;
	gboolean                           opt_quiet = FALSE, opt_license = FALSE;
	gint                               width = 1280, height = 720, dof = LRG_FRAME_DOF_LENS, preset = 0;
	gboolean                           ok;
	LrgEngine                         *engine;
	Report                             report;
	const gchar                       *dot;

	GOptionEntry entries[] = {
		{ "level", 'l', 0, G_OPTION_ARG_FILENAME, &opt_level, "The level (default: " DEFAULT_LEVEL ")", "FILE" },
		{ "sequence", 'q', 0, G_OPTION_ARG_FILENAME, &opt_sequence,
		  "The sequence (default: " DEFAULT_SEQUENCE ")", "FILE" },
		{ "output", 'o', 0, G_OPTION_ARG_FILENAME, &opt_output,
		  "A .mp4, .webm, .mov or .gif file, or a directory for numbered PNGs", "PATH" },
		{ "size", 's', 0, G_OPTION_ARG_STRING, &opt_size, "Picture size (default 1280x720)", "WxH" },
		{ "fps", 'r', 0, G_OPTION_ARG_DOUBLE, &opt_fps, "Frames per second (default: the sequence's)", "N" },
		{ "from", 0, 0, G_OPTION_ARG_DOUBLE, &opt_from, "Start at this time", "SECONDS" },
		{ "to", 0, 0, G_OPTION_ARG_DOUBLE, &opt_to, "Stop at this time", "SECONDS" },
		{ "motion-samples", 'm', 0, G_OPTION_ARG_INT, &opt_motion,
		  "Moments per frame, for motion blur (default 8)", "N" },
		{ "lens-samples", 'n', 0, G_OPTION_ARG_INT, &opt_lens,
		  "Pictures per moment, for depth of field and antialiasing (default 4)", "N" },
		{ "supersampling", 0, 0, G_OPTION_ARG_INT, &opt_super, "Draw N times larger (default 1)", "N" },
		{ "dof", 0, 0, G_OPTION_ARG_STRING, &opt_dof, "Depth of field: off, post or lens (default lens)", "KIND" },
		{ "look", 0, 0, G_OPTION_ARG_STRING, &opt_look, "Film look, a photo preset such as noir", "PRESET" },
		{ "letterbox", 0, 0, G_OPTION_ARG_DOUBLE, &opt_letterbox, "Mask to this aspect, such as 2.39", "ASPECT" },
		{ "path-traced", 't', 0, G_OPTION_ARG_INT, &opt_paths,
		  "Photoreal, with N light paths per pixel and frame; needs no display", "N" },
		{ "post", 0, 0, G_OPTION_ARG_NONE, &opt_post, "Run the level's post stack", NULL },
		{ "safe-areas", 0, 0, G_OPTION_ARG_NONE, &opt_safe, "Draw the safe areas (review copies)", NULL },
		{ "resume", 0, 0, G_OPTION_ARG_NONE, &opt_resume, "Keep the finished frames of the directory", NULL },
		{ "still", 0, 0, G_OPTION_ARG_INT, &opt_still, "Only write frame N, to the .png --output", "N" },
		{ "audio", 0, 0, G_OPTION_ARG_FILENAME, &opt_audio, "Also write the sound to a .wav file", "FILE" },
		{ "quiet", 0, 0, G_OPTION_ARG_NONE, &opt_quiet, "No progress", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Show the license and exit", NULL },
		{ NULL }
	};

	/* --- Options ------------------------------------------------------------ */
	ctx = g_option_context_new ("- film a sequence in a level");
	g_option_context_add_main_entries (ctx, entries, NULL);
	g_option_context_set_description (ctx,
		"Ctrl+C stops after the current frame. Numbered images continue with --resume.\n\n"
		"Examples:\n"
		"  cinematic-render -o demo.mp4\n"
		"  cinematic-render -o frames/ --resume\n"
		"  cinematic-render -o wide.mp4 --size 1920x1080 -m 16 --letterbox 2.39 --look noir\n"
		"  cinematic-render -l cave.rlevel -q intro.rseq -o preview.gif -s 480x270 -r 12 -m 1 -n 1\n"
		"  cinematic-render -o frame.png --still 36 -n 64\n"
		"  cinematic-render -o frame.png --still 36 --path-traced 256 -n 1\n");
	if (!g_option_context_parse (ctx, &argc, &argv, &error))
	{
		g_printerr ("cinematic-render: %s\n", error->message);
		return 2;
	}
	if (opt_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (opt_output == NULL)
	{
		g_printerr ("cinematic-render: --output is missing (see --help)\n");
		return 2;
	}
	if (opt_size != NULL && (sscanf (opt_size, "%dx%d", &width, &height) != 2 || width < 1 || height < 1))
	{
		g_printerr ("cinematic-render: --size wants WIDTHxHEIGHT, not '%s'\n", opt_size);
		return 2;
	}
	if ((opt_dof != NULL && !parse_nick (LRG_TYPE_FRAME_DOF, "dof", opt_dof, &dof)) ||
	    (opt_look != NULL && !parse_nick (LRG_TYPE_PHOTO_PRESET, "look", opt_look, &preset)))
		return 2;
	if (opt_level == NULL)
		opt_level = bundled_path (DEFAULT_LEVEL);
	if (opt_sequence == NULL)
		opt_sequence = bundled_path (DEFAULT_SEQUENCE);

	/* --- The world and the sequence ----------------------------------------- */
	SetTraceLogLevel (LOG_WARNING);
	engine = lrg_engine_get_default ();
	if (!lrg_engine_startup (engine, &error))
	{
		g_printerr ("cinematic-render: %s\n", error->message);
		return 1;
	}
	if (opt_paths <= 0 && !open_hidden_window ())
	{
		g_printerr ("cinematic-render: no display to draw with; run it under Xvfb (build-aux/xrun.sh)\n");
		return 1;
	}
	world = lrg_world3d_new ();
	level = lrg_level_load_world3d (opt_level, world, &error);
	if (level != NULL)
		sequence = lrg_sequence_new_from_file (opt_sequence, &error);
	if (sequence == NULL)
	{
		g_printerr ("cinematic-render: %s\n", error->message);
		return 1;
	}
	level_dir = g_path_get_dirname (opt_level);

	/* --- The renderer: the game's own, wrapped ------------------------------ */
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (renderer, level_dir);
	if (opt_post)
		lrg_world3d_renderer_set_flags (renderer, lrg_world3d_renderer_get_flags (renderer) |
		                                LRG_WORLD3D_RENDER_FLAG_POST);
	pictures = lrg_world3d_frame_renderer_new (renderer);
	lrg_world3d_frame_renderer_set_supersampling (pictures, (guint) MAX (opt_super, 1));
	lrg_world3d_frame_renderer_set_dof (pictures, (LrgFrameDof) dof);

	if (opt_paths > 0)
	{
		traced = lrg_path_tracer_frame_renderer_new (NULL);
		g_object_set (lrg_path_tracer_frame_renderer_get_settings (traced), "samples", (guint) opt_paths, NULL);
		lrg_path_tracer_set_base_dir (lrg_path_tracer_frame_renderer_get_tracer (traced), level_dir);
	}

	film = lrg_cinematic_renderer_new (world, sequence, traced != NULL ? LRG_FRAME_RENDERER (traced) :
	                                   LRG_FRAME_RENDERER (pictures));
	lrg_cinematic_renderer_set_size (film, width, height);
	lrg_cinematic_renderer_set_fps (film, opt_fps);
	lrg_cinematic_renderer_set_range (film, opt_from, opt_to);
	lrg_cinematic_renderer_set_samples (film, (guint) MAX (opt_motion, 1), (guint) MAX (opt_lens, 1));
	g_object_set (film, "letterbox", (gfloat) CLAMP (opt_letterbox, 0.0, 16.0), "safe-areas", opt_safe,
	              "asset-dir", level_dir, NULL);
	if (opt_look != NULL)
	{
		g_autoptr(LrgPhotoLook) look = lrg_photo_look_new_for_preset ((LrgPhotoPreset) preset);

		lrg_cinematic_renderer_set_look (film, look);
	}
	report.cancellable = cancellable;
	report.timer = timer;
	report.quiet = opt_quiet;
	g_signal_connect (film, "progress", G_CALLBACK (on_progress), &report);
	signal (SIGINT, on_interrupt);

	/* --- Film ---------------------------------------------------------------- */
	ok = TRUE;
	if (opt_audio != NULL)
	{
		g_autoptr(LrgWaveData) mix = lrg_cinematic_renderer_mix_audio (film, 48000, 2, &error);

		if (mix != NULL)
			ok = lrg_wave_data_export_wav (mix, opt_audio, &error);
		else if (error == NULL)
			g_printerr ("cinematic-render: the sequence has no sound; %s is not written\n", opt_audio);
		ok = ok && error == NULL;
	}
	dot = strrchr (opt_output, '.');
	if (!ok)
		;
	else if (opt_still >= 0)
	{
		g_autoptr(GrlImage) image = lrg_cinematic_renderer_render_still (film, (guint) opt_still, &error);

		ok = image != NULL && grl_image_export (image, opt_output);
	}
	else if (dot != NULL && strchr (dot, G_DIR_SEPARATOR) == NULL &&
	         !g_file_test (opt_output, G_FILE_TEST_IS_DIR) && dot != opt_output)
		ok = lrg_cinematic_renderer_render_file (film, opt_output, cancellable, &error);
	else
		ok = lrg_cinematic_renderer_render_images (film, opt_output, "frame_%05d", LRG_REEL_IMAGE_FORMAT_PNG,
		                                           opt_resume, cancellable, &error);
	if (!ok)
	{
		if (!opt_quiet && opt_still < 0)
			g_printerr ("\n");
		g_printerr ("cinematic-render: %s\n", (error != NULL) ? error->message : "could not write the output");
	}
	else if (!opt_quiet)
		g_print ("%s: %.1f s\n", opt_output, g_timer_elapsed (timer, NULL));

	/* GPU resources go before the window */
	lrg_world3d_renderer_release (renderer);
	g_clear_object (&film);
	g_clear_object (&pictures);
	g_clear_object (&renderer);
	g_clear_object (&world);
	if (IsWindowReady ())
		CloseWindow ();
	return ok ? 0 : 1;
}
