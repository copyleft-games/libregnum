/* lrg-substance-file.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Material files: read into lines of text, and written again.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-substance-private.h"

static const gchar *const axis_names[SUBSTANCE_AXES] = { "temperature", "wetness", "rate", "frequency" };

SubstanceEntry *
_lrg_substance_entry_new (const gchar *name)
{
	SubstanceEntry *self = g_new0 (SubstanceEntry, 1);

	self->name = g_strdup (name);
	return self;
}

void
_lrg_substance_entry_free (SubstanceEntry *self)
{
	guint a;

	if (self == NULL)
		return;
	g_free (self->name);
	g_free (self->value);
	g_free (self->rule);
	g_free (self->source);
	for (a = 0; a < SUBSTANCE_AXES; a++)
		g_strfreev (self->points[a]);
	g_free (self);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (SubstanceEntry, _lrg_substance_entry_free)

static SubstanceEntry *
copy_entry (const SubstanceEntry *self)
{
	SubstanceEntry *copy = _lrg_substance_entry_new (self->name);
	guint           a;

	copy->line = self->line;
	copy->value = g_strdup (self->value);
	copy->rule = g_strdup (self->rule);
	copy->source = g_strdup (self->source);
	copy->guess = self->guess;
	for (a = 0; a < SUBSTANCE_AXES; a++)
		copy->points[a] = g_strdupv (self->points[a]);
	return copy;
}

static void
free_pair (gpointer data)
{
	SubstancePairDoc *self = data;

	g_free (self->first);
	g_free (self->second);
	g_free (self->path);
	g_ptr_array_unref (self->entries);
	g_free (self);
}

static void
free_property (gpointer data)
{
	SubstancePropertyDoc *self = data;

	lrg_substance_property_free (self->property);
	g_free (self);
}

static SubstanceDoc *
new_doc (const gchar *name,
         const gchar *path)
{
	SubstanceDoc *self = g_new0 (SubstanceDoc, 1);

	self->ref_count = 1;
	self->name = g_strdup (name);
	self->path = g_strdup (path);
	self->entries = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_substance_entry_free);
	self->pairs = g_ptr_array_new_with_free_func (free_pair);
	self->properties = g_ptr_array_new_with_free_func (free_property);
	return self;
}

SubstanceDoc *
_lrg_substance_doc_ref (SubstanceDoc *self)
{
	g_atomic_int_inc (&self->ref_count);
	return self;
}

void
_lrg_substance_doc_unref (SubstanceDoc *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test (&self->ref_count))
		return;
	g_free (self->path);
	g_free (self->name);
	g_free (self->type);
	g_free (self->title);
	g_free (self->based_on);
	g_free (self->class_name);
	g_free (self->about);
	g_free (self->parts);
	g_ptr_array_unref (self->entries);
	g_ptr_array_unref (self->pairs);
	g_ptr_array_unref (self->properties);
	g_free (self);
}

SubstanceDoc *
_lrg_substance_doc_copy (const SubstanceDoc *self)
{
	SubstanceDoc *copy = new_doc (self->name, self->path);
	guint         i;

	copy->type = g_strdup (self->type);
	copy->title = g_strdup (self->title);
	copy->based_on = g_strdup (self->based_on);
	copy->class_name = g_strdup (self->class_name);
	copy->about = g_strdup (self->about);
	copy->parts = g_strdup (self->parts);
	for (i = 0; i < self->entries->len; i++)
		g_ptr_array_add (copy->entries, copy_entry (g_ptr_array_index (self->entries, i)));
	return copy;
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

/* The parser forgets where things stood; the first line that begins with the key
 * says it. */
static guint
line_of (const gchar *data,
         const gchar *key,
         gboolean     inner)
{
	const gsize  n = strlen (key);
	const gchar *at = data;
	guint        line;

	for (line = 1; at != NULL; line++)
	{
		const gchar *c = at;

		while (inner && *c == ' ')
			c++;
		if (*c == '"' || *c == '\'')
			c++;
		if (strncmp (c, key, n) == 0 && (c[n] == ':' || c[n] == '"' || c[n] == '\'' || c[n] == ' '))
			return line;
		at = strchr (at, '\n');
		if (at != NULL)
			at++;
	}
	return 0;
}

static const gchar *
scalar (YamlNode *node)
{
	const gchar *text;

	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SCALAR)
		return NULL;
	text = yaml_node_get_scalar (node);
	return text != NULL && *text != '\0' ? text : NULL;
}

