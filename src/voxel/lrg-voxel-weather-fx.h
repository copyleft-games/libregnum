/* lrg-voxel-weather-fx.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelWeatherFx - rain and snow falling around the eye (0.30). It
 * keeps a cylinder of streaks or flakes around the camera, falling with
 * the wind, stopping on the first block or fluid they reach, and only
 * where the column is open to the sky; it tells the game how much of the
 * sky around the eye is open (to muffle the rain's sound indoors). Purely
 * visual and client-side: nothing here changes the world.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-voxel-world.h"
#include "lrg-voxel-renderer.h"
#include "lrg-voxel-fluid-fx.h"

G_BEGIN_DECLS

/**
 * LrgVoxelPrecipitation:
 * @LRG_VOXEL_PRECIPITATION_NONE: nothing falls
 * @LRG_VOXEL_PRECIPITATION_RAIN: rain: fast thin streaks
 * @LRG_VOXEL_PRECIPITATION_SNOW: snow: slow drifting flakes
 *
 * What falls from the sky.
 *
 * Since: 0.30
 */
typedef enum
{
	LRG_VOXEL_PRECIPITATION_NONE,
	LRG_VOXEL_PRECIPITATION_RAIN,
	LRG_VOXEL_PRECIPITATION_SNOW
} LrgVoxelPrecipitation;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_precipitation_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VOXEL_PRECIPITATION (lrg_voxel_precipitation_get_type ())

#define LRG_TYPE_VOXEL_WEATHER_FX (lrg_voxel_weather_fx_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelWeatherFx, lrg_voxel_weather_fx, LRG, VOXEL_WEATHER_FX, GObject)

