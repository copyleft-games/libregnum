/* lrg-stuff.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgStuff.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-condition-kinds.h"
#include "lrg-laminate.h"
#include "lrg-layers.h"
#include "lrg-make-private.h"
#include "lrg-stuff.h"

typedef struct
{
	gatomicrefcount     refs;
	LrgSubstanceAskFunc ask;
	gpointer            substance;
	GDestroyNotify      destroy;
} Source;

typedef struct
{
	GQuark  name;
	gdouble value;
} Number;

struct _LrgStuff
{
	Source  *source;                /* shared by copies; NULL: only @numbers */
	GArray  *numbers;               /* Number; NULL: none */
	gdouble  temperature;
	gdouble  wetness;
	gdouble  loss;
	gdouble  rot;
	gdouble  rate;
};

G_DEFINE_BOXED_TYPE (LrgStuff, lrg_stuff, lrg_stuff_copy, lrg_stuff_free)

LrgStuff *
lrg_stuff_new (void)
{
	LrgStuff *self = g_new0 (LrgStuff, 1);

	self->temperature = 293.15;
	return self;
}

LrgStuff *
lrg_stuff_new_asking (LrgSubstanceAskFunc ask,
                      gpointer            substance,
                      GDestroyNotify      destroy)
{
	LrgStuff *self = lrg_stuff_new ();

	if (ask != NULL)
	{
		self->source = g_new0 (Source, 1);
		g_atomic_ref_count_init (&self->source->refs);
		self->source->ask = ask;
		self->source->substance = substance;
		self->source->destroy = destroy;
	}
	return self;
}

LrgStuff *
lrg_stuff_copy (const LrgStuff *self)
{
	LrgStuff *copy;

	g_return_val_if_fail (self != NULL, NULL);
	copy = g_new (LrgStuff, 1);
	*copy = *self;
	if (copy->source != NULL)
		g_atomic_ref_count_inc (&copy->source->refs);
	if (copy->numbers != NULL)
		copy->numbers = g_array_copy (self->numbers);
	return copy;
}

void
lrg_stuff_free (LrgStuff *self)
{
	if (self == NULL)
		return;
	if (self->source != NULL && g_atomic_ref_count_dec (&self->source->refs))
	{
		if (self->source->destroy != NULL)
			self->source->destroy (self->source->substance);
		g_free (self->source);
	}
	g_clear_pointer (&self->numbers, g_array_unref);
	g_free (self);
}

void
lrg_stuff_set_number (LrgStuff    *self,
                      const gchar *property,
                      gdouble      value)
{
	Number number;
	guint  i;

	g_return_if_fail (self != NULL && property != NULL);
	number.name = g_quark_from_string (property);
	number.value = value;
	if (self->numbers == NULL)
		self->numbers = g_array_new (FALSE, FALSE, sizeof (Number));
	for (i = 0; i < self->numbers->len; i++)
		if (g_array_index (self->numbers, Number, i).name == number.name)
		{
			if (isfinite (value))
				g_array_index (self->numbers, Number, i).value = value;
			else
				g_array_remove_index_fast (self->numbers, i);
			return;
		}
	if (isfinite (value))
		g_array_append_val (self->numbers, number);
}

gdouble
_lrg_stuff_ask_at (const LrgStuff *self,
                   const gchar    *property,
                   gdouble         temperature,
                   gdouble         wetness,
                   gdouble         rate)
{
	guint i;

	if (self->numbers != NULL)
	{
		const GQuark name = g_quark_try_string (property);

		for (i = 0; name != 0 && i < self->numbers->len; i++)
			if (g_array_index (self->numbers, Number, i).name == name)
				return g_array_index (self->numbers, Number, i).value;
	}
	return self->source != NULL ? self->source->ask (self->source->substance, property, temperature, wetness, rate) : NAN;
}

/* What rot takes: a share of all that holds. */
static gdouble
rotten (const LrgStuff *self,
        const gchar    *property,
        gdouble         x)
{
	static const gchar *const holds[] = { "tensile-strength", "yield-strength", "compressive-strength", "shear-strength", "bending-strength", "hardness", "toughness", NULL };

	return self->rot > 0.0 && g_strv_contains (holds, property) ? x * (1.0 - self->rot) : x;
}

gdouble
lrg_stuff_ask (const LrgStuff *self,
               const gchar    *property)
{
	g_return_val_if_fail (self != NULL && property != NULL, NAN);
	return rotten (self, property, _lrg_stuff_ask_at (self, property, self->temperature, self->wetness, self->rate));
}

gdouble
_lrg_stuff_get_change (const LrgStuff *self,
                       const gchar    *property)
{
	const gdouble now = lrg_stuff_ask (self, property);
	const gdouble usual = _lrg_stuff_ask_at (self, property, 293.15, 0.0, 0.0);

	return isfinite (now) && usual > 0.0 && isfinite (usual) ? make_within (now / usual, 0.0, 100.0) : 1.0;
}

gdouble
lrg_stuff_ask_or (const LrgStuff *self,
                  const gchar    *property,
                  gdouble         otherwise)
{
	const gdouble value = self != NULL ? lrg_stuff_ask (self, property) : NAN;

	return isfinite (value) ? value : otherwise;
}

