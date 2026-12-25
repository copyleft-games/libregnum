/* lrg-substance-pair.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two materials that touch, and the files that say what is known of them.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-substance-private.h"

/* ==========================================================================
 * What files say
 * ========================================================================== */

struct _SubstanceExceptions
{
	gint        ref_count;
	GHashTable *all;       /* "ice\nmetal", the two in order -> GPtrArray of SubstanceValue */
};

static void
free_exception (gpointer data)
{
	_lrg_substance_value_clear (data);
	g_free (data);
}

static gchar *
key_of (const gchar *a,
        const gchar *b)
{
	return strcmp (a, b) <= 0 ? g_strconcat (a, "\n", b, NULL) : g_strconcat (b, "\n", a, NULL);
}

SubstanceExceptions *
_lrg_substance_exceptions_new (GPtrArray *docs,
                               GPtrArray *problems)
{
	SubstanceExceptions *self = g_new0 (SubstanceExceptions, 1);
	guint                d;
	guint                i;
	guint                k;

	self->ref_count = 1;
	self->all = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_ptr_array_unref);
	for (d = 0; d < docs->len; d++)
	{
		const SubstanceDoc *doc = g_ptr_array_index (docs, d);

		for (i = 0; i < doc->pairs->len; i++)
		{
			const SubstancePairDoc *pair = g_ptr_array_index (doc->pairs, i);
			g_autofree gchar       *key = key_of (pair->first, pair->second);
			GPtrArray              *list = g_hash_table_lookup (self->all, key);

			if (list == NULL)
			{
				list = g_ptr_array_new_with_free_func (free_exception);
				g_hash_table_insert (self->all, g_steal_pointer (&key), list);
			}
			for (k = 0; k < pair->entries->len; k++)
			{
				const SubstanceEntry *entry = g_ptr_array_index (pair->entries, k);
				SubstanceValue       *v = g_new0 (SubstanceValue, 1);
				GError               *error = NULL;

				if (_lrg_substance_value_init (v, entry, NULL, pair->path, &error) && v->rule == NULL)
				{
					/* files that are searched first come first */
					v->origin = LRG_SUBSTANCE_ORIGIN_GIVEN;
					g_ptr_array_add (list, v);
					continue;
				}
				g_ptr_array_add (problems, error != NULL ? g_strdup (error->message)
				                                         : g_strdup_printf ("%s:%u: %s: a pair has no rules", pair->path, entry->line, entry->name));
				g_clear_error (&error);
				free_exception (v);
			}
		}
	}
	return self;
}

SubstanceExceptions *
_lrg_substance_exceptions_ref (SubstanceExceptions *self)
{
	g_atomic_int_inc (&self->ref_count);
	return self;
}

void
_lrg_substance_exceptions_unref (SubstanceExceptions *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test (&self->ref_count))
		return;
	g_hash_table_unref (self->all);
	g_free (self);
}

const SubstanceValue *
_lrg_substance_exceptions_find (const SubstanceExceptions *self,
                                const gchar * const       *first,
                                const gchar * const       *second,
                                guint                      property)
{
	const guint n = g_strv_length ((gchar **) first);
	const guint m = g_strv_length ((gchar **) second);
	guint       steps;
	guint       i;
	guint       k;

	if (g_hash_table_size (self->all) == 0)
		return NULL;
	/* the fewest steps up both families together: "oak on ice" before "wood on ice" */
	for (steps = 0; steps + 1 < n + m; steps++)
		for (i = 0; i <= steps && i < n; i++)
		{
			g_autofree gchar *key = NULL;
			GPtrArray        *list;

			if (steps - i >= m)
				continue;
			key = key_of (first[i], second[steps - i]);
			list = g_hash_table_lookup (self->all, key);
			for (k = 0; list != NULL && k < list->len; k++)
				if (((SubstanceValue *) g_ptr_array_index (list, k))->property == property)
					return g_ptr_array_index (list, k);
		}
	return NULL;
}

/* ==========================================================================
 * The pair
 * ========================================================================== */

