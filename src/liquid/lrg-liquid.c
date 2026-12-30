/* lrg-liquid.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquid: a table of liquids and laws from the literature.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-liquid.h"
#include "lrg-liquid-private.h"

#define ATMOSPHERE  (101325.0)
#define GAS         (8.314462618)
#define AIR_GAMMA   (1.4)
#define AIR_DENSITY (1.204)
#define AIR_SPEED   (343.2)

G_DEFINE_BOXED_TYPE (LrgLiquid, lrg_liquid, lrg_liquid_copy, lrg_liquid_free)
G_DEFINE_BOXED_TYPE (LrgLiquidHearing, lrg_liquid_hearing, lrg_liquid_hearing_copy, lrg_liquid_hearing_free)

/* What has to be typical because it varies in life, or was guessed, is said so in
 * docs/modules/liquid/liquids.org. */
static const struct
{
	const gchar *name;
	LrgLiquid    liquid;
} presets[] = {
	/* What conducts current: drinking water has 0.02 to 0.08 S/m, sea water 4.8 at 20
	 * degrees; those of the other liquids are typical ones to within a few times. */
	/* Viscosity by the values Cheng (2008) gives, density by his, tension by
	 * IAPWS; light by Pope and Fry at 650, 550 and 450 nm. */
	{ "water", {
		.density = 998.2f, .viscosity = 0.001002f, .surface_tension = 0.0728f, .sound_speed = 1482.0f,
		.temperature = 293.15f, .boiling_point = 373.15f, .heat_capacity = 4184.0f, .latent_heat = 2257000.0f,
		.conductivity = 0.598f, .vapour_density = 0.598f, .refraction = 1.333f, .absorption = { 0.34f, 0.0565f, 0.0092f },
		.color = { 0.05f, 0.2f, 0.24f }, .family = LRG_LIQUID_FAMILY_WATER, .viscosity_b = 517.1f, .viscosity_c = 148.0f,
		.expansion = { 0.0002005f, 4.671e-6f, -1.22e-8f }, .tension_slope = -0.0001677f, .dispersion_tension = 0.0218f,
		.freezing_point = 273.15f, .freezing_range = 1.0f, .fusion_heat = 334000.0f, .emissivity = 0.96f,
		.electric_conductivity = 0.05f
	} },
	/* 35 g of salt in a kilogram; UNESCO's equation of state. */
	{ "sea-water", {
		.density = 1024.8f, .viscosity = 0.00108f, .surface_tension = 0.0735f, .sound_speed = 1522.0f,
		.temperature = 293.15f, .boiling_point = 373.7f, .heat_capacity = 3993.0f, .latent_heat = 2257000.0f,
		.conductivity = 0.596f, .vapour_density = 0.598f, .refraction = 1.339f, .absorption = { 0.4f, 0.09f, 0.06f },
		.color = { 0.03f, 0.17f, 0.2f }, .family = LRG_LIQUID_FAMILY_WATER, .viscosity_b = 517.1f, .viscosity_c = 148.0f,
		.expansion = { 0.000257f, 3.9e-6f, 0.0f }, .tension_slope = -0.0001677f, .dispersion_tension = 0.0218f,
		.freezing_point = 271.25f, .freezing_range = 2.0f, .fusion_heat = 300000.0f, .emissivity = 0.96f,
		.electric_conductivity = 4.8f
	} },
	/* Munro (1943) for 16.1 % of water, 13.7 to 71.1 degrees, in FAO bulletin
	 * 124, within 4.2 %; density, heat and conductivity of the same.  Light: where
	 * the grades light amber and amber meet, 1.389 at 560 nm through 3.15 cm (USDA
	 * 1985), nine times more for each 100 nm towards blue. */
	{ "honey", {
		.density = 1427.0f, .viscosity = 21.34f, .surface_tension = 0.06f, .sound_speed = 2030.0f, .temperature = 293.15f,
		.boiling_point = 390.0f, .heat_capacity = 2510.0f, .latent_heat = 2257000.0f, .conductivity = 0.53f,
		.vapour_density = 0.6f, .refraction = 1.49f, .absorption = { 14.0f, 126.0f, 1130.0f },
		.color = { 0.60f, 0.30f, 0.03f }, .family = LRG_LIQUID_FAMILY_WATER, .viscosity_b = 778.5f, .viscosity_c = 220.5f,
		.expansion = { 0.00046f, 0.0f, 0.0f }, .mixing = { 0.73f, 3.23f, 0.0f }, .tension_slope = -0.0001f,
		.dispersion_tension = 0.028f, .emissivity = 0.95f,
		.electric_conductivity = 0.002f
	} },
	/* Cheng (2008) after Segur and Oberstar, within 2.1 %. */
	{ "glycerol", {
		.density = 1261.0f, .viscosity = 1.412f, .surface_tension = 0.0634f, .sound_speed = 1920.0f,
		.temperature = 293.15f, .boiling_point = 563.0f, .heat_capacity = 2430.0f, .latent_heat = 974000.0f,
		.conductivity = 0.285f, .vapour_density = 2.0f, .refraction = 1.473f, .absorption = { 0.3f, 0.2f, 0.2f },
		.color = { 0.6f, 0.65f, 0.65f }, .family = LRG_LIQUID_FAMILY_WATER, .viscosity_b = 1550.7f, .viscosity_c = 163.5f,
		.expansion = { 0.000517f, 0.0f, 0.0f }, .mixing = { 0.671f, 2.073f, 0.0f }, .tension_slope = -5.98e-5f,
		.dispersion_tension = 0.034f, .emissivity = 0.95f,
		.electric_conductivity = 6e-6f
	} },
	/* Olive oil, 25 to 55 degrees, within 0.1 %. */
	{ "oil", {
		.density = 911.0f, .viscosity = 0.0798f, .surface_tension = 0.032f, .sound_speed = 1450.0f, .temperature = 293.15f,
		.boiling_point = 573.0f, .heat_capacity = 1970.0f, .latent_heat = 210000.0f, .conductivity = 0.17f,
		.vapour_density = 5.0f, .refraction = 1.468f, .absorption = { 1.0f, 3.0f, 60.0f },
		.color = { 0.55f, 0.45f, 0.05f }, .family = LRG_LIQUID_FAMILY_OIL, .viscosity_b = 836.0f, .viscosity_c = 161.5f,
		.expansion = { 0.000735f, 0.0f, 0.0f }, .tension_slope = -7.0e-5f, .dispersion_tension = 0.0276f,
		.emissivity = 0.95f,
		.electric_conductivity = 1e-11f
	} },
	/* Heptane's fall with heat (CRC). */
	{ "petrol", {
		.density = 745.0f, .viscosity = 0.0006f, .surface_tension = 0.0216f, .sound_speed = 1250.0f,
		.temperature = 293.15f, .boiling_point = 368.0f, .heat_capacity = 2220.0f, .latent_heat = 349000.0f,
		.conductivity = 0.15f, .vapour_density = 3.5f, .refraction = 1.43f, .absorption = { 0.3f, 0.4f, 1.2f },
		.color = { 0.7f, 0.66f, 0.45f }, .family = LRG_LIQUID_FAMILY_OIL, .viscosity_b = 972.0f, .viscosity_c = 0.0f,
		.expansion = { 0.00095f, 0.0f, 0.0f }, .tension_slope = -0.0001f, .dispersion_tension = 0.0216f,
		.emissivity = 0.95f,
		.electric_conductivity = 5e-11f
	} },
	/* CRC, 0 to 75 degrees, within 0.3 %; with water thickest at 45 %. */
	{ "ethanol", {
		.density = 789.3f, .viscosity = 0.001178f, .surface_tension = 0.0223f, .sound_speed = 1144.0f,
		.temperature = 293.15f, .boiling_point = 351.4f, .heat_capacity = 2440.0f, .latent_heat = 846000.0f,
		.conductivity = 0.17f, .vapour_density = 1.6f, .refraction = 1.361f, .absorption = { 0.3f, 0.1f, 0.05f },
		.color = { 0.55f, 0.62f, 0.65f }, .family = LRG_LIQUID_FAMILY_WATER, .viscosity_b = 1676.6f, .viscosity_c = 0.0f,
		.expansion = { 0.00109f, 0.0f, 0.0f }, .mixing = { 0.0f, 0.0f, 3.97f }, .tension_slope = -8.32e-5f,
		.dispersion_tension = 0.0175f, .freezing_point = 159.0f, .freezing_range = 2.0f, .fusion_heat = 108000.0f,
		.emissivity = 0.95f,
		.electric_conductivity = 1.4e-7f
	} },
	/* Typical for whole milk. */
	{ "milk", {
		.density = 1030.0f, .viscosity = 0.002f, .surface_tension = 0.047f, .sound_speed = 1530.0f, .temperature = 293.15f,
		.boiling_point = 373.4f, .heat_capacity = 3930.0f, .latent_heat = 2257000.0f, .conductivity = 0.56f,
		.vapour_density = 0.598f, .refraction = 1.345f, .absorption = { 400.0f, 420.0f, 460.0f },
		.color = { 0.96f, 0.95f, 0.9f }, .family = LRG_LIQUID_FAMILY_WATER, .viscosity_b = 517.1f, .viscosity_c = 148.0f,
		.expansion = { 0.00025f, 3.6e-6f, 0.0f }, .tension_slope = -0.00015f, .dispersion_tension = 0.025f,
		.freezing_point = 272.6f, .freezing_range = 2.0f, .fusion_heat = 290000.0f, .emissivity = 0.96f,
		.electric_conductivity = 0.45f
	} },
	/* 4 mPa s at 37 degrees, with water's fall with heat; tension by Hrncir and
	 * Rosina (1997); Casson yield by Merrill.  Its cells scatter light: dark, and
	 * opaque within a millimetre or two. */
	{ "blood", {
		.density = 1060.0f, .viscosity = 0.0058f, .surface_tension = 0.0568f, .sound_speed = 1570.0f,
		.temperature = 293.15f, .boiling_point = 373.4f, .heat_capacity = 3617.0f, .latent_heat = 2257000.0f,
		.conductivity = 0.52f, .vapour_density = 0.598f, .refraction = 1.36f, .absorption = { 900.0f, 9000.0f, 9000.0f },
		.color = { 0.24f, 0.006f, 0.008f }, .family = LRG_LIQUID_FAMILY_WATER, .viscosity_b = 517.1f, .viscosity_c = 148.0f,
		.expansion = { 0.0003f, 3.6e-6f, 0.0f }, .tension_slope = -0.000473f, .dispersion_tension = 0.025f,
		.yield_stress = 0.004f, .freezing_point = 272.6f, .freezing_range = 2.0f, .fusion_heat = 260000.0f,
		.emissivity = 0.96f,
		.electric_conductivity = 0.66f
	} },
	/* CRC, 0 to 100 degrees, within 0.2 %. */
	{ "mercury", {
		.density = 13546.0f, .viscosity = 0.001552f, .surface_tension = 0.4865f, .sound_speed = 1451.0f,
		.temperature = 293.15f, .boiling_point = 629.9f, .heat_capacity = 140.0f, .latent_heat = 295000.0f,
		.conductivity = 8.3f, .vapour_density = 3.9f, .refraction = 1.6f,
		.absorption = { 1000000.0f, 1000000.0f, 1000000.0f }, .color = { 0.75f, 0.76f, 0.77f },
		.family = LRG_LIQUID_FAMILY_METAL, .viscosity_b = 188.3f, .viscosity_c = 69.5f,
		.expansion = { 0.000181f, 0.0f, 0.0f }, .tension_slope = -0.000205f, .dispersion_tension = 0.2f,
		.freezing_point = 234.3f, .freezing_range = 1.0f, .fusion_heat = 11400.0f, .emissivity = 0.1f,
		.electric_conductivity = 1.04e6f
	} },
	/* Basalt of Kilauea (BHVO-2) without crystals by Giordano, Russell and
	 * Dingwell (2008); its crust sets at 1070 degrees (Hon and others 1994). */
	{ "lava", {
		.density = 2650.0f, .viscosity = 247.0f, .surface_tension = 0.35f, .sound_speed = 2600.0f, .temperature = 1423.15f,
		.boiling_point = 2500.0f, .heat_capacity = 1200.0f, .latent_heat = 5000000.0f, .conductivity = 1.5f,
		.vapour_density = 0.3f, .refraction = 1.6f, .absorption = { 1000.0f, 10000.0f, 100000.0f },
		.color = { 0.05f, 0.04f, 0.04f }, .family = LRG_LIQUID_FAMILY_ROCK, .viscosity_b = 12852.5f, .viscosity_c = 619.0f,
		.expansion = { 0.0001f, 0.0f, 0.0f }, .dispersion_tension = 0.35f, .freezing_point = 1343.0f,
		.freezing_range = 60.0f, .fusion_heat = 400000.0f, .emissivity = 0.95f,
		.electric_conductivity = 1.0f
	} },
	/* Bitumen 70/100: 1300 Pa s where it softens, at 47 degrees (Heukelom), 160
	 * at 60, 0.33 at 135. */
	{ "tar", {
		.density = 1000.0f, .viscosity = 160.0f, .surface_tension = 0.03f, .sound_speed = 1500.0f, .temperature = 333.15f,
		.boiling_point = 800.0f, .heat_capacity = 2000.0f, .latent_heat = 200000.0f, .conductivity = 0.16f,
		.vapour_density = 6.0f, .refraction = 1.58f, .absorption = { 20000.0f, 40000.0f, 80000.0f },
		.color = { 0.015f, 0.012f, 0.01f }, .family = LRG_LIQUID_FAMILY_OIL, .viscosity_b = 1561.8f, .viscosity_c = 228.0f,
		.expansion = { 0.00061f, 0.0f, 0.0f }, .tension_slope = -6.0e-5f, .dispersion_tension = 0.028f,
		.emissivity = 0.95f,
		.electric_conductivity = 1e-12f
	} },
	/* For coating, melted: Casson yields 0 to 20 Pa, 0.5 to 2.5 Pa s; 36 kJ/mol
	 * with heat; cocoa butter melts at 34 degrees, a third of it. */
	{ "chocolate", {
		.density = 1250.0f, .viscosity = 2.0f, .surface_tension = 0.034f, .sound_speed = 1400.0f, .temperature = 313.15f,
		.boiling_point = 500.0f, .heat_capacity = 1600.0f, .latent_heat = 2257000.0f, .conductivity = 0.17f,
		.vapour_density = 0.6f, .refraction = 1.5f, .absorption = { 900.0f, 1900.0f, 3400.0f },
		.color = { 0.2f, 0.085f, 0.035f }, .family = LRG_LIQUID_FAMILY_OIL, .viscosity_b = 4330.0f, .viscosity_c = 0.0f,
		.expansion = { 0.0005f, 0.0f, 0.0f }, .tension_slope = -7.0e-5f, .dispersion_tension = 0.028f,
		.yield_stress = 10.0f, .freezing_point = 307.0f, .freezing_range = 10.0f, .fusion_heat = 50000.0f,
		.emissivity = 0.95f,
		.electric_conductivity = 1e-9f
	} },
	/* A medium one; how it grows with heat is that of 10 mPa s at 20 degrees and 5 at 40. */
	{ "crude-oil", {
		.density = 860.0f, .viscosity = 0.01f, .surface_tension = 0.028f, .sound_speed = 1370.0f, .temperature = 293.15f,
		.boiling_point = 500.0f, .heat_capacity = 1900.0f, .latent_heat = 250000.0f, .conductivity = 0.13f,
		.vapour_density = 4.0f, .refraction = 1.48f, .absorption = { 300.0f, 600.0f, 1500.0f },
		.color = { 0.03f, 0.02f, 0.01f }, .family = LRG_LIQUID_FAMILY_OIL, .viscosity_b = 691.9f, .viscosity_c = 161.5f,
		.expansion = { 0.00083f, 0.0f, 0.0f }, .tension_slope = -7.0e-5f, .dispersion_tension = 0.028f,
		.emissivity = 0.95f,
		.electric_conductivity = 1e-8f
	} },
	/* DOT 4 fresh from the can, glycol ethers and their borates.  FMVSS 116: boils at 230
	 * degrees at least, 1.5 mm2/s at least at 100 and 1800 at most at -40.  Through 7.5 at 40,
	 * 2.2 at 100 and 1300 at -40, as fluids that pass have; its tension is a guess. */
	{ "brake-fluid", {
		.density = 1050.0f, .viscosity = 0.0155f, .surface_tension = 0.033f, .sound_speed = 1500.0f, .temperature = 293.15f,
		.boiling_point = 503.0f, .heat_capacity = 2100.0f, .latent_heat = 400000.0f, .conductivity = 0.18f,
		.vapour_density = 4.0f, .refraction = 1.44f, .absorption = { 1.0f, 2.0f, 12.0f },
		.color = { 0.62f, 0.52f, 0.24f }, .family = LRG_LIQUID_FAMILY_WATER, .viscosity_b = 652.2f, .viscosity_c = 165.5f,
		.expansion = { 0.0008f, 0.0f, 0.0f }, .tension_slope = -9.0e-5f, .dispersion_tension = 0.027f,
		.emissivity = 0.95f,
		.electric_conductivity = 1e-4f
	} },
	/* Half ethylene glycol and half water by volume, with a green dye: density, viscosity (within
	 * 6 % from -30 to 90 degrees), heat, freezing and boiling point by the tables of the ASHRAE
	 * handbook of fundamentals; tension and conductivity are guesses near what makers say. */
	{ "coolant", {
		.density = 1077.0f, .viscosity = 0.00394f, .surface_tension = 0.056f, .sound_speed = 1660.0f, .temperature = 293.15f,
		.boiling_point = 380.4f, .heat_capacity = 3280.0f, .latent_heat = 2100000.0f, .conductivity = 0.38f,
		.vapour_density = 0.6f, .refraction = 1.385f, .absorption = { 60.0f, 4.0f, 25.0f },
		.color = { 0.12f, 0.62f, 0.22f }, .family = LRG_LIQUID_FAMILY_WATER, .viscosity_b = 797.4f, .viscosity_c = 135.6f,
		.expansion = { 0.0005f, 0.0f, 0.0f }, .tension_slope = -0.0001f, .dispersion_tension = 0.027f,
		.freezing_point = 236.3f, .freezing_range = 10.0f, .fusion_heat = 170000.0f, .emissivity = 0.96f,
		.electric_conductivity = 0.3f
	} },
	/* SAE 5W-30: 61.7 mm2/s at 40 degrees and 11 at 100, as makers print, and 5 Pa s in a
	 * cold start at -30 (SAE J300 allows 6.6).  Some way used, so brown. */
	{ "engine-oil", {
		.density = 852.0f, .viscosity = 0.126f, .surface_tension = 0.031f, .sound_speed = 1450.0f, .temperature = 293.15f,
		.boiling_point = 620.0f, .heat_capacity = 1900.0f, .latent_heat = 210000.0f, .conductivity = 0.14f,
		.vapour_density = 8.0f, .refraction = 1.47f, .absorption = { 100.0f, 350.0f, 1500.0f },
		.color = { 0.16f, 0.08f, 0.015f }, .family = LRG_LIQUID_FAMILY_OIL, .viscosity_b = 1240.1f, .viscosity_c = 136.0f,
		.expansion = { 0.00075f, 0.0f, 0.0f }, .tension_slope = -7.0e-5f, .dispersion_tension = 0.031f,
		.emissivity = 0.95f,
		.electric_conductivity = 1e-10f
	} },
	/* EN 590: 820 to 845 kg/m3 at 15 degrees, 2 to 4.5 mm2/s at 40, half of it is boiled away
	 * near 270; this one has 2.7 mm2/s at 40 and 0.85 mPa s at 100. */
	{ "diesel", {
		.density = 832.0f, .viscosity = 0.0035f, .surface_tension = 0.028f, .sound_speed = 1370.0f, .temperature = 293.15f,
		.boiling_point = 543.0f, .heat_capacity = 2050.0f, .latent_heat = 250000.0f, .conductivity = 0.13f,
		.vapour_density = 5.0f, .refraction = 1.46f, .absorption = { 0.8f, 1.2f, 9.0f },
		.color = { 0.66f, 0.58f, 0.24f }, .family = LRG_LIQUID_FAMILY_OIL, .viscosity_b = 830.8f, .viscosity_c = 112.8f,
		.expansion = { 0.00083f, 0.0f, 0.0f }, .tension_slope = -7.0e-5f, .dispersion_tension = 0.028f,
		.emissivity = 0.95f,
		.electric_conductivity = 1e-10f
	} },
};

