/* lrg-glib-compat-private.h - newer GLib functions for an older GLib
 *
 * Copyright 2027 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What libregnum uses of GLib 2.82, for a GLib that does not have it yet
 * (Ubuntu 24.04 has 2.80).  With a newer GLib this header is empty.
 * Internal header; not installed.
 */

#pragma once

#include <gio/gio.h>

#if !GLIB_CHECK_VERSION (2, 82, 0)

/* The same call, with the length as an int; deprecated from 2.82 on. */
#define g_sort_array(array, n_elements, element_size, compare_func, user_data) \
	g_qsort_with_data ((array), (gint) (n_elements), (element_size), (compare_func), (user_data))

/*
 * g_converter_convert_bytes:
 * @converter: a #GConverter
 * @bytes: what to convert
 * @error: (nullable): where to put a #GError
 *
 * All of @bytes through @converter at once.
 *
 * Returns: (transfer full) (nullable): the converted bytes, or %NULL
 */
static inline GBytes *
g_converter_convert_bytes (GConverter  *converter,
                           GBytes      *bytes,
                           GError     **error)
{
	g_autoptr(GOutputStream) memory = g_memory_output_stream_new_resizable ();
	g_autoptr(GOutputStream) stream = g_converter_output_stream_new (memory, converter);
	gconstpointer            data;
	gsize                    size;

	data = g_bytes_get_data (bytes, &size);
	/* closing writes what the converter still holds, and fails when its
	 * input ended too early */
	if (!g_output_stream_write_all (stream, data, size, NULL, NULL, error)
	    || !g_output_stream_close (stream, NULL, error))
		return NULL;
	return g_memory_output_stream_steal_as_bytes (G_MEMORY_OUTPUT_STREAM (memory));
}

#endif
