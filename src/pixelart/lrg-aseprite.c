/* lrg-aseprite.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Written from the published specification of the Aseprite file format
 * (docs/ase-file-specs.md of the Aseprite project); none of its code is
 * used.
 */

#include "config.h"
#include "lrg-aseprite.h"
#include "lrg-pixel-animation-private.h"
#include "lrg-palette-private.h"
#include "../io/lrg-byte-reader.h"
#include "../io/lrg-byte-writer.h"

#include <gio/gio.h>

G_DEFINE_QUARK (lrg-aseprite-error-quark, lrg_aseprite_error)

#define V LRG_PIXELART_ENUM_VALUE
LRG_PIXELART_DEFINE_ENUM (LrgAsepriteError, lrg_aseprite_error,
	V (LRG_ASEPRITE_ERROR_CORRUPT, "corrupt")
	V (LRG_ASEPRITE_ERROR_LIMIT, "limit"))
#undef V

#define FILE_MAGIC  (0xA5E0)
#define FRAME_MAGIC (0xF1FA)

enum
{
	CHUNK_OLD_PALETTE = 0x0004,
	CHUNK_6BIT_PALETTE = 0x0011,
	CHUNK_LAYER       = 0x2004,
	CHUNK_CEL         = 0x2005,
	CHUNK_PROFILE     = 0x2007,
	CHUNK_TAGS        = 0x2018,
	CHUNK_PALETTE     = 0x2019,
	CHUNK_USER_DATA   = 0x2020,
	CHUNK_SLICE       = 0x2022,
	CHUNK_TILESET     = 0x2023
};

/* RGBA pixels held at once: a gigabyte */
#define MAX_PIXELS (G_GINT64_CONSTANT (268435456))
#define MAX_EDGE   (16384)

/* no deflate stream grows more than this (1032:1) */
#define MAX_RATIO  (1100)

/* the format's blend modes in order */
static const gint blend_modes[] = {
	GRL_IMAGE_BLEND_OVER,
	GRL_IMAGE_BLEND_MULTIPLY,
	LRG_IMAGE_LAYER_BLEND_SCREEN,
	LRG_IMAGE_LAYER_BLEND_OVERLAY,
	LRG_IMAGE_LAYER_BLEND_DARKEN,
	LRG_IMAGE_LAYER_BLEND_LIGHTEN,
	LRG_IMAGE_LAYER_BLEND_COLOR_DODGE,
	LRG_IMAGE_LAYER_BLEND_COLOR_BURN,
	LRG_IMAGE_LAYER_BLEND_HARD_LIGHT,
	LRG_IMAGE_LAYER_BLEND_SOFT_LIGHT,
	LRG_IMAGE_LAYER_BLEND_DIFFERENCE,
	LRG_IMAGE_LAYER_BLEND_EXCLUSION,
	LRG_IMAGE_LAYER_BLEND_HUE,
	LRG_IMAGE_LAYER_BLEND_SATURATION,
	LRG_IMAGE_LAYER_BLEND_COLOR,
	LRG_IMAGE_LAYER_BLEND_LUMINOSITY,
	GRL_IMAGE_BLEND_ADD,
	GRL_IMAGE_BLEND_SUBTRACT,
	LRG_IMAGE_LAYER_BLEND_DIVIDE
};

/* ==========================================================================
 * Reader
 * ========================================================================== */

typedef struct
{
	gint     layer;          /* index in the document, -1: group or skipped */
	gboolean background;
	gint     tileset;        /* id, -1: not a tilemap */
} FileLayer;

typedef struct
{
	guint32  id;
	guint    w;
	guint    h;
	guint32  n;
	gboolean empty_first;    /* tile 0 is the empty one */
	guint8  *pixels;         /* file format, W x H x N */
} FileTileset;

typedef struct
{
	gchar    *path;
	gboolean  visible;
} FileGroup;

typedef struct
{
	LrgPixelAnimation *animation;
	LrgImageDocument  *document;
	LrgPalette        *palette;
	gboolean           new_palette;
	guint              depth;        /* bytes per pixel */
	guint8             transparent;
	gboolean           layer_opacity;
	guint              n_frames;
	guint              speed;        /* of frames without a duration */
	gint               width;
	gint               height;
	GArray            *layers;
	GArray            *groups;       /* open groups, outermost first */
	GPtrArray         *tilesets;
	gint64             budget;       /* pixels left */
	guint              next_tag;     /* tag the next user data belongs to */
	guint              end_tag;      /* and the first it no longer can */
} Reader;

static void
file_group_clear (gpointer data)
{
	g_free (((FileGroup *) data)->path);
}

static void
file_tileset_free (gpointer data)
{
	FileTileset *tileset = data;

	g_free (tileset->pixels);
	g_free (tileset);
}

static gboolean
corrupt (GError      **error,
         const gchar  *what)
{
	/* a byte reader's own error only says that data ran out */
	g_clear_error (error);
	g_set_error (error, LRG_ASEPRITE_ERROR, LRG_ASEPRITE_ERROR_CORRUPT,
	             "damaged Aseprite file: %s", what);
	return FALSE;
}

static gboolean
too_large (GError      **error,
           const gchar  *what)
{
	g_set_error (error, LRG_ASEPRITE_ERROR, LRG_ASEPRITE_ERROR_LIMIT, "%s", what);
	return FALSE;
}

/* Reads fields by a pattern: b, w, d are BYTE, WORD and DWORD into guint32;
 * s and l are the signed SHORT and LONG into gint32; a digit skips that many
 * bytes. */
static gboolean
read_fields (LrgByteReader *r,
             const gchar   *pattern,
             ...)
{
	gboolean ok = TRUE;
	va_list args;

	va_start (args, pattern);
	for (; *pattern != '\0' && ok; pattern++)
	{
		guint8 v8 = 0;
		guint16 v16 = 0;
		gint16 s16 = 0;

		switch (*pattern)
		{
		case 'b':
			ok = lrg_byte_reader_read_u8 (r, &v8, NULL);
			*va_arg (args, guint32 *) = v8;
			break;
		case 'w':
			ok = lrg_byte_reader_read_u16 (r, &v16, NULL);
			*va_arg (args, guint32 *) = v16;
			break;
		case 's':
			ok = lrg_byte_reader_read_i16 (r, &s16, NULL);
			*va_arg (args, gint32 *) = s16;
			break;
		case 'd':
			ok = lrg_byte_reader_read_u32 (r, va_arg (args, guint32 *), NULL);
			break;
		case 'l':
			ok = lrg_byte_reader_read_i32 (r, va_arg (args, gint32 *), NULL);
			break;
		default:
			ok = lrg_byte_reader_skip (r, (gsize) (*pattern - '0'), NULL);
			break;
		}
	}
	va_end (args);
	return ok;
}

static gchar *
read_string (LrgByteReader *r)
{
	const guint8 *d;
	guint32 length = 0;

	if (!read_fields (r, "w", &length))
		return NULL;
	if (length == 0)
		return g_strdup ("");
	d = lrg_byte_reader_read_data (r, length, NULL);
	if (d == NULL)
		return NULL;
	/* a NUL inside would cut the text short for everyone else */
	return g_utf8_make_valid ((const gchar *) d,
	                          (gssize) strnlen ((const gchar *) d, length));
}

