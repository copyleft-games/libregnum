/* lrg-swimmer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSwimmer.  Amounts of gas are in litres at 0 degrees and 1013 hPa, dry
 * (STPD), as physiology has them, pressures in the lungs in mmHg; the outside
 * sees SI units only.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-swimmer.h"
#include "lrg-swimmer-private.h"

#define MMHG       (133.322)
#define ATMOSPHERE (101325.0)
#define VAPOUR     (47.0)          /* mmHg of water in the lungs */
/* litres in the lungs (37 degrees, wet) and mmHg to litres STPD */
#define TO_STPD    (1.0 / 863.0)
#define WARM       (310.15)
#define REST_POWER (90.0)          /* W */
#define JOULE_O2   (20900.0)       /* J a litre of oxygen */
#define SKIN       (1.85)          /* m2 */

struct _LrgSwimmer
{
	GObject           parent_instance;

	gdouble           mass;
	gdouble           height;
	gdouble           fat;
	gdouble           cloth;           /* kg */
	gdouble           cloth_air;       /* m3 it can hold */
	gdouble           neoprene;        /* m */
	gdouble           load_mass;
	gdouble           load_volume;
	gdouble           bottle_volume;
	gdouble           bottle_pressure;
	gdouble           bottle_o2;
	gdouble           bottle_he;
	gboolean          fins;
	gdouble           training;

	gdouble           air_pressure;    /* Pa */
	gdouble           air_o2;
	gdouble           water_temperature;

	gfloat            way[3];
	gdouble           effort;
	gboolean          hold;

	/* the body now */
	gdouble           caught;          /* m3 of air in the clothes, at 1013 hPa */
	gdouble           soaked;          /* kg of water they hold */
	gdouble           lung_o2;         /* litres STPD */
	gdouble           lung_co2;
	gdouble           lung_n2;
	gdouble           blood_o2;        /* litres STPD in blood and muscles */
	gdouble           body_co2;        /* litres above what is there at 0 mmHg */
	gdouble           turn;            /* of the breath, 0 to 1 */
	gdouble           held;
	gdouble           shock;           /* of cold water, 0 to 1 */
	gdouble           was_wet;         /* s */
	gdouble           reserve;         /* J beyond what oxygen gives */
	gdouble           faint;           /* s */
	gdouble           core;            /* K; a float would lose the small steps */
	gdouble           phase;
	gdouble           axis[3];         /* where the head points */
	LrgSwimmerState   state;
	LrgDecompression *tissues;
};

G_DEFINE_FINAL_TYPE (LrgSwimmer, lrg_swimmer, G_TYPE_OBJECT)
G_DEFINE_BOXED_TYPE (LrgSwimmerState, lrg_swimmer_state, lrg_swimmer_state_copy, lrg_swimmer_state_free)

