/* lrg-change.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgChange: its laws by name, and its files.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <yaml-glib.h>

#include "../voxel/lrg-voxel-yaml-private.h"
#include "lrg-change-private.h"
#include "lrg-substance-private.h"

G_DEFINE_FINAL_TYPE (LrgChange, lrg_change, G_TYPE_OBJECT)
G_DEFINE_QUARK (lrg-change-error-quark, lrg_change_error)

/* ==== laws ==== */

typedef struct
{
	GCallback      law;
	gpointer       user_data;
	GDestroyNotify destroy;
} Law;

static GHashTable *laws[2];             /* of change, of flaws */

static void
law_free (gpointer data)
{
	Law *law = data;

	if (law->destroy != NULL)
		law->destroy (law->user_data);
	g_free (law);
}

static GHashTable *
get_laws (gboolean flaws)
{
	if (laws[0] == NULL)
	{
		laws[0] = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, law_free);
		laws[1] = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, law_free);
		_lrg_change_register_built_in ();
	}
	return laws[flaws ? 1 : 0];
}

static void
register_law (gboolean        flaw,
              const gchar    *name,
              GCallback       func,
              gpointer        user_data,
              GDestroyNotify  destroy)
{
	Law *law = g_new (Law, 1);

	law->law = func;
	law->user_data = user_data;
	law->destroy = destroy;
	/* a law that is replaced stays as long as the program: rules may use it */
	{
		GHashTable *table = get_laws (flaw);
		gpointer    key;
		gpointer    old;

		if (g_hash_table_steal_extended (table, name, &key, &old))
			g_free (key);
		g_hash_table_insert (table, g_strdup (name), law);
	}
}

void
lrg_change_register_law (const gchar      *name,
                         LrgChangeLawFunc  law,
                         gpointer          user_data,
                         GDestroyNotify    destroy)
{
	g_return_if_fail (name != NULL && *name != '\0' && law != NULL);
	register_law (FALSE, name, G_CALLBACK (law), user_data, destroy);
}

void
lrg_change_register_flaw (const gchar    *name,
                          LrgFlawLawFunc  law,
                          gpointer        user_data,
                          GDestroyNotify  destroy)
{
	g_return_if_fail (name != NULL && *name != '\0' && law != NULL);
	register_law (TRUE, name, G_CALLBACK (law), user_data, destroy);
}

static gint
by_name (gconstpointer a,
         gconstpointer b)
{
	return g_strcmp0 (*(const gchar *const *) a, *(const gchar *const *) b);
}

gchar **
lrg_change_list_laws (void)
{
	GPtrArray     *names = g_ptr_array_new ();
	GHashTableIter iter;
	gpointer       key;

	g_hash_table_iter_init (&iter, get_laws (FALSE));
	while (g_hash_table_iter_next (&iter, &key, NULL))
		g_ptr_array_add (names, g_strdup (key));
	g_ptr_array_sort (names, by_name);
	g_ptr_array_add (names, NULL);
	return (gchar **) g_ptr_array_free (names, FALSE);
}

/* ==== the object ==== */

static void
curve_clear (gpointer data)
{
	g_free (((Curve *) data)->points);
}

static GArray *
curves_new (void)
{
	GArray *curves = g_array_new (FALSE, TRUE, sizeof (Curve));

	g_array_set_clear_func (curves, curve_clear);
	return curves;
}

static void
phase_clear (gpointer data)
{
	Phase *phase = data;

	g_free (phase->name);
	g_free (phase->becomes);
	lrg_stuff_free (phase->stuff);
	g_clear_pointer (&phase->curves, g_array_unref);
}

static void
step_clear (gpointer data)
{
	Step *step = data;

	g_clear_pointer (&step->numbers, g_array_unref);
	g_clear_pointer (&step->table, g_array_unref);
}

static void
flaw_clear (gpointer data)
{
	Flaw *flaw = data;

	g_free (flaw->name);
	g_clear_pointer (&flaw->numbers, g_array_unref);
}

static void
lrg_change_finalize (GObject *object)
{
	LrgChange *self = LRG_CHANGE (object);

	g_free (self->name);
	g_array_unref (self->phases);
	g_array_unref (self->steps);
	g_array_unref (self->flaws);
	g_array_unref (self->tints);
	G_OBJECT_CLASS (lrg_change_parent_class)->finalize (object);
}

