/* lrg-palette-io.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Palette files: GIMP .gpl, JASC and RIFF .pal, .hex and Adobe .act.
 */

#include "config.h"
#include "lrg-palette-private.h"
#include "../io/lrg-byte-reader.h"
#include "../io/lrg-byte-writer.h"

/* no palette file is anywhere near this large */
#define MAX_FILE_SIZE (16u * 1024u * 1024u)
#define MAX_NAME      (256)

static gboolean
format_error (GError      **error,
              const gchar  *what,
              guint         line)
{
	if (line > 0)
		g_set_error (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_FORMAT,
		             "line %u: %s", line, what);
	else
		g_set_error_literal (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_FORMAT, what);
	return FALSE;
}

static gboolean
add_checked (LrgPalette   *self,
             guint         r,
             guint         g,
             guint         b,
             guint         a,
             const gchar  *name,
             GError      **error)
{
	GrlColor c;

	c.r = (guint8) r;
	c.g = (guint8) g;
	c.b = (guint8) b;
	c.a = (guint8) a;
	if (lrg_palette_add_color (self, &c, name) >= 0)
		return TRUE;
	g_set_error (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_LIMIT,
	             "more than %d colours", LRG_PALETTE_MAX_COLORS);
	return FALSE;
}

/* Reads up to MAX numbers of 0 to 255; returns how many, or -1 when one is
 * out of range.  @p moves past them. */
static gint
read_numbers (const gchar **p,
              guint        *out,
              guint         max)
{
	guint n = 0;

	while (n < max)
	{
		const gchar *s = *p;
		guint v = 0;

		while (*s == ' ' || *s == '\t')
			s++;
		if (!g_ascii_isdigit (*s))
			break;
		while (g_ascii_isdigit (*s))
		{
			v = v * 10 + (guint) (*s - '0');
			if (v > 255)
				return -1;
			s++;
		}
		/* "8bit red" is a name, not a number */
		if (*s != '\0' && *s != ' ' && *s != '\t')
			break;
		out[n++] = v;
		*p = s;
	}
	return (gint) n;
}

static gchar *
clean_name (const gchar *text)
{
	gchar *name = g_utf8_make_valid (text, (gssize) MIN (strlen (text), MAX_NAME));

	g_strstrip (name);
	if (*name == '\0')
		g_clear_pointer (&name, g_free);
	return name;
}

/* ==========================================================================
 * Readers
 * ========================================================================== */

static gboolean
read_gpl (LrgPalette   *self,
          gchar       **lines,
          GError      **error)
{
	gboolean rgba = FALSE;
	guint i;

	for (i = 1; lines[i] != NULL; i++)
	{
		const gchar *p = g_strstrip (lines[i]);
		g_autofree gchar *name = NULL;
		guint v[4];
		gint n;

		if (*p == '\0' || *p == '#')
			continue;
		if (g_str_has_prefix (p, "Name:"))
		{
			name = clean_name (p + 5);
			lrg_palette_set_name (self, name);
			continue;
		}
		if (g_str_has_prefix (p, "Columns:"))
		{
			guint64 columns = g_ascii_strtoull (p + 8, NULL, 10);

			lrg_palette_set_columns (self, (guint) MIN (columns, 256));
			continue;
		}
		if (g_str_has_prefix (p, "Channels:"))
		{
			rgba = strstr (p + 9, "RGBA") != NULL;
			continue;
		}
		n = read_numbers (&p, v, rgba ? 4 : 3);
		if (n < 3)
			return format_error (error, "expected three numbers from 0 to 255", i + 1);
		name = clean_name (p);
		if (!add_checked (self, v[0], v[1], v[2], n == 4 ? v[3] : 255,
		                  name != NULL && !g_str_equal (name, "Untitled") ? name : NULL,
		                  error))
			return FALSE;
	}
	return TRUE;
}

