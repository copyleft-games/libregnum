/* lrg-editor-hair.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Styles of hair for the editor and for those who ask it over its socket.
 *
 * A person's file is changed as text: the one line of the part that is hair.  So whatever
 * somebody wrote there stays, and what comes out is read once more before it is written.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <glib/gstdio.h>

#include "lrg-editor-bench-private.h"
#include "lrg-editor-hair-private.h"
#include "lrg-editor-selection.h"
#include "../groom/lrg-hair-style-private.h"
#include "../level/lrg-node.h"
#include "../level/lrg-component-desc.h"
#include "../person/lrg-person.h"

#define FILE_IN_PROJECT "hair" G_DIR_SEPARATOR_S "styles.hair.yaml"
#define PERSON_TYPE     "person3d"

static void
entry_free (gpointer data)
{
	EditorHairEntry *entry = data;

	g_free (entry->name);
	g_free (entry->title);
	g_free (entry);
}

gchar *
editor_hair_file (const gchar *project)
{
	return project != NULL ? g_build_filename (project, FILE_IN_PROJECT, NULL) : NULL;
}

static void
fail (GError      **error,
      const gchar  *format,
      ...) G_GNUC_PRINTF (2, 3);

static void
fail (GError      **error,
      const gchar  *format,
      ...)
{
	g_autofree gchar *text = NULL;
	va_list           args;

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, text);
}

GPtrArray *
editor_hair_list (const gchar  *project,
                  gchar       **out_problem)
{
	GPtrArray        *all = g_ptr_array_new_with_free_func (entry_free);
	g_autofree gchar *path = editor_hair_file (project);
	g_auto(GStrv)     presets = lrg_hair_style_list_presets ();
	g_auto(GStrv)     own = NULL;
	g_autoptr(GError) error = NULL;
	guint             i;

	if (path != NULL && g_file_test (path, G_FILE_TEST_EXISTS))
		own = lrg_hair_style_list_file (path, &error);
	if (out_problem != NULL)
		*out_problem = g_strdup (error != NULL ? error->message : "");
	for (i = 0; own != NULL && own[i] != NULL; i++)
	{
		EditorHairEntry        *entry = g_new0 (EditorHairEntry, 1);
		g_autoptr(LrgHairStyle) style = lrg_hair_style_new_from_file (path, own[i], NULL);

		entry->name = g_strdup (own[i]);
		entry->own = TRUE;
		if (style != NULL)
			g_object_get (style, "title", &entry->title, NULL);
		g_ptr_array_add (all, entry);
	}
	for (i = 0; presets[i] != NULL; i++)
	{
		EditorHairEntry        *entry = g_new0 (EditorHairEntry, 1);
		g_autoptr(LrgHairStyle) style = lrg_hair_style_new_preset (presets[i], NULL);

		entry->name = g_strdup (presets[i]);
		if (style != NULL)
			g_object_get (style, "title", &entry->title, NULL);
		g_ptr_array_add (all, entry);
	}
	return all;
}

LrgHairStyle *
editor_hair_get (const gchar  *project,
                 const gchar  *name,
                 gboolean     *out_own,
                 GError      **error)
{
	g_autofree gchar *path = editor_hair_file (project);
	const gchar      *bare = g_str_has_prefix (name, "style:") ? name + strlen ("style:") : name;

	if (out_own != NULL)
		*out_own = FALSE;
	if (path != NULL && bare == name && g_file_test (path, G_FILE_TEST_EXISTS))
	{
		g_auto(GStrv) own = lrg_hair_style_list_file (path, error);

		if (own == NULL)
			return NULL;
		if (g_strv_contains ((const gchar *const *) own, name))
		{
			if (out_own != NULL)
				*out_own = TRUE;
			return lrg_hair_style_new_from_file (path, name, error);
		}
	}
	return lrg_hair_style_new_preset (bare, error);
}

gchar *
editor_hair_name_of (const gchar *title)
{
	GString *name = g_string_new (NULL);

	for (; title != NULL && *title != '\0'; title++)
		if (g_ascii_isalnum (*title))
			g_string_append_c (name, g_ascii_tolower (*title));
		else if (name->len > 0 && name->str[name->len - 1] != '-')
			g_string_append_c (name, '-');
	while (name->len > 0 && name->str[name->len - 1] == '-')
		g_string_truncate (name, name->len - 1);
	return g_string_free (name, FALSE);
}

gboolean
editor_hair_save (LrgEditor     *editor,
                  const gchar   *project,
                  LrgHairStyle  *style,
                  const gchar   *label,
                  GError       **error)
{
	g_autofree gchar *path = editor_hair_file (project);
	g_autofree gchar *folder = NULL, *before = NULL, *after = NULL, *beside = NULL;
	gboolean          done;

	if (path == NULL)
	{
		fail (error, "open a project first (File > New Project makes one): the style goes into its folder hair/");
		return FALSE;
	}
	folder = g_path_get_dirname (path);
	if (g_mkdir_with_parents (folder, 0755) != 0)
	{
		fail (error, "%s cannot be made", folder);
		return FALSE;
	}
	(void) g_file_get_contents (path, &before, NULL, NULL);
	/* It is put together in a file beside it, and written as a step: what is there then is
	 * what an undo finds again.  In the same folder, for styles name others by their path. */
	beside = g_strconcat (path, ".new", NULL);
	if (before != NULL && !g_file_set_contents (beside, before, -1, error))
		return FALSE;
	if (before == NULL)
		(void) g_remove (beside);
	done = lrg_hair_style_save_to_file (style, beside, error) && g_file_get_contents (beside, &after, NULL, error);
	(void) g_remove (beside);
	if (!done)
		return FALSE;
	if (g_strcmp0 (before, after) == 0)
		return TRUE;
	return editor_bench_write (editor, path, before, after, label, error);
}

