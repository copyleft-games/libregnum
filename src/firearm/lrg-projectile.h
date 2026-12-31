/* lrg-projectile.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is shot out: how it flies, and what it is made of.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../substance/lrg-failure.h"
#include "lrg-trajectory.h"

G_BEGIN_DECLS

/**
 * LrgProjectilePiece:
 * @LRG_PROJECTILE_PIECE_CORE: what most of its weight is
 * @LRG_PROJECTILE_PIECE_JACKET: the skin around it
 * @LRG_PROJECTILE_PIECE_PENETRATOR: something hard in front of the core or within it
 * @LRG_PROJECTILE_PIECE_TIP: what the nose is closed with
 * @LRG_PROJECTILE_PIECE_HOLLOW: a hole in the nose; it has no material and weighs nothing
 * @LRG_PROJECTILE_PIECE_PAYLOAD: what burns or bursts
 *
 * What a piece of a projectile is for.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_PROJECTILE_PIECE_CORE,
	LRG_PROJECTILE_PIECE_JACKET,
	LRG_PROJECTILE_PIECE_PENETRATOR,
	LRG_PROJECTILE_PIECE_TIP,
	LRG_PROJECTILE_PIECE_HOLLOW,
	LRG_PROJECTILE_PIECE_PAYLOAD
} LrgProjectilePiece;

LRG_AVAILABLE_IN_ALL
GType lrg_projectile_piece_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROJECTILE_PIECE (lrg_projectile_piece_get_type ())

/**
 * LrgProjectileActs:
 * @LRG_PROJECTILE_ACTS_NONE: it does nothing when it hits
 * @LRG_PROJECTILE_ACTS_BURNS: it flashes up on what is hard, and lights what burns
 * @LRG_PROJECTILE_ACTS_BURSTS: it goes off there
 *
 * What a payload does.
 *
 * Since: 0.53
 */
typedef enum
{
	LRG_PROJECTILE_ACTS_NONE,
	LRG_PROJECTILE_ACTS_BURNS,
	LRG_PROJECTILE_ACTS_BURSTS
} LrgProjectileActs;

LRG_AVAILABLE_IN_ALL
GType lrg_projectile_acts_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROJECTILE_ACTS (lrg_projectile_acts_get_type ())

typedef struct _LrgProjectilePart LrgProjectilePart;

/**
 * LrgProjectilePart:
 * @piece: what it is for
 * @material: (nullable): the name of its #LrgSubstance; %NULL for a hollow
 * @mass: kg
 * @width: m across; 0 when nobody said it
 * @length: m along; 0 when nobody said it
 * @acts: what a payload does when it hits.  Since 0.53
 *
 * One part of a projectile.
 *
 * Since: 0.52
 */
struct _LrgProjectilePart
{
	LrgProjectilePiece piece;
	const gchar       *material;
	gdouble            mass;
	gdouble            width;
	gdouble            length;
	LrgProjectileActs  acts;
};

#define LRG_TYPE_PROJECTILE (lrg_projectile_get_type ())

/**
 * LrgProjectile:
 *
 * A kind of bullet.  It never changes once it is made.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgProjectile, lrg_projectile, LRG, PROJECTILE, GObject)

/**
 * lrg_projectile_new_from_data:
 * @data: the text of a *.projectile.yaml
 * @length: its length, or -1
 * @source: (nullable): what errors call it
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the projectile, or %NULL (%LRG_FIREARM_ERROR)
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgProjectile * lrg_projectile_new_from_data (const gchar  *data,
                                              gssize        length,
                                              const gchar  *source,
                                              GError      **error);

/**
 * lrg_projectile_new_from_file:
 * @path: a *.projectile.yaml
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the projectile, or %NULL
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgProjectile * lrg_projectile_new_from_file (const gchar  *path,
                                              GError      **error);

/**
 * lrg_projectile_find:
 * @name: a file, or the name of one in a folder `projectiles` of the project or the engine
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the projectile, or %NULL
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgProjectile * lrg_projectile_find (const gchar  *name,
                                     GError      **error);

/**
 * lrg_projectile_list:
 *
 * Returns: (transfer full) (array zero-terminated=1): names that lrg_projectile_find() knows
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_projectile_list (void);

/**
 * lrg_projectile_get_name:
 * @self: an #LrgProjectile
 *
 * Returns: (nullable): what its file calls it
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_projectile_get_name (LrgProjectile *self);

/**
 * lrg_projectile_get_body:
 * @self: an #LrgProjectile
 * @out: (out caller-allocates): how it flies
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_projectile_get_body (LrgProjectile     *self,
                              LrgTrajectoryBody *out);

/**
 * lrg_projectile_get_part:
 * @self: an #LrgProjectile
 * @index: which
 * @out: (out caller-allocates): what it is made of; @material belongs to @self
 *
 * Returns: %FALSE after the last one
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_projectile_get_part (LrgProjectile     *self,
                                  guint              index,
                                  LrgProjectilePart *out);

/**
 * LRG_GRAIN:
 *
 * One grain in kg: bullets are sold by it.
 *
 * Since: 0.53
 */
#define LRG_GRAIN (6.479891e-5)

/**
 * lrg_projectile_get_grains:
 * @self: an #LrgProjectile
 *
 * Returns: what it weighs, in grains of 64.8 mg
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_projectile_get_grains (LrgProjectile *self);

/**
 * lrg_projectile_with_grains:
 * @self: an #LrgProjectile
 * @grains: what it shall weigh
 * @error: return location for an error
 *
 * The same kind of bullet, heavier or lighter: as wide, and longer or shorter by its weight.
 * Core and jacket take up the difference, a penetrator and a payload stay what they are.  Its
 * ballistic coefficient goes with the weight, as it does for one shape.
 *
 * Returns: (transfer full) (nullable): the bullet, or %NULL when it would be less than half or
 *   more than twice as heavy, or have no core left (%LRG_FIREARM_ERROR_SPEC)
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
LrgProjectile * lrg_projectile_with_grains (LrgProjectile  *self,
                                            gdouble         grains,
                                            GError        **error);

/**
 * lrg_projectile_make_load:
 * @self: an #LrgProjectile
 * @speed: m/s
 * @out: (out caller-allocates): what a thing or somebody is hit with
 *
 * A lead core in a jacket begins to flow at 100 MPa, and one of something else at the yield
 * strength of that.  A penetrator becomes the core of the load, with strength and hardness
 * of its #LrgSubstance.  The nose is pointed when the drag goes by G7.
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
void lrg_projectile_make_load (LrgProjectile *self,
                               gdouble        speed,
                               LrgLoad       *out);

G_END_DECLS
