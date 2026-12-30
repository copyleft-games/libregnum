/* lrg-ground-blast.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Blasts in ground that gives: the crater, and what flies out of it until it is down again.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-ground.h"

G_BEGIN_DECLS

/**
 * LRG_GROUND_CLODS:
 *
 * The most clods that one #LrgGroundEjecta has in the air.
 *
 * Since: 0.47
 */
#define LRG_GROUND_CLODS (512)

typedef struct _LrgGroundBlast LrgGroundBlast;

/**
 * LrgGroundBlast:
 * @at: (array fixed-size=3): m, the middle of the charge
 * @charge: kg of TNT, up to 100000; of something else as much as it is worth, see
 *   lrg_blast_get_equivalence()
 * @seed: which way the clods go
 *
 * A charge.  Its middle counts: a ball that lies on the ground has it 0.053 m times the
 * cube root of its kg above, and that makes a much smaller crater than one half sunk in.
 *
 * Since: 0.47
 */
struct _LrgGroundBlast
{
	gdouble at[3];
	gdouble charge;
	guint64 seed;
};

typedef struct _LrgGroundCrater LrgGroundCrater;

/**
 * LrgGroundCrater:
 * @buried: m from the ground down to the middle of the charge; less than 0: above it
 * @scaled: @buried by the cube root of the charge, m/kg^(1/3)
 * @radius: m, where the crater meets the ground as it was; the lip lies outside of it
 * @depth: m below the ground as it was, in the middle
 * @volume: m3 below the ground as it was
 * @mound: m that the ground is lifted by where the charge was too deep for a crater
 * @mound_radius: m of that mound
 * @masses: (array fixed-size=16): kg of each soil that were thrown up; only from a blast
 *   that was fired
 * @thrown: kg, all of those together
 * @dust: kg of @thrown that are fine enough for dust, for a smoke effect; they fly with
 *   the clods and come down with them
 * @clods: how many clods fly
 *
 * What a blast does to the ground.
 *
 * Since: 0.47
 */
struct _LrgGroundCrater
{
	gdouble buried;
	gdouble scaled;
	gdouble radius;
	gdouble depth;
	gdouble volume;
	gdouble mound;
	gdouble mound_radius;
	gdouble masses[LRG_GROUND_SOILS];
	gdouble thrown;
	gdouble dust;
	guint   clods;
};

typedef struct _LrgGroundClod LrgGroundClod;

/**
 * LrgGroundClod:
 * @at: (array fixed-size=3): m
 * @velocity: (array fixed-size=3): m/s
 * @radius: m of a ball of that mass; of sand it is a jet and no lump
 * @mass: kg
 * @soil: which soil of the ground
 *
 * Something that flies.
 *
 * Since: 0.47
 */
struct _LrgGroundClod
{
	gdouble at[3];
	gdouble velocity[3];
	gdouble radius;
	gdouble mass;
	guint   soil;
};

/**
 * lrg_ground_soil_expect_crater:
 * @soil: a soil
 * @charge: kg of TNT
 * @buried: m from the ground down to the middle of the charge; less than 0: above it
 * @out: (out caller-allocates): what to expect
 *
 * The crater in deep, flat ground of one soil, by measured ones.  They differ by two or
 * three times in volume from one shot to the next.
 *
 * Returns: whether there is a crater or a mound
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_soil_expect_crater (const LrgGroundSoil *soil,
                                        gdouble              charge,
                                        gdouble              buried,
                                        LrgGroundCrater     *out);

/**
 * lrg_ground_expect_crater:
 * @self: an #LrgGround
 * @blast: a charge
 * @out: (out caller-allocates): what to expect
 *
 * The same for the ground as it is there, with the mean of its layers down to where the
 * crater reaches.  Changes nothing.  The firm floor may cut off the lower part.
 *
 * Returns: whether there is a crater or a mound; %FALSE on hard ground
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_expect_crater (LrgGround            *self,
                                   const LrgGroundBlast *blast,
                                   LrgGroundCrater      *out);

#define LRG_TYPE_GROUND_EJECTA (lrg_ground_ejecta_get_type ())

/**
 * LrgGroundEjecta:
 *
 * What blasts have thrown up and is not down yet.  With what the ground has it is all that
 * was there before.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroundEjecta, lrg_ground_ejecta, LRG, GROUND_EJECTA, GObject)

/**
 * lrg_ground_ejecta_new:
 * @ground: where it comes from and goes to
 *
 * Returns: (transfer full): nothing in the air yet
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundEjecta * lrg_ground_ejecta_new (LrgGround *ground);

/**
 * lrg_ground_ejecta_get_ground:
 * @self: an #LrgGroundEjecta
 *
 * Returns: (transfer none): its ground
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGround * lrg_ground_ejecta_get_ground (LrgGroundEjecta *self);

/**
 * lrg_ground_ejecta_fire:
 * @self: an #LrgGroundEjecta
 * @blast: a charge
 * @out: (out caller-allocates) (optional): what it did
 *
 * Sets a charge off.  The crater and its lip are there at once; the rest flies, and is
 * taken off the books of the ground until it is down.  Where too much flies already it
 * comes down at once.
 *
 * Returns: whether the ground is another now; %FALSE on hard ground, or for a charge that
 *   is too high, too deep or cannot be
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_ejecta_fire (LrgGroundEjecta      *self,
                                 const LrgGroundBlast *blast,
                                 LrgGroundCrater      *out);

/**
 * lrg_ground_ejecta_step:
 * @self: an #LrgGroundEjecta
 * @seconds: how long, at most 1
 *
 * Lets it fly, and lays down on the ground what comes down.  lrg_ground_step() lets the
 * crater slide.
 *
 * Returns: whether anything still flies
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_ejecta_step (LrgGroundEjecta *self,
                                 gdouble          seconds);

/**
 * lrg_ground_ejecta_get_n_clods:
 * @self: an #LrgGroundEjecta
 *
 * Returns: how many fly
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_ejecta_get_n_clods (LrgGroundEjecta *self);

/**
 * lrg_ground_ejecta_get_clod:
 * @self: an #LrgGroundEjecta
 * @index: which; one that comes down moves those behind it up
 * @out: (out caller-allocates): the clod
 *
 * Returns: whether there is one
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_ejecta_get_clod (LrgGroundEjecta *self,
                                     guint            index,
                                     LrgGroundClod   *out);

/**
 * lrg_ground_ejecta_get_mass:
 * @self: an #LrgGroundEjecta
 * @soil: which soil of the ground
 * @out_gone: (out) (optional): kg that came down where there is no ground, further than
 *   1000 km from the middle, or were in the air at lrg_ground_ejecta_clear()
 *
 * Returns: kg that fly
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_ejecta_get_mass (LrgGroundEjecta *self,
                                    guint            soil,
                                    gdouble         *out_gone);

/**
 * lrg_ground_ejecta_clear:
 * @self: an #LrgGroundEjecta
 *
 * Takes away all that flies.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_ejecta_clear (LrgGroundEjecta *self);

G_END_DECLS
