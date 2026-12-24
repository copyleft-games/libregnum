/* lrg-liquid-matter.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidMatter: salt, dye, mud and sand in a liquid.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-liquid-matter.h"
#include "lrg-liquid-private.h"

G_DEFINE_BOXED_TYPE (LrgLiquidTotals, lrg_liquid_totals, lrg_liquid_totals_copy, lrg_liquid_totals_free)
G_DEFINE_BOXED_TYPE (LrgLiquidMatter, lrg_liquid_matter, lrg_liquid_matter_copy, lrg_liquid_matter_free)

static const struct
{
	const gchar     *name;
	LrgLiquidMatter  matter;
} presets[] = {
	/* 36 kg of it in a cubic metre make 27 kg more (UNESCO at 20 degrees) */
	{ "salt", { .density = 2165.0f, .diffusivity = 1.5e-9f, .contraction = 0.438f, .packing = 1.0f, .color = { 0.05f, 0.2f, 0.24f } } },
	/* a food dye, some 40 l/(g cm) where it takes most */
	{ "dye", { .density = 1500.0f, .diffusivity = 5e-10f, .packing = 1.0f, .absorption = { 400.0f, 9000.0f, 6000.0f }, .color = { 0.7f, 0.02f, 0.08f } } },
	{ "ink", { .density = 1500.0f, .diffusivity = 5e-10f, .packing = 1.0f, .absorption = { 9000.0f, 5000.0f, 1200.0f }, .color = { 0.02f, 0.05f, 0.35f } } },
	/* silt of 20 um; grains of quartz send light back over some 1.5 / (density
	 * diameter), and iron makes them brown */
	{ "mud", { .density = 2650.0f, .diameter = 20e-6f, .diffusivity = 1e-12f, .packing = 0.55f, .absorption = { 28.0f, 40.0f, 62.0f }, .color = { 0.42f, 0.30f, 0.17f } } },
	{ "sand", { .density = 2650.0f, .diameter = 200e-6f, .packing = 0.6f, .absorption = { 2.8f, 3.4f, 4.6f }, .color = { 0.72f, 0.60f, 0.42f } } },
};

static const gchar * const preset_names[] = { "salt", "dye", "ink", "mud", "sand", NULL };

LrgLiquidMatter *
lrg_liquid_matter_new_preset (const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (presets); i++)
		if (g_strcmp0 (name, presets[i].name) == 0)
			return lrg_liquid_matter_copy (&presets[i].matter);
	return NULL;
}

const gchar * const *
lrg_liquid_matter_list_presets (void)
{
	return preset_names;
}

LrgLiquidMatter *
lrg_liquid_matter_copy (const LrgLiquidMatter *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_liquid_matter_free (LrgLiquidMatter *self)
{
	g_free (self);
}

LrgLiquidMatter *
_lrg_liquid_matter_copy_checked (const LrgLiquidMatter *matter)
{
	LrgLiquidMatter *self = lrg_liquid_matter_copy (matter);
	guint            i;

	if (!(self->density >= 1.0f && self->density <= 3e4f))
		self->density = 1000.0f;
	if (!(self->diameter >= 0.0f && self->diameter <= 0.01f))
		self->diameter = 0.0f;
	if (!(self->diffusivity >= 0.0f && self->diffusivity <= 1.0f))
		self->diffusivity = 0.0f;
	if (!(self->contraction >= 0.0f && self->contraction <= 1.0f))
		self->contraction = 0.0f;
	if (!(self->packing > 0.01f && self->packing <= 1.0f))
		self->packing = 0.6f;
	for (i = 0; i < 3; i++)
	{
		if (!(self->absorption[i] >= 0.0f && self->absorption[i] <= 1e9f))
			self->absorption[i] = 0.0f;
		if (!isfinite (self->color[i]))
			self->color[i] = 0.5f;
	}
	return self;
}

gfloat
lrg_liquid_matter_get_excess (const LrgLiquidMatter *self,
                              const LrgLiquid       *liquid)
{
	g_return_val_if_fail (self != NULL && liquid != NULL, 0.0f);
	/* it takes the place of liquid, but for what the liquid shrinks by */
	return 1.0f - liquid->density * (1.0f - self->contraction) / MAX (self->density, 1.0f);
}

gfloat
lrg_liquid_matter_get_settling_speed (const LrgLiquidMatter *self,
                                      const LrgLiquid       *liquid,
                                      gfloat                 concentration,
                                      gfloat                 gravity)
{
	g_return_val_if_fail (self != NULL && liquid != NULL, 0.0f);
	if (!isfinite (concentration) || !isfinite (gravity) || !(liquid->density > 0.0f))
		return 0.0f;
	return _lrg_liquid_grain_speed (self, liquid->density, liquid->viscosity, concentration, gravity);
}

LrgLiquidTotals *
lrg_liquid_totals_copy (const LrgLiquidTotals *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_liquid_totals_free (LrgLiquidTotals *self)
{
	g_free (self);
}
