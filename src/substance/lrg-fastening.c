/* lrg-fastening.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFastening, and its files.  The laws are in lrg-fastening-laws.c.
 */

#include "config.h"

#include <math.h>

#include <yaml-glib.h>

#include "../voxel/lrg-voxel-yaml-private.h"
#include "lrg-fastening-private.h"
#include "lrg-make-private.h"

typedef struct
{
	LrgFasteningLawFunc law;
	gpointer            user_data;
	GDestroyNotify      destroy;
} Law;

typedef struct
{
	gchar   *name;
	gdouble  value;
} Number;

struct _LrgFastening
{
	GObject   parent_instance;

	gchar    *law;
	GArray   *numbers;              /* Number */
	gchar    *stuff_name;
	LrgStuff *stuff;
	guint     revision;
};

G_DEFINE_FINAL_TYPE (LrgFastening, lrg_fastening, G_TYPE_OBJECT)
G_DEFINE_BOXED_TYPE (LrgFasteningHold, lrg_fastening_hold, lrg_fastening_hold_copy, lrg_fastening_hold_free)
G_DEFINE_QUARK (lrg-fastening-error-quark, lrg_fastening_error)

LrgFasteningHold *
lrg_fastening_hold_new (void)
{
	LrgFasteningHold *self = g_new0 (LrgFasteningHold, 1);

	self->power = 2.0;
	self->pull_way = "pulled off";
	self->shear_way = "sheared off";
	return self;
}

LrgFasteningHold *
lrg_fastening_hold_copy (const LrgFasteningHold *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_fastening_hold_free (LrgFasteningHold *self)
{
	g_free (self);
}

void
lrg_fastening_hold_set_ways (LrgFasteningHold *self,
                             const gchar      *pull,
                             const gchar      *shear)
{
	g_return_if_fail (self != NULL && pull != NULL && shear != NULL);
	self->pull_way = g_intern_string (pull);
	self->shear_way = g_intern_string (shear);
}

/* ==== laws ==== */

static void
law_free (gpointer data)
{
	Law *law = data;

	if (law->destroy != NULL)
		law->destroy (law->user_data);
	g_free (law);
}

static GHashTable *
get_laws (void)
{
	static GHashTable *laws = NULL;

	if (laws == NULL)
	{
		laws = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, law_free);
		_lrg_fastening_register_built_in ();
	}
	return laws;
}

void
lrg_fastening_register_law (const gchar         *name,
                            LrgFasteningLawFunc  law,
                            gpointer             user_data,
                            GDestroyNotify       destroy)
{
	Law *entry;

	g_return_if_fail (name != NULL && *name != '\0' && law != NULL);
	entry = g_new (Law, 1);
	entry->law = law;
	entry->user_data = user_data;
	entry->destroy = destroy;
	g_hash_table_replace (get_laws (), g_strdup (name), entry);
}

static gint
by_name (gconstpointer a,
         gconstpointer b)
{
	return g_strcmp0 (*(const gchar *const *) a, *(const gchar *const *) b);
}

gchar **
lrg_fastening_list_laws (void)
{
	GPtrArray     *names = g_ptr_array_new ();
	GHashTableIter iter;
	gpointer       key;

	g_hash_table_iter_init (&iter, get_laws ());
	while (g_hash_table_iter_next (&iter, &key, NULL))
		g_ptr_array_add (names, g_strdup (key));
	g_ptr_array_sort (names, by_name);
	g_ptr_array_add (names, NULL);
	return (gchar **) g_ptr_array_free (names, FALSE);
}

/* ==== the object ==== */

static void
number_clear (gpointer data)
{
	g_free (((Number *) data)->name);
}

static void
lrg_fastening_finalize (GObject *object)
{
	LrgFastening *self = LRG_FASTENING (object);

	g_free (self->law);
	g_free (self->stuff_name);
	lrg_stuff_free (self->stuff);
	g_array_unref (self->numbers);
	G_OBJECT_CLASS (lrg_fastening_parent_class)->finalize (object);
}

static void
lrg_fastening_class_init (LrgFasteningClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_fastening_finalize;
}

static void
lrg_fastening_init (LrgFastening *self)
{
	self->numbers = g_array_new (FALSE, FALSE, sizeof (Number));
	g_array_set_clear_func (self->numbers, number_clear);
	self->stuff = lrg_stuff_new ();
}

LrgFastening *
lrg_fastening_new (const gchar *law)
{
	LrgFastening *self = g_object_new (LRG_TYPE_FASTENING, NULL);

	self->law = g_strdup (law != NULL ? law : "nail");
	lrg_stuff_free (self->stuff);
	self->stuff = _lrg_fastening_find_usual (self->law);
	return self;
}

