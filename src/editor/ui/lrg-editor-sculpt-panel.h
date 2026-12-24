/* lrg-editor-sculpt-panel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorSculptPanel: the docked "Sculpt" panel.
 *
 * With a node selected that shows a mesh, its "Sculpt" switch hands the left
 * button of the viewport to the brush.  Ctrl turns the brush around, Shift
 * smooths, [ and ] change the size and with Shift the strength.  The panel
 * chooses the brush and all its settings, mirror planes and masks.  Every
 * stroke is one step of the editor's undo.  The brush is the one of
 * lrg_editor_sculptor_get_settings(), which the sculpt.* IPC methods use
 * too.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../paint/lrg-paint-list.h"
#include "../../ui/lrg-container.h"
#include "../../ui/lrg-theme.h"
#include "../lrg-editor-math.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

/**
 * LRG_EDITOR_SCULPT_PANEL_ID:
 *
 * The dock panel id of the Sculpt panel.
 *
 * Since: 0.34
 */
#define LRG_EDITOR_SCULPT_PANEL_ID "sculpt"

#define LRG_TYPE_EDITOR_SCULPT_PANEL (lrg_editor_sculpt_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorSculptPanel, lrg_editor_sculpt_panel, LRG, EDITOR_SCULPT_PANEL, LrgContainer)

/**
 * lrg_editor_sculpt_panel_new:
 * @app: the editor application
 *
 * Returns: (transfer full): a new #LrgEditorSculptPanel
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorSculptPanel * lrg_editor_sculpt_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_sculpt_panel_find:
 * @app: an #LrgEditorApp
 *
 * Returns: (transfer none) (nullable): the app's Sculpt panel
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorSculptPanel * lrg_editor_sculpt_panel_find (LrgEditorApp *app);

/**
 * lrg_editor_sculpt_panel_get_active:
 * @self: an #LrgEditorSculptPanel
 *
 * Returns: %TRUE when the left button of the viewport sculpts: sculpting is
 *   on, a node with a mesh is selected and nothing is playing
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_sculpt_panel_get_active (LrgEditorSculptPanel *self);

/**
 * lrg_editor_sculpt_panel_set_active:
 * @self: an #LrgEditorSculptPanel
 * @active: whether to sculpt
 *
 * Turns sculpting on for the selected node, or off.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_sculpt_panel_set_active (LrgEditorSculptPanel *self,
                                         gboolean              active);

/**
 * lrg_editor_sculpt_panel_viewport_press:
 * @self: an #LrgEditorSculptPanel
 * @view: the viewport's view
 * @u: x in the view, in pixels
 * @v: y in the view, in pixels
 * @pressure: 0 .. 1 from a pen, 1 for a mouse
 * @mods: the modifier keys
 *
 * Puts the brush down.
 *
 * Returns: %TRUE when a stroke began; beside the shape the button is free
 *   for something else
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_sculpt_panel_viewport_press (LrgEditorSculptPanel *self,
                                                 const LrgEditorView  *view,
                                                 gfloat                u,
                                                 gfloat                v,
                                                 gfloat                pressure,
                                                 LrgInputModifiers     mods);

/**
 * lrg_editor_sculpt_panel_viewport_move:
 * @self: an #LrgEditorSculptPanel
 * @view: the viewport's view
 * @u: x in the view, in pixels
 * @v: y in the view, in pixels
 * @pressure: 0 .. 1 from a pen, 1 for a mouse
 *
 * Moves the ring of the brush, and the stroke if there is one.
 *
 * Returns: %TRUE when the view has to be drawn again
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_sculpt_panel_viewport_move (LrgEditorSculptPanel *self,
                                                const LrgEditorView  *view,
                                                gfloat                u,
                                                gfloat                v,
                                                gfloat                pressure);

/**
 * lrg_editor_sculpt_panel_viewport_release:
 * @self: an #LrgEditorSculptPanel
 * @commit: %FALSE to take the stroke back
 *
 * Lifts the brush.
 *
 * Returns: %TRUE when there was a stroke
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_sculpt_panel_viewport_release (LrgEditorSculptPanel *self,
                                                   gboolean              commit);

/**
 * lrg_editor_sculpt_panel_viewport_leave:
 * @self: an #LrgEditorSculptPanel
 *
 * Hides the ring.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_sculpt_panel_viewport_leave (LrgEditorSculptPanel *self);

/**
 * lrg_editor_sculpt_panel_viewport_key:
 * @self: an #LrgEditorSculptPanel
 * @key: a key
 * @mods: the modifier keys
 *
 * [ and ] make the brush smaller and larger, with Shift weaker and stronger;
 * Escape takes the running stroke back.
 *
 * Returns: %TRUE when the key was used
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_sculpt_panel_viewport_key (LrgEditorSculptPanel *self,
                                               GrlKey                key,
                                               LrgInputModifiers     mods);

/**
 * lrg_editor_sculpt_panel_paint_overlay:
 * @self: an #LrgEditorSculptPanel
 * @list: where to paint
 * @theme: the theme
 * @view: the viewport's view
 * @ox: left edge of the view in @list
 * @oy: top edge
 * @scale: pixels of @list for one of the view
 *
 * Paints the ring of the brush on the surface.
 *
 * Returns: the number of rings
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_sculpt_panel_paint_overlay (LrgEditorSculptPanel *self,
                                             LrgPaintList         *list,
                                             LrgTheme             *theme,
                                             const LrgEditorView  *view,
                                             gfloat                ox,
                                             gfloat                oy,
                                             gfloat                scale);

G_END_DECLS
