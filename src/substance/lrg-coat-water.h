/* lrg-coat-water.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCoatWater: where a coat of hair, fur, wool or feathers is wet, how wet, and what
 * of its grease and its air is left; from splashes, a bath and rain until it has
 * dripped, was shaken out and is dry.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-coat-law.h"
#include "lrg-condition-history.h"
#include "lrg-condition-store.h"
#include "lrg-condition-surface.h"
#include "lrg-surface-drops.h"

G_BEGIN_DECLS

/**
 * LrgCoatChannel:
 * @LRG_COAT_FIBRE: water in the fibres, kg/m2, beyond what they have in a room; below 0
 *   when they are drier
 * @LRG_COAT_BETWEEN: water between them, kg/m2
 * @LRG_COAT_AIR: share of the room between them that is air, 0 .. 1
 * @LRG_COAT_GREASE: of its own grease, 1 as it lives
 * @LRG_COAT_SOAP: 0 .. 1
 * @LRG_COAT_OIL: kg/m2 that stick to it
 * @LRG_COAT_FLAT: 0 as it stands dry, 1 as flat as water makes it
 *
 * What is known of each spot of a coat.
 *
 * Since: 0.45
 */
typedef enum
{
	LRG_COAT_FIBRE,
	LRG_COAT_BETWEEN,
	LRG_COAT_AIR,
	LRG_COAT_GREASE,
	LRG_COAT_SOAP,
	LRG_COAT_OIL,
	LRG_COAT_FLAT
} LrgCoatChannel;

LRG_AVAILABLE_IN_ALL
GType lrg_coat_channel_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COAT_CHANNEL (lrg_coat_channel_get_type ())

typedef struct _LrgCoatTotals LrgCoatTotals;

/**
 * LrgCoatTotals:
 * @arrived: kg of water that went into the coat
 * @ran_off: kg that came upon it and did not get in, or was driven out again
 * @fibre: kg in its fibres, beyond what they have in a room
 * @between: kg between them
 * @dripped: kg that ran out of it
 * @shaken: kg that were shaken out
 * @dried: kg that went into the air, less what the fibres took from it
 * @oil: kg of oil on it
 * @mass: kg it weighs more than dry and clean
 * @air: m3 of air between its fibres, as it is pressed now
 * @buoyancy: N by which its air and its fibres lift what is under water of it
 * @insulation: how well it keeps warm, m2 K/W, the mean over the coat as heat goes
 * @wet: share of the coat that has water between its fibres
 *
 * The whole coat.  @arrived is what is in it and what left: @fibre, @between,
 * @dripped, @shaken and @dried.
 *
 * Since: 0.45
 */
struct _LrgCoatTotals
{
	gdouble arrived;
	gdouble ran_off;
	gdouble fibre;
	gdouble between;
	gdouble dripped;
	gdouble shaken;
	gdouble dried;
	gdouble oil;
	gdouble mass;
	gdouble air;
	gdouble buoyancy;
	gdouble insulation;
	gdouble wet;
};

typedef struct _LrgCoatLook LrgCoatLook;

/**
 * LrgCoatLook:
 * @clump: how far the hairs have gathered into locks, 0 .. 1
 * @dark: how much darker it is, 0 .. 1
 * @gloss: how smooth water makes it, 0 .. 1
 * @flat: how far it has fallen together, 0 .. 1
 * @heavy: weight of a hair by that of a dry one, from 1 on
 * @soft: stiffness of a hair by that of one in a room, 0 .. 1
 *
 * What one sees of the water, and what a strand has to know that moves.
 *
 * Since: 0.45
 */
struct _LrgCoatLook
{
	gfloat clump;
	gfloat dark;
	gfloat gloss;
	gfloat flat;
	gfloat heavy;
	gfloat soft;
};

#define LRG_TYPE_COAT_WATER (lrg_coat_water_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCoatWater, lrg_coat_water, LRG, COAT_WATER, GObject)

