/* lrg-destructible.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructible: interface registration, signals and the checked
 * wrappers around the virtual methods.
 */

#include "config.h"

#include "lrg-destructible.h"
#include "lrg-destructible-private.h"
#include "../replay/lrg-sim-stateful.h"

enum
{
	SIGNAL_STATE_CHANGED,
	SIGNAL_DEBRIS_SPAWNED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_INTERFACE (LrgDestructible, lrg_destructible, LRG_TYPE_SIM_STATEFUL)

static void
lrg_destructible_default_init (LrgDestructibleInterface *iface)
{
	/**
	 * LrgDestructible::state-changed:
	 * @self: the destructible
	 * @old_state: the previous #LrgDestructibleState
	 * @new_state: the new #LrgDestructibleState
	 *
	 * The coarse state moved (a crack, a first break, a collapse, a
	 * restore).
	 *
	 * Since: 0.16
	 */
	signals[SIGNAL_STATE_CHANGED] =
		g_signal_new ("state-changed", G_TYPE_FROM_INTERFACE (iface), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 2,
		              LRG_TYPE_DESTRUCTIBLE_STATE, LRG_TYPE_DESTRUCTIBLE_STATE);

	/**
	 * LrgDestructible::debris-spawned:
	 * @self: the destructible
	 * @body_id: the dynamics body of the new piece
	 * @volume: the piece's volume in m³ (m² in 2D)
	 * @tag: the implementation's index of the piece
	 *
	 * A piece came loose and is now a body in the dynamics world.
	 *
	 * Since: 0.16
	 */
	signals[SIGNAL_DEBRIS_SPAWNED] =
		g_signal_new ("debris-spawned", G_TYPE_FROM_INTERFACE (iface), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 3,
		              G_TYPE_UINT, G_TYPE_DOUBLE, G_TYPE_UINT);
}

const gchar *
lrg_destructible_get_destructible_id (LrgDestructible *self)
{
	LrgDestructibleInterface *iface;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (self), NULL);

	iface = LRG_DESTRUCTIBLE_GET_IFACE (self);
	g_return_val_if_fail (iface->get_destructible_id != NULL, NULL);
	return iface->get_destructible_id (self);
}

LrgDestructionDimension
lrg_destructible_get_dimension (LrgDestructible *self)
{
	LrgDestructibleInterface *iface;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (self), LRG_DESTRUCTION_DIMENSION_3D);

	iface = LRG_DESTRUCTIBLE_GET_IFACE (self);
	if (iface->get_dimension == NULL)
		return LRG_DESTRUCTION_DIMENSION_3D;
	return iface->get_dimension (self);
}

void
lrg_destructible_get_bounds (LrgDestructible *self,
                             gdouble         *min,
                             gdouble         *max)
{
	LrgDestructibleInterface *iface;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE (self));
	g_return_if_fail (min != NULL);
	g_return_if_fail (max != NULL);

	min[0] = min[1] = min[2] = 0.0;
	max[0] = max[1] = max[2] = 0.0;
	iface = LRG_DESTRUCTIBLE_GET_IFACE (self);
	g_return_if_fail (iface->get_bounds != NULL);
	iface->get_bounds (self, min, max);
}

LrgDestructionMaterial *
lrg_destructible_get_material (LrgDestructible *self)
{
	LrgDestructibleInterface *iface;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (self), NULL);

	iface = LRG_DESTRUCTIBLE_GET_IFACE (self);
	if (iface->get_material == NULL)
		return NULL;
	return iface->get_material (self);
}

LrgDestructibleState
lrg_destructible_get_state (LrgDestructible *self)
{
	LrgDestructibleInterface *iface;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (self), LRG_DESTRUCTIBLE_STATE_INTACT);

	iface = LRG_DESTRUCTIBLE_GET_IFACE (self);
	g_return_val_if_fail (iface->get_state != NULL, LRG_DESTRUCTIBLE_STATE_INTACT);
	return iface->get_state (self);
}