LrgHairStyle *
editor_hair_make (LrgEditor    *editor,
                  const gchar  *project,
                  const gchar  *title,
                  const gchar  *from,
                  GPtrArray    *changes,
                  gchar       **out_name,
                  GError      **error)
{
	g_autofree gchar       *name = editor_hair_name_of (title), *path = editor_hair_file (project), *label = NULL;
	g_autoptr(LrgHairStyle) base = NULL;
	g_autoptr(LrgHairStyle) style = NULL;
	gboolean                own;
	guint                   i;

	if (*name == '\0' || !g_ascii_isalpha (*name))
	{
		fail (error, "a new style needs a name that begins with a letter");
		return NULL;
	}
	base = editor_hair_get (project, from, &own, error);
	if (base == NULL)
		return NULL;
	if (path != NULL && g_file_test (path, G_FILE_TEST_EXISTS))
	{
		g_auto(GStrv) there = lrg_hair_style_list_file (path, error);

		if (there == NULL)
			return NULL;
		if (g_strv_contains ((const gchar *const *) there, name))
		{
			fail (error, "there is a style \"%s\" in this project already", name);
			return NULL;
		}
	}
	style = lrg_hair_style_new ();
	g_object_set (style, "name", name, "title", title, NULL);
	{
		/* one of the project may have the name of a preset */
		g_autofree gchar *named = own ? g_strdup (from) : g_strconcat ("style:", g_str_has_prefix (from, "style:") ? from + strlen ("style:") : from, NULL);

		lrg_hair_style_set_base (style, named, base);
	}
	for (i = 0; changes != NULL && i + 1 < changes->len; i += 2)
		if (!editor_hair_set (style, g_ptr_array_index (changes, i), g_ptr_array_index (changes, i + 1), error))
			return NULL;
	label = g_strdup_printf ("New Hair Style %s", title);
	if (!editor_hair_save (editor, project, style, label, error))
		return NULL;
	if (out_name != NULL)
		*out_name = g_steal_pointer (&name);
	return g_steal_pointer (&style);
}

