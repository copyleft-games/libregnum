/* lrg-failure-settings-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-failure-settings.h"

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
#define N_FAILURE_SETTINGS_PROPS (9u)
G_GNUC_INTERNAL
void _lrg_failure_settings_install (GObjectClass *klass,
                                    guint         first);
G_GNUC_INTERNAL
void _lrg_failure_settings_load_project (LrgWorld3D  *world,
                                         const gchar *manifest);

G_END_DECLS
