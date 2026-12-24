/* lrg-gltf-writer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGltfWriter - writes meshes, materials, skeletons and animation clips
 * as a glTF 2.0 file (.gltf with its buffer and images next to it) or a
 * single GLB.
 *
 * Fill a writer, then save it.  Meshes are copied when they are added;
 * materials, skeletons and clips are referenced and read when the file is
 * made.  Everything works without a window, except reading back a texture
 * that exists only on the GPU (lrg_material_set_texture()).
 *
 * What the engine's own readers (#LrgGltfGeometry, #LrgGltfAnimation, the
 * model loader) understand is written the way they expect it, so a model
 * survives the round trip.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../graphics/lrg-material.h"
#include "../graphics/lrg-skinned-mesh.h"
#include "../graphics/lrg-gltf-geometry.h"
#include "../animation/lrg-skeleton.h"
#include "../animation/lrg-animation-clip.h"
#include "../groom/lrg-feather.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-mesh-data.h"

G_BEGIN_DECLS

#define LRG_TYPE_GLTF_WRITER (lrg_gltf_writer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGltfWriter, lrg_gltf_writer, LRG, GLTF_WRITER, GObject)

/**
 * lrg_gltf_writer_new:
 *
 * Creates an empty writer.
 *
 * Returns: (transfer full): a new #LrgGltfWriter
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGltfWriter * lrg_gltf_writer_new (void);

/* ==========================================================================
 * Settings
 * ========================================================================== */

/**
 * lrg_gltf_writer_set_max_vertices:
 * @self: an #LrgGltfWriter
 * @max_vertices: most vertices per primitive, at least 3; 0 for no limit
 *
 * Sets how large one primitive may get.  Larger submeshes become several
 * primitives.  The default, %LRG_MESH_DATA_MAX_CHUNK_VERTICES, is what
 * raylib's model loader can address; without a limit other programs get
 * one primitive per submesh.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_gltf_writer_set_max_vertices (LrgGltfWriter *self,
                                       guint          max_vertices);

/**
 * lrg_gltf_writer_get_max_vertices:
 * @self: an #LrgGltfWriter
 *
 * Returns: most vertices per primitive, 0 for no limit
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_gltf_writer_get_max_vertices (LrgGltfWriter *self);

/**
 * lrg_gltf_writer_set_export_layers:
 * @self: an #LrgGltfWriter
 * @export_layers: whether to write the named layers of the meshes
 *
 * Named layers become application-specific attributes: "density" is
 * written as `_DENSITY`, with a number after it when two names give the
 * same.  Off by default.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_gltf_writer_set_export_layers (LrgGltfWriter *self,
                                        gboolean       export_layers);

/**
 * lrg_gltf_writer_get_export_layers:
 * @self: an #LrgGltfWriter
 *
 * Returns: whether named layers are written
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gltf_writer_get_export_layers (LrgGltfWriter *self);

/**
 * lrg_gltf_writer_set_nearest_filter:
 * @self: an #LrgGltfWriter
 * @nearest: %TRUE for hard texels (pixel art), %FALSE for smooth ones
 *   with mipmaps (the default)
 *
 * Sets the sampler every texture of the file uses.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_gltf_writer_set_nearest_filter (LrgGltfWriter *self,
                                         gboolean       nearest);

/**
 * lrg_gltf_writer_get_nearest_filter:
 * @self: an #LrgGltfWriter
 *
 * Returns: whether textures are sampled without smoothing
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gltf_writer_get_nearest_filter (LrgGltfWriter *self);

/* ==========================================================================
 * Content
 * ========================================================================== */

