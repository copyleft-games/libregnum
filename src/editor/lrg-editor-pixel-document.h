/* lrg-editor-pixel-document.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorPixelDocument - a pixel art file open in the editor: an
 * #LrgPixelAnimation with a tool, a colour, one undo list over drawing,
 * layers and frames, and a file.  The drawing tab and the pixel.* IPC
 * methods work on the same documents, so an agent's strokes show in the
 * window and can be undone there.  No window is needed.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../pixelart/lrg-pixel-animation.h"
#include "../pixelart/lrg-pixel-painter.h"

G_BEGIN_DECLS

/**
 * LrgEditorPixelTool:
 * @LRG_EDITOR_PIXEL_TOOL_PENCIL: draw with the brush
 * @LRG_EDITOR_PIXEL_TOOL_ERASER: erase with the brush
 * @LRG_EDITOR_PIXEL_TOOL_SHADE: move the pixels along their ramp in the
 *   palette, lighter or (with the other button) darker
 * @LRG_EDITOR_PIXEL_TOOL_LINE: a straight line
 * @LRG_EDITOR_PIXEL_TOOL_RECTANGLE: a rectangle, see
 *   #LrgEditorPixelDocument:filled
 * @LRG_EDITOR_PIXEL_TOOL_ELLIPSE: an ellipse in the box that is dragged
 * @LRG_EDITOR_PIXEL_TOOL_FILL: fill an area, see
 *   #LrgEditorPixelDocument:contiguous
 * @LRG_EDITOR_PIXEL_TOOL_GRADIENT: a dithered change from the colour to the
 *   second colour
 * @LRG_EDITOR_PIXEL_TOOL_PICKER: take the colour of a pixel
 * @LRG_EDITOR_PIXEL_TOOL_SELECT: select a rectangle; a click selects nothing
 * @LRG_EDITOR_PIXEL_TOOL_WAND: select an area of one colour
 * @LRG_EDITOR_PIXEL_TOOL_MOVE: move the selected pixels, or the whole layer
 *
 * What the pointer does on the canvas.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_EDITOR_PIXEL_TOOL_PENCIL,
	LRG_EDITOR_PIXEL_TOOL_ERASER,
	LRG_EDITOR_PIXEL_TOOL_SHADE,
	LRG_EDITOR_PIXEL_TOOL_LINE,
	LRG_EDITOR_PIXEL_TOOL_RECTANGLE,
	LRG_EDITOR_PIXEL_TOOL_ELLIPSE,
	LRG_EDITOR_PIXEL_TOOL_FILL,
	LRG_EDITOR_PIXEL_TOOL_GRADIENT,
	LRG_EDITOR_PIXEL_TOOL_PICKER,
	LRG_EDITOR_PIXEL_TOOL_SELECT,
	LRG_EDITOR_PIXEL_TOOL_WAND,
	LRG_EDITOR_PIXEL_TOOL_MOVE
} LrgEditorPixelTool;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_pixel_tool_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_PIXEL_TOOL (lrg_editor_pixel_tool_get_type ())

/**
 * LRG_EDITOR_PIXEL_MAX_SIZE:
 *
 * The widest and highest canvas the editor opens.
 *
 * Since: 0.34
 */
#define LRG_EDITOR_PIXEL_MAX_SIZE (4096)

#define LRG_TYPE_EDITOR_PIXEL_DOCUMENT (lrg_editor_pixel_document_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorPixelDocument, lrg_editor_pixel_document, LRG, EDITOR_PIXEL_DOCUMENT, GObject)

/**
 * lrg_editor_pixel_document_new:
 * @width: canvas width, 1 to %LRG_EDITOR_PIXEL_MAX_SIZE
 * @height: canvas height
 *
 * Creates an empty picture with one layer, one frame and the "studio32" palette.
 *
 * Returns: (transfer full): a new #LrgEditorPixelDocument
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorPixelDocument * lrg_editor_pixel_document_new (gint width,
                                                        gint height);

/**
 * lrg_editor_pixel_document_new_from_file:
 * @path: (type filename): an .aseprite, .ase, .png or other image file
 * @error: return location for a #GError
 *
 * Reads a picture.  An image file becomes one layer and one frame, with a
 * palette of its colours (at most 64).
 *
 * Returns: (transfer full) (nullable): a new #LrgEditorPixelDocument
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorPixelDocument * lrg_editor_pixel_document_new_from_file (const gchar  *path,
                                                                  GError      **error);

/**
 * lrg_editor_pixel_document_can_open:
 * @path: a file name
 *
 * Returns: whether the name ends in .aseprite, .ase or .png
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_can_open (const gchar *path);

/* --- The documents of an editor ------------------------------------------ */

