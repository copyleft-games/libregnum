/* lrg-editor-server-pixel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pixel.* IPC methods: drawing pixel art, its layers, frames, tags and
 * palette, clean-up of generated pictures, and conversion to and from
 * Aseprite files and sprite sheets.  They work on the documents the drawing
 * tab shows (LrgEditorPixelDocument), with or without a window.
 */

#include "config.h"

#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "lrg-editor.h"
#include "lrg-editor-pixel-document.h"
#include "../pixelart/lrg-aseprite.h"
#include "../pixelart/lrg-palette.h"
#include "../pixelart/lrg-pixel-cleanup.h"

/* pixel.get answers with text: one letter per pixel */
#define GET_MAX     (128)
#define GET_LETTERS "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"

static const struct
{
	const gchar *name;
	gint         mode;
} blends[] = {
	{ "normal", GRL_IMAGE_BLEND_OVER },
	{ "replace", GRL_IMAGE_BLEND_REPLACE },
	{ "add", GRL_IMAGE_BLEND_ADD },
	{ "multiply", GRL_IMAGE_BLEND_MULTIPLY },
	{ "subtract", GRL_IMAGE_BLEND_SUBTRACT },
	{ "screen", LRG_IMAGE_LAYER_BLEND_SCREEN },
	{ "overlay", LRG_IMAGE_LAYER_BLEND_OVERLAY },
	{ "soft-light", LRG_IMAGE_LAYER_BLEND_SOFT_LIGHT },
	{ "hard-light", LRG_IMAGE_LAYER_BLEND_HARD_LIGHT },
	{ "color-dodge", LRG_IMAGE_LAYER_BLEND_COLOR_DODGE },
	{ "color-burn", LRG_IMAGE_LAYER_BLEND_COLOR_BURN },
	{ "darken", LRG_IMAGE_LAYER_BLEND_DARKEN },
	{ "lighten", LRG_IMAGE_LAYER_BLEND_LIGHTEN },
	{ "difference", LRG_IMAGE_LAYER_BLEND_DIFFERENCE },
	{ "exclusion", LRG_IMAGE_LAYER_BLEND_EXCLUSION },
	{ "divide", LRG_IMAGE_LAYER_BLEND_DIVIDE },
	{ "hue", LRG_IMAGE_LAYER_BLEND_HUE },
	{ "saturation", LRG_IMAGE_LAYER_BLEND_SATURATION },
	{ "color", LRG_IMAGE_LAYER_BLEND_COLOR },
	{ "luminosity", LRG_IMAGE_LAYER_BLEND_LUMINOSITY }
};

/* ==========================================================================
 * Helpers
 * ========================================================================== */

/* The document "path" names (it is opened when needed), or the one used
 * last. */
static LrgEditorPixelDocument *
document_of (LrgEditorServer  *server,
             JsonObject       *params,
             GError          **error)
{
	LrgEditor              *editor = lrg_editor_server_get_editor (server);
	LrgEditorPixelDocument *doc;
	g_autoptr(GError)       local = NULL;
	g_autofree gchar       *full = NULL;
	const gchar            *path;

	if (!sp_str (params, "path", FALSE, &path, error))
		return NULL;
	if (path == NULL)
	{
		doc = lrg_editor_pixel_document_find (editor, NULL);
		if (doc == NULL)
			g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND,
			                     "No picture is open: give 'path'");
		return doc;
	}
	full = sp_resolve (server, path);
	doc = lrg_editor_pixel_document_find (editor, full);
	if (doc != NULL)
		return doc;
	if (!g_file_test (full, G_FILE_TEST_IS_REGULAR))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No file '%s'", full);
		return NULL;
	}
	if (!lrg_editor_pixel_document_can_open (full))
	{
		sp_bad (error, "path", "an .aseprite, .ase or .png file");
		return NULL;
	}
	doc = lrg_editor_pixel_document_open (editor, full, &local);
	return doc != NULL ? doc : sp_fail (error, local);
}

static JsonNode *
info_json (LrgEditorPixelDocument *doc)
{
	LrgPixelAnimation *animation = lrg_editor_pixel_document_get_animation (doc);
	LrgImageDocument  *layers = lrg_editor_pixel_document_get_image_document (doc);
	LrgPalette        *palette = lrg_editor_pixel_document_get_palette (doc);
	JsonObject        *o = json_object_new ();
	JsonArray         *a;
	guint              i, k;

	json_object_set_string_member (o, "path", lrg_editor_pixel_document_get_path (doc));
	json_object_set_boolean_member (o, "dirty", lrg_editor_pixel_document_get_dirty (doc));
	json_object_set_int_member (o, "width", lrg_image_document_get_width (layers));
	json_object_set_int_member (o, "height", lrg_image_document_get_height (layers));
	json_object_set_int_member (o, "frame", lrg_pixel_animation_get_current_frame (animation));
	a = json_array_new ();
	for (i = 0; i < lrg_pixel_animation_get_n_frames (animation); i++)
		json_array_add_int_element (a, lrg_pixel_animation_get_frame_duration (animation, i));
	json_object_set_array_member (o, "frame_durations", a);
	json_object_set_int_member (o, "layer", lrg_image_document_get_active_index (layers));
	a = json_array_new ();
	for (i = 0; i < lrg_image_document_get_n_layers (layers); i++)
	{
		LrgImageLayer *layer = lrg_image_document_get_layer (layers, i);
		JsonObject    *l = json_object_new ();
		const gchar   *blend = "normal";

		for (k = 0; k < G_N_ELEMENTS (blends); k++)
			if (blends[k].mode == (gint) lrg_image_layer_get_blend_mode (layer))
				blend = blends[k].name;
		json_object_set_string_member (l, "name", lrg_image_layer_get_name (layer));
		json_object_set_boolean_member (l, "visible", lrg_image_layer_get_visible (layer));
		json_object_set_boolean_member (l, "locked", lrg_image_layer_get_locked (layer));
		json_object_set_double_member (l, "opacity", lrg_image_layer_get_opacity (layer));
		json_object_set_string_member (l, "blend", blend);
		json_array_add_object_element (a, l);
	}
	json_object_set_array_member (o, "layers", a);
	a = json_array_new ();
	for (i = 0; i < lrg_pixel_animation_get_n_tags (animation); i++)
	{
		guint                 first = 0, last = 0, repeat = 0;
		LrgPixelTagDirection  direction = LRG_PIXEL_TAG_FORWARD;
		const gchar          *name = lrg_pixel_animation_get_tag (animation, i, &first, &last, &direction, &repeat);
		JsonObject           *t = json_object_new ();

		json_object_set_string_member (t, "name", name);
		json_object_set_int_member (t, "from", first);
		json_object_set_int_member (t, "to", last);
		json_object_set_string_member (t, "direction", sp_nick (LRG_TYPE_PIXEL_TAG_DIRECTION, (gint) direction));
		json_object_set_int_member (t, "repeat", repeat);
		json_array_add_object_element (a, t);
	}
	json_object_set_array_member (o, "tags", a);
	json_object_set_int_member (o, "colors", palette != NULL ? lrg_palette_get_n_colors (palette) : 0);
	json_object_set_int_member (o, "selected_pixels", lrg_pixel_selection_get_n_pixels (
		lrg_pixel_painter_get_selection (lrg_editor_pixel_document_get_painter (doc))));
	json_object_set_string_member (o, "undo", lrg_editor_pixel_document_get_undo_label (doc, FALSE));
	json_object_set_string_member (o, "redo", lrg_editor_pixel_document_get_undo_label (doc, TRUE));
	return sp_node (o);
}

/* A whole-picture change; reports a failure as an IPC error. */
static gboolean
begin (LrgEditorPixelDocument  *doc,
       const gchar             *label,
       gboolean                 whole,
       GError                 **error)
{
	g_autoptr(GError) local = NULL;

	if (lrg_editor_pixel_document_begin (doc, label, whole, &local))
		return TRUE;
	sp_fail (error, local);
	return FALSE;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static JsonNode *
m_new (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	static const gchar *const          exts[] = { ".aseprite", ".ase", ".png", NULL };
	g_autoptr(LrgEditorPixelDocument)  made = NULL;
	LrgEditorPixelDocument            *doc;
	g_autoptr(GError)                  local = NULL;
	g_autofree gchar                  *path = NULL;
	const gchar                       *palette;
	gint                               width = 32, height = 32;

	if (!sp_int (params, "width", 1, LRG_EDITOR_PIXEL_MAX_SIZE, &width, error))
		return NULL;
	height = width;
	if (!sp_int (params, "height", 1, LRG_EDITOR_PIXEL_MAX_SIZE, &height, error) ||
	    !sp_str (params, "palette", FALSE, &palette, error) ||
	    !sp_out_file (server, params, "path", TRUE, exts, &path, error))
		return NULL;
	if (g_file_test (path, G_FILE_TEST_EXISTS))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "%s already exists", path);
		return NULL;
	}
	made = lrg_editor_pixel_document_new (width, height);
	if (palette != NULL)
	{
		g_autoptr(LrgPalette) colors = lrg_palette_new_builtin (palette, &local);

		if (colors == NULL)
			return sp_fail (error, local);
		lrg_pixel_animation_set_palette (lrg_editor_pixel_document_get_animation (made), colors);
	}
	if (!lrg_editor_pixel_document_save (made, path, &local))
		return sp_fail (error, local);
	doc = lrg_editor_pixel_document_open (lrg_editor_server_get_editor (server), path, &local);
	return doc != NULL ? info_json (doc) : sp_fail (error, local);
}