static const gchar * const preset_names[] = {
	"water", "sea-water", "honey", "glycerol", "oil", "petrol", "ethanol", "milk", "blood", "mercury", "lava", "tar", "chocolate", "crude-oil",
	"brake-fluid", "coolant", "engine-oil", "diesel",
	NULL
};

LrgLiquid *
lrg_liquid_new_preset (const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (presets); i++)
	{
		if (g_strcmp0 (name != NULL ? name : "water", presets[i].name) == 0)
			return lrg_liquid_copy (&presets[i].liquid);
	}
	return NULL;
}

const gchar * const *
lrg_liquid_list_presets (void)
{
	return preset_names;
}

LrgLiquid *
lrg_liquid_copy (const LrgLiquid *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_liquid_free (LrgLiquid *self)
{
	g_free (self);
}

/* The laws of heat: a number none can be there means there is no such law. */
static void
check_laws (LrgLiquid *self)
{
	const gfloat hottest = 1e5f;
	guint        i;

	if ((guint) self->family > LRG_LIQUID_FAMILY_ROCK)
		self->family = LRG_LIQUID_FAMILY_WATER;
	if (!(fabsf (self->viscosity_b) <= 1e6f) || !(self->viscosity_c >= 0.0f && self->viscosity_c < self->temperature - 1.0f))
		self->viscosity_b = self->viscosity_c = 0.0f;
	for (i = 0; i < 3; i++)
	{
		if (!(fabsf (self->expansion[i]) <= 0.01f))
			self->expansion[i] = 0.0f;
		if (!(fabsf (self->mixing[i]) <= 100.0f))
			self->mixing[i] = 0.0f;
	}
	if (!(self->mixing[0] >= 0.0f && self->mixing[1] >= 0.0f))
		self->mixing[0] = self->mixing[1] = 0.0f;
	if (!(fabsf (self->tension_slope) <= 0.01f))
		self->tension_slope = 0.0f;
	/* nothing said: that of a hydrocarbon, or all there is */
	if (!(self->dispersion_tension > 0.0f && self->dispersion_tension <= self->surface_tension))
		self->dispersion_tension = MIN (self->surface_tension, 0.0218f);
	if (!(self->yield_stress >= 0.0f && self->yield_stress <= 1e9f))
		self->yield_stress = 0.0f;
	if (!(self->freezing_point >= 0.0f && self->freezing_point <= hottest))
		self->freezing_point = 0.0f;
	if (!(self->freezing_range >= 0.1f && self->freezing_range <= 0.9f * self->freezing_point))
		self->freezing_range = 0.1f;
	if (!(self->fusion_heat >= 0.0f && self->fusion_heat <= 1e9f))
		self->fusion_heat = 0.0f;
	if (!(self->emissivity >= 0.0f && self->emissivity <= 1.0f))
		self->emissivity = 0.0f;
	if (!(self->conductivity >= 0.0f && self->conductivity <= 1e4f))
		self->conductivity = 0.0f;
	if (!(self->electric_conductivity >= 0.0f && self->electric_conductivity <= 1e8f))
		self->electric_conductivity = 0.0f;
}

LrgLiquid *
_lrg_liquid_copy_checked (const LrgLiquid *liquid)
{
	/* from liquid helium to molten platinum, and pitch */
	static const struct
	{
		const gchar *name;
		gsize        offset;
		gfloat       least;
		gfloat       most;
	} limits[] = {
		{ "density", G_STRUCT_OFFSET (LrgLiquid, density), 10.0f, 5e4f },
		{ "viscosity", G_STRUCT_OFFSET (LrgLiquid, viscosity), 0.0f, 1e10f },
		{ "surface_tension", G_STRUCT_OFFSET (LrgLiquid, surface_tension), 0.0f, 10.0f },
		{ "sound_speed", G_STRUCT_OFFSET (LrgLiquid, sound_speed), 50.0f, 2e4f },
		{ "temperature", G_STRUCT_OFFSET (LrgLiquid, temperature), 0.1f, 1e5f },
		{ "boiling_point", G_STRUCT_OFFSET (LrgLiquid, boiling_point), 1.0f, 1e5f },
		{ "heat_capacity", G_STRUCT_OFFSET (LrgLiquid, heat_capacity), 1.0f, 1e6f },
		{ "latent_heat", G_STRUCT_OFFSET (LrgLiquid, latent_heat), 1.0f, 1e9f },
		{ "vapour_density", G_STRUCT_OFFSET (LrgLiquid, vapour_density), 1e-4f, 1e3f },
		{ "refraction", G_STRUCT_OFFSET (LrgLiquid, refraction), 1.0f, 10.0f },
	};
	LrgLiquid *self = lrg_liquid_copy (liquid != NULL ? liquid : &presets[0].liquid);
	guint      i;

	for (i = 0; i < G_N_ELEMENTS (limits); i++)
	{
		gfloat *value = (gfloat *) G_STRUCT_MEMBER_P (self, limits[i].offset);

		if (*value >= limits[i].least && *value <= limits[i].most)
			continue;
		g_warning ("LrgLiquid: a %s of %g is none; water's is taken", limits[i].name, *value);
		*value = G_STRUCT_MEMBER (gfloat, &presets[0].liquid, limits[i].offset);
	}
	for (i = 0; i < 3; i++)
	{
		if (!(self->absorption[i] >= 0.0f && self->absorption[i] <= 1e9f))
			self->absorption[i] = presets[0].liquid.absorption[i];
		if (!isfinite (self->color[i]))
			self->color[i] = presets[0].liquid.color[i];
	}
	check_laws (self);
	return self;
}

/* ==========================================================================
 * Heat and blends
 * ========================================================================== */

GType
lrg_liquid_family_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_LIQUID_FAMILY_WATER, "LRG_LIQUID_FAMILY_WATER", "water" },
			{ LRG_LIQUID_FAMILY_OIL, "LRG_LIQUID_FAMILY_OIL", "oil" },
			{ LRG_LIQUID_FAMILY_METAL, "LRG_LIQUID_FAMILY_METAL", "metal" },
			{ LRG_LIQUID_FAMILY_ROCK, "LRG_LIQUID_FAMILY_ROCK", "rock" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgLiquidFamily", values));
	}
	return type;
}

