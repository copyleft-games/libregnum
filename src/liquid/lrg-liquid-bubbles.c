/* lrg-liquid-bubbles.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidBubbles: one by one, each at its own final speed, which it has
 * within a few hundredths of a second.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-liquid-bubbles.h"
#include "lrg-liquid-private.h"

#define G_EARTH (9.81)

/* rise speeds, 32 an octave from a hundredth of a millimetre on */
#define N_SPEEDS (512)
#define LEAST    (1e-5)

typedef struct
{
	gfloat   p[3];
	gfloat   amount;     /* Pa m3, stays the same as it rises */
	gfloat   phase;
	gboolean vapour;
} Bubble;

struct _LrgLiquidBubbles
{
	GObject         parent_instance;

	LrgLiquid      *liquid;
	LrgLiquidField *field;
	LrgLiquidSound *sound;
	GArray         *bubbles;
	guint           max;
	GRand          *rand;
	gfloat          pressure;     /* of the last advance */
	GArray         *shown;
	gfloat          speeds[N_SPEEDS];

	gfloat          fire[3];
	gfloat          fire_radius;
	gdouble         mass;
	gdouble         temperature;
	gdouble         power;
	gdouble         owed;         /* m3 of vapour less than a bubble */
};

G_DEFINE_FINAL_TYPE (LrgLiquidBubbles, lrg_liquid_bubbles, G_TYPE_OBJECT)

static void
lrg_liquid_bubbles_finalize (GObject *object)
{
	LrgLiquidBubbles *self = LRG_LIQUID_BUBBLES (object);

	lrg_liquid_free (self->liquid);
	g_clear_object (&self->field);
	g_clear_object (&self->sound);
	g_array_unref (self->bubbles);
	g_array_unref (self->shown);
	g_clear_pointer (&self->rand, g_rand_free);
	G_OBJECT_CLASS (lrg_liquid_bubbles_parent_class)->finalize (object);
}

static void
lrg_liquid_bubbles_class_init (LrgLiquidBubblesClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_liquid_bubbles_finalize;
}

static void
lrg_liquid_bubbles_init (LrgLiquidBubbles *self)
{
	self->bubbles = g_array_new (FALSE, FALSE, sizeof (Bubble));
	self->shown = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->pressure = 101325.0f;
}

LrgLiquidBubbles *
lrg_liquid_bubbles_new (const LrgLiquid *liquid,
                        LrgLiquidField  *field,
                        guint            max_bubbles,
                        guint32          seed)
{
	LrgLiquidBubbles *self;
	guint             i;

	g_return_val_if_fail (LRG_IS_LIQUID_FIELD (field), NULL);
	self = g_object_new (LRG_TYPE_LIQUID_BUBBLES, NULL);
	self->liquid = _lrg_liquid_copy_checked (liquid);
	self->temperature = self->liquid->temperature;
	self->field = g_object_ref (field);
	self->max = max_bubbles;
	self->rand = g_rand_new_with_seed (seed);
	for (i = 0; i < N_SPEEDS; i++)
		self->speeds[i] = lrg_liquid_bubble_rise_speed (self->liquid, (gfloat) (LEAST * pow (2.0, i / 32.0)), (gfloat) G_EARTH);
	return self;
}

static gdouble
rise_speed (const LrgLiquidBubbles *self,
            gdouble                 diameter)
{
	const gdouble x = CLAMP (log2 (MAX (diameter, LEAST) / LEAST) * 32.0, 0.0, N_SPEEDS - 1.001);
	const guint   i = (guint) x;

	return self->speeds[i] + (x - i) * (self->speeds[i + 1] - self->speeds[i]);
}

/* The pressure at a point, FALSE outside the liquid. */
static gboolean
pressure_at (LrgLiquidBubbles *self,
             const gfloat     *p,
             gdouble          *pressure,
             LrgLiquidSample  *sample)
{
	if (!lrg_liquid_field_sample (self->field, p, sample) || p[1] >= sample->surface)
		return FALSE;
	*pressure = self->pressure + sample->density * G_EARTH * (sample->surface - p[1]);
	return TRUE;
}

