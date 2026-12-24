/* lrg-palette-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-palette.h"
#include "lrg-pixelart-private.h"

G_BEGIN_DECLS

typedef struct
{
	GrlColor  color;
	gchar    *name;
} LrgPaletteEntry;

/* The colours in OKLab, one per entry; valid until the palette changes */
G_GNUC_INTERNAL
const LrgOklab *_lrg_palette_get_labs (LrgPalette *self);

/* Direct access to an entry (@index in range) */
G_GNUC_INTERNAL
const LrgPaletteEntry *_lrg_palette_get_entry (LrgPalette *self,
                                               guint       index);

/* The nearest entry usable for a visible pixel, or -1 */
G_GNUC_INTERNAL
gint _lrg_palette_nearest_lab (LrgPalette     *self,
                               const LrgOklab *lab);

G_END_DECLS
