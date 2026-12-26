/* lrg-editor-bench-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the panel "Test bench" and the substance.* methods share: changing materials with
 * undo, who uses one, and the switches of the parts.
 */

#pragma once

#include <glib-object.h>

#include "lrg-editor.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-parts.h"

G_BEGIN_DECLS

/* Something of the open level, or a material, that is made of a material. */
typedef struct
{
	gchar *guid;              /* of a node; NULL: a material */
	gchar *name;
	gchar *what;              /* the property that names it */
} EditorBenchUser;

/* s: how long an answer looks for guesses that matter before it says that it stopped, when
 * who asks cannot wait for it beside the window (lrg_editor_server_dispatch()): that
 * stands still for as long */
#define EDITOR_BENCH_PATIENCE (4.0)

/* The default library, told of the project, with the files as they are now; @project:
 * nullable, then nothing is told. */
G_GNUC_INTERNAL LrgSubstanceLibrary * editor_bench_library     (const gchar *project);
/* Writes a file of three lines, as a step that can be undone; its name in @out_name. */
G_GNUC_INTERNAL gchar *               editor_bench_make        (LrgEditor *editor, const gchar *project, const gchar *title,
                                                                const gchar *like, gchar **out_name, GError **error);
/* Changes a line of its file, as a step that can be undone. */
G_GNUC_INTERNAL gboolean              editor_bench_change      (LrgEditor *editor, LrgSubstance *substance, const gchar *property,
                                                                const gchar *value, const gchar *source, GError **error);
/* The same for any other file that an editor writes: @after where @before was, NULL for no file,
 * as a step that can be undone. */
G_GNUC_INTERNAL gboolean              editor_bench_write       (LrgEditor *editor, const gchar *path, const gchar *before, const gchar *after,
                                                                const gchar *label, GError **error);
/* Who is told in words of what could not be done when a step was undone. */
typedef void (*EditorBenchTell) (const gchar *words, gpointer user_data);
G_GNUC_INTERNAL void                  editor_bench_set_teller  (LrgEditor *editor, EditorBenchTell tell, gpointer user_data);
/* EditorBenchUser */
G_GNUC_INTERNAL GPtrArray *           editor_bench_find_users  (LrgEditor *editor, const gchar *name);

/* Makes a thing of a material: everything of it that says what it is made of, and a
 * weight3d, which is the line all modules go by, when it has none.  @node: nullable, then the one that is selected.  With undo. */
G_GNUC_INTERNAL gboolean              editor_bench_give        (LrgEditor *editor, LrgNode *node, const gchar *name, GError **error);

typedef enum
{
	EDITOR_BENCH_PROJECT,
	EDITOR_BENCH_LEVEL,
	EDITOR_BENCH_THING        /* the node that is selected, or @node */
} EditorBenchWhose;

/* What is said there; NULL with @error when there is no such place. */
G_GNUC_INTERNAL LrgSubstanceParts *   editor_bench_get_parts   (LrgEditor *editor, const gchar *project, EditorBenchWhose whose,
                                                                LrgNode *node, GError **error);
/* Whether a part is on for a thing (@node: nullable, then for the level) as the game will
 * have it: the nearest that says anything decides.  @out_who: the word for that, "" when
 * nobody says anything. */
G_GNUC_INTERNAL LrgSubstanceSwitch    editor_bench_decide      (LrgEditor *editor, const gchar *project, LrgNode *node, const gchar *part,
                                                                const gchar **out_who);
/* Replaces it, with undo. */
G_GNUC_INTERNAL gboolean              editor_bench_set_parts   (LrgEditor *editor, const gchar *project, EditorBenchWhose whose,
                                                                LrgNode *node, LrgSubstanceParts *parts, GError **error);

G_END_DECLS