/* pixel.open and pixel.info */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);

	return doc != NULL ? info_json (doc) : NULL;
}

static JsonNode *
m_list (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	g_autoptr(GList)  docs = lrg_editor_pixel_document_list (lrg_editor_server_get_editor (server));
	JsonObject       *o = json_object_new ();
	JsonArray        *a = json_array_new ();
	GList            *l;

	for (l = docs; l != NULL; l = l->next)
	{
		JsonObject *d = json_object_new ();

		json_object_set_string_member (d, "path", lrg_editor_pixel_document_get_path (l->data));
		json_object_set_boolean_member (d, "dirty", lrg_editor_pixel_document_get_dirty (l->data));
		json_array_add_object_element (a, d);
	}
	json_object_set_array_member (o, "documents", a);
	return sp_node (o);
}

static JsonNode *
m_save (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	static const gchar *const  exts[] = { ".aseprite", ".ase", ".png", NULL };
	LrgEditorPixelDocument    *doc = document_of (server, params, error);
	g_autofree gchar          *as = NULL;
	g_autoptr(GError)          local = NULL;

	if (doc == NULL || !sp_out_file (server, params, "as", FALSE, exts, &as, error))
		return NULL;
	if (as != NULL)
	{
		LrgEditorPixelDocument *other = lrg_editor_pixel_document_find (lrg_editor_server_get_editor (server), as);

		if (other != NULL && other != doc)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "%s is open: close it first", as);
			return NULL;
		}
	}
	return lrg_editor_pixel_document_save (doc, as, &local) ? info_json (doc) : sp_fail (error, local);
}

static JsonNode *
m_close (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditorPixelDocument *doc;
	gboolean                force = FALSE;
	JsonObject             *o;

	if (!sp_bool (params, "force", &force, error))
		return NULL;
	doc = document_of (server, params, error);
	if (doc == NULL)
		return NULL;
	if (lrg_editor_pixel_document_get_dirty (doc) && !force)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		             "%s has changes that are not saved: save it, or give 'force'",
		             lrg_editor_pixel_document_get_path (doc));
		return NULL;
	}
	o = json_object_new ();
	json_object_set_string_member (o, "closed", lrg_editor_pixel_document_get_path (doc));
	lrg_editor_pixel_document_close (lrg_editor_server_get_editor (server), doc);
	return sp_node (o);
}

static const gchar *const export_exts[] = { ".png", ".gif", ".rsprite", ".aseprite", ".ase", NULL };

/* @source: the file the picture was just read from, or NULL */
static JsonNode *
exported (LrgEditorPixelDocument  *doc,
          const gchar             *source,
          const gchar             *output,
          gint                     scale,
          GError                 **error)
{
	g_autoptr(GError)  local = NULL;
	g_autofree gchar  *image = NULL;
	JsonObject        *o;

	if (!(g_str_has_suffix (output, ".rsprite")
	      ? lrg_editor_pixel_document_export_sheet (doc, output, source, &image, &local)
	      : lrg_editor_pixel_document_export (doc, output, (guint) scale, &local)))
		return sp_fail (error, local);
	o = json_object_new ();
	json_object_set_string_member (o, "output", output);
	json_object_set_int_member (o, "frames",
	                            lrg_pixel_animation_get_n_frames (lrg_editor_pixel_document_get_animation (doc)));
	if (image != NULL)
		json_object_set_string_member (o, "image", image);
	return sp_node (o);
}

static JsonNode *
m_export (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);
	g_autofree gchar       *output = NULL;
	gint                    scale = 1;

	if (doc == NULL || !sp_int (params, "scale", 1, 32, &scale, error) ||
	    !sp_out_file (server, params, "output", TRUE, export_exts, &output, error))
		return NULL;
	if (g_strcmp0 (output, lrg_editor_pixel_document_get_path (doc)) == 0)
	{
		sp_bad (error, "output", "another file than the picture's own (use pixel.save)");
		return NULL;
	}
	return exported (doc, NULL, output, scale, error);
}

/* Cuts an image into frames of WIDTH x HEIGHT, row by row; frames with
 * nothing in them after the last picture are left out. */
static LrgEditorPixelDocument *
cut_sheet (const gchar  *path,
           gint          width,
           gint          height,
           GError      **error)
{
	g_autoptr(LrgEditorPixelDocument)  sheet = lrg_editor_pixel_document_new_from_file (path, error);
	g_autoptr(LrgEditorPixelDocument)  doc = NULL;
	g_autoptr(GrlImage)                image = NULL;
	LrgPixelAnimation                 *animation;
	gint                               columns, rows, x, y, last = 0;

	if (sheet == NULL)
		return NULL;
	image = lrg_editor_pixel_document_render (sheet, FALSE);
	columns = grl_image_get_width (image) / width;
	rows = grl_image_get_height (image) / height;
	if (columns < 1 || rows < 1 || columns * rows > 4096)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		             "%s (%d x %d) does not hold 1 to 4096 frames of %d x %d", path, grl_image_get_width (image),
		             grl_image_get_height (image), width, height);
		return NULL;
	}
	doc = lrg_editor_pixel_document_new (width, height);
	animation = lrg_editor_pixel_document_get_animation (doc);
	lrg_pixel_animation_set_palette (animation, lrg_editor_pixel_document_get_palette (sheet));
	for (y = 0; y < rows; y++)
	{
		for (x = 0; x < columns; x++)
		{
			GrlRectangle         cell;
			g_autoptr(GrlImage)  part = NULL;
			g_autoptr(GrlImage)  cel = NULL;
			gint                 frame = y * columns + x;

			cell.x = (gfloat) (x * width);
			cell.y = (gfloat) (y * height);
			cell.width = (gfloat) width;
			cell.height = (gfloat) height;
			part = grl_image_from_region (image, &cell);
			if (frame > 0)
				lrg_pixel_animation_add_frame (animation, -1, -1, FALSE);
			lrg_pixel_animation_set_cel_image (animation, 0, (guint) frame, part, 0, 0);
			cel = lrg_pixel_animation_get_cel_image (animation, 0, (guint) frame, NULL, NULL);
			if (cel != NULL)
				last = frame;
		}
	}
	while ((gint) lrg_pixel_animation_get_n_frames (animation) > last + 1)
		lrg_pixel_animation_remove_frame (animation, lrg_pixel_animation_get_n_frames (animation) - 1);
	return g_steal_pointer (&doc);
}

static JsonNode *
m_convert (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	g_autoptr(LrgEditorPixelDocument)  doc = NULL;
	g_autofree gchar                  *path = NULL;
	g_autofree gchar                  *output = NULL;
	g_autoptr(GError)                  local = NULL;
	gfloat                             size[2];
	gboolean                           cut = FALSE;
	gint                               scale = 1;

	if (!sp_in_file (server, params, "path", TRUE, &path, error) ||
	    !sp_vec (params, "frame_size", 2, size, &cut, error) || !sp_int (params, "scale", 1, 32, &scale, error) ||
	    !sp_out_file (server, params, "output", TRUE, export_exts, &output, error))
		return NULL;
	if (cut && !(size[0] >= 1.0f && size[1] >= 1.0f && size[0] <= LRG_EDITOR_PIXEL_MAX_SIZE &&
	             size[1] <= LRG_EDITOR_PIXEL_MAX_SIZE))
	{
		sp_bad (error, "frame_size", "[width, height] of at least 1");
		return NULL;
	}
	if (g_strcmp0 (path, output) == 0)
	{
		sp_bad (error, "output", "another file than 'path'");
		return NULL;
	}
	if (cut)
		doc = cut_sheet (path, (gint) size[0], (gint) size[1], &local);
	else
		doc = lrg_editor_pixel_document_new_from_file (path, &local);
	return doc != NULL ? exported (doc, path, output, scale, error) : sp_fail (error, local);
}

/* ==========================================================================
 * Looking at pixels
 * ========================================================================== */

