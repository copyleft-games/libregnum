/* lrg-paint-emoji.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Colour emoji for paint text.
 *
 * Neither text path can draw a colour glyph: the SDF atlas stores a
 * distance, and raylib's bitmap fonts a coverage mask, both tinted by
 * the text colour. So an emoji cluster is taken out of the text run and
 * drawn as its own picture:
 *
 *  1. The face: fontconfig's match for "emoji" (then a few named colour
 *     families), accepted only if HarfBuzz says it has colour tables
 *     (COLR, CBDT or sbix).
 *  2. Segmentation: lrg_paint_emoji_cluster_length() finds where an
 *     emoji starts and ends -- a pictographic base and what binds to it
 *     (VS16, skin tones, ZWJ + another pictograph, tag sequences), a
 *     keycap, or a regional-indicator pair. A text-presentation
 *     character (U+2600..U+27BF without VS16) is left to the text font.
 *  3. Shaping: HarfBuzz, so a ZWJ family is the one ligature glyph and
 *     not four faces side by side. A cluster with a .notdef glyph is not
 *     in the face and goes back to the text path.
 *  4. Rasterising: cairo-ft (cairo 1.18 renders COLRv1; CBDT bitmaps
 *     are scaled), into ARGB32, un-premultiplied into straight RGBA like
 *     cmacs's lrg font driver does, uploaded once per (cluster, pixel
 *     bucket) and drawn as an untinted image quad.
 *
 * cairo, HarfBuzz and fontconfig are opened with GModule, as
 * lrg-paint-font.c opens fontconfig: a system without them, or without
 * a colour face, draws text exactly as it always did.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_PAINT

#include <math.h>
#include <string.h>
#include <gmodule.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-paint-emoji.h"
#include "lrg-paint-emoji-private.h"
#include "lrg-paint-font.h"
#include "lrg-paint-private.h"
#include "../lrg-log.h"

/* Pixel sizes a cluster is rasterised at; a draw uses the smallest that
 * is at least twice its size (sharp on a 2x display), else the largest */
static const guint pixel_buckets[] = { 24, 32, 48, 64, 96, 128, 160 };

/* Distinct clusters (all sizes) kept as textures before the cache is
 * started again; a chat shows far fewer */
#define MAX_TEXTURES (2048)

/* Colour families tried after fontconfig's "emoji" */
static const gchar * const color_families[] = {
	"emoji", "Noto Color Emoji", "Twemoji", "Twitter Color Emoji",
	"JoyPixels", "Apple Color Emoji", NULL
};

/* ==========================================================================
 * The libraries, opened at run time
 * ========================================================================== */

/* The few structs whose layout the calls below rely on. These are the
 * stable public layouts of cairo 1.x and HarfBuzz 2+. */
typedef struct
{
	unsigned long index;
	double        x;
	double        y;
} EmojiCairoGlyph;

typedef struct
{
	double ascent;
	double descent;
	double height;
	double max_x_advance;
	double max_y_advance;
} EmojiCairoFontExtents;

typedef struct
{
	guint32 codepoint;
	guint32 mask;
	guint32 cluster;
	guint32 var1;
	guint32 var2;
} EmojiHbGlyphInfo;

typedef struct
{
	gint32  x_advance;
	gint32  y_advance;
	gint32  x_offset;
	gint32  y_offset;
	guint32 var;
} EmojiHbGlyphPosition;

#define CAIRO_FORMAT_ARGB32_ (0)

static struct
{
	gboolean tried;
	gboolean ok;
	gboolean disabled;      /* switched off by the caller or LRG_COLOR_EMOJI=0 */
	gchar   *font_path;
	gint     font_index;

	GModule *cairo_mod;
	GModule *hb_mod;
	GModule *fc_mod;

	/* cairo */
	gpointer (*image_surface_create)   (gint format, gint w, gint h);
	gpointer (*create)                 (gpointer surface);
	void     (*destroy)                (gpointer cr);
	void     (*surface_destroy)        (gpointer surface);
	void     (*surface_flush)          (gpointer surface);
	guchar * (*image_surface_get_data) (gpointer surface);
	gint     (*image_surface_get_stride) (gpointer surface);
	void     (*set_font_face)          (gpointer cr, gpointer face);
	void     (*set_font_size)          (gpointer cr, double size);
	void     (*font_extents)           (gpointer cr, EmojiCairoFontExtents *e);
	void     (*show_glyphs)            (gpointer cr, const EmojiCairoGlyph *g, gint n);
	void     (*set_source_rgba)        (gpointer cr, double r, double g, double b, double a);
	gpointer (*ft_font_face_create_for_pattern) (gpointer pattern);
	void     (*font_face_destroy)      (gpointer face);

