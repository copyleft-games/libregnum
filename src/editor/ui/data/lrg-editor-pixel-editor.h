/* lrg-editor-pixel-editor.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorPixelEditor: the pixel art drawing tab of lrgeditor.
 *
 * One tab draws one .aseprite, .ase or .png file (#LrgEditorPixelDocument,
 * shared with the pixel.* IPC methods): tools and their options on the
 * left, the canvas with zoom, pixel grid, selection and onion skin in the
 * middle, colours, palette and layers on the right, the frames with a
 * playing preview below.  Tabs have the dock panel id "pixel:<path>".
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../../lrg-version.h"
#include "../../../ui/lrg-container.h"
#include "../../lrg-editor-pixel-document.h"
#include "../lrg-editor-app.h"

G_BEGIN_DECLS

/**
 * LRG_EDITOR_PIXEL_EDITOR_PANEL_PREFIX:
 *
 * The start of the dock panel id of a drawing tab; the path follows.
 *
 * Since: 0.34
 */
#define LRG_EDITOR_PIXEL_EDITOR_PANEL_PREFIX "pixel:"

#define LRG_TYPE_EDITOR_PIXEL_EDITOR (lrg_editor_pixel_editor_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorPixelEditor, lrg_editor_pixel_editor, LRG, EDITOR_PIXEL_EDITOR, LrgContainer)

/**
 * lrg_editor_pixel_editor_open:
 * @app: the editor application
 * @path: an .aseprite, .ase or .png file, absolute or relative to the project
 * @error: return location for a #GError
 *
 * Opens a picture in a tab beside the sprite editor's, or brings its tab to
 * the front.
 *
 * Returns: (transfer none) (nullable): the tab's content, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorPixelEditor * lrg_editor_pixel_editor_open (LrgEditorApp  *app,
                                                     const gchar   *path,
                                                     GError       **error);

/**
 * lrg_editor_pixel_editor_find:
 * @app: the editor application
 * @path: (nullable): a file, or %NULL for the tab used last
 *
 * Returns: (transfer none) (nullable): the open tab
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorPixelEditor * lrg_editor_pixel_editor_find (LrgEditorApp *app,
                                                     const gchar  *path);

/**
 * lrg_editor_pixel_editor_install:
 * @app: the editor application
 *
 * Registers the pixel.* actions and the pixel.show IPC method.  The
 * application calls it once.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_pixel_editor_install (LrgEditorApp *app);

/**
 * lrg_editor_pixel_editor_get_document:
 * @self: an #LrgEditorPixelEditor
 *
 * Returns: (transfer none): the picture
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorPixelDocument * lrg_editor_pixel_editor_get_document (LrgEditorPixelEditor *self);

/**
 * lrg_editor_pixel_editor_close:
 * @self: an #LrgEditorPixelEditor
 * @force: discard what is not saved
 *
 * Closes the tab and its document.  Without @force a picture with unsaved
 * changes asks first.
 *
 * Returns: %TRUE when it closed, %FALSE when it is asking
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_editor_close (LrgEditorPixelEditor *self,
                                        gboolean              force);

/**
 * lrg_editor_pixel_editor_pixel_to_canvas:
 * @self: an #LrgEditorPixelEditor
 * @x: column
 * @y: row
 * @canvas_x: (out): where the middle of the pixel is in the window
 * @canvas_y: (out): and its height
 *
 * For tests and scripted pointers.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_pixel_editor_pixel_to_canvas (LrgEditorPixelEditor *self,
                                              gint                  x,
                                              gint                  y,
                                              gfloat               *canvas_x,
                                              gfloat               *canvas_y);

/**
 * lrg_editor_pixel_editor_get_zoom:
 * @self: an #LrgEditorPixelEditor
 *
 * Returns: screen pixels per picture pixel
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_editor_pixel_editor_get_zoom (LrgEditorPixelEditor *self);

/**
 * lrg_editor_pixel_editor_set_zoom:
 * @self: an #LrgEditorPixelEditor
 * @zoom: screen pixels per picture pixel, 0.125 to 64, or 0 to fit the
 *   picture into the canvas
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_pixel_editor_set_zoom (LrgEditorPixelEditor *self,
                                       gfloat                zoom);

/**
 * lrg_editor_pixel_editor_get_show_grid:
 * @self: an #LrgEditorPixelEditor
 *
 * Returns: whether lines separate the pixels when they are large enough
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_editor_get_show_grid (LrgEditorPixelEditor *self);

/**
 * lrg_editor_pixel_editor_set_show_grid:
 * @self: an #LrgEditorPixelEditor
 * @show_grid: whether to draw the pixel grid
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_pixel_editor_set_show_grid (LrgEditorPixelEditor *self,
                                            gboolean              show_grid);

/**
 * lrg_editor_pixel_editor_get_playing:
 * @self: an #LrgEditorPixelEditor
 *
 * Returns: whether the preview plays
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_editor_get_playing (LrgEditorPixelEditor *self);

/**
 * lrg_editor_pixel_editor_set_playing:
 * @self: an #LrgEditorPixelEditor
 * @playing: play the frames (those of the current frame's tag, if it has
 *   one) in the preview
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_pixel_editor_set_playing (LrgEditorPixelEditor *self,
                                          gboolean              playing);

G_END_DECLS
