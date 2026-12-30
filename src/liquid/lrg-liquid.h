/* lrg-liquid.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquid: what a liquid is (density, viscosity, surface tension, sound,
 * heat, light), and the known laws that follow from it: how fast things sink
 * and bubbles rise in it, what note a bubble has, what boiling takes, and
 * what is heard through its surface.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

typedef struct _LrgLiquid LrgLiquid;

/**
 * LrgLiquidFamily:
 * @LRG_LIQUID_FAMILY_WATER: water and what dissolves in it: sea water, honey,
 *   glycerol, ethanol, milk, blood
 * @LRG_LIQUID_FAMILY_OIL: oil, petrol, tar, melted chocolate
 * @LRG_LIQUID_FAMILY_METAL: mercury, molten metals
 * @LRG_LIQUID_FAMILY_ROCK: lava, glass
 *
 * What a liquid is made of.  Liquids of one family blend, those of two keep
 * apart.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_LIQUID_FAMILY_WATER,
	LRG_LIQUID_FAMILY_OIL,
	LRG_LIQUID_FAMILY_METAL,
	LRG_LIQUID_FAMILY_ROCK
} LrgLiquidFamily;

LRG_AVAILABLE_IN_ALL
GType lrg_liquid_family_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIQUID_FAMILY (lrg_liquid_family_get_type ())

/**
 * LrgLiquid:
 * @density: kg/m3
 * @viscosity: Pa s
 * @surface_tension: against air, N/m
 * @sound_speed: m/s
 * @temperature: of the values here, in kelvin
 * @boiling_point: at 101325 Pa, in kelvin
 * @heat_capacity: J/(kg K)
 * @latent_heat: of boiling, J/kg
 * @conductivity: W/(m K)
 * @vapour_density: at the boiling point, kg/m3
 * @refraction: refractive index
 * @absorption: (array fixed-size=3): red, green and blue light lost, 1/m
 * @color: (array fixed-size=3): the display colour of a deep pool of it
 * @family: what it is made of; liquids of one family mix, others part
 * @viscosity_b: how @viscosity falls with heat: it goes with
 *   exp (b / (T - c)) (Vogel, Fulcher, Tammann), in kelvin; 0: it does not
 * @viscosity_c: see @viscosity_b, in kelvin
 * @expansion: (array fixed-size=3): how @density changes with heat: for x
 *   kelvin more it goes with 1 - expansion[0] x - expansion[1] x2 -
 *   expansion[2] x3
 * @mixing: (array fixed-size=3): how it thickens water it is stirred into; the
 *   first two are Cheng's a and b (2008) for what is thicker than water, the
 *   third goes with the product of both shares, as Grunberg and Nissan have it
 * @tension_slope: what @surface_tension changes by, N/(m K); below 0
 * @dispersion_tension: the part of @surface_tension that acts on every other
 *   liquid (Fowkes), N/m; the rest is polar
 * @yield_stress: what it stands before it flows, Pa, as Casson has it
 * @freezing_point: where it sets or melts, in kelvin; 0: it does not
 * @freezing_range: over how many kelvin below that it does
 * @fusion_heat: of melting, J/kg
 * @emissivity: what it sends out as heat radiation, 0 to 1
 * @electric_conductivity: how well it conducts current, S/m; 0: not at all. Since 0.42
 *
 * The properties of a liquid.  All of them can be written; @density,
 * @viscosity and @surface_tension are those at @temperature, and
 * lrg_liquid_at_temperature() tells the others.  What works with a liquid
 * takes a copy, in which a number no liquid can have (none at all, a density
 * of 0) is that of water, with a warning.
 *
 * Since: 0.36
 */
struct _LrgLiquid
{
	gfloat density;
	gfloat viscosity;
	gfloat surface_tension;
	gfloat sound_speed;
	gfloat temperature;
	gfloat boiling_point;
	gfloat heat_capacity;
	gfloat latent_heat;
	gfloat conductivity;
	gfloat vapour_density;
	gfloat refraction;
	gfloat absorption[3];
	gfloat color[3];
	LrgLiquidFamily family;
	gfloat viscosity_b;
	gfloat viscosity_c;
	gfloat expansion[3];
	gfloat mixing[3];
	gfloat tension_slope;
	gfloat dispersion_tension;
	gfloat yield_stress;
	gfloat freezing_point;
	gfloat freezing_range;
	gfloat fusion_heat;
	gfloat emissivity;
	gfloat electric_conductivity;
};

LRG_AVAILABLE_IN_ALL
GType lrg_liquid_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIQUID (lrg_liquid_get_type ())

