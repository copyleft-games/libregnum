/* lrg-camera-rigs.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The camera rigs: dolly, crane, orbit, framing, focus pull, dolly zoom
 * and handheld.
 *
 * Each is a component for a camera entity (see #LrgCameraRig for how they
 * combine) set up through #GObject properties, all of them keyable by an
 * #LrgSequence property track.  Angles are in degrees.  Yaw 0 looks down
 * -Z and grows to the left (counter-clockwise from above), as an entity's
 * Y rotation does.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-camera-rig.h"
#include "lrg-camera-path.h"

G_BEGIN_DECLS

/* ==========================================================================
 * Dolly
 * ========================================================================== */

#define LRG_TYPE_DOLLY_RIG (lrg_dolly_rig_get_type ())

/**
 * LrgDollyRig:
 *
 * A body rig that rides along a curve.  The track is the children of an
 * entity (#LrgDollyRig:path, its GUID or name) in order, so it is laid out
 * and moved in the level editor, or an #LrgCameraPath set in code.
 * #LrgDollyRig:progress (0 .. 1 of the length) is what a sequence keys;
 * #LrgDollyRig:speed (units per second) adds an even drive.
 * #LrgDollyRig:closed joins the ends, #LrgDollyRig:follow looks where the
 * track leads, #LrgDollyRig:height lifts the camera off it.  Damping makes
 * the cart lag along the track.  Registry name: "dolly-rig".
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDollyRig, lrg_dolly_rig, LRG, DOLLY_RIG, LrgCameraRig)

/**
 * lrg_dolly_rig_new:
 * @path: (nullable): GUID or name of the entity whose children are the
 *   track's points
 *
 * Returns: (transfer full): a dolly at the start of its track
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgDollyRig * lrg_dolly_rig_new (const gchar *path);

/**
 * lrg_dolly_rig_set_track:
 * @self: an #LrgDollyRig
 * @track: (nullable): a path in world space, or %NULL to use
 *   #LrgDollyRig:path again
 *
 * Rides on a path made in code.  Its own closed setting counts.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_dolly_rig_set_track (LrgDollyRig   *self,
                              LrgCameraPath *track);

/**
 * lrg_dolly_rig_get_track:
 * @self: an #LrgDollyRig
 *
 * Returns: (transfer none) (nullable): the path the rig rides on: the one
 *   set in code, else the one read from the entity in the last step
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCameraPath * lrg_dolly_rig_get_track (LrgDollyRig *self);

/* ==========================================================================
 * Crane
 * ========================================================================== */

#define LRG_TYPE_CRANE_RIG (lrg_crane_rig_get_type ())

/**
 * LrgCraneRig:
 *
 * A body rig at the end of a boom.  The target is the crane's base; a
 * column of #LrgCraneRig:column-height carries an arm of
 * #LrgCraneRig:arm-length, swung by #LrgCraneRig:arm-yaw and raised by
 * #LrgCraneRig:arm-pitch.  With #LrgCraneRig:aim on, the head points away
 * from the base, turned by #LrgCraneRig:head-yaw and #LrgCraneRig:head-pitch
 * and always level; turn it off to keep the entity's own rotation.  Damping
 * gives the arm its weight.  Registry name: "crane-rig".
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCraneRig, lrg_crane_rig, LRG, CRANE_RIG, LrgCameraRig)

/**
 * lrg_crane_rig_new:
 *
 * Returns: (transfer full): a crane at the world's origin with a 1 unit
 *   column and a level 4 unit arm
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCraneRig * lrg_crane_rig_new (void);

/* ==========================================================================
 * Orbit
 * ========================================================================== */

#define LRG_TYPE_ORBIT_RIG (lrg_orbit_rig_get_type ())

/**
 * LrgOrbitRig:
 *
 * A body rig that circles its target and looks at it from
 * #LrgOrbitRig:distance, at #LrgOrbitRig:yaw around it (0: from +Z) and
 * #LrgOrbitRig:pitch above it.  #LrgOrbitRig:yaw-speed turns it evenly, in
 * degrees per second.  Damping smooths the target's movement.  Registry
 * name: "orbit-rig".
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgOrbitRig, lrg_orbit_rig, LRG, ORBIT_RIG, LrgCameraRig)

/**
 * lrg_orbit_rig_new:
 *
 * Returns: (transfer full): an orbit 5 units around the world's origin
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgOrbitRig * lrg_orbit_rig_new (void);

/* ==========================================================================
 * Framing
 * ========================================================================== */