/* inflates exactly SIZE bytes, or fails */
static guint8 *
inflate_data (const guint8 *data,
              gsize         length,
              gsize         size)
{
	g_autoptr(GZlibDecompressor) z = NULL;
	g_autofree guint8 *out = NULL;
	gsize in_at = 0;
	gsize out_at = 0;

	if (length == 0 || size == 0 || size / MAX_RATIO > length)
		return NULL;
	z = g_zlib_decompressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB);
	out = g_try_malloc (size);
	if (out == NULL)
		return NULL;
	while (out_at < size)
	{
		gsize read = 0;
		gsize written = 0;
		GConverterResult result;

		result = g_converter_convert (G_CONVERTER (z), data + in_at, length - in_at,
		                              out + out_at, size - out_at, G_CONVERTER_INPUT_AT_END,
		                              &read, &written, NULL);
		if (result == G_CONVERTER_ERROR)
			return NULL;
		in_at += read;
		out_at += written;
		if (result == G_CONVERTER_FINISHED || (read == 0 && written == 0))
			break;
	}
	return out_at == size ? g_steal_pointer (&out) : NULL;
}

static void
convert_pixel (const Reader *self,
               const guint8 *from,
               gboolean      background,
               guint8       *to)
{
	if (self->depth == 4)
		memcpy (to, from, 4);
	else if (self->depth == 2)
	{
		to[0] = to[1] = to[2] = from[0];
		to[3] = from[1];
	}
	else
	{
		GrlColor c = { 0, 0, 0, 0 };

		if (from[0] != self->transparent || background)
		{
			lrg_palette_get_color (self->palette, from[0], &c);
			if (background)
				c.a = 255;
		}
		memcpy (to, &c, 4);
	}
}

/* counts something small but numerous against the memory allowed */
static gboolean
spend (Reader  *self,
       gsize    count,
       GError **error)
{
	self->budget -= (gint64) count + 1;
	return self->budget >= 0 || too_large (error, "the Aseprite file needs too much memory");
}

static gboolean
read_layer (Reader         *self,
            LrgByteReader  *r,
            GError        **error)
{
	g_autofree gchar *name = NULL;
	const gchar *group = NULL;
	FileLayer layer = { -1, FALSE, -1 };
	guint32 flags;
	guint32 type;
	guint32 level;
	guint32 blend;
	guint32 opacity;
	gboolean visible;

	if (!read_fields (r, "www4wb3", &flags, &type, &level, &blend, &opacity)
	    || (name = read_string (r)) == NULL)
		return corrupt (error, "a layer is cut short");
	if (level > self->groups->len)
		return corrupt (error, "a layer lies in a group that does not exist");
	g_array_set_size (self->groups, level);
	visible = (flags & 1) != 0;
	if (level > 0)
	{
		const FileGroup *parent = &g_array_index (self->groups, FileGroup, level - 1);

		visible = visible && parent->visible;
		group = parent->path;
	}
	/* each path holds those of all groups around it, so that deeply nested
	 * groups would add up to far more than the file */
	if (!spend (self, (group != NULL ? strlen (group) : 0) + strlen (name), error))
		return FALSE;
	if (type == 1)
	{
		FileGroup opened;

		/* the separator of group paths */
		g_strdelimit (name, "/", '_');
		opened.visible = visible;
		opened.path = group != NULL ? g_strconcat (group, "/", name, NULL)
		                            : g_steal_pointer (&name);
		g_array_append_val (self->groups, opened);
	}
	else if (type > 2)
		return corrupt (error, "unknown layer type");
	else if ((flags & 64) == 0)
	{
		LrgImageLayer *object;
		guint index;

		if (type == 2)
		{
			guint32 tileset;

			if (!read_fields (r, "d", &tileset) || tileset > G_MAXINT)
				return corrupt (error, "a tilemap layer names no tileset");
			layer.tileset = (gint) tileset;
		}
		/* the document keeps a canvas per layer */
		self->budget -= (gint64) self->width * self->height;
		if (self->budget < 0)
			return too_large (error, "the Aseprite file has too many layers of this size");
		index = lrg_image_document_add_layer (self->document, name);
		layer.layer = (gint) index;
		layer.background = (flags & 8) != 0;
		object = lrg_image_document_get_layer (self->document, index);
		lrg_image_layer_set_visible (object, visible);
		lrg_image_layer_set_locked (object, (flags & 2) == 0);
		if (self->layer_opacity)
			lrg_image_layer_set_opacity (object, (gfloat) opacity / 255.0f);
		if (blend < G_N_ELEMENTS (blend_modes))
			lrg_image_layer_set_blend_mode (object, (GrlImageBlendMode) blend_modes[blend]);
		if (group != NULL)
			g_object_set_data_full (G_OBJECT (object), "lrg-pixel-layer-group",
			                        g_strdup (group), g_free);
	}
	g_array_append_val (self->layers, layer);
	return TRUE;
}

static gboolean
read_old_palette (Reader         *self,
                  LrgByteReader  *r,
                  gboolean        six_bits,
                  GError        **error)
{
	guint32 packets;
	guint32 at = 0;

	if (self->new_palette)
		return TRUE;
	if (!read_fields (r, "w", &packets))
		return corrupt (error, "the palette is cut short");
	for (; packets > 0; packets--)
	{
		guint32 skip;
		guint32 count;

		if (!read_fields (r, "bb", &skip, &count))
			return corrupt (error, "the palette is cut short");
		at += skip;
		for (count = count == 0 ? 256 : count; count > 0; count--, at++)
		{
			const guint8 *d = lrg_byte_reader_read_data (r, 3, NULL);
			GrlColor c = { 0, 0, 0, 255 };

			if (d == NULL || at > 255)
				return corrupt (error, "the palette is cut short");
			while (lrg_palette_get_n_colors (self->palette) <= at)
				lrg_palette_add_color (self->palette, &c, NULL);
			memcpy (&c.r, d, 3);
			if (six_bits)
			{
				c.r = (guint8) (MIN (c.r, 63) * 255 / 63);
				c.g = (guint8) (MIN (c.g, 63) * 255 / 63);
				c.b = (guint8) (MIN (c.b, 63) * 255 / 63);
			}
			lrg_palette_set_color (self->palette, at, &c);
		}
	}
	return TRUE;
}