static void
lrg_change_class_init (LrgChangeClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_change_finalize;
}

static void
lrg_change_init (LrgChange *self)
{
	self->phases = g_array_new (FALSE, TRUE, sizeof (Phase));
	g_array_set_clear_func (self->phases, phase_clear);
	self->steps = g_array_new (FALSE, TRUE, sizeof (Step));
	g_array_set_clear_func (self->steps, step_clear);
	self->flaws = g_array_new (FALSE, TRUE, sizeof (Flaw));
	g_array_set_clear_func (self->flaws, flaw_clear);
	self->tints = g_array_new (FALSE, FALSE, sizeof (gdouble));
	self->reference = 293.15;
}

const gchar *
lrg_change_get_name (LrgChange *self)
{
	g_return_val_if_fail (LRG_IS_CHANGE (self), NULL);
	return self->name;
}

guint
lrg_change_get_n_phases (LrgChange *self)
{
	g_return_val_if_fail (LRG_IS_CHANGE (self), 0);
	return self->phases->len;
}

const gchar *
lrg_change_get_phase (LrgChange *self,
                      guint      index)
{
	g_return_val_if_fail (LRG_IS_CHANGE (self) && index < self->phases->len, NULL);
	return g_array_index (self->phases, Phase, index).name;
}

gint
lrg_change_find_phase (LrgChange   *self,
                       const gchar *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_CHANGE (self), -1);
	for (i = 0; name != NULL && i < self->phases->len; i++)
		if (g_str_equal (g_array_index (self->phases, Phase, i).name, name))
			return (gint) i;
	return -1;
}

guint
lrg_change_get_n_steps (LrgChange *self)
{
	g_return_val_if_fail (LRG_IS_CHANGE (self), 0);
	return self->n_steps;
}

static gdouble
number_of (const GArray *numbers,
           const gchar  *name,
           gdouble       otherwise)
{
	const GQuark quark = g_quark_try_string (name);
	guint        i;

	for (i = 0; quark != 0 && numbers != NULL && i < numbers->len; i++)
		if (g_array_index (numbers, Curve, i).name == quark)
			return g_array_index (numbers, Curve, i).points[1];
	return otherwise;
}

gdouble
lrg_change_get_number (LrgChange   *self,
                       guint        step,
                       const gchar *name,
                       gdouble      otherwise)
{
	g_return_val_if_fail (LRG_IS_CHANGE (self) && name != NULL, otherwise);
	return step < self->steps->len ? number_of (g_array_index (self->steps, Step, step).numbers, name, otherwise) : otherwise;
}

gdouble
lrg_change_get_flaw_number (LrgChange   *self,
                            guint        flaw,
                            const gchar *name,
                            gdouble      otherwise)
{
	g_return_val_if_fail (LRG_IS_CHANGE (self) && name != NULL, otherwise);
	return flaw < self->flaws->len ? number_of (g_array_index (self->flaws, Flaw, flaw).numbers, name, otherwise) : otherwise;
}

gboolean
lrg_change_get_table (LrgChange      *self,
                      guint           step,
                      guint          *out_n_rows,
                      const gdouble **out_rows)
{
	const GArray *table;

	g_return_val_if_fail (LRG_IS_CHANGE (self) && out_n_rows != NULL, FALSE);
	*out_n_rows = 0;
	if (step >= self->steps->len)
		return FALSE;
	table = g_array_index (self->steps, Step, step).table;
	if (table == NULL || table->len < 6)
		return FALSE;
	*out_n_rows = table->len / 3u;
	if (out_rows != NULL)
		*out_rows = (const gdouble *) (gpointer) table->data;
	return TRUE;
}

gint
_lrg_change_find_curve (const Phase *phase,
                        const gchar *name)
{
	const GQuark quark = g_quark_try_string (name);
	guint        i;

	for (i = 0; quark != 0 && i < phase->curves->len; i++)
		if (g_array_index (phase->curves, Curve, i).name == quark)
			return (gint) i;
	return -1;
}