/* Whether @key says what a material is put together from; "layers" may also be a
 * number, of how many there are. */
static gboolean
is_of_parts (const gchar *key,
             YamlNode    *node)
{
	const gchar *text = scalar (node);

	if (node == NULL)
		return FALSE;
	if (strcmp (key, "layers") == 0)
		return text == NULL || (strcspn (text, "0123456789=") > 0 && strchr (text, '.') != text);
	return (strcmp (key, "bars") == 0 || strcmp (key, "fibres") == 0) && text == NULL;
}

/* Adds the lines of @key as they stand, to be read by LrgLaminate. */
static void
keep_lines (GString     *out,
            const gchar *data,
            const gchar *key)
{
	const guint  line = line_of (data, key, FALSE);
	const gchar *at = data;
	const gchar *end;
	guint        i;

	for (i = 1; i < line; i++)
		at = strchr (at, '\n') + 1;
	if (line == 0)
		return;
	end = strchr (at, '\n');
	/* on to the next line that is not moved in, nor one of a list */
	while (end != NULL && (end[1] == ' ' || end[1] == '\t' || end[1] == '#' || end[1] == '\n' || (end[1] == '-' && end[2] == ' ')))
		end = strchr (end + 1, '\n');
	g_string_append_len (out, at, end != NULL ? end - at : (gssize) strlen (at));
	g_string_append_c (out, '\n');
}

static gboolean
refuse (GError      **error,
        const gchar  *path,
        guint         line,
        const gchar  *format,
        ...) G_GNUC_PRINTF (4, 5);

static gboolean
refuse (GError      **error,
        const gchar  *path,
        guint         line,
        const gchar  *format,
        ...)
{
	g_autofree gchar *what = NULL;
	va_list           args;

	va_start (args, format);
	what = g_strdup_vprintf (format, args);
	va_end (args);
	if (line > 0)
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s:%u: %s", path, line, what);
	else
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s: %s", path, what);
	return FALSE;
}

/* Adds the names of properties in @rule that nobody knows yet to @fresh. */
static void
note_fresh_of_rule (GHashTable  *fresh,
                    const gchar *rule)
{
	const gchar *at = rule;

	while (at != NULL && *at != '\0')
	{
		const gchar      *start = at;
		g_autofree gchar *name = NULL;

		if (!g_ascii_isalnum (*at))
		{
			at++;
			continue;
		}
		/* as the reader of rules takes them; 1e6 is no name, nor is sqrt( */
		while (g_ascii_isalnum (*at) || (*at == '-' && g_ascii_isalnum (at[1])))
			at++;
		if (!g_ascii_isalpha (*start) || at[strspn (at, " ")] == '(')
			continue;
		name = g_strndup (start, (gsize) (at - start));
		if (lrg_substance_property_find (name) == 0)
			g_hash_table_add (fresh, g_steal_pointer (&name));
	}
}

static void
note_fresh_of_entries (GHashTable *fresh,
                       GPtrArray  *entries)
{
	guint i;

	for (i = 0; i < entries->len; i++)
	{
		const SubstanceEntry *entry = g_ptr_array_index (entries, i);

		if (lrg_substance_property_find (entry->name) == 0)
			g_hash_table_add (fresh, g_strdup (entry->name));
		note_fresh_of_rule (fresh, entry->rule);
	}
}

/* A name that was read once is known for ever, and there is room for so many: one file
 * must not take the room of all others.  Before any of them is kept. */
static gboolean
check_fresh (const SubstanceDoc  *self,
             const gchar         *path,
             GError             **error)
{
	g_autoptr(GHashTable) fresh = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	guint                 i;

	note_fresh_of_entries (fresh, self->entries);
	for (i = 0; i < self->pairs->len; i++)
		note_fresh_of_entries (fresh, ((const SubstancePairDoc *) g_ptr_array_index (self->pairs, i))->entries);
	for (i = 0; i < self->properties->len; i++)
	{
		const LrgSubstanceProperty *p = ((const SubstancePropertyDoc *) g_ptr_array_index (self->properties, i))->property;

		if (lrg_substance_property_find (p->name) == 0)
			g_hash_table_add (fresh, g_strdup (p->name));
		note_fresh_of_rule (fresh, p->rule);
	}
	if (g_hash_table_size (fresh) <= SUBSTANCE_MAX_FRESH)
		return TRUE;
	return refuse (error, path, 0, "%u names of properties nobody knows are too many; %u are allowed in one file", g_hash_table_size (fresh),
	               SUBSTANCE_MAX_FRESH);
}

