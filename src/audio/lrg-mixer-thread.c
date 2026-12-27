/* lrg-mixer-thread.c - a mixer that renders beside the game
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How far ahead: it begins with FEWEST frames, and each time the device found too
 * few it keeps a block more, up to MOST.  Devices ask for a period at a time, from 3
 * to some 20 ms, and nothing tells how long theirs is.
 */

#include "config.h"

#include <string.h>

#include "lrg-mixer-thread-private.h"

#define BLOCK  ((guint) LRG_AUDIO_MIXER_BLOCK_FRAMES)
#define RING   (8192u)       /* frames, a power of two */
#define FEWEST (3u * BLOCK)  /* 16 ms at 48 kHz */
#define MOST   (4096u)

struct _LrgMixerThread
{
	LrgAudioMixer *mixer;
	GThread       *thread;
	guint          channels;
	guint          rate;
	gfloat        *ring;
	/* atomic; they count on for ever and wrap around */
	gint           written;
	gint           taken;
	gint           ahead;
	gint           missed;
	gint           ends;
};

static gpointer
run (gpointer data)
{
	LrgMixerThread *self = data;

	while (!g_atomic_int_get (&self->ends))
	{
		const guint written = (guint) g_atomic_int_get (&self->written);
		const guint ready = written - (guint) g_atomic_int_get (&self->taken);
		const guint ahead = (guint) g_atomic_int_get (&self->ahead);

		if (ready + BLOCK <= ahead)
		{
			/* the ring is whole blocks long, so one is never cut */
			_lrg_audio_mixer_render_ahead (self->mixer, self->ring + (gsize) (written % RING) * self->channels);
			g_atomic_int_set (&self->written, (gint) (written + BLOCK));
		}
		else
			/* half of the time until there is room for the next */
			g_usleep (MAX (500000ul * (ready + BLOCK - ahead) / self->rate, 200ul));
	}
	return NULL;
}

LrgMixerThread *
_lrg_mixer_thread_new (LrgAudioMixer *mixer)
{
	LrgMixerThread *self = g_new0 (LrgMixerThread, 1);

	G_STATIC_ASSERT (RING % LRG_AUDIO_MIXER_BLOCK_FRAMES == 0);
	self->mixer = g_object_ref (mixer);
	self->channels = lrg_audio_mixer_get_channels (mixer);
	self->rate = lrg_audio_mixer_get_sample_rate (mixer);
	self->ring = g_new0 (gfloat, (gsize) RING * self->channels);
	self->ahead = (gint) FEWEST;
	self->thread = g_thread_new ("lrg-mixer", run, self);
	return self;
}

void
_lrg_mixer_thread_free (LrgMixerThread *self)
{
	if (self == NULL)
		return;
	g_atomic_int_set (&self->ends, 1);
	g_thread_join (self->thread);
	_lrg_audio_mixer_sweep (self->mixer);
	g_object_unref (self->mixer);
	g_free (self->ring);
	g_free (self);
}

void
_lrg_mixer_thread_take (LrgMixerThread *self,
                        gfloat         *out,
                        guint           frames)
{
	const guint taken = (guint) g_atomic_int_get (&self->taken);
	const guint ready = (guint) g_atomic_int_get (&self->written) - taken;
	const guint now = MIN (ready, frames);
	const guint first = MIN (now, RING - taken % RING);

	memcpy (out, self->ring + (gsize) (taken % RING) * self->channels, (gsize) first * self->channels * sizeof (gfloat));
	memcpy (out + (gsize) first * self->channels, self->ring, (gsize) (now - first) * self->channels * sizeof (gfloat));
	if (now < frames)
	{
		memset (out + (gsize) now * self->channels, 0, (gsize) (frames - now) * self->channels * sizeof (gfloat));
		/* before the first block there is nothing that could be missed */
		if (taken != 0 || now != 0)
		{
			const gint ahead = g_atomic_int_get (&self->ahead);

			g_atomic_int_add (&self->missed, (gint) (frames - now));
			g_atomic_int_set (&self->ahead, MIN (ahead + (gint) BLOCK, (gint) MOST));
		}
	}
	g_atomic_int_set (&self->taken, (gint) (taken + now));
}

guint
_lrg_mixer_thread_get_ahead (LrgMixerThread *self)
{
	return (guint) g_atomic_int_get (&self->ahead);
}

guint
_lrg_mixer_thread_get_missed (LrgMixerThread *self)
{
	return (guint) g_atomic_int_get (&self->missed);
}
