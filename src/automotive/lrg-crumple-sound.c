/* lrg-crumple-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Sheet does not give evenly.  It holds, and then a fold snaps in: many short blows, more
 * and harder ones the more power goes into it.  Each blow makes the panels ring, dully, as
 * they are held all around, and the whole body gives a thump.
 *
 * How much of the work becomes sound is a guess: three parts in 100000, which makes 120 to
 * 125 dB at 1 m of a car that is stopped by a wall at 56 km/h.
 *
 * Hardened glass bursts within a few ms into crumbs of a gram.  What is heard is a crack and
 * then the crumbs, each a small bell of 4 to 12 kHz, as they fall.
 */

#include "config.h"

#include <string.h>

#include "lrg-crumple-sound.h"
#include "lrg-vehicle-sound-private.h"

#define PART     3e-5f          /* of the watts that become sound: a guess */
#define SPREAD   32.9f          /* Pa2 at 1 m by watt: rho c / (4 pi) */
#define QUIETEST 1e-4f          /* Pa */
#define RISES    0.002f         /* s */
#define FALLS    0.050f
#define PANELS   9
#define BELLS    6
#define FEWEST   45.0f          /* blows a second */
#define MOST     260.0f
#define USUAL    142.0f         /* that the loudness below was measured with, at 0.1 MW */
#define LEVEL    0.316f         /* of blows and panels together, so that they are as loud as they should be */
#define CRACK    4.0f           /* Pa at 1 m of a pane of 1 m2: 106 dB */
#define CRUMBS   0.55f          /* s until a third of them is still to fall */

struct _LrgCrumpleSound
{
	GObject   parent_instance;

	guint     rate;
	guint32   seed;

	/* set by the game, read by the audio thread */
	gint      watts;
	gint      area;
	gint      panes;
	gint      restart;

	/* the audio thread's */
	gint      did;
	guint32   random;
	gfloat    loud;                 /* Pa now */
	gfloat    blow;                 /* what is left of the last one */
	gfloat    dull;
	SoundRing panels[PANELS];
	SoundRing thump;
	SoundRing bells[BELLS];
	guint     next;                 /* bell */
	gfloat    glass;                /* Pa */
	gfloat    since;                /* s since it burst */
	gfloat    high;
};

static void lrg_crumple_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCrumpleSound, lrg_crumple_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_crumple_sound_source_init))

static gfloat
get_share (LrgCrumpleSound *self)
{
	return 0.5f * (sound_random (&self->random) + 1.0f);
}

static void
restart (LrgCrumpleSound *self)
{
	/* Hz of large panels and of small stiff ones; no two crashes ring alike */
	static const gfloat hertz[PANELS] = { 95.0f, 148.0f, 231.0f, 340.0f, 523.0f, 810.0f, 1240.0f, 1970.0f, 3100.0f };
	guint               i;

	self->random = self->seed * 2654435761u | 1u;
	memset (self->panels, 0, sizeof self->panels);
	memset (self->bells, 0, sizeof self->bells);
	memset (&self->thump, 0, sizeof self->thump);
	for (i = 0; i < PANELS; i++)
		sound_ring_tune (&self->panels[i], hertz[i] * (0.85f + 0.3f * get_share (self)), 0.030f * powf (hertz[i] / 300.0f, -0.5f), (gfloat) self->rate);
	sound_ring_tune (&self->thump, 48.0f, 0.06f, (gfloat) self->rate);
	self->loud = self->blow = self->dull = self->glass = self->high = 0.0f;
	self->since = 1e3f;
	self->next = 0;
	self->did = g_atomic_int_get (&self->panes);
}

