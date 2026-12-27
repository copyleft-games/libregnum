/* lrg-hair-region.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is different at one place of a head: LrgHairRegion, and hair that is tied up there:
 * LrgHairTie.  Both belong to an LrgHairStyle.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-version.h"
#include "lrg-groom-layer.h"

G_BEGIN_DECLS

/**
 * LrgHairPlace:
 * @LRG_HAIR_PLACE_ALL: all of the head
 * @LRG_HAIR_PLACE_FRONT: from the forehead some 4 cm back
 * @LRG_HAIR_PLACE_TOP: what is above the temples
 * @LRG_HAIR_PLACE_CROWN: where the whorl is, at the back of the top
 * @LRG_HAIR_PLACE_SIDES: above and behind both ears
 * @LRG_HAIR_PLACE_LEFT: the left side, that of the left hand
 * @LRG_HAIR_PLACE_RIGHT: the right side
 * @LRG_HAIR_PLACE_BACK: the back of the head, down to the neck
 * @LRG_HAIR_PLACE_NAPE: the lowest of it
 * @LRG_HAIR_PLACE_UPPER: all that is above the ears, as for hair that is half up
 * @LRG_HAIR_PLACE_LEFT_HALF: the left half of the head
 * @LRG_HAIR_PLACE_RIGHT_HALF: the right half
 *
 * Places of a head where hair grows.  They lie over each other: of regions the later one
 * counts, of ties the first.
 *
 * Since: 0.41
 */
typedef enum
{
	LRG_HAIR_PLACE_ALL,
	LRG_HAIR_PLACE_FRONT,
	LRG_HAIR_PLACE_TOP,
	LRG_HAIR_PLACE_CROWN,
	LRG_HAIR_PLACE_SIDES,
	LRG_HAIR_PLACE_LEFT,
	LRG_HAIR_PLACE_RIGHT,
	LRG_HAIR_PLACE_BACK,
	LRG_HAIR_PLACE_NAPE,
	LRG_HAIR_PLACE_UPPER,
	LRG_HAIR_PLACE_LEFT_HALF,
	LRG_HAIR_PLACE_RIGHT_HALF
} LrgHairPlace;

LRG_AVAILABLE_IN_ALL
GType lrg_hair_place_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HAIR_PLACE (lrg_hair_place_get_type ())

#define LRG_TYPE_HAIR_REGION (lrg_hair_region_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHairRegion, lrg_hair_region, LRG, HAIR_REGION, GObject)

/**
 * lrg_hair_region_new:
 * @place: where
 *
 * Returns: (transfer full): a region that changes nothing yet
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHairRegion * lrg_hair_region_new (LrgHairPlace place);

#define LRG_TYPE_HAIR_TIE (lrg_hair_tie_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHairTie, lrg_hair_tie, LRG, HAIR_TIE, GObject)

/**
 * lrg_hair_tie_new:
 * @takes: which hair it holds
 * @kind: a tail, a braid or a bun
 *
 * Returns: (transfer full): a tie at the back of the head
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHairTie * lrg_hair_tie_new (LrgHairPlace takes,
                               LrgGroomTied kind);

G_END_DECLS
