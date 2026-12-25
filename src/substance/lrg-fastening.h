/* lrg-fastening.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFastening: what holds two things together: glue, a weld, nails, screws,
 * bolts, rivets, mortar, a seam, a knot, ice.  Each has a law that says what it
 * holds, from what it joins and its size; games add laws of their own.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-stuff.h"

G_BEGIN_DECLS

#define LRG_FASTENING_ERROR (lrg_fastening_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_fastening_error_quark (void);

/**
 * LrgFasteningError:
 * @LRG_FASTENING_ERROR_INVALID: a file says something that cannot be
 * @LRG_FASTENING_ERROR_UNKNOWN: nobody knows the law or a material
 *
 * What may be wrong with a fastening.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_FASTENING_ERROR_INVALID,
	LRG_FASTENING_ERROR_UNKNOWN
} LrgFasteningError;

/**
 * LrgFasteningHold:
 * @pull: N it holds when it is pulled out or off
 * @shear: N it holds when the two slide past each other
 * @pull_stiffness: N/m
 * @shear_stiffness: N/m
 * @pull_slip: m it gives before it lets go, beyond what is elastic
 * @shear_slip: m, sideways
 * @power: how pull and shear add up: (P/pull)^n + (V/shear)^n = 1
 * @decade: share of its strength it loses for each ten times longer it is
 *   loaded; 0: none
 * @loosens: share of its grip it loses each time a heavy load turns round
 * @play: m the two may go to and fro before it bears: a bolt in a hole that is too
 *   large
 * @shrinks: share of its pull it loses when what it is in has been wet and dry again
 * @reach: m from its middle at which it works against being twisted or pried
 *   over: half its thickness; 0: that of its patch
 * @pull_way: (transfer none): how it goes when pulled, one word or two
 * @shear_way: (transfer none): how it goes when sheared
 *
 * What one nail, or one patch of glue, holds.
 *
 * Since: 0.36
 */
typedef struct
{
	gdouble      pull;
	gdouble      shear;
	gdouble      pull_stiffness;
	gdouble      shear_stiffness;
	gdouble      pull_slip;
	gdouble      shear_slip;
	gdouble      power;
	gdouble      decade;
	gdouble      loosens;
	gdouble      play;
	gdouble      shrinks;
	gdouble      reach;
	const gchar *pull_way;
	const gchar *shear_way;
} LrgFasteningHold;

LRG_AVAILABLE_IN_ALL
GType lrg_fastening_hold_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FASTENING_HOLD (lrg_fastening_hold_get_type ())

/**
 * lrg_fastening_hold_new:
 *
 * Returns: (transfer full): one that holds nothing, with a power of 2
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFasteningHold * lrg_fastening_hold_new (void);

/**
 * lrg_fastening_hold_copy:
 * @self: an #LrgFasteningHold
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFasteningHold * lrg_fastening_hold_copy (const LrgFasteningHold *self);

/**
 * lrg_fastening_hold_free:
 * @self: (nullable): an #LrgFasteningHold
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastening_hold_free (LrgFasteningHold *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgFasteningHold, lrg_fastening_hold_free)

/**
 * lrg_fastening_hold_set_ways:
 * @self: an #LrgFasteningHold
 * @pull: how it goes when pulled
 * @shear: how it goes when sheared
 *
 * For scripts; the words are kept for good.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastening_hold_set_ways (LrgFasteningHold *self,
                                  const gchar      *pull,
                                  const gchar      *shear);

#define LRG_TYPE_FASTENING (lrg_fastening_get_type ())

/**
 * LrgFastening:
 *
 * One kind of joint: its law, its own material and its sizes.  Many joints
 * may share one.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFastening, lrg_fastening, LRG, FASTENING, GObject)

/**
 * LrgFasteningCase:
 * @fastening: (transfer none): the joint
 * @own: (transfer none): what the joint itself is made of
 * @near: (transfer none): what lies under its head, or on one side
 * @far: (transfer none): what it goes into, or the other side
 * @near_thickness: m
 * @far_thickness: m
 * @near_angle: between the sliding load and the grain, in radians
 * @far_angle: the same on the other side
 * @axis_angle: between the pull and the grain it goes into: half pi through
 *   the side of a board, 0 into its end
 * @line_angle: between the sliding load and the length of a weld or seam
 * @area: m2 for each nail, or of each patch
 * @length: m of the joint for each of them
 * @columns: how many stand in a row along x
 * @rows: how many rows there are
 * @column_spacing: m from one to the next along x
 * @row_spacing: m from row to row
 * @pressure: Pa the two are pressed together with there
 *
 * What a law is asked about.
 *
 * Since: 0.36
 */
typedef struct
{
	LrgFastening   *fastening;
	const LrgStuff *own;
	const LrgStuff *near;
	const LrgStuff *far;
	gdouble         near_thickness;
	gdouble         far_thickness;
	gdouble         near_angle;
	gdouble         far_angle;
	gdouble         axis_angle;
	gdouble         line_angle;
	gdouble         area;
	gdouble         length;
	guint           columns;
	guint           rows;
	gdouble         column_spacing;
	gdouble         row_spacing;
	gdouble         pressure;
} LrgFasteningCase;