/* ==========================================================================
 * What it says, by name
 * ========================================================================== */

GObject *
editor_hair_find_region (LrgHairStyle *style,
                         gint          place)
{
	GListModel *all = lrg_hair_style_get_regions (style);
	guint       i;

	for (i = 0; i < g_list_model_get_n_items (all); i++)
	{
		g_autoptr(GObject) one = g_list_model_get_item (all, i);
		gint               at = 0;

		g_object_get (one, "place", &at, NULL);
		if (at == place)
			return one;      /* the list holds it */
	}
	return NULL;
}

GObject *
editor_hair_find_tie (LrgHairStyle *style,
                      guint         index)
{
	g_autoptr(GObject) one = g_list_model_get_item (lrg_hair_style_get_ties (style), index);

	return one;
}

/* a property from words, within its range */
static gboolean
set_words (GObject      *object,
           const gchar  *name,
           const gchar  *words,
           const gchar  *key,
           GError      **error)
{
	GParamSpec    *spec = g_object_class_find_property (G_OBJECT_GET_CLASS (object), name);
	g_auto(GValue) value = G_VALUE_INIT;
	gchar         *end = NULL;

	if (spec == NULL || (spec->flags & G_PARAM_WRITABLE) == 0)
	{
		fail (error, "hair has no \"%s\"", key);
		return FALSE;
	}
	g_value_init (&value, spec->value_type);
	if (G_IS_PARAM_SPEC_FLOAT (spec))
	{
		GParamSpecFloat *f = G_PARAM_SPEC_FLOAT (spec);
		const gdouble    number = g_ascii_strtod (words, &end);

		if (end == words || *end != '\0' || !isfinite (number) || number < f->minimum - 1e-9 || number > f->maximum + 1e-9)
		{
			fail (error, "\"%s\" is a number from %g to %g, not \"%s\"", key, f->minimum, f->maximum, words);
			return FALSE;
		}
		g_value_set_float (&value, CLAMP ((gfloat) number, f->minimum, f->maximum));
	}
	else if (G_IS_PARAM_SPEC_UINT (spec))
	{
		GParamSpecUInt *u = G_PARAM_SPEC_UINT (spec);
		const guint64   number = g_ascii_strtoull (words, &end, 10);

		if (end == words || *end != '\0' || strchr (words, '-') != NULL || number < u->minimum || number > u->maximum)
		{
			fail (error, "\"%s\" is a whole number from %u to %u, not \"%s\"", key, u->minimum, u->maximum, words);
			return FALSE;
		}
		g_value_set_uint (&value, (guint) number);
	}
	else if (G_IS_PARAM_SPEC_ENUM (spec))
	{
		GEnumClass *class = G_PARAM_SPEC_ENUM (spec)->enum_class;
		GEnumValue *one = g_enum_get_value_by_nick (class, words);

		if (one == NULL)
		{
			GString *all = g_string_new (NULL);
			guint    i;

			for (i = 0; i < class->n_values; i++)
				g_string_append_printf (all, "%s%s", i > 0 ? ", " : "", class->values[i].value_nick);
			fail (error, "\"%s\" is one of %s, not \"%s\"", key, all->str, words);
			g_string_free (all, TRUE);
			return FALSE;
		}
		g_value_set_enum (&value, one->value);
	}
	else
	{
		g_autofree gchar *was = NULL;
		const gchar      *problem;

		g_object_get (object, name, &was, NULL);
		g_object_set (object, name, words, NULL);
		problem = _lrg_groom_fields_problem (object);
		if (problem != NULL)
		{
			fail (error, "%s", problem);
			g_object_set_data (object, "lrg-groom-problem", NULL);
			g_object_set (object, name, was, NULL);
			return FALSE;
		}
		return TRUE;
	}
	g_object_set_property (object, name, &value);
	return TRUE;
}

/* what a key is about: the style itself, a region or a tie; @out_rest: its property, NULL for
 * the whole of it */
