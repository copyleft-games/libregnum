/* lrg-gelatin.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A block of ballistic gelatine: what stays of each bullet in it, and how it swells.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-failure.h"
#include "lrg-wound-settings.h"

G_BEGIN_DECLS

typedef struct _LrgGelatinTrack LrgGelatinTrack;

/**
 * LrgGelatinTrack:
 * @from: (array fixed-size=3): m from the middle of the block, where it went in
 * @way: (array fixed-size=3): where it flew
 * @depth: m that it got
 * @through: whether it came out behind
 * @piece: whether it is a piece that broke off another one
 * @time: s, when it went in
 * @speed_in: m/s
 * @speed_out: m/s behind the block, 0 when it stays in
 * @mass: kg at its end
 * @diameter_in: m
 * @diameter: m at its end
 * @length: m at its end
 * @yaw: radians that it is turned by there: more than a right angle is base first
 * @widest: m, the radius of the largest hollow
 * @widest_at: m deep, where that is
 * @n_samples: how many places there are to ask about
 *
 * What one bullet, or a piece of one, did.
 *
 * Since: 0.53
 */
struct _LrgGelatinTrack
{
	gdouble  from[3];
	gdouble  way[3];
	gdouble  depth;
	gboolean through;
	gboolean piece;
	gdouble  time;
	gdouble  speed_in;
	gdouble  speed_out;
	gdouble  mass;
	gdouble  diameter_in;
	gdouble  diameter;
	gdouble  length;
	gdouble  yaw;
	gdouble  widest;
	gdouble  widest_at;
	guint    n_samples;
};

typedef struct _LrgGelatinSample LrgGelatinSample;

/**
 * LrgGelatinSample:
 * @depth: m from where it went in
 * @speed: m/s it had there
 * @energy: J that it left for each metre
 * @hollow: m, the radius that the block opens to for some milliseconds
 * @cut: m, the radius of what stays
 * @time: s after it went in
 * @diameter: m that the bullet is wide there
 * @length: m that it is long
 * @yaw: radians that it is turned by
 *
 * One place of a track.
 *
 * Since: 0.53
 */
struct _LrgGelatinSample
{
	gdouble depth;
	gdouble speed;
	gdouble energy;
	gdouble hollow;
	gdouble cut;
	gdouble time;
	gdouble diameter;
	gdouble length;
	gdouble yaw;
};

#define LRG_TYPE_GELATIN (lrg_gelatin_get_type ())

/**
 * LrgGelatin:
 *
 * A block of 10 % ordnance gelatine at 4 °C.  Bullets go through it by the same law as
 * through muscle (lrg_load_go_through_tissue()), so what is seen in it is what somebody
 * would have.  It is an #LrgSimStateful.
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGelatin, lrg_gelatin, LRG, GELATIN, GObject)

/**
 * lrg_gelatin_new:
 * @width: m along X
 * @height: m along Y
 * @length: m along Z
 *
 * Returns: (transfer full): a block with nothing in it; 15 x 15 x 40 cm is common
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
LrgGelatin * lrg_gelatin_new (gdouble width,
                              gdouble height,
                              gdouble length);

/**
 * lrg_gelatin_get_size:
 * @self: an #LrgGelatin
 * @width: (out) (optional): m
 * @height: (out) (optional): m
 * @length: (out) (optional): m
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
void lrg_gelatin_get_size (LrgGelatin *self,
                           gdouble    *width,
                           gdouble    *height,
                           gdouble    *length);

/**
 * lrg_gelatin_shoot:
 * @self: an #LrgGelatin
 * @settings: (nullable): constants of the laws
 * @from: (array fixed-size=3): m from its middle: a place on the way of the bullet
 * @way: (array fixed-size=3): where it flies
 * @time: s, for lrg_gelatin_get_hollow()
 * @load: the bullet; it is changed to what is left of it behind the block
 * @yaw: (inout) (optional): radians that it is turned by
 *
 * Returns: the number of its track, or -1 for a miss; the pieces that break off follow it
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
gint lrg_gelatin_shoot (LrgGelatin       *self,
                        LrgWoundSettings *settings,
                        const gdouble    *from,
                        const gdouble    *way,
                        gdouble           time,
                        LrgLoad          *load,
                        gdouble          *yaw);

/**
 * lrg_gelatin_get_n_tracks:
 * @self: an #LrgGelatin
 *
 * Returns: how many tracks are in it
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
guint lrg_gelatin_get_n_tracks (LrgGelatin *self);

/**
 * lrg_gelatin_get_track:
 * @self: an #LrgGelatin
 * @track: which
 * @out: (out caller-allocates): what it did
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gelatin_get_track (LrgGelatin      *self,
                                guint            track,
                                LrgGelatinTrack *out);

/**
 * lrg_gelatin_get_sample:
 * @self: an #LrgGelatin
 * @track: which
 * @index: from the face on
 * @out: (out caller-allocates): what it was like there
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gelatin_get_sample (LrgGelatin       *self,
                                 guint             track,
                                 guint             index,
                                 LrgGelatinSample *out);

/**
 * lrg_gelatin_get_bullet:
 * @self: an #LrgGelatin
 * @track: which
 * @time: s, on the clock of lrg_gelatin_shoot()
 * @out: (out caller-allocates): the bullet then, as a place of its track
 *
 * Returns: %FALSE before it went in, and after it came out
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gelatin_get_bullet (LrgGelatin       *self,
                                 guint             track,
                                 gdouble           time,
                                 LrgGelatinSample *out);

/**
 * lrg_gelatin_get_hollow:
 * @self: an #LrgGelatin
 * @track: which
 * @index: which of its places
 * @time: s, on the clock of lrg_gelatin_shoot()
 *
 * The hollow opens within a few milliseconds, falls shut, and opens a little again.
 *
 * Returns: m, its radius then
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_gelatin_get_hollow (LrgGelatin *self,
                                guint       track,
                                guint       index,
                                gdouble     time);

/**
 * lrg_gelatin_is_moving:
 * @self: an #LrgGelatin
 * @time: s
 *
 * Returns: whether a hollow is still open then, or was not yet
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gelatin_is_moving (LrgGelatin *self,
                                gdouble     time);

/**
 * lrg_gelatin_displace:
 * @self: an #LrgGelatin
 * @time: s
 * @point: (inout) (array fixed-size=3): m from the middle, a place in the block at rest
 *
 * Where that place is then: nothing of the block gets denser, so it has to make room for
 * the hollows.
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
void lrg_gelatin_displace (LrgGelatin *self,
                           gdouble     time,
                           gdouble    *point);

/**
 * lrg_gelatin_clear:
 * @self: an #LrgGelatin
 *
 * A new block.
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
void lrg_gelatin_clear (LrgGelatin *self);

G_END_DECLS
