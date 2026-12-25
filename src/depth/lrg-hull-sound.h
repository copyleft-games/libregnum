/* lrg-hull-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How hulls sound: a wall that creaks, pops and groans in its own notes, water
 * that shoots through a hole, and how much of a sound gets through a wall
 * between water and air.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-hull.h"

G_BEGIN_DECLS

/**
 * lrg_hull_wall_make_sound:
 * @self: the wall
 * @kind: %LRG_HULL_EVENT_CREAK, a train of small slips; %LRG_HULL_EVENT_POP, one
 *   snap; %LRG_HULL_EVENT_GROAN, slow slips for seconds; anything else is a bang
 * @energy: joules that go into its vibration (@energy of #LrgHullEvent)
 * @load: how near its end it is, 0 to 1: it rings lower the nearer
 * @density: of what the listener is in, kg/m3
 * @sound_speed: of sound there, m/s
 * @seed: for what is random
 * @out_n_samples: (out): how many
 *
 * Swings of the piece between ribs (lrg_hull_wall_get_frequency()), which get
 * the energy in slips and lose it again, and the pressure their volume makes.
 * It makes some milliseconds of work: not for the audio thread.
 *
 * Returns: (transfer full) (array length=out_n_samples) (nullable): pascal 1 m
 *   away at %LRG_AIR_PULSE_RATE, %NULL for a wall that is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_hull_wall_make_sound (const LrgHullWall *self,
                                   LrgHullEventKind   kind,
                                   gdouble            energy,
                                   gdouble            load,
                                   gdouble            density,
                                   gdouble            sound_speed,
                                   guint64            seed,
                                   guint             *out_n_samples);

/**
 * lrg_hull_wall_get_transmission:
 * @self: the wall
 * @frequency: Hz
 * @density: (array fixed-size=2): of what is before and behind it, kg/m3
 * @sound_speed: (array fixed-size=2): of sound before and behind it, m/s
 *
 * What gets through it of a sound that comes straight at it: the mass law
 * between two different fluids,
 * 2 Z2 / |Z1 + Z2 + i w m|, m its mass for a square metre.
 *
 * Returns: the pressure behind it for 1 Pa before it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_wall_get_transmission (const LrgHullWall *self,
                                        gdouble            frequency,
                                        const gdouble     *density,
                                        const gdouble     *sound_speed);

/**
 * lrg_hull_jet_make_noise:
 * @self: a jet
 * @seconds: how long, 0.01 to 60
 * @seed: for what is random
 * @out_n_samples: (out): how many
 *
 * The rush of a jet and of where it hits: noise around a fifth of speed over
 * width, one hundred-thousandth of its power.  Both are estimates.
 *
 * Returns: (transfer full) (array length=out_n_samples): pascal 1 m away in the
 *   air at %LRG_AIR_PULSE_RATE
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_hull_jet_make_noise (const LrgHullJet *self,
                                  gdouble           seconds,
                                  guint64           seed,
                                  guint            *out_n_samples);

G_END_DECLS
