/* lrg-editor-pixel-document-private.h - Autosaves of open pixel art
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the application's autosave needs of lrg-editor-pixel-document.c.
 */

#pragma once

#include "lrg-editor-pixel-document.h"
#include "lrg-editor-sculptor-private.h"

G_BEGIN_DECLS

/* As editor_sculptor_autosave(), for the open pictures.  Autosaves are
 * .aseprite files whatever the picture is, so that nothing is lost. */
G_GNUC_INTERNAL gboolean editor_pixel_documents_autosave (LrgEditor           *editor,
                                                          EditorAutosaveMode   mode,
                                                          EditorAutosaveName   name,
                                                          gpointer             user_data,
                                                          GError             **error);

/* Called for every document that is read from its file, by a tab or over IPC,
 * before anybody can change it. */
typedef void (*EditorPixelOpened) (LrgEditorPixelDocument *document,
                                   gpointer                user_data);

/* One per editor; NULL for none. */
G_GNUC_INTERNAL void editor_pixel_documents_set_opened_func (LrgEditor         *editor,
                                                             EditorPixelOpened  func,
                                                             gpointer           user_data);

/* Puts the picture of an autosave into @self as one step, so that Undo shows
 * the file again. */
G_GNUC_INTERNAL gboolean editor_pixel_document_restore (LrgEditorPixelDocument  *self,
                                                        const gchar             *autosave,
                                                        GError                 **error);

G_END_DECLS
