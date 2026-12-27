/* lrg-species.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One table has the numbers: files, the inspector and the documentation's check go by it.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "../core/lrg-data-folders-private.h"
#include "lrg-species-private.h"

typedef struct
{
	const gchar *name;
	gdouble      usual;
	gdouble      least;
	gdouble      most;
	const gchar *unit;
	const gchar *words;
} Number;

static const Number table[N_SPECIES_NUMBERS] =
{
	[SPECIES_MASS] = { "mass", 60.0, 0.001, 1000000.0, "kg", "of a grown one" },
	[SPECIES_HEIGHT] = { "height", 1.2, 0.01, 50.0, "m", "of its eyes over the ground" },
	[SPECIES_LENGTH] = { "length", 1.6, 0.01, 100.0, "m", "from nose to tail: how large it is to see, and how near others come" },
	[SPECIES_NORMAL] = { "normal", 38.5, 0.0, 50.0, "degC", "how warm it is inside when it is well" },
	[SPECIES_COAT] = { "coat", 20.0, 0.0, 500.0, "mm", "how thick its fur, feathers or clothes are" },
	[SPECIES_CONDUCTIVITY] = { "coat-conductivity", 0.05, 0.01, 10.0, "W/(m K)", "of the dry coat" },
	[SPECIES_BURNS] = { "burns", 1.2, 0.1, 20.0, "", "what it burns at rest, by that of a mammal of its mass" },
	[SPECIES_SHIVERS] = { "shivers", 5.0, 1.0, 50.0, "", "the most it burns against the cold, by the same measure" },
	[SPECIES_PANTS] = { "pants", 2.5, 0.0, 50.0, "", "the most water it evaporates against the heat, by what it burns at rest" },
	[SPECIES_WALK] = { "walk", 1.2, 0.0, 100.0, "m/s", "how fast it goes when nothing is the matter" },
	[SPECIES_TROT] = { "trot", 4.0, 0.0, 100.0, "m/s", "how fast it goes when it wants to be somewhere" },
	[SPECIES_RUN] = { "run", 13.0, 0.0, 100.0, "m/s", "how fast it goes for its life" },
	[SPECIES_ENDURANCE] = { "endurance", 90.0, 1.0, 86400.0, "s", "how long it can run" },
	[SPECIES_SIGHT] = { "sight", 400.0, 0.0, 10000.0, "m", "how far away it sees a deer that moves, by day and in the open" },
	[SPECIES_FIELD] = { "field", 300.0, 1.0, 360.0, "deg", "how much around it it sees" },
	[SPECIES_NIGHT] = { "night-sight", 0.4, 0.0, 1.0, "", "how much of that is left on a moonless night" },
	[SPECIES_HEARING] = { "hearing", 5.0, -30.0, 120.0, "dB", "the faintest sound it hears; 0 for a young person, below for better ears" },
	[SPECIES_NOSE] = { "nose", 0.0001, 0.0, 1000000000.0, "1/m3", "the faintest scent it notices, 0 for none; 1e-4 is a deer some 500 m upwind, 3e-6 a hound" },
	[SPECIES_LOUD] = { "loud", 30.0, -30.0, 140.0, "dB", "how loud its steps are 1 m away when it walks" },
	[SPECIES_SCENT] = { "scent", 1.0, 0.0, 1000.0, "", "how much it smells, by a deer" },
	[SPECIES_HUNGRY] = { "hungry-after", 8.0, 0.01, 1000000.0, "h", "how long after a full meal it wants to eat again" },
	[SPECIES_STARVES] = { "starves-after", 500.0, 0.01, 1000000.0, "h", "how long it lives without food" },
	[SPECIES_EATS] = { "meal", 0.75, 0.001, 48.0, "h", "how long it eats until it is full" },
	[SPECIES_THIRSTY] = { "thirsty-after", 14.0, 0.01, 1000000.0, "h", "how long after it drank it wants to drink again" },
	[SPECIES_PARCHES] = { "dies-of-thirst-after", 120.0, 0.01, 1000000.0, "h", "how long it lives without water" },
	[SPECIES_DRINKS] = { "drink", 0.05, 0.001, 48.0, "h", "how long it drinks until it has enough" },
	[SPECIES_SLEEPS] = { "sleep", 5.0, 0.0, 24.0, "h", "how long it sleeps in a day" },
	[SPECIES_BED] = { "bedtime", 11.0, 0.0, 24.0, "h", "the hour at which it likes best to be asleep half through" },
	[SPECIES_SHY] = { "shy", 0.7, 0.0, 1.0, "", "how much it cares for its safety: 0 for a bull, 1 for a hare" },
	[SPECIES_COMPANY] = { "company", 0.6, 0.0, 1.0, "", "how much it wants to be with its like" },
	[SPECIES_SPACING] = { "spacing", 3.0, 0.0, 1000.0, "m", "how far it keeps from the next of its herd" },
	[SPECIES_GROUP] = { "group", 8.0, 1.0, 10000.0, "", "how many go together" },
	[SPECIES_ADULT] = { "adult-after", 1.5, 0.0, 1000.0, "years", "when it is grown" },
	[SPECIES_LIVES] = { "lives", 12.0, 0.001, 10000.0, "years", "how old it gets if nothing happens to it" },
	[SPECIES_YOUNG] = { "young", 1.4, 0.0, 1000000.0, "", "how many young a grown female has in a year" },
	[SPECIES_BIRTH] = { "birth", 0.42, 0.0, 1.0, "", "when in the year they are born: 0 is the new year, 0.42 the first of June" },
	[SPECIES_RATION] = { "ration", 4.0, 0.0, 100000.0, "kg", "what it eats in a day, as it finds it" },
	[SPECIES_BITE] = { "bite", 0.0, 0.0, 1000000.0, "J", "how hard it bites, 0 for never" },
	[SPECIES_REMEMBERS] = { "remembers", 30.0, 0.0, 36500.0, "days", "until half of what it remembers is gone" },
};

static const gchar *const texts[] = { "mind", "anatomy", "call" };

struct _LrgSpecies
{
	GObject     parent_instance;

	gchar      *name;
	gdouble     numbers[N_SPECIES_NUMBERS];
	gchar     **food;
	GHashTable *fears;                       /* text to gdouble, both owned */
	gchar      *texts[G_N_ELEMENTS (texts)];
};

