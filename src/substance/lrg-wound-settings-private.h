/* lrg-wound-settings-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-wound-settings.h"

G_BEGIN_DECLS

/* the order of the table in lrg-wound-settings.c */
typedef enum
{
	WOUND_K_TISSUE_DRAG,
	WOUND_K_TISSUE_STRESS,
	WOUND_K_SIDE_DRAG,
	WOUND_K_POINTED_DRAG,
	WOUND_K_BLUNT_DRAG,
	WOUND_K_NECK_ROUND,
	WOUND_K_NECK_POINTED,
	WOUND_K_BREAK_SPEED,
	WOUND_K_BREAK_SHARE,
	WOUND_K_SKIN_SPEED,
	WOUND_K_SKIN_POWER,
	WOUND_K_BONE_STRENGTH,
	WOUND_K_GRAZE_DEPTH,
	WOUND_K_ARTERY_SPASM,
	WOUND_K_VEIN_PRESSURE,
	WOUND_K_SEEP,
	WOUND_K_GRAZE_SEEP,
	WOUND_K_CLOT_TIME,
	WOUND_K_CLOT_TIME_VEIN,
	WOUND_K_CLOT_POWER,
	WOUND_K_GEL_TIME,
	WOUND_K_CLOTH_SPREAD,
	WOUND_K_OUTSIDE_LIMB,
	WOUND_K_OUTSIDE_TRUNK,
	WOUND_K_SOLIDS,
	WOUND_K_POOL_ANGLE,
	WOUND_K_POOL_DRYING,
	WOUND_K_BACK_SPEED,
	WOUND_K_FORWARD_SPEED,
	WOUND_K_SPATTER_VOLUME,
	WOUND_K_DROP_SHARE,
	WOUND_K_FADE_FAST,
	WOUND_K_FADE_SLOW,
	WOUND_K_FADE_SHARE,
	WOUND_K_OPENS_AT,
	WOUND_K_OPENS_IN,
	WOUND_K_BEHIND_ARMOUR,
	WOUND_K_ARMOUR_SPACING,
	N_WOUND_K
} WoundK;

typedef enum
{
	WOUND_LIMIT_DROPS,
	WOUND_LIMIT_STAINS,
	WOUND_LIMIT_POOLS,
	WOUND_LIMIT_PEOPLE,
	N_WOUND_LIMITS
} WoundLimit;

G_GNUC_INTERNAL
gdouble  _lrg_wound_settings_k      (LrgWoundSettings *self,
                                     WoundK            k);
/* What is shown of the real amount: the factor, and a quarter of it for "little". */
G_GNUC_INTERNAL
gdouble  _lrg_wound_settings_amount (LrgWoundSettings *self);
G_GNUC_INTERNAL
gdouble  _lrg_wound_settings_speed  (LrgWoundSettings *self);
G_GNUC_INTERNAL
guint    _lrg_wound_settings_limit  (LrgWoundSettings *self,
                                     WoundLimit        limit);
/* The two parts, of resolved ones. */
G_GNUC_INTERNAL
gboolean _lrg_wound_settings_wounds (LrgWoundSettings *self);
G_GNUC_INTERNAL
gboolean _lrg_wound_settings_bleeds (LrgWoundSettings *self);
/* Makes both known to LrgSubstanceParts, with their constants. */
G_GNUC_INTERNAL
void     _lrg_wound_settings_register (void);
/* Whether it has a colour of its own; then linear, of a thick layer. */
G_GNUC_INTERNAL
gboolean _lrg_wound_settings_paint  (LrgWoundSettings *self,
                                     gfloat           *out_rgb);
G_GNUC_INTERNAL
gboolean _lrg_wound_settings_dusty  (LrgWoundSettings *self);
/* Changes with every change of it. */
G_GNUC_INTERNAL
guint    _lrg_wound_settings_serial (LrgWoundSettings *self);
/* 1 up to this are the ids of its properties, for components that have the same */
#define N_WOUND_SETTINGS_PROPS (10u)
G_GNUC_INTERNAL
void     _lrg_wound_settings_install (GObjectClass *klass,
                                      guint         first);
/* A level of the project with this text begins in @world; %NULL: of none.  What code has
 * set stays. */
G_GNUC_INTERNAL
void     _lrg_wound_settings_enter_project (LrgWorld3D  *world,
                                            const gchar *text,
                                            const gchar *called);

G_END_DECLS
