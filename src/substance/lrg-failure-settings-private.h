/* lrg-failure-settings-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-failure-settings.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

/* the order of the table in lrg-failure-settings.c */
typedef enum
{
	FAILURE_K_FLATTEN_MOST,
	FAILURE_K_FLAT_BOUNCE,
	FAILURE_K_SHEET_UNTIL,
	FAILURE_K_PLATE_FROM,
	FAILURE_K_RATE_MOST,
	FAILURE_K_WOOD_SPEED_STRENGTH,
	FAILURE_K_WOOD_BLOW,
	FAILURE_K_CLOTH_CURVE,
	FAILURE_K_CLOTH_CURVE_POWER,
	FAILURE_K_CLOTH_POINT,
	FAILURE_K_THREAD_BY_CLOTH,
	FAILURE_K_CLOTH_REACH,
	FAILURE_K_BONE_STRENGTH,
	FAILURE_K_BONE_BREAKS_IN,
	FAILURE_K_BONE_DRAG,
	FAILURE_K_BONE_BEVEL,
	FAILURE_K_RUBBER_CLOSES,
	FAILURE_K_RUBBER_CUT,
	FAILURE_K_GLASS_CRUSHED,
	FAILURE_K_GLASS_HOLE,
	FAILURE_K_GLASS_CONE,
	FAILURE_K_CRACK_COUNT,
	FAILURE_K_CRACK_MOST,
	FAILURE_K_CRACK_SPEED,
	FAILURE_K_CRUMB_SIZE,
	FAILURE_K_SHARD_SHARE,
	FAILURE_K_NDRC,
	FAILURE_K_CRATER_SLOPE,
	FAILURE_K_CRATER_DEPTH,
	FAILURE_K_CONCRETE_REST,
	FAILURE_K_SCAB_SHARE,
	FAILURE_K_BLAST_DENT,
	FAILURE_K_BLAST_DENT_REST,
	FAILURE_K_TEAR_SHARE,
	FAILURE_K_CHAR_RATE,
	FAILURE_K_BUCKLE_HELD,
	FAILURE_K_BUCKLE_FREE,
	FAILURE_K_DUST_CRATER,
	FAILURE_K_DUST_SPLINTER,
	FAILURE_K_BODY_HOLE,
	FAILURE_K_WOOD_DRAG,
	FAILURE_K_SOFT_DRAG,
	FAILURE_K_TUMBLE_NECK,
	FAILURE_K_TUMBLE_TURN,
	FAILURE_K_TUMBLE_SLENDER,
	FAILURE_K_PETAL_SHARE,
	FAILURE_K_BACKED,
	FAILURE_K_RIM_SHARE,
	FAILURE_K_WEAK_BELOW,
	FAILURE_K_WEAK_STRENGTH,
	FAILURE_K_WEAK_DRAG,
	FAILURE_K_NOSE_FLAT,
	FAILURE_K_NOSE_ROUND,
	FAILURE_K_NOSE_POINTED,
	FAILURE_K_THROUGH_RISE,
	FAILURE_K_THROUGH_BEND,
	FAILURE_K_THROUGH_FROM,
	FAILURE_K_THROUGH_SLOPE,
	FAILURE_K_SCAB_RISE,
	FAILURE_K_SCAB_BEND,
	FAILURE_K_SCAB_FROM,
	FAILURE_K_SCAB_SLOPE,
	FAILURE_K_SLIDE_RUBS,
	FAILURE_K_BOUNCE_METAL,
	FAILURE_K_BOUNCE_RUBBER,
	FAILURE_K_BOUNCE_WOOD,
	FAILURE_K_BOUNCE_CLOTH,
	FAILURE_K_BOUNCE_GLASS,
	FAILURE_K_BOUNCE_STONE,
	FAILURE_K_BOUNCE_BROKEN,
	FAILURE_K_BLOW_BACKED,
	FAILURE_K_BLOW_BENT,
	FAILURE_K_BLOW_WHOLE,
	FAILURE_K_BLOW_STIFF,
	FAILURE_K_BLOW_CRACKED,
	FAILURE_K_CHIP_SPEED,
	FAILURE_K_STONE_CHIP_SPEED,
	FAILURE_K_DRAG_FLAT,
	FAILURE_K_DRAG_ROUND,
	FAILURE_K_DRAG_POINTED,
	FAILURE_K_LOOSE_STRENGTH,
	FAILURE_K_SHELL_HOLDS,
	FAILURE_K_CORE_BREAKS,
	FAILURE_K_CORE_CRUMBLES,
	FAILURE_K_CERAMIC_SPACING,
	N_FAILURE_K
} FailureK;

G_GNUC_INTERNAL
gdouble _lrg_failure_settings_k (LrgFailureSettings *self,
                                 FailureK            k);
/* factors; 1 for what is not said */
G_GNUC_INTERNAL
gdouble _lrg_failure_settings_strength (LrgFailureSettings *self);
G_GNUC_INTERNAL
gdouble _lrg_failure_settings_splinter_amount (LrgFailureSettings *self);
G_GNUC_INTERNAL
gdouble _lrg_failure_settings_dust_amount (LrgFailureSettings *self);
G_GNUC_INTERNAL
gboolean _lrg_failure_settings_any (LrgFailureSettings *self);
/* changes with every change of it */
G_GNUC_INTERNAL
guint _lrg_failure_settings_serial (LrgFailureSettings *self);
/* 1 up to this are the ids of its properties, for components that have the same */
#define N_FAILURE_SETTINGS_PROPS (10u)
G_GNUC_INTERNAL
void _lrg_failure_settings_install (GObjectClass *klass,
                                    guint         first);
/* The part "breaking" of LrgSubstanceParts with all that can be set here: known before a
 * file is read. */
G_GNUC_INTERNAL
void _lrg_failure_settings_learn (void);
/* What holds for a thing, nothing unless "breaking" is on for it: @own, what `material-parts3d` says on it and above it, the
 * level (`failure3d`, "materials:"), the game and its project (`failure:`, "materials:").
 * @before: what was found the last time, returned again when nothing has changed.
 * (transfer full) */
G_GNUC_INTERNAL
LrgFailureSettings * _lrg_failure_settings_find (LrgEntity3D        *entity,
                                                 LrgFailureSettings *own,
                                                 LrgFailureSettings *before);
/* the same for what is no entity; (transfer full) */
G_GNUC_INTERNAL
LrgFailureSettings * _lrg_failure_settings_find_world (LrgWorld3D *world);
/* The block "failure:" of the project of a level, whose whole file is @text; NULL: it has
 * none.  @called is for messages. */
G_GNUC_INTERNAL
void _lrg_failure_settings_enter_project (LrgWorld3D  *world,
                                          const gchar *text,
                                          const gchar *called);

/* Gives @entity a `failure-panel3d` when everything takes part; @known: kept by the
 * caller, so that asking again costs nothing. */
G_GNUC_INTERNAL
void _lrg_failure_component_take_part (LrgEntity3D         *entity,
                                       LrgFailureSettings **known);

G_END_DECLS