/**
 * lrg_editor_pixel_document_open:
 * @editor: an #LrgEditor
 * @path: (type filename): an absolute path
 * @error: return location for a #GError
 *
 * Gives the open document of a file, or opens it.
 *
 * Returns: (transfer none) (nullable): the document, kept by @editor
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorPixelDocument * lrg_editor_pixel_document_open (LrgEditor    *editor,
                                                         const gchar  *path,
                                                         GError      **error);

/**
 * lrg_editor_pixel_document_find:
 * @editor: an #LrgEditor
 * @path: (nullable) (type filename): an absolute path, or %NULL for the
 *   document used last
 *
 * Returns: (transfer none) (nullable): an open document
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorPixelDocument * lrg_editor_pixel_document_find (LrgEditor   *editor,
                                                         const gchar *path);

/**
 * lrg_editor_pixel_document_list:
 * @editor: an #LrgEditor
 *
 * Returns: (transfer container) (element-type LrgEditorPixelDocument): the
 *   open documents, the one used last at the end
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GList * lrg_editor_pixel_document_list (LrgEditor *editor);

/**
 * lrg_editor_pixel_document_close:
 * @editor: an #LrgEditor
 * @document: one of its documents
 *
 * Forgets a document, with what is not saved.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_pixel_document_close (LrgEditor              *editor,
                                      LrgEditorPixelDocument *document);

/* --- The picture --------------------------------------------------------- */

/**
 * lrg_editor_pixel_document_get_animation:
 * @self: an #LrgEditorPixelDocument
 *
 * Gets the picture.  Undo may replace it: ask again after
 * #LrgEditorPixelDocument::changed.  Put changes between
 * lrg_editor_pixel_document_begin() and lrg_editor_pixel_document_end().
 *
 * Returns: (transfer none): the layers and frames
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelAnimation * lrg_editor_pixel_document_get_animation (LrgEditorPixelDocument *self);

/**
 * lrg_editor_pixel_document_get_image_document:
 * @self: an #LrgEditorPixelDocument
 *
 * Returns: (transfer none): the layers of the current frame
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgImageDocument * lrg_editor_pixel_document_get_image_document (LrgEditorPixelDocument *self);

/**
 * lrg_editor_pixel_document_get_painter:
 * @self: an #LrgEditorPixelDocument
 *
 * Returns: (transfer none): the painter, set up like the tool; undo may
 *   replace it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelPainter * lrg_editor_pixel_document_get_painter (LrgEditorPixelDocument *self);

/**
 * lrg_editor_pixel_document_get_palette:
 * @self: an #LrgEditorPixelDocument
 *
 * Returns: (transfer none): the palette
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette * lrg_editor_pixel_document_get_palette (LrgEditorPixelDocument *self);

/**
 * lrg_editor_pixel_document_get_serial:
 * @self: an #LrgEditorPixelDocument
 *
 * Returns: a number that changes whenever the picture looks different
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_pixel_document_get_serial (LrgEditorPixelDocument *self);

/**
 * lrg_editor_pixel_document_render:
 * @self: an #LrgEditorPixelDocument
 * @onion: show the neighbouring frames through
 *   (#LrgEditorPixelDocument:onion-before and
 *   #LrgEditorPixelDocument:onion-after)
 *
 * Returns: (transfer full): the current frame
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_editor_pixel_document_render (LrgEditorPixelDocument *self,
                                             gboolean                onion);

/* --- Colours and the pointer --------------------------------------------- */

