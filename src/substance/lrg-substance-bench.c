/* lrg-substance-bench.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstanceBench: how things are tested, how much hangs on what is guessed, what was
 * measured, and the report.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ageing-private.h"
#include "lrg-substance-bench-private.h"
#include "lrg-substance-library.h"
#include "lrg-substance-private.h"
#include "../lrg-log.h"

#define ENDING_MEASURED ".measured.yaml"
#define MOST_FILES      (512u)

/* A measured curve as it was read, or that it could not be. */
typedef struct
{
	gint64            changed;
	goffset           size;
	LrgMeasuredCurve *curve;     /* nullable */
} Read;

struct _LrgSubstanceBench
{
	GObject     parent_instance;
	GHashTable *said;            /* "thickness" or "drop.height" -> what was said */
	GHashTable *files;           /* path -> Read */
	gdouble     patience;        /* s, for the search for doubts */
	gboolean    complete;        /* the last of them got to its end */

	GCancellable            *cancellable;   /* nullable */
	SubstanceBenchElsewhere  elsewhere;     /* on a worker: does what is for the main thread */
	gpointer                 elsewhere_data;
};

G_DEFINE_FINAL_TYPE (LrgSubstanceBench, lrg_substance_bench, G_TYPE_OBJECT)

static void
read_free (gpointer data)
{
	Read *self = data;

	g_clear_object (&self->curve);
	g_free (self);
}

static void
lrg_substance_bench_finalize (GObject *object)
{
	LrgSubstanceBench *self = LRG_SUBSTANCE_BENCH (object);

	g_hash_table_unref (self->said);
	g_hash_table_unref (self->files);
	g_clear_object (&self->cancellable);
	G_OBJECT_CLASS (lrg_substance_bench_parent_class)->finalize (object);
}

static void
lrg_substance_bench_class_init (LrgSubstanceBenchClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_substance_bench_finalize;
}

static void
lrg_substance_bench_init (LrgSubstanceBench *self)
{
	self->said = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	self->files = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, read_free);
	self->patience = INFINITY;
	self->complete = TRUE;
}

LrgSubstanceBench *
lrg_substance_bench_new (void)
{
	return g_object_new (LRG_TYPE_SUBSTANCE_BENCH, NULL);
}

LrgSubstanceBench *
_lrg_substance_bench_copy (LrgSubstanceBench *self)
{
	LrgSubstanceBench *copy = lrg_substance_bench_new ();
	GHashTableIter     iter;
	gpointer           option;
	gpointer           value;

	g_hash_table_iter_init (&iter, self->said);
	while (g_hash_table_iter_next (&iter, &option, &value))
		g_hash_table_insert (copy->said, g_strdup (option), g_strdup (value));
	copy->patience = self->patience;
	return copy;
}

void
_lrg_substance_bench_set_elsewhere (LrgSubstanceBench       *self,
                                    SubstanceBenchElsewhere  elsewhere,
                                    gpointer                 user_data)
{
	self->elsewhere = elsewhere;
	self->elsewhere_data = user_data;
}

void
lrg_substance_bench_set_cancellable (LrgSubstanceBench *self,
                                     GCancellable      *cancellable)
{
	g_return_if_fail (LRG_IS_SUBSTANCE_BENCH (self));
	g_return_if_fail (cancellable == NULL || G_IS_CANCELLABLE (cancellable));
	g_set_object (&self->cancellable, cancellable);
}

gboolean
lrg_substance_bench_is_cancelled (LrgSubstanceBench *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_BENCH (self), FALSE);
	return g_cancellable_is_cancelled (self->cancellable);
}

GCancellable *
_lrg_substance_bench_get_cancellable (LrgSubstanceBench *self)
{
	return self->cancellable;
}

/* ==========================================================================
 * Numbers for people
 * ========================================================================== */

typedef struct
{
	const gchar *unit;
	const gchar *shown;
	gdouble      least;          /* from here on */
	gdouble      factor;
} Shown;

/* the largest first for each unit */
static const Shown shown_units[] = {
	{ "Pa", "GPa", 1e9, 1e9 },
	{ "Pa", "MPa", 1e5, 1e6 },
	{ "Pa", "kPa", 1e3, 1e3 },
	{ "Pa m^1/2", "MPa m^1/2", 1e3, 1e6 },
	{ "J", "MJ", 1e6, 1e6 },
	{ "J", "kJ", 1e3, 1e3 },
	{ "J/m3", "MJ/m3", 1e5, 1e6 },
	{ "J/m3", "kJ/m3", 1e2, 1e3 },
	{ "J/kg", "MJ/kg", 1e6, 1e6 },
	{ "J/kg", "kJ/kg", 1e3, 1e3 },
	{ "N", "MN", 1e6, 1e6 },
	{ "N", "kN", 1e3, 1e3 },
	{ "kg", "t", 1e3, 1e3 },
	{ "kg", "kg", 0.1, 1.0 },
	{ "kg", "g", 1e-4, 1e-3 },
	{ "kg", "mg", 0.0, 1e-6 },
	{ "kg/m2", "kg/m2", 0.1, 1.0 },
	{ "kg/m2", "g/m2", 0.0, 1e-3 },
	{ "m", "km", 1e3, 1e3 },
	{ "m", "m", 1.0, 1.0 },
	{ "m", "cm", 0.1, 1e-2 },
	{ "m", "mm", 1e-4, 1e-3 },
	{ "m", "um", 1e-7, 1e-6 },
	{ "m", "nm", 0.0, 1e-9 },
	{ "s", "years", 1.5 * 31557600.0, 31557600.0 },
	{ "s", "days", 2.0 * 86400.0, 86400.0 },
	{ "s", "h", 5400.0, 3600.0 },
	{ "s", "min", 90.0, 60.0 },
	{ "s", "s", 0.1, 1.0 },
	{ "s", "ms", 0.0, 1e-3 },
	{ "Hz", "kHz", 1e4, 1e3 },
	{ "m/s", "m/s", 1e-3, 1.0 },
	{ "m/s", "mm/year", 0.0, 1e-3 / 31557600.0 }
};

