/* lrg-firearm-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgAirNet asks a firearm3d.  Not installed.
 */

#pragma once

#include "../replay/lrg-state-buffer.h"
#include "lrg-firearm-component.h"

G_BEGIN_DECLS

/* Its state without the bullets in the air: those fly by themselves on every machine.  It is loaded
 * as any other, and leaves the bullets there as they are. */
G_GNUC_INTERNAL void    _lrg_firearm_component_save_short (LrgFirearmComponent *self,
                                                           LrgStateBuffer      *buffer);
/* Jam, hands, finger, cleaning, magazine: another number when one of them is another */
G_GNUC_INTERNAL guint32 _lrg_firearm_component_get_word   (LrgFirearmComponent *self);

G_END_DECLS
