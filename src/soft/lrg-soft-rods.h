/* lrg-soft-rods.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftRods: strands that stretch, bend and twist, as many as one likes.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-soft-thing.h"

G_BEGIN_DECLS

/**
 * LRG_SOFT_NO_STRAND:
 *
 * No strand at all.
 *
 * Since: 0.41
 */
#define LRG_SOFT_NO_STRAND (G_MAXUINT)

/**
 * LrgSoftEnd:
 * @LRG_SOFT_END_START: where its first node is, such as the root of a hair
 * @LRG_SOFT_END_FAR: where its last node is
 *
 * The two ends of a strand.
 *
 * Since: 0.41
 */
typedef enum
{
	LRG_SOFT_END_START,
	LRG_SOFT_END_FAR
} LrgSoftEnd;

LRG_AVAILABLE_IN_ALL
GType lrg_soft_end_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SOFT_END (lrg_soft_end_get_type ())

/**
 * LrgSoftHold:
 * @LRG_SOFT_HOLD_FREE: by nothing
 * @LRG_SOFT_HOLD_PINNED: its place is held, and it turns as it likes
 * @LRG_SOFT_HOLD_CLAMPED: its place and its direction are held, as those of a hair in
 *   the skin
 *
 * How an end is held.
 *
 * Since: 0.41
 */
typedef enum
{
	LRG_SOFT_HOLD_FREE,
	LRG_SOFT_HOLD_PINNED,
	LRG_SOFT_HOLD_CLAMPED
} LrgSoftHold;

LRG_AVAILABLE_IN_ALL
GType lrg_soft_hold_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SOFT_HOLD (lrg_soft_hold_get_type ())

#define LRG_TYPE_SOFT_RODS (lrg_soft_rods_get_type ())

/**
 * LrgSoftRods:
 *
 * Strands of one material.  Each has the shape at rest it was made with, straight or
 * curled, and a thickness of its own at each node; it can be held at its ends, cut
 * anywhere and joined.  Strands are numbered as they come; the number of a strand stays,
 * also when others are cut or removed.  Their nodes lie one strand after the other in the
 * arrays that are handed out.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSoftRods, lrg_soft_rods, LRG, SOFT_RODS, LrgSoftThing)

/**
 * lrg_soft_rods_new:
 * @stuff: what they are made of: `stiffness`, `density` and, if known,
 *   `shear-stiffness` or `poisson-ratio`, `damping`, `yield-strength`,
 *   `tensile-strength`, `fatigue-strength`
 *
 * Returns: (transfer full): no strands yet
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgSoftRods * lrg_soft_rods_new (const LrgStuff *stuff);

/* ---- strands ---- */

