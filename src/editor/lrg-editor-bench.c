/* lrg-editor-bench.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Changing materials from the editor: files with undo, who uses them, and the switches.
 */

#include "config.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "lrg-editor-bench-private.h"
#include "lrg-editor-command-private.h"
#include "lrg-editor-selection.h"
#include "lrg-project.h"
#include "../level/lrg-component-desc.h"
#include "../level/lrg-level.h"
#include "../level/lrg-node.h"
#include "../substance/lrg-substance-edit.h"
#include "../substance/lrg-substance-private.h"

#define PARTS_TYPE "material-parts3d"
#define WEIGHT_TYPE "weight3d"
#define CONDITION_TYPE "condition3d"

/* ==========================================================================
 * Telling
 * ========================================================================== */

typedef struct
{
	EditorBenchTell tell;
	gpointer        user_data;
} Teller;

#define TELLER "editor-bench-teller"

void
editor_bench_set_teller (LrgEditor       *editor,
                         EditorBenchTell  tell,
                         gpointer         user_data)
{
	Teller *teller = tell != NULL ? g_new0 (Teller, 1) : NULL;

	if (teller != NULL)
	{
		teller->tell = tell;
		teller->user_data = user_data;
	}
	g_object_set_data_full (G_OBJECT (editor), TELLER, teller, g_free);
}

static void
tell_of (LrgEditor   *editor,
         const gchar *format,
         ...) G_GNUC_PRINTF (2, 3);

static void
tell_of (LrgEditor   *editor,
         const gchar *format,
         ...)
{
	const Teller     *teller = editor != NULL ? g_object_get_data (G_OBJECT (editor), TELLER) : NULL;
	g_autofree gchar *words = NULL;
	va_list           args;

	va_start (args, format);
	words = g_strdup_vprintf (format, args);
	va_end (args);
	g_message ("%s", words);
	if (teller != NULL)
		teller->tell (words, teller->user_data);
}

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
	LrgEditor *editor;        /* weak */
	GError  *error;           /* why it could not be written last */
	gboolean asked;           /* somebody waits for @error and tells it */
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
	g_autoptr(GError)   unread = NULL;

	g_clear_error (&self->error);
	(void) g_file_get_contents (self->path, &there, NULL, &unread);
	if (there == NULL && !g_error_matches (unread, G_FILE_ERROR, G_FILE_ERROR_NOENT))
		self->error = g_steal_pointer (&unread);
	/* as it shall be already: a step that is taken right after its file was made */
	else if (g_strcmp0 (there, text) == 0)
		;
	else if (g_strcmp0 (there, self->text) != 0)
	{
		/* Somebody else wrote it meanwhile, in a text editor perhaps, or made one where
		 * none was: that work stays. */
		g_autofree gchar *name = g_path_get_basename (self->path);

		g_set_error (&self->error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_EXISTS, "%s was changed by somebody else meanwhile and stays as it is now", name);
	}
	else if (text != NULL)
		(void) g_file_set_contents (self->path, text, -1, &self->error);
	else if (g_unlink (self->path) != 0)
	{
		const gint why = errno;

		g_set_error (&self->error, G_FILE_ERROR, g_file_error_from_errno (why), "%s stays: %s", self->path, g_strerror (why));
	}
	if (self->error != NULL)
	{
		if (!self->asked)
			tell_of (self->editor, "%s", self->error->message);
		return;
	}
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
	g_clear_weak_pointer (&EDITOR_MATERIAL_FILE (object)->editor);
	g_free (EDITOR_MATERIAL_FILE (object)->path);
	g_free (EDITOR_MATERIAL_FILE (object)->text);
	g_clear_error (&EDITOR_MATERIAL_FILE (object)->error);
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

/* ==========================================================================
 * What a project says of the parts, as something a command can set
 *
 * Not the text of its file: other panels write that too, and an undo here is not to take
 * back what they did.
 * ========================================================================== */

#define EDITOR_TYPE_PROJECT_PARTS (editor_project_parts_get_type ())
G_DECLARE_FINAL_TYPE (EditorProjectParts, editor_project_parts, EDITOR, PROJECT_PARTS, GObject)

struct _EditorProjectParts
{
	GObject    parent_instance;
	gchar     *folder;
	LrgEditor *editor;        /* weak */
	GError    *error;         /* why it could not be written last */
	gboolean   asked;         /* somebody waits for @error and tells it */
};

G_DEFINE_FINAL_TYPE (EditorProjectParts, editor_project_parts, G_TYPE_OBJECT)

