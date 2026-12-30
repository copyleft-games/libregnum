/* lrg-crumple.h - a frame that yields: what a crash bends and how much of it it takes up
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
 * LRG_CRUMPLE_ERROR:
 *
 * Errors of #LrgCrumple.
 *
 * Since: 0.49
 */
#define LRG_CRUMPLE_ERROR (lrg_crumple_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_crumple_error_quark (void);

/**
 * LrgCrumpleError:
 * @LRG_CRUMPLE_ERROR_ZONE: a zone has a number that cannot be
 * @LRG_CRUMPLE_ERROR_FULL: it would have too many nodes
 *
 * Since: 0.49
 */
typedef enum
{
	LRG_CRUMPLE_ERROR_ZONE,
	LRG_CRUMPLE_ERROR_FULL
} LrgCrumpleError;

/**
 * LRG_CRUMPLE_MOST_NODES:
 *
 * The most nodes that one frame has.
 *
 * Since: 0.49
 */
#define LRG_CRUMPLE_MOST_NODES (512)

/**
 * LrgCrumpleZone:
 * @base: (array fixed-size=3): m, the middle of the face where it is fixed to the stiff cell
 * @out: (array fixed-size=3): the direction in which it stands out, one of the axes, either way
 * @depth: m that it stands out
 * @across: (array fixed-size=2): m, its size along the other two axes, in the order X, Y, Z
 * @layers: along @depth, 1 to 12
 * @cells: (array fixed-size=2): along @across, 1 to 12 each
 * @mass: kg of all in it
 * @force: N that crush it where it joins the cell
 * @force_out: N that crush it at its outer end; less than @force, so that it folds from
 *   there
 *
 * A part of a body that is made to give: the front of a car, its tail, a door.
 *
 * Since: 0.49
 */
typedef struct
{
	gdouble base[3];
	gdouble out[3];
	gdouble depth;
	gdouble across[2];
	guint   layers;
	guint   cells[2];
	gdouble mass;
	gdouble force;
	gdouble force_out;
} LrgCrumpleZone;

/**
 * lrg_crumple_zone_check:
 * @zone: a zone
 * @error: (nullable): return location for an error
 *
 * Returns: whether such a zone can be
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_crumple_zone_check (const LrgCrumpleZone  *zone,
                                 GError               **error);

/**
 * LrgCrumpleBody:
 * @position: (array fixed-size=3): m, its centre of mass in the world
 * @axes: (array fixed-size=9): its own X, Y and Z in the world, one after the other
 * @center: (array fixed-size=3): m, its centre of mass in its own frame
 * @velocity: (array fixed-size=3): m/s of the centre of mass
 * @spin: (array fixed-size=3): rad/s
 * @inv_mass: 1/kg; 0 for what does not move
 * @inv_inertia: (array fixed-size=9): in the world, column after column
 *
 * A stiff body, as a frame needs to know it.
 *
 * Since: 0.49
 */
typedef struct
{
	gdouble position[3];
	gdouble axes[9];
	gdouble center[3];
	gdouble velocity[3];
	gdouble spin[3];
	gdouble inv_mass;
	gdouble inv_inertia[9];
} LrgCrumpleBody;

/**
 * LrgCrumpleTouch:
 * @body: which of the other bodies it is; less than 0 when nothing is near
 * @point: (array fixed-size=3): m, on the surface, in the world
 * @normal: (array fixed-size=3): away from that body
 * @friction: how it grips
 *
 * The surface that a node may run into: a plane that goes along with its body.
 *
 * Since: 0.49
 */
typedef struct
{
	gint    body;
	gdouble point[3];
	gdouble normal[3];
	gdouble friction;
} LrgCrumpleTouch;

/**
 * LrgCrumpleLedger:
 * @bent: J that bending has taken, all in all
 * @rubbed: J that friction and the shaking of the frame have taken
 * @force: N, the most that pushed on it in the last step, as the mean of that step
 *
 * Where the energy of a crash has gone.
 *
 * Since: 0.49
 */
typedef struct
{
	gdouble bent;
	gdouble rubbed;
	gdouble force;
} LrgCrumpleLedger;

#define LRG_TYPE_CRUMPLE (lrg_crumple_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCrumple, lrg_crumple, LRG, CRUMPLE, GObject)

