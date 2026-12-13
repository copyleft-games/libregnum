/* lrg-editor-voxel-store.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel content of an editor's level, shared by the viewport, the Voxel
 * panel and the IPC methods.
 *
 * Voxel worlds do not live in the level: a voxel-world node names a
 * .rvworld, and the world's edits are saved in that file's regions
 * directory. The store loads each .rvworld once per editor (an
 * #LrgVoxelWorldComponent), keeps a proxy entity per voxel-model node,
 * keeps the editor's one #LrgEditorVoxelBrush, and writes edited worlds
 * when the level is saved (#LrgEditor::saved) or on demand.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../voxel/lrg-voxel-components.h"
#include "lrg-editor-voxel-brush.h"

G_BEGIN_DECLS

/**
 * lrg_editor_voxel_node_path:
 * @editor: an #LrgEditor
 * @node: a node
 *
 * The file a voxel-world or voxel-model node names, resolved like the
 * runtime does: absolute, relative to the level's directory, or (when
 * it is not there) relative to lrg_editor_voxel_store_set_base_dir().
 *
 * Returns: (transfer full) (nullable): the path, or %NULL for another
 *   kind of node or an empty asset
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_editor_voxel_node_path (LrgEditor *editor,
                            LrgNode   *node);

/**
 * lrg_editor_voxel_store_set_base_dir:
 * @editor: an #LrgEditor
 * @dir: (type filename) (nullable): the project directory
 *
 * Where node assets that are not beside the level are looked for (the
 * editor application sets its project directory).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_editor_voxel_store_set_base_dir (LrgEditor   *editor,
                                     const gchar *dir);

/**
 * lrg_editor_voxel_store_get_world:
 * @editor: an #LrgEditor
 * @path: (type filename): a .rvworld file
 * @error: return location for a #GError
 *
 * The world component of a .rvworld, loaded on first use and shared.
 *
 * Returns: (transfer none) (nullable): the component, or %NULL with
 *   @error set when the file does not load
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorldComponent *
lrg_editor_voxel_store_get_world (LrgEditor    *editor,
                                  const gchar  *path,
                                  GError      **error);

/**
 * lrg_editor_voxel_node_world:
 * @editor: an #LrgEditor
 * @node: a voxel-world node
 *
 * Returns: (transfer none) (nullable): the node's world component, or
 *   %NULL when the node is another kind or its file does not load
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorldComponent *
lrg_editor_voxel_node_world (LrgEditor *editor,
                             LrgNode   *node);

/**
 * lrg_editor_voxel_node_component:
 * @editor: an #LrgEditor
 * @node: a voxel-world or voxel-model node
 *
 * What draws the node: the shared world component, or a model
 * component on a private entity that follows the node's world
 * transform. The scene renderer calls its collect_render().
 *
 * Returns: (transfer none) (nullable): the component, or %NULL when the
 *   node is another kind or its file does not load
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgComponent *
lrg_editor_voxel_node_component (LrgEditor *editor,
                                 LrgNode   *node);

/**
 * lrg_editor_voxel_store_get_brush:
 * @editor: an #LrgEditor
 *
 * The editor's voxel brush (tool, block, size, mirror), shared by the
 * panel, the viewport and IPC.
 *
 * Returns: (transfer none): the brush
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgEditorVoxelBrush *
lrg_editor_voxel_store_get_brush (LrgEditor *editor);

/**
 * lrg_editor_voxel_store_is_dirty:
 * @editor: an #LrgEditor
 * @path: (type filename) (nullable): a .rvworld, or %NULL for any
 *
 * Returns: whether the world has edits not yet saved
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_editor_voxel_store_is_dirty (LrgEditor   *editor,
                                 const gchar *path);

/**
 * lrg_editor_voxel_store_save_all:
 * @editor: an #LrgEditor
 * @error: return location for a #GError
 *
 * Writes every edited world's modified chunks to its regions directory.
 * A .rvworld without one gets "regions: NAME.regions" appended (the
 * directory beside it), so the edits load again next time.
 *
 * Returns: %TRUE when everything was written
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_editor_voxel_store_save_all (LrgEditor  *editor,
                                 GError    **error);

/**
 * lrg_editor_voxel_store_forget:
 * @editor: an #LrgEditor
 * @path: (type filename) (nullable): a .rvworld to reload next time, or
 *   %NULL for all
 *
 * Drops loaded worlds (unsaved edits are lost).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_editor_voxel_store_forget (LrgEditor   *editor,
                               const gchar *path);

G_END_DECLS
