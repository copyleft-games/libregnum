/* lrg-voxel-model.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelModel - a voxel art asset: named parts (each an #LrgVoxelVolume
 * of palette indices placed at an integer offset, with a pivot, a parent
 * part, an optional bone name, optional flipbook frames and an optional
 * per-voxel bone layer) sharing one #LrgVoxelPalette. Models load from
 * and save to the native .rvoxel format (a YAML header and a binary
 * sidecar), MagicaVoxel .vox and Qubicle .qb; the voxelizer builds them
 * from triangle meshes and #LrgVoxelRig binds them to skeletons.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-volume.h"
#include "lrg-voxel-palette.h"
#include "lrg-voxel-mesher.h"
#include "lrg-voxel-mesh-data.h"

G_BEGIN_DECLS

/**
 * LRG_VOXEL_MODEL_MAX_PARTS:
 *
 * The most parts a model holds (1024).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_MODEL_MAX_PARTS (1024)

/**
 * LRG_VOXEL_MODEL_MAX_FRAMES:
 *
 * The most flipbook frames a part holds (1024).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_MODEL_MAX_FRAMES (1024)

/**
 * LRG_VOXEL_MODEL_NO_BONE:
 *
 * The bone-layer value of a voxel that no bone owns (255). Such voxels
 * follow the part's bone, or bone 0.
 *
 * Since: 0.15
 */
#define LRG_VOXEL_MODEL_NO_BONE (255)

#define LRG_TYPE_VOXEL_MODEL (lrg_voxel_model_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelModel, lrg_voxel_model, LRG, VOXEL_MODEL, GObject)