/**
 * lrg_crumple_new:
 *
 * A frame around a stiff cell, without any zone yet.
 *
 * Returns: (transfer full): a new #LrgCrumple
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgCrumple * lrg_crumple_new (void);

/**
 * lrg_crumple_add_zone:
 * @self: an #LrgCrumple
 * @zone: the zone
 * @error: (nullable): return location for an error
 *
 * Builds nodes and beams for @zone.
 *
 * Returns: its number, from 0, or -1 with @error set
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gint lrg_crumple_add_zone (LrgCrumple            *self,
                           const LrgCrumpleZone  *zone,
                           GError               **error);

/**
 * lrg_crumple_get_n_zones:
 * @self: an #LrgCrumple
 *
 * Returns: how many zones it has
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
guint lrg_crumple_get_n_zones (LrgCrumple *self);

/**
 * lrg_crumple_get_n_nodes:
 * @self: an #LrgCrumple
 *
 * Returns: how many nodes it has, those on the cell too
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
guint lrg_crumple_get_n_nodes (LrgCrumple *self);

/**
 * lrg_crumple_get_node:
 * @self: an #LrgCrumple
 * @node: its number
 * @at: (out caller-allocates) (array fixed-size=3) (optional): m, where it is, in the frame
 *   of the cell
 * @first: (out caller-allocates) (array fixed-size=3) (optional): m, where it was made
 * @radius: (out) (optional): m, how near it lets others come; 0 when it touches nothing
 *
 * Returns: whether there is such a node
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_crumple_get_node (LrgCrumple *self,
                               guint       node,
                               gdouble    *at,
                               gdouble    *first,
                               gdouble    *radius);

/**
 * lrg_crumple_step:
 * @self: an #LrgCrumple
 * @cell: (inout): the stiff cell; its speed and place are changed.  Its mass is that of all,
 *   zones too
 * @touches: (array) (nullable): for each node what it may run into, or %NULL for nothing
 * @others: (array length=n_others) (nullable): what @touches speak of; they move and are
 *   pushed too
 * @n_others: how many
 * @seconds: how long, 0.1 at most
 *
 * Lets the frame move, in as many small steps as it needs.  Gravity is not in it.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_crumple_step (LrgCrumple            *self,
                       LrgCrumpleBody        *cell,
                       const LrgCrumpleTouch *touches,
                       LrgCrumpleBody        *others,
                       guint                  n_others,
                       gdouble                seconds);

/**
 * lrg_crumple_step_pair:
 * @a: an #LrgCrumple
 * @cell_a: (inout): its cell
 * @b: another one
 * @cell_b: (inout): the cell of @b
 * @seconds: how long, 0.1 at most
 *
 * Two frames that run into each other: their nodes touch.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_crumple_step_pair (LrgCrumple     *a,
                            LrgCrumpleBody *cell_a,
                            LrgCrumple     *b,
                            LrgCrumpleBody *cell_b,
                            gdouble         seconds);

/**
 * lrg_crumple_rest:
 * @self: an #LrgCrumple
 *
 * Ends the shaking: every node stays where it is.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_crumple_rest (LrgCrumple *self);

/**
 * lrg_crumple_reset:
 * @self: an #LrgCrumple
 *
 * Makes it as new.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_crumple_reset (LrgCrumple *self);

/**
 * lrg_crumple_get_speed:
 * @self: an #LrgCrumple
 *
 * Returns: m/s of the node that moves fastest against the cell
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_crumple_get_speed (LrgCrumple *self);

/**
 * lrg_crumple_get_crush:
 * @self: an #LrgCrumple
 * @zone: its number
 *
 * Returns: m by which the outer end of the zone has come nearer to the cell, on average
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_crumple_get_crush (LrgCrumple *self,
                               guint       zone);

/**
 * lrg_crumple_get_ledger:
 * @self: an #LrgCrumple
 * @out: (out caller-allocates): where the energy went
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_crumple_get_ledger (LrgCrumple       *self,
                             LrgCrumpleLedger *out);

/**
 * lrg_crumple_follow:
 * @self: an #LrgCrumple
 * @point: (array fixed-size=3): m, in the frame of the cell, as made
 * @out: (out caller-allocates) (array fixed-size=3): m, how far it has moved
 *
 * How something moves that is bolted to the frame there: a corner of the hood, the mount
 * of a wheel.  In the cell nothing moves.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_crumple_follow (LrgCrumple    *self,
                         const gdouble *point,
                         gdouble       *out);

G_END_DECLS
