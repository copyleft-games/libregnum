/* lrg-strike-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-firmness-private.h"
#include "lrg-driven.h"
#include "lrg-strike.h"

G_BEGIN_DECLS

#define STRIKE_PART "striking"

/* the order of the table in lrg-strike-settings.c */
typedef enum
{
	STRIKE_K_NARROW,
	STRIKE_K_YIELDS_AT,
	STRIKE_K_HASTE,
	STRIKE_K_HASTE_MOST,
	STRIKE_K_ALIKE,
	STRIKE_K_RING,
	STRIKE_K_RADIAL,
	STRIKE_K_DEEP,
	STRIKE_K_COVERS,
	STRIKE_K_EDGE,
	STRIKE_K_CORNER,
	STRIKE_K_HEAD_HELD,
	STRIKE_K_FOOT,
	STRIKE_K_FOLDS,
	STRIKE_K_FLING,
	STRIKE_K_FACES,
	STRIKE_K_NAIL_POINT,
	STRIKE_K_NAIL_RUBS,
	STRIKE_K_NAIL_POINT_LENGTH,
	STRIKE_K_NAIL_INTO_END,
	STRIKE_K_NAIL_HASTE,
	STRIKE_K_NAIL_SPLITS,
	STRIKE_K_STAKE_RUBS,
	STRIKE_K_STONE_RUBS,
	STRIKE_K_SLOWEST,
	STRIKE_K_LOUDNESS,
	N_STRIKE_K
} StrikeK;

typedef struct
{
	gdouble k[N_STRIKE_K];
	gdouble factor;
} StrikeRules;

/* the part and its settings, for lrg-substance-parts.c */
G_GNUC_INTERNAL
void _lrg_strike_know (void);
/* what holds for a thing, a level, or the game (%NULL) */
G_GNUC_INTERNAL
void _lrg_strike_read_rules (GObject     *thing,
                             StrikeRules *out);

/* What the built-in ways see: more than what they are given. */
typedef struct
{
	LrgStrikeCase      open;            /* first */
	LrgFailureLayer    layer;
	LrgFailureCase     about;           /* of its material, for the laws of failure */
	FailureStuff       stuff;
	const StrikeRules *rules;
	gdouble            pressure;        /* Pa at which it gives where they touch */
	gdouble            met;             /* the same of the other */
	gdouble            compliance;      /* 1/Pa, of both */
} StrikeSide;

typedef struct
{
	const gchar   *name;
	LrgStrikeFunc  func;
} StrikeBuiltin;

/* NULL-terminated */
G_GNUC_INTERNAL
const StrikeBuiltin * _lrg_strike_get_builtins (void);
/* the one of the two as it was taken */
G_GNUC_INTERNAL
const LrgStriker * _lrg_strike_peek_striker (const LrgStrike *self,
                                             guint            side);
/* kg that counted */
G_GNUC_INTERNAL
gdouble _lrg_strike_get_mass (const LrgStrike *self);
/* what @side was hit with, for who keeps its scars */
G_GNUC_INTERNAL
void _lrg_strike_fill_load (const LrgStrike *self,
                            guint            side,
                            LrgLoad         *load);
/* the same blow goes on: @next is what came of what @self had left; takes @next */
G_GNUC_INTERNAL
void _lrg_strike_go_on (LrgStrike *self,
                        LrgStrike *next);
/* It is of the stuff, size and layers of @next from now on, and as deep and bent as it
 * was. */
G_GNUC_INTERNAL
void _lrg_driven_become (LrgDriven *self,
                         LrgDriven *next);
/* lrg_driven_strike() without its happening */
G_GNUC_INTERNAL
LrgStrike * _lrg_driven_try (LrgDriven        *self,
                             const LrgStriker *other,
                             gdouble           speed,
                             gdouble           lean,
                             gdouble           offset);
/* m its head is pressed in */
G_GNUC_INTERNAL
gdouble _lrg_driven_get_sunk (LrgDriven *self);
/* m by N, of what bends or is pressed together as a whole */
G_GNUC_INTERNAL
gdouble _lrg_strike_get_spring (const StrikeSide *self);
/* m a crack runs from a blow of @force, from its middle */
G_GNUC_INTERNAL
gdouble _lrg_strike_get_crack (const StrikeSide *self,
                               gdouble           force);

G_END_DECLS