G_DEFINE_FINAL_TYPE (LrgSpecies, lrg_species, G_TYPE_OBJECT)

/* Goes up with every change of a diet or a fear, of any species: who keeps what follows
 * from them looks at it. */
static gint revision = 0;

guint
_lrg_species_get_revision (void)
{
	return (guint) g_atomic_int_get (&revision);
}
G_DEFINE_QUARK (lrg-species-error-quark, lrg_species_error)

GType
lrg_species_error_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SPECIES_ERROR_FILE, "LRG_SPECIES_ERROR_FILE", "file" },
			{ LRG_SPECIES_ERROR_NAME, "LRG_SPECIES_ERROR_NAME", "name" },
			{ LRG_SPECIES_ERROR_VALUE, "LRG_SPECIES_ERROR_VALUE", "value" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static (g_intern_static_string ("LrgSpeciesError"), values));
	}
	return type;
}

/* ==========================================================================
 * Numbers
 * ========================================================================== */

static gint
find_number (const gchar *name)
{
	gint i;

	for (i = 0; i < N_SPECIES_NUMBERS; i++)
		if (strcmp (table[i].name, name) == 0)
			return i;
	return -1;
}

const gchar * const *
lrg_species_list_numbers (void)
{
	static const gchar *names[N_SPECIES_NUMBERS + 1];
	static gsize        ready = 0;

	if (g_once_init_enter (&ready))
	{
		guint i;

		for (i = 0; i < N_SPECIES_NUMBERS; i++)
			names[i] = table[i].name;
		g_once_init_leave (&ready, 1);
	}
	return names;
}