static gboolean
read_palette (Reader         *self,
              LrgByteReader  *r,
              GError        **error)
{
	guint32 size;
	guint32 first;
	guint32 last;
	guint32 i;

	if (!read_fields (r, "ddd8", &size, &first, &last) || first > last
	    || last >= LRG_PALETTE_MAX_COLORS || size > LRG_PALETTE_MAX_COLORS)
		return corrupt (error, "bad palette size");
	/* every entry takes at least six bytes */
	if ((gsize) (last - first + 1) * 6 > lrg_byte_reader_get_remaining (r))
		return corrupt (error, "the palette is cut short");
	/* a tiny chunk may ask for all entries, and the next drop them again */
	if (!spend (self, (gsize) last + 1, error))
		return FALSE;
	self->new_palette = TRUE;
	while (lrg_palette_get_n_colors (self->palette) > MAX (size, last + 1))
		lrg_palette_remove_color (self->palette, lrg_palette_get_n_colors (self->palette) - 1);
	for (i = first; i <= last; i++)
	{
		g_autofree gchar *name = NULL;
		GrlColor c = { 0, 0, 0, 255 };
		const guint8 *d;
		guint32 flags;

		if (!read_fields (r, "w", &flags) || (d = lrg_byte_reader_read_data (r, 4, NULL)) == NULL
		    || ((flags & 1) != 0 && (name = read_string (r)) == NULL))
			return corrupt (error, "the palette is cut short");
		while (lrg_palette_get_n_colors (self->palette) <= i)
			lrg_palette_add_color (self->palette, &c, NULL);
		memcpy (&c, d, 4);
		lrg_palette_set_color (self->palette, i, &c);
		lrg_palette_set_color_name (self->palette, i, name);
	}
	return TRUE;
}

static gboolean
read_tileset (Reader         *self,
              LrgByteReader  *r,
              GError        **error)
{
	g_autofree gchar *name = NULL;
	FileTileset *tileset;
	const guint8 *d;
	guint32 id;
	guint32 flags;
	guint32 n;
	guint32 w;
	guint32 h;
	guint32 length;

	if (!read_fields (r, "dddww286", &id, &flags, &n, &w, &h)
	    || (name = read_string (r)) == NULL
	    || ((flags & 1) != 0 && !read_fields (r, "8")))
		return corrupt (error, "a tileset is cut short");
	if ((flags & 2) == 0)
		return TRUE;                    /* tiles in another file */
	if (w == 0 || h == 0 || n == 0 || w > MAX_EDGE || h > MAX_EDGE
	    || !read_fields (r, "d", &length)
	    || (d = lrg_byte_reader_read_data (r, length, NULL)) == NULL)
		return corrupt (error, "a tileset is cut short");
	if ((gint64) n > self->budget / ((gint64) w * h))
		return too_large (error, "the Aseprite file's tileset is too large");
	self->budget -= (gint64) w * h * n;
	tileset = g_new0 (FileTileset, 1);
	g_ptr_array_add (self->tilesets, tileset);
	tileset->id = id;
	tileset->w = w;
	tileset->h = h;
	tileset->n = n;
	tileset->empty_first = (flags & 4) != 0;
	tileset->pixels = inflate_data (d, length, (gsize) w * h * n * self->depth);
	if (tileset->pixels == NULL)
		return corrupt (error, "a tileset's pixels are damaged");
	return TRUE;
}

static guint8 *
draw_tilemap (Reader         *self,
              LrgByteReader  *r,
              const FileLayer *layer,
              gint           *w,
              gint           *h,
              GError        **error)
{
	const FileTileset *tileset = NULL;
	g_autofree guint8 *cells = NULL;
	guint8 *out;
	guint32 columns;
	guint32 rows;
	guint32 bits;
	guint32 mask_id;
	guint32 mask_x;
	guint32 mask_y;
	guint32 mask_d;
	gsize length;
	guint32 cx;
	guint32 cy;
	guint i;

	if (!read_fields (r, "wwwdddd91", &columns, &rows, &bits, &mask_id, &mask_x, &mask_y, &mask_d)
	    || columns == 0 || rows == 0 || bits != 32)
	{
		corrupt (error, "bad tilemap");
		return NULL;
	}
	for (i = 0; i < self->tilesets->len; i++)
	{
		const FileTileset *t = g_ptr_array_index (self->tilesets, i);

		if (layer->tileset >= 0 && t->id == (guint32) layer->tileset)
			tileset = t;
	}
	if (tileset == NULL)
	{
		/* external tiles: an empty cel */
		*w = *h = 1;
		return g_malloc0 (4);
	}
	length = lrg_byte_reader_get_remaining (r);
	if (columns > (guint32) MAX_EDGE * 2 / tileset->w || rows > (guint32) MAX_EDGE * 2 / tileset->h
	    || (gint64) columns * tileset->w * rows * tileset->h > self->budget)
	{
		too_large (error, "the Aseprite file's tilemap is too large");
		return NULL;
	}
	self->budget -= (gint64) columns * tileset->w * rows * tileset->h;
	cells = inflate_data (lrg_byte_reader_peek_data (r, length, NULL), length,
	                      (gsize) columns * rows * 4);
	if (cells == NULL)
	{
		corrupt (error, "a tilemap's cells are damaged");
		return NULL;
	}
	*w = (gint) (columns * tileset->w);
	*h = (gint) (rows * tileset->h);
	out = g_malloc0 ((gsize) *w * *h * 4);
	for (cy = 0; cy < rows; cy++)
		for (cx = 0; cx < columns; cx++)
		{
			const guint8 *c = cells + ((gsize) cy * columns + cx) * 4;
			guint32 v = (guint32) c[0] | ((guint32) c[1] << 8) | ((guint32) c[2] << 16)
			            | ((guint32) c[3] << 24);
			guint32 tile = v & mask_id;
			guint x;
			guint y;

			/* the oldest tilemaps use 0xffffffff for no tile */
			if ((tile == 0 && tileset->empty_first) || tile >= tileset->n)
				continue;
			for (y = 0; y < tileset->h; y++)
				for (x = 0; x < tileset->w; x++)
				{
					guint tx = x;
					guint ty = y;

					if ((v & mask_x) != 0)
						tx = tileset->w - 1 - tx;
					if ((v & mask_y) != 0)
						ty = tileset->h - 1 - ty;
					if ((v & mask_d) != 0)
					{
						guint swap = tx;

						/* only square tiles can turn */
						tx = MIN (ty, tileset->w - 1);
						ty = MIN (swap, tileset->h - 1);
					}
					convert_pixel (self,
					               tileset->pixels + (((gsize) tile * tileset->h + ty) * tileset->w
					                                  + tx) * self->depth, FALSE,
					               out + (((gsize) cy * tileset->h + y) * (gsize) *w
					                      + cx * tileset->w + x) * 4);
				}
		}
	return out;
}

