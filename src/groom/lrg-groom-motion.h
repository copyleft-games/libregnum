/* lrg-groom-motion.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroomMotion: hair that swings.  A few strands of a coat, its guides, are worked out
 * as rods by the soft solver; all others follow the guides round them.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-physics-shape.h"
#include "../soft/lrg-soft-world.h"
#include "../soft/lrg-soft-rods.h"
#include "../substance/lrg-coat-water.h"
#include "lrg-groom-coat.h"

G_BEGIN_DECLS

/**
 * LRG_GROOM_MOTION_MAX_GUIDES:
 *
 * The most strands of a coat that are worked out.
 *
 * Since: 0.40
 */
#define LRG_GROOM_MOTION_MAX_GUIDES (255u)

typedef struct _LrgGroomMotionReport LrgGroomMotionReport;

/**
 * LrgGroomMotionReport:
 * @guides: strands that are worked out
 * @strands: that follow them
 * @nodes: of all guides
 * @asleep: whether nothing moves
 * @lag: how far the tips are from where they rest dry in still air, m, the mean
 * @stretch: how much longer a guide is than at rest, the most of all, 0.01 for 1 %
 * @inside: how deep a guide is in the skin or a collider at the worst place, m
 * @milliseconds: that the last step took
 *
 * What the last step was.
 *
 * Since: 0.40
 */
struct _LrgGroomMotionReport
{
	guint    guides;
	guint    strands;
	guint    nodes;
	gboolean asleep;
	gdouble  lag;
	gdouble  stretch;
	gdouble  inside;
	gdouble  milliseconds;
};

#define LRG_TYPE_GROOM_MOTION (lrg_groom_motion_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroomMotion, lrg_groom_motion, LRG, GROOM_MOTION, GObject)