static gboolean
split (LrgHairStyle  *style,
       const gchar   *key,
       gint          *out_place,
       guint         *out_tie,
       const gchar  **out_rest,
       GError       **error)
{
	const gchar      *dot = strchr (key, '.');
	g_autofree gchar *first = dot != NULL ? g_strndup (key, (gsize) (dot - key)) : g_strdup (key);
	GEnumClass       *places = g_type_class_ref (LRG_TYPE_HAIR_PLACE);
	GEnumValue       *place = g_enum_get_value_by_nick (places, first);

	*out_place = -1;
	*out_tie = G_MAXUINT;
	*out_rest = key;
	g_type_class_unref (places);
	if (strcmp (first, "tie") == 0)
	{
		gchar        *end = NULL;
		const guint64 number = dot != NULL ? g_ascii_strtoull (dot + 1, &end, 10) : 0;
		const guint   there = g_list_model_get_n_items (lrg_hair_style_get_ties (style));

		if (number < 1 || number > (guint64) there + 1 || number > 8 || (*end != '\0' && *end != '.'))
		{
			fail (error, "ties are tie.1 to tie.%u here, and tie.%u makes a new one", there, there + 1);
			return FALSE;
		}
		*out_tie = (guint) number - 1u;
		*out_rest = *end == '.' ? end + 1 : NULL;
		return TRUE;
	}
	if (place != NULL && g_object_class_find_property (G_OBJECT_GET_CLASS (style), key) == NULL)
	{
		*out_place = place->value;
		*out_rest = dot != NULL ? dot + 1 : NULL;
	}
	return TRUE;
}

/* takes one out of a list: they are borrowed lists of the style */
static void
take_out (LrgHairStyle *style,
          GObject      *what)
{
	GListModel          *all = LRG_IS_HAIR_TIE (what) ? lrg_hair_style_get_ties (style) : lrg_hair_style_get_regions (style);
	g_autoptr(GPtrArray) left = g_ptr_array_new_with_free_func (g_object_unref);
	guint                i;

	for (i = 0; i < g_list_model_get_n_items (all); i++)
	{
		g_autoptr(GObject) one = g_list_model_get_item (all, i);

		if (one != what)
			g_ptr_array_add (left, g_steal_pointer (&one));
	}
	if (LRG_IS_HAIR_TIE (what))
	{
		lrg_hair_style_clear (style, FALSE, TRUE);
		for (i = 0; i < left->len; i++)
			lrg_hair_style_add_tie (style, g_ptr_array_index (left, i));
	}
	else
	{
		lrg_hair_style_clear (style, TRUE, FALSE);
		for (i = 0; i < left->len; i++)
			lrg_hair_style_add_region (style, g_ptr_array_index (left, i));
	}
}

gboolean
editor_hair_set (LrgHairStyle  *style,
                 const gchar   *key,
                 const gchar   *value,
                 GError       **error)
{
	gint         place;
	guint        tie;
	const gchar *rest;
	GObject     *part;

	if (!split (style, key, &place, &tie, &rest, error))
		return FALSE;
	if (place < 0 && tie == G_MAXUINT)
	{
		if (strcmp (key, "name") == 0 || strcmp (key, "from") == 0)
		{
			fail (error, "\"%s\" stays as it is: make another style", key);
			return FALSE;
		}
		return set_words (G_OBJECT (style), key, value, key, error);
	}
	part = place >= 0 ? editor_hair_find_region (style, place) : editor_hair_find_tie (style, tie);
	if (rest == NULL)
	{
		if (strcmp (value, "none") != 0 && *value != '\0')
		{
			fail (error, "\"%s\" is set to none to take it away; what it says is \"%s.length\" and so on", key, key);
			return FALSE;
		}
		if (part != NULL)
			take_out (style, part);
		return TRUE;
	}
	/* a new one is put in when it is known that it says something */
	if (part != NULL)
		return set_words (part, rest, value, key, error);
	{
		g_autoptr(GObject) made = place >= 0 ? G_OBJECT (lrg_hair_region_new ((LrgHairPlace) place)) : G_OBJECT (lrg_hair_tie_new (LRG_HAIR_PLACE_ALL, LRG_GROOM_TIED_TAIL));

		if (!set_words (made, rest, value, key, error))
			return FALSE;
		if (place >= 0)
			lrg_hair_style_add_region (style, LRG_HAIR_REGION (made));
		else
			lrg_hair_style_add_tie (style, LRG_HAIR_TIE (made));
	}
	return TRUE;
}