static JsonNode *
m_get (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);
	LrgPixelAnimation      *animation;
	g_autoptr(GrlImage)     image = NULL;
	const guint8           *pixels;
	JsonObject             *o, *legend;
	JsonArray              *rows;
	guint32                 seen[sizeof GET_LETTERS];
	guint                   n_seen = 0;
	gfloat                  at[2] = { 0.0f, 0.0f }, size[2];
	gint                    frame, layer = -1, w, h, x, y, x0, y0, x1, y1;
	gboolean                sized = FALSE;

	if (doc == NULL)
		return NULL;
	animation = lrg_editor_pixel_document_get_animation (doc);
	frame = (gint) lrg_pixel_animation_get_current_frame (animation);
	if (!sp_int (params, "frame", 0, (gint) lrg_pixel_animation_get_n_frames (animation) - 1, &frame, error) ||
	    !sp_int (params, "layer", 0, (gint) lrg_image_document_get_n_layers (
	             lrg_editor_pixel_document_get_image_document (doc)) - 1, &layer, error) ||
	    !sp_vec (params, "at", 2, at, NULL, error) || !sp_vec (params, "size", 2, size, &sized, error))
		return NULL;
	image = lrg_pixel_animation_flatten_frame (animation, (guint) frame);
	w = grl_image_get_width (image);
	h = grl_image_get_height (image);
	if (layer >= 0)
	{
		gint                ox = 0, oy = 0;
		g_autoptr(GrlImage) cel = lrg_pixel_animation_get_cel_image (animation, (guint) layer, (guint) frame, &ox, &oy);
		GrlColor            clear = { 0, 0, 0, 0 };

		g_object_unref (image);
		image = grl_image_new_color (w, h, &clear);
		grl_image_set_format (image, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
		if (cel != NULL)
		{
			GrlRectangle all = { 0.0f, 0.0f, (gfloat) grl_image_get_width (cel), (gfloat) grl_image_get_height (cel) };
			GrlRectangle to = { (gfloat) ox, (gfloat) oy, all.width, all.height };

			grl_image_draw_image (image, cel, &all, &to, NULL);
		}
	}
	x0 = CLAMP ((gint) at[0], 0, w);
	y0 = CLAMP ((gint) at[1], 0, h);
	x1 = sized ? CLAMP ((gint) (at[0] + size[0]), x0, w) : w;
	y1 = sized ? CLAMP ((gint) (at[1] + size[1]), y0, h) : h;
	if (x1 - x0 > GET_MAX || y1 - y0 > GET_MAX)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
		                     "At most 128 x 128 pixels at a time: give 'at' and 'size'");
		return NULL;
	}

	pixels = grl_image_get_pixels (image, NULL);
	rows = json_array_new ();
	legend = json_object_new ();
	for (y = y0; y < y1; y++)
	{
		g_autofree gchar *row = g_malloc0 ((gsize) (x1 - x0) + 1);

		for (x = x0; x < x1; x++)
		{
			const guint8 *p = pixels + ((gsize) y * (gsize) w + (gsize) x) * 4;
			guint32       key = ((guint32) p[0] << 24) | ((guint32) p[1] << 16) | ((guint32) p[2] << 8) | p[3];
			guint         k;

			if (p[3] == 0)
			{
				row[x - x0] = '.';
				continue;
			}
			for (k = 0; k < n_seen && seen[k] != key; k++)
				;
			if (k == n_seen)
			{
				GrlColor          c = { p[0], p[1], p[2], p[3] };
				g_autofree gchar *hex = sp_hex (&c);
				gchar             letter[2] = { 0, 0 };

				if (n_seen >= strlen (GET_LETTERS))
				{
					json_array_unref (rows);
					json_object_unref (legend);
					g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
					                     "More than 62 colours: ask for a smaller part, or export a PNG");
					return NULL;
				}
				seen[n_seen++] = key;
				letter[0] = GET_LETTERS[k];
				json_object_set_string_member (legend, letter, hex);
			}
			row[x - x0] = GET_LETTERS[k];
		}
		json_array_add_string_element (rows, row);
	}
	o = json_object_new ();
	json_object_set_int_member (o, "x", x0);
	json_object_set_int_member (o, "y", y0);
	json_object_set_int_member (o, "frame", frame);
	json_object_set_array_member (o, "rows", rows);
	json_object_set_object_member (o, "legend", legend);
	return sp_node (o);
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

static gboolean
point_at (JsonNode *n,
          gint     *x,
          gint     *y)
{
	JsonArray *a = JSON_NODE_HOLDS_ARRAY (n) ? json_node_get_array (n) : NULL;
	guint      i;
	gdouble    v[2];

	if (a == NULL || json_array_get_length (a) != 2)
		return FALSE;
	for (i = 0; i < 2; i++)
	{
		if (!JSON_NODE_HOLDS_VALUE (json_array_get_element (a, i)))
			return FALSE;
		v[i] = json_array_get_double_element (a, i);
		if (!(fabs (v[i]) < 65536.0))
			return FALSE;
	}
	*x = (gint) floor (v[0]);
	*y = (gint) floor (v[1]);
	return TRUE;
}

static gboolean
point_param (JsonObject   *op,
             const gchar  *key,
             gint         *x,
             gint         *y,
             GError      **error)
{
	if (!sp_has (op, key) || !point_at (json_object_get_member (op, key), x, y))
		return sp_bad (error, key, "[x, y]");
	return TRUE;
}

/* Text pixels: one string per row, one character per pixel; "legend" gives
 * the colours, "." and " " leave the pixel, "_" clears it. */
