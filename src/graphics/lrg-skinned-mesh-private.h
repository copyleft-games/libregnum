/* lrg-skinned-mesh-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The GPU buffers of an LrgSkinnedMesh, for passes that place its vertices
 * themselves (the velocity of LrgWorld3DRenderer).  Internal.
 */

#pragma once

#include <raylib.h>
#include "lrg-skinned-mesh.h"

G_BEGIN_DECLS

/*
 * _lrg_skinned_mesh_get_raylib:
 * Fills @out with the uploaded mesh (borrowed buffers, `indices` set when
 * it is indexed).  FALSE before the first draw uploaded it.
 */
G_GNUC_INTERNAL
gboolean _lrg_skinned_mesh_get_raylib (LrgSkinnedMesh *self,
                                       Mesh           *out);

G_END_DECLS
