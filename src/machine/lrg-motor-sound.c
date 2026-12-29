/* lrg-motor-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How loud a motor is comes from measurements.  What of it is rush, whine and hum is a
 * guess: most is the fan's, a quarter the slots' of the rotor that pass by those around
 * it, and the hum is iron that is pulled twice in each period of the mains.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-motor-sound.h"

#define SLOTS    24.0f        /* of a rotor of this size */
#define BLOCK    64u
#define QUIETEST 1e-7f        /* Pa, far under what one hears */

typedef union
{
	gfloat f;
	gint   i;
} Bits;

struct _LrgMotorSound
{
	GObject  parent_instance;

	guint    rate;

	/* set by the game, read by the audio thread */
	gint     rush;            /* Pa */
	gint     whine;
	gint     hum;
	gint     turns;           /* a second */
	gint     hertz;

	/* the audio thread's */
	guint32  random;
	gfloat   now[3];          /* of rush, whine and hum */
	gfloat   speed;
	gfloat   low[2];
	gfloat   phase[2];        /* of whine and hum, in turns */
};

static void lrg_motor_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgMotorSound, lrg_motor_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_motor_sound_source_init))

static void
put (gint  *to,
     gfloat v)
{
	Bits b;

	b.f = isfinite (v) ? v : 0.0f;
	g_atomic_int_set (to, b.i);
}

static gfloat
get (gint *from)
{
	Bits b;

	b.i = g_atomic_int_get (from);
	return b.f;
}

gfloat
lrg_motor_sound_get_level (gfloat watts,
                           gfloat rpm)
{
	const gfloat kilowatts = watts / 1000.0f;

	if (!(watts > 0.0f) || !(fabsf (rpm) >= 1.0f) || !isfinite (watts) || !isfinite (rpm))
		return 0.0f;
	return MAX ((kilowatts < 40.0f ? 17.0f + 17.0f * log10f (kilowatts) : 28.0f + 10.0f * log10f (kilowatts)) + 15.0f * log10f (fabsf (rpm)), 0.0f);
}

static gfloat
to_pascal (gfloat level)
{
	return level > 0.0f ? 2e-5f * powf (10.0f, level / 20.0f) : 0.0f;
}

void
lrg_motor_sound_set (LrgMotorSound *self,
                     gfloat         watts,
                     gfloat         rpm,
                     gfloat         load,
                     gfloat         hertz)
{
	gfloat all;

	g_return_if_fail (LRG_IS_MOTOR_SOUND (self));

	rpm = isfinite (rpm) ? MIN (fabsf (rpm), 1e5f) : 0.0f;
	load = isfinite (load) ? MIN (fabsf (load), 5.0f) : 0.0f;
	all = to_pascal (MIN (lrg_motor_sound_get_level (watts, rpm), 140.0f));
	put (&self->rush, 0.85f * all);
	put (&self->whine, 0.5f * all * (0.2f + 0.8f * load));
	/* also in one that is held: as loud with its full current as a slow one is */
	put (&self->hum, hertz > 0.0f && isfinite (hertz) ? 0.3f * load * to_pascal (lrg_motor_sound_get_level (watts, 1000.0f)) : 0.0f);
	put (&self->turns, rpm / 60.0f);
	put (&self->hertz, isfinite (hertz) ? CLAMP (hertz, 0.0f, 1000.0f) : 0.0f);
}

static gfloat
next_random (LrgMotorSound *self)
{
	/* xorshift, -1 to 1 */
	self->random ^= self->random << 13;
	self->random ^= self->random >> 17;
	self->random ^= self->random << 5;
	return (gfloat) self->random * (2.0f / 4294967296.0f) - 1.0f;
}

