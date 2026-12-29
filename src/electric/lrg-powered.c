/* lrg-powered.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include "lrg-powered-private.h"
#include "lrg-circuit-private.h"
#include "../core/lrg-detmath-private.h"
#include "../world3d/lrg-world3d-revision-private.h"

G_DEFINE_INTERFACE (LrgPowered, lrg_powered, G_TYPE_OBJECT)

static void
lrg_powered_default_init (LrgPoweredInterface *iface)
{
	(void) iface;
}

/* What a black body gives at a wavelength of @metres, against one at the temperature
 * a filament is made for.  Wien's law: at 3500 K and less it is Planck's to 0.1 % in
 * the light one can see.  The second radiation constant is of CODATA 2018. */
static gdouble
shine (gdouble kelvin,
       gdouble metres)
{
	return kelvin < 300.0 ? 0.0 : lrg_det_exp (-1.438776877e-2 / metres * (1.0 / kelvin - 1.0 / LRG_CIRCUIT_FILAMENT_KELVIN));
}

void
lrg_power_init (LrgPower *self,
                gdouble   volts,
                gdouble   watts,
                gdouble   made_for,
                gdouble   kelvin)
{
	g_return_if_fail (self != NULL);

	memset (self, 0, sizeof *self);
	if (!isfinite (volts) || !isfinite (watts) || !isfinite (kelvin) || !isfinite (made_for))
		return;
	self->volts = fabs (volts);
	self->watts = MAX (watts, 0.0);
	self->share = made_for > 0.0 ? self->watts / made_for : 0.0;
	self->speed = self->share > 0.0 ? lrg_det_cbrt (self->share) : 0.0;
	self->kelvin = MAX (kelvin, 0.0);
	self->light = self->kelvin > 0.0 ? shine (self->kelvin, 555e-9) : self->share;
}

void
lrg_power_get_tint (const LrgPower *self,
                    gfloat         *out_rgb)
{
	/* about where the three colours of a screen are */
	static const gdouble waves[3] = { 610e-9, 549e-9, 465e-9 };
	gdouble              most = 0.0;
	gdouble              c[3];
	guint                k;

	g_return_if_fail (self != NULL && out_rgb != NULL);

	for (k = 0; k < 3; k++)
	{
		c[k] = self->kelvin > 0.0 ? shine (self->kelvin, waves[k]) : 1.0;
		most = MAX (most, c[k]);
	}
	for (k = 0; k < 3; k++)
		out_rgb[k] = most > 0.0 ? (gfloat) (c[k] / most) : k == 0 ? 1.0f : 0.0f;
}

gdouble
lrg_powered_set_power (LrgPowered     *self,
                       const LrgPower *power)
{
	LrgPoweredInterface *iface;
	gdouble              heat;

	g_return_val_if_fail (LRG_IS_POWERED (self), 0.0);

	iface = LRG_POWERED_GET_IFACE (self);
	if (iface->set_power == NULL)
		return 0.0;
	heat = iface->set_power (self, power);
	return power != NULL && heat > 0.0 ? MIN (heat, power->watts) : 0.0;
}

void
_lrg_powered_give (LrgEntity3D     *entity,
                   const LrgPower  *power,
                   GPtrArray      **takers,
                   guint64         *tree)
{
	LrgWorld3D          *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	const guint64        is = world != NULL ? _lrg_world3d_get_tree_revision (world) : 0;
	g_autoptr(GPtrArray) before = NULL;
	g_autoptr(GPtrArray) now = NULL;
	guint                i;

	/* nothing came or went: they are who they were */
	if (*takers != NULL && power != NULL && is != 0 && *tree == is)
	{
		LrgPower left = *power;

		now = g_ptr_array_ref (*takers);
		for (i = 0; i < now->len && *takers == now; i++)
			left.watts -= lrg_powered_set_power (g_ptr_array_index (now, i), &left);
		return;
	}
	*tree = power != NULL ? is : 0;
	before = g_steal_pointer (takers);
	now = g_ptr_array_new_with_free_func (g_object_unref);
	*takers = g_ptr_array_ref (now);
	if (entity != NULL && power != NULL)
	{
		g_autoptr(GPtrArray) all = lrg_entity3d_get_components (entity);

		for (i = 0; i < all->len; i++)
			if (LRG_IS_POWERED (g_ptr_array_index (all, i)))
				g_ptr_array_add (now, g_object_ref (g_ptr_array_index (all, i)));
	}
	for (i = 0; before != NULL && i < before->len; i++)
		if (!g_ptr_array_find (now, g_ptr_array_index (before, i), NULL))
			(void) lrg_powered_set_power (g_ptr_array_index (before, i), NULL);
	if (now->len > 0)
	{
		LrgPower left = *power;

		/* a joule warms one thing only.  One of them may have taken the giver away:
		 * then all have been told that it is over */
		for (i = 0; i < now->len && *takers == now; i++)
			left.watts -= lrg_powered_set_power (g_ptr_array_index (now, i), &left);
	}
}
