/* lrg-open-air.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-flow-private.h"
#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-replay.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-open-air-private.h"

/* What is missing at d from its middle is missing * exp (-(d / radius)^2): all of it is
 * pi^1.5 radius^3 missing */
#define WHOLE     (5.568327996831708)
#define FORGOTTEN (0.005)
#define VERSION   1u

typedef struct
{
	gdouble at[3];
	gdouble radius;
	gdouble volume;       /* m3 without oxygen */
	gdouble rise;         /* m/s */
} Pocket;

struct _LrgOpenAir
{
	GObject    parent_instance;

	Pocket     pockets[LRG_OPEN_AIR_MOST];
	guint      n;
	gdouble    time;      /* s of the level that it was stepped to */
	GWeakRef   flow;
	guint      flow_wait;
};

static void lrg_open_air_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgOpenAir, lrg_open_air, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_open_air_stateful_init))

static gdouble
missing_of (const Pocket *pocket)
{
	return pocket->volume / (WHOLE * pocket->radius * pocket->radius * pocket->radius);
}

/* as large as it has to be, so that not more is missing than there is */
static void
make_room (Pocket *pocket)
{
	const gdouble least = lrg_det_cbrt (pocket->volume / (0.98 * WHOLE));

	pocket->radius = MAX (pocket->radius, least);
}

/* Two clouds that are one from now on: their middle by what is missing in each, and as wide as
 * both were with the way between them. */
static void
join (Pocket       *into,
      const Pocket *other)
{
	const gdouble all = into->volume + other->volume, a = into->volume / all, b = other->volume / all;
	gdouble       wide = 0.0;
	guint         k;

	for (k = 0; k < 3; k++)
	{
		const gdouble way = other->at[k] - into->at[k];

		wide += way * way;
		into->at[k] += b * way;
	}
	/* the second moments add up; that of such a cloud is 1.5 radius^2 */
	into->radius = sqrt (a * into->radius * into->radius + b * other->radius * other->radius + a * b * wide / 1.5);
	into->rise = a * into->rise + b * other->rise;
	into->volume = all;
	make_room (into);
}

void
lrg_open_air_take (LrgOpenAir   *self,
                   const gfloat *point,
                   gdouble       radius,
                   gdouble       volume,
                   gdouble       rise)
{
	Pocket  one;
	gdouble nearest = G_MAXDOUBLE;
	guint   i, k, which = 0;

	g_return_if_fail (LRG_IS_OPEN_AIR (self) && point != NULL);
	if (!(volume > 0.0) || !(volume < 1e9) || !isfinite (point[0] + point[1] + point[2]))
		return;
	for (k = 0; k < 3; k++)
		one.at[k] = (gdouble) point[k];
	one.radius = isfinite (radius) ? CLAMP (radius, 0.05, 1e3) : 0.05;
	one.volume = volume;
	one.rise = isfinite (rise) ? CLAMP (rise, -20.0, 40.0) : 0.0;
	make_room (&one);
	for (i = 0; i < self->n; i++)
	{
		const Pocket *other = &self->pockets[i];
		gdouble       apart = 0.0;

		for (k = 0; k < 3; k++)
			apart += (other->at[k] - one.at[k]) * (other->at[k] - one.at[k]);
		apart = sqrt (apart) / (other->radius + one.radius);
		if (apart < nearest)
		{
			nearest = apart;
			which = i;
		}
	}
	if (self->n > 0 && (nearest < 0.25 || self->n == LRG_OPEN_AIR_MOST))
		join (&self->pockets[which], &one);
	else
		self->pockets[self->n++] = one;
}

gdouble
lrg_open_air_get_share (LrgOpenAir   *self,
                        const gfloat *point)
{
	gdouble left = 1.0;
	guint   i, k;

	g_return_val_if_fail (LRG_IS_OPEN_AIR (self) && point != NULL, 1.0);
	for (i = 0; i < self->n; i++)
	{
		const Pocket *one = &self->pockets[i];
		gdouble       square = 0.0;

		for (k = 0; k < 3; k++)
			square += (one->at[k] - (gdouble) point[k]) * (one->at[k] - (gdouble) point[k]);
		square /= one->radius * one->radius;
		if (square < 16.0)
			left *= 1.0 - missing_of (one) * lrg_det_exp (-square);
	}
	return CLAMP (left, 0.0, 1.0);
}

gdouble
lrg_open_air_get_missing (LrgOpenAir *self)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_OPEN_AIR (self), 0.0);
	for (i = 0; i < self->n; i++)
		sum += self->pockets[i].volume;
	return sum;
}

guint
lrg_open_air_get_count (LrgOpenAir *self)
{
	g_return_val_if_fail (LRG_IS_OPEN_AIR (self), 0);
	return self->n;
}

void
lrg_open_air_step (LrgOpenAir   *self,
                   const gfloat *wind,
                   gdouble       dt)
{
	gdouble blows;
	guint   i, n = 0;

	g_return_if_fail (LRG_IS_OPEN_AIR (self) && wind != NULL);
	if (!(dt > 0.0) || !isfinite (dt) || !isfinite (wind[0] + wind[1] + wind[2]))
		return;
	blows = sqrt ((gdouble) (wind[0] * wind[0] + wind[1] * wind[1] + wind[2] * wind[2]));
	for (i = 0; i < self->n; i++)
	{
		Pocket one = self->pockets[i];

		one.at[0] += (gdouble) wind[0] * dt;
		one.at[1] += ((gdouble) wind[1] + one.rise) * dt;
		one.at[2] += (gdouble) wind[2] * dt;
		/* It grows by what turns in the wind, a tenth to a fifth of its speed, by the little air
		 * always moves, and by a quarter of its own way up (Morton, Taylor and Turner 1956 for a
		 * thermal) */
		one.radius += (0.15 * blows + 0.10 + 0.25 * fabs (one.rise)) * dt;
		/* what it takes along slows it down, by its size */
		one.rise *= 1.0 - CLAMP (0.75 * fabs (one.rise) / one.radius * dt, 0.0, 0.5);
		if (missing_of (&one) > FORGOTTEN)
			self->pockets[n++] = one;
	}
	self->n = n;
}

