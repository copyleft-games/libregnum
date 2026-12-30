/* lrg-tow-line.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTowLine: a rope, a strap, a chain or a bar between two bodies, or between a body and
 * an anchor: it stretches, and it breaks at its load.
 *
 * docs/modules/automotive/towing.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-contact-solver.h"
#include "../physics/lrg-dynamics.h"
#include "lrg-tow-anchor.h"

G_BEGIN_DECLS

/**
 * LrgTowLineKind:
 * @LRG_TOW_LINE_KIND_KINETIC: a recovery rope of polyamide: it stretches by almost a third,
 *   so that a car can run into it
 * @LRG_TOW_LINE_KIND_STRAP: a tow strap of polyester
 * @LRG_TOW_LINE_KIND_SYNTHETIC: a winch rope of UHMW polyethylene: light and stiff
 * @LRG_TOW_LINE_KIND_STEEL: a wire rope
 * @LRG_TOW_LINE_KIND_CHAIN: a chain of grade 80
 * @LRG_TOW_LINE_KIND_LASHING: a ratchet strap, 50 mm wide, that holds a cargo down
 * @LRG_TOW_LINE_KIND_BAR: a towing bar: it pushes as well as it pulls
 *
 * What pulls.
 *
 * Since: 0.49
 */
typedef enum
{
	LRG_TOW_LINE_KIND_KINETIC,
	LRG_TOW_LINE_KIND_STRAP,
	LRG_TOW_LINE_KIND_SYNTHETIC,
	LRG_TOW_LINE_KIND_STEEL,
	LRG_TOW_LINE_KIND_CHAIN,
	LRG_TOW_LINE_KIND_LASHING,
	LRG_TOW_LINE_KIND_BAR
} LrgTowLineKind;

LRG_AVAILABLE_IN_ALL
GType lrg_tow_line_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TOW_LINE_KIND (lrg_tow_line_kind_get_type ())

typedef struct _LrgTowLineSpec LrgTowLineSpec;

/**
 * LrgTowLineSpec:
 * @kind: what it is
 * @length: m without a load, all of it: with two @falls that is there and back
 * @strength: N at which it breaks
 * @stretch: by which share of its length it is longer when it breaks
 * @damping: how much of a swing it swallows, 0 to 1: at 1 nothing swings back
 * @mass: kg of each metre, for what is drawn and heard; the physics have a rope without mass
 * @falls: 1, or 2: it goes through a pulley at the far end and back, which pulls twice as
 *   hard at half the speed
 *
 * A rope.  Begin with lrg_tow_line_spec_init().
 *
 * Since: 0.49
 */
struct _LrgTowLineSpec
{
	LrgTowLineKind kind;
	gdouble        length;
	gdouble        strength;
	gdouble        stretch;
	gdouble        damping;
	gdouble        mass;
	guint          falls;
};