/* { 20 C: 210 GPa, 600 C: 65 GPa } */
static gchar **
read_points (YamlNode     *node,
             const gchar  *path,
             guint         line,
             const gchar  *what,
             GError      **error)
{
	g_autoptr(GStrvBuilder) builder = g_strv_builder_new ();
	YamlMapping            *m;
	guint                   n;
	guint                   i;

	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		refuse (error, path, line, "%s: a curve is written { 20 C: 210 GPa, 600 C: 65 GPa }", what);
		return NULL;
	}
	m = yaml_node_get_mapping (node);
	n = yaml_mapping_get_size (m);
	if (n < 2 || n > SUBSTANCE_MAX_CURVE)
	{
		refuse (error, path, line, "%s: a curve has 2 to %u points, this one %u", what, SUBSTANCE_MAX_CURVE, n);
		return NULL;
	}
	for (i = 0; i < n; i++)
	{
		const gchar *x = yaml_mapping_get_key (m, i);
		const gchar *y = scalar (yaml_mapping_get_value (m, i));

		if (x == NULL || y == NULL)
		{
			refuse (error, path, line, "%s: a point of the curve has no number", what);
			return NULL;
		}
		g_strv_builder_add (builder, x);
		g_strv_builder_add (builder, y);
	}
	return g_strv_builder_end (builder);
}

static gboolean
is_guess (const gchar *source)
{
	return g_ascii_strncasecmp (source, "guess", 5) == 0;
}

static gboolean
read_value (SubstanceEntry  *entry,
            const gchar     *text)
{
	if (*text != '=')
	{
		g_set_str (&entry->value, text);
		return TRUE;
	}
	text++;
	while (*text == ' ')
		text++;
	g_set_str (&entry->rule, text);
	return *text != '\0';
}

/* What a curve goes by that only gives points, { 20 C: 5 GPa, 60 C: 1 GPa }, told by
 * the unit of the first; SUBSTANCE_AXES when it has none. */
static guint
axis_of (const gchar *x)
{
	static const struct
	{
		const gchar *unit;
		guint        axis;
	} by[] = { { "K", 0 }, { "Hz", 3 }, { "1/s", 2 } };
	const gchar *unit = x + strspn (x, "+-.0123456789eE ");
	guint        i;

	for (i = 0; *unit != '\0' && i < G_N_ELEMENTS (by); i++)
	{
		gdouble v;

		if (lrg_substance_parse_number (x, by[i].unit, &v, NULL))
			return g_str_has_suffix (x, "/s") ? 2 : by[i].axis;
	}
	return SUBSTANCE_AXES;
}

static SubstanceEntry *
read_entry (const gchar  *name,
            YamlNode     *node,
            const gchar  *path,
            guint         line,
            GError      **error)
{
	g_autoptr(SubstanceEntry) entry = _lrg_substance_entry_new (name);
	YamlMapping              *m;
	guint                     i;
	guint                     a;

	entry->line = line;
	if (!_lrg_substance_name_is_good (name))
	{
		refuse (error, path, line, "\"%.80s\" is no name of a property: letters, digits and dashes, %u at most", name, SUBSTANCE_MAX_NAME);
		return NULL;
	}
	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		const gchar *text = scalar (node);

		if (text == NULL || !read_value (entry, text))
		{
			refuse (error, path, line, "%s has no value (a colour needs quotes: \"#8c6440\")", name);
			return NULL;
		}
		return g_steal_pointer (&entry);
	}
	m = yaml_node_get_mapping (node);
	if (yaml_mapping_get_size (m) > 0 && yaml_mapping_get_key (m, 0) != NULL && (g_ascii_isdigit (*yaml_mapping_get_key (m, 0)) ||
	                                                                             *yaml_mapping_get_key (m, 0) == '-'))
	{
		a = axis_of (yaml_mapping_get_key (m, 0));
		if (a == SUBSTANCE_AXES)
		{
			refuse (error, path, line, "%s: say what the curve goes by: { temperature: { 20 C: ..., 600 C: ... } }, or wetness, rate or frequency", name);
			return NULL;
		}
		entry->points[a] = read_points (node, path, line, name, error);
		return entry->points[a] != NULL ? g_steal_pointer (&entry) : NULL;
	}
	for (i = 0; i < yaml_mapping_get_size (m); i++)
	{
		const gchar *key = yaml_mapping_get_key (m, i);
		YamlNode    *value = yaml_mapping_get_value (m, i);
		const gchar *text = scalar (value);

		for (a = 0; a < SUBSTANCE_AXES; a++)
			if (g_strcmp0 (key, axis_names[a]) == 0)
				break;
		if (a < SUBSTANCE_AXES)
		{
			g_clear_pointer (&entry->points[a], g_strfreev);
			if ((entry->points[a] = read_points (value, path, line, name, error)) == NULL)
				return NULL;
		}
		else if (g_strcmp0 (key, "value") == 0 && text != NULL)
			read_value (entry, text);
		else if (g_strcmp0 (key, "rule") == 0 && text != NULL)
			g_set_str (&entry->rule, *text == '=' ? text + 1 : text);
		else if (g_strcmp0 (key, "source") == 0 && text != NULL)
		{
			g_set_str (&entry->source, text);
			entry->guess = is_guess (text);
		}
		else
		{
			refuse (error, path, line, "%s: \"%.40s\" is not understood here; there are value, rule, source, temperature, wetness, rate and frequency", name,
			        key != NULL ? key : "");
			return NULL;
		}
	}
	if (entry->value == NULL && entry->rule == NULL && entry->points[0] == NULL && entry->points[1] == NULL && entry->points[2] == NULL &&
	    entry->points[3] == NULL)
	{
		refuse (error, path, line, "%s has no value", name);
		return NULL;
	}
	return g_steal_pointer (&entry);
}

