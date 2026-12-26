/* lrg-voxel-block-registry.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelBlockRegistry - the table that gives voxel ids meaning: a name,
 * a colour, how the block is meshed and drawn, its per-face atlas tiles,
 * the light it emits and absorbs, whether it collides, and its PBR
 * material. Loaded from YAML; mods add blocks by name.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-fluid-types.h"

G_BEGIN_DECLS

/**
 * LRG_VOXEL_BLOCK_NO_TILE:
 *
 * A face tile meaning "no atlas tile: draw the block colour".
 *
 * Since: 0.15
 */
#define LRG_VOXEL_BLOCK_NO_TILE (G_MAXUINT16)

#define LRG_TYPE_VOXEL_BLOCK_REGISTRY (lrg_voxel_block_registry_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelBlockRegistry, lrg_voxel_block_registry, LRG,
                      VOXEL_BLOCK_REGISTRY, GObject)

/**
 * lrg_voxel_block_registry_new:
 *
 * Creates a registry holding only "air" (id %LRG_VOXEL_AIR: invisible,
 * not collidable, transparent to light).
 *
 * Returns: (transfer full): a new #LrgVoxelBlockRegistry
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelBlockRegistry *
lrg_voxel_block_registry_new (void);

/**
 * lrg_voxel_block_registry_copy:
 * @self: an #LrgVoxelBlockRegistry
 *
 * A snapshot for worker threads: meshing reads a copy so the original
 * may keep changing on the main thread.
 *
 * Returns: (transfer full): a deep copy
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelBlockRegistry *
lrg_voxel_block_registry_copy (LrgVoxelBlockRegistry *self);

/**
 * lrg_voxel_block_registry_add:
 * @self: an #LrgVoxelBlockRegistry
 * @name: a unique block name
 * @error: return location for a #GError
 *
 * Registers a block with defaults: opaque, white, no tiles, collidable,
 * no emission, light opacity 15, roughness 0.9, metallic 0. Ids are
 * handed out in order, so the same registration order gives the same
 * ids. Fails (%LRG_VOXEL_ERROR_INVALID_ARGUMENT) for an empty or
 * duplicate name or when all 65535 ids are used.
 *
 * Returns: the new id, or %LRG_VOXEL_AIR on error
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_block_registry_add (LrgVoxelBlockRegistry  *self,
                              const gchar            *name,
                              GError                **error);

/**
 * lrg_voxel_block_registry_lookup:
 * @self: an #LrgVoxelBlockRegistry
 * @name: a block name
 *
 * Returns: the id of the block named @name, or %LRG_VOXEL_AIR when there
 *   is none ("air" itself is also %LRG_VOXEL_AIR)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_block_registry_lookup (LrgVoxelBlockRegistry *self,
                                 const gchar           *name);

/**
 * lrg_voxel_block_registry_get_count:
 * @self: an #LrgVoxelBlockRegistry
 *
 * Returns: the number of ids, air included (valid ids are 0..count-1)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_block_registry_get_count (LrgVoxelBlockRegistry *self);

/**
 * lrg_voxel_block_registry_get_revision:
 * @self: an #LrgVoxelBlockRegistry
 *
 * Counts changes; renderers re-mesh when it moves.
 *
 * Returns: the revision
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_block_registry_get_revision (LrgVoxelBlockRegistry *self);

/**
 * lrg_voxel_block_registry_get_name:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: (nullable): the block's name, %NULL for an unknown id
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_voxel_block_registry_get_name (LrgVoxelBlockRegistry *self,
                                   guint16                id);

/**
 * lrg_voxel_block_registry_set_color:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @r: red
 * @g: green
 * @b: blue
 * @a: alpha
 *
 * Sets the block's colour (the vertex colour; multiplied with the atlas
 * tile when the face has one).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_color (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    guint8                 r,
                                    guint8                 g,
                                    guint8                 b,
                                    guint8                 a);

/**
 * lrg_voxel_block_registry_get_color:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @out_rgba: (array fixed-size=4) (out caller-allocates): the colour
 *
 * Gets the colour; unknown ids read as magenta.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_get_color (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    guint8                *out_rgba);

/**
 * lrg_voxel_block_registry_set_render_mode:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @mode: the #LrgVoxelRenderMode
 *
 * Sets how the block is meshed. Changing it also resets the light
 * opacity and collidability to the mode's defaults (opaque: 15 and
 * %TRUE; cutout and transparent: 1 and %TRUE; liquid: 2 and %FALSE;
 * invisible: 0 and %TRUE); set those afterwards to override.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_render_mode (LrgVoxelBlockRegistry *self,
                                          guint16                id,
                                          LrgVoxelRenderMode     mode);

/**
 * lrg_voxel_block_registry_get_render_mode:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: the render mode (%LRG_VOXEL_RENDER_INVISIBLE for air and
 *   unknown ids)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelRenderMode
lrg_voxel_block_registry_get_render_mode (LrgVoxelBlockRegistry *self,
                                          guint16                id);

/**
 * lrg_voxel_block_registry_set_tile:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @face: the face, or %LRG_VOXEL_FACE_NONE for all six
 * @tile: the atlas tile index, or %LRG_VOXEL_BLOCK_NO_TILE
 *
 * Sets the atlas tile a face shows.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_tile (LrgVoxelBlockRegistry *self,
                                   guint16                id,
                                   LrgVoxelFace           face,
                                   guint16                tile);

/**
 * lrg_voxel_block_registry_get_tile:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @face: a face (not %LRG_VOXEL_FACE_NONE)
 *
 * Returns: the atlas tile, or %LRG_VOXEL_BLOCK_NO_TILE
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_block_registry_get_tile (LrgVoxelBlockRegistry *self,
                                   guint16                id,
                                   LrgVoxelFace           face);

/**
 * lrg_voxel_block_registry_set_emission:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @level: the block light it emits (0..15)
 *
 * Sets the emitted block light (torches, lava, lamps).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_emission (LrgVoxelBlockRegistry *self,
                                       guint16                id,
                                       guint                  level);

/**
 * lrg_voxel_block_registry_get_emission:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: the emitted light level (0..15)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_block_registry_get_emission (LrgVoxelBlockRegistry *self,
                                       guint16                id);

/**
 * lrg_voxel_block_registry_set_emission_state:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id (not air)
 * @mask: the block state bits the emission depends on (0: none, the
 *   block always emits its emission)
 * @value: what those bits must hold for the block to emit; only bits
 *   inside @mask may be set
 *
 * Makes a block's emitted light depend on its block state: a voxel of
 * @id emits the block's emission (lrg_voxel_block_registry_set_emission())
 * only while `(state & mask) == value`, and no light otherwise. A lamp
 * that is lit by a state bit is `mask` 1, `value` 1. #LrgVoxelLighting
 * relights such a voxel when its state changes (through
 * #LrgVoxelWorld::voxel-state-changed); a state change on a block
 * without a condition costs lighting nothing.
 *
 * YAML: `emission-state: { mask: 0x1, value: 0x1 }` in the block.
 *
 * Since: 0.29
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_emission_state (LrgVoxelBlockRegistry *self,
                                             guint16                id,
                                             guint16                mask,
                                             guint16                value);

/**
 * lrg_voxel_block_registry_get_emission_state:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @out_mask: (out) (optional): the state bits the emission depends on
 *   (0 without a condition)
 * @out_value: (out) (optional): what those bits must hold to emit
 *
 * Reads a block's emission condition, see
 * lrg_voxel_block_registry_set_emission_state().
 *
 * Returns: %TRUE when the block's emission depends on its state
 *
 * Since: 0.29
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_block_registry_get_emission_state (LrgVoxelBlockRegistry *self,
                                             guint16                id,
                                             guint16               *out_mask,
                                             guint16               *out_value);

/**
 * lrg_voxel_block_registry_emission_of:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @state: the voxel's block state
 *
 * The block light a voxel of @id in @state emits: the block's emission
 * when it has no emission condition or @state meets it, else 0. This is
 * what #LrgVoxelLighting uses.
 *
 * Returns: the emitted light level (0..15)
 *
 * Since: 0.29
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_block_registry_emission_of (LrgVoxelBlockRegistry *self,
                                      guint16                id,
                                      guint16                state);

/**
 * lrg_voxel_block_registry_set_light_opacity:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @opacity: how many light levels passing through costs (0..15; 15
 *   blocks light completely)
 *
 * Sets how much light the block absorbs. Light always loses at least
 * one level per step; opacity is the extra cost.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_light_opacity (LrgVoxelBlockRegistry *self,
                                            guint16                id,
                                            guint                  opacity);

/**
 * lrg_voxel_block_registry_get_light_opacity:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: the light opacity (0..15)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_block_registry_get_light_opacity (LrgVoxelBlockRegistry *self,
                                            guint16                id);

/**
 * lrg_voxel_block_registry_set_collidable:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @collidable: whether physics and ray casts treat it as solid
 *
 * Sets collidability.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_collidable (LrgVoxelBlockRegistry *self,
                                         guint16                id,
                                         gboolean               collidable);

/**
 * lrg_voxel_block_registry_is_collidable:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: %TRUE when the block collides (never for air or unknown ids)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_block_registry_is_collidable (LrgVoxelBlockRegistry *self,
                                        guint16                id);

/**
 * lrg_voxel_block_registry_is_opaque:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: %TRUE when the block's render mode is %LRG_VOXEL_RENDER_OPAQUE
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_block_registry_is_opaque (LrgVoxelBlockRegistry *self,
                                    guint16                id);

/**
 * lrg_voxel_block_registry_set_smooth:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @smooth: whether the block is part of the smooth surface
 *
 * Marks a block as smooth: the surface-nets mesher builds an organic
 * surface from the density of smooth blocks, and the blocky mesher skips
 * them. A smooth block never hides a neighbouring block's face (its
 * surface lies inside its cell), but it does darken neighbours' corners.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_smooth (LrgVoxelBlockRegistry *self,
                                     guint16                id,
                                     gboolean               smooth);

/**
 * lrg_voxel_block_registry_is_smooth:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: %TRUE when the block is meshed as part of the smooth surface
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_block_registry_is_smooth (LrgVoxelBlockRegistry *self,
                                    guint16                id);

/**
 * lrg_voxel_block_registry_set_shape:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id (air and unknown ids are ignored)
 * @shape: the #LrgVoxelShape
 *
 * Sets the geometry the blocky mesher builds for the block: a cube
 * (the default) or a cross of two double-sided diagonal quads for
 * plants. A cross block shows its `side` tile (else any side tile, else
 * its colour) lit by its own cell's light, never hides or darkens a
 * neighbour, and is drawn in the opaque (alpha-tested) pass unless its
 * render mode is transparent or liquid; give it %LRG_VOXEL_RENDER_CUTOUT
 * so the tile's transparent pixels are cut out and light passes. Block
 * state variants pick its looks as they do for cubes. Collision and ray
 * casts are unchanged (see lrg_voxel_block_registry_set_collidable()).
 * Bumps the revision when the shape changes.
 *
 * Box shapes (0.31) are given with lrg_voxel_block_registry_set_boxes();
 * setting %LRG_VOXEL_SHAPE_BOXES here on a block without boxes gives it
 * one box filling the cell, and setting any other shape drops its boxes.
 *
 * Since: 0.23
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_shape (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    LrgVoxelShape          shape);

/**
 * lrg_voxel_block_registry_get_shape:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: the block's #LrgVoxelShape (%LRG_VOXEL_SHAPE_CUBE for air,
 *   unknown ids and blocks that never set one)
 *
 * Since: 0.23
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelShape
lrg_voxel_block_registry_get_shape (LrgVoxelBlockRegistry *self,
                                    guint16                id);

/**
 * lrg_voxel_block_registry_set_fluid:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @params: (nullable): the fluid's properties, or %NULL: no fluid
 *
 * Makes @id a fluid: its block state holds an amount and a flow (see
 * lrg_voxel_fluid_state_get_amount()), #LrgVoxelFluidSim moves it, the
 * mesher draws its surface at the level it stands at, sloping towards
 * its neighbours, and lrg_voxel_fluid_sample_box() measures it. The
 * parameters are copied; invalid ones (lrg_voxel_fluid_params_validate())
 * are refused. YAML: `fluid: true` (water) or a mapping of `density`,
 * `viscosity`, `min-level`, `evaporation`, `momentum`, `interval` and
 * `current`. Bumps the revision when anything changes.
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_fluid (LrgVoxelBlockRegistry     *self,
                                    guint16                    id,
                                    const LrgVoxelFluidParams *params);

/**
 * lrg_voxel_block_registry_get_fluid:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: (transfer none) (nullable): the block's fluid properties
 *   (valid until the registry changes), or %NULL when it is no fluid
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
const LrgVoxelFluidParams *
lrg_voxel_block_registry_get_fluid (LrgVoxelBlockRegistry *self,
                                    guint16                id);

/**
 * lrg_voxel_block_registry_is_fluid:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: whether @id is a fluid
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_block_registry_is_fluid (LrgVoxelBlockRegistry *self,
                                   guint16                id);

/**
 * lrg_voxel_block_registry_set_material:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @roughness: PBR roughness (0..1)
 * @metallic: PBR metalness (0..1)
 *
 * Sets the block's PBR parameters (used by lit renderers).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_material (LrgVoxelBlockRegistry *self,
                                       guint16                id,
                                       gfloat                 roughness,
                                       gfloat                 metallic);

/**
 * lrg_voxel_block_registry_get_material:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @out_roughness: (out) (optional): roughness
 * @out_metallic: (out) (optional): metalness
 *
 * Gets the PBR parameters.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_get_material (LrgVoxelBlockRegistry *self,
                                       guint16                id,
                                       gfloat                *out_roughness,
                                       gfloat                *out_metallic);

/**
 * lrg_voxel_block_registry_set_made_of:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @made_of: (nullable): materials of the library from the outside in, as
 *   #LrgWeightComponent:made-of has them: "oak", "plaster 12 mm, brick"
 *
 * Says what a block is made of; in files it is `made-of`. Breaking, burning and sound
 * go by it while those parts of the material system are on (#LrgSubstanceParts) and
 * nobody gave the block a material by hand.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_made_of (LrgVoxelBlockRegistry *self,
                                      guint16                id,
                                      const gchar           *made_of);

/**
 * lrg_voxel_block_registry_get_made_of:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: (nullable): what was said of it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_voxel_block_registry_get_made_of (LrgVoxelBlockRegistry *self,
                                      guint16                id);

/**
 * lrg_voxel_block_registry_set_atlas:
 * @self: an #LrgVoxelBlockRegistry
 * @path: (nullable): the atlas image path (relative paths resolve
 *   against the YAML file it was loaded from)
 * @tiles_x: tiles across
 * @tiles_y: tiles down
 *
 * Sets the texture atlas the face tiles index (row major from the top
 * left). %NULL clears it: every face then draws its colour.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_atlas (LrgVoxelBlockRegistry *self,
                                    const gchar           *path,
                                    guint                  tiles_x,
                                    guint                  tiles_y);

/**
 * lrg_voxel_block_registry_get_atlas:
 * @self: an #LrgVoxelBlockRegistry
 * @out_tiles_x: (out) (optional): tiles across
 * @out_tiles_y: (out) (optional): tiles down
 *
 * Returns: (nullable): the atlas path, %NULL when there is none
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_voxel_block_registry_get_atlas (LrgVoxelBlockRegistry *self,
                                    guint                 *out_tiles_x,
                                    guint                 *out_tiles_y);

/**
 * LRG_VOXEL_FACING_NORTH:
 *
 * Facing 0: the block's front (its `neg-z` tiles, `front:` in YAML)
 * looks towards -Z. Facings turn clockwise seen from above (+X east,
 * +Z south): 1 looks towards +X, 2 towards +Z, 3 towards -X.
 *
 * Since: 0.20
 */
