/* lrg-ground-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-ground.h"
#include "lrg-ground-shape.h"
#include "lrg-ground-tool.h"

G_BEGIN_DECLS

/* A rectangle on the ground: its middle, where its length points, half its sides */
typedef struct
{
	gdouble x;
	gdouble z;
	gdouble c;
	gdouble s;
	gdouble half[2];
} LrgGroundPrint;

/* m, how high the ground would be at a place if @pressure stood on it over @foot */
G_GNUC_INTERNAL gdouble _lrg_ground_get_pressed (LrgGround            *self,
                                                 gdouble               x,
                                                 gdouble               z,
                                                 const LrgGroundPrint *foot,
                                                 gdouble               pressure);

/* Presses all of @strip as if @foot had stood everywhere in it; what goes out goes to its
 * long sides.  Returns J. */
G_GNUC_INTERNAL gdouble _lrg_ground_press_strip (LrgGround            *self,
                                                 const LrgGroundPrint *strip,
                                                 const LrgGroundPrint *foot,
                                                 gdouble               pressure);

/* Takes @thickness off the top within @from and lays it down within @to.  Returns kg. */
G_GNUC_INTERNAL gdouble _lrg_ground_throw (LrgGround            *self,
                                           const LrgGroundPrint *from,
                                           const LrgGroundPrint *to,
                                           gdouble               thickness);

/* Moves what lies above an edge from @back m behind its face: @room kg of it into the tool,
 * which @cut counts, the rest up to @reach m ahead, and what is higher than its face behind.
 * Returns kg. */
G_GNUC_INTERNAL gdouble _lrg_ground_shift (LrgGround           *self,
                                           const LrgGroundEdge *edge,
                                           gdouble              back,
                                           gdouble              reach,
                                           gdouble              room,
                                           LrgGroundCut        *cut);

/* Pa that hold it together at a density: what was dug has lost what held it, and gets it back
 * when it is pressed as tight as it was.  That it goes in a straight line is a guess. */
G_GNUC_INTERNAL gdouble _lrg_ground_soil_get_cohesion (const LrgGroundSoil *soil,
                                                       gdouble              density);

G_GNUC_INTERNAL gdouble _lrg_ground_get_gravity (LrgGround *self);

/* The soil at a height, G_MAXUINT: the firm floor.  @tight: how dense it is there, 1 as it is
 * by nature */
G_GNUC_INTERNAL guint _lrg_ground_get_soil_at_height (LrgGround *self,
                                                      gdouble    x,
                                                      gdouble    z,
                                                      gdouble    y,
                                                      gdouble   *tight);

/* The column that is nearest to a place */
G_GNUC_INTERNAL void _lrg_ground_find_column (LrgGround *self,
                                              gdouble    x,
                                              gdouble    z,
                                              gint      *column,
                                              gint      *row);

/* The tops of @n_x by @n_z columns, row by row */
G_GNUC_INTERNAL void _lrg_ground_get_tops (LrgGround *self,
                                           gint       x,
                                           gint       z,
                                           guint      n_x,
                                           guint      n_z,
                                           gfloat    *out);

/* The soil that is @depth below the top of the nearest column, G_MAXUINT: the firm floor */
G_GNUC_INTERNAL guint _lrg_ground_get_soil_at (LrgGround *self,
                                               gdouble    x,
                                               gdouble    z,
                                               gdouble    depth);

/* As lrg_ground_pour(), of something that breaks where it falls: ragged and uneven. */
G_GNUC_INTERNAL gdouble _lrg_ground_scatter (LrgGround *self,
                                             gdouble    x,
                                             gdouble    z,
                                             gdouble    radius,
                                             guint      soil,
                                             gdouble    mass);

/* Lowers the ground by a bowl, @depth in its middle and @volume (m3) in all.  Of what comes out
 * @pressed goes into the soil below while that gets no tighter than it can, @lip goes round it,
 * and the rest is taken off the books and added to @thrown (mg by soil).  @deepest: m that the
 * middle went down.  Returns m3 that are gone. */
G_GNUC_INTERNAL gdouble _lrg_ground_blow_out (LrgGround *self,
                                              gdouble    x,
                                              gdouble    z,
                                              gdouble    radius,
                                              gdouble    depth,
                                              gdouble    volume,
                                              gdouble    pressed,
                                              gdouble    lip,
                                              gint64    *thrown,
                                              gdouble   *deepest);

/* Loosens what lies above @y: @part of the way to what is dug, less to the edge.  Returns m
 * that the highest rose. */
G_GNUC_INTERNAL gdouble _lrg_ground_loosen (LrgGround *self,
                                            gdouble    x,
                                            gdouble    z,
                                            gdouble    radius,
                                            gdouble    y,
                                            gdouble    part);

/* The soil @depth below where @foot stands when it has pressed all that it presses with
 * @pressure: what a tread holds on to.  G_MAXUINT: the firm floor */
G_GNUC_INTERNAL guint _lrg_ground_get_soil_under (LrgGround            *self,
                                                  gdouble               x,
                                                  gdouble               z,
                                                  const LrgGroundPrint *foot,
                                                  gdouble               pressure,
                                                  gdouble               depth);

/* m: a layer that is thinner is not seen, but what lies below it */
#define LRG_GROUND_FILM (0.001f)