/**
 * lrg_voxel_weather_fx_new:
 * @world: (not nullable): the world it falls in (its blocks stop the
 *   rain)
 *
 * Creates the weather with nothing falling, a range of 16 voxels, room
 * for 4096 streaks or flakes, no wind, and seed 1.
 *
 * Returns: (transfer full): a new #LrgVoxelWeatherFx
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWeatherFx *
lrg_voxel_weather_fx_new (LrgVoxelWorld *world);

/**
 * lrg_voxel_weather_fx_get_world:
 * @self: an #LrgVoxelWeatherFx
 *
 * Returns: (transfer none): the world
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_voxel_weather_fx_get_world (LrgVoxelWeatherFx *self);

/**
 * lrg_voxel_weather_fx_set_seed:
 * @self: an #LrgVoxelWeatherFx
 * @seed: the random seed
 *
 * Restarts the random numbers that place every streak and flake, so the
 * same calls make the same weather.
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_weather_fx_set_seed (LrgVoxelWeatherFx *self,
                               guint64            seed);

/**
 * lrg_voxel_weather_fx_set_precipitation:
 * @self: an #LrgVoxelWeatherFx
 * @kind: what falls
 * @intensity: how hard, 0 (nothing) .. 1 (a downpour, a blizzard)
 *
 * Sets the weather. Streaks and flakes already falling keep falling; new
 * ones start at the top of the cylinder, so a shower comes and goes over
 * a second or two rather than at once.
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_weather_fx_set_precipitation (LrgVoxelWeatherFx     *self,
                                        LrgVoxelPrecipitation  kind,
                                        gfloat                 intensity);

/**
 * lrg_voxel_weather_fx_get_precipitation:
 * @self: an #LrgVoxelWeatherFx
 * @out_intensity: (out) (optional): how hard
 *
 * Returns: what falls
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelPrecipitation
lrg_voxel_weather_fx_get_precipitation (LrgVoxelWeatherFx *self,
                                        gfloat            *out_intensity);

/**
 * lrg_voxel_weather_fx_set_wind:
 * @self: an #LrgVoxelWeatherFx
 * @x: wind along X, voxels per second
 * @z: wind along Z, voxels per second
 *
 * Blows rain slanting and snow drifting. Values beyond ±40 are clamped.
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_weather_fx_set_wind (LrgVoxelWeatherFx *self,
                               gfloat             x,
                               gfloat             z);

/**
 * lrg_voxel_weather_fx_set_range:
 * @self: an #LrgVoxelWeatherFx
 * @range: the cylinder's radius around the eye, voxels (4 .. 64)
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_weather_fx_set_range (LrgVoxelWeatherFx *self,
                                gdouble            range);

/**
 * lrg_voxel_weather_fx_get_range:
 * @self: an #LrgVoxelWeatherFx
 *
 * Returns: the cylinder's radius, voxels
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_voxel_weather_fx_get_range (LrgVoxelWeatherFx *self);

/**
 * lrg_voxel_weather_fx_set_max_particles:
 * @self: an #LrgVoxelWeatherFx
 * @max: the most streaks or flakes at once at full intensity (0 turns
 *   the effect off)
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_weather_fx_set_max_particles (LrgVoxelWeatherFx *self,
                                        guint              max);

/**
 * lrg_voxel_weather_fx_get_max_particles:
 * @self: an #LrgVoxelWeatherFx
 *
 * Returns: the cap
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_weather_fx_get_max_particles (LrgVoxelWeatherFx *self);

/**
 * lrg_voxel_weather_fx_set_daylight:
 * @self: an #LrgVoxelWeatherFx
 * @daylight: how bright the sky is, 0 (night) .. 1 (noon)
 *
 * Streaks and flakes are shaded by the light of their cell: sky light
 * times this, or block light, whichever is brighter.
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_weather_fx_set_daylight (LrgVoxelWeatherFx *self,
                                   gfloat             daylight);

/**
 * lrg_voxel_weather_fx_set_fluid_fx:
 * @self: an #LrgVoxelWeatherFx
 * @fluid_fx: (nullable): splash effects for the same world
 *
 * Rain that lands on a fluid's surface now and then leaves a small ring
 * there through @fluid_fx (lrg_voxel_fluid_fx_ripple()).
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_weather_fx_set_fluid_fx (LrgVoxelWeatherFx *self,
                                   LrgVoxelFluidFx   *fluid_fx);

/**
 * lrg_voxel_weather_fx_update:
 * @self: an #LrgVoxelWeatherFx
 * @dt: seconds since the last update (more than 0.1 counts as 0.1)
 * @eye_x: voxel-space X of the eye
 * @eye_y: voxel-space Y of the eye
 * @eye_z: voxel-space Z of the eye
 *
 * Moves everything falling and starts new streaks or flakes at the top of
 * the cylinder over columns open to the sky, at a rate that keeps
 * max × intensity in the air. One that reaches a block (or a fluid's
 * surface) or leaves the cylinder is gone. Also measures how open the sky
 * is around the eye (lrg_voxel_weather_fx_get_exposure()).
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_weather_fx_update (LrgVoxelWeatherFx *self,
                             gfloat             dt,
                             gdouble            eye_x,
                             gdouble            eye_y,
                             gdouble            eye_z);

/**
 * lrg_voxel_weather_fx_draw:
 * @self: an #LrgVoxelWeatherFx
 * @renderer: (nullable): the renderer whose origin the world is drawn
 *   around (camera-relative rendering); %NULL draws around (0, 0, 0)
 *
 * Draws the rain as thin streaks along their fall and the snow as soft
 * flakes facing the camera, blended and without writing depth. Call it
 * inside the 3D mode after the world's transparent pass. Needs a window;
 * does nothing while nothing falls. Its texture is made on the first draw
 * in the current GL context: free the effect before that window closes.
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_weather_fx_draw (LrgVoxelWeatherFx *self,
                           LrgVoxelRenderer  *renderer);

/**
 * lrg_voxel_weather_fx_clear:
 * @self: an #LrgVoxelWeatherFx
 *
 * Removes everything falling (a new world, a teleport) and forgets which
 * columns are open.
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_weather_fx_clear (LrgVoxelWeatherFx *self);

/**
 * lrg_voxel_weather_fx_get_particle_count:
 * @self: an #LrgVoxelWeatherFx
 *
 * Returns: streaks or flakes in the air
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_weather_fx_get_particle_count (LrgVoxelWeatherFx *self);

/**
 * lrg_voxel_weather_fx_get_particle:
 * @self: an #LrgVoxelWeatherFx
 * @index: which, below lrg_voxel_weather_fx_get_particle_count()
 * @out_x: (out) (optional): voxel-space X
 * @out_y: (out) (optional): voxel-space Y
 * @out_z: (out) (optional): voxel-space Z
 *
 * Where one streak or flake is (tests, tools).
 *
 * Returns: whether @index was in range
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_weather_fx_get_particle (LrgVoxelWeatherFx *self,
                                   guint              index,
                                   gdouble           *out_x,
                                   gdouble           *out_y,
                                   gdouble           *out_z);

/**
 * lrg_voxel_weather_fx_get_landings:
 * @self: an #LrgVoxelWeatherFx
 *
 * Returns: how many streaks or flakes have landed on a block or a fluid
 *   since the effect was made (tests, and a game's own sound or puddles)
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_weather_fx_get_landings (LrgVoxelWeatherFx *self);

/**
 * lrg_voxel_weather_fx_get_exposure:
 * @self: an #LrgVoxelWeatherFx
 *
 * How much of the sky around the eye is open, measured by the last
 * update over the columns within a few voxels: 1 out in the open, near 0
 * deep inside a building or a cave. A game scales the rain's sound by it.
 *
 * Returns: 0 .. 1
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_weather_fx_get_exposure (LrgVoxelWeatherFx *self);

/**
 * lrg_voxel_weather_fx_is_sheltered:
 * @self: an #LrgVoxelWeatherFx
 *
 * Returns: whether something stands over the eye (as of the last update)
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_weather_fx_is_sheltered (LrgVoxelWeatherFx *self);

G_END_DECLS
