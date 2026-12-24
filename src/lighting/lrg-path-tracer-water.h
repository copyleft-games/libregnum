/* lrg-path-tracer-water.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPathTracerWater - a body of water for LrgPathTracer: a level surface
 * (without end, or a rectangle) displaced by waves and ripples, refracting
 * and reflecting with the exact Fresnel terms, absorbing light with depth
 * and showing its own colour where it is deep.  The waves are described,
 * not modelled: single waves, a random spectrum, the waves of an
 * LrgWaterSurface at one moment, and rings that spread from a point.
 *
 * It is a plain description; rendering copies it when it starts.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../graphics/lrg-water-surface.h"

G_BEGIN_DECLS

/**
 * LRG_PATH_TRACER_WATER_MAX_WAVES:
 *
 * Most waves one #LrgPathTracerWater sums.
 *
 * Since: 0.34
 */
#define LRG_PATH_TRACER_WATER_MAX_WAVES (256)

#define LRG_TYPE_PATH_TRACER_WATER (lrg_path_tracer_water_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPathTracerWater, lrg_path_tracer_water, LRG, PATH_TRACER_WATER, GObject)

/**
 * lrg_path_tracer_water_new:
 * @level: the height (world Y) of the still surface
 *
 * Creates endless, clear, flat water without a floor.
 *
 * Returns: (transfer full): a new #LrgPathTracerWater
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPathTracerWater * lrg_path_tracer_water_new (gfloat level);

/**
 * lrg_path_tracer_water_get_level:
 * @self: an #LrgPathTracerWater
 *
 * Returns: the height of the still surface
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_path_tracer_water_get_level (LrgPathTracerWater *self);

/**
 * lrg_path_tracer_water_set_level:
 * @self: an #LrgPathTracerWater
 * @level: the height (world Y) of the still surface
 *
 * Sets #LrgPathTracerWater:level.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_water_set_level (LrgPathTracerWater *self,
                                      gfloat              level);

/**
 * lrg_path_tracer_water_set_bounds:
 * @self: an #LrgPathTracerWater
 * @min_x: smallest X
 * @min_z: smallest Z
 * @max_x: largest X
 * @max_z: largest Z
 *
 * Limits the water to a rectangle, which geometry (a basin, a shore)
 * should enclose: the sides are open and have no surface of their own.
 * Light passes them straight and is dimmed by the water between them.
 * An empty rectangle makes the water endless again.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_water_set_bounds (LrgPathTracerWater *self,
                                       gfloat              min_x,
                                       gfloat              min_z,
                                       gfloat              max_x,
                                       gfloat              max_z);

/**
 * lrg_path_tracer_water_get_bounds:
 * @self: an #LrgPathTracerWater
 * @out_bounds: (out caller-allocates) (array fixed-size=4): min x, min z,
 *   max x, max z (zeros for endless water)
 *
 * Returns: %TRUE when the water has bounds
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_path_tracer_water_get_bounds (LrgPathTracerWater *self,
                                           gfloat             *out_bounds);

/**
 * lrg_path_tracer_water_set_color:
 * @self: an #LrgPathTracerWater
 * @color: (array fixed-size=3): the display colour white light has left
 *   after @distance in the water
 * @distance: that distance in world units; 0 = perfectly clear
 * @deep: (array fixed-size=3) (nullable): the display colour bottomless
 *   water shows (light scattered back), or %NULL for black
 *
 * Sets how the water absorbs and scatters light.  The scattered light is
 * an approximation: @deep times the light that arrives from above,
 * without shadows.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_water_set_color (LrgPathTracerWater *self,
                                      const gfloat       *color,
                                      gfloat              distance,
                                      const gfloat       *deep);

/**
 * lrg_path_tracer_water_set_floor:
 * @self: an #LrgPathTracerWater
 * @depth: the depth of a flat floor below the level; 0 = no floor
 * @color: (array fixed-size=3) (nullable): its display colour (%NULL = a
 *   sandy brown)
 *
 * Adds a matt floor as wide as the water.  Any geometry may lie in the
 * water as well.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_water_set_floor (LrgPathTracerWater *self,
                                      gfloat              depth,
                                      const gfloat       *color);

/**
 * lrg_path_tracer_water_add_wave:
 * @self: an #LrgPathTracerWater
 * @wave: the wave: direction, amplitude, wavelength, speed, steepness
 * @phase: its phase at time 0, in radians
 *
 * Adds one Gerstner wave (the formula of
 * lrg_water_surface_evaluate()).
 *
 * Returns: %FALSE when the wave is invalid or there are
 *   %LRG_PATH_TRACER_WATER_MAX_WAVES already
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_path_tracer_water_add_wave (LrgPathTracerWater *self,
                                         const LrgWaterWave *wave,
                                         gfloat              phase);

/**
 * lrg_path_tracer_water_add_random_waves:
 * @self: an #LrgPathTracerWater
 * @count: how many waves
 * @min_wavelength: the shortest, in world units
 * @max_wavelength: the longest
 * @height: the amplitude of a wave of @max_wavelength; shorter waves are
 *   lower in proportion
 * @direction: the wind direction in degrees (0 = +X, 90 = +Z)
 * @spread: how far wave directions stray from it, in degrees (standard
 *   deviation)
 * @seed: the same seed gives the same waves
 *
 * Adds a random sea: wavelengths spread evenly over the octaves, speeds
 * of deep water in metres and seconds.
 *
 * Returns: the number of waves added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_water_add_random_waves (LrgPathTracerWater *self,
                                              guint               count,
                                              gfloat              min_wavelength,
                                              gfloat              max_wavelength,
                                              gfloat              height,
                                              gfloat              direction,
                                              gfloat              spread,
                                              guint               seed);

/**
 * lrg_path_tracer_water_add_surface_waves:
 * @self: an #LrgPathTracerWater
 * @surface: the real-time water
 *
 * Adds the waves of @surface, the extra ones too, with its wave scale, so that the picture
 * shows the water the game draws.  An origin set with
 * lrg_water_surface_set_origin() is not taken over.
 *
 * Returns: the number of waves added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_water_add_surface_waves (LrgPathTracerWater *self,
                                               LrgWaterSurface    *surface);

/**
 * lrg_path_tracer_water_add_ripple:
 * @self: an #LrgPathTracerWater
 * @x: centre X
 * @z: centre Z
 * @radius: where the rings begin (the size of what floats there)
 * @amplitude: the height of the first ring
 * @wavelength: ring to ring
 * @fade: the distance over which the rings lose 63 % of their height
 *
 * Adds rings that spread from a floating or dipping object.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_water_add_ripple (LrgPathTracerWater *self,
                                       gfloat              x,
                                       gfloat              z,
                                       gfloat              radius,
                                       gfloat              amplitude,
                                       gfloat              wavelength,
                                       gfloat              fade);

/**
 * lrg_path_tracer_water_clear_waves:
 * @self: an #LrgPathTracerWater
 *
 * Removes every wave and ripple.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_water_clear_waves (LrgPathTracerWater *self);

/**
 * lrg_path_tracer_water_get_n_waves:
 * @self: an #LrgPathTracerWater
 *
 * Returns: the number of waves (ripples not counted)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_water_get_n_waves (LrgPathTracerWater *self);

/**
 * lrg_path_tracer_water_evaluate:
 * @self: an #LrgPathTracerWater
 * @x: world X
 * @z: world Z
 * @out_height: (out) (optional): the height of the surface there (world Y)
 * @out_normal: (out caller-allocates) (array fixed-size=3) (optional): its
 *   unit normal
 *
 * Evaluates the rendered surface, to place floating things.  The first
 * call after a change prepares the wave table.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_water_evaluate (LrgPathTracerWater *self,
                                     gfloat              x,
                                     gfloat              z,
                                     gfloat             *out_height,
                                     gfloat             *out_normal);

G_END_DECLS
