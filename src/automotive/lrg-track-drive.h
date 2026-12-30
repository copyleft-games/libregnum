/* lrg-track-drive.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two tracks below a body: bulldozers, excavators, tanks.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-dynamics.h"
#include "lrg-motor-vehicle.h"

G_BEGIN_DECLS

/**
 * LRG_TRACK_MOST_ROLLERS:
 *
 * The most rollers on a side.
 *
 * Since: 0.47
 */
#define LRG_TRACK_MOST_ROLLERS (12)

typedef struct _LrgTrackSpec    LrgTrackSpec;
typedef struct _LrgTrackReading LrgTrackReading;
typedef struct _LrgTrackPlace   LrgTrackPlace;

/**
 * LrgTrackSpec:
 * @length: m of track that lie on flat ground
 * @width: m of one track
 * @gauge: m from the middle of one to that of the other
 * @along: m that the middle of @length is ahead of the origin of the body
 * @rollers: how many bear it on each side, 2 to 12
 * @rise: m by which the ends go up ahead and behind, to climb with
 * @sag: m that it sinks into its own springs and joints by its weight
 * @grouser: m that its bars stand out
 * @grip: friction on hard ground; steel bars on concrete 0.45, rubber pads 0.8
 * @rolling: how much of its weight it takes to turn the tracks
 * @pull: N that both together can have at most
 * @speed: m/s at most
 * @power: W that come to the tracks
 *
 * Two tracks. The origin of the body lies on the ground, x is ahead and z to the right.
 *
 * Since: 0.47
 */
struct _LrgTrackSpec
{
	gdouble length;
	gdouble width;
	gdouble gauge;
	gdouble along;
	guint   rollers;
	gdouble rise;
	gdouble sag;
	gdouble grouser;
	gdouble grip;
	gdouble rolling;
	gdouble pull;
	gdouble speed;
	gdouble power;
};

/**
 * LrgTrackReading:
 * @belt: m/s of the track
 * @way: m that the track has gone, for drawing it
 * @goes: m/s of the body there
 * @load: N on it
 * @pull: N by which it pushes the body ahead
 * @drag: N that pressing the ground takes
 * @sunk: m by which it presses soil deeper than it lay a step ago, on average
 * @power: W that it takes
 *
 * How one track does.
 *
 * Since: 0.47
 */
struct _LrgTrackReading
{
	gdouble belt;
	gdouble way;
	gdouble goes;
	gdouble load;
	gdouble pull;
	gdouble drag;
	gdouble sunk;
	gdouble power;
};

/**
 * LrgTrackPlace:
 * @point: (array fixed-size=3): m, where it is on the ground
 * @load: N
 * @sunk: m by which it presses soil deeper than it lay a step ago
 * @soil: which soil holds it, %G_MAXUINT: hard ground
 *
 * What is below a roller.
 *
 * Since: 0.47
 */
struct _LrgTrackPlace
{
	gdouble point[3];
	gdouble load;
	gdouble sunk;
	guint   soil;
};

#define LRG_TYPE_TRACK_DRIVE (lrg_track_drive_get_type ())

/**
 * LrgTrackDrive:
 *
 * Tracks with a motor each, as hydraulic drives have. It is an #LrgSimStateful.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTrackDrive, lrg_track_drive, LRG, TRACK_DRIVE, GObject)

/**
 * LrgTrackGroundFunc:
 * @drive: the tracks
 * @hit: where a roller is above the ground
 * @ground: (inout): what is there; it is dry and hard before
 * @user_data: what was given with it
 *
 * Says what a track stands on.
 *
 * Since: 0.47
 */
typedef void (*LrgTrackGroundFunc) (LrgTrackDrive   *drive,
                                    const LrgRayHit *hit,
                                    LrgMotorGround  *ground,
                                    gpointer         user_data);

/**
 * lrg_track_spec_init:
 * @spec: (out caller-allocates): tracks
 * @mass: kg of the machine
 *
 * Tracks for a machine of this mass: of the size, pull and power that bulldozers have.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_track_spec_init (LrgTrackSpec *spec,
                          gdouble       mass);

/**
 * lrg_track_spec_check:
 * @spec: tracks
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such tracks
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_track_spec_check (const LrgTrackSpec  *spec,
                               GError             **error);

/**
 * lrg_track_drive_new:
 * @spec: tracks
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): tracks that are not below anything yet
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgTrackDrive * lrg_track_drive_new (const LrgTrackSpec  *spec,
                                     GError             **error);

/**
 * lrg_track_drive_get_spec:
 * @self: an #LrgTrackDrive
 * @spec: (out caller-allocates): where to put it
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_track_drive_get_spec (LrgTrackDrive *self,
                               LrgTrackSpec  *spec);

/**
 * lrg_track_drive_attach:
 * @self: an #LrgTrackDrive
 * @world: where it is to drive
 * @body: a body that moves
 * @error: (nullable): return location for a #GError
 *
 * Puts it below a body. From then on it drives in each step of @world.
 *
 * Returns: whether it could
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_track_drive_attach (LrgTrackDrive     *self,
                                 LrgDynamicsWorld  *world,
                                 guint              body,
                                 GError           **error);

/**
 * lrg_track_drive_detach:
 * @self: an #LrgTrackDrive
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_track_drive_detach (LrgTrackDrive *self);

/**
 * lrg_track_drive_set_levers:
 * @self: an #LrgTrackDrive
 * @left: -1 to 1, how fast the left track is to go, as a part of the most
 * @right: the same for the right one
 *
 * A track whose lever is in the middle holds.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_track_drive_set_levers (LrgTrackDrive *self,
                                 gdouble        left,
                                 gdouble        right);

/**
 * lrg_track_drive_get_levers:
 * @self: an #LrgTrackDrive
 * @left: (out) (optional): the left one
 * @right: (out) (optional): the right one
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_track_drive_get_levers (LrgTrackDrive *self,
                                 gdouble       *left,
                                 gdouble       *right);

/**
 * lrg_track_drive_set_ground_func:
 * @self: an #LrgTrackDrive
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): says what it
 *   stands on; %NULL: hard ground everywhere
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_track_drive_set_ground_func (LrgTrackDrive      *self,
                                      LrgTrackGroundFunc  func,
                                      gpointer            user_data,
                                      GDestroyNotify      destroy);

/**
 * lrg_track_drive_read:
 * @self: an #LrgTrackDrive
 * @side: 0 is left, 1 right
 * @out: (out caller-allocates): how it does
 *
 * Returns: whether there is such a side
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_track_drive_read (LrgTrackDrive   *self,
                               guint            side,
                               LrgTrackReading *out);

/**
 * lrg_track_drive_get_place:
 * @self: an #LrgTrackDrive
 * @side: 0 is left, 1 right
 * @roller: 0 is the last one, counted to the front
 * @out: (out caller-allocates): what is below it
 *
 * Returns: whether it touches the ground
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_track_drive_get_place (LrgTrackDrive *self,
                                    guint          side,
                                    guint          roller,
                                    LrgTrackPlace *out);

G_END_DECLS
