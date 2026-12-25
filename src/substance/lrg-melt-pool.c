/* lrg-melt-pool.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A pool is an LrgHeating of a plate that gets wider and as much thinner.  A drop that
 * lies on a floor runs apart as r^8 = 0.894^8 g V^3 t / (3 nu) (Huppert, J. Fluid Mech. 121,
 * 1982), which says for each radius how fast that goes on; never faster than a wave on it,
 * and until its surface holds it, sqrt (2 sigma / (rho g)) deep: that is for a melt that
 * neither wets the floor nor beads on it (90 degrees), a guess for any floor.
 */

#include "config.h"

#include <string.h>

#include "lrg-ageing-private.h"
#include "lrg-ageing-join.h"
#include "lrg-melt-pool.h"

#define GRAVITY (9.80665)
#define FIRST   (1e-4)          /* m2 of the first drop */
#define LAYERS  (12)
#define LASTS   (20.0)          /* s; a guess */

struct _LrgMeltPool
{
	GObject            parent_instance;

	LrgSubstance      *substance;
	LrgAgeingSettings *settings;
	LrgHeating        *heating;
	gdouble            area;
	gdouble            most;
	gdouble            poured;
	gdouble            thin;         /* m, as it stops */
	LrgHeatFace        above;
	LrgHeatFace        below;
	gdouble            lit;          /* s that a drop in flames burns on where it fell */
};

G_DEFINE_FINAL_TYPE (LrgMeltPool, lrg_melt_pool, G_TYPE_OBJECT)

static void
lrg_melt_pool_finalize (GObject *object)
{
	LrgMeltPool *self = LRG_MELT_POOL (object);

	g_clear_object (&self->substance);
	g_clear_object (&self->settings);
	g_clear_object (&self->heating);
	G_OBJECT_CLASS (lrg_melt_pool_parent_class)->finalize (object);
}

static void
lrg_melt_pool_class_init (LrgMeltPoolClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_melt_pool_finalize;
}

static void
lrg_melt_pool_init (LrgMeltPool *self)
{
	self->settings = g_object_ref (lrg_ageing_settings_get_default ());
	lrg_heat_face_init (&self->above, AGEING_ROOM, 8.0);
	lrg_heat_face_init (&self->below, AGEING_ROOM, 50.0);
	self->below.oxygen = 0.0;
	self->area = FIRST;
}

static gdouble
ask (LrgMeltPool *self,
     const gchar *property,
     gdouble      temperature,
     gdouble      otherwise)
{
	return ageing_or (lrg_substance_ask (self->substance, property, temperature, 0.0, 0.0), otherwise);
}

LrgMeltPool *
lrg_melt_pool_new (LrgSubstance *substance,
                   gdouble       most_area)
{
	LrgMeltPool *self;
	gdouble      density;
	gboolean     burns;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (substance), NULL);
	self = g_object_new (LRG_TYPE_MELT_POOL, NULL);
	self->substance = g_object_ref (substance);
	self->most = most_area > 0.0 && isfinite (most_area) ? MAX (most_area, FIRST) : HUGE_VAL;
	/* as lrg_heating_create_melt() has it when it is not known */
	burns = ask (self, "burning-heat", AGEING_ROOM, 0.0) > 0.0;
	density = MAX (ask (self, "melt-density", AGEING_ROOM, 0.88 * ask (self, "density", AGEING_ROOM, 1000.0)), 1.0);
	self->thin = sqrt (2.0 * MAX (ask (self, "melt-tension", AGEING_ROOM, burns ? 0.03 : ask (self, "conductivity", AGEING_ROOM, 1.0) > 6.0 ? 1.0 : 0.3), 1e-3) / (density * GRAVITY));
	return self;
}

void
lrg_melt_pool_set_settings (LrgMeltPool       *self,
                            LrgAgeingSettings *settings)
{
	g_return_if_fail (LRG_IS_MELT_POOL (self));
	g_return_if_fail (settings == NULL || LRG_IS_AGEING_SETTINGS (settings));
	if (settings == NULL)
		settings = lrg_ageing_settings_get_default ();
	g_set_object (&self->settings, settings);
	if (self->heating != NULL)
		lrg_heating_set_settings (self->heating, self->settings);
}