/**
 * lrg_groom_motion_new:
 * @coat: a coat, in metres
 * @layer: the layer of it that is to move
 * @guides: how many of its strands to work out, 1 to %LRG_GROOM_MOTION_MAX_GUIDES
 * @material: what a strand is made of, such as `human-hair`; its `fibre-stiffness`,
 *   `fibre-density` and `fibre-radius` count
 * @error: (nullable): return location for a #GError
 *
 * Each guide is one hair as it is, with the stiffness, weight and thickness of its
 * material, clamped in the skin.  At rest, as it was combed, the coat looks as it was
 * grown.
 *
 * Returns: (transfer full) (nullable): the motion, %NULL when the layer is not there, is
 *   empty, or the material is unknown
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgGroomMotion * lrg_groom_motion_new (LrgGroomCoat  *coat,
                                       guint          layer,
                                       guint          guides,
                                       const gchar   *material,
                                       GError       **error);

/**
 * lrg_groom_motion_get_coat:
 * @self: an #LrgGroomMotion
 *
 * Returns: (transfer none): the coat that moves
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgGroomCoat * lrg_groom_motion_get_coat (LrgGroomMotion *self);

/**
 * lrg_groom_motion_get_rods:
 * @self: an #LrgGroomMotion
 *
 * Returns: (transfer none): the guides, for whoever cuts or pulls them
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgSoftRods * lrg_groom_motion_get_rods (LrgGroomMotion *self);

/**
 * lrg_groom_motion_set_skin:
 * @self: an #LrgGroomMotion
 * @skin: (nullable): the mesh it grew on; %NULL for none that is in the way
 *
 * Keeps the strands off the skin: a coarse field of the distance to it, 32 cells along
 * its longest side, for those that follow, and balls that fill it for the guides.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_motion_set_skin (LrgGroomMotion    *self,
                                const LrgMeshData *skin);

/**
 * lrg_groom_motion_add_collider:
 * @self: an #LrgGroomMotion
 * @shape: such as a capsule for a neck and shoulders
 * @matrix: (array fixed-size=16): where it is in the world
 *
 * The hair settles once more in the next step, for it rests on this now.  Colliders that
 * lie in each other, or in the skin, where hair hangs push it to and fro between them.
 *
 * Returns: its number
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
guint lrg_groom_motion_add_collider (LrgGroomMotion  *self,
                                     LrgPhysicsShape *shape,
                                     const gfloat    *matrix);

/**
 * lrg_groom_motion_move_collider:
 * @self: an #LrgGroomMotion
 * @collider: its number
 * @matrix: (array fixed-size=16): where it is at the end of the coming step
 *
 * Returns: %FALSE when there is none of that number
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_groom_motion_move_collider (LrgGroomMotion *self,
                                         guint           collider,
                                         const gfloat   *matrix);

/**
 * lrg_groom_motion_set_owner:
 * @self: an #LrgGroomMotion
 * @thing: (nullable): the entity it belongs to; %NULL for what the game says
 *
 * Takes the constants of the part `strands` as they are for @thing (#LrgSubstanceParts).
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_motion_set_owner (LrgGroomMotion *self,
                                 GObject        *thing);

/**
 * lrg_groom_motion_set_water:
 * @self: an #LrgGroomMotion
 * @water: (nullable): where the coat is wet
 *
 * Wet strands are heavier and softer, and the wind takes hold of locks instead of hairs.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_motion_set_water (LrgGroomMotion *self,
                                 LrgCoatWater   *water);

/**
 * lrg_groom_motion_set_wind:
 * @self: an #LrgGroomMotion
 * @x: m/s in the world
 * @y: m/s
 * @z: m/s
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_motion_set_wind (LrgGroomMotion *self,
                                gfloat          x,
                                gfloat          y,
                                gfloat          z);

/**
 * lrg_groom_motion_set_wind_func:
 * @self: an #LrgGroomMotion
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): the wind at each place, instead of the same everywhere
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_motion_set_wind_func (LrgGroomMotion *self,
                                     LrgSoftAirFunc  func,
                                     gpointer        user_data,
                                     GDestroyNotify  destroy);

/**
 * lrg_groom_motion_set_bath:
 * @self: an #LrgGroomMotion
 * @level: how high water stands in the world, m; far below for none
 * @flow: (nullable) (array fixed-size=3): how it moves, m/s
 *
 * Under water hair weighs a quarter of what it does in air, drags the water along and
 * drifts with it.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_motion_set_bath (LrgGroomMotion *self,
                                gdouble         level,
                                const gfloat   *flow);

/**
 * lrg_groom_motion_step:
 * @self: an #LrgGroomMotion
 * @matrix: (array fixed-size=16): where the skin is in the world at the end of the step
 * @dt: s, up to 0.1
 *
 * The first step lets the hair settle and takes some tens of milliseconds.  A skin that is
 * more than a metre away at once was put there and did not fly.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_motion_step (LrgGroomMotion *self,
                            const gfloat   *matrix,
                            gdouble         dt);

/**
 * lrg_groom_motion_get_shifts:
 * @self: an #LrgGroomMotion
 * @n_guides: (out): how many guides
 * @n_nodes: (out): of each
 *
 * Returns: (transfer none) (nullable): four numbers for each node, guide after guide: how
 *   far it is from where it was combed, in the space of the skin, and a 0; all 0 at rest
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_groom_motion_get_shifts (LrgGroomMotion *self,
                                            guint          *n_guides,
                                            guint          *n_nodes);

/**
 * lrg_groom_motion_get_guides:
 * @self: an #LrgGroomMotion
 * @strand: a strand of the layer
 * @guides: (out caller-allocates) (array fixed-size=4): the guides it follows
 * @weights: (out caller-allocates) (array fixed-size=4): how much, 1 in all
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_motion_get_guides (LrgGroomMotion *self,
                                  guint           strand,
                                  guint8         *guides,
                                  gfloat         *weights);

/**
 * lrg_groom_motion_move_mesh:
 * @self: an #LrgGroomMotion
 * @mesh: a mesh of this layer, from lrg_groom_coat_layer_to_mesh() or its wet sister; its
 *   positions and normals are written
 * @detail: the detail it was made in
 * @amount: how much of the motion, 0 .. 1
 *
 * Moves all strands on the processor, for offline pictures.  #LrgGroomComponent does the
 * same on the card.
 *
 * Returns: %FALSE when the mesh is not of this layer
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_groom_motion_move_mesh (LrgGroomMotion *self,
                                     LrgMeshData    *mesh,
                                     LrgGroomDetail  detail,
                                     gfloat          amount);

/**
 * lrg_groom_motion_get_report:
 * @self: an #LrgGroomMotion
 * @report: (out caller-allocates): what the last step was
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_motion_get_report (LrgGroomMotion       *self,
                                  LrgGroomMotionReport *report);

G_END_DECLS