enum
{
	FRICTION,
	FRICTION_WET,
	FRICTION_AT_REST,
	WEAR,
	HARDNESS,
	POTENTIAL,
	RESISTIVITY,
	WATER_ANGLE,
	APOLAR,
	N_NEEDED
};

static const gchar *const needed[N_NEEDED] = {
	"friction", "friction-wet", "friction-at-rest", "wear", "hardness", "electrode-potential", "resistivity", "water-angle", "surface-energy-apolar"
};

struct _LrgSubstancePair
{
	gint                  ref_count;
	LrgSubstance         *two[2];
	SubstanceExceptions  *exceptions;
	guint                 handles[N_NEEDED];
	const SubstanceValue *friction;           /* of @exceptions, nullable, as those below */
	const SubstanceValue *friction_wet;
	const SubstanceValue *friction_at_rest;
	gchar               **lineage[2];
};

G_DEFINE_BOXED_TYPE (LrgSubstancePair, lrg_substance_pair, lrg_substance_pair_ref, lrg_substance_pair_unref)

LrgSubstancePair *
_lrg_substance_pair_new (LrgSubstance        *first,
                         LrgSubstance        *second,
                         SubstanceExceptions *exceptions)
{
	LrgSubstancePair *self = g_new0 (LrgSubstancePair, 1);
	guint             i;

	self->ref_count = 1;
	self->two[0] = g_object_ref (first);
	self->two[1] = g_object_ref (second);
	self->exceptions = exceptions;
	for (i = 0; i < 2; i++)
		self->lineage[i] = g_strdupv ((gchar **) lrg_substance_get_lineage (self->two[i]));
	for (i = 0; i < N_NEEDED; i++)
		self->handles[i] = lrg_substance_property_find (needed[i]);
#define FIND(which) _lrg_substance_exceptions_find (exceptions, (const gchar * const *) self->lineage[0], \
	                                                (const gchar * const *) self->lineage[1], self->handles[which])
	self->friction = FIND (FRICTION);
	self->friction_wet = FIND (FRICTION_WET);
	self->friction_at_rest = FIND (FRICTION_AT_REST);
#undef FIND
	return self;
}

LrgSubstancePair *
lrg_substance_pair_ref (LrgSubstancePair *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	g_atomic_int_inc (&self->ref_count);
	return self;
}

void
lrg_substance_pair_unref (LrgSubstancePair *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test (&self->ref_count))
		return;
	g_object_unref (self->two[0]);
	g_object_unref (self->two[1]);
	g_strfreev (self->lineage[0]);
	g_strfreev (self->lineage[1]);
	_lrg_substance_exceptions_unref (self->exceptions);
	g_free (self);
}

/* The number of one of the two. */
static gdouble
of (LrgSubstancePair *self,
    guint             which,
    guint             what,
    gdouble           temperature)
{
	return lrg_substance_get_at (self->two[which], self->handles[what], temperature, NAN, NAN);
}

static gdouble
exception_at (const SubstanceValue *v,
              gdouble               temperature)
{
	const gdouble at[SUBSTANCE_AXES] = { temperature, NAN, NAN, NAN };

	return v->base * _lrg_substance_value_curves (v, at);
}

gdouble
lrg_substance_pair_get_friction (LrgSubstancePair *self,
                                 gdouble           wet,
                                 gdouble           temperature)
{
	gdouble dry[2];
	gdouble damp[2];
	gdouble a;
	gdouble b;
	guint   i;

	g_return_val_if_fail (self != NULL, NAN);
	for (i = 0; i < 2; i++)
	{
		dry[i] = of (self, i, FRICTION, temperature);
		damp[i] = of (self, i, FRICTION_WET, temperature);
	}
	a = self->friction != NULL ? exception_at (self->friction, temperature) : MIN (dry[0], dry[1]);
	if (self->friction_wet != NULL)
		b = exception_at (self->friction_wet, temperature);
	else if (self->friction != NULL)
		/* it loses in the wet what the one that loses more does */
		b = a * MIN (dry[0] > 0.0 ? damp[0] / dry[0] : 1.0, dry[1] > 0.0 ? damp[1] / dry[1] : 1.0);
	else
		b = MIN (damp[0], damp[1]);
	return a + (wet > 0.0 ? MIN (wet, 1.0) : 0.0) * (b - a);
}

