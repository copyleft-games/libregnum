/* lrg-soft-spring.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftSpring: a coil, leaf or torsion spring as one law, for as many as one likes.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-dynamics.h"
#include "../replay/lrg-state-buffer.h"
#include "../substance/lrg-stuff.h"
#include "lrg-soft-rods.h"

G_BEGIN_DECLS

/**
 * LrgSoftSpringKind:
 * @LRG_SOFT_SPRING_COIL: wire wound to a coil, that is pressed or pulled along its axis
 * @LRG_SOFT_SPRING_LEAF: strips that are held at one end and bent at the other
 * @LRG_SOFT_SPRING_TORSION: wire wound to a coil, that is turned about its axis
 *
 * Since: 0.45
 */
typedef enum
{
	LRG_SOFT_SPRING_COIL,
	LRG_SOFT_SPRING_LEAF,
	LRG_SOFT_SPRING_TORSION
} LrgSoftSpringKind;

LRG_AVAILABLE_IN_ALL
GType lrg_soft_spring_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SOFT_SPRING_KIND (lrg_soft_spring_kind_get_type ())

#define LRG_TYPE_SOFT_SPRING (lrg_soft_spring_get_type ())

/**
 * LrgSoftSpring:
 *
 * How hard it is follows from its shape and material.  Pressed until its coils touch it is
 * a post; loaded beyond what its material bears it stays shorter; it tires, and snaps.  Its
 * length is that along its way: of a leaf how far its loaded end is from where it would be
 * bent flat, of a torsion spring an angle in radians, and its force is a moment then, N m.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSoftSpring, lrg_soft_spring, LRG, SOFT_SPRING, GObject)

/**
 * lrg_soft_spring_new_coil:
 * @stuff: what it is made of: `stiffness`, `density` and, if known, `shear-stiffness`,
 *   `yield-strength`, `tensile-strength`, `fatigue-strength`, `damping`
 * @wire: m, its thickness
 * @width: m of the coil, from the middle of the wire to the middle opposite
 * @turns: how many work, 0.5 or more; one more at each end is taken to lie flat
 * @length: m without load
 *
 * Returns: (transfer full) (nullable): it; %NULL for a shape that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftSpring * lrg_soft_spring_new_coil (const LrgStuff *stuff,
                                          gdouble         wire,
                                          gdouble         width,
                                          gdouble         turns,
                                          gdouble         length);

/**
 * lrg_soft_spring_new_leaf:
 * @stuff: what it is made of
 * @reach: m from where it is held to where it is loaded
 * @width: m
 * @thickness: m of each leaf
 * @leaves: 1 to 50; more than one are cut shorter one after the other, and rub
 * @length: m that its loaded end stands off without load
 *
 * Returns: (transfer full) (nullable): it; %NULL for a shape that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftSpring * lrg_soft_spring_new_leaf (const LrgStuff *stuff,
                                          gdouble         reach,
                                          gdouble         width,
                                          gdouble         thickness,
                                          guint           leaves,
                                          gdouble         length);

/**
 * lrg_soft_spring_new_torsion:
 * @stuff: what it is made of
 * @wire: m, its thickness
 * @width: m of the coil
 * @turns: how many work
 * @angle: radians that it stands at without load
 *
 * Returns: (transfer full) (nullable): it; %NULL for a shape that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftSpring * lrg_soft_spring_new_torsion (const LrgStuff *stuff,
                                             gdouble         wire,
                                             gdouble         width,
                                             gdouble         turns,
                                             gdouble         angle);

/**
 * lrg_soft_spring_get_kind:
 * @self: an #LrgSoftSpring
 *
 * Returns: what it is
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftSpringKind lrg_soft_spring_get_kind (LrgSoftSpring *self);

/**
 * lrg_soft_spring_set_guided:
 * @self: an #LrgSoftSpring
 * @guided: whether it runs on a rod or in a tube
 *
 * A slender coil goes aside when it is pressed far, unless it is guided.  %FALSE at first.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_spring_set_guided (LrgSoftSpring *self,
                                 gboolean       guided);

/**
 * lrg_soft_spring_set_pace:
 * @self: an #LrgSoftSpring
 * @damping: how fast swings die away, by nature
 * @yielding: 1: it keeps a set when it is overloaded; 0: never
 * @tiring: how fast it tires, by nature; 0: never
 * @sagging: share of its deflection that a load that stays takes for good in each ten
 *   times longer, at the load where it yields
 *
 * 1, 1, 1 and 0.02 at first; the last is a guess.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_spring_set_pace (LrgSoftSpring *self,
                               gdouble        damping,
                               gdouble        yielding,
                               gdouble        tiring,
                               gdouble        sagging);

/**
 * lrg_soft_spring_get_rate:
 * @self: an #LrgSoftSpring
 *
 * Returns: N/m, or N m by radian
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_spring_get_rate (LrgSoftSpring *self);

/**
 * lrg_soft_spring_get_length:
 * @self: an #LrgSoftSpring
 *
 * Returns: its length without load, now: less than at first when it has a set
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_spring_get_length (LrgSoftSpring *self);

/**
 * lrg_soft_spring_get_shortest:
 * @self: an #LrgSoftSpring
 *
 * Returns: m at which its coils touch, or its leaves lie flat; 0 for a torsion spring
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_spring_get_shortest (LrgSoftSpring *self);

/**
 * lrg_soft_spring_get_most:
 * @self: an #LrgSoftSpring
 *
 * Returns: N, or N m, that it bears before it keeps a set
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_spring_get_most (LrgSoftSpring *self);

/**
 * lrg_soft_spring_get_buckling:
 * @self: an #LrgSoftSpring
 *
 * Returns: m by which it can be pressed before it goes aside, with both ends held level;
 *   0: it never does
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_spring_get_buckling (LrgSoftSpring *self);

/**
 * lrg_soft_spring_get_note:
 * @self: an #LrgSoftSpring
 *
 * Returns: Hz, its own first note with both ends held; a load that swings a tenth as fast
 *   or faster sees more than its rate
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_spring_get_note (LrgSoftSpring *self);

/**
 * lrg_soft_spring_get_mass:
 * @self: an #LrgSoftSpring
 *
 * Returns: kg
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_spring_get_mass (LrgSoftSpring *self);

/**
 * lrg_soft_spring_set_warms:
 * @self: an #LrgSoftSpring
 * @share: of what it loses that warms its wire, 0 to 1; 0 at first: that is gone
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_spring_set_warms (LrgSoftSpring *self,
                                gdouble        share);

/**
 * lrg_soft_spring_get_lost:
 * @self: an #LrgSoftSpring
 * @out_warmer: (out) (optional): K that its wire is above the air by that, with
 *   lrg_soft_spring_set_warms()
 *
 * Returns: J that bending for good, sagging and damping took since it was made
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_spring_get_lost (LrgSoftSpring *self,
                                  gdouble       *out_warmer);

/**
 * lrg_soft_spring_get_tired:
 * @self: an #LrgSoftSpring
 *
 * Returns: 0: new, 1: it snaps
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_spring_get_tired (LrgSoftSpring *self);

/**
 * lrg_soft_spring_get_snapped:
 * @self: an #LrgSoftSpring
 *
 * Returns: whether it is in two
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_spring_get_snapped (LrgSoftSpring *self);

/**
 * lrg_soft_spring_get_force:
 * @self: an #LrgSoftSpring
 * @length: how long it is
 * @out_rate: (out) (optional): how fast that force grows there, N/m
 *
 * Without its damping, and without a change of it.
 *
 * Returns: N, or N m, with which it pushes its ends apart; below 0: it pulls
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_spring_get_force (LrgSoftSpring *self,
                                   gdouble        length,
                                   gdouble       *out_rate);

/**
 * lrg_soft_spring_step:
 * @self: an #LrgSoftSpring
 * @length: how long it is now
 * @dt: s since the last time
 *
 * Has it yield, tire, sag and snap by what it goes through.  One that is fitted between
 * bodies does that by itself.
 *
 * Returns: the force it has there
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_spring_step (LrgSoftSpring *self,
                              gdouble        length,
                              gdouble        dt);

/**
 * lrg_soft_spring_fit:
 * @self: an #LrgSoftSpring
 * @physics: a world of bodies
 * @body_a: a body, or %LRG_DYNAMICS_WORLD_BODY for the world
 * @at_a: (array fixed-size=3): where on it, in its own space from its middle, m; of a
 *   torsion spring the way of its axis
 * @body_b: another
 * @at_b: (array fixed-size=3): the same for that; not used by a torsion spring
 * @error: return location for an error
 *
 * Puts it between two bodies, from now on, with the length they give it.  A torsion spring
 * is at its angle without load when it is fitted, and turns @body_b about the axis against
 * @body_a.
 *
 * Returns: %FALSE when a body is missing
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_spring_fit (LrgSoftSpring    *self,
                              LrgDynamicsWorld *physics,
                              guint             body_a,
                              const gfloat     *at_a,
                              guint             body_b,
                              const gfloat     *at_b,
                              GError          **error);

/**
 * lrg_soft_spring_take_out:
 * @self: an #LrgSoftSpring
 *
 * Takes it out from between its bodies.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_spring_take_out (LrgSoftSpring *self);

/**
 * lrg_soft_spring_make_rods:
 * @self: an #LrgSoftSpring
 * @from: (array fixed-size=3): m, one of its ends
 * @to: (array fixed-size=3): the other
 *
 * For somebody who looks: its wire, or its longest leaf, as a strand that is bent as it
 * needs to be to reach from one to the other.  To be drawn, or put into an #LrgSoftWorld
 * and held at both ends instead of this one.
 *
 * Returns: (transfer full): one strand
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftRods * lrg_soft_spring_make_rods (LrgSoftSpring *self,
                                         const gfloat  *from,
                                         const gfloat  *to);

/**
 * lrg_soft_spring_save_state:
 * @self: an #LrgSoftSpring
 * @buffer: where to
 *
 * What it went through.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_spring_save_state (LrgSoftSpring  *self,
                                 LrgStateBuffer *buffer);

/**
 * lrg_soft_spring_load_state:
 * @self: an #LrgSoftSpring
 * @buffer: where from
 * @error: return location for an error
 *
 * Returns: %FALSE when that is no state of a spring; nothing is changed then
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_spring_load_state (LrgSoftSpring  *self,
                                     LrgStateBuffer *buffer,
                                     GError        **error);

G_END_DECLS