/**
 * lrg_liquid_new_preset:
 * @name: (nullable): "water", "sea-water", "honey", "glycerol", "oil",
 *   "petrol", "ethanol", "milk", "blood", "mercury", "lava", "tar",
 *   "chocolate", "crude-oil", or (0.48) "brake-fluid", "coolant", "engine-oil" and
 *   "diesel"; %NULL is water
 *
 * Returns: (transfer full) (nullable): the liquid at 20 °C (lava at 1150 °C,
 *   tar at 60 °C, chocolate at 40 °C), %NULL for a name that is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquid * lrg_liquid_new_preset (const gchar *name);

/**
 * lrg_liquid_list_presets:
 *
 * Returns: (transfer none) (array zero-terminated=1): the names
 *   lrg_liquid_new_preset() knows
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_liquid_list_presets (void);

/**
 * lrg_liquid_copy:
 * @self: (nullable): a #LrgLiquid
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_liquid_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquid * lrg_liquid_copy (const LrgLiquid *self);

/**
 * lrg_liquid_free:
 * @self: (transfer full) (nullable): a #LrgLiquid
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_free (LrgLiquid *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgLiquid, lrg_liquid_free)

/**
 * lrg_liquid_at_temperature:
 * @self: a liquid
 * @temperature: in kelvin
 *
 * The same liquid warmer or colder: density, viscosity, surface tension and
 * @temperature are those there.  Where it sets, its viscosity goes up to that
 * of something hard.
 *
 * Returns: (transfer full): the liquid at @temperature
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquid * lrg_liquid_at_temperature (const LrgLiquid *self,
                                       gfloat           temperature);

/**
 * lrg_liquid_get_solid_share:
 * @self: a liquid
 * @temperature: in kelvin
 *
 * Returns: how much of it has set there: 0 is all liquid, 1 all hard
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_get_solid_share (const LrgLiquid *self,
                                   gfloat           temperature);

/**
 * lrg_liquid_mixes_with:
 * @self: a liquid
 * @other: another
 *
 * Returns: whether the two blend; if not, they part into layers
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_mixes_with (const LrgLiquid *self,
                                const LrgLiquid *other);

/**
 * lrg_liquid_get_interfacial_tension:
 * @self: a liquid
 * @other: another
 *
 * The tension of the surface between two liquids that do not mix, from their
 * own (Owens and Wendt 1969, after Fowkes): 51 mN/m between water and
 * petrol, 26 between water and cooking oil, 425 between water and mercury.
 *
 * Returns: N/m; 0 for two that mix
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_get_interfacial_tension (const LrgLiquid *self,
                                           const LrgLiquid *other);

/**
 * lrg_liquid_blend:
 * @self: a liquid
 * @other: one it mixes with
 * @share: how much of the volume is @other, 0 to 1
 *
 * What comes out when two liquids are stirred together: the density by
 * volume, the viscosity by the logarithms, with what is measured for water
 * with glycerol (Cheng 2008), honey (Munro 1943) and ethanol.  The two are
 * taken at the temperature of @self.
 *
 * Returns: (transfer full): the blend
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquid * lrg_liquid_blend (const LrgLiquid *self,
                              const LrgLiquid *other,
                              gfloat           share);

/**
 * lrg_liquid_get_glow:
 * @temperature: in kelvin
 * @out_color: (out caller-allocates) (array fixed-size=3): linear red, green
 *   and blue
 *
 * The light something that hot sends out (Planck), so that 1500 K are bright
 * orange with 1 for the red.  Nothing is seen below 800 K.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_get_glow (gfloat  temperature,
                          gfloat *out_color);

/**
 * lrg_liquid_sphere_drag:
 * @reynolds: density times speed times diameter by viscosity
 *
 * The drag coefficient of a smooth sphere by Morrison's correlation (2013) of
 * Schlichting's data, from creeping flow to a Reynolds number of a million,
 * with the drop near 300000.
 *
 * Returns: the coefficient, on the area of its shadow
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_sphere_drag (gfloat reynolds);

/**
 * lrg_liquid_settling_speed:
 * @self: a liquid
 * @diameter: of a sphere, in metres
 * @density: of the sphere, kg/m3
 * @gravity: m/s2, 9.81 on earth
 *
 * Returns: how fast it sinks in the end; negative when it rises
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_settling_speed (const LrgLiquid *self,
                                  gfloat           diameter,
                                  gfloat           density,
                                  gfloat           gravity);

/**
 * lrg_liquid_bubble_rise_speed:
 * @self: a liquid
 * @diameter: of the sphere with the bubble's volume, in metres
 * @gravity: m/s2
 *
 * How fast a gas bubble rises in ordinary, not perfectly clean liquid: small
 * ones like solid spheres, larger ones after Mendelson's wave law
 * u2 = 2.14 sigma / (rho d) + 0.505 g d (Clift, Grace and Weber), which ends
 * in Davies and Taylor's caps.
 *
 * Returns: m/s
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_bubble_rise_speed (const LrgLiquid *self,
                                     gfloat           diameter,
                                     gfloat           gravity);

/**
 * lrg_liquid_bubble_frequency:
 * @self: a liquid
 * @radius: of the bubble in metres
 * @depth: metres below the surface
 *
 * The note of an air bubble (Minnaert 1933), 3.26 kHz for a millimetre in
 * water.
 *
 * Returns: Hz
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_bubble_frequency (const LrgLiquid *self,
                                    gfloat           radius,
                                    gfloat           depth);

/**
 * lrg_liquid_bubble_damping:
 * @self: a liquid
 * @radius: of the bubble in metres
 *
 * How fast the note dies away: its amplitude is exp(-damping t).  Sound sent
 * out and friction in the liquid from theory, heat as a fit that keeps within
 * a tenth or so of van den Doel's 0.13 / r + 0.0072 r^-1.5 (2005) for 0.5 to
 * 10 mm in water.
 *
 * Returns: 1/s
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_bubble_damping (const LrgLiquid *self,
                                  gfloat           radius);

/**
 * lrg_liquid_boil_rate:
 * @self: a liquid
 * @mass: how much of it there is, in kg
 * @temperature: (inout): its temperature in kelvin
 * @power: heat going in, in watts
 * @pressure: of the air above, in pascal
 * @dt: seconds
 *
 * Heats a well mixed body of liquid for @dt.  Up to the boiling point, which
 * follows @pressure by Clausius and Clapeyron, it only warms; the rest makes
 * vapour.
 *
 * Returns: kg of vapour made
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_boil_rate (const LrgLiquid *self,
                             gfloat           mass,
                             gfloat          *temperature,
                             gfloat           power,
                             gfloat           pressure,
                             gfloat           dt);

/**
 * lrg_liquid_critical_heat_flux:
 * @self: a liquid
 * @gravity: m/s2
 *
 * What a hot surface can give a boiling liquid at most before a film of
 * vapour parts them (Zuber 1959), 1.1 MW/m2 for water.
 *
 * Returns: W/m2
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_critical_heat_flux (const LrgLiquid *self,
                                      gfloat           gravity);

typedef struct _LrgLiquidHearing LrgLiquidHearing;

/**
 * LrgLiquidHearing:
 * @sound_speed: m/s where the listener is
 * @impedance: of the liquid, Pa s/m
 * @surface_gain: pressure below the surface for 1 Pa that arrives straight
 *   from the other side: nearly 2 from air into water, 0.0005 out of it
 * @critical_angle: degrees off the vertical beyond which air sound is sent
 *   back whole
 * @ear_gain: (array fixed-size=8): factor on pressure in the octaves from
 *   63 Hz to 8 kHz for what a head under water hears less of a pressure
 * @interaural_delay: largest difference in seconds between the ears
 *
 * Hearing in a liquid, for whatever plays the sound.
 *
 * Since: 0.36
 */
struct _LrgLiquidHearing
{
	gfloat sound_speed;
	gfloat impedance;
	gfloat surface_gain;
	gfloat critical_angle;
	gfloat ear_gain[8];
	gfloat interaural_delay;
};

LRG_AVAILABLE_IN_ALL
GType lrg_liquid_hearing_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIQUID_HEARING (lrg_liquid_hearing_get_type ())

/**
 * lrg_liquid_hearing_copy:
 * @self: (nullable): a #LrgLiquidHearing
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_liquid_hearing_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidHearing * lrg_liquid_hearing_copy (const LrgLiquidHearing *self);

/**
 * lrg_liquid_hearing_free:
 * @self: (transfer full) (nullable): a #LrgLiquidHearing
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_hearing_free (LrgLiquidHearing *self);

/**
 * lrg_liquid_get_hearing:
 * @self: a liquid
 * @source_below: whether the source is in the liquid
 * @listener_below: whether the listener is
 * @out: (out caller-allocates): what the listener hears of it
 *
 * What the surface and the ear do to a sound.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_get_hearing (const LrgLiquid  *self,
                             gboolean          source_below,
                             gboolean          listener_below,
                             LrgLiquidHearing *out);

G_END_DECLS
