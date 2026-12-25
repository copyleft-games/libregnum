/* lrg-substance-numbers.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Numbers of materials for tests and examples, by the common names of
 * docs/epics/materials.org, until they come from LrgSubstance files.  Each row says
 * where it is from.
 */

#pragma once

#include <glib.h>
#include <math.h>
#include <string.h>

typedef struct
{
	const gchar *name;
	gdouble      value;
	/* up to eight points: kelvin, and the share of @value there */
	gdouble      curve[8][2];
} SubstanceNumber;

/* An #LrgSubstanceAskFunc on a table that ends with a name of NULL. */
G_GNUC_UNUSED static gdouble
substance_numbers_ask (gpointer     numbers,
                       const gchar *property,
                       gdouble      temperature,
                       gdouble      wetness,
                       gdouble      rate)
{
	const SubstanceNumber *n;
	guint                  i;

	for (n = numbers; n->name != NULL; n++)
	{
		if (strcmp (n->name, property) != 0)
			continue;
		if (n->value == -1.0 && strcmp (property, "oxide-growth") == 0)
			return MAX (2.25e-6 * exp (-16670.0 / temperature), temperature > 843.0 ? 2.67e-4 * exp (-20319.0 / temperature) : 0.0);
		if (n->curve[0][0] <= 0.0)
			return n->value;
		if (temperature <= n->curve[0][0])
			return n->value * n->curve[0][1];
		for (i = 1; i < 8 && n->curve[i][0] > 0.0; i++)
			if (temperature <= n->curve[i][0])
				return n->value * (n->curve[i - 1][1] + (n->curve[i][1] - n->curve[i - 1][1]) *
				                   (temperature - n->curve[i - 1][0]) / (n->curve[i][0] - n->curve[i - 1][0]));
		return n->value * n->curve[i - 1][1];
	}
	return NAN;
}

#define UM_A(x) ((x) * 1e-6 / 31557600.0)      /* micrometres a year, in m/s */

/* Metals.  "corrosion-rate": ISO 9223:2012, equations 1 to 4, at 10 degrees C, 75 %, 5 mg
 * of SO2 and 3 mg of chloride; the eight numbers after it are the coefficients of
 * those equations, "corrosion-slowing" is B1 of ISO 9224:2012, table 2.  Potentials in
 * the sea: ASTM G82.  Colours of rust and patina: by eye. */