/**
 * lrg_editor_pixel_document_set_color:
 * @self: an #LrgEditorPixelDocument
 * @second: the second colour, which the other button draws with
 * @color: the colour
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_pixel_document_set_color (LrgEditorPixelDocument *self,
                                          gboolean                second,
                                          const GrlColor         *color);

/**
 * lrg_editor_pixel_document_get_color:
 * @self: an #LrgEditorPixelDocument
 * @second: the second colour
 * @out_color: (out caller-allocates): the colour
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_pixel_document_get_color (LrgEditorPixelDocument *self,
                                          gboolean                second,
                                          GrlColor               *out_color);

/**
 * lrg_editor_pixel_document_press:
 * @self: an #LrgEditorPixelDocument
 * @x: column
 * @y: row
 * @second: use the second colour (the other mouse button)
 *
 * Puts the tool down.
 *
 * Returns: %FALSE when nothing can be done there, for example on a locked
 *   layer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_press (LrgEditorPixelDocument *self,
                                          gint                    x,
                                          gint                    y,
                                          gboolean                second);

/**
 * lrg_editor_pixel_document_drag:
 * @self: an #LrgEditorPixelDocument
 * @x: column
 * @y: row
 *
 * Moves the tool.  The picture shows the shape as it would become.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_pixel_document_drag (LrgEditorPixelDocument *self,
                                     gint                    x,
                                     gint                    y);

/**
 * lrg_editor_pixel_document_release:
 * @self: an #LrgEditorPixelDocument
 * @keep: %FALSE takes everything since the press back
 *
 * Lifts the tool.  What was drawn is one undo step.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_pixel_document_release (LrgEditorPixelDocument *self,
                                        gboolean                keep);

/**
 * lrg_editor_pixel_document_is_drawing:
 * @self: an #LrgEditorPixelDocument
 *
 * Returns: whether the tool is down
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_is_drawing (LrgEditorPixelDocument *self);

/* --- Changes and undo ---------------------------------------------------- */

/**
 * lrg_editor_pixel_document_begin:
 * @self: an #LrgEditorPixelDocument
 * @label: what the undo step is called
 * @whole: remember the whole picture: for layers, frames, tags, the palette
 *   and the canvas size.  %FALSE remembers only the pixels of the active
 *   layer in the current frame
 * @error: return location for a #GError
 *
 * Starts a change that undo takes back in one step.
 *
 * Returns: %FALSE when the picture could not be remembered, or a change is
 *   going on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_begin (LrgEditorPixelDocument  *self,
                                          const gchar             *label,
                                          gboolean                 whole,
                                          GError                 **error);

/**
 * lrg_editor_pixel_document_end:
 * @self: an #LrgEditorPixelDocument
 * @keep: %FALSE when it failed: what was changed is taken back
 *
 * Ends a change.  When the pixels are as before, there is no undo step.
 *
 * Returns: whether there is a new undo step
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_end (LrgEditorPixelDocument *self,
                                        gboolean                keep);

/**
 * lrg_editor_pixel_document_undo:
 * @self: an #LrgEditorPixelDocument
 *
 * Returns: %FALSE when there is nothing to undo
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_undo (LrgEditorPixelDocument *self);

/**
 * lrg_editor_pixel_document_redo:
 * @self: an #LrgEditorPixelDocument
 *
 * Returns: %FALSE when there is nothing to redo
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_redo (LrgEditorPixelDocument *self);

/**
 * lrg_editor_pixel_document_get_undo_label:
 * @self: an #LrgEditorPixelDocument
 * @redo: the next redo step instead
 *
 * Returns: (nullable): what undo (or redo) would take back
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_pixel_document_get_undo_label (LrgEditorPixelDocument *self,
                                                        gboolean                redo);

/* --- Layers and frames --------------------------------------------------- */