gchar *
editor_hair_get_text (LrgHairStyle  *style,
                      const gchar   *key,
                      GError       **error)
{
	gint           place;
	guint          tie;
	const gchar   *rest;
	GObject       *part;
	GParamSpec    *spec;
	g_auto(GValue) value = G_VALUE_INIT;

	if (!split (style, key, &place, &tie, &rest, error))
		return NULL;
	part = place >= 0 ? editor_hair_find_region (style, place) : tie != G_MAXUINT ? editor_hair_find_tie (style, tie) : G_OBJECT (style);
	if (part == NULL || rest == NULL)
	{
		fail (error, "nothing is said of \"%s\"", key);
		return NULL;
	}
	spec = g_object_class_find_property (G_OBJECT_GET_CLASS (part), rest);
	if (spec == NULL || spec->value_type == G_TYPE_LIST_MODEL)
	{
		fail (error, "hair has no \"%s\"", key);
		return NULL;
	}
	g_value_init (&value, spec->value_type);
	g_object_get_property (part, rest, &value);
	if (G_VALUE_HOLDS_FLOAT (&value))
	{
		const gfloat number = g_value_get_float (&value);

		return _lrg_groom_numbers_to_text (&number, 1);
	}
	if (G_VALUE_HOLDS_UINT (&value))
		return g_strdup_printf ("%u", g_value_get_uint (&value));
	if (G_VALUE_HOLDS_ENUM (&value))
		return g_strdup (g_enum_get_value (G_PARAM_SPEC_ENUM (spec)->enum_class, g_value_get_enum (&value))->value_nick);
	return g_strdup (g_value_get_string (&value) != NULL ? g_value_get_string (&value) : "");
}

/* ==========================================================================
 * On somebody
 * ========================================================================== */

gchar *
editor_hair_person_of (LrgEditor    *editor,
                       const gchar  *project,
                       LrgNode      *node,
                       GError      **error)
{
	LrgComponentDesc *desc;
	const gchar      *path = NULL, *level = lrg_editor_get_path (editor);
	const gchar      *folders[2] = { NULL, project };
	g_autofree gchar *of_level = level != NULL ? g_path_get_dirname (level) : NULL;
	guint             i;

	if (node == NULL)
		node = lrg_editor_selection_get_primary (lrg_editor_get_selection (editor));
	desc = node != NULL ? lrg_node_find_component (node, PERSON_TYPE) : NULL;
	if (desc != NULL)
	{
		const GValue *value = lrg_component_desc_get_value (desc, "person-path");

		path = value != NULL && G_VALUE_HOLDS_STRING (value) ? g_value_get_string (value) : NULL;
	}
	if (path == NULL || *path == '\0')
	{
		fail (error, node == NULL ? "select a person in the level first" : "\"%s\" is no person: it has no person3d with a file", node != NULL && lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "this");
		return NULL;
	}
	folders[0] = of_level;
	for (i = 0; i < G_N_ELEMENTS (folders); i++)
	{
		g_autofree gchar *there = g_path_is_absolute (path) ? g_strdup (path) : folders[i] != NULL ? g_build_filename (folders[i], path, NULL) : NULL;

		if (there != NULL && g_file_test (there, G_FILE_TEST_IS_REGULAR))
			return g_canonicalize_filename (there, NULL);
	}
	fail (error, "%s is not there", path);
	return NULL;
}