gdouble
_lrg_liquid_log_viscosity (const LrgLiquid *self,
                           gdouble          temperature)
{
	gdouble mu = log (MAX (self->viscosity, 1e-7f));
	gdouble solid;

	if (self->viscosity_b != 0.0f)
	{
		/* towards c the law goes to infinity: glass is as hard as it gets */
		const gdouble t = MAX (temperature, self->viscosity_c + 1.0);

		mu += self->viscosity_b * (1.0 / (t - self->viscosity_c) - 1.0 / (self->temperature - self->viscosity_c));
	}
	solid = lrg_liquid_get_solid_share (self, (gfloat) temperature);
	if (solid > 0.0)
	{
		/* crystals thicken it until they lock at 0.6 of it (Roscoe 1952) */
		const gdouble room = 1.0 - solid / 0.6;

		mu = room > 1e-3 ? mu - 2.5 * log (room) : LIQUID_LOG_HARD;
	}
	return CLAMP (mu, log (1e-7), LIQUID_LOG_HARD);
}

gfloat
lrg_liquid_get_solid_share (const LrgLiquid *self,
                            gfloat           temperature)
{
	g_return_val_if_fail (self != NULL, 0.0f);
	if (!(self->freezing_point > 0.0f) || !(temperature < self->freezing_point))
		return 0.0f;
	return CLAMP ((self->freezing_point - temperature) / MAX (self->freezing_range, 0.1f), 0.0f, 1.0f);
}

