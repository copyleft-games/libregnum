/* lrg-editor-hair-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the panel "Hair" and the hair.* methods share: the styles of the engine and of the
 * project, changing one by the name of what it says, writing it into the project and putting
 * it on somebody.  All that writes a file is a step that can be undone.
 */

#pragma once

#include <glib-object.h>

#include "lrg-editor.h"
#include "../groom/lrg-hair-style.h"

G_BEGIN_DECLS

typedef struct
{
	gchar   *name;
	gchar   *title;
	gboolean own;        /* of the project; else a preset of the engine */
} EditorHairEntry;

/* project/hair/styles.hair.yaml */
G_GNUC_INTERNAL gchar *        editor_hair_file       (const gchar *project);
/* EditorHairEntry, those of the project first; @project: nullable.  @out_problem: (nullable):
 * why the file of the project is not understood, "" when it is */
G_GNUC_INTERNAL GPtrArray *    editor_hair_list       (const gchar *project, gchar **out_problem);
/* one of the project, else a preset */
G_GNUC_INTERNAL LrgHairStyle * editor_hair_get        (const gchar *project, const gchar *name, gboolean *out_own, GError **error);
/* "My Bob!" is "my-bob" */
G_GNUC_INTERNAL gchar *        editor_hair_name_of    (const gchar *title);
/* A style that is built on @from, written; its name in @out_name.  @changes: (nullable): what it
 * says itself, key, value, key, value; else nothing yet. */
G_GNUC_INTERNAL LrgHairStyle * editor_hair_make       (LrgEditor *editor, const gchar *project, const gchar *title, const gchar *from, GPtrArray *changes,
                                                       gchar **out_name, GError **error);
G_GNUC_INTERNAL gboolean       editor_hair_save       (LrgEditor *editor, const gchar *project, LrgHairStyle *style, const gchar *label,
                                                       GError **error);

/* What a style says, by name: "ends", "sides.length" of a region, "tie.1.height" of the first
 * tie.  A region or a tie that is not there yet is made; "sides" set to "none" goes, as does
 * "tie.1".  Nothing is written. */
G_GNUC_INTERNAL gboolean       editor_hair_set        (LrgHairStyle *style, const gchar *key, const gchar *value, GError **error);
G_GNUC_INTERNAL gchar *        editor_hair_get_text   (LrgHairStyle *style, const gchar *key, GError **error);
/* the region of a place, NULL for none; or the tie, from 0 on; borrowed */
G_GNUC_INTERNAL GObject *      editor_hair_find_region (LrgHairStyle *style, gint place);
G_GNUC_INTERNAL GObject *      editor_hair_find_tie    (LrgHairStyle *style, guint index);

/* The .person.yaml of a node that is a person, resolved; @node: nullable, then the selected. */
G_GNUC_INTERNAL gchar *        editor_hair_person_of  (LrgEditor *editor, const gchar *project, LrgNode *node, GError **error);
/* Writes the style into the file of that person: hair of the head, a beard or brows, whichever
 * it is. */
G_GNUC_INTERNAL gboolean       editor_hair_use        (LrgEditor *editor, const gchar *project, LrgNode *node, const gchar *name,
                                                       gchar **out_path, GError **error);
/* the mesh of the head in a person's file, resolved; NULL when it names none */
G_GNUC_INTERNAL gchar *        editor_hair_head_of    (const gchar *person);

G_END_DECLS
