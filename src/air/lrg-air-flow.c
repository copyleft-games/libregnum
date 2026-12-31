/* lrg-air-flow.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirFlow and LrgAirState.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-flow-private.h"
#include "lrg-air-gas-private.h"
#include "lrg-air-layers-private.h"
#include "lrg-air-wind-private.h"

#define REST 0.5                 /* s a place has to be still before the wind looks at it again */
#define PATIENCE 5.0             /* s that the wind goes round a place of before at most */
#define FASTEST  3000.0f         /* m/s that anything here blows or moves with */

typedef struct
{
	guint  id;
	guint  room;
	gfloat center[3];
	gfloat normal[3];
	gfloat area;
	gfloat speed;
} Jet;

typedef struct
{
	gfloat center[3];
	gfloat radius;
	gfloat speed;
	gfloat duration;
	gfloat left;
	gfloat share;              /* of its speed, in the mean over this step */
	gboolean soft;             /* bodies have had their push */
} Puff;

typedef struct
{
	guint  id;
	gfloat center[3];
	gfloat radius;
	gfloat velocity[3];
} Mover;

struct _LrgAirState
{
	AirGasState   *gas;
	AirLayerState *layers;        /* NULL where the rooms are even */
	AirWindState  *wind;
	guint         n_jets;
	guint         n_puffs;
	guint         n_movers;
	guint         n_details;
	Jet          *jets;
	Puff         *puffs;
	Mover        *movers;
	AirDetail   **details;
};

typedef struct
{
	gconstpointer owner;
	AirDetail    *detail;
} OwnedDetail;

struct _LrgAirFlow
{
	GObject       parent_instance;

	LrgAirGrid   *grid;
	LrgAirGas    *gas;
	LrgAirLayers *layers;         /* NULL unless a game asked for them */
	LrgAirWind   *wind;
	AirWindState *now;            /* of the wind, for facades */
	guint64       serial;
	gdouble       still;          /* s since the place changed; < 0: the wind knows it */
	gdouble       behind;         /* s that the wind has not known it */
	GArray       *jets;
	GArray       *puffs;
	GArray       *movers;
	GArray       *details;        /* OwnedDetail */
	guint         next_id;

	GMutex        lock;           /* of the state */
	LrgAirState  *state;
	AirInsideFunc inside;         /* ships have air of their own */
	gpointer      inside_data;
};

G_DEFINE_FINAL_TYPE (LrgAirFlow, lrg_air_flow, G_TYPE_OBJECT)
G_DEFINE_BOXED_TYPE (LrgAirState, lrg_air_state, lrg_air_state_ref, lrg_air_state_unref)

/* ==========================================================================
 * LrgAirState
 * ========================================================================== */

static void
detail_clear (gpointer data)
{
	g_free (((AirDetail *) data)->data);
}

void
_lrg_air_detail_unref (AirDetail *self)
{
	g_atomic_rc_box_release_full (self, detail_clear);
}

LrgAirState *
lrg_air_state_ref (LrgAirState *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return g_atomic_rc_box_acquire (self);
}

static void
state_clear (gpointer data)
{
	LrgAirState *self = data;
	guint        i;

	_lrg_air_gas_state_free (self->gas);
	_lrg_air_layer_state_free (self->layers);
	_lrg_air_wind_state_free (self->wind);
	for (i = 0; i < self->n_details; i++)
		_lrg_air_detail_unref (self->details[i]);
	g_free (self->jets);
	g_free (self->puffs);
	g_free (self->movers);
	g_free (self->details);
}

void
lrg_air_state_unref (LrgAirState *self)
{
	g_return_if_fail (self != NULL);
	g_atomic_rc_box_release_full (self, state_clear);
}

/* A free jet, and the air it draws in from behind: as in rooms, see
 * add_stream() in lrg-air-gas.c. */
