/* lrg-destructible-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hooks LrgDestructionWorld uses to call a destructible's attach and
 * detach virtual methods (kept out of the public API: only the world
 * decides when a destructible joins or leaves it).
 */

#pragma once

#include "lrg-destructible.h"

G_BEGIN_DECLS

G_GNUC_INTERNAL
void
lrg_destructible_attach_private (LrgDestructible     *self,
                                 LrgDestructionWorld *world);

G_GNUC_INTERNAL
void
lrg_destructible_detach_private (LrgDestructible     *self,
                                 LrgDestructionWorld *world);

G_END_DECLS
