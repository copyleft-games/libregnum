/* lrg-smoke-veil.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Each puff is a ball that is thickest in its middle (Gauss).  How much of it a line of sight goes
 * through is known in closed form but for the error function, which is a logistic curve here: right
 * to a hundredth, and the same on every machine.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-flow-private.h"
#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-replay.h"
#include "../replay/lrg-sim-stateful.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-flame-level-private.h"
#include "lrg-smoke-veil-private.h"

#define VERSION   1u
#define THIN      0.02       /* optical depth through its middle at which a puff is forgotten */
#define HIDDEN    2.9957     /* ln 20 */
#define TICK      0.1        /* s */
#define FORGETS   120.0      /* s in which nobody asked: then it is gone */
#define TWO_PI    6.283185307179586

typedef struct
{
	gdouble at[3];
	gdouble radius;           /* one sigma */
	gdouble cover;            /* m2 */
	gdouble rise;             /* m/s */
} Puff;

struct _LrgSmokeVeil
{
	GObject  parent_instance;

	Puff     puffs[LRG_SMOKE_VEIL_MOST];
	guint    n;
	gdouble  time;            /* of the level it is of */
	GWeakRef flow;
	guint    flow_wait;
};

static void lrg_smoke_veil_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgSmokeVeil, lrg_smoke_veil, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_smoke_veil_stateful_init))

/* of one sigma: what a straight line through its middle meets */
static gdouble
thickest (const Puff *one)
{
	return one->cover / (TWO_PI * one->radius * one->radius);
}

/* share of a normal curve below @x */
static gdouble
below (gdouble x)
{
	return x < -6.0 ? 0.0 : x > 6.0 ? 1.0 : 1.0 / (1.0 + lrg_det_exp (-1.5976 * x - 0.07056 * x * x * x));
}

/* its middle by what each covers, and as wide as both were with the way between them */
static void
join (Puff       *into,
      const Puff *other)
{
	const gdouble all = into->cover + other->cover, a = into->cover / all, b = other->cover / all;
	gdouble       wide = 0.0;
	guint         k;

	for (k = 0; k < 3; k++)
	{
		const gdouble way = other->at[k] - into->at[k];

		wide += way * way;
		into->at[k] += b * way;
	}
	into->radius = sqrt (a * into->radius * into->radius + b * other->radius * other->radius + a * b * wide / 3.0);
	into->rise = a * into->rise + b * other->rise;
	into->cover = all;
}

void
lrg_smoke_veil_add (LrgSmokeVeil *self,
                    const gfloat *point,
                    gdouble       radius,
                    gdouble       cover,
                    gdouble       rise)
{
	Puff    one;
	gdouble nearest = G_MAXDOUBLE;
	guint   i, k, which = 0;

	g_return_if_fail (LRG_IS_SMOKE_VEIL (self) && point != NULL);
	if (!(cover > 0.0) || !(cover < 1e12) || !isfinite (point[0] + point[1] + point[2]))
		return;
	for (k = 0; k < 3; k++)
		one.at[k] = (gdouble) point[k];
	one.radius = isfinite (radius) ? CLAMP (radius, 0.05, 1e3) : 0.05;
	one.cover = cover;
	one.rise = isfinite (rise) ? CLAMP (rise, -20.0, 40.0) : 0.0;
	for (i = 0; i < self->n; i++)
	{
		const Puff *other = &self->puffs[i];
		gdouble     apart = 0.0;

		for (k = 0; k < 3; k++)
			apart += (other->at[k] - one.at[k]) * (other->at[k] - one.at[k]);
		apart = sqrt (apart) / (other->radius + one.radius);
		if (apart < nearest)
		{
			nearest = apart;
			which = i;
		}
	}
	/* what comes out of one thing step by step is one puff until it has gone on by a third of its width */
	if (self->n > 0 && (nearest < 0.33 || self->n == LRG_SMOKE_VEIL_MOST))
		join (&self->puffs[which], &one);
	else
		self->puffs[self->n++] = one;
}