static SubstanceEntry *
find_entry (GPtrArray   *entries,
            const gchar *name)
{
	guint i;

	for (i = 0; i < entries->len; i++)
	{
		SubstanceEntry *entry = g_ptr_array_index (entries, i);

		if (strcmp (entry->name, name) == 0)
			return entry;
	}
	return NULL;
}

/* sources: { "EN 1993-1-2": "stiffness, yield-strength", guess: damping } */
static gboolean
read_sources (SubstanceDoc  *self,
              YamlNode      *node,
              const gchar   *path,
              guint          line,
              GError       **error)
{
	YamlMapping *m;
	guint        i;
	guint        k;

	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		return refuse (error, path, line, "sources: each source with the names of what it says, \"EN 1993-1-2: stiffness, yield-strength\"");
	m = yaml_node_get_mapping (node);
	for (i = 0; i < yaml_mapping_get_size (m); i++)
	{
		const gchar   *source = yaml_mapping_get_key (m, i);
		const gchar   *text = scalar (yaml_mapping_get_value (m, i));
		g_auto(GStrv)  names = NULL;

		if (source == NULL || text == NULL)
			return refuse (error, path, line, "sources: \"%.60s\" says nothing of any property", source != NULL ? source : "");
		names = g_strsplit (text, ",", -1);
		for (k = 0; names[k] != NULL; k++)
		{
			SubstanceEntry *entry = find_entry (self->entries, g_strstrip (names[k]));

			if (entry == NULL)
				return refuse (error, path, line, "sources: \"%.60s\" is said to give \"%.60s\", which is not in this file", source, names[k]);
			g_set_str (&entry->source, source);
			entry->guess = is_guess (source);
		}
	}
	return TRUE;
}

static gboolean
read_pair (SubstanceDoc  *self,
           const gchar   *key,
           YamlNode      *node,
           const gchar   *path,
           guint          line,
           GError       **error)
{
	SubstancePairDoc *pair;
	const gchar      *on = strstr (key, " on ");
	const gchar      *source = NULL;
	YamlMapping      *m;
	guint             i;

	if (on == NULL || node == NULL || yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		return refuse (error, path, line, "\"%.60s\": a pair is written \"rubber on ice: { friction: 0.15 }\"", key);
	pair = g_new0 (SubstancePairDoc, 1);
	pair->first = g_strstrip (g_strndup (key, (gsize) (on - key)));
	pair->second = g_strstrip (g_strdup (on + 4));
	pair->line = line;
	pair->path = g_strdup (path);
	pair->entries = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_substance_entry_free);
	g_ptr_array_add (self->pairs, pair);
	if (!_lrg_substance_name_is_good (pair->first) || !_lrg_substance_name_is_good (pair->second))
		return refuse (error, path, line, "\"%.60s\": those are no names of materials", key);
	m = yaml_node_get_mapping (node);
	for (i = 0; i < yaml_mapping_get_size (m); i++)
	{
		const gchar    *name = yaml_mapping_get_key (m, i);
		SubstanceEntry *entry;

		if (g_strcmp0 (name, "source") == 0)
		{
			source = scalar (yaml_mapping_get_value (m, i));
			continue;
		}
		entry = read_entry (name != NULL ? name : "", yaml_mapping_get_value (m, i), path, line, error);
		if (entry == NULL)
			return FALSE;
		g_ptr_array_add (pair->entries, entry);
	}
	for (i = 0; source != NULL && i < pair->entries->len; i++)
	{
		SubstanceEntry *entry = g_ptr_array_index (pair->entries, i);

		if (entry->source != NULL)
			continue;
		entry->source = g_strdup (source);
		entry->guess = is_guess (source);
	}
	return TRUE;
}