static gboolean
read_jasc (LrgPalette   *self,
           gchar       **lines,
           GError      **error)
{
	guint64 count = 0;
	guint seen = 0;
	guint i;

	for (i = 1; lines[i] != NULL; i++)
	{
		const gchar *p = g_strstrip (lines[i]);
		guint v[4];
		gint n;

		if (*p == '\0')
			continue;
		seen++;
		if (seen == 1)
		{
			if (!g_str_equal (p, "0100"))
				return format_error (error, "unknown JASC-PAL version", i + 1);
			continue;
		}
		if (seen == 2)
		{
			if (!g_ascii_string_to_unsigned (p, 10, 0, LRG_PALETTE_MAX_COLORS, &count, NULL))
				return format_error (error, "bad colour count", i + 1);
			continue;
		}
		n = read_numbers (&p, v, 4);
		if (n < 3 || *p != '\0')
			return format_error (error, "expected three numbers from 0 to 255", i + 1);
		if (lrg_palette_get_n_colors (self) == count)
			return format_error (error, "more colours than the file announces", i + 1);
		if (!add_checked (self, v[0], v[1], v[2], n == 4 ? v[3] : 255, NULL, error))
			return FALSE;
	}
	if (seen < 2 || lrg_palette_get_n_colors (self) != count)
		return format_error (error, "fewer colours than the file announces", 0);
	return TRUE;
}

static gboolean
read_hex (LrgPalette   *self,
          gchar       **lines,
          GError      **error)
{
	guint i;

	for (i = 0; lines[i] != NULL; i++)
	{
		const gchar *p = g_strstrip (lines[i]);
		guint v[4] = { 0, 0, 0, 255 };
		gsize len;
		guint k;

		if (*p == '\0' || *p == ';')
			continue;
		if (*p == '#')
			p++;
		else if (g_str_has_prefix (p, "0x"))
			p += 2;
		len = strlen (p);
		if (len != 6 && len != 8)
			return format_error (error, "expected RRGGBB or RRGGBBAA", i + 1);
		for (k = 0; k < len / 2; k++)
		{
			gint hi = g_ascii_xdigit_value (p[k * 2]);
			gint lo = g_ascii_xdigit_value (p[k * 2 + 1]);

			if (hi < 0 || lo < 0)
				return format_error (error, "expected RRGGBB or RRGGBBAA", i + 1);
			v[k] = (guint) (hi * 16 + lo);
		}
		if (!add_checked (self, v[0], v[1], v[2], v[3], NULL, error))
			return FALSE;
	}
	if (lrg_palette_get_n_colors (self) == 0)
		return format_error (error, "no colours", 0);
	return TRUE;
}

static gboolean
read_act (LrgPalette   *self,
          GBytes       *bytes,
          GError      **error)
{
	gsize size;
	const guint8 *d = g_bytes_get_data (bytes, &size);
	guint count = 256;
	guint i;

	if (size != 768 && size != 772)
		return format_error (error, "an .act file has 768 or 772 bytes", 0);
	if (size == 772)
	{
		guint transparent = ((guint) d[770] << 8) | d[771];

		count = ((guint) d[768] << 8) | d[769];
		if (count == 0)
			count = 256;
		if (count > 256)
			return format_error (error, "bad colour count", 0);
		if (transparent < count)
			lrg_palette_set_transparent_index (self, (gint) transparent);
	}
	for (i = 0; i < count; i++)
		if (!add_checked (self, d[i * 3], d[i * 3 + 1], d[i * 3 + 2], 255, NULL, error))
			return FALSE;
	return TRUE;
}