/* to three digits, and never "1.2e+03" */
static gchar *
three_digits (gdouble value)
{
	gchar         buffer[G_ASCII_DTOSTR_BUF_SIZE];
	const gdouble size = fabs (value);

	if (size >= 1000.0 && size < 1e7)
	{
		const gdouble step = pow (10.0, floor (log10 (size)) - 2.0);

		return g_strdup (g_ascii_formatd (buffer, sizeof buffer, "%.0f", rint (value / step) * step));
	}
	return g_strdup (g_ascii_formatd (buffer, sizeof buffer, "%.3g", value));
}

const gchar *
_lrg_substance_axis_unit (const gchar *unit,
                          gdouble      largest,
                          gdouble     *out_factor,
                          gdouble     *out_offset)
{
	guint i;

	*out_factor = 1.0;
	*out_offset = 0.0;
	if (unit == NULL || *unit == '\0' || strcmp (unit, "1") == 0)
		return "";
	if (strcmp (unit, "K") == 0)
	{
		*out_offset = 273.15;
		return "C";
	}
	largest = fabs (largest);
	for (i = 0; largest > 0.0 && i < G_N_ELEMENTS (shown_units); i++)
		if (strcmp (shown_units[i].unit, unit) == 0 && largest >= shown_units[i].least)
		{
			*out_factor = shown_units[i].factor;
			return shown_units[i].shown;
		}
	return unit;
}

gchar *
_lrg_substance_say (gdouble      value,
                    const gchar *unit)
{
	g_autofree gchar *number = NULL;
	const gchar      *shown;
	gdouble           factor;
	gdouble           offset;

	if (isinf (value))
		return g_strdup (value > 0.0 ? "without end" : "minus without end");
	if (isnan (value))
		return g_strdup ("not known");
	/* nothing is 0 mm */
	shown = _lrg_substance_axis_unit (unit, value == 0.0 && g_strcmp0 (unit, "m") == 0 ? 1e-3 : value, &factor, &offset);
	number = three_digits ((value - offset) / factor);
	return *shown != '\0' ? g_strdup_printf ("%s %s", number, shown) : g_steal_pointer (&number);
}

/* ==========================================================================
 * How it is tested
 * ========================================================================== */

/* the options "thickness" or "drop.height" stands for: the first is enough to check by */
static const SubstanceTestOption *
find_option (const gchar *name)
{
	const gchar   *dot = strchr (name, '.');
	g_auto(GStrv)  all = NULL;
	guint          i;

	if (dot != NULL)
	{
		g_autofree gchar *kind = g_strndup (name, (gsize) (dot - name));

		return _lrg_substance_test_find_option (_lrg_substance_test_find_kind (kind), dot + 1);
	}
	all = lrg_substance_test_list_group (NULL);
	for (i = 0; all[i] != NULL; i++)
	{
		const SubstanceTestOption *option = _lrg_substance_test_find_option (_lrg_substance_test_find_kind (all[i]), name);

		if (option != NULL)
			return option;
	}
	return NULL;
}

static gchar *
list_options (void)
{
	g_auto(GStrv)       all = lrg_substance_test_list_group (NULL);
	g_autoptr(GString)  text = g_string_new (NULL);
	g_autoptr(GHashTable) told = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	guint               i;
	guint               k;

	for (i = 0; all[i] != NULL; i++)
	{
		g_auto(GStrv) options = lrg_substance_test_list_options (all[i]);

		for (k = 0; options[k] != NULL; k++)
			if (g_hash_table_add (told, g_strdup (options[k])))
				g_string_append_printf (text, "%s%s", text->len > 0 ? ", " : "", options[k]);
	}
	return g_string_free (g_steal_pointer (&text), FALSE);
}

static gboolean
is_choice (const gchar *choices,
           const gchar *word)
{
	g_auto(GStrv) all = g_strsplit (choices, " ", -1);

	return g_strv_contains ((const gchar *const *) all, word);
}

