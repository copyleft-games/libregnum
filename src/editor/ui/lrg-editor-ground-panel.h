/* lrg-editor-ground-panel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorGroundPanel: the Ground panel of lrgeditor.  Its brush shapes the ground3d of
 * the level in the viewports; it says what lies under the pointer, tries charges and wheels
 * without changing anything, and tells what the ground costs and what will not work.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../ui/lrg-container.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

/**
 * LRG_EDITOR_GROUND_PANEL_ID:
 *
 * The dock panel id of the Ground panel ("ground").
 *
 * Since: 0.47
 */
#define LRG_EDITOR_GROUND_PANEL_ID "ground"

/**
 * LrgEditorGroundPage:
 * @LRG_EDITOR_GROUND_PAGE_BRUSH: what the brush does
 * @LRG_EDITOR_GROUND_PAGE_HERE: what lies under the pointer
 * @LRG_EDITOR_GROUND_PAGE_TRY: charges and wheels that change nothing
 * @LRG_EDITOR_GROUND_PAGE_GROUND: its beds, its masses and its cost
 * @LRG_EDITOR_GROUND_PAGE_CHECK: what will not work
 *
 * The pages of the Ground panel.
 *
 * Since: 0.47
 */
typedef enum
{
	LRG_EDITOR_GROUND_PAGE_BRUSH,
	LRG_EDITOR_GROUND_PAGE_HERE,
	LRG_EDITOR_GROUND_PAGE_TRY,
	LRG_EDITOR_GROUND_PAGE_GROUND,
	LRG_EDITOR_GROUND_PAGE_CHECK
} LrgEditorGroundPage;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_ground_page_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_GROUND_PAGE (lrg_editor_ground_page_get_type ())

/**
 * LrgEditorGroundTool:
 * @LRG_EDITOR_GROUND_TOOL_SELECT: none: a click selects, as ever
 * @LRG_EDITOR_GROUND_TOOL_RAISE: lays soil on the ground
 * @LRG_EDITOR_GROUND_TOOL_POUR: pours loose soil that runs into a heap
 * @LRG_EDITOR_GROUND_TOOL_DIG: takes soil away
 * @LRG_EDITOR_GROUND_TOOL_FLATTEN: makes it as high as where the stroke began
 * @LRG_EDITOR_GROUND_TOOL_SMOOTH: evens it out
 * @LRG_EDITOR_GROUND_TOOL_PAINT: makes its top another soil
 * @LRG_EDITOR_GROUND_TOOL_RESTORE: makes it as its component says
 * @LRG_EDITOR_GROUND_TOOL_CHARGE: tries what a charge leaves; nothing is kept
 * @LRG_EDITOR_GROUND_TOOL_WHEEL: tries how deep a wheel goes; nothing is kept
 *
 * What the left button does to the ground.
 *
 * Since: 0.47
 */
typedef enum
{
	LRG_EDITOR_GROUND_TOOL_SELECT,
	LRG_EDITOR_GROUND_TOOL_RAISE,
	LRG_EDITOR_GROUND_TOOL_POUR,
	LRG_EDITOR_GROUND_TOOL_DIG,
	LRG_EDITOR_GROUND_TOOL_FLATTEN,
	LRG_EDITOR_GROUND_TOOL_SMOOTH,
	LRG_EDITOR_GROUND_TOOL_PAINT,
	LRG_EDITOR_GROUND_TOOL_RESTORE,
	LRG_EDITOR_GROUND_TOOL_CHARGE,
	LRG_EDITOR_GROUND_TOOL_WHEEL
} LrgEditorGroundTool;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_ground_tool_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_GROUND_TOOL (lrg_editor_ground_tool_get_type ())

#define LRG_TYPE_EDITOR_GROUND_PANEL (lrg_editor_ground_panel_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorGroundPanel, lrg_editor_ground_panel, LRG, EDITOR_GROUND_PANEL, LrgContainer)

/**
 * lrg_editor_ground_panel_new:
 * @app: the editor application
 *
 * The editor makes one itself; see lrg_editor_ground_panel_find().
 *
 * Returns: (transfer full): a new #LrgEditorGroundPanel
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgEditorGroundPanel * lrg_editor_ground_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_ground_panel_find:
 * @app: the editor application
 *
 * Returns: (transfer none) (nullable): the Ground panel of @app
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgEditorGroundPanel * lrg_editor_ground_panel_find (LrgEditorApp *app);

/**
 * lrg_editor_ground_panel_get_page:
 * @self: an #LrgEditorGroundPanel
 *
 * Returns: the page that is shown
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgEditorGroundPage lrg_editor_ground_panel_get_page (LrgEditorGroundPanel *self);

/**
 * lrg_editor_ground_panel_set_page:
 * @self: an #LrgEditorGroundPanel
 * @page: the page to show
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_ground_panel_set_page (LrgEditorGroundPanel *self,
                                       LrgEditorGroundPage   page);

/**
 * lrg_editor_ground_panel_get_tool:
 * @self: an #LrgEditorGroundPanel
 *
 * Returns: what the left button does
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgEditorGroundTool lrg_editor_ground_panel_get_tool (LrgEditorGroundPanel *self);

/**
 * lrg_editor_ground_panel_set_tool:
 * @self: an #LrgEditorGroundPanel
 * @tool: what the left button is to do
 *
 * A tool selects the ground of the level, and is put away when something else is selected.
 * Without ground it stays %LRG_EDITOR_GROUND_TOOL_SELECT.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_ground_panel_set_tool (LrgEditorGroundPanel *self,
                                       LrgEditorGroundTool   tool);

/**
 * lrg_editor_ground_panel_get_lines:
 * @self: an #LrgEditorGroundPanel
 *
 * Returns: whether the viewports show where the ground and its beds end; they do at first
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_ground_panel_get_lines (LrgEditorGroundPanel *self);

/**
 * lrg_editor_ground_panel_set_lines:
 * @self: an #LrgEditorGroundPanel
 * @lines: whether to show them
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_ground_panel_set_lines (LrgEditorGroundPanel *self,
                                        gboolean              lines);

G_END_DECLS
