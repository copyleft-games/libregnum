/* lrg-shot-profile.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgShotProfile: a gun and its cartridge as numbers, and the sounds that
 * follow from them.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-air-pulse.h"

G_BEGIN_DECLS

#define LRG_TYPE_SHOT_PROFILE (lrg_shot_profile_get_type ())

/**
 * LrgShotProfile:
 *
 * What a weapon sounds like, as measurable numbers: the pressure of its
 * muzzle blast, the bullet, the casing, the action.  Every number is a
 * property, so a profile is also a data file (`type: shot-profile`).  The
 * presets come from published measurements.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgShotProfile, lrg_shot_profile, LRG, SHOT_PROFILE, GObject)

/**
 * LrgShotCrack:
 * @position: (array fixed-size=3): the point of the flight the sound a
 *   listener gets left from
 * @delay: seconds from the bullet leaving the muzzle until it was there
 * @arrival: seconds from the bullet leaving the muzzle until the listener
 *   hears it
 * @distance: from @position to the listener in m
 * @miss: how far from the line of flight the listener is in m
 * @mach: speed of the bullet there, in speeds of sound
 * @peak: overpressure at the listener in Pa
 * @duration: from front to back of the N in s
 *
 * The shock wave of one bullet at one place.
 *
 * Since: 0.36
 */
typedef struct
{
	gfloat  position[3];
	gdouble delay;
	gdouble arrival;
	gdouble distance;
	gdouble miss;
	gdouble mach;
	gdouble peak;
	gdouble duration;
} LrgShotCrack;

LRG_AVAILABLE_IN_ALL
GType lrg_shot_crack_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SHOT_CRACK (lrg_shot_crack_get_type ())