gboolean
lrg_substance_bench_set (LrgSubstanceBench  *self,
                         const gchar        *option,
                         const gchar        *value,
                         GError            **error)
{
	const SubstanceTestOption *known;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_BENCH (self), FALSE);
	g_return_val_if_fail (option != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	known = find_option (option);
	if (known == NULL)
	{
		g_autofree gchar *all = list_options ();

		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "no test has \"%s\"; there are %s", option, all);
		return FALSE;
	}
	if (value == NULL)
	{
		g_hash_table_remove (self->said, option);
		return TRUE;
	}
	if (known->unit != NULL)
	{
		g_autofree gchar  *from = NULL;
		g_autofree gchar  *to = NULL;
		g_autoptr(GError)  local = NULL;
		gdouble            number = NAN;

		if (!lrg_substance_parse_number (value, known->unit, &number, &local))
		{
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_UNIT, "%s: %s", option, local->message);
			return FALSE;
		}
		if (!(number >= known->from && number <= known->to))
		{
			const gboolean bare = strcmp (known->unit, "1") != 0 && *value != '\0' && g_ascii_isdigit (value[strlen (value) - 1]) && strspn (value, "0123456789.eE+-") == strlen (value);

			from = _lrg_substance_say (known->from, known->unit);
			to = _lrg_substance_say (known->to, known->unit);
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "%s: %s does not work here; it is from %s to %s (%s)%s%s", option, value, from, to,
			             known->meaning, bare ? ". A number without a unit is in " : "", bare ? known->unit : "");
			return FALSE;
		}
	}
	else if (known->choices != NULL && !is_choice (known->choices, value))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s: there is no \"%s\"; there are: %s", option, value, known->choices);
		return FALSE;
	}
	else if (known->choices == NULL && lrg_substance_library_get (lrg_substance_library_get_default (), value, error) == NULL)
		return FALSE;
	g_hash_table_replace (self->said, g_strdup (option), g_strdup (value));
	return TRUE;
}

LrgSubstance *
lrg_substance_bench_use_preset (LrgSubstanceBench  *self,
                                const gchar        *kind,
                                const gchar        *preset,
                                GError            **error)
{
	const gchar   *material;
	const gchar   *settings;
	g_auto(GStrv)  all = NULL;
	g_auto(GStrv)  options = NULL;
	LrgSubstance  *substance;
	guint          i;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_BENCH (self) && kind != NULL && preset != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	settings = lrg_substance_test_describe_preset (kind, preset, &material);
	if (settings == NULL)
	{
		g_auto(GStrv)     known = lrg_substance_test_list_presets (kind);
		g_autofree gchar *names = g_strjoinv ("; ", known);

		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "\"%s\" has no preset \"%s\"; there are: %s", kind, preset, *names != '\0' ? names : "none");
		return NULL;
	}
	substance = lrg_substance_library_get (lrg_substance_library_get_default (), material, error);
	if (substance == NULL)
		return NULL;
	/* what it does not name is as usual */
	options = lrg_substance_test_list_options (kind);
	for (i = 0; options[i] != NULL; i++)
	{
		g_autofree gchar *own = g_strdup_printf ("%s.%s", kind, options[i]);

		g_hash_table_remove (self->said, own);
	}
	all = g_strsplit (settings, ";", -1);
	for (i = 0; all[i] != NULL; i++)
	{
		gchar            *equals = strchr (all[i], '=');
		g_autofree gchar *own = NULL;

		if (equals == NULL)
			continue;
		*equals = '\0';
		own = g_strdup_printf ("%s.%s", kind, g_strstrip (all[i]));
		if (!lrg_substance_bench_set (self, own, g_strstrip (equals + 1), error))
			return NULL;
	}
	return substance;
}

/* what was said of it: for this test alone first */
static const gchar *
what_was_said (LrgSubstanceBench *self,
               const gchar       *kind,
               const gchar       *option)
{
	g_autofree gchar *own = g_strdup_printf ("%s.%s", kind, option);
	const gchar      *said = g_hash_table_lookup (self->said, own);

	return said != NULL ? said : g_hash_table_lookup (self->said, option);
}

gdouble
lrg_substance_bench_get_number (LrgSubstanceBench *self,
                                const gchar       *kind,
                                const gchar       *option)
{
	const SubstanceTestOption *known;
	const gchar               *said;
	gdouble                    number;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_BENCH (self), NAN);
	g_return_val_if_fail (kind != NULL && option != NULL, NAN);
	known = _lrg_substance_test_find_option (_lrg_substance_test_find_kind (kind), option);
	if (known == NULL || known->unit == NULL)
		return NAN;
	said = what_was_said (self, kind, option);
	/* said for all tests it may be more than this one takes */
	if (said != NULL && lrg_substance_parse_number (said, known->unit, &number, NULL) && isfinite (number))
		return CLAMP (number, known->from, known->to);
	return known->value;
}

