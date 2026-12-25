/* lrg-person-limp-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody whose strength goes: an LrgRagdoll of the bones of an LrgRig.  Not installed.
 */

#pragma once

#include "../animation/lrg-rig-private.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-ragdoll.h"

G_BEGIN_DECLS

typedef struct _PersonLimp PersonLimp;

/* @local: the pose of that moment, @root: where the body is in the world, @velocity: m/s;
 * NULL with @error set when the bones are none of a person's, or the world has no room. */
G_GNUC_INTERNAL
PersonLimp *_lrg_person_limp_new         (LrgRig            *rig,
                                          gdouble            mass,
                                          const LrgBonePose *local,
                                          const LrgBonePose *root,
                                          const gfloat      *velocity,
                                          LrgDynamicsWorld  *world,
                                          GError           **error);
G_GNUC_INTERNAL
void        _lrg_person_limp_free        (PersonLimp        *self);
/* Before a step of the physics: @local is what the animation wants, @strength 1 .. 0. */
G_GNUC_INTERNAL
void        _lrg_person_limp_drive       (PersonLimp        *self,
                                          const LrgBonePose *local,
                                          gfloat             strength);
/* Where the bones are: into @local, in the space of the root it was made with. */
G_GNUC_INTERNAL
void        _lrg_person_limp_read        (PersonLimp        *self,
                                          LrgBonePose       *local);
G_GNUC_INTERNAL
const LrgBonePose *_lrg_person_limp_get_root (PersonLimp    *self);
G_GNUC_INTERNAL
LrgRagdoll *_lrg_person_limp_get_ragdoll (PersonLimp        *self);

G_END_DECLS
