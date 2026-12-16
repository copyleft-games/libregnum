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

/* lrg_destruction_world_refresh_private:
 * Re-reads @destructible's bounds into @world's index now, for a
 * destructible whose bounds grew outside a state change (a part joining
 * a standing mesh): events and queries before the next step reach it. */
G_GNUC_INTERNAL
void
lrg_destruction_world_refresh_private (LrgDestructionWorld *world,
                                       LrgDestructible     *destructible);

G_END_DECLS