gdouble
_lrg_liquid_density_at (const LrgLiquid *self,
                        gdouble          temperature)
{
	const gdouble x = CLAMP (temperature - self->temperature, -500.0, 500.0);

	return self->density * CLAMP (1.0 - x * (self->expansion[0] + x * (self->expansion[1] + x * self->expansion[2])), 0.5, 1.5);
}

LrgLiquid *
lrg_liquid_at_temperature (const LrgLiquid *self,
                           gfloat           temperature)
{
	LrgLiquid *out;
	gfloat     tension;

	g_return_val_if_fail (self != NULL, NULL);
	out = lrg_liquid_copy (self);
	if (!isfinite (temperature))
		return out;
	temperature = CLAMP (temperature, 0.1f, 1e5f);
	if (temperature == self->temperature)
		return out;
	tension = MAX (self->surface_tension + self->tension_slope * (temperature - self->temperature), 0.0f);
	out->density = (gfloat) _lrg_liquid_density_at (self, temperature);
	out->viscosity = (gfloat) exp (_lrg_liquid_log_viscosity (self, temperature));
	/* both parts of the tension fall together */
	if (self->surface_tension > 0.0f)
		out->dispersion_tension = self->dispersion_tension * tension / self->surface_tension;
	out->surface_tension = tension;
	out->temperature = temperature;
	return out;
}

