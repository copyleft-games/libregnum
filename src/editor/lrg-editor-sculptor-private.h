/* lrg-editor-sculptor-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What other parts of the editor need of lrg-editor-sculptor.c.
 */

#pragma once

#include "lrg-editor-sculptor.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"

G_BEGIN_DECLS

/* What draws the sculpt of a node, or NULL when it has none. */
G_GNUC_INTERNAL LrgMeshRendererComponent * editor_sculptor_get_renderer (LrgEditor *editor,
                                                                         LrgNode   *node);

/* Whether a ray of the world meets the shape of a node that lrg_editor_sculptor_open()
 * would first copy into a new file.  %TRUE for one that has its file. */
G_GNUC_INTERNAL gboolean editor_sculptor_hits (LrgEditor    *editor,
                                               LrgNode      *node,
                                               const gfloat *origin,
                                               const gfloat *direction);

/* The files that are not saved (transfer full). */
G_GNUC_INTERNAL GPtrArray * editor_sculptor_list_unsaved (LrgEditor *editor);

/* The .rmesh file a node shows, NULL for something else (transfer full). */
G_GNUC_INTERNAL gchar * editor_sculptor_get_path (LrgEditor *editor,
                                                  LrgNode   *node);

/* While the level plays: Stop brings the level back, but would not bring back a
 * sculpt or its file.  Those who change or save one ask first. */
G_GNUC_INTERNAL void     editor_sculptor_set_locked (LrgEditor *editor,
                                                     gboolean   locked);
G_GNUC_INTERNAL gboolean editor_sculptor_get_locked (LrgEditor *editor);

typedef enum
{
	EDITOR_AUTOSAVE_WRITE,    /* what is not saved, and TIDY */
	EDITOR_AUTOSAVE_TIDY,     /* only remove those of what is saved */
	EDITOR_AUTOSAVE_DROP      /* remove all */
} EditorAutosaveMode;

/* Where the autosave of a file goes (transfer full). */
typedef gchar * (*EditorAutosaveName) (const gchar *path,
                                       gpointer     user_data);

/* Tries all of them; the error is that of the first that failed. */
G_GNUC_INTERNAL gboolean editor_sculptor_autosave (LrgEditor           *editor,
                                                   EditorAutosaveMode   mode,
                                                   EditorAutosaveName   name,
                                                   gpointer             user_data,
                                                   GError             **error);

/* Opens the file @node shows with the shape in @autosave, not saved. */
G_GNUC_INTERNAL gboolean editor_sculptor_restore (LrgEditor    *editor,
                                                  LrgNode      *node,
                                                  const gchar  *autosave,
                                                  GError      **error);

G_END_DECLS