static gboolean
read_cel (Reader         *self,
          LrgByteReader  *r,
          guint           frame,
          GError        **error)
{
	g_autofree guint8 *rgba = NULL;
	const FileLayer *layer;
	guint32 index;
	gint32 x;
	gint32 y;
	guint32 opacity;
	guint32 type;
	gint32 z;
	gint w = 0;
	gint h = 0;

	if (!read_fields (r, "wssbws5", &index, &x, &y, &opacity, &type, &z))
		return corrupt (error, "a cel is cut short");
	if (index >= self->layers->len)
		return corrupt (error, "a cel belongs to no layer");
	layer = &g_array_index (self->layers, FileLayer, index);
	if (layer->layer < 0)
		return TRUE;
	if (type == 1)
	{
		guint32 source;

		if (!read_fields (r, "w", &source) || source >= frame)
			return corrupt (error, "a cel is linked to a later frame");
		_lrg_pixel_animation_share_cel (self->animation, (guint) layer->layer, frame, source);
		return TRUE;
	}
	if (type == 3)
	{
		rgba = draw_tilemap (self, r, layer, &w, &h, error);
		if (rgba == NULL)
			return FALSE;
	}
	else if (type == 0 || type == 2)
	{
		g_autofree guint8 *inflated = NULL;
		const guint8 *px;
		guint32 cw;
		guint32 ch;
		gsize size;
		gsize i;

		if (!read_fields (r, "ww", &cw, &ch))
			return corrupt (error, "a cel is cut short");
		if (cw == 0 || ch == 0)
			return TRUE;
		if ((gint64) cw * ch > self->budget)
			return too_large (error, "the Aseprite file holds too many pixels");
		self->budget -= (gint64) cw * ch;
		size = (gsize) cw * ch * self->depth;
		if (type == 0)
			px = lrg_byte_reader_read_data (r, size, NULL);
		else
		{
			gsize length = lrg_byte_reader_get_remaining (r);

			px = inflated = inflate_data (lrg_byte_reader_peek_data (r, length, NULL),
			                              length, size);
		}
		if (px == NULL)
			return corrupt (error, "a cel's pixels are damaged");
		w = (gint) cw;
		h = (gint) ch;
		rgba = g_malloc ((gsize) w * h * 4);
		for (i = 0; i < (gsize) w * h; i++)
			convert_pixel (self, px + i * self->depth, layer->background, rgba + i * 4);
	}
	else
		return corrupt (error, "unknown cel type");

	_lrg_pixel_animation_store_cel (self->animation, (guint) layer->layer, frame, rgba, w, h, x, y,
	                                (gfloat) opacity / 255.0f, z);
	return TRUE;
}

static gboolean
read_tags (Reader         *self,
           LrgByteReader  *r,
           GError        **error)
{
	guint32 n;
	guint32 i;

	if (!read_fields (r, "w8", &n))
		return corrupt (error, "the tags are cut short");
	/* a file can have several of these chunks: the tags add up */
	self->next_tag = self->end_tag = lrg_pixel_animation_get_n_tags (self->animation);
	for (i = 0; i < n; i++)
	{
		g_autofree gchar *name = NULL;
		guint32 first;
		guint32 last;
		guint32 direction;
		guint32 repeat;
		guint32 rgb[3];
		GrlColor color;
		gint tag;

		if (!read_fields (r, "wwbw6bbb1", &first, &last, &direction, &repeat,
		                  &rgb[0], &rgb[1], &rgb[2])
		    || (name = read_string (r)) == NULL)
			return corrupt (error, "the tags are cut short");
		tag = first <= last && last < self->n_frames
		      ? lrg_pixel_animation_add_tag (self->animation, name, first, last,
		                                     (LrgPixelTagDirection) MIN (direction, 3), repeat)
		      : -1;
		if (tag < 0)
			return corrupt (error, "a tag lies outside the frames");
		color.r = (guint8) rgb[0];
		color.g = (guint8) rgb[1];
		color.b = (guint8) rgb[2];
		color.a = 255;
		lrg_pixel_animation_set_tag_color (self->animation, (guint) tag, &color);
		self->end_tag++;
	}
	return TRUE;
}

/* since Aseprite 1.3 tag colours are in the user data after the tags */
static gboolean
read_user_data (Reader         *self,
                LrgByteReader  *r,
                GError        **error)
{
	g_autofree gchar *text = NULL;
	guint32 flags;
	const guint8 *d;

	if (self->next_tag >= self->end_tag)
		return TRUE;
	if (!read_fields (r, "d", &flags) || ((flags & 1) != 0 && (text = read_string (r)) == NULL))
		return corrupt (error, "user data is cut short");
	if ((flags & 2) != 0)
	{
		GrlColor color;

		d = lrg_byte_reader_read_data (r, 4, NULL);
		if (d == NULL)
			return corrupt (error, "user data is cut short");
		memcpy (&color, d, 4);
		lrg_pixel_animation_set_tag_color (self->animation, self->next_tag, &color);
	}
	self->next_tag++;
	return TRUE;
}

static gboolean
read_slice (Reader         *self,
            LrgByteReader  *r,
            GError        **error)
{
	g_autofree gchar *name = NULL;
	guint32 n;
	guint32 flags;
	gint slice = -1;
	guint32 i;

	if (!read_fields (r, "dd4", &n, &flags) || (name = read_string (r)) == NULL)
		return corrupt (error, "a slice is cut short");
	for (i = 0; i < n; i++)
	{
		LrgPixelSliceKey key;
		guint32 frame;
		guint32 w;
		guint32 h;
		guint32 cw = 0;
		guint32 ch = 0;

		memset (&key, 0, sizeof key);
		if (!read_fields (r, "dlldd", &frame, &key.x, &key.y, &w, &h)
		    || ((flags & 1) != 0
		        && !read_fields (r, "lldd", &key.center_x, &key.center_y, &cw, &ch))
		    || ((flags & 2) != 0 && !read_fields (r, "ll", &key.pivot_x, &key.pivot_y)))
			return corrupt (error, "a slice is cut short");
		if (w > LRG_PIXEL_MAX_POSITION || h > LRG_PIXEL_MAX_POSITION
		    || cw > LRG_PIXEL_MAX_POSITION || ch > LRG_PIXEL_MAX_POSITION
		    || ABS ((gint64) key.x) > LRG_PIXEL_MAX_POSITION
		    || ABS ((gint64) key.y) > LRG_PIXEL_MAX_POSITION)
			return corrupt (error, "a slice has an impossible size");
		if (frame >= self->n_frames)
			continue;
		key.frame = frame;
		key.width = (gint) w;
		key.height = (gint) h;
		key.has_center = (flags & 1) != 0;
		key.center_width = (gint) cw;
		key.center_height = (gint) ch;
		key.has_pivot = (flags & 2) != 0;
		if (slice < 0)
		{
			LrgPixelSliceKey none;

			memset (&none, 0, sizeof none);
			/* before its first key the slice does not exist */
			slice = lrg_pixel_animation_add_slice (self->animation, name,
			                                       frame == 0 ? &key : &none);
			if (frame == 0)
				continue;
		}
		lrg_pixel_animation_set_slice_key (self->animation, (guint) slice, &key);
	}
	return TRUE;
}

