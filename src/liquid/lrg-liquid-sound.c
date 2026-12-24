/* lrg-liquid-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidSound: a bubble below the surface moves the surface by its own
 * change of volume, so in the air it is a source of volume in front of a wall:
 * p = rho_air V'' / (2 pi r).  Inside the liquid it is rho V'' / (4 pi r).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-liquid-sound.h"
#include "lrg-liquid-private.h"

#define N_EVENTS    (1024)          /* a power of two */
#define N_VOICES    (512)
#define STRETCH     (256)           /* samples */
#define AIR_DENSITY (1.204)
#define AIR_SPEED   (343.2)
#define G_EARTH     (9.81)
#define LARGEST     (20.0f)         /* m: a radius beyond that is a mistake */
#define MOST_RATE   (3000.0)        /* bubbles a second that are made one by one */

typedef struct
{
	gfloat wait;       /* seconds */
	gfloat radius;     /* below 0: a blow, @amplitude in pascal, -radius long */
	gfloat amplitude;
	guint  many;       /* small ones, spread over @spread seconds */
	gfloat spread;
	gfloat most;       /* largest radius of those */
} Event;

typedef struct
{
	gdouble s;         /* the swing, as a turning pointer */
	gdouble c;
	gdouble turn_s;
	gdouble turn_c;
	gdouble rise;
	gfloat  strength;  /* V'' at the start, m3/s2 */
	guint   wait;      /* samples */
	guint   age;
} Voice;

struct _LrgLiquidSound
{
	GObject    parent_instance;

	LrgLiquid *liquid;
	gdouble    rate;

	/* one thread writes, one reads */
	Event      events[N_EVENTS];
	gint       written;
	gint       read;

	/* set by one, read by the other, each whole by itself */
	gint       pour_count;          /* bubbles a second */
	gint       pour_gain;           /* millionths */
	gint       pour_most;           /* micrometres */
	gint       vessel_tone;         /* tenths of a hertz */
	gint       below;               /* as a source it is heard in the liquid */

	/* of the thread that renders */
	Voice      voices[N_VOICES];
	guint      n_voices;
	guint32    random;
	gdouble    owed;
	gdouble    gain;
	gdouble    tone;
	gdouble    y1;
	gdouble    y2;
	gdouble    open;         /* how much of the vessel there is, 0 to 1 */
	gint       sounding;
};

static void lrg_liquid_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgLiquidSound, lrg_liquid_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_liquid_sound_source_init))

static gdouble
next_random (LrgLiquidSound *self)
{
	/* xorshift */
	self->random ^= self->random << 13;
	self->random ^= self->random >> 17;
	self->random ^= self->random << 5;
	return self->random / 4294967296.0;
}

/* A radius out of Deane and Stokes' spectrum (2002): the number falls with
 * r^-1.5 below a millimetre, with r^-3.33 above. */
static gdouble
next_radius (LrgLiquidSound *self,
             gdouble         most)
{
	const gdouble least = 3e-4;
	const gdouble knee = 1e-3;
	gdouble       low;
	gdouble       high;
	gdouble       u;

	most = MAX (most, 5e-4);
	low = 2.0 * (pow (least, -0.5) - pow (MIN (knee, most), -0.5));
	high = most > knee ? pow (knee, 10.0 / 3.0 - 1.5) * (pow (knee, -7.0 / 3.0) - pow (most, -7.0 / 3.0)) * 3.0 / 7.0 : 0.0;
	u = next_random (self) * (low + high);
	if (u < low)
		return pow (pow (least, -0.5) - 0.5 * u, -2.0);
	u -= low;
	return pow (pow (knee, -7.0 / 3.0) - u * 7.0 / 3.0 / pow (knee, 10.0 / 3.0 - 1.5), -3.0 / 7.0);
}

