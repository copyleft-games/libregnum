/* lrg-ageing-settings-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-ageing-settings.h"

G_BEGIN_DECLS

/* The parts, then the constants, in the order of the table in lrg-ageing-settings.c. */
typedef enum
{
	/* laws */
	SET_CORROSION, SET_PITTING, SET_ROT, SET_SUN, SET_WARMTH, SET_FADING, SET_CHALKING, SET_RAIN, SET_FROST, SET_CARBONATION, SET_SALTING,
	SET_RUBBING, SET_COATS, SET_CREEP, SET_GALVANIC,
	/* heat */
	SET_HEAT, SET_MELTING, SET_CHARRING, SET_BURNING, SET_GLOWING, SET_HEAT_CRACKS, SET_SCALE,
	SET_TO_FIRE, SET_TO_AIR, SET_TO_LIQUID, SET_TO_CONDITION,
	SET_N_PARTS,
	/* constants */
	SET_WATER_WARM = SET_N_PARTS, SET_WATER_SPLASH, SET_WATER_FLOW, SET_PIT_SLOWING,
	SET_ROT_LEAST, SET_ROT_FULL, SET_ROT_WARM, SET_ROT_STRENGTH,
	SET_FROST_FULL, SET_FROST_SALT, SET_SALT_LIMIT, SET_SALT_FACE, SET_CRACK_FIRST, SET_CRACK_COVER, SET_CRACK_OPENS,
	SET_COAT_SPREAD, SET_COAT_PINHOLES, SET_GALVANIC_LOW, SET_GALVANIC_FULL, SET_CATHODE,
	SET_OXYGEN_HEAT, SET_FIRE_POINT, SET_FIRE_END, SET_FLAME_AIR, SET_FLAME_SHINE, SET_FLAME_MOST,
	SET_GLOW_RATE, SET_GLOW_ENERGY, SET_MELT_FILM, SET_FIRE_TRANSFER, SET_FLAME_HOT,
	SET_N
} AgeingSetting;

/* all SET_N of them as they count; valid until something is set anywhere */
G_GNUC_INTERNAL
const gdouble * _lrg_ageing_settings_get_values (LrgAgeingSettings *self);
/* grows whenever something is set anywhere */
G_GNUC_INTERNAL
guint _lrg_ageing_settings_get_stamp (void);

/* whether any law is switched on, or rubbing */
G_GNUC_INTERNAL
gboolean _lrg_ageing_settings_ages (LrgAgeingSettings *self);

/* what the project of a level says, from its project.ryaml */
G_GNUC_INTERNAL
void _lrg_ageing_settings_load_project (LrgWorld3D  *world,
                                        const gchar *path);

/* the `ageing-settings3d` of a level, without a search */
struct _LrgAgeingSettingsComponent;
G_GNUC_INTERNAL
struct _LrgAgeingSettingsComponent * _lrg_ageing_settings_component_of (LrgWorld3D *world);
/* without what an `ageing-settings3d` in the level says */
G_GNUC_INTERNAL
LrgAgeingSettings * _lrg_ageing_settings_get_of_project (LrgWorld3D *world);
G_GNUC_INTERNAL
void _lrg_ageing_settings_set_parent (LrgAgeingSettings *self,
                                      LrgAgeingSettings *parent);

G_END_DECLS