	/* HarfBuzz */
	gpointer (*blob_create_from_file)  (const gchar *path);
	void     (*blob_destroy)           (gpointer blob);
	gpointer (*face_create)            (gpointer blob, guint index);
	guint    (*face_get_upem)          (gpointer face);
	gpointer (*font_create)            (gpointer face);
	void     (*font_set_scale)         (gpointer font, gint x, gint y);
	gpointer (*buffer_create)          (void);
	void     (*buffer_destroy)         (gpointer buf);
	void     (*buffer_add_utf8)        (gpointer buf, const gchar *text, gint len,
	                                    guint offset, gint item_len);
	void     (*buffer_guess_segment_properties) (gpointer buf);
	void     (*shape)                  (gpointer font, gpointer buf,
	                                    gconstpointer features, guint n);
	EmojiHbGlyphInfo *     (*get_glyph_infos)     (gpointer buf, guint *n);
	EmojiHbGlyphPosition * (*get_glyph_positions) (gpointer buf, guint *n);
	gint     (*has_layers)             (gpointer face);
	gint     (*has_png)                (gpointer face);
	gint     (*has_paint)              (gpointer face);

	/* fontconfig */
	gint     (*fc_init)                (void);
	gpointer (*fc_name_parse)          (const guchar *name);
	void     (*fc_pattern_destroy)     (gpointer pattern);
	gint     (*fc_config_substitute)   (gpointer config, gpointer pattern, gint kind);
	void     (*fc_default_substitute)  (gpointer pattern);
	gpointer (*fc_font_match)          (gpointer config, gpointer pattern, gint *result);
	gint     (*fc_get_string)          (gpointer pattern, const gchar *object, gint n, guchar **s);
	gint     (*fc_get_integer)         (gpointer pattern, const gchar *object, gint n, gint *i);

	/* the face, kept for the life of the process */
	gpointer hb_face;
	gpointer hb_font;
	guint    upem;
	gpointer cairo_face;
	gdouble  ascent_em;            /* cairo's ascent / size */
	gdouble  height_em;            /* ascent + descent */
} emoji;   /* zero-initialised: nothing tried yet */

#define SYM(mod, name, field) \
	g_module_symbol ((mod), (name), (gpointer *) &emoji.field)

static gboolean
open_libraries (void)
{
	emoji.cairo_mod = g_module_open ("libcairo.so.2", G_MODULE_BIND_LAZY | G_MODULE_BIND_LOCAL);
	emoji.hb_mod = g_module_open ("libharfbuzz.so.0", G_MODULE_BIND_LAZY | G_MODULE_BIND_LOCAL);
	emoji.fc_mod = g_module_open ("libfontconfig.so.1", G_MODULE_BIND_LAZY | G_MODULE_BIND_LOCAL);
	if (emoji.cairo_mod == NULL || emoji.hb_mod == NULL || emoji.fc_mod == NULL)
	{
		lrg_debug (LRG_LOG_DOMAIN, "colour emoji: cannot open %s",
		           emoji.cairo_mod == NULL ? "libcairo.so.2"
		           : emoji.hb_mod == NULL ? "libharfbuzz.so.0" : "libfontconfig.so.1");
		return FALSE;
	}

	if (!SYM (emoji.cairo_mod, "cairo_image_surface_create", image_surface_create) ||
	    !SYM (emoji.cairo_mod, "cairo_create", create) ||
	    !SYM (emoji.cairo_mod, "cairo_destroy", destroy) ||
	    !SYM (emoji.cairo_mod, "cairo_surface_destroy", surface_destroy) ||
	    !SYM (emoji.cairo_mod, "cairo_surface_flush", surface_flush) ||
	    !SYM (emoji.cairo_mod, "cairo_image_surface_get_data", image_surface_get_data) ||
	    !SYM (emoji.cairo_mod, "cairo_image_surface_get_stride", image_surface_get_stride) ||
	    !SYM (emoji.cairo_mod, "cairo_set_font_face", set_font_face) ||
	    !SYM (emoji.cairo_mod, "cairo_set_font_size", set_font_size) ||
	    !SYM (emoji.cairo_mod, "cairo_font_extents", font_extents) ||
	    !SYM (emoji.cairo_mod, "cairo_show_glyphs", show_glyphs) ||
	    !SYM (emoji.cairo_mod, "cairo_set_source_rgba", set_source_rgba) ||
	    !SYM (emoji.cairo_mod, "cairo_ft_font_face_create_for_pattern", ft_font_face_create_for_pattern) ||
	    !SYM (emoji.cairo_mod, "cairo_font_face_destroy", font_face_destroy))
		return FALSE;

	if (!SYM (emoji.hb_mod, "hb_blob_create_from_file", blob_create_from_file) ||
	    !SYM (emoji.hb_mod, "hb_blob_destroy", blob_destroy) ||
	    !SYM (emoji.hb_mod, "hb_face_create", face_create) ||
	    !SYM (emoji.hb_mod, "hb_face_get_upem", face_get_upem) ||
	    !SYM (emoji.hb_mod, "hb_font_create", font_create) ||
	    !SYM (emoji.hb_mod, "hb_font_set_scale", font_set_scale) ||
	    !SYM (emoji.hb_mod, "hb_buffer_create", buffer_create) ||
	    !SYM (emoji.hb_mod, "hb_buffer_destroy", buffer_destroy) ||
	    !SYM (emoji.hb_mod, "hb_buffer_add_utf8", buffer_add_utf8) ||
	    !SYM (emoji.hb_mod, "hb_buffer_guess_segment_properties", buffer_guess_segment_properties) ||
	    !SYM (emoji.hb_mod, "hb_shape", shape) ||
	    !SYM (emoji.hb_mod, "hb_buffer_get_glyph_infos", get_glyph_infos) ||
	    !SYM (emoji.hb_mod, "hb_buffer_get_glyph_positions", get_glyph_positions))
		return FALSE;

	/* Colour-table checks; any one present is enough (has_paint is
	 * COLRv1, HarfBuzz 7+) */
	SYM (emoji.hb_mod, "hb_ot_color_has_layers", has_layers);
	SYM (emoji.hb_mod, "hb_ot_color_has_png", has_png);
	SYM (emoji.hb_mod, "hb_ot_color_has_paint", has_paint);

	if (!SYM (emoji.fc_mod, "FcInit", fc_init) ||
	    !SYM (emoji.fc_mod, "FcNameParse", fc_name_parse) ||
	    !SYM (emoji.fc_mod, "FcPatternDestroy", fc_pattern_destroy) ||
	    !SYM (emoji.fc_mod, "FcConfigSubstitute", fc_config_substitute) ||
	    !SYM (emoji.fc_mod, "FcDefaultSubstitute", fc_default_substitute) ||
	    !SYM (emoji.fc_mod, "FcFontMatch", fc_font_match) ||
	    !SYM (emoji.fc_mod, "FcPatternGetString", fc_get_string) ||
	    !SYM (emoji.fc_mod, "FcPatternGetInteger", fc_get_integer) ||
	    !emoji.fc_init ())
		return FALSE;

	return TRUE;
}