static guint
add_bubbles (LrgLiquidBubbles *self,
             const gfloat     *point,
             gfloat            spread,
             gdouble           volume,
             gdouble           diameter,
             gboolean          vapour)
{
	const gdouble   one = MAX (G_PI / 6.0 * diameter * diameter * diameter, 1e-18);
	const guint     n = (guint) MIN (volume / one + 0.5, (gdouble) (self->max - MIN (self->bubbles->len, self->max)));
	LrgLiquidSample sample;
	gdouble         pressure;
	guint           i;

	if (n == 0 || !(spread >= 0.0f && spread < 1e6f) || !pressure_at (self, point, &pressure, &sample))
		return 0;
	for (i = 0; i < n; i++)
	{
		const gdouble r = spread * sqrt (g_rand_double (self->rand));
		const gdouble a = 2.0 * G_PI * g_rand_double (self->rand);
		Bubble        b;

		b.p[0] = point[0] + (gfloat) (r * cos (a));
		b.p[1] = point[1];
		b.p[2] = point[2] + (gfloat) (r * sin (a));
		/* all of the gas, whatever the number of bubbles; of vapour the volume
		 * is the one it has at the top */
		b.amount = (gfloat) (volume / n * (vapour ? (gdouble) self->pressure : pressure));
		b.phase = (gfloat) (2.0 * G_PI * g_rand_double (self->rand));
		b.vapour = vapour;
		g_array_append_val (self->bubbles, b);
	}
	return n;
}

guint
lrg_liquid_bubbles_add (LrgLiquidBubbles *self,
                        const gfloat     *point,
                        gfloat            spread,
                        gfloat            volume,
                        gfloat            diameter)
{
	g_return_val_if_fail (LRG_IS_LIQUID_BUBBLES (self), 0);
	g_return_val_if_fail (point != NULL, 0);
	g_return_val_if_fail (volume > 0.0f && diameter > 0.0f, 0);
	/* no more than a cube of 100 m */
	if (volume > 1e6f)
		return 0;
	diameter = MIN (diameter, 100.0f);
	return add_bubbles (self, point, spread, volume, diameter, FALSE);
}

void
lrg_liquid_bubbles_set_boiling (LrgLiquidBubbles *self,
                                const gfloat     *point,
                                gfloat            radius,
                                gfloat            mass,
                                gfloat            temperature,
                                gfloat            power)
{
	g_return_if_fail (LRG_IS_LIQUID_BUBBLES (self));
	g_return_if_fail (point != NULL);
	if (!liquid_is_finite3 (point) || !(fabsf (radius) < 1e6f) || !isfinite (mass) || !isfinite (power) ||
	    !(temperature > 0.0f && temperature < 1e5f))
		return;
	memcpy (self->fire, point, sizeof self->fire);
	self->fire_radius = MAX (radius, 0.0f);
	self->mass = MAX (mass, 0.0f);
	self->temperature = temperature;
	self->power = MAX (power, 0.0f);
}

void
_lrg_liquid_bubbles_move_fire (LrgLiquidBubbles *self,
                               const gfloat     *point)
{
	memcpy (self->fire, point, sizeof self->fire);
}

void
_lrg_liquid_bubbles_set_power (LrgLiquidBubbles *self,
                               gdouble           power)
{
	self->power = isfinite (power) ? MAX (power, 0.0) : 0.0;
}

gfloat
lrg_liquid_bubbles_get_temperature (LrgLiquidBubbles *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_BUBBLES (self), 0.0f);
	return (gfloat) self->temperature;
}

void
lrg_liquid_bubbles_set_sound (LrgLiquidBubbles *self,
                              LrgLiquidSound   *sound)
{
	g_return_if_fail (LRG_IS_LIQUID_BUBBLES (self));
	g_return_if_fail (sound == NULL || LRG_IS_LIQUID_SOUND (sound));
	g_set_object (&self->sound, sound);
}

