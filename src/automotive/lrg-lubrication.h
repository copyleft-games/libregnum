/* lrg-lubrication.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLubrication: the oil of an engine: how much there is, how thick it is by its warmth,
 * what pressure the pump makes of it, and what becomes of bearings that get none.
 *
 * docs/modules/automotive/cooling-and-wear.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-car-leaks.h"
#include "lrg-car-state.h"
#include "lrg-combustion.h"

G_BEGIN_DECLS

/**
 * LrgLubricationError:
 * @LRG_LUBRICATION_ERROR_VALUE: a number of it cannot be
 * @LRG_LUBRICATION_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgLubrication.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_LUBRICATION_ERROR_VALUE,
	LRG_LUBRICATION_ERROR_STATE
} LrgLubricationError;

/**
 * LRG_LUBRICATION_ERROR:
 *
 * The domain of #LrgLubricationError.
 *
 * Since: 0.48
 */
#define LRG_LUBRICATION_ERROR (lrg_lubrication_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_lubrication_error_quark (void);

/**
 * LrgLubricationPart:
 * @LRG_LUBRICATION_PART_SUMP: broken it has a hole at its lowest point
 * @LRG_LUBRICATION_PART_FILTER: broken it leaks by the pressure of the pump: fast, and only
 *   while the engine runs
 * @LRG_LUBRICATION_PART_PUMP: makes less pressure the worse it is
 * @LRG_LUBRICATION_PART_BEARINGS: wear fast without pressure; at 0 the engine has seized
 * @LRG_LUBRICATION_PART_LAST: how many there are
 *
 * What can be broken of it, and mended.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_LUBRICATION_PART_SUMP,
	LRG_LUBRICATION_PART_FILTER,
	LRG_LUBRICATION_PART_PUMP,
	LRG_LUBRICATION_PART_BEARINGS,
	LRG_LUBRICATION_PART_LAST
} LrgLubricationPart;

#define LRG_TYPE_LUBRICATION_PART (lrg_lubrication_part_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_lubrication_part_get_type (void) G_GNUC_CONST;

typedef struct _LrgLubricationSpec   LrgLubricationSpec;
typedef struct _LrgLubricationInput  LrgLubricationInput;
typedef struct _LrgLubricationOutput LrgLubricationOutput;

/**
 * LrgLubricationSpec:
 * @volume: l at the upper mark, 0.2 to 500
 * @low: l that are missing at the lower mark
 * @viscosity_40: mm2/s at 40 °C, new
 * @viscosity_100: mm2/s at 100 °C, new
 * @idle_rpm: turns a minute at which @idle_pressure is
 * @idle_pressure: kPa that the pump makes there with oil of 100 °C
 * @relief: kPa at which its valve opens
 * @friction_share: of the friction of the engine that warms the oil
 * @coolant_conductance: W/K between oil and coolant
 * @loss: W/K from the sump to still air
 * @consumption: kg of oil for each kg of fuel that a new engine burns
 * @life: turns of the crank after which the oil is used up
 * @sump_place: (array fixed-size=3): m, its lowest point in the frame of the vehicle
 *
 * What oils an engine. Begin with lrg_lubrication_spec_init().
 *
 * Since: 0.48
 */
struct _LrgLubricationSpec
{
	gdouble volume;
	gdouble low;
	gdouble viscosity_40;
	gdouble viscosity_100;
	gdouble idle_rpm;
	gdouble idle_pressure;
	gdouble relief;
	gdouble friction_share;
	gdouble coolant_conductance;
	gdouble loss;
	gdouble consumption;
	gdouble life;
	gdouble sump_place[3];
};

/**
 * LrgLubricationInput:
 * @friction: W that the friction of the engine takes
 * @rpm: turns a minute of the crank
 * @coolant: °C of the coolant
 * @outside: °C of the air
 * @air_speed: m/s that the air goes past with
 * @fuel: kg/s that the engine burns
 * @worn: 0 to 1, how far its cylinders are: it burns more oil by that
 * @aside: m/s2 with which the oil is pushed away from where the pump sucks, in a bend or
 *   under the brakes
 *
 * What it meets in a step.
 *
 * Since: 0.48
 */
struct _LrgLubricationInput
{
	gdouble friction;
	gdouble rpm;
	gdouble coolant;
	gdouble outside;
	gdouble air_speed;
	gdouble fuel;
	gdouble worn;
	gdouble aside;
};

/**
 * LrgLubricationOutput:
 * @temperature: °C of the oil
 * @viscosity: mm2/s that it has at that
 * @pressure: kPa above the air, what the gauge shows
 * @level: share of @volume that is there
 * @quality: 1 new to 0 used up
 * @leaks: l/s that run out
 * @burns: kg/s that the engine burns: blue smoke
 * @grinds: 1 or more: how much faster all that rubs in the engine wears by this oil
 * @strength: strength of the engine by its bearings; 0 when it has seized
 * @seized: whether it has
 * @warns: whether there is too little pressure for a lamp that is lit below 40 kPa. An
 *   engine that stands has none
 *
 * What it does.
 *
 * Since: 0.48
 */
struct _LrgLubricationOutput
{
	gdouble  temperature;
	gdouble  viscosity;
	gdouble  pressure;
	gdouble  level;
	gdouble  quality;
	gdouble  leaks;
	gdouble  burns;
	gdouble  grinds;
	gdouble  strength;
	gboolean seized;
	gboolean warns;
};

