/* lrg-editor-bench.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Changing materials from the editor: files with undo, who uses them, and the switches.
 */

#include "config.h"

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "lrg-editor-bench-private.h"
#include "lrg-editor-command.h"
#include "lrg-editor-selection.h"
#include "lrg-project.h"
#include "../level/lrg-component-desc.h"
#include "../level/lrg-level.h"
#include "../level/lrg-node.h"
#include "../substance/lrg-substance-edit.h"
#include "../substance/lrg-substance-private.h"

#define PARTS_TYPE "material-parts3d"
#define WEIGHT_TYPE "weight3d"

/* ==========================================================================
 * A file as something a command can set
 * ========================================================================== */

#define EDITOR_TYPE_MATERIAL_FILE (editor_material_file_get_type ())
G_DECLARE_FINAL_TYPE (EditorMaterialFile, editor_material_file, EDITOR, MATERIAL_FILE, GObject)

struct _EditorMaterialFile
{
	GObject  parent_instance;
	gchar   *path;
	gchar   *text;            /* that was written last; NULL: there was no file */
};

G_DEFINE_FINAL_TYPE (EditorMaterialFile, editor_material_file, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_TEXT,
	N_PROPS
};

static void
editor_material_file_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	EditorMaterialFile *self = EDITOR_MATERIAL_FILE (object);
	const gchar        *text = g_value_get_string (value);
	g_autofree gchar   *there = NULL;
	g_autoptr(GError)   error = NULL;

	(void) g_file_get_contents (self->path, &there, NULL, NULL);
	if (self->text != NULL && g_strcmp0 (there, self->text) != 0)
	{
		/* somebody else wrote it meanwhile, in a text editor perhaps: his work stays */
		g_message ("%s was changed outside of the editor and is left as it is", self->path);
		return;
	}
	if (text != NULL)
	{
		if (!g_file_set_contents (self->path, text, -1, &error))
		{
			g_message ("%s", error->message);
			return;
		}
	}
	else if (there != NULL)
		g_unlink (self->path);
	g_set_str (&self->text, text);
	(void) lrg_substance_library_refresh (lrg_substance_library_get_default ());
}

static void
editor_material_file_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	g_value_set_string (value, EDITOR_MATERIAL_FILE (object)->text);
}

static void
editor_material_file_finalize (GObject *object)
{
	g_free (EDITOR_MATERIAL_FILE (object)->path);
	g_free (EDITOR_MATERIAL_FILE (object)->text);
	G_OBJECT_CLASS (editor_material_file_parent_class)->finalize (object);
}

