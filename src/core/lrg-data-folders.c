/* lrg-data-folders.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>

#include "../lrg-portable-private.h"
#include "lrg-data-folders-private.h"

GPtrArray *
_lrg_data_folders (const gchar *variable,
                   const gchar *folder)
{
	GPtrArray           *folders = g_ptr_array_new_with_free_func (g_free);
	const gchar * const *system = g_get_system_data_dirs ();
	const gchar         *wanted = g_getenv (variable);
	g_autofree gchar    *exe = lrg_portable_exe_path ();
	guint                i;

	if (wanted != NULL)
	{
		g_auto(GStrv) parts = g_strsplit (wanted, G_SEARCHPATH_SEPARATOR_S, -1);

		for (i = 0; parts[i] != NULL; i++)
			if (parts[i][0] != '\0')
				g_ptr_array_add (folders, g_strdup (parts[i]));
	}
	g_ptr_array_add (folders, g_build_filename (g_get_user_data_dir (), "libregnum", folder, NULL));
	if (exe != NULL)
	{
		g_autofree gchar *here = g_path_get_dirname (exe);

		/* beside a game that was handed out, or in the tree it was built in */
		g_ptr_array_add (folders, g_build_filename (here, folder, NULL));
		for (i = 0; i < 5u; i++)
		{
			gchar *up = g_path_get_dirname (here);

			g_ptr_array_add (folders, g_build_filename (here, "data", folder, NULL));
			g_ptr_array_add (folders, g_build_filename (here, "share", "libregnum", folder, NULL));
			g_free (here);
			here = up;
		}
	}
#ifdef LRG_DATADIR
	g_ptr_array_add (folders, g_build_filename (LRG_DATADIR, "libregnum", folder, NULL));
#endif
	for (i = 0; system != NULL && system[i] != NULL; i++)
		g_ptr_array_add (folders, g_build_filename (system[i], "libregnum", folder, NULL));
	return folders;
}

gchar *
_lrg_data_find (const gchar *variable,
                const gchar *folder,
                const gchar *name,
                const gchar *ending)
{
	g_autoptr(GPtrArray) folders = NULL;
	g_autofree gchar    *file = NULL;
	guint                i;

	if (name[0] == '\0' || name[0] == '.' || strpbrk (name, "/\\:") != NULL)
		return NULL;
	folders = _lrg_data_folders (variable, folder);
	file = g_strconcat (name, ending, NULL);
	for (i = 0; i < folders->len; i++)
	{
		g_autofree gchar *path = g_build_filename ((const gchar *) g_ptr_array_index (folders, i), file, NULL);

		if (g_file_test (path, G_FILE_TEST_IS_REGULAR))
			return g_steal_pointer (&path);
	}
	return NULL;
}

static gint
compare_names (gconstpointer a,
               gconstpointer b)
{
	return g_strcmp0 (*(const gchar *const *) a, *(const gchar *const *) b);
}

gchar **
_lrg_data_list (const gchar *variable,
                const gchar *folder,
                const gchar *ending)
{
	g_autoptr(GPtrArray)  folders = _lrg_data_folders (variable, folder);
	g_autoptr(GHashTable) known = g_hash_table_new (g_str_hash, g_str_equal);
	GPtrArray            *names = g_ptr_array_new ();
	guint                 i;

	for (i = 0; i < folders->len; i++)
	{
		g_autoptr(GDir) dir = g_dir_open (g_ptr_array_index (folders, i), 0, NULL);
		const gchar    *file;

		while (dir != NULL && (file = g_dir_read_name (dir)) != NULL)
			if (g_str_has_suffix (file, ending))
			{
				gchar *name = g_strndup (file, strlen (file) - strlen (ending));

				if (g_hash_table_add (known, name))
					g_ptr_array_add (names, name);
				else
					g_free (name);
			}
	}
	g_ptr_array_sort (names, compare_names);
	g_ptr_array_add (names, NULL);
	return (gchar **) g_ptr_array_free (names, FALSE);
}