gdouble
_lrg_substance_bench_get_warmth (LrgSubstanceBench *self,
                                 const gchar       *kind,
                                 LrgSubstance      *substance,
                                 gdouble           *out_melts)
{
	const gdouble number = lrg_substance_bench_get_number (self, kind, "temperature");
	const gdouble melts = substance != NULL ? lrg_substance_ask (substance, "melting-point", NAN, NAN, NAN) : NAN;

	if (out_melts != NULL)
		*out_melts = NAN;
	if (!isfinite (number) || !isfinite (melts) || number <= melts + 1e-6)
		return number;
	if (out_melts != NULL)
		*out_melts = melts;
	return what_was_said (self, kind, "temperature") != NULL ? number : melts - 5.0;
}

gchar *
lrg_substance_bench_get_word (LrgSubstanceBench *self,
                              const gchar       *kind,
                              const gchar       *option)
{
	const SubstanceTestOption *known;
	const gchar               *said;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_BENCH (self), NULL);
	g_return_val_if_fail (kind != NULL && option != NULL, NULL);
	known = _lrg_substance_test_find_option (_lrg_substance_test_find_kind (kind), option);
	if (known == NULL)
		return NULL;
	if (known->unit != NULL)
		return _lrg_substance_say (lrg_substance_bench_get_number (self, kind, option), known->unit);
	said = what_was_said (self, kind, option);
	return g_strdup (said != NULL && (known->choices == NULL || is_choice (known->choices, said)) ? said : known->word);
}

gboolean
_lrg_substance_bench_call (LrgSubstanceBench  *self,
                           const gchar        *kind,
                           LrgSubstance       *substance,
                           LrgSubstanceTest   *result,
                           GError            **error)
{
	LrgSubstanceTestFunc func;
	gpointer             user_data;
	gboolean             of_engine;

	if (_lrg_substance_test_get_call (kind, &func, &user_data, &of_engine))
		return func (self, substance, result, user_data, error);
	g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "the test \"%s\" was taken away", kind);
	return FALSE;
}

/* The test itself, on the thread it may run on: a worker does those of the engine, and the
 * ageing only while there is no law of a game. */
static gboolean
do_test (LrgSubstanceBench  *self,
         const gchar        *kind,
         LrgSubstance       *substance,
         LrgSubstanceTest   *result,
         GError            **error)
{
	LrgSubstanceTestFunc func;
	gpointer             user_data;
	gboolean             of_engine;
	gboolean             ages;
	gboolean             done;

	if (self->elsewhere == NULL || !_lrg_substance_test_get_call (kind, &func, &user_data, &of_engine))
		return _lrg_substance_bench_call (self, kind, substance, result, error);
	ages = strcmp (kind, "age") == 0;
	if (!of_engine || (ages && !_lrg_ageing_laws_hold ()))
		return self->elsewhere (self, kind, substance, result, self->elsewhere_data, error);
	done = func (self, substance, result, user_data, error);
	if (ages)
		_lrg_ageing_laws_release ();
	return done;
}

LrgSubstanceTest *
lrg_substance_bench_run (LrgSubstanceBench  *self,
                         const gchar        *kind,
                         LrgSubstance       *substance,
                         GError            **error)
{
	g_autoptr(LrgSubstanceTest)  test = NULL;
	g_autoptr(GError)            local = NULL;
	gboolean                     done;
	gdouble                      melts = NAN;
	gdouble                      warmth;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_BENCH (self), NULL);
	g_return_val_if_fail (kind != NULL && LRG_IS_SUBSTANCE (substance), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	if (g_cancellable_set_error_if_cancelled (self->cancellable, error))
		return NULL;
	if (_lrg_substance_test_find_kind (kind) == NULL)
	{
		g_auto(GStrv)     all = lrg_substance_test_list_group (NULL);
		g_autofree gchar *names = g_strjoinv (", ", all);

		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "there is no test \"%s\"; there are %s", kind, names);
		return NULL;
	}
	/* ice is no ice in a warm room; in flames and through the years it may melt */
	warmth = strcmp (kind, "heat") != 0 && strcmp (kind, "age") != 0 ? _lrg_substance_bench_get_warmth (self, kind, substance, &melts) : NAN;
	if (warmth > melts || (isfinite (melts) && strcmp (kind, "soak") == 0))
	{
		g_autofree gchar *at = _lrg_substance_say (melts, "K");
		g_autofree gchar *is = _lrg_substance_say (lrg_substance_bench_get_number (self, kind, "temperature"), "K");

		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "%s melts at %s: at %s there is nothing left to test. Say a lower temperature.",
		             lrg_substance_get_title (substance), at, is);
		return NULL;
	}
	test = lrg_substance_test_new (kind, substance);
	done = do_test (self, kind, substance, test, &local);
	/* half a test is none, whatever it says itself */
	if (g_cancellable_set_error_if_cancelled (self->cancellable, error))
		return NULL;
	if (!done)
	{
		if (local == NULL)
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s cannot be tested that way", lrg_substance_get_title (substance));
		else
			g_propagate_error (error, g_steal_pointer (&local));
		return NULL;
	}
	if (isfinite (melts) && lrg_substance_test_get_sentence (test) != NULL)
	{
		g_autofree gchar *at = _lrg_substance_say (melts, "K");
		g_autofree gchar *is = _lrg_substance_say (warmth, "K");
		g_autofree gchar *all = g_strdup_printf ("%s (At %s, for it melts at %s.)", lrg_substance_test_get_sentence (test), is, at);

		lrg_substance_test_set_sentence (test, all, lrg_substance_test_get_held (test));
	}
	return g_steal_pointer (&test);
}

