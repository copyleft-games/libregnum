/* lrg-muffled-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-muffled-sound.h"
#include "lrg-vehicle-sound-private.h"

#define PIECE    256u        /* frames at a time */
#define CHANNELS 8u
#define MOMENT   0.04f       /* s: a cut of a film is heard at once, but does not click */

struct _LrgMuffledSound
{
	GObject         parent_instance;

	LrgAudioSource *behind;
	gint            loss;       /* dB, bits of a float */

	/* of the thread that renders */
	gfloat          wall;       /* how much of it comes through the wall: 0 to 1 */
	gfloat          low[CHANNELS];
	gfloat          pole;
};

static void lrg_muffled_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgMuffledSound, lrg_muffled_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_muffled_sound_source_init))

static gboolean
lrg_muffled_sound_render (LrgAudioSource *source,
                          gfloat         *out,
                          guint           frames,
                          guint           channels,
                          guint           sample_rate)
{
	LrgMuffledSound *self = LRG_MUFFLED_SOUND (source);
	const gfloat     loss = sound_get (&self->loss);
	const gfloat     goal = loss > 0.0f ? 1.0f : 0.0f;
	const gfloat     step = 1.0f / (MOMENT * (gfloat) MAX (sample_rate, 1u));
	gboolean         goes_on = TRUE;
	gfloat           piece[PIECE * CHANNELS];
	guint            done, i, c;

	if ((goal <= 0.0f && self->wall <= 0.0f) || channels == 0 || channels > CHANNELS)
		return lrg_audio_source_render (self->behind, out, frames, channels, sample_rate);
	/* while it fades out the wall stays what it was */
	if (loss > 0.0f)
		self->pole = 1.0f - expf (-SOUND_TAU * 500.0f * powf (10.0f, -loss / 20.0f) / (gfloat) MAX (sample_rate, 1u));
	for (done = 0; done < frames && goes_on; done += PIECE)
	{
		const guint n = MIN (PIECE, frames - done);

		memset (piece, 0, n * channels * sizeof (gfloat));
		goes_on = lrg_audio_source_render (self->behind, piece, n, channels, sample_rate);
		for (i = 0; i < n; i++)
		{
			self->wall = goal > self->wall ? MIN (self->wall + step, goal) : MAX (self->wall - step, goal);
			for (c = 0; c < channels; c++)
			{
				const gfloat is = piece[i * channels + c];

				self->low[c] += (is - self->low[c]) * self->pole;
				out[(done + i) * channels + c] += is + (self->low[c] - is) * self->wall;
			}
		}
	}
	return goes_on;
}

static void
lrg_muffled_sound_reset (LrgAudioSource *source)
{
	LrgMuffledSound *self = LRG_MUFFLED_SOUND (source);

	memset (self->low, 0, sizeof self->low);
	lrg_audio_source_reset (self->behind);
}

static void
lrg_muffled_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_muffled_sound_render;
	iface->reset = lrg_muffled_sound_reset;
}

static void
lrg_muffled_sound_finalize (GObject *object)
{
	g_object_unref (LRG_MUFFLED_SOUND (object)->behind);
	G_OBJECT_CLASS (lrg_muffled_sound_parent_class)->finalize (object);
}

static void
lrg_muffled_sound_class_init (LrgMuffledSoundClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_muffled_sound_finalize;
}

static void
lrg_muffled_sound_init (LrgMuffledSound *self)
{
}

LrgMuffledSound *
_lrg_muffled_sound_new (LrgAudioSource *behind)
{
	LrgMuffledSound *self = g_object_new (LRG_TYPE_MUFFLED_SOUND, NULL);

	self->behind = g_object_ref (behind);
	return self;
}

void
_lrg_muffled_sound_set_loss (LrgMuffledSound *self,
                             gfloat           loss)
{
	sound_put (&self->loss, loss, 0.0f, 60.0f, 0.0f);
}