/**
 * lrg_tow_line_spec_init:
 * @spec: (out caller-allocates): to fill
 * @kind: what it is
 * @length: m of it
 *
 * A usual one of its kind, for a car or a small truck.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_tow_line_spec_init (LrgTowLineSpec *spec,
                             LrgTowLineKind  kind,
                             gdouble         length);

/**
 * lrg_tow_line_spec_check:
 * @spec: what it is to be
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such a rope
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tow_line_spec_check (const LrgTowLineSpec  *spec,
                                  GError               **error);

#define LRG_TYPE_TOW_LINE (lrg_tow_line_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTowLine, lrg_tow_line, LRG, TOW_LINE, LrgPhysicsConstraint)

/**
 * lrg_tow_line_new:
 * @spec: what it is
 * @body: what pulls
 * @place: (array fixed-size=3): m, where it is fast on @body, in the frame of that
 * @other: what is pulled, or %LRG_DYNAMICS_WORLD_BODY
 * @other_place: (array fixed-size=3): m, in the frame of @other, or in the world
 * @error: (nullable): return location for a #GError
 *
 * A rope from one body to another.  Put it into a world with
 * lrg_dynamics_world_add_constraint().  A vehicle at one of its ends should count what
 * others do to it, see lrg_motor_vehicle_set_feels_others().
 *
 * Returns: (transfer full) (nullable): a new #LrgTowLine
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgTowLine * lrg_tow_line_new (const LrgTowLineSpec  *spec,
                               guint                  body,
                               const gfloat          *place,
                               guint                  other,
                               const gfloat          *other_place,
                               GError               **error);

/**
 * lrg_tow_line_get_spec:
 * @self: an #LrgTowLine
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_tow_line_get_spec (LrgTowLine     *self,
                            LrgTowLineSpec *out);

/**
 * lrg_tow_line_set_anchor:
 * @self: an #LrgTowLine whose other end is in the world
 * @anchor: (nullable): what holds that end; %NULL: it is held whatever comes
 *
 * More than the anchor bears drags it towards the rope, and in the end tears it out.
 *
 * Returns: %FALSE when the other end is on a body
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tow_line_set_anchor (LrgTowLine   *self,
                                  LrgTowAnchor *anchor);

/**
 * lrg_tow_line_get_anchor:
 * @self: an #LrgTowLine
 *
 * Returns: (transfer none) (nullable): what holds its other end
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgTowAnchor * lrg_tow_line_get_anchor (LrgTowLine *self);

/**
 * lrg_tow_line_set_length:
 * @self: an #LrgTowLine
 * @length: m of it without a load, 0.05 to 10000
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_tow_line_set_length (LrgTowLine *self,
                              gdouble     length);

/**
 * lrg_tow_line_get_length:
 * @self: an #LrgTowLine
 *
 * Returns: m of it without a load, all that is out
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tow_line_get_length (LrgTowLine *self);

/**
 * lrg_tow_line_tighten:
 * @self: an #LrgTowLine
 * @world: the world that its ends are in
 * @tension: N that it is to pull with as things are now; 0: just straight
 * @error: (nullable): return location for a #GError
 *
 * Makes it as long as it has to be for that: a ratchet that is worked by hand.
 *
 * Returns: %FALSE when its ends are not there, or it would break
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tow_line_tighten (LrgTowLine        *self,
                               LrgDynamicsWorld  *world,
                               gdouble            tension,
                               GError           **error);

/**
 * lrg_tow_line_get_tension:
 * @self: an #LrgTowLine
 *
 * Returns: N that it pulled with in the last step; less than nothing: a bar that pushed.
 *   With two falls the pull on both ends is twice as much
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tow_line_get_tension (LrgTowLine *self);

/**
 * lrg_tow_line_get_energy:
 * @self: an #LrgTowLine
 *
 * Returns: J that are in it by its stretch: what goes into the car, or whips back when it
 *   breaks
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tow_line_get_energy (LrgTowLine *self);

/**
 * lrg_tow_line_get_ends:
 * @self: an #LrgTowLine
 * @end: (out caller-allocates) (array fixed-size=3): m, where it was fast in the last step
 * @other: (out caller-allocates) (array fixed-size=3): m, its other end
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_tow_line_get_ends (LrgTowLine *self,
                            gfloat     *end,
                            gfloat     *other);

/**
 * lrg_tow_line_is_snapped:
 * @self: an #LrgTowLine
 *
 * Returns: whether it is broken
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tow_line_is_snapped (LrgTowLine *self);

/**
 * lrg_tow_line_is_loose:
 * @self: an #LrgTowLine
 *
 * Returns: whether it holds on to nothing any more: it is broken, or its anchor is out
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tow_line_is_loose (LrgTowLine *self);

/**
 * lrg_tow_line_mend:
 * @self: an #LrgTowLine
 *
 * A new one in the place of one that is broken, or whose anchor was set anew.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_tow_line_mend (LrgTowLine *self);

G_END_DECLS
