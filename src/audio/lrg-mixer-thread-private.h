/* lrg-mixer-thread-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Renders an LrgAudioMixer on a thread of its own, a few milliseconds ahead of the
 * audio device.  Three threads meet here:
 *
 *   - the game's changes the mixer, under the mixer's lock;
 *   - this one renders, under the same lock, a block of 256 frames at a time, into
 *     a ring;
 *   - the device's takes frames out of the ring and never waits for anybody.
 */

#pragma once

#include "lrg-audio-mixer.h"

G_BEGIN_DECLS

typedef struct _LrgMixerThread LrgMixerThread;

/* Starts to render @mixer, which nobody else may render until it ends. */
LrgMixerThread *_lrg_mixer_thread_new        (LrgAudioMixer  *mixer);

/* Ends it, once nobody calls _lrg_mixer_thread_take() any more. */
void            _lrg_mixer_thread_free       (LrgMixerThread *self);

/* On the device's thread: the next @frames, interleaved.  Silence for those that
 * are not ready. */
void            _lrg_mixer_thread_take       (LrgMixerThread *self,
                                              gfloat         *out,
                                              guint           frames);

/* Frames it keeps ready: as few as were enough. */
guint           _lrg_mixer_thread_get_ahead  (LrgMixerThread *self);

/* Frames that were not ready since it began. */
guint           _lrg_mixer_thread_get_missed (LrgMixerThread *self);

/* A block of LRG_AUDIO_MIXER_BLOCK_FRAMES.  Voices that end stay until
 * _lrg_audio_mixer_sweep(): what they hold is the game's, and freed on its thread. */
void            _lrg_audio_mixer_render_ahead (LrgAudioMixer *self,
                                               gfloat        *out);
void            _lrg_audio_mixer_sweep        (LrgAudioMixer *self);

G_END_DECLS