/* Adds up to BLOCK samples to @out. */
static void
render_block (LrgMotorSound *self,
              gfloat        *out,
              guint          n)
{
	const gfloat step = 1.0f / (gfloat) self->rate;
	const gfloat near = 1.0f - expf (-(gfloat) n * step / 0.03f);
	const gfloat goal[3] = { get (&self->rush), get (&self->whine), get (&self->hum) };
	gfloat       from[3];
	gfloat       a;
	gfloat       b;
	gfloat       scale;
	gfloat       whine;
	gfloat       hum;
	guint        i;

	memcpy (from, self->now, sizeof from);
	for (i = 0; i < 3; i++)
		self->now[i] += (goal[i] - self->now[i]) * near;
	self->speed += (get (&self->turns) - self->speed) * near;
	if (MAX (MAX (from[0], from[1]), from[2]) < QUIETEST && MAX (MAX (self->now[0], self->now[1]), self->now[2]) < QUIETEST)
		return;
	/* noise from ten to eighty times the speed, brought to a mean square of 1 */
	a = 1.0f - expf (-2.0f * (gfloat) G_PI * CLAMP (80.0f * self->speed, 100.0f, 8000.0f) * step);
	b = 1.0f - expf (-2.0f * (gfloat) G_PI * CLAMP (10.0f * self->speed, 20.0f, 1000.0f) * step);
	scale = sqrtf (3.0f / (a / (2.0f - a) + b / (2.0f - b) - 2.0f * a * b / (a + b - a * b)));
	/* what is too high for the rate is not to come back as something low */
	whine = SLOTS * self->speed * step;
	whine = whine < 0.22f ? whine : 0.0f;
	hum = 2.0f * get (&self->hertz) * step;
	for (i = 0; i < n; i++)
	{
		const gfloat t = (gfloat) i / (gfloat) n;
		const gfloat x = next_random (self);

		self->low[0] += a * (x - self->low[0]);
		self->low[1] += b * (x - self->low[1]);
		out[i] += (from[0] + t * (self->now[0] - from[0])) * scale * (self->low[0] - self->low[1]);
		if (whine > 0.0f)
		{
			const gfloat p = 2.0f * (gfloat) G_PI * self->phase[0];

			out[i] += (from[1] + t * (self->now[1] - from[1])) * (1.3f * sinf (p) + 0.55f * sinf (2.0f * p));
			self->phase[0] += whine;
			self->phase[0] -= floorf (self->phase[0]);
		}
		if (hum > 0.0f)
		{
			const gfloat p = 2.0f * (gfloat) G_PI * self->phase[1];

			out[i] += (from[2] + t * (self->now[2] - from[2])) * (1.2f * sinf (p) + 0.6f * sinf (2.0f * p) + 0.4f * sinf (3.0f * p));
			self->phase[1] += hum;
			self->phase[1] -= floorf (self->phase[1]);
		}
	}
}

static gboolean
lrg_motor_sound_render (LrgAudioSource *source,
                        gfloat         *out,
                        guint           frames,
                        guint           channels,
                        guint           sample_rate)
{
	LrgMotorSound *self = LRG_MOTOR_SOUND (source);

	(void) sample_rate;
	while (frames > 0)
	{
		const guint n = MIN (frames, BLOCK);
		gfloat      part[BLOCK] = { 0.0f };
		guint       i;
		guint       c;

		render_block (self, part, n);
		for (i = 0; i < n; i++)
			for (c = 0; c < channels; c++)
				out[i * channels + c] += part[i];
		out += n * channels;
		frames -= n;
	}
	return TRUE;
}

static void
lrg_motor_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_motor_sound_render;
}

static void
lrg_motor_sound_class_init (LrgMotorSoundClass *klass)
{
	(void) klass;
}

static void
lrg_motor_sound_init (LrgMotorSound *self)
{
	self->random = 1;
}

LrgMotorSound *
lrg_motor_sound_new (guint   rate,
                     guint32 seed)
{
	LrgMotorSound *self = g_object_new (LRG_TYPE_MOTOR_SOUND, NULL);

	self->rate = CLAMP (rate, 8000u, 192000u);
	self->random = seed * 2654435761u | 1u;
	return self;
}