/* magic: { unit: J/kg, from: 0, to: 1e9, otherwise: 0, meaning: how much is in it } */
static gboolean
read_property (SubstanceDoc  *self,
               const gchar   *key,
               YamlNode      *node,
               const gchar   *path,
               guint          line,
               GError       **error)
{
	static const gchar *const    known = "unit, kind (number, color or text), from, to, usual-from, usual-to, otherwise, rule, always, meaning, group and also";
	const gchar                 *numbers[5] = { NULL };       /* from, to, usual-from, usual-to, otherwise */
	static const gchar *const    names[5] = { "from", "to", "usual-from", "usual-to", "otherwise" };
	SubstancePropertyDoc        *doc;
	LrgSubstanceProperty        *p;
	gdouble                     *to[5];
	YamlMapping                 *m;
	GError                      *local = NULL;
	guint                        i;
	guint                        k;

	if (!_lrg_substance_name_is_good (key))
		return refuse (error, path, line, "\"%.80s\" is no name of a property: letters, digits and dashes, %u at most", key, SUBSTANCE_MAX_NAME);
	doc = g_new0 (SubstancePropertyDoc, 1);
	doc->line = line;
	doc->property = p = lrg_substance_property_new (key, NULL, NULL);
	g_ptr_array_add (self->properties, doc);
	to[0] = &p->minimum;
	to[1] = &p->maximum;
	to[2] = &p->usual_minimum;
	to[3] = &p->usual_maximum;
	to[4] = &p->fallback;
	if (node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SCALAR)
	{
		/* a unit alone: "magic: J/kg" */
		if (scalar (node) != NULL)
			g_set_str (&p->unit, scalar (node));
		return TRUE;
	}
	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		return refuse (error, path, line, "%s: a property is written { unit: J/kg, from: 0, to: 1e9, meaning: ... }", key);
	m = yaml_node_get_mapping (node);
	for (i = 0; i < yaml_mapping_get_size (m); i++)
	{
		const gchar *what = yaml_mapping_get_key (m, i);
		const gchar *text = scalar (yaml_mapping_get_value (m, i));

		if (what == NULL || text == NULL)
			return refuse (error, path, line, "%s: %s has no value", key, what != NULL ? what : "something");
		for (k = 0; k < G_N_ELEMENTS (names); k++)
			if (strcmp (what, names[k]) == 0)
				break;
		if (k < G_N_ELEMENTS (names))
			numbers[k] = text;
		else if (strcmp (what, "unit") == 0)
			g_set_str (&p->unit, text);
		else if (strcmp (what, "meaning") == 0)
			g_set_str (&p->meaning, text);
		else if (strcmp (what, "group") == 0)
			g_set_str (&p->group, text);
		else if (strcmp (what, "also") == 0)
			g_set_str (&p->aliases, text);
		else if (strcmp (what, "rule") == 0)
			g_set_str (&p->rule, text + strspn (text, "= "));
		else if (strcmp (what, "always") == 0)
			p->worked_out = g_ascii_strcasecmp (text, "true") == 0 || g_ascii_strcasecmp (text, "yes") == 0 || g_ascii_strcasecmp (text, "on") == 0;
		else if (strcmp (what, "kind") == 0)
		{
			if (strcmp (text, "color") == 0 || strcmp (text, "colour") == 0)
				p->kind = LRG_SUBSTANCE_KIND_COLOR;
			else if (strcmp (text, "text") == 0)
				p->kind = LRG_SUBSTANCE_KIND_TEXT;
			else if (strcmp (text, "number") != 0)
				return refuse (error, path, line, "%s: kind: \"%.40s\" is none; there are number, color and text", key, text);
		}
		else
			return refuse (error, path, line, "%s: \"%.40s\" is not understood here; there are %s", key, what, known);
	}
	for (k = 0; k < G_N_ELEMENTS (names); k++)
		if (numbers[k] != NULL && !lrg_substance_parse_number (numbers[k], p->unit, to[k], &local))
		{
			g_prefix_error (&local, "%s:%u: %s: %s: ", path, line, key, names[k]);
			g_propagate_error (error, local);
			return FALSE;
		}
	/* what is possible is usual when nobody says more */
	if (numbers[2] == NULL)
		p->usual_minimum = p->minimum;
	if (numbers[3] == NULL)
		p->usual_maximum = p->maximum;
	if (isfinite (p->fallback) && (p->fallback < p->minimum || p->fallback > p->maximum))
		return refuse (error, path, line, "%s: otherwise: %s is not between from and to", key, numbers[4]);
	return TRUE;
}