void
lrg_smoke_veil_push (LrgSmokeVeil *self,
                     const gfloat *point,
                     gdouble       tnt)
{
	gdouble ball;
	guint   i, k, n = 0;

	g_return_if_fail (LRG_IS_SMOKE_VEIL (self) && point != NULL);
	if (!(tnt > 0.0) || !(tnt < 1e9) || !isfinite (point[0] + point[1] + point[2]))
		return;
	/* as far as what is seen of it is cleared: CLEARS of the boxes of flames */
	ball = 5.5 * lrg_det_cbrt (tnt);
	for (i = 0; i < self->n; i++)
	{
		Puff    one = self->puffs[i];
		gdouble way[3], far = 0.0, goes;

		for (k = 0; k < 3; k++)
		{
			way[k] = one.at[k] - (gdouble) point[k];
			far += way[k] * way[k];
		}
		far = sqrt (far);
		/* the ball takes room: all moves outwards until as much air lies within as before */
		goes = lrg_det_cbrt (far * far * far + ball * ball * ball) - far;
		if (far > 1e-6)
			for (k = 0; k < 3; k++)
				one.at[k] += way[k] / far * goes;
		/* what was stretched over a larger sphere is thinner; and in the fire, a third as wide, soot burns, dye does */
		one.radius += 0.5 * goes;
		one.cover *= 1.0 - 0.8 * lrg_det_exp (-far * far / (0.1 * ball * ball));
		if (thickest (&one) > THIN)
			self->puffs[n++] = one;
	}
	self->n = n;
}

gdouble
lrg_smoke_veil_get_depth (LrgSmokeVeil *self,
                          const gfloat *from,
                          const gfloat *to)
{
	gdouble way[3], length = 0.0, sum = 0.0;
	guint   i, k;

	g_return_val_if_fail (LRG_IS_SMOKE_VEIL (self) && from != NULL && to != NULL, 0.0);
	for (k = 0; k < 3; k++)
	{
		way[k] = (gdouble) to[k] - (gdouble) from[k];
		length += way[k] * way[k];
	}
	length = sqrt (length);
	if (!(length > 1e-9) || !isfinite (length))
		return 0.0;
	for (i = 0; i < self->n; i++)
	{
		const Puff *one = &self->puffs[i];
		gdouble     along = 0.0, square = 0.0;

		for (k = 0; k < 3; k++)
		{
			const gdouble off = one->at[k] - (gdouble) from[k];

			along += off * way[k] / length;
			square += off * off;
		}
		square = MAX (square - along * along, 0.0) / (one->radius * one->radius);
		if (square < 25.0)
			sum += thickest (one) * lrg_det_exp (-0.5 * square) * (below ((length - along) / one->radius) - below (-along / one->radius));
	}
	return sum;
}

gdouble
lrg_smoke_veil_get_reach (LrgSmokeVeil *self,
                          const gfloat *from,
                          const gfloat *way,
                          gdouble       far)
{
	gdouble low = 0.0, high = far;
	gfloat  to[3];
	guint   i, k;

	g_return_val_if_fail (LRG_IS_SMOKE_VEIL (self) && from != NULL && way != NULL, far);
	if (self->n == 0 || !(far > 0.0) || !isfinite (far))
		return far;
	for (k = 0; k < 3; k++)
		to[k] = from[k] + way[k] * (gfloat) far;
	if (lrg_smoke_veil_get_depth (self, from, to) <= HIDDEN)
		return far;
	for (i = 0; i < 16u; i++)
	{
		const gdouble middle = 0.5 * (low + high);

		for (k = 0; k < 3; k++)
			to[k] = from[k] + way[k] * (gfloat) middle;
		if (lrg_smoke_veil_get_depth (self, from, to) <= HIDDEN)
			low = middle;
		else
			high = middle;
	}
	return low;
}

gboolean
_lrg_smoke_veil_peek (LrgSmokeVeil *self,
                      guint         index,
                      gdouble      *out_at,
                      gdouble      *out_radius,
                      gdouble      *out_depth)
{
	const Puff *one = &self->puffs[MIN (index, LRG_SMOKE_VEIL_MOST - 1u)];

	if (index >= self->n)
		return FALSE;
	memcpy (out_at, one->at, sizeof one->at);
	*out_radius = one->radius;
	*out_depth = thickest (one);
	return TRUE;
}

guint
lrg_smoke_veil_get_count (LrgSmokeVeil *self)
{
	g_return_val_if_fail (LRG_IS_SMOKE_VEIL (self), 0);
	return self->n;
}

