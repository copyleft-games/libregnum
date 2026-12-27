/* lrg-ageing-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files about time and heat share.
 */

#pragma once

#include <math.h>

#include "lrg-ageing.h"
#include "lrg-heating.h"
#include "lrg-ageing-settings-private.h"
#include "lrg-condition-component.h"

G_BEGIN_DECLS

#define AGEING_MONTH     (LRG_YEAR / 12.0)
#define AGEING_ROOM      (293.15)         /* K */
#define AGEING_ICE       (273.15)
#define AGEING_MAX_LAWS  (32u)

/* @x within bounds; @low for what is no number */
static inline gdouble
ageing_within (gdouble x,
               gdouble low,
               gdouble high)
{
	return x >= low ? MIN (x, high) : low;
}

static inline gdouble
ageing_or (gdouble x,
           gdouble other)
{
	return isfinite (x) ? x : other;
}

/* 0 below @low, 1 above @high, smooth between */
static inline gdouble
ageing_ramp (gdouble x,
             gdouble low,
             gdouble high)
{
	const gdouble s = ageing_within ((x - low) / (high - low), 0.0, 1.0);

	return s * s * (3.0 - 2.0 * s);
}

/* the surroundings at the moments that stand for month @month; valid until the
 * climate is changed or 128 other months were asked for */
G_GNUC_INTERNAL
const LrgSurroundings * _lrg_climate_get_month (LrgClimate *self,
                                                gint64      month,
                                                guint      *out_n);
/* for simulations: no libm, and so the same on every machine */
G_GNUC_INTERNAL
void _lrg_climate_sample_exactly (LrgClimate      *self,
                                  gdouble          share,
                                  gdouble          clock,
                                  gdouble          clouds,
                                  LrgSurroundings *out);
/* the same each year */
G_GNUC_INTERNAL
gboolean _lrg_climate_is_yearly (LrgClimate *self);
/* grows when something is set */
G_GNUC_INTERNAL
guint _lrg_climate_get_stamp (LrgClimate *self);

G_GNUC_INTERNAL
void _lrg_ageing_register_builtins (void);
/* For a worker that ages something: no law comes or goes until it releases them.  FALSE,
 * and nothing is held, when there are laws of a game: those are for the main thread. */
G_GNUC_INTERNAL
gboolean _lrg_ageing_laws_hold (void);
G_GNUC_INTERNAL
void _lrg_ageing_laws_release (void);

/* lrg_heating_new() followed by lrg_heating_set_settings(), but for a worker: @settings
 * (nullable) are its own, and those of the game are only looked at. */
G_GNUC_INTERNAL
LrgHeating * _lrg_heating_new_apart (LrgSubstanceAskFunc ask,
                                     gpointer            substance,
                                     GDestroyNotify      destroy,
                                     LrgHeatShape        shape,
                                     gdouble             thickness,
                                     gdouble             wetness,
                                     gdouble             temperature,
                                     guint               cells,
                                     LrgAgeingSettings  *settings);
/* the same for lrg_heating_new_of() */
G_GNUC_INTERNAL
LrgHeating * _lrg_heating_new_of_apart (gpointer           substance,
                                        LrgHeatShape       shape,
                                        gdouble            thickness,
                                        gdouble            wetness,
                                        gdouble            temperature,
                                        LrgAgeingSettings *settings);

/* Between things of one level, see lrg-heating.c. */
/* lrg_heating_advance(), given up in the middle once @cancellable (nullable) is cancelled */
G_GNUC_INTERNAL
void _lrg_heating_advance (LrgHeating   *self,
                           gdouble       dt,
                           GCancellable *cancellable);
G_GNUC_INTERNAL
gdouble _lrg_heating_exchange (LrgHeating *self,
                               guint       face,
                               gdouble     area,
                               LrgHeating *other,
                               guint       other_face,
                               gdouble     other_area,
                               gdouble     conducts,
                               gdouble     dt);
G_GNUC_INTERNAL
void _lrg_heating_shine_at (LrgHeating *self,
                            gdouble     area,
                            LrgHeating *other,
                            guint       other_face,
                            gdouble     other_area,
                            gdouble     joules);
/* a plate of melt, without the water of the solid, in @cells layers */
G_GNUC_INTERNAL
LrgHeating * _lrg_heating_new_molten (gpointer substance,
                                      gdouble  thickness,
                                      gdouble  temperature,
                                      guint    cells);
/* Lets the rust that a condition3d remembers go as fast as @ageing, by as many of its years
 * as go by in a year of the game; see lrg-condition-component.c. */
G_GNUC_INTERNAL
void _lrg_condition_component_age (LrgConditionComponent *self,
                                   LrgAgeing             *ageing,
                                   gdouble                pace);
/* a new one of the same material, thickness and settings, at room temperature */
G_GNUC_INTERNAL
LrgHeating * _lrg_heating_new_like (LrgHeating *self);
G_GNUC_INTERNAL
void _lrg_heating_spread (LrgHeating *self,
                          gdouble     by);