static gboolean
read_riff (LrgPalette   *self,
           GBytes       *bytes,
           GError      **error)
{
	g_autoptr(LrgByteReader) r = lrg_byte_reader_new (bytes, LRG_BYTE_ORDER_LITTLE_ENDIAN);

	if (!lrg_byte_reader_seek (r, 8, NULL) || lrg_byte_reader_get_remaining (r) < 4
	    || memcmp (lrg_byte_reader_read_data (r, 4, NULL), "PAL ", 4) != 0)
		return format_error (error, "not a RIFF palette", 0);
	while (lrg_byte_reader_get_remaining (r) >= 8)
	{
		const guint8 *id = lrg_byte_reader_read_data (r, 4, NULL);
		const guint8 *d;
		guint32 size = 0;
		guint count;
		guint i;

		if (id == NULL || !lrg_byte_reader_read_u32 (r, &size, NULL))
			break;
		if (memcmp (id, "data", 4) != 0)
		{
			/* chunks are padded to even sizes */
			if (!lrg_byte_reader_skip (r, (gsize) size + (size & 1), NULL))
				break;
			continue;
		}
		d = size >= 4 ? lrg_byte_reader_read_data (r, 4, NULL) : NULL;
		if (d == NULL)
			break;
		count = (guint) d[2] | ((guint) d[3] << 8);
		d = lrg_byte_reader_read_data (r, (gsize) count * 4, NULL);
		if (d == NULL)
			break;
		for (i = 0; i < count; i++)
			if (!add_checked (self, d[i * 4], d[i * 4 + 1], d[i * 4 + 2], 255, NULL, error))
				return FALSE;
		return TRUE;
	}
	return format_error (error, "the RIFF palette is truncated", 0);
}

static LrgPaletteFormat
detect_format (GBytes *bytes)
{
	gsize size;
	const gchar *d = g_bytes_get_data (bytes, &size);
	gsize i;

	if (size >= 12 && memcmp (d, "GIMP Palette", 12) == 0)
		return LRG_PALETTE_FORMAT_GPL;
	if (size >= 8 && memcmp (d, "JASC-PAL", 8) == 0)
		return LRG_PALETTE_FORMAT_JASC;
	if (size >= 4 && memcmp (d, "RIFF", 4) == 0)
		return LRG_PALETTE_FORMAT_RIFF;
	for (i = 0; i < size; i++)
		if (d[i] == '\0' || (g_ascii_iscntrl (d[i]) && !g_ascii_isspace (d[i])))
			break;
	if (size > 0 && i == size)
		return LRG_PALETTE_FORMAT_HEX;
	if (size == 768 || size == 772)
		return LRG_PALETTE_FORMAT_ACT;
	return LRG_PALETTE_FORMAT_AUTO;
}

LrgPalette *
lrg_palette_new_from_bytes (GBytes            *bytes,
                            LrgPaletteFormat   format,
                            GError           **error)
{
	g_autoptr(LrgPalette) self = NULL;
	g_auto(GStrv) lines = NULL;
	gboolean ok = FALSE;
	gconstpointer data;
	gsize size;

	g_return_val_if_fail (bytes != NULL, NULL);

	data = g_bytes_get_data (bytes, &size);
	if (size > MAX_FILE_SIZE)
	{
		format_error (error, "too large for a palette", 0);
		return NULL;
	}
	if (format == LRG_PALETTE_FORMAT_AUTO)
		format = detect_format (bytes);
	self = lrg_palette_new (NULL);
	if (format == LRG_PALETTE_FORMAT_GPL || format == LRG_PALETTE_FORMAT_JASC
	    || format == LRG_PALETTE_FORMAT_HEX)
	{
		const gchar *magic = format == LRG_PALETTE_FORMAT_GPL ? "GIMP Palette"
		                     : format == LRG_PALETTE_FORMAT_JASC ? "JASC-PAL" : "";
		g_autofree gchar *text = NULL;

		if (size > 0 && memchr (data, '\0', size) != NULL)
		{
			format_error (error, "the text contains a NUL byte", 0);
			return NULL;
		}
		text = g_strndup (size > 0 ? data : "", size);
		if (!g_str_has_prefix (text, magic))
		{
			format_error (error, "the header line is missing", 1);
			return NULL;
		}
		lines = g_strsplit (text, "\n", -1);
		if (format == LRG_PALETTE_FORMAT_GPL)
			ok = read_gpl (self, lines, error);
		else if (format == LRG_PALETTE_FORMAT_JASC)
			ok = read_jasc (self, lines, error);
		else
			ok = read_hex (self, lines, error);
	}
	else if (format == LRG_PALETTE_FORMAT_ACT)
		ok = read_act (self, bytes, error);
	else if (format == LRG_PALETTE_FORMAT_RIFF)
		ok = read_riff (self, bytes, error);
	else
		format_error (error, "not a known palette format", 0);
	return ok ? g_steal_pointer (&self) : NULL;
}