/* is_color_face: HarfBuzz sees colour tables in @face */
static gboolean
is_color_face (gpointer face)
{
	return (emoji.has_paint != NULL && emoji.has_paint (face)) ||
	       (emoji.has_layers != NULL && emoji.has_layers (face)) ||
	       (emoji.has_png != NULL && emoji.has_png (face));
}

/* fc_escape: a value for an FcNameParse string (':', '\\', ',' escaped) */
static gchar *
fc_escape (const gchar *value)
{
	GString     *out = g_string_new (NULL);
	const gchar *p;

	for (p = value; *p != '\0'; p++)
	{
		if (*p == ':' || *p == '\\' || *p == ',' || *p == '=')
			g_string_append_c (out, '\\');
		g_string_append_c (out, *p);
	}
	return g_string_free (out, FALSE);
}

/* Where distributions install a colour emoji face, for a system whose
 * fontconfig does not know it */
static const gchar * const known_paths[] = {
	"/usr/share/fonts/google-noto-color-emoji-fonts/Noto-COLRv1.ttf",
	"/usr/share/fonts/google-noto-color-emoji-fonts/NotoColorEmoji.ttf",
	"/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf",
	"/usr/share/fonts/noto/NotoColorEmoji.ttf",
	"/usr/share/fonts/noto-emoji/NotoColorEmoji.ttf",
	"/usr/share/fonts/TTF/NotoColorEmoji.ttf",
	"/usr/share/fonts/twemoji/twemoji.ttf",
	NULL
};

/*
 * match_family:
 *
 * fontconfig's file for @family ("emoji" is fontconfig's generic emoji
 * family). Not lrg_paint_font_find_file(): that one refuses colour
 * faces, which an SDF atlas cannot draw, and a colour face is exactly
 * what is wanted here. A named family must match by name, so asking for
 * "Twemoji" never gives whatever fontconfig substitutes for it.
 */
static gchar *
match_family (const gchar *family,
              gint        *index)
{
	gpointer pattern;
	gpointer match;
	gint     result = 0;
	guchar  *file = NULL;
	guchar  *found = NULL;
	gint     idx = 0;
	gchar   *path = NULL;

	pattern = emoji.fc_name_parse ((const guchar *) family);
	if (pattern == NULL)
		return NULL;
	emoji.fc_config_substitute (NULL, pattern, 0);   /* FcMatchPattern */
	emoji.fc_default_substitute (pattern);
	match = emoji.fc_font_match (NULL, pattern, &result);
	emoji.fc_pattern_destroy (pattern);
	if (match == NULL)
		return NULL;

	if (emoji.fc_get_string (match, "file", 0, &file) == 0 && file != NULL)
	{
		gboolean ok = TRUE;

		if (g_ascii_strcasecmp (family, "emoji") != 0 &&
		    emoji.fc_get_string (match, "family", 0, &found) == 0 && found != NULL)
			ok = g_ascii_strncasecmp ((const gchar *) found, family, strlen (family)) == 0;
		if (ok)
		{
			path = g_strdup ((const gchar *) file);
			if (emoji.fc_get_integer (match, "index", 0, &idx) != 0)
				idx = 0;
		}
	}
	emoji.fc_pattern_destroy (match);

	*index = idx & 0xFFFF;
	return path;
}

