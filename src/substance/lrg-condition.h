/* lrg-condition.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCondition: what a thing has been through: how warm and wet it is, what lies
 * on it, how much of its thickness is gone, and whatever a game adds; as one
 * record, or spot by spot over its surface.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-condition-kinds.h"
#include "lrg-condition-history.h"
#include "lrg-condition-surface.h"
#include "lrg-condition-settings.h"
#include "lrg-condition-traits.h"

G_BEGIN_DECLS

/**
 * LRG_CONDITION_MAX_LAYERS:
 *
 * Most layers one over the other on a thing.  With another one the thinnest melts
 * into its neighbour.
 *
 * Since: 0.38
 */
#define LRG_CONDITION_MAX_LAYERS (6)

typedef struct _LrgCondition LrgCondition;

#define LRG_TYPE_CONDITION (lrg_condition_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_condition_get_type (void) G_GNUC_CONST;

typedef struct _LrgConditionFlows LrgConditionFlows;

/**
 * LrgConditionFlows:
 * @soaked: liquid that rain brought, kg
 * @dripped: liquid that fell off, kg
 * @dried: liquid that went into the air, kg
 * @washed: of the layers, what rain took along, kg
 *
 * What came and went while time passed.  What was there, and @soaked, less the
 * others, is what is there.
 *
 * Since: 0.38
 */
struct _LrgConditionFlows
{
	gdouble soaked;
	gdouble dripped;
	gdouble dried;
	gdouble washed;
};

