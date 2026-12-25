/* lrg-ageing-settings.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Numbers by name with a parent.  What counts is worked out once after a change into a
 * row of numbers that all things with the same settings read.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "../lrg-log.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-ageing-settings-component.h"
#include "lrg-ageing-settings-private.h"

static const struct
{
	const gchar *name;
	const gchar *unit;
	gdouble      fallback;
	const gchar *meaning;
} table[SET_N] = {
	{ "corrosion", "1", 0.0, "metals rust in the air and under water" },
	{ "pitting", "1", 0.0, "stainless steel and aluminium get pits from salt" },
	{ "rot", "1", 0.0, "wood and cloth rot where it is damp and warm" },
	{ "sun", "1", 0.0, "sunlight makes plastic and rubber brittle" },
	{ "warmth", "1", 0.0, "warmth and air make them brittle" },
	{ "fading", "1", 0.0, "sunlight bleaches colours" },
	{ "chalking", "1", 0.0, "sunlight takes the face off paint and bare wood" },
	{ "rain", "1", 0.0, "rain dissolves marble and takes off grease" },
	{ "frost", "1", 0.0, "frost flakes stone and concrete that is full of water" },
	{ "carbonation", "1", 0.0, "air takes from concrete what keeps steel in it from rusting" },
	{ "salting", "1", 0.0, "salt goes into concrete and lets that steel rust" },
	{ "rubbing", "1", 0.0, "what rubs on a thing wears it (lrg_ageing_rub()); the speed is how much it takes" },
	{ "coats", "1", 0.0, "paint, zinc and grease keep off what is under them; not a speed: on or off" },
	{ "creep", "1", 0.0, "rust goes under paint from a scratch" },
	{ "galvanic", "1", 0.0, "the baser of two metals in one water is eaten for both; the speed is how much more" },
	{ "heat", "1", 0.0, "heat goes through things; without it nothing of what follows happens" },
	{ "melting", "1", 0.0, "things melt and run off; not a speed: on or off" },
	{ "charring", "1", 0.0, "heat takes wood, plastic and paper apart into char, ash and gas" },
	{ "burning", "1", 0.0, "that gas burns; not a speed: on or off" },
	{ "glowing", "1", 0.0, "char glows away in the air" },
	{ "heat-cracks", "1", 0.0, "glass and stone crack by uneven warmth; not a speed: on or off" },
	{ "scale", "1", 0.0, "heat grows oxide on bare metal, and its colours" },
	{ "heat-to-fire", "1", 0.0, "lrg_heating_join_fire(): a fire heats things, and burning things light it; on or off" },
	{ "heat-to-air", "1", 0.0, "lrg_heating_join_air(): the air of a room gets heat, smoke and gas and gives oxygen; on or off" },
	{ "heat-to-liquid", "1", 0.0, "lrg_heating_pour(): what melts becomes a liquid that runs; on or off" },
	{ "to-condition", "1", 0.0, "an LrgCondition is told what became of its thing; on or off" },
	{ "water-warm", "1/K", 0.0231, "rust under water by each degree: doubles in 30 (Uhlig)" },
	{ "water-splash", "1", 4.2, "so much more rust where it is wet and dry by turns" },
	{ "water-flow", "(s/m)^1/2", 0.7, "more rust in moving water, by the root of its speed" },
	{ "pit-slowing", "1", 1.0 / 3.0, "pits grow with time to that power (Aziz and Godard)" },
	{ "rot-least", "1", 0.2, "no rot in wood with less water" },
	{ "rot-full", "1", 0.3, "full speed from this much on" },
	{ "rot-warm", "K", 30.0, "degrees C at which it is fastest" },
	{ "rot-strength", "1", 5.1, "strength falls with the exponential of that times the mass lost (Winandy)" },
	{ "frost-full", "1", 0.75, "how full of water stone must be for frost to break it (Fagerlund)" },
	{ "frost-salt", "1", 4.0, "so much worse with a lot of salt" },
	{ "salt-limit", "1", 0.05, "% of chloride by concrete at which steel in it rusts" },
	{ "salt-face", "1", 0.8, "% of chloride at a face in the spray" },
	{ "crack-first", "um", 7.53, "loss of a bar at which concrete cracks (Alonso and others 1998)" },
	{ "crack-cover", "um", 9.32, "and more by cover over diameter" },
	{ "crack-opens", "1", 10.0, "how much wider the crack gets by what the bar loses (DuraCrete 2000)" },
	{ "coat-spread", "1", 0.22, "how unevenly coats are put on: deviation by thickness" },
	{ "coat-pinholes", "1", 0.0001, "share of a new coat that is holes" },
	{ "galvanic-low", "V", 0.03, "two metals so close do not mind each other" },
	{ "galvanic-full", "V", 0.2, "apart by so much they do entirely" },
	{ "galvanic-spared", "1", 0.95, "share of its rust the nobler one is spared" },
	{ "oxygen-heat", "J/kg", 13100000.0, "heat of flames for a kg of oxygen (Huggett)" },
	{ "fire-point", "kg/(m2 s)", 0.0025, "gas that a flame needs to begin" },
	{ "fire-end", "kg/(m2 s)", 0.0015, "and to stay" },
	{ "flame-air", "1", 0.62, "share of the oxygen of fresh air that flames need: 13 %" },
	{ "flame-shine", "1", 0.045, "share of the heat of flames that shines back at what burns" },
	{ "flame-most", "W/m2", 30000.0, "and at most" },
	{ "glow-rate", "kg/(m2 s)", 1390000.0, "how fast char takes oxygen, before Arrhenius' exponential" },
	{ "glow-energy", "K", 15000.0, "and the energy in that, by the gas constant" },
	{ "melt-film", "m", 4e-05, "melt that stays on a face" },
	{ "fire-transfer", "W/(m2 K)", 25.0, "between a thing and the gas of a fire (EN 1991-1-2)" },
	{ "flame-hot", "K", 1100.0, "flames of a thing that light a fire system" }
};

struct _LrgAgeingSettings
{
	GObject            parent_instance;

	LrgAgeingSettings *parent;
	GHashTable        *own;             /* name: gdouble */
	gdouble            values[SET_N];
	gboolean           ages;            /* whether any law is on */
	guint              stamp;           /* that @values are for */
};