#define LRG_VOXEL_FACING_NORTH (0)

/**
 * LRG_VOXEL_FACING_EAST:
 *
 * Facing 1: the front looks towards +X.
 *
 * Since: 0.20
 */
#define LRG_VOXEL_FACING_EAST (1)

/**
 * LRG_VOXEL_FACING_SOUTH:
 *
 * Facing 2: the front looks towards +Z.
 *
 * Since: 0.20
 */
#define LRG_VOXEL_FACING_SOUTH (2)

/**
 * LRG_VOXEL_FACING_WEST:
 *
 * Facing 3: the front looks towards -X.
 *
 * Since: 0.20
 */
#define LRG_VOXEL_FACING_WEST (3)

/**
 * lrg_voxel_block_registry_set_facing:
 * @self: an #LrgVoxelBlockRegistry
 * @id: the block (not air)
 * @facing: whether the block turns its side tiles with its state
 * @shift: where the two facing bits sit in the block state (0..14)
 *
 * A facing block reads a facing (#LRG_VOXEL_FACING_NORTH ..
 * #LRG_VOXEL_FACING_WEST) from bits @shift and @shift + 1 of each
 * voxel's block state and draws its four side tiles turned by it: its
 * tiles describe facing 0, front (`neg-z`) towards -Z. Top and bottom
 * tiles stay. Facing bits are not part of the state a variant is looked
 * up by (lrg_voxel_block_registry_get_variant() masks them), so a "lit"
 * variant keeps turning with its block. Bumps the revision.
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_facing (LrgVoxelBlockRegistry *self,
                                     guint16                id,
                                     gboolean               facing,
                                     guint                  shift);

/**
 * lrg_voxel_block_registry_get_facing:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @out_shift: (out) (optional): the facing bits' position in the state
 *
 * Returns: whether block @id is a facing block
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_block_registry_get_facing (LrgVoxelBlockRegistry *self,
                                     guint16                id,
                                     guint                 *out_shift);

/**
 * lrg_voxel_block_registry_facing_of:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @state: a block state of @id
 *
 * Returns: the facing (0..3) a voxel of (@id, @state) is drawn with; 0
 *   for blocks that do not face
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_block_registry_facing_of (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    guint16                state);

/**
 * lrg_voxel_block_registry_state_with_facing:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @state: a block state of @id
 * @facing: the facing to store (0..3)
 *
 * Returns: @state with its facing bits replaced by @facing, or @state
 *   unchanged for blocks that do not face
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_block_registry_state_with_facing (LrgVoxelBlockRegistry *self,
                                            guint16                id,
                                            guint16                state,
                                            guint                  facing);

/**
 * lrg_voxel_facing_toward:
 * @dx: X of a horizontal direction
 * @dz: Z of a horizontal direction
 *
 * The facing whose front looks along (@dx, @dz), the larger component
 * winning (ties go to X). A block placed by someone looking along
 * (lx, lz) usually faces them: lrg_voxel_facing_toward (-lx, -lz).
 *
 * Returns: a facing, 0..3
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_facing_toward (gdouble dx,
                         gdouble dz);

/**
 * lrg_voxel_facing_source_face:
 * @facing: a facing, 0..3
 * @face: the face of the voxel in the world
 *
 * Which of the block's own faces (as its tiles describe facing 0) shows
 * on world face @face when the block has @facing: the four side faces
 * turn, top, bottom and %LRG_VOXEL_FACE_NONE stay.
 *
 * Returns: the block face drawn there
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelFace
lrg_voxel_facing_source_face (guint        facing,
                              LrgVoxelFace face);

/**
 * lrg_voxel_block_registry_set_variant:
 * @self: an #LrgVoxelBlockRegistry
 * @id: the block (not air)
 * @state: the block state (not 0: state 0 is the block itself)
 * @visual_id: the block whose looks a voxel of (@id, @state) is drawn
 *   with; @id itself removes the variant
 *
 * Draws voxels of block @id in block state @state as block @visual_id:
 * a furnace whose "lit" state draws the face tiles, colour and material
 * of a "furnace-lit" block, while staying a furnace everywhere else.
 * Only the looks are borrowed: collision, light opacity, emission,
 * smoothness, face culling and ambient occlusion stay those of @id, and
 * which mesh (opaque or transparent) a face goes to follows the visual
 * block's render mode, so give a variant the base block's render mode.
 * Both ids must be registered. Bumps the revision (meshes rebuild).
 * For a facing block (lrg_voxel_block_registry_set_facing()) @state is
 * the state without its facing bits.
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_variant (LrgVoxelBlockRegistry *self,
                                      guint16                id,
                                      guint16                state,
                                      guint16                visual_id);

/**
 * lrg_voxel_block_registry_get_variant:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @state: a block state
 *
 * Returns: the block a voxel of (@id, @state) is drawn as: the variant
 *   set for it, else @id
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_block_registry_get_variant (LrgVoxelBlockRegistry *self,
                                      guint16                id,
                                      guint16                state);

/**
 * lrg_voxel_block_registry_get_variant_count:
 * @self: an #LrgVoxelBlockRegistry
 *
 * Returns: how many (id, state) pairs have a variant
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_block_registry_get_variant_count (LrgVoxelBlockRegistry *self);

/**
 * LRG_VOXEL_BOX_MAX:
 *
 * The most boxes one block's shape (or its collision set) may hold.
 *
 * Since: 0.31
 */