gboolean
lrg_liquid_mixes_with (const LrgLiquid *self,
                       const LrgLiquid *other)
{
	g_return_val_if_fail (self != NULL && other != NULL, FALSE);
	return self->family == other->family;
}

gfloat
lrg_liquid_get_interfacial_tension (const LrgLiquid *self,
                                    const LrgLiquid *other)
{
	gdouble a;
	gdouble b;
	gdouble polar;

	g_return_val_if_fail (self != NULL && other != NULL, 0.0f);
	if (self->family == other->family)
		return 0.0f;
	a = MAX (self->surface_tension, 0.0f);
	b = MAX (other->surface_tension, 0.0f);
	polar = MAX (a - self->dispersion_tension, 0.0) * MAX (b - other->dispersion_tension, 0.0);
	/* a metal's own forces do not reach over */
	if (self->family == LRG_LIQUID_FAMILY_METAL || other->family == LRG_LIQUID_FAMILY_METAL)
		polar = 0.0;
	return (gfloat) MAX (a + b - 2.0 * sqrt (MAX ((gdouble) self->dispersion_tension * other->dispersion_tension, 0.0)) - 2.0 * sqrt (polar),
	                     0.0);
}

gboolean
_lrg_liquid_get_pair (const LrgLiquid *self,
                      const LrgLiquid *other,
                      gfloat          *out)
{
	const gboolean mine = self->mixing[0] != 0.0f || self->mixing[1] != 0.0f || self->mixing[2] != 0.0f;
	const gboolean others = other->mixing[0] != 0.0f || other->mixing[1] != 0.0f || other->mixing[2] != 0.0f;

	/* two of that kind: nothing is known, the logarithms add up */
	if (mine == others)
	{
		out[0] = out[1] = out[2] = 0.0f;
		return FALSE;
	}
	memcpy (out, mine ? self->mixing : other->mixing, 3 * sizeof (gfloat));
	return mine;
}

