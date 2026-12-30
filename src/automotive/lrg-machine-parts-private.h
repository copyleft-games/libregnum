/* lrg-machine-parts-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a machine's file says of its chains, for who plays their sound.
 */

#pragma once

#include "lrg-machine-parts-component.h"

G_BEGIN_DECLS

/* Of the first chain: m from shoe to shoe, and how many there are.  FALSE without a file
 * that was read, or a chain in it; nothing is written then. */
G_GNUC_INTERNAL gboolean _lrg_machine_parts_component_get_chain (LrgMachinePartsComponent *self,
                                                                 gfloat                   *pitch,
                                                                 guint                    *shoes);

G_END_DECLS
