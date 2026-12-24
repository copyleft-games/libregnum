/* lrg-export-files.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>

#include "lrg-export-files-private.h"

struct _LrgExportFiles
{
	gchar      *directory;
	GHashTable *own;       /* name -> checksum, from the last save */
	GHashTable *taken;     /* names this save reads or has written */
};

LrgExportFiles *
_lrg_export_files_new (const gchar *path)
{
	LrgExportFiles   *files = g_new0 (LrgExportFiles, 1);
	g_autofree gchar *full = g_canonicalize_filename (path, NULL);
	gchar            *name = g_path_get_basename (full);

	files->directory = g_path_get_dirname (full);
	files->own = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	files->taken = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	g_hash_table_add (files->taken, name);
	return files;
}

void
_lrg_export_files_free (LrgExportFiles *files)
{
	g_free (files->directory);
	g_hash_table_unref (files->own);
	g_hash_table_unref (files->taken);
	g_free (files);
}

void
_lrg_export_files_add_own (LrgExportFiles *files,
                           const gchar    *name,
                           const gchar    *checksum)
{
	/* a note cannot name a file anywhere else */
	if (*name != '\0' && strchr (name, '/') == NULL && strchr (name, G_DIR_SEPARATOR) == NULL)
		g_hash_table_insert (files->own, g_strdup (name), g_strdup (checksum));
}

/* Also when a link leads to one of them. */
static gboolean
is_same_directory (const gchar *a,
                   const gchar *b)
{
	GStatBuf first;
	GStatBuf second;

	if (strcmp (a, b) == 0)
		return TRUE;
	/* some systems have no numbers for files */
	return g_stat (a, &first) == 0 && g_stat (b, &second) == 0 && first.st_ino != 0 &&
	       first.st_ino == second.st_ino && first.st_dev == second.st_dev;
}

gchar *
_lrg_export_files_add_source (LrgExportFiles *files,
                              const gchar    *source)
{
	g_autofree gchar *full = g_canonicalize_filename (source, NULL);
	g_autofree gchar *directory = g_path_get_dirname (full);
	gchar            *name;

	if (!is_same_directory (directory, files->directory))
		return NULL;
	name = g_path_get_basename (full);
	g_hash_table_add (files->taken, g_strdup (name));
	return name;
}

/* Whether @path is a file with exactly these contents. */
static gboolean
has_contents (const gchar   *path,
              gconstpointer  data,
              gsize          size)
{
	g_autofree gchar *found = NULL;
	GStatBuf          status;
	gsize             n = 0;

	if (g_stat (path, &status) != 0 || !S_ISREG (status.st_mode) || (guint64) status.st_size != size)
		return FALSE;
	return g_file_get_contents (path, &found, &n, NULL) && n == size &&
	       (size == 0 || memcmp (found, data, size) == 0);
}

/* Whether @path is still what the last save wrote there. */
static gboolean
is_untouched (const gchar *path,
              const gchar *checksum)
{
	g_autofree gchar *found = NULL;
	g_autofree gchar *now = NULL;
	gsize             n = 0;

	if (!g_file_test (path, G_FILE_TEST_IS_REGULAR) || !g_file_get_contents (path, &found, &n, NULL))
		return FALSE;
	now = g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guchar *) found, n);
	return strcmp (now, checksum) == 0;
}

gchar *
_lrg_export_files_place (LrgExportFiles  *files,
                         const gchar     *stem,
                         const gchar     *ending,
                         gconstpointer    data,
                         gsize            size,
                         gchar          **out_checksum,
                         GError         **error)
{
	guint i;

	*out_checksum = NULL;
	for (i = 0; ; i++)
	{
		g_autofree gchar *name = i == 0 ? g_strconcat (stem, ending, NULL)
		                                : g_strdup_printf ("%s_%u%s", stem, i, ending);
		g_autofree gchar *path = g_build_filename (files->directory, name, NULL);
		g_autofree gchar *checksum = NULL;
		const gchar      *own = (const gchar *) g_hash_table_lookup (files->own, name);
		GStatBuf          status;
		gboolean          exists;
		gboolean          same;

		if (g_hash_table_contains (files->taken, name))
			continue;
		exists = g_lstat (path, &status) == 0;
		same = exists && has_contents (path, data, size);
		if (exists && !same && (own == NULL || !is_untouched (path, own)))
			continue;
		if (!same || own != NULL)
			checksum = g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guchar *) data, size);
		if (!same && !g_file_set_contents (path, (const gchar *) data, (gssize) size, error))
			return NULL;
		/* somebody else's file stays theirs, even with the same contents */
		if (!same || g_strcmp0 (own, checksum) == 0)
			*out_checksum = (gchar *) g_steal_pointer (&checksum);
		g_hash_table_add (files->taken, g_strdup (name));
		return (gchar *) g_steal_pointer (&name);
	}
}
