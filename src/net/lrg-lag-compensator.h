/* lrg-lag-compensator.h - Hits judged by what the shooter saw
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../firearm/lrg-trajectory.h"
#include "../physics/lrg-collision-mesh.h"

G_BEGIN_DECLS

/**
 * LRG_LAG_COMPENSATOR_MAX_REWIND:
 *
 * The largest #LrgLagCompensator:max-rewind, in seconds.
 *
 * Since: 0.40
 */
#define LRG_LAG_COMPENSATOR_MAX_REWIND (2.0)

/**
 * LrgLagShapeKind:
 * @LRG_LAG_SHAPE_SPHERE: a sphere of @radius round @a
 * @LRG_LAG_SHAPE_CAPSULE: everything within @radius of the segment from @a
 *   to @b
 * @LRG_LAG_SHAPE_BOX: a box round @a, @b being its half sizes along the
 *   pose's axes
 *
 * The kinds of #LrgLagShape.
 *
 * Since: 0.40
 */
typedef enum
{
    LRG_LAG_SHAPE_SPHERE,
    LRG_LAG_SHAPE_CAPSULE,
    LRG_LAG_SHAPE_BOX
} LrgLagShapeKind;

LRG_AVAILABLE_IN_ALL
GType lrg_lag_shape_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LAG_SHAPE_KIND (lrg_lag_shape_kind_get_type ())

/**
 * LrgLagShape:
 * @kind: what @a, @b and @radius mean
 * @pose: which of the entity's poses the shape is attached to (a bone), 0
 *   for an entity with one pose
 * @tag: a number of the game's own, handed back with a hit: head, torso
 * @a: (array fixed-size=3): first point, in the pose's space
 * @b: (array fixed-size=3): second point or half sizes, see @kind
 * @radius: radius of a sphere or capsule; not used by a box
 *
 * One hit box of an entity. A plain struct.
 *
 * Since: 0.40
 */
typedef struct
{
    LrgLagShapeKind kind;
    guint           pose;
    guint32         tag;
    gfloat          a[3];
    gfloat          b[3];
    gfloat          radius;
} LrgLagShape;

/**
 * LrgLagPose:
 * @position: (array fixed-size=3): position in the world
 * @rotation: (array fixed-size=4): rotation quaternion, x y z w
 *
 * Where an entity, or one of its bones, was. A plain struct.
 *
 * Since: 0.40
 */
typedef struct
{
    gfloat position[3];
    gfloat rotation[4];
} LrgLagPose;

/**
 * LrgLagQuery:
 * @now: the server's time in seconds
 * @view_time: the server time whose world the shooter had on the screen;
 *   see lrg_lag_compensator_resolve_view_time()
 * @origin: (array fixed-size=3): where the shot starts
 * @direction: (array fixed-size=3): where it goes; any length but 0
 * @max_distance: how far it goes; 0 tests what touches the start only
 * @radius: 0 for a ray, more for a thick projectile or a blow
 * @ignore: the shooter's entity
 * @has_ignore: whether @ignore is set
 *
 * One shot. A plain struct: clear it with zeros and fill it in.
 *
 * Since: 0.40
 */
typedef struct
{
    gdouble  now;
    gdouble  view_time;
    gfloat   origin[3];
    gfloat   direction[3];
    gfloat   max_distance;
    gfloat   radius;
    guint64  ignore;
    gboolean has_ignore;
} LrgLagQuery;

/**
 * LrgLagHit:
 * @entity: the entity hit
 * @tag: the tag of the shape hit
 * @shape: the index of the shape hit
 * @position: (array fixed-size=3): the point on the shape's surface
 * @normal: (array fixed-size=3): the surface's direction there; against
 *   the shot if that started inside
 * @distance: how far the shot went
 * @time: the time the world was rewound to
 *
 * What a shot hit. A plain struct.
 *
 * Since: 0.40
 */
typedef struct
{
    guint64 entity;
    guint32 tag;
    guint   shape;
    gfloat  position[3];
    gfloat  normal[3];
    gfloat  distance;
    gdouble time;
} LrgLagHit;

/**
 * LrgLagFlight:
 * @LRG_LAG_FLIGHT_FLIES: nothing was in the way so far
 * @LRG_LAG_FLIGHT_HIT: somebody was hit
 * @LRG_LAG_FLIGHT_STOPPED: the level stopped it, or it is nowhere
 *
 * What became of a bullet in a step of lrg_lag_compensator_fly().
 *
 * Since: 0.56
 */
typedef enum
{
    LRG_LAG_FLIGHT_FLIES,
    LRG_LAG_FLIGHT_HIT,
    LRG_LAG_FLIGHT_STOPPED
} LrgLagFlight;