static gboolean
read_frames (Reader         *self,
             LrgByteReader  *file,
             GError        **error)
{
	guint i;

	/* a header each: a small file cannot claim many frames */
	if ((gsize) self->n_frames * 16 > lrg_byte_reader_get_remaining (file))
		return corrupt (error, "it ends before the last frame");
	_lrg_pixel_animation_append_frames (self->animation, self->n_frames - 1);
	for (i = 0; i < self->n_frames; i++)
	{
		g_autoptr(LrgByteReader) r = NULL;
		guint32 size;
		guint32 magic;
		guint32 n_old;
		guint32 duration;
		guint32 n;

		if (!read_fields (file, "dwww2d", &size, &magic, &n_old, &duration, &n)
		    || magic != FRAME_MAGIC || size < 16)
			return corrupt (error, "a frame has no header");
		r = lrg_byte_reader_read_sub_reader (file, size - 16, NULL);
		if (r == NULL)
			return corrupt (error, "a frame is cut short");
		lrg_pixel_animation_set_frame_duration (self->animation, i,
		                                        duration > 0 ? duration : MAX (self->speed, 1));
		for (n = n != 0 ? n : n_old; n > 0; n--)
		{
			g_autoptr(LrgByteReader) chunk = NULL;
			guint32 length;
			guint32 type;
			gboolean ok = TRUE;

			if (!read_fields (r, "dw", &length, &type) || length < 6
			    || (chunk = lrg_byte_reader_read_sub_reader (r, length - 6, NULL)) == NULL)
				return corrupt (error, "a chunk is cut short");
			if (type != CHUNK_USER_DATA && type != CHUNK_TAGS)
				self->next_tag = self->end_tag;
			if (type == CHUNK_LAYER)
				ok = read_layer (self, chunk, error);
			else if (type == CHUNK_CEL)
				ok = read_cel (self, chunk, i, error);
			else if (type == CHUNK_OLD_PALETTE || type == CHUNK_6BIT_PALETTE)
				ok = read_old_palette (self, chunk, type == CHUNK_6BIT_PALETTE, error);
			else if (type == CHUNK_PALETTE)
				ok = read_palette (self, chunk, error);
			else if (type == CHUNK_TAGS)
				ok = read_tags (self, chunk, error);
			else if (type == CHUNK_USER_DATA)
				ok = read_user_data (self, chunk, error);
			else if (type == CHUNK_SLICE)
				ok = read_slice (self, chunk, error);
			else if (type == CHUNK_TILESET)
				ok = read_tileset (self, chunk, error);
			if (!ok)
				return FALSE;
		}
	}
	return TRUE;
}

LrgPixelAnimation *
lrg_pixel_animation_new_from_aseprite (GBytes  *bytes,
                                       GError **error)
{
	g_autoptr(LrgByteReader) r = NULL;
	g_autoptr(LrgImageDocument) document = NULL;
	g_autoptr(LrgPixelAnimation) animation = NULL;
	g_autoptr(LrgPalette) palette = NULL;
	Reader self;
	gboolean ok;
	guint32 size;
	guint32 magic;
	guint32 w;
	guint32 h;
	guint32 depth;
	guint32 flags;
	guint32 speed;
	guint32 transparent;
	guint i;

	g_return_val_if_fail (bytes != NULL, NULL);

	memset (&self, 0, sizeof self);
	r = lrg_byte_reader_new (bytes, LRG_BYTE_ORDER_LITTLE_ENDIAN);
	if (!read_fields (r, "dwwwwwdw8b", &size, &magic, &self.n_frames, &w, &h, &depth, &flags,
	                  &speed, &transparent)
	    || magic != FILE_MAGIC || !lrg_byte_reader_seek (r, 128, NULL))
	{
		corrupt (error, "no Aseprite header");
		return NULL;
	}
	if (w == 0 || h == 0 || self.n_frames == 0 || (depth != 8 && depth != 16 && depth != 32))
	{
		corrupt (error, "impossible size or colour depth");
		return NULL;
	}
	if (w > MAX_EDGE || h > MAX_EDGE || (gint64) w * h > MAX_PIXELS / 4)
	{
		too_large (error, "the Aseprite file's canvas is too large");
		return NULL;
	}
	document = lrg_image_document_new ((gint) w, (gint) h);
	animation = lrg_pixel_animation_new (document);
	palette = lrg_palette_new (NULL);
	self.animation = animation;
	self.document = document;
	self.palette = palette;
	self.depth = depth / 8;
	self.transparent = (guint8) transparent;
	self.speed = speed;
	self.layer_opacity = (flags & 1) != 0;
	self.width = (gint) w;
	self.height = (gint) h;
	self.budget = MAX_PIXELS;
	self.layers = g_array_new (FALSE, FALSE, sizeof (FileLayer));
	self.groups = g_array_new (FALSE, FALSE, sizeof (FileGroup));
	g_array_set_clear_func (self.groups, file_group_clear);
	self.tilesets = g_ptr_array_new_with_free_func (file_tileset_free);

	ok = read_frames (&self, r, error);
	if (ok && self.depth == 1)
	{
		lrg_pixel_animation_set_color_mode (animation, LRG_PIXEL_COLOR_MODE_INDEXED);
		if (self.transparent < lrg_palette_get_n_colors (palette))
			lrg_palette_set_transparent_index (palette, self.transparent);
	}
	else if (ok && self.depth == 2)
		lrg_pixel_animation_set_color_mode (animation, LRG_PIXEL_COLOR_MODE_GREYSCALE);
	if (ok && lrg_palette_get_n_colors (palette) > 0)
		lrg_pixel_animation_set_palette (animation, palette);
	/* the first layer only stood in until the file's own arrived */
	if (ok && lrg_image_document_get_n_layers (document) > 1)
	{
		lrg_image_document_remove_layer (document, 0);
		for (i = 0; i < self.layers->len; i++)
		{
			const FileLayer *layer = &g_array_index (self.layers, FileLayer, i);

			if (layer->layer == 1 && layer->background)
				_lrg_pixel_animation_set_background (animation, 0);
		}
		lrg_image_document_set_active_index (document, 0);
	}
	/* Aseprite shows a multiply layer where nothing lies below it */
	lrg_image_document_set_blend_over_clear (document, TRUE);
	if (ok)
		_lrg_pixel_animation_show (animation);
	g_array_unref (self.layers);
	g_array_unref (self.groups);
	g_ptr_array_unref (self.tilesets);
	return ok ? g_steal_pointer (&animation) : NULL;
}

LrgPixelAnimation *
lrg_pixel_animation_new_from_aseprite_file (const gchar  *path,
                                            GError      **error)
{
	g_autoptr(GBytes) bytes = NULL;
	LrgPixelAnimation *self;
	gchar *data = NULL;
	gsize size = 0;

	g_return_val_if_fail (path != NULL, NULL);

	if (!g_file_get_contents (path, &data, &size, error))
		return NULL;
	bytes = g_bytes_new_take (data, size);
	self = lrg_pixel_animation_new_from_aseprite (bytes, error);
	if (self == NULL)
		g_prefix_error (error, "%s: ", path);
	return self;
}

/* ==========================================================================
 * Writer
 * ========================================================================== */

typedef struct
{
	LrgPixelAnimation *animation;
	LrgImageDocument  *document;
	LrgByteWriter     *w;
	LrgPalette        *palette;       /* of an indexed file, or the kept one */
	LrgPixelColorMode  mode;
	gint               transparent;
	gsize              chunk;         /* where the open chunk starts */
	guint              n_chunks;
} Writer;

static void
chunk_begin (Writer *self,
             guint   type)
{
	self->chunk = lrg_byte_writer_get_size (self->w);
	lrg_byte_writer_write_u32 (self->w, 0);
	lrg_byte_writer_write_u16 (self->w, (guint16) type);
	self->n_chunks++;
}

static void
chunk_end (Writer *self)
{
	lrg_byte_writer_patch_u32 (self->w, self->chunk,
	                           (guint32) (lrg_byte_writer_get_size (self->w) - self->chunk), NULL);
}