/* The mean volume of such bubbles. */
static gdouble
mean_volume (gdouble most)
{
	const gdouble least = 3e-4;
	const gdouble knee = 1e-3;
	gdouble       top;
	gdouble       n;
	gdouble       v;

	most = MAX (most, 5e-4);
	top = MIN (knee, most);
	n = 2.0 * (pow (least, -0.5) - pow (top, -0.5));
	v = (pow (top, 2.5) - pow (least, 2.5)) / 2.5;
	if (most > knee)
	{
		const gdouble k = pow (knee, 10.0 / 3.0 - 1.5);

		n += k * (pow (knee, -7.0 / 3.0) - pow (most, -7.0 / 3.0)) * 3.0 / 7.0;
		v += k * (pow (most, 2.0 / 3.0) - pow (knee, 2.0 / 3.0)) * 1.5;
	}
	return 4.0 / 3.0 * G_PI * v / n;
}

static void
lrg_liquid_sound_finalize (GObject *object)
{
	lrg_liquid_free (LRG_LIQUID_SOUND (object)->liquid);
	G_OBJECT_CLASS (lrg_liquid_sound_parent_class)->finalize (object);
}

static void
lrg_liquid_sound_class_init (LrgLiquidSoundClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_liquid_sound_finalize;
}

static void
lrg_liquid_sound_init (LrgLiquidSound *self)
{
}

LrgLiquidSound *
lrg_liquid_sound_new (const LrgLiquid *liquid,
                      guint            rate,
                      guint32          seed)
{
	LrgLiquidSound *self;

	g_return_val_if_fail (rate >= 1000, NULL);
	self = g_object_new (LRG_TYPE_LIQUID_SOUND, NULL);
	self->liquid = _lrg_liquid_copy_checked (liquid);
	self->rate = rate;
	self->random = seed * 2654435761u + 1u;
	if (self->random == 0)
		self->random = 1;
	return self;
}

static gboolean
push_event (LrgLiquidSound *self,
            const Event    *event)
{
	const gint written = g_atomic_int_get (&self->written);

	if ((guint) written - (guint) g_atomic_int_get (&self->read) >= N_EVENTS)
		return FALSE;
	self->events[written & (N_EVENTS - 1)] = *event;
	g_atomic_int_set (&self->written, (gint) ((guint) written + 1u));
	return TRUE;
}

/* seconds, an hour at most */
static gfloat
checked_delay (gfloat delay)
{
	return delay > 0.0f ? MIN (delay, 3600.0f) : 0.0f;
}

gboolean
lrg_liquid_sound_add_bubble (LrgLiquidSound *self,
                             gfloat          radius,
                             gfloat          amplitude,
                             gfloat          delay)
{
	Event event = { 0 };

	g_return_val_if_fail (LRG_IS_LIQUID_SOUND (self), FALSE);
	g_return_val_if_fail (radius > 0.0f, FALSE);
	/* one number that is none would be heard for ever */
	if (radius > LARGEST || !(fabsf (amplitude) <= 1.0f))
		return FALSE;
	event.wait = checked_delay (delay);
	event.radius = radius;
	event.amplitude = amplitude;
	return push_event (self, &event);
}