static void
editor_project_parts_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	EditorProjectParts   *self = EDITOR_PROJECT_PARTS (object);
	g_autoptr(LrgProject) file = NULL;
	g_autofree gchar     *path = NULL;
	g_autofree gchar     *there = NULL;

	g_clear_error (&self->error);
	file = lrg_project_open (self->folder, &self->error);
	/* what somebody wrote there and is not understood is not to be lost by a switch */
	there = file != NULL ? lrg_project_get_material_parts (file, &self->error) : NULL;
	if (there == NULL || (strcmp (there, g_value_get_string (value)) != 0 &&
	                      (!lrg_project_set_material_parts (file, g_value_get_string (value), &self->error) || !lrg_project_save (file, &self->error))))
	{
		if (!self->asked)
			tell_of (self->editor, "The switches of the project were not written: %s", self->error != NULL ? self->error->message : "nobody knows why");
		return;
	}
	path = g_build_filename (lrg_project_get_root (file), "project.ryaml", NULL);
	_lrg_substance_parts_read_project (path);
}

static void
editor_project_parts_finalize (GObject *object)
{
	g_free (EDITOR_PROJECT_PARTS (object)->folder);
	g_clear_weak_pointer (&EDITOR_PROJECT_PARTS (object)->editor);
	g_clear_error (&EDITOR_PROJECT_PARTS (object)->error);
	G_OBJECT_CLASS (editor_project_parts_parent_class)->finalize (object);
}

static void
editor_project_parts_class_init (EditorProjectPartsClass *klass)
{
	G_OBJECT_CLASS (klass)->set_property = editor_project_parts_set_property;
	G_OBJECT_CLASS (klass)->finalize = editor_project_parts_finalize;
	g_object_class_install_property (G_OBJECT_CLASS (klass), PROP_TEXT, g_param_spec_string ("text", NULL, NULL, NULL, G_PARAM_WRITABLE | G_PARAM_STATIC_STRINGS));
}

static void
editor_project_parts_init (EditorProjectParts *self)
{
}

/* A step in the history that is none of the level, for what has been done already. */
static void
execute_beside (LrgEditor   *editor,
                GObject     *object,
                const gchar *before,
                const gchar *after,
                const gchar *label)
{
	LrgEditorCommand *command;
	g_auto(GValue)    from = G_VALUE_INIT;
	g_auto(GValue)    to = G_VALUE_INIT;

	g_value_init (&from, G_TYPE_STRING);
	g_value_set_string (&from, before);
	g_value_init (&to, G_TYPE_STRING);
	g_value_set_string (&to, after);
	command = lrg_editor_command_new_set_property (object, "text", &from, &to);
	lrg_editor_command_set_label (command, label);
	/* the level has not changed by it, and nobody is to be asked to save it */
	_lrg_editor_command_set_beside (command);
	lrg_editor_execute (editor, command);
}

/* Writes @after where @before was and makes a step of it; without one when it could not be
 * written.  @before and @after: nullable, no file; @there: what the file holds now. */
static gboolean
step (LrgEditor    *editor,
      const gchar  *path,
      const gchar  *there,
      const gchar  *before,
      const gchar  *after,
      const gchar  *label,
      GError      **error)
{
	g_autoptr(EditorMaterialFile) file = g_object_new (EDITOR_TYPE_MATERIAL_FILE, NULL);

	file->path = g_strdup (path);
	file->text = g_strdup (there);
	g_set_weak_pointer (&file->editor, editor);
	file->asked = TRUE;
	g_object_set (file, "text", after, NULL);
	file->asked = FALSE;
	if (file->error != NULL)
	{
		g_propagate_error (error, g_steal_pointer (&file->error));
		return FALSE;
	}
	execute_beside (editor, G_OBJECT (file), before, after, label);
	return TRUE;
}

gboolean
editor_bench_write (LrgEditor    *editor,
                    const gchar  *path,
                    const gchar  *before,
                    const gchar  *after,
                    const gchar  *label,
                    GError      **error)
{
	return step (editor, path, before, before, after, label, error);
}