static void
write_string (LrgByteWriter *w,
              const gchar   *text)
{
	gsize length = text != NULL ? strlen (text) : 0;

	if (length > G_MAXUINT16)
	{
		/* cut between characters */
		const gchar *end = g_utf8_find_prev_char (text, text + G_MAXUINT16);

		length = end != NULL ? (gsize) (end - text) : 0;
	}
	lrg_byte_writer_write_u16 (w, (guint16) length);
	lrg_byte_writer_write_data (w, (const guint8 *) text, length);
}

static gboolean
deflate_data (LrgByteWriter *w,
              const guint8  *data,
              gsize          size)
{
	g_autoptr(GZlibCompressor) z = g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB, -1);
	guint8 buffer[16384];
	gsize at = 0;

	while (TRUE)
	{
		gsize read = 0;
		gsize written = 0;
		GConverterResult result;

		result = g_converter_convert (G_CONVERTER (z), data + at, size - at, buffer, sizeof buffer,
		                              G_CONVERTER_INPUT_AT_END, &read, &written, NULL);
		if (result == G_CONVERTER_ERROR)
			return FALSE;
		lrg_byte_writer_write_data (w, buffer, written);
		at += read;
		if (result == G_CONVERTER_FINISHED)
			return TRUE;
	}
}

/* the palette an indexed file needs */
static LrgPalette *
indexed_palette (LrgPixelAnimation  *animation,
                 GError            **error)
{
	LrgPalette *kept = lrg_pixel_animation_get_palette (animation);
	g_autoptr(LrgPalette) palette = NULL;
	g_autoptr(GPtrArray) images = NULL;
	g_autoptr(GHashTable) seen = NULL;
	GrlColor clear = { 0, 0, 0, 0 };
	guint n_layers = lrg_image_document_get_n_layers (lrg_pixel_animation_get_document (animation));
	guint i;
	guint k;

	if (kept != NULL)
	{
		gint transparent = lrg_palette_get_transparent_index (kept);

		palette = lrg_palette_copy (kept);
		if (transparent < 0 || transparent >= (gint) lrg_palette_get_n_colors (palette))
			lrg_palette_set_transparent_index (palette, lrg_palette_add_color (palette, &clear, NULL));
		if (lrg_palette_get_n_colors (palette) > 256)
		{
			too_large (error, "an indexed Aseprite file holds 256 colours, one of them transparent");
			return NULL;
		}
		return g_steal_pointer (&palette);
	}
	images = g_ptr_array_new_with_free_func (g_object_unref);
	seen = g_hash_table_new (NULL, NULL);
	for (i = 0; i < lrg_pixel_animation_get_n_frames (animation); i++)
		for (k = 0; k < n_layers; k++)
		{
			const LrgPixelCel *cel = _lrg_pixel_animation_peek_cel (animation, k, i);

			if (cel != NULL && cel->pixels != NULL && g_hash_table_add (seen, (gpointer) cel))
				g_ptr_array_add (images,
				                 grl_image_new_from_pixels (cel->w, cel->h,
				                                            GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
				                                            cel->pixels));
		}
	{
		g_autoptr(LrgPalette) found = lrg_palette_new_from_images ((GrlImage **) images->pdata,
		                                                           images->len, 255,
		                                                           LRG_PALETTE_EXTRACTION_KMEANS);

		palette = lrg_palette_new (NULL);
		lrg_palette_add_color (palette, &clear, NULL);
		for (i = 0; i < lrg_palette_get_n_colors (found); i++)
		{
			GrlColor c;

			lrg_palette_get_color (found, i, &c);
			lrg_palette_add_color (palette, &c, NULL);
		}
		lrg_palette_set_transparent_index (palette, 0);
	}
	return g_steal_pointer (&palette);
}

static void
write_palette (Writer *self)
{
	guint n = lrg_palette_get_n_colors (self->palette);
	guint i;

	chunk_begin (self, CHUNK_PALETTE);
	lrg_byte_writer_write_u32 (self->w, n);
	lrg_byte_writer_write_u32 (self->w, 0);
	lrg_byte_writer_write_u32 (self->w, n - 1);
	lrg_byte_writer_write_zeros (self->w, 8);
	for (i = 0; i < n; i++)
	{
		const LrgPaletteEntry *e = _lrg_palette_get_entry (self->palette, i);

		lrg_byte_writer_write_u16 (self->w, e->name != NULL ? 1 : 0);
		lrg_byte_writer_write_data (self->w, &e->color.r, 4);
		if (e->name != NULL)
			write_string (self->w, e->name);
	}
	chunk_end (self);
}

static void
write_layer_chunk (Writer      *self,
                   guint        flags,
                   guint        type,
                   guint        level,
                   guint        blend,
                   guint        opacity,
                   const gchar *name)
{
	chunk_begin (self, CHUNK_LAYER);
	lrg_byte_writer_write_u16 (self->w, (guint16) flags);
	lrg_byte_writer_write_u16 (self->w, (guint16) type);
	lrg_byte_writer_write_u16 (self->w, (guint16) level);
	lrg_byte_writer_write_zeros (self->w, 4);
	lrg_byte_writer_write_u16 (self->w, (guint16) blend);
	lrg_byte_writer_write_u8 (self->w, (guint8) opacity);
	lrg_byte_writer_write_zeros (self->w, 3);
	write_string (self->w, name);
	chunk_end (self);
}

/* Aseprite's background layer: opaque, whole canvas, plain, at the bottom */
static gboolean
is_background (Writer *self)
{
	LrgImageLayer *layer = lrg_image_document_get_layer (self->document, 0);
	guint i;

	if (!_lrg_pixel_animation_get_background (self->animation, 0)
	    || lrg_pixel_animation_get_layer_group (self->animation, 0) != NULL
	    || lrg_image_layer_get_opacity (layer) < 1.0f
	    || lrg_image_layer_get_blend_mode (layer) != GRL_IMAGE_BLEND_OVER)
		return FALSE;
	for (i = 0; i < lrg_pixel_animation_get_n_frames (self->animation); i++)
	{
		const LrgPixelCel *cel = _lrg_pixel_animation_peek_cel (self->animation, 0, i);
		gsize k;

		if (cel == NULL || cel->pixels == NULL || cel->x != 0 || cel->y != 0 || cel->opacity < 1.0f
		    || cel->w != lrg_image_document_get_width (self->document)
		    || cel->h != lrg_image_document_get_height (self->document))
			return FALSE;
		for (k = 0; k < (gsize) cel->w * cel->h; k++)
			if (cel->pixels[k * 4 + 3] != 255)
				return FALSE;
	}
	return TRUE;
}

/* writes the layers with the groups between them; fills INDEX with each
 * layer's number in the file */
