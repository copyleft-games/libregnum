/* lrg-air-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSound: the sound of a level as it travels through its air.  Sources
 * are played in pascal at 1 m, at a place; what comes out is the pressure at
 * the ears of the listener.  An LrgAudioMixer plays it as one of its sources.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../audio/lrg-audio-source.h"
#include "../audio/lrg-hrtf.h"
#include "../audio/lrg-wave-data.h"
#include "../graphics/lrg-gpu-compute.h"
#include "lrg-air-flow.h"
#include "lrg-air-grid.h"
#include "lrg-air-pulse.h"
#include "lrg-air-responses.h"

G_BEGIN_DECLS

/**
 * LrgAirEars:
 * @LRG_AIR_EARS_HEADPHONES: two ears on a head: sound from the side comes
 *   later and duller to the far one
 * @LRG_AIR_EARS_SPEAKERS: two loudspeakers: only louder on one side
 * @LRG_AIR_EARS_POINT: a microphone without a head: both channels the same
 * @LRG_AIR_EARS_BINAURAL: two ears as they were measured, for headphones: also
 *   above, below, in front and behind are told apart.  Since 0.41;
 *   lrg_air_sound_set_head()
 *
 * What hears.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_AIR_EARS_HEADPHONES,
	LRG_AIR_EARS_SPEAKERS,
	LRG_AIR_EARS_POINT,
	LRG_AIR_EARS_BINAURAL
} LrgAirEars;

LRG_AVAILABLE_IN_ALL
GType lrg_air_ears_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_EARS (lrg_air_ears_get_type ())

/**
 * LRG_AIR_N_ANGLES:
 *
 * Angles in a table of directivity: 0, 30, 60 .. 180 degrees off the front.
 *
 * Since: 0.36
 */
#define LRG_AIR_N_ANGLES (7)

/**
 * LrgAirEarFunc:
 * @samples: (array): interleaved pressure in pascal, to be turned into
 *   samples of -1 to 1 in place
 * @frames: frames in @samples
 * @channels: 1 or 2
 * @rate: frames a second
 * @user_data: what was given with the function
 *
 * An ear or a microphone: what turns pressure into samples.  It is called on
 * the audio thread and must not block.
 *
 * Since: 0.36
 */
typedef void (*LrgAirEarFunc) (gfloat   *samples,
                               guint     frames,
                               guint     channels,
                               guint     rate,
                               gpointer  user_data);

#define LRG_TYPE_AIR_SOUND (lrg_air_sound_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirSound, lrg_air_sound, LRG, AIR_SOUND, GObject)