static void
add_jet (const Jet    *jet,
         const gfloat *point,
         gfloat       *velocity)
{
	const gfloat core = 6.84f * sqrtf (jet->area);
	const gfloat radius = sqrtf (jet->area / (gfloat) G_PI);
	gfloat       way[3];
	gfloat       along = 0.0f;
	gfloat       far = 0.0f;
	gfloat       side;
	guint        k;

	for (k = 0; k < 3; k++)
	{
		way[k] = point[k] - jet->center[k];
		along += way[k] * jet->normal[k];
		far += way[k] * way[k];
	}
	if (far > 1600.0f * jet->area + 1.0f && along <= 0.0f)
		return;
	side = sqrtf (MAX (far - along * along, 0.0f));
	if (along > 0.0f)
	{
		gfloat flat = along < core ? radius * (1.0f - along / core) : 0.0f;
		gfloat width = 0.113f * along + 0.05f * radius;
		gfloat r = MAX (side - flat, 0.0f) / width;

		if (r < 3.0f)
		{
			gfloat speed = jet->speed * (along < core ? 1.0f : core / along) * expf (-r * r);

			for (k = 0; k < 3; k++)
				velocity[k] += speed * jet->normal[k];
		}
	}
	else
	{
		gfloat speed = jet->speed * jet->area / (2.0f * (gfloat) G_PI * (far + jet->area / (2.0f * (gfloat) G_PI)));
		gfloat length = sqrtf (far);
		gfloat near = MIN (length / MAX (radius, 1e-3f), 1.0f);

		for (k = 0; k < 3; k++)
			velocity[k] += speed * ((length > 1e-4f ? -near * way[k] / length : 0.0f) + (1.0f - near) * jet->normal[k]);
	}
}

static void
add_puff (const Puff   *puff,
          const gfloat *point,
          gfloat       *velocity)
{
	gfloat way[3];
	gfloat far = 0.0f;
	gfloat speed;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		way[k] = point[k] - puff->center[k];
		far += way[k] * way[k];
	}
	far = sqrtf (far);
	if (far < 1e-4f || far > 12.0f * puff->radius)
		return;
	/* a source that fills its ball: rises with the distance, then falls with
	 * its square */
	speed = puff->speed * puff->share;
	speed *= far < puff->radius ? far / puff->radius : puff->radius * puff->radius / (far * far);
	for (k = 0; k < 3; k++)
		velocity[k] += speed * way[k] / far;
}

/* Air that makes way for a ball: potential flow, R^3 / (2 r^3) (3 (U n) n - U);
 * what is in the ball goes with it. */
static void
add_mover (const Mover  *mover,
           const gfloat *point,
           gfloat       *velocity)
{
	const gfloat radius2 = mover->radius * mover->radius;
	gfloat       way[3];
	gfloat       far = 0.0f;
	gfloat       along = 0.0f;
	gfloat       share;
	guint        k;

	for (k = 0; k < 3; k++)
	{
		way[k] = point[k] - mover->center[k];
		far += way[k] * way[k];
		along += way[k] * mover->velocity[k];
	}
	if (far > 36.0f * radius2)
		return;
	if (far <= radius2)
	{
		for (k = 0; k < 3; k++)
			velocity[k] += mover->velocity[k];
		return;
	}
	share = 0.5f * radius2 * mover->radius / (far * sqrtf (far));
	for (k = 0; k < 3; k++)
		velocity[k] += share * (3.0f * along * way[k] / far - mover->velocity[k]);
}

/* Replaces @out by the detailed flow; blended over two cells at its edge. */
static void
add_detail (const AirDetail *detail,
            const gfloat    *point,
            LrgAirSample    *out)
{
	gint   c[3];
	gfloat t[3];
	gfloat sum[5] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
	gfloat share = 1.0f;
	gfloat warm = 0.0f;
	guint  i;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		gfloat at = (point[k] - detail->origin[k]) / detail->h - 0.5f;

		/* no number is not in it either */
		if (!(at > 0.0f && at < (gfloat) (detail->n[k] - 1)))
			return;
		share = MIN (share, 0.5f * MIN (at, (gfloat) (detail->n[k] - 1) - at));
		c[k] = (gint) at;
		t[k] = at - (gfloat) c[k];
	}
	for (i = 0; i < 8; i++)
	{
		gfloat w = 1.0f;
		gsize  at;

		for (k = 0; k < 3; k++)
			w *= i >> k & 1u ? t[k] : 1.0f - t[k];
		at = (gsize) (c[0] + (gint) (i & 1u)) + (gsize) detail->n[0]
		     * ((gsize) (c[1] + (gint) (i >> 1 & 1u)) + (gsize) detail->n[1] * (gsize) (c[2] + (gint) (i >> 2)));
		for (k = 0; k < 5; k++)
			sum[k] += w * detail->data[5u * at + k];
		if (detail->data[5u * at + 3u] > 0.0f)
			warm += w;
	}
	for (k = 0; k < 3; k++)
		out->velocity[k] += share * (sum[k] - out->velocity[k]);
	/* beside a wall there is less than a whole cell to read from */
	if (warm > 0.5f && out->temperature > 0.0f)
	{
		/* warmer and lighter at the same pressure */
		gfloat now = out->temperature + share * (sum[3] / warm - out->temperature);
		gfloat scale = out->temperature / MAX (now, 1.0f);

		out->temperature = now;
		out->density = 0.0f;
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		{
			out->content[k] *= k == LRG_AIR_SOOT ? 1.0f - share : scale;
			if (k == LRG_AIR_SOOT)
				out->content[k] += share * sum[4] / warm;
			out->density += out->content[k];
		}
	}
}