#define LRG_VOXEL_BOX_MAX (16)

/**
 * LRG_VOXEL_BOX_NO_TILE:
 *
 * An #LrgVoxelBox tile meaning "no tile of its own": the box's faces
 * show the block's per-face tiles.
 *
 * Since: 0.31
 */
#define LRG_VOXEL_BOX_NO_TILE (-1)

/**
 * LrgVoxelBox:
 * @min: (array fixed-size=3): the box's lower corner (x, y, z) in block
 *   units: 0 is the cell's low side, 1 its high side
 * @max: (array fixed-size=3): the box's upper corner; every axis must
 *   be larger than @min's
 * @tile: the atlas tile all six faces of this box show, or
 *   %LRG_VOXEL_BOX_NO_TILE to show the block's own per-face tiles
 *
 * One axis-aligned box of a %LRG_VOXEL_SHAPE_BOXES block, authored
 * facing north (facing 0, the front looking towards -Z): a facing block
 * turns its boxes about the cell's vertical centre axis. A plain value
 * type.
 *
 * Since: 0.31
 */
typedef struct
{
	gfloat min[3];
	gfloat max[3];
	gint   tile;
} LrgVoxelBox;

#define LRG_TYPE_VOXEL_BOX (lrg_voxel_box_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_box_get_type (void) G_GNUC_CONST;

