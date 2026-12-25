/* lrg-grain.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGrain: strength, stiffness and splitting of what is not the same every
 * way: wood, carbon fibre, cloth.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-stuff.h"

G_BEGIN_DECLS

/**
 * LrgGrainBreak:
 * @LRG_GRAIN_BREAK_ACROSS: the fibres themselves tear or are crushed
 * @LRG_GRAIN_BREAK_SPLIT: it opens between the fibres
 * @LRG_GRAIN_BREAK_SHEAR: it slides along the fibres
 *
 * How something with a grain gives way.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_GRAIN_BREAK_ACROSS,
	LRG_GRAIN_BREAK_SPLIT,
	LRG_GRAIN_BREAK_SHEAR
} LrgGrainBreak;

LRG_AVAILABLE_IN_ALL
GType lrg_grain_break_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GRAIN_BREAK (lrg_grain_break_get_type ())

/**
 * LrgGrain:
 * @stiffness: along the grain, Pa
 * @stiffness_across: across it, Pa
 * @shear_stiffness: Pa
 * @poisson_ratio: how much it narrows across when pulled along
 * @tension: strength along, Pa
 * @tension_across: strength across, Pa
 * @compression: strength along when pressed, Pa
 * @compression_across: strength across when pressed, Pa
 * @shear: strength against sliding along the grain, Pa
 *
 * The numbers of something with a grain.  All can be written.
 *
 * Since: 0.36
 */
typedef struct
{
	gdouble stiffness;
	gdouble stiffness_across;
	gdouble shear_stiffness;
	gdouble poisson_ratio;
	gdouble tension;
	gdouble tension_across;
	gdouble compression;
	gdouble compression_across;
	gdouble shear;
} LrgGrain;

LRG_AVAILABLE_IN_ALL
GType lrg_grain_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GRAIN (lrg_grain_get_type ())

/**
 * lrg_grain_copy:
 * @self: an #LrgGrain
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgGrain * lrg_grain_copy (const LrgGrain *self);

/**
 * lrg_grain_free:
 * @self: (nullable): an #LrgGrain
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_grain_free (LrgGrain *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgGrain, lrg_grain_free)

/**
 * lrg_grain_read:
 * @self: (out caller-allocates): an #LrgGrain
 * @stuff: what it is made of
 *
 * Asks for the numbers: `stiffness`, `poisson-ratio`, `tensile-strength`,
 * `compressive-strength`, `shear-strength`, `grain-ratio`, and, where they are
 * known, `grain-stiffness` (stiffness across by that along) and
 * `shear-stiffness`.  What is missing is guessed: without a grain the shear
 * stiffness is E / 2 (1 + v), with one E / 16, as for softwood (Wood Handbook
 * 2010, table 5-1).
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_grain_read (LrgGrain       *self,
                     const LrgStuff *stuff);

/**
 * lrg_grain_hankinson:
 * @along: strength along the grain
 * @across: strength across it
 * @angle: between load and grain, in radians
 * @power: 2 for pressure (Hankinson 1921); 1.5 to 2 for tension
 *
 * P Q / (P sin^n + Q cos^n).
 *
 * Returns: the strength at that angle, in the unit of the two
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_grain_hankinson (gdouble along,
                             gdouble across,
                             gdouble angle,
                             gdouble power);

/**
 * lrg_grain_get_stiffness:
 * @self: an #LrgGrain
 * @angle: between load and grain, in radians
 *
 * 1/E = cos4/E1 + (1/G - 2v/E1) sin2 cos2 + sin4/E2.
 *
 * Returns: Pa
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_grain_get_stiffness (const LrgGrain *self,
                                 gdouble         angle);

/**
 * lrg_grain_get_load:
 * @self: an #LrgGrain
 * @along: stress along the grain, Pa; below 0: pressed
 * @across: stress across it, Pa
 * @shear: Pa
 * @out_break: (out) (optional): how it would give way
 *
 * Tsai and Hill's rule.
 *
 * Returns: the share of its strength that is used; it gives way at 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_grain_get_load (const LrgGrain *self,
                            gdouble         along,
                            gdouble         across,
                            gdouble         shear,
                            LrgGrainBreak  *out_break);

/**
 * lrg_grain_get_strength:
 * @self: an #LrgGrain
 * @angle: between load and grain, in radians
 * @pressed: whether it is pressed, not pulled
 * @out_break: (out) (optional): how it gives way
 *
 * Returns: Pa it holds when loaded that way, by lrg_grain_get_load()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_grain_get_strength (const LrgGrain *self,
                                gdouble         angle,
                                gboolean        pressed,
                                LrgGrainBreak  *out_break);

/**
 * lrg_grain_get_crack:
 * @self: an #LrgGrain
 * @angle: between load and grain, in radians
 *
 * Where a crack that lies square to the load runs on: at each angle the pull
 * that opens it is held against the strength there, and it goes where the two
 * come closest (the normal stress ratio of Buczek and Herakovich 1985).
 *
 * Returns: the angle between the crack's way and the grain, in radians; 0:
 *   it splits
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_grain_get_crack (const LrgGrain *self,
                             gdouble         angle);

G_END_DECLS