static gboolean
lrg_crumple_sound_render (LrgAudioSource *source,
                          gfloat         *out,
                          guint           frames,
                          guint           channels,
                          guint           sample_rate)
{
	LrgCrumpleSound *self = LRG_CRUMPLE_SOUND (source);
	const gfloat     step = 1.0f / (gfloat) self->rate;
	const gfloat     up = 1.0f - expf (-step / RISES), down = 1.0f - expf (-step / FALLS);
	const gfloat     fades = expf (-step / 0.004f);
	const gfloat     dull = 1.0f - expf (-SOUND_TAU * 1800.0f * step);
	const gfloat     high = 1.0f - expf (-SOUND_TAU * 4000.0f * step);
	gfloat           goal, chance, each;
	gint             panes;
	guint            i, k, c;

	(void) sample_rate;
	if (g_atomic_int_compare_and_exchange (&self->restart, 1, 0))
		restart (self);
	goal = sqrtf (sound_get (&self->watts) * PART * SPREAD);
	panes = g_atomic_int_get (&self->panes);
	if (panes != self->did)
	{
		self->did = panes;
		self->glass = CRACK * sqrtf (sound_get (&self->area));
		self->since = 0.0f;
	}
	if (goal <= 0.0f && self->loud < QUIETEST && self->since > 4.0f)
	{
		self->loud = 0.0f;
		return TRUE;
	}
	/* a car that is crushed takes megawatts, one that is pressed slowly a few hundred */
	chance = CLAMP (FEWEST * powf (MAX (sound_get (&self->watts), 1.0f) / 1000.0f, 0.25f), FEWEST, MOST) * step;
	/* more blows, each with less of it */
	each = sqrtf (USUAL * step / chance);
	for (i = 0; i < frames; i++)
	{
		const gfloat noise = sound_random (&self->random);
		gfloat       hit = 0.0f, is;

		self->loud += (goal - self->loud) * (goal > self->loud ? up : down);
		if (self->loud > QUIETEST && get_share (self) < chance)
		{
			/* most of them are small */
			const gfloat size = get_share (self);

			hit = each * self->loud * (0.4f + 3.2f * size * size * size);
			self->blow = MAX (self->blow, hit);
			if (noise < 0.0f)
				hit = -hit;
		}
		self->dull += (noise - self->dull) * dull;
		/* metal that tears and rubs, between the blows and in them */
		is = 1.1f * self->loud * self->dull + 1.3f * self->blow * self->dull;
		self->blow *= fades;
		for (k = 0; k < PANELS; k++)
			is += sound_ring_step (&self->panels[k], hit * (0.75f - 0.05f * (gfloat) k));
		is += sound_ring_step (&self->thump, hit * 0.9f);
		is *= LEVEL;
		if (self->since < 4.0f)
		{
			const gfloat falls = expf (-self->since / CRUMBS);

			/* the crack, and the hiss of all that flies */
			self->high += (noise - self->high) * high;
			is += self->glass * (noise - self->high) * (2.2f * expf (-self->since / 0.006f) + 0.25f * expf (-self->since / 0.09f));
			/* crumbs that land; they need a moment to fall */
			if (get_share (self) < 420.0f * falls * MIN (self->since / 0.08f, 1.0f) * step)
			{
				SoundRing *bell = &self->bells[self->next];

				self->next = (self->next + 1) % BELLS;
				sound_ring_tune (bell, 4000.0f + 8000.0f * get_share (self), 0.002f + 0.006f * get_share (self), (gfloat) self->rate);
				/* struck anew, its last ring is over */
				bell->y1 = bell->y2 = 0.0f;
				is += sound_ring_step (bell, self->glass * 0.35f * get_share (self));
			}
			for (k = 0; k < BELLS; k++)
				is += sound_ring_step (&self->bells[k], 0.0f);
			self->since += step;
		}
		for (c = 0; c < channels; c++)
			out[i * channels + c] += is;
	}
	return TRUE;
}

/* The audio thread sees to it with its next block. */
static void
lrg_crumple_sound_reset (LrgAudioSource *source)
{
	g_atomic_int_set (&LRG_CRUMPLE_SOUND (source)->restart, 1);
}

static void
lrg_crumple_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_crumple_sound_render;
	iface->reset = lrg_crumple_sound_reset;
}

static void
lrg_crumple_sound_class_init (LrgCrumpleSoundClass *klass)
{
	(void) klass;
}

static void
lrg_crumple_sound_init (LrgCrumpleSound *self)
{
	self->rate = 48000;
	self->seed = 1;
	sound_put (&self->watts, 0.0f, 0.0f, 1e9f, 0.0f);
	sound_put (&self->area, 1.0f, 0.01f, 100.0f, 1.0f);
	restart (self);
}

LrgCrumpleSound *
lrg_crumple_sound_new (guint   rate,
                       guint32 seed)
{
	LrgCrumpleSound *self = g_object_new (LRG_TYPE_CRUMPLE_SOUND, NULL);

	self->rate = CLAMP (rate, 8000u, 192000u);
	self->seed = seed;
	restart (self);
	return self;
}

void
lrg_crumple_sound_set (LrgCrumpleSound *self,
                       gfloat           watts)
{
	g_return_if_fail (LRG_IS_CRUMPLE_SOUND (self));

	sound_put (&self->watts, watts, 0.0f, 1e9f, 0.0f);
}

void
lrg_crumple_sound_shatter (LrgCrumpleSound *self,
                           gfloat           area)
{
	g_return_if_fail (LRG_IS_CRUMPLE_SOUND (self));

	sound_put (&self->area, area, 0.01f, 100.0f, 1.0f);
	g_atomic_int_inc (&self->panes);
}