#define LRG_TYPE_FRAMING_RIG (lrg_framing_rig_get_type ())

/**
 * LrgFramingRig:
 *
 * An aim rig that keeps its target at a place in the picture:
 * #LrgFramingRig:screen-x (-1 left edge .. 1 right edge) and
 * #LrgFramingRig:screen-y (-1 bottom .. 1 top), 0 and 0 being the centre and
 * -0.333 the left third line.  Inside the dead zone around that place
 * (#LrgFramingRig:dead-zone-x and #LrgFramingRig:dead-zone-y, half sizes in
 * the same unit) the target moves without the camera turning.
 * #LrgFramingRig:roll tilts the horizon (positive: the camera leans left).
 * Damping makes the operator late.  Registry name: "framing-rig".
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFramingRig, lrg_framing_rig, LRG, FRAMING_RIG, LrgCameraRig)

/**
 * lrg_framing_rig_new:
 *
 * Returns: (transfer full): a rig that centres the world's origin
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgFramingRig * lrg_framing_rig_new (void);

/* ==========================================================================
 * Focus
 * ========================================================================== */

#define LRG_TYPE_FOCUS_RIG (lrg_focus_rig_get_type ())

/**
 * LrgFocusRig:
 *
 * A lens rig that keeps its target in focus and pulls to another:
 * #LrgFocusRig:pull goes from the target (0) to #LrgFocusRig:target-b (1, a
 * GUID or name), evenly in dioptres as a focus ring does.
 * #LrgFocusRig:offset focuses that far behind the target.  Damping is the
 * focus puller's lag.  Needs an #LrgPhysicalCamera on the entity.  Registry
 * name: "focus-rig".
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFocusRig, lrg_focus_rig, LRG, FOCUS_RIG, LrgCameraRig)

/**
 * lrg_focus_rig_new:
 *
 * Returns: (transfer full): a rig that focuses on the world's origin
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgFocusRig * lrg_focus_rig_new (void);

/* ==========================================================================
 * Dolly zoom
 * ========================================================================== */

#define LRG_TYPE_DOLLY_ZOOM_RIG (lrg_dolly_zoom_rig_get_type ())

/**
 * LrgDollyZoomRig:
 *
 * A lens rig for the "vertigo" shot: it zooms so the target keeps its size
 * in the picture while the camera moves.  The size is the one the target
 * has at #LrgDollyZoomRig:reference-distance through
 * #LrgDollyZoomRig:reference-focal-length; either left at 0 is taken from
 * the first step.  Registry name: "dolly-zoom-rig".
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDollyZoomRig, lrg_dolly_zoom_rig, LRG, DOLLY_ZOOM_RIG, LrgCameraRig)

/**
 * lrg_dolly_zoom_rig_new:
 *
 * Returns: (transfer full): a rig that holds the size of the world's origin
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgDollyZoomRig * lrg_dolly_zoom_rig_new (void);

/* ==========================================================================
 * Handheld
 * ========================================================================== */

#define LRG_TYPE_HANDHELD_RIG (lrg_handheld_rig_get_type ())

/**
 * LrgHandheldRig:
 *
 * A noise rig: smooth, seeded shake on top of the finished shot, up to
 * #LrgHandheldRig:position-amount units and #LrgHandheldRig:rotation-amount
 * degrees (half of it in roll), at #LrgHandheldRig:frequency wobbles per
 * second with #LrgHandheldRig:roughness (0 .. 1) of finer tremor on top.
 * The same #LrgHandheldRig:seed shakes the same way.  Registry name:
 * "handheld-rig".
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHandheldRig, lrg_handheld_rig, LRG, HANDHELD_RIG, LrgCameraRig)

/**
 * lrg_handheld_rig_new:
 * @seed: the shake's seed
 *
 * Returns: (transfer full): a gentle shake (0.02 units, 0.6 degrees, 0.7
 *   wobbles per second)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgHandheldRig * lrg_handheld_rig_new (guint seed);

G_END_DECLS