/* ==========================================================================
 * How much hangs on a guess
 * ========================================================================== */

LrgSubstanceDoubt *
lrg_substance_doubt_copy (const LrgSubstanceDoubt *self)
{
	LrgSubstanceDoubt *copy;

	g_return_val_if_fail (self != NULL, NULL);
	copy = g_new0 (LrgSubstanceDoubt, 1);
	copy->property = g_strdup (self->property);
	copy->kind = g_strdup (self->kind);
	copy->number = g_strdup (self->number);
	copy->effect = self->effect;
	return copy;
}

void
lrg_substance_doubt_free (LrgSubstanceDoubt *self)
{
	if (self == NULL)
		return;
	g_free (self->property);
	g_free (self->kind);
	g_free (self->number);
	g_free (self);
}

G_DEFINE_BOXED_TYPE (LrgSubstanceDoubt, lrg_substance_doubt, lrg_substance_doubt_copy, lrg_substance_doubt_free)

/* the largest share by which a number of @after is another one than before */
static gdouble
compare_tests (LrgSubstanceTest  *before,
               LrgSubstanceTest  *after,
               gchar            **out_number)
{
	g_auto(GStrv) names = lrg_substance_test_list_numbers (before);
	gdouble       most = 0.0;
	guint         i;

	for (i = 0; names[i] != NULL; i++)
	{
		const gdouble a = lrg_substance_test_get_number (before, names[i]);
		const gdouble b = lrg_substance_test_get_number (after, names[i]);
		gdouble       change;

		if (!isfinite (a) || !isfinite (b) || (fabs (a) < 1e-12 && fabs (b) < 1e-12))
			continue;
		change = MIN (fabs (b - a) / MAX (fabs (a), 0.5 * fabs (b)), 1.0);
		if (change > most)
		{
			most = change;
			g_set_str (out_number, names[i]);
		}
	}
	return most;
}

static gint
by_effect (gconstpointer a,
           gconstpointer b)
{
	const LrgSubstanceDoubt *x = *(LrgSubstanceDoubt *const *) a;
	const LrgSubstanceDoubt *y = *(LrgSubstanceDoubt *const *) b;

	return x->effect > y->effect ? -1 : x->effect < y->effect ? 1 : strcmp (x->property, y->property);
}

void
lrg_substance_bench_set_patience (LrgSubstanceBench *self,
                                  gdouble            seconds)
{
	g_return_if_fail (LRG_IS_SUBSTANCE_BENCH (self));
	g_return_if_fail (seconds >= 0.0);
	self->patience = seconds;
}

gboolean
lrg_substance_bench_get_complete (LrgSubstanceBench *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_BENCH (self), TRUE);
	return self->complete;
}

/* Whether there is time for one test more; otherwise the search is no longer complete. */
static gboolean
has_time (LrgSubstanceBench *self,
          gint64             begun)
{
	if (self->complete && lrg_substance_bench_is_cancelled (self))
		self->complete = FALSE;
	if (self->complete && (gdouble) (g_get_monotonic_time () - begun) * 1e-6 >= self->patience)
		self->complete = FALSE;
	return self->complete;
}

GPtrArray *
lrg_substance_bench_find_doubts (LrgSubstanceBench *self,
                                 LrgSubstance      *substance,
                                 const gchar       *kind)
{
	g_autoptr(GPtrArray) tests = g_ptr_array_new_with_free_func (g_object_unref);
	g_auto(GStrv)        all = NULL;
	const gint64         begun = g_get_monotonic_time ();
	GPtrArray           *out;
	guint                i;
	guint                k;
	guint                way;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_BENCH (self) && LRG_IS_SUBSTANCE (substance), NULL);
	out = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_substance_doubt_free);
	all = lrg_substance_test_list_kinds ();
	self->complete = TRUE;
	for (i = 0; all[i] != NULL && has_time (self, begun); i++)
	{
		LrgSubstanceTest *test = kind == NULL || strcmp (kind, all[i]) == 0 ? lrg_substance_bench_run (self, all[i], substance, NULL) : NULL;

		if (test != NULL)
			g_ptr_array_add (tests, test);
	}
	for (i = 1; i <= lrg_substance_property_get_count () && self->complete; i++)
	{
		const LrgSubstanceProperty  *property = lrg_substance_property_get (i);
		const gdouble                value = lrg_substance_get (substance, i);
		g_autoptr(LrgSubstanceDoubt) doubt = NULL;

		if (property->kind != LRG_SUBSTANCE_KIND_NUMBER || property->worked_out || !lrg_substance_is_guess (substance, i) || !isfinite (value) || value == 0.0)
			continue;
		doubt = g_new0 (LrgSubstanceDoubt, 1);
		for (way = 0; way < 2; way++)
		{
			const gdouble           other = strcmp (property->unit, "K") == 0 ? value + (way == 0 ? -20.0 : 20.0) : value * (way == 0 ? 0.8 : 1.2);
			gchar                   text[G_ASCII_DTOSTR_BUF_SIZE];
			g_autoptr(LrgSubstance) tried = NULL;

			g_ascii_dtostr (text, sizeof text, CLAMP (other, property->minimum, property->maximum));
			tried = _lrg_substance_new_with (substance, property->name, text);

			for (k = 0; tried != NULL && k < tests->len && has_time (self, begun); k++)
			{
				LrgSubstanceTest           *before = g_ptr_array_index (tests, k);
				g_autoptr(LrgSubstanceTest) after = lrg_substance_bench_run (self, lrg_substance_test_get_kind (before), tried, NULL);
				g_autofree gchar           *number = NULL;
				gdouble                     effect;

				effect = after != NULL ? compare_tests (before, after, &number) : 0.0;
				if (effect <= doubt->effect + 1e-9)
					continue;
				doubt->effect = effect;
				g_set_str (&doubt->kind, lrg_substance_test_get_kind (before));
				g_set_str (&doubt->number, number);
			}
		}
		if (doubt->effect < 0.01)
			continue;
		doubt->property = g_strdup (property->name);
		g_ptr_array_add (out, g_steal_pointer (&doubt));
	}
	/* cancelled within the last test of all */
	if (lrg_substance_bench_is_cancelled (self))
		self->complete = FALSE;
	g_ptr_array_sort (out, by_effect);
	return out;
}

