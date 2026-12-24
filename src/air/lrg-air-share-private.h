/* lrg-air-share-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One LrgAirGrid for everything in a level that asks for one: sound, wind and
 * gas, smoke, blasts.  Private.
 */

#pragma once

#include "../world3d/lrg-world3d.h"
#include "lrg-air-grid.h"

G_BEGIN_DECLS

typedef struct _AirShare AirShare;

/* The box of the level that LrgAirComponent says; NULL for none.  Everybody
 * who joins afterwards gets that one. */
G_GNUC_INTERNAL void         _lrg_air_share_set_box  (LrgWorld3D   *world,
                                                      const gfloat *min,
                                                      const gfloat *size,
                                                      gfloat        cell);

/* @cell, or as much larger as @size needs: a level of kilometres in cells of
 * centimetres would take all memory. */
G_GNUC_INTERNAL gfloat       _lrg_air_share_fit_cell (const gfloat *size,
                                                      gfloat        cell);

/* Every place of a box has to be a number, whatever moved its entity. */
G_GNUC_INTERNAL void         _lrg_air_share_tame_place (const gfloat *min,
                                                        gfloat       *out);

/* The grid of @world with cells of @cell (or _lrg_air_share_fit_cell()) that holds the box, made when there is
 * none; with @finer one with smaller cells will do.  Bodies that move by
 * themselves are not in it. */
G_GNUC_INTERNAL AirShare *   _lrg_air_share_join     (LrgWorld3D   *world,
                                                      const gfloat *min,
                                                      const gfloat *size,
                                                      gfloat        cell,
                                                      gboolean      finer);
/* For the gas in rooms.  Where an LrgBond joins it to liquid that is no part of the
 * place: it has a grid of its own then, in which pools are not solid. */
G_GNUC_INTERNAL void         _lrg_air_share_set_bonded (LrgWorld3D *world,
                                                      gboolean      bonded);
G_GNUC_INTERNAL AirShare *   _lrg_air_share_join_gas (LrgWorld3D   *world,
                                                      const gfloat *min,
                                                      const gfloat *size,
                                                      gfloat        cell);
/* Whether that has changed since it was joined. */
G_GNUC_INTERNAL gboolean     _lrg_air_share_is_stale (AirShare     *self);
G_GNUC_INTERNAL void         _lrg_air_share_leave    (AirShare     *self);
G_GNUC_INTERNAL LrgAirGrid * _lrg_air_share_get_grid (AirShare     *self);

/* Looks at the level: once for each moment of its fixed clock, however many
 * ask, or always with @now. */
G_GNUC_INTERNAL void         _lrg_air_share_sync     (AirShare     *self,
                                                      gboolean      now);

/* Whether another thread works out what changed and no step waits for it, but has
 * it two steps later: games, not films. */
G_GNUC_INTERNAL void         _lrg_air_share_set_live (LrgWorld3D   *world,
                                                      gboolean      live);
G_GNUC_INTERNAL gboolean     _lrg_air_share_is_live  (LrgWorld3D   *world);

/* Whether each step waits for everything, so that the same level goes the same way
 * each time: films. */
G_GNUC_INTERNAL void         _lrg_air_share_set_offline (LrgWorld3D *world,
                                                         gboolean    offline);
G_GNUC_INTERNAL gboolean     _lrg_air_share_is_offline (LrgWorld3D  *world);

/* Whether its grid has been made; before that there are no walls in it. */
G_GNUC_INTERNAL gboolean     _lrg_air_share_is_ready (AirShare     *self);

/* What the last call took, ms: 0 when it did nothing. */
G_GNUC_INTERNAL gdouble      _lrg_air_share_get_last (AirShare     *self);

/* Milliseconds that looking took since the last call. */
G_GNUC_INTERNAL gdouble      _lrg_air_share_take_cost (LrgWorld3D  *world);

/* A box of liquid that is deep enough to be a floor to the air. */
typedef struct
{
	gfloat min[3];
	gfloat max[3];
} AirPool;

/* All that @owner fills now (NULL for nothing any more), in every grid of
 * @world that is not @but.  Returns how many boxes came or went. */
G_GNUC_INTERNAL guint        _lrg_air_share_set_pools (LrgWorld3D    *world,
                                                       LrgAirGrid    *but,
                                                       gconstpointer  owner,
                                                       const AirPool *pools,
                                                       guint          n);

G_END_DECLS