gdouble
_lrg_liquid_blend_extra (const gfloat *pair,
                         gdouble       share,
                         gdouble       log_ratio)
{
	const gdouble rest = 1.0 - share;
	const gdouble below = pair[0] * share + pair[1] * rest;
	gdouble       extra = pair[2] * share * rest;

	if (below > 1e-6)
		extra -= log_ratio * pair[0] * pair[1] * share * rest / below;
	return extra;
}

LrgLiquid *
lrg_liquid_blend (const LrgLiquid *self,
                  const LrgLiquid *other,
                  gfloat           share)
{
	g_autoptr(LrgLiquid) b = NULL;
	LrgLiquid           *out;
	gdouble              w;
	gdouble              la;
	gdouble              lb;
	gfloat               pair[3];
	gfloat               s;
	guint                i;

	g_return_val_if_fail (self != NULL && other != NULL, NULL);
	s = share > 0.0f ? MIN (share, 1.0f) : 0.0f;
	out = lrg_liquid_copy (self);
	if (s <= 0.0f)
		return out;
	b = lrg_liquid_at_temperature (other, self->temperature);
	if (s >= 1.0f)
	{
		*out = *b;
		return out;
	}
	out->density = self->density + s * (b->density - self->density);
	w = s * b->density / out->density;      /* by mass, as handbooks have it */
	la = log (MAX (self->viscosity, 1e-7f));
	lb = log (MAX (b->viscosity, 1e-7f));
	if (_lrg_liquid_get_pair (self, b, pair))
		la += _lrg_liquid_blend_extra (pair, 1.0 - w, la - lb);
	else
		la += _lrg_liquid_blend_extra (pair, w, lb - la);
	out->viscosity = (gfloat) exp (log (MAX (self->viscosity, 1e-7f)) * -w + la + w * lb);
#define BLEND(field, by) out->field = (gfloat) (self->field + (by) * (b->field - self->field))
	BLEND (surface_tension, w);
	BLEND (dispersion_tension, w);
	BLEND (tension_slope, w);
	BLEND (sound_speed, w);
	BLEND (boiling_point, w);
	BLEND (heat_capacity, w);
	BLEND (latent_heat, w);
	BLEND (conductivity, w);
	BLEND (vapour_density, w);
	BLEND (refraction, s);
	BLEND (viscosity_b, w);
	BLEND (viscosity_c, w);
	BLEND (yield_stress, w * w);
	BLEND (fusion_heat, w);
	BLEND (emissivity, s);
	BLEND (electric_conductivity, s);
	for (i = 0; i < 3; i++)
	{
		BLEND (absorption[i], s);
		BLEND (color[i], s);
		BLEND (expansion[i], s);
	}
	/* sugar, salt and alcohol keep water from freezing: it sets no more once a
	 * third of it does not */
	if (self->freezing_point > 0.0f && b->freezing_point > 0.0f)
	{
		BLEND (freezing_point, w);
		BLEND (freezing_range, w);
	}
	else if ((self->freezing_point > 0.0f ? w : 1.0 - w) > 1.0 / 3.0)
		out->freezing_point = 0.0f;
	else if (b->freezing_point > 0.0f)
	{
		out->freezing_point = b->freezing_point;
		out->freezing_range = b->freezing_range;
	}
#undef BLEND
	return out;
}

