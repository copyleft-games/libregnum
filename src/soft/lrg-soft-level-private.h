/* lrg-soft-level-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What rod3d, spring3d and softbody3d share.  Private.
 */

#pragma once

#include "../ecs/lrg-component.h"
#include "../scene/lrg-mesh-data.h"
#include "../substance/lrg-make-level-private.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-soft-level.h"
#include "lrg-soft-rods.h"

G_BEGIN_DECLS

/* what it is made of: @given, else @material, else what its entity says it is, else
 * @otherwise; as warm and wet as its entity, @factor times as stiff */
G_GNUC_INTERNAL LrgStuff * _lrg_soft_level_find_stuff (LrgComponent   *component,
                                                       const LrgStuff *given,
                                                       const gchar    *material,
                                                       const gchar    *otherwise,
                                                       gdouble         factor);
/* into the world of the level, with what friction asks for */
G_GNUC_INTERNAL void       _lrg_soft_level_add        (LrgWorld3D     *level,
                                                       LrgSoftThing   *thing,
                                                       LrgComponent   *component,
                                                       const gchar    *material,
                                                       const gchar    *otherwise);
/* once a step: how fine it has to be from where it is looked at, how warm and wet it is */
G_GNUC_INTERNAL void       _lrg_soft_level_refresh    (LrgWorld3D     *level,
                                                       LrgSoftThing   *thing,
                                                       LrgComponent   *component,
                                                       guint           tick);
/* its place in the world without a scale */
G_GNUC_INTERNAL void       _lrg_soft_level_get_matrix (LrgEntity3D    *entity,
                                                       gfloat         *out);
/* the first entity from @component upwards that has a body, and that body */
G_GNUC_INTERNAL LrgEntity3D * _lrg_soft_level_find_holder (LrgComponent *component,
                                                           guint        *out_body);
G_GNUC_INTERNAL gboolean   _lrg_soft_level_is_there   (LrgComponent   *component);
/* the host says what stays bent, tears and snaps, and this is none */
G_GNUC_INTERNAL gboolean   _lrg_soft_level_is_guest   (LrgWorld3D     *level);
/* lrg-soft-net.c: a guest gives things that came since what the host said of them */
G_GNUC_INTERNAL void       _lrg_soft_net_catch_up     (LrgWorld3D     *level);
/* rods as a mesh in the space of @entity */
G_GNUC_INTERNAL LrgMeshData * _lrg_soft_level_draw    (LrgSoftRods    *rods,
                                                       LrgEntity3D    *entity,
                                                       gboolean        boxed,
                                                       gdouble         flat);

/* ==== lrg-soft-net.c ==== */

#define SOFT_NET_KEY "lrg-soft-net"

/* What a component tells others: a number that changes when there is something to tell, and
 * its state */
typedef struct
{
	gdouble  (*get_mark)  (LrgComponent *component);
	gboolean (*write)     (LrgComponent *component, LrgStateBuffer *buffer);
	gboolean (*read)      (LrgComponent *component, LrgStateBuffer *buffer);
} SoftTold;

G_GNUC_INTERNAL const SoftTold * _lrg_rod_component_told       (void);
G_GNUC_INTERNAL const SoftTold * _lrg_spring_component_told    (void);
G_GNUC_INTERNAL const SoftTold * _lrg_soft_body_component_told (void);
G_GNUC_INTERNAL const SoftTold * _lrg_cushion_component_told   (void);
G_GNUC_INTERNAL const SoftTold * _lrg_inflatable_component_told (void);

/* ==== lrg-soft-rods.c ==== */

/* what holds starts and far ends has other numbers now */
G_GNUC_INTERNAL void       _lrg_soft_rods_rename_bodies (LrgSoftRods  *self,
                                                         guint         near_body,
                                                         guint         far_body);

G_END_DECLS
