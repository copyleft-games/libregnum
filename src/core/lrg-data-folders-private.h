/* lrg-data-folders-private.h - where files that are installed with the library may lie
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* The folders called @folder, the first counts most: those of the environment @variable,
 * the user's, beside the program and above it, and the installed ones.  Free it with
 * g_ptr_array_unref(). */
G_GNUC_INTERNAL
GPtrArray * _lrg_data_folders (const gchar *variable,
                               const gchar *folder);

/* The first file @name + @ending in them, or NULL.  @name is a name, not a way out of a
 * folder: with a slash in it nothing is found. */
G_GNUC_INTERNAL
gchar * _lrg_data_find (const gchar *variable,
                        const gchar *folder,
                        const gchar *name,
                        const gchar *ending);

/* The names of all files in them that end so, sorted, each once.  Free it with
 * g_strfreev(). */
G_GNUC_INTERNAL
gchar ** _lrg_data_list (const gchar *variable,
                         const gchar *folder,
                         const gchar *ending);

G_END_DECLS
