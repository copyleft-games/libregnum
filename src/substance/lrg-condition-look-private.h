/* lrg-condition-look-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-condition-look.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

/* The mesh one sees of an entity, in its frame, also of a cube or a ball; (transfer full)
 * (nullable) */
G_GNUC_INTERNAL LrgMeshData * _lrg_condition_mesh_of (LrgEntity3D *entity);

/* What of its condition an entity shows, and how strongly, by the parts and @shows. */
G_GNUC_INTERNAL LrgConditionShows _lrg_condition_shows_of (LrgEntity3D *entity,
                                                           gboolean     shows,
                                                           gfloat      *strength);

/* What of it is shown of the thing of a condition3d; for the drops beside it. */
G_GNUC_INTERNAL LrgConditionShows _lrg_condition_component_get_shows (LrgConditionComponent *self);

/* A skin over the mesh of an entity, that has the colours of its condition. */
typedef struct _ConditionSkin ConditionSkin;

typedef void (*ConditionSkinFunc) (gpointer          component,
                                   guint             cell,
                                   LrgConditionLook *look);

/* Makes, changes or takes it away; @surface may be NULL.  Once a frame. */
G_GNUC_INTERNAL void _lrg_condition_skin_update (ConditionSkin          **self,
                                                 LrgEntity3D             *entity,
                                                 LrgConditionSurface     *surface,
                                                 const LrgCondition      *condition,
                                                 gfloat                   grain,
                                                 gdouble                  now,
                                                 ConditionSkinFunc        look,
                                                 gpointer                 component);
/* The same over @mesh, in the frame of @entity, with the spots of @surface. */
G_GNUC_INTERNAL void _lrg_condition_skin_update_over (ConditionSkin          **self,
                                                      LrgEntity3D             *entity,
                                                      const LrgMeshData       *mesh,
                                                      LrgConditionSurface     *surface,
                                                      gdouble                  now,
                                                      ConditionSkinFunc        look,
                                                      gpointer                 component);
/* Of a mesh with joints: how those stand, column-major, from rest to the frame in which
 * @frame is the entity. */
G_GNUC_INTERNAL void _lrg_condition_skin_bend        (ConditionSkin           *self,
                                                      const gfloat            *pose,
                                                      guint                    n_joints,
                                                      const gfloat            *frame);
G_GNUC_INTERNAL void _lrg_condition_skin_free   (ConditionSkin           *self);

/* A coat belongs to its thing: LrgWorld3DRenderer draws it before smoke and flames, or it
 * would lie over a fire that burns in front of it. */
G_GNUC_INTERNAL gboolean _lrg_condition_has_coats (void);
G_GNUC_INTERNAL gboolean _lrg_condition_is_coat   (GObject *material);

G_END_DECLS
