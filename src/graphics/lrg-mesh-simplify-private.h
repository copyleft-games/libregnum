/* lrg-mesh-simplify-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-mesh-simplify.h"

G_BEGIN_DECLS

/* lrg_mesh_simplify_indices () for a mesh that is shaded by @normals, three numbers for each
 * vertex (NULL: as there).  No edge comes about that would be shaded more than @max_angle
 * degrees off an even bend: where a rounded rim meets a flat part its shading stays there. */
G_GNUC_INTERNAL gboolean _lrg_mesh_simplify_shaded (LrgMeshSimplify  *self,
                                                    const guint32    *indices,
                                                    gsize             n_indices,
                                                    const gfloat     *positions,
                                                    gsize             n_floats,
                                                    guint             stride,
                                                    const gfloat     *normals,
                                                    gfloat            max_angle,
                                                    guint32         **out_indices,
                                                    gsize            *out_n_indices,
                                                    GError          **error);

G_END_DECLS
