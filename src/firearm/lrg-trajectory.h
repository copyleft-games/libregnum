/* lrg-trajectory.h - a bullet in the air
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
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgDragCurve:
 * @LRG_DRAG_CURVE_G1: a flat base and a short, round nose: pistol bullets
 * @LRG_DRAG_CURVE_G7: a long nose and a boat tail: rifle bullets
 * @LRG_DRAG_CURVE_BALL: a ball: shot
 * @LRG_DRAG_CURVE_ROUGH: a splinter that tumbles
 *
 * How the drag of a shape goes with its Mach number, of the standard projectiles that
 * ballistic coefficients are given for.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_DRAG_CURVE_G1,
	LRG_DRAG_CURVE_G7,
	LRG_DRAG_CURVE_BALL,
	LRG_DRAG_CURVE_ROUGH
} LrgDragCurve;

LRG_AVAILABLE_IN_ALL
GType lrg_drag_curve_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DRAG_CURVE (lrg_drag_curve_get_type ())

/**
 * lrg_drag_curve_get:
 * @curve: which
 * @mach: speed by that of sound
 *
 * Returns: the drag coefficient of the standard projectile
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_drag_curve_get (LrgDragCurve curve,
                            gdouble      mach);

typedef struct _LrgTrajectoryBody LrgTrajectoryBody;

/**
 * LrgTrajectoryBody:
 * @mass: kg
 * @diameter: m
 * @length: m; 0 for a ball
 * @curve: how its drag goes with the speed
 * @coefficient: its ballistic coefficient for that curve, as makers print it (lb/in²); 0:
 *   it has the drag of the standard projectile, by its own size and mass
 * @tracer: kg of what burns in its base; 0 for none
 * @burns: s that it does
 * @dark: s after the muzzle until it begins to
 *
 * What flies.
 *
 * Since: 0.52
 */
struct _LrgTrajectoryBody
{
	gdouble      mass;
	gdouble      diameter;
	gdouble      length;
	LrgDragCurve curve;
	gdouble      coefficient;
	gdouble      tracer;
	gdouble      burns;
	gdouble      dark;
};

typedef struct _LrgTrajectoryAir LrgTrajectoryAir;

/**
 * LrgTrajectoryAir:
 * @density: kg/m³; 1.225 at 15 °C by the sea
 * @sound: m/s, the speed of sound
 * @wind: (array fixed-size=3): m/s
 * @gravity: m/s² downwards
 *
 * What it flies through.  lrg_trajectory_air_init() gives still air at 15 °C.
 *
 * Since: 0.52
 */
struct _LrgTrajectoryAir
{
	gdouble density;
	gdouble sound;
	gdouble wind[3];
	gdouble gravity;
};

/**
 * lrg_trajectory_air_init:
 * @air: (out caller-allocates): still air at 15 °C
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_trajectory_air_init (LrgTrajectoryAir *air);

/**
 * lrg_trajectory_air_set_weather:
 * @air: the air
 * @celsius: °C
 * @pressure: Pa; 101325 by the sea
 * @humidity: 0 to 1
 *
 * Sets its density and the speed of sound.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_trajectory_air_set_weather (LrgTrajectoryAir *air,
                                     gdouble           celsius,
                                     gdouble           pressure,
                                     gdouble           humidity);

typedef struct _LrgTrajectory LrgTrajectory;

/**
 * LrgTrajectory:
 * @position: (array fixed-size=3): m
 * @velocity: (array fixed-size=3): m/s
 * @spin: radians a second, over 0 to the right as seen from behind
 * @time: s since the muzzle
 * @mass: kg that are left of it: a tracer burns away
 *
 * Where a bullet is and where it goes.  A plain value: copy it, save it.
 *
 * Since: 0.52
 */
struct _LrgTrajectory
{
	gdouble position[3];
	gdouble velocity[3];
	gdouble spin;
	gdouble time;
	gdouble mass;
};

/**
 * lrg_trajectory_init:
 * @self: (out caller-allocates): at the muzzle
 * @body: what flies
 * @position: (array fixed-size=3): m
 * @velocity: (array fixed-size=3): m/s
 * @twist: m of barrel in which it is turned once, over 0 to the right; 0: not at all
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_trajectory_init (LrgTrajectory           *self,
                          const LrgTrajectoryBody *body,
                          const gdouble           *position,
                          const gdouble           *velocity,
                          gdouble                  twist);

/**
 * lrg_trajectory_step:
 * @self: a trajectory
 * @body: what flies
 * @air: what through
 * @seconds: how long
 *
 * Lets it fly: drag by its speed against the wind, gravity, and the drift of a spinning
 * bullet to the side.  Steps of 1/60 s or shorter give the same path.
 *
 * Returns: whether its tracer burns
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_trajectory_step (LrgTrajectory           *self,
                              const LrgTrajectoryBody *body,
                              const LrgTrajectoryAir  *air,
                              gdouble                  seconds);

/**
 * lrg_trajectory_get_mach:
 * @self: a trajectory
 * @air: what through
 *
 * Returns: its speed against the air by that of sound
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_trajectory_get_mach (const LrgTrajectory    *self,
                                 const LrgTrajectoryAir *air);

/**
 * lrg_trajectory_get_stability:
 * @self: a trajectory
 * @body: what flies
 * @air: what through
 *
 * By Miller's rule.
 *
 * Returns: above 1 its spin holds the nose in front, from 1.4 on it does so well
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_trajectory_get_stability (const LrgTrajectory     *self,
                                      const LrgTrajectoryBody *body,
                                      const LrgTrajectoryAir  *air);

/**
 * lrg_trajectory_find_elevation:
 * @body: what flies
 * @air: what through
 * @speed: m/s out of the muzzle
 * @twist: m of barrel for one turn
 * @sight: m that the sight is above the barrel
 * @distance: m at which the bullet shall be where the sight looks
 * @out_aside: (out) (optional): radians to the left that the barrel has to look for it
 *
 * Zeroes a gun.
 *
 * Returns: radians that the barrel looks up against the line of sight; NAN when it does not
 *   reach that far
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_trajectory_find_elevation (const LrgTrajectoryBody *body,
                                       const LrgTrajectoryAir  *air,
                                       gdouble                  speed,
                                       gdouble                  twist,
                                       gdouble                  sight,
                                       gdouble                  distance,
                                       gdouble                 *out_aside);

G_END_DECLS