void
lrg_liquid_bubbles_advance (LrgLiquidBubbles *self,
                            gfloat            dt,
                            gfloat            pressure,
                            gdouble          *out_gas,
                            gdouble          *out_steam)
{
	gdouble gas = 0.0;
	gdouble steam = 0.0;
	guint   i = 0;

	g_return_if_fail (LRG_IS_LIQUID_BUBBLES (self));
	g_return_if_fail (pressure > 0.0f);
	if (out_gas != NULL)
		*out_gas = 0.0;
	if (out_steam != NULL)
		*out_steam = 0.0;
	if (!isfinite (dt) || dt < 0.0f)
		return;
	/* from a good vacuum to the bottom of the sea */
	pressure = CLAMP (pressure, 1.0f, 2e8f);
	self->pressure = pressure;
	if (self->power > 0.0 && self->mass > 0.0 && dt > 0.0f)
	{
		gdouble made = _lrg_liquid_boil (self->liquid, self->mass, &self->temperature, self->power, pressure, dt);
		/* Fritz (1935): 0.0208 times the angle of contact in degrees, here
		 * 50, times the capillary length */
		gdouble d = 0.0208 * 50.0 * sqrt (0.81 * self->liquid->surface_tension / (self->liquid->density * G_EARTH));
		gdouble one = G_PI / 6.0 * d * d * d;

		self->mass -= made;
		self->owed += made / (self->liquid->vapour_density * pressure / 101325.0);
		if (self->owed > one)
		{
			/* More than can be shown rises as larger bubbles: no more a step
			 * than are gone again when their time, some two seconds, is over,
			 * or it would come in bursts. */
			LrgLiquidSample s;
			gdouble p;
			gdouble room = MAX (MIN ((gdouble) (self->max - MIN (self->bubbles->len, self->max)), self->max * MIN (dt, 0.1) / 2.0), 1.0);
			guint   n;

			if (self->owed / one > room)
				d *= cbrt (self->owed / one / room);
			n = add_bubbles (self, self->fire, self->fire_radius, self->owed, d, TRUE);
			if (n == 0 && (self->max == 0 || !pressure_at (self, self->fire, &p, &s)))
			{
				/* nobody to show it, or no liquid over the fire: it is out */
				steam += self->owed * self->liquid->vapour_density * pressure / 101325.0;
				n = 1;
			}
			if (n > 0)
				self->owed = 0.0;
		}
	}
	while (i < self->bubbles->len)
	{
		Bubble         *b = &g_array_index (self->bubbles, Bubble, i);
		LrgLiquidSample s;
		gdouble         p;
		gdouble         d;
		gdouble         u;

		if (!pressure_at (self, b->p, &p, &s))
		{
			const gdouble v = b->amount / pressure;

			if (b->vapour)
				steam += v * self->liquid->vapour_density * pressure / 101325.0;
			else
				gas += v;
			if (self->sound != NULL)
				lrg_liquid_sound_add_bubble (self->sound, (gfloat) (0.5 * cbrt (6.0 * v / G_PI)), 0.01f,
				                             (gfloat) (dt * g_rand_double (self->rand)));
			g_array_remove_index_fast (self->bubbles, i);
			continue;
		}
		d = cbrt (6.0 * b->amount / p / G_PI);
		u = rise_speed (self, d);
		/* those between 1.5 and 8 mm in thin liquid wind their way up */
		b->phase += (gfloat) (2.0 * G_PI * 6.0 * dt);
		if (d > 1.5e-3 && d < 8e-3 && self->liquid->viscosity < 0.01f)
		{
			b->p[0] += (gfloat) (0.35 * u * cos (b->phase) * dt);
			b->p[2] += (gfloat) (0.35 * u * sin (b->phase) * dt);
		}
		b->p[0] += s.velocity[0] * dt;
		b->p[1] += (gfloat) ((u + s.velocity[1]) * dt);
		b->p[2] += s.velocity[2] * dt;
		i++;
	}
	if (out_gas != NULL)
		*out_gas = gas;
	if (out_steam != NULL)
		*out_steam = steam;
}

const gfloat *
lrg_liquid_bubbles_get (LrgLiquidBubbles *self,
                        guint            *out_n)
{
	guint i;

	g_return_val_if_fail (LRG_IS_LIQUID_BUBBLES (self), NULL);
	g_return_val_if_fail (out_n != NULL, NULL);
	g_array_set_size (self->shown, 0);
	for (i = 0; i < self->bubbles->len; i++)
	{
		const Bubble   *b = &g_array_index (self->bubbles, Bubble, i);
		LrgLiquidSample s;
		gdouble         p = self->pressure;
		gfloat          d;

		(void) pressure_at (self, b->p, &p, &s);
		d = (gfloat) cbrt (6.0 * b->amount / p / G_PI);
		g_array_append_vals (self->shown, b->p, 3);
		g_array_append_val (self->shown, d);
	}
	*out_n = self->shown->len;
	return (const gfloat *) (gpointer) self->shown->data;
}