/* where @key begins what it says in a line "- {name: hair, groom: x, ...}", and how long that is */
static gboolean
find_value (const gchar *line,
            const gchar *key,
            gsize       *out_from,
            gsize       *out_length)
{
	const gsize  n = strlen (key);
	const gchar *at = line;
	gchar        quote = '\0';

	for (; *at != '\0'; at++)
	{
		if (quote != '\0')
		{
			if (*at == quote)
				quote = '\0';
			continue;
		}
		if (*at == '#' && (at == line || g_ascii_isspace (at[-1])))
			return FALSE;
		if (*at == '"' || *at == '\'')
			quote = *at;
		else if (strncmp (at, key, n) == 0 && at[n] == ':' && (at == line || strchr ("{, \t-", at[-1]) != NULL))
		{
			const gchar *from = at + n + 1, *to;

			while (*from == ' ' || *from == '\t')
				from++;
			if (*from == '"' || *from == '\'')
			{
				to = strchr (from + 1, *from);
				to = to != NULL ? to + 1 : from + strlen (from);
			}
			else
				for (to = from; *to != '\0' && *to != ',' && *to != '}' && !(*to == '#' && g_ascii_isspace (to[-1])); to++)
					;
			while (to > from && g_ascii_isspace (to[-1]))
				to--;
			*out_from = (gsize) (from - line);
			*out_length = (gsize) (to - from);
			return TRUE;
		}
	}
	return FALSE;
}

static gchar *
value_of (const gchar *line,
          const gchar *key)
{
	gsize from, length;

	if (!find_value (line, key, &from, &length))
		return NULL;
	if (length > 1 && (line[from] == '"' || line[from] == '\''))
		return g_strndup (line + from + 1, length - 2);
	return g_strndup (line + from, length);
}

/* @to as it is written in a file in @folder */
static gchar *
relative (const gchar *folder,
          const gchar *to)
{
	g_auto(GStrv) a = g_strsplit (folder, G_DIR_SEPARATOR_S, -1), b = g_strsplit (to, G_DIR_SEPARATOR_S, -1);
	GString      *out = g_string_new (NULL);
	guint         same = 0, i;

	while (a[same] != NULL && b[same] != NULL && strcmp (a[same], b[same]) == 0)
		same++;
	for (i = same; a[i] != NULL; i++)
		if (*a[i] != '\0')
			g_string_append (out, "../");
	for (i = same; b[i] != NULL; i++)
		g_string_append_printf (out, "%s%s", b[i], b[i + 1] != NULL ? "/" : "");
	return g_string_free (out, FALSE);
}