LrgFastening *
_lrg_fastening_copy (LrgFastening *self)
{
	LrgFastening *copy = g_object_new (LRG_TYPE_FASTENING, NULL);
	guint         i;

	copy->law = g_strdup (self->law);
	copy->stuff_name = g_strdup (self->stuff_name);
	lrg_stuff_free (copy->stuff);
	copy->stuff = lrg_stuff_copy (self->stuff);
	for (i = 0; i < self->numbers->len; i++)
		lrg_fastening_set_number (copy, g_array_index (self->numbers, Number, i).name, g_array_index (self->numbers, Number, i).value);
	return copy;
}

const gchar *
lrg_fastening_get_law (LrgFastening *self)
{
	g_return_val_if_fail (LRG_IS_FASTENING (self), NULL);
	return self->law;
}

void
lrg_fastening_set_number (LrgFastening *self,
                          const gchar  *name,
                          gdouble       value)
{
	Number number;
	guint  i;

	g_return_if_fail (LRG_IS_FASTENING (self) && name != NULL);
	self->revision++;
	for (i = 0; i < self->numbers->len; i++)
		if (g_str_equal (g_array_index (self->numbers, Number, i).name, name))
		{
			if (isfinite (value))
				g_array_index (self->numbers, Number, i).value = value;
			else
				g_array_remove_index (self->numbers, i);
			return;
		}
	if (!isfinite (value))
		return;
	number.name = g_strdup (name);
	number.value = value;
	g_array_append_val (self->numbers, number);
}

gdouble
lrg_fastening_get_number (LrgFastening *self,
                          const gchar  *name,
                          gdouble       otherwise)
{
	guint i;

	g_return_val_if_fail (LRG_IS_FASTENING (self) && name != NULL, otherwise);
	for (i = 0; i < self->numbers->len; i++)
		if (g_str_equal (g_array_index (self->numbers, Number, i).name, name))
			return g_array_index (self->numbers, Number, i).value;
	return otherwise;
}

void
lrg_fastening_set_stuff (LrgFastening   *self,
                         const gchar    *name,
                         const LrgStuff *stuff)
{
	g_return_if_fail (LRG_IS_FASTENING (self));
	self->revision++;
	g_free (self->stuff_name);
	self->stuff_name = g_strdup (stuff != NULL ? name : NULL);
	if (stuff != self->stuff)
	{
		lrg_stuff_free (self->stuff);
		self->stuff = stuff != NULL ? lrg_stuff_copy (stuff) : _lrg_fastening_find_usual (self->law);
	}
}

const LrgStuff *
lrg_fastening_get_stuff (LrgFastening *self)
{
	g_return_val_if_fail (LRG_IS_FASTENING (self), NULL);
	return self->stuff;
}

guint
lrg_fastening_get_revision (LrgFastening *self)
{
	g_return_val_if_fail (LRG_IS_FASTENING (self), 0);
	return self->revision;
}

LrgFasteningHold *
lrg_fastening_get_hold (LrgFastening           *self,
                        const LrgFasteningCase *what)
{
	LrgFasteningCase  sane;
	LrgFasteningHold *hold;
	const Law        *law;
	gdouble           quality;

	g_return_val_if_fail (LRG_IS_FASTENING (self) && what != NULL && what->near != NULL && what->far != NULL, lrg_fastening_hold_new ());
	sane = *what;
	sane.fastening = self;
	if (sane.own == NULL)
		sane.own = self->stuff;
	sane.near_thickness = make_within (what->near_thickness, 0.0, 1e3);
	sane.far_thickness = make_within (what->far_thickness, 0.0, 1e3);
	sane.near_angle = isfinite (what->near_angle) ? what->near_angle : 0.0;
	sane.far_angle = isfinite (what->far_angle) ? what->far_angle : 0.0;
	sane.axis_angle = isfinite (what->axis_angle) ? what->axis_angle : 0.5 * G_PI;
	sane.line_angle = isfinite (what->line_angle) ? what->line_angle : 0.0;
	sane.area = make_within (what->area, 0.0, 1e6);
	sane.length = make_within (what->length, 0.0, 1e4);
	sane.pressure = make_within (what->pressure, 0.0, 1e12);
	law = g_hash_table_lookup (get_laws (), self->law);
	hold = law != NULL ? law->law (&sane, law->user_data) : NULL;
	if (hold == NULL)
		hold = lrg_fastening_hold_new ();
	/* what a game has turned down or up: how far it bends, how soon it is loose */
	hold->pull_slip *= make_within (lrg_fastening_get_number (self, "gives", 1.0), 0.0, 100.0);
	hold->shear_slip *= make_within (lrg_fastening_get_number (self, "gives", 1.0), 0.0, 100.0);
	hold->loosens *= make_within (lrg_fastening_get_number (self, "works-loose", 1.0), 0.0, 100.0);
	hold->play = make_within (hold->play, 0.0, 1.0);
	hold->shrinks = make_within (hold->shrinks, 0.0, 1.0);
	quality = make_within (lrg_fastening_get_number (self, "quality", 1.0), 0.0, 10.0);
	hold->pull = make_within (hold->pull * quality, 0.0, 1e12);
	hold->shear = make_within (hold->shear * quality, 0.0, 1e12);
	/* never softer than what goes a decimetre before it holds */
	hold->pull_stiffness = MAX (make_within (hold->pull_stiffness, 1e-3, 1e13), 10.0 * hold->pull);
	hold->shear_stiffness = MAX (make_within (hold->shear_stiffness, 1e-3, 1e13), 10.0 * hold->shear);
	hold->pull_slip = make_within (hold->pull_slip, 0.0, 10.0);
	hold->shear_slip = make_within (hold->shear_slip, 0.0, 10.0);
	hold->power = make_within (hold->power, 1.0, 10.0);
	hold->decade = make_within (hold->decade, 0.0, 0.5);
	hold->loosens = make_within (hold->loosens, 0.0, 1.0);
	hold->reach = make_within (hold->reach, 0.0, 10.0);
	if (hold->pull_way == NULL)
		hold->pull_way = "pulled off";
	if (hold->shear_way == NULL)
		hold->shear_way = "sheared off";
	return hold;
}

