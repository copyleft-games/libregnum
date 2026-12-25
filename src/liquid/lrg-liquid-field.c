/* lrg-liquid-field.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidField, and LrgLiquidBasin: liquid that stands.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-liquid-field.h"
#include "lrg-liquid-private.h"
#include "lrg-liquid-component-private.h"
#include "../world3d/lrg-entity3d.h"

G_DEFINE_BOXED_TYPE (LrgLiquidSample, lrg_liquid_sample, lrg_liquid_sample_copy, lrg_liquid_sample_free)
G_DEFINE_BOXED_TYPE (LrgLiquidFloater, lrg_liquid_floater, lrg_liquid_floater_copy, lrg_liquid_floater_free)

G_DEFINE_INTERFACE (LrgLiquidField, lrg_liquid_field, G_TYPE_OBJECT)

struct _LrgLiquidBasin
{
	GObject    parent_instance;

	LrgLiquid *liquid;
	gfloat     min[3];
	gfloat     max[3];
	gfloat     current[3];
	gboolean   closed;
	gdouble    rim;            /* world y */
	gdouble    taken;          /* m3 by what is in it */
	gdouble    over;           /* m3 that ran over the rim */
	gboolean   from_water;
	gfloat     depth;
	GWeakRef   water;
};

static void lrg_liquid_basin_field_init (LrgLiquidFieldInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgLiquidBasin, lrg_liquid_basin, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_LIQUID_FIELD, lrg_liquid_basin_field_init))

