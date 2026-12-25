/* lrg-buoyancy.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBuoyancy: makes the bodies of an #LrgDynamicsWorld float, sink, drift and
 * slam in the liquids of #LrgLiquidField objects.  The pressure on the wet part
 * of the real shape gives lift and the torque that rolls it upright; drag,
 * the liquid that has to move along (added mass) and the blow at entry come
 * from published coefficients.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-physics-shape.h"
#include "lrg-liquid-field.h"

G_BEGIN_DECLS

typedef struct _LrgLiquidSubmerged LrgLiquidSubmerged;

/**
 * LrgLiquidSubmerged:
 * @volume: m3 below the surface
 * @total_volume: m3 of the whole shape
 * @center: (array fixed-size=3): the middle of @volume, where lift acts
 * @waterplane: m2 of the cut the surface makes
 * @wet_area: m2 of skin in the liquid
 *
 * The part of a shape that is in the liquid.
 *
 * Since: 0.36
 */
struct _LrgLiquidSubmerged
{
	gfloat volume;
	gfloat total_volume;
	gfloat center[3];
	gfloat waterplane;
	gfloat wet_area;
};

LRG_AVAILABLE_IN_ALL
GType lrg_liquid_submerged_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIQUID_SUBMERGED (lrg_liquid_submerged_get_type ())

/**
 * lrg_liquid_submerged_copy:
 * @self: (nullable): a #LrgLiquidSubmerged
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_liquid_submerged_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidSubmerged * lrg_liquid_submerged_copy (const LrgLiquidSubmerged *self);

/**
 * lrg_liquid_submerged_free:
 * @self: (transfer full) (nullable): a #LrgLiquidSubmerged
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_submerged_free (LrgLiquidSubmerged *self);

/**
 * lrg_liquid_submerge_shape:
 * @shape: a sphere, capsule, cylinder, box, convex hull, closed triangle mesh
 *   or a compound of them
 * @matrix: (array fixed-size=16) (nullable): where it is, rigid,
 *   column-major; %NULL for the origin
 * @surface: height of a level surface, world y
 * @out: (out caller-allocates): the part below it
 *
 * Cuts a shape at the surface.  Round shapes are many-sided bodies of the
 * same volume.
 *
 * Returns: %FALSE for a shape without a volume (plane, heightfield)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_submerge_shape (LrgPhysicsShape    *shape,
                                    const gfloat       *matrix,
                                    gfloat              surface,
                                    LrgLiquidSubmerged *out);

typedef struct _LrgBuoyancyState LrgBuoyancyState;

/**
 * LrgBuoyancyState:
 * @submerged: share of its volume in the liquid, 0 to 1
 * @volume: m3 in the liquid
 * @lift: (array fixed-size=3): force of the pressure at rest, N
 * @drag: (array fixed-size=3): force of the flow, N
 * @slam: (array fixed-size=3): force of the liquid set moving at entry, N,
 *   over the last substep
 * @added_mass: kg of liquid that move up and down with it
 * @surface: height of the surface at its middle
 * @liquid_velocity: (array fixed-size=3): of the liquid around it
 *
 * What the liquid does to a body.
 *
 * Since: 0.36
 */
struct _LrgBuoyancyState
{
	gfloat submerged;
	gfloat volume;
	gfloat lift[3];
	gfloat drag[3];
	gfloat slam[3];
	gfloat added_mass;
	gfloat surface;
	gfloat liquid_velocity[3];
};

LRG_AVAILABLE_IN_ALL
GType lrg_buoyancy_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BUOYANCY_STATE (lrg_buoyancy_state_get_type ())

/**
 * lrg_buoyancy_state_copy:
 * @self: (nullable): a #LrgBuoyancyState
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_buoyancy_state_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBuoyancyState * lrg_buoyancy_state_copy (const LrgBuoyancyState *self);

/**
 * lrg_buoyancy_state_free:
 * @self: (transfer full) (nullable): a #LrgBuoyancyState
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_buoyancy_state_free (LrgBuoyancyState *self);

typedef struct _LrgLiquidSplash LrgLiquidSplash;

/**
 * LrgLiquidSplash:
 * @body: the body's id
 * @position: (array fixed-size=3): where it met the surface
 * @velocity: (array fixed-size=3): its speed against the liquid
 * @radius: of the circle as wide as the body, in metres
 * @mass: of the body in kg
 * @density: of the liquid
 *
 * A body that fell into liquid.
 *
 * Since: 0.36
 */
struct _LrgLiquidSplash
{
	guint  body;
	gfloat position[3];
	gfloat velocity[3];
	gfloat radius;
	gfloat mass;
	gfloat density;
};

LRG_AVAILABLE_IN_ALL
GType lrg_liquid_splash_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIQUID_SPLASH (lrg_liquid_splash_get_type ())

/**
 * lrg_liquid_splash_copy:
 * @self: (nullable): a #LrgLiquidSplash
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_liquid_splash_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidSplash * lrg_liquid_splash_copy (const LrgLiquidSplash *self);

/**
 * lrg_liquid_splash_free:
 * @self: (transfer full) (nullable): a #LrgLiquidSplash
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_splash_free (LrgLiquidSplash *self);

#define LRG_TYPE_BUOYANCY (lrg_buoyancy_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBuoyancy, lrg_buoyancy, LRG, BUOYANCY, GObject)

/**
 * lrg_buoyancy_new:
 * @world: the bodies
 *
 * Lets liquid act on the dynamic bodies of @world, before each of its
 * substeps, for as long as the object lives.  Gravity is that of @world.
 *
 * Returns: (transfer full): a new #LrgBuoyancy
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBuoyancy * lrg_buoyancy_new (LrgDynamicsWorld *world);

/**
 * lrg_buoyancy_add_field:
 * @self: an #LrgBuoyancy
 * @field: liquid
 *
 * Adds liquid.  Where several have some, the one with the highest surface
 * counts.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_buoyancy_add_field (LrgBuoyancy    *self,
                             LrgLiquidField *field);

/**
 * lrg_buoyancy_remove_field:
 * @self: an #LrgBuoyancy
 * @field: liquid added before
 *
 * Takes liquid away.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_buoyancy_remove_field (LrgBuoyancy    *self,
                                LrgLiquidField *field);

/**
 * lrg_buoyancy_set_body_enabled:
 * @self: an #LrgBuoyancy
 * @body: a body's id
 * @enabled: whether liquid acts on it
 *
 * Leaves a body out, a character for instance that a controller moves.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_buoyancy_set_body_enabled (LrgBuoyancy *self,
                                    guint        body,
                                    gboolean     enabled);

/**
 * lrg_buoyancy_set_body_displaces:
 * @self: an #LrgBuoyancy
 * @body: a static body's id
 * @displaces: whether it takes room in the liquid
 *
 * Dynamic and kinematic bodies push liquid aside by themselves, wherever the
 * grid of an #LrgLiquidFlow does not have them as walls already.  Static ones
 * are mostly the ground and walls that hold the liquid, and are left out: this
 * is for a block that is set down in it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_buoyancy_set_body_displaces (LrgBuoyancy *self,
                                      guint        body,
                                      gboolean     displaces);

/**
 * lrg_buoyancy_get_state:
 * @self: an #LrgBuoyancy
 * @body: a body's id
 * @out: (out caller-allocates): what the liquid did in the last substep
 *
 * Returns: %FALSE for a body that touches no liquid
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_buoyancy_get_state (LrgBuoyancy      *self,
                                 guint             body,
                                 LrgBuoyancyState *out);

G_END_DECLS