gboolean
_lrg_air_state_sample (LrgAirState  *self,
                       const gfloat *point,
                       guint         skip,
                       gboolean      coarse,
                       LrgAirSample *out)
{
	guint i;

	if (!isfinite (point[0]) || !isfinite (point[1]) || !isfinite (point[2]))
	{
		/* a body that the physics lost, say */
		*out = self->gas->outside;
		return FALSE;
	}
	if (!_lrg_air_gas_state_sample (self->gas, point, out))
		return FALSE;
	/* what the air is made of at that height, where a game asked for layers */
	if (self->layers != NULL && !out->outside)
		(void) _lrg_air_layer_state_at (self->layers, out->room, point[1], out);
	if (out->outside)
		_lrg_air_wind_state_sample (self->wind, point, TRUE, out->velocity);
	for (i = 0; i < self->n_jets; i++)
		if (self->jets[i].room == out->room)
			add_jet (&self->jets[i], point, out->velocity);
	for (i = 0; i < self->n_details && !coarse; i++)
		add_detail (self->details[i], point, out);
	for (i = 0; i < self->n_puffs; i++)
		if (!self->puffs[i].soft || (skip == AIR_NO_MOVER && !coarse))
			add_puff (&self->puffs[i], point, out->velocity);
	for (i = 0; i < self->n_movers; i++)
		if (self->movers[i].id != skip)
			add_mover (&self->movers[i], point, out->velocity);
	return TRUE;
}

gboolean
lrg_air_state_sample (LrgAirState  *self,
                      const gfloat *point,
                      LrgAirSample *out)
{
	g_return_val_if_fail (self != NULL && point != NULL && out != NULL, FALSE);
	return _lrg_air_state_sample (self, point, AIR_NO_MOVER, FALSE, out);
}

void
lrg_air_state_get_velocity (LrgAirState  *self,
                            const gfloat *point,
                            gfloat       *out_velocity)
{
	LrgAirSample sample;

	g_return_if_fail (self != NULL && point != NULL && out_velocity != NULL);
	(void) _lrg_air_state_sample (self, point, AIR_NO_MOVER, FALSE, &sample);
	memcpy (out_velocity, sample.velocity, sizeof sample.velocity);
}

gdouble
_lrg_air_state_get_pressure_outside (LrgAirState *self,
                                     gdouble      height)
{
	const LrgAirSample *air = &self->gas->outside;

	/* as _lrg_air_gas_state_sample() has it */
	return MAX (air->pressure - (gdouble) air->density * self->gas->gravity * height, 0.0);
}

guint
_lrg_air_state_get_n_movers (LrgAirState *self)
{
	return self->n_movers;
}

gfloat
_lrg_air_state_get_mover (LrgAirState *self,
                          guint        index,
                          gfloat      *out_center,
                          gfloat      *out_velocity)
{
	memcpy (out_center, self->movers[index].center, 3 * sizeof (gfloat));
	memcpy (out_velocity, self->movers[index].velocity, 3 * sizeof (gfloat));
	return self->movers[index].radius;
}

static gpointer
copy_array (const GArray *array,
            gsize         size)
{
	return array->len > 0 ? g_memdup2 (array->data, array->len * size) : NULL;
}