/*
 * try_face:
 *
 * Opens @path for HarfBuzz and keeps it when it has colour tables.
 */
static gboolean
try_face (const gchar *path,
          gint         index)
{
	gpointer blob;
	gpointer face;

	blob = emoji.blob_create_from_file (path);
	face = emoji.face_create (blob, (guint) index);
	emoji.blob_destroy (blob);

	if (!is_color_face (face) || emoji.face_get_upem (face) == 0)
	{
		lrg_debug (LRG_LOG_DOMAIN, "colour emoji: %s has no colour tables", path);
		return FALSE;
	}

	emoji.hb_face = face;
	emoji.upem = emoji.face_get_upem (face);
	emoji.hb_font = emoji.font_create (face);
	emoji.font_set_scale (emoji.hb_font, (gint) emoji.upem, (gint) emoji.upem);
	emoji.font_path = g_strdup (path);
	emoji.font_index = index;
	return TRUE;
}

/*
 * open_face:
 *
 * Finds a colour emoji face and opens it for HarfBuzz (shaping) and
 * cairo (drawing). TRUE when both have it.
 */
static gboolean
open_face (void)
{
	guint i;

	/* fontconfig first, honouring the user's choice of emoji face */
	for (i = 0; color_families[i] != NULL && emoji.hb_face == NULL; i++)
	{
		g_autofree gchar *path = NULL;
		gint              index = 0;

		path = match_family (color_families[i], &index);
		lrg_debug (LRG_LOG_DOMAIN, "colour emoji: \"%s\" -> %s", color_families[i],
		           path != NULL ? path : "(none)");
		if (path != NULL)
			try_face (path, index);
	}

	/* then the usual install locations */
	for (i = 0; known_paths[i] != NULL && emoji.hb_face == NULL; i++)
		if (g_file_test (known_paths[i], G_FILE_TEST_EXISTS))
			try_face (known_paths[i], 0);

	if (emoji.hb_face == NULL)
		return FALSE;

	/* cairo opens the same file through a fontconfig pattern */
	{
		g_autofree gchar *escaped = fc_escape (emoji.font_path);
		g_autofree gchar *name = g_strdup_printf (":file=%s:index=%d", escaped,
		                                          emoji.font_index);
		gpointer          pattern = emoji.fc_name_parse ((const guchar *) name);

		if (pattern == NULL)
			return FALSE;
		emoji.cairo_face = emoji.ft_font_face_create_for_pattern (pattern);
		emoji.fc_pattern_destroy (pattern);
	}

	/* The face's vertical metrics, as fractions of the em */
	{
		gpointer              surface = emoji.image_surface_create (CAIRO_FORMAT_ARGB32_, 1, 1);
		gpointer              cr = emoji.create (surface);
		EmojiCairoFontExtents e = { 0 };

		emoji.set_font_face (cr, emoji.cairo_face);
		emoji.set_font_size (cr, 100.0);
		emoji.font_extents (cr, &e);
		emoji.destroy (cr);
		emoji.surface_destroy (surface);

		emoji.ascent_em = e.ascent > 0.0 ? e.ascent / 100.0 : 0.95;
		emoji.height_em = e.ascent + e.descent > 0.0 ? (e.ascent + e.descent) / 100.0 : 1.2;
	}
	return emoji.cairo_face != NULL;
}

/* emoji_ready: libraries and face loaded once; FALSE when unavailable */
static gboolean
emoji_ready (void)
{
	if (!emoji.tried)
	{
		const gchar *env = g_getenv ("LRG_COLOR_EMOJI");

		emoji.tried = TRUE;
		if (env != NULL && g_strcmp0 (env, "0") == 0)
			emoji.disabled = TRUE;
		emoji.ok = open_libraries () && open_face ();
		if (emoji.ok)
			lrg_debug (LRG_LOG_DOMAIN, "colour emoji from %s", emoji.font_path);
		else
			lrg_debug (LRG_LOG_DOMAIN, "colour emoji unavailable; emoji draw monochrome");
	}
	return emoji.ok && !emoji.disabled;
}

/* ==========================================================================
 * Segmentation
 * ========================================================================== */

static gboolean
is_regional_indicator (gunichar c)
{
	return c >= 0x1F1E6 && c <= 0x1F1FF;
}

static gboolean
is_skin_tone (gunichar c)
{
	return c >= 0x1F3FB && c <= 0x1F3FF;
}

static gboolean
is_tag (gunichar c)
{
	return c >= 0xE0020 && c <= 0xE007F;
}

/* is_pictographic: could be (part of) an emoji: Extended_Pictographic,
 * roughly, by block */