LrgPalette *
lrg_palette_new_from_file (const gchar  *path,
                           GError      **error)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autofree gchar *lower = NULL;
	LrgPaletteFormat format = LRG_PALETTE_FORMAT_AUTO;
	LrgPalette *self;
	gchar *data = NULL;
	gsize size = 0;

	g_return_val_if_fail (path != NULL, NULL);

	if (!g_file_get_contents (path, &data, &size, error))
		return NULL;
	bytes = g_bytes_new_take (data, size);
	/* an .act has no signature, and could look like text */
	lower = g_ascii_strdown (path, -1);
	if (g_str_has_suffix (lower, ".act"))
		format = LRG_PALETTE_FORMAT_ACT;
	self = lrg_palette_new_from_bytes (bytes, format, error);
	if (self == NULL)
	{
		g_prefix_error (error, "%s: ", path);
		return NULL;
	}
	if (lrg_palette_get_name (self) == NULL)
	{
		g_autofree gchar *base = g_path_get_basename (path);
		g_autofree gchar *name = NULL;
		gchar *dot = strrchr (base, '.');

		if (dot != NULL && dot != base)
			*dot = '\0';
		name = clean_name (base);
		lrg_palette_set_name (self, name);
	}
	return self;
}

/* ==========================================================================
 * Writers
 * ========================================================================== */

/* one line of text: line breaks would end the entry */
static gchar *
line_name (const gchar *name,
           const gchar *fallback)
{
	gchar *line = g_strdup (name != NULL && *name != '\0' ? name : fallback);

	return g_strdelimit (line, "\r\n", ' ');
}