/* ==========================================================================
 * What was measured
 * ========================================================================== */

/* the curve of a file, read again only when it is another one */
static LrgMeasuredCurve *
curve_of (LrgSubstanceBench *self,
          const gchar       *path)
{
	g_autoptr(GFile)     file = g_file_new_for_path (path);
	g_autoptr(GFileInfo) info = g_file_query_info (file, G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC "," G_FILE_ATTRIBUTE_STANDARD_SIZE,
	                                               G_FILE_QUERY_INFO_NONE, NULL, NULL);
	g_autoptr(GError)    error = NULL;
	Read                *read = g_hash_table_lookup (self->files, path);
	gint64               changed;

	if (info == NULL)
		return NULL;
	changed = (gint64) g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED) * 1000000 +
	          g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC);
	if (read != NULL && read->changed == changed && read->size == g_file_info_get_size (info))
		return read->curve;
	read = g_new0 (Read, 1);
	read->changed = changed;
	read->size = g_file_info_get_size (info);
	read->curve = lrg_measured_curve_new_from_file (path, &error);
	if (read->curve == NULL)
		lrg_message (LRG_LOG_DOMAIN_CORE, "Materials: %s", error->message);
	g_hash_table_replace (self->files, g_strdup (path), read);
	return read->curve;
}

/* the files right in @folder; the library knows the folders */
static void
search (LrgSubstanceBench *self,
        const gchar       *folder,
        const gchar       *kind,
        GPtrArray         *out,
        guint             *most)
{
	g_autoptr(GDir) dir = g_dir_open (folder, 0, NULL);
	const gchar    *name;

	while (dir != NULL && *most > 0 && (name = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *path = NULL;
		LrgMeasuredCurve *curve;

		if (!g_str_has_suffix (name, ENDING_MEASURED))
			continue;
		(*most)--;
		path = g_build_filename (folder, name, NULL);
		curve = curve_of (self, path);
		if (curve != NULL && strcmp (lrg_measured_curve_get_kind (curve), kind) == 0 && !g_ptr_array_find (out, curve, NULL))
			g_ptr_array_add (out, g_object_ref (curve));
	}
}

GPtrArray *
lrg_substance_bench_find_curves (LrgSubstanceBench *self,
                                 const gchar       *kind,
                                 LrgSubstance      *substance)
{
	g_autoptr(GPtrArray) found = NULL;
	g_auto(GStrv)        folders = NULL;
	const gchar *const  *lineage;
	GPtrArray           *out;
	guint                most = MOST_FILES;
	guint                i;
	guint                k;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_BENCH (self) && kind != NULL && LRG_IS_SUBSTANCE (substance), NULL);
	out = g_ptr_array_new_with_free_func (g_object_unref);
	found = g_ptr_array_new_with_free_func (g_object_unref);
	folders = _lrg_substance_library_list_searched (lrg_substance_library_get_default ());
	for (i = 0; folders[i] != NULL; i++)
		search (self, folders[i], kind, found, &most);
	/* the nearest relation first; the class, which is the last, is none */
	lineage = lrg_substance_get_lineage (substance);
	for (i = 0; lineage[i] != NULL && (i == 0 || lineage[i + 1] != NULL); i++)
		for (k = 0; k < found->len; k++)
			if (strcmp (lrg_measured_curve_get_material (g_ptr_array_index (found, k)), lineage[i]) == 0 &&
			    !g_ptr_array_find (out, g_ptr_array_index (found, k), NULL))
				g_ptr_array_add (out, g_object_ref (g_ptr_array_index (found, k)));
	return out;
}