/**
 * LrgFasteningLawFunc:
 * @what: the case, good for this call
 * @user_data: data
 *
 * Says what one nail, or one patch, holds.
 *
 * Returns: (transfer full) (nullable): it, or %NULL when it cannot hold
 *
 * Since: 0.36
 */
typedef LrgFasteningHold * (*LrgFasteningLawFunc) (const LrgFasteningCase *what,
                                                   gpointer                user_data);

/**
 * lrg_fastening_register_law:
 * @name: a name for files and lrg_fastening_new()
 * @law: (scope notified) (closure user_data) (destroy destroy): the law
 * @user_data: given to @law
 * @destroy: (nullable): frees @user_data
 *
 * Adds a law, or puts another in the place of one.  The built-in ones came in
 * the same way: "nail", "screw", "bolt", "rivet", "weld", "glue", "mortar",
 * "seam", "knot" and "ice".  Main thread only.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastening_register_law (const gchar         *name,
                                 LrgFasteningLawFunc  law,
                                 gpointer             user_data,
                                 GDestroyNotify       destroy);

/**
 * lrg_fastening_list_laws:
 *
 * Returns: (transfer full) (array zero-terminated=1): their names, sorted
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_fastening_list_laws (void);

/**
 * lrg_fastening_new:
 * @law: the name of a law
 *
 * Returns: (transfer full): a joint of the usual size: a nail of 3.1 x 80 mm, a
 *   screw of 5 x 80 mm, a bolt M12 of steel 8.8, a weld of 4 mm
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFastening * lrg_fastening_new (const gchar *law);

/**
 * lrg_fastening_new_from_data:
 * @text: YAML
 * @length: bytes, -1 for all
 * @find: (scope call) (nullable) (closure user_data): finds the material it
 *   names; %NULL for lrg_stuff_find()
 * @user_data: given to @find
 * @error: return location for an error
 *
 * Reads what a file says: `type: fastening`, `law:`, `of:` with the name of its
 * own material, and numbers.
 *
 * Returns: (transfer full) (nullable): the fastening
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFastening * lrg_fastening_new_from_data (const gchar       *text,
                                            gssize             length,
                                            LrgStuffFindFunc   find,
                                            gpointer           user_data,
                                            GError           **error);

/**
 * lrg_fastening_new_from_file:
 * @path: a file
 * @find: (scope call) (nullable) (closure user_data): see
 *   lrg_fastening_new_from_data()
 * @user_data: given to @find
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the fastening of a file
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFastening * lrg_fastening_new_from_file (const gchar       *path,
                                            LrgStuffFindFunc   find,
                                            gpointer           user_data,
                                            GError           **error);

/**
 * lrg_fastening_to_data:
 * @self: an #LrgFastening
 *
 * Returns: (transfer full): the YAML that lrg_fastening_new_from_data() reads
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_fastening_to_data (LrgFastening *self);

/**
 * lrg_fastening_get_law:
 * @self: an #LrgFastening
 *
 * Returns: (transfer none): the name of its law
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_fastening_get_law (LrgFastening *self);

/**
 * lrg_fastening_set_number:
 * @self: an #LrgFastening
 * @name: "diameter", "length", "head", "throat", "layer", "stitches",
 *   "efficiency", "quality" ..., or whatever a law of yours asks for
 * @value: in SI units; NaN to forget it
 *
 * Says one of its sizes.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastening_set_number (LrgFastening *self,
                               const gchar  *name,
                               gdouble       value);

/**
 * lrg_fastening_get_number:
 * @self: an #LrgFastening
 * @name: a name
 * @otherwise: what is taken when it was not said
 *
 * Returns: the number
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_fastening_get_number (LrgFastening *self,
                                  const gchar  *name,
                                  gdouble       otherwise);

/**
 * lrg_fastening_set_stuff:
 * @self: an #LrgFastening
 * @name: (nullable): of the material, for files
 * @stuff: (nullable): what nail, weld, glue or thread are made of; %NULL for
 *   what is usual
 *
 * Says its own material.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastening_set_stuff (LrgFastening   *self,
                              const gchar    *name,
                              const LrgStuff *stuff);

/**
 * lrg_fastening_get_stuff:
 * @self: an #LrgFastening
 *
 * Returns: (transfer none): its own material
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgStuff * lrg_fastening_get_stuff (LrgFastening *self);

/**
 * lrg_fastening_get_revision:
 * @self: an #LrgFastening
 *
 * Returns: a number that grows with every change of it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_fastening_get_revision (LrgFastening *self);

/**
 * lrg_fastening_get_hold:
 * @self: an #LrgFastening
 * @what: the case; its fastening and, when %NULL, its own material are filled in
 *
 * Asks its law.  A number `quality` below 1 makes all of it weaker: bad work.
 *
 * Returns: (transfer full): what one of it holds; nothing for what cannot be
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFasteningHold * lrg_fastening_get_hold (LrgFastening           *self,
                                           const LrgFasteningCase *what);

G_END_DECLS