static LrgHeating *
heating_new (LrgMeltPool *self,
             gdouble      deep,
             gdouble      temperature)
{
	/* it has lost its water long ago */
	LrgHeating *heating = _lrg_heating_new_molten (self->substance, deep, temperature, LAYERS);

	lrg_heating_set_settings (heating, self->settings);
	return heating;
}

void
lrg_melt_pool_add (LrgMeltPool *self,
                   gdouble      mass,
                   gdouble      temperature,
                   gboolean     burning)
{
	g_return_if_fail (LRG_IS_MELT_POOL (self));
	if (!(mass > 0.0) || !(mass < 1e12))
		return;
	temperature = ageing_within (ageing_or (temperature, AGEING_ROOM), 1.0, 5000.0);
	if (burning)
		self->lit = LASTS;
	self->poured += mass;
	if (self->heating == NULL)
	{
		const gdouble density = MAX (ask (self, "density", AGEING_ROOM, 1000.0), 0.01);

		/* a drop as high as it is wide */
		self->area = MIN (MAX (cbrt (G_PI) * pow (0.75 * mass / density, 2.0 / 3.0), FIRST), self->most);
		self->heating = heating_new (self, mass / density / self->area, temperature);
		return;
	}
	lrg_heating_add (self->heating, 0, mass / self->area, temperature);
}

void
lrg_melt_pool_set_around (LrgMeltPool       *self,
                          const LrgHeatFace *above,
                          gdouble            floor,
                          gdouble            conducts)
{
	g_return_if_fail (LRG_IS_MELT_POOL (self));
	g_return_if_fail (above != NULL);
	self->above = *above;
	/* it lies: nothing runs off it */
	self->above.fall = 0.0;
	lrg_heat_face_init (&self->below, ageing_within (ageing_or (floor, AGEING_ROOM), 1.0, 5000.0), ageing_within (conducts, 0.0, 1e6));
	self->below.oxygen = 0.0;
}

/* how much wider it is after @dt */
static void
spread (LrgMeltPool *self,
        gdouble      dt)
{
	const gdouble deep = lrg_heating_get_thickness (self->heating);
	const gdouble volume = deep * self->area;
	const gdouble hot = lrg_heating_get_temperature (self->heating, NAN);
	const gdouble density = MAX (ask (self, "melt-density", hot, 1000.0), 1.0);
	const gdouble thick = ageing_within (ask (self, "melt-viscosity", hot, ask (self, "burning-heat", AGEING_ROOM, 0.0) > 0.0 ? 200.0 : 5e-3), 1e-5, 1e15);
	const gdouble factor = pow (0.894, 8.0) * GRAVITY * volume * volume * volume * density / (3.0 * thick);
	const gdouble r = sqrt (self->area / G_PI);
	gdouble       after;

	/* what has set holds it */
	if (!(deep > self->thin) || self->area >= self->most || lrg_heating_get_molten_share (self->heating) < 0.5 || !(factor > 0.0))
		return;
	after = r * pow (1.0 + factor * dt / pow (r, 8.0), 0.125);
	after = MIN (after, r + sqrt (GRAVITY * deep) * dt);
	after = MIN (after * after * G_PI, MIN (volume / self->thin, self->most));
	if (after <= self->area)
		return;
	_lrg_heating_spread (self->heating, after / self->area);
	self->area = after;
}