/**
 * lrg_editor_pixel_document_add_layer:
 * @self: an #LrgEditorPixelDocument
 * @name: (nullable): its name, or %NULL to number it
 *
 * Adds an empty layer above the active one and activates it.
 *
 * Returns: its index, or -1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_editor_pixel_document_add_layer (LrgEditorPixelDocument *self,
                                          const gchar            *name);

/**
 * lrg_editor_pixel_document_duplicate_layer:
 * @self: an #LrgEditorPixelDocument
 * @layer: a layer
 *
 * Copies a layer, in every frame, above itself.
 *
 * Returns: the copy's index, or -1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_editor_pixel_document_duplicate_layer (LrgEditorPixelDocument *self,
                                                guint                   layer);

/**
 * lrg_editor_pixel_document_remove_layer:
 * @self: an #LrgEditorPixelDocument
 * @layer: a layer
 *
 * Returns: %FALSE for the only layer or one out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_remove_layer (LrgEditorPixelDocument *self,
                                                 guint                   layer);

/**
 * lrg_editor_pixel_document_move_layer:
 * @self: an #LrgEditorPixelDocument
 * @from: a layer
 * @to: its new index, 0 is at the bottom
 *
 * Returns: %FALSE when an index is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_move_layer (LrgEditorPixelDocument *self,
                                               guint                   from,
                                               guint                   to);

/**
 * lrg_editor_pixel_document_set_active_layer:
 * @self: an #LrgEditorPixelDocument
 * @layer: a layer
 *
 * Chooses the layer to draw on.  Not an undo step.
 *
 * Returns: %FALSE when @layer is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_set_active_layer (LrgEditorPixelDocument *self,
                                                     guint                   layer);

/**
 * lrg_editor_pixel_document_add_frame:
 * @self: an #LrgEditorPixelDocument
 * @copy: copy the current frame, or add an empty one
 *
 * Adds a frame after the current one and shows it.
 *
 * Returns: its index, or -1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_editor_pixel_document_add_frame (LrgEditorPixelDocument *self,
                                          gboolean                copy);

/**
 * lrg_editor_pixel_document_remove_frame:
 * @self: an #LrgEditorPixelDocument
 * @frame: a frame
 *
 * Returns: %FALSE for the only frame or one out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_remove_frame (LrgEditorPixelDocument *self,
                                                 guint                   frame);

/**
 * lrg_editor_pixel_document_move_frame:
 * @self: an #LrgEditorPixelDocument
 * @from: a frame
 * @to: its new index
 *
 * Returns: %FALSE when an index is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_move_frame (LrgEditorPixelDocument *self,
                                               guint                   from,
                                               guint                   to);

/**
 * lrg_editor_pixel_document_set_frame:
 * @self: an #LrgEditorPixelDocument
 * @frame: a frame
 *
 * Shows a frame.  Not an undo step.
 *
 * Returns: %FALSE when @frame is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_set_frame (LrgEditorPixelDocument *self,
                                              guint                   frame);

/* --- Files --------------------------------------------------------------- */

/**
 * lrg_editor_pixel_document_get_path:
 * @self: an #LrgEditorPixelDocument
 *
 * Returns: (nullable) (type filename): the file, %NULL before the first save
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_pixel_document_get_path (LrgEditorPixelDocument *self);

/**
 * lrg_editor_pixel_document_get_dirty:
 * @self: an #LrgEditorPixelDocument
 *
 * Returns: whether there are changes that are not saved
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_get_dirty (LrgEditorPixelDocument *self);

/**
 * lrg_editor_pixel_document_save:
 * @self: an #LrgEditorPixelDocument
 * @path: (nullable) (type filename): where to, or %NULL for its own file.
 *   A new path becomes the document's
 * @error: return location for a #GError
 *
 * Saves as .aseprite (or .ase), which keeps everything, or as .png.  A PNG
 * has one layer and one frame: a picture with more is refused with
 * %G_IO_ERROR_NOT_SUPPORTED, use lrg_editor_pixel_document_export().
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_save (LrgEditorPixelDocument  *self,
                                         const gchar             *path,
                                         GError                 **error);

/**
 * lrg_editor_pixel_document_export:
 * @self: an #LrgEditorPixelDocument
 * @path: (type filename): a .png, .gif, .rsprite or .aseprite file
 * @scale: whole factor to enlarge by, 1 to 32 (not for .rsprite and
 *   .aseprite)
 * @error: return location for a #GError
 *
 * Writes a copy for others: the current frame (.png), the animation (.gif),
 * a sprite sheet with a clip per tag (.rsprite, see
 * lrg_editor_pixel_document_export_sheet()) or an Aseprite file.  The document
 * keeps its own file.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_export (LrgEditorPixelDocument  *self,
                                           const gchar             *path,
                                           guint                    scale,
                                           GError                 **error);

/**
 * lrg_editor_pixel_document_export_sheet:
 * @self: an #LrgEditorPixelDocument
 * @path: (type filename): a .rsprite file
 * @source: (type filename) (nullable): a file the pixels come from, which is
 *   not to be replaced
 * @out_image: (out) (optional) (transfer full) (type filename): the image
 *   that was written
 * @error: return location for a #GError
 *
 * Writes a sprite sheet with a clip per tag, and its image beside it.  The
 * image of "hero.rsprite" is "hero.png", or "hero-sheet.png",
 * "hero-sheet-2.png" and so on when a file of that name exists that is not
 * the earlier output of the same sheet.  Exporting again replaces that
 * output.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_pixel_document_export_sheet (LrgEditorPixelDocument  *self,
                                                 const gchar             *path,
                                                 const gchar             *source,
                                                 gchar                  **out_image,
                                                 GError                 **error);

G_END_DECLS
