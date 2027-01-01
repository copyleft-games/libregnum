/* lrg-flame-level-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All flames of a level: what burns there, and the boxes that burn it.  Things of one kind
 * that stand near each other share a box; each box takes wind and solids from the level,
 * lights it, and hands its smoke and its heat to the smoke of the level's air.
 */

#pragma once

#include "../destruction/lrg-fire-system.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-flame-private.h"

G_BEGIN_DECLS

typedef struct _FlameLevel FlameLevel;

/* Something that burns, for one step */
typedef struct
{
	gconstpointer key;          /* the same thing has the same one */
	LrgFlameKind  kind;
	gfloat        at[3];
	gfloat        along[3];     /* half of its length, m; 0 for a round one */
	gfloat        radius;       /* m */
	gdouble       watts;
	gdouble       most;         /* W that it may have some time: what its box is made for */
	gfloat        cell;         /* m that it asks for, or 0 */
	gfloat        bright;
	gfloat        shine;        /* of the light that it throws on the level */
	gfloat        loud;         /* of its sound */
	gfloat        embers;       /* how many, 1 for as many as such a fire has */
	gboolean      own;          /* it has a fuel, not that of its kind */
	LrgFlameFuel  fuel;
	gdouble       rate;         /* kg/s of gas, of what smokes without a fire (fuel.heat is 0) */
	gfloat        span[3];      /* m, how large the box of that is; 0 for 10 x 4 x 10. One of a fire
	                             * that says so has it as well */
	gfloat        velocity[3];  /* m/s of the gas, when it blows */
	gboolean      blows;
	gboolean      unlit;        /* its gas comes out and does not burn */
} FlameGiver;

/* That of @world, made when there is none and @make */
G_GNUC_INTERNAL FlameLevel * _lrg_flame_level_of      (LrgWorld3D       *world,
                                                       gboolean          make);
/* Told by whoever burns in this step; the step itself follows with the first of the next one. */
G_GNUC_INTERNAL void         _lrg_flame_level_give    (FlameLevel       *self,
                                                       const FlameGiver *giver);
/* Whoever gives calls this first in each step, with a number of its own that begins at 0: the
 * first one whose turn comes again lets burn what was given in the step before. */
G_GNUC_INTERNAL void         _lrg_flame_level_turn    (FlameLevel       *self,
                                                       guint            *round,
                                                       gfloat            dt);
/* A charge of @tnt kg goes off at @at: gas that burns, as much of it as @shows says, and the wind
 * that it makes in the fires round it. */
G_GNUC_INTERNAL void         _lrg_flame_level_burst   (FlameLevel       *self,
                                                       const gfloat     *at,
                                                       gdouble           tnt,
                                                       gdouble           shows);
/* A bullet of @radius went from @from to @to in this step. */
G_GNUC_INTERNAL void         _lrg_flame_level_thread  (FlameLevel       *self,
                                                       const gfloat     *from,
                                                       const gfloat     *to,
                                                       gfloat            radius);
/* Everything that was given burns for @dt s. */
G_GNUC_INTERNAL void         _lrg_flame_level_step    (FlameLevel       *self,
                                                       gfloat            dt);
/* Whether flames can be worked out here; asks the first time */
G_GNUC_INTERNAL gboolean     _lrg_flame_level_works   (FlameLevel       *self);
/* Compiles what flames need, so that the first fire does not stop the game */
G_GNUC_INTERNAL gboolean     _lrg_flame_level_prewarm (FlameLevel       *self);
/* Whether a place lies in one of the boxes, so that nobody else draws fire there. */
G_GNUC_INTERNAL gboolean     _lrg_flame_level_has     (FlameLevel       *self,
                                                       const gfloat     *point);
/* Adds the #LrgFlame of each of its boxes to @out, which holds no references. */
G_GNUC_INTERNAL void         _lrg_flame_level_list    (FlameLevel       *self,
                                                       GPtrArray        *out);
/* Whether there is anything to draw, and the drawing, the farthest first. */
G_GNUC_INTERNAL gboolean     _lrg_flame_level_is_seen (FlameLevel       *self);
G_GNUC_INTERNAL gboolean     _lrg_flame_level_render  (FlameLevel       *self,
                                                       guint             depth_texture,
                                                       gint              width,
                                                       gint              height,
                                                       const gfloat     *eye,
                                                       const gfloat     *view,
                                                       const gfloat     *projection,
                                                       LrgLightSet      *lights,
                                                       const gfloat     *ambient,
                                                       GError          **error);
G_GNUC_INTERNAL guint        _lrg_flame_level_get_n_boxes (FlameLevel   *self);
G_GNUC_INTERNAL LrgFlame *   _lrg_flame_level_get_box (FlameLevel       *self,
                                                       guint             index);
/* The one that @key burns in, or NULL */
G_GNUC_INTERNAL LrgFlame *   _lrg_flame_level_find    (FlameLevel       *self,
                                                       gconstpointer     key);
/* Films and tests wait for the card. */
G_GNUC_INTERNAL gfloat       _lrg_flame_level_get_detail (FlameLevel *self);
/* 1 for all there is; less is coarser and cheaper.  Boxes that are there are made anew. */
G_GNUC_INTERNAL void         _lrg_flame_level_set_detail (FlameLevel *self,
                                                          gfloat      detail);
G_GNUC_INTERNAL void         _lrg_flame_level_set_offline (FlameLevel   *self,
                                                       gboolean          offline);
/* The switch `flames` for @thing: fires of an LrgFireSystem ask it. */
G_GNUC_INTERNAL gboolean     _lrg_flames_are_on       (GObject          *thing);
G_GNUC_INTERNAL void         _lrg_flame_systems_know  (void);

G_GNUC_INTERNAL void _lrg_smoke_veil_give (LrgWorld3D       *world,
                                           const FlameGiver *giver,
                                           gdouble           dt);

G_END_DECLS