static void
editor_material_file_class_init (EditorMaterialFileClass *klass)
{
	G_OBJECT_CLASS (klass)->set_property = editor_material_file_set_property;
	G_OBJECT_CLASS (klass)->get_property = editor_material_file_get_property;
	G_OBJECT_CLASS (klass)->finalize = editor_material_file_finalize;
	g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_TEXT, g_param_spec_string ("text", NULL, NULL, NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
editor_material_file_init (EditorMaterialFile *self)
{
}

/* @before and @after: nullable, no file */
static void
step (LrgEditor   *editor,
      const gchar *path,
      const gchar *before,
      const gchar *after,
      const gchar *label)
{
	g_autoptr(EditorMaterialFile) file = g_object_new (EDITOR_TYPE_MATERIAL_FILE, NULL);
	g_auto(GValue)                from = G_VALUE_INIT;
	g_auto(GValue)                to = G_VALUE_INIT;
	LrgEditorCommand             *command;
	const gboolean                clean = !lrg_editor_is_dirty (editor);

	file->path = g_strdup (path);
	file->text = g_strdup (before);
	g_value_init (&from, G_TYPE_STRING);
	g_value_set_string (&from, before);
	g_value_init (&to, G_TYPE_STRING);
	g_value_set_string (&to, after);
	command = lrg_editor_command_new_set_property (G_OBJECT (file), "text", &from, &to);
	lrg_editor_command_set_label (command, label);
	lrg_editor_execute (editor, command);
	/* the level has not changed by it, and nobody is to be asked to save it */
	if (clean)
		lrg_editor_mark_clean (editor);
}

LrgSubstanceLibrary *
editor_bench_library (const gchar *project)
{
	if (project != NULL)
		_lrg_substance_library_note_level (project);
	return lrg_substance_library_get_default ();
}

gchar *
editor_bench_make (LrgEditor    *editor,
                   const gchar  *project,
                   const gchar  *title,
                   const gchar  *like,
                   gchar       **out_name,
                   GError      **error)
{
	LrgSubstanceLibrary *library = editor_bench_library (project);
	g_autofree gchar    *folder = NULL;
	g_autofree gchar    *path = NULL;
	g_autofree gchar    *text = NULL;
	g_autofree gchar    *label = NULL;

	if (project == NULL)
	{
		g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "open a project first (File > New Project makes one): the file goes into its folder materials/");
		return NULL;
	}
	folder = g_build_filename (project, "materials", NULL);
	path = lrg_substance_library_make_new (library, title, like, folder, error);
	if (path == NULL)
		return NULL;
	if (out_name != NULL)
		*out_name = _lrg_substance_name_of_title (title);
	(void) g_file_get_contents (path, &text, NULL, NULL);
	label = g_strdup_printf ("New Material %s", title);
	/* it is there already; the step only has to know how to take it away again */
	step (editor, path, NULL, text, label);
	return g_steal_pointer (&path);
}

gboolean
editor_bench_change (LrgEditor     *editor,
                     LrgSubstance  *substance,
                     const gchar   *property,
                     const gchar   *value,
                     const gchar   *source,
                     GError       **error)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *before = NULL;
	g_autofree gchar *after = NULL;
	g_autofree gchar *label = NULL;

	if (!_lrg_substance_library_plan (lrg_substance_library_get_default (), substance, property, value, source, &path, &before, &after, error))
		return FALSE;
	if (strcmp (before, after) == 0)
		return TRUE;
	label = g_strdup_printf ("%s of %s", property, lrg_substance_get_title (substance));
	step (editor, path, before, after, label);
	return TRUE;
}

/* ==========================================================================
 * Who uses it
 * ========================================================================== */

static void
user_free (gpointer data)
{
	EditorBenchUser *self = data;

	g_free (self->guid);
	g_free (self->name);
	g_free (self->what);
	g_free (self);
}

/* whether a list of layers or a name speaks of @name: "oak 3 mm, cardboard; oak" */
static gboolean
speaks_of (const gchar *text,
           const gchar *name)
{
	const gsize  n = strlen (name);
	const gchar *c;

	for (c = text; (c = strstr (c, name)) != NULL; c++)
	{
		const gchar before = c == text ? ' ' : c[-1];
		const gchar after = c[n];

		if (!g_ascii_isalnum (before) && before != '-' && before != '_' && before != '/' && !g_ascii_isalnum (after) && after != '-' && after != '_' && after != '.')
			return TRUE;
	}
	return FALSE;
}

static void
search_node (LrgNode     *node,
             const gchar *name,
             GPtrArray   *out)
{
	GPtrArray *components = lrg_node_get_components (node);
	GPtrArray *children = lrg_node_get_children (node);
	guint      i;

	for (i = 0; components != NULL && i < components->len; i++)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);
		g_autoptr(GList)  keys = lrg_component_desc_get_keys (desc);
		GList            *k;

		for (k = keys; k != NULL; k = k->next)
		{
			const GValue    *value = lrg_component_desc_get_value (desc, k->data);
			EditorBenchUser *user;

			/* names, labels and scripts may say "oak" and mean no material */
			if (value == NULL || !G_VALUE_HOLDS_STRING (value) || g_value_get_string (value) == NULL || strstr (k->data, "name") != NULL ||
			    strstr (k->data, "script") != NULL || strstr (k->data, "text") != NULL || !speaks_of (g_value_get_string (value), name))
				continue;
			user = g_new0 (EditorBenchUser, 1);
			user->guid = g_strdup (lrg_node_get_guid (node));
			user->name = g_strdup (lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "a thing without a name");
			user->what = g_strdup_printf ("%s.%s", lrg_component_desc_get_type_name (desc), (const gchar *) k->data);
			g_ptr_array_add (out, user);
			break;
		}
	}
	for (i = 0; children != NULL && i < children->len; i++)
		search_node (g_ptr_array_index (children, i), name, out);
}

