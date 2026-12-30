/* lrg-wiper.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWiper: the motor turns a crank all round, which swings the arms to and fro: they go
 * by the cosine of its angle, slow at both ends.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-wiper.h"

#define STATE_VERSION 1u
#define ROUND         (2.0 * G_PI)

struct _LrgWiper
{
	GObject      parent_instance;
	LrgWiperSpec spec;
	gdouble      crank;       /* rad; 0 parked */
	gdouble      waits;       /* s until the next wipe */
	gdouble      wear;
	guint        wipes;
	gboolean     lies;        /* it did not move in the last step: it may be frozen on */
};

static void lrg_wiper_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgWiper, lrg_wiper, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_wiper_stateful_init))

gboolean
lrg_wiper_spec_init (LrgWiperSpec       *spec,
                     const LrgGlassSpec *pane,
                     gboolean            opposed)
{
	gdouble half, high;
	guint   i;

	g_return_val_if_fail (spec != NULL, FALSE);
	g_return_val_if_fail (pane != NULL, FALSE);

	memset (spec, 0, sizeof *spec);
	if (!lrg_glass_spec_check (pane, NULL))
		return FALSE;
	half = 0.5 * pane->width;
	high = pane->height;
	/* 70 times a minute; the law of the USA wants 45 or more (FMVSS 104) */
	spec->rate = 70.0 / 60.0;
	spec->pause = 4.0;
	spec->n_arms = 2;
	for (i = 0; i < 2; i++)
	{
		LrgWiperArm *arm = &spec->arms[i];

		arm->pivot_y = -0.06 * high;
		arm->outer = MIN (0.95 * half, 0.95 * high);
		arm->inner = 0.2 * arm->outer;
		if (opposed)
		{
			arm->pivot_x = (i == 0 ? -0.9 : 0.9) * half;
			arm->park = i == 0 ? 0.08 : G_PI - 0.08;
			arm->sweep = i == 0 ? 1.45 : -1.45;
		}
		else
		{
			arm->pivot_x = (i == 0 ? -0.8 : 0.1) * half;
			arm->park = 0.08;
			arm->sweep = i == 0 ? 1.5 : 1.8;
			if (i == 1)
			{
				arm->outer *= 0.9;
				arm->inner *= 0.9;
			}
		}
	}
	return TRUE;
}

static const gchar *
find_wrong (const LrgWiperSpec *spec)
{
	guint i;

	if (spec->n_arms < 1 || spec->n_arms > LRG_WIPER_ARMS)
		return "n_arms";
	if (!(spec->rate > 0.0 && spec->rate <= 10.0))
		return "rate";
	if (!(spec->pause >= 0.0 && spec->pause <= 3600.0))
		return "pause";
	for (i = 0; i < spec->n_arms; i++)
	{
		const LrgWiperArm *arm = &spec->arms[i];

		if (!(fabs (arm->pivot_x) <= 40.0 && fabs (arm->pivot_y) <= 40.0))
			return "pivot";
		if (!(arm->inner >= 0.0 && arm->outer > arm->inner && arm->outer <= 20.0))
			return "outer";
		if (!(fabs (arm->park) <= ROUND))
			return "park";
		if (!(fabs (arm->sweep) >= 0.01 && fabs (arm->sweep) <= 3.1))
			return "sweep";
	}
	return NULL;
}

gboolean
lrg_wiper_spec_check (const LrgWiperSpec  *spec,
                      GError             **error)
{
	const gchar *wrong;

	g_return_val_if_fail (spec != NULL, FALSE);

	wrong = find_wrong (spec);
	if (wrong == NULL)
		return TRUE;
	g_set_error (error, LRG_GLASS_ERROR, LRG_GLASS_ERROR_VALUE, "There are no wipers with such a \"%s\"", wrong);
	return FALSE;
}

static void
lrg_wiper_class_init (LrgWiperClass *klass)
{
}

static void
lrg_wiper_init (LrgWiper *self)
{
	self->lies = TRUE;
}

/* What is not used of it is nothing, so that equal ones are equal in saves. */
static void
take_spec (LrgWiper           *self,
           const LrgWiperSpec *spec)
{
	guint i;

	self->spec = *spec;
	for (i = spec->n_arms; i < LRG_WIPER_ARMS; i++)
		memset (&self->spec.arms[i], 0, sizeof self->spec.arms[i]);
}