static GrlImage *
text_image (JsonObject  *op,
            gboolean   **out_touch,
            GError     **error)
{
	JsonArray           *rows;
	JsonObject          *legend;
	GrlColor             colors[128];
	gboolean             known[128] = { FALSE };
	g_autofree guint8   *pixels = NULL;
	g_autofree gboolean *touch = NULL;
	GrlImage            *image;
	GList               *keys, *l;
	guint                w = 0, h, x, y;
	gboolean             ok = TRUE;

	if (!sp_has (op, "rows") || !JSON_NODE_HOLDS_ARRAY (json_object_get_member (op, "rows")) ||
	    !sp_has (op, "legend") || !JSON_NODE_HOLDS_OBJECT (json_object_get_member (op, "legend")))
	{
		sp_bad (error, "rows", "an array of strings, with a 'legend' object from characters to colours");
		return NULL;
	}
	legend = json_object_get_object_member (op, "legend");
	keys = json_object_get_members (legend);
	for (l = keys; l != NULL && ok; l = l->next)
	{
		const gchar *key = l->data;

		ok = strlen (key) == 1 && (guchar) key[0] < 128 &&
		     sp_parse_color (json_object_get_member (legend, key), &colors[(guchar) key[0]]);
		if (ok)
			known[(guchar) key[0]] = TRUE;
	}
	g_list_free (keys);
	if (!ok)
	{
		sp_bad (error, "legend", "an object from single ASCII characters to colours");
		return NULL;
	}
	rows = json_object_get_array_member (op, "rows");
	h = json_array_get_length (rows);
	for (y = 0; y < h; y++)
	{
		JsonNode *n = json_array_get_element (rows, y);

		if (!JSON_NODE_HOLDS_VALUE (n) || json_node_get_value_type (n) != G_TYPE_STRING)
		{
			sp_bad (error, "rows", "an array of strings");
			return NULL;
		}
		w = MAX (w, (guint) strlen (json_node_get_string (n)));
	}
	if (w == 0 || w > LRG_EDITOR_PIXEL_MAX_SIZE || h > LRG_EDITOR_PIXEL_MAX_SIZE)
	{
		sp_bad (error, "rows", "1 to 4096 characters wide and high");
		return NULL;
	}
	pixels = g_malloc0 ((gsize) w * h * 4);
	touch = g_new0 (gboolean, (gsize) w * h);
	for (y = 0; y < h; y++)
	{
		const gchar *row = json_array_get_string_element (rows, y);

		for (x = 0; row[x] != '\0'; x++)
		{
			guchar c = (guchar) row[x];
			gsize  i = (gsize) y * w + x;

			if (c < 128 && known[c])
			{
				pixels[i * 4] = colors[c].r;
				pixels[i * 4 + 1] = colors[c].g;
				pixels[i * 4 + 2] = colors[c].b;
				pixels[i * 4 + 3] = colors[c].a;
			}
			else if (c == '.' || c == ' ')
				continue;
			else if (c != '_')
			{
				g_autofree gchar *want = g_strdup_printf ("made of characters of the 'legend' (not '%c')",
				                                          c < 128 && g_ascii_isprint (c) ? c : '?');

				sp_bad (error, "rows", want);
				return NULL;
			}
			touch[i] = TRUE;
		}
	}
	image = grl_image_new_from_pixels ((gint) w, (gint) h, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	*out_touch = g_steal_pointer (&touch);
	return image;
}

/* One operation of pixel.draw, inside the change. */
static gboolean
draw_op (LrgEditorServer         *server,
         LrgEditorPixelDocument  *doc,
         JsonObject              *op,
         GError                 **error)
{
	LrgPixelPainter *painter = lrg_editor_pixel_document_get_painter (doc);
	const gchar     *kind, *color_name;
	GrlColor         color, second;
	gint             size = 1, shape = LRG_PIXEL_BRUSH_SQUARE, dither = LRG_PIXEL_DITHER_BAYER_4;
	gint             x = 0, y = 0, x1 = 0, y1 = 0;
	gboolean         filled = FALSE, contiguous = TRUE, has_color = FALSE, perfect = FALSE, radial = FALSE;
	gdouble          tolerance = 0.0;
	LrgPixelMirror   mirror = LRG_PIXEL_MIRROR_NONE;
	const gchar     *axes;
	gboolean         ok;

	lrg_editor_pixel_document_get_color (doc, FALSE, &color);
	lrg_editor_pixel_document_get_color (doc, TRUE, &second);
	if (!sp_str (op, "op", TRUE, &kind, error) || !sp_int (op, "brush", 1, 256, &size, error) ||
	    !sp_enum (op, "brush_shape", LRG_TYPE_PIXEL_BRUSH_SHAPE, &shape, error) ||
	    !sp_bool (op, "filled", &filled, error) || !sp_bool (op, "contiguous", &contiguous, error) ||
	    !sp_bool (op, "pixel_perfect", &perfect, error) || !sp_num (op, "tolerance", 0.0, 1.0, &tolerance, error) ||
	    !sp_bool (op, "radial", &radial, error) || !sp_enum (op, "dither", LRG_TYPE_PIXEL_DITHER, &dither, error) ||
	    !sp_str (op, "mirror", FALSE, &axes, error))
		return FALSE;
	for (; axes != NULL && *axes != '\0'; axes++)
	{
		if (*axes == 'x')
			mirror |= LRG_PIXEL_MIRROR_HORIZONTAL;
		else if (*axes == 'y')
			mirror |= LRG_PIXEL_MIRROR_VERTICAL;
		else
			return sp_bad (error, "mirror", "\"x\", \"y\" or \"xy\"");
	}
	/* "none" erases */
	color_name = sp_has (op, "color") && JSON_NODE_HOLDS_VALUE (json_object_get_member (op, "color"))
	             ? json_node_get_string (json_object_get_member (op, "color")) : NULL;
	if (g_strcmp0 (color_name, "none") != 0 && !sp_color (op, "color", &color, &has_color, error))
		return FALSE;
	if (!sp_color (op, "color2", &second, NULL, error))
		return FALSE;
	lrg_pixel_painter_set_auto_undo (painter, FALSE);
	lrg_pixel_painter_set_tiled (painter, FALSE, FALSE);
	lrg_pixel_painter_set_mirror (painter, mirror);
	lrg_pixel_painter_set_color (painter, &color);
	lrg_pixel_painter_set_ink (painter, g_strcmp0 (color_name, "none") == 0 ? LRG_PIXEL_INK_ERASE
	                                                                        : LRG_PIXEL_INK_REPLACE);
	lrg_pixel_painter_set_brush (painter, (LrgPixelBrushShape) shape, (guint) size);
	lrg_pixel_painter_set_pixel_perfect (painter, perfect);

	if (strcmp (kind, "pixels") == 0 || strcmp (kind, "stroke") == 0)
	{
		JsonNode  *n = sp_has (op, "points") ? json_object_get_member (op, "points") : NULL;
		JsonArray *a = n != NULL && JSON_NODE_HOLDS_ARRAY (n) ? json_node_get_array (n) : NULL;
		guint      i, count = a != NULL ? json_array_get_length (a) : 0;

		if (count == 0)
			return sp_bad (error, "points", "an array of [x, y]");
		for (i = 0; i < count; i++)
			if (!point_at (json_array_get_element (a, i), &x, &y))
				return sp_bad (error, "points", "an array of [x, y]");
		ok = TRUE;
		for (i = 0; i < count && ok; i++)
		{
			point_at (json_array_get_element (a, i), &x, &y);
			if (i > 0 && strcmp (kind, "stroke") == 0)
				lrg_pixel_painter_stroke_to (painter, x, y);
			else
				ok = lrg_pixel_painter_stroke_begin (painter, x, y);
			if (strcmp (kind, "pixels") == 0)
				lrg_pixel_painter_stroke_end (painter);
		}
		lrg_pixel_painter_stroke_end (painter);
	}
	else if (strcmp (kind, "line") == 0 || strcmp (kind, "gradient") == 0)
	{
		if (!point_param (op, "from", &x, &y, error) || !point_param (op, "to", &x1, &y1, error))
			return FALSE;
		if (*kind == 'l')
			ok = lrg_pixel_painter_draw_line (painter, x, y, x1, y1);
		else
		{
			GrlColor              ends[2];
			g_autoptr(LrgPalette) colors = NULL;

			ends[0] = color;
			ends[1] = second;
			colors = lrg_palette_new_from_colors (NULL, ends, 2);
			ok = lrg_pixel_painter_draw_gradient (painter, radial ? LRG_PIXEL_GRADIENT_RADIAL : LRG_PIXEL_GRADIENT_LINEAR,
			                                      colors, x, y, x1, y1, (LrgPixelDither) dither);
		}
	}
	else if (strcmp (kind, "rectangle") == 0 || strcmp (kind, "ellipse") == 0)
	{
		if (!point_param (op, "at", &x, &y, error) || !point_param (op, "size", &x1, &y1, error))
			return FALSE;
		if (x1 < 1 || y1 < 1)
			return sp_bad (error, "size", "[width, height] of at least 1");
		ok = *kind == 'r' ? lrg_pixel_painter_draw_rectangle (painter, x, y, x1, y1, filled)
		                  : lrg_pixel_painter_draw_ellipse (painter, x, y, x1, y1, filled);
	}
	else if (strcmp (kind, "fill") == 0)
	{
		if (!point_param (op, "at", &x, &y, error))
			return FALSE;
		ok = lrg_pixel_painter_fill (painter, x, y, (gfloat) tolerance, contiguous);
	}
	else if (strcmp (kind, "rows") == 0)
	{
		g_autofree gboolean *touch = NULL;
		g_autoptr(GrlImage)  image = NULL;
		const guint8        *p;
		gint                 w, h, i, k;

		if (sp_has (op, "at") && !point_param (op, "at", &x, &y, error))
			return FALSE;
		image = text_image (op, &touch, error);
		if (image == NULL)
			return FALSE;
		p = grl_image_get_pixels (image, NULL);
		w = grl_image_get_width (image);
		h = grl_image_get_height (image);
		lrg_pixel_painter_set_brush (painter, LRG_PIXEL_BRUSH_SQUARE, 1);
		ok = TRUE;
		for (k = 0; k < h && ok; k++)
		{
			for (i = 0; i < w && ok; i++)
			{
				const guint8 *q = p + ((gsize) k * (gsize) w + (gsize) i) * 4;
				GrlColor      c = { q[0], q[1], q[2], q[3] };

				if (!touch[(gsize) k * (gsize) w + (gsize) i])
					continue;
				lrg_pixel_painter_set_color (painter, &c);
				lrg_pixel_painter_set_ink (painter, c.a == 0 ? LRG_PIXEL_INK_ERASE : LRG_PIXEL_INK_REPLACE);
				ok = lrg_pixel_painter_stroke_begin (painter, x + i, y + k);
				lrg_pixel_painter_stroke_end (painter);
			}
		}
	}
	else if (strcmp (kind, "image") == 0)
	{
		g_autofree gchar    *path = NULL;
		g_autoptr(GrlImage)  image = NULL;

		if ((sp_has (op, "at") && !point_param (op, "at", &x, &y, error)) ||
		    !sp_in_file (server, op, "image", TRUE, &path, error))
			return FALSE;
		image = grl_image_new_from_file (path);
		if (image == NULL || !grl_image_is_valid (image))
			return sp_bad (error, "image", "an image file");
		grl_image_set_format (image, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
		ok = lrg_pixel_painter_paste (painter, image, x, y);
		lrg_pixel_painter_set_selection (painter, NULL);
	}
	else
		return sp_bad (error, "op", "pixels, stroke, line, rectangle, ellipse, fill, gradient, rows or image");
	if (!ok)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		                     "The active layer cannot be drawn on: it is locked");
		return FALSE;
	}
	return TRUE;
}

static JsonNode *
m_draw (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);
	JsonArray              *ops = NULL;
	JsonObject             *o;
	gboolean                ok = TRUE, changed;
	guint                   i;

	if (doc == NULL)
		return NULL;
	if (sp_has (params, "ops"))
	{
		if (!JSON_NODE_HOLDS_ARRAY (json_object_get_member (params, "ops")))
		{
			sp_bad (error, "ops", "an array of operations");
			return NULL;
		}
		ops = json_object_get_array_member (params, "ops");
	}
	if (!begin (doc, "Draw", FALSE, error))
		return NULL;
	if (ops == NULL)
		ok = draw_op (server, doc, params, error);
	for (i = 0; ops != NULL && i < json_array_get_length (ops) && ok; i++)
	{
		JsonNode *n = json_array_get_element (ops, i);

		ok = JSON_NODE_HOLDS_OBJECT (n) ? draw_op (server, doc, json_node_get_object (n), error)
		                                : sp_bad (error, "ops", "an array of operations");
	}
	changed = lrg_editor_pixel_document_end (doc, ok);
	if (!ok)
		return NULL;
	o = json_object_new ();
	json_object_set_string_member (o, "path", lrg_editor_pixel_document_get_path (doc));
	json_object_set_boolean_member (o, "changed", changed);
	return sp_node (o);
}

/* ==========================================================================
 * Selecting and transforming
 * ========================================================================== */

static JsonNode *
m_select (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);
	LrgPixelPainter        *painter;
	LrgPixelSelection      *selection;
	const gchar            *op;
	gint                    mode = LRG_PIXEL_SELECTION_REPLACE, x = 0, y = 0, w = 0, h = 0;
	gdouble                 tolerance = 0.0;
	gboolean                contiguous = TRUE;
	JsonObject             *o;

	if (doc == NULL || !sp_str (params, "op", TRUE, &op, error) ||
	    !sp_enum (params, "mode", LRG_TYPE_PIXEL_SELECTION_MODE, &mode, error) ||
	    !sp_num (params, "tolerance", 0.0, 1.0, &tolerance, error) ||
	    !sp_bool (params, "contiguous", &contiguous, error))
		return NULL;
	painter = lrg_editor_pixel_document_get_painter (doc);
	selection = lrg_pixel_painter_get_selection (painter);
	if (strcmp (op, "all") == 0)
		lrg_pixel_selection_select_all (selection);
	else if (strcmp (op, "none") == 0)
		lrg_pixel_selection_clear (selection);
	else if (strcmp (op, "invert") == 0)
		lrg_pixel_selection_invert (selection);
	else if (strcmp (op, "opaque") == 0)
	{
		g_autoptr(GrlImage) image = lrg_editor_pixel_document_render (doc, FALSE);

		lrg_pixel_selection_select_opaque (selection, image, (LrgPixelSelectionMode) mode);
	}
	else if (strcmp (op, "rectangle") == 0)
	{
		if (!point_param (params, "at", &x, &y, error) || !point_param (params, "size", &w, &h, error))
			return NULL;
		if (w < 1 || h < 1)
		{
			sp_bad (error, "size", "[width, height] of at least 1");
			return NULL;
		}
		lrg_pixel_selection_select_rectangle (selection, x, y, w, h, (LrgPixelSelectionMode) mode);
	}
	else if (strcmp (op, "wand") == 0)
	{
		if (!point_param (params, "at", &x, &y, error))
			return NULL;
		lrg_pixel_painter_select_wand (painter, x, y, (gfloat) tolerance, contiguous, (LrgPixelSelectionMode) mode);
	}
	else
	{
		sp_bad (error, "op", "all, none, invert, opaque, rectangle or wand");
		return NULL;
	}
	/* shows it: nothing of the picture changed */
	lrg_editor_pixel_document_set_active_layer (doc, lrg_image_document_get_active_index (
		lrg_editor_pixel_document_get_image_document (doc)));
	o = json_object_new ();
	json_object_set_int_member (o, "selected_pixels",
	                            lrg_pixel_selection_get_n_pixels (lrg_pixel_painter_get_selection (painter)));
	return sp_node (o);
}

