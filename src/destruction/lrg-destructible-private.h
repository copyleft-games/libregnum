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
#include "lrg-destructible-mesh.h"
#include "lrg-stress-solver.h"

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

/* _lrg_destructible_mesh_disturb:
 * Its structure was changed from outside: solve it again and let fall what
 * hangs on nothing. */
G_GNUC_INTERNAL
void
_lrg_destructible_mesh_disturb (LrgDestructibleMesh *self);

/* _lrg_stress_solver_set_bond_held:
 * A bond that something else holds (LrgJoinery): break_overloaded() leaves it
 * alone, and whoever holds it breaks it. */
G_GNUC_INTERNAL
void
_lrg_stress_solver_set_bond_held (LrgStressSolver *self,
                                  guint            bond,
                                  gboolean         held);

/* LrgChunkPressFunc:
 * N that press on @body along @down, a unit vector. */
typedef gdouble (*LrgChunkPressFunc) (guint         body,
                                      const gfloat *down,
                                      gpointer      user_data);

/* lrg_destructible_mesh_weigh_private:
 * The chunks of @part have @density from now on (0: as they are). With @elapsed above 0
 * and @press, which is asked for each of their static bodies, what stands on those that
 * are still attached is carried by them: a mean of the last tenth of a second, so that a
 * blow is the business of the contact damage and not of the load. Only what changes by
 * more than a hundredth is solved again. */
G_GNUC_INTERNAL
void
lrg_destructible_mesh_weigh_private (LrgDestructibleMesh *self,
                                     guint                part,
                                     gdouble              density,
                                     gdouble              elapsed,
                                     LrgChunkPressFunc    press,
                                     gpointer             user_data);

G_END_DECLS
