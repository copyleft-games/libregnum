/* lrg-voxel-types.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shared constants, enumerations, the error domain and the coordinate
 * helpers of the voxel module (worlds, chunks, models, meshers).
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"

G_BEGIN_DECLS

/**
 * LRG_VOXEL_AIR:
 *
 * The voxel id of empty space. Every other id names a block of an
 * #LrgVoxelBlockRegistry (or a palette entry of an #LrgVoxelPalette).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_AIR (0)

/**
 * LRG_VOXEL_MAX_ID:
 *
 * The largest voxel id (ids are 16 bits).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_MAX_ID (65535)

/**
 * LRG_VOXEL_CHUNK_SHIFT:
 *
 * log2 of %LRG_VOXEL_CHUNK_SIZE.
 *
 * Since: 0.15
 */
#define LRG_VOXEL_CHUNK_SHIFT (5)

/**
 * LRG_VOXEL_CHUNK_SIZE:
 *
 * Edge length of an #LrgVoxelChunk in voxels (32).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_CHUNK_SIZE (32)

/**
 * LRG_VOXEL_CHUNK_MASK:
 *
 * %LRG_VOXEL_CHUNK_SIZE - 1: masks a world coordinate to its local one.
 *
 * Since: 0.15
 */
#define LRG_VOXEL_CHUNK_MASK (31)

/**
 * LRG_VOXEL_CHUNK_VOLUME:
 *
 * Voxels in one chunk (32 x 32 x 32 = 32768).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_CHUNK_VOLUME (32768)

/**
 * LRG_VOXEL_LIGHT_MAX:
 *
 * The brightest light level of the flood-fill lighting (4 bits per
 * channel: 0..15).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_LIGHT_MAX (15)

/**
 * LRG_VOXEL_DENSITY_ISO:
 *
 * The density at which the smooth surface lies: a density channel value
 * at or above it is inside, below it outside (0..255 storage).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_DENSITY_ISO (128)

/**
 * LRG_VOXEL_ERROR:
 *
 * Error domain of the voxel module. Errors use #LrgVoxelError codes.
 *
 * Since: 0.15
 */
#define LRG_VOXEL_ERROR (lrg_voxel_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_voxel_error_quark (void);

/**
 * LrgVoxelError:
 * @LRG_VOXEL_ERROR_FAILED: generic failure
 * @LRG_VOXEL_ERROR_INVALID_ARGUMENT: an argument is out of range
 * @LRG_VOXEL_ERROR_CORRUPT: serialized data is truncated, inconsistent or
 *   fails its checksum
 * @LRG_VOXEL_ERROR_VERSION: serialized data has an unsupported format
 *   version
 * @LRG_VOXEL_ERROR_PARSE: a text document (YAML) is malformed or has a
 *   value of the wrong type
 * @LRG_VOXEL_ERROR_IO: a file could not be read or written
 * @LRG_VOXEL_ERROR_UNSUPPORTED: the input uses a feature this reader
 *   does not implement
 * @LRG_VOXEL_ERROR_STALE: an edit was made against an older revision of
 *   a chunk than the current one
 * @LRG_VOXEL_ERROR_UNKNOWN_BLOCK: saved data names a block the running
 *   registry does not have (strict name remapping, since 0.19)
 *
 * Error codes of %LRG_VOXEL_ERROR.
 *
 * Since: 0.15
 */
typedef enum
{
	LRG_VOXEL_ERROR_FAILED,
	LRG_VOXEL_ERROR_INVALID_ARGUMENT,
	LRG_VOXEL_ERROR_CORRUPT,
	LRG_VOXEL_ERROR_VERSION,
	LRG_VOXEL_ERROR_PARSE,
	LRG_VOXEL_ERROR_IO,
	LRG_VOXEL_ERROR_UNSUPPORTED,
	LRG_VOXEL_ERROR_STALE,
	LRG_VOXEL_ERROR_UNKNOWN_BLOCK
} LrgVoxelError;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VOXEL_ERROR (lrg_voxel_error_get_type ())

