/* lrg-node-visual.h
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tagged visual/content payload for an editor node.
 *
 * LrgNodeVisual describes what an #LrgNode renders or represents. It is a
 * tagged record discriminated by #LrgNodeVisualKind:
 *
 *  - PRIMITIVE: a built-in #LrgPrimitiveType with an optional #LrgMaterial3D
 *  - MESH_ASSET / SPRITE / TILEMAP / AUDIO_EMITTER / PREFAB_INSTANCE: an asset
 *    reference (path or guid) plus kind-specific params
 *  - LIGHT / CAMERA: kind-specific params only
 *  - DECAL (0.9.0): the asset is the albedo texture; params size_x,
 *    size_y (projection depth), size_z, normal, orm, opacity, fade_angle,
 *    fade_width, sort_order, normal_strength, blend; the material colour
 *    tints it
 *  - REFLECTION_PROBE (0.9.0): params extents_x / extents_y / extents_z
 *    (half sizes, default 5), blend_distance, intensity, box_projection,
 *    resolution (default 128), near_clip, far_clip, auto_recapture
 *  - PROBE_VOLUME (0.9.0 M3): a world-axis-aligned box of baked SH light
 *    probes centred on the node (rotation and scale are ignored, like a
 *    reflection probe); params extents_x / extents_y / extents_z (half
 *    sizes, default 5), spacing (distance between probes; 0 = the level's
 *    `lighting: settings: probe_spacing`, else 2) and resolution (probes
 *    per axis, 2 .. 64; 0 = from the spacing).  Instantiated into an
 *    unbaked #LrgProbeGrid on the world, which the lightmap baker bakes
 *    (see lrg_node_visual_get_probe_volume())
 *
 * Kind-specific scalar settings (light intensity, camera fov, audio volume,
 * sprite source rectangle, etc.) live in a typed parameter bag, mirroring the
 * approach used by #LrgSceneObject so that primitive rendering can be reused.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../lrg-enums.h"
#include "../scene/lrg-material3d.h"

G_BEGIN_DECLS

#define LRG_TYPE_NODE_VISUAL (lrg_node_visual_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgNodeVisual, lrg_node_visual, LRG, NODE_VISUAL, GObject)

/* ==========================================================================
 * Constructors
 * ========================================================================== */

/**
 * lrg_node_visual_new:
 * @kind: the visual kind
 *
 * Creates a new #LrgNodeVisual of the given kind.
 *
 * Returns: (transfer full): a new #LrgNodeVisual
 */
LRG_AVAILABLE_IN_ALL
LrgNodeVisual * lrg_node_visual_new (LrgNodeVisualKind kind);

/* ==========================================================================
 * Properties
 * ========================================================================== */

/**
 * lrg_node_visual_get_kind:
 * @self: an #LrgNodeVisual
 *
 * Gets the visual kind.
 *
 * Returns: the #LrgNodeVisualKind
 */
LRG_AVAILABLE_IN_ALL
LrgNodeVisualKind lrg_node_visual_get_kind (LrgNodeVisual *self);

/**
 * lrg_node_visual_set_kind:
 * @self: an #LrgNodeVisual
 * @kind: the visual kind
 *
 * Sets the visual kind.
 */
LRG_AVAILABLE_IN_ALL
void lrg_node_visual_set_kind (LrgNodeVisual     *self,
                               LrgNodeVisualKind  kind);

/**
 * lrg_node_visual_get_primitive:
 * @self: an #LrgNodeVisual
 *
 * Gets the primitive type (meaningful for %LRG_NODE_VISUAL_PRIMITIVE).
 *
 * Returns: the #LrgPrimitiveType
 */
LRG_AVAILABLE_IN_ALL
LrgPrimitiveType lrg_node_visual_get_primitive (LrgNodeVisual *self);

/**
 * lrg_node_visual_set_primitive:
 * @self: an #LrgNodeVisual
 * @primitive: the primitive type
 *
 * Sets the primitive type.
 */
