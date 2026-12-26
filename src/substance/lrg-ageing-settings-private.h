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
	SET_CORROSION, SET_PITTING, SET_ROT, SET_SUN, SET_WARMTH, SET_FADING, SET_CHALKING, SET_RAIN, SET_FROST, SET_CARBONATION, SET_SALTING, SET_BORERS,
	SET_RUBBING, SET_COATS, SET_CREEP, SET_GALVANIC,
	/* heat */
	SET_HEAT, SET_MELTING, SET_CHARRING, SET_BURNING, SET_GLOWING, SET_HEAT_CRACKS, SET_SCALE,
	SET_TO_FIRE, SET_TO_AIR, SET_TO_LIQUID, SET_TO_CONDITION,
	/* between things of a level: 0 until somebody says so */
	SET_WEAKENS, SET_OWN_CONDITION, SET_HEAT_WEAKENS, SET_FIRES, SET_NEIGHBOURS, SET_MELT_RUNS, SET_POOLS,
	SET_N_PARTS,
	/* constants */
	SET_WATER_WARM = SET_N_PARTS, SET_WATER_SPLASH, SET_WATER_FLOW, SET_PIT_SLOWING,
	SET_ROT_LEAST, SET_ROT_FULL, SET_ROT_WARM, SET_ROT_REFERENCE, SET_ROT_STRENGTH,
	SET_FROST_FULL, SET_FROST_SALT, SET_SALT_LIMIT, SET_SALT_FACE, SET_CRACK_FIRST, SET_CRACK_COVER, SET_CRACK_OPENS,
	SET_COAT_SPREAD, SET_COAT_PINHOLES, SET_CREEP_LOSS, SET_CREEP_SPREAD, SET_CREEP_QUALITY, SET_CREEP_ZINC, SET_GALVANIC_LOW, SET_GALVANIC_FULL, SET_CATHODE,
	SET_OXYGEN_HEAT, SET_FIRE_POINT, SET_FIRE_END, SET_FLAME_AIR, SET_FLAME_SHINE, SET_FLAME_MOST,
	SET_GLOW_RATE, SET_GLOW_ENERGY, SET_MELT_FILM, SET_FIRE_TRANSFER, SET_TOUCHING, SET_REACH, SET_FLAME_SHARE, SET_FLAME_HOT,
	SET_N
} AgeingSetting;

/* All SET_N of them as they count: parts and laws are 0 while their part is off.  Of the
 * thread that steps the world, as LrgSubstanceParts. */
G_GNUC_INTERNAL
const gdouble * _lrg_ageing_settings_get_values (LrgAgeingSettings *self);
/* The same worked out into @out, SET_N of them, and kept nowhere: for a worker that looks
 * at settings which others have too. */
G_GNUC_INTERNAL
void _lrg_ageing_settings_look (LrgAgeingSettings *self,
                                gdouble           *out);
/* its thing came into another level: the next one who asks hears what is on there */
G_GNUC_INTERNAL
void _lrg_ageing_settings_ask_again (LrgAgeingSettings *self);
/* another number whenever something is said anywhere */
G_GNUC_INTERNAL
guint _lrg_ageing_settings_get_stamp (void);
/* whether "decay" is on */
G_GNUC_INTERNAL
gboolean _lrg_ageing_settings_ages (LrgAgeingSettings *self);
/* the speed of a law, with the factor of "decay"; 0 while that is off */
G_GNUC_INTERNAL
gdouble _lrg_ageing_settings_get_law (LrgAgeingSettings *self,
                                      const gchar       *law);
/* registers the settings, for lists of them */
G_GNUC_INTERNAL
void _lrg_ageing_settings_learn (void);

G_END_DECLS
