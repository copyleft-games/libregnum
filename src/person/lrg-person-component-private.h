/* lrg-person-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What wounds need of somebody.  Not installed.
 */

#pragma once

#include "lrg-person-component.h"

G_BEGIN_DECLS

/* 16 numbers a bone, from the body as it was made to the entity; NULL without a pose. */
G_GNUC_INTERNAL
const gfloat *_lrg_person_component_get_palette       (LrgPersonComponent *self,
                                                       guint              *out_n_bones);
/* Another material for a part of this one person; NULL for that of all who look so. */
G_GNUC_INTERNAL
void          _lrg_person_component_set_part_material (LrgPersonComponent *self,
                                                       guint               part,
                                                       LrgMaterial        *material);
/* A push at a bone, in radians a second about the axes of the world: it gives way and
 * comes back, as a spring.  A reaction of the animation, not a body in physics. */
G_GNUC_INTERNAL
void          _lrg_person_component_push_bone         (LrgPersonComponent *self,
                                                       guint               bone,
                                                       const gfloat       *spin);

/* Poses the bones in place of a motion graph: @local has the rest pose and gets the new one,
 * @root is where the body is in the world, @scale how large its entity makes it. */
typedef void (*LrgPersonPoser) (LrgPersonComponent *self,
                                LrgRig             *rig,
                                const LrgBonePose  *root,
                                gfloat              scale,
                                gfloat              delta,
                                LrgBonePose        *local,
                                gpointer            user_data);

/* NULL for none. */
G_GNUC_INTERNAL
void          _lrg_person_component_set_poser         (LrgPersonComponent *self,
                                                       LrgPersonPoser      poser,
                                                       gpointer            user_data);

G_END_DECLS