G_DEFINE_FINAL_TYPE (LrgAgeingSettings, lrg_ageing_settings, G_TYPE_OBJECT)

/* 0 is what nothing has seen yet */
static guint stamp = 1;

guint
_lrg_ageing_settings_get_stamp (void)
{
	return g_atomic_int_get (&stamp);
}

static void
changed (void)
{
	if ((guint) g_atomic_int_add (&stamp, 1) == G_MAXUINT)
		g_atomic_int_set (&stamp, 1);
}

static gint
find (const gchar *name)
{
	guint i;

	for (i = 0; i < SET_N; i++)
		if (strcmp (table[i].name, name) == 0)
			return (gint) i;
	return -1;
}

static void
lrg_ageing_settings_finalize (GObject *object)
{
	LrgAgeingSettings *self = LRG_AGEING_SETTINGS (object);

	g_clear_object (&self->parent);
	g_hash_table_unref (self->own);
	G_OBJECT_CLASS (lrg_ageing_settings_parent_class)->finalize (object);
}

static void
lrg_ageing_settings_class_init (LrgAgeingSettingsClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_ageing_settings_finalize;
}

static void
lrg_ageing_settings_init (LrgAgeingSettings *self)
{
	self->own = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
}

LrgAgeingSettings *
lrg_ageing_settings_get_default (void)
{
	static LrgAgeingSettings *settings = NULL;

	if (g_once_init_enter_pointer (&settings))
		g_once_init_leave_pointer (&settings, g_object_new (LRG_TYPE_AGEING_SETTINGS, NULL));
	return settings;
}

LrgAgeingSettings *
lrg_ageing_settings_new (LrgAgeingSettings *parent)
{
	LrgAgeingSettings *self;

	g_return_val_if_fail (parent == NULL || LRG_IS_AGEING_SETTINGS (parent), NULL);
	self = g_object_new (LRG_TYPE_AGEING_SETTINGS, NULL);
	self->parent = g_object_ref (parent != NULL ? parent : lrg_ageing_settings_get_default ());
	return self;
}

void
lrg_ageing_settings_set (LrgAgeingSettings *self,
                         const gchar       *name,
                         gdouble            value)
{
	gdouble *has;

	g_return_if_fail (LRG_IS_AGEING_SETTINGS (self));
	g_return_if_fail (name != NULL && *name != '\0');
	if (isnan (value))
		return;
	value = CLAMP (value, 0.0, 1e12);
	has = g_hash_table_lookup (self->own, name);
	if (has != NULL && *has == value)
		return;
	g_hash_table_insert (self->own, g_strdup (name), g_memdup2 (&value, sizeof value));
	changed ();
}

void
lrg_ageing_settings_unset (LrgAgeingSettings *self,
                           const gchar       *name)
{
	g_return_if_fail (LRG_IS_AGEING_SETTINGS (self));
	g_return_if_fail (name != NULL);
	if (g_hash_table_remove (self->own, name))
		changed ();
}