static gboolean
is_pictographic (gunichar c)
{
	return (c >= 0x1F000 && c <= 0x1FAFF) ||
	       (c >= 0x2600 && c <= 0x27BF) ||
	       (c >= 0x2300 && c <= 0x23FF) ||
	       (c >= 0x2B00 && c <= 0x2BFF) ||
	       (c >= 0x2190 && c <= 0x21FF) ||
	       (c >= 0x25A0 && c <= 0x25FF) ||
	       c == 0x00A9 || c == 0x00AE || c == 0x203C || c == 0x2049 ||
	       c == 0x2122 || c == 0x2139 || c == 0x24C2 || c == 0x3030 ||
	       c == 0x303D || c == 0x3297 || c == 0x3299;
}

/* has_emoji_presentation: shown as an emoji without VS16 (Unicode's
 * Emoji_Presentation). Everything from U+1F000 that is pictographic,
 * plus these BMP characters. */
static gboolean
has_emoji_presentation (gunichar c)
{
	static const gunichar bmp[] = {
		0x231A, 0x231B, 0x23E9, 0x23EA, 0x23EB, 0x23EC, 0x23F0, 0x23F3,
		0x25FD, 0x25FE, 0x2614, 0x2615, 0x2648, 0x2649, 0x264A, 0x264B,
		0x264C, 0x264D, 0x264E, 0x264F, 0x2650, 0x2651, 0x2652, 0x2653,
		0x267F, 0x2693, 0x26A1, 0x26AA, 0x26AB, 0x26BD, 0x26BE, 0x26C4,
		0x26C5, 0x26CE, 0x26D4, 0x26EA, 0x26F2, 0x26F3, 0x26F5, 0x26FA,
		0x26FD, 0x2705, 0x270A, 0x270B, 0x2728, 0x274C, 0x274E, 0x2753,
		0x2754, 0x2755, 0x2757, 0x2795, 0x2796, 0x2797, 0x27B0, 0x27BF,
		0x2B1B, 0x2B1C, 0x2B50, 0x2B55
	};
	guint i;

	if (c >= 0x1F000)
		return is_pictographic (c) && !(c >= 0x1F100 && c <= 0x1F1E5);
	for (i = 0; i < G_N_ELEMENTS (bmp); i++)
		if (bmp[i] == c)
			return TRUE;
	return FALSE;
}

/**
 * lrg_paint_emoji_cluster_length:
 * @codepoints: (array length=n): code points, in logical order
 * @n: how many
 *
 * How many code points at the start of @codepoints make one emoji: a
 * pictograph with what binds to it (VS16, a skin tone, a tag sequence,
 * ZWJ and the next pictograph, repeatedly), a keycap ("1", VS16, U+20E3)
 * or a pair of regional indicators (a flag). A character that defaults
 * to text presentation (★, ☀) counts only with VS16 after it; with
 * VS15 (U+FE0E) nothing does.
 *
 * This is the segmentation only; it does not say a face can draw it.
 *
 * Returns: the cluster's length in code points, or 0 when no emoji
 *   starts here
 *
 * Since: 0.14.1
 */
guint
lrg_paint_emoji_cluster_length (const gunichar *codepoints,
                                gsize           n)
{
	gunichar c0;
	gsize    i;
	gboolean presented;

	if (codepoints == NULL || n == 0)
		return 0;

	c0 = codepoints[0];

	/* A flag: two regional indicators */
	if (is_regional_indicator (c0))
		return n >= 2 && is_regional_indicator (codepoints[1]) ? 2 : 0;

	/* A keycap: 0-9, # or *, an optional VS16, then U+20E3 */
	if ((c0 >= '0' && c0 <= '9') || c0 == '#' || c0 == '*')
	{
		i = 1;
		if (i < n && codepoints[i] == 0xFE0F)
			i++;
		return i < n && codepoints[i] == 0x20E3 ? (guint) (i + 1) : 0;
	}

	if (!is_pictographic (c0))
		return 0;

	presented = has_emoji_presentation (c0);
	i = 1;
	while (i < n)
	{
		gunichar c = codepoints[i];

		if (c == 0xFE0E)
			return 0;                       /* text presentation asked for */
		if (c == 0xFE0F)
		{
			presented = TRUE;
			i++;
			continue;
		}
		if (is_skin_tone (c))
		{
			presented = TRUE;
			i++;
			continue;
		}
		if (is_tag (c))
		{
			i++;
			continue;
		}
		if (c == 0x200D && i + 1 < n && is_pictographic (codepoints[i + 1]))
		{
			i += 2;
			continue;
		}
		break;
	}

	return presented ? (guint) i : 0;
}

/**
 * lrg_paint_emoji_cluster_bytes:
 * @text: UTF-8 text
 * @length: bytes of @text to consider, or -1 (as a gsize: G_MAXSIZE)
 *   for up to its nul
 *
 * lrg_paint_emoji_cluster_length() on UTF-8.
 *
 * Returns: the emoji's length in bytes at the start of @text, or 0
 *
 * Since: 0.14.1
 */
