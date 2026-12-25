/* lrg-substance-bridge.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * From an LrgSubstance to the older descriptions.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-substance-bridge-private.h"
#include "lrg-substance-private.h"
#include "lrg-substance-bridge.h"
#include "../air/lrg-impact-private.h"

/* This happens when a level is loaded, not in a frame: by name. */
static gdouble
ask_in (LrgSubstance      *self,
        const BridgeState *state,
        const gchar       *name,
        gdouble            otherwise)
{
	const guint   property = lrg_substance_property_find (name);
	const gdouble v = state != NULL ? lrg_substance_get_at (self, property, state->temperature, state->wetness, LRG_SUBSTANCE_USUAL_RATE)
	                                : lrg_substance_get (self, property);

	return isfinite (v) ? v : otherwise;
}

static gdouble
ask (LrgSubstance *self,
     const gchar  *name,
     gdouble       otherwise)
{
	return ask_in (self, NULL, name, otherwise);
}

static gboolean
color_of (LrgSubstance *self,
          const gchar  *name,
          guint8       *out)
{
	gfloat color[4];
	guint  i;

	if (!lrg_substance_get_color (self, lrg_substance_property_find (name), color))
		return FALSE;
	for (i = 0; i < 3; i++)
		out[i] = (guint8) (color[i] * 255.0f + 0.5f);
	return TRUE;
}

static gint
word_of (LrgSubstance *self,
         const gchar  *name,
         GType         type,
         gint          otherwise)
{
	const gchar          *word = lrg_substance_get_text (self, lrg_substance_property_find (name));
	g_autoptr(GEnumClass) klass = g_type_class_ref (type);
	const GEnumValue     *value = word != NULL ? g_enum_get_value_by_nick (klass, word) : NULL;

	return value != NULL ? value->value : otherwise;
}

/* Bends for good before it breaks: it stretches, and the zone in which it gives way
 * before a crack, (K / yield)^2, is wider than a millimetre.  Steel has a third of
 * a metre, acrylic and a file a third of a millimetre.  What stretches like rubber
 * gives way whatever cracks do. */
static gboolean
is_ductile (LrgSubstance      *self,
            const BridgeState *state)
{
	const gdouble stretch = ask_in (self, state, "strain-at-break", 0.0);
	const gdouble zone = ask_in (self, state, "toughness", 0.0) / MAX (ask_in (self, state, "yield-strength", 1e9), 1.0);

	return stretch >= 0.3 || (stretch >= 0.02 && zone * zone >= 1e-3);
}

