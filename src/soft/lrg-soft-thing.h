/* lrg-soft-thing.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftThing: what rods and soft bodies share.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../replay/lrg-state-buffer.h"
#include "../substance/lrg-stuff.h"

G_BEGIN_DECLS

#define LRG_TYPE_SOFT_THING (lrg_soft_thing_get_type ())

/**
 * LrgSoftThing:
 *
 * Something that bends and springs back: #LrgSoftRods or #LrgSoftBody.  It moves
 * while it is in an #LrgSoftWorld.  All functions belong to the thread that steps
 * that world.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_DERIVABLE_TYPE (LrgSoftThing, lrg_soft_thing, LRG, SOFT_THING, GObject)

struct _LrgSoftThingClass
{
	GObjectClass parent_class;

	/*< private >*/
	gpointer _reserved[8];
};

/**
 * lrg_soft_thing_get_points:
 * @self: an #LrgSoftThing
 * @out_n_floats: (out) (optional): how many numbers: three for each point
 *
 * For drawing: the nodes of all strands one after the other
 * (lrg_soft_rods_get_strand() says where each begins), or the corners of the mesh of a
 * soft body.
 *
 * Returns: (transfer none) (array length=out_n_floats) (nullable): x, y and z of each in
 *   the world, m; good until the next step or change
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_soft_thing_get_points (LrgSoftThing *self,
                                          guint        *out_n_floats);

/**
 * lrg_soft_thing_get_velocities:
 * @self: an #LrgSoftThing
 * @out_n_floats: (out) (optional): how many numbers: three for each point
 *
 * Returns: (transfer none) (array length=out_n_floats) (nullable): m/s of what lrg_soft_thing_get_points()
 *   gives, in the same order
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_soft_thing_get_velocities (LrgSoftThing *self,
                                              guint        *out_n_floats);

/**
 * lrg_soft_thing_get_bounds:
 * @self: an #LrgSoftThing
 * @out_low: (out caller-allocates) (array fixed-size=3): m
 * @out_high: (out caller-allocates) (array fixed-size=3): m
 *
 * Returns: %FALSE when there is nothing in it
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_thing_get_bounds (LrgSoftThing *self,
                                    gfloat       *out_low,
                                    gfloat       *out_high);

/**
 * lrg_soft_thing_get_mass:
 * @self: an #LrgSoftThing
 *
 * Returns: kg, with the water in it
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_thing_get_mass (LrgSoftThing *self);

/**
 * lrg_soft_thing_get_energy:
 * @self: an #LrgSoftThing
 * @out_moving: (out) (optional): J of its motion
 * @out_strained: (out) (optional): J of what is bent, stretched or pressed in it
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_thing_get_energy (LrgSoftThing *self,
                                gdouble      *out_moving,
                                gdouble      *out_strained);

/**
 * lrg_soft_thing_push:
 * @self: an #LrgSoftThing
 * @point: which of lrg_soft_thing_get_points()
 * @impulse: (array fixed-size=3): N s
 *
 * Wakes it.
 *
 * Returns: %FALSE when there is no such point
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_thing_push (LrgSoftThing *self,
                              guint         point,
                              const gfloat *impulse);

/**
 * lrg_soft_thing_get_stuff:
 * @self: an #LrgSoftThing
 *
 * Returns: (transfer none): what it is made of
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
const LrgStuff * lrg_soft_thing_get_stuff (LrgSoftThing *self);

/**
 * lrg_soft_thing_set_state:
 * @self: an #LrgSoftThing
 * @temperature: K, %NAN: as in a room
 * @wetness: kg of water by kg of it, %NAN: 0
 *
 * Its material answers for that warmth and wetness from the next step on: steel gets
 * soft, wet hair heavy and limp.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_thing_set_state (LrgSoftThing *self,
                               gdouble       temperature,
                               gdouble       wetness);

/**
 * lrg_soft_thing_set_detail:
 * @self: an #LrgSoftThing
 * @detail: 1 as near as it gets, 0 for something far away
 *
 * How much work it is worth: fewer substeps, and none with itself.  1 at first.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_thing_set_detail (LrgSoftThing *self,
                                gdouble       detail);

/**
 * lrg_soft_thing_get_detail:
 * @self: an #LrgSoftThing
 *
 * Returns: 0 to 1
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_thing_get_detail (LrgSoftThing *self);

/**
 * lrg_soft_thing_set_touches:
 * @self: an #LrgSoftThing
 * @others: whether it touches bodies and other soft things
 * @itself: whether it touches itself; for rods, each strand the others
 *
 * %TRUE and %FALSE at first.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_thing_set_touches (LrgSoftThing *self,
                                 gboolean      others,
                                 gboolean      itself);

/**
 * lrg_soft_thing_is_asleep:
 * @self: an #LrgSoftThing
 *
 * Returns: whether it rests and costs nothing
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_thing_is_asleep (LrgSoftThing *self);

/**
 * lrg_soft_thing_wake:
 * @self: an #LrgSoftThing
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_thing_wake (LrgSoftThing *self);

/**
 * lrg_soft_thing_save_state:
 * @self: an #LrgSoftThing
 * @buffer: where to
 *
 * Shape, motion, what stayed bent and what was cut.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_thing_save_state (LrgSoftThing   *self,
                                LrgStateBuffer *buffer);

/**
 * lrg_soft_thing_load_state:
 * @self: an #LrgSoftThing, made as the one that was saved
 * @buffer: where from
 * @error: return location for an error
 *
 * Returns: %FALSE when that is no state of such a thing; nothing is changed then
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_thing_load_state (LrgSoftThing    *self,
                                    LrgStateBuffer  *buffer,
                                    GError         **error);

typedef struct _LrgSoftWarmth LrgSoftWarmth;

/**
 * LrgSoftWarmth:
 * @damped: J that swings and pressed fillings took by the loss factor of the material
 * @bent: J that went into what stays bent or dented
 * @rubbed: J of rubbing that this thing got
 * @torn: J that tearing took
 * @handed: J of rubbing that went to what it rubbed on, where that has no books of its own
 * @gone: J that went into the air; below 0: it took so much from warmer air
 * @held: J that are in it now, above what it had when it began to be counted
 *
 * Where the energy went that a soft thing lost.  @held is @damped + @bent + @rubbed + @torn
 * less @gone.
 *
 * Since: 0.40
 */
