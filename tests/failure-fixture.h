/* failure-fixture.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Numbers of a few materials for tests, each with its source, as in the tests
 * they are compared with.  The engine has no such table: see test-failure-library.c for
 * the same with its materials.
 */

#pragma once

#include <math.h>
#include <string.h>

#include <libregnum.h>

typedef struct
{
	const gchar *property;
	gdouble      value;
} StuffNumber;

typedef struct
{
	const gchar *name;
	StuffNumber  numbers[18];
} Stuff;

/* S235: EN 10025-2, EN 1993-1-1; rate: Cowper and Symonds 1957 */
static const Stuff stuff_mild_steel = { "mild steel", {
	{ "density", 7850 }, { "stiffness", 206e9 }, { "poisson-ratio", 0.3 }, { "yield-strength", 250e6 }, { "tensile-strength", 400e6 },
	{ "strain-at-break", 0.25 }, { "toughness", 140e6 }, { "hardness", 1.25e9 }, { "damping", 0.002 }, { "conductivity", 50 },
	{ "heat-capacity", 470 }, { "expansion", 12e-6 }, { "melting-point", 1750 }, { "melting-heat", 2.5e5 }, { "rate-constant", 40.4 }, { "rate-exponent", 5 } } };
/* Weldox 460 E: Borvik et al. 2001 as printed by Swaddiwudhipong et al. (arXiv:1205.1428), table 1:
 * 499 + 382 e^0.458 MPa; its strength is where that necks (Considere) */
static const Stuff stuff_weldox = { "Weldox 460 E", {
	{ "density", 7850 }, { "stiffness", 210e9 }, { "poisson-ratio", 0.33 }, { "yield-strength", 499e6 }, { "tensile-strength", 572e6 },
	{ "strain-at-break", 0.22 }, { "toughness", 200e6 }, { "hardness", 1.8e9 } } };
/* 6061-T6: ASM; Warren and Forrestal */
static const Stuff stuff_aluminium = { "aluminium 6061-T6", {
	{ "density", 2710 }, { "stiffness", 68.9e9 }, { "poisson-ratio", 0.33 }, { "yield-strength", 276e6 }, { "tensile-strength", 310e6 },
	{ "strain-at-break", 0.12 }, { "toughness", 29e6 }, { "hardness", 1.05e9 }, { "damping", 0.002 }, { "expansion", 23.6e-6 } } };
/* 2024-T3: ASM; sheets of aeroplanes */
static const Stuff stuff_2024 = { "aluminium 2024-T3", {
	{ "density", 2780 }, { "stiffness", 73.1e9 }, { "poisson-ratio", 0.33 }, { "yield-strength", 345e6 }, { "tensile-strength", 483e6 },
	{ "strain-at-break", 0.18 }, { "toughness", 34e6 }, { "hardness", 1.2e9 } } };
/* spruce and pine, dry: Wood Handbook (FPL 2010), tables 5-3 and 5-5; density of the
 * tests it is compared with */
static const Stuff stuff_pine = { "pine", {
	{ "density", 480 }, { "stiffness", 11e9 }, { "poisson-ratio", 0.35 }, { "yield-strength", 40e6 }, { "tensile-strength", 70e6 },
	{ "compressive-strength", 40e6 }, { "strain-at-break", 0.012 }, { "toughness", 0.5e6 }, { "hardness", 22e6 }, { "grain-ratio", 0.05 },
	{ "damping", 0.01 }, { "conductivity", 0.12 }, { "heat-capacity", 1600 }, { "ignition-point", 573 } } };
/* C30: EN 1992-1-1; toughness: Hillerborg 1985 */
static const Stuff stuff_concrete = { "concrete", {
	{ "density", 2400 }, { "stiffness", 32e9 }, { "poisson-ratio", 0.2 }, { "tensile-strength", 2.9e6 }, { "compressive-strength", 34.5e6 },
	{ "strain-at-break", 0.0002 }, { "toughness", 1.1e6 }, { "damping", 0.01 } } };
/* float glass: EN 572-1; toughness: Wiederhorn 1969 */
static const Stuff stuff_glass = { "glass", {
	{ "density", 2500 }, { "stiffness", 70e9 }, { "poisson-ratio", 0.22 }, { "tensile-strength", 45e6 }, { "compressive-strength", 1000e6 },
	{ "strain-at-break", 0.00065 }, { "toughness", 0.75e6 }, { "damping", 0.001 }, { "conductivity", 1.0 }, { "heat-capacity", 720 },
	{ "expansion", 9e-6 } } };
