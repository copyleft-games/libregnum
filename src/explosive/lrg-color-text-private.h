/* lrg-color-text-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <string.h>

#include <glib.h>

G_BEGIN_DECLS

/* "#rrggbb" as three numbers from 0 to 1, as they are seen.  FALSE leaves @out as it is. */
static inline gboolean
color_from_text (const gchar *text,
                 gfloat      *out)
{
	guint64 all;
	guint   k;

	if (text == NULL || text[0] != '#' || strlen (text) != 7u || strspn (text + 1, "0123456789abcdefABCDEF") != 6u)
		return FALSE;
	all = g_ascii_strtoull (text + 1, NULL, 16);
	for (k = 0; k < 3; k++)
		out[k] = (gfloat) ((all >> (16u - 8u * k)) & 0xffu) / 255.0f;
	return TRUE;
}

static inline gchar *
color_to_text (const gfloat *color)
{
	return g_strdup_printf ("#%02x%02x%02x", (guint) (255.0f * CLAMP (color[0], 0.0f, 1.0f) + 0.5f), (guint) (255.0f * CLAMP (color[1], 0.0f, 1.0f) + 0.5f),
	                        (guint) (255.0f * CLAMP (color[2], 0.0f, 1.0f) + 0.5f));
}

G_END_DECLS