static void
make_state (LrgAirFlow *self)
{
	LrgAirState *fresh = g_atomic_rc_box_new0 (LrgAirState);
	LrgAirState *old;
	guint        i;

	fresh->gas = _lrg_air_gas_state_new (self->gas);
	fresh->layers = self->layers != NULL ? _lrg_air_layer_state_new (self->layers) : NULL;
	fresh->wind = _lrg_air_wind_state_new (self->wind);
	fresh->n_jets = self->jets->len;
	fresh->jets = copy_array (self->jets, sizeof (Jet));
	fresh->n_puffs = self->puffs->len;
	fresh->puffs = copy_array (self->puffs, sizeof (Puff));
	fresh->n_movers = self->movers->len;
	fresh->movers = copy_array (self->movers, sizeof (Mover));
	fresh->n_details = self->details->len;
	fresh->details = g_new (AirDetail *, self->details->len + 1u);
	for (i = 0; i < self->details->len; i++)
		fresh->details[i] = g_atomic_rc_box_acquire (g_array_index (self->details, OwnedDetail, i).detail);
	for (i = 0; i < fresh->n_jets; i++)
	{
		LrgAirSample there;

		fresh->jets[i].room = 0;
		if (_lrg_air_gas_state_sample (fresh->gas, fresh->jets[i].center, &there))
			fresh->jets[i].room = there.room;
	}
	g_mutex_lock (&self->lock);
	old = self->state;
	self->state = fresh;
	g_mutex_unlock (&self->lock);
	if (old != NULL)
		lrg_air_state_unref (old);
}

/* ==========================================================================
 * LrgAirFlow
 * ========================================================================== */

gdouble
_lrg_air_flow_get_facade (LrgAirFlow   *self,
                          const gfloat *point,
                          const gfloat *normal)
{
	return self->now != NULL ? _lrg_air_wind_state_pressure (self->wind, self->now, point, normal) : 0.0;
}

static gdouble
on_facade (const gfloat *point,
           const gfloat *normal,
           gpointer      user_data)
{
	return _lrg_air_flow_get_facade (user_data, point, normal);
}

void
lrg_air_flow_step (LrgAirFlow *self,
                   gdouble     dt)
{
	LrgAirSample outside;
	guint        i;

	g_return_if_fail (LRG_IS_AIR_FLOW (self));
	g_return_if_fail (dt >= 0.0 && isfinite (dt));

	self->still += self->still >= 0.0 ? dt : 0.0;
	self->behind += self->still >= 0.0 ? dt : 0.0;
	if (self->grid != NULL)
	{
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (self->grid);

		if (lrg_air_snapshot_get_serial (snap) != self->serial)
		{
			gboolean first = self->serial == G_MAXUINT64;

			self->serial = lrg_air_snapshot_get_serial (snap);
			if (self->still < 0.0)
				self->behind = 0.0;
			self->still = first ? REST : 0.0;
			lrg_air_gas_set_snapshot (self->gas, snap);
			if (self->layers != NULL)
				lrg_air_layers_set_snapshot (self->layers, snap);
		}
		/* the wind goes round it anew once it is at rest: that takes a
		 * moment on another thread.  Where something always moves it cannot
		 * wait for that. */
		if (self->still >= REST || (self->still >= 0.0 && self->behind >= PATIENCE))
		{
			self->behind = 0.0;
			lrg_air_wind_set_snapshot (self->wind, snap);
			self->still = -1.0;
		}
	}
	lrg_air_gas_get_outside (self->gas, &outside);
	g_object_set (self->wind, "density", CLAMP (outside.density, 0.0f, 2000.0f), NULL);
	lrg_air_wind_step (self->wind, dt);
	_lrg_air_wind_state_free (self->now);
	self->now = _lrg_air_wind_state_new (self->wind);
	lrg_air_gas_step (self->gas, dt);
	if (self->layers != NULL)
	{
		/* people, doors and cars drag a wake behind them, and that mixes the
		 * layers of the room they go through */
		for (i = 0; i < self->movers->len; i++)
		{
			const Mover *mover = &g_array_index (self->movers, Mover, i);

			_lrg_air_layers_wake (self->layers, mover->center, (gdouble) mover->radius, mover->velocity);
		}
		lrg_air_layers_step (self->layers, dt);
	}
	for (i = self->puffs->len; i > 0; i--)
	{
		Puff        *puff = &g_array_index (self->puffs, Puff, i - 1u);
		const gfloat after = MAX (puff->left - (gfloat) dt, 0.0f);

		if (puff->left <= 0.0f)
		{
			g_array_remove_index_fast (self->puffs, i - 1u);
			continue;
		}
		/* its mean over the step, so that a blast gives the same push at every
		 * frame rate, and one shorter than a step any at all */
		puff->share = after > 0.0f ? (puff->left - 0.5f * (gfloat) dt) / puff->duration
		                           : 0.5f * puff->left / (gfloat) dt * (puff->left / puff->duration);
		puff->left = after;
	}
	make_state (self);
	g_array_set_size (self->movers, 0);
	_lrg_air_follow_step (self, (gfloat) dt);
}

