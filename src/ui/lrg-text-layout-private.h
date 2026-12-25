/* lrg-text-layout-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the text widgets need of a layout beyond its public face.
 */

#pragma once

#include "lrg-text-layout.h"

G_BEGIN_DECLS

/* Gives @self the fonts, sizes and width of @from; not its text or spans */
G_GNUC_INTERNAL
void _lrg_text_layout_copy_look (LrgTextLayout *self,
                                 LrgTextLayout *from);

G_END_DECLS