/**
 * lrg_voxel_box_copy:
 * @box: an #LrgVoxelBox
 *
 * Returns: (transfer full): a copy of @box
 *
 * Since: 0.31
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelBox *
lrg_voxel_box_copy (const LrgVoxelBox *box);

/**
 * lrg_voxel_box_free:
 * @box: an #LrgVoxelBox from lrg_voxel_box_copy()
 *
 * Frees a copy.
 *
 * Since: 0.31
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_box_free (LrgVoxelBox *box);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgVoxelBox, lrg_voxel_box_free)

/**
 * lrg_voxel_block_registry_set_boxes:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id (not air)
 * @boxes: (array length=n_boxes) (nullable): the boxes, or %NULL with
 *   @n_boxes 0
 * @n_boxes: how many, 0..%LRG_VOXEL_BOX_MAX
 *
 * Gives a block a shape of a few textured axis-aligned boxes (lamps,
 * posts, tables, rails): @n_boxes > 0 copies @boxes and sets the shape
 * to %LRG_VOXEL_SHAPE_BOXES; 0 reverts the block to a cube and drops
 * its collision boxes too. Every box must lie inside the cell (0..1 on
 * each axis), have min < max on each axis and a tile of
 * %LRG_VOXEL_BOX_NO_TILE or 0..65534; invalid boxes are a programming
 * error and change nothing.
 *
 * A box block is drawn as its boxes (each face showing the part of its
 * tile the face covers), never hides or darkens a neighbour's faces,
 * lets light through (lighting counts a full light opacity as 0), collides
 * where its collision boxes are (lrg_voxel_block_registry_set_collision_boxes(),
 * by default the boxes themselves) and stops rays where its boxes are.
 * Facing blocks turn their boxes with their facing. Bumps the revision.
 *
 * Since: 0.31
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_boxes (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    const LrgVoxelBox     *boxes,
                                    guint                  n_boxes);

/**
 * lrg_voxel_block_registry_get_boxes:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @out_n_boxes: (out): how many boxes the block has (0 when it is no box
 *   block)
 *
 * The block's boxes as authored (facing north).
 *
 * Returns: (array length=out_n_boxes) (transfer none) (nullable): the
 *   boxes, valid until the registry changes; %NULL when there are none
 *
 * Since: 0.31
 */