static JsonNode *
m_transform (LrgEditorServer  *server,
             JsonObject       *params,
             gpointer          user_data,
             GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);
	LrgPixelPainter        *painter;
	const gchar            *op;
	gdouble                 degrees = 90.0;
	gint                    dx = 0, dy = 0;
	gboolean                copy = FALSE, ok;
	JsonObject             *o;

	if (doc == NULL || !sp_str (params, "op", TRUE, &op, error) ||
	    !sp_num (params, "degrees", -360.0, 360.0, &degrees, error) || !sp_bool (params, "copy", &copy, error))
		return NULL;
	if (strcmp (op, "move") == 0 && !point_param (params, "by", &dx, &dy, error))
		return NULL;
	if (strcmp (op, "move") != 0 && strcmp (op, "flip-x") != 0 && strcmp (op, "flip-y") != 0 &&
	    strcmp (op, "rotate") != 0 && strcmp (op, "delete") != 0)
	{
		sp_bad (error, "op", "move, flip-x, flip-y, rotate or delete");
		return NULL;
	}
	if (!begin (doc, "Transform", FALSE, error))
		return NULL;
	painter = lrg_editor_pixel_document_get_painter (doc);
	lrg_pixel_painter_set_auto_undo (painter, FALSE);
	lrg_pixel_painter_set_tiled (painter, FALSE, FALSE);
	if (*op == 'm')
		ok = lrg_pixel_painter_move_selection (painter, dx, dy, copy);
	else if (*op == 'f')
		ok = lrg_pixel_painter_flip_selection (painter, op[5] == 'x');
	else if (*op == 'r')
		ok = lrg_pixel_painter_rotate_selection (painter, degrees);
	else
		ok = lrg_pixel_painter_delete_selection (painter);
	o = json_object_new ();
	json_object_set_boolean_member (o, "changed", lrg_editor_pixel_document_end (doc, ok));
	if (ok)
		return sp_node (o);
	json_object_unref (o);
	g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	                     "The active layer cannot be changed: it is locked");
	return NULL;
}

/* ==========================================================================
 * Layers, frames, tags and size
 * ========================================================================== */

static JsonNode *
m_layer (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);
	LrgImageDocument       *layers;
	LrgImageLayer          *layer;
	const gchar            *op, *name, *blend;
	gint                    index, to = 0, n;
	gboolean                visible, locked, ok = TRUE;
	gdouble                 opacity;
	guint                   k = 0;

	if (doc == NULL || !sp_str (params, "op", TRUE, &op, error) || !sp_str (params, "name", FALSE, &name, error) ||
	    !sp_str (params, "blend", FALSE, &blend, error))
		return NULL;
	layers = lrg_editor_pixel_document_get_image_document (doc);
	n = (gint) lrg_image_document_get_n_layers (layers);
	index = (gint) lrg_image_document_get_active_index (layers);
	if (!sp_int (params, "layer", 0, n - 1, &index, error) || !sp_int (params, "to", 0, n - 1, &to, error))
		return NULL;
	if (strcmp (op, "add") == 0)
		ok = lrg_editor_pixel_document_add_layer (doc, name) >= 0;
	else if (strcmp (op, "remove") == 0)
		ok = lrg_editor_pixel_document_remove_layer (doc, (guint) index);
	else if (strcmp (op, "duplicate") == 0)
		ok = lrg_editor_pixel_document_duplicate_layer (doc, (guint) index) >= 0;
	else if (strcmp (op, "move") == 0)
		ok = lrg_editor_pixel_document_move_layer (doc, (guint) index, (guint) to);
	else if (strcmp (op, "select") == 0)
		ok = lrg_editor_pixel_document_set_active_layer (doc, (guint) index);
	else if (strcmp (op, "set") == 0)
	{
		layer = lrg_image_document_get_layer (layers, (guint) index);
		visible = lrg_image_layer_get_visible (layer);
		locked = lrg_image_layer_get_locked (layer);
		opacity = lrg_image_layer_get_opacity (layer);
		if (!sp_bool (params, "visible", &visible, error) || !sp_bool (params, "locked", &locked, error) ||
		    !sp_num (params, "opacity", 0.0, 1.0, &opacity, error))
			return NULL;
		while (blend != NULL && k < G_N_ELEMENTS (blends) && strcmp (blends[k].name, blend) != 0)
			k++;
		if (k == G_N_ELEMENTS (blends))
		{
			sp_bad (error, "blend", "a blend mode such as normal, multiply, screen, overlay or add");
			return NULL;
		}
		if (!begin (doc, "Change Layer", TRUE, error))
			return NULL;
		if (name != NULL && *name != '\0')
			lrg_image_layer_set_name (layer, name);
		lrg_image_layer_set_visible (layer, visible);
		lrg_image_layer_set_locked (layer, locked);
		lrg_image_layer_set_opacity (layer, (gfloat) opacity);
		if (blend != NULL)
			lrg_image_layer_set_blend_mode (layer, (GrlImageBlendMode) blends[k].mode);
		lrg_image_document_mark_dirty (layers);
		lrg_editor_pixel_document_end (doc, TRUE);
	}
	else
	{
		sp_bad (error, "op", "add, remove, duplicate, move, select or set");
		return NULL;
	}
	if (ok)
		return info_json (doc);
	g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	                     "That cannot be done with this layer (the only one cannot be removed)");
	return NULL;
}

static JsonNode *
m_frame (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);
	LrgPixelAnimation      *animation;
	const gchar            *op;
	gint                    frame, to = 0, n, duration = 0;
	gboolean                ok = TRUE;

	if (doc == NULL || !sp_str (params, "op", TRUE, &op, error))
		return NULL;
	animation = lrg_editor_pixel_document_get_animation (doc);
	n = (gint) lrg_pixel_animation_get_n_frames (animation);
	frame = (gint) lrg_pixel_animation_get_current_frame (animation);
	if (!sp_int (params, "frame", 0, n - 1, &frame, error) || !sp_int (params, "to", 0, n - 1, &to, error) ||
	    !sp_int (params, "duration", 1, 65535, &duration, error))
		return NULL;
	if (strcmp (op, "add") == 0 || strcmp (op, "duplicate") == 0)
	{
		if ((gint) lrg_pixel_animation_get_current_frame (animation) != frame)
			lrg_editor_pixel_document_set_frame (doc, (guint) frame);
		ok = lrg_editor_pixel_document_add_frame (doc, *op == 'd') >= 0;
	}
	else if (strcmp (op, "remove") == 0)
		ok = lrg_editor_pixel_document_remove_frame (doc, (guint) frame);
	else if (strcmp (op, "move") == 0)
		ok = lrg_editor_pixel_document_move_frame (doc, (guint) frame, (guint) to);
	else if (strcmp (op, "select") == 0)
		ok = lrg_editor_pixel_document_set_frame (doc, (guint) frame);
	else if (strcmp (op, "set") == 0)
	{
		if (duration == 0)
		{
			sp_bad (error, "duration", "given, in milliseconds");
			return NULL;
		}
		if (!begin (doc, "Frame Duration", TRUE, error))
			return NULL;
		lrg_pixel_animation_set_frame_duration (animation, (guint) frame, (guint) duration);
		lrg_editor_pixel_document_end (doc, TRUE);
	}
	else
	{
		sp_bad (error, "op", "add, duplicate, remove, move, select or set");
		return NULL;
	}
	if (ok)
		return info_json (doc);
	g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	                     "That cannot be done with this frame (the only one cannot be removed)");
	return NULL;
}