LRG_AVAILABLE_IN_ALL
void lrg_node_visual_set_primitive (LrgNodeVisual    *self,
                                    LrgPrimitiveType  primitive);

/**
 * lrg_node_visual_get_asset:
 * @self: an #LrgNodeVisual
 *
 * Gets the asset reference (path or guid) for asset-backed kinds.
 *
 * Returns: (transfer none) (nullable): the asset reference
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_node_visual_get_asset (LrgNodeVisual *self);

/**
 * lrg_node_visual_set_asset:
 * @self: an #LrgNodeVisual
 * @asset: (nullable): the asset reference (path or guid)
 *
 * Sets the asset reference.  On Windows a path with backslashes is kept with
 * slashes, so that the level opens on every system.
 */
LRG_AVAILABLE_IN_ALL
void lrg_node_visual_set_asset (LrgNodeVisual *self,
                                const gchar   *asset);

/**
 * lrg_node_visual_get_material:
 * @self: an #LrgNodeVisual
 *
 * Gets the material, if any (used by primitive and mesh kinds).
 *
 * Returns: (transfer none) (nullable): the #LrgMaterial3D
 */
LRG_AVAILABLE_IN_ALL
LrgMaterial3D * lrg_node_visual_get_material (LrgNodeVisual *self);

/**
 * lrg_node_visual_set_material:
 * @self: an #LrgNodeVisual
 * @material: (transfer none) (nullable): the material
 *
 * Sets the material. A reference is taken on @material.
 */
LRG_AVAILABLE_IN_ALL
void lrg_node_visual_set_material (LrgNodeVisual *self,
                                   LrgMaterial3D *material);

/**
 * lrg_node_visual_get_material_ref:
 * @self: an #LrgNodeVisual
 *
 * Gets the material asset reference: a `.rmat` path or `guid:<uuid>`
 * (`material: guid:...` in a level file). Instantiation loads it through
 * the engine's asset manager (lrg_asset_manager_load_material()) and puts
 * it in the component's material slot; it wins over the inline
 * #LrgNodeVisual:material for drawing.
 *
 * Returns: (transfer none) (nullable): the reference
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_node_visual_get_material_ref (LrgNodeVisual *self);

/**
 * lrg_node_visual_set_material_ref:
 * @self: an #LrgNodeVisual
 * @ref: (nullable): a `.rmat` path or `guid:` reference, %NULL for none
 *
 * Sets #LrgNodeVisual:material-ref.
 */
LRG_AVAILABLE_IN_ALL
void lrg_node_visual_set_material_ref (LrgNodeVisual *self,
                                       const gchar   *ref);

/* ==========================================================================
 * Kind-specific Parameters
 * ========================================================================== */

/**
 * lrg_node_visual_set_param:
 * @self: an #LrgNodeVisual
 * @name: the parameter name
 * @value: the value to store (copied)
 *
 * Stores a typed kind-specific parameter, replacing any existing value.
 */
LRG_AVAILABLE_IN_ALL
void lrg_node_visual_set_param (LrgNodeVisual *self,
                                const gchar   *name,
                                const GValue  *value);

/**
 * lrg_node_visual_get_param:
 * @self: an #LrgNodeVisual
 * @name: the parameter name
 *
 * Gets a stored kind-specific parameter.
 *
 * Returns: (transfer none) (nullable): the stored #GValue, owned by @self
 */
LRG_AVAILABLE_IN_ALL
const GValue * lrg_node_visual_get_param (LrgNodeVisual *self,
                                          const gchar   *name);

/**
 * lrg_node_visual_set_param_double:
 * @self: an #LrgNodeVisual
 * @name: the parameter name
 * @value: the value
 *
 * Convenience setter for a double parameter.
 */
LRG_AVAILABLE_IN_ALL
void lrg_node_visual_set_param_double (LrgNodeVisual *self,
                                       const gchar   *name,
                                       gdouble        value);

