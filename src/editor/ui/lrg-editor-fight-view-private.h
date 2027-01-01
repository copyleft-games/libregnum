/* lrg-editor-fight-view-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The page Fighters of the Life panel, and what the viewports show of who fights.  A part of that
 * panel in a file of its own: the panel tells it when time passes, and frees it.
 */

#pragma once

#include "lrg-editor-app.h"
#include "../../debug/lrg-debug-draw.h"
#include "../../paint/lrg-paint-list.h"
#include "../../ui/lrg-theme.h"
#include "../../ui/lrg-widget.h"
#include "../../world3d/lrg-world3d.h"
#include "../lrg-editor-math.h"

G_BEGIN_DECLS

typedef struct _EditorFightView EditorFightView;

/* What its chips and actions ask of the panel */
typedef struct
{
	void     (*show)    (gpointer user_data);     /* this page */
	void     (*overlay) (gpointer user_data);     /* on or off */
	gboolean (*drawn)   (gpointer user_data);     /* whether it is on */
	void     (*redraw)  (gpointer user_data);     /* the viewports */
} EditorFightViewFuncs;

/* Fills @page, a box, and adds the actions and the live fight.info */
G_GNUC_INTERNAL EditorFightView * editor_fight_view_new  (LrgEditorApp               *app,
                                                          LrgWidget                  *page,
                                                          const EditorFightViewFuncs *funcs,
                                                          gpointer                    user_data);
G_GNUC_INTERNAL void              editor_fight_view_free (EditorFightView *self);

/* Once a frame.  @world: the one that plays, or NULL; @changed: counts the changes of the level;
 * @still: us since the last one; @wanted: whether anybody looks */
G_GNUC_INTERNAL void              editor_fight_view_tick (EditorFightView *self,
                                                          LrgWorld3D      *world,
                                                          guint            changed,
                                                          gint64           still,
                                                          gboolean         wanted);
/* Before the page is drawn.  Returns whether something goes on. */
G_GNUC_INTERNAL gboolean          editor_fight_view_sync (EditorFightView *self);

/* Return how many things were drawn or painted */
G_GNUC_INTERNAL guint             editor_fight_view_draw  (EditorFightView *self,
                                                           LrgDebugDraw    *draw);
G_GNUC_INTERNAL guint             editor_fight_view_paint (EditorFightView     *self,
                                                           LrgPaintList        *list,
                                                           LrgTheme            *theme,
                                                           const LrgEditorView *view,
                                                           gfloat               ox,
                                                           gfloat               oy,
                                                           gfloat               scale);

G_END_DECLS