/**
 * LrgVoxelFace:
 * @LRG_VOXEL_FACE_POS_X: the +X face
 * @LRG_VOXEL_FACE_NEG_X: the -X face
 * @LRG_VOXEL_FACE_POS_Y: the +Y face (top)
 * @LRG_VOXEL_FACE_NEG_Y: the -Y face (bottom)
 * @LRG_VOXEL_FACE_POS_Z: the +Z face
 * @LRG_VOXEL_FACE_NEG_Z: the -Z face
 * @LRG_VOXEL_FACE_NONE: no face (a ray that starts inside a voxel)
 *
 * The six faces of a voxel cell, in the order meshers and the block
 * registry's per-face tiles use.
 *
 * Since: 0.15
 */
typedef enum
{
	LRG_VOXEL_FACE_POS_X,
	LRG_VOXEL_FACE_NEG_X,
	LRG_VOXEL_FACE_POS_Y,
	LRG_VOXEL_FACE_NEG_Y,
	LRG_VOXEL_FACE_POS_Z,
	LRG_VOXEL_FACE_NEG_Z,
	LRG_VOXEL_FACE_NONE
} LrgVoxelFace;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_face_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VOXEL_FACE (lrg_voxel_face_get_type ())

/**
 * LrgVoxelRenderMode:
 * @LRG_VOXEL_RENDER_OPAQUE: a solid, fully opaque block; hides the faces
 *   of every neighbour
 * @LRG_VOXEL_RENDER_CUTOUT: alpha-tested (leaves, grates): drawn in the
 *   opaque pass, never hides a neighbour's face
 * @LRG_VOXEL_RENDER_TRANSPARENT: blended (glass, ice): drawn after the
 *   opaque pass; faces between two voxels of the same id are culled
 * @LRG_VOXEL_RENDER_LIQUID: blended like transparent, top face lowered
 *   slightly; not collidable by default
 * @LRG_VOXEL_RENDER_INVISIBLE: never meshed (barriers, light sources
 *   drawn by something else)
 *
 * How a block is meshed and drawn.
 *
 * Since: 0.15
 */
typedef enum
{
	LRG_VOXEL_RENDER_OPAQUE,
	LRG_VOXEL_RENDER_CUTOUT,
	LRG_VOXEL_RENDER_TRANSPARENT,
	LRG_VOXEL_RENDER_LIQUID,
	LRG_VOXEL_RENDER_INVISIBLE
} LrgVoxelRenderMode;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_render_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VOXEL_RENDER_MODE (lrg_voxel_render_mode_get_type ())

/**
 * LrgVoxelShape:
 * @LRG_VOXEL_SHAPE_CUBE: a full cube: six faces, culled against
 *   neighbours and merged by the greedy mesher
 * @LRG_VOXEL_SHAPE_CROSS: two vertical quads along the cell's diagonals,
 *   each drawn from both sides (flowers, tall grass, crops, saplings,
 *   mushrooms). A cross block never hides a neighbour's face, never
 *   darkens a neighbour's corners, is never merged, is open for
 *   visibility culling and is left out of level-of-detail meshes
 * @LRG_VOXEL_SHAPE_BOXES: a few textured axis-aligned boxes inside the
 *   cell (lamps, posts, tables, rails; since 0.31, see
 *   lrg_voxel_block_registry_set_boxes()). A box block never hides or
 *   darkens a neighbour's faces, is never merged, lets light through, is
 *   open for visibility culling, is left out of level-of-detail meshes,
 *   and collides and stops rays only where its boxes are
 *
 * The geometry the blocky mesher builds for a block. Cubes and crosses
 * collide and stop rays as whole cells (by the collidable flag); box
 * blocks by their boxes.
 *
 * Since: 0.23
 */
typedef enum
{
	LRG_VOXEL_SHAPE_CUBE = 0,
	LRG_VOXEL_SHAPE_CROSS,
	LRG_VOXEL_SHAPE_BOXES
} LrgVoxelShape;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_shape_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VOXEL_SHAPE (lrg_voxel_shape_get_type ())

/**
 * LrgVoxelMaterialKind:
 * @LRG_VOXEL_MATERIAL_DIFFUSE: plain diffuse surface
 * @LRG_VOXEL_MATERIAL_METAL: metallic surface (uses the metallic and
 *   roughness values)
 * @LRG_VOXEL_MATERIAL_GLASS: transparent surface (meshed in the
 *   transparent pass)
 * @LRG_VOXEL_MATERIAL_EMIT: light-emitting surface (glows; emits block
 *   light scaled by its emission)
 *
 * The material class of a palette entry, as MagicaVoxel `MATL` chunks
 * describe them.
 *
 * Since: 0.15
 */
