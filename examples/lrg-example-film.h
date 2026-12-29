/* lrg-example-film.h - Films made by examples
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What an example needs to make a film of itself with ffmpeg: pictures from a
 * render texture, sound beside them, one file in the end. Without a window
 * system where graylib can do that (grl_window_set_offscreen()), so that
 * nothing opens on a desktop and the graphics chip does the work.
 *
 *   film = example_film_open ("out.mp4", 1920, 1080, 60, &error);
 *   for each frame:
 *       draw into film->canvas
 *       example_film_add_sound (film, stereo, frames);
 *       example_film_add_picture (film, &error);
 *   example_film_close (film, &error);
 *
 * Include it after <libregnum.h> and <raylib.h>.
 */

#pragma once

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>

#define EXAMPLE_FILM_RATE 48000u

typedef struct
{
	gchar            *path;          /* the film */
	gchar            *silent;        /* its pictures, until the sound joins them */
	gchar            *wave;          /* its sound */
	GrlRenderTexture *canvas;        /* what is drawn into */
	GSubprocess      *encoder;
	GArray           *sound;         /* gfloat, two channels */
	gint              width;
	gint              height;
	guint             rate;          /* pictures a second */
	guint             pictures;
} ExampleFilm;

/*
 * example_film_window:
 * @title: of the window
 *
 * Opens the window a program needs to draw at all, one that nobody sees.
 *
 * Returns: (transfer full) (nullable): it, or %NULL when there is no drawing here
 */
static G_GNUC_UNUSED GrlWindow *
example_film_window (const gchar *title)
{
	GrlWindow *window;

	if (!grl_window_set_offscreen (TRUE))
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	window = grl_window_new (640, 360, title);
	if (!grl_window_is_ready (window))
		g_clear_object (&window);
	return window;
}

static G_GNUC_UNUSED void
example_film_free (ExampleFilm *film)
{
	if (film->encoder != NULL)
	{
		g_subprocess_force_exit (film->encoder);
		g_object_unref (film->encoder);
	}
	g_clear_object (&film->canvas);
	g_clear_pointer (&film->sound, g_array_unref);
	g_free (film->path);
	g_free (film->silent);
	g_free (film->wave);
	g_free (film);
}

/*
 * example_film_open:
 * @path: where the film goes; folders on the way are made
 * @width: of a picture, even
 * @height: of a picture, even
 * @rate: pictures a second
 * @error: return location
 *
 * Begins a film. There has to be a window.
 *
 * Returns: (transfer full) (nullable): the film
 */
static G_GNUC_UNUSED ExampleFilm *
example_film_open (const gchar  *path,
                   gint          width,
                   gint          height,
                   guint         rate,
                   GError      **error)
{
	ExampleFilm      *film = g_new0 (ExampleFilm, 1);
	g_autofree gchar *folder = g_path_get_dirname (path);
	g_autofree gchar *size = g_strdup_printf ("%dx%d", width, height);
	g_autofree gchar *speed = g_strdup_printf ("%u", rate);

	g_mkdir_with_parents (folder, 0755);
	film->path = g_strdup (path);
	film->silent = g_strconcat (path, ".pictures.mp4", NULL);
	film->wave = g_strconcat (path, ".wav", NULL);
	film->width = width;
	film->height = height;
	film->rate = rate;
	film->sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	film->canvas = grl_render_texture_new (width, height);
	film->encoder = g_subprocess_new (G_SUBPROCESS_FLAGS_STDIN_PIPE, error, "ffmpeg", "-loglevel", "error", "-y",
	                                  "-f", "rawvideo", "-pix_fmt", "rgba", "-s", size, "-r", speed, "-i", "-",
	                                  "-vf", "vflip", "-c:v", "libx264", "-preset", "veryfast", "-crf", "19",
	                                  "-pix_fmt", "yuv420p", "-movflags", "+faststart", film->silent, NULL);
	if (film->encoder == NULL)
		g_clear_pointer (&film, example_film_free);
	return film;
}

/* the picture of a canvas, upside down as graphics chips keep it; UnloadImage() it */
static G_GNUC_UNUSED Image
example_film_read_canvas (GrlRenderTexture *canvas)
{
	g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (canvas);

	return LoadImageFromTexture (*(const Texture2D *) grl_texture_get_handle (texture));
}

