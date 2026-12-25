/* lrg-liquid-matter.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidMatter: what a liquid can carry: salt, dye, mud, sand.  What it
 * weighs, how it colours the liquid, how it spreads and how fast it settles.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-liquid.h"

G_BEGIN_DECLS

typedef struct _LrgLiquidMatter LrgLiquidMatter;

/**
 * LrgLiquidMatter:
 * @density: of the matter itself, kg/m3
 * @diameter: of its grains in metres; 0 for what is dissolved
 * @diffusivity: how it spreads in water at rest, m2/s
 * @contraction: what the liquid shrinks by when it dissolves: of @density, how
 *   much its volume does not count; 0 for grains
 * @packing: the most of the volume grains can fill, 0.6 for sand
 * @absorption: (array fixed-size=3): red, green and blue light that a kilogram
 *   in a cubic metre takes, m2/kg
 * @color: (array fixed-size=3): the display colour of a deep pool full of it
 *
 * Something dissolved or suspended in a liquid.  All numbers can be written.
 *
 * Since: 0.36
 */
struct _LrgLiquidMatter
{
	gfloat density;
	gfloat diameter;
	gfloat diffusivity;
	gfloat contraction;
	gfloat packing;
	gfloat absorption[3];
	gfloat color[3];
};

LRG_AVAILABLE_IN_ALL
GType lrg_liquid_matter_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIQUID_MATTER (lrg_liquid_matter_get_type ())

/**
 * lrg_liquid_matter_new_preset:
 * @name: "salt", "dye", "ink", "mud" or "sand"
 *
 * Returns: (transfer full) (nullable): the matter, %NULL for a name that is
 *   none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidMatter * lrg_liquid_matter_new_preset (const gchar *name);

/**
 * lrg_liquid_matter_list_presets:
 *
 * Returns: (transfer none) (array zero-terminated=1): the names
 *   lrg_liquid_matter_new_preset() knows
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_liquid_matter_list_presets (void);

/**
 * lrg_liquid_matter_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_liquid_matter_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidMatter * lrg_liquid_matter_copy (const LrgLiquidMatter *self);

/**
 * lrg_liquid_matter_free:
 * @self: (nullable) (transfer full): an #LrgLiquidMatter
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_matter_free (LrgLiquidMatter *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgLiquidMatter, lrg_liquid_matter_free)

/**
 * lrg_liquid_matter_get_excess:
 * @self: something carried
 * @liquid: what carries it
 *
 * Returns: by how many kg/m3 the liquid gets heavier for each kg/m3 of it:
 *   0.76 for salt in water, 0.62 for sand
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_matter_get_excess (const LrgLiquidMatter *self,
                                     const LrgLiquid       *liquid);

/**
 * lrg_liquid_matter_get_settling_speed:
 * @self: something carried
 * @liquid: what carries it
 * @concentration: how much of it there is, kg/m3
 * @gravity: m/s2
 *
 * How fast it sinks: Stokes' law for fine grains, a constant drag for coarse
 * ones (Ferguson and Church 2004), slower where grains are many (Richardson and
 * Zaki 1954).
 *
 * Returns: m/s, below 0 when it rises, 0 for what is dissolved
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_matter_get_settling_speed (const LrgLiquidMatter *self,
                                             const LrgLiquid       *liquid,
                                             gfloat                 concentration,
                                             gfloat                 gravity);

typedef struct _LrgLiquidTotals LrgLiquidTotals;

/**
 * LrgLiquidTotals:
 * @volume: (array fixed-size=4): of each liquid, m3; on floors the second is
 *   the film
 * @matter: (array fixed-size=3): of each matter, kg
 * @heat: J, counted from liquid at 0 degrees Celsius; below 0 when it is
 *   colder or has set
 * @temperature: the mean, in kelvin
 *
 * The books of an #LrgLiquidParticles or an #LrgLiquidFlow.  What comes and goes changes them, what
 * happens inside does not.
 *
 * Since: 0.36
 */
struct _LrgLiquidTotals
{
	gdouble volume[4];
	gdouble matter[3];
	gdouble heat;
	gdouble temperature;
};

LRG_AVAILABLE_IN_ALL
GType lrg_liquid_totals_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIQUID_TOTALS (lrg_liquid_totals_get_type ())

/**
 * lrg_liquid_totals_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_liquid_totals_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidTotals * lrg_liquid_totals_copy (const LrgLiquidTotals *self);

/**
 * lrg_liquid_totals_free:
 * @self: (nullable) (transfer full): an #LrgLiquidTotals
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_totals_free (LrgLiquidTotals *self);

G_END_DECLS
