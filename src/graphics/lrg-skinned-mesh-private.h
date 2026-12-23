/* lrg-skinned-mesh-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgSkinnedMesh draws besides its posed vertices, for renderers that
 * do not go through its draw().  Not installed.
 */

#pragma once

#include "lrg-skinned-mesh.h"

G_BEGIN_DECLS

/* Everything is borrowed from the mesh. */
typedef struct
{
	const gfloat  *texcoords;     /* nullable */
	const guint8  *colors;        /* nullable */
	const guint16 *indices;
	guint          n_indices;
	gboolean       has_normals;
	guint8         tint[4];
	gfloat         alpha_cutoff;
	GrlTexture    *texture;       /* nullable */
	LrgMaterial   *material;      /* nullable */
} LrgSkinnedMeshSurface;

G_GNUC_INTERNAL void _lrg_skinned_mesh_get_surface (LrgSkinnedMesh        *self,
                                                    LrgSkinnedMeshSurface *out);

G_END_DECLS
