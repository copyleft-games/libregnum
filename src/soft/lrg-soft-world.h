/* lrg-soft-world.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftWorld: steps rods and soft bodies, with whatever they touch.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-cloth.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-rope.h"
#include "lrg-soft-thing.h"

G_BEGIN_DECLS

/**
 * LRG_SOFT_MAX_SUBSTEPS:
 *
 * The most parts one step is cut into.
 *
 * Since: 0.41
 */
#define LRG_SOFT_MAX_SUBSTEPS (64u)

typedef struct _LrgSoftReport LrgSoftReport;

/**
 * LrgSoftReport:
 * @n_awake: things that were worked out
 * @n_points: their nodes and corners
 * @n_touches: places at which something touched
 * @n_solves: how often a system was solved
 * @n_rounds: rounds of conjugate gradients in all of them; 0: strands alone, which are
 *   solved at once
 * @error: the largest part of a push that was left over when a solve was stopped; well
 *   below 0.01 things are as stiff as their material, above it softer
 * @stiffness: the least of its material's stiffness that a soft body was worked out with;
 *   1: all of it.  Less for what is too hard for cubes of its size, such as metal: that is
 *   for rods and bodies
 *
 * What the last step was.
 *
 * Since: 0.41
 */
struct _LrgSoftReport
{
	guint   n_awake;
	guint   n_points;
	guint   n_touches;
	guint   n_solves;
	guint   n_rounds;
	gdouble error;
	gdouble stiffness;
};

LRG_AVAILABLE_IN_ALL
GType lrg_soft_report_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SOFT_REPORT (lrg_soft_report_get_type ())

/**
 * lrg_soft_report_copy:
 * @self: an #LrgSoftReport
 *
 * Returns: (transfer full): another one like it
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgSoftReport * lrg_soft_report_copy (const LrgSoftReport *self);

/**
 * lrg_soft_report_free:
 * @self: (transfer full): an #LrgSoftReport
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_report_free (LrgSoftReport *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgSoftReport, lrg_soft_report_free)

/**
 * LrgSoftAirFunc:
 * @points: (array length=n_floats): x, y and z of places in the world, m
 * @velocities: (array length=n_floats): what to fill in: the wind there, m/s; zeros at first
 * @n_floats: three for each place
 * @user_data: what was given with it
 *
 * Asked once a step for each thing, on the thread that steps.
 *
 * Since: 0.41
 */
typedef void (*LrgSoftAirFunc) (const gfloat *points,
                                gfloat       *velocities,
                                guint         n_floats,
                                gpointer      user_data);

/**
 * LrgSoftFrictionFunc:
 * @thing: a soft thing
 * @other: (nullable): the soft thing it touches
 * @body: else the body it touches; %LRG_DYNAMICS_WORLD_BODY for a collider
 * @out_at_rest: what holds before it slides; filled in with that of the world
 * @out_sliding: what brakes while it slides; filled in with that of the world
 * @user_data: what was given with it
 *
 * Asked once for each two that touch, and again after they parted.
 *
 * Since: 0.41
 */
typedef void (*LrgSoftFrictionFunc) (LrgSoftThing *thing,
                                     LrgSoftThing *other,
                                     guint         body,
                                     gdouble      *out_at_rest,
                                     gdouble      *out_sliding,
                                     gpointer      user_data);

#define LRG_TYPE_SOFT_WORLD (lrg_soft_world_get_type ())