gboolean
lrg_species_describe_number (const gchar  *name,
                             const gchar **out_unit,
                             const gchar **out_words,
                             gdouble      *out_least,
                             gdouble      *out_most)
{
	gint i;

	g_return_val_if_fail (name != NULL, FALSE);

	i = find_number (name);
	if (i < 0)
		return FALSE;
	if (out_unit != NULL)
		*out_unit = table[i].unit;
	if (out_words != NULL)
		*out_words = table[i].words;
	if (out_least != NULL)
		*out_least = table[i].least;
	if (out_most != NULL)
		*out_most = table[i].most;
	return TRUE;
}

gdouble
lrg_species_get_number (LrgSpecies  *self,
                        const gchar *name)
{
	gint i;

	g_return_val_if_fail (LRG_IS_SPECIES (self), NAN);
	g_return_val_if_fail (name != NULL, NAN);

	i = find_number (name);
	return i >= 0 ? self->numbers[i] : NAN;
}

gboolean
lrg_species_set_number (LrgSpecies   *self,
                        const gchar  *name,
                        gdouble       value,
                        GError      **error)
{
	gint i;

	g_return_val_if_fail (LRG_IS_SPECIES (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	i = find_number (name);
	if (i < 0)
	{
		g_set_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_NAME, "a creature has no \"%s\"", name);
		return FALSE;
	}
	if (!(value >= table[i].least && value <= table[i].most))
	{
		g_set_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_VALUE, "\"%s\" is %g to %g, not %g", name, table[i].least, table[i].most, value);
		return FALSE;
	}
	self->numbers[i] = value;
	return TRUE;
}

const gdouble *
_lrg_species_get_numbers (LrgSpecies *self)
{
	return self->numbers;
}

void
_lrg_species_get_warm_body (LrgSpecies  *self,
                            LrgWarmBody *out)
{
	out->mass = self->numbers[SPECIES_MASS];
	out->normal = self->numbers[SPECIES_NORMAL] + 273.15;
	out->burns = self->numbers[SPECIES_BURNS];
	out->shivers = self->numbers[SPECIES_SHIVERS];
	out->coat = self->numbers[SPECIES_COAT] * 1e-3;
	out->conductivity = self->numbers[SPECIES_CONDUCTIVITY];
	out->pants = self->numbers[SPECIES_PANTS];
}

/* ==========================================================================
 * Food, fears and files
 * ========================================================================== */

const gchar *
lrg_species_get_name (LrgSpecies *self)
{
	g_return_val_if_fail (LRG_IS_SPECIES (self), NULL);
	return self->name;
}

void
lrg_species_set_food (LrgSpecies          *self,
                      const gchar * const *food)
{
	gchar **had;

	g_return_if_fail (LRG_IS_SPECIES (self));

	had = self->food;
	self->food = food != NULL ? g_strdupv ((gchar **) food) : g_new0 (gchar *, 1);
	g_strfreev (had);
	g_atomic_int_inc (&revision);
}

const gchar * const *
lrg_species_get_food (LrgSpecies *self)
{
	g_return_val_if_fail (LRG_IS_SPECIES (self), NULL);
	return (const gchar * const *) self->food;
}

gboolean
lrg_species_eats (LrgSpecies  *self,
                  const gchar *what)
{
	g_return_val_if_fail (LRG_IS_SPECIES (self), FALSE);
	g_return_val_if_fail (what != NULL, FALSE);
	return g_strv_contains ((const gchar * const *) self->food, what);
}