GBytes *
lrg_palette_to_bytes (LrgPalette        *self,
                      LrgPaletteFormat   format,
                      GError           **error)
{
	g_autoptr(GString) out = NULL;
	guint limit = LRG_PALETTE_MAX_COLORS;
	gboolean alpha = FALSE;
	guint n;
	guint i;

	g_return_val_if_fail (LRG_IS_PALETTE (self), NULL);
	g_return_val_if_fail (format != LRG_PALETTE_FORMAT_AUTO, NULL);

	n = lrg_palette_get_n_colors (self);
	if (format == LRG_PALETTE_FORMAT_ACT)
		limit = 256;
	else if (format == LRG_PALETTE_FORMAT_RIFF)
		limit = 65535;
	if (n > limit)
	{
		g_set_error (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_LIMIT,
		             "the format holds at most %u colours, the palette has %u", limit, n);
		return NULL;
	}
	if (n == 0 && format == LRG_PALETTE_FORMAT_ACT)
	{
		/* the count 0 stands for 256 there */
		g_set_error_literal (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_LIMIT,
		                     "an .act file holds at least one colour");
		return NULL;
	}
	for (i = 0; i < n; i++)
		alpha = alpha || _lrg_palette_get_entry (self, i)->color.a != 255;

	if (format == LRG_PALETTE_FORMAT_RIFF)
	{
		g_autoptr(LrgByteWriter) w = lrg_byte_writer_new (LRG_BYTE_ORDER_LITTLE_ENDIAN);

		lrg_byte_writer_write_data (w, (const guint8 *) "RIFF", 4);
		lrg_byte_writer_write_u32 (w, 16 + n * 4);
		lrg_byte_writer_write_data (w, (const guint8 *) "PAL data", 8);
		lrg_byte_writer_write_u32 (w, 4 + n * 4);
		lrg_byte_writer_write_u16 (w, 0x0300);
		lrg_byte_writer_write_u16 (w, (guint16) n);
		for (i = 0; i < n; i++)
		{
			lrg_byte_writer_write_data (w, &_lrg_palette_get_entry (self, i)->color.r, 3);
			lrg_byte_writer_write_u8 (w, 0);
		}
		return lrg_byte_writer_steal_bytes (w);
	}
	if (format == LRG_PALETTE_FORMAT_ACT)
	{
		guint8 *d = g_malloc0 (772);
		gint transparent = lrg_palette_get_transparent_index (self);
		guint t = transparent >= 0 && transparent < (gint) n ? (guint) transparent : 0xffffu;

		for (i = 0; i < n; i++)
			memcpy (d + i * 3, &_lrg_palette_get_entry (self, i)->color.r, 3);
		d[768] = (guint8) (n >> 8);
		d[769] = (guint8) (n & 255);
		d[770] = (guint8) (t >> 8);
		d[771] = (guint8) (t & 255);
		return g_bytes_new_take (d, 772);
	}

	out = g_string_new (NULL);
	if (format == LRG_PALETTE_FORMAT_GPL)
	{
		g_autofree gchar *name = line_name (lrg_palette_get_name (self), "Untitled");

		g_string_append_printf (out, "GIMP Palette\nName: %s\n", name);
		if (lrg_palette_get_columns (self) > 0)
			g_string_append_printf (out, "Columns: %u\n",
			                        MIN (lrg_palette_get_columns (self), 256));
		if (alpha)
			g_string_append (out, "Channels: RGBA\n");
		g_string_append (out, "#\n");
	}
	else if (format == LRG_PALETTE_FORMAT_JASC)
		g_string_append_printf (out, "JASC-PAL\r\n0100\r\n%u\r\n", n);
	for (i = 0; i < n; i++)
	{
		const LrgPaletteEntry *e = _lrg_palette_get_entry (self, i);
		const GrlColor *c = &e->color;

		if (format == LRG_PALETTE_FORMAT_GPL)
		{
			g_autofree gchar *name = line_name (e->name, "Untitled");

			g_string_append_printf (out, "%3u %3u %3u", c->r, c->g, c->b);
			if (alpha)
				g_string_append_printf (out, " %3u", c->a);
			g_string_append_printf (out, "\t%s\n", name);
		}
		else if (format == LRG_PALETTE_FORMAT_JASC)
		{
			g_string_append_printf (out, "%u %u %u", c->r, c->g, c->b);
			if (alpha)
				g_string_append_printf (out, " %u", c->a);
			g_string_append (out, "\r\n");
		}
		else
		{
			g_string_append_printf (out, "%02x%02x%02x", c->r, c->g, c->b);
			if (c->a != 255)
				g_string_append_printf (out, "%02x", c->a);
			g_string_append_c (out, '\n');
		}
	}
	return g_string_free_to_bytes (g_steal_pointer (&out));
}

gboolean
lrg_palette_save_to_file (LrgPalette        *self,
                          const gchar       *path,
                          LrgPaletteFormat   format,
                          GError           **error)
{
	g_autoptr(GBytes) bytes = NULL;
	gconstpointer data;
	gsize size;

	g_return_val_if_fail (LRG_IS_PALETTE (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);

	if (format == LRG_PALETTE_FORMAT_AUTO)
	{
		g_autofree gchar *lower = g_ascii_strdown (path, -1);

		if (g_str_has_suffix (lower, ".gpl"))
			format = LRG_PALETTE_FORMAT_GPL;
		else if (g_str_has_suffix (lower, ".pal"))
			format = LRG_PALETTE_FORMAT_JASC;
		else if (g_str_has_suffix (lower, ".hex"))
			format = LRG_PALETTE_FORMAT_HEX;
		else if (g_str_has_suffix (lower, ".act"))
			format = LRG_PALETTE_FORMAT_ACT;
		else
		{
			g_set_error (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_UNKNOWN,
			             "%s: no palette format has this extension", path);
			return FALSE;
		}
	}
	bytes = lrg_palette_to_bytes (self, format, error);
	if (bytes == NULL)
		return FALSE;
	data = g_bytes_get_data (bytes, &size);
	return g_file_set_contents (path, data, (gssize) size, error);
}