LrgDestructionMaterial *
_lrg_substance_make_destruction_material_in (LrgSubstance      *self,
                                             const BridgeState *state)
{
	LrgDestructionMaterial *out;
	const gboolean          ductile = is_ductile (self, state);
	const gint              pattern = word_of (self, "break-pattern", LRG_TYPE_FRACTURE_PATTERN, LRG_FRACTURE_PATTERN_VORONOI);
	/* cracks run through it from side to side */
	const gboolean          shatters = pattern == LRG_FRACTURE_PATTERN_RADIAL;
	const gdouble           chunk = CLAMP (ask_in (self, state, "chunk-size", 0.25), 0.001, 1000.0);
	const gdouble           tensile = ask_in (self, state, "tensile-strength", 2e6);
	const gdouble           warm = ask_in (self, state, "ignition-point", ask_in (self, state, "softening-point", 1500.0)) - LRG_SUBSTANCE_USUAL_TEMPERATURE;
	gdouble                 across = ask_in (self, state, "grain-ratio", 1.0);
	gdouble                 faces;
	gdouble                 dent;
	guint8                  color[4];

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	out = lrg_destruction_material_new (lrg_substance_get_name (self));
	/* it splits where it is weakest, along the grain */
	faces = across * across / ask_in (self, state, "grain-stiffness", 1.0) * ask_in (self, state, "break-energy", 100.0) * 3.0 / chunk;
	if (!ductile)
		faces *= 100.0;
	dent = ask_in (self, state, "hardness", 1e8) * 1e-6;
	if (shatters)
		dent = MIN (dent, faces * 1e-4);
	g_object_set (out,
	              "density", CLAMP (ask_in (self, state, "density", 1000.0), 1.0, 1e5),
	              "tensile-strength", tensile,
	              "compressive-strength", ask_in (self, state, "compressive-strength", tensile),
	              "shear-strength", ask_in (self, state, "shear-strength", 0.6 * tensile),
	              "toughness", CLAMP (faces, 0.0, 1e15),
	              "hardness", CLAMP (dent, 0.0, 1e15),
	              /* stiff and heavy throws a blast back */
	              "blast-resistance", CLAMP (ask_in (self, state, "sound-impedance", 1e7) * (shatters ? 0.05 : 1.0) / 1e7, 0.0, 1000.0),
	              "pattern", pattern,
	              "chunk-size", chunk,
	              "hierarchy-depth", shatters ? 2u : pattern == LRG_FRACTURE_PATTERN_SLICE || !isnan (ask_in (self, state, "rest-angle", NAN)) ? 0u : 1u,
	              "deformable", ductile,
	              "yield-strength", ask_in (self, state, "yield-strength", tensile),
	              "max-deformation", CLAMP (ask_in (self, state, "strain-at-break", 0.1), 0.01, 1.0),
	              "sound", word_of (self, "sound-family", LRG_TYPE_DESTRUCTION_SOUND, LRG_DESTRUCTION_SOUND_STONE),
	              "leaves-cracks", !ductile,
	              "friction", CLAMP (ask_in (self, state, "friction", 0.5), 0.0, 10.0),
	              /* a piece lands on an edge, not flat */
	              "restitution", CLAMP (0.3 * ask_in (self, state, "bounce", 0.3), 0.0, 1.0),
	              NULL);
	lrg_destruction_material_set_damage_multiplier (out, LRG_DAMAGE_TYPE_BLUNT, shatters ? 2.0 : 1.0);
	lrg_destruction_material_set_damage_multiplier (out, LRG_DAMAGE_TYPE_PIERCE, shatters ? 1.5 : 0.5);
	lrg_destruction_material_set_damage_multiplier (out, LRG_DAMAGE_TYPE_BLAST, shatters ? 1.5 : 1.0);
	lrg_destruction_material_set_damage_multiplier (out, LRG_DAMAGE_TYPE_CUT, shatters ? 1.0 : 0.5);
	lrg_destruction_material_set_damage_multiplier (out, LRG_DAMAGE_TYPE_THERMAL, warm > 100.0 ? MIN (200.0 / warm, 4.0) : 4.0);
	lrg_destruction_material_set_damage_multiplier (out, LRG_DAMAGE_TYPE_CRUSH, shatters ? 2.0 : 1.0);
	color[3] = shatters ? 160 : 255;
	if (color_of (self, "color", color))
		lrg_destruction_material_set_debris_color (out, color);
	color[3] = ductile ? 96 : 150;
	if (color_of (self, "dust-color", color))
		lrg_destruction_material_set_dust_color (out, color);
	return out;
}

LrgDestructionMaterial *
lrg_substance_make_destruction_material (LrgSubstance *self)
{
	return _lrg_substance_make_destruction_material_in (self, NULL);
}

/* kg of water by kg of dry stuff from which on it does not burn by itself: what Rothermel
 * took for dead wood, leaves and grass (1972) */
#define EXTINGUISHES 0.30
/* J/kg: warming water from a room to its boiling point, and boiling it */
#define BOILS_AWAY   2.59e6

/* How much of a fire is left by how much water, after Rothermel 1972, equation 29. */
static gdouble
damp (gdouble moisture)
{
	const gdouble r = moisture / EXTINGUISHES;

	return r < 1.0 ? MAX (1.0 - 2.59 * r + 5.11 * r * r - 3.52 * r * r * r, 0.0) : 0.0;
}