/**
 * lrg_voxel_model_new:
 *
 * Creates an empty model with the default palette
 * (lrg_voxel_palette_new()) and a voxel size of 1/16.
 *
 * Returns: (transfer full): a new #LrgVoxelModel
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelModel *
lrg_voxel_model_new (void);

/**
 * lrg_voxel_model_copy:
 * @self: an #LrgVoxelModel
 *
 * Deep copy: parts, frames, bone layers and the palette are copied.
 *
 * Returns: (transfer full): the copy
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelModel *
lrg_voxel_model_copy (LrgVoxelModel *self);

/**
 * lrg_voxel_model_get_name:
 * @self: an #LrgVoxelModel
 *
 * Returns: (transfer none) (nullable): the model's name
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_voxel_model_get_name (LrgVoxelModel *self);

/**
 * lrg_voxel_model_set_name:
 * @self: an #LrgVoxelModel
 * @name: (nullable): a name
 *
 * Sets the model's name.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_model_set_name (LrgVoxelModel *self,
                          const gchar   *name);

/**
 * lrg_voxel_model_get_palette:
 * @self: an #LrgVoxelModel
 *
 * The palette the parts' voxel ids index. Changing it changes how the
 * model meshes from then on.
 *
 * Returns: (transfer none): the palette
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelPalette *
lrg_voxel_model_get_palette (LrgVoxelModel *self);

/**
 * lrg_voxel_model_set_palette:
 * @self: an #LrgVoxelModel
 * @palette: the new palette (referenced)
 *
 * Replaces the palette.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_model_set_palette (LrgVoxelModel   *self,
                             LrgVoxelPalette *palette);

/**
 * lrg_voxel_model_get_voxel_size:
 * @self: an #LrgVoxelModel
 *
 * Returns: the edge length of one voxel in world units
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_model_get_voxel_size (LrgVoxelModel *self);

/**
 * lrg_voxel_model_set_voxel_size:
 * @self: an #LrgVoxelModel
 * @size: the edge length of one voxel in world units (> 0)
 *
 * Sets the scale lrg_voxel_model_mesh() and #LrgVoxelRig apply. Part
 * offsets and pivots stay in voxel units.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_model_set_voxel_size (LrgVoxelModel *self,
                                gfloat         size);

/**
 * lrg_voxel_model_add_part:
 * @self: an #LrgVoxelModel
 * @name: (nullable): the part's name (%NULL: "part-N")
 * @volume: frame 0 of the part (referenced, not copied)
 * @offset_x: X of the volume's cell (0, 0, 0) in model voxel units
 * @offset_y: Y of that cell
 * @offset_z: Z of that cell
 *
 * Adds a part with no parent, no bone and its pivot at the centre of its
 * volume. Names need not be unique, but lrg_voxel_model_find_part()
 * returns the first match.
 *
 * Returns: the new part's index, or -1 when the model already holds
 *   %LRG_VOXEL_MODEL_MAX_PARTS parts
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gint
lrg_voxel_model_add_part (LrgVoxelModel  *self,
                          const gchar    *name,
                          LrgVoxelVolume *volume,
                          gint            offset_x,
                          gint            offset_y,
                          gint            offset_z);

/**
 * lrg_voxel_model_remove_part:
 * @self: an #LrgVoxelModel
 * @part: a part index
 *
 * Removes a part. Later parts move down one index; parents that named a
 * later part are renumbered and children of the removed part become
 * roots.
 *
 * Returns: %FALSE when @part is out of range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_model_remove_part (LrgVoxelModel *self,
                             guint          part);

/**
 * lrg_voxel_model_get_part_count:
 * @self: an #LrgVoxelModel
 *
 * Returns: the number of parts
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_model_get_part_count (LrgVoxelModel *self);

/**
 * lrg_voxel_model_find_part:
 * @self: an #LrgVoxelModel
 * @name: a part name
 *
 * Returns: the first part with this name, or -1
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gint
lrg_voxel_model_find_part (LrgVoxelModel *self,
                           const gchar   *name);

/**
 * lrg_voxel_model_get_part_name:
 * @self: an #LrgVoxelModel
 * @part: a part index
 *
 * Returns: (transfer none) (nullable): the part's name, or %NULL when
 *   @part is out of range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_voxel_model_get_part_name (LrgVoxelModel *self,
                               guint          part);

/**
 * lrg_voxel_model_set_part_name:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @name: the new name
 *
 * Renames a part.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_model_set_part_name (LrgVoxelModel *self,
                               guint          part,
                               const gchar   *name);

/**
 * lrg_voxel_model_get_part_volume:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @frame: a frame index (frames past the part's last repeat its last)
 *
 * Returns: (transfer none) (nullable): the part's volume at @frame, or
 *   %NULL when @part is out of range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelVolume *
lrg_voxel_model_get_part_volume (LrgVoxelModel *self,
                                 guint          part,
                                 guint          frame);

/**
 * lrg_voxel_model_set_part_volume:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @frame: an existing frame index
 * @volume: the replacement (referenced)
 *
 * Replaces one frame of a part. Replacing frame 0 with a volume of
 * another size drops the part's bone layer.
 *
 * Returns: %FALSE when @part or @frame is out of range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_model_set_part_volume (LrgVoxelModel  *self,
                                 guint           part,
                                 guint           frame,
                                 LrgVoxelVolume *volume);

/**
 * lrg_voxel_model_add_part_frame:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @volume: the frame's volume (referenced)
 *
 * Appends a flipbook frame to a part. Frames of one part may differ in
 * size; they share the part's offset.
 *
 * Returns: the new frame's index, or -1 when @part is out of range or
 *   the part is full
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gint
lrg_voxel_model_add_part_frame (LrgVoxelModel  *self,
                                guint           part,
                                LrgVoxelVolume *volume);

/**
 * lrg_voxel_model_get_part_frame_count:
 * @self: an #LrgVoxelModel
 * @part: a part index
 *
 * Returns: the part's frame count (at least 1), or 0 when @part is out
 *   of range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_model_get_part_frame_count (LrgVoxelModel *self,
                                      guint          part);

/**
 * lrg_voxel_model_get_frame_count:
 * @self: an #LrgVoxelModel
 *
 * Returns: the largest frame count of any part (0 without parts)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_model_get_frame_count (LrgVoxelModel *self);

/**
 * lrg_voxel_model_get_part_offset:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @out_offset: (out caller-allocates) (array fixed-size=3): the offset
 *
 * Gets where the part's volume sits in model voxel units.
 *
 * Returns: %FALSE when @part is out of range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_model_get_part_offset (LrgVoxelModel *self,
                                 guint          part,
                                 gint          *out_offset);

/**
 * lrg_voxel_model_set_part_offset:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @x: X offset
 * @y: Y offset
 * @z: Z offset
 *
 * Moves a part (its pivot does not move).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_model_set_part_offset (LrgVoxelModel *self,
                                 guint          part,
                                 gint           x,
                                 gint           y,
                                 gint           z);

/**
 * lrg_voxel_model_get_part_pivot:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @out_pivot: (out caller-allocates) (array fixed-size=3): the pivot
 *
 * Gets the point the part rotates about, in model voxel units. A rig
 * built from parts (lrg_voxel_rig_build_skeleton()) puts the part's
 * bone there.
 *
 * Returns: %FALSE when @part is out of range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_model_get_part_pivot (LrgVoxelModel *self,
                                guint          part,
                                gfloat        *out_pivot);

/**
 * lrg_voxel_model_set_part_pivot:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @x: X in model voxel units
 * @y: Y
 * @z: Z
 *
 * Sets the part's pivot.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_model_set_part_pivot (LrgVoxelModel *self,
                                guint          part,
                                gfloat         x,
                                gfloat         y,
                                gfloat         z);

/**
 * lrg_voxel_model_get_part_parent:
 * @self: an #LrgVoxelModel
 * @part: a part index
 *
 * Returns: the parent part's index, or -1 for a root (or out of range)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gint
lrg_voxel_model_get_part_parent (LrgVoxelModel *self,
                                 guint          part);

/**
 * lrg_voxel_model_set_part_parent:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @parent: the parent part, or -1 for none
 *
 * Sets the part hierarchy rigs follow. A parent that would make a cycle
 * (or names a missing part) is refused.
 *
 * Returns: %TRUE when the parent was set
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_model_set_part_parent (LrgVoxelModel *self,
                                 guint          part,
                                 gint           parent);

/**
 * lrg_voxel_model_get_part_bone:
 * @self: an #LrgVoxelModel
 * @part: a part index
 *
 * Returns: (transfer none) (nullable): the bone name the part follows,
 *   or %NULL (then rigs match the part's own name)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_voxel_model_get_part_bone (LrgVoxelModel *self,
                               guint          part);

/**
 * lrg_voxel_model_set_part_bone:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @bone: (nullable): a bone name
 *
 * Names the skeleton bone the part follows when rigged.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_model_set_part_bone (LrgVoxelModel *self,
                               guint          part,
                               const gchar   *bone);

/**
 * lrg_voxel_model_get_part_bone_layer:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @out_len: (out) (optional): the layer's length (frame 0's cell count)
 *
 * The per-voxel bone layer of frame 0: one skeleton bone index per cell
 * (x + size_x * (y + size_y * z)), %LRG_VOXEL_MODEL_NO_BONE where no
 * bone was painted.
 *
 * Returns: (transfer none) (nullable) (array length=out_len): the layer,
 *   or %NULL when the part has none
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const guint8 *
lrg_voxel_model_get_part_bone_layer (LrgVoxelModel *self,
                                     guint          part,
                                     gsize         *out_len);

/**
 * lrg_voxel_model_set_part_bone_layer:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @layer: (array length=len) (nullable): one bone index per cell of
 *   frame 0, or %NULL to drop the layer
 * @len: the layer's length
 *
 * Copies a per-voxel bone layer in.
 *
 * Returns: %FALSE when @part is out of range or @len is not frame 0's
 *   cell count
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_model_set_part_bone_layer (LrgVoxelModel *self,
                                     guint          part,
                                     const guint8  *layer,
                                     gsize          len);

/**
 * lrg_voxel_model_set_voxel_bone:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @x: cell X in the part's volume
 * @y: cell Y
 * @z: cell Z
 * @bone: a bone index, or %LRG_VOXEL_MODEL_NO_BONE
 *
 * Paints one cell of the bone layer, creating the layer (all
 * %LRG_VOXEL_MODEL_NO_BONE) on first use.
 *
 * Returns: %FALSE when the part or cell is out of range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_model_set_voxel_bone (LrgVoxelModel *self,
                                guint          part,
                                gint           x,
                                gint           y,
                                gint           z,
                                guint8         bone);

/**
 * lrg_voxel_model_get_bounds:
 * @self: an #LrgVoxelModel
 * @frame: a frame index
 * @out_min: (out caller-allocates) (array fixed-size=3): first cell
 * @out_max: (out caller-allocates) (array fixed-size=3): one past the
 *   last cell
 *
 * The box around every non-air voxel of every part at @frame, in model
 * voxel units.
 *
 * Returns: %FALSE when the model has no solid voxel
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_model_get_bounds (LrgVoxelModel *self,
                            guint          frame,
                            gint          *out_min,
                            gint          *out_max);

/**
 * lrg_voxel_model_count_voxels:
 * @self: an #LrgVoxelModel
 * @frame: a frame index
 *
 * Returns: the number of non-air voxels in every part at @frame
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gsize
lrg_voxel_model_count_voxels (LrgVoxelModel *self,
                              guint          frame);

/**
 * lrg_voxel_model_flatten:
 * @self: an #LrgVoxelModel
 * @frame: a frame index
 * @out_offset: (out caller-allocates) (array fixed-size=3) (optional):
 *   where the result's cell (0, 0, 0) sits in model voxel units
 *
 * Merges every part at @frame into one volume trimmed to the content
 * (later parts win overlaps). Use it to stamp a model into a world
 * (lrg_voxel_noise_generator_add_stamp(), lrg_voxel_volume_paste()) once
 * its palette indices map onto block ids.
 *
 * Returns: (transfer full) (nullable): the volume, or %NULL when the
 *   model has no solid voxel
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelVolume *
lrg_voxel_model_flatten (LrgVoxelModel *self,
                         guint          frame,
                         gint          *out_offset);

/**
 * lrg_voxel_model_get_registry:
 * @self: an #LrgVoxelModel
 *
 * The block registry built from the palette
 * (lrg_voxel_palette_to_registry()), cached until the palette changes.
 *
 * Returns: (transfer none): the registry
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelBlockRegistry *
lrg_voxel_model_get_registry (LrgVoxelModel *self);

/**
 * lrg_voxel_model_mesh_part:
 * @self: an #LrgVoxelModel
 * @part: a part index
 * @frame: a frame index
 * @mesher: (nullable): a mesher reading the model's registry, or %NULL
 *   for a default one (greedy, ambient occlusion)
 * @opaque: mesh receiving opaque and cutout faces (appended)
 * @transparent: (nullable): mesh receiving transparent faces, or %NULL
 *   to put them in @opaque
 *
 * Meshes one part in model space: positions are (part offset + cell) x
 * voxel size, so parts mesh separately and still line up.
 *
 * Returns: %FALSE when @part is out of range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_model_mesh_part (LrgVoxelModel    *self,
                           guint             part,
                           guint             frame,
                           LrgVoxelMesher   *mesher,
                           LrgVoxelMeshData *opaque,
                           LrgVoxelMeshData *transparent);

/**
 * lrg_voxel_model_mesh:
 * @self: an #LrgVoxelModel
 * @frame: a frame index
 * @mesher: (nullable): as lrg_voxel_model_mesh_part()
 * @opaque: mesh receiving opaque faces (appended)
 * @transparent: (nullable): mesh receiving transparent faces
 *
 * Meshes the whole model at @frame, flattened first, so faces between
 * touching parts are culled. For a static prop give the result to
 * lrg_voxel_mesh_data_add_to_static_batch() or
 * lrg_voxel_mesh_data_create_grl_mesh().
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_model_mesh (LrgVoxelModel    *self,
                      guint             frame,
                      LrgVoxelMesher   *mesher,
                      LrgVoxelMeshData *opaque,
                      LrgVoxelMeshData *transparent);

/**
 * lrg_voxel_model_checksum:
 * @self: an #LrgVoxelModel
 *
 * FNV-1a 64 over the parts (names, offsets, pivots, parents, bones,
 * frames, bone layers), the voxel size and the palette.
 *
 * Returns: the checksum
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_model_checksum (LrgVoxelModel *self);

/**
 * lrg_voxel_model_new_from_file:
 * @path: (type filename): a .rvoxel, .vox or .qb file
 * @error: return location for a #GError
 *
 * Loads a model, choosing the format from the extension (case
 * ignored). A .rvoxel file reads its binary sidecar from beside it.
 *
 * Returns: (transfer full) (nullable): the model, or %NULL with
 *   %LRG_VOXEL_ERROR set
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelModel *
lrg_voxel_model_new_from_file (const gchar  *path,
                               GError      **error);

/**
 * lrg_voxel_model_save_to_file:
 * @self: an #LrgVoxelModel
 * @path: (type filename): a .rvoxel, .vox or .qb path
 * @error: return location for a #GError
 *
 * Saves the model, choosing the format from the extension. .rvoxel
 * writes "NAME.rvoxel" and "NAME.rvoxel.bin" and keeps everything;
 * .vox and .qb keep what those formats can hold (see their pages).
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_model_save_to_file (LrgVoxelModel  *self,
                              const gchar    *path,
                              GError        **error);

/**
 * lrg_voxel_model_new_from_rvoxel_data:
 * @header: the .rvoxel YAML text
 * @header_len: its length, or -1 when NUL-terminated
 * @body: the sidecar's bytes
 * @error: return location for a #GError
 *
 * Parses a model from an in-memory .rvoxel pair. Every count, size and
 * index is checked: bad input fails with %LRG_VOXEL_ERROR_PARSE (YAML)
 * or %LRG_VOXEL_ERROR_CORRUPT (body), never crashes.
 *
 * Returns: (transfer full) (nullable): the model, or %NULL on error
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelModel *
lrg_voxel_model_new_from_rvoxel_data (const gchar  *header,
                                      gssize        header_len,
                                      GBytes       *body,
                                      GError      **error);

/**
 * lrg_voxel_model_to_rvoxel_data:
 * @self: an #LrgVoxelModel
 * @sidecar_name: the file name the header names as its body
 *   ("knight.rvoxel.bin")
 * @out_body: (out) (transfer full): the sidecar's bytes
 *
 * Serialises the model as a .rvoxel pair.
 *
 * Returns: (transfer full): the YAML header
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_voxel_model_to_rvoxel_data (LrgVoxelModel  *self,
                                const gchar    *sidecar_name,
                                GBytes        **out_body);

G_END_DECLS