static GQuark
open_air_quark (void)
{
	static GQuark quark = 0;

	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-open-air");
	return quark;
}

gboolean
_lrg_open_air_is_used (LrgWorld3D *world)
{
	return g_object_get_qdata (G_OBJECT (world), open_air_quark ()) != NULL;
}

void
_lrg_open_air_move_time (LrgOpenAir *self,
                         gdouble     seconds)
{
	self->time += seconds;
}

LrgOpenAir *
lrg_open_air_of (LrgWorld3D *world)
{
	LrgOpenAir *self;
	gdouble     now;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	self = g_object_get_qdata (G_OBJECT (world), open_air_quark ());
	now = lrg_world3d_get_fixed_time (world);
	if (self == NULL)
	{
		self = lrg_open_air_new ();
		self->time = now;
		g_object_set_qdata_full (G_OBJECT (world), open_air_quark (), self, g_object_unref);
	}
	if (now > self->time)
	{
		gfloat wind[3] = { 0.0f, 0.0f, 0.0f };

		if (self->n > 0)
		{
			LrgAirFlowComponent *air = _lrg_air_flow_component_seek (&self->flow, &self->flow_wait, world);
			LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
			LrgAirSample         sample;
			const gfloat         at[3] = { (gfloat) self->pockets[0].at[0], (gfloat) self->pockets[0].at[1], (gfloat) self->pockets[0].at[2] };

			if (flow != NULL)
				(void) (_lrg_air_flow_sample_coarse (flow, at, &sample) && memcpy (wind, sample.velocity, sizeof wind));
			lrg_open_air_step (self, wind, MIN (now - self->time, 1.0));
		}
		self->time = now;
	}
	return self;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static const gchar *
lrg_open_air_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "open-air";
}

static void
lrg_open_air_save_state (LrgSimStateful *stateful,
                         LrgStateBuffer *buffer)
{
	LrgOpenAir *self = LRG_OPEN_AIR (stateful);
	guint       i, k;

	lrg_state_buffer_write_uint32 (buffer, VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->n);
	lrg_state_buffer_write_double (buffer, self->n > 0 ? self->time : 0.0);
	for (i = 0; i < self->n; i++)
	{
		const Pocket *one = &self->pockets[i];

		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, one->at[k]);
		lrg_state_buffer_write_double (buffer, one->radius);
		lrg_state_buffer_write_double (buffer, one->volume);
		lrg_state_buffer_write_double (buffer, one->rise);
	}
}

static gboolean
lrg_open_air_load_state (LrgSimStateful  *stateful,
                         LrgStateBuffer  *buffer,
                         GError         **error)
{
	LrgOpenAir   *self = LRG_OPEN_AIR (stateful);
	const guint32 version = lrg_state_buffer_read_uint32 (buffer);
	const guint32 n = lrg_state_buffer_read_uint32 (buffer);
	const gdouble time = lrg_state_buffer_read_double (buffer);
	Pocket        pockets[LRG_OPEN_AIR_MOST];
	gboolean      good = version == VERSION && n <= LRG_OPEN_AIR_MOST && isfinite (time);
	guint         i, k;

	for (i = 0; good && i < n; i++)
	{
		Pocket *one = &pockets[i];

		for (k = 0; k < 3; k++)
			good = fabs (one->at[k] = lrg_state_buffer_read_double (buffer)) <= 1e8 && good;
		one->radius = lrg_state_buffer_read_double (buffer);
		one->volume = lrg_state_buffer_read_double (buffer);
		one->rise = lrg_state_buffer_read_double (buffer);
		good = good && fabs (one->rise) <= 1e3 && one->radius >= 1e-3 && one->radius <= 1e8 && one->volume > 0.0 && isfinite (one->volume) && missing_of (one) <= 1.0;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!good)
	{
		g_set_error (error, LRG_REPLAY_ERROR, version == VERSION ? LRG_REPLAY_ERROR_PARSE : LRG_REPLAY_ERROR_VERSION, "this is no state of open air");
		return FALSE;
	}
	self->n = n;
	self->time = time;
	memcpy (self->pockets, pockets, n * sizeof *pockets);
	return TRUE;
}

static void
lrg_open_air_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_open_air_get_state_id;
	iface->save_state = lrg_open_air_save_state;
	iface->load_state = lrg_open_air_load_state;
}

static void
lrg_open_air_finalize (GObject *object)
{
	g_weak_ref_clear (&LRG_OPEN_AIR (object)->flow);
	G_OBJECT_CLASS (lrg_open_air_parent_class)->finalize (object);
}

static void
lrg_open_air_class_init (LrgOpenAirClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_open_air_finalize;
}

static void
lrg_open_air_init (LrgOpenAir *self)
{
	g_weak_ref_init (&self->flow, NULL);
}

LrgOpenAir *
lrg_open_air_new (void)
{
	return g_object_new (LRG_TYPE_OPEN_AIR, NULL);
}
