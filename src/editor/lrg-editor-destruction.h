/* lrg-editor-destruction.h - The editor's destruction sandbox
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Previews a level node's destructible-mesh3d settings without playing
 * the level: the node's cube fractured as the component would fracture
 * it, on a ground plane in its own destruction and dynamics worlds, so
 * the Destruction panel, its viewport tools and the destruction.* IPC
 * methods can detonate, watch it fall, overlay the stress graph, show an
 * exploded view, paint anchors and bake the fracture, then put it back.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../destruction/lrg-destructible-mesh.h"
#include "../destruction/lrg-destruction-world.h"
#include "../destruction/lrg-damage-event.h"

G_BEGIN_DECLS

#define LRG_TYPE_EDITOR_DESTRUCTION (lrg_editor_destruction_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorDestruction, lrg_editor_destruction, LRG, EDITOR_DESTRUCTION, GObject)

/**
 * lrg_editor_destruction_get:
 * @editor: an #LrgEditor
 *
 * The editor's sandbox (made on first use, one per editor).
 *
 * Returns: (transfer none): the sandbox
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgEditorDestruction * lrg_editor_destruction_get (LrgEditor *editor);

/**
 * lrg_editor_destruction_node_component:
 * @editor: an #LrgEditor
 * @node: a level node
 *
 * Returns: the index of @node's destructible-mesh3d component
 *   description, or -1
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gint lrg_editor_destruction_node_component (LrgEditor *editor,
                                            LrgNode   *node);

/**
 * lrg_editor_destruction_make_destructible:
 * @editor: an #LrgEditor
 * @node: a level node
 * @material: (nullable): a material preset name (default "concrete")
 *
 * Gives @node a destructible-mesh3d component (one undo step) unless it
 * has one.
 *
 * Returns: the component's index
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gint lrg_editor_destruction_make_destructible (LrgEditor   *editor,
                                               LrgNode     *node,
                                               const gchar *material);

/**
 * lrg_editor_destruction_preview:
 * @self: an #LrgEditorDestruction
 * @node_ref: a node guid, path or name
 * @error: (nullable): return location for an error
 *
 * Builds the sandbox from the node's destructible-mesh3d settings
 * (material, pattern, chunk-count, seed, hierarchy-depth,
 * strength-scale, anchors, fracture-path) and its cube's size and
 * placement, with the component's defaults. A baked `fracture-path`
 * (relative ones resolved against the project directory) is loaded as
 * it is, exactly as the game loads it, and never rewritten; without one
 * the node must be a cube primitive. Any previous preview ends.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_destruction_preview (LrgEditorDestruction  *self,
                                         const gchar           *node_ref,
                                         GError               **error);

/**
 * lrg_editor_destruction_stop:
 * @self: an #LrgEditorDestruction
 *
 * Ends the preview (the level was never touched).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_destruction_stop (LrgEditorDestruction *self);

/**
 * lrg_editor_destruction_refresh:
 * @self: an #LrgEditorDestruction
 * @settle: seconds the level must have been still (0: at once)
 *
 * Rebuilds a preview whose level changed under it (the node moved or
 * was rescaled, its component was edited, undone or redone) once the
 * changes have stopped for @settle seconds, so a gizmo drag does not
 * rebuild every frame. A preview whose node or component went away
 * ends as soon as the level changes, and any preview ends when another
 * level is opened. lrgeditor calls this every frame with 0.25.
 *
 * Returns: %TRUE when the preview was rebuilt
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_destruction_refresh (LrgEditorDestruction *self,
                                         gdouble               settle);

/**
 * lrg_editor_destruction_set_project_dir:
 * @self: an #LrgEditorDestruction
 * @dir: (nullable) (type filename): the project directory
 *
 * Sets the directory a relative `fracture-path` is read from (the
 * project's, where Bake writes). Without one, relative paths are read
 * from the working directory.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_destruction_set_project_dir (LrgEditorDestruction *self,
                                             const gchar          *dir);

/**
 * lrg_editor_destruction_get_project_dir:
 * @self: an #LrgEditorDestruction
 *
 * Returns: (nullable) (type filename): the project directory, or %NULL
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_destruction_get_project_dir (LrgEditorDestruction *self);

/**
 * lrg_editor_destruction_is_active:
 * @self: an #LrgEditorDestruction
 *
 * Returns: whether a preview is running
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_destruction_is_active (LrgEditorDestruction *self);

/**
 * lrg_editor_destruction_get_node_guid:
 * @self: an #LrgEditorDestruction
 *
 * Returns: (nullable): the previewed node's guid
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_destruction_get_node_guid (LrgEditorDestruction *self);

/**
 * lrg_editor_destruction_get_mesh:
 * @self: an #LrgEditorDestruction
 *
 * Returns: (transfer none) (nullable): the previewed destructible
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleMesh * lrg_editor_destruction_get_mesh (LrgEditorDestruction *self);

/**
 * lrg_editor_destruction_get_world:
 * @self: an #LrgEditorDestruction
 *
 * Returns: (transfer none) (nullable): the sandbox's destruction world
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionWorld * lrg_editor_destruction_get_world (LrgEditorDestruction *self);

/**
 * lrg_editor_destruction_detonate:
 * @self: an #LrgEditorDestruction
 * @kind: (nullable): "explosion" (also %NULL), "impact" or "slice"
 * @position: (array fixed-size=3): where, in world space
 * @direction: (array fixed-size=3) (nullable): impact direction / slice
 *   normal (default down)
 * @radius: reach in metres (> 0)
 * @energy: joules (> 0)
 * @error: (nullable): return location for an error
 *
 * Applies one event to the preview (the Detonate tool).
 *
 * Returns: the number of destructibles it hit, 0 with @error set on
 *   failure
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_destruction_detonate (LrgEditorDestruction  *self,
                                       const gchar           *kind,
                                       const gdouble         *position,
                                       const gdouble         *direction,
                                       gdouble                radius,
                                       gdouble                energy,
                                       GError               **error);

/**
 * lrg_editor_destruction_step:
 * @self: an #LrgEditorDestruction
 * @steps: fixed 1/60 s steps to run
 *
 * Runs the sandbox's physics and destruction (the panel runs one step a
 * frame while playing).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_destruction_step (LrgEditorDestruction *self,
                                  guint                 steps);

/**
 * lrg_editor_destruction_restore:
 * @self: an #LrgEditorDestruction
 *
 * Puts the preview back to intact.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_destruction_restore (LrgEditorDestruction *self);

/**
 * lrg_editor_destruction_set_playing:
 * @self: an #LrgEditorDestruction
 * @playing: whether lrgeditor steps the preview each frame (one fixed step a frame, whichever panel is shown)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_destruction_set_playing (LrgEditorDestruction *self,
                                         gboolean              playing);

/**
 * lrg_editor_destruction_get_playing:
 * @self: an #LrgEditorDestruction
 *
 * Returns: whether the preview runs each frame
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_destruction_get_playing (LrgEditorDestruction *self);

/**
 * lrg_editor_destruction_set_exploded:
 * @self: an #LrgEditorDestruction
 * @amount: 0 (assembled) to 1 (each chunk pushed out by its distance
 *   from the middle)
 *
 * The exploded view of the drawn chunks (the simulation is unchanged).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_destruction_set_exploded (LrgEditorDestruction *self,
                                          gdouble               amount);

/**
 * lrg_editor_destruction_get_exploded:
 * @self: an #LrgEditorDestruction
 *
 * Returns: the exploded amount
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_editor_destruction_get_exploded (LrgEditorDestruction *self);

/**
 * lrg_editor_destruction_set_stress_overlay:
 * @self: an #LrgEditorDestruction
 * @show: whether bonds are drawn coloured by load
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_destruction_set_stress_overlay (LrgEditorDestruction *self,
                                                gboolean              show);

/**
 * lrg_editor_destruction_get_stress_overlay:
 * @self: an #LrgEditorDestruction
 *
 * Returns: whether the stress overlay is drawn
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_destruction_get_stress_overlay (LrgEditorDestruction *self);

/**
 * lrg_editor_destruction_add_anchor:
 * @self: an #LrgEditorDestruction
 * @min: (array fixed-size=3): the box's low corner in the node's frame
 *   (metres, unscaled)
 * @max: (array fixed-size=3): its high corner
 * @error: (nullable): return location for an error
 *
 * Adds an anchor box to the previewed node's component (its `anchors`
 * value, one undo step) and rebuilds the preview. Without anchor boxes a
 * destructible is held at its lowest point.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_destruction_add_anchor (LrgEditorDestruction  *self,
                                            const gdouble         *min,
                                            const gdouble         *max,
                                            GError               **error);

/**
 * lrg_editor_destruction_clear_anchors:
 * @self: an #LrgEditorDestruction
 * @error: (nullable): return location for an error
 *
 * Removes the previewed node's anchor boxes (one undo step) and
 * rebuilds the preview.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_destruction_clear_anchors (LrgEditorDestruction  *self,
                                               GError               **error);

/**
 * lrg_editor_destruction_bake:
 * @self: an #LrgEditorDestruction
 * @path: the `.rfracture` file to write (absolute)
 * @project_path: (nullable): the value stored in the component's
 *   fracture-path (relative to the project); %NULL stores @path
 * @error: (nullable): return location for an error
 *
 * Writes the preview's fracture (with its hierarchy) and points the
 * node's component at it (one undo step), so games load it instead of
 * fracturing at start.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_destruction_bake (LrgEditorDestruction  *self,
                                      const gchar           *path,
                                      const gchar           *project_path,
                                      GError               **error);

/**
 * lrg_editor_destruction_pick:
 * @self: an #LrgEditorDestruction
 * @origin: (array fixed-size=3): ray origin
 * @direction: (array fixed-size=3): ray direction
 * @out: (out caller-allocates) (array fixed-size=3): where it meets the
 *   nearest standing chunk (its bounding sphere)
 *
 * The Detonate tool's aim.
 *
 * Returns: %TRUE when the ray meets a chunk
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_destruction_pick (LrgEditorDestruction *self,
                                      const gfloat         *origin,
                                      const gfloat         *direction,
                                      gdouble              *out);

/**
 * lrg_editor_destruction_get_revision:
 * @self: an #LrgEditorDestruction
 *
 * A counter that moves whenever what the preview draws may have changed
 * (the viewport redraws when it moves).
 *
 * Returns: the revision
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_editor_destruction_get_revision (LrgEditorDestruction *self);

/**
 * lrg_editor_destruction_draw:
 * @self: an #LrgEditorDestruction
 *
 * Draws the preview's chunks (exploded when set) and the stress overlay
 * (inside the viewport's 3D pass). Nothing without a preview or a
 * graphics context.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_destruction_draw (LrgEditorDestruction *self);

G_END_DECLS
