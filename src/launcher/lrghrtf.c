/* lrghrtf.c - heads for headphones
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 *   lrghrtf convert my-ears.sofa my-ears.rhrtf
 *   lrghrtf info ku100
 *   lrghrtf check my-ears.rhrtf
 *   lrghrtf picture ku100 ku100.png
 */

#include <libregnum.h>

#include <math.h>
#include <string.h>

static const gchar *license_text =
	"lrghrtf is part of Libregnum.\n"
	"SPDX-License-Identifier: AGPL-3.0-or-later\n"
	"Copyright 2026 Zach Podbielniak\n";

static const gchar *about =
	"Commands:\n"
	"  list                    the heads that games find by name\n"
	"  info HEAD               what it is and who measured it\n"
	"  check HEAD              whether it can be a head; ends with 1 when not\n"
	"  convert FROM TO.rhrtf   a SOFA file (AES69) as a head for games\n"
	"  picture HEAD TO.png     what the ears hear from where\n"
	"\n"
	"HEAD is a name (ku100) or a file (.rhrtf or .sofa).\n"
	"\n"
	"Examples:\n"
	"  lrghrtf convert my-ears.sofa ~/.local/share/libregnum/hrtf/my-ears.rhrtf\n"
	"  lrghrtf check my-ears.sofa\n"
	"  lrghrtf convert --name=ku100 --origin=\"SADIE II, Apache-2.0\" D1.sofa ku100.rhrtf\n"
	"  lrghrtf picture ku100 ku100.png\n";

static gchar *new_name = NULL;
static gchar *new_origin = NULL;
static gboolean show_license = FALSE;
static gboolean show_version = FALSE;

static const GOptionEntry entries[] = {
	{ "name", 'n', 0, G_OPTION_ARG_STRING, &new_name, "convert: what it is called; otherwise as the file TO", "NAME" },
	{ "origin", 'o', 0, G_OPTION_ARG_STRING, &new_origin, "convert: who measured it, and the license; otherwise as in FROM", "TEXT" },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &show_license, "Show the license", NULL },
	{ "version", 0, 0, G_OPTION_ARG_NONE, &show_version, "Show the version", NULL },
	{ NULL }
};

static LrgHrtf *
find (const gchar *head)
{
	g_autoptr(GError) error = NULL;
	LrgHrtf          *self;

	self = g_file_test (head, G_FILE_TEST_IS_REGULAR) ? lrg_hrtf_new_from_file (head, &error) : lrg_hrtf_new_named (head, &error);
	if (self == NULL)
		g_printerr ("lrghrtf: %s\n", error->message);
	return self;
}

/* Microseconds by which the left ear is later. */
static gdouble
later (LrgHrtf *head,
       gdouble  x,
       gdouble  y,
       gdouble  z)
{
	gfloat left = 0.0f, right = 0.0f;

	lrg_hrtf_sample (head, (gfloat) x, (gfloat) y, (gfloat) z, NULL, NULL, &left, &right);
	return (left - right) * 1e6 / lrg_hrtf_get_rate (head);
}

static int
do_list (void)
{
	g_auto(GStrv) names = lrg_hrtf_list_names ();
	guint         i;

	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(LrgHrtf) head = find (names[i]);

		if (head != NULL)
			g_print ("%-12s %s\n", names[i], lrg_hrtf_get_origin (head));
	}
	return 0;
}

static int
do_info (const gchar *name)
{
	g_autoptr(LrgHrtf) head = find (name);

	if (head == NULL)
		return 1;
	g_print ("name        %s\n", lrg_hrtf_get_name (head));
	g_print ("origin      %s\n", lrg_hrtf_get_origin (head));
	g_print ("rate        %u samples a second\n", lrg_hrtf_get_rate (head));
	g_print ("responses   %u of %u samples\n", 2u * lrg_hrtf_get_n_directions (head), lrg_hrtf_get_n_taps (head));
	g_print ("ear to ear  %.0f microseconds\n", 0.5 * (later (head, 1.0, 0.0, 0.0) - later (head, -1.0, 0.0, 0.0)));
	return 0;
}

static gboolean
tell (gboolean     good,
      const gchar *what,
      gdouble      value,
      const gchar *unit,
      const gchar *wanted)
{
	g_print ("%-4s %-46s %7.1f %-4s %s\n", good ? "ok" : "BAD", what, value, unit, wanted);
	return good;
}

