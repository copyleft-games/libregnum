/* lrg-air-smoke.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSmoke: air in detail, in a box that goes with the action: smoke that
 * rises, swirls round a corner and is drawn out through a window.  It runs on
 * the graphics card or on worker threads, takes the wind and the rooms of its
 * LrgAirFlow at its sides and openings, and what it finds counts in the
 * answers of that flow.
 *
 * docs/modules/air/smoke.org has the method, the checks and the costs.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../graphics/lrg-gpu-compute.h"
#include "../graphics/lrg-light-set.h"
#include "../destruction/lrg-fire-system.h"
#include "lrg-air-flow.h"
#include "lrg-air-wave.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_SMOKE (lrg_air_smoke_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirSmoke, lrg_air_smoke, LRG, AIR_SMOKE, GObject)

/**
 * lrg_air_smoke_new:
 * @flow: the air it is a part of; it needs a grid
 * @center: (array fixed-size=3): the middle of the box
 * @size: (array fixed-size=3): its size in metres, made up to multiples of 8
 *   cells, 256 along a side and 4 million in all at most
 * @level: 0 to 2: how large its cells are, those of that level of the grid
 * @backend: where it runs
 * @compute: (nullable): the graphics card to use, or %NULL for that of the
 *   window
 * @error: (nullable): return location for a #GError
 *
 * Makes a box of still air.  With %LRG_AIR_BACKEND_AUTO a software renderer is
 * not used: the processor does it faster by itself.
 *
 * Returns: (transfer full) (nullable): a new #LrgAirSmoke; %NULL without a
 *   grid, or with %LRG_AIR_BACKEND_GPU where there is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirSmoke * lrg_air_smoke_new (LrgAirFlow     *flow,
                                 const gfloat   *center,
                                 const gfloat   *size,
                                 guint           level,
                                 LrgAirBackend   backend,
                                 LrgGpuCompute  *compute,
                                 GError        **error);

/**
 * lrg_air_smoke_get_backend:
 * @self: an #LrgAirSmoke
 *
 * Returns: %LRG_AIR_BACKEND_CPU or %LRG_AIR_BACKEND_GPU
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirBackend lrg_air_smoke_get_backend (LrgAirSmoke *self);

/**
 * lrg_air_smoke_get_box:
 * @self: an #LrgAirSmoke
 * @out_min: (out caller-allocates) (array fixed-size=3): smallest corner
 * @out_max: (out caller-allocates) (array fixed-size=3): largest corner
 * @out_cell: (out) (optional): the edge of a cell in metres
 *
 * Where it is.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_smoke_get_box (LrgAirSmoke *self,
                            gfloat      *out_min,
                            gfloat      *out_max,
                            gfloat      *out_cell);

/**
 * lrg_air_smoke_set_center:
 * @self: an #LrgAirSmoke
 * @center: (array fixed-size=3): where the action is
 *
 * Lets the box go with it.  It moves in steps of 8 cells, once @center is more
 * than 8 away from its middle, and takes along what is in both places.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_smoke_set_center (LrgAirSmoke  *self,
                               const gfloat *center);

/**
 * lrg_air_smoke_add_source:
 * @self: an #LrgAirSmoke
 * @point: (array fixed-size=3): the middle of it
 * @radius: metres
 * @velocity: (array fixed-size=3) (nullable): m/s it comes out with, %NULL for
 *   a source that only lets go
 * @smoke: kg/s of soot; a smoke grenade gives 0.002
 * @watts: heat that goes into the air
 *
 * A chimney, a burning thing, a vent.  The room it is in gets the same.
 *
 * Returns: its id
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_smoke_add_source (LrgAirSmoke  *self,
                                const gfloat *point,
                                gfloat        radius,
                                const gfloat *velocity,
                                gfloat        smoke,
                                gfloat        watts);

/**
 * lrg_air_smoke_set_source:
 * @self: an #LrgAirSmoke
 * @source: the id of a source
 * @point: (array fixed-size=3): the middle of it
 * @smoke: kg/s of soot
 * @watts: heat
 *
 * Changes a source.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_smoke_set_source (LrgAirSmoke  *self,
                               guint         source,
                               const gfloat *point,
                               gfloat        smoke,
                               gfloat        watts);

/**
 * lrg_air_smoke_remove_source:
 * @self: an #LrgAirSmoke
 * @source: the id of a source
 *
 * Takes it away.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_smoke_remove_source (LrgAirSmoke *self,
                                  guint        source);

/**
 * lrg_air_smoke_puff:
 * @self: an #LrgAirSmoke
 * @point: (array fixed-size=3): the middle of it
 * @radius: metres
 * @velocity: (array fixed-size=3) (nullable): m/s it begins with
 * @smoke: kg of soot: 2e-5 for the shot of a rifle, 0.05 for a charge of 1 kg
 * @joules: heat that goes into the air
 *
 * Smoke that is there at once: a muzzle, a blast.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_smoke_puff (LrgAirSmoke  *self,
                         const gfloat *point,
                         gfloat        radius,
                         const gfloat *velocity,
                         gfloat        smoke,
                         gfloat        joules);

/**
 * lrg_air_smoke_burst:
 * @self: an #LrgAirSmoke
 * @point: (array fixed-size=3): the middle of it
 * @radius: metres
 * @volume: m3 that come into being there; below 0 so much goes
 * @seconds: for how long
 *
 * Gas that swells pushes the smoke round it away, and thins that within.  A kg of TNT makes a ball
 * of 22 m3, of which 3 are left when it has cooled.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_smoke_burst (LrgAirSmoke  *self,
                          const gfloat *point,
                          gfloat        radius,
                          gfloat        volume,
                          gfloat        seconds);

/**
 * lrg_air_smoke_wake:
 * @self: an #LrgAirSmoke
 * @from: (array fixed-size=3): where it came from in this step
 * @to: (array fixed-size=3): and where it is
 * @radius: metres, of the bullet
 *
 * Something small and fast went through the smoke: it leaves a clear thread that twists, gets
 * wider and closes within a second or so.  That is finer than the cells of the box, so it is
 * drawn into them; the air that it drags along is in the flow.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_smoke_wake (LrgAirSmoke  *self,
                         const gfloat *from,
                         const gfloat *to,
                         gfloat        radius);

/**
 * lrg_air_smoke_get_n_wakes:
 * @self: an #LrgAirSmoke
 *
 * Returns: how many threads there still are
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_smoke_get_n_wakes (LrgAirSmoke *self);

/**
 * lrg_air_smoke_set_fire:
 * @self: an #LrgAirSmoke
 * @fire: (nullable): a fire
 * @watts: heat of each cell that burns
 * @smoke: kg/s of soot of each cell that burns
 *
 * Every cell that burns becomes a source.  The rooms get their part through
 * lrg_air_flow_add_fire().
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_smoke_set_fire (LrgAirSmoke   *self,
                             LrgFireSystem *fire,
                             gfloat         watts,
                             gfloat         smoke);

/**
 * lrg_air_smoke_step:
 * @self: an #LrgAirSmoke
 * @dt: seconds, at most 0.1
 *
 * Goes on in time.  Call it after lrg_air_flow_step(); on the graphics card
 * from the thread that draws.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_smoke_step (LrgAirSmoke *self,
                         gfloat       dt);

/**
 * lrg_air_smoke_finish:
 * @self: an #LrgAirSmoke
 *
 * Waits for the graphics card, so that the numbers of the last step can be
 * read and a render comes out the same every time.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_smoke_finish (LrgAirSmoke *self);

/**
 * lrg_air_smoke_read:
 * @self: an #LrgAirSmoke
 * @n_cells: (out caller-allocates) (array fixed-size=3): cells along x, y, z
 *
 * All of it, x first: velocity in m/s (3), temperature in kelvin, soot in
 * kg/m3; waits for the graphics card.
 *
 * Returns: (transfer full) (array): 5 numbers a cell, freed with g_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_air_smoke_read (LrgAirSmoke *self,
                             guint       *n_cells);

/**
 * lrg_air_smoke_get_time:
 * @self: an #LrgAirSmoke
 *
 * Returns: milliseconds that the last steps took: of the graphics card when
 *   lrg_gpu_compute_set_timing() is on, else of the calling thread
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_smoke_get_time (LrgAirSmoke *self);

/**
 * lrg_air_smoke_set_look:
 * @self: an #LrgAirSmoke
 * @r: colour that it scatters, linear: 0.9 for white smoke, 0.25 for soot
 * @g: green
 * @b: blue
 * @steps: samples along a line of sight, 16 to 128
 *
 * How it is drawn.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_smoke_set_look (LrgAirSmoke *self,
                             gfloat       r,
                             gfloat       g,
                             gfloat       b,
                             guint        steps);

/**
 * lrg_air_smoke_render:
 * @self: an #LrgAirSmoke
 * @depth_texture: GL id of the scene's depth
 * @width: of the image in pixels
 * @height: of the image
 * @view: (array fixed-size=16): view matrix, column-major
 * @projection: (array fixed-size=16): projection matrix
 * @lights: (nullable): the sun with its shadows
 * @ambient: (array fixed-size=3): light from all round, linear
 * @error: (nullable): return location for a #GError
 *
 * Blends the smoke over the image that is bound, up to the surfaces of
 * @depth_texture.  #LrgWorld3DRenderer does it by itself for the smoke of an
 * #LrgAirFlowComponent.
 *
 * Returns: %FALSE when it could not
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_smoke_render (LrgAirSmoke   *self,
                               guint          depth_texture,
                               gint           width,
                               gint           height,
                               const gfloat  *view,
                               const gfloat  *projection,
                               LrgLightSet   *lights,
                               const gfloat  *ambient,
                               GError       **error);

G_END_DECLS