gdouble
_lrg_change_phase_number (const Phase *phase,
                          gint         curve,
                          const gchar *name,
                          gdouble      temperature,
                          gdouble      water,
                          gdouble      ripeness)
{
	const Curve *c;
	gdouble      x;
	guint        i;

	if (curve < 0)
	{
		if (phase->stuff == NULL)
			return NAN;
		lrg_stuff_set_state (phase->stuff, temperature, water, NAN);
		return lrg_stuff_ask (phase->stuff, name);
	}
	c = &g_array_index (phase->curves, Curve, curve);
	x = c->by == 1 ? ripeness : c->by == 2 ? water : temperature;
	if (c->n == 1 || x <= c->points[0])
		return c->points[1];
	for (i = 1; i < c->n; i++)
		if (x <= c->points[2 * i])
		{
			const gdouble *a = c->points + 2 * (i - 1);

			return a[1] + (x - a[0]) / (a[2] - a[0]) * (a[3] - a[1]);
		}
	return c->points[2 * c->n - 1];
}

/* ==== files ==== */

/* what a file may say */
#define MOST_PHASES  (32u)
#define MOST_NUMBERS (64u)       /* of one phase */
#define MOST_STEPS   (64u)
#define MOST_TIMES   (1000u)     /* rows of a step, as many as a curve has points */
#define MOST_FLAWS   (16u)
#define MOST_TINTS   (256u)

static gboolean
fail (GError      **error,
      gint          code,
      const gchar  *format,
      const gchar  *a,
      const gchar  *b)
{
	g_autofree gchar *text = g_strdup_printf ("%s%s%s%s%s", format, a != NULL ? " \"" : "", a != NULL ? a : "", a != NULL ? "\"" : "", b != NULL ? b : "");

	g_set_error_literal (error, LRG_CHANGE_ERROR, code, text);
	return FALSE;
}

/* A number, or { by: temperature, ripeness or water, points: [[x, value] ...] } */
static gboolean
read_curve (GArray       *curves,
            const gchar  *name,
            YamlNode     *node,
            gboolean      constant,
            GError      **error)
{
	Curve curve = { 0 };

	curve.name = g_quark_from_string (name);
	if (lrg_voxel_yaml_scalar (node) != NULL || constant)
	{
		gdouble value;

		if (!lrg_voxel_yaml_double (node, name, -1e30, 1e30, &value, error))
			return FALSE;
		curve.n = 1;
		curve.points = g_new0 (gdouble, 2);
		curve.points[1] = value;
	}
	else
	{
		static const gchar *const keys[] = { "by", "points", NULL };
		YamlMapping              *map = lrg_voxel_yaml_mapping (node, name, error);
		YamlSequence             *points;
		const gchar              *by;
		guint                     i;

		if (map == NULL || !lrg_voxel_yaml_check_keys (map, keys, name, error))
			return FALSE;
		by = lrg_voxel_yaml_scalar (yaml_mapping_get_member (map, "by"));
		if (g_strcmp0 (by, "temperature") != 0 && g_strcmp0 (by, "ripeness") != 0 && g_strcmp0 (by, "water") != 0)
			return fail (error, LRG_CHANGE_ERROR_INVALID, "a curve goes by temperature, ripeness or water, that of", name, " does not");
		curve.by = *by == 'r' ? 1 : *by == 'w' ? 2 : 0;
		points = lrg_voxel_yaml_sequence (yaml_mapping_get_member (map, "points"), "points", error);
		if (points == NULL)
			return FALSE;
		curve.n = yaml_sequence_get_length (points);
		if (curve.n == 0 || curve.n > 1000)
			return fail (error, LRG_CHANGE_ERROR_INVALID, "a curve without points:", name, NULL);
		curve.points = g_new0 (gdouble, 2 * curve.n);
		for (i = 0; i < curve.n; i++)
			if (!lrg_voxel_yaml_vector (yaml_sequence_get_element (points, i), name, 2, curve.points + 2 * i, error) ||
			    (i > 0 && !(curve.points[2 * i] > curve.points[2 * i - 2])))
			{
				g_free (curve.points);
				if (error != NULL && *error == NULL)
					fail (error, LRG_CHANGE_ERROR_INVALID, "the points of a curve do not go up:", name, NULL);
				return FALSE;
			}
	}
	g_array_append_val (curves, curve);
	return TRUE;
}

