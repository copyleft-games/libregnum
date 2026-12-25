/* lrg-editor-air-panel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorAirPanel: the Air panel of lrgeditor.  Rooms and openings, what
 * things are made of, how sounds find their way, slices through the moving air
 * while the level plays, baking, what it costs and what is wrong.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../air/lrg-air-slice.h"
#include "../../debug/lrg-debug-draw.h"
#include "../../paint/lrg-paint-list.h"
#include "../../ui/lrg-container.h"
#include "../../ui/lrg-theme.h"
#include "../lrg-editor-job.h"
#include "../lrg-editor-math.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

/**
 * LRG_EDITOR_AIR_PANEL_ID:
 *
 * The dock panel id of the Air panel ("air").
 *
 * Since: 0.36
 */
#define LRG_EDITOR_AIR_PANEL_ID "air"

/**
 * LrgEditorAirPage:
 * @LRG_EDITOR_AIR_PAGE_LEVEL: quality, budget, what it costs
 * @LRG_EDITOR_AIR_PAGE_ROOMS: rooms and openings
 * @LRG_EDITOR_AIR_PAGE_MATERIALS: what things are made of
 * @LRG_EDITOR_AIR_PAGE_SOUNDS: sources and their ways to the listener
 * @LRG_EDITOR_AIR_PAGE_SLICE: a cut through the moving air
 * @LRG_EDITOR_AIR_PAGE_BAKE: baking responses
 * @LRG_EDITOR_AIR_PAGE_CHECK: what is wrong
 *
 * The pages of the Air panel.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_EDITOR_AIR_PAGE_LEVEL,
	LRG_EDITOR_AIR_PAGE_ROOMS,
	LRG_EDITOR_AIR_PAGE_MATERIALS,
	LRG_EDITOR_AIR_PAGE_SOUNDS,
	LRG_EDITOR_AIR_PAGE_SLICE,
	LRG_EDITOR_AIR_PAGE_BAKE,
	LRG_EDITOR_AIR_PAGE_CHECK
} LrgEditorAirPage;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_air_page_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_AIR_PAGE (lrg_editor_air_page_get_type ())

/**
 * LrgEditorAirOverlay:
 * @LRG_EDITOR_AIR_OVERLAY_PARTS: guns, vents, tanks and the other parts of the air
 * @LRG_EDITOR_AIR_OVERLAY_ROOMS: boxes around rooms with their volume
 * @LRG_EDITOR_AIR_OVERLAY_OPENINGS: openings with their area
 * @LRG_EDITOR_AIR_OVERLAY_WALLS: the surfaces the grid sees near the middle of the view
 * @LRG_EDITOR_AIR_OVERLAY_WAYS: the ways of sounds to the listener
 * @LRG_EDITOR_AIR_OVERLAY_SLICE: the slice, while the level plays
 *
 * What is drawn into the viewports.
 *
 * Since: 0.36
 */
typedef enum /*< flags >*/
{
	LRG_EDITOR_AIR_OVERLAY_PARTS    = 1 << 0,
	LRG_EDITOR_AIR_OVERLAY_ROOMS    = 1 << 1,
	LRG_EDITOR_AIR_OVERLAY_OPENINGS = 1 << 2,
	LRG_EDITOR_AIR_OVERLAY_WALLS    = 1 << 3,
	LRG_EDITOR_AIR_OVERLAY_WAYS     = 1 << 4,
	LRG_EDITOR_AIR_OVERLAY_SLICE    = 1 << 5
} LrgEditorAirOverlay;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_air_overlay_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_AIR_OVERLAY (lrg_editor_air_overlay_get_type ())

#define LRG_TYPE_EDITOR_AIR_PANEL (lrg_editor_air_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorAirPanel, lrg_editor_air_panel, LRG, EDITOR_AIR_PANEL, LrgContainer)