LrgFireProfile *
_lrg_substance_make_fire_profile_in (LrgSubstance      *self,
                                     const BridgeState *state)
{
	LrgFireProfile *out;
	const gdouble   ignition = ask (self, "ignition-point", NAN);
	const gdouble   heat = ask (self, "burning-heat", 0.0);
	const gdouble   density = ask (self, "density", 1000.0);
	const gdouble   bound = CLAMP (ask (self, "bound-water", 0.0), 0.0, EXTINGUISHES);
	const gdouble   water = state != NULL && state->wetness > 0.0 ? state->wetness : 0.0;
	gdouble         flames;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	out = lrg_fire_profile_new ();
	/* steel 3, stone 0.15 */
	out->conductivity = CLAMP (2e5 * ask (self, "heat-diffusivity", 1e-6), 0.0, 100.0);
	if (isfinite (ignition) && heat > 0.0)
	{
		out->ignition_temperature = CLAMP (ignition, 0.0, 5000.0);
		out->flammability = CLAMP (1.0 - (ignition - LRG_SUBSTANCE_USUAL_TEMPERATURE) / 1400.0, 0.05, 1.0);
		out->fuel_density = density * heat * (1.0 - ask (self, "char-share", 0.0)) / 100.0;
		/* by how fast the fire eats into it, softwood's 0.65 mm a minute as 0.05 */
		out->burn_rate = CLAMP (0.05 * ask (self, "burning-rate", 0.0065) / density / 1.1e-5, 0.001, 10.0);
		/* What burns takes the same heat from each kilogram of the oxygen it gets (Thornton
		 * 1917), so flames are about as hot over pine as over the heavy wood of the preset,
		 * whose 0.3 of 200 MJ/m3 at 0.05 a second it is.  What is light keeps more of its. */
		out->heat_release = CLAMP (0.3 * (200e6 * 0.05) / (out->fuel_density * out->burn_rate), 0.05, 1.0);
		/* from cell to cell the flames carry it, not the solid */
		flames = 1.2 * out->flammability;
		if (water > 0.0)
		{
			/* Rothermel 1972: less is burnt the wetter it is, and what is next has to be
			 * dried first, 250 + 1116 M Btu/lb; what burns is what is left when its own
			 * water has boiled away */
			const gdouble damped = damp (bound + water) / damp (bound);

			out->burn_rate *= damped;
			flames *= damped * (250.0 + 1116.0 * bound) / (250.0 + 1116.0 * (bound + water));
			out->fuel_density -= density * water * BOILS_AWAY / 100.0;
			if (!(damped > 0.0) || !(out->fuel_density > 0.0))
				out->flammability = out->fuel_density = out->burn_rate = out->ignition_temperature = flames = 0.0;
		}
		out->conductivity += flames;
	}
	color_of (self, "flame-color", out->flame_color);
	color_of (self, "smoke-color", out->smoke_color);
	return out;
}

LrgFireProfile *
lrg_substance_make_fire_profile (LrgSubstance *self)
{
	return _lrg_substance_make_fire_profile_in (self, NULL);
}

LrgAirMaterial *
lrg_substance_make_air_material (LrgSubstance *self,
                                 gdouble       thickness)
{
	const guint     absorption = lrg_substance_property_find ("sound-absorption");
	const guint     scattering = lrg_substance_property_find ("sound-scattering");
	LrgAirMaterial *out;
	gfloat          swallows[LRG_AIR_N_BANDS];
	gfloat          scatters[LRG_AIR_N_BANDS];
	gdouble         mass;
	guint           i;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	g_return_val_if_fail (thickness > 0.0, NULL);
	out = lrg_air_material_new (lrg_substance_get_name (self));
	for (i = 0; i < LRG_AIR_N_BANDS; i++)
	{
		const gdouble f = lrg_air_band_frequency (i);

		swallows[i] = (gfloat) lrg_substance_get_along (self, absorption, LRG_SUBSTANCE_AXIS_FREQUENCY, f);
		scatters[i] = (gfloat) lrg_substance_get_along (self, scattering, LRG_SUBSTANCE_AXIS_FREQUENCY, f);
		/* one number is that at 1 kHz: short waves feel a roughness more */
		if (!lrg_substance_has_curve (self, scattering, LRG_SUBSTANCE_AXIS_FREQUENCY))
			scatters[i] = MIN (scatters[i] * exp2f (0.5f * ((gfloat) i - 4.0f)), 0.9f);
	}
	lrg_air_material_set_absorption (out, swallows);
	lrg_air_material_set_scattering (out, scatters);
	mass = lrg_substance_get_wall_mass (self, thickness, 0.0);
	if (mass > 0.0)
		lrg_air_material_set_wall_mass (out, (gfloat) mass);
	lrg_air_material_set_thermal (out, (gfloat) ask (self, "conductivity", 1.0), (gfloat) ask (self, "density", 1000.0),
	                              (gfloat) ask (self, "heat-capacity", 1000.0));
	return out;
}