void
lrg_melt_pool_advance (LrgMeltPool *self,
                       gdouble      dt)
{
	guint i;

	g_return_if_fail (LRG_IS_MELT_POOL (self));
	if (!(dt > 0.0) || !isfinite (dt) || self->heating == NULL)
		return;
	if (!(_lrg_ageing_settings_get_values (self->settings)[SET_HEAT] > 0.0))
		return;
	for (i = 0; dt > 0.0; i++)
	{
		/* it is wide after moments, and what is done in a day need not be seen in all of them */
		const gdouble now = MIN (dt, MAX (0.1 * pow (1.3, (gdouble) MIN (i, 60u)), dt / MAX (200.0 - i, 1.0)));
		LrgHeatFace   above = self->above;

		if (self->lit > 0.0)
		{
			/* the flames of what comes down stand on it */
			above.flame = TRUE;
			above.temperature = MAX (above.temperature, 1150.0);
			above.transfer = MAX (above.transfer, 15.0);
		}
		lrg_heating_set_face (self->heating, 0, &above);
		lrg_heating_set_face (self->heating, 1, &self->below);
		if (lrg_heating_get_thickness (self->heating) > 0.0)
			spread (self, now);
		lrg_heating_advance (self->heating, now);
		self->lit = MAX (self->lit - now, 0.0);
		dt = now < dt ? dt - now : 0.0;
	}
}

LrgHeating *
lrg_melt_pool_get_heating (LrgMeltPool *self)
{
	g_return_val_if_fail (LRG_IS_MELT_POOL (self), NULL);
	return self->heating;
}

gdouble
lrg_melt_pool_get_area (LrgMeltPool *self)
{
	g_return_val_if_fail (LRG_IS_MELT_POOL (self), 0.0);
	return self->heating != NULL ? self->area : 0.0;
}

gdouble
lrg_melt_pool_get_depth (LrgMeltPool *self)
{
	g_return_val_if_fail (LRG_IS_MELT_POOL (self), 0.0);
	return self->heating != NULL ? lrg_heating_get_thickness (self->heating) : 0.0;
}

gdouble
lrg_melt_pool_get_mass (LrgMeltPool *self,
                        gdouble     *out_poured)
{
	LrgHeatBooks b;

	g_return_val_if_fail (LRG_IS_MELT_POOL (self), 0.0);
	if (out_poured != NULL)
		*out_poured = self->poured;
	if (self->heating == NULL)
		return 0.0;
	lrg_heating_get_books (self->heating, &b);
	return self->area * (b.solid + b.char_left + b.ash + b.water);
}

#define SAVED_TYPE "(sddds)"

gchar *
lrg_melt_pool_save (LrgMeltPool *self)
{
	g_autoptr(GVariant) saved = NULL;
	g_autofree gchar   *inside = NULL;

	g_return_val_if_fail (LRG_IS_MELT_POOL (self), NULL);
	inside = self->heating != NULL ? lrg_heating_save (self->heating) : g_strdup ("");
	saved = g_variant_ref_sink (g_variant_new (SAVED_TYPE, "melt-pool-1", self->area, self->poured, self->lit, inside));
	return g_variant_print (saved, TRUE);
}

gboolean
lrg_melt_pool_load (LrgMeltPool *self,
                    const gchar *text)
{
	g_autoptr(GVariant)   saved = NULL;
	g_autoptr(LrgHeating) heating = NULL;
	const gchar          *kind;
	const gchar          *inside;
	gdouble               area, poured, lit;

	g_return_val_if_fail (LRG_IS_MELT_POOL (self), FALSE);
	if (text == NULL)
		return FALSE;
	saved = g_variant_parse (G_VARIANT_TYPE (SAVED_TYPE), text, NULL, NULL, NULL);
	if (saved == NULL)
		return FALSE;
	g_variant_get (saved, "(&sddd&s)", &kind, &area, &poured, &lit, &inside);
	if (strcmp (kind, "melt-pool-1") != 0 || !(area > 0.0 && area < 1e12) || !(poured >= 0.0 && poured < 1e15) || !(lit >= 0.0 && lit <= LASTS))
		return FALSE;
	if (*inside != '\0')
	{
		heating = heating_new (self, 1e-3, 1000.0);
		if (!lrg_heating_load (heating, inside))
			return FALSE;
	}
	g_set_object (&self->heating, heating);
	self->area = area;
	self->poured = poured;
	self->lit = lit;
	return TRUE;
}