gsize
lrg_paint_emoji_cluster_bytes (const gchar *text,
                               gsize        length)
{
	gunichar     cps[24];
	const gchar *offs[25];
	const gchar *p;
	const gchar *end;
	gsize        n = 0;
	guint        k;

	if (text == NULL)
		return 0;

	/* No strlen(): callers walk a text with this, one step at a time */
	end = length == G_MAXSIZE ? NULL : text + length;
	for (p = text; (end == NULL || p < end) && *p != '\0' && n < G_N_ELEMENTS (cps); p = g_utf8_next_char (p))
	{
		offs[n] = p;
		cps[n++] = g_utf8_get_char (p);
	}
	offs[n] = p;

	k = lrg_paint_emoji_cluster_length (cps, n);
	return k > 0 ? (gsize) (offs[k] - text) : 0;
}

/* ==========================================================================
 * Shaping and rasterising
 * ========================================================================== */

/* A cluster shaped once: advance and whether the face has it */
typedef struct
{
	gboolean supported;
	gdouble  advance_em;
} Shaped;

static GHashTable *shaped_cache = NULL;   /* gchar* cluster -> Shaped* */

/*
 * shape_cluster:
 *
 * Shapes @cluster with HarfBuzz. Fills @glyphs (cairo glyphs at
 * @pixel_size, pen from 0) when non-NULL. FALSE when any glyph is
 * .notdef: the face does not have this emoji.
 */
static gboolean
shape_cluster (const gchar *cluster,
               gssize       length,
               gdouble      pixel_size,
               GArray      *glyphs,
               gdouble     *advance_em)
{
	gpointer              buf;
	EmojiHbGlyphInfo     *info;
	EmojiHbGlyphPosition *pos;
	guint                 n = 0;
	guint                 i;
	gdouble               pen = 0.0;
	gdouble               k = pixel_size / (gdouble) emoji.upem;
	gboolean              ok = TRUE;

	buf = emoji.buffer_create ();
	emoji.buffer_add_utf8 (buf, cluster, (gint) length, 0, (gint) length);
	emoji.buffer_guess_segment_properties (buf);
	emoji.shape (emoji.hb_font, buf, NULL, 0);
	info = emoji.get_glyph_infos (buf, &n);
	pos = emoji.get_glyph_positions (buf, NULL);

	for (i = 0; i < n; i++)
	{
		if (info[i].codepoint == 0)
			ok = FALSE;
		if (glyphs != NULL)
		{
			EmojiCairoGlyph g;

			g.index = info[i].codepoint;
			g.x = pen + (gdouble) pos[i].x_offset * k;
			g.y = -(gdouble) pos[i].y_offset * k;
			g_array_append_val (glyphs, g);
		}
		pen += (gdouble) pos[i].x_advance;
	}
	emoji.buffer_destroy (buf);

	if (advance_em != NULL)
		*advance_em = pen / (gdouble) emoji.upem;
	return ok && n > 0;
}

/* lookup_shaped: the cached shape of a cluster */
static const Shaped *
lookup_shaped (const gchar *cluster,
               gssize       length)
{
	g_autofree gchar *key = NULL;
	Shaped           *s;

	if (shaped_cache == NULL)
		shaped_cache = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);

	key = length < 0 ? g_strdup (cluster) : g_strndup (cluster, (gsize) length);
	s = g_hash_table_lookup (shaped_cache, key);
	if (s == NULL)
	{
		s = g_new0 (Shaped, 1);
		s->supported = shape_cluster (key, (gssize) strlen (key), 100.0,
		                              NULL, &s->advance_em);
		g_hash_table_insert (shaped_cache, g_steal_pointer (&key), s);
	}
	return s;
}

/**
 * lrg_paint_emoji_is_available:
 *
 * Whether colour emoji are drawn: cairo, HarfBuzz and fontconfig
 * loaded, a colour emoji face found, and colour emoji not switched off
 * (lrg_paint_emoji_set_enabled(), or LRG_COLOR_EMOJI=0 in the
 * environment).
 *
 * Returns: %TRUE when emoji draw in colour
 *
 * Since: 0.14.1
 */
gboolean
lrg_paint_emoji_is_available (void)
{
	return emoji_ready ();
}

/**
 * lrg_paint_emoji_get_font_path:
 *
 * Returns: (nullable): the colour emoji face in use, or %NULL when there
 *   is none
 *
 * Since: 0.14.1
 */
const gchar *
lrg_paint_emoji_get_font_path (void)
{
	emoji_ready ();
	return emoji.ok ? emoji.font_path : NULL;
}

/**
 * lrg_paint_emoji_set_enabled:
 * @enabled: %FALSE to draw emoji as before (monochrome)
 *
 * Switches colour emoji on or off for every text call from now on.
 *
 * Since: 0.14.1
 */
void
lrg_paint_emoji_set_enabled (gboolean enabled)
{
	emoji_ready ();
	emoji.disabled = !enabled;
}

/**
 * lrg_paint_emoji_get_enabled:
 *
 * Returns: whether colour emoji are switched on (they still need a face;
 *   see lrg_paint_emoji_is_available())
 *
 * Since: 0.14.1
 */
gboolean
lrg_paint_emoji_get_enabled (void)
{
	emoji_ready ();
	return !emoji.disabled;
}