gboolean
lrg_liquid_sound_add_splash (LrgLiquidSound        *self,
                             const LrgLiquidSplash *splash,
                             gfloat                 delay)
{
	Event   blow = { 0 };
	Event   cavity = { 0 };
	Event   small = { 0 };
	gdouble r;
	gdouble v;
	gdouble froude;
	gdouble body;
	gdouble air;
	gdouble force;

	g_return_val_if_fail (LRG_IS_LIQUID_SOUND (self), FALSE);
	g_return_val_if_fail (splash != NULL, FALSE);
	if (!isfinite (splash->radius) || !isfinite (splash->mass) || !isfinite (splash->velocity[1]) ||
	    !(splash->density >= 0.0f && splash->density < 1e5f))
		return FALSE;
	r = CLAMP (splash->radius, 1e-4f, LARGEST);
	v = MIN (fabs (splash->velocity[1]), 1000.0);
	froude = v * v / (G_EARTH * r);
	body = 4.0 / 3.0 * G_PI * r * r * r;

	/* The body stops and the air around it feels that: a dipole of one and a
	 * half times the air it displaces, times its acceleration, by the time of
	 * the blow (von Karman's peak, a third of a radius deep). */
	force = 1.27 * 0.5 * splash->density * G_PI * r * r * v * v;
	blow.wait = checked_delay (delay);
	blow.radius = (gfloat) -(0.3 * r / MAX (v, 0.1));
	blow.amplitude = (gfloat) (1.5 * AIR_DENSITY * body * force / MAX (splash->mass, 1e-4f) / -blow.radius /
	                           (4.0 * G_PI * AIR_SPEED));

	/* Slow bodies close no cavity. */
	cavity.wait = blow.wait + (gfloat) (2.285 * sqrt (r / G_EARTH));
	cavity.radius = (gfloat) (0.45 * r);
	cavity.amplitude = (gfloat) (0.02 * CLAMP ((froude - 1.0) / 10.0, 0.0, 1.0));

	/* a fiftieth of the body's volume as small bubbles, less when slow */
	air = 0.02 * body * CLAMP (froude / 20.0, 0.0, 1.0);
	small.wait = blow.wait;
	small.spread = (gfloat) (3.0 * 2.285 * sqrt (r / G_EARTH));
	small.most = (gfloat) MIN (0.25 * r, 6e-3);
	small.many = (guint) MIN (air / mean_volume (small.most), 4000.0);
	small.amplitude = 0.02f;
	if (!push_event (self, &blow))
		return FALSE;
	if (cavity.amplitude > 0.0f && !push_event (self, &cavity))
		return FALSE;
	return small.many == 0 || push_event (self, &small);
}

/* The mean square of the pressure at 1 m that @count such bubbles a second make
 * together, by chance as they come. */
static gdouble
mean_square (LrgLiquidSound *self,
             gdouble         count,
             gdouble         most)
{
	const guint   n = 64;
	const gdouble least = 3e-4;
	const gdouble knee = 1e-3;
	gdouble       number = 0.0;
	gdouble       energy = 0.0;
	guint         i;

	most = MAX (most, 5e-4);
	for (i = 0; i < n; i++)
	{
		const gdouble r = least * pow (most / least, (i + 0.5) / n);
		const gdouble w = pow (r / knee, r < knee ? -1.5 : -10.0 / 3.0) * r;
		const gdouble f = lrg_liquid_bubble_frequency (self->liquid, (gfloat) r, 0.0f);
		const gdouble p = AIR_DENSITY / (2.0 * G_PI) * 4.0 * G_PI * r * r * r * 0.02 * 4.0 * G_PI * G_PI * f * f;

		number += w;
		energy += w * 1.083 * p * p / (4.0 * lrg_liquid_bubble_damping (self->liquid, (gfloat) r));
	}
	return count * energy / number;
}

/* What falling water was measured to send out: weirs with 0.1 to 1 m2/s for each
 * metre of their width and a drop of some 1 m have 74 to 78 dB of sound power a
 * metre (Hathway, Kang and Johnson, Renewable Energy 71, 2014), whatever the
 * flow; the drop counts most, here with its square.  A plume of bubbles is
 * some 10 cm wider than what falls in.  Bubbles that do not hide each other
 * would make 35 dB more. */
static gdouble
measured_square (gdouble width,
                 gdouble drop)
{
	const gdouble watts = 1e-12 * pow (10.0, 7.6) * (width + 0.1) * drop * drop;

	return AIR_DENSITY * AIR_SPEED * watts / (4.0 * G_PI);
}