static JsonNode *
m_tag (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);
	LrgPixelAnimation      *animation;
	const gchar            *op, *name;
	gint                    first = 0, last, n, repeat = 0, direction = LRG_PIXEL_TAG_FORWARD, old;

	if (doc == NULL || !sp_str (params, "op", TRUE, &op, error) || !sp_str (params, "name", TRUE, &name, error))
		return NULL;
	animation = lrg_editor_pixel_document_get_animation (doc);
	n = (gint) lrg_pixel_animation_get_n_frames (animation);
	last = n - 1;
	if (!sp_int (params, "from", 0, n - 1, &first, error) || !sp_int (params, "to", 0, n - 1, &last, error) ||
	    !sp_int (params, "repeat", 0, 65535, &repeat, error) ||
	    !sp_enum (params, "direction", LRG_TYPE_PIXEL_TAG_DIRECTION, &direction, error))
		return NULL;
	old = lrg_pixel_animation_find_tag (animation, name);
	if (strcmp (op, "add") == 0)
	{
		if (first > last)
		{
			sp_bad (error, "from", "at most 'to'");
			return NULL;
		}
		if (!begin (doc, "Tag", TRUE, error))
			return NULL;
		/* the same name again changes the tag */
		if (old >= 0)
			lrg_pixel_animation_remove_tag (animation, (guint) old);
		lrg_pixel_animation_add_tag (animation, name, (guint) first, (guint) last, (LrgPixelTagDirection) direction,
		                             (guint) repeat);
	}
	else if (strcmp (op, "remove") == 0)
	{
		if (old < 0)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No tag '%s'", name);
			return NULL;
		}
		if (!begin (doc, "Remove Tag", TRUE, error))
			return NULL;
		lrg_pixel_animation_remove_tag (animation, (guint) old);
	}
	else
	{
		sp_bad (error, "op", "add or remove");
		return NULL;
	}
	lrg_editor_pixel_document_end (doc, TRUE);
	return info_json (doc);
}

static JsonNode *
m_resize (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);
	LrgImageDocument       *layers;
	gint                    width, height, dx = 0, dy = 0;

	if (doc == NULL)
		return NULL;
	layers = lrg_editor_pixel_document_get_image_document (doc);
	width = lrg_image_document_get_width (layers);
	height = lrg_image_document_get_height (layers);
	if (!sp_int (params, "width", 1, LRG_EDITOR_PIXEL_MAX_SIZE, &width, error) ||
	    !sp_int (params, "height", 1, LRG_EDITOR_PIXEL_MAX_SIZE, &height, error) ||
	    (sp_has (params, "offset") && !point_param (params, "offset", &dx, &dy, error)) ||
	    !begin (doc, "Canvas Size", TRUE, error))
		return NULL;
	lrg_pixel_animation_resize_canvas (lrg_editor_pixel_document_get_animation (doc), width, height, dx, dy);
	lrg_editor_pixel_document_end (doc, TRUE);
	return info_json (doc);
}

/* ==========================================================================
 * The palette
 * ========================================================================== */

static JsonNode *
palette_json (LrgPalette *palette)
{
	JsonObject *o = json_object_new ();
	JsonArray  *a = json_array_new ();
	guint       i;

	json_object_set_string_member (o, "name", lrg_palette_get_name (palette));
	for (i = 0; i < lrg_palette_get_n_colors (palette); i++)
	{
		GrlColor          c;
		g_autofree gchar *hex = NULL;

		lrg_palette_get_color (palette, i, &c);
		hex = sp_hex (&c);
		json_array_add_string_element (a, hex);
	}
	json_object_set_array_member (o, "colors", a);
	return sp_node (o);
}

/* Remaps every cel of the picture to the palette. */
static void
remap_all (LrgPixelAnimation *animation,
           LrgPalette        *palette,
           LrgPixelDither     dither,
           gfloat             strength)
{
	guint n = lrg_image_document_get_n_layers (lrg_pixel_animation_get_document (animation));
	guint l, f;

	for (l = 0; l < n; l++)
		for (f = 0; f < lrg_pixel_animation_get_n_frames (animation); f++)
		{
			gint                x = 0, y = 0;
			g_autoptr(GrlImage) cel = lrg_pixel_animation_get_cel_image (animation, l, f, &x, &y);

			if (cel == NULL)
				continue;
			lrg_palette_remap_image (palette, cel, dither, strength);
			lrg_pixel_animation_set_cel_image (animation, l, f, cel, x, y);
		}
}

static JsonNode *
m_palette (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	static const gchar *const exts[] = { ".gpl", ".pal", ".hex", ".act", NULL };
	LrgEditorPixelDocument   *doc;
	LrgPixelAnimation        *animation;
	g_autoptr(LrgPalette)     palette = NULL;
	g_autoptr(GError)         local = NULL;
	g_autofree gchar         *file = NULL;
	const gchar              *op, *name;
	GrlColor                  color = { 0, 0, 0, 255 };
	gint                      colors = 16, index = -1, dither = LRG_PIXEL_DITHER_NONE, sort = LRG_PALETTE_SORT_LIGHTNESS;
	gdouble                   strength = 1.0, contrast = 0.7, hue_shift = 0.5;
	gboolean                  has_color = FALSE, remap = FALSE;

	if (!sp_str (params, "op", FALSE, &op, error))
		return NULL;
	if (g_strcmp0 (op, "builtin") == 0 && !sp_has (params, "name"))
	{
		const gchar *const *names = lrg_palette_list_builtin ();
		JsonObject         *o = json_object_new ();
		JsonArray          *a = json_array_new ();
		guint               i;

		for (i = 0; names[i] != NULL; i++)
			json_array_add_string_element (a, names[i]);
		json_object_set_array_member (o, "palettes", a);
		return sp_node (o);
	}
	doc = document_of (server, params, error);
	if (doc == NULL || !sp_str (params, "name", FALSE, &name, error) ||
	    !sp_int (params, "colors", 1, 256, &colors, error) || !sp_int (params, "index", 0, 255, &index, error) ||
	    !sp_enum (params, "dither", LRG_TYPE_PIXEL_DITHER, &dither, error) ||
	    !sp_enum (params, "sort", LRG_TYPE_PALETTE_SORT, &sort, error) ||
	    !sp_num (params, "strength", 0.0, 1.0, &strength, error) ||
	    !sp_num (params, "contrast", 0.0, 1.0, &contrast, error) ||
	    !sp_num (params, "hue_shift", -1.0, 1.0, &hue_shift, error) || !sp_bool (params, "remap", &remap, error) ||
	    !sp_color (params, "color", &color, &has_color, error))
		return NULL;
	animation = lrg_editor_pixel_document_get_animation (doc);
	if (op == NULL || strcmp (op, "get") == 0)
		return palette_json (lrg_editor_pixel_document_get_palette (doc));
	if (strcmp (op, "save") == 0)
	{
		if (!sp_out_file (server, params, "file", TRUE, exts, &file, error))
			return NULL;
		if (!lrg_palette_save_to_file (lrg_editor_pixel_document_get_palette (doc), file, LRG_PALETTE_FORMAT_AUTO, &local))
			return sp_fail (error, local);
		return palette_json (lrg_editor_pixel_document_get_palette (doc));
	}

	/* the rest makes a new palette, in one undo step */
	if (strcmp (op, "builtin") == 0)
		palette = lrg_palette_new_builtin (name, &local);
	else if (strcmp (op, "load") == 0)
	{
		if (!sp_in_file (server, params, "file", TRUE, &file, error))
			return NULL;
		palette = lrg_palette_new_from_file (file, &local);
	}
	else if (strcmp (op, "extract") == 0)
	{
		g_autoptr(GPtrArray) images = g_ptr_array_new_with_free_func (g_object_unref);
		guint                f;

		for (f = 0; f < lrg_pixel_animation_get_n_frames (animation); f++)
			g_ptr_array_add (images, lrg_pixel_animation_flatten_frame (animation, f));
		palette = lrg_palette_new_from_images ((GrlImage **) images->pdata, images->len, (guint) colors,
		                                       LRG_PALETTE_EXTRACTION_KMEANS);
	}
	else
	{
		palette = lrg_palette_copy (lrg_editor_pixel_document_get_palette (doc));
		if (strcmp (op, "add") == 0 || strcmp (op, "set") == 0 || strcmp (op, "ramp") == 0)
		{
			if (!has_color)
			{
				sp_bad (error, "color", "given");
				return NULL;
			}
			if (*op == 'a' && lrg_palette_add_color (palette, &color, NULL) < 0)
			{
				sp_bad (error, "op", "something else: the palette is full");
				return NULL;
			}
			if (*op == 's' && (index < 0 || !lrg_palette_set_color (palette, (guint) index, &color)))
			{
				sp_bad (error, "index", "an entry of the palette");
				return NULL;
			}
			if (*op == 'r')
			{
				g_autoptr(LrgPalette) ramp = lrg_palette_new_ramp (&color, (guint) (sp_has (params, "colors") ? colors : 5),
				                                                   (gfloat) contrast, (gfloat) hue_shift);
				guint                 i;

				for (i = 0; i < lrg_palette_get_n_colors (ramp); i++)
				{
					GrlColor c;

					lrg_palette_get_color (ramp, i, &c);
					if (lrg_palette_find_color (palette, &c) < 0)
						lrg_palette_add_color (palette, &c, NULL);
				}
			}
		}
		else if (strcmp (op, "remove") == 0)
		{
			if (index < 0 || !lrg_palette_remove_color (palette, (guint) index))
			{
				sp_bad (error, "index", "an entry of the palette");
				return NULL;
			}
		}
		else if (strcmp (op, "sort") == 0)
			lrg_palette_sort (palette, (LrgPaletteSort) sort);
		else if (strcmp (op, "remap") == 0)
			remap = TRUE;
		else
		{
			sp_bad (error, "op", "get, builtin, load, extract, ramp, add, set, remove, sort, remap or save");
			return NULL;
		}
	}
	if (palette == NULL)
	{
		if (local != NULL)
			return sp_fail (error, local);
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "The picture has no colours");
		return NULL;
	}
	if (!begin (doc, "Palette", TRUE, error))
		return NULL;
	lrg_pixel_animation_set_palette (animation, palette);
	if (remap)
		remap_all (animation, palette, (LrgPixelDither) dither, (gfloat) strength);
	lrg_editor_pixel_document_end (doc, TRUE);
	return palette_json (palette);
}

