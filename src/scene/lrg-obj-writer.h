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
 * Like lrg_gltf_writer_save() it replaces only @path and files an earlier
 * save to @path made: textures that are next to it already are used where
 * they are, and a name that is taken gets a number ("duck_1.mtl").
 *
 * Returns: %TRUE on success; otherwise @error is an #LrgMeshDataError or a
 *   #GFileError
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_save_obj (const LrgMeshData  *self,
                                 const gchar        *path,
                                 LrgMaterial       **materials,
                                 guint               n_materials,
                                 GError            **error);

/**
 * lrg_mesh_data_new_from_obj:
 * @path: (type filename): an .obj file
 * @error: (nullable): return location for a #GError
 *
 * Reads the polygons of a Wavefront OBJ without a window: positions, uvs,
 * normals and the colours some programs write behind a position.  Every
 * group and every change of material starts a submesh; each material of the
 * file (its .mtl file is not read) has a slot of its name.  Faces with more
 * than three corners are cut into a fan; lines, points and curves are left
 * out.  A mesh without normals is flat or smooth as its first "s" line
 * says, smooth when there is none.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL with an
 *   #LrgMeshDataError or a #GFileError
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_from_obj (const gchar  *path,
                                          GError      **error);

G_END_DECLS