void
lrg_liquid_sound_set_pour (LrgLiquidSound *self,
                           gfloat          rate,
                           gfloat          speed,
                           gfloat          diameter,
                           gfloat          length)
{
	gdouble share;
	gdouble count;
	gdouble most;
	gdouble gain = 1.0;

	g_return_if_fail (LRG_IS_LIQUID_SOUND (self));
	if (!(rate > 0.0f) || !(speed > 0.0f) || !(diameter > 0.0f))
	{
		g_atomic_int_set (&self->pour_count, 0);
		return;
	}
	/* the largest falls there are: Inga, 40000 m3/s; Angel, 979 m */
	rate = MIN (rate, 1e5f);
	speed = MIN (speed, 200.0f);
	diameter = CLAMP (diameter, 1e-4f, 100.0f);
	length = length > 0.0f ? MIN (length, 1000.0f) : 0.0f;
	share = 0.04 * pow (speed * speed / (G_EARTH * diameter), 0.28) * pow (MAX (length, diameter) / diameter, 0.4);
	most = MIN (0.5 * diameter, 5e-3);
	count = rate * MIN (share, 3.0) / mean_volume (most);
	/* below 0.8 m/s nothing is dragged under */
	count *= CLAMP ((speed - 0.8) / 0.4, 0.0, 1.0);
	if (count > MOST_RATE)
	{
		/* so many sound like fewer that are louder */
		gain = sqrt (count / MOST_RATE);
		count = MOST_RATE;
	}
	{
		const gdouble across = sqrt (MAX (speed * speed - 2.0 * G_EARTH * length, 0.09));
		const gdouble width = MAX (rate / (diameter * across), (gdouble) diameter);
		const gdouble drop = speed * speed / (2.0 * G_EARTH);

		gain *= sqrt (MIN (1.0, measured_square (width, drop) / MAX (mean_square (self, count * gain * gain, most), 1e-30)));
	}
	g_atomic_int_set (&self->pour_gain, (gint) MIN (gain * 1e6, 2e9));
	g_atomic_int_set (&self->pour_most, (gint) (most * 1e6));
	g_atomic_int_set (&self->pour_count, (gint) count);
}

gfloat
lrg_liquid_sound_listen_to_flow (LrgLiquidSound *self,
                                 LrgLiquidFlow  *flow,
                                 const gfloat   *point,
                                 gfloat          radius,
                                 gfloat         *out_position)
{
	GArray *falls;
	gdouble rate = 0.0;
	gdouble power = 0.0;
	gdouble speed = 0.0;
	gdouble height = 0.0;
	gdouble thick = 0.0;
	gdouble middle[3] = { 0.0, 0.0, 0.0 };
	guint   i;
	guint   k;

	g_return_val_if_fail (LRG_IS_LIQUID_SOUND (self), 0.0f);
	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (flow), 0.0f);
	g_return_val_if_fail (point != NULL, 0.0f);
	falls = lrg_liquid_flow_get_falls (flow);
	for (i = 0; i < falls->len; i++)
	{
		const LrgLiquidFall *f = &g_array_index (falls, LrgLiquidFall, i);
		gdouble              d = 0.0;
		gdouble              u = hypot (f->velocity[0], f->velocity[2]);

		for (k = 0; k < 3; k++)
			d += (f->position[k] - point[k]) * (f->position[k] - point[k]);
		if (d > radius * radius)
			continue;
		rate += f->rate;
		speed += f->rate * sqrt (u * u + 2.0 * G_EARTH * f->height);
		height += f->rate * f->height;
		thick += f->rate * f->rate / MAX (f->width * u, 1e-4);
		power += f->rate * f->height;
		for (k = 0; k < 3; k++)
			middle[k] += f->rate * f->height * (f->position[k] - (k == 1 ? f->height : 0.0f));
	}
	if (out_position != NULL)
		for (k = 0; k < 3; k++)
			out_position[k] = power > 0.0 ? (gfloat) (middle[k] / power) : point[k];
	if (rate > 0.0)
		lrg_liquid_sound_set_pour (self, (gfloat) rate, (gfloat) (speed / rate), (gfloat) MAX (thick / rate, 2e-3),
		                           (gfloat) (height / rate));
	else
		lrg_liquid_sound_set_pour (self, 0.0f, 0.0f, 0.0f, 0.0f);
	return (gfloat) rate;
}

void
lrg_liquid_sound_set_vessel (LrgLiquidSound *self,
                             gfloat          radius,
                             gfloat          air)
{
	g_return_if_fail (LRG_IS_LIQUID_SOUND (self));
	/* a tone that can be heard, whatever the numbers: 4 Hz to 17 kHz */
	g_atomic_int_set (&self->vessel_tone,
	                  radius > 0.0f ? (gint) (10.0 * AIR_SPEED / (4.0 * CLAMP ((air > 0.0f ? air : 0.0f) + 0.6 * radius, 0.005, 20.0))) : 0);
}

