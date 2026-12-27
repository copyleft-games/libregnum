/* lrg-coat-law.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What water and a coat of hair, fur, wool or feathers do to each other, worked out
 * from the fibres: how thick they are, how far apart, how greasy and how thirsty.
 * Sources are in docs/modules/groom/research.org.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-substance-ask.h"

G_BEGIN_DECLS

typedef struct _LrgCoatTraits LrgCoatTraits;

/**
 * LrgCoatTraits:
 * @radius: of a fibre, m; of feathers that of their barbules
 * @count: hairs on a square metre of skin; 0 for feathers
 * @length: of a hair, m
 * @depth: how thick the coat lies on the skin, m
 * @wet_depth: share of @depth that is left when it is wet
 * @mass: kg/m2 of fibre, as it is in a room
 * @density: of the fibre, kg/m3
 * @spacing: from the middle of a fibre to that of the next, by how thick they are
 * @gap: how wide the weak places are through which water comes first: the radius of a pore
 *   that bears as much, m
 * @layers: how many fibres lie over each other
 * @angle: contact angle of water that goes onto a fibre with its grease, degrees
 * @receding: of water that goes off it
 * @bare_angle: the same without its grease
 * @bare_receding: the same without its grease
 * @soaks: kg of water that a dry kilogram of fibre takes in when it lies in water
 * @diffusivity: of water in the fibre, m2/s
 * @swelling: volume a fibre gains in water
 * @stiffness: of a fibre in a room, Pa
 * @wet_stiffness: in water, Pa
 * @packing: share of a wet lock that is hair
 *
 * What the laws of a coat need to know.
 *
 * Since: 0.41
 */
struct _LrgCoatTraits
{
	gdouble radius;
	gdouble count;
	gdouble length;
	gdouble depth;
	gdouble wet_depth;
	gdouble mass;
	gdouble density;
	gdouble spacing;
	gdouble gap;
	gdouble layers;
	gdouble angle;
	gdouble receding;
	gdouble bare_angle;
	gdouble bare_receding;
	gdouble soaks;
	gdouble diffusivity;
	gdouble swelling;
	gdouble stiffness;
	gdouble wet_stiffness;
	gdouble packing;
};

/**
 * LrgCoatManner:
 * @LRG_COAT_ROLLS: drops run off at the least slope and leave nothing
 * @LRG_COAT_STANDS: drops stand on it as beads and hold on
 * @LRG_COAT_HANGS: they get in between the fibres and stay there
 * @LRG_COAT_DRINKS: water runs in by itself
 *
 * What becomes of a drop on a coat.
 *
 * Since: 0.41
 */
typedef enum
{
	LRG_COAT_ROLLS,
	LRG_COAT_STANDS,
	LRG_COAT_HANGS,
	LRG_COAT_DRINKS
} LrgCoatManner;

LRG_AVAILABLE_IN_ALL
GType lrg_coat_manner_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COAT_MANNER (lrg_coat_manner_get_type ())

typedef struct _LrgCoatWetting LrgCoatWetting;

/**
 * LrgCoatWetting:
 * @tension: of the water, N/m; less with soap
 * @angle: on a fibre as it is now, degrees
 * @receding: the same of water that goes off
 * @apparent: angle of a drop that stands on the coat, degrees
 * @apparent_receding: the same where its edge draws back
 * @critical: angle a fibre has to have so that water that got in is driven out again
 * @fibre_pressure: Pa that push water through between two fibres as they usually lie
 * @pressure: Pa that wet the coat, at its weak places; below 0 it drinks
 * @returns: whether it gets rid of water by itself once nothing pushes any more
 *
 * How a coat stands to water.
 *
 * Since: 0.41
 */
struct _LrgCoatWetting
{
	gdouble  tension;
	gdouble  angle;
	gdouble  receding;
	gdouble  apparent;
	gdouble  apparent_receding;
	gdouble  critical;
	gdouble  fibre_pressure;
	gdouble  pressure;
	gboolean returns;
};

