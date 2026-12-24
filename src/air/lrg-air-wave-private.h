/* lrg-air-wave-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-air-paths.h"
#include "lrg-air-wave.h"

G_BEGIN_DECLS

/* The programs of the graphics card, for many fields: compiling them takes 10 ms
 * and more.  Made, used and dropped on the thread that may use it. */
typedef struct _AirWavePrograms AirWavePrograms;

G_GNUC_INTERNAL AirWavePrograms * _lrg_air_wave_programs_new  (LrgGpuCompute    *compute,
                                                               GError          **error);
G_GNUC_INTERNAL void              _lrg_air_wave_programs_free (AirWavePrograms  *self);

/* lrg_air_wave_new() in two halves: what the processor works out, on any thread
 * and @threads of them (1 to 16: beside a game not all; 0 for all), and what it
 * runs on.  @programs can be NULL. */
G_GNUC_INTERNAL LrgAirWave * _lrg_air_wave_new_still (LrgAirSnapshot   *snapshot,
                                                      guint             level,
                                                      const gfloat     *min,
                                                      const gfloat     *max,
                                                      gfloat            speed,
                                                      guint             threads,
                                                      GError          **error);
G_GNUC_INTERNAL gboolean     _lrg_air_wave_start     (LrgAirWave       *self,
                                                      LrgAirBackend     backend,
                                                      LrgGpuCompute    *compute,
                                                      AirWavePrograms  *programs,
                                                      GError          **error);

/* Whether the graphics card kept something of a recording to itself: what is
 * missing is 0 in it. */
G_GNUC_INTERNAL gboolean _lrg_air_wave_is_lost (LrgAirWave *self);

/* What the walls of the solver swallow at a frequency, for sound from all
 * directions: near the table to 125 Hz, and to 250 Hz for hard things.  Soft
 * ones take a third of the table there. */
G_GNUC_INTERNAL gfloat _lrg_air_wave_wall_absorption (LrgAirMaterial *material,
                                                      gfloat          frequency);

/* lrg_air_paths_get_decay() of the first @n_bands octaves as the solver would
 * have it, for @n_bins from the first arrival. */
G_GNUC_INTERNAL void _lrg_air_paths_get_decay_of_waves (LrgAirPaths  *self,
                                                        const gfloat *source,
                                                        guint         n_bands,
                                                        gfloat        bin,
                                                        guint         n_bins,
                                                        gfloat       *out);

/* Eight factors for what is in the air at the listener, against rooms that are
 * as loud everywhere: long rooms are quieter further from where it comes in. */
G_GNUC_INTERNAL void _lrg_air_paths_get_spread    (LrgAirPaths  *self,
                                                   const gfloat *source,
                                                   gfloat       *out);

/* How much of a place is in sight: 1 when nothing is near the line, 0 round a
 * corner, a half where the line touches an edge; it goes from one to the other
 * within some decimetres.  @out_loss: decibels in each octave that an edge takes
 * which is beside the line, 0 out of sight, where the path has them. */
G_GNUC_INTERNAL gfloat _lrg_air_paths_get_sight  (LrgAirPaths  *self,
                                                  const gfloat *source,
                                                  gfloat       *out_loss);

/* Takes from @old, which is of an older snapshot of the same grid and of no use
 * afterwards, what is still right: everything away from what changed. */
G_GNUC_INTERNAL void _lrg_air_paths_take_over     (LrgAirPaths *self,
                                                   LrgAirPaths *old);

G_GNUC_INTERNAL void _lrg_air_paths_get_listener  (LrgAirPaths *self,
                                                   gfloat      *out);

G_END_DECLS