/**
 * lrg_shot_crack_copy:
 * @self: an #LrgShotCrack
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgShotCrack * lrg_shot_crack_copy (const LrgShotCrack *self);

/**
 * lrg_shot_crack_free:
 * @self: (nullable): an #LrgShotCrack
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_shot_crack_free (LrgShotCrack *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgShotCrack, lrg_shot_crack_free)

/**
 * lrg_shot_profile_new:
 *
 * Returns: (transfer full): a 9 mm pistol
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgShotProfile * lrg_shot_profile_new (void);

/**
 * lrg_shot_profile_new_preset:
 * @name: one of lrg_shot_profile_list_presets()
 *
 * Returns: (transfer full) (nullable): a new profile, or %NULL for a name
 *   that is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgShotProfile * lrg_shot_profile_new_preset (const gchar *name);

/**
 * lrg_shot_profile_new_from_file:
 * @path: (type filename): a YAML file: `type: shot-profile` and properties;
 *   `preset` first, to begin with one
 * @error: (nullable): return location for a #GError
 *
 * A number out of its range, a word in its place, a preset there is none of
 * and another `type` are errors; a property there is none of is a warning.
 *
 * Returns: (transfer full) (nullable): the profile, or %NULL
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgShotProfile * lrg_shot_profile_new_from_file (const gchar  *path,
                                                 GError      **error);

/**
 * lrg_shot_profile_list_presets:
 *
 * Returns: (transfer none) (array zero-terminated=1): the names
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_shot_profile_list_presets (void);

/**
 * lrg_shot_profile_get:
 * @self: an #LrgShotProfile
 * @property: the name of one of its numbers, such as "bullet-speed"
 *
 * Returns: the value; 0 for a name it does not have
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_shot_profile_get (LrgShotProfile *self,
                              const gchar    *property);

/**
 * lrg_shot_profile_set:
 * @self: an #LrgShotProfile
 * @property: the name of one of its numbers
 * @value: the value, held to what the property allows
 *
 * Changes one number.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_shot_profile_set (LrgShotProfile *self,
                           const gchar    *property,
                           gdouble         value);

/**
 * lrg_shot_profile_make_muzzle:
 * @self: an #LrgShotProfile
 * @azimuth: radians off the line of fire
 * @shot: which shot; each is a little different, the same number the same
 * @out_n_samples: (out): how many samples
 *
 * The muzzle blast in the open, as the pressure 1 m away that the
 * measurements at 3 m stand for (spreading as 1/r).
 *
 * Returns: (transfer full) (array length=out_n_samples): pascal at
 *   %LRG_AIR_PULSE_RATE, the front at %LRG_AIR_PULSE_LEAD
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_shot_profile_make_muzzle (LrgShotProfile *self,
                                       gdouble         azimuth,
                                       guint           shot,
                                       guint          *out_n_samples);

/**
 * lrg_shot_profile_get_directivity:
 * @self: an #LrgShotProfile
 * @out_gains: (out caller-allocates) (array): %LRG_AIR_PULSE_ANGLES times
 *   %LRG_AIR_N_BANDS gains of the pressure against the line of fire
 *
 * How the muzzle blast goes round the shooter, for
 * lrg_air_pulse_set_directivity().
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_shot_profile_get_directivity (LrgShotProfile *self,
                                       gfloat         *out_gains);

/**
 * lrg_shot_profile_find_crack:
 * @self: an #LrgShotProfile
 * @muzzle: (array fixed-size=3): where the bullet leaves
 * @direction: (array fixed-size=3): its flight
 * @range: how far it flies in m, up to what it hits
 * @listener: (array fixed-size=3): where to hear it
 * @speed_of_sound: in m/s (lrg_air_speed_of_sound())
 * @out_crack: (out caller-allocates): the shock wave there
 *
 * The bullet slows down on its way.  There is no crack behind the cone, once
 * it is slower than sound, or past the end of its flight.
 *
 * Returns: whether the listener gets one
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_shot_profile_find_crack (LrgShotProfile *self,
                                      const gfloat   *muzzle,
                                      const gfloat   *direction,
                                      gdouble         range,
                                      const gfloat   *listener,
                                      gdouble         speed_of_sound,
                                      LrgShotCrack   *out_crack);

/**
 * lrg_shot_profile_make_crack:
 * @self: an #LrgShotProfile
 * @crack: from lrg_shot_profile_find_crack()
 * @out_n_samples: (out): how many samples
 *
 * The N wave, as the pressure 1 m from @crack's position that spreads as 1/r
 * to its peak at that listener.
 *
 * Returns: (transfer full) (array length=out_n_samples): pascal at
 *   %LRG_AIR_PULSE_RATE, the front at %LRG_AIR_PULSE_LEAD
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_shot_profile_make_crack (LrgShotProfile     *self,
                                      const LrgShotCrack *crack,
                                      guint              *out_n_samples);

/**
 * lrg_shot_profile_make_action:
 * @self: an #LrgShotProfile
 * @shot: which shot
 * @out_n_samples: (out): how many samples
 *
 * Slide or bolt: the stop at the back and the closing, as blows of its mass
 * at its speed.
 *
 * Returns: (transfer full) (nullable) (array length=out_n_samples): pascal
 *   1 m away, %NULL for a weapon without moving parts
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_shot_profile_make_action (LrgShotProfile *self,
                                       guint           shot,
                                       guint          *out_n_samples);

/**
 * lrg_shot_profile_make_sounds:
 * @self: an #LrgShotProfile
 * @muzzle: (array fixed-size=3): where the muzzle is
 * @direction: (array fixed-size=3): the line of fire
 * @range: how far the bullet flies in m
 * @listener: (array fixed-size=3) (nullable): where to hear the crack; %NULL
 *   leaves it out
 * @time: when the bullet leaves the muzzle
 * @shot: which shot
 *
 * All a shot is in one call: muzzle blast with its directivity, crack and
 * action.
 *
 * Returns: (transfer full) (element-type LrgAirPulse): the sounds
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_shot_profile_make_sounds (LrgShotProfile *self,
                                          const gfloat   *muzzle,
                                          const gfloat   *direction,
                                          gdouble         range,
                                          const gfloat   *listener,
                                          gdouble         time,
                                          guint           shot);

G_END_DECLS