/* What is true of every head; mixed up ears, a wrong axis or half a measurement
 * fail here. */
static int
do_check (const gchar *name)
{
	g_autoptr(LrgHrtf) head = find (name);
	gdouble            widest, middle = 0.0, uneven = 0.0;
	gfloat             l, r, l2, r2, near_ear = 0.0f, bass = 0.0f, x, y, z;
	gboolean           good = TRUE;
	guint              i;

	if (head == NULL)
		return 1;
	widest = 0.5 * (later (head, 1.0, 0.0, 0.0) - later (head, -1.0, 0.0, 0.0));
	/* heads of 12.5 to 20 cm, by Woodworth's formula */
	good &= tell (widest > 450.0 && widest < 850.0, "from the right, the left ear is later", widest, "us", "450 to 850");
	for (i = 0; i < 36u; i++)
	{
		const gdouble a = i * G_PI / 18.0;

		middle = MAX (middle, fabs (later (head, 0.0, sin (a), cos (a))));
		uneven = MAX (uneven, fabs (later (head, sin (a), 0.0, cos (a)) + later (head, -sin (a), 0.0, cos (a))));
	}
	good &= tell (middle < 120.0, "from the middle plane, at most", middle, "us", "below 120");
	good &= tell (uneven < 200.0, "left and right differ by at most", uneven, "us", "below 200");
	lrg_hrtf_get_gain (head, 1.0f, 0.0f, 0.0f, 5000.0f, &l, &r);
	lrg_hrtf_get_gain (head, -1.0f, 0.0f, 0.0f, 5000.0f, &l2, &r2);
	near_ear = 0.5f * (r - l + l2 - r2);
	good &= tell (near_ear > 8.0f, "at 5 kHz the near ear is louder by", near_ear, "dB", "above 8");
	for (i = 0; i < lrg_hrtf_get_n_directions (head); i++)
	{
		lrg_hrtf_get_direction (head, i, &x, &y, &z);
		lrg_hrtf_get_gain (head, x, y, z, 100.0f, &l, &r);
		bass = MAX (bass, MAX (fabsf (l), fabsf (r)));
	}
	good &= tell (bass < 6.0f, "at 100 Hz no direction stands out by more than", bass, "dB", "below 6");
	return good ? 0 : 1;
}

static int
do_convert (const gchar *from,
            const gchar *to)
{
	g_autoptr(LrgHrtf) head = find (from);
	g_autoptr(GError)  error = NULL;

	if (head == NULL)
		return 1;
	if (!g_str_has_suffix (to, ".rhrtf"))
	{
		g_printerr ("lrghrtf: %s: a head is found by its name only when the file is called NAME.rhrtf\n", to);
		return 2;
	}
	if (new_name != NULL)
		lrg_hrtf_set_name (head, new_name);
	else
	{
		g_autofree gchar *base = g_path_get_basename (to);

		base[strlen (base) - strlen (".rhrtf")] = '\0';
		lrg_hrtf_set_name (head, base);
	}
	if (new_origin != NULL)
		lrg_hrtf_set_origin (head, new_origin);
	if (!lrg_hrtf_save (head, to, &error))
	{
		g_printerr ("lrghrtf: %s\n", error->message);
		return 1;
	}
	return 0;
}

/* ==========================================================================
 * The picture
 * ========================================================================== */

#define WIDTH  (1920)
#define HEIGHT (1080)

/* From dark blue over green to yellow, even to the eye and in gray. */
static GrlColor *
shade_of (gdouble t)
{
	static const guint8 stops[6][3] = {
		{ 20, 16, 54 }, { 60, 52, 130 }, { 42, 110, 142 }, { 40, 160, 130 }, { 130, 206, 76 }, { 250, 232, 60 }
	};
	const gdouble at = CLAMP (t, 0.0, 1.0) * 5.0;
	const guint   i = MIN ((guint) at, 4u);
	const gdouble part = at - i;
	guint8        c[3];
	guint         k;

	for (k = 0; k < 3u; k++)
		c[k] = (guint8) (stops[i][k] + part * (stops[i + 1u][k] - (gdouble) stops[i][k]) + 0.5);
	return grl_color_new (c[0], c[1], c[2], 255);
}