/**
 * lrg_gltf_writer_add_mesh:
 * @self: an #LrgGltfWriter
 * @name: (nullable): name of the mesh and its node, %NULL for "mesh_N"
 * @mesh: the mesh (copied)
 * @matrix: (array fixed-size=16) (nullable): where its node stands
 *   (column-major; ignored by readers when the mesh is skinned), %NULL for
 *   the origin
 *
 * Adds a mesh.  Each submesh becomes a primitive with the material of its
 * slot (lrg_gltf_writer_set_material()).  A mesh without normals gets
 * smooth or flat ones, see lrg_mesh_data_set_smooth().
 *
 * glTF has no sheared nodes: a @matrix that is not a translation, rotation
 * and scale is put into the vertices.
 *
 * Returns: the index of the mesh in this writer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_gltf_writer_add_mesh (LrgGltfWriter     *self,
                                const gchar       *name,
                                const LrgMeshData *mesh,
                                const gfloat      *matrix);

/**
 * lrg_gltf_writer_add_instance:
 * @self: an #LrgGltfWriter
 * @mesh: a mesh index
 * @name: (nullable): name of the node, %NULL to number it after the mesh
 * @matrix: (array fixed-size=16) (nullable): where the copy stands
 *
 * Places a mesh once more without storing it twice, unless @matrix is
 * sheared: such a copy needs vertices of its own.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_gltf_writer_add_instance (LrgGltfWriter *self,
                                   guint          mesh,
                                   const gchar   *name,
                                   const gfloat  *matrix);

/**
 * lrg_gltf_writer_add_entity:
 * @self: an #LrgGltfWriter
 * @entity: an entity
 * @detail: how finely grooms are written
 *
 * Adds what an entity and its visible children draw, placed relative to that
 * entity: mesh renderers (a mesh from code, a built-in shape or a loaded
 * model) with their slot materials, and every layer of a groom with its
 * material.  The cards of %LRG_GROOM_DETAIL_CARD get their texture, also
 * without a window.  %LRG_GROOM_DETAIL_FULL makes very large files.
 *
 * Meshes are named after their entity, coats after the layer.  Left out:
 * mesh files nobody has loaded, skinned models and every other component.
 *
 * Returns: the number of meshes added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_gltf_writer_add_entity (LrgGltfWriter  *self,
                                  LrgEntity3D    *entity,
                                  LrgGroomDetail  detail);

/**
 * lrg_gltf_writer_set_material:
 * @self: an #LrgGltfWriter
 * @mesh: a mesh index
 * @slot: a material slot of the mesh
 * @material: (nullable): the material, %NULL for a plain one named after
 *   the slot (white, not metallic, roughness 0.5)
 *
 * Sets the material of a slot.  One material may serve many slots and
 * meshes; it is written once.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_gltf_writer_set_material (LrgGltfWriter *self,
                                   guint          mesh,
                                   guint          slot,
                                   LrgMaterial   *material);

/**
 * lrg_gltf_writer_set_material_image:
 * @self: an #LrgGltfWriter
 * @material: a material
 * @slot: a texture slot
 * @image: (nullable): the image, %NULL to use the material's own again
 *
 * Gives a texture slot an image from memory, such as one made by
 * #LrgMeshPainter or #LrgMeshBaker.  It wins over the material's texture.
 * The image is read when the file is made.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_gltf_writer_set_material_image (LrgGltfWriter   *self,
                                         LrgMaterial     *material,
                                         LrgMaterialSlot  slot,
                                         GrlImage        *image);

/**
 * lrg_gltf_writer_add_skeleton:
 * @self: an #LrgGltfWriter
 * @skeleton: the skeleton
 *
 * Adds a skeleton: a node per bone in its bind pose, and a skin with the
 * inverse bind matrices (computed when the skeleton has none).
 *
 * Returns: the index of the skeleton in this writer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_gltf_writer_add_skeleton (LrgGltfWriter *self,
                                    LrgSkeleton   *skeleton);

/**
 * lrg_gltf_writer_set_mesh_skeleton:
 * @self: an #LrgGltfWriter
 * @mesh: a mesh index; the mesh must have joints and weights
 * @skeleton: a skeleton index, or -1 for none
 *
 * Binds a mesh to a skeleton.  The mesh's joints are bone indices
 * (lrg_bone_get_index()).  Without a skeleton the joints and weights are
 * not written.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_gltf_writer_set_mesh_skeleton (LrgGltfWriter *self,
                                        guint          mesh,
                                        gint           skeleton);

/**
 * lrg_gltf_writer_set_mesh_morph_targets:
 * @self: an #LrgGltfWriter
 * @mesh: a mesh index
 * @targets: (nullable): blend shapes with one entry per vertex of the mesh
 *
 * Gives a mesh morph targets.
 *
 * Returns: %FALSE (nothing changed) when the vertex counts differ
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gltf_writer_set_mesh_morph_targets (LrgGltfWriter   *self,
                                                 guint            mesh,
                                                 LrgMorphTargets *targets);

/**
 * lrg_gltf_writer_add_clip:
 * @self: an #LrgGltfWriter
 * @clip: the clip
 * @skeleton: index of the skeleton its tracks name bones of, or -1 when
 *   they name mesh nodes only
 *
 * Adds an animation.  A track moves the bone of @skeleton with its name,
 * otherwise the mesh node with that name; morph weight channels go to the
 * mesh with their target's name.  Interpolation is kept exactly.  Tracks
 * nothing in the file answers to are left out and counted, see
 * lrg_gltf_writer_get_n_skipped_tracks(); so are those of a mesh node
 * placed with a sheared matrix, which its vertices then hold, and a second
 * one for the same node.  Events have no place in glTF.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_gltf_writer_add_clip (LrgGltfWriter    *self,
                               LrgAnimationClip *clip,
                               gint              skeleton);

/**
 * lrg_gltf_writer_get_n_skipped_tracks:
 * @self: an #LrgGltfWriter
 *
 * Returns: how many clip tracks and weight channels the last save left out
 *   because no node has their name, or the node is taken or sheared
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_gltf_writer_get_n_skipped_tracks (LrgGltfWriter *self);

/* ==========================================================================
 * Output
 * ========================================================================== */

