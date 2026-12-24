/* lrg-editor-sculptor.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The sculpts of an editor: one for each node being sculpted, the brush they
 * share, undo in the editor's history, and their files.  The Sculpt panel,
 * the viewport and the sculpt.* IPC methods all work through these
 * functions.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "../modelling/lrg-sculpt-settings.h"
#include "../world3d/components/lrg-sculpt-component.h"

G_BEGIN_DECLS

/**
 * lrg_editor_sculptor_set_base_dir:
 * @editor: the editor
 * @dir: (nullable): the project's folder
 *
 * Sets what files are relative to, and where new sculpts go
 * (`sculpts/NAME.rmesh`).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_sculptor_set_base_dir (LrgEditor   *editor,
                                       const gchar *dir);

/**
 * lrg_editor_sculptor_can_open:
 * @editor: the editor
 * @node: a node
 *
 * Returns: %TRUE when @node shows a mesh: a primitive with volume, a plane,
 *   or a mesh file
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_sculptor_can_open (LrgEditor *editor,
                                       LrgNode   *node);

/**
 * lrg_editor_sculptor_open:
 * @editor: the editor
 * @node: a node that shows a mesh
 * @error: (nullable): return location for a #GError
 *
 * Makes a node ready to be sculpted.  One that shows a `.rmesh` file is
 * sculpted there; any other mesh is first copied into a new one, which the
 * node then shows (one step of undo).  Materials inside a model file are not
 * copied: give the node a material.
 *
 * A sculpt belongs to its file: all nodes that show it show and change the
 * same one, and it stays open, with what is not saved, until another level
 * takes the place of this one.
 *
 * A new file goes into the project, or beside a level without one.  In a
 * level that has neither, this fails with %G_IO_ERROR_INVALID_FILENAME.
 *
 * Returns: (transfer none) (nullable): the component that holds the sculpt
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptComponent * lrg_editor_sculptor_open (LrgEditor  *editor,
                                               LrgNode    *node,
                                               GError    **error);

/**
 * lrg_editor_sculptor_get_component:
 * @editor: the editor
 * @node: a node
 *
 * Gets the sculpt of a node, placed where the node is now.
 *
 * Returns: (transfer none) (nullable): the component, or %NULL when the
 *   file @node shows was not opened
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptComponent * lrg_editor_sculptor_get_component (LrgEditor *editor,
                                                        LrgNode   *node);

/**
 * lrg_editor_sculptor_get_settings:
 * @editor: the editor
 *
 * Returns: (transfer none): the brush all sculpts of the editor share
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptSettings * lrg_editor_sculptor_get_settings (LrgEditor *editor);

/**
 * lrg_editor_sculptor_commit:
 * @editor: the editor
 * @node: the node whose sculpt was just changed
 * @label: what was done, for the Edit menu
 *
 * Puts the last step of the sculpt into the history of the editor, so that
 * Undo there takes it back.  Call it after every stroke or mask operation;
 * without a new step it does nothing.
 *
 * Returns: %TRUE when there was a new step
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_sculptor_commit (LrgEditor   *editor,
                                     LrgNode     *node,
                                     const gchar *label);

/**
 * lrg_editor_sculptor_is_dirty:
 * @editor: the editor
 *
 * lrg_editor_is_dirty() counts sculpts too.
 *
 * Returns: %TRUE when a sculpt is not saved
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_sculptor_is_dirty (LrgEditor *editor);

/**
 * lrg_editor_sculptor_save_all:
 * @editor: the editor
 * @error: (nullable): return location for a #GError
 *
 * Writes the sculpts that changed to their files.  Saving the level does
 * this too.  All of them are tried; those that could not be written stay
 * dirty, and @error is that of the first.
 *
 * Returns: %TRUE when all were written
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_sculptor_save_all (LrgEditor  *editor,
                                       GError    **error);

G_END_DECLS