/* the numbers of its settings, by AgeingSetting */
G_GNUC_INTERNAL
const gdouble * _lrg_ageing_get_values (LrgAgeing *self);
G_GNUC_INTERNAL
LrgAgeingSettings * _lrg_ageing_get_settings (LrgAgeing *self);
G_GNUC_INTERNAL
LrgAgeingSettings * _lrg_heating_get_settings (LrgHeating *self);

/* What a look went through, for a map: how far things were at the ends of the
 * months, each counted from the beginning. */
typedef struct
{
	gdouble time;
	gdouble dose;        /* of the corrosion of what is bare: grows evenly */
	gdouble loss;        /* m gone where it was bare from the beginning */
	gdouble coat;        /* m gone from the outermost coat */
	gdouble creep;       /* m that rust has gone under it from a scratch */
} AgeingMark;

G_GNUC_INTERNAL
const AgeingMark * _lrg_ageing_get_marks (LrgAgeing *self,
                                          guint     *out_n);
G_GNUC_INTERNAL
void _lrg_ageing_keep_marks (LrgAgeing *self);

/* the number of a law's name, that never changes; -1 when there was no such law */
G_GNUC_INTERNAL
gint _lrg_ageing_law_get_slot (const gchar *name);
G_GNUC_INTERNAL
const gchar * _lrg_ageing_law_get_slot_name (guint slot);
/* nullable */
G_GNUC_INTERNAL
LrgAgeingLaw * _lrg_ageing_law_at (guint slot);
G_GNUC_INTERNAL
guint _lrg_ageing_law_get_generation (void);
G_GNUC_INTERNAL
gboolean _lrg_ageing_law_follows_amount (LrgAgeingLaw *self);

/* What a thing has that its climate does not know; NaN for as the climate has it. */
G_GNUC_INTERNAL
void _lrg_ageing_set_state (LrgAgeing *self,
                            gdouble    wetness,
                            gdouble    temperature);

/* what a map of its face needs */
typedef struct
{
	gdouble  thickness;
	gdouble  dose;            /* as in the marks, now */
	gdouble  loss;
	gdouble  slowing;
	gdouble  washes;          /* share of what corrodes that rain takes */
	gdouble  swells;          /* m3 of crust that stay for a m3 of metal */
	guint    n_coats;
	gdouble  coat;            /* m of the outermost when it was new */
	gdouble  coat_left;       /* of all, on the mean */
	gdouble  spread;
	gdouble  worn;            /* share where they are all through */
	gboolean scratched;
	gdouble  scratch_width;
	gdouble  scratch_dose;    /* when it was scratched */
	gdouble  color[3];        /* of the outermost coat */
	gdouble  stain[3];
} AgeingLook;

G_GNUC_INTERNAL
void _lrg_ageing_get_look (LrgAgeing  *self,
                           AgeingLook *out);
/* the colour of a bare spot of it that has lost so much */
G_GNUC_INTERNAL
void _lrg_ageing_get_shade (LrgAgeing *self,
                            gdouble    loss,
                            gdouble   *out_color);
/* how fast rust goes under its paint where bare metal loses "creep-loss" in a year, m/s; what
 * zinc under that leaves of the speed, and of the rust of open spots; and what another metal
 * beside it makes of that */
G_GNUC_INTERNAL
gdouble _lrg_ageing_get_creep_rate (LrgAgeing *self);
G_GNUC_INTERNAL
gdouble _lrg_ageing_get_creep_slowed (LrgAgeing *self);
G_GNUC_INTERNAL
gdouble _lrg_ageing_get_spared (LrgAgeing *self);
G_GNUC_INTERNAL
gdouble _lrg_ageing_get_beside (LrgAgeing *self);
/* m that a bare face of it loses in a first year in its climate, without the factor of the
 * part, and the power of time it goes on with */
G_GNUC_INTERNAL
gdouble _lrg_ageing_get_first_year (LrgAgeing *self,
                                    gdouble   *out_slowing);
/* m that corrosion took from all its faces, and the share of its strength that rot left */
G_GNUC_INTERNAL
gdouble _lrg_ageing_get_corroded (LrgAgeing *self);
G_GNUC_INTERNAL
gdouble _lrg_ageing_get_rot_left (LrgAgeing *self);
/* m of a plate that are char, molten or gone */
G_GNUC_INTERNAL
gdouble _lrg_heating_get_lost (LrgHeating *self);
/* what of the books was handed to the air already */
G_GNUC_INTERNAL
LrgHeatBooks * _lrg_heating_get_given (LrgHeating *self);
/* kg of melt and slag that wait to be taken, to be lessened by whoever takes them */
G_GNUC_INTERNAL
gdouble * _lrg_heating_get_ready (LrgHeating *self,
                                  gdouble    *out_temperature);
/* what the gas that comes out of it is made of, for a kg, and J that it gives */
G_GNUC_INTERNAL
gdouble _lrg_heating_get_gas (const LrgHeating *self,
                              gdouble          *out_carbon,
                              gdouble          *out_hydrogen);
/* a number of its material, cold */
G_GNUC_INTERNAL
gdouble _lrg_heating_ask_cold (LrgHeating  *self,
                               const gchar *property);

G_END_DECLS