static void
write_layers (Writer   *self,
              guint    *index,
              gboolean  background)
{
	g_auto(GStrv) open = g_new0 (gchar *, 1);
	guint n = 0;
	guint i;

	for (i = 0; i < lrg_image_document_get_n_layers (self->document); i++)
	{
		LrgImageLayer *layer = lrg_image_document_get_layer (self->document, i);
		const gchar *group = lrg_pixel_animation_get_layer_group (self->animation, i);
		g_auto(GStrv) path = g_strsplit (group != NULL ? group : "", "/", -1);
		guint mode = (guint) lrg_image_layer_get_blend_mode (layer);
		guint blend = 0;
		guint same = 0;
		guint flags;
		guint k;

		while (path[same] != NULL && open[same] != NULL && g_str_equal (path[same], open[same]))
			same++;
		for (k = same; path[k] != NULL; k++)
		{
			write_layer_chunk (self, 1 | 2, 1, k, 0, 255, path[k]);
			n++;
		}
		for (k = 0; k < G_N_ELEMENTS (blend_modes); k++)
			if (blend_modes[k] == (gint) mode)
				blend = k;
		flags = (lrg_image_layer_get_visible (layer) ? 1u : 0u)
		        | (lrg_image_layer_get_locked (layer) ? 0u : 2u);
		if (background && i == 0)
			flags |= 4 | 8;
		index[i] = n++;
		write_layer_chunk (self, flags, 0, g_strv_length (path), blend,
		                   (guint) (lrg_image_layer_get_opacity (layer) * 255.0f + 0.5f),
		                   lrg_image_layer_get_name (layer));
		g_strfreev (open);
		open = g_strdupv (path);
	}
}

static void
write_tags (Writer *self)
{
	guint n = MIN (lrg_pixel_animation_get_n_tags (self->animation), 65535);
	guint i;

	if (n == 0)
		return;
	chunk_begin (self, CHUNK_TAGS);
	lrg_byte_writer_write_u16 (self->w, (guint16) n);
	lrg_byte_writer_write_zeros (self->w, 8);
	for (i = 0; i < n; i++)
	{
		LrgPixelTagDirection direction;
		GrlColor color;
		const gchar *name;
		guint first;
		guint last;
		guint repeat;

		name = lrg_pixel_animation_get_tag (self->animation, i, &first, &last, &direction, &repeat);
		lrg_pixel_animation_get_tag_color (self->animation, i, &color);
		lrg_byte_writer_write_u16 (self->w, (guint16) first);
		lrg_byte_writer_write_u16 (self->w, (guint16) last);
		lrg_byte_writer_write_u8 (self->w, (guint8) direction);
		lrg_byte_writer_write_u16 (self->w, (guint16) repeat);
		lrg_byte_writer_write_zeros (self->w, 6);
		lrg_byte_writer_write_data (self->w, &color.r, 3);
		lrg_byte_writer_write_u8 (self->w, 0);
		write_string (self->w, name);
	}
	chunk_end (self);
	for (i = 0; i < n; i++)
	{
		GrlColor color;

		lrg_pixel_animation_get_tag_color (self->animation, i, &color);
		chunk_begin (self, CHUNK_USER_DATA);
		lrg_byte_writer_write_u32 (self->w, 2);
		lrg_byte_writer_write_data (self->w, &color.r, 4);
		chunk_end (self);
	}
}

static void
write_slices (Writer *self)
{
	guint i;

	for (i = 0; i < lrg_pixel_animation_get_n_slices (self->animation); i++)
	{
		guint n;
		const LrgPixelSliceKey *keys =
			_lrg_pixel_animation_peek_slice_keys (self->animation, i, &n);
		guint flags = 0;
		guint skip = 0;
		guint k;

		/* an empty first key only says that the slice starts later */
		if (n > 1 && keys[0].width == 0 && keys[0].height == 0)
			skip = 1;
		for (k = skip; k < n; k++)
			flags |= (keys[k].has_center ? 1u : 0u) | (keys[k].has_pivot ? 2u : 0u);
		chunk_begin (self, CHUNK_SLICE);
		lrg_byte_writer_write_u32 (self->w, n - skip);
		lrg_byte_writer_write_u32 (self->w, flags);
		lrg_byte_writer_write_u32 (self->w, 0);
		write_string (self->w, lrg_pixel_animation_get_slice_name (self->animation, i));
		for (k = skip; k < n; k++)
		{
			const LrgPixelSliceKey *key = &keys[k];

			lrg_byte_writer_write_u32 (self->w, key->frame);
			lrg_byte_writer_write_i32 (self->w, key->x);
			lrg_byte_writer_write_i32 (self->w, key->y);
			lrg_byte_writer_write_u32 (self->w, (guint32) MAX (key->width, 0));
			lrg_byte_writer_write_u32 (self->w, (guint32) MAX (key->height, 0));
			if ((flags & 1) != 0)
			{
				lrg_byte_writer_write_i32 (self->w, key->center_x);
				lrg_byte_writer_write_i32 (self->w, key->center_y);
				lrg_byte_writer_write_u32 (self->w, (guint32) MAX (key->center_width, 0));
				lrg_byte_writer_write_u32 (self->w, (guint32) MAX (key->center_height, 0));
			}
			if ((flags & 2) != 0)
			{
				lrg_byte_writer_write_i32 (self->w, key->pivot_x);
				lrg_byte_writer_write_i32 (self->w, key->pivot_y);
			}
		}
		chunk_end (self);
	}
}

static gboolean
write_cel (Writer            *self,
           const LrgPixelCel *cel,
           guint              file_layer,
           gint               link,
           gboolean           background,
           GError           **error)
{
	LrgByteWriter *w = self->w;
	g_autofree guint8 *px = NULL;
	gsize n = (gsize) cel->w * cel->h;
	gsize size = n * 4;
	gsize i;

	if (cel->x < G_MININT16 || cel->x > G_MAXINT16 || cel->y < G_MININT16 || cel->y > G_MAXINT16
	    || cel->w > G_MAXUINT16 || cel->h > G_MAXUINT16)
		return too_large (error, "a cel lies too far outside for an Aseprite file");
	chunk_begin (self, CHUNK_CEL);
	lrg_byte_writer_write_u16 (w, (guint16) file_layer);
	lrg_byte_writer_write_u16 (w, (guint16) cel->x);
	lrg_byte_writer_write_u16 (w, (guint16) cel->y);
	lrg_byte_writer_write_u8 (w, (guint8) (cel->opacity * 255.0f + 0.5f));
	lrg_byte_writer_write_u16 (w, link >= 0 ? 1 : 2);
	lrg_byte_writer_write_u16 (w, (guint16) cel->z_index);
	lrg_byte_writer_write_zeros (w, 5);
	if (link >= 0)
	{
		lrg_byte_writer_write_u16 (w, (guint16) link);
		chunk_end (self);
		return TRUE;
	}
	lrg_byte_writer_write_u16 (w, (guint16) cel->w);
	lrg_byte_writer_write_u16 (w, (guint16) cel->h);
	if (self->mode == LRG_PIXEL_COLOR_MODE_GREYSCALE)
	{
		size = n * 2;
		px = g_malloc (size);
		for (i = 0; i < n; i++)
		{
			const guint8 *p = cel->pixels + i * 4;

			/* Rec. 709 luma; exact for grey */
			px[i * 2] = (guint8) ((p[0] * 2126u + p[1] * 7152u + p[2] * 722u + 5000u) / 10000u);
			px[i * 2 + 1] = p[3];
		}
	}
	else if (self->mode == LRG_PIXEL_COLOR_MODE_INDEXED)
	{
		size = n;
		px = g_malloc (size);
		for (i = 0; i < n; i++)
		{
			GrlColor c;
			gint index;

			memcpy (&c, cel->pixels + i * 4, 4);
			if (c.a < 128)
			{
				px[i] = (guint8) self->transparent;
				continue;
			}
			c.a = 255;
			/* equal colours first: a background may use the transparent entry */
			index = lrg_palette_find_color (self->palette, &c);
			if (index < 0 || (index == self->transparent && !background))
				index = lrg_palette_find_nearest (self->palette, &c);
			px[i] = (guint8) (index >= 0 ? index : self->transparent);
		}
	}
	if (!deflate_data (w, px != NULL ? px : cel->pixels, size))
		return too_large (error, "a cel could not be compressed");
	chunk_end (self);
	return TRUE;
}

