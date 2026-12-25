/* lrg-substance-edit.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Changing one line of a material file.
 *
 * The text is cut where the line stands and put together again; the reader of files then
 * says whether the new text holds what was meant.  When it does not (a line written in a
 * way this file does not know), the whole file is written anew, which loses comments but
 * is right.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-substance-edit.h"
#include "lrg-substance-private.h"

/* ==========================================================================
 * Lines
 * ========================================================================== */

/* where the line behind @at begins */
static const gchar *
next_line (const gchar *at)
{
	const gchar *end = strchr (at, '\n');

	return end != NULL ? end + 1 : at + strlen (at);
}

/* the line at the left edge that says @key, and where what belongs to it ends */
static const gchar *
find_block (const gchar  *text,
            const gchar  *key,
            const gchar **out_end)
{
	const gsize  n = strlen (key);
	const gchar *at;

	for (at = text; *at != '\0'; at = next_line (at))
	{
		const gchar *c = at;
		const gchar *end;
		gchar        quote = 0;

		if (*c == '"' || *c == '\'')
			quote = *c++;
		if (strncmp (c, key, n) != 0)
			continue;
		c += n;
		if (quote != 0 && *c++ != quote)
			continue;
		while (*c == ' ')
			c++;
		if (*c != ':')
			continue;
		/* on to the next line at the left edge that says something */
		end = next_line (at);
		while (*end == ' ' || *end == '\t' || (*end == '-' && end[1] == ' '))
			end = next_line (end);
		*out_end = end;
		return at;
	}
	return NULL;
}

/* takes @name out of the list behind each source; a source with nothing left goes */
static gchar *
without_source (const gchar *text,
                const gchar *name)
{
	const gchar       *end;
	const gchar       *block = find_block (text, "sources", &end);
	const gchar       *at;
	g_autoptr(GString) out = NULL;
	guint              kept = 0;

	if (block == NULL)
		return g_strdup (text);
	out = g_string_new_len (text, block - text);
	at = next_line (block);
	g_string_append_len (out, block, at - block);
	while (at < end)
	{
		const gchar       *next = next_line (at);
		g_autofree gchar  *line = g_strndup (at, (gsize) (next - at));
		gchar             *colon = NULL;
		gchar             *c;
		g_auto(GStrv)      names = NULL;
		g_autoptr(GString) list = g_string_new (NULL);
		gboolean           found = FALSE;
		guint              i;

		/* the last ": " parts a source from its list, for names have none */
		for (c = line; (c = strstr (c, ": ")) != NULL; c++)
			colon = c;
		names = colon != NULL ? g_strsplit (colon + 2, ",", -1) : NULL;
		for (i = 0; names != NULL && names[i] != NULL; i++)
		{
			g_strstrip (names[i]);
			if (strcmp (names[i], name) == 0)
				found = TRUE;
			else if (*names[i] != '\0')
				g_string_append_printf (list, "%s%s", list->len > 0 ? ", " : "", names[i]);
		}
		if (!found)
			g_string_append (out, line);
		else if (list->len > 0)
		{
			g_string_append_len (out, line, colon - line);
			g_string_append_printf (out, ": %s\n", list->str);
		}
		if (!found || list->len > 0)
			kept++;
		at = next;
	}
	if (kept == 0)
		g_string_truncate (out, (gsize) (block - text));
	g_string_append (out, end);
	return g_string_free (g_steal_pointer (&out), FALSE);
}

/* ==========================================================================
 * What is meant
 * ========================================================================== */

static SubstanceEntry *
entry_of (const SubstanceDoc *doc,
          const gchar        *name)
{
	guint i;

	for (i = 0; i < doc->entries->len; i++)
		if (strcmp (((SubstanceEntry *) g_ptr_array_index (doc->entries, i))->name, name) == 0)
			return g_ptr_array_index (doc->entries, i);
	return NULL;
}

