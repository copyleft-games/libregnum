/* lrg-sculpt-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSculptComponent ("sculpt3d") - an entity whose mesh can be sculpted
 * while the game runs: creatures made by the player, clay, dents, props
 * that are dug into.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../../lrg-types.h"
#include "../../lrg-version.h"
#include "../../ecs/lrg-component.h"
#include "../../modelling/lrg-mesh-sculpt.h"
#include "../../modelling/lrg-sculpt-settings.h"

G_BEGIN_DECLS

#define LRG_TYPE_SCULPT_COMPONENT (lrg_sculpt_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSculptComponent, lrg_sculpt_component, LRG, SCULPT_COMPONENT, LrgComponent)

/**
 * lrg_sculpt_component_new:
 *
 * Creates the component.  Add it to an entity with an
 * #LrgMeshRendererComponent: it sculpts that mesh (mesh data, a model, or a
 * built-in shape), and the renderer goes on drawing it with its materials.
 *
 * Returns: (transfer full): a new #LrgSculptComponent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptComponent * lrg_sculpt_component_new (void);

/**
 * lrg_sculpt_component_start:
 * @self: an #LrgSculptComponent on an entity
 * @error: (nullable): return location for a #GError
 *
 * Makes the sculpt from the mesh of the entity, or from
 * #LrgSculptComponent:sculpt-path.  The first pick or stroke does this when it is
 * needed; do it while loading so that no frame has to wait for it.
 *
 * Returns: %TRUE when there is a sculpt
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_component_start (LrgSculptComponent  *self,
                                     GError             **error);

/**
 * lrg_sculpt_component_set_sculpt:
 * @self: an #LrgSculptComponent
 * @sculpt: (nullable): what to show, or %NULL to go back to the mesh of the
 *   entity
 *
 * Shows a sculpt made elsewhere, with the brush it has.  lrg_sculpt_component_save() then stores
 * all of it, since there is no mesh it came from.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sculpt_component_set_sculpt (LrgSculptComponent *self,
                                      LrgMeshSculpt      *sculpt);

/**
 * lrg_sculpt_component_get_sculpt:
 * @self: an #LrgSculptComponent
 *
 * Gets the sculpt itself, for everything this component has no function
 * for: masks, face sets, undo limits.  Changes show in the next frame; call
 * lrg_sculpt_component_refresh_collider() when they matter to the physics.
 *
 * Returns: (transfer none) (nullable): the sculpt, or %NULL before
 *   lrg_sculpt_component_start()
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshSculpt * lrg_sculpt_component_get_sculpt (LrgSculptComponent *self);

/**
 * lrg_sculpt_component_get_settings:
 * @self: an #LrgSculptComponent
 *
 * Gets the brush.  Its radius and the other lengths are in units of the
 * mesh; with a scaled entity see lrg_sculpt_component_world_to_local().
 *
 * Returns: (transfer none): the settings
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptSettings * lrg_sculpt_component_get_settings (LrgSculptComponent *self);

/**
 * lrg_sculpt_component_set_settings:
 * @self: an #LrgSculptComponent
 * @settings: a brush, for instance one from a file
 *
 * Uses @settings from now on.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sculpt_component_set_settings (LrgSculptComponent *self,
                                        LrgSculptSettings  *settings);

/**
 * lrg_sculpt_component_pick:
 * @self: an #LrgSculptComponent
 * @origin: (array fixed-size=3): where a ray starts, in the world
 * @direction: (array fixed-size=3): where it goes, for instance from
 *   lrg_game_3d_template_screen_to_ray()
 * @out_point: (out caller-allocates) (optional): the place hit, in the
 *   world; @triangle, @u and @v belong to the sculpt's mesh
 *
 * Finds the place on the present shape under a cursor, a crosshair or a
 * pointing hand.
 *
 * Returns: %FALSE when the ray misses
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_component_pick (LrgSculptComponent *self,
                                    const gfloat       *origin,
                                    const gfloat       *direction,
                                    LrgMeshPoint       *out_point);

/**
 * lrg_sculpt_component_begin_stroke:
 * @self: an #LrgSculptComponent
 * @origin: (array fixed-size=3): where the ray under the cursor starts
 * @direction: (array fixed-size=3): where it goes
 * @pressure: 0 .. 1; 1 for a mouse or a button
 *
 * Puts the brush down where a ray meets the shape.
 *
 * Returns: %FALSE when it misses; no stroke has begun then
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_component_begin_stroke (LrgSculptComponent *self,
                                            const gfloat       *origin,
                                            const gfloat       *direction,
                                            gfloat              pressure);

/**
 * lrg_sculpt_component_continue_stroke:
 * @self: an #LrgSculptComponent
 * @origin: (array fixed-size=3): where the ray under the cursor starts
 * @direction: (array fixed-size=3): where it goes
 * @pressure: 0 .. 1
 *
 * Moves the brush; call it once a frame while a button is held.  Brushes
 * that hold the surface follow the cursor on a plane through where they
 * took hold, across the first ray; the others stay on the shape and rest
 * while the cursor is beside it.
 *
 * Returns: %TRUE when the shape changed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_component_continue_stroke (LrgSculptComponent *self,
                                               const gfloat       *origin,
                                               const gfloat       *direction,
                                               gfloat              pressure);

/**
 * lrg_sculpt_component_end_stroke:
 * @self: an #LrgSculptComponent
 *
 * Lifts the brush.  Emits #LrgSculptComponent::stroke-finished when the
 * stroke changed something.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sculpt_component_end_stroke (LrgSculptComponent *self);

/**
 * lrg_sculpt_component_cancel_stroke:
 * @self: an #LrgSculptComponent
 *
 * Lifts the brush and takes the stroke back, see
 * lrg_mesh_sculpt_cancel_stroke().  Emits nothing.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sculpt_component_cancel_stroke (LrgSculptComponent *self);

/**
 * lrg_sculpt_component_dent:
 * @self: an #LrgSculptComponent
 * @point: (array fixed-size=3): where, in the world
 * @direction: (array fixed-size=3): which way it is pushed, in the world
 * @radius: how wide, in units of the world
 * @depth: how deep in the middle, in units of the world
 *
 * Pushes the surface in, as a hit does: call it from a collision or a shot.
 * It is a stroke like others, so it is undone, sent and saved with them.
 *
 * Returns: %TRUE when the shape changed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_component_dent (LrgSculptComponent *self,
                                    const gfloat       *point,
                                    const gfloat       *direction,
                                    gfloat              radius,
                                    gfloat              depth);

/**
 * lrg_sculpt_component_apply_stroke:
 * @self: an #LrgSculptComponent
 * @stroke: a stroke, for instance one another player sent
 *
 * Does a stroke again.  On the same mesh in the same state the result is
 * the same to the last bit.
 *
 * Returns: %TRUE when the shape changed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_component_apply_stroke (LrgSculptComponent *self,
                                            LrgSculptStroke    *stroke);

/**
 * lrg_sculpt_component_undo:
 * @self: an #LrgSculptComponent
 *
 * Takes the last stroke back, whoever made it: with several players, all
 * must do it at the same place in the order of the strokes.  No signal is
 * emitted.
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_component_undo (LrgSculptComponent *self);

/**
 * lrg_sculpt_component_redo:
 * @self: an #LrgSculptComponent
 *
 * Does the last stroke taken back again.
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_component_redo (LrgSculptComponent *self);

/**
 * lrg_sculpt_component_save:
 * @self: an #LrgSculptComponent
 *
 * Packs what is different from the mesh of the entity, for a saved game.
 *
 * Returns: (transfer full) (nullable): the bytes, or %NULL when nothing was
 *   ever sculpted
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_sculpt_component_save (LrgSculptComponent *self);

/**
 * lrg_sculpt_component_load:
 * @self: an #LrgSculptComponent on an entity with the same mesh as then
 * @bytes: what lrg_sculpt_component_save() gave
 * @error: (nullable): return location for a #GError
 *
 * Goes back to a saved shape.  Undo starts anew; the brush and the limits
 * set on the sculpt before stay.
 *
 * Returns: %TRUE on success; on failure nothing changes
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_component_load (LrgSculptComponent  *self,
                                    GBytes              *bytes,
                                    GError             **error);

/**
 * lrg_sculpt_component_refresh_collider:
 * @self: an #LrgSculptComponent
 *
 * Gives the colliders of the entity the present shape now, instead of at
 * the rate of #LrgSculptComponent:collider-interval.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sculpt_component_refresh_collider (LrgSculptComponent *self);

/**
 * lrg_sculpt_component_world_to_local:
 * @self: an #LrgSculptComponent on an entity
 * @vector: (array fixed-size=3): a place or a direction in the world
 * @is_direction: %TRUE to leave the position of the entity out
 * @out: (out caller-allocates) (array fixed-size=3): the same in the space
 *   of the mesh
 *
 * Converts to the space strokes and settings are in.
 *
 * Returns: %FALSE when the entity is scaled to nothing
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_component_world_to_local (LrgSculptComponent *self,
                                              const gfloat       *vector,
                                              gboolean            is_direction,
                                              gfloat             *out);

G_END_DECLS
