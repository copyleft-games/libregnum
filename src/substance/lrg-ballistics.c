/* lrg-ballistics.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>

#include "lrg-ballistics-private.h"
#include "lrg-substance-parts.h"

typedef struct
{
	const gchar *name;
	const gchar *unit;
	gdouble      real;
	gdouble      low;
	gdouble      high;
	const gchar *meaning;
} Constant;

/* "Guess" is said where nobody was found who measured it. */
static const Constant constants[N_BALLISTICS] = {
	{ "stability", "1", 30.0, 1e-3, 1e4, "of Miller's rule for the twist a bullet needs, in grains, inches and calibres (Miller 2005, as Courtney and Miller print it, arXiv 1410.5340)" },
	{ "damping", "1", 5.0, 0.0, 1e3, "how fast the air calms a swinging bullet, by the air its face sweeps and its mass (a guess: some 50 m to 1/e)" },
	{ "launch", "1", 0.01, 0.0, 1.0, "radians a bullet swings out at the muzzle of a good barrel, in the mean (a guess)" },
	{ "worn-launch", "1", 0.06, 0.0, 1.0, "the same of a barrel that is worn out (a guess)" },
	{ "side-drag", "1", 3.0, 0.1, 100.0, "drag of a bullet across its way by that of its nose, for the same area (a cylinder across 1.1, a pistol bullet some 0.35: a guess)" },
	{ "scatter", "1", 0.067, 0.0, 1.0, "share of what a bullet loses in a thing that pushes it aside, any way (fitted to 0.90 degrees of .32 behind particle board, Kerkhoff et al. 2020)" },
	{ "slant", "1", 0.1, 0.0, 1.0, "the same towards the normal of a face it goes into at a slant (a guess)" },
	{ "push-arm", "1", 0.2, 0.0, 0.5, "how far before its middle that takes hold, by its length (a guess)" },
	{ "overturn", "1", 0.5, 0.0, 10.0, "how strongly what is dense turns a bullet over, by what air as dense would do (between 0.30 and 0.73, which the necks of the wounds are)" },
	{ "lift", "1", 0.39, 0.0, 10.0, "how strongly it pushes a turned one aside, by the ram pressure on its side (fitted to 6.5 degrees of 9 mm behind 23 cm of gelatine, Mattijssen et al. 2017)" },
	{ "nose-free", "1", 1.2, 0.0, 10.0, "calibres of a bullet at its nose that bear nothing when it lies in a groove (fitted to 9 mm on abachi and ipe, Mattijssen et al. 2015)" },
	{ "planing", "1", 0.25, 0.0, 10.0, "share of the ram pressure that lifts what skims (chosen by the rule for spheres on water, 18 degrees by the root of their density, Johnson and Reid 1975)" },
	{ "rubs", "1", 0.2, 0.0, 10.0, "friction in the groove at the speed of bullets (a guess: what melts slides)" },
	{ "bears", "1", 1.3, 0.1, 100.0, "pressure the body of a bullet presses with, by its strength: 1 when nothing holds it, 3 all round (between them, so that M43 is flattened on concrete and digs no groove, as Nishshanka et al. 2021 saw)" },
	{ "stone", "1", 82.6, 0.0, 1e5, "what stone bears of something small and fast, by its strength in MPa (Frew, Hanchak, Green and Forrestal 1998, told from memory)" },
	{ "stone-power", "1", -0.544, -2.0, 2.0, "the same, its power" },
	{ "breaks-at", "1", 0.24, 1e-3, 1e3, "energy of its speed into a hard face, by volume and strength, at which a bullet begins to break up (fitted to 9 mm on floor tiles, 14.8 degrees, Nishshanka et al. 2023)" },
	{ "breaks-all", "1", 3.0, 1.0, 1e3, "times the speed for that at which nothing of it stays whole (a guess)" },
	{ "contact-arm", "1", 0.13, 0.0, 0.5, "how far before its middle a face that throws it off pushes, by the length that lies on it (fitted to M43 off mahogany at 7 degrees, across its way 17 cm behind, Nishshanka et al. 2022)" },
	{ "aside", "1", 0.02, 0.0, 1.0, "radians it leaves to the side, in the mean (a guess)" },
	{ "fragments", "1", 8.0, 0.0, 64.0, "pieces that fly on, at most" },
	{ "fragment-speed", "1", 0.6, 0.0, 1.0, "speed they fly apart with, by that into the face (a guess)" },
	{ "fragment-rise", "1", 0.08, 0.0, 1.5, "radians they rise from the face, in the mean (a guess)" },
	{ "bounces", "1", 6.0, 0.0, 32.0, "times one thing may glance off" },
	{ "whines-from", "1", 600.0, 0.0, 1e6, "radians a second from which on one hears it turn (a guess)" }
};

struct _LrgBallistics
{
	gint     ref_count;
	gboolean on;
	gdouble  factor;
	gdouble  k[N_BALLISTICS];
};

