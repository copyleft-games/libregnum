/* lrg-car-leaks.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarLeaks: what runs out of a vehicle just now, and where.
 *
 * It is only for what is seen: whoever loses a liquid counts it himself.  So it is in no
 * save, and there is one only where something looks at it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-car-leaks.h"

struct _LrgCarLeaks
{
	GObject parent_instance;
	GArray *leaks;     /* LrgCarLeak, with interned names */
};

G_DEFINE_FINAL_TYPE (LrgCarLeaks, lrg_car_leaks, G_TYPE_OBJECT)

static G_DEFINE_QUARK (lrg-car-leaks, own)

static void
lrg_car_leaks_finalize (GObject *object)
{
	g_array_unref (LRG_CAR_LEAKS (object)->leaks);
	G_OBJECT_CLASS (lrg_car_leaks_parent_class)->finalize (object);
}

static void
lrg_car_leaks_class_init (LrgCarLeaksClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_car_leaks_finalize;
}

static void
lrg_car_leaks_init (LrgCarLeaks *self)
{
	self->leaks = g_array_new (FALSE, TRUE, sizeof (LrgCarLeak));
}

LrgCarLeaks *
lrg_car_leaks_new (void)
{
	return (LrgCarLeaks *) g_object_new (LRG_TYPE_CAR_LEAKS, NULL);
}

LrgCarLeaks *
lrg_car_leaks_peek (GObject *thing)
{
	g_return_val_if_fail (G_IS_OBJECT (thing), NULL);

	return (LrgCarLeaks *) g_object_get_qdata (thing, own_quark ());
}

LrgCarLeaks *
lrg_car_leaks_ensure (GObject *thing)
{
	LrgCarLeaks *self;

	g_return_val_if_fail (G_IS_OBJECT (thing), NULL);

	self = lrg_car_leaks_peek (thing);
	if (self == NULL)
	{
		self = lrg_car_leaks_new ();
		g_object_set_qdata_full (thing, own_quark (), self, g_object_unref);
	}
	return self;
}

gboolean
lrg_car_leaks_set (LrgCarLeaks   *self,
                   const gchar   *name,
                   const gchar   *liquid,
                   const gdouble *place,
                   gdouble        rate)
{
	LrgCarLeak is;
	guint      i;

	g_return_val_if_fail (LRG_IS_CAR_LEAKS (self), FALSE);
	g_return_val_if_fail (name != NULL && liquid != NULL && place != NULL, FALSE);

	if (!(rate >= 0.0 && rate <= 1e4) || !isfinite (place[0]) || !isfinite (place[1]) || !isfinite (place[2]))
		return FALSE;
	for (i = 0; i < self->leaks->len; i++)
		if (strcmp (g_array_index (self->leaks, LrgCarLeak, i).name, name) == 0)
			break;
	if (rate == 0.0)
	{
		if (i < self->leaks->len)
			g_array_remove_index (self->leaks, i);
		return TRUE;
	}
	if (i == LRG_CAR_LEAKS_MOST)
		return FALSE;
	/* there are few names, and they come again each step */
	is.name = g_intern_string (name);
	is.liquid = g_intern_string (liquid);
	memcpy (is.place, place, sizeof is.place);
	is.rate = rate;
	if (i < self->leaks->len)
		g_array_index (self->leaks, LrgCarLeak, i) = is;
	else
		g_array_append_val (self->leaks, is);
	return TRUE;
}

void
lrg_car_leaks_forget (LrgCarLeaks *self,
                      const gchar *prefix)
{
	guint i;

	g_return_if_fail (LRG_IS_CAR_LEAKS (self));
	g_return_if_fail (prefix != NULL);

	for (i = self->leaks->len; i > 0; i--)
		if (g_str_has_prefix (g_array_index (self->leaks, LrgCarLeak, i - 1).name, prefix))
			g_array_remove_index (self->leaks, i - 1);
}

guint
lrg_car_leaks_get_count (LrgCarLeaks *self)
{
	g_return_val_if_fail (LRG_IS_CAR_LEAKS (self), 0);

	return self->leaks->len;
}

gboolean
lrg_car_leaks_get (LrgCarLeaks *self,
                   guint        index,
                   LrgCarLeak  *out)
{
	g_return_val_if_fail (LRG_IS_CAR_LEAKS (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	if (index >= self->leaks->len)
		return FALSE;
	*out = g_array_index (self->leaks, LrgCarLeak, index);
	return TRUE;
}