/**
 * lrg_paint_emoji_measure:
 * @cluster: one emoji, as found by lrg_paint_emoji_cluster_bytes()
 * @length: its length in bytes, or -1 when nul-terminated
 * @size: the text size
 * @advance: (out) (optional): how far the pen moves past it
 * @ascent: (out) (optional): its height above the baseline
 *
 * The emoji's metrics at @size. Needs no window.
 *
 * Returns: %TRUE when it is drawn in colour; %FALSE (outputs untouched)
 *   when colour emoji are unavailable or the face lacks this one
 *
 * Since: 0.14.1
 */
gboolean
lrg_paint_emoji_measure (const gchar *cluster,
                         gssize       length,
                         gfloat       size,
                         gfloat      *advance,
                         gfloat      *ascent)
{
	const Shaped *s;

	if (cluster == NULL || length == 0 || !emoji_ready ())
		return FALSE;

	s = lookup_shaped (cluster, length);
	if (!s->supported)
		return FALSE;

	if (advance != NULL)
		*advance = (gfloat) (s->advance_em * size);
	if (ascent != NULL)
		*ascent = (gfloat) (emoji.ascent_em * size);
	return TRUE;
}

/**
 * lrg_paint_emoji_rasterize:
 * @cluster: one emoji
 * @length: its length in bytes, or -1 when nul-terminated
 * @pixel_size: the em size in pixels
 * @width: (out): the image width
 * @height: (out): the image height (ascent + descent of the face)
 *
 * Renders the emoji in colour. Needs no window.
 *
 * Returns: (transfer full) (nullable) (array): straight (not
 *   premultiplied) RGBA8 pixels, @width × @height, rows top to bottom;
 *   %NULL when colour emoji are unavailable or the face lacks it.
 *   g_free() it.
 *
 * Since: 0.14.1
 */
guint8 *
lrg_paint_emoji_rasterize (const gchar *cluster,
                           gssize       length,
                           guint        pixel_size,
                           guint       *width,
                           guint       *height)
{
	g_autoptr(GArray) glyphs = NULL;
	gdouble           advance_em = 0.0;
	gpointer          surface;
	gpointer          cr;
	const guint8     *data;
	guint8           *rgba;
	gint              stride;
	guint             w;
	guint             h;
	guint             row;
	guint             col;
	guint             i;

	g_return_val_if_fail (width != NULL && height != NULL, NULL);

	if (cluster == NULL || length == 0 || pixel_size == 0 || !emoji_ready ())
		return NULL;
	if (length < 0)
		length = (gssize) strlen (cluster);

	glyphs = g_array_new (FALSE, FALSE, sizeof (EmojiCairoGlyph));
	if (!shape_cluster (cluster, length, (gdouble) pixel_size, glyphs, &advance_em))
		return NULL;

	w = (guint) MAX (ceil (advance_em * pixel_size), 1.0);
	h = (guint) MAX (ceil (emoji.height_em * pixel_size), 1.0);

	/* Baseline at the face's ascent */
	for (i = 0; i < glyphs->len; i++)
		g_array_index (glyphs, EmojiCairoGlyph, i).y += emoji.ascent_em * pixel_size;

	surface = emoji.image_surface_create (CAIRO_FORMAT_ARGB32_, (gint) w, (gint) h);
	cr = emoji.create (surface);
	emoji.set_font_face (cr, emoji.cairo_face);
	emoji.set_font_size (cr, (gdouble) pixel_size);
	/* the foreground colour for any monochrome layer: white, tinted by
	 * nothing, as cmacs does */
	emoji.set_source_rgba (cr, 1.0, 1.0, 1.0, 1.0);
	emoji.show_glyphs (cr, (const EmojiCairoGlyph *) glyphs->data, (gint) glyphs->len);
	emoji.surface_flush (surface);

	data = emoji.image_surface_get_data (surface);
	stride = emoji.image_surface_get_stride (surface);

	/* Premultiplied BGRA (little-endian ARGB32) to straight RGBA */
	rgba = g_malloc0 ((gsize) w * h * 4);
	for (row = 0; row < h && data != NULL; row++)
	{
		for (col = 0; col < w; col++)
		{
			const guint8 *p = &data[(gsize) row * (gsize) stride + col * 4];
			guint8       *o = &rgba[((gsize) row * w + col) * 4];
			guint8        a = p[3];

			o[0] = a ? (guint8) MIN ((p[2] * 255 + a / 2) / a, 255) : 0;
			o[1] = a ? (guint8) MIN ((p[1] * 255 + a / 2) / a, 255) : 0;
			o[2] = a ? (guint8) MIN ((p[0] * 255 + a / 2) / a, 255) : 0;
			o[3] = a;
		}
	}

	emoji.destroy (cr);
	emoji.surface_destroy (surface);

	*width = w;
	*height = h;
	return rgba;
}

/* ==========================================================================
 * Textures and drawing
 * ========================================================================== */

typedef struct
{
	guint texture;   /* 0: could not be made */
	guint w;
	guint h;
	guint pixel_size;
} EmojiTexture;