static gboolean
read_name (YamlNode      *node,
           const gchar   *what,
           const gchar   *path,
           guint          line,
           gchar        **out,
           GError       **error)
{
	const gchar *text = scalar (node);

	if (!_lrg_substance_name_is_good (text))
		return refuse (error, path, line, "%s: \"%.80s\" is no name of a material", what, text != NULL ? text : "");
	g_set_str (out, text);
	return TRUE;
}

SubstanceDoc *
_lrg_substance_doc_new_from_data (const gchar  *name,
                                  const gchar  *path,
                                  const gchar  *bytes,
                                  gsize         length,
                                  GError      **error)
{
	g_autofree gchar       *data = NULL;
	g_autoptr(YamlParser)   parser = NULL;
	g_autoptr(SubstanceDoc) self = NULL;
	g_autoptr(GError)       local = NULL;
	const gchar            *where = path != NULL ? path : name;
	YamlNode               *root;
	YamlNode               *sources = NULL;
	YamlMapping            *m;
	gboolean                of_pairs;
	gboolean                of_properties;
	guint                   i;

	if (length > SUBSTANCE_MAX_BYTES)
	{
		refuse (error, where, 0, "%" G_GSIZE_FORMAT " bytes are too many for a material; %u are allowed", length, SUBSTANCE_MAX_BYTES);
		return NULL;
	}
	/* what follows looks for the end of the text, and those of a pack have none */
	data = g_strndup (bytes != NULL ? bytes : "", length);
	if (bytes == NULL || !g_utf8_validate (bytes, (gssize) length, NULL))
	{
		refuse (error, where, 0, "this is no text (UTF-8)");
		return NULL;
	}
	parser = yaml_parser_new ();
	if (!yaml_parser_load_from_data (parser, data, (gssize) length, &local))
	{
		refuse (error, where, 0, "%s; each line is \"name: value\" and begins at its left edge, but for what belongs to the line above", local->message);
		return NULL;
	}
	root = yaml_parser_get_root (parser);
	if (root == NULL || yaml_node_get_node_type (root) != YAML_NODE_MAPPING)
	{
		refuse (error, where, 0, "a material is written in lines like \"density: 7850\"");
		return NULL;
	}
	m = yaml_node_get_mapping (root);
	self = new_doc (name, path);
	self->type = g_strdup (scalar (yaml_mapping_get_member (m, "type")));
	of_pairs = g_strcmp0 (self->type, "material-pairs") == 0;
	of_properties = g_strcmp0 (self->type, "material-properties") == 0;
	if (!of_pairs && !of_properties && g_strcmp0 (self->type, "material") != 0 && g_strcmp0 (self->type, "material-class") != 0)
	{
		refuse (error, where, line_of (data, "type", FALSE), "a material begins with \"type: material\"%s",
		        self->type == NULL ? ", which is missing" : " (others are material-class, material-pairs and material-properties)");
		return NULL;
	}
	if (yaml_mapping_get_size (m) > (of_pairs ? 16u : 1u) * SUBSTANCE_MAX_LINES)
	{
		refuse (error, where, 0, "%u lines are too many", yaml_mapping_get_size (m));
		return NULL;
	}
	for (i = 0; i < yaml_mapping_get_size (m); i++)
	{
		const gchar    *key = yaml_mapping_get_key (m, i);
		YamlNode       *node = yaml_mapping_get_value (m, i);
		const guint     line = of_pairs && i > 1000 ? 0 : line_of (data, key, FALSE);
		SubstanceEntry *entry;

		if (strcmp (key, "type") == 0)
			continue;
		if (strcmp (key, "about") == 0)
		{
			g_set_str (&self->about, scalar (node));
			continue;
		}
		if (of_properties)
		{
			if (!read_property (self, key, node, where, line, error))
				return NULL;
			continue;
		}
		if (of_pairs)
		{
			if (!read_pair (self, key, node, where, line, error))
				return NULL;
			continue;
		}
		if (strcmp (key, "title") == 0)
			g_set_str (&self->title, scalar (node));
		else if (strcmp (key, "based-on") == 0)
		{
			if (!read_name (node, key, where, line, &self->based_on, error))
				return NULL;
		}
		else if (strcmp (key, "class") == 0)
		{
			if (!read_name (node, key, where, line, &self->class_name, error))
				return NULL;
		}
		else if (strcmp (key, "sources") == 0)
			sources = node;
		else if (strcmp (key, "thickness") == 0 && is_of_parts ("layers", yaml_mapping_get_member (m, "layers")) && yaml_mapping_get_member (m, "layers") != NULL)
			continue;               /* of the whole, for its layers: below */
		else if (is_of_parts (key, node) && strcmp (self->type, "material") == 0)
		{
			GString *parts = g_string_new (self->parts);

			keep_lines (parts, data, key);
			g_free (self->parts);
			self->parts = g_string_free (parts, FALSE);
		}
		else
		{
			entry = read_entry (key, node, where, line, error);
			if (entry == NULL)
				return NULL;
			g_ptr_array_add (self->entries, entry);
		}
	}
	if (self->parts != NULL && yaml_mapping_get_member (m, "thickness") != NULL)
	{
		GString *parts = g_string_new (self->parts);

		keep_lines (parts, data, "thickness");
		g_free (self->parts);
		self->parts = g_string_free (parts, FALSE);
	}
	if (sources != NULL && !read_sources (self, sources, where, line_of (data, "sources", FALSE), error))
		return NULL;
	if (!check_fresh (self, where, error))
		return NULL;
	if (!of_pairs && !of_properties && self->based_on == NULL && self->class_name == NULL && self->parts == NULL && strcmp (self->type, "material") == 0)
	{
		refuse (error, where, 0, "what is it like? \"based-on: oak\" or \"class: wood\" is missing");
		return NULL;
	}
	return g_steal_pointer (&self);
}