/**
 * lrg_soft_rods_add:
 * @self: an #LrgSoftRods
 * @points: (array): x, y and z of its nodes at rest, m, one after the other
 * @n_points: how many nodes, 2 to 4096
 * @radii: (array length=n_radii): m
 * @n_radii: 1 for one thickness, @n_points for one at each node
 *
 * These points are its shape at rest, with all curls, and where it is now.
 * lrg_soft_rods_place() puts it elsewhere.
 *
 * Returns: the number of the new strand, %LRG_SOFT_NO_STRAND for one that cannot be
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_rods_add (LrgSoftRods  *self,
                         const gfloat *points,
                         guint         n_points,
                         const gfloat *radii,
                         guint         n_radii);

/**
 * lrg_soft_rods_remove:
 * @self: an #LrgSoftRods
 * @strand: its number
 *
 * Returns: %FALSE when there is no such strand
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_rods_remove (LrgSoftRods *self,
                               guint        strand);

/**
 * lrg_soft_rods_get_n_strands:
 * @self: an #LrgSoftRods
 *
 * Returns: how many numbers were given out; some may be of strands that are gone
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_rods_get_n_strands (LrgSoftRods *self);

/**
 * lrg_soft_rods_get_strand:
 * @self: an #LrgSoftRods
 * @strand: its number
 * @out_first: (out) (optional): its first node in lrg_soft_thing_get_points()
 * @out_n_points: (out) (optional): how many it has
 *
 * Returns: %FALSE when it is gone
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_rods_get_strand (LrgSoftRods *self,
                                   guint        strand,
                                   guint       *out_first,
                                   guint       *out_n_points);

/**
 * lrg_soft_rods_get_layout:
 * @self: an #LrgSoftRods
 *
 * Returns: another number whenever nodes were added, taken away or moved in the arrays,
 *   for whoever keeps what lrg_soft_rods_get_strand() said
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_rods_get_layout (LrgSoftRods *self);

/**
 * lrg_soft_rods_get_length:
 * @self: an #LrgSoftRods
 * @strand: its number
 *
 * Returns: m at rest, along it
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_rods_get_length (LrgSoftRods *self,
                                  guint        strand);

/**
 * lrg_soft_rods_place:
 * @self: an #LrgSoftRods
 * @strand: its number
 * @points: (array): x, y and z of all its nodes in the world, m
 * @n_points: how many; as many as it has
 *
 * Puts it there at once and at rest, bent as that asks for.  Its shape without load stays
 * what it was.  Ends that are held stay with what holds them, from there on.
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_rods_place (LrgSoftRods  *self,
                              guint         strand,
                              const gfloat *points,
                              guint         n_points);

/**
 * lrg_soft_rods_set_flat:
 * @self: an #LrgSoftRods
 * @strand: its number
 * @ratio: width by thickness, 1 to 1000; the thickness is twice the radius.  1: round
 * @side: (array fixed-size=3): the way of its width, in the world, where it is now
 * @boxed: %TRUE for corners, as a board; %FALSE for an ellipse, as a hair
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_rods_set_flat (LrgSoftRods  *self,
                                 guint         strand,
                                 gdouble       ratio,
                                 const gfloat *side,
                                 gboolean      boxed);

/* ---- what holds them ---- */

/**
 * lrg_soft_rods_set_frame:
 * @self: an #LrgSoftRods
 * @frame: 0 to 4095: a bone, a point, anything that is moved from outside
 * @matrix: (array fixed-size=16): its place in the world, by columns, without a scale
 *
 * Where a frame is at the end of the coming step; on the way it goes there evenly.  Set
 * for the first time it is there at once.  Frames nobody set are the world itself.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_rods_set_frame (LrgSoftRods  *self,
                              guint         frame,
                              const gfloat *matrix);

/**
 * lrg_soft_rods_jump_frame:
 * @self: an #LrgSoftRods
 * @frame: 0 to 4095
 * @matrix: (array fixed-size=16): its place in the world
 *
 * Takes a frame and all strands that it holds elsewhere at once, as they are: for somebody
 * who is put to another place.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_rods_jump_frame (LrgSoftRods  *self,
                               guint         frame,
                               const gfloat *matrix);

/**
 * lrg_soft_rods_hold:
 * @self: an #LrgSoftRods
 * @strand: its number
 * @end: which end
 * @how: how
 * @frame: by which frame
 *
 * Holds it where it is now, relative to that frame.  A frame does not feel what hangs on
 * it; lrg_soft_rods_hold_body() is for what does.
 *
 * Returns: %FALSE when there is no such strand
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_rods_hold (LrgSoftRods *self,
                             guint        strand,
                             LrgSoftEnd   end,
                             LrgSoftHold  how,
                             guint        frame);

/**
 * lrg_soft_rods_hold_body:
 * @self: an #LrgSoftRods in a world with bodies
 * @strand: its number
 * @end: which end
 * @how: how
 * @body: a body of the #LrgDynamicsWorld of that world
 *
 * Holds it where it is now on that body, which is pulled and turned by it.  The strand
 * does not touch a body that holds it.
 *
 * Returns: %FALSE when there is no such strand
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_rods_hold_body (LrgSoftRods *self,
                                  guint        strand,
                                  LrgSoftEnd   end,
                                  LrgSoftHold  how,
                                  guint        body);

/* ---- what weighs on them ---- */

