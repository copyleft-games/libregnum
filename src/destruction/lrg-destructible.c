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

#include <math.h>

#include "lrg-destructible.h"
#include "lrg-destructible-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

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

/* --- snapshots (0.17): the self-contained state replication sends --- */

GBytes *
lrg_destructible_save_snapshot (LrgDestructible *self)
{
	LrgDestructibleInterface  *iface;
	g_autoptr(LrgStateBuffer)  buffer = NULL;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (self), NULL);

	iface = LRG_DESTRUCTIBLE_GET_IFACE (self);
	if (iface->save_snapshot != NULL)
		return iface->save_snapshot (self);

	/* the default: the destructible's own state is all there is */
	buffer = lrg_state_buffer_new ();
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

gboolean
lrg_destructible_load_snapshot (LrgDestructible  *self,
                                GBytes           *bytes,
                                GError          **error)
{
	LrgDestructibleInterface  *iface;
	g_autoptr(LrgStateBuffer)  buffer = NULL;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (self), FALSE);
	g_return_val_if_fail (bytes != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	iface = LRG_DESTRUCTIBLE_GET_IFACE (self);
	if (iface->load_snapshot != NULL)
		return iface->load_snapshot (self, bytes, error);

	/* the default: the type's own loader validates the bytes */
	buffer = lrg_state_buffer_new_from_bytes (bytes);
	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), buffer, error);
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

/* --- occupancy (0.17): where the matter is, and what a segment meets --- */

/* an axis of zero extent is widened by this on both sides */
#define OCCUPANCY_AXIS_PAD  (1.0e-9)
/* a direction component smaller than this is parallel to the slab */
#define OCCUPANCY_TINY_SLOPE (1.0e-12)
/* the smallest probe half size */
#define OCCUPANCY_MIN_HALF  (1.0e-6)

/* occupancy_bounds:
 * The destructible's bounds, the number of axes that count (2 for a 2D
 * destructible) and whether they describe a box at all. */
static gboolean
occupancy_bounds (LrgDestructible *self,
                  gdouble         *lo,
                  gdouble         *hi,
                  guint           *axes)
{
	guint k;

	lrg_destructible_get_bounds (self, lo, hi);
	*axes = lrg_destructible_get_dimension (self) == LRG_DESTRUCTION_DIMENSION_2D ? 2 : 3;
	for (k = 0; k < *axes; k++)
	{
		if (!isfinite (lo[k]) || !isfinite (hi[k]) || lo[k] > hi[k])
			return FALSE;
	}
	return TRUE;
}

/* occupancy_in_bounds:
 * The occupancy of the box @qlo .. @qhi (already checked: finite, a
 * positive extent on every axis) of a destructible whose bounds are
 * @blo .. @bhi. The bounds are passed in because reading them can cost
 * a pass over the whole destructible and a march asks many boxes. */
static gdouble
occupancy_in_bounds (LrgDestructible         *self,
                     const gdouble           *blo,
                     const gdouble           *bhi,
                     guint                    axes,
                     const gdouble           *qlo,
                     const gdouble           *qhi,
                     LrgDestructionMaterial **material)
{
	LrgDestructibleInterface *iface = LRG_DESTRUCTIBLE_GET_IFACE (self);
	LrgDestructionMaterial   *found = NULL;
	gdouble                   fraction;
	guint                     k;

	if (material != NULL)
		*material = NULL;

	/* nothing outside the bounds; boxes that only touch share no volume */
	for (k = 0; k < axes; k++)
	{
		if (qhi[k] <= blo[k] || qlo[k] >= bhi[k])
			return 0.0;
	}

	if (iface->occupancy != NULL)
		fraction = iface->occupancy (self, qlo, qhi, &found);
	else
	{
		/* all the interface used to tell: the bounds box, solid, of the
		 * main material, until the destructible is destroyed */
		if (lrg_destructible_get_state (self) == LRG_DESTRUCTIBLE_STATE_DESTROYED)
			return 0.0;
		fraction = 1.0;
		for (k = 0; k < axes; k++)
			fraction *= (MIN (qhi[k], bhi[k]) - MAX (qlo[k], blo[k])) / (qhi[k] - qlo[k]);
		found = lrg_destructible_get_material (self);
	}

	/* NaN, negatives and rounding above 1 never leave here */
	if (!(fraction > 0.0))
		return 0.0;
	if (material != NULL)
		*material = found;
	return MIN (fraction, 1.0);
}