void
lrg_species_set_fear (LrgSpecies  *self,
                      const gchar *what,
                      gdouble      fear)
{
	g_return_if_fail (LRG_IS_SPECIES (self));
	g_return_if_fail (what != NULL);
	g_return_if_fail (fear >= 0.0 && fear <= 1.0);

	g_hash_table_replace (self->fears, g_strdup (what), g_memdup2 (&fear, sizeof fear));
	g_atomic_int_inc (&revision);
}

gdouble
lrg_species_get_fear (LrgSpecies  *self,
                      const gchar *what)
{
	const gdouble *fear;

	g_return_val_if_fail (LRG_IS_SPECIES (self), -1.0);
	g_return_val_if_fail (what != NULL, -1.0);

	fear = g_hash_table_lookup (self->fears, what);
	return fear != NULL ? *fear : -1.0;
}

static gint
compare_texts (gconstpointer a,
               gconstpointer b)
{
	return strcmp (*(const gchar *const *) a, *(const gchar *const *) b);
}

gchar **
lrg_species_list_fears (LrgSpecies *self)
{
	GPtrArray     *out;
	GHashTableIter iter;
	gpointer       key;

	g_return_val_if_fail (LRG_IS_SPECIES (self), NULL);

	out = g_ptr_array_new ();
	g_hash_table_iter_init (&iter, self->fears);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		g_ptr_array_add (out, g_strdup (key));
	g_ptr_array_sort (out, compare_texts);
	g_ptr_array_add (out, NULL);
	return (gchar **) g_ptr_array_free (out, FALSE);
}

static gint
find_text (const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (texts); i++)
		if (strcmp (texts[i], name) == 0)
			return (gint) i;
	return -1;
}

