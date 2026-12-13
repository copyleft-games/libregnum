/* lrg-destruction-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Helpers shared by the destruction module's sources: error domain
 * conversion for the YAML readers, number formatting and small vector
 * maths in doubles.
 */

#pragma once

#include <glib-object.h>

G_BEGIN_DECLS

/* Moves an error of another domain (the shared YAML helpers report
 * LRG_VOXEL_ERROR_PARSE) into LRG_DESTRUCTION_ERROR with @code, keeping
 * the message and prefixing @what when it is not NULL. */
G_GNUC_INTERNAL
void
lrg_destruction_rewrap_error (GError      **error,
                              gint          code,
                              const gchar  *what);

/* Appends a double that reads back bit-exactly ("%.17g", C locale). */
G_GNUC_INTERNAL
void
lrg_destruction_append_double (GString *s,
                               gdouble  v);

/* Appends @text as a YAML double-quoted scalar: quotes, backslashes and
 * control characters are escaped (\\, \", \n, \t, \xNN); UTF-8 above
 * ASCII is kept as is. */
G_GNUC_INTERNAL
void
lrg_destruction_append_yaml_string (GString     *s,
                                    const gchar *text);

/* TRUE when every one of @n values is finite. */
G_GNUC_INTERNAL
gboolean
lrg_destruction_all_finite (const gdouble *v,
                            guint          n);

/* 64-bit FNV-1a of @len bytes, continuing from @hash (start with
 * LRG_DESTRUCTION_FNV_BASIS). Used for seeds and checksums. */
#define LRG_DESTRUCTION_FNV_BASIS (G_GUINT64_CONSTANT (0xcbf29ce484222325))

G_GNUC_INTERNAL
guint64
lrg_destruction_fnv1a (guint64        hash,
                       gconstpointer  data,
                       gsize          len);

/* Mixes a 64-bit value into a well distributed one (splitmix64). */
G_GNUC_INTERNAL
guint64
lrg_destruction_mix64 (guint64 x);

G_END_DECLS