GBytes *
lrg_pixel_animation_to_aseprite (LrgPixelAnimation  *self,
                                 GError            **error)
{
	g_autoptr(LrgByteWriter) w = lrg_byte_writer_new (LRG_BYTE_ORDER_LITTLE_ENDIAN);
	g_autoptr(LrgPalette) palette = NULL;
	g_autoptr(GHashTable) written = NULL;
	g_autofree guint *index = NULL;
	Writer writer;
	gboolean background;
	guint n_frames;
	guint n_layers;
	guint n_colors;
	guint i;
	guint k;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), NULL);

	_lrg_pixel_animation_commit (self);
	memset (&writer, 0, sizeof writer);
	writer.animation = self;
	writer.document = lrg_pixel_animation_get_document (self);
	writer.w = w;
	writer.mode = lrg_pixel_animation_get_color_mode (self);
	n_frames = lrg_pixel_animation_get_n_frames (self);
	n_layers = lrg_image_document_get_n_layers (writer.document);
	if (n_frames > 65535 || n_layers > 32767
	    || lrg_image_document_get_width (writer.document) > 65535
	    || lrg_image_document_get_height (writer.document) > 65535)
	{
		too_large (error, "too many frames, layers or pixels for an Aseprite file");
		return NULL;
	}
	if (writer.mode == LRG_PIXEL_COLOR_MODE_INDEXED)
	{
		palette = indexed_palette (self, error);
		if (palette == NULL)
			return NULL;
		writer.transparent = lrg_palette_get_transparent_index (palette);
	}
	else if (lrg_pixel_animation_get_palette (self) != NULL)
		palette = g_object_ref (lrg_pixel_animation_get_palette (self));
	writer.palette = palette;
	n_colors = palette != NULL ? lrg_palette_get_n_colors (palette) : 0;

	/* the header: 128 bytes */
	lrg_byte_writer_write_u32 (w, 0);
	lrg_byte_writer_write_u16 (w, FILE_MAGIC);
	lrg_byte_writer_write_u16 (w, (guint16) n_frames);
	lrg_byte_writer_write_u16 (w, (guint16) lrg_image_document_get_width (writer.document));
	lrg_byte_writer_write_u16 (w, (guint16) lrg_image_document_get_height (writer.document));
	lrg_byte_writer_write_u16 (w, writer.mode == LRG_PIXEL_COLOR_MODE_RGBA ? 32
	                              : (writer.mode == LRG_PIXEL_COLOR_MODE_GREYSCALE ? 16 : 8));
	lrg_byte_writer_write_u32 (w, 1);
	lrg_byte_writer_write_u16 (w, 100);
	lrg_byte_writer_write_zeros (w, 8);
	lrg_byte_writer_write_u8 (w, (guint8) writer.transparent);
	lrg_byte_writer_write_zeros (w, 3);
	lrg_byte_writer_write_u16 (w, (guint16) MIN (n_colors, 65535));
	lrg_byte_writer_write_u8 (w, 1);
	lrg_byte_writer_write_u8 (w, 1);
	lrg_byte_writer_write_zeros (w, 4);
	lrg_byte_writer_write_u16 (w, 16);
	lrg_byte_writer_write_u16 (w, 16);
	lrg_byte_writer_write_zeros (w, 84);

	index = g_new0 (guint, MAX (n_layers, 1));
	written = g_hash_table_new (NULL, NULL);    /* cel to its first frame + 1 */
	background = is_background (&writer);
	for (i = 0; i < n_frames; i++)
	{
		gsize start = lrg_byte_writer_get_size (w);

		writer.n_chunks = 0;
		lrg_byte_writer_write_u32 (w, 0);
		lrg_byte_writer_write_u16 (w, FRAME_MAGIC);
		lrg_byte_writer_write_u16 (w, 0);
		lrg_byte_writer_write_u16 (w, (guint16) lrg_pixel_animation_get_frame_duration (self, i));
		lrg_byte_writer_write_u16 (w, 0);
		lrg_byte_writer_write_u32 (w, 0);
		if (i == 0)
		{
			chunk_begin (&writer, CHUNK_PROFILE);
			lrg_byte_writer_write_u16 (w, 1);       /* sRGB */
			lrg_byte_writer_write_zeros (w, 14);
			chunk_end (&writer);
			if (n_colors > 0)
				write_palette (&writer);
			write_layers (&writer, index, background);
			write_tags (&writer);
			write_slices (&writer);
		}
		for (k = 0; k < n_layers; k++)
		{
			const LrgPixelCel *cel = _lrg_pixel_animation_peek_cel (self, k, i);
			gint link;

			if (cel == NULL || cel->pixels == NULL)
				continue;
			link = GPOINTER_TO_INT (g_hash_table_lookup (written, cel)) - 1;
			if (link < 0)
				g_hash_table_insert (written, (gpointer) cel, GINT_TO_POINTER ((gint) i + 1));
			if (!write_cel (&writer, cel, index[k], link, background && k == 0, error))
				return NULL;
		}
		if (lrg_byte_writer_get_size (w) > G_MAXUINT32)
		{
			too_large (error, "the Aseprite file would exceed four gigabytes");
			return NULL;
		}
		lrg_byte_writer_patch_u32 (w, start, (guint32) (lrg_byte_writer_get_size (w) - start), NULL);
		lrg_byte_writer_patch_u16 (w, start + 6, (guint16) MIN (writer.n_chunks, 0xffff), NULL);
		lrg_byte_writer_patch_u32 (w, start + 12, writer.n_chunks, NULL);
	}
	lrg_byte_writer_patch_u32 (w, 0, (guint32) lrg_byte_writer_get_size (w), NULL);
	return lrg_byte_writer_steal_bytes (w);
}

gboolean
lrg_pixel_animation_save_aseprite (LrgPixelAnimation  *self,
                                   const gchar        *path,
                                   GError            **error)
{
	g_autoptr(GBytes) bytes = NULL;
	gconstpointer data;
	gsize size;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);

	bytes = lrg_pixel_animation_to_aseprite (self, error);
	if (bytes == NULL)
		return FALSE;
	data = g_bytes_get_data (bytes, &size);
	return g_file_set_contents (path, data, (gssize) size, error);
}
