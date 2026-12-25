/* lrg-sea.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSea: the waves of open water as measured spectra have them.  Wind, how far
 * and how long it has blown, depth and swell give a set of waves that travel at
 * their own speeds; their sum is one surface, one velocity and one pressure at
 * any point and depth, the same for whatever is drawn, floats, swims or sounds.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_SEA_MAX_WAVES:
 *
 * The most waves a sea is made of, swell included.
 *
 * Since: 0.36
 */
#define LRG_SEA_MAX_WAVES (128)

/**
 * LrgSeaSpectrum:
 * @LRG_SEA_SPECTRUM_JONSWAP: what grows with fetch and time (Hasselmann and
 *   others 1973), and Pierson and Moskowitz' sea once it is fully grown
 * @LRG_SEA_SPECTRUM_TMA: the same over a bottom that is felt (Bouws and others
 *   1985)
 * @LRG_SEA_SPECTRUM_PIERSON_MOSKOWITZ: always fully grown (1964)
 *
 * How the energy of a wind sea lies over the frequencies.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_SEA_SPECTRUM_JONSWAP,
	LRG_SEA_SPECTRUM_TMA,
	LRG_SEA_SPECTRUM_PIERSON_MOSKOWITZ
} LrgSeaSpectrum;

LRG_AVAILABLE_IN_ALL
GType lrg_sea_spectrum_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SEA_SPECTRUM (lrg_sea_spectrum_get_type ())

typedef struct _LrgSeaPoint LrgSeaPoint;

/**
 * LrgSeaPoint:
 * @surface: height of the surface above the point, world y
 * @head: the height still water would have to stand at for the pressure at the
 *   point; under a crest less than @surface, the deeper the less
 * @velocity: (array fixed-size=3): of the water, m/s; at the surface for a
 *   point above it
 * @acceleration: (array fixed-size=3): of the water, m/s2
 * @slope: (array fixed-size=2): of the surface, dy/dx and dy/dz
 * @fold: how much the surface is drawn together here: 1 flat, small at a sharp
 *   crest, below 0 it would fall over itself
 *
 * The sea at a point.
 *
 * Since: 0.36
 */
struct _LrgSeaPoint
{
	gfloat surface;
	gfloat head;
	gfloat velocity[3];
	gfloat acceleration[3];
	gfloat slope[2];
	gfloat fold;
};

LRG_AVAILABLE_IN_ALL
GType lrg_sea_point_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SEA_POINT (lrg_sea_point_get_type ())

