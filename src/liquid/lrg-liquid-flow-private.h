/* lrg-liquid-flow-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Several boxes of particles can take what falls out of one flow.  Not
 * installed.
 */

#pragma once

#include "../air/lrg-air-share-private.h"
#include "lrg-liquid-flow.h"

G_BEGIN_DECLS

/* Offers falls of at least @min_height to @func too, after those that came
 * before; one for each @user_data. */
G_GNUC_INTERNAL void _lrg_liquid_flow_add_taker    (LrgLiquidFlow      *self,
                                                    LrgLiquidSpillFunc  func,
                                                    gfloat              min_height,
                                                    gpointer            user_data);
G_GNUC_INTERNAL void _lrg_liquid_flow_remove_taker (LrgLiquidFlow      *self,
                                                    gpointer            user_data);

/* Volume that has its own warmth (K) and matter (kg/m3 of the flow's own
 * kinds), and what kinds these are. */
G_GNUC_INTERNAL gfloat _lrg_liquid_flow_add_loaded (LrgLiquidFlow *self,
                                                    const gfloat  *point,
                                                    gfloat         radius,
                                                    gfloat         volume,
                                                    const gfloat  *velocity,
                                                    gdouble        temperature,
                                                    const gdouble *matter);
G_GNUC_INTERNAL const LrgLiquidMatter * _lrg_liquid_flow_get_matter (LrgLiquidFlow *self,
                                                                     guint          number);
G_GNUC_INTERNAL gboolean _lrg_liquid_flow_is_warm (LrgLiquidFlow *self);

/* How many times it was advanced: whoever takes what falls can tell that it was
 * forgotten itself. */
G_GNUC_INTERNAL guint32 _lrg_liquid_flow_get_round (LrgLiquidFlow *self);

/* A source that is wider or points elsewhere, and one that is gone: its number
 * goes to the next that is added. */
G_GNUC_INTERNAL void _lrg_liquid_flow_shape_source (LrgLiquidFlow *self,
                                                    guint          source,
                                                    gfloat         radius,
                                                    const gfloat  *velocity);
G_GNUC_INTERNAL void _lrg_liquid_flow_drop_source  (LrgLiquidFlow *self,
                                                    guint          source);

/* Fills @out with AirPool: boxes of what is at least @least metres deep, its
 * surface in steps of @step, so that it changes seldom. */
G_GNUC_INTERNAL void _lrg_liquid_flow_find_pools   (LrgLiquidFlow      *self,
                                                    gdouble             least,
                                                    gdouble             step,
                                                    GArray             *out);

/* The pool at @point: all that hangs together there and is at least @least metres deep.
 * @mark is its lowest number, as long as nothing flows; its area in m2, its volume in m3. */
G_GNUC_INTERNAL gboolean _lrg_liquid_flow_get_pool (LrgLiquidFlow *self,
                                                    const gfloat  *point,
                                                    gdouble        least,
                                                    guint32       *mark,
                                                    gdouble       *area,
                                                    gdouble       *volume);

/* Air over the liquid that cannot get out as it likes: a room, a bell.  For
 * LrgBond.  Its pressure is found together with what flows, for the end of each step:
 * the less air there is the stiffer it is, and without any the liquid is held by the
 * walls. */
typedef struct
{
	gdouble excess;      /* Pa more than the air outside has at that height */
	gdouble pressure;    /* of it, absolute */
	gdouble volume;      /* m3 it takes at that */
	gdouble vacancy;     /* m3 that the liquid leaves it: about the same, and 0 or a little below
	                      * when the room is full */
	gdouble gamma;
	/* at the end of an advance */
	gdouble now;         /* the pressure, absolute */
	gdouble gained;      /* m3 of liquid that came to it */
	gdouble give;        /* m3/s that come in for each Pa less */
	gdouble left;        /* m3 of air at that pressure */
} LiquidPocket;

/* The number of the pocket the air at @point is in, from 1 on; 0 for the open. */
typedef guint (*LiquidPocketFunc) (const gfloat *point,
                                   guint32       mark,          /* of its column, see LiquidColumn */
                                   gpointer      data);