G_DEFINE_BOXED_TYPE (LrgBallistics, lrg_ballistics, lrg_ballistics_ref, lrg_ballistics_unref)

void
_lrg_ballistics_know (void)
{
	guint i;

	for (i = 0; i < N_BALLISTICS; i++)
		lrg_substance_part_register_setting (BALLISTICS_PART, constants[i].name, constants[i].unit, constants[i].real, constants[i].meaning);
}

LrgBallistics *
lrg_ballistics_new_for (GObject *thing)
{
	LrgBallistics *self = g_new0 (LrgBallistics, 1);
	guint          i;

	self->ref_count = 1;
	self->on = lrg_substance_part_is_on (thing, BALLISTICS_PART);
	self->factor = failure_sane (lrg_substance_part_get_factor (thing, BALLISTICS_PART), 0.0, 1e3);
	for (i = 0; i < N_BALLISTICS; i++)
	{
		const gdouble value = lrg_substance_part_get_setting (thing, BALLISTICS_PART, constants[i].name);

		self->k[i] = isfinite (value) ? CLAMP (value, constants[i].low, constants[i].high) : constants[i].real;
	}
	return self;
}

LrgBallistics *
lrg_ballistics_ref (LrgBallistics *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	g_atomic_int_inc (&self->ref_count);
	return self;
}

void
lrg_ballistics_unref (LrgBallistics *self)
{
	if (self != NULL && g_atomic_int_dec_and_test (&self->ref_count))
		g_free (self);
}

gboolean
lrg_ballistics_is_on (const LrgBallistics *self)
{
	return self != NULL && self->on;
}

gdouble
_lrg_ballistics_k (const LrgBallistics *self,
                   BallisticsK          k)
{
	return self != NULL ? self->k[k] : constants[k].real;
}

gdouble
_lrg_ballistics_factor (const LrgBallistics *self)
{
	return self != NULL ? self->factor : 1.0;
}

gdouble
lrg_ballistics_get_constant (const LrgBallistics *self,
                             const gchar         *name)
{
	guint i;

	g_return_val_if_fail (name != NULL, NAN);
	if (strcmp (name, "factor") == 0)
		return _lrg_ballistics_factor (self);
	for (i = 0; i < N_BALLISTICS; i++)
		if (strcmp (constants[i].name, name) == 0)
			return _lrg_ballistics_k (self, (BallisticsK) i);
	return NAN;
}

/* ==========================================================================
 * Laws of a game's own
 * ========================================================================== */

static void
law_unref (gpointer data)
{
	BallisticsLaw *law = data;

	if (!g_atomic_int_dec_and_test (&law->ref_count))
		return;
	if (law->destroy != NULL)
		law->destroy (law->user_data);
	g_free (law->name);
	g_free (law);
}

GPtrArray *
_lrg_ballistics_laws_ref (BallisticsLaws *self)
{
	GPtrArray *list;

	g_mutex_lock (&self->lock);
	list = self->laws != NULL ? g_ptr_array_ref (self->laws) : NULL;
	g_mutex_unlock (&self->lock);
	return list;
}

gboolean
_lrg_ballistics_laws_put (BallisticsLaws *self,
                          const gchar    *name,
                          GCallback       func,
                          gpointer        user_data,
                          GDestroyNotify  destroy)
{
	GPtrArray *list = g_ptr_array_new_with_free_func (law_unref);
	GPtrArray *old;
	gboolean   found = FALSE;
	guint      i;

	g_mutex_lock (&self->lock);
	old = self->laws;
	for (i = 0; old != NULL && i < old->len; i++)
	{
		BallisticsLaw *law = g_ptr_array_index (old, i);

		if (strcmp (law->name, name) == 0)
		{
			found = TRUE;
			continue;
		}
		g_atomic_int_inc (&law->ref_count);
		g_ptr_array_add (list, law);
	}
	if (func != NULL)
	{
		BallisticsLaw *law = g_new0 (BallisticsLaw, 1);

		law->ref_count = 1;
		law->name = g_strdup (name);
		law->func = func;
		law->user_data = user_data;
		law->destroy = destroy;
		g_ptr_array_add (list, law);
	}
	self->laws = list;
	g_mutex_unlock (&self->lock);
	/* the destroy function of a game may register something */
	if (old != NULL)
		g_ptr_array_unref (old);
	return found;
}

gchar **
_lrg_ballistics_laws_list (BallisticsLaws *self,
                           const gchar    *own)
{
	g_autoptr(GPtrArray) list = _lrg_ballistics_laws_ref (self);
	const guint          n = list != NULL ? list->len : 0;
	gchar              **names = g_new0 (gchar *, n + 2u);
	guint                i;

	for (i = 0; i < n; i++)
		names[i] = g_strdup (((const BallisticsLaw *) g_ptr_array_index (list, n - 1u - i))->name);
	names[n] = g_strdup (own);
	return names;
}
