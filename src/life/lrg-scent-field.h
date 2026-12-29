/* lrg-scent-field.h - what smells of whom, and where to
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Scent in the air is puffs that the wind carries off and that grow as they go; scent on
 * the ground is a trail of marks that age.  Both can be saved, and are the same on every
 * machine.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-outdoors.h"

G_BEGIN_DECLS

#define LRG_TYPE_SCENT_FIELD (lrg_scent_field_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgScentField, lrg_scent_field, LRG, SCENT_FIELD, GObject)

/**
 * LrgScentWindFunc:
 * @point: (array fixed-size=3): a place
 * @out: (out caller-allocates) (array fixed-size=3): the wind there, m/s
 * @user_data: the data given to lrg_scent_field_set_wind_func()
 *
 * Since: 0.43
 */
typedef void (*LrgScentWindFunc) (const gdouble *point,
                                  gdouble       *out,
                                  gpointer       user_data);

typedef struct _LrgScentTrace LrgScentTrace;

/**
 * LrgScentTrace:
 * @strength: how much it smells, 0 for not at all
 * @source: whose it is, of what smells most there
 * @toward: (array fixed-size=3): the way to go to find whose it is, 1 long; along the
 *   ground.  All 0 when nothing says so
 * @age: how long ago it was left, s
 *
 * What a nose finds.
 *
 * Since: 0.43
 */
struct _LrgScentTrace
{
	gdouble strength;
	guint   source;
	gdouble toward[3];
	gdouble age;
};