SubstanceEntry *
_lrg_substance_read_value (const gchar  *property,
                           const gchar  *value,
                           const gchar  *source,
                           GError      **error)
{
	g_autoptr(GString)      text = g_string_new ("type: material-class\n");
	g_autoptr(SubstanceDoc) doc = NULL;
	SubstanceEntry         *entry;

	g_string_append_printf (text, "%s: ", property);
	if (*value == '{' || *value == '"' || *value == '\'' || *value == '=')
		g_string_append (text, value);
	else
		_lrg_substance_append_text (text, value, FALSE);
	g_string_append_c (text, '\n');
	doc = _lrg_substance_doc_new_from_data (property, NULL, text->str, text->len, error);
	if (doc == NULL)
		return NULL;
	entry = entry_of (doc, property);
	if (entry == NULL || doc->entries->len != 1)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s: \"%.60s\" is no value", property, value);
		return NULL;
	}
	if (source != NULL && *source != '\0')
	{
		g_set_str (&entry->source, source);
		entry->guess = g_ascii_strncasecmp (source, "guess", 5) == 0;
	}
	entry = g_ptr_array_steal_index (doc->entries, 0);
	return entry;
}

static gboolean
same_text (const gchar *a,
           const gchar *b)
{
	return g_strcmp0 (a, b) == 0;
}

static gboolean
same_entry (const SubstanceEntry *a,
            const SubstanceEntry *b)
{
	guint k;

	if (!same_text (a->name, b->name) || !same_text (a->value, b->value) || !same_text (a->source, b->source) || a->guess != b->guess)
		return FALSE;
	/* rules may have lost blanks */
	if ((a->rule == NULL) != (b->rule == NULL))
		return FALSE;
	for (k = 0; k < SUBSTANCE_AXES; k++)
		if ((a->points[k] == NULL) != (b->points[k] == NULL) ||
		    (a->points[k] != NULL && !g_strv_equal ((const gchar *const *) a->points[k], (const gchar *const *) b->points[k])))
			return FALSE;
	return TRUE;
}

static gboolean
same_doc (const SubstanceDoc *a,
          const SubstanceDoc *b)
{
	guint i;

	if (!same_text (a->title, b->title) || !same_text (a->based_on, b->based_on) || !same_text (a->class_name, b->class_name) || !same_text (a->about, b->about) ||
	    !same_text (a->parts, b->parts) || a->entries->len != b->entries->len)
		return FALSE;
	for (i = 0; i < a->entries->len; i++)
	{
		const SubstanceEntry *entry = g_ptr_array_index (a->entries, i);
		const SubstanceEntry *other = entry_of (b, entry->name);

		if (other == NULL || !same_entry (entry, other))
			return FALSE;
	}
	return TRUE;
}

/* ==========================================================================
 * Texts
 * ========================================================================== */

/* the lines of an entry; its source beside it in { } */
static void
append_with_source (GString              *out,
                    const SubstanceEntry *entry)
{
	guint a;

	if (entry->source == NULL)
	{
		_lrg_substance_append_entry (out, entry);
		return;
	}
	for (a = 0; a < SUBSTANCE_AXES; a++)
		if (entry->points[a] != NULL)
			break;
	if (a < SUBSTANCE_AXES || entry->value == NULL)
	{
		if (a < SUBSTANCE_AXES || entry->rule == NULL)
			_lrg_substance_append_entry (out, entry);
		else
		{
			g_string_append_printf (out, "%s:\n  rule: ", entry->name);
			_lrg_substance_append_text (out, entry->rule, FALSE);
			g_string_append_c (out, '\n');
		}
		g_string_append (out, "  source: ");
		_lrg_substance_append_text (out, entry->source, FALSE);
		g_string_append_c (out, '\n');
		return;
	}
	g_string_append_printf (out, "%s: { value: ", entry->name);
	_lrg_substance_append_text (out, entry->value, TRUE);
	g_string_append (out, ", source: ");
	_lrg_substance_append_text (out, entry->source, TRUE);
	g_string_append (out, " }\n");
}

