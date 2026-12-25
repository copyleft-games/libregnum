/* lrg-condition-settings.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-condition-private.h"
#include "lrg-condition-settings.h"
#include "lrg-substance-parts.h"

struct _LrgConditionSettings
{
	GObject             parent_instance;
	guint               parts;       /* LrgConditionPart: those that are on; all of them for a set of one's own */
	GPtrArray          *kinds;       /* gchar, in the order of the alphabet */
	LrgConditionNumbers numbers;
	/* which channels and layers of the kinds asked last are on */
	guint64             stamp;
	guint8              channels[LRG_CONDITION_MAX_CHANNELS];
	guint8              layers[LRG_CONDITION_MAX_CHANNELS];
};

G_DEFINE_FINAL_TYPE (LrgConditionSettings, lrg_condition_settings, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_KINDS,
	PROP_NUMBERS
};

/* Each number once: its property, its key in files, its bounds and its real value. */
static const struct
{
	const gchar *name;
	const gchar *blurb;
	gsize        offset;
	gdouble      least;
	gdouble      most;
	gdouble      usual;
} table[] = {
#define NUMBER(name, field, least, most, usual, blurb) { name, blurb, G_STRUCT_OFFSET (LrgConditionNumbers, field), least, most, usual }
	NUMBER ("drying-speed", drying_speed, 0.0, 1e6, 1.0, "Times as fast as in life"),
	NUMBER ("soaking-speed", soaking_speed, 0.0, 1e3, 1.0, "Times as fast as in life"),
	NUMBER ("wicking-speed", wicking_speed, 0.0, 1e3, 1.0, "Times as fast as in life"),
	NUMBER ("running-speed", running_speed, 0.0, 1e3, 1.0, "Times as fast as in life"),
	NUMBER ("fastest-run", fastest_run, 0.01, 10.0, 0.5, "Speed no film of water is faster than (m/s)"),
	NUMBER ("drip-time", drip_time, 0.01, 1e4, 1.5, "Until most of what hangs at an edge has fallen (s)"),
	NUMBER ("washing-speed", washing_speed, 0.0, 1e6, 1.0, "How much rain washes off, times life"),
	NUMBER ("warming-speed", warming_speed, 0.0, 1e6, 1.0, "Times as fast as in life"),
	NUMBER ("rust-speed", rust_speed, 0.0, 1e6, 1.0, "Times as fast as in life"),
	NUMBER ("rust-creep", rust_creep, 0.0, 1e4, 12.0, "How far rust goes under paint in a year, by what bare metal there loses in its first; 4 with a primer of zinc"),
	NUMBER ("rust-streaks", rust_streaks, 0.0, 1.0, 0.3, "Share of new rust that rain takes along"),
	NUMBER ("streak-length", streak_length, 0.001, 100.0, 0.35, "Way down on which two thirds of that stay (m)"),
	NUMBER ("pixel", pixel, 1e-6, 1.0, 1e-3, "Angle that nobody sees two things in (rad)"),
	NUMBER ("spots-by-pixel", spots_by_pixel, 0.01, 16.0, 2.0, "How finely it is worked out near players"),
	NUMBER ("finest", finest, 1.0, 65536.0, 65536.0, "Most spots of a thing near players"),
	NUMBER ("finest-kept", finest_kept, 1.0, 65536.0, 8192.0, "Most spots that are remembered of a thing"),
	NUMBER ("most-steps", most_steps, 1.0, 4096.0, 64.0, "Small steps in one go"),
	NUMBER ("settle-time", settle_time, 0.0, 1e4, 2.0, "After the last thing that happened, until it is remembered (s)"),
	NUMBER ("quiet-time", quiet_time, 0.0, 1e6, 15.0, "After that it is worked out less often (s)"),
	NUMBER ("near-step", near_step, 0.001, 1e3, 0.1, "Between two steps of what is near (s)"),
	NUMBER ("quiet-step", quiet_step, 0.001, 1e4, 0.5, "Between two steps when it is quiet (s)"),
	NUMBER ("far-step", far_step, 0.001, 1e5, 1.0, "Between two steps of what is far or alike all over (s)"),
	NUMBER ("fade-time", fade_time, 0.001, 100.0, 0.5, "For detail to come or go (s)"),
	NUMBER ("budget-bytes", budget_bytes, 0.0, 1e12, 4194304.0, "Memory for what is remembered"),
	NUMBER ("budget-spots", budget_spots, 1.0, 1e9, 16384.0, "Spots worked out in an update"),
	NUMBER ("budget-waking", budget_waking, 1.0, 1e9, 8192.0, "Spots of things met again in an update"),
	NUMBER ("awake-share", awake_share, 0.01, 1e6, 8.0, "Memory of what is near, by budget-bytes")
#undef NUMBER
};