/* ==== files ==== */

LrgFastening *
lrg_fastening_new_from_data (const gchar       *text,
                             gssize             length,
                             LrgStuffFindFunc   find,
                             gpointer           user_data,
                             GError           **error)
{
	g_autoptr(YamlParser)   parser = yaml_parser_new ();
	g_autoptr(LrgFastening) self = NULL;
	YamlMapping            *root;
	const gchar            *law;
	guint                   i;

	g_return_val_if_fail (text != NULL, NULL);
	root = lrg_voxel_yaml_load_root (parser, text, length, "a fastening", error);
	if (root == NULL)
		return NULL;
	law = lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "law"));
	if (law == NULL || !g_hash_table_contains (get_laws (), law))
	{
		g_set_error (error, LRG_FASTENING_ERROR, LRG_FASTENING_ERROR_UNKNOWN, "there is no law \"%s\" for a fastening", law != NULL ? law : "");
		return NULL;
	}
	self = lrg_fastening_new (law);
	for (i = 0; i < yaml_mapping_get_size (root); i++)
	{
		const gchar *key = yaml_mapping_get_key (root, i);
		YamlNode    *value = yaml_mapping_get_value (root, i);
		const gchar *word = lrg_voxel_yaml_scalar (value);
		gdouble      number;

		if (g_str_equal (key, "law") || g_str_equal (key, "name"))
			continue;
		if (g_str_equal (key, "type"))
		{
			if (g_strcmp0 (word, "fastening") != 0)
			{
				g_set_error (error, LRG_FASTENING_ERROR, LRG_FASTENING_ERROR_INVALID, "this is no fastening but \"%s\"", word != NULL ? word : "?");
				return NULL;
			}
		}
		else if (g_str_equal (key, "of"))
		{
			g_autoptr(LrgStuff) stuff = word == NULL ? NULL : find != NULL ? find (word, user_data) : lrg_stuff_find (word);

			if (stuff == NULL)
			{
				g_set_error (error, LRG_FASTENING_ERROR, LRG_FASTENING_ERROR_UNKNOWN, "nobody knows the material \"%s\"", word != NULL ? word : "?");
				return NULL;
			}
			lrg_fastening_set_stuff (self, word, stuff);
		}
		else if (!lrg_voxel_yaml_double (value, key, -1e15, 1e15, &number, error))
			return NULL;
		else
			lrg_fastening_set_number (self, key, number);
	}
	return g_steal_pointer (&self);
}

LrgFastening *
lrg_fastening_new_from_file (const gchar       *path,
                             LrgStuffFindFunc   find,
                             gpointer           user_data,
                             GError           **error)
{
	g_autofree gchar *text = NULL;
	gsize             length;
	LrgFastening     *self;

	g_return_val_if_fail (path != NULL, NULL);
	if (!g_file_get_contents (path, &text, &length, error))
		return NULL;
	self = lrg_fastening_new_from_data (text, (gssize) length, find, user_data, error);
	if (self == NULL)
		g_prefix_error (error, "%s: ", path);
	return self;
}

gchar *
lrg_fastening_to_data (LrgFastening *self)
{
	GString *text;
	guint    i;

	g_return_val_if_fail (LRG_IS_FASTENING (self), NULL);
	text = g_string_new ("type: fastening\n");
	g_string_append_printf (text, "law: %s\n", self->law);
	if (self->stuff_name != NULL)
		g_string_append_printf (text, "of: %s\n", self->stuff_name);
	for (i = 0; i < self->numbers->len; i++)
	{
		const Number *number = &g_array_index (self->numbers, Number, i);
		gchar         value[G_ASCII_DTOSTR_BUF_SIZE];

		g_string_append_printf (text, "%s: %s\n", number->name, g_ascii_formatd (value, sizeof value, "%.12g", number->value));
	}
	return g_string_free (text, FALSE);
}