void
lrg_smoke_veil_step (LrgSmokeVeil *self,
                     const gfloat *wind,
                     gdouble       dt)
{
	gdouble blows;
	guint   i, n = 0;

	g_return_if_fail (LRG_IS_SMOKE_VEIL (self) && wind != NULL);
	if (!(dt > 0.0) || !isfinite (dt) || !isfinite (wind[0] + wind[1] + wind[2]))
		return;
	blows = sqrt ((gdouble) (wind[0] * wind[0] + wind[1] * wind[1] + wind[2] * wind[2]));
	for (i = 0; i < self->n; i++)
	{
		Puff one = self->puffs[i];

		one.at[0] += (gdouble) wind[0] * dt;
		one.at[1] += ((gdouble) wind[1] + one.rise) * dt;
		one.at[2] += (gdouble) wind[2] * dt;
		/* it grows by a fifteenth of the way that it went, as smoke does near the ground (Pasquill's
		 * curves for a cloudy day), by the little that air always moves, and by its own rise */
		one.radius += (0.067 * blows + 0.035 + 0.12 * fabs (one.rise)) * dt;
		one.rise *= 1.0 - CLAMP (0.36 * fabs (one.rise) / one.radius * dt, 0.0, 0.5);
		if (thickest (&one) > THIN)
			self->puffs[n++] = one;
	}
	self->n = n;
}

static GQuark
smoke_veil_quark (void)
{
	static GQuark quark = 0;

	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-smoke-veil");
	return quark;
}

gboolean
_lrg_smoke_veil_is_used (LrgWorld3D *world)
{
	return g_object_get_qdata (G_OBJECT (world), smoke_veil_quark ()) != NULL;
}

void
_lrg_smoke_veil_move_time (LrgSmokeVeil *self,
                           gdouble     seconds)
{
	self->time += seconds;
}

LrgSmokeVeil *
lrg_smoke_veil_of (LrgWorld3D *world)
{
	LrgSmokeVeil *self;
	gdouble       now;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	self = g_object_get_qdata (G_OBJECT (world), smoke_veil_quark ());
	now = lrg_world3d_get_fixed_time (world);
	if (self == NULL)
	{
		self = lrg_smoke_veil_new ();
		self->time = now;
		g_object_set_qdata_full (G_OBJECT (world), smoke_veil_quark (), self, g_object_unref);
	}
	if (self->n == 0 || now - self->time > FORGETS || now < self->time - 1.0)
	{
		self->n = 0;
		self->time = now;
	}
	else if (now - self->time >= TICK)
	{
		LrgAirFlowComponent *air = _lrg_air_flow_component_seek (&self->flow, &self->flow_wait, world);
		LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;

		/* always the same steps, whoever asks and how often */
		while (self->n > 0 && now - self->time >= TICK)
		{
			const gfloat at[3] = { (gfloat) self->puffs[0].at[0], (gfloat) self->puffs[0].at[1] + 1.0f, (gfloat) self->puffs[0].at[2] };
			gfloat       wind[3] = { 0.0f, 0.0f, 0.0f };
			LrgAirSample sample;

			if (flow != NULL && _lrg_air_flow_sample_coarse (flow, at, &sample))
				memcpy (wind, sample.velocity, sizeof wind);
			lrg_smoke_veil_step (self, wind, TICK);
			self->time += TICK;
		}
		if (self->n == 0)
			self->time = now;
	}
	return self;
}