static GParamSpec *properties[PROP_NUMBERS + G_N_ELEMENTS (table)];

static gdouble *
number_at (LrgConditionNumbers *numbers,
           guint                i)
{
	return (gdouble *) (gpointer) ((guint8 *) numbers + table[i].offset);
}

const LrgConditionNumbers *
_lrg_condition_numbers (LrgConditionSettings *self)
{
	static gsize               ready = 0;
	static LrgConditionNumbers usual;

	if (self != NULL)
		return &self->numbers;
	if (g_once_init_enter (&ready))
	{
		guint i;

		for (i = 0; i < G_N_ELEMENTS (table); i++)
			*number_at (&usual, i) = table[i].usual;
		g_once_init_leave (&ready, 1);
	}
	return &usual;
}

/* ==========================================================================
 * Kinds
 * ========================================================================== */

static gint
by_name (gconstpointer a,
         gconstpointer b)
{
	return strcmp (*(const gchar *const *) a, *(const gchar *const *) b);
}

static gboolean
has_name (LrgConditionSettings *self,
          const gchar          *name)
{
	guint i;

	for (i = 0; i < self->kinds->len; i++)
		if (strcmp (self->kinds->pdata[i], name) == 0)
			return TRUE;
	return FALSE;
}

static gchar *
kinds_text (LrgConditionSettings *self)
{
	GString *text = g_string_new (NULL);
	guint    i;

	for (i = 0; i < self->kinds->len; i++)
		g_string_append_printf (text, "%s%s", i > 0 ? ", " : "", (const gchar *) self->kinds->pdata[i]);
	return g_string_free (text, FALSE);
}

static void
set_kinds_text (LrgConditionSettings *self,
                const gchar          *text)
{
	g_auto(GStrv) names = g_strsplit_set (text != NULL ? text : "", ", \t\n", -1);
	guint         i;

	g_ptr_array_set_size (self->kinds, 0);
	for (i = 0; names[i] != NULL; i++)
		if (*names[i] != '\0' && strcmp (names[i], "none") != 0 && !has_name (self, names[i]))
			g_ptr_array_add (self->kinds, g_strdup (names[i]));
	g_ptr_array_sort (self->kinds, by_name);
	self->stamp = 0;
}

/* "all, -mud" is all but mud. */
static void
drop_name (LrgConditionSettings *self,
           const gchar          *name)
{
	guint i;

	for (i = self->kinds->len; i > 0; i--)
		if (strcmp (self->kinds->pdata[i - 1], name) == 0)
			g_ptr_array_remove_index (self->kinds, i - 1);
}

void
lrg_condition_settings_set_kind (LrgConditionSettings *self,
                                 const gchar          *name,
                                 gboolean              on)
{
	g_autofree gchar *not_it = NULL;

	g_return_if_fail (LRG_IS_CONDITION_SETTINGS (self));
	g_return_if_fail (name != NULL && *name != '\0' && *name != '-');

	not_it = g_strconcat ("-", name, NULL);
	drop_name (self, name);
	drop_name (self, not_it);
	if (on)
		g_ptr_array_add (self->kinds, g_strdup (name));
	else if (has_name (self, "all"))
		g_ptr_array_add (self->kinds, g_steal_pointer (&not_it));
	g_ptr_array_sort (self->kinds, by_name);
	self->stamp = 0;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_KINDS]);
}

