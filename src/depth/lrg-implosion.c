/* lrg-implosion.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgImplosion.  Lengths over the first radius, pressures over that of the
 * water, times over R sqrt (rho / p).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-implosion.h"

#define GAMMA      1.4
#define MOST_STEPS 400000u
#define LONGEST    20.0           /* s */

G_DEFINE_BOXED_TYPE (LrgImplosion, lrg_implosion, lrg_implosion_copy, lrg_implosion_free)

LrgImplosion *
lrg_implosion_copy (const LrgImplosion *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_implosion_free (LrgImplosion *self)
{
	g_free (self);
}

void
lrg_implosion_init (LrgImplosion *self,
                    gdouble       volume,
                    gdouble       pressure,
                    gdouble       gas)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->radius = volume > 0.0 ? cbrt (0.75 * volume / G_PI) : 0.0;
	self->pressure = pressure;
	self->gas = gas;
	self->density = 1025.0;
	self->sound_speed = 1500.0;
	self->coherence = 0.64;
	self->distance = 1.0;
}

/* How fast the wall gets faster.  @mach: one over the speed of sound. */
static gdouble
wall (gdouble r,
      gdouble v,
      gdouble gas,
      gdouble mach)
{
	const gdouble inside = gas * pow (r, -3.0 * GAMMA);
	const gdouble m = MAX (v * mach, -0.9);        /* the equation ends at the speed of sound */
	const gdouble push = (1.0 + m) * (inside - 1.0) - 3.0 * GAMMA * inside * m;

	return (push - 1.5 * v * v * (1.0 - m / 3.0)) / (r * (1.0 - m));
}

