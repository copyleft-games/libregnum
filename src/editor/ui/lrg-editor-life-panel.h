/* lrg-editor-life-panel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorLifePanel: the Life panel of lrgeditor.  What the creatures of a level need,
 * notice, remember and do and why, the time of day, places, regions, and what is wrong.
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
 * LRG_EDITOR_LIFE_PANEL_ID:
 *
 * The dock panel id of the Life panel ("life").
 *
 * Since: 0.43
 */
#define LRG_EDITOR_LIFE_PANEL_ID "life"

/**
 * LrgEditorLifePage:
 * @LRG_EDITOR_LIFE_PAGE_LEVEL: the time, the weather, and what the viewports show
 * @LRG_EDITOR_LIFE_PAGE_CREATURES: the creatures, and all about the selected one
 * @LRG_EDITOR_LIFE_PAGE_PLACES: where they eat, drink, sleep and work
 * @LRG_EDITOR_LIFE_PAGE_LAND: the regions and how many animals live there
 * @LRG_EDITOR_LIFE_PAGE_CHECK: what is wrong
 * @LRG_EDITOR_LIFE_PAGE_FIGHTERS: people with guns, and what comes of a fight (Since: 0.56)
 *
 * The pages of the Life panel.
 *
 * Since: 0.43
 */
typedef enum
{
	LRG_EDITOR_LIFE_PAGE_LEVEL,
	LRG_EDITOR_LIFE_PAGE_CREATURES,
	LRG_EDITOR_LIFE_PAGE_PLACES,
	LRG_EDITOR_LIFE_PAGE_LAND,
	LRG_EDITOR_LIFE_PAGE_CHECK,
	LRG_EDITOR_LIFE_PAGE_FIGHTERS
} LrgEditorLifePage;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_life_page_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_LIFE_PAGE (lrg_editor_life_page_get_type ())

/**
 * LrgEditorLifeOverlay:
 * @LRG_EDITOR_LIFE_OVERLAY_NONE: nothing
 * @LRG_EDITOR_LIFE_OVERLAY_WANTS: what each creature does and where it goes for that
 * @LRG_EDITOR_LIFE_OVERLAY_SENSES: what each has noticed, and how far the selected one sees
 * @LRG_EDITOR_LIFE_OVERLAY_SCENT: what smells in the air and on the ground
 * @LRG_EDITOR_LIFE_OVERLAY_LAND: places, regions, herds and homes
 * @LRG_EDITOR_LIFE_OVERLAY_FIGHT: who fights, their footprints and smoke; of the selected one whom
 *   they see, how far they shoot and where their cover is (Since: 0.56)
 *
 * What the viewports show of what lives.
 *
 * Since: 0.43
 */
typedef enum
{
	LRG_EDITOR_LIFE_OVERLAY_NONE,
	LRG_EDITOR_LIFE_OVERLAY_WANTS,
	LRG_EDITOR_LIFE_OVERLAY_SENSES,
	LRG_EDITOR_LIFE_OVERLAY_SCENT,
	LRG_EDITOR_LIFE_OVERLAY_LAND,
	LRG_EDITOR_LIFE_OVERLAY_FIGHT
} LrgEditorLifeOverlay;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_life_overlay_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_LIFE_OVERLAY (lrg_editor_life_overlay_get_type ())

#define LRG_TYPE_EDITOR_LIFE_PANEL (lrg_editor_life_panel_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorLifePanel, lrg_editor_life_panel, LRG, EDITOR_LIFE_PANEL, LrgContainer)

/**
 * lrg_editor_life_panel_new:
 * @app: the editor application
 *
 * The editor makes one itself; see lrg_editor_life_panel_find().
 *
 * Returns: (transfer full): a new #LrgEditorLifePanel
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgEditorLifePanel * lrg_editor_life_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_life_panel_find:
 * @app: the editor application
 *
 * Returns: (transfer none) (nullable): the Life panel of @app
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgEditorLifePanel * lrg_editor_life_panel_find (LrgEditorApp *app);

/**
 * lrg_editor_life_panel_get_page:
 * @self: an #LrgEditorLifePanel
 *
 * Returns: the page that is shown
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgEditorLifePage lrg_editor_life_panel_get_page (LrgEditorLifePanel *self);

/**
 * lrg_editor_life_panel_set_page:
 * @self: an #LrgEditorLifePanel
 * @page: the page to show
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_life_panel_set_page (LrgEditorLifePanel *self,
                                     LrgEditorLifePage   page);

/**
 * lrg_editor_life_panel_get_overlay:
 * @self: an #LrgEditorLifePanel
 *
 * Returns: what the viewports show
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgEditorLifeOverlay lrg_editor_life_panel_get_overlay (LrgEditorLifePanel *self);

/**
 * lrg_editor_life_panel_set_overlay:
 * @self: an #LrgEditorLifePanel
 * @overlay: what the viewports are to show
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_life_panel_set_overlay (LrgEditorLifePanel   *self,
                                        LrgEditorLifeOverlay  overlay);

/**
 * lrg_editor_life_panel_record_overlay:
 * @self: an #LrgEditorLifePanel
 * @draw: where to; what it has is cleared first
 *
 * Returns: how many things were drawn
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_life_panel_record_overlay (LrgEditorLifePanel *self,
                                            LrgDebugDraw        *draw);

/**
 * lrg_editor_life_panel_paint:
 * @self: an #LrgEditorLifePanel
 * @list: where to
 * @theme: its fonts and colours
 * @view: the camera of the viewport
 * @ox: where the picture begins on the screen
 * @oy: where the picture begins on the screen
 * @scale: pixels of the screen for one of @view
 *
 * Paints what creatures do, or what the overlay is about, over the picture.
 *
 * Returns: how many readings were painted
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_life_panel_paint (LrgEditorLifePanel *self,
                                   LrgPaintList        *list,
                                   LrgTheme            *theme,
                                   const LrgEditorView *view,
                                   gfloat               ox,
                                   gfloat               oy,
                                   gfloat               scale);

G_END_DECLS
