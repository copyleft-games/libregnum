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

static const gchar * const preset_names[] = {
	"water", "sea-water", "honey", "glycerol", "oil", "petrol", "ethanol", "milk", "blood", "mercury", "lava", "crude-oil", NULL
};

/* 20 degrees C; CRC handbook values where there is one, typical ones for what
 * varies (honey, oil, petrol, milk, blood, lava).  Light: pure water after
 * Pope and Fry at 650, 550 and 450 nm, the others by eye. */
static const LrgLiquid presets[] = {
	{ 998.2f, 1.002e-3f, 0.0728f, 1482.0f, 293.15f, 373.15f, 4184.0f, 2.257e6f, 0.598f, 0.598f, 1.333f,
	  { 0.34f, 0.0565f, 0.0092f }, { 0.05f, 0.20f, 0.24f } },
	{ 1024.8f, 1.08e-3f, 0.0735f, 1522.0f, 293.15f, 373.7f, 3993.0f, 2.257e6f, 0.596f, 0.598f, 1.339f,
	  { 0.40f, 0.09f, 0.06f }, { 0.03f, 0.17f, 0.20f } },
	{ 1420.0f, 10.0f, 0.06f, 2030.0f, 293.15f, 390.0f, 2430.0f, 2.257e6f, 0.35f, 0.6f, 1.49f,
	  { 2.0f, 14.0f, 70.0f }, { 0.75f, 0.38f, 0.03f } },
	{ 1261.0f, 1.412f, 0.0634f, 1920.0f, 293.15f, 563.0f, 2430.0f, 0.974e6f, 0.285f, 2.0f, 1.473f,
	  { 0.3f, 0.2f, 0.2f }, { 0.60f, 0.65f, 0.65f } },
	{ 911.0f, 0.084f, 0.032f, 1450.0f, 293.15f, 573.0f, 1970.0f, 2.1e5f, 0.17f, 5.0f, 1.468f,
	  { 1.0f, 3.0f, 25.0f }, { 0.65f, 0.58f, 0.10f } },
	{ 745.0f, 6.0e-4f, 0.0216f, 1250.0f, 293.15f, 368.0f, 2220.0f, 3.49e5f, 0.15f, 3.5f, 1.43f,
	  { 0.3f, 0.4f, 1.2f }, { 0.70f, 0.66f, 0.45f } },
	{ 789.0f, 1.2e-3f, 0.0223f, 1144.0f, 293.15f, 351.4f, 2440.0f, 8.46e5f, 0.17f, 1.6f, 1.361f,
	  { 0.3f, 0.1f, 0.05f }, { 0.55f, 0.62f, 0.65f } },
	{ 1030.0f, 2.0e-3f, 0.047f, 1530.0f, 293.15f, 373.4f, 3930.0f, 2.257e6f, 0.56f, 0.598f, 1.345f,
	  { 400.0f, 420.0f, 460.0f }, { 0.96f, 0.95f, 0.90f } },
	{ 1060.0f, 4.0e-3f, 0.055f, 1570.0f, 293.15f, 373.4f, 3617.0f, 2.257e6f, 0.52f, 0.598f, 1.36f,
	  { 90.0f, 1500.0f, 1500.0f }, { 0.35f, 0.01f, 0.01f } },
	{ 13534.0f, 1.526e-3f, 0.4865f, 1451.0f, 293.15f, 629.9f, 140.0f, 2.95e5f, 8.3f, 3.9f, 1.6f,
	  { 1e6f, 1e6f, 1e6f }, { 0.75f, 0.76f, 0.77f } },
	{ 2650.0f, 100.0f, 0.35f, 2600.0f, 1450.0f, 2500.0f, 1200.0f, 5.0e6f, 1.5f, 0.3f, 1.6f,
	  { 1e3f, 1e4f, 1e5f }, { 1.0f, 0.25f, 0.02f } },
	{ 860.0f, 0.01f, 0.028f, 1370.0f, 293.15f, 500.0f, 1900.0f, 2.5e5f, 0.13f, 4.0f, 1.48f,
	  { 300.0f, 600.0f, 1500.0f }, { 0.03f, 0.02f, 0.01f } },
};

LrgLiquid *
lrg_liquid_new_preset (const gchar *name)
{
	guint i;

	for (i = 0; preset_names[i] != NULL; i++)
	{
		if (g_strcmp0 (name != NULL ? name : "water", preset_names[i]) == 0)
			return lrg_liquid_copy (&presets[i]);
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
	LrgLiquid *self = lrg_liquid_copy (liquid != NULL ? liquid : &presets[0]);
	guint      i;

	for (i = 0; i < G_N_ELEMENTS (limits); i++)
	{
		gfloat *value = (gfloat *) G_STRUCT_MEMBER_P (self, limits[i].offset);

		if (*value >= limits[i].least && *value <= limits[i].most)
			continue;
		g_warning ("LrgLiquid: a %s of %g is none; water's is taken", limits[i].name, *value);
		*value = G_STRUCT_MEMBER (gfloat, &presets[0], limits[i].offset);
	}
	for (i = 0; i < 3; i++)
	{
		if (!(self->absorption[i] >= 0.0f && self->absorption[i] <= 1e9f))
			self->absorption[i] = presets[0].absorption[i];
		if (!isfinite (self->color[i]))
			self->color[i] = presets[0].color[i];
	}
	return self;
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