/* What burns or smokes gives in a step of @dt.  Only numbers that are the same on every machine. */
void
_lrg_smoke_veil_give (LrgWorld3D       *world,
                      const FlameGiver *giver,
                      gdouble           dt)
{
	const LrgFlameFuel *fuel = &giver->fuel;
	gdouble             cover, radius, rise, high = 0.0;
	gfloat              at[3] = { giver->at[0], giver->at[1], giver->at[2] };

	if (fuel->heat > 0.0)
	{
		const gdouble gas = giver->watts / fuel->heat;

		if (giver->unlit)
			cover = gas * fuel->mist;
		else
		{
			/* m2 for a kg of soot (Mulholland and Croarkin 2000); it comes out above the flames
			 * (Heskestad), as fast as a plume of that heat goes there (McCaffrey) */
			cover = gas * fuel->smoke * 8700.0;
			high = MAX (0.235 * lrg_det_pow (MAX (1e-3 * giver->watts, 0.0), 0.4) - 2.04 * (gdouble) giver->radius, 0.0);
		}
		rise = giver->unlit ? 0.5 : 1.0 * lrg_det_pow (MAX (1e-3 * giver->watts, 0.0), 0.2);
	}
	else
	{
		cover = giver->rate * fuel->smoke * 3500.0;
		rise = 0.15;
	}
	if (!(cover > 0.0))
		return;
	at[1] += (gfloat) high;
	radius = MAX ((gdouble) giver->radius + 0.12 * high, 0.25);
	lrg_smoke_veil_add (lrg_smoke_veil_of (world), at, radius, cover * dt, rise);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static const gchar *
lrg_smoke_veil_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "smoke-veil";
}

static void
lrg_smoke_veil_save_state (LrgSimStateful *stateful,
                           LrgStateBuffer *buffer)
{
	LrgSmokeVeil *self = LRG_SMOKE_VEIL (stateful);
	guint         i, k;

	lrg_state_buffer_write_uint32 (buffer, VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->n);
	/* clear air is of no time: it does not matter when somebody asked last */
	lrg_state_buffer_write_double (buffer, self->n > 0 ? self->time : 0.0);
	for (i = 0; i < self->n; i++)
	{
		const Puff *one = &self->puffs[i];

		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, one->at[k]);
		lrg_state_buffer_write_double (buffer, one->radius);
		lrg_state_buffer_write_double (buffer, one->cover);
		lrg_state_buffer_write_double (buffer, one->rise);
	}
}

static gboolean
lrg_smoke_veil_load_state (LrgSimStateful  *stateful,
                           LrgStateBuffer  *buffer,
                           GError         **error)
{
	LrgSmokeVeil    *self = LRG_SMOKE_VEIL (stateful);
	const guint32    version = lrg_state_buffer_read_uint32 (buffer);
	const guint32    n = lrg_state_buffer_read_uint32 (buffer);
	const gdouble    time = lrg_state_buffer_read_double (buffer);
	g_autofree Puff *puffs = g_new0 (Puff, LRG_SMOKE_VEIL_MOST);
	gboolean         good = version == VERSION && n <= LRG_SMOKE_VEIL_MOST && isfinite (time);
	guint            i, k;

	for (i = 0; good && i < n; i++)
	{
		Puff *one = &puffs[i];

		for (k = 0; k < 3; k++)
			good = fabs (one->at[k] = lrg_state_buffer_read_double (buffer)) <= 1e8 && good;
		one->radius = lrg_state_buffer_read_double (buffer);
		one->cover = lrg_state_buffer_read_double (buffer);
		one->rise = lrg_state_buffer_read_double (buffer);
		good = good && fabs (one->rise) <= 1e3 && one->radius >= 1e-3 && one->radius <= 1e8 && one->cover > 0.0 && one->cover <= 1e15;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!good)
	{
		g_set_error (error, LRG_REPLAY_ERROR, version == VERSION ? LRG_REPLAY_ERROR_PARSE : LRG_REPLAY_ERROR_VERSION, "this is no state of a smoke veil");
		return FALSE;
	}
	self->n = n;
	self->time = time;
	memcpy (self->puffs, puffs, n * sizeof *puffs);
	return TRUE;
}

static void
lrg_smoke_veil_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_smoke_veil_get_state_id;
	iface->save_state = lrg_smoke_veil_save_state;
	iface->load_state = lrg_smoke_veil_load_state;
}

static void
lrg_smoke_veil_finalize (GObject *object)
{
	g_weak_ref_clear (&LRG_SMOKE_VEIL (object)->flow);
	G_OBJECT_CLASS (lrg_smoke_veil_parent_class)->finalize (object);
}

static void
lrg_smoke_veil_class_init (LrgSmokeVeilClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_smoke_veil_finalize;
}

static void
lrg_smoke_veil_init (LrgSmokeVeil *self)
{
	g_weak_ref_init (&self->flow, NULL);
}

LrgSmokeVeil *
lrg_smoke_veil_new (void)
{
	return g_object_new (LRG_TYPE_SMOKE_VEIL, NULL);
}