struct _LrgSoftWarmth
{
	gdouble damped;
	gdouble bent;
	gdouble rubbed;
	gdouble torn;
	gdouble handed;
	gdouble gone;
	gdouble held;
};

LRG_AVAILABLE_IN_ALL
GType lrg_soft_warmth_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SOFT_WARMTH (lrg_soft_warmth_get_type ())

/**
 * lrg_soft_warmth_copy:
 * @self: (nullable): an #LrgSoftWarmth
 *
 * Returns: (transfer full) (nullable): another one like it
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgSoftWarmth * lrg_soft_warmth_copy (const LrgSoftWarmth *self);

/**
 * lrg_soft_warmth_free:
 * @self: (transfer full) (nullable): an #LrgSoftWarmth
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_warmth_free (LrgSoftWarmth *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgSoftWarmth, lrg_soft_warmth_free)

/**
 * lrg_soft_thing_set_warms:
 * @self: an #LrgSoftThing
 * @share: of what its material loses that warms it, 0 to 1; 0, as at first: that is gone
 *
 * What damping, bending, pressing and rubbing take makes it warmer where it happens.
 * From there warmth goes on through the thing and off into the air, and its material
 * answers for the warmth of the whole as after lrg_soft_thing_set_state().  How it moves
 * does not change otherwise.  What a step of the solver loses by itself is no heat.
 *
 * The setting `from-losses` of the part "heat" of #LrgSubstanceParts says it for a level.
 * How warm it is by places is not saved.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_thing_set_warms (LrgSoftThing *self,
                               gdouble       share);

/**
 * lrg_soft_thing_get_warms:
 * @self: an #LrgSoftThing
 *
 * Returns: what lrg_soft_thing_set_warms() said
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_thing_get_warms (LrgSoftThing *self);

/**
 * lrg_soft_thing_set_surroundings:
 * @self: an #LrgSoftThing that is warmed by its losses
 * @temperature: K of the air about it; 293.15 at first
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_thing_set_surroundings (LrgSoftThing *self,
                                      gdouble       temperature);

/**
 * lrg_soft_thing_get_temperature:
 * @self: an #LrgSoftThing
 * @out_warmest: (out) (optional): K at its warmest place
 * @out_place: (out caller-allocates) (array fixed-size=3) (optional): where that is
 *
 * Returns: K, a mean by what each part of it holds
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_thing_get_temperature (LrgSoftThing *self,
                                        gfloat       *out_warmest,
                                        gfloat       *out_place);

/**
 * lrg_soft_thing_get_warmth:
 * @self: an #LrgSoftThing
 * @out: (out caller-allocates): where what it lost went; zeros when nobody counts
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_thing_get_warmth (LrgSoftThing  *self,
                                LrgSoftWarmth *out);

G_END_DECLS