void
lrg_air_flow_finish (LrgAirFlow *self)
{
	g_return_if_fail (LRG_IS_AIR_FLOW (self));
	lrg_air_wind_finish (self->wind);
}

LrgAirState *
lrg_air_flow_ref_state (LrgAirFlow *self)
{
	LrgAirState *state;

	g_return_val_if_fail (LRG_IS_AIR_FLOW (self), NULL);

	g_mutex_lock (&self->lock);
	state = lrg_air_state_ref (self->state);
	g_mutex_unlock (&self->lock);
	return state;
}

void
_lrg_air_flow_set_inside_func (LrgAirFlow    *self,
                               AirInsideFunc  func,
                               gpointer       data)
{
	self->inside = func;
	self->inside_data = data;
}

gboolean
lrg_air_flow_sample (LrgAirFlow   *self,
                     const gfloat *point,
                     LrgAirSample *out)
{
	g_autoptr(LrgAirState) state = NULL;

	g_return_val_if_fail (LRG_IS_AIR_FLOW (self) && point != NULL && out != NULL, FALSE);
	if (self->inside != NULL && self->inside (point, out, self->inside_data))
		return TRUE;
	state = lrg_air_flow_ref_state (self);
	return lrg_air_state_sample (state, point, out);
}

gboolean
_lrg_air_flow_sample_coarse (LrgAirFlow   *self,
                             const gfloat *point,
                             LrgAirSample *out)
{
	g_autoptr(LrgAirState) state = lrg_air_flow_ref_state (self);

	return _lrg_air_state_sample (state, point, AIR_NO_MOVER, TRUE, out);
}

void
lrg_air_flow_get_velocity (const gfloat *point,
                           gfloat       *out_velocity,
                           gpointer      flow)
{
	g_autoptr(LrgAirState) state = NULL;

	g_return_if_fail (LRG_IS_AIR_FLOW (flow) && point != NULL && out_velocity != NULL);
	state = lrg_air_flow_ref_state (flow);
	lrg_air_state_get_velocity (state, point, out_velocity);
}

gboolean
lrg_air_flow_get_pressure_drop (LrgAirFlow   *self,
                                const gfloat *point,
                                const gfloat *normal,
                                gfloat        half_depth,
                                gdouble      *out_drop)
{
	g_autoptr(LrgAirState) state = NULL;
	gfloat                 cell = 0.125f;
	LrgAirSample           sample[2];
	guint                  side;
	guint                  k;

	g_return_val_if_fail (LRG_IS_AIR_FLOW (self) && point != NULL && normal != NULL && out_drop != NULL, FALSE);

	*out_drop = 0.0;
	state = lrg_air_flow_ref_state (self);
	if (self->grid != NULL)
	{
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (self->grid);

		cell = lrg_air_snapshot_get_cell_size (snap, 0);
	}
	for (side = 0; side < 2; side++)
	{
		const gfloat way = side == 0 ? -1.0f : 1.0f;
		gfloat       out[3];
		gfloat       at[3];

		/* out of the cells it is in */
		for (k = 0; k < 3; k++)
		{
			out[k] = way * normal[k];
			at[k] = point[k] + (half_depth + 1.8f * cell) * out[k];
		}
		if (!_lrg_air_state_sample (state, at, AIR_NO_MOVER, TRUE, &sample[side]))
			return FALSE;
		if (sample[side].outside)
			sample[side].pressure += _lrg_air_flow_get_facade (self, point, out);
	}
	if (sample[0].room == sample[1].room || (sample[0].outside && sample[1].outside))
		return FALSE;
	*out_drop = sample[0].pressure - sample[1].pressure;
	return TRUE;
}

static gboolean
are_numbers (const gfloat *v)
{
	return isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]);
}

static void
aim (Jet          *jet,
     const gfloat *point,
     const gfloat *direction,
     gfloat        speed)
{
	gfloat length = hypotf (hypotf (direction[0], direction[1]), direction[2]);
	guint  k;

	memcpy (jet->center, point, sizeof jet->center);
	for (k = 0; k < 3; k++)
		jet->normal[k] = length > 0.0f ? direction[k] / length : (k == 1 ? -1.0f : 0.0f);
	jet->speed = CLAMP (speed, -FASTEST, FASTEST);
}