void
lrg_liquid_sound_set_below (LrgLiquidSound *self,
                            gboolean        below)
{
	g_return_if_fail (LRG_IS_LIQUID_SOUND (self));
	g_atomic_int_set (&self->below, below ? 1 : 0);
}

static void
start_voice (LrgLiquidSound *self,
             gdouble         radius,
             gdouble         amplitude,
             gdouble         wait)
{
	const gdouble f = lrg_liquid_bubble_frequency (self->liquid, (gfloat) radius, 0.0f);
	const gdouble w = 2.0 * G_PI * f / self->rate;
	const gdouble fall = exp (-lrg_liquid_bubble_damping (self->liquid, (gfloat) radius) / self->rate);
	Voice        *v;

	if (f > 0.45 * self->rate || self->n_voices >= N_VOICES)
		return;
	v = &self->voices[self->n_voices++];
	memset (v, 0, sizeof *v);
	/* volume 4/3 pi r3 (1 + 3 e sin wt) */
	v->strength = (gfloat) (4.0 * G_PI * radius * radius * radius * amplitude * 4.0 * G_PI * G_PI * f * f);
	v->c = 1.0;
	v->turn_c = fall * cos (w);
	v->turn_s = fall * sin (w);
	v->wait = (guint) MAX (wait * self->rate, 0.0);
	/* it closes within a fifth of a swing, not at once */
	v->rise = MIN (5.0 * f / self->rate, 1.0);
}

static void
take_events (LrgLiquidSound *self)
{
	while (g_atomic_int_get (&self->read) != g_atomic_int_get (&self->written))
	{
		const gint  r = g_atomic_int_get (&self->read);
		const Event e = self->events[r & (N_EVENTS - 1)];
		guint       i;

		g_atomic_int_set (&self->read, (gint) ((guint) r + 1u));
		if (e.many > 0)
		{
			/* no more voices than there are, louder instead */
			const guint   n = MIN (e.many, N_VOICES / 2);
			const gdouble gain = sqrt ((gdouble) e.many / n);

			for (i = 0; i < n; i++)
			{
				/* most of them early */
				gdouble t = next_random (self);

				start_voice (self, next_radius (self, e.most), e.amplitude * gain * (0.5 + next_random (self)),
				             e.wait + t * t * e.spread);
			}
		}
		else if (e.radius < 0.0f)
		{
			Voice *v;

			if (self->n_voices >= N_VOICES)
				continue;
			/* one swing, the length of the blow */
			v = &self->voices[self->n_voices++];
			memset (v, 0, sizeof *v);
			v->strength = (gfloat) (e.amplitude * 2.0 * G_PI / AIR_DENSITY);
			v->c = 1.0;
			v->turn_c = exp (-1.0 / (-e.radius * self->rate)) * cos (G_PI / (-e.radius * self->rate));
			v->turn_s = exp (-1.0 / (-e.radius * self->rate)) * sin (G_PI / (-e.radius * self->rate));
			v->wait = (guint) (e.wait * self->rate);
			v->rise = 1.0;
		}
		else
			start_voice (self, e.radius, e.amplitude, e.wait);
	}
}

