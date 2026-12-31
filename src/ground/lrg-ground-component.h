/* lrg-ground-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ground that gives in a level: `ground3d`, and patches of soil on it, `ground-patch3d`.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../ecs/lrg-component.h"
#include "../lrg-types.h"
#include "../lrg-version.h"
#include "lrg-ground.h"
#include "lrg-ground-blast.h"
#include "lrg-ground-renderer.h"
#include "lrg-ground-spray.h"

G_BEGIN_DECLS

/**
 * LrgGroundDrawing:
 * @LRG_GROUND_DRAWING_NONE: nothing: the game draws it, or nobody sees it
 * @LRG_GROUND_DRAWING_TOUCHED: only where something was done to it; the rest looks as the
 *   terrain does
 * @LRG_GROUND_DRAWING_ALL: all of it, so that one sees which soil lies where
 *
 * How much of its ground an #LrgGroundComponent draws.
 *
 * Since: 0.47
 */
typedef enum
{
	LRG_GROUND_DRAWING_NONE,
	LRG_GROUND_DRAWING_TOUCHED,
	LRG_GROUND_DRAWING_ALL
} LrgGroundDrawing;

LRG_AVAILABLE_IN_ALL
GType lrg_ground_drawing_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GROUND_DRAWING (lrg_ground_drawing_get_type ())

#define LRG_TYPE_GROUND_COMPONENT (lrg_ground_component_get_type ())

/**
 * LrgGroundComponent:
 *
 * A rectangle of ground that wheels, blades and blasts change.  Its entity is the middle of
 * it; it lies along the axes of the world, whichever way the entity is turned.  It is flat
 * at the height of the entity, or follows a #LrgTerrainComponent, whose own body it
 * replaces there.  One in a level.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroundComponent, lrg_ground_component, LRG, GROUND_COMPONENT, LrgComponent)

/**
 * lrg_ground_component_new:
 * @size_x: m along x
 * @size_z: m along z
 *
 * Returns: (transfer full): a component
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundComponent * lrg_ground_component_new (gfloat size_x,
                                               gfloat size_z);

/**
 * lrg_ground_component_get_renderer:
 * @self: an #LrgGroundComponent
 *
 * What draws it, to give soils another look.  It is made anew when the ground is.
 *
 * Returns: (transfer none) (nullable): it, or %NULL when nothing is drawn or there is no
 *   ground
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundRenderer * lrg_ground_component_get_renderer (LrgGroundComponent *self);

/**
 * lrg_ground_component_get_spray:
 * @self: an #LrgGroundComponent
 *
 * What wheels have thrown, for a game to throw more or to set the wind.
 *
 * Returns: (transfer none) (nullable): it, or %NULL when nothing is drawn or there is no
 *   ground
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundSpray * lrg_ground_component_get_spray (LrgGroundComponent *self);

/**
 * lrg_ground_component_get_ground:
 * @self: an #LrgGroundComponent
 *
 * The ground itself, to press, pour and dig in.  Its places are those of the world.  The
 * soils are numbered as #LrgGroundSoilKind.
 *
 * Returns: (transfer none) (nullable): the ground; %NULL outside a level, and while it is
 *   switched off
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGround * lrg_ground_component_get_ground (LrgGroundComponent *self);

/**
 * lrg_ground_component_get_soles:
 * @self: an #LrgGroundComponent
 *
 * Ground with finer columns (#LrgGroundComponent:sole-cell) that lies in this one where
 * somebody with a `walker3d` stepped: their footprints.  Its nature is the ground as wheels
 * and tools have left it.
 *
 * Returns: (transfer none) (nullable): it, or %NULL as long as nobody left a print
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgGround * lrg_ground_component_get_soles (LrgGroundComponent *self);

/**
 * lrg_ground_component_get_area:
 * @self: an #LrgGroundComponent
 * @low_x: (out) (optional): m, where it begins
 * @low_z: (out) (optional): m
 * @high_x: (out) (optional): m, where it ends
 * @high_z: (out) (optional): m
 *
 * Over a terrain it is larger than asked for: it ends where cells of that do.
 *
 * Returns: whether it is there
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_component_get_area (LrgGroundComponent *self,
                                        gdouble            *low_x,
                                        gdouble            *low_z,
                                        gdouble            *high_x,
                                        gdouble            *high_z);

/**
 * lrg_ground_component_blast:
 * @self: an #LrgGroundComponent
 * @at: (array fixed-size=3): m in the world, the middle of the charge
 * @charge: kg of TNT
 * @out: (out caller-allocates) (optional): the crater
 *
 * A charge goes off: a crater, a lip around it, and clods that fly and come down again.
 * Only the ground; an #LrgAirChargeComponent does this and has the wave, the sound and the
 * flash as well.  Call it from a fixed step.
 *
 * Returns: %FALSE when nothing happened to the ground
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_component_blast (LrgGroundComponent *self,
                                     const gdouble      *at,
                                     gdouble             charge,
                                     LrgGroundCrater    *out);

/**
 * lrg_ground_component_get_ejecta:
 * @self: an #LrgGroundComponent
 *
 * What flies, so that it can hurt somebody.
 *
 * Returns: (transfer none) (nullable): %NULL when nothing has blown up yet
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundEjecta * lrg_ground_component_get_ejecta (LrgGroundComponent *self);

/**
 * lrg_ground_component_reset:
 * @self: an #LrgGroundComponent
 *
 * Makes all of it as it was when the level began: also what weather made of it, which
 * begins anew.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_component_reset (LrgGroundComponent *self);

#define LRG_TYPE_GROUND_PATCH_COMPONENT (lrg_ground_patch_component_get_type ())

/**
 * LrgGroundPatchComponent:
 *
 * A layer of soil on the ground of a level: a rectangle that turns with its entity.  Where
 * patches lie on each other the later one in the level is on top.  It fills the ground and
 * does not raise it: what is below begins deeper.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroundPatchComponent, lrg_ground_patch_component, LRG, GROUND_PATCH_COMPONENT, LrgComponent)

/**
 * lrg_ground_patch_component_new:
 * @soil: what it is
 * @depth: m
 *
 * Returns: (transfer full): a component
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundPatchComponent * lrg_ground_patch_component_new (LrgGroundSoilKind soil,
                                                          gfloat            depth);

G_END_DECLS