/* the same, tempered: 45 MPa of its own and 100 pressed in; EN 12150-1 asks 120 */
static const Stuff stuff_tempered = { "tempered glass", {
	{ "density", 2500 }, { "stiffness", 70e9 }, { "poisson-ratio", 0.22 }, { "tensile-strength", 145e6 }, { "compressive-strength", 1000e6 },
	{ "strain-at-break", 0.00065 }, { "toughness", 0.75e6 }, { "locked-stress", 100e6 }, { "conductivity", 1.0 }, { "heat-capacity", 720 },
	{ "expansion", 9e-6 } } };
/* natural rubber of 60 Shore A, filled: Gent, Engineering with Rubber; tearing 10 kJ/m2 */
static const Stuff stuff_rubber = { "rubber", {
	{ "density", 1100 }, { "stiffness", 5e6 }, { "poisson-ratio", 0.499 }, { "tensile-strength", 20e6 }, { "strain-at-break", 5 },
	{ "toughness", 2.2e5 }, { "damping", 0.15 } } };
/* aramid cloth: Kevlar 29, DuPont technical guide: thread of 1440 kg/m3, 2.9 GPa and 80 GPa
 * fills 5/9 of it, half of that lies along a pull, a fifth of its strength goes in weaving */
static const Stuff stuff_aramid = { "aramid", {
	{ "density", 800 }, { "stiffness", 17.8e9 }, { "tensile-strength", 644e6 }, { "compressive-strength", 1e5 }, { "strain-at-break", 0.036 } } };
/* acrylic: Vandenberghe et al. 2013 shot at it; ASM */
static const Stuff stuff_acrylic = { "acrylic", {
	{ "density", 1190 }, { "stiffness", 3.1e9 }, { "poisson-ratio", 0.37 }, { "tensile-strength", 70e6 }, { "strain-at-break", 0.0095 },
	{ "compressive-strength", 110e6 }, { "toughness", 1.0e6 } } };

G_GNUC_UNUSED static const Stuff *const all_stuff[] = {
	&stuff_mild_steel, &stuff_weldox, &stuff_aluminium, &stuff_2024, &stuff_pine, &stuff_concrete, &stuff_glass, &stuff_tempered, &stuff_rubber,
	&stuff_aramid, &stuff_acrylic
};

static gdouble
ask_stuff (gpointer     substance,
           const gchar *property,
           gdouble      temperature,
           gdouble      wetness,
           gdouble      rate)
{
	const Stuff *stuff = substance;
	guint        i;

	/* Cowper and Symonds */
	if (rate > 0.0 && strcmp (property, "yield-strength") == 0)
	{
		const gdouble slow = ask_stuff (substance, property, temperature, wetness, 0.0);
		const gdouble constant = ask_stuff (substance, "rate-constant", temperature, wetness, 0.0);
		const gdouble exponent = ask_stuff (substance, "rate-exponent", temperature, wetness, 0.0);

		return constant > 0.0 && exponent > 0.0 ? slow * (1.0 + pow (rate / constant, 1.0 / exponent)) : slow;
	}
	for (i = 0; i < G_N_ELEMENTS (stuff->numbers) && stuff->numbers[i].property != NULL; i++)
		if (strcmp (stuff->numbers[i].property, property) == 0)
			return stuff->numbers[i].value;
	return NAN;
}

/* one layer of 0.5 x 0.5 m */
G_GNUC_UNUSED static LrgFailureMark
strike_one (const Stuff   *stuff,
            gdouble        thickness,
            const LrgLoad *load)
{
	g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (0.5, 0.5, TRUE);
	g_autoptr(GArray)          marks = NULL;

	(void) lrg_failure_panel_add_layer (panel, ask_stuff, (gpointer) stuff, thickness, 0.0);
	marks = lrg_failure_panel_strike (panel, load);
	g_assert_cmpuint (marks->len, ==, 1);
	return g_array_index (marks, LrgFailureMark, 0);
}

/* bullets: masses and speeds as in the reports they are compared with; the strength
 * of a jacketed lead core is an estimate, that of steel cores is Borvik's 1.9 GPa */
G_GNUC_UNUSED static void
load_9mm (LrgLoad *load,
          gdouble  speed)
{
	lrg_load_init_projectile (load, LRG_LOAD_NOSE_ROUND, 0.008, 0.009, speed, 100e6);
}

G_GNUC_UNUSED static void
load_308 (LrgLoad *load,
          gdouble  speed)
{
	lrg_load_init_projectile (load, LRG_LOAD_NOSE_POINTED, 0.00955, 0.0076, speed, 100e6);
	load->length = 0.0286;
}

G_GNUC_UNUSED static void
load_223 (LrgLoad *load,
          gdouble  speed)
{
	lrg_load_init_projectile (load, LRG_LOAD_NOSE_POINTED, 0.00356, 0.00556, speed, 100e6);
	load->length = 0.019;
}
