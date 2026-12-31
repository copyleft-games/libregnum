/* lrg-editor-foot-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * People on foot in the editor: whose feet are planted, what is on them, what that does on
 * each ground, and what will not work.  Used by the panel and by the foot.* methods.
 */

#pragma once

#include <json-glib/json-glib.h>
#include "lrg-editor.h"
#include "lrg-editor-server.h"
#include "lrg-editor-vehicle-private.h"
#include "../foot/lrg-walker-component.h"

G_BEGIN_DECLS

/* One line of the table: 80 kg, or what the walker weighs, on both feet in turn. */
typedef struct
{
	const gchar *ground;         /* in words */
	gdouble      sinks;          /* m; NAN on a hard floor */
	gdouble      holds;          /* by the weight */
	gdouble      walk;           /* dB at 1 m of a walk */
	gdouble      sneak;
	gdouble      power;          /* W of a walk at 1.3 m/s */
} EditorFootLine;

/* @node, or the nearest above it, with a walker3d; NULL for none */
G_GNUC_INTERNAL LrgNode *          editor_foot_of       (LrgNode *node);
G_GNUC_INTERNAL LrgComponentDesc * editor_foot_desc     (LrgNode *node,
                                                         guint   *out_index);
/* (transfer container) */
G_GNUC_INTERNAL GPtrArray *        editor_foot_in_level (LrgEditor *editor);

/* What `footwear` names; a file is looked for in the project first.  NULL with @error. */
G_GNUC_INTERNAL LrgFootwear *      editor_foot_load     (const gchar  *project_dir,
                                                         const gchar  *text,
                                                         GError      **error);

/* Puts it on, and gives feet to a node that has none; one step to undo. */
G_GNUC_INTERNAL gboolean           editor_foot_put_on   (LrgEditor    *editor,
                                                         LrgNode      *node,
                                                         const gchar  *footwear,
                                                         GError      **error);

/* (transfer full) (element-type EditorFootLine) */
G_GNUC_INTERNAL GArray *           editor_foot_table    (LrgFootwear *shoe,
                                                         gdouble      mass);

/* The worst first; @node nullable: all.  (transfer full) (element-type EditorVehicleFinding) */
G_GNUC_INTERNAL GArray *           editor_foot_check    (LrgEditor   *editor,
                                                         const gchar *project_dir,
                                                         LrgNode     *node);

/* The node that a method means: the one it names, the selected one, or the only one */
G_GNUC_INTERNAL LrgNode *          editor_foot_named    (LrgEditor   *editor,
                                                         JsonObject  *params,
                                                         GError     **error);

G_END_DECLS