/* what is said behind a line, "   # like this" */
static gchar *
comment_of (const gchar *line,
            const gchar *end)
{
	const gchar *c;
	gchar        quote = 0;

	for (c = line; c < end && *c != '\n'; c++)
	{
		if (quote != 0)
		{
			if (*c == quote)
				quote = 0;
		}
		else if (*c == '"' || *c == '\'')
			quote = *c;
		else if (*c == '#' && c > line && (c[-1] == ' ' || c[-1] == '\t'))
		{
			while (c > line && (c[-1] == ' ' || c[-1] == '\t'))
				c--;
			return g_strndup (c, strcspn (c, "\n"));
		}
	}
	return NULL;
}

gchar *
lrg_substance_edit_text (const gchar  *text,
                         const gchar  *property,
                         const gchar  *value,
                         const gchar  *source,
                         GError      **error)
{
	g_autoptr(SubstanceDoc) doc = NULL;
	g_autoptr(SubstanceDoc) got = NULL;
	g_autoptr(GString)      line = g_string_new (NULL);
	g_autofree gchar       *base = NULL;
	g_autofree gchar       *out = NULL;
	const gchar            *begin;
	const gchar            *end = NULL;
	gboolean                head;

	g_return_val_if_fail (text != NULL && property != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	doc = _lrg_substance_doc_new_from_data (property, NULL, text, strlen (text), error);
	if (doc == NULL)
		return NULL;
	if (value != NULL && (*value == '\0' || strchr (value, '\n') != NULL || strlen (value) > 8192 || !g_utf8_validate (value, -1, NULL)))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s: this is no value", property);
		return NULL;
	}
	head = strcmp (property, "title") == 0 || strcmp (property, "about") == 0 || strcmp (property, "based-on") == 0;
	if (head)
	{
		gchar **to = strcmp (property, "title") == 0 ? &doc->title : strcmp (property, "about") == 0 ? &doc->about : &doc->based_on;

		g_set_str (to, value);
		if (value != NULL)
		{
			g_string_append_printf (line, "%s: ", property);
			_lrg_substance_append_text (line, value, FALSE);
			g_string_append_c (line, '\n');
		}
		base = g_strdup (text);
	}
	else
	{
		SubstanceEntry *old = entry_of (doc, property);

		if (!_lrg_substance_name_is_good (property) || strcmp (property, "class") == 0 || strcmp (property, "type") == 0 || strcmp (property, "sources") == 0)
		{
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "\"%.80s\" is no name of a property that can be set", property);
			return NULL;
		}
		if (value == NULL)
		{
			if (old == NULL)
				return g_strdup (text);
			g_ptr_array_remove (doc->entries, old);
		}
		else
		{
			SubstanceEntry *entry = _lrg_substance_read_value (property, value, source, error);
			guint           i;
			guint           a;

			if (entry == NULL)
				return NULL;
			/* a number beside curves that are shares of it moves them along */
			for (a = 0; old != NULL && old->value != NULL && entry->value != NULL && *value != '{' && a < SUBSTANCE_AXES; a++)
				entry->points[a] = g_strdupv (old->points[a]);
			append_with_source (line, entry);
			for (i = 0; i < doc->entries->len && g_ptr_array_index (doc->entries, i) != old; i++)
				;
			if (old != NULL && i < doc->entries->len)
			{
				g_ptr_array_remove_index (doc->entries, i);
				g_ptr_array_insert (doc->entries, (gint) i, entry);
			}
			else
				g_ptr_array_add (doc->entries, entry);
		}
		base = without_source (text, property);
	}
	begin = find_block (base, property, &end);
	if (begin != NULL)
	{
		g_autofree gchar *said = next_line (begin) == end ? comment_of (begin, end) : NULL;

		/* what was said beside it stays beside it */
		if (said != NULL && line->len > 0 && strchr (line->str, '\n') == line->str + line->len - 1)
			g_string_insert (line, (gssize) line->len - 1, said);
	}
	else if (line->len > 0)
	{
		/* a new line goes before the sources, else to the end; a title to the top */
		const gchar *after = NULL;

		if (head && find_block (base, "type", &after) != NULL)
			begin = after;
		else
			begin = find_block (base, "sources", &after);
		if (begin == NULL)
			begin = base + strlen (base);
		end = begin;
	}
	if (begin == NULL)
		out = g_strdup (base);
	else
	{
		const gboolean open = begin > base && begin[-1] != '\n';

		out = g_strdup_printf ("%.*s%s%s%s", (gint) (begin - base), base, open ? "\n" : "", line->str, end);
	}
	got = _lrg_substance_doc_new_from_data (property, NULL, out, strlen (out), NULL);
	if (got == NULL || !same_doc (doc, got))
	{
		g_free (out);
		out = _lrg_substance_doc_to_data (doc);
	}
	return g_steal_pointer (&out);
}