void
lrg_liquid_get_glow (gfloat  temperature,
                     gfloat *out_color)
{
	/* red, green and blue at 610, 550 and 465 nm; hc / k in m K */
	static const gdouble waves[3] = { 610e-9, 550e-9, 465e-9 };
	const gdouble        reach = 1.4388e-2;
	const gdouble        white = 1.0 / (exp (reach / (waves[0] * 1500.0)) - 1.0);
	guint                i;

	g_return_if_fail (out_color != NULL);
	for (i = 0; i < 3; i++)
	{
		const gdouble x = temperature >= 800.0f ? reach / (waves[i] * MIN ((gdouble) temperature, 1e5)) : 0.0;

		out_color[i] = x > 0.0 ? (gfloat) (pow (waves[0] / waves[i], 5.0) / (exp (x) - 1.0) / white) : 0.0f;
	}
}

LrgLiquidHearing *
lrg_liquid_hearing_copy (const LrgLiquidHearing *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_liquid_hearing_free (LrgLiquidHearing *self)
{
	g_free (self);
}

gfloat
lrg_liquid_sphere_drag (gfloat reynolds)
{
	gdouble re = CLAMP ((gdouble) reynolds, 1e-9, 1e6);
	gdouble a = re / 5.0;
	gdouble b = re / 263000.0;
	gdouble cd = 24.0 / re + 2.6 * a / (1.0 + pow (a, 1.52)) + pow (re, 0.8) / 461000.0;

	/* 0.411 b^-7.94 / (1 + b^-8), written so that small numbers do not overflow */
	cd += 0.411 * pow (b, 0.06) / (1.0 + pow (b, 8.0));
	return (gfloat) cd;
}

gfloat
lrg_liquid_settling_speed (const LrgLiquid *self,
                           gfloat           diameter,
                           gfloat           density,
                           gfloat           gravity)
{
	gdouble weight;
	gdouble lo = 0.0;
	gdouble hi = 100.0;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0f);
	if (!(diameter > 0.0f))
		return 0.0f;
	/* weight by shadow area: rho cd u2 / 2 = 2/3 d g (rho_s - rho) */
	weight = 4.0 / 3.0 * diameter * gravity * fabs ((gdouble) density - self->density) / self->density;
	for (i = 0; i < 60; i++)
	{
		gdouble u = 0.5 * (lo + hi);

		if (u * u * lrg_liquid_sphere_drag ((gfloat) (self->density * u * diameter / self->viscosity)) > weight)
			hi = u;
		else
			lo = u;
	}
	return (gfloat) (density >= self->density ? lo : -lo);
}

gfloat
lrg_liquid_bubble_rise_speed (const LrgLiquid *self,
                              gfloat           diameter,
                              gfloat           gravity)
{
	gdouble rigid;
	gdouble wave;

	g_return_val_if_fail (self != NULL, 0.0f);
	if (!(diameter > 0.0f))
		return 0.0f;
	rigid = -lrg_liquid_settling_speed (self, diameter, (gfloat) AIR_DENSITY, gravity);
	wave = sqrt (2.14 * self->surface_tension / (self->density * diameter) + 0.505 * gravity * diameter);
	return (gfloat) MIN (rigid, wave);
}

