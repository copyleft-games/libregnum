/* lrg-sheet-file.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Names and marks the images generated sheets use.
 */

#include "config.h"

#include <gio/gio.h>
#include <string.h>

#include "lrg-sheet-file-private.h"
#include "lrg-sprite-animation.h"
#include "lrg-sprite-sheet.h"

/* the PNG signature and the IHDR chunk, which always come first */
#define PNG_HEAD (33)

/* A complete tEXt chunk: Software = libregnum sprite sheet.  It directly
 * follows the head. */
static const guint8 mark[] = {
	0x00, 0x00, 0x00, 0x1f, 't', 'E', 'X', 't',
	'S', 'o', 'f', 't', 'w', 'a', 'r', 'e', 0x00,
	'l', 'i', 'b', 'r', 'e', 'g', 'n', 'u', 'm', ' ',
	's', 'p', 'r', 'i', 't', 'e', ' ', 's', 'h', 'e', 'e', 't',
	0x95, 0xb3, 0xe0, 0x2e
};

gchar *
_lrg_sheet_relative_path (const gchar *path,
                          const gchar *dir)
{
	g_autofree gchar *to = g_canonicalize_filename (path, NULL);
	g_autofree gchar *from = g_canonicalize_filename (dir, NULL);
	g_auto(GStrv)     a = g_strsplit (to, G_DIR_SEPARATOR_S, -1);
	g_auto(GStrv)     b = g_strsplit (from, G_DIR_SEPARATOR_S, -1);
	GString          *out = NULL;
	guint             same = 0;
	guint             i;

	while (a[same] != NULL && b[same] != NULL && strcmp (a[same], b[same]) == 0)
		same++;
	/* another drive */
	if (same == 0)
		return g_steal_pointer (&to);
	out = g_string_new (NULL);
	for (i = same; b[i] != NULL; i++)
		if (*b[i] != '\0')
			g_string_append (out, "../");
	for (i = same; a[i] != NULL; i++)
		g_string_append_printf (out, "%s%s", i > same ? "/" : "", a[i]);
	return g_string_free (out, FALSE);
}

gboolean
_lrg_sheet_is_generated (const gchar *path)
{
	g_autoptr(GFile)            file = g_file_new_for_path (path);
	g_autoptr(GFileInputStream) stream = NULL;
	guint8                      head[PNG_HEAD + sizeof mark];
	gsize                       n = 0;

	/* a pipe would block */
	if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
		return FALSE;
	stream = g_file_read (file, NULL, NULL);
	return stream != NULL
	       && g_input_stream_read_all (G_INPUT_STREAM (stream), head, sizeof head, &n, NULL, NULL)
	       && n == sizeof head && memcmp (head + PNG_HEAD, mark, sizeof mark) == 0;
}

/* the image the sheet file names now, without ".png", or NULL */
static gchar *
named_stem (const gchar *sheet_path)
{
	g_autoptr(LrgSpriteSheet)  sheet = NULL;
	g_autofree gchar          *dir = NULL;
	const gchar               *texture;
	gchar                     *full;

	if (!g_file_test (sheet_path, G_FILE_TEST_IS_REGULAR))
		return NULL;
	sheet = g_str_has_suffix (sheet_path, ".rsprite") ? lrg_sprite_sheet_new_from_rsprite_file (sheet_path, NULL)
	                                                  : lrg_sprite_sheet_new_from_file (sheet_path, NULL);
	texture = sheet != NULL ? lrg_sprite_sheet_get_texture_path (sheet) : NULL;
	if (texture == NULL || !g_str_has_suffix (texture, ".png"))
		return NULL;
	dir = g_path_get_dirname (sheet_path);
	full = g_canonicalize_filename (texture, dir);
	full[strlen (full) - strlen (".png")] = '\0';
	return full;
}

/* no file of the set is in the way */
static gboolean
stem_is_free (const gchar         *stem,
              gboolean             ours,
              const gchar *const  *endings,
              LrgSheetUsesFunc     uses,
              gpointer             user_data)
{
	guint i;

	for (i = 0; endings[i] != NULL; i++)
	{
		g_autofree gchar *path = g_strconcat (stem, endings[i], NULL);

		if (!g_file_test (path, G_FILE_TEST_EXISTS) && !g_file_test (path, G_FILE_TEST_IS_SYMLINK))
			continue;
		if (!ours || !_lrg_sheet_is_generated (path) || (uses != NULL && uses (path, user_data)))
			return FALSE;
	}
	return TRUE;
}

gchar *
_lrg_sheet_pick_stem (const gchar         *sheet_path,
                      const gchar *const  *endings,
                      LrgSheetUsesFunc     uses,
                      gpointer             user_data)
{
	g_autofree gchar *full = g_canonicalize_filename (sheet_path, NULL);
	g_autofree gchar *named = named_stem (full);
	g_autofree gchar *base = NULL;
	const gchar      *slash = strrchr (full, G_DIR_SEPARATOR);
	const gchar      *dot = strrchr (full, '.');
	gsize             length;
	guint             n;

	base = dot != NULL && (slash == NULL || dot > slash + 1) ? g_strndup (full, (gsize) (dot - full)) : g_strdup (full);
	length = strlen (base);

	/* the name used last stays, even when a better one has become free */
	if (named != NULL && strncmp (named, base, length) == 0
	    && (named[length] == '\0' || g_str_has_prefix (named + length, "-sheet"))
	    && strchr (named + length, G_DIR_SEPARATOR) == NULL
	    && stem_is_free (named, TRUE, endings, uses, user_data))
		return g_steal_pointer (&named);

	for (n = 0; ; n++)
	{
		g_autofree gchar *stem = n == 0 ? g_strdup (base)
		                         : (n == 1 ? g_strconcat (base, "-sheet", NULL)
		                                   : g_strdup_printf ("%s-sheet-%u", base, n));

		if (stem_is_free (stem, FALSE, endings, uses, user_data))
			return g_steal_pointer (&stem);
	}
}

gboolean
_lrg_sheet_write_image (GrlImage     *image,
                        const gchar  *path,
                        GError      **error)
{
	g_autofree guint8     *png = NULL;
	g_autoptr(GByteArray)  out = NULL;
	gsize                  size = 0;

	png = grl_image_export_to_memory (image, ".png", &size);
	if (png == NULL || size < PNG_HEAD || size > G_MAXUINT - sizeof mark)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot encode %s", path);
		return FALSE;
	}
	out = g_byte_array_sized_new ((guint) (size + sizeof mark));
	g_byte_array_append (out, png, PNG_HEAD);
	g_byte_array_append (out, mark, sizeof mark);
	g_byte_array_append (out, png + PNG_HEAD, (guint) (size - PNG_HEAD));
	return g_file_set_contents (path, (const gchar *) out->data, (gssize) out->len, error);
}
