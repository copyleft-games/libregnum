/* lrg-firearm-belt-private.h - the belt of a gun, as it is seen
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-firearm.h"
#include "../graphics/lrg-material.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

#define FIREARM_BELT_POINTS (16u)

typedef struct _FirearmBelt FirearmBelt;

/* The belt of @gun, below @root.  It runs through @points, @n of three numbers in the space of
 * @root: the first is where the head of the next cartridge lies, from the last on it is not
 * seen. */
G_GNUC_INTERNAL FirearmBelt * _lrg_firearm_belt_new       (LrgEntity3D            *root,
                                                           LrgFirearm             *gun,
                                                           const gfloat           *points,
                                                           guint                   n,
                                                           LrgMaterial            *brass,
                                                           LrgMaterial            *copper);
G_GNUC_INTERNAL void          _lrg_firearm_belt_free      (FirearmBelt            *self);
/* All of it to where the action has pulled it */
G_GNUC_INTERNAL void          _lrg_firearm_belt_pose      (FirearmBelt            *self,
                                                           const LrgActionReading *now,
                                                           gboolean                hidden);
/* How a link looks, about its middle; and how wide and long it is */
G_GNUC_INTERNAL LrgEntity3D * _lrg_firearm_belt_make_link (FirearmBelt            *self,
                                                           gfloat                 *width,
                                                           gfloat                 *length);
/* Paint for the front of a bullet with a tracer; NULL for one that has no point */
G_GNUC_INTERNAL LrgEntity3D * _lrg_firearm_belt_make_tip  (FirearmBelt            *self);

G_END_DECLS
