/* lrg-drive-line.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDriveLine: the way that somebody drives, how wide it is, how it bends, and how fast
 * it can be driven.
 *
 * docs/modules/automotive/ai.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../vehicle/lrg-road.h"

G_BEGIN_DECLS

/**
 * LrgDriveLineError:
 * @LRG_DRIVE_LINE_ERROR_POINTS: too few points, two of them on one another, or one that is
 *   no place
 * @LRG_DRIVE_LINE_ERROR_BOUNDS: a width, a length or a speed that cannot be
 *
 * Since: 0.50
 */
typedef enum
{
	LRG_DRIVE_LINE_ERROR_POINTS,
	LRG_DRIVE_LINE_ERROR_BOUNDS
} LrgDriveLineError;

#define LRG_DRIVE_LINE_ERROR (lrg_drive_line_error_quark ())
LRG_AVAILABLE_IN_ALL
GQuark lrg_drive_line_error_quark (void);

typedef struct _LrgDriveLinePoint LrgDriveLinePoint;

/**
 * LrgDriveLinePoint:
 * @distance: m from its beginning
 * @position: (array fixed-size=3): m
 * @way: (array fixed-size=3): which way it goes there, 1 long and level
 * @bend: 1/m, one over the radius of its bend: more than 0 to the right, 0 straight on
 * @width: m that can be driven on, half of it to each side
 * @speed: m/s to go there, see lrg_drive_line_plan(); 0 before that
 *
 * One place on a line.
 *
 * Since: 0.50
 */
struct _LrgDriveLinePoint
{
	gdouble distance;
	gdouble position[3];
	gdouble way[3];
	gdouble bend;
	gdouble width;
	gdouble speed;
};

#define LRG_TYPE_DRIVE_LINE (lrg_drive_line_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDriveLine, lrg_drive_line, LRG, DRIVE_LINE, GObject)

/**
 * lrg_drive_line_new:
 * @points: (array length=n_floats): x, y and z of each point, in the order they are driven
 * @n_floats: how many numbers there are: 3 for each point, 2 points at least, and 3 for a
 *   closed line
 * @closed: whether it goes from the last point to the first again
 * @width: m that can be driven on, 0.5 to 1000
 * @error: (nullable): return location for a #GError
 *
 * A line that goes round through all points.
 *
 * Returns: (transfer full) (nullable): a new #LrgDriveLine
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgDriveLine * lrg_drive_line_new (const gfloat  *points,
                                   gsize          n_floats,
                                   gboolean       closed,
                                   gdouble        width,
                                   GError       **error);

/**
 * lrg_drive_line_new_from_road:
 * @road: a road, with the widths and the speed limits of its points
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgDriveLine along its middle
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgDriveLine * lrg_drive_line_new_from_road (const LrgRoad  *road,
                                             GError        **error);

/**
 * lrg_drive_line_copy:
 * @self: an #LrgDriveLine
 *
 * Returns: (transfer full): the same line, with a plan of its own
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgDriveLine * lrg_drive_line_copy (LrgDriveLine *self);

/**
 * lrg_drive_line_new_racing:
 * @self: an #LrgDriveLine, the middle of a course
 * @margin: m that the line keeps from each edge: half of the car and something for safety
 *
 * The same course with as little bend as fits: out, in at the apex, and out again. Where
 * the course is narrower than twice @margin the line stays in its middle. Its limits go
 * along; plan its speed anew.
 *
 * Returns: (transfer full): a new #LrgDriveLine
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgDriveLine * lrg_drive_line_new_racing (LrgDriveLine *self,
                                          gdouble       margin);

/**
 * lrg_drive_line_new_beside:
 * @self: an #LrgDriveLine
 * @right: m to the right of it, less than 0 for the left
 *
 * A lane of a road.
 *
 * Returns: (transfer full): a new #LrgDriveLine
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgDriveLine * lrg_drive_line_new_beside (LrgDriveLine *self,
                                          gdouble       right);

/**
 * lrg_drive_line_get_length:
 * @self: an #LrgDriveLine
 *
 * Returns: m
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_drive_line_get_length (LrgDriveLine *self);

/**
 * lrg_drive_line_get_closed:
 * @self: an #LrgDriveLine
 *
 * Returns: whether it has no end
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_line_get_closed (LrgDriveLine *self);

/**
 * lrg_drive_line_sample:
 * @self: an #LrgDriveLine
 * @distance: m from its beginning; on a closed line it goes on round and round, on another
 *   one what is beyond an end counts as the end
 * @out: (out caller-allocates): what is there
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_drive_line_sample (LrgDriveLine      *self,
                            gdouble            distance,
                            LrgDriveLinePoint *out);

/**
 * lrg_drive_line_find:
 * @self: an #LrgDriveLine
 * @x: m
 * @z: m
 * @last: m, where it was a moment ago: only what is within 25 m of that is looked at, so a
 *   line may cross itself; less than 0: anywhere
 * @right: (out) (optional): m that the place is to the right of the line
 *
 * Returns: m from its beginning to its place next to @x and @z
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_drive_line_find (LrgDriveLine *self,
                             gdouble       x,
                             gdouble       z,
                             gdouble       last,
                             gdouble      *right);

/**
 * lrg_drive_line_limit:
 * @self: an #LrgDriveLine
 * @from: m
 * @to: m; on a closed line it may lie before @from: then it goes over the beginning
 * @speed: m/s at most, more than 0
 *
 * A limit for a part of it. It counts with the next lrg_drive_line_plan(). A second one goes
 * before the first.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_drive_line_limit (LrgDriveLine *self,
                           gdouble       from,
                           gdouble       to,
                           gdouble       speed);

/**
 * lrg_drive_line_plan:
 * @self: an #LrgDriveLine
 * @aside: m/s2 that the tires are to hold in a bend
 * @faster: m/s2 that it gets faster by at most
 * @slower: m/s2 that it brakes with at most
 * @most: m/s, never faster than this
 *
 * Works out how fast to go everywhere, so that each bend is reached with the speed for it.
 * What a bend asks of the tires is not there for braking. Uphill it brakes shorter, downhill
 * longer. An open line ends with a stop.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_drive_line_plan (LrgDriveLine *self,
                          gdouble       aside,
                          gdouble       faster,
                          gdouble       slower,
                          gdouble       most);

/**
 * lrg_drive_line_get_time:
 * @self: an #LrgDriveLine
 *
 * Returns: s that the plan takes for all of it, 0 before there is one
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_drive_line_get_time (LrgDriveLine *self);

G_END_DECLS