static void
box (GrlImage       *image,
     gint            x,
     gint            y,
     gint            w,
     gint            h,
     const GrlColor *color)
{
	g_autoptr(GrlRectangle) rect = grl_rectangle_new (x, y, w, h);

	grl_image_draw_rectangle (image, rect, color);
}

static void
line (GrlImage       *image,
      gdouble         x0,
      gdouble         y0,
      gdouble         x1,
      gdouble         y1,
      gint            thick,
      const GrlColor *color)
{
	g_autoptr(GrlVector2) a = grl_vector2_new ((gfloat) x0, (gfloat) y0);
	g_autoptr(GrlVector2) b = grl_vector2_new ((gfloat) x1, (gfloat) y1);

	grl_image_draw_line_ex (image, a, b, thick, color);
}

/* Up: angles around the head; across: 500 Hz to 20 kHz.  @middle: over the head
 * from the front to the back; otherwise around it.  The right ear. */
static void
draw_map (GrlImage       *image,
          LrgHrtf        *head,
          gboolean        middle,
          gint            left,
          gint            top,
          gint            w,
          gint            h,
          const gchar    *title,
          const GrlColor *ink)
{
	static const gint    tones[] = { 500, 1000, 2000, 4000, 8000, 16000 };
	static const gchar  *tone_names[] = { "500", "1k", "2k", "4k", "8k", "16k Hz" };
	static const gchar  *over[] = { "front, below", "front", "above", "back", "back, below" };
	static const gchar  *around[] = { "back", "left", "front", "right", "back" };
	const gint           cell = 6;
	const gdouble        from = middle ? -45.0 : -180.0;
	const gdouble        to = middle ? 225.0 : 180.0;
	gint                 i, j;

	grl_image_draw_text_bitmap (image, title, left, top - 40, 20, ink);
	for (j = 0; j < h / cell; j++)
		for (i = 0; i < w / cell; i++)
		{
			const gdouble       angle = (to - (j + 0.5) * cell / h * (to - from)) * G_PI / 180.0;
			const gdouble       tone = 500.0 * pow (40.0, (i + 0.5) * cell / w);
			g_autoptr(GrlColor) color = NULL;
			gfloat              gain = 0.0f;

			lrg_hrtf_get_gain (head, middle ? 0.0f : (gfloat) sin (angle), middle ? (gfloat) sin (angle) : 0.0f, (gfloat) -cos (angle),
			                   (gfloat) tone, NULL, &gain);
			color = shade_of ((gain + 24.0) / 36.0);
			box (image, left + i * cell, top + j * cell, cell, cell, color);
		}
	for (i = 0; i < (gint) G_N_ELEMENTS (tones); i++)
	{
		const gint x = left + (gint) (w * log (tones[i] / 500.0) / log (40.0));

		line (image, x, top + h, x, top + h + 8, 2, ink);
		grl_image_draw_text_bitmap (image, tone_names[i], x - 4, top + h + 14, 20, ink);
	}
	for (i = 0; i < 5; i++)
	{
		static const gdouble at_over[] = { -45.0, 0.0, 90.0, 180.0, 225.0 };
		const gdouble        angle = middle ? at_over[i] : -180.0 + 90.0 * i;
		const gint           y = top + (gint) (h * (to - angle) / (to - from));

		line (image, left - 8, y, left, y, 2, ink);
		grl_image_draw_text_bitmap (image, middle ? over[i] : around[i], left - 150, y - 10, 20, ink);
	}
}