LrgImpactMaterial
lrg_substance_get_impact_material (LrgSubstance *self)
{
	/* a sound tells stiffness and hardness apart, and weight more finely */
	static const gdouble weight[4] = { 1.0, 2.0, 1.0, 1.0 };
	gdouble              mine[4];
	LrgImpactMaterial    best = LRG_IMPACT_MATERIAL_CONCRETE;
	gdouble              least = INFINITY;
	guint                i;
	guint                k;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), best);
	mine[0] = ask (self, "stiffness", 3e10);
	mine[1] = ask (self, "density", 2400.0);
	mine[2] = ask (self, "hardness", 4e8);
	mine[3] = ask (self, "damping", 0.01);
	for (i = 0; i <= LRG_IMPACT_MATERIAL_LEAD; i++)
	{
		gdouble its[4];
		gdouble far = 0.0;

		_lrg_impact_material_get_numbers ((LrgImpactMaterial) i, its);
		for (k = 0; k < 4; k++)
		{
			const gdouble d = weight[k] * log (MAX (mine[k], 1e-6) / its[k]);

			far += d * d;
		}
		if (far < least)
		{
			least = far;
			best = (LrgImpactMaterial) i;
		}
	}
	return best;
}

gboolean
_lrg_substance_fill_hull_material_in (LrgSubstance      *self,
                                      const BridgeState *state,
                                      LrgHullMaterial   *out)
{
	const gboolean ductile = is_ductile (self, state);
	const gdouble  tensile = ask_in (self, state, "tensile-strength", NAN);
	const gdouble  yield = ask_in (self, state, "yield-strength", NAN);
	const gdouble  crushing = ask_in (self, state, "compressive-strength", NAN);
	const gdouble  stiffness = ask_in (self, state, "stiffness", NAN);
	const gdouble  speed = ask_in (self, state, "sound-speed", NAN);

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self) && out != NULL, FALSE);
	lrg_hull_material_init_preset (out, NULL);
	if (isnan (tensile) || isnan (yield) || isnan (crushing) || isnan (stiffness) || isnan (speed))
		return FALSE;
	out->density = ask_in (self, state, "density", out->density);
	out->modulus = stiffness;
	out->poisson = MIN (ask_in (self, state, "poisson-ratio", 0.3), 0.49);
	/* what does not bend breaks where it is pulled or crushed, whichever is first */
	out->yield = ductile ? yield : MIN (tensile, crushing);
	out->ultimate = ductile ? MAX (tensile, yield) : out->yield;
	/* a wall with its welds tears long before a rod of it does */
	out->stretch = ductile ? 0.2 * ask_in (self, state, "strain-at-break", 0.0) : 0.0;
	/* with what is bolted to it */
	out->damping = ask_in (self, state, "damping", 0.002) + 0.008;
	out->toughness = ask_in (self, state, "toughness", out->toughness);
	out->crack_exponent = ductile ? 8.0 : 16.0;
	out->crack_creep = ductile ? 0.06 : 0.01;
	/* in what does not bend a crack runs at a third of sound (Mott) */
	out->crack_speed = (ductile ? 0.06 : 0.28) * speed;
	out->layers = (guint) CLAMP (ask_in (self, state, "layers", 1.0), 1.0, 32.0);
	return TRUE;
}

gboolean
lrg_substance_fill_hull_material (LrgSubstance    *self,
                                  LrgHullMaterial *out)
{
	return _lrg_substance_fill_hull_material_in (self, NULL, out);
}

gboolean
lrg_substance_apply_to_body (LrgSubstance      *self,
                             LrgDynamicsWorld  *world,
                             guint              body_id,
                             gdouble            wet,
                             GError           **error)
{
	gdouble dry;
	gdouble damp;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), FALSE);
	dry = ask (self, "friction", 0.5);
	damp = ask (self, "friction-wet", dry);
	return lrg_dynamics_world_set_body_material (world, body_id, (gfloat) (dry + (wet > 0.0 ? MIN (wet, 1.0) : 0.0) * (damp - dry)),
	                                             (gfloat) CLAMP (ask (self, "bounce", 0.0), 0.0, 1.0), error);
}