/**
 * LrgSoftWorld:
 *
 * Whatever touches is one system and solved as one, so that a crate on a cushion is as
 * stable as a feather.  The result does not depend on the number of threads.  All functions
 * belong to one thread, that of the #LrgDynamicsWorld if there is one.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSoftWorld, lrg_soft_world, LRG, SOFT_WORLD, GObject)

/**
 * lrg_soft_world_new:
 *
 * Returns: (transfer full): empty, with 9.81 m/s2 downwards and still air
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgSoftWorld * lrg_soft_world_new (void);

/**
 * lrg_soft_world_set_physics:
 * @self: an #LrgSoftWorld
 * @physics: (nullable): bodies it is to touch; %NULL: none
 * @layer_mask: of which layers
 *
 * From then on it steps itself with each substep of @physics, and takes its gravity.  Bodies
 * feel what they touch.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_set_physics (LrgSoftWorld     *self,
                                 LrgDynamicsWorld *physics,
                                 guint32           layer_mask);

/**
 * lrg_soft_world_get_physics:
 * @self: an #LrgSoftWorld
 *
 * Returns: (transfer none) (nullable): the bodies it touches
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgDynamicsWorld * lrg_soft_world_get_physics (LrgSoftWorld *self);

/**
 * lrg_soft_world_add:
 * @self: an #LrgSoftWorld
 * @thing: (transfer none): something soft that is in no world yet
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_add (LrgSoftWorld *self,
                         LrgSoftThing *thing);

/**
 * lrg_soft_world_remove:
 * @self: an #LrgSoftWorld
 * @thing: something soft
 *
 * Returns: %FALSE when it was not in it
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_world_remove (LrgSoftWorld *self,
                                LrgSoftThing *thing);

/**
 * lrg_soft_world_get_n_things:
 * @self: an #LrgSoftWorld
 *
 * Returns: how many are in it
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_world_get_n_things (LrgSoftWorld *self);

/**
 * lrg_soft_world_get_thing:
 * @self: an #LrgSoftWorld
 * @index: 0 to one less than there are
 *
 * Returns: (transfer none) (nullable): that one
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgSoftThing * lrg_soft_world_get_thing (LrgSoftWorld *self,
                                         guint         index);

/**
 * lrg_soft_world_step:
 * @self: an #LrgSoftWorld
 * @dt: s, up to 0.1
 *
 * For a world without bodies; one with bodies is stepped by them, and this does nothing.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_step (LrgSoftWorld *self,
                          gdouble       dt);

/**
 * lrg_soft_world_set_gravity:
 * @self: an #LrgSoftWorld
 * @gravity: (array fixed-size=3): m/s2
 *
 * Until there are bodies, whose gravity counts then.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_set_gravity (LrgSoftWorld *self,
                                 const gfloat *gravity);

/**
 * lrg_soft_world_set_quality:
 * @self: an #LrgSoftWorld
 * @substeps: parts of a step, 1 to %LRG_SOFT_MAX_SUBSTEPS; 4 at first
 * @rounds: the most rounds of conjugate gradients in a solve, 1 to 1000; 60 at first
 *
 * More parts keep fast swings going longer and nearer to their note.  Rounds that do not
 * suffice make things softer than their material: see #LrgSoftReport.error.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_set_quality (LrgSoftWorld *self,
                                 guint         substeps,
                                 guint         rounds);

/**
 * lrg_soft_world_get_quality:
 * @self: an #LrgSoftWorld
 * @out_substeps: (out) (optional): parts of a step
 * @out_rounds: (out) (optional): the most rounds
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_get_quality (LrgSoftWorld *self,
                                 guint        *out_substeps,
                                 guint        *out_rounds);

/**
 * lrg_soft_world_set_threads:
 * @self: an #LrgSoftWorld
 * @threads: how many; 0, as at first: as many as the machine has, up to eight
 *
 * It changes the time and nothing else.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_set_threads (LrgSoftWorld *self,
                                 guint         threads);

/**
 * lrg_soft_world_set_laws:
 * @self: an #LrgSoftWorld
 * @damping: how fast swings die away, by nature
 * @yielding: 1: what bends too far stays bent; 0: nothing does
 * @comes_back: s in which two thirds of a dent in something like foam are gone; 0: never
 *
 * 1, 1 and 1.5 at first.  The last is a guess.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_set_laws (LrgSoftWorld *self,
                              gdouble       damping,
                              gdouble       yielding,
                              gdouble       comes_back);

/**
 * lrg_soft_world_set_friction:
 * @self: an #LrgSoftWorld
 * @at_rest: 0.6 at first
 * @sliding: 0.5 at first
 *
 * For all that no #LrgSoftFrictionFunc knows better.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_set_friction (LrgSoftWorld *self,
                                  gdouble       at_rest,
                                  gdouble       sliding);

/**
 * lrg_soft_world_set_friction_func:
 * @self: an #LrgSoftWorld
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): who knows how two rub
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_set_friction_func (LrgSoftWorld       *self,
                                       LrgSoftFrictionFunc func,
                                       gpointer            user_data,
                                       GDestroyNotify      destroy);

/**
 * lrg_soft_world_set_air:
 * @self: an #LrgSoftWorld
 * @density: kg/m3; 1.2 at first, 0: none
 * @wind: (array fixed-size=3) (nullable): m/s, the same everywhere; %NULL: still
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_set_air (LrgSoftWorld *self,
                             gdouble       density,
                             const gfloat *wind);

/**
 * lrg_soft_world_set_air_func:
 * @self: an #LrgSoftWorld
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): the wind at each place, instead of the same everywhere
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_set_air_func (LrgSoftWorld  *self,
                                  LrgSoftAirFunc func,
                                  gpointer       user_data,
                                  GDestroyNotify destroy);

/**
 * lrg_soft_world_add_collider:
 * @self: an #LrgSoftWorld
 * @shape: a capsule, a sphere, a box, anything
 * @matrix: (array fixed-size=16): its place in the world, by columns, without a scale
 *
 * Something hard that is no body and feels nothing, such as the head and shoulders under
 * hair.
 *
 * Returns: a number for it
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_world_add_collider (LrgSoftWorld    *self,
                                   LrgPhysicsShape *shape,
                                   const gfloat    *matrix);

/**
 * lrg_soft_world_move_collider:
 * @self: an #LrgSoftWorld
 * @collider: its number
 * @matrix: (array fixed-size=16): where it is at the end of the coming step
 *
 * Returns: %FALSE when it is gone
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_world_move_collider (LrgSoftWorld *self,
                                       guint         collider,
                                       const gfloat *matrix);

/**
 * lrg_soft_world_get_collider_push:
 * @self: an #LrgSoftWorld
 * @collider: its number
 * @out_push: (out caller-allocates) (array fixed-size=3): N on it by what is soft, a mean over
 *   the last step in which that moved
 *
 * Returns: %FALSE when it is gone
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_world_get_collider_push (LrgSoftWorld *self,
                                           guint         collider,
                                           gfloat       *out_push);

/**
 * lrg_soft_world_remove_collider:
 * @self: an #LrgSoftWorld
 * @collider: its number
 *
 * Returns: %FALSE when it was gone
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_world_remove_collider (LrgSoftWorld *self,
                                         guint         collider);

/**
 * lrg_soft_world_add_cloth:
 * @self: an #LrgSoftWorld
 * @cloth: (transfer none): cloth that is to touch what is soft
 *
 * Its corners lie on soft bodies and press them.  Who steps the cloth goes on doing so.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_add_cloth (LrgSoftWorld *self,
                               LrgCloth     *cloth);

/**
 * lrg_soft_world_remove_cloth:
 * @self: an #LrgSoftWorld
 * @cloth: cloth
 *
 * Returns: %FALSE when it was not in it
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_world_remove_cloth (LrgSoftWorld *self,
                                      LrgCloth     *cloth);

/**
 * lrg_soft_world_add_rope:
 * @self: an #LrgSoftWorld
 * @rope: (transfer none): a rope that is to touch what is soft
 * @mass: kg by metre: a rope has none of its own
 * @radius: m
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_add_rope (LrgSoftWorld *self,
                              LrgRope      *rope,
                              gdouble       mass,
                              gdouble       radius);

/**
 * lrg_soft_world_remove_rope:
 * @self: an #LrgSoftWorld
 * @rope: a rope
 *
 * Returns: %FALSE when it was not in it
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_world_remove_rope (LrgSoftWorld *self,
                                     LrgRope      *rope);

/**
 * lrg_soft_world_get_report:
 * @self: an #LrgSoftWorld
 * @out_report: (out caller-allocates): what the last step was
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_world_get_report (LrgSoftWorld  *self,
                                LrgSoftReport *out_report);

G_END_DECLS