/**
 * lrg_scent_field_new:
 *
 * It holds 8192 puffs and 16384 marks at most; the oldest go first.  It is an
 * #LrgSimStateful and an #LrgSaveable.
 *
 * Returns: (transfer full): a new #LrgScentField, without wind
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgScentField * lrg_scent_field_new (void);

/**
 * lrg_scent_field_set_most:
 * @self: an #LrgScentField
 * @puffs: how many puffs it holds, 1 to 1000000
 * @marks: how many marks of trails it holds, 1 to 1000000
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_scent_field_set_most (LrgScentField *self,
                               guint          puffs,
                               guint          marks);

/**
 * lrg_scent_field_set_wind_func:
 * @self: an #LrgScentField
 * @wind: (nullable) (scope notified) (closure user_data) (destroy destroy): the wind, or
 *   %NULL for none
 * @user_data: data for @wind
 * @destroy: (nullable): frees @user_data
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_scent_field_set_wind_func (LrgScentField    *self,
                                    LrgScentWindFunc  wind,
                                    gpointer          user_data,
                                    GDestroyNotify    destroy);

/**
 * lrg_scent_field_set_look:
 * @self: an #LrgScentField
 * @look: (nullable) (scope notified) (closure user_data) (destroy destroy): finds walls,
 *   or %NULL for open land
 * @user_data: data for @look
 * @destroy: (nullable): frees @user_data
 *
 * Walls stop scent: a puff does not go through one, and no nose smells through one.  By an
 * open door it does, and a cloud that has grown higher than a wall goes over it.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_scent_field_set_look (LrgScentField  *self,
                               LrgLookFunc     look,
                               gpointer        user_data,
                               GDestroyNotify  destroy);

/**
 * lrg_scent_field_emit:
 * @self: an #LrgScentField
 * @channel: what it smells of: a kind of animal, blood, smoke; any number
 * @source: who it comes from; any number but 0, or 0 for nobody
 * @point: (array fixed-size=3): where
 * @above: how high over the ground, m
 * @mass: how much; what somebody gives off in a second is 1 for a deer
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_scent_field_emit (LrgScentField *self,
                           guint          channel,
                           guint          source,
                           const gdouble *point,
                           gdouble        above,
                           gdouble        mass);

/**
 * lrg_scent_field_mark:
 * @self: an #LrgScentField
 * @channel: what it smells of
 * @source: who left it
 * @point: (array fixed-size=3): where on the ground
 * @strength: 1 for a footprint of a deer, more for blood
 *
 * Leaves a mark on the ground: a step, a drop of blood, a border of a territory.  Marks of
 * one source are a trail in the order they were left.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_scent_field_mark (LrgScentField *self,
                           guint          channel,
                           guint          source,
                           const gdouble *point,
                           gdouble        strength);

/**
 * lrg_scent_field_forget:
 * @self: an #LrgScentField
 * @source: whose scent goes, puffs and marks
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_scent_field_forget (LrgScentField *self,
                             guint          source);

/**
 * lrg_scent_field_step:
 * @self: an #LrgScentField
 * @rain: that falls, m/s; it washes scent away
 * @dt: seconds that go by for what is in the air, 0 to 3600
 * @aged: seconds that go by for what is on the ground, 0 or more; where a day of the game
 *   takes twenty minutes that is 72 times as much
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_scent_field_step (LrgScentField *self,
                           gdouble        rain,
                           gdouble        dt,
                           gdouble        aged);

/**
 * lrg_scent_field_smell:
 * @self: an #LrgScentField
 * @channel: what to smell for
 * @not_from: a source that is not smelled, as oneself, or 0
 * @point: (array fixed-size=3): where the nose is
 * @above: how high over the ground, m
 * @out: (out caller-allocates): what it finds
 *
 * Smells the air.  @out has the strength by m3: 100 m downwind of a deer, in a wind of 3
 * m/s, that is some 2e-3.
 *
 * Returns: %TRUE when there is any
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_scent_field_smell (LrgScentField *self,
                                guint          channel,
                                guint          not_from,
                                const gdouble *point,
                                gdouble        above,
                                LrgScentTrace *out);

/**
 * lrg_scent_field_track:
 * @self: an #LrgScentField
 * @channel: what to look for
 * @source: whose trail, or 0 for the freshest
 * @not_from: a source that does not count, as oneself, or 0
 * @point: (array fixed-size=3): where the nose is
 * @reach: how far around it finds marks, m, above 0 to 64
 * @out: (out caller-allocates): what it finds; its way is that to the next mark of that
 *   source that is fresher
 *
 * Smells the ground.
 *
 * Returns: %TRUE when there is any mark
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_scent_field_track (LrgScentField *self,
                                guint          channel,
                                guint          source,
                                guint          not_from,
                                const gdouble *point,
                                gdouble        reach,
                                LrgScentTrace *out);

/**
 * lrg_scent_field_get_mass:
 * @self: an #LrgScentField
 * @channel: of what
 *
 * Returns: all of it that is in the air
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_scent_field_get_mass (LrgScentField *self,
                                  guint          channel);

/**
 * lrg_scent_field_get_counts:
 * @self: an #LrgScentField
 * @out_puffs: (out) (optional): puffs in the air
 * @out_marks: (out) (optional): marks on the ground
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_scent_field_get_counts (LrgScentField *self,
                                 guint         *out_puffs,
                                 guint         *out_marks);

/**
 * lrg_scent_field_get_puff:
 * @self: an #LrgScentField
 * @index: below how many there are
 * @out_channel: (out) (optional): what it smells of
 * @out_point: (out caller-allocates) (optional) (array fixed-size=3): its middle
 * @out_width: (out) (optional): how far it spreads to the side, m (one sigma)
 * @out_mass: (out) (optional): how much there is in it
 *
 * For drawing them.
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_scent_field_get_puff (LrgScentField *self,
                                   guint          index,
                                   guint         *out_channel,
                                   gdouble       *out_point,
                                   gdouble       *out_width,
                                   gdouble       *out_mass);

/**
 * lrg_scent_field_get_mark:
 * @self: an #LrgScentField
 * @index: below how many there are; the oldest first
 * @out_channel: (out) (optional): what it smells of
 * @out_source: (out) (optional): who left it
 * @out_point: (out caller-allocates) (optional) (array fixed-size=3): where it is
 * @out_strength: (out) (optional): how much it still smells
 *
 * For drawing them.
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_scent_field_get_mark (LrgScentField *self,
                                   guint          index,
                                   guint         *out_channel,
                                   guint         *out_source,
                                   gdouble       *out_point,
                                   gdouble       *out_strength);

/**
 * lrg_scent_field_clear:
 * @self: an #LrgScentField
 *
 * Nothing smells any more.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_scent_field_clear (LrgScentField *self);

G_END_DECLS