/* A column as it is drawn */
typedef struct
{
	gfloat height;          /* m */
	gfloat natural;         /* m, before anything touched it */
	gfloat density;         /* kg/m3 of the layer that is seen, 0: firm */
	gfloat thickness;       /* m of it */
	guint8 soil;            /* what it is, 255: firm; films do not count */
	guint8 below;           /* what lies below it, 255: firm */
	guint8 touched;         /* bit 0: something was done to it; 1: it is shown anyhow */
	guint8 spare;
} LrgGroundCell;

/* Looks at @n_x times @n_z columns from (@column, @row) on, row by row.  Makes no tile. */
G_GNUC_INTERNAL void _lrg_ground_read (LrgGround     *self,
                                       gint           column,
                                       gint           row,
                                       guint          n_x,
                                       guint          n_z,
                                       LrgGroundCell *cells);

/* Columns round a place are drawn although nothing was done to them: something lies in them
 * that has its own columns. */
G_GNUC_INTERNAL void _lrg_ground_show (LrgGround *self,
                                       gdouble    x,
                                       gdouble    z,
                                       gdouble    radius);

/* Columns from (@x0, @z0) to (@x1, @z1) whose nature has moved by more than @moved are as it is
 * now, whatever was done to them. */
G_GNUC_INTERNAL void _lrg_ground_renew (LrgGround *self,
                                        gdouble    x0,
                                        gdouble    z0,
                                        gdouble    x1,
                                        gdouble    z1,
                                        gdouble    moved);

/* What a tread holds on to that has pressed the ground with @foot and @pressure, by which it
 * stands @sunk lower, and reaches @lug below that; with what weather made of it.  Returns
 * whether it is soil, snow or ice; else it is the firm floor. */
G_GNUC_INTERNAL gboolean _lrg_ground_get_tread (LrgGround            *self,
                                                gdouble               x,
                                                gdouble               z,
                                                const LrgGroundPrint *foot,
                                                gdouble               pressure,
                                                gdouble               sunk,
                                                gdouble               lug,
                                                guint                *out_soil,
                                                LrgGroundSoil        *out);

/* The same for an edge at height @y in soil @which.  Returns whether there is such a soil. */
G_GNUC_INTERNAL gboolean _lrg_ground_get_cut (LrgGround     *self,
                                              gdouble        x,
                                              gdouble        z,
                                              gdouble        y,
                                              guint          which,
                                              LrgGroundSoil *out);

/* A place as weather made it, for drawing */
typedef struct
{
	gfloat water;           /* m above the ground */
	gfloat snow;            /* m */
	guint8 wet;             /* 255: full of water */
	guint8 frozen;          /* 255: hard frozen */
	guint8 ice;             /* mm of it on top, 255: that or more */
	guint8 spare;
} LrgGroundDampCell;

/* Looks at @n_x times @n_z columns from (@column, @row) on, row by row.  Makes no tile.
 * Returns whether there is weather; without it all are 0. */
G_GNUC_INTERNAL gboolean _lrg_ground_read_damp (LrgGround         *self,
                                                gint               column,
                                                gint               row,
                                                guint              n_x,
                                                guint              n_z,
                                                LrgGroundDampCell *cells);

/* As lrg_ground_set_shape() with a shape that is right, for an editor that looks at it: makes the
 * tiles where the shape before was another, so that what draws the ground sees them change. */
G_GNUC_INTERNAL gboolean _lrg_ground_change_shape (LrgGround *self, LrgGroundShape *shape, GError **error);
/* What is another than by nature.  Heights are of whole columns. */
typedef struct
{
	guint   columns;
	gdouble deepest;                /* m below its nature */
	gdouble highest;                /* m over it */
	gdouble gone;                   /* m3 that went down */
	gdouble risen;                  /* m3 that came up */
	gdouble low[2];                 /* m, where columns went down by 5 mm or more */
	gdouble high[2];                /* less than @low: none did */
} LrgGroundChange;

G_GNUC_INTERNAL void _lrg_ground_compare (LrgGround *self, LrgGroundChange *out);
/* Whether the nearest column was shaped */
G_GNUC_INTERNAL gboolean _lrg_ground_is_shaped (LrgGround *self, gdouble x, gdouble z);
/* What a tile takes */
G_GNUC_INTERNAL gsize _lrg_ground_get_tile_bytes (void);
/* kg of each soil in the columns that were shaped: by the cover, and as they are now */
G_GNUC_INTERNAL void _lrg_ground_weigh_shape (LrgGround *self, gdouble before[LRG_GROUND_SOILS], gdouble now[LRG_GROUND_SOILS]);

/* The same for ground that nothing touched, by the soil on top: a cell for each of the
 * LRG_GROUND_SOILS, and the last one is the firm floor when it is no soil. */
G_GNUC_INTERNAL gboolean _lrg_ground_read_field_damp (LrgGround         *self,
                                                      LrgGroundDampCell *cells);

/* How wet @soil is by nature, 0 to 1 */
G_GNUC_INTERNAL gfloat _lrg_ground_get_natural_wetness (LrgGround *self,
                                                        guint      soil);

/* Changes when that lies higher or lower by more than a millimetre of snow.  @out_rise is a
 * height that goes with it: only by how much it changes says something. */
G_GNUC_INTERNAL guint _lrg_ground_get_rise_revision (LrgGround *self,
                                                     gdouble   *out_rise);

/* Another number whenever untouched ground lies some millimetres higher or lower than it did,
 * from snow that fell or melted; 0 without weather */
G_GNUC_INTERNAL guint _lrg_ground_get_lift_revision (LrgGround *self);

/* Another number whenever anything in it is another */
G_GNUC_INTERNAL guint _lrg_ground_get_revision (LrgGround *self);

G_END_DECLS