gboolean
lrg_species_set_text (LrgSpecies   *self,
                      const gchar  *name,
                      const gchar  *text,
                      GError      **error)
{
	gint i;

	g_return_val_if_fail (LRG_IS_SPECIES (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	i = find_text (name);
	if (i < 0)
	{
		g_set_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_NAME, "a creature has no \"%s\"", name);
		return FALSE;
	}
	(void) g_set_str (&self->texts[i], text);
	return TRUE;
}

const gchar *
lrg_species_get_text (LrgSpecies  *self,
                      const gchar *name)
{
	gint i;

	g_return_val_if_fail (LRG_IS_SPECIES (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);

	i = find_text (name);
	return i >= 0 ? self->texts[i] : NULL;
}

static gboolean
read_number (YamlNode *node,
             gdouble  *out)
{
	const gchar *text = node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SCALAR ? yaml_node_get_scalar (node) : NULL;
	gchar       *end = NULL;

	if (text == NULL)
		return FALSE;
	*out = g_ascii_strtod (text, &end);
	return end != text && *end == '\0';
}

static gboolean
read_food (LrgSpecies *self,
           YamlNode   *node)
{
	g_autoptr(GPtrArray) food = g_ptr_array_new ();
	YamlSequence        *list;
	guint                i;

	if (yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE)
		return FALSE;
	list = yaml_node_get_sequence (node);
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		YamlNode *one = yaml_sequence_get_element (list, i);

		if (one == NULL || yaml_node_get_node_type (one) != YAML_NODE_SCALAR || yaml_node_get_scalar (one) == NULL)
			return FALSE;
		g_ptr_array_add (food, (gpointer) yaml_node_get_scalar (one));
	}
	g_ptr_array_add (food, NULL);
	lrg_species_set_food (self, (const gchar * const *) food->pdata);
	return TRUE;
}

static gboolean
read_fears (LrgSpecies *self,
            YamlNode   *node)
{
	g_autoptr(GList) names = NULL;
	YamlMapping     *map;
	GList           *l;

	if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		return FALSE;
	map = yaml_node_get_mapping (node);
	names = yaml_mapping_get_members (map);
	for (l = names; l != NULL; l = l->next)
	{
		gdouble fear = 0.0;

		if (!read_number (yaml_mapping_get_member (map, l->data), &fear) || !(fear >= 0.0 && fear <= 1.0))
			return FALSE;
		lrg_species_set_fear (self, l->data, fear);
	}
	return TRUE;
}

LrgSpecies *
lrg_species_new_from_data (const gchar  *data,
                           GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(LrgSpecies) self = NULL;
	g_autoptr(GError)     local = NULL;
	g_autoptr(GList)      keys = NULL;
	YamlNode             *root;
	YamlNode             *node;
	YamlMapping          *top;
	const gchar          *name;
	GList                *l;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!yaml_parser_load_from_data (parser, data, -1, &local))
	{
		g_set_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_FILE, "%s", local->message);
		return NULL;
	}
	root = yaml_parser_get_root (parser);
	top = root != NULL && yaml_node_get_node_type (root) == YAML_NODE_MAPPING ? yaml_node_get_mapping (root) : NULL;
	node = top != NULL ? yaml_mapping_get_member (top, "type") : NULL;
	if (node == NULL || g_strcmp0 (yaml_node_get_scalar (node), "creature") != 0)
	{
		g_set_error_literal (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_FILE, "This is no creature: it has no \"type: creature\"");
		return NULL;
	}
	node = yaml_mapping_get_member (top, "name");
	name = node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SCALAR ? yaml_node_get_scalar (node) : NULL;
	if (name == NULL || *name == '\0')
	{
		g_set_error_literal (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_FILE, "This creature has no name");
		return NULL;
	}
	self = lrg_species_new (name);
	keys = yaml_mapping_get_members (top);
	for (l = keys; l != NULL; l = l->next)
	{
		const gchar *key = l->data;
		gboolean     good;

		if (strcmp (key, "type") == 0 || strcmp (key, "name") == 0)
			continue;
		node = yaml_mapping_get_member (top, key);
		if (strcmp (key, "food") == 0)
			good = read_food (self, node);
		else if (strcmp (key, "fears") == 0)
			good = read_fears (self, node);
		else if (find_text (key) >= 0)
		{
			good = yaml_node_get_node_type (node) == YAML_NODE_SCALAR;
			if (good)
				(void) lrg_species_set_text (self, key, yaml_node_get_scalar (node), NULL);
		}
		else
		{
			gdouble value = NAN;

			if (find_number (key) >= 0 && !read_number (node, &value))
				value = NAN;
			if (!lrg_species_set_number (self, key, value, error))
				return NULL;
			good = TRUE;
		}
		if (!good)
		{
			g_set_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_VALUE, "\"%s\" is no %s", key,
			             strcmp (key, "food") == 0 ? "list of names" : strcmp (key, "fears") == 0 ? "list of names with 0 to 1" : "text");
			return NULL;
		}
	}
	return g_steal_pointer (&self);
}

LrgSpecies *
lrg_species_new_from_file (const gchar  *path,
                           GError      **error)
{
	g_autofree gchar *data = NULL;
	g_autoptr(GError) local = NULL;
	LrgSpecies       *self;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, NULL, &local))
	{
		g_set_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_FILE, "%s", local->message);
		return NULL;
	}
	self = lrg_species_new_from_data (data, &local);
	if (self == NULL)
		g_propagate_prefixed_error (error, g_steal_pointer (&local), "%s: ", path);
	return self;
}

LrgSpecies *
lrg_species_new_named (const gchar  *name,
                       GError      **error)
{
	g_autoptr(GPtrArray) folders = NULL;
	g_autofree gchar    *file = NULL;
	guint                i;

	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	/* a name, not a way out of the folder */
	if (name[0] != '\0' && name[0] != '.' && strpbrk (name, "/\\:") == NULL)
	{
		folders = _lrg_data_folders ("LRG_CREATURE_PATH", "creatures");
		file = g_strconcat (name, ".creature.yaml", NULL);
		for (i = 0; i < folders->len; i++)
		{
			g_autofree gchar *path = g_build_filename ((const gchar *) g_ptr_array_index (folders, i), file, NULL);

			if (g_file_test (path, G_FILE_TEST_IS_REGULAR))
				return lrg_species_new_from_file (path, error);
		}
	}
	g_set_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_FILE, "there is no species called \"%s\"", name);
	return NULL;
}