/*
 * example_film_add_picture:
 * @film: a film
 * @error: return location
 *
 * Takes what is on the canvas as the next picture.
 *
 * Returns: %FALSE when the encoder has gone
 */
static G_GNUC_UNUSED gboolean
example_film_add_picture (ExampleFilm  *film,
                          GError      **error)
{
	Image       image = example_film_read_canvas (film->canvas);
	const gsize size = (gsize) film->width * (gsize) film->height * 4u;
	gboolean    written;

	written = image.data != NULL && image.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8
	          && g_output_stream_write_all (g_subprocess_get_stdin_pipe (film->encoder), image.data, size, NULL, NULL, error);
	if (!written && error != NULL && *error == NULL)
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "no picture to be had of the canvas");
	UnloadImage (image);
	film->pictures += written;
	return written;
}

/*
 * example_film_save_picture:
 * @canvas: what was drawn into
 * @path: a PNG
 *
 * Writes what is on the canvas into a file of its own.
 */
static G_GNUC_UNUSED gboolean
example_film_save_picture (GrlRenderTexture *canvas,
                           const gchar      *path)
{
	Image    image = example_film_read_canvas (canvas);
	gboolean written;

	ImageFlipVertical (&image);
	ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
	written = ExportImage (image, path);
	UnloadImage (image);
	return written;
}

/*
 * example_film_add_sound:
 * @film: a film
 * @stereo: (array): two channels at %EXAMPLE_FILM_RATE, one sample of each after the other
 * @frames: pairs of samples
 *
 * Puts sound after what there is.
 */
static G_GNUC_UNUSED void
example_film_add_sound (ExampleFilm  *film,
                        const gfloat *stereo,
                        guint         frames)
{
	g_array_append_vals (film->sound, stereo, frames * 2u);
}

/*
 * example_film_close:
 * @film: (transfer full): a film
 * @error: return location
 *
 * Ends the pictures, joins the sound, if there is any, and leaves one file.
 *
 * Returns: whether there is a film now
 */
static G_GNUC_UNUSED gboolean
example_film_close (ExampleFilm  *film,
                    GError      **error)
{
	gboolean good = g_output_stream_close (g_subprocess_get_stdin_pipe (film->encoder), NULL, error)
	                && g_subprocess_wait_check (film->encoder, NULL, error);

	g_clear_object (&film->encoder);
	if (good && film->sound->len > 0)
	{
		g_autoptr(LrgWaveData) wave = NULL;
		g_autoptr(GSubprocess) join = NULL;
		gfloat                *x = (gfloat *) (gpointer) film->sound->data;
		guint                  cut = 0;
		guint                  i;

		for (i = 0; i < film->sound->len; i++)
		{
			cut += x[i] > 1.0f || x[i] < -1.0f;
			x[i] = CLAMP (x[i], -1.0f, 1.0f);
		}
		if (cut > 0)
			g_printerr ("%s: %u samples of the sound are cut off\n", film->path, cut);
		wave = lrg_wave_data_new_from_samples (EXAMPLE_FILM_RATE, 32, 2, (const guint8 *) film->sound->data,
		                                       (gsize) film->sound->len * sizeof (gfloat));
		good = wave != NULL && lrg_wave_data_export_wav (wave, film->wave, error);
		if (good)
		{
			join = g_subprocess_new (G_SUBPROCESS_FLAGS_NONE, error, "ffmpeg", "-loglevel", "error", "-y", "-i", film->silent,
			                         "-i", film->wave, "-c:v", "copy", "-c:a", "aac", "-b:a", "256k", "-shortest",
			                         "-movflags", "+faststart", film->path, NULL);
			good = join != NULL && g_subprocess_wait_check (join, NULL, error);
		}
		(void) g_unlink (film->wave);
		if (good)
			(void) g_unlink (film->silent);
	}
	else if (good)
		good = g_rename (film->silent, film->path) == 0;
	if (good)
		g_print ("%s: %u pictures, %.1f s\n", film->path, film->pictures, (gdouble) film->pictures / film->rate);
	example_film_free (film);
	return good;
}