gboolean
lrg_destructible_reaches (LrgDestructible      *self,
                          const LrgDamageEvent *event)
{
	gdouble bmin[3];
	gdouble bmax[3];
	gdouble emin[3];
	gdouble emax[3];
	guint   axes;
	guint   i;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (self), FALSE);
	g_return_val_if_fail (event != NULL, FALSE);

	lrg_destructible_get_bounds (self, bmin, bmax);
	lrg_damage_event_get_bounds (event, emin, emax);
	/* 2D destructibles live in the XY plane: Z never separates them */
	axes = lrg_destructible_get_dimension (self) == LRG_DESTRUCTION_DIMENSION_2D ? 2 : 3;
	for (i = 0; i < axes; i++)
	{
		if (emax[i] < bmin[i] || emin[i] > bmax[i])
			return FALSE;
	}
	return TRUE;
}

gboolean
lrg_destructible_apply_damage (LrgDestructible       *self,
                               const LrgDamageEvent  *event,
                               LrgDamageResult       *result,
                               GError               **error)
{
	LrgDestructibleInterface *iface;
	LrgDamageResult           local;
	LrgDamageResult          *r;
	gboolean                  ok;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (self), FALSE);
	g_return_val_if_fail (event != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	r = result != NULL ? result : &local;
	lrg_damage_result_init (r, lrg_destructible_get_state (self));
	if (!lrg_damage_event_validate (event, error))
		return FALSE;
	if (!lrg_destructible_reaches (self, event))
		return TRUE;

	iface = LRG_DESTRUCTIBLE_GET_IFACE (self);
	g_return_val_if_fail (iface->apply_damage != NULL, FALSE);
	ok = iface->apply_damage (self, event, r, error);

	/* the wrapper owns the state signal so implementations cannot forget */
	r->state_after = lrg_destructible_get_state (self);
	lrg_destructible_emit_state_changed (self, r->state_before, r->state_after);
	return ok;
}

void
lrg_destructible_step (LrgDestructible *self,
                       gdouble          dt)
{
	LrgDestructibleInterface *iface;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE (self));

	if (!(dt >= 0.0))
		return;
	iface = LRG_DESTRUCTIBLE_GET_IFACE (self);
	if (iface->step != NULL)
		iface->step (self, dt);
}

void
lrg_destructible_restore (LrgDestructible *self)
{
	LrgDestructibleInterface *iface;
	LrgDestructibleState      before;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE (self));

	iface = LRG_DESTRUCTIBLE_GET_IFACE (self);
	g_return_if_fail (iface->restore != NULL);
	before = lrg_destructible_get_state (self);
	iface->restore (self);
	lrg_destructible_emit_state_changed (self, before, lrg_destructible_get_state (self));
}

void
lrg_destructible_emit_state_changed (LrgDestructible      *self,
                                     LrgDestructibleState  old_state,
                                     LrgDestructibleState  new_state)
{
	g_return_if_fail (LRG_IS_DESTRUCTIBLE (self));

	if (old_state != new_state)
		g_signal_emit (self, signals[SIGNAL_STATE_CHANGED], 0, old_state, new_state);
}

void
lrg_destructible_emit_debris_spawned (LrgDestructible *self,
                                      guint            body_id,
                                      gdouble          volume,
                                      guint            tag)
{
	g_return_if_fail (LRG_IS_DESTRUCTIBLE (self));

	g_signal_emit (self, signals[SIGNAL_DEBRIS_SPAWNED], 0, body_id, volume, tag);
}

void
lrg_destructible_attach_private (LrgDestructible     *self,
                                 LrgDestructionWorld *world)
{
	LrgDestructibleInterface *iface = LRG_DESTRUCTIBLE_GET_IFACE (self);

	if (iface->attach != NULL)
		iface->attach (self, world);
}

void
lrg_destructible_detach_private (LrgDestructible     *self,
                                 LrgDestructionWorld *world)
{
	LrgDestructibleInterface *iface = LRG_DESTRUCTIBLE_GET_IFACE (self);

	if (iface->detach != NULL)
		iface->detach (self, world);
}