/* The textures of one cache. It hangs on a GObject, texture_owner, which
 * every paint list that shows one of them holds until it is cleared: a
 * list has only GL ids, and an id deleted while the list is recorded is
 * given to the next texture made, another picture. */
typedef struct
{
	GHashTable *textures;   /* "cluster\x1fpx" -> EmojiTexture* */
	gpointer    context;    /* the GL context they belong to */
} EmojiCache;

static EmojiCache *texture_cache = NULL;
static GObject    *texture_owner = NULL;

/* emoji_cache_free: neither the cache nor a list needs the textures. They
 * are deleted only in their own context, which may be gone. */
static void
emoji_cache_free (gpointer data)
{
	EmojiCache *cache = data;

	if (IsWindowReady () && cache->context == _lrg_paint_gl_context ())
	{
		GHashTableIter iter;
		gpointer       value;

		g_hash_table_iter_init (&iter, cache->textures);
		while (g_hash_table_iter_next (&iter, NULL, &value))
			if (((EmojiTexture *) value)->texture != 0)
				rlUnloadTexture (((EmojiTexture *) value)->texture);
	}
	g_hash_table_unref (cache->textures);
	g_free (cache);
}

static guint
bucket_for (gfloat size)
{
	guint want = (guint) ceilf (size * 2.0f);
	guint i;

	for (i = 0; i < G_N_ELEMENTS (pixel_buckets); i++)
		if (pixel_buckets[i] >= want)
			return pixel_buckets[i];
	return pixel_buckets[G_N_ELEMENTS (pixel_buckets) - 1];
}

/*
 * get_texture:
 *
 * The texture for @cluster at the bucket for @size, made on first use.
 * Textures belong to the GL context current when they were made; a new
 * context (a window opened again) starts the cache again, since the old
 * ids mean nothing there. So does a full cache; the lists that show its
 * textures keep them.
 */
static const EmojiTexture *
get_texture (const gchar *cluster,
             gsize        length,
             gfloat       size)
{
	gpointer          context = _lrg_paint_gl_context ();
	guint             px = bucket_for (size);
	g_autofree gchar *key = NULL;
	EmojiTexture     *t;

	if (texture_cache == NULL || context != texture_cache->context ||
	    g_hash_table_size (texture_cache->textures) >= MAX_TEXTURES)
	{
		g_clear_object (&texture_owner);
		texture_cache = g_new0 (EmojiCache, 1);
		texture_cache->textures = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
		texture_cache->context = context;
		texture_owner = g_object_new (G_TYPE_OBJECT, NULL);
		g_object_set_data_full (texture_owner, "lrg-emoji-cache", texture_cache, emoji_cache_free);
	}

	key = g_strdup_printf ("%.*s\x1f%u", (gint) length, cluster, px);
	t = g_hash_table_lookup (texture_cache->textures, key);
	if (t == NULL)
	{
		g_autofree guint8 *rgba = NULL;
		guint              w = 0;
		guint              h = 0;

		t = g_new0 (EmojiTexture, 1);
		t->pixel_size = px;
		rgba = lrg_paint_emoji_rasterize (cluster, (gssize) length, px, &w, &h);
		if (rgba != NULL)
		{
			t->texture = rlLoadTexture (rgba, (gint) w, (gint) h,
			                            RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
			if (t->texture != 0)
			{
				rlTextureParameters (t->texture, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
				rlTextureParameters (t->texture, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
			}
			t->w = w;
			t->h = h;
		}
		g_hash_table_insert (texture_cache->textures, g_steal_pointer (&key), t);
	}
	return t;
}

/*
 * _lrg_paint_emoji_draw:
 *
 * Records one colour emoji with its left edge at @x and its baseline at
 * @baseline, @size the text size. Without a window it records nothing
 * (as a glyph without a texture), but still reports TRUE so layout is the
 * same headless.
 *
 * Returns: FALSE when the emoji is not drawn in colour (the caller draws
 * it as text instead)
 */
gboolean
_lrg_paint_emoji_draw (LrgPaintList *list,
                       const gchar  *cluster,
                       gsize         length,
                       gfloat        x,
                       gfloat        baseline,
                       gfloat        size,
                       guint8        alpha)
{
	const EmojiTexture *t;
	gfloat              scale;
	gfloat              rect[4];

	if (!lrg_paint_emoji_measure (cluster, (gssize) length, size, NULL, NULL))
		return FALSE;
	if (alpha == 0 || !IsWindowReady ())
		return TRUE;

	t = get_texture (cluster, length, size);
	if (t->texture == 0)
		return TRUE;

	scale = size / (gfloat) t->pixel_size;
	rect[0] = x;
	rect[1] = baseline - (gfloat) emoji.ascent_em * size;
	rect[2] = x + (gfloat) t->w * scale;
	rect[3] = rect[1] + (gfloat) t->h * scale;
	_lrg_paint_list_color_image (list, rect, t->texture, alpha);
	_lrg_paint_list_keep (list, texture_owner);
	return TRUE;
}