gdouble
lrg_substance_pair_get_friction_at_rest (LrgSubstancePair *self,
                                         gdouble           wet,
                                         gdouble           temperature)
{
	const gdouble sliding = lrg_substance_pair_get_friction (self, wet, temperature);
	gdouble       more = 1.0;
	guint         softer;

	if (self->friction_at_rest != NULL)
	{
		const gdouble dry = lrg_substance_pair_get_friction (self, 0.0, temperature);

		more = dry > 0.0 ? exception_at (self->friction_at_rest, temperature) / dry : 1.0;
	}
	else if (self->friction != NULL)
		/* what a file says of this pair, and nothing of rest: as for anything */
		more = 1.2;
	else
	{
		softer = of (self, 0, FRICTION, temperature) <= of (self, 1, FRICTION, temperature) ? 0 : 1;
		if (of (self, softer, FRICTION, temperature) > 0.0)
			more = of (self, softer, FRICTION_AT_REST, temperature) / of (self, softer, FRICTION, temperature);
	}
	return sliding * (more > 1.0 ? more : 1.0);
}

gdouble
lrg_substance_pair_get_wear (LrgSubstancePair *self,
                             gboolean          second)
{
	const guint which = second ? 1 : 0;
	gdouble     own;
	gdouble     other;
	gdouble     rate;

	g_return_val_if_fail (self != NULL, NAN);
	own = of (self, which, HARDNESS, NAN);
	other = of (self, 1 - which, HARDNESS, NAN);
	rate = of (self, which, WEAR, NAN) / own;
	return other < own ? rate * other / own : rate;
}

/* The roots of the two parts of its surface energy. */
static void
surface_of (LrgSubstancePair *self,
            guint             which,
            gdouble          *out_apolar,
            gdouble          *out_polar)
{
	const gdouble angle = of (self, which, WATER_ANGLE, NAN);
	const gdouble apolar = sqrt (of (self, which, APOLAR, NAN));
	const gdouble polar = (0.0364 * (1.0 + cos (angle * G_PI / 180.0)) - apolar * sqrt (0.0218)) / sqrt (0.051);

	*out_apolar = apolar;
	*out_polar = polar < 0.0 ? 0.0 : polar;
}

gdouble
lrg_substance_pair_get_sticking (LrgSubstancePair *self)
{
	gdouble a[2];
	gdouble b[2];

	g_return_val_if_fail (self != NULL, NAN);
	surface_of (self, 0, &a[0], &a[1]);
	surface_of (self, 1, &b[0], &b[1]);
	return 2.0 * (a[0] * b[0] + a[1] * b[1]);
}

gdouble
lrg_substance_pair_get_galvanic (LrgSubstancePair *self)
{
	gdouble volts;

	g_return_val_if_fail (self != NULL, NAN);
	/* graphite, at some 1e-5 ohm m, still does it; wet wood does not */
	if (!(of (self, 0, RESISTIVITY, NAN) < 1e-2) || !(of (self, 1, RESISTIVITY, NAN) < 1e-2))
		return 0.0;
	volts = of (self, 1, POTENTIAL, NAN) - of (self, 0, POTENTIAL, NAN);
	return isnan (volts) ? 0.0 : volts;
}

gdouble
lrg_substance_pair_get (LrgSubstancePair *self,
                        guint             property)
{
	const SubstanceValue *v;

	g_return_val_if_fail (self != NULL, NAN);
	v = _lrg_substance_exceptions_find (self->exceptions, (const gchar * const *) self->lineage[0], (const gchar * const *) self->lineage[1], property);
	return v != NULL ? v->plain : NAN;
}

const gchar *
lrg_substance_pair_get_source (LrgSubstancePair *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	if (self->friction == NULL)
		return NULL;
	return self->friction->source != NULL ? self->friction->source : "a file of pairs";
}