LrgWiper *
lrg_wiper_new (const LrgWiperSpec  *spec,
               GError             **error)
{
	LrgWiper *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_wiper_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_WIPER, NULL);
	take_spec (self, spec);
	return self;
}

void
lrg_wiper_get_spec (LrgWiper     *self,
                    LrgWiperSpec *out)
{
	g_return_if_fail (LRG_IS_WIPER (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

static gdouble
swing_at (gdouble crank)
{
	return 0.5 * (1.0 - lrg_det_cos (crank));
}

/* How much is in the way of all the arms together. */
static gdouble
feel_hold (LrgWiper     *self,
           LrgGlassPane *pane,
           gdouble       ahead)
{
	const gdouble swing = swing_at (self->crank);
	gdouble       most = 0.0;
	guint         i;

	for (i = 0; i < self->spec.n_arms; i++)
	{
		const LrgWiperArm *arm = &self->spec.arms[i];
		const gdouble      holds = lrg_glass_pane_get_hold (pane, arm->pivot_x, arm->pivot_y, arm->inner, arm->outer, arm->park + arm->sweep * swing, ahead * arm->sweep);

		most = MAX (most, holds);
	}
	return most;
}

void
lrg_wiper_step (LrgWiper       *self,
                LrgGlassPane   *pane,
                guint           level,
                gdouble         power,
                gdouble         seconds,
                LrgWiperOutput *out)
{
	LrgWiperOutput did;
	gdouble        goes, was, from, to;
	guint          i, k, pieces;

	g_return_if_fail (LRG_IS_WIPER (self));
	g_return_if_fail (pane == NULL || LRG_IS_GLASS_PANE (pane));

	seconds = isfinite (seconds) ? CLAMP (seconds, 0.0, 1.0) : 0.0;
	power = isfinite (power) ? CLAMP (power, 0.0, 2.0) : 0.0;
	memset (&did, 0, sizeof did);
	if (level != 1)
		self->waits = 0.0;
	/* where it lies, it begins only when it is asked to */
	if (self->crank == 0.0 && level == 1 && self->waits > 0.0)
	{
		self->waits = MAX (self->waits - seconds, 0.0);
		power = 0.0;
	}
	if (self->crank == 0.0 && level == 0)
		power = 0.0;
	goes = power * self->spec.rate * ROUND * seconds;
	if (goes > 0.0 && pane != NULL && ((self->lies && feel_hold (self, pane, 0.0) >= power) || feel_hold (self, pane, self->crank < G_PI ? 1.0 : -1.0) >= power))
	{
		did.stuck = TRUE;
		goes = 0.0;
	}
	self->lies = goes <= 0.0;
	did.moving = goes > 0.0;
	/* long steps in pieces, so that a blade turns back where it should */
	pieces = (guint) (goes / 0.5) + 1;
	for (k = 0; k < pieces && goes > 0.0; k++)
	{
		was = self->crank;
		self->crank += goes / pieces;
		/* it ends exactly at both ends, and the rest of the piece is lost there */
		if (was < G_PI && self->crank >= G_PI)
			self->crank = G_PI;
		else if (self->crank >= ROUND)
			self->crank = ROUND;
		from = swing_at (was);
		to = swing_at (self->crank);
		for (i = 0; pane != NULL && i < self->spec.n_arms; i++)
		{
			const LrgWiperArm *arm = &self->spec.arms[i];

			did.pushed += lrg_glass_pane_wipe (pane, arm->pivot_x, arm->pivot_y, arm->inner, arm->outer, arm->park + arm->sweep * from, arm->park + arm->sweep * to,
			                                   self->wear);
		}
		if (self->crank == ROUND)
		{
			self->crank = 0.0;
			self->wipes++;
			if (level == 1)
				self->waits = self->spec.pause;
			if (level <= 1)
				break;
		}
	}
	did.wipes = self->wipes;
	if (out != NULL)
		*out = did;
}

gdouble
lrg_wiper_get_angle (LrgWiper *self,
                     guint     arm)
{
	g_return_val_if_fail (LRG_IS_WIPER (self), 0.0);
	g_return_val_if_fail (arm < self->spec.n_arms, 0.0);

	return self->spec.arms[arm].park + self->spec.arms[arm].sweep * swing_at (self->crank);
}

gdouble
lrg_wiper_get_swing (LrgWiper *self)
{
	g_return_val_if_fail (LRG_IS_WIPER (self), 0.0);

	return swing_at (self->crank);
}

gboolean
lrg_wiper_is_parked (LrgWiper *self)
{
	g_return_val_if_fail (LRG_IS_WIPER (self), FALSE);

	return self->crank == 0.0;
}

void
lrg_wiper_set_wear (LrgWiper *self,
                    gdouble   wear)
{
	g_return_if_fail (LRG_IS_WIPER (self));

	self->wear = isfinite (wear) ? CLAMP (wear, 0.0, 1.0) : 0.0;
}

gdouble
lrg_wiper_get_wear (LrgWiper *self)
{
	g_return_val_if_fail (LRG_IS_WIPER (self), 0.0);

	return self->wear;
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_wiper_get_state_id (LrgSimStateful *stateful)
{
	return "wiper";
}

static void
lrg_wiper_save_state (LrgSimStateful *stateful,
                      LrgStateBuffer *buffer)
{
	LrgWiper *self = LRG_WIPER (stateful);
	guint     i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->spec.n_arms);
	lrg_state_buffer_write_double (buffer, self->spec.rate);
	lrg_state_buffer_write_double (buffer, self->spec.pause);
	for (i = 0; i < self->spec.n_arms; i++)
	{
		const LrgWiperArm *arm = &self->spec.arms[i];

		lrg_state_buffer_write_double (buffer, arm->pivot_x);
		lrg_state_buffer_write_double (buffer, arm->pivot_y);
		lrg_state_buffer_write_double (buffer, arm->inner);
		lrg_state_buffer_write_double (buffer, arm->outer);
		lrg_state_buffer_write_double (buffer, arm->park);
		lrg_state_buffer_write_double (buffer, arm->sweep);
	}
	lrg_state_buffer_write_double (buffer, self->crank);
	lrg_state_buffer_write_double (buffer, self->waits);
	lrg_state_buffer_write_double (buffer, self->wear);
	lrg_state_buffer_write_uint32 (buffer, self->wipes);
	lrg_state_buffer_write_boolean (buffer, self->lies);
}

static gboolean
lrg_wiper_load_state (LrgSimStateful  *stateful,
                      LrgStateBuffer  *buffer,
                      GError         **error)
{
	LrgWiper      *self = LRG_WIPER (stateful);
	const guint32  version = lrg_state_buffer_read_uint32 (buffer);
	LrgWiperSpec   spec;
	gdouble        crank, waits, wear;
	guint          wipes, i;
	gboolean       lies;

	memset (&spec, 0, sizeof spec);
	spec.n_arms = lrg_state_buffer_read_uint32 (buffer);
	spec.rate = lrg_state_buffer_read_double (buffer);
	spec.pause = lrg_state_buffer_read_double (buffer);
	for (i = 0; i < MIN (spec.n_arms, LRG_WIPER_ARMS); i++)
	{
		LrgWiperArm *arm = &spec.arms[i];

		arm->pivot_x = lrg_state_buffer_read_double (buffer);
		arm->pivot_y = lrg_state_buffer_read_double (buffer);
		arm->inner = lrg_state_buffer_read_double (buffer);
		arm->outer = lrg_state_buffer_read_double (buffer);
		arm->park = lrg_state_buffer_read_double (buffer);
		arm->sweep = lrg_state_buffer_read_double (buffer);
	}
	crank = lrg_state_buffer_read_double (buffer);
	waits = lrg_state_buffer_read_double (buffer);
	wear = lrg_state_buffer_read_double (buffer);
	wipes = lrg_state_buffer_read_uint32 (buffer);
	lies = lrg_state_buffer_read_boolean (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || find_wrong (&spec) != NULL || !(crank >= 0.0 && crank < ROUND) || !(waits >= 0.0 && waits <= 3600.0) || !(wear >= 0.0 && wear <= 1.0))
	{
		g_set_error (error, LRG_GLASS_ERROR, LRG_GLASS_ERROR_STATE, "The state of wipers is damaged, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	self->spec = spec;
	self->crank = crank;
	self->waits = waits;
	self->wear = wear;
	self->wipes = wipes;
	self->lies = lies;
	return TRUE;
}

static void
lrg_wiper_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_wiper_get_state_id;
	iface->save_state = lrg_wiper_save_state;
	iface->load_state = lrg_wiper_load_state;
}