/* ==========================================================================
 * Repairs: pixel.fix on the open picture, pixel.cleanup from file to file
 * ========================================================================== */

static JsonNode *
m_fix (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);
	LrgPixelAnimation      *animation;
	LrgImageDocument       *layers;
	g_autoptr(GrlImage)     image = NULL;
	const gchar            *op;
	GrlColor                color = { 0, 0, 0, 255 };
	gint                    kind = LRG_PIXEL_OUTLINE_OUTER, size = 1, width = 3, x = 0, y = 0;
	gdouble                 tolerance = 0.08;
	gboolean                has_color = FALSE, corners = FALSE;
	guint                   layer, frame, pixels;
	JsonObject             *o;

	if (doc == NULL || !sp_str (params, "op", TRUE, &op, error) ||
	    !sp_enum (params, "kind", LRG_TYPE_PIXEL_OUTLINE, &kind, error) ||
	    !sp_color (params, "color", &color, &has_color, error) || !sp_bool (params, "corners", &corners, error) ||
	    !sp_int (params, "size", 1, 64, &size, error) || !sp_int (params, "width", 2, 16, &width, error) ||
	    !sp_num (params, "tolerance", 0.0, 1.0, &tolerance, error))
		return NULL;
	animation = lrg_editor_pixel_document_get_animation (doc);
	layers = lrg_editor_pixel_document_get_image_document (doc);
	layer = lrg_image_document_get_active_index (layers);
	frame = lrg_pixel_animation_get_current_frame (animation);
	if (lrg_image_layer_get_locked (lrg_image_document_get_layer (layers, layer)))
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "The active layer is locked");
		return NULL;
	}
	image = lrg_pixel_animation_get_cel_image (animation, layer, frame, &x, &y);
	if (image == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		                     "The active layer is empty in this frame");
		return NULL;
	}
	/* room for lines around the shape */
	{
		GrlImage *padded = lrg_pixel_pad (image, 1);

		g_object_unref (image);
		image = padded;
		x--;
		y--;
	}
	if (strcmp (op, "orphans") == 0)
		pixels = lrg_pixel_remove_orphans (image, (guint) size, sp_has (params, "tolerance") ? (gfloat) tolerance : 0.15f);
	else if (strcmp (op, "jaggies") == 0)
		pixels = lrg_pixel_fix_jaggies (image, FALSE);
	else if (strcmp (op, "alpha") == 0)
		pixels = lrg_pixel_threshold_alpha (image, 128);
	else if (strcmp (op, "background") == 0)
	{
		/* the padding would be the border */
		GrlRectangle inner;
		GrlImage    *bare;

		inner.x = inner.y = 1.0f;
		inner.width = (gfloat) (grl_image_get_width (image) - 2);
		inner.height = (gfloat) (grl_image_get_height (image) - 2);
		bare = grl_image_from_region (image, &inner);
		g_object_unref (image);
		image = bare;
		x++;
		y++;
		pixels = lrg_pixel_remove_background (image, has_color ? &color : NULL, (gfloat) tolerance, TRUE);
	}
	else if (strcmp (op, "outline") == 0)
		pixels = lrg_pixel_add_outline (image, (LrgPixelOutline) kind, &color, corners);
	else if (strcmp (op, "thin-lines") == 0)
	{
		if (!has_color && !lrg_pixel_find_outline_color (image, &color))
		{
			sp_bad (error, "color", "given: the picture has no clear outline colour");
			return NULL;
		}
		pixels = lrg_pixel_thin_lines (image, &color, (gfloat) tolerance, width);
	}
	else
	{
		sp_bad (error, "op", "orphans, jaggies, alpha, background, outline or thin-lines");
		return NULL;
	}
	if (!begin (doc, "Fix Pixels", FALSE, error))
		return NULL;
	lrg_pixel_animation_set_cel_image (animation, layer, frame, image, x, y);
	o = json_object_new ();
	json_object_set_boolean_member (o, "changed", lrg_editor_pixel_document_end (doc, TRUE));
	json_object_set_int_member (o, "pixels", pixels);
	return sp_node (o);
}

typedef struct
{
	gchar                *path;
	gchar                *output;
	guint                 colors;
	LrgPixelCleanupFlags  flags;
	gint                  outline;
	GrlColor              outline_color;
	gdouble               grid;
	gint                  vote;
	LrgPalette           *palette;
	LrgPixelDither        dither;
} Cleanup;

static void
cleanup_free (gpointer data)
{
	Cleanup *c = data;

	g_free (c->path);
	g_free (c->output);
	g_clear_object (&c->palette);
	g_free (c);
}

static gboolean
cleanup_run (LrgEditorJob  *job,
             GCancellable  *cancellable,
             gpointer       user_data,
             GError       **error)
{
	Cleanup                 *c = user_data;
	g_autoptr(GrlImage)      image = grl_image_new_from_file (c->path);
	g_autoptr(GrlImage)      out = NULL;
	g_autoptr(LrgPixelGrid)  grid = NULL;
	g_autoptr(LrgPalette)    used = NULL;
	JsonObject              *result;
	gint                     w, h;

	if (image == NULL || !grl_image_is_valid (image))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s is not an image", c->path);
		return FALSE;
	}
	w = grl_image_get_width (image);
	h = grl_image_get_height (image);
	if (w > LRG_EDITOR_PIXEL_MAX_SIZE || h > LRG_EDITOR_PIXEL_MAX_SIZE)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "%s is larger than %d pixels", c->path,
		             LRG_EDITOR_PIXEL_MAX_SIZE);
		return FALSE;
	}
	grl_image_set_format (image, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	lrg_editor_job_report (job, 0.1, "Looking for the pixel grid");
	if (c->grid > 0.0)
		grid = lrg_pixel_grid_new (c->grid, 0.0, 0.0, w, h);
	else
		grid = lrg_pixel_detect_grid (image, 256);
	if (g_cancellable_set_error_if_cancelled (cancellable, error))
		return FALSE;
	lrg_editor_job_report (job, 0.4, "Cleaning");
	if (grid != NULL)
		out = lrg_pixel_snap_to_grid (image, grid, (LrgPixelVote) c->vote, c->grid <= 0.0);
	else
		out = grl_image_copy (image);
	if (out == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "The picture cannot be snapped to that grid");
		return FALSE;
	}
	if (c->flags & LRG_PIXEL_CLEANUP_BACKGROUND)
		lrg_pixel_remove_background (out, NULL, 0.08f, TRUE);
	if (c->flags & LRG_PIXEL_CLEANUP_ALPHA)
		lrg_pixel_threshold_alpha (out, 128);
	used = c->palette != NULL ? g_object_ref (c->palette)
	                          : c->colors > 0 ? lrg_palette_new_from_image (out, c->colors, LRG_PALETTE_EXTRACTION_KMEANS)
	                                          : NULL;
	if (used != NULL && lrg_palette_get_n_colors (used) > 0)
		lrg_palette_remap_image (used, out, c->dither, 1.0f);
	if (c->flags & LRG_PIXEL_CLEANUP_ORPHANS)
		lrg_pixel_remove_orphans (out, 1, 0.15f);
	if (c->flags & LRG_PIXEL_CLEANUP_JAGGIES)
		lrg_pixel_fix_jaggies (out, FALSE);
	if (c->outline != LRG_PIXEL_OUTLINE_NONE)
	{
		GrlImage *padded = lrg_pixel_pad (out, 1);

		g_object_unref (out);
		out = padded;
		lrg_pixel_add_outline (out, (LrgPixelOutline) c->outline, &c->outline_color, FALSE);
	}
	lrg_editor_job_report (job, 0.9, "Writing");
	{
		g_autoptr(LrgImageDocument)   layers = lrg_image_document_new_from_image (out);
		g_autoptr(LrgPixelAnimation)  animation = lrg_pixel_animation_new (layers);
		gboolean                      ok = TRUE;

		if (used != NULL)
			lrg_pixel_animation_set_palette (animation, used);
		if (g_str_has_suffix (c->output, ".png"))
		{
			ok = grl_image_export (out, c->output);
			if (!ok)
				g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot write %s", c->output);
		}
		else
			ok = lrg_pixel_animation_save_aseprite (animation, c->output, error);
		if (!ok)
			return FALSE;
	}
	lrg_editor_job_set_preview (job, out);
	result = json_object_new ();
	json_object_set_string_member (result, "output", c->output);
	json_object_set_int_member (result, "width", grl_image_get_width (out));
	json_object_set_int_member (result, "height", grl_image_get_height (out));
	json_object_set_double_member (result, "grid", grid != NULL ? grid->size : 0.0);
	json_object_set_int_member (result, "colors", used != NULL ? lrg_palette_get_n_colors (used) : 0);
	lrg_editor_job_set_result (job, sp_node (result));
	return TRUE;
}