/**
 * lrg_editor_air_panel_new:
 * @app: the editor application
 *
 * Creates the panel and registers its actions (`air.show`, `air.breathe`,
 * `air.check`, `air.bake`, `air.cancel-bake` and one for each overlay) and the IPC
 * methods `air.show` and `air.slice`.
 *
 * Returns: (transfer full): a new #LrgEditorAirPanel
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgEditorAirPanel * lrg_editor_air_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_air_panel_find:
 * @app: the editor application
 *
 * Returns: (transfer none) (nullable): the panel of @app
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgEditorAirPanel * lrg_editor_air_panel_find (LrgEditorApp *app);

/**
 * lrg_editor_air_panel_get_page:
 * @self: an #LrgEditorAirPanel
 *
 * Returns: the page that is shown
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgEditorAirPage lrg_editor_air_panel_get_page (LrgEditorAirPanel *self);

/**
 * lrg_editor_air_panel_set_page:
 * @self: an #LrgEditorAirPanel
 * @page: a page
 *
 * Turns to a page.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_air_panel_set_page (LrgEditorAirPanel *self,
                                    LrgEditorAirPage   page);

/**
 * lrg_editor_air_panel_get_overlay:
 * @self: an #LrgEditorAirPanel
 *
 * Returns: what is drawn into the viewports
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgEditorAirOverlay lrg_editor_air_panel_get_overlay (LrgEditorAirPanel *self);

/**
 * lrg_editor_air_panel_set_overlay:
 * @self: an #LrgEditorAirPanel
 * @overlay: what to draw
 *
 * Only the parts are drawn at first.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_air_panel_set_overlay (LrgEditorAirPanel   *self,
                                       LrgEditorAirOverlay  overlay);

/**
 * lrg_editor_air_panel_set_slice:
 * @self: an #LrgEditorAirPanel
 * @quantity: what to show
 * @species: which gas, for %LRG_AIR_QUANTITY_GAS
 * @axis: 0, 1 or 2: the axis it stands across
 * @at: where on that axis
 *
 * Sets the slice, and shows it while the level plays.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_air_panel_set_slice (LrgEditorAirPanel *self,
                                     LrgAirQuantity     quantity,
                                     LrgAirSpecies      species,
                                     guint              axis,
                                     gfloat             at);

/**
 * lrg_editor_air_panel_breathe:
 * @self: an #LrgEditorAirPanel
 * @error: return location for a #GError
 *
 * Gives the level air: `air3d` around all of it, unless there is one, and for
 * each thing the material its names say.  One undo step.  The page of the
 * materials then shows what was guessed.
 *
 * The editor stands still until the level is read; the first time its meshes are
 * made for that, which can take many seconds.  The panel's own button and the IPC
 * method air.breathe do not stop it.
 *
 * Returns: whether anything changed
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_air_panel_breathe (LrgEditorAirPanel  *self,
                                       GError            **error);

/**
 * lrg_editor_air_panel_check:
 * @self: an #LrgEditorAirPanel
 *
 * Looks at the level again if it changed, and waits for it: the editor stands
 * still for seconds in a large level, and longer the first time, when its meshes
 * are made.  The panel's own button and the IPC method air.info do not stop it.
 *
 * Returns: how much is to be said about it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_air_panel_check (LrgEditorAirPanel *self);

/**
 * lrg_editor_air_panel_bake:
 * @self: an #LrgEditorAirPanel
 * @error: return location for a #GError
 *
 * Starts a bake with what the panel says, as a job.
 *
 * The bake goes on beside the editor, but if the level has changed since it was
 * looked at, the editor first stands still until that is done, for seconds in a
 * large level.  The panel's own button and the IPC method air.bake do not stop it.
 *
 * Returns: (transfer none) (nullable): the job
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgEditorJob * lrg_editor_air_panel_bake (LrgEditorAirPanel  *self,
                                          GError            **error);

/**
 * lrg_editor_air_panel_record_overlay:
 * @self: an #LrgEditorAirPanel
 * @draw: where it goes; it is emptied first
 *
 * Draws what the viewports show of the air.
 *
 * Returns: how many shapes there are
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_air_panel_record_overlay (LrgEditorAirPanel *self,
                                           LrgDebugDraw      *draw);

/**
 * lrg_editor_air_panel_paint_handles:
 * @self: an #LrgEditorAirPanel
 * @list: a paint list
 * @theme: the theme
 * @view: the view of the viewport
 * @ox: where the viewport begins
 * @oy: where the viewport begins
 * @scale: pixels of the list for one of the view
 *
 * Paints the handles of the selected part: sides of boxes, radii.
 *
 * Returns: how many there are
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_air_panel_paint_handles (LrgEditorAirPanel   *self,
                                          LrgPaintList        *list,
                                          LrgTheme            *theme,
                                          const LrgEditorView *view,
                                          gfloat               ox,
                                          gfloat               oy,
                                          gfloat               scale);

/**
 * lrg_editor_air_panel_handle_press:
 * @self: an #LrgEditorAirPanel
 * @view: the view of the viewport
 * @button: which button went down
 * @u: x in the view
 * @v: y in the view
 *
 * Takes hold of a handle.  Another button while one is held puts it back.
 *
 * Returns: whether the press was for a handle
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_air_panel_handle_press (LrgEditorAirPanel   *self,
                                            const LrgEditorView *view,
                                            gint                 button,
                                            gfloat               u,
                                            gfloat               v);

/**
 * lrg_editor_air_panel_handle_motion:
 * @self: an #LrgEditorAirPanel
 * @view: the view of the viewport
 * @u: x in the view
 * @v: y in the view
 * @snap: whether values go in steps
 * @repaint: (out) (optional): whether another handle is lit now
 *
 * Pulls the handle that is held.
 *
 * Returns: whether one is held
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_air_panel_handle_motion (LrgEditorAirPanel   *self,
                                             const LrgEditorView *view,
                                             gfloat               u,
                                             gfloat               v,
                                             gboolean             snap,
                                             gboolean            *repaint);

/**
 * lrg_editor_air_panel_handle_release:
 * @self: an #LrgEditorAirPanel
 *
 * Lets go: all of the pull is one undo step.
 *
 * Returns: whether one was held
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_air_panel_handle_release (LrgEditorAirPanel *self);

G_END_DECLS