/* Hears what became of them, after every advance in which something flowed. */
typedef void (*LiquidPressedFunc) (const LiquidPocket *pockets,
                                   guint               n,
                                   gpointer            data);

/* For the next advance; 0 of them for none.  Pressure drives the liquid through
 * openings that are under it and have another pressure on their other side. */
G_GNUC_INTERNAL void _lrg_liquid_flow_set_pockets  (LrgLiquidFlow      *self,
                                                    LiquidPocketFunc    func,
                                                    LiquidPressedFunc   pressed,
                                                    gpointer            data,
                                                    const LiquidPocket *pockets,
                                                    guint               n);

typedef struct
{
	gfloat   point[3];   /* the middle of its surface */
	gfloat   floor;
	gdouble  area;       /* m2 */
	gdouble  volume;
	gdouble  sunk;       /* m3 of it that bodies there take and no liquid */
	gfloat   room;       /* metres from the floor to the ceiling */
	gboolean full;       /* up to the ceiling */
	guint32 *mark;       /* what the visitor wants to know of it next time: 0 at first and after it has
	                      * changed */
} LiquidColumn;

/* Returns how many m3 come to the column, less than 0 for what goes. */
typedef gdouble (*LiquidVisitFunc) (const LiquidColumn *column,
                                    gpointer            data);

/* All that is wet; in the order it became so. */
G_GNUC_INTERNAL void _lrg_liquid_flow_visit        (LrgLiquidFlow      *self,
                                                    LiquidVisitFunc     func,
                                                    gpointer            data);

/* Every floor there is, wet or not, as if it were full. */
G_GNUC_INTERNAL void _lrg_liquid_flow_visit_floors (LrgLiquidFlow      *self,
                                                    LiquidVisitFunc     func,
                                                    gpointer            data);

/* All marks are 0 again. */
G_GNUC_INTERNAL void _lrg_liquid_flow_clear_marks  (LrgLiquidFlow      *self);

/* lrg_liquid_flow_add_volume() in double precision. */
G_GNUC_INTERNAL gdouble _lrg_liquid_flow_exchange  (LrgLiquidFlow      *self,
                                                    const gfloat       *point,
                                                    gdouble             radius,
                                                    gdouble             volume,
                                                    const gfloat       *velocity);

/* The surface at a point, how high the liquid would rise in a pipe there, and
 * the m2 of its column. */
G_GNUC_INTERNAL gboolean _lrg_liquid_flow_get_head (LrgLiquidFlow      *self,
                                                    const gfloat       *point,
                                                    gdouble            *out_surface,
                                                    gdouble            *out_head,
                                                    gdouble            *out_area);

/* Where the liquid is full to a ceiling at a point: how high it would rise in a pipe to the
 * open, with the air that presses on it.  A body in it is wholly under water, whatever
 * height the ceiling has.  FALSE where it has a surface. */
G_GNUC_INTERNAL gboolean _lrg_liquid_flow_is_full  (LrgLiquidFlow      *self,
                                                    const gfloat       *point,
                                                    gfloat             *out_head);

/* Whether there is a wall for the flow at a point, or something else that its grid
 * has. */
G_GNUC_INTERNAL gboolean _lrg_liquid_flow_is_solid (LrgLiquidFlow      *self,
                                                    const gfloat       *point);

/* For saved games: every wet column, and back.  Text that is none changes
 * nothing and gives FALSE. */
G_GNUC_INTERNAL gchar *  _lrg_liquid_flow_to_text   (LrgLiquidFlow *self);
G_GNUC_INTERNAL gboolean _lrg_liquid_flow_from_text (LrgLiquidFlow *self,
                                                     const gchar   *text);

/* The mean speed of all the liquid on the floors, m/s. */
G_GNUC_INTERNAL gdouble  _lrg_liquid_flow_get_unrest   (LrgLiquidFlow *self);

/* lrg-liquid-component.c: likewise, when the component has a flow or gets
 * one. */
G_GNUC_INTERNAL gchar *  _lrg_liquid_component_save    (gpointer     component);
G_GNUC_INTERNAL void     _lrg_liquid_component_restore (gpointer     component,
                                                        const gchar *text);

G_END_DECLS