gboolean
editor_hair_use (LrgEditor    *editor,
                 const gchar  *project,
                 LrgNode      *node,
                 const gchar  *name,
                 gchar       **out_path,
                 GError      **error)
{
	static const gchar *const parts[] = { "hair", "beard", "brows" };
	g_autofree gchar         *path = NULL, *before = NULL, *folder = NULL, *file = NULL, *root = NULL, *groom = NULL, *material = NULL, *label = NULL;
	g_autoptr(LrgHairStyle)   style = NULL;
	g_autoptr(GString)        after = g_string_new (NULL);
	g_autoptr(LrgPerson)      person = NULL;
	g_autoptr(GError)         local = NULL;
	g_auto(GStrv)             lines = NULL;
	gboolean                  own = FALSE, done = FALSE;
	gint                      fall = 0, last = -1;
	const gchar              *part;
	guint                     i;

	style = editor_hair_get (project, name, &own, error);
	if (style == NULL)
		return FALSE;
	g_object_get (style, "fall", &fall, NULL);
	part = parts[fall == LRG_HAIR_FALL_BEARD ? 1 : fall == LRG_HAIR_FALL_BROWS ? 2 : 0];
	path = editor_hair_person_of (editor, project, node, error);
	if (path == NULL)
		return FALSE;
	root = project != NULL ? g_canonicalize_filename (project, NULL) : NULL;
	if (root == NULL || !g_str_has_prefix (path, root) || path[strlen (root)] != G_DIR_SEPARATOR)
	{
		fail (error, "%s is not in this project and is not changed: copy it into the project, and name the copy in person-path", path);
		return FALSE;
	}
	if (!g_file_get_contents (path, &before, NULL, error))
		return FALSE;
	folder = g_path_get_dirname (path);
	if (own)
	{
		g_autofree gchar *there = editor_hair_file (root);

		file = relative (folder, there);
		groom = g_strdup_printf ("\"%s#%s\"", file, name);
	}
	else
		groom = g_strdup_printf ("\"style:%s\"", g_str_has_prefix (name, "style:") ? name + strlen ("style:") : name);
	lines = g_strsplit (before, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		g_autofree gchar *named = value_of (lines[i], "name");
		gsize             from, length;

		if (g_str_has_prefix (lines[i] + strspn (lines[i], " \t"), "- {") && named != NULL)
			last = (gint) i;
		if (!find_value (lines[i], "groom", &from, &length))
			continue;
		if (material == NULL)
			material = value_of (lines[i], "material");
		if (g_strcmp0 (named, part) != 0 || done)
			continue;
		{
			g_autofree gchar *new_line = g_strdup_printf ("%.*s%s%s", (gint) from, lines[i], groom, lines[i] + from + length);

			g_free (lines[i]);
			lines[i] = g_steal_pointer (&new_line);
			done = TRUE;
		}
	}
	/* One that is written over several lines is not found above.  A second one beside it would be two
	 * heads of hair. */
	if (!done)
	{
		person = lrg_person_new_from_data (before, -1, folder, NULL);
		for (i = 0; person != NULL && i < lrg_person_get_n_parts (person); i++)
			if (g_strcmp0 (lrg_person_get_part_name (person, i), part) == 0)
			{
				fail (error, "%s: its part \"%s\" does not stand on one line; write there yourself: groom: %s", path, part, groom);
				return FALSE;
			}
		g_clear_object (&person);
	}
	if (!done && last < 0)
	{
		fail (error, "%s: no part of it stands on one line as \"- {name: ...}\"; write there yourself: groom: %s", path, groom);
		return FALSE;
	}
	for (i = 0; lines[i] != NULL; i++)
	{
		g_string_append_printf (after, "%s%s", lines[i], lines[i + 1] != NULL ? "\n" : "");
		if (!done && (gint) i == last)
		{
			const gsize indent = strspn (lines[i], " ");

			g_string_append_printf (after, "%s%*s- {name: %s, groom: %s, on: head%s%s, tint_skin: true}%s", lines[i + 1] != NULL ? "" : "\n", (gint) indent, "", part, groom,
			                        material != NULL ? ", material: " : "", material != NULL ? material : "", lines[i + 1] != NULL ? "\n" : "");
		}
	}
	person = lrg_person_new_from_data (after->str, -1, folder, &local);
	if (person == NULL)
	{
		fail (error, "%s would not be understood any more (%s), and is not changed", path, local->message);
		return FALSE;
	}
	if (strcmp (before, after->str) != 0)
	{
		label = g_strdup_printf ("Hair \"%s\"", name);
		if (!editor_bench_write (editor, path, before, after->str, label, error))
			return FALSE;
	}
	if (out_path != NULL)
		*out_path = g_steal_pointer (&path);
	return TRUE;
}

gchar *
editor_hair_head_of (const gchar *person)
{
	g_autofree gchar *text = NULL, *folder = g_path_get_dirname (person);
	g_auto(GStrv)     lines = NULL;
	guint             i;

	if (!g_file_get_contents (person, &text, NULL, NULL))
		return NULL;
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		g_autofree gchar *named = value_of (lines[i], "name"), *mesh = value_of (lines[i], "mesh");

		if (g_strcmp0 (named, "head") == 0 && mesh != NULL)
			return g_path_is_absolute (mesh) ? g_steal_pointer (&mesh) : g_canonicalize_filename (mesh, folder);
	}
	return NULL;
}