static gboolean
read_phases (LrgChange    *self,
             YamlNode     *node,
             GError      **error)
{
	static const gchar *const fast[N_PHASE_NUMBERS] = { "heat-capacity", "conductivity", "density", "stiffness", "poisson-ratio", "expansion", "yield-strength",
	                                                    "tensile-strength", "strain-at-break", "toughness", "softening-point", "swells", "shrinks",
	                                                    "water-diffusivity", "holds-water", "compressive-strength", "sets" };
	YamlMapping              *map = lrg_voxel_yaml_mapping (node, "phases", error);
	guint                     i;
	guint                     j;

	if (map == NULL)
		return FALSE;
	if (yaml_mapping_get_size (map) == 0 || yaml_mapping_get_size (map) > MOST_PHASES)
		return fail (error, LRG_CHANGE_ERROR_INVALID, "a change has 1 to 32 phases", NULL, NULL);
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		YamlMapping *inner = lrg_voxel_yaml_mapping (yaml_mapping_get_value (map, i), "a phase", error);
		Phase        empty = { 0 };
		Phase       *phase;

		if (inner == NULL)
			return FALSE;
		if (yaml_mapping_get_size (inner) > MOST_NUMBERS)
			return fail (error, LRG_CHANGE_ERROR_INVALID, "a phase has 64 lines at most, not", yaml_mapping_get_key (map, i), NULL);
		empty.name = g_strdup (yaml_mapping_get_key (map, i));
		empty.curves = curves_new ();
		g_array_append_val (self->phases, empty);
		phase = &g_array_index (self->phases, Phase, self->phases->len - 1u);
		for (j = 0; j < yaml_mapping_get_size (inner); j++)
		{
			const gchar *key = yaml_mapping_get_key (inner, j);
			YamlNode    *value = yaml_mapping_get_value (inner, j);

			if (g_str_equal (key, "becomes"))
			{
				g_free (phase->becomes);
				lrg_stuff_free (phase->stuff);
				phase->becomes = g_strdup (lrg_voxel_yaml_scalar (value));
				phase->stuff = lrg_stuff_find (phase->becomes);
			}
			else if (g_str_equal (key, "color"))
			{
				if (!lrg_voxel_yaml_vector (value, key, 3, phase->color, error))
					return FALSE;
				phase->colored = TRUE;
			}
			else if (!read_curve (phase->curves, key, value, FALSE, error))
				return FALSE;
		}
		for (j = 0; j < N_PHASE_NUMBERS; j++)
			phase->fast[j] = _lrg_change_find_curve (phase, fast[j]);
	}
	return TRUE;
}

static gboolean
find_phase (LrgChange    *self,
            YamlMapping  *map,
            const gchar  *key,
            guint        *out,
            GError      **error)
{
	const gchar *name = lrg_voxel_yaml_scalar (yaml_mapping_get_member (map, key));
	const gint   index = lrg_change_find_phase (self, name);

	if (index < 0)
		return fail (error, LRG_CHANGE_ERROR_UNKNOWN, "there is no phase", name != NULL ? name : key, NULL);
	*out = (guint) index;
	return TRUE;
}