/**
 * lrg_lubrication_spec_init:
 * @spec: (out caller-allocates): to fill
 * @engine: (nullable): the engine it is for; %NULL: the petrol engine of
 *   lrg_combustion_spec_init()
 *
 * What is usual for that engine: 5W-30, or 15W-40 in a diesel above 6 l, 100 kPa hot at
 * idle and a valve at 450.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_lubrication_spec_init (LrgLubricationSpec      *spec,
                                const LrgCombustionSpec *engine);

/**
 * lrg_lubrication_spec_set_grade:
 * @spec: to change
 * @grade: "0W-20", "5W-30", "5W-40", "10W-40", "15W-40" or "20W-50"
 *
 * Fills in how thick a common oil of that grade is at 40 and 100 °C.
 *
 * Returns: %FALSE when that grade is not known
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_lubrication_spec_set_grade (LrgLubricationSpec *spec,
                                         const gchar        *grade);

/**
 * lrg_lubrication_spec_check:
 * @spec: what it is to be
 * @error: (nullable): return location for an #LrgLubricationError
 *
 * Returns: whether there can be such a one
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_lubrication_spec_check (const LrgLubricationSpec  *spec,
                                     GError                   **error);

/**
 * lrg_lubrication_spec_get_viscosity:
 * @spec: an oil
 * @temperature: °C
 *
 * By the law of Walther, as ASTM D341 has it, through its two points.
 *
 * Returns: mm2/s, at most 1e6
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_lubrication_spec_get_viscosity (const LrgLubricationSpec *spec,
                                            gdouble                   temperature);

#define LRG_TYPE_LUBRICATION (lrg_lubrication_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLubrication, lrg_lubrication, LRG, LUBRICATION, GObject)

/**
 * lrg_lubrication_new:
 * @spec: what it is
 * @temperature: °C of the oil at first
 * @error: (nullable): return location for an #LrgLubricationError
 *
 * Returns: (transfer full) (nullable): a new #LrgLubrication, full of new oil
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgLubrication * lrg_lubrication_new (const LrgLubricationSpec  *spec,
                                      gdouble                    temperature,
                                      GError                   **error);

/**
 * lrg_lubrication_get_spec:
 * @self: an #LrgLubrication
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_lubrication_get_spec (LrgLubrication     *self,
                               LrgLubricationSpec *out);

/**
 * lrg_lubrication_step:
 * @self: an #LrgLubrication
 * @in: what it meets
 * @seconds: how long, up to 0.25; more counts as that
 * @out: (out caller-allocates) (optional): what it does
 *
 * Numbers that are none count as 0.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_lubrication_step (LrgLubrication            *self,
                           const LrgLubricationInput *in,
                           gdouble                    seconds,
                           LrgLubricationOutput      *out);

/**
 * lrg_lubrication_read:
 * @self: an #LrgLubrication
 * @out: (out caller-allocates): what it did in the last step
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_lubrication_read (LrgLubrication       *self,
                           LrgLubricationOutput *out);

/**
 * lrg_lubrication_settle:
 * @self: an #LrgLubrication
 * @rpm: turns a minute that the engine has been running with
 *
 * Gives it at once the pressure that it has after a while at @rpm, for an engine that runs
 * when a level begins.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_lubrication_settle (LrgLubrication *self,
                             gdouble         rpm);

/**
 * lrg_lubrication_fill:
 * @self: an #LrgLubrication
 * @litres: of new oil; less than nothing lets it out
 *
 * What is new mixes with what is old. More than a tenth above the upper mark is not taken.
 *
 * Returns: the litres it took
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_lubrication_fill (LrgLubrication *self,
                              gdouble         litres);

/**
 * lrg_lubrication_change:
 * @self: an #LrgLubrication
 *
 * Lets all of it out and fills it with new oil up to the mark, with a new filter.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_lubrication_change (LrgLubrication *self);

/**
 * lrg_lubrication_set_quality:
 * @self: an #LrgLubrication
 * @quality: 1 new to 0 used up
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_lubrication_set_quality (LrgLubrication *self,
                                  gdouble         quality);

/**
 * lrg_lubrication_set_leak:
 * @self: an #LrgLubrication
 * @part: %LRG_LUBRICATION_PART_SUMP or %LRG_LUBRICATION_PART_FILTER
 * @area: m2 of the hole: 1e-6 is a square millimetre; 0 closes it
 *
 * Returns: %FALSE for a part that does not leak
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_lubrication_set_leak (LrgLubrication     *self,
                                   LrgLubricationPart  part,
                                   gdouble             area);

/**
 * lrg_lubrication_get_leaks:
 * @self: an #LrgLubrication
 * @out: (out caller-allocates) (array length=most): where it leaks now
 * @most: how many there is room for; 2 are enough
 *
 * Returns: how many there are
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
guint lrg_lubrication_get_leaks (LrgLubrication *self,
                                 LrgCarLeak     *out,
                                 guint           most);

/**
 * lrg_lubrication_set_condition:
 * @self: an #LrgLubrication
 * @part: a part
 * @condition: 1 as new, 0 broken
 *
 * Below one half a sump and a filter leak; at 0 the hole is 30 mm2.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_lubrication_set_condition (LrgLubrication     *self,
                                    LrgLubricationPart  part,
                                    gdouble             condition);

/**
 * lrg_lubrication_get_condition:
 * @self: an #LrgLubrication
 * @part: a part
 *
 * Returns: 1 as new to 0 broken
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_lubrication_get_condition (LrgLubrication     *self,
                                       LrgLubricationPart  part);

/**
 * lrg_lubrication_repair:
 * @self: an #LrgLubrication
 * @part: a part; %LRG_LUBRICATION_PART_LAST: all of them
 *
 * Puts in a new one. What has run out is not filled in: see lrg_lubrication_fill().
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_lubrication_repair (LrgLubrication     *self,
                             LrgLubricationPart  part);

G_END_DECLS