guint
lrg_air_flow_add_jet (LrgAirFlow   *self,
                      const gfloat *point,
                      const gfloat *direction,
                      gfloat        area,
                      gfloat        speed)
{
	Jet jet;

	g_return_val_if_fail (LRG_IS_AIR_FLOW (self) && point != NULL && direction != NULL && area > 0.0f, 0);
	g_return_val_if_fail (are_numbers (point) && are_numbers (direction) && isfinite (area) && isfinite (speed), 0);

	memset (&jet, 0, sizeof jet);
	jet.id = ++self->next_id;
	jet.area = area;
	aim (&jet, point, direction, speed);
	g_array_append_val (self->jets, jet);
	return jet.id;
}

void
lrg_air_flow_set_jet (LrgAirFlow   *self,
                      guint         jet,
                      const gfloat *point,
                      const gfloat *direction,
                      gfloat        speed)
{
	guint i;

	g_return_if_fail (LRG_IS_AIR_FLOW (self) && point != NULL && direction != NULL);
	g_return_if_fail (are_numbers (point) && are_numbers (direction) && isfinite (speed));
	for (i = 0; i < self->jets->len; i++)
		if (g_array_index (self->jets, Jet, i).id == jet)
			aim (&g_array_index (self->jets, Jet, i), point, direction, speed);
}

void
lrg_air_flow_remove_jet (LrgAirFlow *self,
                         guint       jet)
{
	guint i;

	g_return_if_fail (LRG_IS_AIR_FLOW (self));
	for (i = self->jets->len; i > 0; i--)
		if (g_array_index (self->jets, Jet, i - 1u).id == jet)
			g_array_remove_index (self->jets, i - 1u);
}

static void
puff (LrgAirFlow   *self,
      const gfloat *point,
      gfloat        radius,
      gfloat        speed,
      gfloat        duration,
      gboolean      soft)
{
	Puff puff;

	g_return_if_fail (are_numbers (point) && isfinite (radius) && isfinite (speed) && isfinite (duration));

	memcpy (puff.center, point, sizeof puff.center);
	puff.radius = radius;
	puff.speed = CLAMP (speed, -FASTEST, FASTEST);
	puff.duration = puff.left = duration;
	puff.share = 1.0f;
	puff.soft = soft;
	g_array_append_val (self->puffs, puff);
}

void
lrg_air_flow_puff (LrgAirFlow   *self,
                   const gfloat *point,
                   gfloat        radius,
                   gfloat        speed,
                   gfloat        duration)
{
	g_return_if_fail (LRG_IS_AIR_FLOW (self) && point != NULL && radius > 0.0f && duration > 0.0f);
	puff (self, point, radius, speed, duration, FALSE);
}

void
_lrg_air_flow_blast (LrgAirFlow   *self,
                     const gfloat *point,
                     gfloat        radius,
                     gfloat        speed,
                     gfloat        duration)
{
	puff (self, point, radius, speed, duration, TRUE);
}

void
lrg_air_flow_set_mover (LrgAirFlow   *self,
                        guint         id,
                        const gfloat *center,
                        gfloat        radius,
                        const gfloat *velocity)
{
	Mover  mover;
	gfloat speed;
	guint  k;

	g_return_if_fail (LRG_IS_AIR_FLOW (self) && center != NULL && velocity != NULL);
	/* what a game lost out of its hands moves nothing */
	if (!are_numbers (center) || !are_numbers (velocity) || !(radius > 0.0f) || !isfinite (radius))
		return;
	mover.id = id;
	memcpy (mover.center, center, sizeof mover.center);
	mover.radius = radius;
	speed = hypotf (hypotf (velocity[0], velocity[1]), velocity[2]);
	for (k = 0; k < 3; k++)
		mover.velocity[k] = velocity[k] * (speed > FASTEST ? FASTEST / speed : 1.0f);
	g_array_append_val (self->movers, mover);
}

void
_lrg_air_flow_set_detail (LrgAirFlow    *self,
                          gconstpointer  owner,
                          AirDetail     *detail)
{
	OwnedDetail fresh;
	guint       i;

	for (i = 0; i < self->details->len; i++)
		if (g_array_index (self->details, OwnedDetail, i).owner == owner)
		{
			_lrg_air_detail_unref (g_array_index (self->details, OwnedDetail, i).detail);
			g_array_remove_index (self->details, i);
			break;
		}
	if (detail == NULL)
		return;
	fresh.owner = owner;
	fresh.detail = detail;
	g_array_append_val (self->details, fresh);
}