/* A text as YAML and JSON both read it. */
static void
write_text (GString     *out,
            const gchar *text)
{
	const gchar *c;

	g_string_append_c (out, '"');
	for (c = text; *c != '\0'; c++)
		if (*c == '"' || *c == '\\')
			g_string_append_printf (out, "\\%c", *c);
		else if ((guchar) *c < 0x20 || *c == 0x7f)
			g_string_append_printf (out, "\\x%02x", (guint) (guchar) *c);
		else
			g_string_append_c (out, *c);
	g_string_append_c (out, '"');
}

gchar *
lrg_species_to_data (LrgSpecies *self)
{
	GString     *out;
	g_auto(GStrv) fears = NULL;
	gchar        number[G_ASCII_DTOSTR_BUF_SIZE];
	guint        i;

	g_return_val_if_fail (LRG_IS_SPECIES (self), NULL);

	out = g_string_new ("type: creature\nname: ");
	write_text (out, self->name);
	g_string_append_c (out, '\n');
	for (i = 0; i < N_SPECIES_NUMBERS; i++)
		if (self->numbers[i] != table[i].usual)
		{
			/* 3.1 as 3.1 where that is the same number */
			(void) g_ascii_formatd (number, sizeof number, "%.15g", self->numbers[i]);
			if (g_ascii_strtod (number, NULL) != self->numbers[i])
				(void) g_ascii_dtostr (number, sizeof number, self->numbers[i]);
			g_string_append_printf (out, "%s: %s\n", table[i].name, number);
		}
	for (i = 0; i < G_N_ELEMENTS (texts); i++)
		if (self->texts[i] != NULL)
		{
			g_string_append_printf (out, "%s: ", texts[i]);
			write_text (out, self->texts[i]);
			g_string_append_c (out, '\n');
		}
	if (self->food[0] != NULL)
	{
		g_string_append (out, "food:\n");
		for (i = 0; self->food[i] != NULL; i++)
		{
			g_string_append (out, "  - ");
			write_text (out, self->food[i]);
			g_string_append_c (out, '\n');
		}
	}
	fears = lrg_species_list_fears (self);
	if (fears[0] != NULL)
	{
		g_string_append (out, "fears:\n");
		for (i = 0; fears[i] != NULL; i++)
		{
			g_string_append (out, "  ");
			write_text (out, fears[i]);
			g_string_append_printf (out, ": %s\n", g_ascii_formatd (number, sizeof number, "%.15g", lrg_species_get_fear (self, fears[i])));
		}
	}
	return g_string_free (out, FALSE);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_species_finalize (GObject *object)
{
	LrgSpecies *self = LRG_SPECIES (object);
	guint       i;

	g_free (self->name);
	g_strfreev (self->food);
	g_hash_table_unref (self->fears);
	for (i = 0; i < G_N_ELEMENTS (texts); i++)
		g_free (self->texts[i]);
	G_OBJECT_CLASS (lrg_species_parent_class)->finalize (object);
}

static void
lrg_species_class_init (LrgSpeciesClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_species_finalize;
}

static void
lrg_species_init (LrgSpecies *self)
{
	guint i;

	for (i = 0; i < N_SPECIES_NUMBERS; i++)
		self->numbers[i] = table[i].usual;
	self->food = g_new0 (gchar *, 1);
	self->fears = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
}

LrgSpecies *
lrg_species_new (const gchar *name)
{
	LrgSpecies *self;

	g_return_val_if_fail (name != NULL && *name != '\0', NULL);

	self = g_object_new (LRG_TYPE_SPECIES, NULL);
	self->name = g_strdup (name);
	return self;
}