/**
 * lrg_sea_point_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_sea_point_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSeaPoint * lrg_sea_point_copy (const LrgSeaPoint *self);

/**
 * lrg_sea_point_free:
 * @self: (nullable) (transfer full): an #LrgSeaPoint
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_point_free (LrgSeaPoint *self);

#define LRG_TYPE_SEA (lrg_sea_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSea, lrg_sea, LRG, SEA, GObject)

/**
 * lrg_sea_new:
 *
 * A flat, deep sea without wind.
 *
 * Returns: (transfer full): a new #LrgSea
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSea * lrg_sea_new (void);

/**
 * lrg_sea_set_wind:
 * @self: an #LrgSea
 * @x: m/s, 10 m above the water
 * @z: m/s
 *
 * The wind.  Waves that are there grow from now on, or die away; see
 * lrg_sea_settle() for those that have had the time.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_set_wind (LrgSea *self,
                       gfloat  x,
                       gfloat  z);

/**
 * lrg_sea_get_wind:
 * @self: an #LrgSea
 * @out_x: (out) (optional): m/s
 * @out_z: (out) (optional): m/s
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_get_wind (LrgSea *self,
                       gfloat *out_x,
                       gfloat *out_z);

/**
 * lrg_sea_set_fetch:
 * @self: an #LrgSea
 * @fetch: metres of open water upwind; a bay has some thousands, an ocean 1e6
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_set_fetch (LrgSea *self,
                        gfloat  fetch);

/**
 * lrg_sea_set_depth:
 * @self: an #LrgSea
 * @depth: metres to the bottom, the same everywhere
 *
 * What the waves know of the bottom: their length, their speed and how the
 * water moves below them.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_set_depth (LrgSea *self,
                        gfloat  depth);

/**
 * lrg_sea_get_depth:
 * @self: an #LrgSea
 *
 * Returns: metres
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sea_get_depth (LrgSea *self);

/**
 * lrg_sea_set_spectrum:
 * @self: an #LrgSea
 * @spectrum: which
 * @peakedness: gamma, how much higher than a fully grown sea's the peak is;
 *   3.3 was the mean of the North Sea
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_set_spectrum (LrgSea         *self,
                           LrgSeaSpectrum  spectrum,
                           gfloat          peakedness);

/**
 * lrg_sea_set_swell:
 * @self: an #LrgSea
 * @height: significant height, metres; 0 for none
 * @period: seconds from crest to crest
 * @x: the way it travels
 * @z: the way it travels
 *
 * Long waves of a storm that is elsewhere.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_set_swell (LrgSea *self,
                        gfloat  height,
                        gfloat  period,
                        gfloat  x,
                        gfloat  z);

/**
 * lrg_sea_set_level:
 * @self: an #LrgSea
 * @level: world y of the still water
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_set_level (LrgSea *self,
                        gfloat  level);

/**
 * lrg_sea_get_level:
 * @self: an #LrgSea
 *
 * Returns: world y of the still water
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sea_get_level (LrgSea *self);

/**
 * lrg_sea_set_n_waves:
 * @self: an #LrgSea
 * @n_waves: of the wind sea, 8 to 112
 * @shortest: metres; shorter waves are left to the ripples that are drawn
 *
 * Quality: 96 waves down to 1 m by default.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_set_n_waves (LrgSea *self,
                          guint   n_waves,
                          gfloat  shortest);

/**
 * lrg_sea_set_seed:
 * @self: an #LrgSea
 * @seed: the same seed gives the same sea
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_set_seed (LrgSea  *self,
                       guint32  seed);

/**
 * lrg_sea_set_growth:
 * @self: an #LrgSea
 * @factor: how much faster than in nature a sea grows and dies away, 1 by
 *   default.  A gale needs half a day for its waves.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_set_growth (LrgSea  *self,
                         gfloat   factor);

/**
 * lrg_sea_settle:
 * @self: an #LrgSea
 * @hours: how long the wind has blown, negative for as long as it takes
 *
 * Gives the sea at once the waves it has after that time.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_settle (LrgSea *self,
                     gfloat  hours);

/**
 * lrg_sea_advance:
 * @self: an #LrgSea
 * @dt: seconds
 *
 * Moves the waves on.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_advance (LrgSea  *self,
                      gdouble  dt);

/**
 * lrg_sea_get_height:
 * @self: an #LrgSea
 * @x: world x
 * @z: world z
 *
 * Returns: world y of the surface there
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sea_get_height (LrgSea *self,
                           gfloat  x,
                           gfloat  z);

/**
 * lrg_sea_sample:
 * @self: an #LrgSea
 * @point: (array fixed-size=3): a point in the world
 * @out: (out caller-allocates): the sea there
 *
 * Several threads may ask at a time while none moves or changes the sea.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_sample (LrgSea       *self,
                     const gfloat *point,
                     LrgSeaPoint  *out);

/**
 * lrg_sea_get_significant_height:
 * @self: an #LrgSea
 *
 * Returns: four times the standard deviation of the surface, metres; the mean of
 *   the highest third of the waves is about that
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sea_get_significant_height (LrgSea *self);

/**
 * lrg_sea_get_peak_period:
 * @self: an #LrgSea
 *
 * Returns: seconds, of the wind sea as it has grown so far; 0 without wind
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sea_get_peak_period (LrgSea *self);

/**
 * lrg_sea_get_whitecaps:
 * @self: an #LrgSea
 *
 * Returns: the share of the surface under foam (Monahan and O'Muircheartaigh
 *   1980), for the wind there is
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sea_get_whitecaps (LrgSea *self);

/**
 * lrg_sea_get_mean_square_slope:
 * @self: an #LrgSea
 * @out_waves: (out) (optional): the part of it that the waves of the sea have
 *
 * Returns: of the surface down to the smallest ripples (Cox and Munk 1954)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sea_get_mean_square_slope (LrgSea *self,
                                      gfloat *out_waves);

/**
 * lrg_sea_get_spectrum_at:
 * @self: an #LrgSea
 * @frequency: hertz
 *
 * Returns: the wind sea's spectrum as it has grown so far, m2/Hz
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sea_get_spectrum_at (LrgSea  *self,
                                 gdouble  frequency);

/**
 * lrg_sea_get_n_waves:
 * @self: an #LrgSea
 *
 * Returns: how many waves there are now
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sea_get_n_waves (LrgSea *self);

/**
 * lrg_sea_get_wave:
 * @self: an #LrgSea
 * @index: which
 * @out_direction: (out caller-allocates) (array fixed-size=2) (optional): the way it travels, x and z
 * @out_amplitude: (out) (optional): metres
 * @out_length: (out) (optional): metres
 * @out_frequency: (out) (optional): hertz
 *
 * Returns: %FALSE when there is no such wave
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sea_get_wave (LrgSea *self,
                           guint   index,
                           gfloat *out_direction,
                           gfloat *out_amplitude,
                           gfloat *out_length,
                           gfloat *out_frequency);

/**
 * lrg_sea_set_waves:
 * @self: an #LrgSea
 * @waves: (array length=n_floats): direction x and z, amplitude, length and
 *   phase in turns of each wave
 * @n_floats: five for each wave
 *
 * Waves of your own instead of a spectrum's: a wave tank, or a set that is always
 * the same.  Wind and swell do nothing any more, until lrg_sea_settle().
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_set_waves (LrgSea       *self,
                        const gfloat *waves,
                        gsize         n_floats);

/**
 * lrg_sea_wave_number:
 * @omega: radians a second
 * @depth: metres
 *
 * Returns: the wave number of waves of that frequency, radians a metre
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sea_wave_number (gdouble omega,
                             gdouble depth);

G_END_DECLS
