/* lrg-bond-tanks.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The liquid in the vessels of an LrgBond as an LrgLiquidField: what is let down into
 * a tank floats there, raises the level by the room it takes and makes it run over.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-bond-private.h"

struct _BondTanks
{
	GObject  parent_instance;

	LrgBond *bond;             /* not owned; NULL once it is gone */
};

static void bond_tanks_field_init (LrgLiquidFieldInterface *iface);

#define BOND_TYPE_TANKS (bond_tanks_get_type ())
G_DECLARE_FINAL_TYPE (BondTanks, bond_tanks, BOND, TANKS, GObject)
G_DEFINE_FINAL_TYPE_WITH_CODE (BondTanks, bond_tanks, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_LIQUID_FIELD, bond_tanks_field_init))

/* The vessel a point is in, by a square as large as it is: how it lies around its middle
 * nobody has said. */
static BondVessel *
tank_at (BondTanks    *self,
         const gfloat *point)
{
	BondVessel *found = NULL;
	guint       i;

	if (self->bond == NULL || !liquid_is_finite3 (point))
		return NULL;
	for (i = 0; i < self->bond->vessels->len; i++)
	{
		BondVessel  *v = bond_vessel (self->bond, (gint) i);
		const gfloat half = (gfloat) (0.5 * sqrt (v->area)) + 1e-4f;

		if (v->hidden || fabsf (point[0] - v->at[0]) > half || fabsf (point[2] - v->at[2]) > half || point[1] < v->at[1] - 0.05f)
			continue;
		/* of two, one over the other, the nearest below */
		if (found == NULL || v->at[1] > found->at[1])
			found = v;
	}
	return found;
}

static gboolean
bond_tanks_sample (LrgLiquidField  *field,
                   const gfloat    *point,
                   LrgLiquidSample *out)
{
	BondTanks        *self = BOND_TANKS (field);
	const BondVessel *v = tank_at (self, point);
	gdouble           mass = 0.0;
	gdouble           thick = 0.0;
	guint             k;

	if (v == NULL || v->wet <= 1e-9 * v->volume)
		return FALSE;
	for (k = 0; k < self->bond->n_liquids; k++)
	{
		mass += v->liquid[k];
		thick += v->liquid[k] * self->bond->liquids[k].liquid->viscosity;
	}
	memset (out, 0, sizeof *out);
	out->surface = (gfloat) v->surface;
	out->floor = v->at[1];
	out->density = (gfloat) (mass / v->wet);
	out->viscosity = (gfloat) (thick / mass);
	return TRUE;
}

static void
bond_tanks_push (LrgLiquidField *field,
                 const gfloat   *point,
                 gfloat          radius,
                 const gfloat   *impulse,
                 gfloat          volume)
{
	BondTanks  *self = BOND_TANKS (field);
	BondVessel *v = tank_at (self, point);

	(void) radius;
	(void) impulse;
	if (v == NULL || volume == 0.0f || !isfinite (volume))
		return;
	v->sunk = MAX (v->sunk + volume, 0.0);
	_lrg_bond_settle (self->bond, v);
}

static void
bond_tanks_field_init (LrgLiquidFieldInterface *iface)
{
	iface->sample = bond_tanks_sample;
	iface->push = bond_tanks_push;
}

static void
bond_tanks_class_init (BondTanksClass *klass)
{
	(void) klass;
}

static void
bond_tanks_init (BondTanks *self)
{
	(void) self;
}

LrgLiquidField *
lrg_bond_get_vessels (LrgBond *self)
{
	g_return_val_if_fail (LRG_IS_BOND (self), NULL);

	if (self->tanks == NULL)
	{
		BondTanks *tanks = g_object_new (BOND_TYPE_TANKS, NULL);

		tanks->bond = self;
		self->tanks = LRG_LIQUID_FIELD (tanks);
	}
	return self->tanks;
}

void
_lrg_bond_drop_tanks (LrgBond *self)
{
	if (self->tanks == NULL)
		return;
	BOND_TANKS (self->tanks)->bond = NULL;
	g_clear_object (&self->tanks);
}
