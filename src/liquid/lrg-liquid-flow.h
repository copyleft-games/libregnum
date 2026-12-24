/* lrg-liquid-flow.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidFlow: liquid that runs over the floors of an #LrgAirSnapshot, on
 * every storey: through doors and holes, over sills, down stairs, out of
 * windows, until it finds its level.  It solves the shallow water equations,
 * so a dam that breaks makes a wave, and it never makes or loses a drop.  It is
 * an #LrgLiquidField, so bodies float in it, are carried along and make waves.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../air/lrg-air-flow.h"
#include "../air/lrg-air-grid.h"
#include "../graphics/lrg-water-surface.h"
#include "../scene/lrg-mesh-data.h"
#include "lrg-liquid.h"
#include "lrg-liquid-field.h"

G_BEGIN_DECLS

typedef struct _LrgLiquidFall LrgLiquidFall;

/**
 * LrgLiquidFall:
 * @position: (array fixed-size=3): the middle of the edge it falls over
 * @velocity: (array fixed-size=3): there, m/s
 * @width: of the sheet, m
 * @height: from the edge to the liquid or ground below, m
 * @rate: m3/s
 *
 * Liquid that falls over an edge: from a stair, a sill, through a hole.
 *
 * Since: 0.36
 */
struct _LrgLiquidFall
{
	gfloat position[3];
	gfloat velocity[3];
	gfloat width;
	gfloat height;
	gfloat rate;
};

LRG_AVAILABLE_IN_ALL
GType lrg_liquid_fall_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIQUID_FALL (lrg_liquid_fall_get_type ())

/**
 * lrg_liquid_fall_copy:
 * @self: (nullable): a #LrgLiquidFall
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_liquid_fall_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidFall * lrg_liquid_fall_copy (const LrgLiquidFall *self);

/**
 * lrg_liquid_fall_free:
 * @self: (transfer full) (nullable): a #LrgLiquidFall
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_fall_free (LrgLiquidFall *self);

/**
 * LrgLiquidSpillFunc:
 * @fall: where and how it falls; its @rate is that of this step
 * @volume: m3
 * @user_data: what was given with the function
 *
 * Offers liquid that falls to somebody else, who gives it back with
 * lrg_liquid_flow_add_volume() where it lands.
 *
 * Returns: %TRUE when it was taken
 *
 * Since: 0.36
 */
typedef gboolean (*LrgLiquidSpillFunc) (const LrgLiquidFall *fall,
                                        gfloat               volume,
                                        gpointer             user_data);

#define LRG_TYPE_LIQUID_FLOW (lrg_liquid_flow_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLiquidFlow, lrg_liquid_flow, LRG, LIQUID_FLOW, GObject)

