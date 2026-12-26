/* lrg-ageing-law.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The laws there are.  A name keeps its slot until the program ends, so what a
 * thing went through is still its own when a law is replaced or taken away.
 */

#include "config.h"

#include <string.h>

#include "lrg-ageing-private.h"
#include "lrg-ageing-law.h"

G_DEFINE_BOXED_TYPE (LrgAgeingRate, lrg_ageing_rate, lrg_ageing_rate_copy, lrg_ageing_rate_free)

LrgAgeingRate *
lrg_ageing_rate_copy (const LrgAgeingRate *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_ageing_rate_free (LrgAgeingRate *self)
{
	g_free (self);
}

/* D = first t^b is dD/dt = b first^(1/b) D^(1 - 1/b): it depends on what there is
 * and not on when it began, D^(1/b) grows evenly, and steps add up. */
gdouble
lrg_ageing_rate_after (const LrgAgeingRate *self,
                       gdouble              amount,
                       gdouble              years)
{
	gdouble first, least, b, even, turn, left;

	g_return_val_if_fail (self != NULL, amount);
	amount = ageing_within (amount, 0.0, 1e30);
	years = ageing_within (years, 0.0, 1e12);
	first = ageing_within (self->first, 0.0, 1e30);
	least = ageing_within (self->least, 0.0, 1e30);
	b = ageing_within (ageing_or (self->slowing, 1.0), 0.05, 4.0);
	if (years <= 0.0 || (first <= 0.0 && least <= 0.0))
		return amount;
	if (first <= 0.0)
		return amount + least * years;
	if (fabs (b - 1.0) < 1e-6)
		return amount + MAX (first, least) * years;
	even = pow (first, 1.0 / b);
	if (b > 1.0 || least <= 0.0)
		return pow (pow (amount, 1.0 / b) + even * years, b);
	/* where it has become as slow as it gets */
	turn = pow (b * even / least, b / (1.0 - b));
	if (amount >= turn)
		return amount + least * years;
	left = (pow (turn, 1.0 / b) - pow (amount, 1.0 / b)) / even;
	if (years <= left)
		return pow (pow (amount, 1.0 / b) + even * years, b);
	return turn + least * (years - left);
}

/* ==========================================================================
 * The class
 * ========================================================================== */

typedef struct
{
	gchar    *name;
	gchar    *unit;
	gchar   **properties;
	gboolean  follows_amount;
} LrgAgeingLawPrivate;

G_DEFINE_TYPE_WITH_PRIVATE (LrgAgeingLaw, lrg_ageing_law, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_NAME,
	PROP_UNIT,
	PROP_PROPERTIES,
	PROP_FOLLOWS_AMOUNT,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

static void
lrg_ageing_law_set_property (GObject      *object,
                             guint         id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
	LrgAgeingLawPrivate *priv = lrg_ageing_law_get_instance_private (LRG_AGEING_LAW (object));

	switch (id)
	{
	case PROP_NAME:
		priv->name = g_value_dup_string (value);
		break;
	case PROP_UNIT:
		priv->unit = g_value_dup_string (value);
		break;
	case PROP_PROPERTIES:
		priv->properties = g_value_dup_boxed (value);
		break;
	case PROP_FOLLOWS_AMOUNT:
		priv->follows_amount = g_value_get_boolean (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_ageing_law_get_property (GObject    *object,
                             guint       id,
                             GValue     *value,
                             GParamSpec *pspec)
{
	LrgAgeingLawPrivate *priv = lrg_ageing_law_get_instance_private (LRG_AGEING_LAW (object));

	switch (id)
	{
	case PROP_NAME:
		g_value_set_string (value, priv->name);
		break;
	case PROP_UNIT:
		g_value_set_string (value, priv->unit);
		break;
	case PROP_PROPERTIES:
		g_value_set_boxed (value, priv->properties);
		break;
	case PROP_FOLLOWS_AMOUNT:
		g_value_set_boolean (value, priv->follows_amount);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_ageing_law_finalize (GObject *object)
{
	LrgAgeingLawPrivate *priv = lrg_ageing_law_get_instance_private (LRG_AGEING_LAW (object));

	g_free (priv->name);
	g_free (priv->unit);
	g_strfreev (priv->properties);
	G_OBJECT_CLASS (lrg_ageing_law_parent_class)->finalize (object);
}

static gdouble
unchanged (LrgAgeingLaw  *self,
           LrgAgeing     *thing,
           const gdouble *numbers,
           guint          n_numbers,
           gdouble        amount,
           const gchar   *property,
           gdouble        value)
{
	return value;
}

static void
lrg_ageing_law_class_init (LrgAgeingLawClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->set_property = lrg_ageing_law_set_property;
	object_class->get_property = lrg_ageing_law_get_property;
	object_class->finalize = lrg_ageing_law_finalize;
	klass->change = unchanged;

	/**
	 * LrgAgeingLaw:name:
	 *
	 * Its name, also in files that were saved.
	 *
	 * Since: 0.38
	 */
	props[PROP_NAME] = g_param_spec_string ("name", NULL, NULL, NULL,
	                                        G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgAgeingLaw:unit:
	 *
	 * What its amounts are in.
	 *
	 * Since: 0.38
	 */
	props[PROP_UNIT] = g_param_spec_string ("unit", NULL, NULL, "1",
	                                        G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgAgeingLaw:properties:
	 *
	 * The numbers of a material it goes by; the first one decides whether it does.
	 *
	 * Since: 0.38
	 */
	props[PROP_PROPERTIES] = g_param_spec_boxed ("properties", NULL, NULL, G_TYPE_STRV,
	                                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgAgeingLaw:follows-amount:
	 *
	 * Whether its rate depends on the amount there is, beyond the power of time; it
	 * is then asked more often, and a long look costs more.
	 *
	 * Since: 0.38
	 */
	props[PROP_FOLLOWS_AMOUNT] = g_param_spec_boolean ("follows-amount", NULL, NULL, FALSE,
	                                                   G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_ageing_law_init (LrgAgeingLaw *self)
{
}

const gchar *
lrg_ageing_law_get_name (LrgAgeingLaw *self)
{
	g_return_val_if_fail (LRG_IS_AGEING_LAW (self), NULL);
	return ((LrgAgeingLawPrivate *) lrg_ageing_law_get_instance_private (self))->name;
}

const gchar *
lrg_ageing_law_get_unit (LrgAgeingLaw *self)
{
	const gchar *unit;

	g_return_val_if_fail (LRG_IS_AGEING_LAW (self), NULL);
	unit = ((LrgAgeingLawPrivate *) lrg_ageing_law_get_instance_private (self))->unit;
	return unit != NULL ? unit : "1";
}

const gchar * const *
lrg_ageing_law_get_properties (LrgAgeingLaw *self)
{
	static const gchar * const none[] = { NULL };
	gchar **properties;

	g_return_val_if_fail (LRG_IS_AGEING_LAW (self), NULL);
	properties = ((LrgAgeingLawPrivate *) lrg_ageing_law_get_instance_private (self))->properties;
	return properties != NULL ? (const gchar * const *) properties : none;
}

gboolean
_lrg_ageing_law_follows_amount (LrgAgeingLaw *self)
{
	return ((LrgAgeingLawPrivate *) lrg_ageing_law_get_instance_private (self))->follows_amount;
}

/* ==========================================================================
 * The registry
 * ========================================================================== */

static struct
{
	gchar        *name;
	LrgAgeingLaw *law;           /* nullable */
	gboolean      of_game;       /* it may be asked on the main thread only */
} slots[AGEING_MAX_LAWS];

static guint n_slots;
static guint generation = 1;

/* Laws come and go on the main thread; a worker that ages something holds this meanwhile. */
static GRWLock laws_lock;

enum { NOT_YET, REGISTERING, REGISTERED };
static gint begun = NOT_YET;     /* atomic */

/* the laws of the engine, by whichever thread asks first */
static void
ensure (void)
{
	static GRecMutex once;

	if (G_LIKELY (g_atomic_int_get (&begun) == REGISTERED))
		return;
	g_rec_mutex_lock (&once);
	/* registering them comes by here again */
	if (g_atomic_int_get (&begun) == NOT_YET)
	{
		g_atomic_int_set (&begun, REGISTERING);
		_lrg_ageing_register_builtins ();
		g_atomic_int_set (&begun, REGISTERED);
	}
	g_rec_mutex_unlock (&once);
}

gboolean
_lrg_ageing_laws_hold (void)
{
	guint i;

	ensure ();
	g_rw_lock_reader_lock (&laws_lock);
	for (i = 0; i < n_slots; i++)
		if (slots[i].law != NULL && slots[i].of_game)
		{
			g_rw_lock_reader_unlock (&laws_lock);
			return FALSE;
		}
	return TRUE;
}

void
_lrg_ageing_laws_release (void)
{
	g_rw_lock_reader_unlock (&laws_lock);
}

gint
_lrg_ageing_law_get_slot (const gchar *name)
{
	guint i;

	ensure ();
	for (i = 0; i < n_slots; i++)
		if (strcmp (slots[i].name, name) == 0)
			return (gint) i;
	return -1;
}

static gint
make_slot (const gchar *name)
{
	const gint slot = _lrg_ageing_law_get_slot (name);

	if (slot >= 0)
		return slot;
	if (n_slots == AGEING_MAX_LAWS)
		return -1;
	slots[n_slots].name = g_strdup (name);
	return (gint) n_slots++;
}

const gchar *
_lrg_ageing_law_get_slot_name (guint slot)
{
	return slot < n_slots ? slots[slot].name : NULL;
}

LrgAgeingLaw *
_lrg_ageing_law_at (guint slot)
{
	return slot < n_slots ? slots[slot].law : NULL;
}

guint
_lrg_ageing_law_get_generation (void)
{
	ensure ();
	return generation;
}

gboolean
lrg_ageing_law_register (LrgAgeingLaw *self)
{
	g_autoptr(LrgAgeingLaw)  old = NULL;
	const gchar             *name;
	gint                     slot;

	g_return_val_if_fail (LRG_IS_AGEING_LAW (self), FALSE);
	ensure ();
	name = lrg_ageing_law_get_name (self);
	if (name == NULL || *name == '\0' || lrg_ageing_law_get_properties (self)[0] == NULL ||
	    LRG_AGEING_LAW_GET_CLASS (self)->get_rate == NULL)
		return FALSE;
	g_rw_lock_writer_lock (&laws_lock);
	slot = make_slot (name);
	if (slot >= 0)
	{
		old = slots[slot].law;
		slots[slot].law = g_object_ref (self);
		slots[slot].of_game = g_atomic_int_get (&begun) == REGISTERED;
		generation++;
	}
	g_rw_lock_writer_unlock (&laws_lock);
	return slot >= 0;
}

gboolean
lrg_ageing_law_unregister (const gchar *name)
{
	g_autoptr(LrgAgeingLaw) old = NULL;
	guint                   i;

	g_return_val_if_fail (name != NULL, FALSE);
	ensure ();
	g_rw_lock_writer_lock (&laws_lock);
	for (i = 0; i < n_slots && old == NULL; i++)
		if (slots[i].law != NULL && strcmp (slots[i].name, name) == 0)
		{
			old = g_steal_pointer (&slots[i].law);
			generation++;
		}
	g_rw_lock_writer_unlock (&laws_lock);
	return old != NULL;
}

LrgAgeingLaw *
lrg_ageing_law_find (const gchar *name)
{
	guint i;

	g_return_val_if_fail (name != NULL, NULL);
	ensure ();
	for (i = 0; i < n_slots; i++)
		if (strcmp (slots[i].name, name) == 0)
			return slots[i].law;
	return NULL;
}

GPtrArray *
lrg_ageing_law_list (void)
{
	GPtrArray *all = g_ptr_array_new_with_free_func (g_object_unref);
	guint      i;

	ensure ();
	for (i = 0; i < n_slots; i++)
		if (slots[i].law != NULL)
			g_ptr_array_add (all, g_object_ref (slots[i].law));
	return all;
}