gfloat
lrg_liquid_bubble_frequency (const LrgLiquid *self,
                             gfloat           radius,
                             gfloat           depth)
{
	gdouble p;

	g_return_val_if_fail (self != NULL && radius > 0.0f, 0.0f);
	p = ATMOSPHERE + self->density * 9.80665 * MAX (depth, 0.0f);
	return (gfloat) (sqrt (3.0 * AIR_GAMMA * p / self->density) / (2.0 * G_PI * radius));
}

gfloat
lrg_liquid_bubble_damping (const LrgLiquid *self,
                           gfloat           radius)
{
	gdouble f;
	gdouble w;
	gdouble delta;

	g_return_val_if_fail (self != NULL && radius > 0.0f, 0.0f);
	f = lrg_liquid_bubble_frequency (self, radius, 0.0f);
	w = 2.0 * G_PI * f;
	/* the damping constant (1 / Q): sent out as sound, heat, friction */
	delta = w * radius / self->sound_speed + 0.014 * sqrt (f / 1000.0) +
	        4.0 * self->viscosity / (self->density * w * radius * radius);
	return (gfloat) (0.5 * w * delta);
}

gdouble
_lrg_liquid_boil (const LrgLiquid *self,
                  gdouble          mass,
                  gdouble         *temperature,
                  gdouble          power,
                  gdouble          pressure,
                  gdouble          dt)
{
	gdouble boil;
	gdouble heat;
	gdouble need;
	gdouble molar;

	if (!(mass > 0.0) || !(dt > 0.0) || !(pressure > 0.0) || !isfinite (mass) || !isfinite (dt) || !isfinite (pressure) ||
	    !isfinite (power) || !isfinite (*temperature))
		return 0.0;
	/* the molar mass that makes the vapour as dense as it is */
	molar = self->vapour_density * GAS * self->boiling_point / ATMOSPHERE;
	/* near its critical point, some 1.7 times as hot (Guldberg), there is no
	 * boiling any more, and the law would go through infinity */
	boil = 1.0 / self->boiling_point - GAS / (molar * self->latent_heat) * log (pressure / ATMOSPHERE);
	boil = boil > 1.0 / (1.7 * self->boiling_point) ? 1.0 / boil : 1.7 * self->boiling_point;
	heat = power * dt;
	need = mass * self->heat_capacity * (boil - *temperature);
	if (heat <= need)
	{
		*temperature += heat / (mass * self->heat_capacity);
		return 0.0;
	}
	*temperature = boil;
	return MIN ((heat - need) / self->latent_heat, mass);
}

gfloat
lrg_liquid_boil_rate (const LrgLiquid *self,
                      gfloat           mass,
                      gfloat          *temperature,
                      gfloat           power,
                      gfloat           pressure,
                      gfloat           dt)
{
	gdouble t;
	gdouble made;

	g_return_val_if_fail (self != NULL && temperature != NULL, 0.0f);
	t = *temperature;
	made = _lrg_liquid_boil (self, mass, &t, power, pressure, dt);
	*temperature = (gfloat) t;
	return (gfloat) made;
}

gfloat
lrg_liquid_critical_heat_flux (const LrgLiquid *self,
                               gfloat           gravity)
{
	g_return_val_if_fail (self != NULL, 0.0f);
	/* at the boiling point tension is lower than at 20 degrees: Eotvos' rule
	 * from there to a critical point 1.7 times as hot */
	return (gfloat) (0.131 * self->latent_heat * sqrt (self->vapour_density) *
	                 pow (self->surface_tension * 0.81 * gravity * (self->density * 0.96 - self->vapour_density), 0.25));
}

void
lrg_liquid_get_hearing (const LrgLiquid  *self,
                        gboolean          source_below,
                        gboolean          listener_below,
                        LrgLiquidHearing *out)
{
	/* Under water the ear hears through bone and a flooded canal: at best some
	 * 67 to 70 dB re 1 uPa between 400 Hz and 1 kHz (Parvin and Nedwell 1995).
	 * Against ISO 226 in air that is 40 dB; the outer octaves are estimates
	 * from the shape of such curves. */
	static const gfloat loss_db[8] = { 35.0f, 38.0f, 38.0f, 38.0f, 41.0f, 47.0f, 55.0f, 50.0f };
	const gdouble       z_air = AIR_DENSITY * AIR_SPEED;
	gdouble             z;
	guint               i;

	g_return_if_fail (self != NULL && out != NULL);
	z = (gdouble) self->density * self->sound_speed;
	out->sound_speed = listener_below ? self->sound_speed : (gfloat) AIR_SPEED;
	out->impedance = (gfloat) z;
	out->critical_angle = (gfloat) (asin (MIN (1.0, AIR_SPEED / self->sound_speed)) * 180.0 / G_PI);
	if (source_below == listener_below)
		out->surface_gain = 1.0f;
	else
		out->surface_gain = (gfloat) (2.0 * (listener_below ? z : z_air) / (z + z_air));
	for (i = 0; i < 8; i++)
		out->ear_gain[i] = listener_below ? powf (10.0f, -loss_db[i] / 20.0f) : 1.0f;
	/* 0.22 m round the head in air, straight through it in liquid */
	out->interaural_delay = listener_below ? 0.18f / self->sound_speed : 6.6e-4f;
}