/* ==========================================================================
 * Files
 * ========================================================================== */

/* whether both have the same of it, in the usual surroundings and along its curves */
static gboolean
says_the_same (LrgSubstance *a,
               LrgSubstance *b,
               const gchar  *name)
{
	const guint property = lrg_substance_property_find (name);
	gfloat      x[4];
	gfloat      y[4];
	guint       axis;

	if (property == 0 || lrg_substance_get_origin (b, property) == LRG_SUBSTANCE_ORIGIN_UNKNOWN)
		return FALSE;
	if (lrg_substance_get_text (a, property) != NULL || lrg_substance_get_text (b, property) != NULL)
		return g_strcmp0 (lrg_substance_get_text (a, property), lrg_substance_get_text (b, property)) == 0;
	if (lrg_substance_get_color (a, property, x))
		return lrg_substance_get_color (b, property, y) && memcmp (x, y, sizeof x) == 0;
	{
		const gdouble u = lrg_substance_get (a, property);
		const gdouble v = lrg_substance_get (b, property);

		if (isnan (u) || isnan (v))
			return isnan (u) && isnan (v);
		if (fabs (u - v) > 1e-6 * MAX (fabs (u), fabs (v)))
			return FALSE;
	}
	for (axis = 0; axis < SUBSTANCE_AXES; axis++)
	{
		static const gdouble at[SUBSTANCE_AXES][8] = {
			{ 100.0, 200.0, 260.0, 330.0, 400.0, 600.0, 900.0, 1500.0 },
			{ 0.01, 0.05, 0.1, 0.2, 0.3, 0.6, 1.0, 2.0 },
			{ 1e-8, 1e-6, 1e-4, 1e-2, 1.0, 1e2, 1e3, 1e5 },
			{ 63.0, 125.0, 250.0, 500.0, 1e3, 2e3, 4e3, 8e3 }
		};
		guint i;

		if (lrg_substance_has_curve (a, property, (LrgSubstanceAxis) axis) != lrg_substance_has_curve (b, property, (LrgSubstanceAxis) axis))
			return FALSE;
		for (i = 0; i < 8; i++)
		{
			const gdouble u = lrg_substance_get_along (a, property, (LrgSubstanceAxis) axis, at[axis][i]);
			const gdouble v = lrg_substance_get_along (b, property, (LrgSubstanceAxis) axis, at[axis][i]);

			if (isfinite (u) != isfinite (v) || (isfinite (u) && fabs (u - v) > 1e-6 * MAX (fabs (u), fabs (v))))
				return FALSE;
		}
	}
	return TRUE;
}

/* A rule that cannot be worked out is left aside when a file is read, with a word in the
 * log.  Whoever has just typed it is told at once instead. */