gchar *
_lrg_substance_read_file (const gchar  *path,
                          gsize        *out_length,
                          GError      **error)
{
	g_autoptr(GFile)            file = g_file_new_for_path (path);
	g_autoptr(GFileInputStream) stream = NULL;
	g_autoptr(GError)           local = NULL;
	g_autofree gchar           *data = NULL;
	gsize                       n = 0;

	/* a pipe or a device of that name would be read for ever */
	if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_IO, "%s: there is no such file", path);
		return NULL;
	}
	data = g_malloc (SUBSTANCE_MAX_BYTES + 2);
	stream = g_file_read (file, NULL, &local);
	if (stream == NULL || !g_input_stream_read_all (G_INPUT_STREAM (stream), data, SUBSTANCE_MAX_BYTES + 1, &n, NULL, &local))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_IO, "%s: %s", path, local->message);
		return NULL;
	}
	if (n > SUBSTANCE_MAX_BYTES)
	{
		refuse (error, path, 0, "more than %u bytes are too many", SUBSTANCE_MAX_BYTES);
		return NULL;
	}
	data[n] = '\0';
	*out_length = n;
	return g_steal_pointer (&data);
}

SubstanceDoc *
_lrg_substance_doc_new_from_file (const gchar  *name,
                                  const gchar  *path,
                                  GError      **error)
{
	gsize             n = 0;
	g_autofree gchar *data = _lrg_substance_read_file (path, &n, error);

	return data != NULL ? _lrg_substance_doc_new_from_data (name, path, data, n, error) : NULL;
}

/* ==========================================================================
 * Writing
 * ========================================================================== */

static gboolean
is_plain (const gchar *text,
          gboolean     inside)
{
	const gchar *c;

	if (!g_ascii_isalnum (*text) && *text != '=')
		return FALSE;
	for (c = text; *c != '\0'; c++)
	{
		if ((guchar) *c < 0x20 || strchr ("\"'\\`|>&!{}[]@?~", *c) != NULL)
			return FALSE;
		if (*c == ',' && inside)
			return FALSE;
		if (*c == ':' && (inside || c[1] == ' ' || c[1] == '\0'))
			return FALSE;
		if (*c == '#' && c > text && c[-1] == ' ')
			return FALSE;
	}
	return c[-1] != ' ';
}