LrgLiquidSample *
lrg_liquid_sample_copy (const LrgLiquidSample *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_liquid_sample_free (LrgLiquidSample *self)
{
	g_free (self);
}

static void
lrg_liquid_field_default_init (LrgLiquidFieldInterface *iface)
{
}

gboolean
lrg_liquid_field_sample (LrgLiquidField  *self,
                         const gfloat    *point,
                         LrgLiquidSample *out)
{
	g_return_val_if_fail (LRG_IS_LIQUID_FIELD (self), FALSE);
	g_return_val_if_fail (point != NULL && out != NULL, FALSE);
	out->excess = 0.0f;
	memset (out->acceleration, 0, sizeof out->acceleration);
	return LRG_LIQUID_FIELD_GET_IFACE (self)->sample (self, point, out);
}

void
lrg_liquid_field_push (LrgLiquidField *self,
                       const gfloat   *point,
                       gfloat          radius,
                       const gfloat   *impulse,
                       gfloat          volume)
{
	LrgLiquidFieldInterface *iface;

	g_return_if_fail (LRG_IS_LIQUID_FIELD (self));
	g_return_if_fail (point != NULL && impulse != NULL);
	iface = LRG_LIQUID_FIELD_GET_IFACE (self);
	if (iface->push != NULL)
		iface->push (self, point, radius, impulse, volume);
}

void
_lrg_liquid_room_leave (LiquidRoom *self)
{
	const gfloat none[3] = { 0.0f, 0.0f, 0.0f };

	if (self->field != NULL && self->volume != 0.0)
		lrg_liquid_field_push (self->field, self->last, self->radius, none, (gfloat) -self->volume);
	self->field = NULL;
	self->volume = 0.0;
}

void
_lrg_liquid_room_tell (LiquidRoom     *self,
                       LrgLiquidField *field,
                       const gfloat   *at,
                       gfloat          radius,
                       const gfloat   *impulse,
                       gdouble         volume)
{
	const gfloat none[3] = { 0.0f, 0.0f, 0.0f };
	gfloat       more;

	/* what moves through liquid takes its room along: it rises before it and falls
	 * behind it */
	if (self->field != field || hypotf (at[0] - self->last[0], at[2] - self->last[2]) > 0.02f * self->radius)
		_lrg_liquid_room_leave (self);
	if (self->field == NULL)
	{
		self->field = field;
		self->radius = radius;
		memcpy (self->last, at, sizeof self->last);
	}
	self->last[1] = at[1];
	/* the sum of what was told is what it takes, to the last bit */
	more = (gfloat) (volume - self->volume);
	if (more != 0.0f || impulse != NULL)
		lrg_liquid_field_push (field, self->last, self->radius, impulse != NULL ? impulse : none, more);
	self->volume += more;
}

LrgLiquidFloater *
lrg_liquid_floater_copy (const LrgLiquidFloater *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_liquid_floater_free (LrgLiquidFloater *self)
{
	g_free (self);
}

gboolean
lrg_liquid_field_hold (LrgLiquidField         *self,
                       guint64                 key,
                       const LrgLiquidFloater *floater,
                       gfloat                 *out_force,
                       gfloat                 *out_torque)
{
	LrgLiquidFieldInterface *iface;

	g_return_val_if_fail (LRG_IS_LIQUID_FIELD (self), FALSE);
	g_return_val_if_fail (out_force != NULL && out_torque != NULL, FALSE);
	memset (out_force, 0, 3 * sizeof (gfloat));
	memset (out_torque, 0, 3 * sizeof (gfloat));
	iface = LRG_LIQUID_FIELD_GET_IFACE (self);
	return iface->hold != NULL && iface->hold (self, key, floater, out_force, out_torque);
}

gboolean
lrg_liquid_field_sample_for (LrgLiquidField  *self,
                             guint64          key,
                             const gfloat    *point,
                             LrgLiquidSample *out)
{
	LrgLiquidFieldInterface *iface;

	g_return_val_if_fail (LRG_IS_LIQUID_FIELD (self), FALSE);
	g_return_val_if_fail (point != NULL && out != NULL, FALSE);
	iface = LRG_LIQUID_FIELD_GET_IFACE (self);
	if (iface->sample_for == NULL)
		return lrg_liquid_field_sample (self, point, out);
	out->excess = 0.0f;
	memset (out->acceleration, 0, sizeof out->acceleration);
	return iface->sample_for (self, key, point, out);
}

/* ==========================================================================
 * LrgLiquidBasin
 * ========================================================================== */

/* How far a closed one has risen. */
static gdouble
basin_rise (LrgLiquidBasin *self)
{
	const gdouble area = ((gdouble) self->max[0] - self->min[0]) * ((gdouble) self->max[2] - self->min[2]);

	return self->closed && area > 0.0 ? (self->taken - self->over) / area : 0.0;
}

static void
lrg_liquid_basin_push (LrgLiquidField *field,
                       const gfloat   *point,
                       gfloat          radius,
                       const gfloat   *impulse,
                       gfloat          volume)
{
	LrgLiquidBasin *self = LRG_LIQUID_BASIN (field);
	gdouble         high;

	(void) point;
	(void) radius;
	(void) impulse;
	if (!isfinite (volume))
		return;
	self->taken += volume;
	high = self->max[1] + basin_rise (self) - self->rim;
	if (self->closed && high > 0.0)
		self->over += high * ((gdouble) self->max[0] - self->min[0]) * ((gdouble) self->max[2] - self->min[2]);
}

/* The direction of the river's piece nearest to a point. */
static void
river_direction (LrgWaterBody *body,
                 gfloat        x,
                 gfloat        z,
                 gfloat       *out)
{
	gfloat best = G_MAXFLOAT;
	guint  n = lrg_water_body_get_n_points (body);
	guint  i;

	for (i = 0; i + 1 < n; i++)
	{
		gfloat a[4];
		gfloat b[4];
		gfloat d[3];
		gfloat len2;
		gfloat t;
		gfloat dx;
		gfloat dz;

		if (!lrg_water_body_get_point (body, i, a) || !lrg_water_body_get_point (body, i + 1, b))
			continue;
		d[0] = b[0] - a[0];
		d[1] = b[1] - a[1];
		d[2] = b[2] - a[2];
		len2 = d[0] * d[0] + d[2] * d[2];
		if (len2 <= 0.0f)
			continue;
		t = CLAMP (((x - a[0]) * d[0] + (z - a[2]) * d[2]) / len2, 0.0f, 1.0f);
		dx = x - a[0] - t * d[0];
		dz = z - a[2] - t * d[2];
		if (dx * dx + dz * dz < best)
		{
			gfloat len = sqrtf (len2 + d[1] * d[1]);

			best = dx * dx + dz * dz;
			out[0] = d[0] / len;
			out[1] = d[1] / len;
			out[2] = d[2] / len;
		}
	}
}

static gboolean
lrg_liquid_basin_sample (LrgLiquidField  *field,
                         const gfloat    *point,
                         LrgLiquidSample *out)
{
	LrgLiquidBasin *self = LRG_LIQUID_BASIN (field);

	memcpy (out->velocity, self->current, sizeof out->velocity);
	out->density = self->liquid->density;
	out->viscosity = self->liquid->viscosity;
	if (self->from_water)
	{
		g_autoptr(LrgWaterComponent) water = g_weak_ref_get (&self->water);
		LrgWaterSurface             *surface;
		LrgWaterBody                *body;
		LrgEntity3D                 *entity;
		gfloat                       pos[3] = { 0.0f, 0.0f, 0.0f };
		gfloat                       a[3];
		gfloat                       b[3];
		gfloat                       time;
		const gfloat                 dt = 1.0f / 256.0f;

		if (water == NULL || !liquid_is_finite3 (point) || !lrg_water_component_level_at (water, point[0], point[2], &out->surface))
			return FALSE;
		time = lrg_water_component_get_time (water);
		surface = lrg_water_component_get_surface (water);
		lrg_water_surface_evaluate (surface, point[0], point[2], time, a, NULL);
		lrg_water_surface_evaluate (surface, point[0], point[2], time + dt, b, NULL);
		out->floor = out->surface - a[1] - self->depth;
		if (point[1] < out->floor - 0.5f)
			return FALSE;
		body = lrg_water_component_get_body (water);
		if (lrg_water_body_get_shape (body) == LRG_WATER_BODY_RIVER)
		{
			gfloat speed = sqrtf (self->current[0] * self->current[0] + self->current[1] * self->current[1] +
			                      self->current[2] * self->current[2]);
			gfloat along[3] = { 0.0f, 0.0f, 0.0f };
			guint  k;

			entity = lrg_component_get_entity (LRG_COMPONENT (water));
			if (entity != NULL)
				lrg_entity3d_get_world_position (entity, pos);
			river_direction (body, point[0] - pos[0], point[2] - pos[2], along);
			for (k = 0; k < 3; k++)
				out->velocity[k] = along[k] * speed;
		}
		out->velocity[0] += (b[0] - a[0]) / dt;
		out->velocity[1] += (b[1] - a[1]) / dt;
		out->velocity[2] += (b[2] - a[2]) / dt;
		return TRUE;
	}
	/* so that a point that is none is outside */
	if (!(point[0] >= self->min[0] && point[0] <= self->max[0] && point[2] >= self->min[2] && point[2] <= self->max[2] &&
	      point[1] >= self->min[1] - 0.5f))
		return FALSE;
	out->surface = (gfloat) MAX (self->max[1] + basin_rise (self), (gdouble) self->min[1]);
	out->floor = self->min[1];
	return TRUE;
}

static void
lrg_liquid_basin_field_init (LrgLiquidFieldInterface *iface)
{
	iface->sample = lrg_liquid_basin_sample;
	iface->push = lrg_liquid_basin_push;
}

static void
lrg_liquid_basin_finalize (GObject *object)
{
	LrgLiquidBasin *self = LRG_LIQUID_BASIN (object);

	lrg_liquid_free (self->liquid);
	g_weak_ref_clear (&self->water);
	G_OBJECT_CLASS (lrg_liquid_basin_parent_class)->finalize (object);
}

static void
lrg_liquid_basin_class_init (LrgLiquidBasinClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_liquid_basin_finalize;
}

static void
lrg_liquid_basin_init (LrgLiquidBasin *self)
{
	g_weak_ref_init (&self->water, NULL);
}

LrgLiquidBasin *
lrg_liquid_basin_new (const LrgLiquid *liquid,
                      const gfloat    *min,
                      const gfloat    *max)
{
	LrgLiquidBasin *self;

	g_return_val_if_fail (min != NULL && max != NULL, NULL);
	self = g_object_new (LRG_TYPE_LIQUID_BASIN, NULL);
	self->liquid = _lrg_liquid_copy_checked (liquid);
	memcpy (self->min, min, sizeof self->min);
	memcpy (self->max, max, sizeof self->max);
	return self;
}

LrgLiquidBasin *
lrg_liquid_basin_new_from_water (const LrgLiquid   *liquid,
                                 LrgWaterComponent *water,
                                 gfloat             depth)
{
	LrgLiquidBasin *self;

	g_return_val_if_fail (LRG_IS_WATER_COMPONENT (water), NULL);
	self = g_object_new (LRG_TYPE_LIQUID_BASIN, NULL);
	self->liquid = _lrg_liquid_copy_checked (liquid);
	self->from_water = TRUE;
	_lrg_liquid_basin_set_depth (self, depth);
	g_weak_ref_set (&self->water, water);
	return self;
}

void
_lrg_liquid_basin_set_depth (LrgLiquidBasin *self,
                             gfloat          depth)
{
	self->depth = depth > 0.0f ? depth : 0.0f;
}

void
lrg_liquid_basin_set_current (LrgLiquidBasin *self,
                              const gfloat   *velocity)
{
	g_return_if_fail (LRG_IS_LIQUID_BASIN (self));
	g_return_if_fail (velocity != NULL);
	if (liquid_is_finite3 (velocity))
		memcpy (self->current, velocity, sizeof self->current);
}

void
lrg_liquid_basin_set_closed (LrgLiquidBasin *self,
                             gboolean        closed,
                             gfloat          rim)
{
	g_return_if_fail (LRG_IS_LIQUID_BASIN (self));
	g_return_if_fail (!self->from_water);
	self->closed = !!closed;
	self->rim = isnan (rim) ? G_MAXFLOAT : MAX (rim, self->max[1]);
}

gdouble
lrg_liquid_basin_get_overflow (LrgLiquidBasin *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_BASIN (self), 0.0);
	return self->over;
}

const LrgLiquid *
lrg_liquid_basin_get_liquid (LrgLiquidBasin *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_BASIN (self), NULL);
	return self->liquid;
}
