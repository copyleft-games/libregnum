/* lrg-editor-power-panel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorPowerPanel: the Power panel of lrgeditor.  What each part of the
 * electricity gets, a meter at the selected one, control blocks, shafts, what is
 * wrong, and the tool that lays cables in the viewport.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../debug/lrg-debug-draw.h"
#include "../../paint/lrg-paint-list.h"
#include "../../ui/lrg-container.h"
#include "../../ui/lrg-theme.h"
#include "../lrg-editor-math.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

/**
 * LRG_EDITOR_POWER_PANEL_ID:
 *
 * The dock panel id of the Power panel ("power").
 *
 * Since: 0.42
 */
#define LRG_EDITOR_POWER_PANEL_ID "power"

/**
 * LrgEditorPowerPage:
 * @LRG_EDITOR_POWER_PAGE_LEVEL: what the level takes and loses, and the cable tool
 * @LRG_EDITOR_POWER_PAGE_CIRCUIT: the parts, and a meter at the selected one
 * @LRG_EDITOR_POWER_PAGE_LOGIC: control blocks and sensors
 * @LRG_EDITOR_POWER_PAGE_MACHINES: motors, generators, shafts and gears
 * @LRG_EDITOR_POWER_PAGE_CHECK: what is wrong
 *
 * The pages of the Power panel.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_EDITOR_POWER_PAGE_LEVEL,
	LRG_EDITOR_POWER_PAGE_CIRCUIT,
	LRG_EDITOR_POWER_PAGE_LOGIC,
	LRG_EDITOR_POWER_PAGE_MACHINES,
	LRG_EDITOR_POWER_PAGE_CHECK
} LrgEditorPowerPage;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_power_page_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_POWER_PAGE (lrg_editor_power_page_get_type ())

/**
 * LrgEditorPowerOverlay:
 * @LRG_EDITOR_POWER_OVERLAY_NONE: nothing
 * @LRG_EDITOR_POWER_OVERLAY_VOLTS: the voltage, red for the highest of the level
 * @LRG_EDITOR_POWER_OVERLAY_AMPS: the current, red for all that a cable bears
 * @LRG_EDITOR_POWER_OVERLAY_HEAT: how hot cables are, red for all that PVC bears
 *
 * What the colours of cables and parts in the viewports mean.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_EDITOR_POWER_OVERLAY_NONE,
	LRG_EDITOR_POWER_OVERLAY_VOLTS,
	LRG_EDITOR_POWER_OVERLAY_AMPS,
	LRG_EDITOR_POWER_OVERLAY_HEAT
} LrgEditorPowerOverlay;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_power_overlay_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_POWER_OVERLAY (lrg_editor_power_overlay_get_type ())

#define LRG_TYPE_EDITOR_POWER_PANEL (lrg_editor_power_panel_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorPowerPanel, lrg_editor_power_panel, LRG, EDITOR_POWER_PANEL, LrgContainer)

/**
 * lrg_editor_power_panel_new:
 * @app: the editor application
 *
 * The editor makes one itself; see lrg_editor_power_panel_find().
 *
 * Returns: (transfer full): a new #LrgEditorPowerPanel
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgEditorPowerPanel * lrg_editor_power_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_power_panel_find:
 * @app: the editor application
 *
 * Returns: (transfer none) (nullable): the Power panel of @app
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgEditorPowerPanel * lrg_editor_power_panel_find (LrgEditorApp *app);

/**
 * lrg_editor_power_panel_get_page:
 * @self: an #LrgEditorPowerPanel
 *
 * Returns: the page that is shown
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgEditorPowerPage lrg_editor_power_panel_get_page (LrgEditorPowerPanel *self);

/**
 * lrg_editor_power_panel_set_page:
 * @self: an #LrgEditorPowerPanel
 * @page: the page to show
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_power_panel_set_page (LrgEditorPowerPanel *self,
                                      LrgEditorPowerPage   page);

/**
 * lrg_editor_power_panel_get_overlay:
 * @self: an #LrgEditorPowerPanel
 *
 * Returns: what the viewports show
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgEditorPowerOverlay lrg_editor_power_panel_get_overlay (LrgEditorPowerPanel *self);

/**
 * lrg_editor_power_panel_set_overlay:
 * @self: an #LrgEditorPowerPanel
 * @overlay: what the viewports are to show
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_power_panel_set_overlay (LrgEditorPowerPanel   *self,
                                         LrgEditorPowerOverlay  overlay);

/**
 * lrg_editor_power_panel_get_drawing:
 * @self: an #LrgEditorPowerPanel
 *
 * Returns: whether clicks in a viewport lay a cable
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_power_panel_get_drawing (LrgEditorPowerPanel *self);

/**
 * lrg_editor_power_panel_set_drawing:
 * @self: an #LrgEditorPowerPanel
 * @drawing: whether clicks in a viewport are to lay a cable
 *
 * The first click on a part begins a cable there, clicks on anything else are the
 * points it goes by, and a click on another part ends it.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_power_panel_set_drawing (LrgEditorPowerPanel *self,
                                         gboolean             drawing);

/**
 * lrg_editor_power_panel_handle_press:
 * @self: an #LrgEditorPowerPanel
 * @view: the camera of the viewport
 * @button: the mouse button
 * @x: where, in pixels of @view
 * @y: where, in pixels of @view
 *
 * Returns: whether the click was for the cable that is drawn
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_power_panel_handle_press (LrgEditorPowerPanel *self,
                                              const LrgEditorView *view,
                                              gint                 button,
                                              gfloat               x,
                                              gfloat               y);

/**
 * lrg_editor_power_panel_handle_motion:
 * @self: an #LrgEditorPowerPanel
 * @view: the camera of the viewport
 * @x: where, in pixels of @view
 * @y: where, in pixels of @view
 *
 * Returns: whether the viewport is to be drawn again
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_power_panel_handle_motion (LrgEditorPowerPanel *self,
                                               const LrgEditorView *view,
                                               gfloat               x,
                                               gfloat               y);

/**
 * lrg_editor_power_panel_handle_key:
 * @self: an #LrgEditorPowerPanel
 * @key: a key that was pressed in a viewport
 *
 * Backspace takes the last point of the cable back, Escape gives the cable up, and
 * the tool when there is no cable.
 *
 * Returns: whether the key was for the cable tool
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_power_panel_handle_key (LrgEditorPowerPanel *self,
                                            GrlKey               key);

/**
 * lrg_editor_power_panel_record_overlay:
 * @self: an #LrgEditorPowerPanel
 * @draw: where to; what it has is cleared first
 *
 * Returns: how many things were drawn
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_power_panel_record_overlay (LrgEditorPowerPanel *self,
                                             LrgDebugDraw        *draw);

/**
 * lrg_editor_power_panel_paint:
 * @self: an #LrgEditorPowerPanel
 * @list: where to
 * @theme: its fonts and colours
 * @view: the camera of the viewport
 * @ox: where the picture begins on the screen
 * @oy: where the picture begins on the screen
 * @scale: pixels of the screen for one of @view
 *
 * Paints the readings and the cable that is being laid over the picture.
 *
 * Returns: how many readings were painted
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_power_panel_paint (LrgEditorPowerPanel *self,
                                    LrgPaintList        *list,
                                    LrgTheme            *theme,
                                    const LrgEditorView *view,
                                    gfloat               ox,
                                    gfloat               oy,
                                    gfloat               scale);

G_END_DECLS