gboolean
lrg_ageing_settings_is_set (LrgAgeingSettings *self,
                            const gchar       *name)
{
	g_return_val_if_fail (LRG_IS_AGEING_SETTINGS (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);
	return g_hash_table_contains (self->own, name);
}

gdouble
lrg_ageing_settings_get (LrgAgeingSettings *self,
                         const gchar       *name)
{
	gint known;

	g_return_val_if_fail (LRG_IS_AGEING_SETTINGS (self), 0.0);
	g_return_val_if_fail (name != NULL, 0.0);
	for (; self != NULL; self = self->parent)
	{
		const gdouble *has = g_hash_table_lookup (self->own, name);

		if (has != NULL)
			return *has;
	}
	known = find (name);
	return known >= 0 ? table[known].fallback : 0.0;
}

/* a law of a game's own that is switched on */
static gboolean
has_others (LrgAgeingSettings *self)
{
	for (; self != NULL; self = self->parent)
	{
		GHashTableIter iter;
		gpointer       key, value;

		g_hash_table_iter_init (&iter, self->own);
		while (g_hash_table_iter_next (&iter, &key, &value))
			if (find (key) < 0 && *(gdouble *) value > 0.0)
				return TRUE;
	}
	return FALSE;
}

const gdouble *
_lrg_ageing_settings_get_values (LrgAgeingSettings *self)
{
	const guint now = _lrg_ageing_settings_get_stamp ();
	gboolean    ages;
	guint       i;

	/* things may be looked at by several threads as long as none sets anything */
	if ((guint) g_atomic_int_get (&self->stamp) == now)
		return self->values;
	for (i = 0; i < SET_N; i++)
		self->values[i] = lrg_ageing_settings_get (self, table[i].name);
	ages = has_others (self);
	for (i = 0; i <= SET_RUBBING; i++)
		ages = ages || self->values[i] > 0.0;
	self->ages = ages;
	g_atomic_int_set (&self->stamp, now);
	return self->values;
}

gboolean
_lrg_ageing_settings_ages (LrgAgeingSettings *self)
{
	(void) _lrg_ageing_settings_get_values (self);
	return self->ages;
}

void
lrg_ageing_settings_set_all (LrgAgeingSettings *self,
                             gdouble            speed)
{
	guint i;

	g_return_if_fail (LRG_IS_AGEING_SETTINGS (self));
	for (i = 0; i < SET_N_PARTS; i++)
		lrg_ageing_settings_set (self, table[i].name, speed);
}

/* the names of the table from @from on */
static const gchar * const *
names_of (const gchar **names,
          guint         from,
          guint         to)
{
	guint i;

	for (i = from; i < to; i++)
		names[i - from] = table[i].name;
	return names;
}

const gchar * const *
lrg_ageing_settings_list_parts (void)
{
	static const gchar *names[SET_N_PARTS + 1];

	return names_of (names, 0, SET_N_PARTS);
}

const gchar * const *
lrg_ageing_settings_list_numbers (void)
{
	static const gchar *names[SET_N - SET_N_PARTS + 1];

	return names_of (names, SET_N_PARTS, SET_N);
}

const gchar *
lrg_ageing_settings_describe (const gchar  *name,
                              const gchar **out_unit,
                              gdouble      *out_default)
{
	gint known;

	g_return_val_if_fail (name != NULL, NULL);
	known = find (name);
	if (known < 0)
		return NULL;
	if (out_unit != NULL)
		*out_unit = table[known].unit;
	if (out_default != NULL)
		*out_default = table[known].fallback;
	return table[known].meaning;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static gboolean
number_of (const gchar *text,
           gdouble     *out)
{
	static const gchar * const on[] = { "on", "true", "yes", NULL };
	static const gchar * const off[] = { "off", "false", "no", NULL };
	g_autofree gchar          *plain = g_ascii_strdown (text, -1);
	gchar                     *end;

	if (g_strv_contains (on, plain) || g_strv_contains (off, plain))
	{
		*out = g_strv_contains (on, plain) ? 1.0 : 0.0;
		return TRUE;
	}
	*out = g_ascii_strtod (plain, &end);
	return end != plain && *end == '\0' && isfinite (*out) && *out >= 0.0;
}

gboolean
lrg_ageing_settings_load_data (LrgAgeingSettings  *self,
                               const gchar        *data,
                               GError            **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(GHashTable) read = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	YamlNode             *root;
	YamlMapping          *map;
	GHashTableIter        iter;
	gpointer              key, value;
	guint                 i;

	g_return_val_if_fail (LRG_IS_AGEING_SETTINGS (self), FALSE);
	g_return_val_if_fail (data != NULL, FALSE);
	if (!yaml_parser_load_from_data (parser, data, -1, error))
		return FALSE;
	root = yaml_parser_get_root (parser);
	if (root == NULL || yaml_node_get_node_type (root) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type (root) != YAML_NODE_MAPPING)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "ageing: names with numbers are expected");
		return FALSE;
	}
	map = yaml_node_get_mapping (root);
	if (yaml_mapping_has_member (map, "ageing"))
	{
		root = yaml_mapping_get_member (map, "ageing");
		if (yaml_node_get_node_type (root) == YAML_NODE_NULL)
			return TRUE;
		if (yaml_node_get_node_type (root) != YAML_NODE_MAPPING)
		{
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "ageing: names with numbers are expected");
			return FALSE;
		}
		map = yaml_node_get_mapping (root);
	}
	else if (yaml_mapping_has_member (map, "project"))
		return TRUE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar *name = yaml_mapping_get_key (map, i);
		YamlNode    *node = yaml_mapping_get_value (map, i);
		gdouble      number;

		if (name == NULL || node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SCALAR || !number_of (yaml_node_get_scalar (node), &number))
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "ageing: %s: a number from 0 up, on or off is expected", name != NULL ? name : "?");
			return FALSE;
		}
		if (find (name) < 0)
			lrg_info (LRG_LOG_DOMAIN_CORE, "ageing: \"%s\" is no setting of the engine; taken for a law of the game", name);
		g_hash_table_insert (read, g_strdup (name), g_memdup2 (&number, sizeof number));
	}
	g_hash_table_iter_init (&iter, read);
	while (g_hash_table_iter_next (&iter, &key, &value))
		lrg_ageing_settings_set (self, key, *(gdouble *) value);
	return TRUE;
}

