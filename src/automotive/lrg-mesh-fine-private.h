/* lrg-mesh-fine-private.h - copies of meshes that can be bent
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <glib.h>
#include <raylib.h>

G_BEGIN_DECLS

/* A copy of @is with its edges halved until none is longer than @edge, in arrays of raylib and
 * with an index; not on the GPU.  It stops before it has more than @most vertices. */
G_GNUC_INTERNAL void _lrg_mesh_refine    (const Mesh *is,
                                          gfloat      edge,
                                          guint       most,
                                          Mesh       *out);

/* The same; one with tangents or second coordinates, which cannot be halved, as it is. */
G_GNUC_INTERNAL void _lrg_mesh_copy_fine (const Mesh *is,
                                          gfloat      edge,
                                          guint       most,
                                          Mesh       *out);

G_END_DECLS