/**
 * lrg_liquid_flow_new:
 * @liquid: (nullable): what flows, %NULL for water
 * @snapshot: the place
 * @level: which cells of @snapshot are used, 0 to %LRG_AIR_N_LEVELS - 1; cells
 *   of 0.25 m are right for buildings
 * @min: (array fixed-size=3) (nullable): smallest corner of the part to work
 *   on, %NULL for all of it
 * @max: (array fixed-size=3) (nullable): its largest corner
 *
 * Creates dry floors.
 *
 * Returns: (transfer full): a new #LrgLiquidFlow
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidFlow * lrg_liquid_flow_new (const LrgLiquid *liquid,
                                     LrgAirSnapshot  *snapshot,
                                     guint            level,
                                     const gfloat    *min,
                                     const gfloat    *max);

/**
 * lrg_liquid_flow_set_snapshot:
 * @self: an #LrgLiquidFlow
 * @snapshot: the place as it is now, of the same grid
 *
 * Goes on in a place that changed: a wall broke, a door closed.  Only what
 * changed is looked at.  Liquid stays; what a new solid pushes out goes beside
 * it, and where a floor is gone it falls.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_flow_set_snapshot (LrgLiquidFlow  *self,
                                   LrgAirSnapshot *snapshot);

/**
 * lrg_liquid_flow_get_snapshot:
 * @self: an #LrgLiquidFlow
 *
 * Returns: (transfer none): the place it flows in
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirSnapshot * lrg_liquid_flow_get_snapshot (LrgLiquidFlow *self);

/**
 * lrg_liquid_flow_get_liquid:
 * @self: an #LrgLiquidFlow
 *
 * Returns: (transfer none): what flows
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgLiquid * lrg_liquid_flow_get_liquid (LrgLiquidFlow *self);

/**
 * lrg_liquid_flow_set_gravity:
 * @self: an #LrgLiquidFlow
 * @gravity: m/s2, 9.81 at first
 *
 * Sets how strongly it is pulled down.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_flow_set_gravity (LrgLiquidFlow *self,
                                  gfloat         gravity);

/**
 * lrg_liquid_flow_set_roughness:
 * @self: an #LrgLiquidFlow
 * @manning: Manning's n in s/m^(1/3): 0.010 glass, 0.012 wood and concrete
 *   (at first), 0.03 grass and gravel; 0 for no friction but viscosity
 *
 * Sets how much the floors slow it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_flow_set_roughness (LrgLiquidFlow *self,
                                    gfloat         manning);

/**
 * lrg_liquid_flow_set_outer_level:
 * @self: an #LrgLiquidFlow
 * @enabled: whether liquid stands beyond the open sides of the grid
 * @level: how high, world y
 *
 * A river or sea outside that comes in.  Without it liquid runs out over
 * the open sides and is gone.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_flow_set_outer_level (LrgLiquidFlow *self,
                                      gboolean       enabled,
                                      gfloat         level);

/**
 * lrg_liquid_flow_set_rain:
 * @self: an #LrgLiquidFlow
 * @rate: mm per hour, 0 for none: 5 is steady rain, 50 a downpour
 *
 * Rains on every floor under the open top of the grid.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_flow_set_rain (LrgLiquidFlow *self,
                               gfloat         rate);

/**
 * lrg_liquid_flow_set_wind:
 * @self: an #LrgLiquidFlow
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable):
 *   the wind at a point, or %NULL for none
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Lets the wind drag the surface along: lrg_air_flow_get_velocity() with an
 * #LrgAirFlow for one.  It is called on the thread of
 * lrg_liquid_flow_advance(), once for each wet cell and advance.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_flow_set_wind (LrgLiquidFlow      *self,
                               LrgAirVelocityFunc  func,
                               gpointer            user_data,
                               GDestroyNotify      destroy);

/**
 * lrg_liquid_flow_set_spill:
 * @self: an #LrgLiquidFlow
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable):
 *   is offered what falls, or %NULL for nobody
 * @min_height: only falls at least this high, in metres
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Hands falling liquid to something that shows it better, as
 * #LrgLiquidParticles does.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_flow_set_spill (LrgLiquidFlow      *self,
                                LrgLiquidSpillFunc  func,
                                gfloat              min_height,
                                gpointer            user_data,
                                GDestroyNotify      destroy);

/**
 * lrg_liquid_flow_add_volume:
 * @self: an #LrgLiquidFlow
 * @point: (array fixed-size=3): it lands on the first floor below
 * @radius: of the circle it goes to, in metres
 * @volume: m3; negative takes it away
 * @velocity: (array fixed-size=3) (nullable): that it brings along
 *
 * Pours liquid in at once.
 *
 * Returns: how much was added; less was taken when there was not enough, and
 *   0 when there is no floor
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_flow_add_volume (LrgLiquidFlow *self,
                                   const gfloat  *point,
                                   gfloat         radius,
                                   gfloat         volume,
                                   const gfloat  *velocity);

/**
 * lrg_liquid_flow_fill:
 * @self: an #LrgLiquidFlow
 * @point: (array fixed-size=3): somewhere in it
 * @surface: height of the still surface, world y
 *
 * Fills everything that is joined to @point below @surface: a bath, a cellar,
 * a pool.
 *
 * Returns: m3 added
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_flow_fill (LrgLiquidFlow *self,
                             const gfloat  *point,
                             gfloat         surface);

/**
 * lrg_liquid_flow_add_source:
 * @self: an #LrgLiquidFlow
 * @point: (array fixed-size=3): where
 * @radius: metres
 * @rate: m3/s; negative for a drain.  A tap gives 0.0002, a fire hose 0.01, a
 *   burst main 0.1
 * @velocity: (array fixed-size=3) (nullable): of what comes in
 *
 * Liquid that keeps coming.
 *
 * Returns: the number of the source
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_flow_add_source (LrgLiquidFlow *self,
                                  const gfloat  *point,
                                  gfloat         radius,
                                  gfloat         rate,
                                  const gfloat  *velocity);

/**
 * lrg_liquid_flow_set_source_rate:
 * @self: an #LrgLiquidFlow
 * @source: the number of a source
 * @rate: m3/s, 0 to close it
 *
 * Opens or closes the tap.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_flow_set_source_rate (LrgLiquidFlow *self,
                                      guint          source,
                                      gfloat         rate);

/**
 * lrg_liquid_flow_set_source_point:
 * @self: an #LrgLiquidFlow
 * @source: the number of a source
 * @point: (array fixed-size=3): where it is now
 *
 * Moves a tap or a drain, a hose in somebody's hand for example.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_flow_set_source_point (LrgLiquidFlow *self,
                                       guint          source,
                                       const gfloat  *point);

/**
 * lrg_liquid_flow_advance:
 * @self: an #LrgLiquidFlow
 * @dt: seconds
 *
 * Lets it flow, in as many steps as the waves need.  When everything has come
 * to rest this costs nothing.
 *
 * Returns: the number of steps
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_flow_advance (LrgLiquidFlow *self,
                               gfloat         dt);

/**
 * lrg_liquid_flow_is_still:
 * @self: an #LrgLiquidFlow
 *
 * Returns: %TRUE when nothing moves
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_flow_is_still (LrgLiquidFlow *self);

/**
 * lrg_liquid_flow_get_volume:
 * @self: an #LrgLiquidFlow
 *
 * Returns: m3 of liquid in the place, what bodies displace not counted
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_liquid_flow_get_volume (LrgLiquidFlow *self);

/**
 * lrg_liquid_flow_get_passed_volume:
 * @self: an #LrgLiquidFlow
 * @out_added: (out) (optional): m3 that came in by sources, rain, filling and
 *   from outside
 * @out_left: (out) (optional): m3 that ran out over open sides and into
 *   drains or was taken
 * @out_spilled: (out) (optional): m3 handed to the spill function
 *
 * The books: added - left - spilled is what is there.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_flow_get_passed_volume (LrgLiquidFlow *self,
                                        gdouble       *out_added,
                                        gdouble       *out_left,
                                        gdouble       *out_spilled);

/**
 * lrg_liquid_flow_get_n_wet:
 * @self: an #LrgLiquidFlow
 * @out_cells: (out) (optional): how many floor cells there are
 *
 * Returns: how many of them are wet
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_flow_get_n_wet (LrgLiquidFlow *self,
                                 guint         *out_cells);

/**
 * lrg_liquid_flow_get_falls:
 * @self: an #LrgLiquidFlow
 *
 * Where liquid fell over edges in the last lrg_liquid_flow_advance(), for
 * sound and spray.
 *
 * Returns: (transfer none) (element-type LrgLiquidFall): the falls; valid
 *   until the next call
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_liquid_flow_get_falls (LrgLiquidFlow *self);

/**
 * lrg_liquid_flow_update_surface:
 * @self: an #LrgLiquidFlow
 * @surface: draws it
 *
 * Gives the shape of the liquid, falls over edges too, to an
 * #LrgWaterSurface, as its moving mesh
 * (lrg_water_surface_set_moving_mesh()).  Call it when a frame is drawn; it
 * does nothing while the liquid is still.
 *
 * Returns: %TRUE when the mesh changed
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_flow_update_surface (LrgLiquidFlow   *self,
                                         LrgWaterSurface *surface);

/**
 * lrg_liquid_flow_create_mesh:
 * @self: an #LrgLiquidFlow
 *
 * The liquid as closed bodies, for the path tracer with a clear material.
 *
 * Returns: (transfer full) (nullable): the mesh, %NULL when all is dry
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_liquid_flow_create_mesh (LrgLiquidFlow *self);

/**
 * lrg_liquid_setup_surface:
 * @self: a liquid
 * @surface: draws it
 *
 * Gives a drawn surface the colour and clearness of the liquid.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_setup_surface (const LrgLiquid *self,
                               LrgWaterSurface *surface);

/**
 * lrg_liquid_wind_waves:
 * @surface: draws the water
 * @wind: (array fixed-size=3): velocity of the wind 10 m up, m/s
 * @fetch: metres of open water the wind has blown over
 * @seed: the same seed gives the same waves
 *
 * Gives a drawn surface the waves this wind makes: height and period of the
 * JONSWAP measurements (Hasselmann and others 1973), and the slope of the fine
 * ripples of Cox and Munk (1954).
 *
 * Returns: the significant wave height in metres
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_wind_waves (LrgWaterSurface *surface,
                              const gfloat    *wind,
                              gfloat           fetch,
                              guint32          seed);

G_END_DECLS