/**
 * lrg_air_sound_new:
 * @rate: samples a second, 8000 to 192000
 * @max_sources: the most sounds at a time, 1 to 256; 0 for 32
 *
 * Creates a system without a place: sounds travel as in the open.  It works
 * things out on threads of its own.
 *
 * Returns: (transfer full): a new #LrgAirSound
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirSound * lrg_air_sound_new (guint rate,
                                 guint max_sources);

/**
 * lrg_air_sound_set_grid:
 * @self: an #LrgAirSound
 * @grid: (nullable): the grid of the level; its newest snapshot is used from
 *   each lrg_air_sound_update() on
 *
 * The place sounds are in.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_grid (LrgAirSound *self,
                             LrgAirGrid  *grid);

/**
 * lrg_air_sound_set_responses:
 * @self: an #LrgAirSound
 * @responses: (nullable): a store, baked or empty; %NULL for a new one
 *
 * Where responses are looked up and those made while playing are kept.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_responses (LrgAirSound     *self,
                                  LrgAirResponses *responses);

/**
 * lrg_air_sound_get_responses:
 * @self: an #LrgAirSound
 *
 * Returns: (transfer none): the store in use
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirResponses * lrg_air_sound_get_responses (LrgAirSound *self);

/**
 * lrg_air_sound_set_live:
 * @self: an #LrgAirSound
 * @cell: the cells of the waves worked out while playing, in metres: 0.25 at
 *   first, 0.5 for large places, 0 for none; the nearest level of the grid is
 *   taken
 * @seconds: length of the responses, 0.5 at first
 * @reach: metres around a place that are worked on, 12 at first
 * @compute: (nullable): the graphics card; the work is then done in
 *   lrg_air_sound_update(), on its thread, some steps each time.  %NULL for a
 *   few threads of the processor
 *
 * How the waves around the listener are worked out where nothing is known
 * yet, or a door has moved.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_live (LrgAirSound   *self,
                             gfloat         cell,
                             gfloat         seconds,
                             gfloat         reach,
                             LrgGpuCompute *compute);

/**
 * lrg_air_sound_set_offline:
 * @self: an #LrgAirSound
 * @offline: whether to wait
 *
 * For films and files: lrg_air_sound_update() then does all the work itself
 * and returns when nothing is left to do, so the result does not depend on
 * how fast the machine is.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_offline (LrgAirSound *self,
                                gboolean     offline);

/**
 * lrg_air_sound_set_max_responses:
 * @self: an #LrgAirSound
 * @n: 1 to 32; 8 at first
 *
 * How many responses play at a time.  Sounds close to each other share one;
 * when there are more places than that, the quieter ones go to the nearest.
 * Each costs the audio thread the same, whatever plays in it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_max_responses (LrgAirSound *self,
                                      guint        n);

/**
 * lrg_air_sound_set_listener:
 * @self: an #LrgAirSound
 * @position: (array fixed-size=3): the middle of the head
 * @forward: (array fixed-size=3) (nullable): where it looks, %NULL for -z
 * @up: (array fixed-size=3) (nullable): %NULL for +y
 *
 * Moves the listener.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_listener (LrgAirSound  *self,
                                 const gfloat *position,
                                 const gfloat *forward,
                                 const gfloat *up);

/**
 * lrg_air_sound_set_ears:
 * @self: an #LrgAirSound
 * @ears: what hears
 *
 * Headphones at first.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_ears (LrgAirSound *self,
                             LrgAirEars   ears);

/**
 * lrg_air_sound_get_ears:
 * @self: an #LrgAirSound
 *
 * Returns: what hears
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgAirEars lrg_air_sound_get_ears (LrgAirSound *self);

/**
 * lrg_air_sound_set_head:
 * @self: an #LrgAirSound
 * @head: (nullable): the head that hears with %LRG_AIR_EARS_BINAURAL, or %NULL for
 *   "ku100"
 *
 * Whose ears they are.  It is taken over with the next update, on another thread,
 * and without a click.  When there is no head to be had a warning says so, and it
 * sounds as with %LRG_AIR_EARS_HEADPHONES.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_head (LrgAirSound *self,
                             LrgHrtf     *head);

/**
 * lrg_air_sound_set_head_name:
 * @self: an #LrgAirSound
 * @name: (nullable): a head as lrg_hrtf_new_named() finds it, or the path of a
 *   `.rhrtf` or SOFA file; %NULL for "ku100"
 *
 * As lrg_air_sound_set_head(), but the file is read by the thread that plans, so
 * the caller does not wait.  If there is none a warning says so and "ku100" hears.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_head_name (LrgAirSound *self,
                                  const gchar *name);

/**
 * lrg_air_sound_get_head:
 * @self: an #LrgAirSound
 *
 * Returns: (transfer full) (nullable): the head that was set, %NULL for "ku100"
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHrtf * lrg_air_sound_get_head (LrgAirSound *self);

/**
 * lrg_air_sound_set_max_filters:
 * @self: an #LrgAirSound
 * @n: how many, up to 64; 16 at first
 *
 * With %LRG_AIR_EARS_BINAURAL, how many arrivals get a filter of their own, the
 * loudest first.  Echoes and all other sounds share one sound field, which is less
 * sharp in place and costs the same however many there are.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_max_filters (LrgAirSound *self,
                                    guint        n);

/**
 * lrg_air_sound_set_full_scale:
 * @self: an #LrgAirSound
 * @decibels: the sound pressure level whose peak is a sample of 1; 120 at
 *   first (20 pascal)
 *
 * How loud the built-in ear plays: straight up to half of that, bent softly
 * above, so that a shot nearby does not clip.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_full_scale (LrgAirSound *self,
                                   gfloat       decibels);

/**
 * lrg_air_sound_set_immersion:
 * @self: an #LrgAirSound
 * @share: how much of the head is in liquid, 0 to 1; 0 at first
 * @gains: (array fixed-size=8) (nullable): what is left there of the pressure
 *   in the octaves from 63 Hz to 8 kHz, such as
 *   #LrgLiquidHearing.ear_gain times #LrgLiquidHearing.surface_gain; %NULL for
 *   those of before
 *
 * Takes the ears under: each octave gets quieter by its gain, and both ears hear
 * the same, for sound passes a head in water at once.  It is done before the ear
 * or the microphone, and glides within 30 ms.  Leave the listener at the place
 * on the surface where the sound comes in.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_immersion (LrgAirSound  *self,
                                  gfloat        share,
                                  const gfloat *gains);

/**
 * lrg_air_sound_set_ear_func:
 * @self: an #LrgAirSound
 * @func: (nullable) (scope notified): turns pascal into samples, %NULL for the
 *   built-in ear
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Another ear or microphone.  Set it before the sound is played.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_ear_func (LrgAirSound    *self,
                                 LrgAirEarFunc   func,
                                 gpointer        user_data,
                                 GDestroyNotify  destroy);

/**
 * lrg_air_sound_play:
 * @self: an #LrgAirSound
 * @pascal: (array length=n): the pressure it makes 1 m away in open air, in
 *   front of it, at the rate of the system
 * @n: samples
 * @loop: whether it begins again
 * @position: (array fixed-size=3): where it is
 *
 * Plays a sound from the next update on.  The samples are copied.
 *
 * Returns: its number, 0 when too many are playing
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_sound_play (LrgAirSound  *self,
                          const gfloat *pascal,
                          gsize         n,
                          gboolean      loop,
                          const gfloat *position);

/**
 * lrg_air_sound_play_pulse:
 * @self: an #LrgAirSound with 48000 samples a second
 * @pulse: a shot, a blast, a thing that fell
 *
 * Plays a pulse with its directivity, from its place and at its time, to the
 * sample, once lrg_air_sound_follow() has said how the clocks lie; without
 * that at once, as what comes too late is.
 *
 * Returns: its number, 0 when too many are playing
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_sound_play_pulse (LrgAirSound *self,
                                LrgAirPulse *pulse);

/**
 * lrg_air_sound_follow:
 * @self: an #LrgAirSound
 * @time: the level's time of the next sample that is rendered
 *
 * Says how the clock of the level (lrg_world3d_get_fixed_time()) lies against
 * the samples, before each lrg_air_sound_update().  Live, where they are played
 * by another clock, pulses are heard 30 ms late so that they keep their distance
 * from each other; offline (lrg_air_sound_set_offline()) all by the same 256 samples.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_follow (LrgAirSound *self,
                           gdouble      time);

/**
 * lrg_air_sound_set_state:
 * @self: an #LrgAirSound
 * @state: (nullable): the air of the level now, %NULL for 20 degrees and calm
 *
 * What sound goes through: how fast it is by temperature and mixture, what the
 * air takes of it by humidity, and the wind that carries it along.  Rooms sound
 * higher when they are warm, as the waves in them are faster.  Set it as often
 * as it changes.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_state (LrgAirSound *self,
                              LrgAirState *state);

/**
 * lrg_air_sound_play_wave:
 * @self: an #LrgAirSound
 * @wave: a recording; more channels are mixed to one
 * @decibels: the level 1 m away that a sample of 1 stands for: about 80 for
 *   speech recorded near full scale (peaks), 157 for a pistol
 * @loop: whether it begins again
 * @position: (array fixed-size=3): where it is
 *
 * Plays a recording.
 *
 * Returns: its number, 0 when it cannot be played
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_sound_play_wave (LrgAirSound  *self,
                               LrgWaveData  *wave,
                               gfloat        decibels,
                               gboolean      loop,
                               const gfloat *position);

/**
 * lrg_air_sound_play_source:
 * @self: an #LrgAirSound
 * @source: makes the samples, on the audio thread
 * @decibels: the level 1 m away that a sample of 1 stands for
 * @position: (array fixed-size=3): where it is
 *
 * Plays something that makes its sound while it plays: an instrument, an
 * engine, a voice from the net.
 *
 * Returns: its number, 0 when too many are playing
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_sound_play_source (LrgAirSound    *self,
                                 LrgAudioSource *source,
                                 gfloat          decibels,
                                 const gfloat   *position);

/**
 * lrg_air_sound_move:
 * @self: an #LrgAirSound
 * @id: the number of a sound
 * @position: (array fixed-size=3): where it is now
 * @forward: (array fixed-size=3) (nullable): where its front points
 *
 * Moves a sound.  Its pitch changes with how fast it comes nearer.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_move (LrgAirSound  *self,
                         guint         id,
                         const gfloat *position,
                         const gfloat *forward);

/**
 * lrg_air_sound_set_gain:
 * @self: an #LrgAirSound
 * @id: the number of a sound
 * @gain: 1 for as it was recorded
 *
 * Makes a sound louder or quieter, over some milliseconds.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_gain (LrgAirSound *self,
                             guint        id,
                             gfloat       gain);

/**
 * lrg_air_sound_set_directivity:
 * @self: an #LrgAirSound
 * @id: the number of a sound
 * @decibels: (array fixed-size=56) (nullable): for each of 8 octave bands
 *   from 63 Hz the level at 0, 30 .. 180 degrees off its front, against the
 *   level the samples stand for; %NULL for the same all round
 *
 * How much a sound goes where: a mouth, a muzzle, a loudspeaker.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_set_directivity (LrgAirSound  *self,
                                    guint         id,
                                    const gfloat *decibels);

/**
 * lrg_air_sound_stop:
 * @self: an #LrgAirSound
 * @id: the number of a sound
 *
 * Ends a sound; its echoes ring out.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_stop (LrgAirSound *self,
                         guint        id);

/**
 * lrg_air_sound_is_playing:
 * @self: an #LrgAirSound
 * @id: the number of a sound
 *
 * Returns: whether it still makes sound, or its last is on the way
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_sound_is_playing (LrgAirSound *self,
                                   guint        id);

/**
 * lrg_air_sound_get_n_playing:
 * @self: an #LrgAirSound
 *
 * Returns: how many sounds play
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_sound_get_n_playing (LrgAirSound *self);

/**
 * lrg_air_sound_get_quality:
 * @self: an #LrgAirSound
 * @id: the number of a sound
 * @out_top: (out) (optional): up to which frequency its response comes from
 *   waves, 0 for none
 *
 * What a sound is played with now.
 *
 * Returns: 0 the paths alone, 1 waves for the doors as they are; between them
 *   waves for other doors, corrected by the paths
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_sound_get_quality (LrgAirSound *self,
                                  guint        id,
                                  gfloat      *out_top);

/**
 * lrg_air_sound_update:
 * @self: an #LrgAirSound
 *
 * Hands the new places over to the threads, once a frame, and does a little
 * of the waves when they run on the graphics card.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_update (LrgAirSound *self);

/**
 * lrg_air_sound_render_pressure:
 * @self: an #LrgAirSound
 * @out: (array) (inout): @frames x @channels interleaved values to add to
 * @frames: how many
 * @channels: 1 (the left ear) or 2
 *
 * The next pressure at the ears, in pascal, before any ear or microphone.
 * One thread at a time: this or the mixer.  Neither waits, locks nor
 * allocates.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_render_pressure (LrgAirSound *self,
                                    gfloat      *out,
                                    guint        frames,
                                    guint        channels);

/**
 * lrg_air_sound_get_load:
 * @self: an #LrgAirSound
 * @out_mean: (out) (optional): microseconds a block of 256 samples took the
 *   audio thread, on average since the last call
 * @out_worst: (out) (optional): the longest
 *
 * What it costs.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_get_load (LrgAirSound *self,
                             gdouble     *out_mean,
                             gdouble     *out_worst);

G_END_DECLS