LRG_AVAILABLE_IN_ALL
const LrgVoxelBox *
lrg_voxel_block_registry_get_boxes (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    guint                 *out_n_boxes);

/**
 * lrg_voxel_block_registry_set_connects:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @networks: a bit for every network the block joins, 0 for none
 * @reaches: whether it is a pipe or cable that reaches for its neighbours
 *
 * Makes a block part of up to 32 networks. A box block that @reaches is
 * drawn as its first box with an arm to every neighbour sharing a network
 * with it: pipes and cables that run into each other and into machines.
 * Any other block keeps its shape and is only reached for. The arms are
 * drawn and stop rays; collisions keep to the block's own boxes. A block
 * that reaches does not turn with its facing. Bumps the revision.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_connects (LrgVoxelBlockRegistry *self,
                                       guint16                id,
                                       guint32                networks,
                                       gboolean               reaches);

/**
 * lrg_voxel_block_registry_get_connects:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Returns: a bit for every network the block joins, 0 for none
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
guint32
lrg_voxel_block_registry_get_connects (LrgVoxelBlockRegistry *self,
                                       guint16                id);

/**
 * lrg_voxel_block_registry_set_collision_boxes:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a box block (one with lrg_voxel_block_registry_set_boxes())
 * @boxes: (array length=n_boxes) (nullable): the collision boxes, or
 *   %NULL with @n_boxes 0
 * @n_boxes: how many, 0..%LRG_VOXEL_BOX_MAX; 0 collides with the render
 *   boxes again
 *
 * Gives a box block a collision shape of its own (a thin lamp post that
 * is easier to bump into than it looks, a rail you walk over). The
 * boxes' tiles are ignored. A block that is not collidable collides
 * with nothing whatever its boxes. Bumps the revision.
 *
 * Since: 0.31
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_collision_boxes (LrgVoxelBlockRegistry *self,
                                              guint16                id,
                                              const LrgVoxelBox     *boxes,
                                              guint                  n_boxes);

/**
 * lrg_voxel_block_registry_get_collision_boxes:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @out_n_boxes: (out): how many
 *
 * The boxes a box block collides with, as authored: its own collision
 * boxes when it has any, else its render boxes.
 *
 * Returns: (array length=out_n_boxes) (transfer none) (nullable): the
 *   boxes, valid until the registry changes; %NULL for blocks that are
 *   no box blocks
 *
 * Since: 0.31
 */