/**
 * lrg_condition_new:
 * @kinds: what can be said of things
 * @area: of its surface, m2
 * @time: from when on it is in this state, s
 *
 * A thing as new, without spots: one record for all of it.
 *
 * Returns: (transfer full): a new #LrgCondition
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgCondition * lrg_condition_new (LrgConditionKinds *kinds,
                                  gdouble            area,
                                  gdouble            time);

/**
 * lrg_condition_new_on:
 * @kinds: what can be said of things
 * @surface: its shape
 * @time: from when on it is in this state, s
 *
 * A thing as new.  Only what differs from spot to spot is kept by spot, so this
 * takes no more than lrg_condition_new() until something happens at one place.
 *
 * Returns: (transfer full): a new #LrgCondition
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgCondition * lrg_condition_new_on (LrgConditionKinds   *kinds,
                                     LrgConditionSurface *surface,
                                     gdouble              time);

/**
 * lrg_condition_copy:
 * @self: an #LrgCondition
 *
 * The kinds, the surface and the settings are shared with @self.
 *
 * Returns: (transfer full): one that has been through the same and goes its own way from here
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgCondition * lrg_condition_copy (const LrgCondition *self);

/**
 * lrg_condition_free:
 * @self: (nullable) (transfer full): an #LrgCondition
 *
 * Frees it; %NULL does nothing.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_free (LrgCondition *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgCondition, lrg_condition_free)

/**
 * lrg_condition_get_area:
 * @self: an #LrgCondition
 *
 * Returns: m2
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_get_area (const LrgCondition *self);

/**
 * lrg_condition_get_time:
 * @self: an #LrgCondition
 *
 * Returns: the time it is true for, s
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_get_time (const LrgCondition *self);

/**
 * lrg_condition_get:
 * @self: an #LrgCondition
 * @channel: a channel
 *
 * Returns: the mean over the thing; times the area it is the whole of an amount
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_get (const LrgCondition *self,
                           guint               channel);

/**
 * lrg_condition_get_at:
 * @self: an #LrgCondition
 * @channel: a channel
 * @cell: a spot of its surface
 *
 * Returns: the value there
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_get_at (const LrgCondition *self,
                              guint               channel,
                              guint               cell);

/**
 * lrg_condition_get_cover:
 * @self: an #LrgCondition
 * @channel: a channel
 *
 * On how much of the thing it is: a stain on a tenth of a shirt gives 0.1.  It is
 * kept when the spots are forgotten, so that a thing far away looks as it did.
 *
 * Returns: 0 .. 1
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_get_cover (const LrgCondition *self,
                                 guint               channel);

/**
 * lrg_condition_set:
 * @self: an #LrgCondition
 * @channel: a channel
 * @value: what all of it has from now on
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_set (LrgCondition *self,
                        guint         channel,
                        gdouble       value);

/**
 * lrg_condition_add:
 * @self: an #LrgCondition
 * @channel: a channel
 * @position: (nullable) (array fixed-size=3): where on the surface, in its rest
 *   pose; %NULL for everywhere alike
 * @radius: of the patch, m
 * @amount: in all: kg of a liquid, m3 of thickness lost (below 0 takes away).  Of a
 *   level: how much it goes up in the middle
 *
 * Something happens to a thing.
 *
 * Returns: what found room: less than @amount where a channel is at its end
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_add (LrgCondition *self,
                           guint         channel,
                           const gfloat *position,
                           gdouble       radius,
                           gdouble       amount);

/**
 * lrg_condition_add_layer:
 * @self: an #LrgCondition
 * @kind: a kind of layer
 * @position: (nullable) (array fixed-size=3): where, %NULL for everywhere alike
 * @radius: of the patch, m
 * @amount: kg in all, dry
 * @wet: 0 dry .. 1 fresh
 *
 * Puts something on top of all that lies there.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_add_layer (LrgCondition *self,
                              guint         kind,
                              const gfloat *position,
                              gdouble       radius,
                              gdouble       amount,
                              gdouble       wet);

/**
 * lrg_condition_wipe:
 * @self: an #LrgCondition
 * @position: (nullable) (array fixed-size=3): where, %NULL for everywhere
 * @radius: of the patch, m
 * @amount: how much to take off, kg/m2, from the top down
 *
 * Takes layers off, the upper ones first.
 *
 * Returns: what came off, kg
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_wipe (LrgCondition *self,
                            const gfloat *position,
                            gdouble       radius,
                            gdouble       amount);

/**
 * lrg_condition_get_n_layers:
 * @self: an #LrgCondition
 *
 * Returns: how many layers lie on it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_condition_get_n_layers (const LrgCondition *self);

/**
 * lrg_condition_get_layer:
 * @self: an #LrgCondition
 * @layer: 0 is the lowest
 * @cell: a spot, or -1 for the mean over the thing
 * @kind: (out) (optional): its kind
 * @wet: (out) (optional): 0 dry .. 1 fresh
 *
 * Returns: how much there is, kg/m2; 0 past the last one
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_get_layer (const LrgCondition *self,
                                 guint               layer,
                                 gint                cell,
                                 guint              *kind,
                                 gdouble            *wet);

/**
 * lrg_condition_get_thickness:
 * @self: an #LrgCondition
 * @thickness: of the new thing, m
 * @cell: a spot, or -1 for the mean
 *
 * Returns: what rust, wear, char and the like have left, m; 0 is a hole
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_get_thickness (const LrgCondition *self,
                                     gdouble             thickness,
                                     gint                cell);

/**
 * lrg_condition_get_added_mass:
 * @self: an #LrgCondition
 * @density: of what it is made of, kg/m3
 *
 * How much heavier it is than when it was new: all liquids and layers, less the
 * thickness that is gone.
 *
 * Returns: kg, below 0 when more has gone than come
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_get_added_mass (const LrgCondition *self,
                                      gdouble             density);

/**
 * lrg_condition_advance:
 * @self: an #LrgCondition
 * @traits: what it is made of
 * @history: (nullable): what its place was like; %NULL for mild dry air
 * @shelter: share of the rain that is kept off it, 0 .. 1
 * @time: until when, s
 * @flows: (out) (optional): what came and went
 *
 * Lets the time pass from lrg_condition_get_time() to @time, a frame or ten years in
 * one step.  See docs/modules/substance/condition.org for how near many small steps
 * that is.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_advance (LrgCondition             *self,
                            const LrgConditionTraits *traits,
                            LrgConditionHistory      *history,
                            gdouble                   shelter,
                            gdouble                   time,
                            LrgConditionFlows        *flows);

/**
 * lrg_condition_get_detail:
 * @self: an #LrgCondition
 *
 * Returns: in how many spots it is kept: 1 is one record
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_condition_get_detail (const LrgCondition *self);

/**
 * lrg_condition_set_detail:
 * @self: an #LrgCondition
 * @detail: how many spots at most; 1 for one record
 *
 * Keeps it more coarsely or finely.  All amounts stay.  Spots nobody remembers are
 * made up from @cover, always the same ones for the same @seed.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_set_detail (LrgCondition *self,
                               guint         detail);

/**
 * lrg_condition_set_seed:
 * @self: an #LrgCondition
 * @seed: which spots to make up, when they have been forgotten
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_set_seed (LrgCondition *self,
                             guint32       seed);

/**
 * lrg_condition_set_settings:
 * @self: an #LrgCondition
 * @settings: (nullable): what is remembered, and how fast time works on it; %NULL for
 *   all kinds there are, as fast as in life
 *
 * A kind that is switched off is neither added nor changed.  A store does this for
 * its things.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_set_settings (LrgCondition         *self,
                                 LrgConditionSettings *settings);

/**
 * lrg_condition_set_pose:
 * @self: an #LrgCondition
 * @matrices: (nullable) (array): sixteen numbers for each part, a column after the
 *   other as raylib and glTF have them: from where a point is on the shape as it was
 *   made to where it is in the world
 * @n_parts: 1 for something stiff; for a body the bones that
 *   lrg_condition_surface_set_parts() counted
 * @gravity: (nullable) (array fixed-size=3): m/s2 in the world, (0, -9.81, 0) without
 *
 * Says how it is held, so that water runs down and not to where its feet were.  The
 * bones of a body are what its skin is moved with.  Without gravity water stays where
 * it is.  What turned by less than 3 degrees since is left as it was.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_set_pose (LrgCondition *self,
                             const gfloat *matrices,
                             guint         n_parts,
                             const gfloat *gravity);

/**
 * lrg_condition_get_memory:
 * @self: an #LrgCondition
 *
 * Returns: bytes, without its surface
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gsize lrg_condition_get_memory (const LrgCondition *self);

/**
 * lrg_condition_to_bytes:
 * @self: an #LrgCondition
 *
 * As it is saved, sent and kept while nobody looks: in the precision of each channel.
 *
 * Returns: (transfer full): a few bytes
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_condition_to_bytes (const LrgCondition *self);

/**
 * lrg_condition_new_from_bytes:
 * @kinds: the kinds it was written with
 * @surface: (nullable): its shape
 * @area: of its surface, m2, without @surface
 * @bytes: from lrg_condition_to_bytes()
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the condition, %NULL with @error set when the
 *   data is broken
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgCondition * lrg_condition_new_from_bytes (LrgConditionKinds    *kinds,
                                             LrgConditionSurface  *surface,
                                             gdouble               area,
                                             GBytes               *bytes,
                                             GError              **error);

/**
 * lrg_condition_new_piece:
 * @self: an #LrgCondition
 * @surface: the shape of a piece that broke off
 * @offset: (nullable) (array fixed-size=3): where the middle of the piece's
 *   coordinates is in those of the whole
 * @share: how much of the old surface went with it, 0 .. 1
 *
 * What a piece of a broken thing has been through.  Spots that were on the old
 * surface keep what was there, new faces get what goes through and through (warmth,
 * wetness) but no layers.  Pieces whose shares add up to 1 have together what the
 * whole had.
 *
 * Returns: (transfer full): the condition of the piece
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgCondition * lrg_condition_new_piece (const LrgCondition  *self,
                                        LrgConditionSurface *surface,
                                        const gfloat        *offset,
                                        gdouble              share);

/**
 * lrg_condition_fill_texture:
 * @self: an #LrgCondition
 * @channel: a channel, or -1 - n for the layer n
 * @full: the value that becomes 255
 * @detail: 0 .. 1, how much of the finest spots to show: 0 is what the next coarser
 *   detail will look like, so that it can be faded before it is dropped
 * @width: of the picture
 * @height: of the picture
 * @pixels: (out caller-allocates) (array): @width times @height bytes
 *
 * Draws a channel in the texture coordinates of the surface, for a shader.  Without
 * them all pixels get the mean: use lrg_condition_get_at() with
 * lrg_condition_surface_find_cell() by corner of the mesh there.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_fill_texture (const LrgCondition *self,
                                 gint                channel,
                                 gdouble             full,
                                 gdouble             detail,
                                 guint               width,
                                 guint               height,
                                 guint8             *pixels);

G_END_DECLS