/**
 * lrg_node_visual_get_param_double:
 * @self: an #LrgNodeVisual
 * @name: the parameter name
 * @default_value: value to return if not set or wrong type
 *
 * Convenience getter for a double parameter.
 *
 * Returns: the parameter value, or @default_value
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_node_visual_get_param_double (LrgNodeVisual *self,
                                          const gchar   *name,
                                          gdouble        default_value);

/**
 * lrg_node_visual_get_param_names:
 * @self: an #LrgNodeVisual
 *
 * Gets the names of all set parameters.
 *
 * Returns: (transfer container) (element-type utf8): list of parameter names
 */
LRG_AVAILABLE_IN_ALL
GList * lrg_node_visual_get_param_names (LrgNodeVisual *self);

/**
 * lrg_node_visual_remove_param:
 * @self: an #LrgNodeVisual
 * @name: the parameter name
 *
 * Removes a stored kind-specific parameter.
 *
 * Returns: %TRUE if a parameter was removed
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_node_visual_remove_param (LrgNodeVisual *self,
                                       const gchar   *name);

/**
 * lrg_node_visual_get_tilemap:
 * @self: an #LrgNodeVisual
 *
 * Gets the tile grid of a tilemap visual (see #LrgNodeTilemap).
 *
 * Returns: (transfer none) (nullable): the tile grid, or %NULL if none
 */
LRG_AVAILABLE_IN_ALL
LrgNodeTilemap * lrg_node_visual_get_tilemap (LrgNodeVisual *self);

/**
 * lrg_node_visual_set_tilemap:
 * @self: an #LrgNodeVisual
 * @tilemap: (nullable): the tile grid
 *
 * Sets (refs) the tile grid. Copies and equality of the visual include it.
 */
LRG_AVAILABLE_IN_ALL
void lrg_node_visual_set_tilemap (LrgNodeVisual  *self,
                                  LrgNodeTilemap *tilemap);

/**
 * lrg_node_visual_copy:
 * @self: an #LrgNodeVisual
 *
 * Creates a deep copy: kind, primitive, asset, a copied material and a
 * copied parameter bag.
 *
 * Returns: (transfer full): a new #LrgNodeVisual
 */
LRG_AVAILABLE_IN_ALL
LrgNodeVisual * lrg_node_visual_copy (LrgNodeVisual *self);

/**
 * lrg_node_visual_equal:
 * @a: (nullable): an #LrgNodeVisual
 * @b: (nullable): another #LrgNodeVisual
 *
 * Deep comparison of two visual payloads. Two %NULL payloads are equal.
 *
 * Returns: %TRUE if both describe the same visual
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_node_visual_equal (LrgNodeVisual *a,
                                LrgNodeVisual *b);

/**
 * lrg_node_visual_get_probe_volume:
 * @self: an #LrgNodeVisual of kind %LRG_NODE_VISUAL_PROBE_VOLUME
 * @world: (array fixed-size=16): the node's world matrix (column-major)
 * @default_spacing: the probe spacing when the node sets neither spacing
 *   nor resolution (the level's `probe_spacing`; 0 or less = 2)
 * @out_min: (out caller-allocates) (array fixed-size=3): the box's lower
 *   corner in world space
 * @out_max: (out caller-allocates) (array fixed-size=3): the upper corner
 * @out_resolution: (out caller-allocates) (array fixed-size=3): probes
 *   along X, Y and Z (2 .. %LRG_PROBE_GRID_MAX_RESOLUTION)
 *
 * The probe grid a probe-volume node stands for: the box of half sizes
 * `extents_x/y/z` around the node's world position (axis aligned) and
 * its probe counts, from `resolution` when set, else
 * floor (size / spacing) + 1 per axis (the lightmap baker's rule).  Level
 * instantiation, the editor viewport and the bake panel all use it, so
 * they agree on where the probes are.
 *
 * Returns: %FALSE when @self is not a probe volume
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_node_visual_get_probe_volume (LrgNodeVisual *self,
                                           const gfloat  *world,
                                           gfloat         default_spacing,
                                           gfloat        *out_min,
                                           gfloat        *out_max,
                                           guint         *out_resolution);

G_END_DECLS