/**
 * lrg_coat_traits_init:
 * @traits: (out caller-allocates): what is filled in
 * @ask: (scope call) (nullable): who answers for the numbers of @substance; %NULL to
 *   take @substance for the name of a material
 * @substance: (nullable): what the coat is made of
 *
 * Asks a material for what makes it a coat: `fibre-radius`, `fibre-count`,
 * `fibre-length`, `coat-depth` and the like.  What it does not say is worked out from
 * the others or is that of a dog.
 *
 * Returns: whether the material is a coat: %FALSE when it does not say how thick its
 *   fibres and how deep it is
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_coat_traits_init (LrgCoatTraits       *traits,
                               LrgSubstanceAskFunc  ask,
                               gpointer             substance);

/**
 * lrg_coat_law_get_wetting:
 * @traits: a coat
 * @grease: share of its own grease it has: 1 as it lives, 0 washed out
 * @soap: 0 for clean water, 1 for soapy water
 * @oil: share of its fibres that oil sticks to
 * @wetting: (out caller-allocates): what comes of it
 *
 * The one law of a coat against water.  Cylinders side by side hold water up (Cassie
 * and Baxter 1944) until a pressure bends it through between them (Srinivasan and others
 * 2014); it comes first at the weak places, which are pores with straight walls.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_coat_law_get_wetting (const LrgCoatTraits *traits,
                               gdouble              grease,
                               gdouble              soap,
                               gdouble              oil,
                               LrgCoatWetting      *wetting);

/**
 * lrg_coat_law_get_tilt:
 * @wetting: how a coat stands to water
 * @volume: of the drop, m3
 *
 * Returns: the slope at which the drop begins to run, degrees; 90 when it holds on
 *   upright, too
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_law_get_tilt (const LrgCoatWetting *wetting,
                               gdouble               volume);

/**
 * lrg_coat_law_get_manner:
 * @wetting: how a coat stands to water
 * @volume: of a drop, m3
 *
 * Returns: what becomes of the drop when it is laid on the coat
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgCoatManner lrg_coat_law_get_manner (const LrgCoatWetting *wetting,
                                       gdouble               volume);

/**
 * lrg_coat_law_get_regain:
 * @traits: a coat
 * @humidity: of the air, 0 .. 1
 *
 * Returns: kg of water by kg of quite dry fibre that it comes to in such air
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_law_get_regain (const LrgCoatTraits *traits,
                                 gdouble              humidity);

/**
 * lrg_coat_law_get_soaked:
 * @traits: a coat
 * @seconds: how long its fibres have been in water or in other air
 *
 * Returns: share of the way to what they come to, 0 .. 1
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_law_get_soaked (const LrgCoatTraits *traits,
                                 gdouble              seconds);

/**
 * lrg_coat_law_get_room:
 * @traits: a coat
 *
 * Returns: kg/m2 of water that fill it to its tips when all air is gone
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_law_get_room (const LrgCoatTraits *traits);

/**
 * lrg_coat_law_get_held:
 * @traits: a coat
 *
 * Returns: kg/m2 of water that stay between its fibres when it has dripped
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_law_get_held (const LrgCoatTraits *traits);

/**
 * lrg_coat_law_get_lock:
 * @traits: a coat
 * @wetting: (nullable): how it stands to water, %NULL for clean water that wets it
 * @radius: (out) (optional): of a lock, m
 * @apart: (out) (optional): from one lock to the next, m
 *
 * How large the locks are to which wet hair gathers: until bending costs more than
 * the surface is worth that goes (after Bico and others 2004).
 *
 * Returns: how many hairs are in one, 1 when they stay apart
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_law_get_lock (const LrgCoatTraits  *traits,
                               const LrgCoatWetting *wetting,
                               gdouble              *radius,
                               gdouble              *apart);

/**
 * lrg_coat_law_get_stiffness:
 * @traits: a coat
 * @regain: kg of water by kg of quite dry fibre
 *
 * Returns: Young's modulus of a fibre that has so much water in it, Pa
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_law_get_stiffness (const LrgCoatTraits *traits,
                                    gdouble              regain);

/**
 * lrg_coat_law_get_insulation:
 * @traits: a coat
 * @depth: share of its depth that stands, 0 .. 1
 * @water: share of the room in it that is water, 0 .. 1
 *
 * Returns: how well it keeps warm, m2 K/W
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_law_get_insulation (const LrgCoatTraits *traits,
                                     gdouble              depth,
                                     gdouble              water);

/**
 * lrg_coat_law_get_shake:
 * @mass: of the animal, kg
 * @acceleration: (out) (optional): what its skin feels, m/s2
 *
 * How fast a wet animal shakes itself: the smaller, the faster (Dickerson and others
 * 2012).
 *
 * Returns: Hz
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_law_get_shake (gdouble  mass,
                                gdouble *acceleration);

/**
 * lrg_coat_law_get_shaken:
 * @wetting: (nullable): how it stands to water, %NULL for a coat that water wets
 * @acceleration: m/s2
 *
 * Returns: share of the water between its hairs that is left after a good shake
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_law_get_shaken (const LrgCoatWetting *wetting,
                                 gdouble               acceleration);

G_END_DECLS