LrgSubstanceLibrary *
editor_bench_library (const gchar *project)
{
	LrgSubstanceLibrary *library;

	/* without a project there is only the one around the level, if any */
	if (project != NULL)
		_lrg_substance_library_note_project (project);
	library = lrg_substance_library_get_default ();
	/* a script writes a file and asks for it at once: some milliseconds, sooner than the
	 * library looks by itself */
	(void) lrg_substance_library_refresh (library);
	return library;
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
	/* without its text the step would not know what to write again */
	if (path == NULL || !g_file_get_contents (path, &text, NULL, error))
		return NULL;
	if (out_name != NULL)
		*out_name = _lrg_substance_name_of_title (title);
	label = g_strdup_printf ("New Material %s", title);
	/* it is there already; the step only has to know how to take it away again */
	if (!step (editor, path, text, NULL, text, label, error))
		return NULL;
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
	return step (editor, path, before, before, after, label, error);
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
	g_autofree gchar   *words = NULL;
	GPtrArray          *components;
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
		/* what a condition remembers is by its material too */
		const gchar      *key = strcmp (lrg_component_desc_get_type_name (desc), CONDITION_TYPE) == 0 ? "material" : "made-of";
		const GValue     *value = lrg_component_desc_get_value (desc, key);
		g_autofree gchar *text = NULL;

		/* a weight that says nothing yet is told as well */
		if (value == NULL ? strcmp (lrg_component_desc_get_type_name (desc), WEIGHT_TYPE) != 0 : !G_VALUE_HOLDS_STRING (value))
			continue;
		text = of_material (value != NULL ? g_value_get_string (value) : NULL, name);
		lrg_component_desc_set_string (desc, key, text);
		if (words == NULL)
			words = g_strdup (text);
	}
	/* The one line that says it for breaking, burning, sound and all else is that of
	 * weight3d; a pane that was made of glass before says so there now as well. */
	if (lrg_node_find_component (after, WEIGHT_TYPE) == NULL)
	{
		g_autoptr(LrgComponentDesc) made = lrg_component_desc_new (WEIGHT_TYPE);

		lrg_component_desc_set_string (made, "made-of", words != NULL ? words : name);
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
		text = lrg_project_get_material_parts (file, error);
		if (text == NULL)
			return NULL;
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
		g_autoptr(LrgProject)         file = NULL;
		g_autoptr(EditorProjectParts) said = NULL;
		g_autofree gchar             *was = NULL;

		if (project == NULL)
		{
			g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "open a project first, it is written there");
			return FALSE;
		}
		file = lrg_project_open (project, error);
		if (file == NULL)
			return FALSE;
		was = lrg_project_get_material_parts (file, error);
		if (was == NULL)
			return FALSE;
		if (strcmp (was, text) == 0)
			return TRUE;
		said = g_object_new (EDITOR_TYPE_PROJECT_PARTS, NULL);
		said->folder = g_strdup (project);
		g_set_weak_pointer (&said->editor, editor);
		said->asked = TRUE;
		g_object_set (said, "text", text, NULL);
		said->asked = FALSE;
		if (said->error != NULL)
		{
			g_propagate_error (error, g_steal_pointer (&said->error));
			return FALSE;
		}
		execute_beside (editor, G_OBJECT (said), was, text, "Parts of the Material System, Project");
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

/* what one place says of a part: by its name, or of all */
static LrgSubstanceSwitch
said_by (LrgSubstanceParts *parts,
         const gchar       *part)
{
	const LrgSubstanceSwitch state = parts != NULL ? lrg_substance_parts_get (parts, part) : LRG_SUBSTANCE_SWITCH_UNSAID;

	return state != LRG_SUBSTANCE_SWITCH_UNSAID || parts == NULL ? state : lrg_substance_parts_get (parts, LRG_SUBSTANCE_PARTS_ALL);
}

LrgSubstanceSwitch
editor_bench_decide (LrgEditor    *editor,
                     const gchar  *project,
                     LrgNode      *node,
                     const gchar  *part,
                     const gchar **out_who)
{
	LrgLevel                     *level = lrg_editor_get_level (editor);
	LrgNode                      *n;
	g_autoptr(LrgSubstanceParts)  of_project = NULL;
	LrgSubstanceSwitch            state;

	for (n = level != NULL && node != lrg_level_get_root (level) ? node : NULL; n != NULL && n != lrg_level_get_root (level); n = lrg_node_get_parent (n))
	{
		g_autoptr(LrgSubstanceParts) said = editor_bench_get_parts (editor, project, EDITOR_BENCH_THING, n, NULL);

		state = said_by (said, part);
		*out_who = n == node ? "the thing" : "a thing above it";
		if (state != LRG_SUBSTANCE_SWITCH_UNSAID)
			return state;
	}
	*out_who = "the level";
	state = level != NULL ? said_by (lrg_level_get_material_parts (level), part) : LRG_SUBSTANCE_SWITCH_UNSAID;
	if (state != LRG_SUBSTANCE_SWITCH_UNSAID)
		return state;
	*out_who = "the project";
	of_project = project != NULL ? editor_bench_get_parts (editor, project, EDITOR_BENCH_PROJECT, NULL, NULL) : NULL;
	state = said_by (of_project, part);
	if (state == LRG_SUBSTANCE_SWITCH_UNSAID)
		*out_who = "";
	/* whoever gives a thing drops wants them: only "off" keeps them away */
	if (state == LRG_SUBSTANCE_SWITCH_UNSAID && strcmp (part, "drops") == 0 && node != NULL && lrg_node_find_component (node, "surface-drops3d") != NULL)
	{
		*out_who = "its surface-drops3d";
		return LRG_SUBSTANCE_SWITCH_ON;
	}
	return state;
}
