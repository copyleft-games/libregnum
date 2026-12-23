/* lrg-obj-writer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Wavefront OBJ and MTL output for #LrgMeshData: the lowest common
 * denominator of 3D programs.  It has no skins, no second uv set and no
 * animation; use #LrgGltfWriter for those.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../graphics/lrg-material.h"
#include "lrg-mesh-data.h"

G_BEGIN_DECLS

/**
 * lrg_mesh_data_save_obj:
 * @self: an #LrgMeshData
 * @path: (type filename): the .obj file; a .mtl file and copies of the
 *   textures ("duck_0_albedo.png") are written next to it
 * @materials: (array length=n_materials) (nullable): the material of each
 *   slot, %NULL entries for plain ones
 * @n_materials: length of @materials
 * @error: (nullable): return location for a #GError
 *
 * Writes the mesh with one group per submesh.
 *
 * OBJ defines neither colour space nor vertex colours.  Material colours
 * are written as shown on screen (sRGB), as raylib and most viewers read
 * them; vertex colours follow the position ("v x y z r g b"), also as
 * shown on screen, as Blender and MeshLab read them.  Metallic, roughness
 * and normal maps use the common PBR extension (Pm, Pr, norm).  Textures
 * given to a material without a file (lrg_material_set_texture()) are not
 * written.
 *
 * Returns: %TRUE on success; otherwise @error is an #LrgMeshDataError or a
 *   #GFileError
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_save_obj (const LrgMeshData  *self,
                                 const gchar        *path,
                                 LrgMaterial       **materials,
                                 guint               n_materials,
                                 GError            **error);

G_END_DECLS