G_GNUC_UNUSED static const SubstanceNumber numbers_steel[] = {
	{ "density", 7850.0, { { 0 } } },
	/* EN 1993-1-2, table 3.1 */
	{ "yield-strength", 235e6, { { 673.15, 1.0 }, { 773.15, 0.78 }, { 873.15, 0.47 }, { 973.15, 0.23 }, { 1073.15, 0.11 }, { 1173.15, 0.06 }, { 1373.15, 0.02 }, { 1473.15, 0.0 } } },
	{ "stiffness", 210e9, { { 373.15, 1.0 }, { 673.15, 0.70 }, { 773.15, 0.60 }, { 873.15, 0.31 }, { 973.15, 0.13 }, { 1073.15, 0.09 }, { 1273.15, 0.045 }, { 1473.15, 0.0 } } },
	{ "tensile-strength", 360e6, { { 0 } } },
	{ "poisson-ratio", 0.3, { { 0 } } },
	{ "hardness", 1.2e9, { { 0 } } },
	/* EN 1993-1-2, 3.4.1: 54 less 0.0333 a degree, 27.3 from 800 on; 440 at 20, 650 around 750 and above */
	{ "conductivity", 53.3, { { 293.15, 1.0 }, { 1073.15, 0.512 } } },
	{ "heat-capacity", 440.0, { { 293.15, 1.0 }, { 673.15, 1.377 }, { 873.15, 1.727 }, { 993.15, 2.6 }, { 1023.15, 3.3 }, { 1073.15, 1.826 }, { 1173.15, 1.477 } } },
	{ "expansion", 1.2e-5, { { 0 } } },
	{ "melting-point", 1788.0, { { 0 } } },
	{ "melting-heat", 247e3, { { 0 } } },
	{ "emissivity", 0.7, { { 0 } } },
	/* m2/s, x2 = 2 k t.  Blue after 3 to 4 hours at 260 degrees C and after a minute at 370
	 * (NBS Letter Circular 630) with the 39 nm at which the light of such a film is blue; from 1000 degrees on the
	 * FeO of Paidassi's scales, 2.67e-4 exp (-20319 / T) (Mi and others 2021) */
	{ "oxide-growth", -1.0, { { 0 } } },
	{ "oxide-refraction", 2.5, { { 0 } } },
	{ "corrosion-rate", UM_A (21.8909), { { 0 } } },
	{ "corrosion-rate-sea", UM_A (100.0), { { 0 } } },
	{ "corrosion-slowing", 0.523, { { 0 } } },
	{ "electrode-potential", -0.61, { { 0 } } },
	{ "rust-gain", 1.59, { { 0 } } },              /* FeOOH by Fe */
	{ "rust-turns", 9e-5, { { 0 } } },
	{ "rust-red", 0.66, { { 0 } } }, { "rust-green", 0.33, { { 0 } } }, { "rust-blue", 0.13, { { 0 } } },
	{ "old-rust-red", 0.29, { { 0 } } }, { "old-rust-green", 0.155, { { 0 } } }, { "old-rust-blue", 0.10, { { 0 } } },
	{ "red", 0.60, { { 0 } } }, { "green", 0.61, { { 0 } } }, { "blue", 0.62, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

G_GNUC_UNUSED static const SubstanceNumber numbers_zinc[] = {
	{ "density", 7140.0, { { 0 } } },
	{ "corrosion-rate", UM_A (0.96455), { { 0 } } },
	{ "corrosion-rate-sea", UM_A (15.0), { { 0 } } },
	{ "corrosion-slowing", 0.813, { { 0 } } },
	{ "corrosion-salt-share", 0.144678, { { 0 } } },
	{ "corrosion-sulphur-power", 0.44, { { 0 } } }, { "corrosion-sulphur-damp", 0.046, { { 0 } } },
	{ "corrosion-salt-power", 0.57, { { 0 } } }, { "corrosion-salt-damp", 0.008, { { 0 } } }, { "corrosion-salt-warm", 0.085, { { 0 } } },
	{ "corrosion-cold", 0.038, { { 0 } } }, { "corrosion-hot", 0.071, { { 0 } } },
	{ "electrode-potential", -1.03, { { 0 } } },
	{ "rust-gain", 1.52, { { 0 } } },
	{ "red", 0.66, { { 0 } } }, { "green", 0.69, { { 0 } } }, { "blue", 0.71, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

G_GNUC_UNUSED static const SubstanceNumber numbers_copper[] = {
	{ "density", 8940.0, { { 0 } } },
	{ "corrosion-rate", UM_A (1.00753), { { 0 } } },
	{ "corrosion-rate-sea", UM_A (30.0), { { 0 } } },
	{ "corrosion-slowing", 0.667, { { 0 } } },
	{ "corrosion-salt-share", 0.332421, { { 0 } } },
	{ "corrosion-sulphur-power", 0.26, { { 0 } } }, { "corrosion-sulphur-damp", 0.059, { { 0 } } },
	{ "corrosion-salt-power", 0.27, { { 0 } } }, { "corrosion-salt-damp", 0.036, { { 0 } } }, { "corrosion-salt-warm", 0.049, { { 0 } } },
	{ "corrosion-cold", 0.126, { { 0 } } }, { "corrosion-hot", 0.080, { { 0 } } },
	{ "electrode-potential", -0.33, { { 0 } } },
	{ "rust-gain", 1.78, { { 0 } } },              /* Cu4SO4(OH)6 by 4 Cu */
	{ "rust-turns", 6e-6, { { 0 } } },
	{ "rust-red", 0.30, { { 0 } } }, { "rust-green", 0.19, { { 0 } } }, { "rust-blue", 0.13, { { 0 } } },
	{ "old-rust-red", 0.39, { { 0 } } }, { "old-rust-green", 0.60, { { 0 } } }, { "old-rust-blue", 0.51, { { 0 } } },
	{ "red", 0.85, { { 0 } } }, { "green", 0.49, { { 0 } } }, { "blue", 0.33, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

G_GNUC_UNUSED static const SubstanceNumber numbers_aluminium[] = {
	{ "density", 2700.0, { { 0 } } },
	/* the 6000 series falls between 200 and 350 degrees C (Maljaars, TNO) */
	{ "yield-strength", 215e6, { { 373.15, 1.0 }, { 473.15, 0.79 }, { 523.15, 0.55 }, { 573.15, 0.31 }, { 623.15, 0.16 }, { 773.15, 0.04 }, { 873.15, 0.02 }, { 930.0, 0.005 } } },
	{ "stiffness", 70e9, { { 293.15, 1.0 }, { 473.15, 0.87 }, { 573.15, 0.70 }, { 673.15, 0.50 }, { 823.15, 0.20 }, { 930.0, 0.01 } } },
	{ "conductivity", 200.0, { { 0 } } },
	{ "heat-capacity", 900.0, { { 293.15, 1.0 }, { 900.0, 1.27 } } },
	{ "expansion", 2.3e-5, { { 0 } } },
	{ "poisson-ratio", 0.33, { { 0 } } },
	{ "melting-point", 933.5, { { 0 } } },
	{ "melting-heat", 397e3, { { 0 } } },
	{ "melt-viscosity", 1.38e-3, { { 0 } } },      /* Assael and others 2006 */
	{ "emissivity", 0.3, { { 0 } } },
	{ "corrosion-rate", UM_A (0.128598), { { 0 } } },
	{ "corrosion-rate-sea", UM_A (2.0), { { 0 } } },
	{ "corrosion-slowing", 0.728, { { 0 } } },
	{ "corrosion-salt-share", 0.310449, { { 0 } } },
	{ "corrosion-sulphur-power", 0.73, { { 0 } } }, { "corrosion-sulphur-damp", 0.025, { { 0 } } },
	{ "corrosion-salt-power", 0.60, { { 0 } } }, { "corrosion-salt-damp", 0.020, { { 0 } } }, { "corrosion-salt-warm", 0.094, { { 0 } } },
	{ "corrosion-cold", 0.009, { { 0 } } }, { "corrosion-hot", 0.043, { { 0 } } },
	{ "pitting-rate", 200e-6, { { 0 } } },
	{ "electrode-potential", -0.76, { { 0 } } },
	{ "red", 0.77, { { 0 } } }, { "green", 0.78, { { 0 } } }, { "blue", 0.79, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

/* Paint, a layer of a coat for steel: chalks by one or two micrometres a year
 * outdoors; rust creeps under it some millimetres in ten years in the country: both
 * by experience of the trade, not by a formula. */
G_GNUC_UNUSED static const SubstanceNumber numbers_paint[] = {
	{ "density", 1400.0, { { 0 } } },
	{ "hardness", 1.5e8, { { 0 } } },
	{ "wear", 1e-5, { { 0 } } },
	{ "chalking-rate", 3e-13, { { 0 } } },
	{ "creep-rate", 5e-12, { { 0 } } },
	{ "fade-dose", 4e10, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

/* Timber as EN 1995-1-2 has it: annex B for how it conducts and warms, 450 kg/m3. */
G_GNUC_UNUSED static const SubstanceNumber numbers_timber[] = {
	{ "density", 450.0, { { 0 } } },
	{ "bending-strength", 24e6, { { 0 } } }, { "tensile-strength", 24e6, { { 0 } } },
	{ "stiffness", 11e9, { { 0 } } },
	{ "conductivity", 0.12, { { 293.15, 1.0 }, { 473.15, 1.25 } } },
	{ "heat-capacity", 1530.0, { { 293.15, 1.0 }, { 372.15, 1.157 }, { 473.15, 1.31 } } },
	{ "emissivity", 0.8, { { 0 } } },
	{ "ignition-point", 573.0, { { 0 } } },
	{ "burning-heat", 17.5e6, { { 0 } } },
	{ "char-share", 0.23, { { 0 } } }, { "ash-share", 0.005, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

/* Acrylic: burns with 24.9 MJ/kg, all of it as gas; it lights at some 370 degrees C.
 * 1.89 MJ/kg to turn it to gas from room temperature (NISTIR 88-3809, Tewarson's way),
 * of which 0.73 warm it. */
G_GNUC_UNUSED static const SubstanceNumber numbers_acrylic[] = {
	{ "density", 1190.0, { { 0 } } }, { "conductivity", 0.20, { { 0 } } }, { "heat-capacity", 2000.0, { { 0 } } },
	{ "ignition-point", 643.0, { { 0 } } }, { "burning-heat", 24.9e6, { { 0 } } }, { "pyrolysis-heat", 1.16e6, { { 0 } } },
	{ "soot-share", 0.022, { { 0 } } }, { "emissivity", 0.9, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

/* Polypropylene, of garden chairs: melts at 165 degrees C with 100 kJ/kg for half of it
 * is crystal; 43.4 MJ/kg and 0.059 of soot (Tewarson, SFPE Handbook); the melt gets
 * thinner as its chains break in the heat. */
G_GNUC_UNUSED static const SubstanceNumber numbers_polypropylene[] = {
	{ "density", 905.0, { { 0 } } }, { "conductivity", 0.20, { { 0 } } }, { "heat-capacity", 1900.0, { { 293.15, 1.0 }, { 600.0, 1.45 } } },
	{ "yield-strength", 30e6, { { 293.15, 1.0 }, { 353.15, 0.4 }, { 413.15, 0.12 }, { 436.0, 0.01 } } },
	{ "stiffness", 1.4e9, { { 293.15, 1.0 }, { 353.15, 0.3 }, { 413.15, 0.08 }, { 436.0, 0.01 } } },
	{ "melting-point", 438.0, { { 0 } } }, { "melting-heat", 100e3, { { 0 } } },
	{ "melt-viscosity", 1000.0, { { 450.0, 1.0 }, { 520.0, 0.3 }, { 620.0, 0.02 }, { 700.0, 0.001 } } },
	{ "ignition-point", 640.0, { { 0 } } }, { "burning-heat", 43.4e6, { { 0 } } }, { "pyrolysis-heat", 1.2e6, { { 0 } } },
	{ "pyrolysis-energy", 220e3, { { 0 } } }, { "soot-share", 0.059, { { 0 } } }, { "emissivity", 0.92, { { 0 } } },
	{ "sun-dose", 6e9, { { 0 } } }, { "fade-dose", 1.5e10, { { 0 } } }, { "strain-at-break", 3.0, { { 0 } } }, { "toughness", 2e6, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

/* Paper: a tenth of it is chalk and clay. */
G_GNUC_UNUSED static const SubstanceNumber numbers_paper[] = {
	{ "density", 750.0, { { 0 } } }, { "conductivity", 0.10, { { 0 } } }, { "heat-capacity", 1400.0, { { 0 } } },
	{ "ignition-point", 506.0, { { 0 } } }, { "burning-heat", 15e6, { { 0 } } }, { "char-share", 0.20, { { 0 } } }, { "ash-share", 0.10, { { 0 } } },
	{ "emissivity", 0.9, { { 0 } } }, { "red", 0.95, { { 0 } } }, { "green", 0.94, { { 0 } } }, { "blue", 0.91, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

/* Window glass, 3 mm: Malou and others 2013; it broke at 34 MPa. */
G_GNUC_UNUSED static const SubstanceNumber numbers_glass[] = {
	{ "density", 2500.0, { { 0 } } }, { "conductivity", 1.05, { { 0 } } }, { "heat-capacity", 840.0, { { 293.15, 1.0 }, { 573.15, 1.27 } } },
	{ "stiffness", 72e9, { { 0 } } }, { "poisson-ratio", 0.22, { { 0 } } }, { "expansion", 9e-6, { { 0 } } }, { "tensile-strength", 34e6, { { 0 } } },
	{ "strain-at-break", 0.0005, { { 0 } } }, { "emissivity", 0.9, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};

/* Oak: FPL Wood Handbook; its heartwood rots a fifth as fast as spruce and begins later (EN 350, class 2). */
G_GNUC_UNUSED static const SubstanceNumber numbers_oak[] = {
	{ "density", 650.0, { { 0 } } },
	{ "bending-strength", 95e6, { { 0 } } },
	{ "tensile-strength", 90e6, { { 0 } } },
	{ "compressive-strength", 50e6, { { 0 } } },
	{ "stiffness", 12e9, { { 0 } } },
	{ "strain-at-break", 0.012, { { 0 } } },
	{ "yield-strength", 45e6, { { 0 } } },
	{ "conductivity", 0.17, { { 293.15, 1.0 }, { 473.15, 1.25 } } },
	{ "heat-capacity", 1530.0, { { 293.15, 1.0 }, { 372.15, 1.157 }, { 473.15, 1.31 } } },
	{ "emissivity", 0.8, { { 0 } } },
	{ "ignition-point", 573.0, { { 0 } } },
	{ "burning-heat", 17.5e6, { { 0 } } },
	{ "char-share", 0.23, { { 0 } } }, { "ash-share", 0.005, { { 0 } } },
	{ "rot-rate", 0.8e-9, { { 0 } } },
	{ "rot-delay", 3.0 * 325.0 * 86400.0, { { 0 } } },
	{ "fade-dose", 5e9, { { 0 } } },
	{ "faded-red", 0.55, { { 0 } } }, { "faded-green", 0.55, { { 0 } } }, { "faded-blue", 0.53, { { 0 } } },
	{ "red", 0.66, { { 0 } } }, { "green", 0.48, { { 0 } } }, { "blue", 0.30, { { 0 } } },
	{ NULL, 0.0, { { 0 } } }
};