static void
render_stretch (LrgLiquidSound *self,
                gboolean        below,
                gfloat         *out,
                guint           n)
{
	const gdouble to_pascal = below ? self->liquid->density / (4.0 * G_PI) : AIR_DENSITY / (2.0 * G_PI);
	gdouble       count;
	gdouble       gain;
	gdouble       tone;
	guint         i;
	guint         k;

	take_events (self);
	count = g_atomic_int_get (&self->pour_count);
	gain = g_atomic_int_get (&self->pour_gain) * 1e-6;
	tone = MIN (g_atomic_int_get (&self->vessel_tone) / 10.0, 0.45 * self->rate);
	memset (out, 0, n * sizeof *out);

	/* the bubbles of the pour in this stretch, at chance moments */
	self->owed += count * n / self->rate;
	while (self->owed >= 1.0)
	{
		self->owed -= 1.0;
		start_voice (self, next_radius (self, g_atomic_int_get (&self->pour_most) * 1e-6),
		             0.02 * gain * (0.5 + next_random (self)), next_random (self) * n / self->rate);
	}
	for (k = 0; k < self->n_voices;)
	{
		Voice *v = &self->voices[k];

		i = 0;
		if (v->wait > 0)
		{
			i = MIN (v->wait, n);
			v->wait -= i;
		}
		for (; i < n; i++)
		{
			const gdouble s = v->s * v->turn_c + v->c * v->turn_s;

			v->c = v->c * v->turn_c - v->s * v->turn_s;
			v->s = s;
			v->age++;
			out[i] += (gfloat) (to_pascal * v->strength * s * MIN (v->age * v->rise, 1.0));
		}
		if (v->wait == 0 && v->s * v->s + v->c * v->c < 1e-8)
			*v = self->voices[--self->n_voices];
		else
			k++;
	}
	/* a vessel that is taken away rings on for a moment, or it would click */
	if (!below && (tone > 0.0 || self->open > 0.0))
	{
		const gdouble want = tone > 0.0 ? 1.0 : 0.0;

		/* The air above rings.  A pipe with one open end gives 4 / pi of its Q
		 * more flow at the note than it takes; what an opening as wide as a
		 * glass sends out leaves it a Q of about 12. */
		if (self->open <= 0.0)
			self->tone = tone;
		if (tone <= 0.0)
			tone = self->tone;
		for (i = 0; i < n; i++)
		{
			gdouble r;
			gdouble y;

			self->tone += 0.0005 * (tone - self->tone);
			self->open += 0.001 * (want - self->open);
			r = exp (-G_PI * self->tone / 12.0 / self->rate);
			y = (1.0 - r * r) * sin (2.0 * G_PI * self->tone / self->rate) * out[i] + 2.0 * r * cos (2.0 * G_PI * self->tone / self->rate) * self->y1 -
			    r * r * self->y2;
			self->y2 = self->y1;
			self->y1 = y;
			out[i] += (gfloat) (self->open * 12.0 * 4.0 / G_PI * y);
		}
		if (want == 0.0 && self->open < 1e-4)
			self->open = self->y1 = self->y2 = 0.0;
	}
	g_atomic_int_set (&self->sounding, (gint) self->n_voices);
}

void
lrg_liquid_sound_render (LrgLiquidSound *self,
                         gboolean        below,
                         gfloat         *out,
                         guint           n)
{
	g_return_if_fail (LRG_IS_LIQUID_SOUND (self));
	g_return_if_fail (out != NULL || n == 0);
	/* A pour makes its bubbles for a stretch ahead, and there is room for so
	 * many only: a long block at once would leave most of them out. */
	while (n > 0)
	{
		const guint k = MIN (n, STRETCH);

		render_stretch (self, below, out, k);
		out += k;
		n -= k;
	}
}

guint
lrg_liquid_sound_get_n_bubbles (LrgLiquidSound *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_SOUND (self), 0);
	return (guint) g_atomic_int_get (&self->sounding);
}

/* As a source of an LrgAirSound: a sample of 1 is a pascal. */
static gboolean
lrg_liquid_sound_source_render (LrgAudioSource *source,
                                gfloat         *out,
                                guint           frames,
                                guint           channels,
                                guint           sample_rate)
{
	LrgLiquidSound *self = LRG_LIQUID_SOUND (source);
	gfloat          part[256];

	(void) sample_rate;
	while (frames > 0)
	{
		const guint n = MIN (frames, G_N_ELEMENTS (part));
		guint       i;
		guint       c;

		lrg_liquid_sound_render (self, g_atomic_int_get (&self->below), part, n);
		for (i = 0; i < n; i++)
			for (c = 0; c < channels; c++)
				out[i * channels + c] += part[i];
		out += n * channels;
		frames -= n;
	}
	return TRUE;
}

static void
lrg_liquid_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_liquid_sound_source_render;
}
