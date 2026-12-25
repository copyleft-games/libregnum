/* lrg-sea-column.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSeaColumn: water from the surface down: how pressure, density,
 * temperature and the speed of sound go with depth, by the international
 * equation of state of sea water.  Fresh water is sea water without salt.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * lrg_sea_water_density:
 * @salinity: practical salinity, 0 for fresh water to 42; the oceans have 35
 * @celsius: degrees Celsius, -2 to 40
 * @pressure: pascal above that of the air, 0 to 1e8
 *
 * The equation of state EOS-80 (Fofonoff and Millard, UNESCO technical papers
 * in marine science 44, 1983).  What is beyond its limits is taken at them.
 *
 * Returns: kg/m3
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sea_water_density (gdouble salinity,
                               gdouble celsius,
                               gdouble pressure);

/**
 * lrg_sea_water_sound_speed:
 * @salinity: practical salinity
 * @celsius: degrees Celsius
 * @pressure: pascal above that of the air
 *
 * Chen and Millero (1977), from the same source and with the same limits.
 *
 * Returns: m/s
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sea_water_sound_speed (gdouble salinity,
                                   gdouble celsius,
                                   gdouble pressure);

typedef struct _LrgSeaState LrgSeaState;

/**
 * LrgSeaState:
 * @pressure: absolute, in pascal: with that of the air above
 * @density: kg/m3
 * @temperature: kelvin
 * @salinity: practical salinity
 * @sound_speed: m/s
 *
 * The water at a depth.
 *
 * Since: 0.36
 */
struct _LrgSeaState
{
	gdouble pressure;
	gdouble density;
	gdouble temperature;
	gdouble salinity;
	gdouble sound_speed;
};

LRG_AVAILABLE_IN_ALL
GType lrg_sea_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SEA_STATE (lrg_sea_state_get_type ())

/**
 * lrg_sea_state_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_sea_state_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSeaState * lrg_sea_state_copy (const LrgSeaState *self);

/**
 * lrg_sea_state_free:
 * @self: (nullable) (transfer full): an #LrgSeaState
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_state_free (LrgSeaState *self);

/**
 * LrgSeaColumn:
 *
 * A column of water.  It does not change once it is made.
 *
 * Since: 0.36
 */
typedef struct _LrgSeaColumn LrgSeaColumn;

LRG_AVAILABLE_IN_ALL
GType lrg_sea_column_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SEA_COLUMN (lrg_sea_column_get_type ())

/**
 * lrg_sea_column_new:
 * @salinity: practical salinity, 35 for an ocean, 0 for a lake
 * @surface: degrees Celsius at the surface
 * @deep: degrees Celsius far down
 * @thermocline: metres in which two thirds of the way from @surface to @deep
 *   are gone; 0 for @deep everywhere
 * @air_pressure: pascal on the surface
 * @gravity: m/s2
 *
 * The pressure is the weight of the water above, added up from the surface
 * down.  Below 12 km it goes on as it was there.
 *
 * Returns: (transfer full): a new #LrgSeaColumn
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSeaColumn * lrg_sea_column_new (gdouble salinity,
                                   gdouble surface,
                                   gdouble deep,
                                   gdouble thermocline,
                                   gdouble air_pressure,
                                   gdouble gravity);

/**
 * lrg_sea_column_ref:
 * @self: an #LrgSeaColumn
 *
 * Returns: (transfer full): @self
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSeaColumn * lrg_sea_column_ref (LrgSeaColumn *self);

/**
 * lrg_sea_column_unref:
 * @self: (transfer full): an #LrgSeaColumn
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_column_unref (LrgSeaColumn *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgSeaColumn, lrg_sea_column_unref)

/**
 * lrg_sea_column_sample:
 * @self: an #LrgSeaColumn
 * @depth: metres below the surface; above it the surface answers
 * @out: (out caller-allocates): the water there
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_column_sample (LrgSeaColumn *self,
                            gdouble       depth,
                            LrgSeaState  *out);

/**
 * lrg_sea_column_get_pressure:
 * @self: an #LrgSeaColumn
 * @depth: metres below the surface; above it that of the air
 *
 * Returns: absolute pressure in pascal
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sea_column_get_pressure (LrgSeaColumn *self,
                                     gdouble       depth);

/**
 * lrg_sea_column_get_depth:
 * @self: an #LrgSeaColumn
 * @pressure: absolute, in pascal
 *
 * What a depth gauge says.
 *
 * Returns: metres below the surface, 0 for less than the air's pressure
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sea_column_get_depth (LrgSeaColumn *self,
                                  gdouble       pressure);

G_END_DECLS
