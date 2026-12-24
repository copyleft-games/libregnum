/* lrg-air-wave.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirWave: the wave equation for sound pressure on the shared grid.  Low
 * notes go round corners, make rooms boom and leave through windows, which
 * rays cannot tell; this works it out from the shape of the place, up to a
 * frequency that the size of the cells allows (six cells a wave: 114 Hz with
 * half a metre, 229 Hz with a quarter).
 *
 * It runs on the graphics card or, with the same results, on the processor.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../graphics/lrg-gpu-compute.h"
#include "lrg-air-grid.h"

G_BEGIN_DECLS

/**
 * LRG_AIR_WAVE_MAX_POINTS:
 *
 * Most sources and most listeners of one #LrgAirWave.
 *
 * Since: 0.34
 */
#define LRG_AIR_WAVE_MAX_POINTS (64)

/**
 * LrgAirBackend:
 * @LRG_AIR_BACKEND_AUTO: the graphics card where it can compute, else the
 *   processor
 * @LRG_AIR_BACKEND_CPU: the processor, with worker threads
 * @LRG_AIR_BACKEND_GPU: the graphics card, or fail
 *
 * Where an air system runs.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_AIR_BACKEND_AUTO,
	LRG_AIR_BACKEND_CPU,
	LRG_AIR_BACKEND_GPU
} LrgAirBackend;

LRG_AVAILABLE_IN_ALL
GType lrg_air_backend_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_BACKEND (lrg_air_backend_get_type ())

/**
 * lrg_air_speed_of_sound:
 * @kelvin: temperature of the air
 *
 * Returns: metres a second in dry air: 343.2 at 20 degrees Celsius
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_speed_of_sound (gfloat kelvin);

/**
 * lrg_air_wall_admittance:
 * @absorption: absorption for sound from all directions, 0 .. 1
 *
 * The normal specific acoustic admittance (1 is that of open air) of a hard,
 * locally reacting wall that swallows this much, from Paris' formula.  The
 * most such a wall can swallow is 0.951.
 *
 * Returns: 0 .. 0.638
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_wall_admittance (gfloat absorption);

#define LRG_TYPE_AIR_WAVE (lrg_air_wave_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirWave, lrg_air_wave, LRG, AIR_WAVE, GObject)

/**
 * lrg_air_wave_new:
 * @snapshot: the place
 * @level: the level of the grid whose cells it uses
 * @min: (array fixed-size=3) (nullable): smallest corner of the part to work
 *   on, %NULL for the whole grid
 * @max: (array fixed-size=3) (nullable): largest corner
 * @speed: speed of sound in m/s, 0 for 343.2
 * @backend: where it runs
 * @compute: (nullable): the graphics card, %NULL to look for the window's
 * @error: return location for a #GError
 *
 * Creates a still field.  Where space goes on beyond the part, a layer of
 * cells around it swallows nine tenths of the pressure that arrives.  With %LRG_AIR_BACKEND_AUTO a
 * software renderer is not used: the processor does it faster by itself.
 *
 * A field has at most 67 million cells, which take 3.5 GiB.
 *
 * Returns: (transfer full) (nullable): a new #LrgAirWave; %NULL for too many
 *   cells, or with %LRG_AIR_BACKEND_GPU when that is not to be had
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirWave * lrg_air_wave_new (LrgAirSnapshot  *snapshot,
                               guint            level,
                               const gfloat    *min,
                               const gfloat    *max,
                               gfloat           speed,
                               LrgAirBackend    backend,
                               LrgGpuCompute   *compute,
                               GError         **error);

/**
 * lrg_air_wave_get_backend:
 * @self: an #LrgAirWave
 *
 * Returns: where it runs: the processor or the graphics card
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirBackend lrg_air_wave_get_backend (LrgAirWave *self);

/**
 * lrg_air_wave_get_rate:
 * @self: an #LrgAirWave
 *
 * Returns: steps for a second of sound, the sample rate of all its signals
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_wave_get_rate (LrgAirWave *self);

/**
 * lrg_air_wave_get_max_frequency:
 * @self: an #LrgAirWave
 *
 * Returns: the highest frequency it is good for, in Hz: six cells a wave,
 *   where waves along the axes are 3 % late
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_wave_get_max_frequency (LrgAirWave *self);

/**
 * lrg_air_wave_get_n_cells:
 * @self: an #LrgAirWave
 * @out: (out caller-allocates) (array fixed-size=3): cells along x, y and z,
 *   with the layers around
 *
 * The size of the field.
 *
 * Returns: how many cells there are
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_wave_get_n_cells (LrgAirWave *self,
                                guint      *out);

/**
 * lrg_air_wave_get_origin:
 * @self: an #LrgAirWave
 * @out: (out caller-allocates) (array fixed-size=3): the smallest corner of
 *   cell 0, 0, 0 of the field
 *
 * Where the field is in the world.
 *
 * Returns: the edge of a cell in metres
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_wave_get_origin (LrgAirWave *self,
                                gfloat     *out);

/**
 * lrg_air_wave_set_snapshot:
 * @self: an #LrgAirWave
 * @snapshot: a newer snapshot of the same grid
 *
 * Goes on in a place that changed: a door that turned, a wall that broke.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wave_set_snapshot (LrgAirWave     *self,
                                LrgAirSnapshot *snapshot);

/**
 * lrg_air_wave_play:
 * @self: an #LrgAirWave
 * @point: (array fixed-size=3): where the sound comes from
 * @pressure: (array length=n): the pressure it makes 1 m away in open air, in
 *   pascal, at lrg_air_wave_get_rate()
 * @n: samples in @pressure
 *
 * Starts a sound now.  What is above lrg_air_wave_get_max_frequency() must
 * not be in it: use lrg_air_wave_make_impulse() and convolve the response, or
 * filter it first.  Samples that do not add up to nothing let air in: a closed
 * room keeps a higher pressure.  Samples that are not finite count as 0.
 *
 * Returns: %FALSE when there is no open space at @point or there are too many
 *   sounds
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_wave_play (LrgAirWave   *self,
                            const gfloat *point,
                            const gfloat *pressure,
                            guint         n);

/**
 * lrg_air_wave_make_impulse:
 * @self: an #LrgAirWave
 * @cutoff: highest frequency in Hz, 0 for lrg_air_wave_get_max_frequency()
 * @out_n: (out): samples in it
 * @out_delay: (out): samples until its middle
 *
 * The shortest click the field can carry: an impulse without the notes above
 * @cutoff.  What a listener records of it is, moved by @out_delay, the low
 * part of the response of the place, for any sound to be convolved with.  Its
 * samples add up to 1, so a closed room is left at a higher pressure: that is
 * no echo, and a sound that adds up to nothing takes it away again.
 *
 * Returns: (transfer full) (array length=out_n): the samples
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_air_wave_make_impulse (LrgAirWave *self,
                                    gfloat      cutoff,
                                    guint      *out_n,
                                    guint      *out_delay);

/**
 * lrg_air_wave_add_listener:
 * @self: an #LrgAirWave
 * @point: (array fixed-size=3): where it listens
 *
 * Records the pressure at a point from now on.
 *
 * Returns: the number of the listener, from 0; -1 when there is no open space
 *   at @point or there are too many
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_air_wave_add_listener (LrgAirWave   *self,
                                const gfloat *point);

/**
 * lrg_air_wave_run:
 * @self: an #LrgAirWave
 * @steps: how many
 *
 * Lets time go on.  On the graphics card this returns before the work is
 * done.  Only the part of the place that sound can have reached is worked on.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wave_run (LrgAirWave *self,
                       guint       steps);

/**
 * lrg_air_wave_get_step:
 * @self: an #LrgAirWave
 *
 * Returns: the steps asked for since the field was still
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_air_wave_get_step (LrgAirWave *self);

/**
 * lrg_air_wave_get_recording:
 * @self: an #LrgAirWave
 * @listener: the number of a listener
 * @wait: whether to wait for the graphics card
 * @out_n: (out): samples that are known
 *
 * What a listener heard since the field was still, in pascal.  Without @wait
 * it is what has arrived by now, some steps behind.
 *
 * Returns: (transfer none) (array length=out_n) (nullable): the samples, valid
 *   until the field changes
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_air_wave_get_recording (LrgAirWave *self,
                                           guint       listener,
                                           gboolean    wait,
                                           guint      *out_n);

/**
 * lrg_air_wave_read_pressure:
 * @self: an #LrgAirWave
 * @out: (out caller-allocates) (array): room for every cell, x fastest
 *
 * The whole field, in pascal; waits for the graphics card.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wave_read_pressure (LrgAirWave *self,
                                 gfloat     *out);

/**
 * lrg_air_wave_get_energy:
 * @self: an #LrgAirWave
 *
 * What the field and the walls hold, in units of its own.  It is the
 * quantity that the method keeps exactly without walls and that can only
 * fall with them, so it shows whether a field is sound.  Without the layers
 * of open sides, which are not in it.  Waits for the graphics card.
 *
 * Returns: 0 or more
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_wave_get_energy (LrgAirWave *self);

/**
 * lrg_air_wave_reset:
 * @self: an #LrgAirWave
 *
 * Makes the field still again and forgets sounds and recordings; listeners
 * stay.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wave_reset (LrgAirWave *self);

G_END_DECLS