gint
_lrg_substance_bench_match (LrgSubstanceTest *test,
                            LrgMeasuredCurve *curve,
                            gdouble          *out_scale)
{
	const gchar  *names[2];
	const gchar  *units[2];
	SubstanceUnit theirs[2];
	guint         n;
	guint         i;
	guint         k;

	(void) lrg_measured_curve_get_points (curve, &n, &names[0], &units[0], &names[1], &units[1]);
	for (k = 0; k < 2; k++)
		if (!_lrg_substance_unit_parse (units[k], &theirs[k], NULL))
			return -1;
	for (i = 0; i < lrg_substance_test_get_n_curves (test); i++)
	{
		const gchar  *ours_names[2];
		const gchar  *ours_units[2];
		SubstanceUnit ours[2];
		gboolean      fits = TRUE;

		(void) lrg_substance_test_describe_curve (test, i, &ours_names[0], &ours_units[0], &ours_names[1], &ours_units[1]);
		for (k = 0; fits && k < 2; k++)
			fits = strcmp (names[k], ours_names[k]) == 0 && _lrg_substance_unit_parse (ours_units[k], &ours[k], NULL) &&
			       memcmp (ours[k].dims, theirs[k].dims, sizeof ours[k].dims) == 0;
		if (!fits)
			continue;
		/* x and y of the file times the first and third, plus the second and fourth */
		for (k = 0; k < 2; k++)
		{
			out_scale[2 * k] = theirs[k].factor / ours[k].factor;
			out_scale[2 * k + 1] = (theirs[k].offset - ours[k].offset) / ours[k].factor;
		}
		return (gint) i;
	}
	return -1;
}

gdouble
lrg_substance_bench_compare (LrgSubstanceBench *self,
                             LrgSubstanceTest  *test,
                             LrgMeasuredCurve  *curve)
{
	const LrgSubstancePoint *points;
	const LrgSubstancePoint *ours;
	gdouble                  scale[4];
	gdouble                  sum = 0.0;
	gdouble                  most = 0.0;
	guint                    n_ours;
	guint                    n;
	guint                    used = 0;
	guint                    i;
	gint                     which;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_BENCH (self), NAN);
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (test) && LRG_IS_MEASURED_CURVE (curve), NAN);
	which = _lrg_substance_bench_match (test, curve, scale);
	if (which < 0)
		return NAN;
	ours = lrg_substance_test_get_curve (test, (guint) which, &n_ours);
	points = lrg_measured_curve_get_points (curve, &n, NULL, NULL, NULL, NULL);
	for (i = 0; i < n; i++)
	{
		const gdouble y = points[i].y * scale[2] + scale[3];
		const gdouble here = _lrg_substance_points_read (ours, n_ours, points[i].x * scale[0] + scale[1]);

		most = MAX (most, fabs (y));
		if (!isfinite (here))
			continue;
		sum += fabs (here - y);
		used++;
	}
	return used > 0 && most > 0.0 ? sum / used / most : NAN;
}

/* ==========================================================================
 * The report
 * ========================================================================== */

static const gchar *
origin_word (LrgSubstance *substance,
             guint         property)
{
	switch (lrg_substance_get_origin (substance, property))
	{
	case LRG_SUBSTANCE_ORIGIN_GIVEN: return "given";
	case LRG_SUBSTANCE_ORIGIN_TAKEN_OVER: return "taken over";
	case LRG_SUBSTANCE_ORIGIN_WORKED_OUT: return "worked out";
	case LRG_SUBSTANCE_ORIGIN_GUESSED: return "usual";
	case LRG_SUBSTANCE_ORIGIN_UNKNOWN:
	default: return "";
	}
}

/* what breaks a table of org */
static gchar *
in_table (const gchar *text)
{
	gchar *copy = g_strdup (text != NULL ? text : "");

	g_strdelimit (copy, "|\n", '/');
	return copy;
}