/**
 * lrg_soft_rods_set_extra_mass:
 * @self: an #LrgSoftRods
 * @strand: its number
 * @mass: (array length=n_mass): kg by metre at each node, beside its own
 * @n_mass: 1 for the same everywhere, or as many as it has nodes
 *
 * Water that clings to it, dirt, beads.  It may change at any time; the speed stays.
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_rods_set_extra_mass (LrgSoftRods  *self,
                                       guint         strand,
                                       const gfloat *mass,
                                       guint         n_mass);

/**
 * lrg_soft_rods_set_softness:
 * @self: an #LrgSoftRods
 * @strand: its number
 * @bending: how stiff it is against bending and twisting, by its material and
 *   thickness; 1 at first
 * @curl: how much of its curl it has: 1 all, 0 it is straight at rest
 *
 * For what a material does not say of all strands alike: wet hair loses its curl, a
 * strand that stands for a hundred hairs is softer than one that is as thick.
 *
 * Returns: %FALSE when there is no such strand
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_rods_set_softness (LrgSoftRods *self,
                                     guint        strand,
                                     gdouble      bending,
                                     gdouble      curl);

/**
 * lrg_soft_rods_set_force:
 * @self: an #LrgSoftRods
 * @force: (array length=n_floats) (nullable): x, y and z for each node of
 *   lrg_soft_thing_get_points(), N by metre of strand; %NULL: none
 * @n_floats: three times as many as there are nodes
 *
 * Wind, water, anything that pulls along the way.  It stays until it is set again or the
 * layout changes, and does not wake strands that sleep.
 *
 * Returns: %FALSE when that is not as many as there are nodes
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_rods_set_force (LrgSoftRods  *self,
                                  const gfloat *force,
                                  guint         n_floats);

/**
 * lrg_soft_rods_set_drag:
 * @self: an #LrgSoftRods
 * @width: how wide it is for the air, by its own width; 1 at first, 0: it feels none
 *
 * What the air of the #LrgSoftWorld does to it.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_rods_set_drag (LrgSoftRods *self,
                             gdouble      width);

/* ---- cutting and joining ---- */

/**
 * lrg_soft_rods_cut:
 * @self: an #LrgSoftRods
 * @strand: its number
 * @at: m from its start, along it at rest
 *
 * Cuts it exactly there.  The piece with the start keeps the number; both keep how they
 * move, and what holds their ends.
 *
 * Returns: the number of the piece that came off, %LRG_SOFT_NO_STRAND when @at is not
 *   on it
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_rods_cut (LrgSoftRods *self,
                         guint        strand,
                         gdouble      at);

/**
 * lrg_soft_rods_join:
 * @self: an #LrgSoftRods
 * @strand: whose far end is joined; it keeps its number
 * @other: whose start is joined to it; it is gone afterwards
 *
 * Makes one strand of two, as they lie there: a gap is closed by a piece of its own, and
 * an angle between them stays.
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_rods_join (LrgSoftRods *self,
                             guint        strand,
                             guint        other);

/* ---- asking them ---- */

/**
 * lrg_soft_rods_get_frames:
 * @self: an #LrgSoftRods
 * @out_n_floats: (out) (optional): how many numbers: four for each node
 *
 * How each node is turned: its z is the way along the strand, its x that of the width.
 *
 * Returns: (transfer none) (array length=out_n_floats) (nullable): quaternions, x, y, z
 *   and w, in the order of lrg_soft_thing_get_points()
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_soft_rods_get_frames (LrgSoftRods *self,
                                         guint       *out_n_floats);

/**
 * lrg_soft_rods_get_radii:
 * @self: an #LrgSoftRods
 * @out_n_floats: (out) (optional): how many: one for each node
 *
 * Returns: (transfer none) (array length=out_n_floats) (nullable): m, half of its
 *   thickness
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_soft_rods_get_radii (LrgSoftRods *self,
                                        guint       *out_n_floats);

/**
 * lrg_soft_rods_get_load:
 * @self: an #LrgSoftRods
 * @strand: its number
 * @at: m from its start
 * @out_force: (out caller-allocates) (array fixed-size=3) (optional): N with which the
 *   part beyond pulls on the part before, in the world
 * @out_moment: (out caller-allocates) (array fixed-size=3) (optional): N m, the same
 *
 * Returns: the largest stress there by what yields, 1: it stays bent; 0 for a strand
 *   that is gone
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_rods_get_load (LrgSoftRods *self,
                                guint        strand,
                                gdouble      at,
                                gdouble     *out_force,
                                gdouble     *out_moment);

G_END_DECLS
