/* lrg-editor-voxel-panel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorVoxelPanel: the docked "Voxels" panel.
 *
 * With a voxel-world node selected it shows the voxel tools (Select,
 * Add, Remove, Paint, Replace, Raise, Lower, Box, Line, Fill, Extrude,
 * Pick), the brush size, X / Y / Z mirror toggles, the world's blocks
 * (the one painted is highlighted), the world's statistics and Save.
 * Any tool but Select makes the viewport's left button edit the world
 * (lrg_editor_voxel_panel_viewport_press() and friends); Ctrl+click
 * picks a block whatever the tool. The brush is the editor's shared
 * #LrgEditorVoxelBrush, so the panel, the viewport and the voxel.* IPC
 * methods change the same state, and every stroke is one undo step.
 *
 * The panel registers the voxel.* actions (one per tool, voxel.save,
 * voxel.show) and Create > Voxel World / Voxel Model.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../ui/lrg-container.h"
#include "../lrg-editor-math.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

/**
 * LRG_EDITOR_VOXEL_PANEL_ID:
 *
 * The dock panel id of the Voxels panel.
 */
#define LRG_EDITOR_VOXEL_PANEL_ID "voxels"

#define LRG_TYPE_EDITOR_VOXEL_PANEL (lrg_editor_voxel_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorVoxelPanel, lrg_editor_voxel_panel, LRG, EDITOR_VOXEL_PANEL, LrgContainer)

/**
 * lrg_editor_voxel_panel_new:
 * @app: the editor application
 *
 * Returns: (transfer full): a new #LrgEditorVoxelPanel
 */
LRG_AVAILABLE_IN_ALL
LrgEditorVoxelPanel * lrg_editor_voxel_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_voxel_panel_find:
 * @app: an #LrgEditorApp
 *
 * Returns: (transfer none) (nullable): the app's Voxels panel
 */
LRG_AVAILABLE_IN_ALL
LrgEditorVoxelPanel * lrg_editor_voxel_panel_find (LrgEditorApp *app);

/**
 * lrg_editor_voxel_panel_get_node:
 * @self: an #LrgEditorVoxelPanel
 *
 * Returns: (transfer none) (nullable): the voxel-world node edited (the
 *   primary selection when it is one)
 */
LRG_AVAILABLE_IN_ALL
LrgNode * lrg_editor_voxel_panel_get_node (LrgEditorVoxelPanel *self);

/**
 * lrg_editor_voxel_panel_get_active:
 * @self: an #LrgEditorVoxelPanel
 *
 * Returns: whether the viewport edits voxels: a tool other than Select
 *   is picked and a loadable voxel-world node is selected
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_voxel_panel_get_active (LrgEditorVoxelPanel *self);

/**
 * lrg_editor_voxel_panel_set_active:
 * @self: an #LrgEditorVoxelPanel
 * @active: %FALSE to go back to the Select tool
 *
 * Turns viewport editing off (or back on with the last tool).
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_voxel_panel_set_active (LrgEditorVoxelPanel *self,
                                        gboolean             active);

/**
 * lrg_editor_voxel_panel_viewport_press:
 * @self: an #LrgEditorVoxelPanel
 * @view: the viewport's camera
 * @u: viewport x in pixels
 * @v: viewport y in pixels
 * @mods: the modifiers held
 *
 * A left press in the viewport: casts a ray into the world and starts a
 * stroke (ball tools), places a corner (box, line) or acts at once
 * (fill, extrude, pick; Ctrl picks).
 *
 * Returns: %TRUE when the press was taken
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_voxel_panel_viewport_press (LrgEditorVoxelPanel *self,
                                                const LrgEditorView *view,
                                                gfloat               u,
                                                gfloat               v,
                                                LrgInputModifiers    mods);

/**
 * lrg_editor_voxel_panel_viewport_move:
 * @self: an #LrgEditorVoxelPanel
 * @view: the viewport's camera
 * @u: viewport x in pixels
 * @v: viewport y in pixels
 *
 * Pointer motion: moves the cursor box, and dabs while a stroke runs.
 *
 * Returns: %TRUE when the viewport needs a redraw
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_voxel_panel_viewport_move (LrgEditorVoxelPanel *self,
                                               const LrgEditorView *view,
                                               gfloat               u,
                                               gfloat               v);

/**
 * lrg_editor_voxel_panel_viewport_release:
 * @self: an #LrgEditorVoxelPanel
 * @commit: %FALSE to cancel (the stroke is undone)
 *
 * Ends a stroke (one undo step).
 *
 * Returns: %TRUE when a stroke ended
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_voxel_panel_viewport_release (LrgEditorVoxelPanel *self,
                                                  gboolean             commit);

/**
 * lrg_editor_voxel_panel_viewport_leave:
 * @self: an #LrgEditorVoxelPanel
 *
 * The pointer left the viewport: hides the cursor box.
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_voxel_panel_viewport_leave (LrgEditorVoxelPanel *self);

/**
 * lrg_editor_voxel_init_node:
 * @app: the editor application
 * @node: a voxel-world node without an asset
 * @error: return location for a #GError
 *
 * Gives a new voxel-world node a world: writes voxels/blocks.yaml (when
 * missing) and voxels/NAME.rvworld under the project, with a 64 x 64
 * stone and grass floor, and points the node at it.
 *
 * Returns: %TRUE on success
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_voxel_init_node (LrgEditorApp  *app,
                                     LrgNode       *node,
                                     GError       **error);

G_END_DECLS
