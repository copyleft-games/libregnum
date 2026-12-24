/* lrg-editor-render-panel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorRenderPanel: the Render panel of lrgeditor.  It path traces a
 * still of the level from the viewport or a camera, or films a sequence,
 * shows the picture as it gets better, and can stop the work.  Its jobs are
 * those of render.still and render.sequence.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../ui/lrg-container.h"
#include "../lrg-editor-job.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

/**
 * LRG_EDITOR_RENDER_PANEL_ID:
 *
 * The dock panel id of the Render panel ("render").
 *
 * Since: 0.34
 */
#define LRG_EDITOR_RENDER_PANEL_ID "render"

#define LRG_TYPE_EDITOR_RENDER_PANEL (lrg_editor_render_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorRenderPanel, lrg_editor_render_panel, LRG, EDITOR_RENDER_PANEL, LrgContainer)

/**
 * lrg_editor_render_panel_new:
 * @app: the editor application
 *
 * Creates the panel, and registers its actions (render.show, render.start,
 * render.cancel) and IPC methods (render.show; render.still learns the
 * camera "viewport").
 *
 * Returns: (transfer full): a new #LrgEditorRenderPanel
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorRenderPanel * lrg_editor_render_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_render_panel_find:
 * @app: the editor application
 *
 * Returns: (transfer none) (nullable): the panel of @app
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorRenderPanel * lrg_editor_render_panel_find (LrgEditorApp *app);

/**
 * lrg_editor_render_panel_get_film:
 * @self: an #LrgEditorRenderPanel
 *
 * Returns: whether the panel films a sequence, or makes a still
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_render_panel_get_film (LrgEditorRenderPanel *self);

/**
 * lrg_editor_render_panel_set_film:
 * @self: an #LrgEditorRenderPanel
 * @film: film a sequence, or make a still
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_render_panel_set_film (LrgEditorRenderPanel *self,
                                       gboolean              film);

/**
 * lrg_editor_render_panel_start:
 * @self: an #LrgEditorRenderPanel
 * @error: return location for a #GError
 *
 * Renders with the panel's settings, as its button does.
 *
 * Returns: (transfer none) (nullable): the job
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorJob * lrg_editor_render_panel_start (LrgEditorRenderPanel  *self,
                                              GError               **error);

G_END_DECLS