static JsonNode *
m_cleanup (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	static const gchar *const exts[] = { ".aseprite", ".ase", ".png", NULL };
	static const struct { const gchar *key; LrgPixelCleanupFlags flag; } steps[] = {
		{ "background", LRG_PIXEL_CLEANUP_BACKGROUND }, { "alpha", LRG_PIXEL_CLEANUP_ALPHA },
		{ "orphans", LRG_PIXEL_CLEANUP_ORPHANS }, { "jaggies", LRG_PIXEL_CLEANUP_JAGGIES }
	};
	Cleanup           *c = g_new0 (Cleanup, 1);
	g_autoptr(GError)  local = NULL;
	g_autofree gchar  *label = NULL;
	g_autofree gchar  *base = NULL;
	const gchar       *palette;
	gint               colors = 16, dither = LRG_PIXEL_DITHER_NONE;
	guint              i;

	c->outline_color.a = 255;
	c->vote = LRG_PIXEL_VOTE_MAJORITY;
	if (!sp_in_file (server, params, "path", TRUE, &c->path, error) || !sp_int (params, "colors", 0, 256, &colors, error) ||
	    !sp_enum (params, "outline", LRG_TYPE_PIXEL_OUTLINE, &c->outline, error) ||
	    !sp_color (params, "outline_color", &c->outline_color, NULL, error) ||
	    !sp_num (params, "grid", 0.0, 512.0, &c->grid, error) ||
	    !sp_enum (params, "vote", LRG_TYPE_PIXEL_VOTE, &c->vote, error) ||
	    !sp_enum (params, "dither", LRG_TYPE_PIXEL_DITHER, &dither, error) ||
	    !sp_str (params, "palette", FALSE, &palette, error) ||
	    !sp_out_file (server, params, "output", TRUE, exts, &c->output, error))
		goto fail;
	for (i = 0; i < G_N_ELEMENTS (steps); i++)
	{
		gboolean on = TRUE;

		if (!sp_bool (params, steps[i].key, &on, error))
			goto fail;
		if (on)
			c->flags |= steps[i].flag;
	}
	if (g_strcmp0 (c->path, c->output) == 0)
	{
		sp_bad (error, "output", "another file than 'path'");
		goto fail;
	}
	if (c->grid > 0.0 && c->grid < 1.0)
	{
		sp_bad (error, "grid", "0 to find it, or at least 1 pixel");
		goto fail;
	}
	c->colors = (guint) colors;
	c->dither = (LrgPixelDither) dither;
	if (palette != NULL)
	{
		if (g_strv_contains (lrg_palette_list_builtin (), palette))
			c->palette = lrg_palette_new_builtin (palette, &local);
		else
		{
			g_autofree gchar *file = sp_resolve (server, palette);

			c->palette = lrg_palette_new_from_file (file, &local);
		}
		if (c->palette == NULL)
		{
			sp_fail (error, local);
			goto fail;
		}
	}
	base = g_path_get_basename (c->output);
	label = g_strdup_printf ("Clean up %s", base);
	return editor_job_reply (lrg_editor_job_start (lrg_editor_server_get_editor (server), "pixel.cleanup", label,
	                                               cleanup_run, c, cleanup_free, &local), local, error);

fail:
	cleanup_free (c);
	return NULL;
}

/* ==========================================================================
 * Undo and the tool
 * ========================================================================== */

static JsonNode *
m_undo (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorPixelDocument *doc = document_of (server, params, error);
	JsonObject             *o;

	if (doc == NULL)
		return NULL;
	o = json_object_new ();
	json_object_set_boolean_member (o, "changed", user_data != NULL ? lrg_editor_pixel_document_redo (doc)
	                                                                : lrg_editor_pixel_document_undo (doc));
	json_object_set_string_member (o, "undo", lrg_editor_pixel_document_get_undo_label (doc, FALSE));
	json_object_set_string_member (o, "redo", lrg_editor_pixel_document_get_undo_label (doc, TRUE));
	return sp_node (o);
}

static JsonNode *
m_tool (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	static const gchar *const switches[] = { "pixel_perfect", "tile_x", "tile_y", "filled", "contiguous", NULL };
	LrgEditorPixelDocument   *doc = document_of (server, params, error);
	const gchar              *axes;
	GrlColor                  color[2];
	gint                      tool, shape, size, before, after;
	guint                     mirror, i;
	gdouble                   tolerance;
	gfloat                    tol;
	JsonObject               *o;

	if (doc == NULL)
		return NULL;
	g_object_get (doc, "tool", &tool, "brush-shape", &shape, "brush-size", &size, "mirror", &mirror,
	              "tolerance", &tol, "onion-before", &before, "onion-after", &after, NULL);
	tolerance = tol;
	lrg_editor_pixel_document_get_color (doc, FALSE, &color[0]);
	lrg_editor_pixel_document_get_color (doc, TRUE, &color[1]);
	if (!sp_enum (params, "tool", LRG_TYPE_EDITOR_PIXEL_TOOL, &tool, error) ||
	    !sp_enum (params, "brush_shape", LRG_TYPE_PIXEL_BRUSH_SHAPE, &shape, error) ||
	    !sp_int (params, "brush_size", 1, 256, &size, error) || !sp_str (params, "mirror", FALSE, &axes, error) ||
	    !sp_num (params, "tolerance", 0.0, 1.0, &tolerance, error) ||
	    !sp_int (params, "onion_before", 0, 8, &before, error) || !sp_int (params, "onion_after", 0, 8, &after, error) ||
	    !sp_color (params, "color", &color[0], NULL, error) || !sp_color (params, "color2", &color[1], NULL, error))
		return NULL;
	if (axes != NULL)
	{
		mirror = LRG_PIXEL_MIRROR_NONE;
		for (; *axes != '\0'; axes++)
		{
			if (*axes == 'x')
				mirror |= LRG_PIXEL_MIRROR_HORIZONTAL;
			else if (*axes == 'y')
				mirror |= LRG_PIXEL_MIRROR_VERTICAL;
			else
			{
				sp_bad (error, "mirror", "\"\", \"x\", \"y\" or \"xy\"");
				return NULL;
			}
		}
	}
	for (i = 0; switches[i] != NULL; i++)
	{
		gboolean on = FALSE;

		if (!sp_bool (params, switches[i], &on, error))
			return NULL;
	}
	g_object_set (doc, "tool", tool, "brush-shape", shape, "brush-size", (guint) size, "mirror", mirror,
	              "tolerance", (gfloat) tolerance, "onion-before", (guint) before, "onion-after", (guint) after, NULL);
	lrg_editor_pixel_document_set_color (doc, FALSE, &color[0]);
	lrg_editor_pixel_document_set_color (doc, TRUE, &color[1]);

	o = json_object_new ();
	json_object_set_string_member (o, "tool", sp_nick (LRG_TYPE_EDITOR_PIXEL_TOOL, tool));
	json_object_set_int_member (o, "brush_size", size);
	json_object_set_string_member (o, "brush_shape", sp_nick (LRG_TYPE_PIXEL_BRUSH_SHAPE, shape));
	json_object_set_string_member (o, "mirror",
	                               (mirror & LRG_PIXEL_MIRROR_HORIZONTAL) != 0
	                               ? ((mirror & LRG_PIXEL_MIRROR_VERTICAL) != 0 ? "xy" : "x")
	                               : ((mirror & LRG_PIXEL_MIRROR_VERTICAL) != 0 ? "y" : ""));
	json_object_set_double_member (o, "tolerance", tolerance);
	json_object_set_int_member (o, "onion_before", before);
	json_object_set_int_member (o, "onion_after", after);
	for (i = 0; i < 2; i++)
	{
		g_autofree gchar *hex = sp_hex (&color[i]);

		json_object_set_string_member (o, i == 0 ? "color" : "color2", hex);
	}
	for (i = 0; switches[i] != NULL; i++)
	{
		g_autofree gchar *prop = g_strdelimit (g_strdup (switches[i]), "_", '-');
		gboolean          on = FALSE;

		g_object_get (doc, prop, &on, NULL);
		sp_bool (params, switches[i], &on, NULL);
		g_object_set (doc, prop, on, NULL);
		json_object_set_boolean_member (o, switches[i], on);
	}
	return sp_node (o);
}

/* ==========================================================================
 * Registration
 * ========================================================================== */

void
editor_server_register_pixel (LrgEditorServer *self)
{
	static const struct
	{
		const gchar           *name;
		LrgEditorServerMethod  func;
		const gchar           *data;
	} table[] = {
		{ "pixel.new", m_new, NULL },
		{ "pixel.open", m_info, NULL },
		{ "pixel.info", m_info, NULL },
		{ "pixel.list", m_list, NULL },
		{ "pixel.save", m_save, NULL },
		{ "pixel.close", m_close, NULL },
		{ "pixel.export", m_export, NULL },
		{ "pixel.convert", m_convert, NULL },
		{ "pixel.get", m_get, NULL },
		{ "pixel.draw", m_draw, NULL },
		{ "pixel.select", m_select, NULL },
		{ "pixel.transform", m_transform, NULL },
		{ "pixel.layer", m_layer, NULL },
		{ "pixel.frame", m_frame, NULL },
		{ "pixel.tag", m_tag, NULL },
		{ "pixel.resize", m_resize, NULL },
		{ "pixel.palette", m_palette, NULL },
		{ "pixel.fix", m_fix, NULL },
		{ "pixel.cleanup", m_cleanup, NULL },
		{ "pixel.undo", m_undo, NULL },
		{ "pixel.redo", m_undo, "redo" },
		{ "pixel.tool", m_tool, NULL },
	};
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		lrg_editor_server_register_method (self, table[i].name, table[i].func, (gpointer) table[i].data, NULL);
}