gchar *
lrg_substance_bench_report (LrgSubstanceBench *self,
                            LrgSubstance      *substance)
{
	GString             *out;
	g_auto(GStrv)        kinds = NULL;
	g_autoptr(GPtrArray) doubts = NULL;
	g_autofree gchar    *path = NULL;
	const gchar *const  *lineage;
	guint                i;
	guint                k;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_BENCH (self) && LRG_IS_SUBSTANCE (substance), NULL);
	out = g_string_new (NULL);
	path = lrg_substance_get_path (substance);
	lineage = lrg_substance_get_lineage (substance);
	g_string_append_printf (out, "* %s\n=%s=", lrg_substance_get_title (substance), lrg_substance_get_name (substance));
	for (i = 1; lineage[i] != NULL; i++)
		g_string_append_printf (out, "%s=%s=", lineage[i + 1] == NULL ? ", a kind of " : ", based on ", lineage[i]);
	g_string_append_printf (out, "%s%s\n\n** Tests\n", path != NULL ? "; " : "", path != NULL ? path : "");
	kinds = lrg_substance_test_list_kinds ();
	for (i = 0; kinds[i] != NULL && !lrg_substance_bench_is_cancelled (self); i++)
	{
		g_autoptr(GError)           error = NULL;
		g_autoptr(LrgSubstanceTest) test = lrg_substance_bench_run (self, kinds[i], substance, &error);
		g_autoptr(GPtrArray)        curves = NULL;
		g_auto(GStrv)               options = lrg_substance_test_list_options (kinds[i]);
		g_auto(GStrv)               numbers = NULL;

		g_string_append_printf (out, "*** %s\n", lrg_substance_test_describe_kind (kinds[i], NULL));
		g_string_append (out, "With ");
		for (k = 0; options[k] != NULL; k++)
		{
			g_autofree gchar *word = lrg_substance_bench_get_word (self, kinds[i], options[k]);

			g_string_append_printf (out, "%s%s %s", k > 0 ? ", " : "", options[k], word);
		}
		g_string_append (out, ".\n\n");
		if (test == NULL)
		{
			g_string_append_printf (out, "Not tested: %s\n\n", error->message);
			continue;
		}
		g_string_append_printf (out, "%s\n\n", lrg_substance_test_get_sentence (test));
		numbers = lrg_substance_test_list_numbers (test);
		g_string_append (out, "| Number | Value | |\n|--------+-------+-|\n");
		for (k = 0; numbers[k] != NULL; k++)
		{
			const gchar      *meaning;
			g_autofree gchar *text = lrg_substance_test_describe_number (test, numbers[k], NULL, &meaning);
			g_autofree gchar *what = in_table (meaning);

			g_string_append_printf (out, "| =%s= | %s | %s |\n", numbers[k], text, what);
		}
		g_string_append_c (out, '\n');
		curves = lrg_substance_bench_find_curves (self, kinds[i], substance);
		for (k = 0; k < curves->len; k++)
		{
			LrgMeasuredCurve *curve = g_ptr_array_index (curves, k);
			const gdouble     apart = lrg_substance_bench_compare (self, test, curve);

			g_string_append_printf (out, "- Measured: %s (%s)", lrg_measured_curve_get_title (curve), lrg_measured_curve_get_source (curve));
			if (isfinite (apart))
				g_string_append_printf (out, "; the curve here is %.0f %% off, on the mean", 100.0 * apart);
			g_string_append (out, k + 1 == curves->len ? "\n\n" : "\n");
		}
	}
	g_string_append (out, "** Only guessed, and it matters\n");
	doubts = lrg_substance_bench_find_doubts (self, substance, NULL);
	if (!self->complete && lrg_substance_bench_is_cancelled (self))
		g_string_append (out, "The search was stopped: guesses that are not listed here may matter too.\n\n");
	else if (!self->complete)
		g_string_append_printf (out, "The search was stopped after %.3g s: guesses that are not listed here may matter too.\n\n", self->patience);
	if (doubts->len == 0 && self->complete)
		g_string_append (out, "Nothing: no test hangs on a guess.\n\n");
	if (doubts->len > 0)
	{
		g_string_append (out, "What changes when the guess is a fifth larger or smaller (a temperature by 20 degrees), the worst first.\n\n| Property | Value | Changes | By |\n|----------+-------+---------+----|\n");
		for (i = 0; i < doubts->len; i++)
		{
			const LrgSubstanceDoubt *doubt = g_ptr_array_index (doubts, i);
			g_autofree gchar        *value = _lrg_substance_say (lrg_substance_get (substance, lrg_substance_property_find (doubt->property)),
			                                                     lrg_substance_property_get (lrg_substance_property_find (doubt->property))->unit);

			g_string_append_printf (out, "| =%s= | %s | %s of =%s= | %.0f %% |\n", doubt->property, value, doubt->number, doubt->kind, 100.0 * doubt->effect);
		}
		g_string_append_c (out, '\n');
	}
	g_string_append (out, "** Numbers\n| Property | Value | | Where from |\n|----------+-------+-+------------|\n");
	for (i = 1; i <= lrg_substance_property_get_count (); i++)
	{
		const LrgSubstanceProperty *property = lrg_substance_property_get (i);
		g_autofree gchar           *value = NULL;
		g_autofree gchar           *source = NULL;
		gfloat                      color[4];

		if (lrg_substance_get_origin (substance, i) == LRG_SUBSTANCE_ORIGIN_UNKNOWN)
			continue;
		if (lrg_substance_get_text (substance, i) != NULL)
			value = in_table (lrg_substance_get_text (substance, i));
		else if (lrg_substance_get_color (substance, i, color))
			value = g_strdup_printf ("#%02x%02x%02x", (guint) (color[0] * 255.0f + 0.5f), (guint) (color[1] * 255.0f + 0.5f), (guint) (color[2] * 255.0f + 0.5f));
		else
			value = lrg_substance_format_number (lrg_substance_get (substance, i), property->unit);
		source = in_table (lrg_substance_get_source (substance, i));
		g_string_append_printf (out, "| =%s= | %s | %s | %s%s%s |\n", property->name, value, lrg_substance_is_guess (substance, i) ? "guess" : "",
		                        origin_word (substance, i), *source != '\0' ? ": " : "", source);
	}
	return g_string_free (out, FALSE);
}