gfloat *
_lrg_air_flow_copy_detail (LrgAirFlow    *self,
                           gconstpointer  owner)
{
	guint i;

	for (i = 0; i < self->details->len; i++)
	{
		const OwnedDetail *d = &g_array_index (self->details, OwnedDetail, i);

		if (d->owner == owner)
			return g_memdup2 (d->detail->data, 5u * sizeof (gfloat) * (gsize) d->detail->n[0] * (gsize) d->detail->n[1]
			                                   * (gsize) d->detail->n[2]);
	}
	return NULL;
}

LrgAirGrid *
lrg_air_flow_get_grid (LrgAirFlow *self)
{
	g_return_val_if_fail (LRG_IS_AIR_FLOW (self), NULL);
	return self->grid;
}

LrgAirGas *
lrg_air_flow_get_gas (LrgAirFlow *self)
{
	g_return_val_if_fail (LRG_IS_AIR_FLOW (self), NULL);
	return self->gas;
}

LrgAirWind *
lrg_air_flow_get_wind (LrgAirFlow *self)
{
	g_return_val_if_fail (LRG_IS_AIR_FLOW (self), NULL);
	return self->wind;
}

LrgAirLayers *
lrg_air_flow_get_layers (LrgAirFlow *self)
{
	g_return_val_if_fail (LRG_IS_AIR_FLOW (self), NULL);
	return self->layers;
}

void
lrg_air_flow_set_layered (LrgAirFlow *self,
                          gboolean    layered)
{
	g_return_if_fail (LRG_IS_AIR_FLOW (self));

	if (layered == (self->layers != NULL))
		return;
	if (!layered)
	{
		g_clear_object (&self->layers);
		make_state (self);
		return;
	}
	self->layers = lrg_air_layers_new (self->gas);
	if (self->grid != NULL)
	{
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (self->grid);

		lrg_air_layers_set_snapshot (self->layers, snap);
	}
	lrg_air_layers_step (self->layers, 0.0);
	make_state (self);
}

static void
lrg_air_flow_finalize (GObject *object)
{
	LrgAirFlow *self = LRG_AIR_FLOW (object);
	guint       i;

	lrg_air_gas_set_wind_func (self->gas, NULL, NULL, NULL);
	_lrg_air_wind_state_free (self->now);
	lrg_air_state_unref (self->state);
	g_clear_object (&self->layers);
	for (i = 0; i < self->details->len; i++)
		_lrg_air_detail_unref (g_array_index (self->details, OwnedDetail, i).detail);
	g_array_unref (self->details);
	g_array_unref (self->jets);
	g_array_unref (self->puffs);
	g_array_unref (self->movers);
	g_clear_object (&self->grid);
	g_clear_object (&self->gas);
	g_clear_object (&self->wind);
	g_mutex_clear (&self->lock);
	G_OBJECT_CLASS (lrg_air_flow_parent_class)->finalize (object);
}

static void
lrg_air_flow_class_init (LrgAirFlowClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_flow_finalize;
}

static void
lrg_air_flow_init (LrgAirFlow *self)
{
	g_mutex_init (&self->lock);
	self->gas = lrg_air_gas_new (NULL);
	self->wind = lrg_air_wind_new ();
	self->serial = G_MAXUINT64;
	self->jets = g_array_new (FALSE, TRUE, sizeof (Jet));
	self->puffs = g_array_new (FALSE, TRUE, sizeof (Puff));
	self->movers = g_array_new (FALSE, TRUE, sizeof (Mover));
	self->details = g_array_new (FALSE, TRUE, sizeof (OwnedDetail));
	lrg_air_gas_set_wind_func (self->gas, on_facade, self, NULL);
	make_state (self);
}

LrgAirFlow *
lrg_air_flow_new (LrgAirGrid *grid)
{
	LrgAirFlow *self;

	g_return_val_if_fail (grid == NULL || LRG_IS_AIR_GRID (grid), NULL);
	self = g_object_new (LRG_TYPE_AIR_FLOW, NULL);
	if (grid != NULL)
	{
		self->grid = g_object_ref (grid);
		lrg_air_flow_step (self, 0.0);
	}
	return self;
}