typedef enum
{
	LRG_VOXEL_MATERIAL_DIFFUSE,
	LRG_VOXEL_MATERIAL_METAL,
	LRG_VOXEL_MATERIAL_GLASS,
	LRG_VOXEL_MATERIAL_EMIT
} LrgVoxelMaterialKind;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_material_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VOXEL_MATERIAL_KIND (lrg_voxel_material_kind_get_type ())

/**
 * lrg_voxel_floor_div:
 * @value: a coordinate
 * @shift: log2 of the divisor
 *
 * Divides @value by 2^@shift rounding towards negative infinity, so -1
 * lies in chunk -1, not chunk 0.
 *
 * Returns: floor (@value / 2^@shift)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gint
lrg_voxel_floor_div (gint  value,
                     guint shift);

/**
 * lrg_voxel_world_to_chunk:
 * @x: world voxel X
 * @y: world voxel Y
 * @z: world voxel Z
 * @out_cx: (out) (optional): chunk X
 * @out_cy: (out) (optional): chunk Y
 * @out_cz: (out) (optional): chunk Z
 * @out_lx: (out) (optional): local X in 0..31
 * @out_ly: (out) (optional): local Y in 0..31
 * @out_lz: (out) (optional): local Z in 0..31
 *
 * Splits a world voxel coordinate into the coordinate of its chunk and
 * its position inside that chunk. Negative coordinates are handled with
 * floor division.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_to_chunk (gint  x,
                          gint  y,
                          gint  z,
                          gint *out_cx,
                          gint *out_cy,
                          gint *out_cz,
                          gint *out_lx,
                          gint *out_ly,
                          gint *out_lz);

/**
 * lrg_voxel_chunk_key:
 * @cx: chunk X, in -2^20 .. 2^20-1
 * @cy: chunk Y, in -2^20 .. 2^20-1
 * @cz: chunk Z, in -2^20 .. 2^20-1
 *
 * Packs a chunk coordinate into one 64-bit key (21 bits per axis), the
 * key #LrgVoxelWorld and #LrgVoxelRegionStore index chunks by. Values
 * outside the range wrap; lrg_voxel_chunk_coord_is_valid() checks them.
 *
 * Returns: the packed key
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gint64
lrg_voxel_chunk_key (gint cx,
                     gint cy,
                     gint cz);

/**
 * lrg_voxel_chunk_key_unpack:
 * @key: a key from lrg_voxel_chunk_key()
 * @out_cx: (out) (optional): chunk X
 * @out_cy: (out) (optional): chunk Y
 * @out_cz: (out) (optional): chunk Z
 *
 * Inverse of lrg_voxel_chunk_key().
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_key_unpack (gint64  key,
                            gint   *out_cx,
                            gint   *out_cy,
                            gint   *out_cz);

/**
 * lrg_voxel_chunk_coord_is_valid:
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Returns: %TRUE when every axis fits the 21-bit range of
 *   lrg_voxel_chunk_key()
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_chunk_coord_is_valid (gint cx,
                                gint cy,
                                gint cz);

/**
 * lrg_voxel_face_get_normal:
 * @face: an #LrgVoxelFace other than %LRG_VOXEL_FACE_NONE
 * @out_nx: (out): normal X (-1, 0 or 1)
 * @out_ny: (out): normal Y
 * @out_nz: (out): normal Z
 *
 * Gets the outward unit normal of a face; all zero for
 * %LRG_VOXEL_FACE_NONE.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_face_get_normal (LrgVoxelFace  face,
                           gint         *out_nx,
                           gint         *out_ny,
                           gint         *out_nz);

/**
 * lrg_voxel_face_opposite:
 * @face: an #LrgVoxelFace
 *
 * Returns: the face on the other side (+X <-> -X, ...); %LRG_VOXEL_FACE_NONE
 *   stays itself
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelFace
lrg_voxel_face_opposite (LrgVoxelFace face);

G_END_DECLS