static gboolean
rule_works (LrgSubstance  *tried,
            const gchar   *property,
            const gchar   *value,
            GError       **error)
{
	g_autoptr(SubstanceRule)  rule = NULL;
	const guint              *inputs;
	guint                     n = 0;
	guint                     i;

	while (g_ascii_isspace (*value))
		value++;
	if (*value != '=')
		return TRUE;
	rule = _lrg_substance_rule_new (value + 1, error);
	if (rule == NULL)
		return FALSE;
	inputs = _lrg_substance_rule_get_inputs (rule, &n);
	for (i = 0; i < n; i++)
	{
		const LrgSubstanceProperty *p = lrg_substance_property_get (inputs[i]);
		const gchar                *meant = p != NULL ? lrg_substance_property_suggest (p->name) : NULL;

		if (p != NULL && strcmp (p->name, property) == 0)
		{
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_CIRCLE, "%s: its rule asks for %s itself; type a number, or ask for another property", property, property);
			return FALSE;
		}
		if (p != NULL && isfinite (lrg_substance_get (tried, inputs[i])))
			continue;
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s: its rule asks for \"%s\", and nobody knows that of this material%s%s%s", property, p != NULL ? p->name : "?",
		             meant != NULL ? "; did you mean \"" : "", meant != NULL ? meant : "", meant != NULL ? "\"?" : "");
		return FALSE;
	}
	if (isfinite (lrg_substance_get (tried, lrg_substance_property_find (property))))
		return TRUE;
	g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_CIRCLE, "%s: nothing comes out of \"%s\"; does one of these ask for %s in turn?", property, value, property);
	return FALSE;
}

gboolean
_lrg_substance_library_plan (LrgSubstanceLibrary  *self,
                             LrgSubstance         *substance,
                             const gchar          *property,
                             const gchar          *value,
                             const gchar          *source,
                             gchar               **out_path,
                             gchar               **out_before,
                             gchar               **out_after,
                             GError              **error)
{
	const gchar            *name = lrg_substance_get_name (substance);
	g_autofree gchar       *path = lrg_substance_get_path (substance);
	g_autofree gchar       *before = NULL;
	g_autofree gchar       *after = NULL;
	g_autofree gchar       *less = NULL;
	g_autoptr(LrgSubstance) tried = NULL;
	g_autoptr(GError)       local = NULL;

	if (path == NULL)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s is in no file", name);
		return FALSE;
	}
	if (_lrg_substance_library_is_foreign (self, path))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_EXISTS, "\"%s\" belongs to the engine and stays as it is; make one like it and change that",
		             lrg_substance_get_title (substance));
		return FALSE;
	}
	if (!g_file_get_contents (path, &before, NULL, &local))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_IO, "%s", local->message);
		return FALSE;
	}
	after = lrg_substance_edit_text (before, property, value, source, error);
	if (after == NULL)
		return FALSE;
	/* what makes no sense is refused before it is in the file */
	tried = lrg_substance_new_from_data (self, name, after, -1, error);
	if (tried == NULL || (value != NULL && !rule_works (tried, property, value, error)))
		return FALSE;
	/* only what differs; a source of its own is worth a line though */
	if (value != NULL && (source == NULL || *source == '\0') && lrg_substance_property_find (property) != 0)
	{
		g_autoptr(LrgSubstance) bare = NULL;

		less = lrg_substance_edit_text (before, property, NULL, NULL, NULL);
		bare = less != NULL ? lrg_substance_new_from_data (self, name, less, -1, NULL) : NULL;
		if (bare != NULL && says_the_same (tried, bare, property))
		{
			g_free (after);
			after = g_steal_pointer (&less);
		}
	}
	*out_path = g_steal_pointer (&path);
	*out_before = g_steal_pointer (&before);
	*out_after = g_steal_pointer (&after);
	return TRUE;
}