gboolean
lrg_condition_settings_has_kind (LrgConditionSettings *self,
                                 const gchar          *name)
{
	g_autofree gchar *not_it = NULL;

	g_return_val_if_fail (LRG_IS_CONDITION_SETTINGS (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);

	/* what lies on a thing is the same water */
	if (strcmp (name, LRG_CONDITION_FILM) == 0)
		name = LRG_CONDITION_WATER;
	/* and what rust leaves below is rust */
	if (strcmp (name, "rust-stain") == 0)
		name = LRG_CONDITION_RUST;
	not_it = g_strconcat ("-", name, NULL);
	return !has_name (self, not_it) && (has_name (self, "all") || has_name (self, name));
}

/* Which parts have to do with a channel: any one of them is enough. */
static guint
parts_of_channel (const LrgConditionChannel *def)
{
	static const struct
	{
		const gchar *name;
		guint        parts;
	} known[] = {
		{ LRG_CONDITION_TEMPERATURE, LRG_CONDITION_PART_HEAT }, { LRG_CONDITION_CHAR, LRG_CONDITION_PART_HEAT },
		{ LRG_CONDITION_WEAR, LRG_CONDITION_PART_DECAY }, { LRG_CONDITION_ROT, LRG_CONDITION_PART_DECAY },
		{ LRG_CONDITION_DENT, LRG_CONDITION_PART_BREAKING }, { LRG_CONDITION_CRACK, LRG_CONDITION_PART_BREAKING }
	};
	guint i;

	if (def->law == LRG_CONDITION_LAW_SOAK || def->law == LRG_CONDITION_LAW_FILM)
		return LRG_CONDITION_PART_SOAKING;
	if (def->law == LRG_CONDITION_LAW_CORRODE)
		return LRG_CONDITION_PART_DECAY;
	for (i = 0; i < G_N_ELEMENTS (known); i++)
		if (strcmp (known[i].name, def->name) == 0)
			return known[i].parts;
	/* a game's own comes with whatever is on */
	return LRG_CONDITION_PART_ALL;
}

static guint
parts_of_layer (const LrgConditionLayerKind *def)
{
	if (strcmp (def->name, "rust-stain") == 0)
		return LRG_CONDITION_PART_DECAY;
	/* paint keeps rust off, also where nothing gets wet */
	return LRG_CONDITION_PART_SOAKING | (def->seal > 0.0 ? LRG_CONDITION_PART_DECAY : 0);
}

LrgConditionSettings *
_lrg_condition_settings_for (LrgConditionSettings *self,
                             GObject              *thing)
{
	static const struct
	{
		const gchar *name;
		guint        part;
	} parts[] = {
		{ "soaking", LRG_CONDITION_PART_SOAKING }, { "decay", LRG_CONDITION_PART_DECAY },
		{ "heat", LRG_CONDITION_PART_HEAT }, { "breaking", LRG_CONDITION_PART_BREAKING }
	};
	LrgConditionSettings *mine;
	guint                 on = 0;
	guint                 i;

	for (i = 0; i < G_N_ELEMENTS (parts); i++)
		if (lrg_substance_part_is_on (thing, parts[i].name))
			on |= parts[i].part;
	if (on == 0 || (self != NULL && self->kinds->len == 0))
		return NULL;
	mine = self != NULL ? lrg_condition_settings_copy (self) : lrg_condition_settings_new ();
	mine->parts = on;
	if ((on & LRG_CONDITION_PART_SOAKING) != 0)
	{
		const gdouble fast = CLAMP (lrg_substance_part_get_factor (thing, "soaking"), 0.0, 1e6);

		/* the time goes so much faster for water: S t^1/2 */
		mine->numbers.drying_speed *= fast;
		mine->numbers.wicking_speed *= fast;
		mine->numbers.soaking_speed *= sqrt (fast);
	}
	if ((on & LRG_CONDITION_PART_DECAY) != 0)
		mine->numbers.rust_speed *= CLAMP (lrg_substance_part_get_factor (thing, "decay"), 0.0, 1e6);
	if ((on & LRG_CONDITION_PART_HEAT) != 0)
		mine->numbers.warming_speed *= CLAMP (lrg_substance_part_get_factor (thing, "heat"), 0.0, 1e6);
	return mine;
}

gboolean
_lrg_condition_settings_equal (LrgConditionSettings *a,
                               LrgConditionSettings *b)
{
	guint i;

	if (a == b)
		return TRUE;
	if (a == NULL || b == NULL || a->parts != b->parts || a->kinds->len != b->kinds->len
	    || memcmp (&a->numbers, &b->numbers, sizeof a->numbers) != 0)
		return FALSE;
	for (i = 0; i < a->kinds->len; i++)
		if (strcmp (a->kinds->pdata[i], b->kinds->pdata[i]) != 0)
			return FALSE;
	return TRUE;
}

static void
look_up (LrgConditionSettings *self,
         LrgConditionKinds    *kinds)
{
	const guint64 stamp = _lrg_condition_kinds_stamp (kinds);
	guint         i;

	if (self->stamp == stamp)
		return;
	self->stamp = stamp;
	for (i = 0; i < _lrg_condition_kinds_n_channels (kinds); i++)
		self->channels[i] = (guint8) ((parts_of_channel (lrg_condition_kinds_get_channel (kinds, i)) & self->parts) != 0
		                              && lrg_condition_settings_has_kind (self, lrg_condition_kinds_get_channel (kinds, i)->name));
	for (i = 0; i < _lrg_condition_kinds_n_layers (kinds); i++)
		self->layers[i] = (guint8) ((parts_of_layer (lrg_condition_kinds_get_layer (kinds, i)) & self->parts) != 0
		                            && lrg_condition_settings_has_kind (self, lrg_condition_kinds_get_layer (kinds, i)->name));
}

gboolean
_lrg_condition_settings_channel (LrgConditionSettings *self,
                                 LrgConditionKinds    *kinds,
                                 guint                 channel)
{
	if (self == NULL)
		return TRUE;
	look_up (self, kinds);
	return self->channels[channel] != 0;
}

gboolean
_lrg_condition_settings_layer (LrgConditionSettings *self,
                               LrgConditionKinds    *kinds,
                               guint                 layer)
{
	if (self == NULL)
		return TRUE;
	look_up (self, kinds);
	return self->layers[layer] != 0;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_condition_settings_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgConditionSettings *self = LRG_CONDITION_SETTINGS (object);

	if (prop_id == PROP_KINDS)
		g_value_take_string (value, kinds_text (self));
	else if (prop_id >= PROP_NUMBERS && prop_id < G_N_ELEMENTS (properties))
		g_value_set_double (value, *number_at (&self->numbers, prop_id - PROP_NUMBERS));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_condition_settings_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgConditionSettings *self = LRG_CONDITION_SETTINGS (object);

	if (prop_id == PROP_KINDS)
	{
		set_kinds_text (self, g_value_get_string (value));
	}
	else if (prop_id >= PROP_NUMBERS && prop_id < G_N_ELEMENTS (properties))
	{
		*number_at (&self->numbers, prop_id - PROP_NUMBERS) = g_value_get_double (value);
	}
	else
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_condition_settings_finalize (GObject *object)
{
	g_ptr_array_unref (LRG_CONDITION_SETTINGS (object)->kinds);
	G_OBJECT_CLASS (lrg_condition_settings_parent_class)->finalize (object);
}

static void
lrg_condition_settings_class_init (LrgConditionSettingsClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	guint             i;

	object_class->finalize = lrg_condition_settings_finalize;
	object_class->get_property = lrg_condition_settings_get_property;
	object_class->set_property = lrg_condition_settings_set_property;

	/**
	 * LrgConditionSettings:kinds:
	 *
	 * Which of the kinds that the parts switch on are remembered: names of channels,
	 * liquids and layers with commas between; "all, -mud" for all but one; "none".
	 *
	 * Since: 0.37
	 */
	properties[PROP_KINDS] = g_param_spec_string ("kinds", NULL, "Which kinds are remembered", "all", flags);
	for (i = 0; i < G_N_ELEMENTS (table); i++)
		properties[PROP_NUMBERS + i] = g_param_spec_double (table[i].name, NULL, table[i].blurb, table[i].least, table[i].most, table[i].usual, flags);
	g_object_class_install_properties (object_class, G_N_ELEMENTS (properties), properties);
}

static void
lrg_condition_settings_init (LrgConditionSettings *self)
{
	self->kinds = g_ptr_array_new_with_free_func (g_free);
	g_ptr_array_add (self->kinds, g_strdup ("all"));
	self->parts = LRG_CONDITION_PART_ALL;
	self->numbers = *_lrg_condition_numbers (NULL);
}

LrgConditionSettings *
lrg_condition_settings_new (void)
{
	return g_object_new (LRG_TYPE_CONDITION_SETTINGS, NULL);
}

static void
take_over (LrgConditionSettings *self,
           LrgConditionSettings *from)
{
	guint i;

	self->parts = from->parts;
	self->numbers = from->numbers;
	g_ptr_array_set_size (self->kinds, 0);
	for (i = 0; i < from->kinds->len; i++)
		g_ptr_array_add (self->kinds, g_strdup (from->kinds->pdata[i]));
	self->stamp = 0;
}

LrgConditionSettings *
lrg_condition_settings_copy (LrgConditionSettings *self)
{
	LrgConditionSettings *copy;

	g_return_val_if_fail (LRG_IS_CONDITION_SETTINGS (self), NULL);

	copy = lrg_condition_settings_new ();
	take_over (copy, self);
	return copy;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static gboolean
apply_node (LrgConditionSettings  *self,
            YamlNode              *node,
            GError               **error)
{
	g_autoptr(LrgConditionSettings) next = lrg_condition_settings_copy (self);
	g_autoptr(GList)                members = NULL;
	YamlMapping                    *map;
	GList                          *l;

	if (node == NULL || yaml_node_get_node_type (node) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		g_set_error_literal (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID, "condition: names and values are needed");
		return FALSE;
	}
	map = yaml_node_get_mapping (node);
	members = yaml_mapping_get_members (map);
	for (l = members; l != NULL; l = l->next)
	{
		const gchar *name = l->data;
		YamlNode    *value = yaml_mapping_get_member (map, name);
		const gchar *text = yaml_node_get_node_type (value) == YAML_NODE_SCALAR ? yaml_node_get_scalar (value) : NULL;
		guint        i;

		if (strcmp (name, "kinds") == 0 && text != NULL)
		{
			set_kinds_text (next, text);
			continue;
		}
		if (strcmp (name, "kinds") == 0 && yaml_node_get_node_type (value) == YAML_NODE_SEQUENCE)
		{
			YamlSequence       *list = yaml_node_get_sequence (value);
			g_autoptr(GString)  all = g_string_new (NULL);

			for (i = 0; i < yaml_sequence_get_length (list); i++)
			{
				YamlNode *one = yaml_sequence_get_element (list, i);

				if (yaml_node_get_node_type (one) == YAML_NODE_SCALAR)
					g_string_append_printf (all, "%s ", yaml_node_get_scalar (one));
			}
			set_kinds_text (next, all->str);
			continue;
		}
		for (i = 0; i < G_N_ELEMENTS (table); i++)
			if (strcmp (name, table[i].name) == 0)
				break;
		if (i == G_N_ELEMENTS (table))
		{
			g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID, "condition: \"%s\" is no setting, or not of this kind", name);
			return FALSE;
		}
		{
			gchar        *end = NULL;
			const gdouble v = text != NULL ? g_ascii_strtod (text, &end) : NAN;

			if (text == NULL || end == text || *end != '\0' || !(v >= table[i].least && v <= table[i].most))
			{
				g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID, "condition: %s must be a number from %g to %g",
				             name, table[i].least, table[i].most);
				return FALSE;
			}
			*number_at (&next->numbers, i) = v;
		}
	}
	take_over (self, next);
	return TRUE;
}

gboolean
lrg_condition_settings_apply_data (LrgConditionSettings  *self,
                                   const gchar           *data,
                                   gssize                 length,
                                   GError               **error)
{
	g_autoptr(YamlParser) parser = NULL;
	YamlNode             *root;

	g_return_val_if_fail (LRG_IS_CONDITION_SETTINGS (self), FALSE);
	g_return_val_if_fail (data != NULL, FALSE);

	parser = yaml_parser_new ();
	if (!yaml_parser_load_from_data (parser, data, length, error))
		return FALSE;
	root = yaml_parser_get_root (parser);
	return apply_node (self, root, error);
}

LrgConditionSettings *
_lrg_condition_settings_new_from_project (const gchar  *text,
                                          GError      **error)
{
	g_autoptr(LrgConditionSettings) self = lrg_condition_settings_new ();
	g_autoptr(YamlParser)           parser = yaml_parser_new ();
	YamlNode                       *root;

	if (!yaml_parser_load_from_data (parser, text, -1, error))
		return NULL;
	root = yaml_parser_get_root (parser);
	if (root != NULL && yaml_node_get_node_type (root) == YAML_NODE_MAPPING
	    && !apply_node (self, yaml_mapping_get_member (yaml_node_get_mapping (root), "condition"), error))
		return NULL;
	return g_steal_pointer (&self);
}

LrgConditionSettings *
lrg_condition_settings_new_for_project (const gchar  *directory,
                                        GError      **error)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;

	g_return_val_if_fail (directory != NULL, NULL);

	path = g_build_filename (directory, "project.ryaml", NULL);
	if (!g_file_test (path, G_FILE_TEST_EXISTS))
		return lrg_condition_settings_new ();
	if (!g_file_get_contents (path, &text, NULL, error))
		return NULL;
	return _lrg_condition_settings_new_from_project (text, error);
}

gchar *
lrg_condition_settings_to_data (LrgConditionSettings *self)
{
	GString          *text;
	g_autofree gchar *names = NULL;
	guint             i;

	g_return_val_if_fail (LRG_IS_CONDITION_SETTINGS (self), NULL);

	text = g_string_new (NULL);
	names = kinds_text (self);
	g_string_append_printf (text, "kinds: [%s]\n", names);
	for (i = 0; i < G_N_ELEMENTS (table); i++)
		if (*number_at (&self->numbers, i) != table[i].usual)
		{
			gchar number[G_ASCII_DTOSTR_BUF_SIZE];

			g_string_append_printf (text, "%s: %s\n", table[i].name, g_ascii_dtostr (number, sizeof number, *number_at (&self->numbers, i)));
		}
	return g_string_free (text, FALSE);
}
