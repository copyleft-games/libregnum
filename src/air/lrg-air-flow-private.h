/* lrg-air-flow-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How detailed flow gets into the state, and a query that leaves out what a
 * body does to the air itself.
 */

#pragma once

#include "lrg-air-flow.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

#define AIR_NO_MOVER G_MAXUINT

/* A box of cells in which the flow is known in detail.  Counted references
 * (g_atomic_rc_box), never changes. */
typedef struct
{
	gfloat  origin[3];
	gfloat  h;
	gint    n[3];
	gfloat *data;              /* 5 a cell: velocity, kelvin (0: solid), smoke kg/m3 */
} AirDetail;

G_GNUC_INTERNAL void     _lrg_air_detail_unref    (AirDetail    *self);

/* Takes the reference. */
G_GNUC_INTERNAL void     _lrg_air_flow_set_detail (LrgAirFlow   *self,
                                                   gconstpointer owner,
                                                   AirDetail    *detail);

/* A copy of the numbers that @owner gave, or NULL. */
G_GNUC_INTERNAL gfloat * _lrg_air_flow_copy_detail (LrgAirFlow   *self,
                                                    gconstpointer owner);

/* Things that move: returns the radius. */
G_GNUC_INTERNAL guint    _lrg_air_state_get_n_movers (LrgAirState *self);
G_GNUC_INTERNAL gfloat   _lrg_air_state_get_mover (LrgAirState  *self,
                                                   guint         index,
                                                   gfloat       *out_center,
                                                   gfloat       *out_velocity);

/* As lrg_air_state_sample() without mover @skip; with @coarse without
 * details either, which is what surrounds them. */
G_GNUC_INTERNAL gboolean _lrg_air_state_sample    (LrgAirState  *self,
                                                   const gfloat *point,
                                                   guint         skip,
                                                   gboolean      coarse,
                                                   LrgAirSample *out);

/* lrg_air_flow_sample() without the detailed smoke of the level, which is for looks and may be
 * another one, or none, on the next machine: for all that decides something. */
G_GNUC_INTERNAL gboolean _lrg_air_flow_sample_coarse (LrgAirFlow   *self,
                                                      const gfloat *point,
                                                      LrgAirSample *out);

/* Pa outside at a height, without wind. */
G_GNUC_INTERNAL gdouble  _lrg_air_state_get_pressure_outside (LrgAirState *self,
                                                              gdouble      height);

/* lrg_air_flow_puff() for things that a blast has pushed already: only what is
 * soft, and people, feel it. */
G_GNUC_INTERNAL void     _lrg_air_flow_blast      (LrgAirFlow   *self,
                                                   const gfloat *point,
                                                   gfloat        radius,
                                                   gfloat        speed,
                                                   gfloat        duration);

/* Whoever has places with air of their own (hulls) says what is at a point in one:
 * lrg_air_flow_sample() asks first, in the thread of the level. */
typedef gboolean (*AirInsideFunc) (const gfloat *point,
                                   LrgAirSample *out,
                                   gpointer      data);
G_GNUC_INTERNAL void     _lrg_air_flow_set_inside_func (LrgAirFlow    *self,
                                                        AirInsideFunc  func,
                                                        gpointer       data);

/* What wind adds on a facade now, 0 in the calm. */
G_GNUC_INTERNAL gdouble  _lrg_air_flow_get_facade (LrgAirFlow   *self,
                                                   const gfloat *point,
                                                   const gfloat *normal);

/* lrg-air-follow.c: gives everything that follows its wind, once a step. */
G_GNUC_INTERNAL void     _lrg_air_follow_step     (LrgAirFlow   *self,
                                                   gfloat        dt);
/* Looks through a level for what is to follow. */
G_GNUC_INTERNAL void     _lrg_air_follow_world    (LrgAirFlow   *self,
                                                   LrgEntity3D  *root,
                                                   gboolean      follow);
/* All that a level led goes back to its own wind. */
G_GNUC_INTERNAL void     _lrg_air_follow_drop_level (LrgAirFlow *self);

G_END_DECLS
