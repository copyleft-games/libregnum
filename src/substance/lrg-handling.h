/* lrg-handling.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What it takes to lift, push or tip a thing, what people can do, how much each part
 * of them weighs, and what a shelf bears: the numbers of weight that others ask for.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-contact-solver.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-ragdoll.h"
#include "../destruction/lrg-destruction-material.h"
#include "lrg-layers.h"
#include "lrg-mass.h"

G_BEGIN_DECLS

/* --- a thing that stands --- */

typedef struct _LrgHandling LrgHandling;

/**
 * LrgHandling:
 * @weight: N
 * @push: N that make it slide, level and low
 * @keep: N that keep it sliding
 * @tip: N at the height of the hands that make it tip over its far edge
 * @tips: whether it tips before it slides
 * @steepest: the slope on which it falls over by itself, radians
 * @effort: J to bring it up onto that edge, from where it falls by itself
 *
 * What it takes to move a thing that stands on a level floor.
 *
 * Since: 0.37
 */
struct _LrgHandling
{
	gdouble  weight;
	gdouble  push;
	gdouble  keep;
	gdouble  tip;
	gboolean tips;
	gdouble  steepest;
	gdouble  effort;
};

LRG_AVAILABLE_IN_ALL
GType lrg_handling_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HANDLING (lrg_handling_get_type ())

/**
 * lrg_handling_copy:
 * @self: an #LrgHandling
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgHandling * lrg_handling_copy (const LrgHandling *self);

/**
 * lrg_handling_free:
 * @self: (transfer full) (nullable): an #LrgHandling
 *
 * Frees it.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_handling_free (LrgHandling *self);

/**
 * lrg_handling_init:
 * @self: (out caller-allocates): an #LrgHandling
 * @mass: what it weighs and where it balances
 * @low: (array fixed-size=3): the lowest corner of its foot in the same coordinates, y up
 * @high: (array fixed-size=3): the highest corner of its box
 * @direction: (array fixed-size=3): where it is pushed to; its y does not count
 * @hands: how high above the floor, m
 * @friction_at_rest: between it and the floor
 * @friction: while it slides
 * @gravity: m/s2
 *
 * Returns: %FALSE for something that weighs nothing
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_handling_init (LrgHandling   *self,
                            const LrgMass *mass,
                            const gdouble *low,
                            const gdouble *high,
                            const gdouble *direction,
                            gdouble        hands,
                            gdouble        friction_at_rest,
                            gdouble        friction,
                            gdouble        gravity);

/* --- people --- */

/**
 * lrg_handling_get_push_force:
 * @traction: friction between shoe and floor
 * @braced: with the shoulder or the back, feet against something
 * @body_mass: of who pushes, kg
 *
 * How hard one person can push now and then: 100 N on a slippery floor (0.2 to 0.3),
 * 200 N on a usual one (0.6), 300 N on a rough one (0.9 and more), half a kilonewton
 * braced against a wall or a step: MIL-STD-1472F (1999), table XVIII, for men and for a
 * short time, after Kroemer; women two thirds of that, two people twice as much.  Never
 * more than the shoes hold.
 *
 * Returns: N
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_handling_get_push_force (gdouble  traction,
                                     gboolean braced,
                                     gdouble  body_mass);

/**
 * lrg_handling_get_lift_limit:
 * @reach: from between the ankles to the hands, m
 * @height: of the hands above the floor, m
 * @distance: how far up it is lifted, m
 * @turn: how far the body is turned to the side, degrees
 *
 * What nearly everybody can lift without harm: the equation of NIOSH (Waters and
 * others 1993) for a good grip and seldom lifts, 23 kg at best.  Strong people lift
 * two or three times that, once.
 *
 * Returns: kg
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_handling_get_lift_limit (gdouble reach,
                                     gdouble height,
                                     gdouble distance,
                                     gdouble turn);

/**
 * lrg_handling_get_shift:
 * @body_mass: of who carries, kg
 * @load: kg
 * @reach: from the balance point of the body to that of the load, m
 *
 * How far the common balance point is from that of the body alone; who carries leans
 * the other way by as much.
 *
 * Returns: m
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_handling_get_shift (gdouble body_mass,
                                gdouble load,
                                gdouble reach);

/**
 * LrgBodySegment:
 * @LRG_BODY_SEGMENT_HEAD: with the neck
 * @LRG_BODY_SEGMENT_TRUNK: from shoulders to hips
 * @LRG_BODY_SEGMENT_UPPER_ARM: one of them
 * @LRG_BODY_SEGMENT_FOREARM: one of them
 * @LRG_BODY_SEGMENT_HAND: one of them
 * @LRG_BODY_SEGMENT_THIGH: one of them
 * @LRG_BODY_SEGMENT_SHANK: one of them
 * @LRG_BODY_SEGMENT_FOOT: one of them
 *
 * Parts of a person that are weighed apart.
 *
 * Since: 0.37
 */
typedef enum
{
	LRG_BODY_SEGMENT_HEAD,
	LRG_BODY_SEGMENT_TRUNK,
	LRG_BODY_SEGMENT_UPPER_ARM,
	LRG_BODY_SEGMENT_FOREARM,
	LRG_BODY_SEGMENT_HAND,
	LRG_BODY_SEGMENT_THIGH,
	LRG_BODY_SEGMENT_SHANK,
	LRG_BODY_SEGMENT_FOOT
} LrgBodySegment;

