/* lrg-collide2d-private.h - 2D contact manifolds for LrgPhysicsWorld
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Narrowphase between two LrgRigidBody shapes in the XY plane: boxes and
 * convex polygons (separating axis test, reference face, incident edge
 * clipped against the reference face's side planes: up to two points),
 * circles, and chains (each segment a two-sided, two-point polygon).
 * Not installed, not introspected.
 */

#pragma once

#include <glib.h>
#include "lrg-rigid-body-private.h"

G_BEGIN_DECLS

/* One contact manifold: @normal points from body A to body B; each point
 * lies on B's surface (the deepest point of B into A), with its depth
 * (> 0 when overlapping) and a feature id stable while the same features
 * touch. */
typedef struct
{
	gfloat  normal[2];
	guint   n_points;
	gfloat  points[2][2];
	gfloat  depths[2];
	guint32 ids[2];
} LrgManifold2D;

/* Appends to @out (LrgManifold2D) every manifold between @a and @b (a
 * chain gives one per touching segment). Returns the number appended. */
G_GNUC_INTERNAL
guint lrg_collide2d (const LrgRigidBodyPrivate *a,
                     const LrgRigidBodyPrivate *b,
                     GArray                    *out);

/* The half extents of the body's world AABB about its position (rotation
 * aware; chains and polygons by their farthest vertex). */
G_GNUC_INTERNAL
void lrg_collide2d_half_extents (const LrgRigidBodyPrivate *p,
                                 gfloat                    *hx,
                                 gfloat                    *hy);

/* The moment of inertia about the centre of a body of @mass with the
 * body's shape (0 for a chain). */
G_GNUC_INTERNAL
gfloat lrg_collide2d_inertia (const LrgRigidBodyPrivate *p,
                              gfloat                     mass);

G_END_DECLS