GPtrArray *
editor_bench_find_users (LrgEditor   *editor,
                         const gchar *name)
{
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
	LrgLevel            *level = editor != NULL ? lrg_editor_get_level (editor) : NULL;
	GPtrArray           *out = g_ptr_array_new_with_free_func (user_free);
	g_auto(GStrv)        names = lrg_substance_library_list (library);
	guint                i;
	guint                k;

	if (level != NULL && lrg_level_get_root (level) != NULL)
		search_node (lrg_level_get_root (level), name, out);
	for (i = 0; names[i] != NULL; i++)
	{
		LrgSubstance       *other = lrg_substance_library_get (library, names[i], NULL);
		const gchar *const *lineage = other != NULL ? lrg_substance_get_lineage (other) : NULL;

		/* the class, which is the last, is no material */
		for (k = 1; lineage != NULL && lineage[k] != NULL && lineage[k + 1] != NULL; k++)
			if (strcmp (lineage[k], name) == 0 && strcmp (names[i], name) != 0)
			{
				EditorBenchUser *user = g_new0 (EditorBenchUser, 1);

				user->name = g_strdup (names[i]);
				user->what = g_strdup ("based-on");
				g_ptr_array_add (out, user);
				break;
			}
	}
	return out;
}

/* ==========================================================================
 * Switches
 * ========================================================================== */

static LrgNode *
thing_of (LrgEditor  *editor,
          LrgNode    *node,
          GError    **error)
{
	LrgLevel *level = lrg_editor_get_level (editor);

	if (node == NULL)
		node = lrg_editor_selection_get_primary (lrg_editor_get_selection (editor));
	if (node == NULL || level == NULL || node == lrg_level_get_root (level))
	{
		g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "select a thing in the level first");
		return NULL;
	}
	return node;
}

/* "pine 20 mm" of oak is "oak 20 mm"; of several layers all are gone */
static gchar *
of_material (const gchar *before,
             const gchar *name)
{
	const gchar *rest = before != NULL ? strchr (before, ' ') : NULL;

	if (rest == NULL || strpbrk (before, ",;\n") != NULL || !g_ascii_isdigit (rest[1]))
		return g_strdup (name);
	return g_strconcat (name, rest, NULL);
}

gboolean
editor_bench_give (LrgEditor    *editor,
                   LrgNode      *node,
                   const gchar  *name,
                   GError      **error)
{
	g_autoptr(LrgNode)  before = NULL;
	g_autoptr(LrgNode)  after = NULL;
	g_autofree gchar   *label = g_strdup_printf ("Made of %s", name);
	GPtrArray          *components;
	gboolean            found = FALSE;
	guint               i;

	if (lrg_substance_library_get (lrg_substance_library_get_default (), name, error) == NULL)
		return FALSE;
	node = thing_of (editor, node, error);
	if (node == NULL)
		return FALSE;
	before = lrg_editor_snapshot_node (node);
	after = lrg_editor_snapshot_node (node);
	components = lrg_node_get_components (after);
	for (i = 0; components != NULL && i < components->len; i++)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);
		const GValue     *value = lrg_component_desc_get_value (desc, "made-of");
		g_autofree gchar *text = NULL;

		/* a weight that says nothing yet is told as well */
		if (value == NULL ? strcmp (lrg_component_desc_get_type_name (desc), WEIGHT_TYPE) != 0 : !G_VALUE_HOLDS_STRING (value))
			continue;
		text = of_material (value != NULL ? g_value_get_string (value) : NULL, name);
		lrg_component_desc_set_string (desc, "made-of", text);
		found = TRUE;
	}
	if (!found)
	{
		g_autoptr(LrgComponentDesc) made = lrg_component_desc_new (WEIGHT_TYPE);

		lrg_component_desc_set_string (made, "made-of", name);
		lrg_node_add_component (after, made);
	}
	lrg_editor_execute (editor, lrg_editor_command_new_node_state (node, before, after, label));
	return TRUE;
}

