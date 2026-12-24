/* lrg-export-files-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The files an exporter writes next to the one it was asked for: buffers,
 * material files, images.  Nobody named them, so none of them may replace
 * a file that is not known to be the exporter's own.
 *
 * The main file notes the name and checksum of every file written with it.
 * Saving again reads those notes: a file that is still as it was written
 * may be replaced, anything else keeps its place and the new file gets
 * another name.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef struct _LrgExportFiles LrgExportFiles;

/* For the main file at @path; the others go to the same directory. */
G_GNUC_INTERNAL LrgExportFiles * _lrg_export_files_new (const gchar *path);

G_GNUC_INTERNAL void _lrg_export_files_free (LrgExportFiles *files);

/* A file an earlier save wrote, with the checksum it had then. */
G_GNUC_INTERNAL void _lrg_export_files_add_own (LrgExportFiles *files,
                                                const gchar    *name,
                                                const gchar    *checksum);

/* Keeps a file the export reads from being replaced.  Call it for all of
 * them before placing any.  Returns the file's name (transfer full) when it
 * is in the directory already, else %NULL. */
G_GNUC_INTERNAL gchar * _lrg_export_files_add_source (LrgExportFiles *files,
                                                      const gchar    *source);

/* Writes a file named @stem and @ending ("_0.png"), or @stem, a number and
 * @ending when that name is somebody else's.  A file with the same contents is
 * used as it is.  Returns the name (transfer full), %NULL on error.
 * @out_checksum gets what the main file has to note, %NULL for a file that is
 * not the exporter's. */
G_GNUC_INTERNAL gchar * _lrg_export_files_place (LrgExportFiles  *files,
                                                 const gchar     *stem,
                                                 const gchar     *ending,
                                                 gconstpointer    data,
                                                 gsize            size,
                                                 gchar          **out_checksum,
                                                 GError         **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgExportFiles, _lrg_export_files_free)

G_END_DECLS
