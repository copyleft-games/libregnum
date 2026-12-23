/* lrg-sculpt-parts-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSculptParts: a sculpt on the GPU, one mesh for each leaf of the
 * sculpting core.  A stroke only sends the leaves it touched.
 */

#pragma once

#include <graylib.h>

#include "../lrg-world3d.h"
#include "../../modelling/lrg-mesh-sculpt.h"

G_BEGIN_DECLS

typedef struct _LrgSculptParts LrgSculptParts;

G_GNUC_INTERNAL LrgSculptParts * _lrg_sculpt_parts_new (LrgMeshSculpt *sculpt);
G_GNUC_INTERNAL void             _lrg_sculpt_parts_free (LrgSculptParts *self);

/* Sends what changed; needs a window.  Returns the number of parts. */
G_GNUC_INTERNAL guint    _lrg_sculpt_parts_update (LrgSculptParts *self);
G_GNUC_INTERNAL gboolean _lrg_sculpt_parts_get (LrgSculptParts    *self,
                                                guint              index,
                                                GrlMesh          **mesh,
                                                guint             *material_slot,
                                                LrgBoundingBox3D  *bounds);

/* The box around everything, from the boxes of the leaves. */
G_GNUC_INTERNAL gboolean _lrg_sculpt_parts_get_bounds (LrgMeshSculpt    *sculpt,
                                                       LrgBoundingBox3D *bounds);

/* Bytes sent and buffers made by all updates so far. */
G_GNUC_INTERNAL void     _lrg_sculpt_parts_get_counts (const LrgSculptParts *self,
                                                       guint64              *bytes,
                                                       guint                *buffers);

/* The same of a component, exported for the tests. */
LRG_AVAILABLE_IN_ALL
void _lrg_sculpt_component_get_counts (gpointer  component,
                                       guint64  *bytes,
                                       guint    *buffers);

G_END_DECLS