void
lrg_stuff_set_state (LrgStuff *self,
                     gdouble   temperature,
                     gdouble   wetness,
                     gdouble   loss)
{
	g_return_if_fail (self != NULL);
	if (isfinite (temperature) && temperature >= 0.0)
		self->temperature = temperature;
	if (isfinite (wetness) && wetness >= 0.0)
		self->wetness = wetness;
	if (isfinite (loss) && loss >= 0.0)
		self->loss = loss;
}

void
lrg_stuff_get_state (const LrgStuff *self,
                     gdouble        *out_temperature,
                     gdouble        *out_wetness,
                     gdouble        *out_loss)
{
	g_return_if_fail (self != NULL);
	if (out_temperature != NULL)
		*out_temperature = self->temperature;
	if (out_wetness != NULL)
		*out_wetness = self->wetness;
	if (out_loss != NULL)
		*out_loss = self->loss;
}

void
lrg_stuff_set_rot (LrgStuff *self,
                   gdouble   rot)
{
	g_return_if_fail (self != NULL);
	if (isfinite (rot))
		self->rot = CLAMP (rot, 0.0, 1.0);
}

gdouble
lrg_stuff_get_rot (const LrgStuff *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return self->rot;
}

void
lrg_stuff_set_rate (LrgStuff *self,
                    gdouble   rate)
{
	g_return_if_fail (self != NULL);
	if (isfinite (rate) && rate >= 0.0)
		self->rate = rate;
}

void
lrg_stuff_set_condition (LrgStuff           *self,
                         LrgConditionKinds  *kinds,
                         const LrgCondition *condition,
                         gdouble             thickness)
{
	/* deep enough that nothing goes through */
	const gdouble deep = 1000.0;
	gdouble       density;
	gint          channel;

	g_return_if_fail (self != NULL && kinds != NULL && condition != NULL);
	channel = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_TEMPERATURE);
	lrg_stuff_set_state (self, channel >= 0 ? lrg_condition_get (condition, (guint) channel) : NAN, NAN,
	                     deep - lrg_condition_get_thickness (condition, deep, -1));
	channel = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_WATER);
	density = lrg_stuff_ask_or (self, "density", 1000.0);
	if (channel >= 0 && thickness > 0.0 && density > 0.0)
		lrg_stuff_set_state (self, NAN, lrg_condition_get (condition, (guint) channel) / (thickness * density), NAN);
	channel = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_ROT);
	if (channel >= 0)
		lrg_stuff_set_rot (self, lrg_condition_get (condition, (guint) channel));
}

/* ==== names ==== */

typedef struct
{
	LrgStuffFindFunc find;
	gpointer         user_data;
	GDestroyNotify   destroy;
} Finder;

static gpointer
find_stuff (const gchar *name,
            gpointer     user_data)
{
	const Finder *finder = user_data;

	return finder->find (name, finder->user_data);
}

static gdouble
ask_stuff (gpointer     substance,
           const gchar *property,
           gdouble      temperature,
           gdouble      wetness,
           gdouble      rate)
{
	return _lrg_stuff_ask_at (substance, property, temperature, wetness, rate);
}

static void
free_finder (gpointer data)
{
	Finder *finder = data;

	if (finder->destroy != NULL)
		finder->destroy (finder->user_data);
	g_free (finder);
}

/* There is one place where names are looked up: that of the layers. */
void
lrg_stuff_set_finder (LrgStuffFindFunc find,
                      gpointer         user_data,
                      GDestroyNotify   destroy)
{
	Finder *finder;

	if (find == NULL)
	{
		lrg_layers_set_finder (NULL, NULL, NULL, NULL, NULL);
		return;
	}
	finder = g_new (Finder, 1);
	finder->find = find;
	finder->user_data = user_data;
	finder->destroy = destroy;
	lrg_layers_set_finder (find_stuff, ask_stuff, (GDestroyNotify) lrg_stuff_free, finder, free_finder);
}

LrgStuff *
lrg_stuff_find (const gchar *name)
{
	LrgSubstanceAskFunc ask;
	GDestroyNotify      release;
	gpointer            found;

	if (name == NULL || *name == '\0')
		return NULL;
	if (strpbrk (name, " ,") != NULL)
	{
		/* a list of layers: "oak 3 mm, cardboard 30 mm, oak 3 mm" */
		g_autoptr(LrgLayers)   layers = lrg_layers_new_from_text (name, NULL);
		g_autoptr(LrgLaminate) laminate = NULL;
		guint                  i;

		if (layers == NULL)
			return NULL;
		for (i = 0; i < lrg_layers_get_n (layers); i++)
			if (!lrg_layers_is_known (layers, i))
				return NULL;
		laminate = lrg_laminate_new_from_layers (layers, 0.0);
		return lrg_laminate_get_stuff (laminate);
	}
	found = _lrg_layers_find (name, &ask, &release);
	return found != NULL ? lrg_stuff_new_asking (ask, found, release) : NULL;
}
