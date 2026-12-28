/* lrg-world3d-revision-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Numbers that are other ones after a change, for who looks at a level in every step
 * and would find the same.  As the transforms, they are of the thread of the levels.
 */

#pragma once

#include "lrg-world3d.h"

G_BEGIN_DECLS

/* Another one, never seen before in any world, once an entity, a component or a name
 * came, went or moved: what was found by them may be gone. */
G_GNUC_INTERNAL guint64 _lrg_world3d_get_tree_revision   (LrgWorld3D *self);
/* Another one once any entity anywhere was moved. */
G_GNUC_INTERNAL guint64 _lrg_entity3d_get_move_revision  (void);
/* Another one once any component was enabled or disabled, or any entity made active
 * or not. */
G_GNUC_INTERNAL guint64 _lrg_component_get_switch_revision (void);
G_GNUC_INTERNAL void    _lrg_component_note_switch         (void);

typedef enum
{
	LRG_PHASE_UPDATE,
	LRG_PHASE_FIXED,
	LRG_PHASE_LATE
} LrgPhase;

/* Calls the components of @self and of all below it, parents first.  What is removed
 * meanwhile stays until the entity it was removed from is done, and is not called. */
G_GNUC_INTERNAL void    _lrg_entity3d_run_phase            (LrgEntity3D *self,
                                                            LrgPhase     phase,
                                                            gfloat       dt);

G_END_DECLS
