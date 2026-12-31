/* lrg-air-pulse.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirPulse: a sound as it leaves its source, in pascal 1 m away, with
 * where, when and which way.  Shots, blasts and contacts make them; whatever
 * carries sound through a level takes them.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-air-material.h"

G_BEGIN_DECLS

/**
 * LRG_AIR_PULSE_RATE:
 *
 * Samples a second of every #LrgAirPulse.
 *
 * Since: 0.36
 */
#define LRG_AIR_PULSE_RATE (48000)

/**
 * LRG_AIR_PULSE_LEAD:
 *
 * The sample at which a synthesised sound begins.  What little is before it
 * is the ringing any sharp front has at a finite rate.
 *
 * Since: 0.36
 */
#define LRG_AIR_PULSE_LEAD (16)

/**
 * LRG_AIR_PULSE_ANGLES:
 *
 * Angles of the directivity of an #LrgAirPulse: 0 to 180 degrees off its
 * direction, 15 apart.
 *
 * Since: 0.36
 */
#define LRG_AIR_PULSE_ANGLES (13)

/**
 * LrgAirPulseKind:
 * @LRG_AIR_PULSE_OTHER: anything else
 * @LRG_AIR_PULSE_MUZZLE: the blast at a muzzle
 * @LRG_AIR_PULSE_CRACK: the shock wave of a bullet faster than sound
 * @LRG_AIR_PULSE_ACTION: slide, bolt, pump
 * @LRG_AIR_PULSE_HIT: a bullet that hits something
 * @LRG_AIR_PULSE_RICOCHET: a bullet that flies on, tumbling
 * @LRG_AIR_PULSE_CONTACT: things that touch: casings, debris, furniture
 * @LRG_AIR_PULSE_BLAST: an explosion
 * @LRG_AIR_PULSE_FOOTSTEP: a step of somebody with a `walker3d` (Since: 0.51)
 *
 * What made a sound.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_AIR_PULSE_OTHER,
	LRG_AIR_PULSE_MUZZLE,
	LRG_AIR_PULSE_CRACK,
	LRG_AIR_PULSE_ACTION,
	LRG_AIR_PULSE_HIT,
	LRG_AIR_PULSE_RICOCHET,
	LRG_AIR_PULSE_CONTACT,
	LRG_AIR_PULSE_BLAST,
	LRG_AIR_PULSE_FOOTSTEP
} LrgAirPulseKind;

LRG_AVAILABLE_IN_ALL
GType lrg_air_pulse_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_PULSE_KIND (lrg_air_pulse_kind_get_type ())

/**
 * LrgAirPulse:
 *
 * A sound as it leaves its source: samples in pascal 1 m away on its axis,
 * the place, the direction, the time and how much less goes to the sides.
 * It does not change once it is handed on, so any thread may read it.
 *
 * Since: 0.36
 */
typedef struct _LrgAirPulse LrgAirPulse;

LRG_AVAILABLE_IN_ALL
GType lrg_air_pulse_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_PULSE (lrg_air_pulse_get_type ())

/**
 * lrg_air_pulse_new:
 * @kind: what made it
 * @samples: (array length=n_samples): pascal 1 m away, on the axis
 * @n_samples: samples at %LRG_AIR_PULSE_RATE
 * @position: (array fixed-size=3): where, in m
 * @time: when its first sample leaves, in seconds of the clock the level
 *   uses
 *
 * Samples that are no finite numbers become 0.
 *
 * Returns: (transfer full): a sound that is the same in all directions
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirPulse * lrg_air_pulse_new (LrgAirPulseKind  kind,
                                 const gfloat    *samples,
                                 guint            n_samples,
                                 const gfloat    *position,
                                 gdouble          time);

/**
 * lrg_air_pulse_ref:
 * @self: an #LrgAirPulse
 *
 * Returns: (transfer full): @self
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirPulse * lrg_air_pulse_ref (LrgAirPulse *self);

/**
 * lrg_air_pulse_unref:
 * @self: (transfer full): an #LrgAirPulse
 *
 * Gives a reference back.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_pulse_unref (LrgAirPulse *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgAirPulse, lrg_air_pulse_unref)

/**
 * lrg_air_pulse_set_directivity:
 * @self: an #LrgAirPulse that nobody else has yet
 * @direction: (array fixed-size=3): its axis
 * @gains: (array): %LRG_AIR_PULSE_ANGLES times %LRG_AIR_N_BANDS gains of the
 *   pressure, all bands of an angle after each other
 *
 * Makes it directional.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_pulse_set_directivity (LrgAirPulse  *self,
                                    const gfloat *direction,
                                    const gfloat *gains);

/**
 * lrg_air_pulse_set_grounded:
 * @self: an #LrgAirPulse that nobody else has yet
 * @grounded: whether its samples have the bounce off the ground in them
 *
 * Says that the source lies on the ground and was measured there, as charges
 * are: whatever carries the sound must not add the ground's mirror to it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_pulse_set_grounded (LrgAirPulse *self,
                                 gboolean     grounded);

/**
 * lrg_air_pulse_get_grounded:
 * @self: an #LrgAirPulse
 *
 * Returns: whether its samples have the bounce off the ground in them
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_pulse_get_grounded (LrgAirPulse *self);

/**
 * lrg_air_pulse_get_kind:
 * @self: an #LrgAirPulse
 *
 * Returns: what made it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirPulseKind lrg_air_pulse_get_kind (LrgAirPulse *self);

/**
 * lrg_air_pulse_get_samples:
 * @self: an #LrgAirPulse
 * @out_n_samples: (out): how many
 *
 * Returns: (transfer none) (array length=out_n_samples): pascal 1 m away
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_air_pulse_get_samples (LrgAirPulse *self,
                                          guint       *out_n_samples);

/**
 * lrg_air_pulse_get_position:
 * @self: an #LrgAirPulse
 * @out_position: (out caller-allocates) (array fixed-size=3): where
 *
 * Reads the place it leaves from.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_pulse_get_position (LrgAirPulse *self,
                                 gfloat      *out_position);

/**
 * lrg_air_pulse_get_time:
 * @self: an #LrgAirPulse
 *
 * Returns: when its first sample leaves the source, in seconds
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_pulse_get_time (LrgAirPulse *self);

/**
 * lrg_air_pulse_get_direction:
 * @self: an #LrgAirPulse
 * @out_direction: (out caller-allocates) (array fixed-size=3): its axis
 *
 * Returns: %FALSE when it is the same in all directions
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_pulse_get_direction (LrgAirPulse *self,
                                      gfloat      *out_direction);

/**
 * lrg_air_pulse_get_gain:
 * @self: an #LrgAirPulse
 * @angle: off its axis, in radians
 * @band: an octave band (lrg_air_band_frequency())
 *
 * Returns: how much of the pressure on the axis goes that way
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_pulse_get_gain (LrgAirPulse *self,
                               gfloat       angle,
                               guint        band);

/**
 * lrg_air_pulse_get_gains_to:
 * @self: an #LrgAirPulse
 * @point: (array fixed-size=3): a place
 * @out_gains: (out caller-allocates) (array fixed-size=8): one gain for each
 *   band
 *
 * lrg_air_pulse_get_gain() towards a place.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_pulse_get_gains_to (LrgAirPulse  *self,
                                 const gfloat *point,
                                 gfloat       *out_gains);

G_END_DECLS