LRG_AVAILABLE_IN_ALL
GType lrg_lag_flight_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LAG_FLIGHT (lrg_lag_flight_get_type ())

#define LRG_TYPE_LAG_COMPENSATOR (lrg_lag_compensator_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLagCompensator, lrg_lag_compensator, LRG, LAG_COMPENSATOR, GObject)

/**
 * lrg_lag_compensator_new:
 * @max_rewind: how far back a shot may look, in seconds, up to
 *   %LRG_LAG_COMPENSATOR_MAX_REWIND
 *
 * Creates the memory of an authoritative server for judging shots. A
 * player aims at what is on the screen, and that is the world as it was a
 * round trip and an interpolation delay ago. The server records where
 * everybody was after each of its steps, and a shot is tested against the
 * others as they were when the shooter saw them.
 *
 * @max_rewind bounds the price the target pays, being hit behind a corner
 * it has already turned: 0.2 to 0.25 seconds is usual. Shooters with more
 * lag must lead their targets by the rest.
 *
 * It keeps copies and moves nothing: the live world is untouched.
 *
 * Returns: (transfer full): a new #LrgLagCompensator
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgLagCompensator *lrg_lag_compensator_new (gdouble max_rewind);

/**
 * lrg_lag_compensator_set_max_rewind:
 * @self: an #LrgLagCompensator
 * @max_rewind: seconds, 0 to %LRG_LAG_COMPENSATOR_MAX_REWIND
 *
 * Changes how far back a shot may look. What was already forgotten does
 * not come back.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_lag_compensator_set_max_rewind (LrgLagCompensator *self,
                                         gdouble            max_rewind);

/**
 * lrg_lag_compensator_get_max_rewind:
 * @self: an #LrgLagCompensator
 *
 * Returns: how far back a shot may look, in seconds
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_lag_compensator_get_max_rewind (LrgLagCompensator *self);

/**
 * lrg_lag_compensator_set_world:
 * @self: an #LrgLagCompensator
 * @world: (nullable): the static level, or %NULL
 *
 * Sets what stops shots. It is tested as it is now, so leave out what
 * moves; a door can be an entity.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_lag_compensator_set_world (LrgLagCompensator *self,
                                    LrgCollisionMesh  *world);

/**
 * lrg_lag_compensator_add_entity:
 * @self: an #LrgLagCompensator
 * @entity: the entity's number
 * @shapes: (array length=n_shapes): its hit boxes
 * @n_shapes: how many, 1 or more
 * @n_poses: how many poses each record has: 1, or the number of bones
 * @error: (nullable): return location for an error
 *
 * Adds something that can be hit. An entity of the same number is replaced
 * and its past forgotten.
 *
 * Returns: %TRUE on success; %FALSE with %G_IO_ERROR_INVALID_ARGUMENT for a
 *   shape that names no pose or has an impossible size
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_lag_compensator_add_entity (LrgLagCompensator  *self,
                                         guint64             entity,
                                         const LrgLagShape  *shapes,
                                         guint               n_shapes,
                                         guint               n_poses,
                                         GError            **error);

/**
 * lrg_lag_compensator_remove_entity:
 * @self: an #LrgLagCompensator
 * @entity: the entity's number
 *
 * Forgets an entity: it cannot be hit any more, not in the past either.
 * Call it when somebody dies or leaves, or later if the dead should still
 * stop shots that were aimed at them.
 *
 * Returns: %TRUE if there was one
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_lag_compensator_remove_entity (LrgLagCompensator *self,
                                            guint64            entity);

/**
 * lrg_lag_compensator_get_n_entities:
 * @self: an #LrgLagCompensator
 *
 * Returns: the number of entities
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
guint lrg_lag_compensator_get_n_entities (LrgLagCompensator *self);

/**
 * lrg_lag_compensator_record:
 * @self: an #LrgLagCompensator
 * @entity: the entity's number
 * @time: the server's time in seconds, later than the entity's last record;
 *   the same time again replaces that record
 * @poses: (array length=n_poses): where it is
 * @n_poses: as many as lrg_lag_compensator_add_entity() was told
 * @teleported: whether it jumped here: nothing is hit on the way
 *
 * Records where an entity is. Call it for every entity after each step of
 * the server, with the poses the clients are sent.
 *
 * Between two records positions are interpolated along a line and
 * rotations by the normalized shorter arc, as clients should draw them. An
 * entity that is not recorded again stays where it was last.
 *
 * Returns: %FALSE if the entity is unknown, the time runs backwards, or a
 *   number is not finite; nothing is recorded then
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_lag_compensator_record (LrgLagCompensator *self,
                                     guint64            entity,
                                     gdouble            time,
                                     const LrgLagPose  *poses,
                                     guint              n_poses,
                                     gboolean           teleported);

/**
 * lrg_lag_compensator_get_poses:
 * @self: an #LrgLagCompensator
 * @entity: the entity's number
 * @time: a time in seconds; it is not clamped to the rewind limit
 * @poses: (out caller-allocates) (array length=n_poses): return location
 * @n_poses: room in @poses; no more than the entity has are written
 *
 * Reads where an entity was, to draw it for debugging or to test it in a
 * way of the game's own.
 *
 * Returns: %FALSE if the entity is unknown or was not there yet
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_lag_compensator_get_poses (LrgLagCompensator *self,
                                        guint64            entity,
                                        gdouble            time,
                                        LrgLagPose        *poses,
                                        guint              n_poses);

/**
 * lrg_lag_compensator_resolve_view_time:
 * @self: an #LrgLagCompensator
 * @now: the server's time in seconds
 * @round_trip: the server's own measure of the shooter's round trip, in
 *   seconds
 * @interpolation: how far behind the newest snapshot clients draw others,
 *   in seconds
 * @claimed: the server time the client says it was drawing, or a negative
 *   number if it says nothing
 * @tolerance: how far @claimed may be from the estimate, in seconds
 *
 * Works out which moment a shot that arrives now was aimed at: a round trip
 * and the interpolation delay ago, half of the trip for the snapshot to get
 * there and half for the shot to come back. The client knows better, because
 * of jitter, but could lie: its word is taken within @tolerance of the
 * estimate. The result is never in the future and never beyond the rewind
 * limit.
 *
 * Returns: the time for #LrgLagQuery.view_time
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_lag_compensator_resolve_view_time (LrgLagCompensator *self,
                                               gdouble            now,
                                               gdouble            round_trip,
                                               gdouble            interpolation,
                                               gdouble            claimed,
                                               gdouble            tolerance);

/**
 * lrg_lag_compensator_cast:
 * @self: an #LrgLagCompensator
 * @query: the shot
 * @hit: (out caller-allocates) (optional): return location for the hit
 *
 * Finds the first entity a shot hits, as they were at the query's view
 * time (at most the rewind limit ago) and before the static world stops it.
 *
 * Returns: %TRUE if an entity was hit
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_lag_compensator_cast (LrgLagCompensator *self,
                                   const LrgLagQuery *query,
                                   LrgLagHit         *hit);

/**
 * lrg_lag_compensator_cast_all:
 * @self: an #LrgLagCompensator
 * @query: the shot
 * @hits: (out caller-allocates) (array length=max_hits): return location
 * @max_hits: room in @hits
 *
 * Finds every entity in the way of a shot, for shots that go through:
 * once each, where the shot enters it, nearest first. If there are more
 * than @max_hits the farthest are left out.
 *
 * Returns: the number of hits written
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
guint lrg_lag_compensator_cast_all (LrgLagCompensator *self,
                                    const LrgLagQuery *query,
                                    LrgLagHit         *hits,
                                    guint              max_hits);

/**
 * lrg_lag_compensator_fly:
 * @self: an #LrgLagCompensator
 * @bullet: (inout): where it is; begin with lrg_trajectory_init() at the muzzle
 * @body: what flies
 * @air: (nullable): what through; %NULL for still air at 15 °C
 * @query: the shot: #LrgLagQuery.now at the end of this step,
 *   #LrgLagQuery.view_time as far behind it as when the shot arrived, and
 *   whom it cannot hit; origin, direction and distance are not read
 * @seconds: how long this step is
 * @hit: (out caller-allocates) (optional): what it met. Of the level that is
 *   the place, the normal and the distance in this step only
 *
 * Judges a bullet that needs its time. Whoever shot it saw the others a
 * while ago, and goes on seeing them as late while it flies: they are
 * rewound by the same time in each of its steps, and who leads a target
 * rightly on their own screen hits. Call it once in each step of the server
 * for each bullet in the air, after everybody was recorded, until it does not
 * fly any more; add the step to both times of @query in between.
 *
 * Steps are cut into pieces of 4 ms. After a hit @bullet is where it met
 * something, with the speed that it had there. Only square roots are used,
 * and the maths of #LrgTrajectory, so every server judges alike.
 *
 * Returns: what became of it; numbers that cannot be are
 *   %LRG_LAG_FLIGHT_STOPPED
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
LrgLagFlight lrg_lag_compensator_fly (LrgLagCompensator       *self,
                                      LrgTrajectory           *bullet,
                                      const LrgTrajectoryBody *body,
                                      const LrgTrajectoryAir  *air,
                                      const LrgLagQuery       *query,
                                      gdouble                  seconds,
                                      LrgLagHit               *hit);

G_END_DECLS