gboolean
lrg_substance_library_change (LrgSubstanceLibrary  *self,
                              LrgSubstance         *substance,
                              const gchar          *property,
                              const gchar          *value,
                              const gchar          *source,
                              GError              **error)
{
	g_autofree gchar  *path = NULL;
	g_autofree gchar  *before = NULL;
	g_autofree gchar  *after = NULL;
	g_autoptr(GError)  local = NULL;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self) && LRG_IS_SUBSTANCE (substance) && property != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	if (!_lrg_substance_library_plan (self, substance, property, value, source, &path, &before, &after, error))
		return FALSE;
	if (strcmp (before, after) == 0)
		return TRUE;
	if (!g_file_set_contents (path, after, -1, &local))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_IO, "%s", local->message);
		return FALSE;
	}
	(void) lrg_substance_library_refresh (self);
	return TRUE;
}

gchar *
_lrg_substance_name_of_title (const gchar *title)
{
	g_autofree gchar *plain = g_str_to_ascii (title, "C");
	GString          *name = g_string_new (NULL);
	const gchar      *c;

	for (c = plain; *c != '\0' && name->len < SUBSTANCE_MAX_NAME; c++)
	{
		if (g_ascii_isalnum (*c))
			g_string_append_c (name, g_ascii_tolower (*c));
		else if (name->len > 0 && name->str[name->len - 1] != '-')
			g_string_append_c (name, '-');
	}
	while (name->len > 0 && name->str[name->len - 1] == '-')
		g_string_truncate (name, name->len - 1);
	return g_string_free (name, name->len == 0);
}

gchar *
lrg_substance_library_make_new (LrgSubstanceLibrary  *self,
                                const gchar          *title,
                                const gchar          *like,
                                const gchar          *folder,
                                GError              **error)
{
	g_autofree gchar            *clean = NULL;
	g_autofree gchar            *name = NULL;
	g_autofree gchar            *file = NULL;
	g_autofree gchar            *path = NULL;
	g_autoptr(GString)           text = NULL;
	g_autoptr(GFile)             out = NULL;
	g_autoptr(GFileOutputStream) stream = NULL;
	g_autoptr(GError)            local = NULL;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self), NULL);
	g_return_val_if_fail (title != NULL && like != NULL && folder != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	clean = g_strstrip (g_strdup (title));
	name = g_utf8_validate (clean, -1, NULL) ? _lrg_substance_name_of_title (clean) : NULL;
	if (name == NULL || !_lrg_substance_name_is_good (name))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, *clean == '\0' ? "type a name for it first" : "\"%.80s\" makes no name of a file: it needs a letter", clean);
		return NULL;
	}
	if (lrg_substance_library_get (self, like, error) == NULL)
		return NULL;
	/* a file of the name of an old one is another thing: that is for whoever knows it */
	if (lrg_substance_library_get (self, name, NULL) != NULL)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_EXISTS, "there is a material \"%s\" already; take another name", name);
		return NULL;
	}
	text = g_string_new ("type: material\ntitle: ");
	/* "sea-glass" typed as a name is read as "Sea glass" */
	if (strcmp (clean, name) == 0)
	{
		g_strdelimit (clean, "-", ' ');
		*clean = g_ascii_toupper (*clean);
	}
	_lrg_substance_append_text (text, clean, FALSE);
	g_string_append_printf (text, "\nbased-on: %s\n", like);
	file = g_strconcat (name, ".material.yaml", NULL);
	path = g_build_filename (folder, file, NULL);
	g_mkdir_with_parents (folder, 0755);
	out = g_file_new_for_path (path);
	stream = g_file_create (out, G_FILE_CREATE_NONE, NULL, &local);
	if (stream == NULL || !g_output_stream_write_all (G_OUTPUT_STREAM (stream), text->str, text->len, NULL, NULL, &local) ||
	    !g_output_stream_close (G_OUTPUT_STREAM (stream), NULL, &local))
	{
		if (g_error_matches (local, G_IO_ERROR, G_IO_ERROR_EXISTS))
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_EXISTS, "%s is there already", path);
		else
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_IO, "%s: %s", path, local->message);
		return NULL;
	}
	(void) lrg_substance_library_refresh (self);
	return g_steal_pointer (&path);
}
