/* lrg-voxel-components.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * world3d components for voxels. LrgVoxelWorldComponent puts a voxel
 * world in an LrgWorld3D: its chunks are drawn as world3d render items
 * (lit, shadowed and culled like any mesh), it streams around the
 * camera, lights itself, and gives the world3d physics static bodies to
 * land on. LrgVoxelModelComponent draws an LrgVoxelModel (static, a
 * flipbook, or rigged and animated) on its entity. The level node kinds
 * voxel-world (.rvworld) and voxel-model (.rvoxel, .vox, .qb) become
 * these components.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"
#include "../animation/lrg-animator.h"
#include "lrg-voxel-world.h"
#include "lrg-voxel-generator.h"
#include "lrg-voxel-renderer.h"
#include "lrg-voxel-streamer.h"
#include "lrg-voxel-lighting.h"
#include "lrg-voxel-physics.h"
#include "lrg-voxel-model.h"
#include "lrg-voxel-rig.h"
#include "lrg-voxel-region-store.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_WORLD_COMPONENT (lrg_voxel_world_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelWorldComponent, lrg_voxel_world_component, LRG, VOXEL_WORLD_COMPONENT, LrgComponent)

/**
 * lrg_voxel_world_component_new:
 *
 * Creates a component with an empty world (load one with
 * #LrgVoxelWorldComponent:asset-path or lrg_voxel_world_component_load_asset()).
 *
 * Returns: (transfer full): a new #LrgVoxelWorldComponent
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorldComponent *
lrg_voxel_world_component_new (void);

/**
 * lrg_voxel_world_component_new_with_world:
 * @world: the world (referenced)
 * @generator: (nullable): a generator to stream from around the camera,
 *   or %NULL for a fixed world
 *
 * Creates a component over an existing world.
 *
 * Returns: (transfer full): a new #LrgVoxelWorldComponent
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorldComponent *
lrg_voxel_world_component_new_with_world (LrgVoxelWorld     *world,
                                          LrgVoxelGenerator *generator);

/**
 * lrg_voxel_world_component_load_asset:
 * @self: an #LrgVoxelWorldComponent
 * @path: (type filename): a .rvworld file
 * @error: return location for a #GError
 *
 * Loads a world description: block registry, optional generator recipe
 * and seed (or, since 0.24, a `generator:` naming a factory registered
 * with lrg_voxel_generator_register_factory()), optional region
 * directory for saved edits, stream radius,
 * height range, level of detail and lighting (format in
 * docs/modules/voxel/components-levels.org). Paths in it are relative to
 * the file.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_component_load_asset (LrgVoxelWorldComponent  *self,
                                      const gchar             *path,
                                      GError                 **error);

/**
 * lrg_voxel_world_component_get_world:
 * @self: an #LrgVoxelWorldComponent
 *
 * Returns: (transfer none): the world
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_voxel_world_component_get_world (LrgVoxelWorldComponent *self);

/**
 * lrg_voxel_world_component_get_renderer:
 * @self: an #LrgVoxelWorldComponent
 *
 * Returns: (transfer none): the chunk renderer (it meshes; world3d draws)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelRenderer *
lrg_voxel_world_component_get_renderer (LrgVoxelWorldComponent *self);

/**
 * lrg_voxel_world_component_get_streamer:
 * @self: an #LrgVoxelWorldComponent
 *
 * Returns: (transfer none) (nullable): the streamer, when the world is
 *   generated
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelStreamer *
lrg_voxel_world_component_get_streamer (LrgVoxelWorldComponent *self);

/**
 * lrg_voxel_world_component_is_settled:
 * @self: an #LrgVoxelWorldComponent
 *
 * Whether drawing the world again from the same place would look the same.
 * Chunks load, light and mesh a few at a time, each time the component is
 * drawn, so a view that is only drawn on demand (an editor's) must be drawn
 * again until this is %TRUE.
 *
 * Returns: %TRUE when nothing is loading, being lit or being meshed; %FALSE
 *   also for a streamed world that was never drawn
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_component_is_settled (LrgVoxelWorldComponent *self);

/**
 * lrg_voxel_world_component_get_lighting:
 * @self: an #LrgVoxelWorldComponent
 *
 * Returns: (transfer none) (nullable): the flood-fill lighting, when on
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelLighting *
lrg_voxel_world_component_get_lighting (LrgVoxelWorldComponent *self);

/**
 * lrg_voxel_world_component_get_collider:
 * @self: an #LrgVoxelWorldComponent
 *
 * Returns: (transfer none): the collider (its mesh serves character
 *   controllers; its bodies the world3d physics)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelCollider *
lrg_voxel_world_component_get_collider (LrgVoxelWorldComponent *self);

/**
 * lrg_voxel_world_component_get_region_store:
 * @self: an #LrgVoxelWorldComponent
 *
 * Returns: (transfer none) (nullable): where the world's edits are saved
 *   (the .rvworld's regions directory)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelRegionStore *
lrg_voxel_world_component_get_region_store (LrgVoxelWorldComponent *self);

/**
 * lrg_voxel_world_component_set_region_store:
 * @self: an #LrgVoxelWorldComponent
 * @store: (nullable): where to save edits (the streamer saves unloading
 *   chunks there too)
 *
 * Sets the region store.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_component_set_region_store (LrgVoxelWorldComponent *self,
                                            LrgVoxelRegionStore    *store);

#define LRG_TYPE_VOXEL_MODEL_COMPONENT (lrg_voxel_model_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelModelComponent, lrg_voxel_model_component, LRG, VOXEL_MODEL_COMPONENT, LrgComponent)

/**
 * lrg_voxel_model_component_new:
 *
 * Creates a component without a model (set #LrgVoxelModelComponent:asset-path
 * or lrg_voxel_model_component_set_model()).
 *
 * Returns: (transfer full): a new #LrgVoxelModelComponent
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelModelComponent *
lrg_voxel_model_component_new (void);

/**
 * lrg_voxel_model_component_get_model:
 * @self: an #LrgVoxelModelComponent
 *
 * The model set explicitly or loaded from the asset path (on first use).
 *
 * Returns: (transfer none) (nullable): the model
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelModel *
lrg_voxel_model_component_get_model (LrgVoxelModelComponent *self);

/**
 * lrg_voxel_model_component_set_model:
 * @self: an #LrgVoxelModelComponent
 * @model: (nullable): the model
 *
 * Replaces the model (dropping meshes and any rig).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_model_component_set_model (LrgVoxelModelComponent *self,
                                     LrgVoxelModel          *model);

/**
 * lrg_voxel_model_component_rig:
 * @self: an #LrgVoxelModelComponent
 * @skeleton: (nullable): the skeleton, or %NULL for one built from the
 *   model's parts (lrg_voxel_rig_build_skeleton())
 * @error: return location for a #GError
 *
 * Turns the model into a rigged character: builds the rig and its
 * skinned mesh and an #LrgAnimator on the skeleton. From then on the
 * component updates the animator every frame and draws the skinned mesh
 * at the entity.
 *
 * Returns: (transfer none) (nullable): the animator to add clips to, or
 *   %NULL with @error set
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgAnimator *
lrg_voxel_model_component_rig (LrgVoxelModelComponent  *self,
                               LrgSkeleton             *skeleton,
                               GError                 **error);

/**
 * lrg_voxel_model_component_get_rig:
 * @self: an #LrgVoxelModelComponent
 *
 * Returns: (transfer none) (nullable): the rig, once rigged
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelRig *
lrg_voxel_model_component_get_rig (LrgVoxelModelComponent *self);

/**
 * lrg_voxel_model_component_get_frame:
 * @self: an #LrgVoxelModelComponent
 *
 * Returns: the flipbook frame being drawn
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_model_component_get_frame (LrgVoxelModelComponent *self);

G_END_DECLS