LRG_AVAILABLE_IN_ALL
const LrgVoxelBox *
lrg_voxel_block_registry_get_collision_boxes (LrgVoxelBlockRegistry *self,
                                              guint16                id,
                                              guint                 *out_n_boxes);

/**
 * lrg_voxel_block_registry_boxes_of:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @state: a block state of @id (its facing turns the boxes)
 * @collision: %TRUE for the collision boxes, %FALSE for the render boxes
 * @out_boxes: (array fixed-size=16) (out caller-allocates): room for
 *   %LRG_VOXEL_BOX_MAX boxes
 *
 * The boxes of a voxel of (@id, @state) as they stand in its cell: turned
 * by the voxel's facing. For a selection outline, a precise hit test or
 * a placement check of the game's own.
 *
 * Returns: how many boxes were written (0 for blocks that are no box
 *   blocks)
 *
 * Since: 0.31
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_block_registry_boxes_of (LrgVoxelBlockRegistry *self,
                                   guint16                id,
                                   guint16                state,
                                   gboolean               collision,
                                   LrgVoxelBox           *out_boxes);

/**
 * lrg_voxel_block_registry_box_overlaps:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @state: a block state of @id
 * @local_min: (array fixed-size=3): the lower corner of a box in the
 *   cell's 0..1 space (it may reach outside the cell)
 * @local_max: (array fixed-size=3): its upper corner
 *
 * Whether a box overlaps what a voxel of (@id, @state) collides with:
 * for a box block its collision boxes turned by its facing, for any
 * other collidable block the whole cell. Touching is no overlap. A block
 * that is not collidable (air included) overlaps nothing.
 *
 * Returns: %TRUE when the box overlaps the block's collision shape
 *
 * Since: 0.31
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_block_registry_box_overlaps (LrgVoxelBlockRegistry *self,
                                       guint16                id,
                                       guint16                state,
                                       const gfloat          *local_min,
                                       const gfloat          *local_max);

/**
 * lrg_voxel_block_registry_set_fluid_passable:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 * @passable: whether a cell holding the block may also hold fluid
 *
 * Whether a box block lets fluid share its cell ("waterlogging", 0.32):
 * water flows through a row of fence posts, fills the space under a
 * table and stands around a lamp post in a pond. Box blocks may by
 * default, unless one of their collision boxes fills the whole cell;
 * turn it off for a block that should stay dry (a closed barrel). Only
 * box blocks (%LRG_VOXEL_SHAPE_BOXES) ever hold fluid: cubes, crosses
 * and fluids keep their behaviour whatever is set here (the setting is
 * kept and applies once the block has boxes).
 *
 * YAML: `fluid-passable: true|false` on a block with `boxes:`.
 *
 * Since: 0.32
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_block_registry_set_fluid_passable (LrgVoxelBlockRegistry *self,
                                             guint16                id,
                                             gboolean               passable);

/**
 * lrg_voxel_block_registry_is_fluid_passable:
 * @self: an #LrgVoxelBlockRegistry
 * @id: a block id
 *
 * Whether a cell holding @id may also hold fluid (see
 * lrg_voxel_block_registry_set_fluid_passable()).
 *
 * Returns: %TRUE for a box block that lets fluid in
 *
 * Since: 0.32
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_block_registry_is_fluid_passable (LrgVoxelBlockRegistry *self,
                                            guint16                id);

/**
 * lrg_voxel_block_registry_load_from_data:
 * @self: an #LrgVoxelBlockRegistry
 * @data: YAML text (format in docs/modules/voxel/blocks-palette.org)
 * @length: length of @data, or -1 when NUL-terminated
 * @base_dir: (nullable): directory relative atlas paths resolve against
 * @error: return location for a #GError
 *
 * Adds the blocks of a document (an `atlas:` mapping and a `blocks:`
 * sequence). A block may list `variants:`, a mapping from block state
 * to the name of the block drawn for it (any block of the registry or
 * of the document, see lrg_voxel_block_registry_set_variant()).
 * Everything is validated before anything is added, so a failure
 * (%LRG_VOXEL_ERROR_PARSE) leaves the registry unchanged.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_block_registry_load_from_data (LrgVoxelBlockRegistry  *self,
                                         const gchar            *data,
                                         gssize                  length,
                                         const gchar            *base_dir,
                                         GError                **error);

/**
 * lrg_voxel_block_registry_load_from_file:
 * @self: an #LrgVoxelBlockRegistry
 * @path: a YAML file
 * @error: return location for a #GError
 *
 * Reads @path and calls lrg_voxel_block_registry_load_from_data() with
 * its directory as the base.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_block_registry_load_from_file (LrgVoxelBlockRegistry  *self,
                                         const gchar            *path,
                                         GError                **error);

/**
 * lrg_voxel_block_registry_to_data:
 * @self: an #LrgVoxelBlockRegistry
 *
 * Writes every block but air as a YAML document that
 * lrg_voxel_block_registry_load_from_data() reads back to the same ids.
 *
 * Returns: (transfer full): the YAML text
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_voxel_block_registry_to_data (LrgVoxelBlockRegistry *self);

/**
 * lrg_voxel_block_registry_checksum:
 * @self: an #LrgVoxelBlockRegistry
 *
 * Returns: a hash of every block's definition (names, modes, colours,
 *   tiles, light and collision) and of the variants when there are
 *   any; equal registries hash equally
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_block_registry_checksum (LrgVoxelBlockRegistry *self);

G_END_DECLS