gdouble
lrg_destructible_get_occupancy (LrgDestructible         *self,
                                const gdouble           *min,
                                const gdouble           *max,
                                LrgDestructionMaterial **material)
{
	gdouble blo[3];
	gdouble bhi[3];
	gdouble qlo[3];
	gdouble qhi[3];
	guint   axes;
	guint   k;

	if (material != NULL)
		*material = NULL;
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (self), 0.0);
	g_return_val_if_fail (min != NULL && max != NULL, 0.0);

	for (k = 0; k < 3; k++)
	{
		if (!isfinite (min[k]) || !isfinite (max[k]) || min[k] > max[k])
			return 0.0;
		qlo[k] = min[k];
		qhi[k] = max[k];
		/* a point or a flat box: give it a little room, so "how much of
		 * it is filled" still has a meaning */
		if (!(qhi[k] > qlo[k]))
		{
			qlo[k] -= OCCUPANCY_AXIS_PAD;
			qhi[k] += OCCUPANCY_AXIS_PAD;
		}
		/* far from the origin the pad is below the spacing of doubles */
		if (!(qhi[k] > qlo[k]))
			return 0.0;
	}
	if (!occupancy_bounds (self, blo, bhi, &axes))
		return 0.0;
	return occupancy_in_bounds (self, blo, bhi, axes, qlo, qhi, material);
}

/* segment_slab:
 * The slab test: the part [t0, t1] of @from + t * @delta (t in 0 .. 1)
 * inside the box @lo .. @hi grown by @grow on the first @axes axes.
 * Touching counts as inside. */
static gboolean
segment_slab (const gdouble *from,
              const gdouble *delta,
              const gdouble *lo,
              const gdouble *hi,
              guint          axes,
              gdouble        grow,
              gdouble       *t0,
              gdouble       *t1)
{
	gdouble a = 0.0;
	gdouble b = 1.0;
	guint   k;

	for (k = 0; k < axes; k++)
	{
		gdouble mn = lo[k] - grow;
		gdouble mx = hi[k] + grow;

		if (fabs (delta[k]) < OCCUPANCY_TINY_SLOPE)
		{
			/* parallel to this pair of faces: in or out for the whole length */
			if (from[k] < mn || from[k] > mx)
				return FALSE;
		}
		else
		{
			gdouble ta = (mn - from[k]) / delta[k];
			gdouble tb = (mx - from[k]) / delta[k];

			if (ta > tb)
			{
				gdouble swap = ta;

				ta = tb;
				tb = swap;
			}
			if (ta > a)
				a = ta;
			if (tb < b)
				b = tb;
			if (a > b)
				return FALSE;
		}
	}
	*t0 = a;
	*t1 = b;
	return TRUE;
}

/* segment_march:
 * The march both segment functions share (the step rule is in the
 * documentation of lrg_destructible_segment_matter()). With @first_only
 * it stops at the first blocked probe and @thickness is that probe's
 * share only. */