GType
lrg_swimmer_stroke_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_SWIMMER_STROKE_DRY, "LRG_SWIMMER_STROKE_DRY", "dry" },
			{ LRG_SWIMMER_STROKE_REST, "LRG_SWIMMER_STROKE_REST", "rest" },
			{ LRG_SWIMMER_STROKE_TREAD, "LRG_SWIMMER_STROKE_TREAD", "tread" },
			{ LRG_SWIMMER_STROKE_CRAWL, "LRG_SWIMMER_STROKE_CRAWL", "crawl" },
			{ LRG_SWIMMER_STROKE_DIVE, "LRG_SWIMMER_STROKE_DIVE", "dive" },
			{ 0, NULL, NULL }
		};
		GType id = g_enum_register_static (g_intern_static_string ("LrgSwimmerStroke"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

LrgSwimmerState *
lrg_swimmer_state_copy (const LrgSwimmerState *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_swimmer_state_free (LrgSwimmerState *self)
{
	g_free (self);
}

/* ==========================================================================
 * Lungs and blood
 * ========================================================================== */

/* What the lungs hold when full, and what is left after breathing out all one
 * can, litres (Quanjer and others 1993, for a man of 35). */
static gdouble
full_lungs (LrgSwimmer *self)
{
	return MAX (7.99 * self->height - 7.08, 2.0);
}

static gdouble
empty_lungs (LrgSwimmer *self)
{
	return MAX (1.31 * self->height - 0.46, 0.6);
}

/* How much of the blood's oxygen is there at @p mmHg (Severinghaus 1979). */
static gdouble
saturation (gdouble p)
{
	p = MAX (p, 0.0);
	return p < 1e-3 ? 0.0 : 1.0 / (1.0 + 23400.0 / (p * p * p + 150.0 * p));
}

/* Litres STPD that blood (two thirds of it in the veins) and muscles hold. */
static gdouble
blood_room (LrgSwimmer *self)
{
	return 0.0135 * self->mass;
}

/* Litres in the lungs at an ambient pressure, wet and warm. */
static gdouble
lung_litres (LrgSwimmer *self,
             gdouble     ambient)
{
	const gdouble dry = MAX (ambient / MMHG - VAPOUR, 10.0);

	return (self->lung_o2 + self->lung_co2 + self->lung_n2) / TO_STPD / dry;
}

/* Lungs and blood come to one pressure of oxygen, and of carbon dioxide. */
static void
exchange (LrgSwimmer *self,
          gdouble     litres,
          gdouble    *p_o2,
          gdouble    *p_co2)
{
	const gdouble room = blood_room (self);
	const gdouble all = self->lung_o2 + self->blood_o2;
	const gdouble store = 0.0006 * self->mass;     /* litres of CO2 a mmHg, of what is quick to change */
	gdouble       lo = 0.0;
	gdouble       hi = 3000.0;
	guint         i;

	for (i = 0; i < 32; i++)
	{
		const gdouble p = 0.5 * (lo + hi);

		if (litres * p * TO_STPD + room * saturation (p) > all)
			hi = p;
		else
			lo = p;
	}
	*p_o2 = 0.5 * (lo + hi);
	self->lung_o2 = MIN (litres * *p_o2 * TO_STPD, all);
	self->blood_o2 = all - self->lung_o2;
	{
		const gdouble co2 = self->lung_co2 + self->body_co2;

		*p_co2 = co2 / (store + litres * TO_STPD);
		self->lung_co2 = litres * *p_co2 * TO_STPD;
		self->body_co2 = co2 - self->lung_co2;
	}
}

/* Breathes in @litres (as large as they are at @ambient) of a gas. */
static void
breathe_in (LrgSwimmer *self,
            gdouble     litres,
            gdouble     ambient,
            gdouble     o2)
{
	const gdouble amount = litres * MAX (ambient / MMHG - VAPOUR, 0.0) * TO_STPD;

	self->lung_o2 += amount * o2;
	self->lung_n2 += amount * (1.0 - o2);
}

static void
breathe_out (LrgSwimmer *self,
             gdouble     litres,
             gdouble     ambient)
{
	const gdouble there = lung_litres (self, ambient);
	const gdouble keep = there > 1e-6 ? CLAMP (1.0 - litres / there, 0.0, 1.0) : 1.0;

	self->lung_o2 *= keep;
	self->lung_co2 *= keep;
	self->lung_n2 *= keep;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_swimmer_finalize (GObject *object)
{
	g_clear_object (&LRG_SWIMMER (object)->tissues);
	G_OBJECT_CLASS (lrg_swimmer_parent_class)->finalize (object);
}

static void
lrg_swimmer_class_init (LrgSwimmerClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_swimmer_finalize;
}

static void
lrg_swimmer_init (LrgSwimmer *self)
{
	self->mass = 75.0;
	self->height = 1.78;
	self->fat = 0.18;
	self->bottle_o2 = 0.21;
	self->air_pressure = ATMOSPHERE;
	self->air_o2 = 0.2095;
	self->water_temperature = 288.15;
	self->axis[1] = 1.0;
	self->tissues = lrg_decompression_new ();
}

LrgSwimmer *
lrg_swimmer_new (gfloat mass,
                 gfloat height,
                 gfloat fat)
{
	LrgSwimmer *self = g_object_new (LRG_TYPE_SWIMMER, NULL);

	self->mass = isfinite (mass) ? CLAMP (mass, 10.0f, 300.0f) : 75.0f;
	self->height = isfinite (height) ? CLAMP (height, 0.8f, 2.4f) : 1.78f;
	self->fat = isfinite (fat) ? CLAMP (fat, 0.03f, 0.6f) : 0.18f;
	lrg_swimmer_recover (self);
	return self;
}

void
lrg_swimmer_recover (LrgSwimmer *self)
{
	const gdouble litres = LRG_IS_SWIMMER (self) ? 0.45 * full_lungs (self) : 0.0;

	g_return_if_fail (LRG_IS_SWIMMER (self));
	memset (&self->state, 0, sizeof self->state);
	self->lung_o2 = litres * 104.0 * TO_STPD;
	self->lung_co2 = litres * 40.0 * TO_STPD;
	self->lung_n2 = litres * (self->air_pressure / MMHG - VAPOUR - 144.0) * TO_STPD;
	self->blood_o2 = blood_room (self) * saturation (104.0);
	self->body_co2 = 0.0006 * self->mass * 40.0;
	self->reserve = 60000.0;
	self->caught = self->cloth_air;
	self->soaked = 0.0;
	self->held = self->shock = self->was_wet = self->faint = 0.0;
	self->core = WARM;
	self->state.core = (gfloat) WARM;
	self->state.oxygen = (gfloat) saturation (104.0);
	self->state.carbon_dioxide = (gfloat) (40.0 * MMHG);
	self->state.strength = 1.0f;
	self->state.power = REST_POWER;
	self->state.lungs = (gfloat) (litres * 1e-3);
	self->state.bottle = (gfloat) self->bottle_pressure;
	self->state.pitch = (gfloat) G_PI_2;
	self->state.conscious = TRUE;
}

void
lrg_swimmer_set_clothes (LrgSwimmer *self,
                         gfloat      mass,
                         gfloat      air,
                         gfloat      neoprene)
{
	g_return_if_fail (LRG_IS_SWIMMER (self));
	self->cloth = isfinite (mass) ? CLAMP (mass, 0.0f, 50.0f) : 0.0f;
	self->cloth_air = isfinite (air) ? CLAMP (air, 0.0f, 0.1f) : 0.0f;
	self->neoprene = isfinite (neoprene) ? CLAMP (neoprene, 0.0f, 0.03f) : 0.0f;
	self->caught = self->cloth_air;
}

void
lrg_swimmer_set_load (LrgSwimmer *self,
                      gfloat      mass,
                      gfloat      volume)
{
	g_return_if_fail (LRG_IS_SWIMMER (self));
	self->load_mass = isfinite (mass) ? CLAMP (mass, 0.0f, 500.0f) : 0.0f;
	self->load_volume = isfinite (volume) ? CLAMP (volume, 0.0f, 0.5f) : 0.0f;
}

void
lrg_swimmer_set_bottle (LrgSwimmer *self,
                        gfloat      volume,
                        gfloat      pressure,
                        gfloat      oxygen,
                        gfloat      helium)
{
	g_return_if_fail (LRG_IS_SWIMMER (self));
	self->bottle_volume = isfinite (volume) ? CLAMP (volume, 0.0f, 1.0f) : 0.0f;
	self->bottle_pressure = isfinite (pressure) ? CLAMP (pressure, 0.0f, 1e8f) : 0.0f;
	self->bottle_o2 = isfinite (oxygen) ? CLAMP (oxygen, 0.0f, 1.0f) : 0.21f;
	self->bottle_he = isfinite (helium) ? CLAMP (helium, 0.0f, 1.0f - (gfloat) self->bottle_o2) : 0.0f;
	self->state.bottle = (gfloat) self->bottle_pressure;
}

void
lrg_swimmer_set_fins (LrgSwimmer *self,
                      gboolean    fins)
{
	g_return_if_fail (LRG_IS_SWIMMER (self));
	self->fins = fins != FALSE;
}

void
lrg_swimmer_set_training (LrgSwimmer *self,
                          gfloat      training)
{
	g_return_if_fail (LRG_IS_SWIMMER (self));
	self->training = isfinite (training) ? CLAMP (training, 0.0f, 1.0f) : 0.0f;
}

void
lrg_swimmer_set_surroundings (LrgSwimmer *self,
                              gfloat      pressure,
                              gfloat      oxygen,
                              gfloat      water)
{
	g_return_if_fail (LRG_IS_SWIMMER (self));
	self->air_pressure = isfinite (pressure) ? CLAMP (pressure, 1e3f, 1e7f) : ATMOSPHERE;
	self->air_o2 = isfinite (oxygen) ? CLAMP (oxygen, 0.0f, 1.0f) : 0.2095f;
	self->water_temperature = isfinite (water) ? CLAMP (water, 250.0f, 400.0f) : 288.15f;
}

void
lrg_swimmer_steer (LrgSwimmer   *self,
                   const gfloat *way,
                   gfloat        effort,
                   gboolean      hold)
{
	gfloat len;
	guint  k;

	g_return_if_fail (LRG_IS_SWIMMER (self));
	g_return_if_fail (way != NULL);
	len = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
	for (k = 0; k < 3; k++)
		self->way[k] = isfinite (len) && len > 1e-4f ? way[k] / len : 0.0f;
	self->effort = isfinite (effort) ? CLAMP (effort, 0.0f, 1.0f) : 0.0f;
	self->hold = hold != FALSE;
}

gfloat
lrg_swimmer_get_mass (LrgSwimmer *self)
{
	g_return_val_if_fail (LRG_IS_SWIMMER (self), 0.0f);
	/* neoprene: 0.18 kg a litre of foam, with the skin on it */
	return (gfloat) (self->mass + self->cloth + self->soaked + self->load_mass + self->neoprene * SKIN * 250.0);
}

gfloat
lrg_swimmer_get_height (LrgSwimmer *self)
{
	g_return_val_if_fail (LRG_IS_SWIMMER (self), 0.0f);
	return (gfloat) self->height;
}

/* ==========================================================================
 * A step
 * ========================================================================== */

/* m3 of body, lungs, suit, clothes and load at a pressure. */
static gdouble
find_volume (LrgSwimmer *self,
             gdouble     ambient)
{
	/* Siri 1956: density of a body without its lungs, from its fat */
	const gdouble density = 495.0 / (100.0 * self->fat + 450.0) * 1000.0;
	const gdouble squeeze = ATMOSPHERE / ambient;

	return self->mass / density + lung_litres (self, ambient) * 1e-3 + self->cloth / 1500.0 + self->soaked / 1000.0 + self->caught * squeeze +
	       self->load_volume + self->neoprene * SKIN * (0.35 + 0.65 * squeeze);
}

/* Breath, blood and what they do to the head, over @dt. */
static void
live (LrgSwimmer *self,
      gdouble     ambient,
      gboolean    in_air,
      gdouble     dt)
{
	LrgSwimmerState *s = &self->state;
	const gdouble    full = full_lungs (self);
	const gdouble    empty = empty_lungs (self);
	const gboolean   bottle = self->bottle_volume > 0.0 && self->bottle_pressure > ambient + 1e5;
	const gboolean   can = in_air || bottle;
	const gdouble    o2 = in_air && !bottle ? self->air_o2 : self->bottle_o2;
	gdouble          litres = lung_litres (self, ambient);
	gdouble          use = s->power / JOULE_O2 * dt;      /* litres of oxygen */
	gdouble          p_o2, p_co2;
	gdouble          breath = 0.0;

	/* a held breath slows the heart (Schagatay 2009: a tenth to a third) */
	if (self->held > 15.0)
		use *= 1.0 - (0.12 + 0.18 * self->training) * MIN ((self->held - 15.0) / 30.0, 1.0);
	{
		const gdouble from_blood = MIN (use, self->blood_o2 + self->lung_o2);

		self->blood_o2 -= from_blood;
		if (self->blood_o2 < 0.0)
		{
			self->lung_o2 += self->blood_o2;
			self->blood_o2 = 0.0;
		}
		self->body_co2 += 0.85 * from_blood;
	}
	exchange (self, litres, &p_o2, &p_co2);

	/* what makes one breathe: carbon dioxide and work */
	if (can && s->water < 5e-4f)
	{
		const gdouble litres_a_minute = CLAMP (6.0 + 25.0 * (s->power - REST_POWER) / JOULE_O2 * 60.0 + 2.5 * MAX (p_co2 - 40.0, 0.0) + 40.0 * self->shock, 5.0, 140.0);
		const gdouble rate = CLAMP (11.0 + 0.28 * litres_a_minute, 12.0, 48.0) / 60.0;
		const gdouble deep = MIN (litres_a_minute / 60.0 / rate, 0.6 * full);

		if (self->hold && s->conscious && s->urge < 1.6f)
		{
			/* one deep breath first, in air */
			if (in_air && litres < 0.95 * full && self->held < 3.0)
			{
				breath = MIN (3.5 * dt, 0.95 * full - litres);
				breathe_in (self, breath, ambient, o2);
			}
			self->held += dt;
		}
		else
		{
			const gdouble before = self->turn;

			self->held = 0.0;
			self->turn = fmod (self->turn + rate * dt, 1.0);
			if (self->turn < 0.4)
			{
				const gdouble want = 0.38 * full + deep * 0.5 * (1.0 - cos (G_PI * self->turn / 0.4));

				if (before > self->turn || before < 0.4)
					breath = CLAMP (want - litres, 0.0, 12.0 * dt);
				breathe_in (self, breath, ambient, o2);
				if (bottle && !(in_air && self->bottle_pressure <= 0.0))
					self->bottle_pressure = MAX (self->bottle_pressure - breath * 1e-3 * ambient / self->bottle_volume, 0.0);
			}
			else
			{
				const gdouble want = 0.38 * full + deep * 0.5 * (1.0 + cos (G_PI * (self->turn - 0.4) / 0.6));

				breath = -CLAMP (litres - want, 0.0, 12.0 * dt);
				breathe_out (self, -breath, ambient);
			}
		}
	}
	else
	{
		self->held += dt;
		/* Who can bear it no longer breathes whatever there is.  Who has fainted
		 * does so after a while too. */
		if (s->submerged > 0.5f && !can && (s->urge >= 2.0f || self->faint > 20.0) && s->water < 0.003f)
		{
			s->water += (gfloat) (0.001 * dt);
			breathe_out (self, 1.0 * dt, ambient);
			breath = -1.0 * dt;
		}
	}
	/* on the way up the breath grows: what has no room goes out */
	litres = lung_litres (self, ambient);
	if (litres > full)
	{
		breath -= litres - full;
		breathe_out (self, litres - full, ambient);
	}
	(void) empty;
	s->lungs = (gfloat) (lung_litres (self, ambient) * 1e-3);
	s->breath = (gfloat) (breath * 1e-3 / dt);
	s->bubbles = !in_air && breath < 0.0 ? -s->breath : 0.0f;
	/* water in the lungs lets less of the oxygen through */
	s->oxygen = (gfloat) (saturation (p_o2) * (1.0 - 0.7 * MIN (s->water / 0.002, 1.0)));
	s->carbon_dioxide = (gfloat) (p_co2 * MMHG);
	{
		/* The veins bring 5 mmHg more in the first half minute.  At rest most
		 * people breathe again at about 50 mmHg (Lin and others 1974); training
		 * moves that, cold water takes it away (Tipton 1989). */
		const gdouble felt = p_co2 + (self->held > 0.0 ? 5.0 * (1.0 - exp (-self->held / 20.0)) : 0.0);
		const gdouble limit = 10.0 + 10.0 * self->training;
		const gdouble air = CLAMP ((60.0 - p_o2) / 30.0, 0.0, 1.0);

		s->urge = (gfloat) CLAMP ((felt - 40.0) / limit * (1.0 + 4.0 * self->shock) + 0.4 * air + (self->held > 0.0 ? 1.2 * self->shock : 0.0), 0.0, 3.0);
	}
	s->held = (gfloat) self->held;
	s->bottle = (gfloat) self->bottle_pressure;

	/* below half of the oxygen the head goes dark in seconds */
	if (s->oxygen < 0.5f || s->core < 303.15f)
		self->faint += dt * (s->core < 303.15f ? 1.0 : (0.5 - s->oxygen) * 10.0 + 0.3);
	else
		self->faint = MAX (self->faint - 0.25 * dt, 0.0);
	if (self->faint > 2.0)
	{
		s->conscious = FALSE;
		self->faint = MIN (self->faint, 600.0);
	}
	else if (self->faint <= 0.0 && s->oxygen > 0.8f && s->core > 304.15f && s->water < 1e-3f)
		s->conscious = TRUE;
	/* out of the water it is coughed up */
	if (in_air && s->water > 0.0f)
		s->water = MAX (s->water - (gfloat) (1e-4 * dt), 0.0f);
}

/* Warmth.  Hayward and others 1975: in light clothes, holding still, the inside
 * cools by 0.0785 - 0.0034 T degrees a minute in water of T: that is 14.7 W a
 * degree against 204 W the body makes when it shivers. */
static void
cool (LrgSwimmer *self,
      gdouble     ambient,
      gdouble     dt)
{
	LrgSwimmerState *s = &self->state;
	const gdouble    hold = 3470.0 * self->mass;      /* J a degree */
	const gdouble    out = self->core - self->water_temperature;
	const gdouble    size = pow (self->mass / 75.0, 0.67);
	gdouble          g = 14.7 * size;
	gdouble          made;

	if (s->submerged < 0.05f)
	{
		/* out of the water one gets warm again, a degree or so an hour */
		self->core += ((WARM - self->core) * -expm1 (-dt / 5400.0));
		self->shock = 0.0;
		return;
	}
	if (self->neoprene > 0.0)
		g = 1.0 / (1.0 / g + self->neoprene * (0.35 + 0.65 * ATMOSPHERE / ambient) / (0.054 * SKIN * size));
	/* who moves stirs the water at the skin: a third more is lost */
	g *= (0.25 + 0.75 * MIN (s->submerged / 0.93, 1.0)) * (1.0 + 0.35 * CLAMP ((s->power - 200.0) / 400.0, 0.0, 1.0));
	made = MAX (0.8 * s->power, MIN (REST_POWER + MAX (out - 9.0, 0.0) * 23.0, 204.0 * size));
	if (self->core > WARM - 0.01 && made > g * out)
		return;          /* what is too much goes off through the skin */
	self->core += ((made - g * out) * dt / hold);
	self->core = MIN (self->core, WARM);
}

void
lrg_swimmer_advance (LrgSwimmer            *self,
                     const LrgLiquidSample *water,
                     const gfloat          *position,
                     const gfloat          *velocity,
                     gfloat                 gravity,
                     gfloat                 dt,
                     gfloat                *out_force)
{
	LrgSwimmerState *s;
	const gdouble    lean = 0.28;          /* m from front to back */
	gdouble          want[3] = { 0.0, 0.0, 0.0 };
	gdouble          rel[3];
	gdouble          thrust[3] = { 0.0, 0.0, 0.0 };
	gdouble          extent;
	gdouble          surface;
	gdouble          deep;                 /* of the middle */
	gdouble          mouth;
	gdouble          ambient;
	gdouble          volume;
	gdouble          mass;
	gdouble          density;
	gdouble          wet;
	gdouble          along;
	gdouble          speed;
	gdouble          power = REST_POWER;
	gdouble          can;
	gboolean         in_air;
	gboolean         go;
	guint            k;

	g_return_if_fail (LRG_IS_SWIMMER (self));
	g_return_if_fail (position != NULL && velocity != NULL && out_force != NULL);
	out_force[0] = out_force[1] = out_force[2] = 0.0f;
	if (!(dt > 0.0f) || !isfinite (dt) || !(fabsf (position[1]) < 1e6f) || !(fabsf (velocity[0]) < 1e4f) || !(fabsf (velocity[1]) < 1e4f) ||
	    !(fabsf (velocity[2]) < 1e4f))
		return;
	dt = MIN (dt, 0.25f);
	gravity = isfinite (gravity) ? CLAMP (gravity, 0.0f, 100.0f) : 9.81f;
	s = &self->state;

	surface = water != NULL && fabsf (water->surface) < 1e6f ? water->surface : position[1] - 100.0;
	density = water != NULL && isfinite (water->density) ? CLAMP (water->density, 1.0f, 3e4f) : 1.2;
	extent = fabs (self->axis[1]) * self->height + sqrt (MAX (1.0 - self->axis[1] * self->axis[1], 0.0)) * lean;
	deep = surface - position[1];
	wet = CLAMP (deep / extent + 0.5, 0.0, 1.0);
	if (self->axis[1] > 0.0)
	{
		/* head and neck are the thinner end: the top 15 % of the height have
		 * half of their share of the volume */
		const gdouble out = 1.0 - wet;
		const gdouble thin = out < 0.15 ? 0.5 * out : 0.075 + (out - 0.15) * 0.925 / 0.85;

		wet = 1.0 - (out + (CLAMP (thin, 0.0, 1.0) - out) * self->axis[1]);
	}
	s->submerged = (gfloat) wet;
	/* the mouth is a tenth of the height below the crown; who lies turns the
	 * head to breathe */
	mouth = deep - self->axis[1] * (0.5 - 0.09) * self->height;
	if (s->stroke == LRG_SWIMMER_STROKE_CRAWL)
		mouth -= 0.22;
	s->depth = (gfloat) mouth;
	in_air = mouth < 0.0;
	ambient = self->air_pressure + density * gravity * MAX (deep - self->axis[1] * 0.2 * self->height, 0.0);

	/* cold water makes one gasp, for a minute or two (Tipton 1989) */
	if (wet > 0.4 && self->was_wet < 1.0)
		self->shock = MAX (self->shock, CLAMP ((293.15 - self->water_temperature) / 15.0, 0.0, 1.0) * (self->neoprene > 0.0 ? 0.3 : 1.0));
	self->was_wet = wet > 0.4 ? MIN (self->was_wet + dt, 1e6) : MAX (self->was_wet - 0.1 * dt, 0.0);
	self->shock *= exp (-dt / 45.0);

	/* clothes: air goes out, water in; in the air it drips off again */
	if (wet > 0.3)
	{
		self->caught += (self->cloth_air * (1.0 - wet) * 0.3 - self->caught) * -expm1 (-dt / 50.0);
		self->soaked += (1.8 * self->cloth - self->soaked) * -expm1 (-dt / 8.0);
	}
	else
	{
		self->caught += (self->cloth_air - self->caught) * -expm1 (-dt / 20.0);
		self->soaked += (0.7 * self->cloth - self->soaked) * -expm1 (-dt / 60.0) * (self->soaked > 0.7 * self->cloth ? 1.0 : 0.0);
	}

	live (self, ambient, in_air, dt);
	cool (self, ambient, dt);
	s->core = (gfloat) self->core;
	lrg_decompression_advance (self->tissues, ambient, self->bottle_volume > 0.0 && !in_air ? self->bottle_o2 : self->air_o2,
	                           self->bottle_volume > 0.0 && !in_air ? self->bottle_he : 0.0, dt);

	/* what is left of the strength: warmth (below 33 degrees nobody swims),
	 * oxygen, and what was spent */
	can = CLAMP ((s->core - 305.65) / 3.5, 0.15, 1.0) * CLAMP ((s->oxygen - 0.45) / 0.35, 0.2, 1.0) * (self->reserve > 0.0 ? 1.0 : 0.65);
	if (!s->conscious)
		can = 0.0;
	s->strength = (gfloat) can;

	volume = find_volume (self, ambient);
	mass = lrg_swimmer_get_mass (self);
	s->lift = (gfloat) ((density * volume - mass) * gravity);
	for (k = 0; k < 3; k++)
		rel[k] = velocity[k] - (water != NULL && isfinite (water->velocity[k]) ? CLAMP (water->velocity[k], -100.0f, 100.0f) : 0.0f);
	speed = sqrt (rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);
	go = self->effort > 0.01 && (self->way[0] != 0.0f || self->way[1] != 0.0f || self->way[2] != 0.0f) && can > 0.0;

	if (wet < 0.12)
	{
		s->stroke = LRG_SWIMMER_STROKE_DRY;
		want[1] = 1.0;
	}
	else if (can <= 0.0)
	{
		/* who has fainted hangs in the water */
		s->stroke = LRG_SWIMMER_STROKE_REST;
		want[0] = 0.8 * self->axis[0];
		want[1] = 0.5;
		want[2] = 0.8 * self->axis[2];
	}
	else
	{
		/* What the body turns over at most: 43 ml of oxygen a minute and
		 * kilogram, and half as much again from what is in the muscles. */
		const gdouble most = 0.043 * self->mass / 60.0 * JOULE_O2 * (1.0 + 0.35 * self->training) * can;
		const gboolean top = deep < 0.45 * self->height + 0.15 && !(self->way[1] < -0.35f && go) && !self->hold;

		/* who does not want to be below comes up for air */
		if (!top && !self->hold && self->way[1] > -0.35f && !(self->bottle_volume > 0.0 && self->bottle_pressure > ambient + 1e5))
		{
			gfloat len;

			if (!go)
			{
				self->way[0] = self->way[2] = 0.0f;
				self->effort = 0.5;
			}
			self->way[1] = MAX (self->way[1], go ? 0.6f : 1.0f);
			len = sqrtf (self->way[0] * self->way[0] + self->way[1] * self->way[1] + self->way[2] * self->way[2]);
			for (k = 0; k < 3; k++)
				self->way[k] /= len;
			go = TRUE;
		}
		if (go)
		{
			/* the share of it that pushes: 4 to 7 % for arms and legs
			 * (Toussaint 1990), half as much again with fins (Zamparo 2002) */
			const gdouble share = (0.05 + 0.02 * self->training) * (self->fins ? 1.6 : 1.0);
			const gdouble spent = self->effort * most * 1.2;
			const gdouble at = MAX (rel[0] * self->way[0] + rel[1] * self->way[1] + rel[2] * self->way[2], 0.35);
			gdouble       push = share * spent / at;
			gdouble       pulse;

			/* one push is not like the next: arms and legs take turns */
			pulse = 1.0 + (top ? 0.3 : 0.7) * cos (2.0 * G_PI * self->phase);
			push = MIN (push, 160.0) * pulse;
			for (k = 0; k < 3; k++)
				thrust[k] = push * self->way[k];
			power += spent;
			for (k = 0; k < 3; k++)
				want[k] = self->way[k];
			if (top)
				want[1] = 0.12;
			s->stroke = top ? LRG_SWIMMER_STROKE_CRAWL : LRG_SWIMMER_STROKE_DIVE;
			self->phase = fmod (self->phase + dt * (0.35 + 0.65 * self->effort) * (top ? 1.0 : 0.8), 1.0);
		}
		else
		{
			s->stroke = top ? LRG_SWIMMER_STROKE_TREAD : LRG_SWIMMER_STROKE_REST;
			want[1] = 1.0;
			self->phase = fmod (self->phase + 0.7 * dt, 1.0);
		}
		if (top)
		{
			/* holds the mouth a hand above the water, as far as the legs do */
			const gdouble lie = s->stroke == LRG_SWIMMER_STROKE_CRAWL ? 0.05 : 0.10;
			const gdouble need = (mass - density * volume * wet) * gravity + 900.0 * (mouth + lie) - 260.0 * rel[1];
			const gdouble up = CLAMP (need, 0.0, (self->fins ? 160.0 : 110.0) * can);

			thrust[1] += up;
			power += 11.0 * up;
		}
	}
	/* what oxygen cannot give comes from a store that takes minutes to fill */
	{
		const gdouble steady = 0.80 * 0.043 * self->mass / 60.0 * JOULE_O2 * (1.0 + 0.35 * self->training);

		self->reserve = CLAMP (self->reserve + (power > steady ? steady - power : 0.4 * (steady - power)) * dt, 0.0, 60000.0);
	}
	s->power += (gfloat) ((power - s->power) * -expm1 (-dt / 4.0));
	s->phase = (gfloat) self->phase;

	/* the body turns to where it goes */
	{
		const gdouble turn = -expm1 (-dt * 2.5);
		gdouble       len = sqrt (want[0] * want[0] + want[1] * want[1] + want[2] * want[2]);
		gdouble       all = 0.0;

		for (k = 0; k < 3; k++)
		{
			self->axis[k] += (want[k] / MAX (len, 1e-6) - self->axis[k]) * turn;
			all += self->axis[k] * self->axis[k];
		}
		all = sqrt (all);
		/* from standing to head down through lying */
		if (all < 0.1)
		{
			self->axis[0] = 0.7;
			self->axis[1] = 0.0;
			self->axis[2] = 0.7;
			all = 0.99;
		}
		for (k = 0; k < 3; k++)
			self->axis[k] /= all;
		s->pitch = (gfloat) asin (CLAMP (self->axis[1], -1.0, 1.0));
	}
	if (wet <= 0.0)
		return;

	/* Forces.  Along the body 27.5 N at 1 m/s are lost (towed swimmers: 110 N at
	 * 2 m/s is what five studies agree on), across it a cylinder's drag on 0.65 m2; loose clothes
	 * and load make it more.  Solved for the end of the step. */
	along = rel[0] * self->axis[0] + rel[1] * self->axis[1] + rel[2] * self->axis[2];
	{
		const gdouble size = pow (self->mass / 75.0, 0.67);
		const gdouble extra = 1.0 + 0.06 * MIN (self->cloth, 10.0) + 0.02 * MIN (self->load_mass, 40.0) + (self->bottle_volume > 0.0 ? 0.35 : 0.0);
		const gdouble across = 0.5 * density * 1.0 * 0.65 * size * wet;
		/* nobody holds limp arms and legs in line: such a body has no way along
		 * which it is easy to pull, or it would glide off like a wing */
		const gdouble lengthwise = can <= 0.0 ? across
		                                      : 27.5 / 1000.0 * density * size * extra * (s->stroke == LRG_SWIMMER_STROKE_CRAWL ? 1.1 : 1.0) * wet;
		const gdouble displaced = density * volume * wet;

		for (k = 0; k < 3; k++)
		{
			const gdouble part = self->axis[k] * self->axis[k];
			const gdouble off = rel[k] - along * self->axis[k];
			/* water that goes along: a tenth lengthwise, all of it across */
			const gdouble added = displaced * (0.1 * part + 0.9 * (1.0 - part));
			const gdouble slope = 2.0 * speed * (lengthwise * part + across * (1.0 - part));
			const gdouble carried = water != NULL && isfinite (water->acceleration[k]) ? CLAMP (water->acceleration[k], -20.0f, 20.0f) : 0.0;
			gdouble       f = thrust[k] - speed * (lengthwise * along * self->axis[k] + across * off) + (displaced + added) * carried;
			gdouble       stiff = 0.0;
			gdouble       a;

			if (k == 1)
			{
				f += displaced * gravity - mass * gravity;
				if (wet > 0.0 && wet < 1.0)
					stiff = density * volume / extent * gravity;
			}
			a = f / (mass + added + dt * slope + dt * dt * stiff);
			out_force[k] = (gfloat) (mass * a + (k == 1 ? mass * gravity : 0.0));
		}
	}
}

void
lrg_swimmer_get_state (LrgSwimmer      *self,
                       LrgSwimmerState *out)
{
	g_return_if_fail (LRG_IS_SWIMMER (self));
	g_return_if_fail (out != NULL);
	*out = self->state;
}

LrgDecompression *
lrg_swimmer_get_decompression (LrgSwimmer *self)
{
	g_return_val_if_fail (LRG_IS_SWIMMER (self), NULL);
	return self->tissues;
}

void
_lrg_swimmer_get_axis (LrgSwimmer *self,
                       gfloat     *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = (gfloat) self->axis[k];
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

#define N_SAVED (21 + 2 * LRG_DECOMPRESSION_TISSUES)

static void
pack (LrgSwimmer *self,
      gdouble    *v,
      gboolean    in)
{
	gdouble *fields[] = { &self->caught, &self->soaked, &self->lung_o2, &self->lung_co2, &self->lung_n2, &self->blood_o2, &self->body_co2,
		                  &self->turn, &self->held, &self->shock, &self->was_wet, &self->reserve, &self->faint, &self->phase, &self->axis[0],
		                  &self->axis[1], &self->axis[2], &self->bottle_pressure };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		if (in)
			*fields[i] = v[i];
		else
			v[i] = *fields[i];
	if (in)
	{
		self->core = v[i];
		self->state.core = (gfloat) v[i];
		self->state.water = (gfloat) v[i + 1];
		self->state.conscious = v[i + 2] != 0.0;
	}
	else
	{
		v[i] = self->core;
		v[i + 1] = self->state.water;
		v[i + 2] = self->state.conscious ? 1.0 : 0.0;
	}
	for (i = 0; i < LRG_DECOMPRESSION_TISSUES; i++)
		if (in)
			lrg_decompression_set_tissue (self->tissues, i, v[21 + 2 * i], v[22 + 2 * i]);
		else
			lrg_decompression_get_tissue (self->tissues, i, &v[21 + 2 * i], &v[22 + 2 * i]);
}

gchar *
_lrg_swimmer_to_text (LrgSwimmer *self)
{
	GString *text = g_string_new ("swimmer1");
	gdouble  v[N_SAVED];
	gchar    number[G_ASCII_DTOSTR_BUF_SIZE];
	guint    i;

	pack (self, v, FALSE);
	for (i = 0; i < N_SAVED; i++)
		g_string_append_printf (text, " %s", g_ascii_dtostr (number, sizeof number, v[i]));
	return g_string_free (text, FALSE);
}

gboolean
_lrg_swimmer_from_text (LrgSwimmer  *self,
                        const gchar *text)
{
	g_auto(GStrv) parts = g_strsplit (text, " ", -1);
	gdouble       v[N_SAVED];
	guint         i;

	if (g_strv_length (parts) != N_SAVED + 1 || strcmp (parts[0], "swimmer1") != 0)
		return FALSE;
	for (i = 0; i < N_SAVED; i++)
	{
		v[i] = g_ascii_strtod (parts[i + 1], NULL);
		if (!isfinite (v[i]) || fabs (v[i]) > 1e9 || ((i < 14 || i > 16) && v[i] < 0.0))
			return FALSE;
	}
	if (v[2] + v[3] + v[4] > 1e3 || v[5] > 100.0 || fabs (hypot (hypot (v[14], v[15]), v[16]) - 1.0) > 0.01 || v[18] < 250.0 || v[18] > 320.0)
		return FALSE;
	pack (self, v, TRUE);
	return TRUE;
}