static gboolean
read_step (LrgChange    *self,
           YamlNode     *node,
           gboolean      ripens,
           GError      **error)
{
	YamlMapping *map = lrg_voxel_yaml_mapping (node, "a step", error);
	Step         empty = { 0 };
	Step        *step;
	const gchar *name;
	const Law   *law;
	gdouble      sum;
	guint        i;

	if (map == NULL)
		return FALSE;
	empty.numbers = curves_new ();
	empty.also = -1;
	g_array_append_val (self->steps, empty);
	step = &g_array_index (self->steps, Step, self->steps->len - 1u);
	name = lrg_voxel_yaml_scalar (yaml_mapping_get_member (map, "law"));
	law = name != NULL ? g_hash_table_lookup (get_laws (FALSE), name) : NULL;
	if (law == NULL)
		return fail (error, LRG_CHANGE_ERROR_UNKNOWN, "there is no law", name != NULL ? name : "", " for a change");
	step->law = (LrgChangeLawFunc) law->law;
	step->user_data = law->user_data;
	if (!ripens && (!find_phase (self, map, "from", &step->from, error) || !find_phase (self, map, "to", &step->to, error)))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar *key = yaml_mapping_get_key (map, i);
		YamlNode    *value = yaml_mapping_get_value (map, i);

		if (g_str_equal (key, "law") || g_str_equal (key, "from") || g_str_equal (key, "to"))
			continue;
		if (g_str_equal (key, "also"))
		{
			guint also;

			if (!find_phase (self, map, "also", &also, error))
				return FALSE;
			step->also = (gint) also;
		}
		else if (g_str_equal (key, "fresh"))
		{
			if (!lrg_voxel_yaml_bool (value, key, &step->fresh, error))
				return FALSE;
		}
		else if (g_str_equal (key, "times"))
		{
			YamlSequence *rows = lrg_voxel_yaml_sequence (value, key, error);
			guint         j;

			if (rows == NULL)
				return FALSE;
			if (yaml_sequence_get_length (rows) > MOST_TIMES)
				return fail (error, LRG_CHANGE_ERROR_INVALID, "a step has 1000 rows of times at most", NULL, NULL);
			step->table = g_array_new (FALSE, FALSE, sizeof (gdouble));
			for (j = 0; j < yaml_sequence_get_length (rows); j++)
			{
				gdouble row[3];

				if (!lrg_voxel_yaml_vector (yaml_sequence_get_element (rows, j), key, 3, row, error))
					return FALSE;
				if (!(row[1] > 0.0) || !(row[2] > row[1]) || (j > 0 && !(row[0] > g_array_index (step->table, gdouble, 3 * j - 3))))
					return fail (error, LRG_CHANGE_ERROR_INVALID, "times are rows of kelvin, going up, seconds until it begins and until it is done", NULL, NULL);
				g_array_append_vals (step->table, row, 3);
			}
		}
		else if (!read_curve (step->numbers, key, value, TRUE, error))
			return FALSE;
	}
	step->water = number_of (step->numbers, "water", 0.0);
	step->gas = number_of (step->numbers, "gas", 0.0);
	step->heat = number_of (step->numbers, "heat", 0.0);
	step->also_share = step->also >= 0 ? number_of (step->numbers, "also-share", 0.5) : 0.0;
	sum = step->water + step->gas + step->also_share;
	if (step->gas < 0.0 || step->also_share < 0.0 || sum > 1.0 || step->water < -10.0)
		return fail (error, LRG_CHANGE_ERROR_INVALID, "a step gives more than there is of", ripens ? "ripeness" : g_array_index (self->phases, Phase, step->from).name, NULL);
	return TRUE;
}

static gboolean
read_flaw (LrgChange    *self,
           YamlNode     *node,
           GError      **error)
{
	YamlMapping *map = lrg_voxel_yaml_mapping (node, "a flaw", error);
	Flaw         empty = { 0 };
	Flaw        *flaw;
	const gchar *name;
	const Law   *law;
	guint        i;

	if (map == NULL)
		return FALSE;
	name = lrg_voxel_yaml_scalar (yaml_mapping_get_member (map, "law"));
	law = name != NULL ? g_hash_table_lookup (get_laws (TRUE), name) : NULL;
	if (law == NULL)
		return fail (error, LRG_CHANGE_ERROR_UNKNOWN, "there is no law", name != NULL ? name : "", " for a flaw");
	empty.numbers = curves_new ();
	empty.law = (LrgFlawLawFunc) law->law;
	empty.user_data = law->user_data;
	g_array_append_val (self->flaws, empty);
	flaw = &g_array_index (self->flaws, Flaw, self->flaws->len - 1u);
	flaw->name = g_strdup (lrg_voxel_yaml_scalar (yaml_mapping_get_member (map, "name")));
	if (flaw->name == NULL)
		flaw->name = g_strdup (name);
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar *key = yaml_mapping_get_key (map, i);

		if (!g_str_equal (key, "law") && !g_str_equal (key, "name") && !read_curve (flaw->numbers, key, yaml_mapping_get_value (map, i), TRUE, error))
			return FALSE;
	}
	return TRUE;
}

