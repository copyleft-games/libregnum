/* lrg-trail.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/**
 * LRG_FIGHT_SYSTEM_TRACKING:
 *
 * The part `tracking`: creatures hear each step of a walker3d as loudly as it is, and what it
 * leaves is kept in an #LrgTrail that others can follow.
 *
 * Since: 0.56
 */
#define LRG_FIGHT_SYSTEM_TRACKING "tracking"

/**
 * LRG_TRAIL_MOST:
 *
 * How many prints are kept; the oldest go first.
 *
 * Since: 0.56
 */
#define LRG_TRAIL_MOST 4096

typedef struct _LrgTrailPrint LrgTrailPrint;

/**
 * LrgTrailPrint:
 * @number: of the print, from 1 on; a later one has a higher number
 * @who: who left it: any number but 0
 * @sole: what its shape is like; the same shoe has the same one
 * @at: (array fixed-size=3): m
 * @way: radians about the upright that the toes point, 0 along +X
 * @clear: how clear it was, 0 to 1
 * @fades: s in which half of that is gone
 * @time: s of the level when it was made
 *
 * One footprint, for who follows it; what is drawn is in the ground.
 *
 * Since: 0.56
 */
struct _LrgTrailPrint
{
	guint32 number;
	guint32 who;
	guint32 sole;
	gdouble at[3];
	gdouble way;
	gdouble clear;
	gdouble fades;
	gdouble time;
};

/**
 * lrg_trail_print_init:
 * @self: (out caller-allocates): a clear one, half of which is gone in an hour
 * @who: who left it
 * @sole: what its shape is like
 * @at: (array fixed-size=3): m
 * @time: s of the level
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
void lrg_trail_print_init (LrgTrailPrint *self,
                           guint32        who,
                           guint32        sole,
                           const gdouble *at,
                           gdouble        time);

#define LRG_TYPE_TRAIL (lrg_trail_get_type ())

/**
 * LrgTrail:
 *
 * All footprints of a level that somebody could follow.  An #LrgSimStateful.
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTrail, lrg_trail, LRG, TRAIL, GObject)

/**
 * lrg_trail_new:
 *
 * Returns: (transfer full): one without prints
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
LrgTrail * lrg_trail_new (void);

/**
 * lrg_trail_of:
 * @world: a level
 *
 * That of a level, which every walker3d adds to while `tracking` is on.
 *
 * Returns: (transfer none): the prints
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
LrgTrail * lrg_trail_of (LrgWorld3D *world);

/**
 * lrg_trail_add:
 * @self: an #LrgTrail
 * @print: what to keep; its number is given here
 *
 * Returns: its number, 0 when it was no print
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
guint32 lrg_trail_add (LrgTrail            *self,
                       const LrgTrailPrint *print);

/**
 * lrg_trail_get_clearness:
 * @print: a print
 * @now: s of the level
 *
 * Returns: how clear it still is, 0 to 1
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_trail_get_clearness (const LrgTrailPrint *print,
                                 gdouble              now);

/**
 * LrgTrailFunc:
 * @print: a print
 * @user_data: (closure): what was given with it
 *
 * Returns: whether somebody would follow that one
 *
 * Since: 0.56
 */
typedef gboolean (*LrgTrailFunc) (const LrgTrailPrint *print,
                                  gpointer             user_data);

/**
 * lrg_trail_find:
 * @self: an #LrgTrail
 * @at: (array fixed-size=3): where one looks for them, m
 * @reach: m that one sees them from
 * @now: s of the level
 * @wanted: (nullable) (scope call) (closure user_data): which ones count; %NULL for all
 * @user_data: for @wanted
 * @out: (out caller-allocates): the freshest of those that can still be seen
 *
 * A print is seen from as far as it is clear: from @reach while it is new.
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_trail_find (LrgTrail      *self,
                         const gdouble *at,
                         gdouble        reach,
                         gdouble        now,
                         LrgTrailFunc   wanted,
                         gpointer       user_data,
                         LrgTrailPrint *out);

/**
 * lrg_trail_follow:
 * @self: an #LrgTrail
 * @print: the one that one stands at
 * @reach: m to where one sees the next
 * @now: s of the level
 * @wanted: (nullable) (scope call) (closure user_data): which ones count; %NULL for all: then who
 *   wears the same shoes misleads them, themselves too
 * @user_data: for @wanted
 * @out: (out caller-allocates): the last of the same sole that can be seen from there
 *
 * Returns: %FALSE where the trail ends
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_trail_follow (LrgTrail            *self,
                           const LrgTrailPrint *print,
                           gdouble              reach,
                           gdouble              now,
                           LrgTrailFunc         wanted,
                           gpointer             user_data,
                           LrgTrailPrint       *out);

/**
 * lrg_trail_get_count:
 * @self: an #LrgTrail
 *
 * Returns: how many prints there are
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
guint lrg_trail_get_count (LrgTrail *self);

G_END_DECLS