/* @inside: of { } */
void
_lrg_substance_append_text (GString     *out,
                            const gchar *text,
                            gboolean     inside)
{
	const gchar *c;

	if (is_plain (text, inside))
	{
		g_string_append (out, text);
		return;
	}
	g_string_append_c (out, '"');
	for (c = text; *c != '\0'; c++)
	{
		if (*c == '"' || *c == '\\')
			g_string_append_printf (out, "\\%c", *c);
		else if ((guchar) *c < 0x20)
			g_string_append_printf (out, "\\x%02x", (guint) (guchar) *c);
		else
			g_string_append_c (out, *c);
	}
	g_string_append_c (out, '"');
}

static void
append_line (GString     *out,
             const gchar *key,
             const gchar *text)
{
	if (text == NULL)
		return;
	g_string_append_printf (out, "%s: ", key);
	_lrg_substance_append_text (out, text, FALSE);
	g_string_append_c (out, '\n');
}

void
_lrg_substance_append_entry (GString              *out,
                             const SubstanceEntry *entry)
{
	gboolean simple = entry->value == NULL || entry->rule == NULL;
	guint    a;
	guint    i;

	for (a = 0; a < SUBSTANCE_AXES; a++)
		simple = simple && entry->points[a] == NULL;
	g_string_append_printf (out, "%s:", entry->name);
	if (simple)
	{
		g_string_append_c (out, ' ');
		if (entry->rule != NULL)
			g_string_append (out, "= ");
		_lrg_substance_append_text (out, entry->rule != NULL ? entry->rule : entry->value, FALSE);
		g_string_append_c (out, '\n');
		return;
	}
	g_string_append_c (out, '\n');
	if (entry->value != NULL)
	{
		g_string_append (out, "  value: ");
		_lrg_substance_append_text (out, entry->value, FALSE);
		g_string_append_c (out, '\n');
	}
	if (entry->rule != NULL)
	{
		g_string_append (out, "  rule: ");
		_lrg_substance_append_text (out, entry->rule, FALSE);
		g_string_append_c (out, '\n');
	}
	for (a = 0; a < SUBSTANCE_AXES; a++)
	{
		if (entry->points[a] == NULL)
			continue;
		g_string_append_printf (out, "  %s: { ", axis_names[a]);
		for (i = 0; entry->points[a][i] != NULL; i += 2)
		{
			if (i > 0)
				g_string_append (out, ", ");
			_lrg_substance_append_text (out, entry->points[a][i], TRUE);
			g_string_append (out, ": ");
			_lrg_substance_append_text (out, entry->points[a][i + 1], TRUE);
		}
		g_string_append (out, " }\n");
	}
}

gchar *
_lrg_substance_doc_to_data (const SubstanceDoc *self)
{
	GString  *out = g_string_new (NULL);
	gboolean  begun = FALSE;
	guint     i;
	guint     k;

	append_line (out, "type", self->type);
	append_line (out, "title", self->title);
	append_line (out, "class", self->class_name);
	append_line (out, "based-on", self->based_on);
	append_line (out, "about", self->about);
	if (self->parts != NULL)
		g_string_append (out, self->parts);
	for (i = 0; i < self->entries->len; i++)
		_lrg_substance_append_entry (out, g_ptr_array_index (self->entries, i));
	/* each source once, with all it gives */
	for (i = 0; i < self->entries->len; i++)
	{
		const SubstanceEntry *entry = g_ptr_array_index (self->entries, i);
		gboolean              first = TRUE;

		if (entry->source == NULL)
			continue;
		for (k = 0; k < i; k++)
			if (g_strcmp0 (((SubstanceEntry *) g_ptr_array_index (self->entries, k))->source, entry->source) == 0)
				break;
		if (k < i)
			continue;
		if (!begun)
			g_string_append (out, "sources:\n");
		begun = TRUE;
		g_string_append (out, "  ");
		_lrg_substance_append_text (out, entry->source, FALSE);
		g_string_append (out, ": ");
		for (k = i; k < self->entries->len; k++)
		{
			const SubstanceEntry *other = g_ptr_array_index (self->entries, k);

			if (g_strcmp0 (other->source, entry->source) != 0)
				continue;
			g_string_append_printf (out, "%s%s", first ? "" : ", ", other->name);
			first = FALSE;
		}
		g_string_append_c (out, '\n');
	}
	return g_string_free (out, FALSE);
}