/**
 * lrg_gltf_writer_to_glb:
 * @self: an #LrgGltfWriter
 * @error: (nullable): return location for a #GError
 *
 * Makes a GLB in memory.
 *
 * Errors are #LrgMeshDataError: a mesh without triangles, with a bad
 * index or a value that is not finite, a joint without bone, a texture
 * that cannot be found or read, or more than 4 GiB of data.
 *
 * Returns: (transfer full) (nullable): the file
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_gltf_writer_to_glb (LrgGltfWriter  *self,
                                 GError        **error);

/**
 * lrg_gltf_writer_save:
 * @self: an #LrgGltfWriter
 * @path: (type filename): a file ending in .glb or .gltf
 * @error: (nullable): return location for a #GError
 *
 * Writes the file.  "duck.gltf" comes with "duck.bin" and its images
 * "duck_0.png", ... in the same directory; a GLB holds everything.
 *
 * Only @path itself is replaced, and files an earlier save to @path made
 * and nobody changed since (the .gltf notes their checksums).  A PNG or
 * JPEG texture that is in the directory already is used where it is; when
 * a name belongs to another file, the new one gets a number ("duck_1.bin",
 * "duck_0_1.png").
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gltf_writer_save (LrgGltfWriter  *self,
                               const gchar    *path,
                               GError        **error);

/* ==========================================================================
 * Short cuts
 * ========================================================================== */

/**
 * lrg_mesh_data_save_gltf:
 * @self: an #LrgMeshData
 * @path: (type filename): a file ending in .glb or .gltf
 * @error: (nullable): return location for a #GError
 *
 * Writes one mesh with plain materials.  Use an #LrgGltfWriter for
 * anything more.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_save_gltf (const LrgMeshData  *self,
                                  const gchar        *path,
                                  GError            **error);

/**
 * lrg_mesh_data_new_from_gltf_geometry:
 * @geometry: a glTF file that was read
 * @error: (nullable): return location for a #GError
 *
 * Joins every primitive of the scene into one mesh in scene space, without
 * a window: positions, normals, uv and colours (which are linear in the
 * file and stay so).  Each primitive is a submesh named after its node,
 * with the file's material index as slot and the material's name as slot
 * name; primitives without a material share an unnamed slot after those.
 * Skins are not read here; see #LrgGltfAnimation.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL without
 *   triangles
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_from_gltf_geometry (LrgGltfGeometry  *geometry,
                                                    GError          **error);

G_END_DECLS
