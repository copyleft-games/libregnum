/* lrg-air-forces.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirForces: what moving air does to rigid bodies.  Drag, lift, torque and
 * buoyancy from their shape, size and speed against the air, and the pressure
 * on a door between two rooms.  Papers flutter, bins roll, doors slam.  The
 * bodies push the air in turn.
 *
 * docs/modules/air/forces.org has the equations, their sources and the checks.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-dynamics.h"
#include "lrg-air-flow.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_FORCES (lrg_air_forces_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirForces, lrg_air_forces, LRG, AIR_FORCES, GObject)

/**
 * lrg_air_forces_new:
 * @flow: the air
 *
 * Returns: (transfer full): a new #LrgAirForces
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirForces * lrg_air_forces_new (LrgAirFlow *flow);

/**
 * lrg_air_forces_apply:
 * @self: an #LrgAirForces
 * @world: the bodies
 * @dt: the step of the physics that follows, in seconds
 *
 * Gives every dynamic body its force and torque for the next step.  Call it
 * before each step of the physics.  Bodies that sleep are woken only by a wind
 * that could move them.
 *
 * Returns: how many bodies the air moved
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_forces_apply (LrgAirForces     *self,
                            LrgDynamicsWorld *world,
                            gfloat            dt);

/**
 * lrg_air_forces_set_body:
 * @self: an #LrgAirForces
 * @body: the id of a body
 * @scale: how much of the force it gets: 1 for all of it, 0 for a body that
 *   does not feel the air
 * @roughness: friction of its faces against air that goes along them, 0.005
 *   for paper and smooth things, 0.02 for cloth and bark
 *
 * Sets what is special about a body.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_forces_set_body (LrgAirForces *self,
                              guint         body,
                              gfloat        scale,
                              gfloat        roughness);

/**
 * lrg_air_forces_get_body_force:
 * @self: an #LrgAirForces
 * @body: the id of a body
 * @out_force: (out caller-allocates) (array fixed-size=3): newton
 * @out_torque: (out caller-allocates) (array fixed-size=3) (optional): newton
 *   metres about its centre of mass
 *
 * What the air did to a body in the last lrg_air_forces_apply().
 *
 * Returns: %FALSE when it was left alone
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_forces_get_body_force (LrgAirForces *self,
                                        guint         body,
                                        gfloat       *out_force,
                                        gfloat       *out_torque);

/**
 * lrg_air_drag_on_shape:
 * @shape: a sphere, capsule, cylinder, box, hull or a compound of them
 * @density: of the air in kg/m3
 * @wind: (array fixed-size=3): velocity of the air against the shape, in its
 *   own space, m/s
 * @spin: (array fixed-size=3) (nullable): how it turns, in its own space,
 *   rad/s
 * @roughness: see lrg_air_forces_set_body()
 * @out_force: (out caller-allocates) (array fixed-size=3): newton
 * @out_torque: (out caller-allocates) (array fixed-size=3): newton metres about
 *   its origin
 *
 * The force of an even wind on a shape.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_drag_on_shape (LrgPhysicsShape *shape,
                            gfloat           density,
                            const gfloat    *wind,
                            const gfloat    *spin,
                            gfloat           roughness,
                            gfloat          *out_force,
                            gfloat          *out_torque);

/**
 * lrg_air_drag_on_person:
 * @density: of the air in kg/m3
 * @wind: (array fixed-size=3): velocity of the air against the person, m/s
 * @out_force: (out caller-allocates) (array fixed-size=3): newton
 *
 * The force on somebody who stands: 0.6 m2 of drag area, the mean of clothed
 * people in a wind tunnel (Penwarden, Grigg and Rayment 1978).  For character
 * controllers, which are no bodies: divide by 75 kg, and compare with the 0.6
 * or so of their weight that shoes hold.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_drag_on_person (gfloat        density,
                             const gfloat *wind,
                             gfloat       *out_force);

/**
 * lrg_air_flow_push_person:
 * @self: an #LrgAirFlow
 * @point: (array fixed-size=3): the middle of the body
 * @mass: kg, 75 or so
 * @grip: how much of the weight shoes hold: 0.6 on a dry floor, 0.1 on ice, 0
 *   for somebody who falls, jumps or floats
 * @dt: seconds
 * @velocity: (inout) (array fixed-size=3): of the person, m/s
 *
 * What the air does in a step to a person that a game moves by itself, with a
 * character controller say: a wind that pushes, the pull of a hole that air
 * leaves by.  Nothing happens while the shoes hold; what is more than that
 * gets the person going.
 *
 * Returns: the force against what the shoes hold: from about 0.3 on a person
 *   leans against it, from 1 on they slide.  %G_MAXDOUBLE without any grip
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_flow_push_person (LrgAirFlow   *self,
                                  const gfloat *point,
                                  gfloat        mass,
                                  gfloat        grip,
                                  gfloat        dt,
                                  gfloat       *velocity);

G_END_DECLS