LrgChange *
lrg_change_new_from_data (const gchar  *text,
                          gssize        length,
                          GError      **error)
{
	static const gchar *const keys[] = { "type", "name", "starts-as", "water", "gas-share", "ripeness", "strain-free", "phases", "steps", "ripens", "flaws", "tints", NULL };
	g_autoptr(YamlParser)     parser = yaml_parser_new ();
	g_autoptr(LrgChange)      self = g_object_new (LRG_TYPE_CHANGE, NULL);
	YamlMapping              *root;
	YamlNode                 *node;
	guint                     i;

	g_return_val_if_fail (text != NULL, NULL);
	root = lrg_voxel_yaml_load_root (parser, text, length, "a change", error);
	if (root == NULL || !lrg_voxel_yaml_check_keys (root, keys, "a change", error))
		return NULL;
	if (g_strcmp0 (lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "type")), "change") != 0)
	{
		fail (error, LRG_CHANGE_ERROR_INVALID, "this is no change: it does not say so in type", NULL, NULL);
		return NULL;
	}
	self->name = g_strdup (lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "name")));
	if (!read_phases (self, yaml_mapping_get_member (root, "phases"), error))
		return NULL;
	if (yaml_mapping_get_member (root, "starts-as") != NULL && !find_phase (self, root, "starts-as", &self->first, error))
		return NULL;
	if (((node = yaml_mapping_get_member (root, "water")) != NULL && !lrg_voxel_yaml_double (node, "water", 0.0, 100.0, &self->water, error)) ||
	    ((node = yaml_mapping_get_member (root, "gas-share")) != NULL && !lrg_voxel_yaml_double (node, "gas-share", 0.0, 0.95, &self->gas_share, error)) ||
	    ((node = yaml_mapping_get_member (root, "ripeness")) != NULL && !lrg_voxel_yaml_double (node, "ripeness", -1e9, 1e9, &self->ripeness, error)) ||
	    ((node = yaml_mapping_get_member (root, "strain-free")) != NULL && !lrg_voxel_yaml_double (node, "strain-free", 0.0, 1e5, &self->reference, error)))
		return NULL;
	node = yaml_mapping_get_member (root, "steps");
	if (node != NULL)
	{
		YamlSequence *list = lrg_voxel_yaml_sequence (node, "steps", error);

		if (list == NULL)
			return NULL;
		if (yaml_sequence_get_length (list) > MOST_STEPS)
		{
			fail (error, LRG_CHANGE_ERROR_INVALID, "a change has 64 steps at most", NULL, NULL);
			return NULL;
		}
		for (i = 0; i < yaml_sequence_get_length (list); i++)
			if (!read_step (self, yaml_sequence_get_element (list, i), FALSE, error))
				return NULL;
	}
	self->n_steps = self->steps->len;
	node = yaml_mapping_get_member (root, "ripens");
	if (node != NULL)
	{
		if (!read_step (self, node, TRUE, error))
			return NULL;
		self->ripens = TRUE;
	}
	node = yaml_mapping_get_member (root, "flaws");
	if (node != NULL)
	{
		YamlSequence *list = lrg_voxel_yaml_sequence (node, "flaws", error);

		if (list == NULL)
			return NULL;
		if (yaml_sequence_get_length (list) > MOST_FLAWS)
		{
			fail (error, LRG_CHANGE_ERROR_INVALID, "a change has 16 flaws at most", NULL, NULL);
			return NULL;
		}
		for (i = 0; i < yaml_sequence_get_length (list); i++)
			if (!read_flaw (self, yaml_sequence_get_element (list, i), error))
				return NULL;
	}
	node = yaml_mapping_get_member (root, "tints");
	if (node != NULL)
	{
		YamlSequence *list = lrg_voxel_yaml_sequence (node, "tints", error);

		if (list == NULL)
			return NULL;
		if (yaml_sequence_get_length (list) > MOST_TINTS)
		{
			fail (error, LRG_CHANGE_ERROR_INVALID, "a change has 256 tints at most", NULL, NULL);
			return NULL;
		}
		for (i = 0; i < yaml_sequence_get_length (list); i++)
		{
			gdouble row[5];

			if (!lrg_voxel_yaml_vector (yaml_sequence_get_element (list, i), "tints", 5, row, error))
				return NULL;
			g_array_append_vals (self->tints, row, 5);
		}
	}
	return g_steal_pointer (&self);
}

LrgChange *
lrg_change_new_from_file (const gchar  *path,
                          GError      **error)
{
	g_autofree gchar *text = NULL;
	gsize             length = 0;
	LrgChange        *self;

	g_return_val_if_fail (path != NULL, NULL);
	text = _lrg_substance_read_file (path, &length, error);
	if (text == NULL)
		return NULL;
	self = lrg_change_new_from_data (text, (gssize) length, error);
	if (self == NULL)
		g_prefix_error (error, "%s: ", path);
	return self;
}
