/* lrg-sheet-file-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Where generated sheet images go.  A tool that is asked for hero.rsprite
 * also writes hero.png, which nobody named: it must never replace a picture
 * somebody else made.
 */

#pragma once

#include <graylib.h>

G_BEGIN_DECLS

#pragma GCC visibility push(hidden)

/* whether the file @path is one of the pictures the sheet is made from */
typedef gboolean (*LrgSheetUsesFunc) (const gchar *path,
                                      gpointer     user_data);

/* @path as seen from the folder @dir, which is where readers start */
gchar    *_lrg_sheet_relative_path (const gchar *path,
                                    const gchar *dir);

/* Whether the file is one _lrg_sheet_write_image() wrote.  A picture that
 * was edited since no longer counts. */
gboolean  _lrg_sheet_is_generated  (const gchar *path);

/* The path of the images of @sheet_path without their endings: the first of
 * hero, hero-sheet, hero-sheet-2 ... for which no file of @endings (such as
 * ".png" and "-normal.png") exists or all are the earlier output of the same
 * sheet and not in use by it (@uses, nullable). */
gchar    *_lrg_sheet_pick_stem     (const gchar         *sheet_path,
                                    const gchar *const  *endings,
                                    LrgSheetUsesFunc     uses,
                                    gpointer             user_data);

/* Writes a PNG marked as generated; a failed write leaves an old file as it
 * was. */
gboolean  _lrg_sheet_write_image   (GrlImage            *image,
                                    const gchar         *path,
                                    GError             **error);

#pragma GCC visibility pop

G_END_DECLS
