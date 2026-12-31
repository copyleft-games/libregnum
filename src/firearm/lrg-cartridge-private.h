/* lrg-cartridge-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-cartridge.h"

G_BEGIN_DECLS

/* widths of a case from one cartridge of a belt to the next */
#define LRG_BELT_PITCH (1.22)

/* lrg_cartridge_find() for a name in the file @source: files are looked for beside it */
G_GNUC_INTERNAL
LrgCartridge * _lrg_cartridge_find_beside (const gchar  *name,
                                           const gchar  *source,
                                           GError      **error);

G_END_DECLS