LRG_AVAILABLE_IN_ALL
GType lrg_body_segment_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BODY_SEGMENT (lrg_body_segment_get_type ())

/**
 * lrg_body_segment_get_share:
 * @segment: a part of the body
 * @female: 0 for a man, 1 for a woman, or in between
 *
 * Returns: its share of the weight of the whole (de Leva 1996)
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_body_segment_get_share (LrgBodySegment segment,
                                    gdouble        female);

/**
 * lrg_body_segment_from_bone:
 * @bone: the name of a bone, "LeftForeArm", "thigh_r", "spine_02"
 * @segment: (out): of which part it is
 *
 * Returns: %FALSE when the name says nothing
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_body_segment_from_bone (const gchar    *bone,
                                     LrgBodySegment *segment);

/**
 * lrg_physics_asset_set_person_mass:
 * @self: the parts of a ragdoll
 * @mass: of the person, kg
 * @female: 0 for a man, 1 for a woman, or in between
 *
 * Gives each part the weight that part of a person has.  Several bones of one
 * segment share it by their volume; what is missing in the asset goes to all others.
 *
 * Returns: %FALSE, and nothing is changed, when a bone cannot be told
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_physics_asset_set_person_mass (LrgPhysicsAsset *self,
                                            gdouble          mass,
                                            gdouble          female);

/* --- what bears --- */

typedef struct _LrgShelf LrgShelf;

/**
 * LrgShelf:
 * @sag: how far its middle hangs down, m
 * @stress: at its most strained face, Pa
 * @bears: kg spread over it that break it; %NAN when its strength is not known
 * @holds: whether it holds what is on it
 *
 * A board on two supports.
 *
 * Since: 0.37
 */
struct _LrgShelf
{
	gdouble  sag;
	gdouble  stress;
	gdouble  bears;
	gboolean holds;
};

LRG_AVAILABLE_IN_ALL
GType lrg_shelf_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SHELF (lrg_shelf_get_type ())

/**
 * lrg_shelf_copy:
 * @self: an #LrgShelf
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgShelf * lrg_shelf_copy (const LrgShelf *self);

/**
 * lrg_shelf_free:
 * @self: (transfer full) (nullable): an #LrgShelf
 *
 * Frees it.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_shelf_free (LrgShelf *self);

/**
 * lrg_shelf_init:
 * @self: (out caller-allocates): an #LrgShelf
 * @layers: what the board is made of; the outermost counts
 * @length: between its supports, m
 * @depth: from front to back, m
 * @thickness: m
 * @load: kg on it, spread evenly
 * @gravity: m/s2
 *
 * A shelf with things on it, by the theory of beams: 5 w L^4 / (384 E I), with its
 * own weight.  Its strength is the "bending-strength" of the material, or its
 * "tensile-strength".
 *
 * Returns: %FALSE when its stiffness is not known
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_shelf_init (LrgShelf  *self,
                         LrgLayers *layers,
                         gdouble    length,
                         gdouble    depth,
                         gdouble    thickness,
                         gdouble    load,
                         gdouble    gravity);

/**
 * lrg_handling_get_rope_pull:
 * @mass: of a metre of it, kg/m
 * @length: of the rope, m
 * @across: between its ends, level, m
 * @up: between its ends, upwards, m
 * @gravity: m/s2
 *
 * What a rope or chain that hangs between two points pulls at the higher one, by the
 * catenary.
 *
 * Returns: N, infinite when it is shorter than the way
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_handling_get_rope_pull (gdouble mass,
                                    gdouble length,
                                    gdouble across,
                                    gdouble up,
                                    gdouble gravity);

/**
 * lrg_layers_fill_destruction_material:
 * @self: what something is made of
 * @layer: the layer that breaks, 0 for the outermost
 * @material: (transfer none): what a destructible breaks by
 *
 * Gives it the density of the material, so that pieces and what a structure bears
 * weigh what they are made of.
 *
 * Returns: %FALSE when its density is not known
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_layers_fill_destruction_material (LrgLayers              *self,
                                               guint                   layer,
                                               LrgDestructionMaterial *material);

/* --- pushing --- */

#define LRG_TYPE_PUSHER (lrg_pusher_get_type ())

/**
 * LrgPusher:
 *
 * Somebody or something that pushes a body with no more than some force until it is
 * as fast as they are.  Light things go along, heavy ones stay where they are.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPusher, lrg_pusher, LRG, PUSHER, LrgPhysicsConstraint)

/**
 * lrg_pusher_new:
 * @world: where the bodies are
 *
 * Returns: (transfer full): it pushes nothing yet
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgPusher * lrg_pusher_new (LrgDynamicsWorld *world);

/**
 * lrg_pusher_push:
 * @self: an #LrgPusher
 * @body: which body
 * @point: (array fixed-size=3): where the hands are, in the world
 * @velocity: (array fixed-size=3): how fast they go
 * @force: N at most
 *
 * Pushes until it is told something else.  Call it as often as the hands move.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_pusher_push (LrgPusher    *self,
                      guint         body,
                      const gfloat *point,
                      const gfloat *velocity,
                      gfloat        force);

/**
 * lrg_pusher_release:
 * @self: an #LrgPusher
 *
 * Lets go.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_pusher_release (LrgPusher *self);

/**
 * lrg_pusher_get_force:
 * @self: an #LrgPusher
 *
 * Returns: with how much it pushed in the last step, N
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_pusher_get_force (LrgPusher *self);

G_END_DECLS