/* What time it takes from ear to ear, and what a ball of 17.5 cm would do. */
static void
draw_times (GrlImage       *image,
            LrgHrtf        *head,
            gint            left,
            gint            top,
            gint            w,
            gint            h,
            const GrlColor *ink,
            const GrlColor *faint)
{
	g_autoptr(GrlColor) color = grl_color_new (250, 180, 60, 255);
	gint                i;

	grl_image_draw_text_bitmap (image, "Later at the left ear, microseconds (gray: a ball of 17.5 cm)", left, top - 40, 20, ink);
	for (i = -800; i <= 800; i += 400)
	{
		g_autofree gchar *text = g_strdup_printf ("%d", i);
		const gdouble     y = top + h * (0.5 - i / 1800.0);

		line (image, left, y, left + w, y, 1, faint);
		grl_image_draw_text_bitmap (image, text, left - 70, (gint) y - 10, 20, ink);
	}
	for (i = 0; i < 360; i++)
	{
		gdouble value[2][2];
		gint    k;

		for (k = 0; k < 2; k++)
		{
			const gdouble a = (i + k - 180) * G_PI / 180.0;
			const gdouble side = asin (CLAMP (sin (a), -1.0, 1.0));

			value[0][k] = 0.0875 / 343.0 * 1e6 * (side + sin (side));
			value[1][k] = later (head, sin (a), 0.0, -cos (a));
		}
		for (k = 0; k < 2; k++)
			line (image, left + w * i / 360.0, top + h * (0.5 - value[k][0] / 1800.0), left + w * (i + 1) / 360.0,
			      top + h * (0.5 - value[k][1] / 1800.0), k == 0 ? 2 : 4, k == 0 ? faint : color);
	}
	for (i = 0; i < 5; i++)
	{
		static const gchar *names[] = { "back", "left", "front", "right", "back" };

		grl_image_draw_text_bitmap (image, names[i], left + w * i / 4 - 24, top + h + 14, 20, ink);
	}
}

static int
do_picture (const gchar *name,
            const gchar *to)
{
	g_autoptr(LrgHrtf)  head = find (name);
	g_autoptr(GrlColor) ground = grl_color_new (24, 24, 37, 255);
	g_autoptr(GrlColor) ink = grl_color_new (205, 214, 244, 255);
	g_autoptr(GrlColor) faint = grl_color_new (108, 112, 134, 255);
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar   *title = NULL;
	gint                i;

	if (head == NULL)
		return 1;
	image = grl_image_new_color (WIDTH, HEIGHT, ground);
	title = g_strdup_printf ("%s: what the ears hear from where", lrg_hrtf_get_name (head));
	grl_image_draw_text_bitmap (image, title, 60, 36, 30, ink);
	draw_map (image, head, TRUE, 210, 150, 720, 480, "Over the head, right ear", ink);
	draw_map (image, head, FALSE, 1110, 150, 720, 480, "Around the head, right ear", ink);
	draw_times (image, head, 210, 760, 1100, 240, ink, faint);
	grl_image_draw_text_bitmap (image, "Decibels", 1430, 720, 20, ink);
	for (i = 0; i < 360; i++)
	{
		g_autoptr(GrlColor) color = shade_of (i / 359.0);

		box (image, 1430 + i, 760, 1, 40, color);
	}
	for (i = -24; i <= 12; i += 12)
	{
		g_autofree gchar *text = g_strdup_printf ("%d", i);

		grl_image_draw_text_bitmap (image, text, 1420 + (i + 24) * 10, 810, 20, ink);
	}
	if (!grl_image_export (image, to))
	{
		g_printerr ("lrghrtf: %s cannot be written\n", to);
		return 1;
	}
	return 0;
}

int
main (int    argc,
      char **argv)
{
	g_autoptr(GOptionContext) context = g_option_context_new ("COMMAND [HEAD] [FILE] - heads for sound in headphones");
	g_autoptr(GError)         error = NULL;
	const gchar              *what;
	int                       result = 2;

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context, about);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("lrghrtf: %s\n", error->message);
		return 2;
	}
	what = argc > 1 ? argv[1] : "";
	if (show_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (show_version)
	{
		g_print ("lrghrtf %s\n", LRG_VERSION_STRING);
		return 0;
	}
	if (strcmp (what, "list") == 0 && argc == 2)
		result = do_list ();
	else if (strcmp (what, "info") == 0 && argc == 3)
		result = do_info (argv[2]);
	else if (strcmp (what, "check") == 0 && argc == 3)
		result = do_check (argv[2]);
	else if (strcmp (what, "convert") == 0 && argc == 4)
		result = do_convert (argv[2], argv[3]);
	else if (strcmp (what, "picture") == 0 && argc == 4)
		result = do_picture (argv[2], argv[3]);
	else
	{
		g_autofree gchar *help = g_option_context_get_help (context, TRUE, NULL);

		g_printerr ("%s", help);
	}
	g_free (new_name);
	g_free (new_origin);
	return result;
}
