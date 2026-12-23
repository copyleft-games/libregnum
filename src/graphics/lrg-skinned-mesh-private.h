/* lrg-skinned-mesh-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What passes and renderers that do not go through draw() of an
 * LrgSkinnedMesh need of it: its GPU buffers (the velocity of
 * LrgWorld3DRenderer) and its surface (LrgPathTracer).  Not installed.
 */

#pragma once

#include <raylib.h>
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

/*
 * _lrg_skinned_mesh_get_raylib:
 * Fills @out with the uploaded mesh (borrowed buffers, `indices` set when
 * it is indexed).  FALSE before the first draw uploaded it.
 */
G_GNUC_INTERNAL
gboolean _lrg_skinned_mesh_get_raylib (LrgSkinnedMesh *self,
                                       Mesh           *out);

G_END_DECLS