static gboolean
segment_march (LrgDestructible *self,
               const gdouble   *from,
               const gdouble   *to,
               gdouble          radius,
               gboolean         first_only,
               gdouble         *hit_t,
               gdouble         *thickness)
{
	gdouble  blo[3];
	gdouble  bhi[3];
	gdouble  delta[3];
	gdouble  len;
	gdouble  t0;
	gdouble  t1;
	gdouble  clipped;
	gdouble  half;
	gdouble  part;
	gdouble  count;
	gdouble  sum = 0.0;
	gboolean found = FALSE;
	guint    axes;
	guint    n;
	guint    i;
	guint    k;

	if (hit_t != NULL)
		*hit_t = 0.0;
	if (thickness != NULL)
		*thickness = 0.0;

	for (k = 0; k < 3; k++)
	{
		if (!isfinite (from[k]) || !isfinite (to[k]))
			return FALSE;
		delta[k] = to[k] - from[k];
	}
	if (!isfinite (radius) || radius < 0.0)
		return FALSE;
	if (!occupancy_bounds (self, blo, bhi, &axes))
		return FALSE;

	/* 1. the early out: the corridor against the bounds */
	if (!segment_slab (from, delta, blo, bhi, axes, radius, &t0, &t1))
		return FALSE;
	len = sqrt (delta[0] * delta[0] + delta[1] * delta[1] + delta[2] * delta[2]);

	if (LRG_DESTRUCTIBLE_GET_IFACE (self)->occupancy == NULL)
	{
		/* the bounds box is all there is: answer it exactly */
		gdouble u0;
		gdouble u1;

		if (lrg_destructible_get_state (self) == LRG_DESTRUCTIBLE_STATE_DESTROYED)
			return FALSE;
		if (hit_t != NULL)
			*hit_t = t0;
		if (thickness == NULL)
			return TRUE;
		if (segment_slab (from, delta, blo, bhi, axes, 0.0, &u0, &u1))
			*thickness = (u1 - u0) * len;   /* the centre line goes through */
		else
		{
			/* a graze: at least the box's thinnest side is in the way */
			gdouble thin = G_MAXDOUBLE;

			for (k = 0; k < axes; k++)
				thin = MIN (thin, bhi[k] - blo[k]);
			*thickness = thin;
		}
		return TRUE;
	}

	/* 2. and 3. the probes: cubes as wide as the corridor, or for a line
	 * of sight as many as allowed, tiling the clipped part */
	clipped = (t1 - t0) * len;
	half = MAX (radius, clipped / (2.0 * (gdouble) LRG_DESTRUCTIBLE_SEGMENT_STEPS));
	half = MAX (half, OCCUPANCY_MIN_HALF);
	count = ceil (clipped / (2.0 * half));
	n = (guint) CLAMP (count, 1.0, (gdouble) LRG_DESTRUCTIBLE_SEGMENT_STEPS);
	part = (t1 - t0) / (gdouble) n;

	/* 4. first matter, and how much of it */
	for (i = 0; i < n; i++)
	{
		gdouble tc = t0 + ((gdouble) i + 0.5) * part;
		gdouble qlo[3];
		gdouble qhi[3];
		gdouble occupancy;

		for (k = 0; k < 3; k++)
		{
			gdouble c = from[k] + delta[k] * tc;

			qlo[k] = c - half;
			qhi[k] = c + half;
		}
		occupancy = occupancy_in_bounds (self, blo, bhi, axes, qlo, qhi, NULL);
		if (!(occupancy > LRG_DESTRUCTIBLE_BLOCKING_FRACTION))
			continue;
		if (!found)
		{
			found = TRUE;
			if (hit_t != NULL)
				*hit_t = t0 + (gdouble) i * part;
		}
		sum += occupancy * part * len;
		if (first_only)
			break;
	}
	if (thickness != NULL)
		*thickness = sum;
	return found;
}

gboolean
lrg_destructible_segment_matter (LrgDestructible *self,
                                 const gdouble   *from,
                                 const gdouble   *to,
                                 gdouble          radius,
                                 gdouble         *hit_t,
                                 gdouble         *thickness)
{
	if (hit_t != NULL)
		*hit_t = 0.0;
	if (thickness != NULL)
		*thickness = 0.0;
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (self), FALSE);
	g_return_val_if_fail (from != NULL && to != NULL, FALSE);

	return segment_march (self, from, to, radius, FALSE, hit_t, thickness);
}

gboolean
lrg_destructible_segment_blocked (LrgDestructible *self,
                                  const gdouble   *from,
                                  const gdouble   *to,
                                  gdouble          radius,
                                  gdouble         *hit_t)
{
	if (hit_t != NULL)
		*hit_t = 0.0;
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (self), FALSE);
	g_return_val_if_fail (from != NULL && to != NULL, FALSE);

	return segment_march (self, from, to, radius, TRUE, hit_t, NULL);
}