/**
 * lrg_coat_water_new:
 * @surface: the skin it grows on
 * @traits: what it is like
 *
 * A dry, clean coat in the air of a room, healthy as it lives.
 *
 * Returns: (transfer full): a new #LrgCoatWater
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgCoatWater * lrg_coat_water_new (LrgConditionSurface *surface,
                                   const LrgCoatTraits *traits);

/**
 * lrg_coat_water_get_surface:
 * @self: an #LrgCoatWater
 *
 * Returns: (transfer none): the skin it grows on
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgConditionSurface * lrg_coat_water_get_surface (LrgCoatWater *self);

/**
 * lrg_coat_water_get_traits:
 * @self: an #LrgCoatWater
 *
 * Returns: (transfer none): what it is like
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
const LrgCoatTraits * lrg_coat_water_get_traits (LrgCoatWater *self);

/**
 * lrg_coat_water_set_owner:
 * @self: an #LrgCoatWater
 * @thing: (nullable): the entity or world it belongs to; %NULL for what the game says
 *
 * Takes the constants of the part `coats` as they are for @thing (#LrgSubstanceParts).
 * A coat made by hand works whether the part is on or not.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_set_owner (LrgCoatWater *self,
                               GObject      *thing);

/**
 * lrg_coat_water_set_pose:
 * @self: an #LrgCoatWater
 * @matrix: (nullable) (array fixed-size=16): from the skin as it was made to the world,
 *   a column after the other; %NULL for as it was made
 * @gravity: (nullable) (array fixed-size=3): m/s2, (0, -9.81, 0) without
 *
 * How it is held: which way water runs, and what of it is under water.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_set_pose (LrgCoatWater *self,
                              const gfloat *matrix,
                              const gfloat *gravity);

/**
 * lrg_coat_water_set_bath:
 * @self: an #LrgCoatWater
 * @level: how high water stands, m against gravity from the origin of the world; far
 *   below for none
 * @speed: m/s by which it moves past the coat
 *
 * Holds it into water.  Where the coat reaches up into the air, or higher up in the
 * water, its air can leave and water comes in where it is pressed harder than the coat
 * bears.  Water that moves presses more.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_set_bath (LrgCoatWater *self,
                              gdouble       level,
                              gdouble       speed);

/**
 * lrg_coat_water_set_weather:
 * @self: an #LrgCoatWater
 * @weather: (nullable): the air round it, and rain; %NULL for a room
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_set_weather (LrgCoatWater              *self,
                                 const LrgConditionWeather *weather);

/**
 * lrg_coat_water_splash:
 * @self: an #LrgCoatWater
 * @position: (nullable) (array fixed-size=3): where on the skin as it was made, %NULL
 *   for everywhere
 * @radius: of the patch, m
 * @amount: kg of water
 * @speed: m/s it comes with; 0 for poured on
 *
 * Water comes upon the coat.  A coat that drinks takes it; one that does not lets in
 * what is thrown hard enough, as far as that gets while it hits.  The rest runs off.
 *
 * Returns: kg that went in
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_water_splash (LrgCoatWater *self,
                               const gfloat *position,
                               gdouble       radius,
                               gdouble       amount,
                               gdouble       speed);

/**
 * lrg_coat_water_wash:
 * @self: an #LrgCoatWater
 * @position: (nullable) (array fixed-size=3): where, %NULL for everywhere
 * @radius: of the patch, m
 * @strength: 0 .. 1: share of the grease and oil that goes; 1 is a thorough wash
 *
 * Soap: the grease goes with it, and what soap is left lets water in until clean water
 * has rinsed it.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_wash (LrgCoatWater *self,
                          const gfloat *position,
                          gdouble       radius,
                          gdouble       strength);

/**
 * lrg_coat_water_add_oil:
 * @self: an #LrgCoatWater
 * @position: (nullable) (array fixed-size=3): where, %NULL for everywhere
 * @radius: of the patch, m
 * @amount: kg
 *
 * Oil sticks to the fibres, glues them together and lets water in between.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_add_oil (LrgCoatWater *self,
                             const gfloat *position,
                             gdouble       radius,
                             gdouble       amount);

/**
 * lrg_coat_water_preen:
 * @self: an #LrgCoatWater
 * @position: (nullable) (array fixed-size=3): where, %NULL for everywhere
 * @radius: of the patch, m
 * @share: of a full coat of grease
 *
 * Grease comes back, from a gland, from the skin or by a comb, and the coat is put in
 * order: dry places stand up again.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_preen (LrgCoatWater *self,
                           const gfloat *position,
                           gdouble       radius,
                           gdouble       share);

/**
 * lrg_coat_water_shake:
 * @self: an #LrgCoatWater
 * @acceleration: what its skin feels, m/s2; lrg_coat_law_get_shake() has it for an
 *   animal
 *
 * A shake.  A second one of the same strength gets little more out.
 *
 * Returns: kg that flew off
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_water_shake (LrgCoatWater *self,
                              gdouble       acceleration);

/**
 * lrg_coat_water_advance:
 * @self: an #LrgCoatWater
 * @dt: s
 *
 * Lets time pass: water gets in, runs down, drips, goes into the fibres and dries.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_advance (LrgCoatWater *self,
                             gdouble       dt);

/**
 * lrg_coat_water_get:
 * @self: an #LrgCoatWater
 * @channel: what
 * @cell: a spot of its surface, or -1 for the mean by area
 *
 * Returns: the value there
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_water_get (LrgCoatWater   *self,
                            LrgCoatChannel  channel,
                            gint            cell);

/**
 * lrg_coat_water_get_wetting:
 * @self: an #LrgCoatWater
 * @cell: a spot
 * @wetting: (out caller-allocates): how the coat stands to water there
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_get_wetting (LrgCoatWater   *self,
                                 guint           cell,
                                 LrgCoatWetting *wetting);

/**
 * lrg_coat_water_get_look:
 * @self: an #LrgCoatWater
 * @cell: a spot
 * @look: (out caller-allocates): what one sees there
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_get_look (LrgCoatWater *self,
                              guint         cell,
                              LrgCoatLook  *look);

/**
 * lrg_coat_water_get_totals:
 * @self: an #LrgCoatWater
 * @totals: (out caller-allocates): the whole coat
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_get_totals (LrgCoatWater  *self,
                                LrgCoatTotals *totals);

/**
 * lrg_coat_water_get_stamps:
 * @self: an #LrgCoatWater
 * @n_cells: (out): how many spots there are
 *
 * A number for each spot, another one whenever it looks different: who draws the coat
 * makes anew only what has changed.
 *
 * Returns: (transfer none) (array length=n_cells): valid until the coat is freed
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
const guint32 * lrg_coat_water_get_stamps (LrgCoatWater *self,
                                           guint        *n_cells);

/**
 * lrg_coat_water_set_drops:
 * @self: an #LrgCoatWater
 * @drops: (nullable): beads on the same skin, %NULL to part them
 *
 * Beads and coat work together: the drops stand at the angle of the coat, spot by spot,
 * and what a spot drinks goes from them into it.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_water_set_drops (LrgCoatWater    *self,
                               LrgSurfaceDrops *drops);

/**
 * lrg_coat_water_rest_in_condition:
 * @self: an #LrgCoatWater
 * @store: what the things of the world have been through
 * @id: the thing in it, on the same surface
 *
 * Hands all water over, for when nobody is near: the condition dries it from here on.
 * Grease and oil stay known here.
 *
 * Returns: kg handed over
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_water_rest_in_condition (LrgCoatWater      *self,
                                          LrgConditionStore *store,
                                          guint32            id);

/**
 * lrg_coat_water_wake_from_condition:
 * @self: an #LrgCoatWater
 * @store: what the things of the world have been through
 * @id: the thing in it, on the same surface
 *
 * Takes the water back that a condition has kept.
 *
 * Returns: kg taken
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_water_wake_from_condition (LrgCoatWater      *self,
                                            LrgConditionStore *store,
                                            guint32            id);

/**
 * lrg_coat_water_save:
 * @self: an #LrgCoatWater
 *
 * Returns: (transfer full): what is known of each spot, for a save
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_coat_water_save (LrgCoatWater *self);

/**
 * lrg_coat_water_load:
 * @self: an #LrgCoatWater
 * @bytes: from lrg_coat_water_save()
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE with @error set when the data is broken or of another skin; then
 *   nothing is changed
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_coat_water_load (LrgCoatWater  *self,
                              GBytes        *bytes,
                              GError       **error);

G_END_DECLS
