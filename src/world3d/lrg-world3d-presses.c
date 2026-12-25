/* lrg-world3d-presses.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What stands on what: shelves and vehicles ask for the forces on their own body.
 * The contacts of a world are gone through once a step for all of them, and only when
 * somebody asks.
 */

#include "config.h"

#include <string.h>

#include "lrg-world3d-physics-private.h"
#include "../physics/lrg-dynamics-private.h"

typedef struct
{
	gdouble           time;
	LrgDynamicsWorld *physics;     /* only compared */
	GArray           *all;         /* LrgPress; the first is nobody's */
	GHashTable       *first;       /* body -> place of its first */
} Presses;

static void
free_presses (gpointer data)
{
	Presses *self = data;

	g_array_unref (self->all);
	g_hash_table_unref (self->first);
	g_free (self);
}

static void
add_press (guint         on,
           guint         by,
           const gfloat *force,
           const gfloat *point,
           gfloat        closing,
           gpointer      user_data)
{
	Presses *self = user_data;
	LrgPress press;

	press.by = by;
	press.closing = closing;
	memcpy (press.force, force, sizeof press.force);
	memcpy (press.point, point, sizeof press.point);
	press.next = GPOINTER_TO_UINT (g_hash_table_lookup (self->first, GUINT_TO_POINTER (on)));
	g_hash_table_insert (self->first, GUINT_TO_POINTER (on), GUINT_TO_POINTER (self->all->len));
	g_array_append_val (self->all, press);
}

static Presses *
presses_of (LrgWorld3D *world)
{
	static GQuark quark = 0;
	Presses      *self;

	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-world3d-presses");
	self = g_object_get_qdata (G_OBJECT (world), quark);
	if (self == NULL)
	{
		self = g_new0 (Presses, 1);
		self->all = g_array_new (FALSE, TRUE, sizeof (LrgPress));
		self->first = g_hash_table_new (g_direct_hash, g_direct_equal);
		self->time = -1.0;
		g_object_set_qdata_full (G_OBJECT (world), quark, self, free_presses);
	}
	return self;
}

const LrgPress *
_lrg_world3d_get_presses (LrgWorld3D *world,
                          guint       body_id)
{
	Presses          *self = presses_of (world);
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
	const gdouble     now = lrg_world3d_get_fixed_time (world);
	guint             first;

	if (physics == NULL)
		return NULL;
	if (self->time != now || self->physics != physics)
	{
		self->time = now;
		self->physics = physics;
		g_array_set_size (self->all, 1);
		g_hash_table_remove_all (self->first);
		lrg_dyn_world_foreach_press (physics, add_press, self);
	}
	first = GPOINTER_TO_UINT (g_hash_table_lookup (self->first, GUINT_TO_POINTER (body_id)));
	return first != 0 ? &g_array_index (self->all, LrgPress, first) : NULL;
}

const LrgPress *
_lrg_world3d_next_press (LrgWorld3D     *world,
                         const LrgPress *press)
{
	return press->next != 0 ? &g_array_index (presses_of (world)->all, LrgPress, press->next) : NULL;
}