gboolean
lrg_ageing_settings_load_file (LrgAgeingSettings  *self,
                               const gchar        *path,
                               GError            **error)
{
	g_autofree gchar *data = NULL;

	g_return_val_if_fail (LRG_IS_AGEING_SETTINGS (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	return g_file_get_contents (path, &data, NULL, error) && lrg_ageing_settings_load_data (self, data, error);
}

gchar *
lrg_ageing_settings_to_data (LrgAgeingSettings *self)
{
	g_autoptr(GList) names = NULL;
	GString         *text = g_string_new ("ageing:");
	GList           *l;

	g_return_val_if_fail (LRG_IS_AGEING_SETTINGS (self), NULL);
	names = g_list_sort (g_hash_table_get_keys (self->own), (GCompareFunc) strcmp);
	if (names == NULL)
		g_string_append (text, " {}");
	g_string_append_c (text, '\n');
	for (l = names; l != NULL; l = l->next)
	{
		gchar number[G_ASCII_DTOSTR_BUF_SIZE];

		g_ascii_dtostr (number, sizeof number, *(gdouble *) g_hash_table_lookup (self->own, l->data));
		g_string_append_printf (text, "  %s: %s\n", (const gchar *) l->data, number);
	}
	return g_string_free (text, FALSE);
}

/* ==========================================================================
 * Levels
 * ========================================================================== */

#define OF_PROJECT "lrg-ageing-project-settings"

void
_lrg_ageing_settings_load_project (LrgWorld3D  *world,
                                   const gchar *path)
{
	g_autofree gchar             *data = NULL;
	g_autoptr(LrgAgeingSettings)  settings = NULL;
	g_autoptr(GError)             error = NULL;

	/* most projects say nothing of it, and pay for nothing but this look */
	if (!g_file_get_contents (path, &data, NULL, NULL) || strstr (data, "ageing:") == NULL)
		return;
	settings = lrg_ageing_settings_new (NULL);
	if (!lrg_ageing_settings_load_data (settings, data, &error))
		g_warning ("%s: ageing block ignored: %s", path, error->message);
	else if (g_hash_table_size (settings->own) > 0)
		g_object_set_data_full (G_OBJECT (world), OF_PROJECT, g_steal_pointer (&settings), g_object_unref);
}

LrgAgeingSettings *
lrg_ageing_settings_get_for_world (LrgWorld3D *world)
{
	LrgAgeingSettingsComponent *component;
	LrgAgeingSettings          *settings;

	g_return_val_if_fail (world == NULL || LRG_IS_WORLD3D (world), NULL);
	if (world == NULL)
		return lrg_ageing_settings_get_default ();
	component = _lrg_ageing_settings_component_of (world);
	if (component != NULL)
		return lrg_ageing_settings_component_get_settings (component);
	settings = g_object_get_data (G_OBJECT (world), OF_PROJECT);
	return settings != NULL ? settings : lrg_ageing_settings_get_default ();
}

LrgAgeingSettings *
_lrg_ageing_settings_get_of_project (LrgWorld3D *world)
{
	LrgAgeingSettings *settings = world != NULL ? g_object_get_data (G_OBJECT (world), OF_PROJECT) : NULL;

	return settings != NULL ? settings : lrg_ageing_settings_get_default ();
}

void
_lrg_ageing_settings_set_parent (LrgAgeingSettings *self,
                                 LrgAgeingSettings *parent)
{
	if (g_set_object (&self->parent, parent))
		changed ();
}