gfloat *
lrg_implosion_synthesize (LrgImplosion *self,
                          guint         rate,
                          guint        *out_n_samples)
{
	GArray       *out;
	gdouble       gas;
	gdouble       unit;
	gdouble       mach;
	gdouble       loud;
	gdouble       sample;
	gdouble       r = 1.0;
	gdouble       v = 0.0;
	gdouble       t = 0.0;
	gdouble       flow = 0.0;           /* r^2 v */
	gdouble       next;
	gdouble       last_flow = 0.0;      /* at the last sample */
	gdouble       suction = 0.0;        /* the sum of p^2 over time, before the peak */
	gdouble       pulse = 0.0;          /* and of the peak */
	gdouble       before = 0.0;
	gdouble       end = G_MAXDOUBLE;
	gboolean      back = FALSE;
	guint         i;

	g_return_val_if_fail (self != NULL && out_n_samples != NULL, NULL);
	g_return_val_if_fail (rate > 0, NULL);
	*out_n_samples = 0;
	self->collapse_time = self->smallest = self->peak = self->trough = self->energy = self->radiated = 0.0;
	if (!(self->radius > 1e-6 && self->radius < 1e4 && self->pressure > 0.0 && self->pressure < 1e12 && self->gas >= 0.0
	      && self->density > 0.0 && self->density < 1e6 && self->sound_speed > 0.0 && self->sound_speed < 1e6)
	    || !(self->coherence >= 0.0 && self->coherence <= 1.0) || !(self->distance > 0.0 && self->distance < 1e9))
		return NULL;
	gas = self->gas / self->pressure;
	/* it has to be emptier than the water around it by something */
	if (gas > 0.95)
		return NULL;
	gas = MAX (gas, 1e-5);
	unit = self->radius * sqrt (self->density / self->pressure);
	mach = sqrt (self->pressure / self->density) / self->sound_speed;
	loud = self->pressure * self->radius;             /* pascal at 1 m for 1 */
	sample = 1.0 / (rate * unit);
	next = sample;
	self->energy = 4.0 / 3.0 * G_PI * pow (self->radius, 3.0) * self->pressure;
	out = g_array_new (FALSE, TRUE, sizeof (gfloat));

	for (i = 0; i < MOST_STEPS; i++)
	{
		/* a step in which neither the size nor the speed changes much */
		const gdouble a1 = wall (r, v, gas, mach);
		gdouble       dt = 0.01 / (fabs (v) / r + sqrt (fabs (a1) / r) + 0.5);
		gdouble       r2;
		gdouble       v2;
		gdouble       a2;
		gdouble       r3;
		gdouble       v3;
		gdouble       a3;
		gdouble       r4;
		gdouble       v4;
		gdouble       a4;
		gdouble       p;

		dt = MIN (dt, next - t);
		dt = MAX (dt, 1e-12);
		r2 = r + 0.5 * dt * v;
		v2 = v + 0.5 * dt * a1;
		a2 = wall (r2, v2, gas, mach);
		r3 = r + 0.5 * dt * v2;
		v3 = v + 0.5 * dt * a2;
		a3 = wall (r3, v3, gas, mach);
		r4 = r + dt * v3;
		v4 = v + dt * a3;
		a4 = wall (r4, v4, gas, mach);
		r += dt / 6.0 * (v + 2.0 * v2 + 2.0 * v3 + v4);
		v += dt / 6.0 * (a1 + 2.0 * a2 + 2.0 * a3 + a4);
		t += dt;
		if (!(r > 0.0) || !isfinite (v))
			break;
		p = r * r * wall (r, v, gas, mach) + 2.0 * r * v * v;
		if (!back)
			self->trough = MIN (self->trough, p);
		self->peak = MAX (self->peak, p);
		if (p > 0.0 && t > 0.6)
			pulse += 0.5 * (p * p + before * before) * dt;
		else
			suction += 0.5 * (p * p + before * before) * dt;
		before = p;
		flow = r * r * v;
		if (!back && v > 0.0 && t > 0.1)
		{
			back = TRUE;
			self->collapse_time = t * unit;
			self->smallest = r * self->radius;
			end = 2.0 * t;
		}
		if (t >= next - 1e-12)
		{
			/* the mean of the pressure is what the flow changed by.  After the
			 * first swing the bubble is a cloud and falls silent */
			const gdouble fade = !back ? 1.0 : 0.5 + 0.5 * cos (G_PI * CLAMP ((t - 0.5 * end) / (0.5 * end), 0.0, 1.0));
			const gfloat  value = (gfloat) (loud * fade * (flow - last_flow) / sample);

			g_array_append_val (out, value);
			last_flow = flow;
			next += sample;
			if (t >= end || t * unit > LONGEST)
				break;
		}
	}
	/* The peak runs faster than what is before it and becomes a front that turns
	 * into heat: Rogers, J. Acoust. Soc. Am. 62 (1977), for a pulse that falls
	 * off as exp (-t / length).  3.5 is the parameter of nonlinearity of water. */
	{
		const gdouble first = self->coherence * self->peak * self->pressure;        /* Pa at the first radius */
		const gdouble length = self->peak > 0.0 ? 2.0 * pulse / (self->peak * self->peak) * unit : 0.0;
		const gdouble way = self->density * pow (self->sound_speed, 3.0) * length / MAX (3.5 * first, 1e-30);
		const gdouble gone = way > 0.0 ? self->radius / way * log (MAX (self->distance / self->radius, 1.0)) : 0.0;
		const gdouble longer = sqrt (1.0 + 2.0 * gone);
		const gdouble lower = gone > 1e-9 ? (longer - 1.0) / gone : 1.0;
		const gdouble keep = exp (-1.0 / MAX (length * (longer - 1.0) * rate, 1e-3));
		const gdouble scale = 4.0 * G_PI * loud * loud * unit / (self->density * self->sound_speed);
		gdouble       held = 0.0;
		guint         start = (guint) MIN (0.8 * self->collapse_time * rate, (gdouble) out->len);

		for (i = start; i < out->len; i++)
		{
			gfloat *x = &g_array_index (out, gfloat, i);

			if (*x > 0.0f || held > 0.0)
			{
				const gdouble in = *x > 0.0f ? *x * self->coherence : 0.0;

				held = keep * held + (1.0 - keep) * in;
				*x = (gfloat) (held + MIN (*x, 0.0f));
				if (held < 1e-6 * loud)
					held = 0.0;
			}
		}
		self->peak *= loud * self->coherence * lower;
		self->trough *= loud;
		self->radiated = MIN (scale * (suction + pulse * self->coherence * self->coherence * lower * lower * longer), self->energy);
	}
	*out_n_samples = out->len;
	return (gfloat *) (void *) g_array_free (out, out->len == 0);
}