LrgSubstanceParts *
editor_bench_get_parts (LrgEditor         *editor,
                        const gchar       *project,
                        EditorBenchWhose   whose,
                        LrgNode           *node,
                        GError           **error)
{
	g_autoptr(LrgSubstanceParts) parts = lrg_substance_parts_new ();
	g_autofree gchar            *text = NULL;

	switch (whose)
	{
	case EDITOR_BENCH_PROJECT:
	{
		g_autoptr(LrgProject) file = NULL;

		if (project == NULL)
		{
			g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "open a project first, it is written there");
			return NULL;
		}
		file = lrg_project_open (project, error);
		if (file == NULL)
			return NULL;
		text = lrg_project_get_material_parts (file);
		break;
	}
	case EDITOR_BENCH_LEVEL:
		if (lrg_editor_get_level (editor) == NULL)
		{
			g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "open a level first, it is written there");
			return NULL;
		}
		text = lrg_substance_parts_get_text (lrg_level_get_material_parts (lrg_editor_get_level (editor)));
		break;
	case EDITOR_BENCH_THING:
	default:
	{
		LrgComponentDesc *desc;
		const GValue     *value;

		node = thing_of (editor, node, error);
		if (node == NULL)
			return NULL;
		desc = lrg_node_find_component (node, PARTS_TYPE);
		value = desc != NULL ? lrg_component_desc_get_value (desc, "parts") : NULL;
		text = value != NULL && G_VALUE_HOLDS_STRING (value) ? g_value_dup_string (value) : NULL;
		break;
	}
	}
	if (!lrg_substance_parts_set_text (parts, text, error))
		return NULL;
	return g_steal_pointer (&parts);
}

gboolean
editor_bench_set_parts (LrgEditor          *editor,
                        const gchar        *project,
                        EditorBenchWhose    whose,
                        LrgNode            *node,
                        LrgSubstanceParts  *parts,
                        GError            **error)
{
	g_autofree gchar *text = lrg_substance_parts_get_text (parts);

	switch (whose)
	{
	case EDITOR_BENCH_PROJECT:
	{
		g_autoptr(LrgProject) file = NULL;
		g_autofree gchar     *path = NULL;

		if (project == NULL)
		{
			g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "open a project first, it is written there");
			return FALSE;
		}
		file = lrg_project_open (project, error);
		if (file == NULL || !lrg_project_set_material_parts (file, text, error) || !lrg_project_save (file, error))
			return FALSE;
		path = g_build_filename (lrg_project_get_root (file), "project.ryaml", NULL);
		_lrg_substance_parts_read_project (path);
		return TRUE;
	}
	case EDITOR_BENCH_LEVEL:
	{
		LrgSubstanceParts *there;
		LrgEditorCommand  *command;
		g_auto(GValue)     from = G_VALUE_INIT;
		g_auto(GValue)     to = G_VALUE_INIT;

		if (lrg_editor_get_level (editor) == NULL)
		{
			g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "open a level first, it is written there");
			return FALSE;
		}
		there = lrg_level_get_material_parts (lrg_editor_get_level (editor));
		g_value_init (&from, G_TYPE_STRING);
		g_value_take_string (&from, lrg_substance_parts_get_text (there));
		g_value_init (&to, G_TYPE_STRING);
		g_value_set_string (&to, text);
		if (g_strcmp0 (g_value_get_string (&from), text) == 0)
			return TRUE;
		command = lrg_editor_command_new_set_property (G_OBJECT (there), "text", &from, &to);
		lrg_editor_command_set_label (command, "Parts of the Material System");
		lrg_editor_execute (editor, command);
		return TRUE;
	}
	case EDITOR_BENCH_THING:
	default:
	{
		g_autoptr(LrgNode) before = NULL;
		g_autoptr(LrgNode) after = NULL;
		LrgComponentDesc  *desc;
		LrgEditorCommand  *command;

		node = thing_of (editor, node, error);
		if (node == NULL)
			return FALSE;
		before = lrg_editor_snapshot_node (node);
		after = lrg_editor_snapshot_node (node);
		desc = lrg_node_find_component (after, PARTS_TYPE);
		if (desc != NULL && *text == '\0')
		{
			guint at = 0;

			(void) g_ptr_array_find (lrg_node_get_components (after), desc, &at);
			lrg_node_remove_component_at (after, at);
		}
		else if (desc != NULL)
			lrg_component_desc_set_string (desc, "parts", text);
		else if (*text != '\0')
		{
			g_autoptr(LrgComponentDesc) made = lrg_component_desc_new (PARTS_TYPE);

			lrg_component_desc_set_string (made, "parts", text);
			lrg_node_add_component (after, made);
		}
		else
			return TRUE;
		command = lrg_editor_command_new_node_state (node, before, after, "Parts of the Material System");
		lrg_editor_execute (editor, command);
		return TRUE;
	}
	}
}
