/* lrg-coat-water.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCoatWater.  The laws are in lrg-coat-law.c; here is where the water is.  Each spot
 * keeps what is in the fibres, what is between them, and what is left of its grease;
 * the spots lie as those of an LrgCondition do, and hand water down to each other.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-coat-water.h"
#include "lrg-coat-private.h"
#include "lrg-condition-private.h"
#include "lrg-substance-parts.h"
#include "../core/lrg-detmath-private.h"
#include "../core/lrg-math3d.h"

#define WATER_DENSITY  (998.0)
#define WATER_THICK    (1.0e-3)    /* Pa s */
#define AIR_PRESSURE   (101325.0)
#define AIR_THICK      (2.5e-5)    /* m2/s, of vapour in air at 20 C */
#define LONGEST_STEP   (0.1)       /* s, while water runs */
#define MOST_STEPS     (64)
#define RAIN_SPEED     (6.0)       /* m/s, drops of 2 mm (Gunn and Kinzer 1949, from memory) */
#define SAVED          "LrgCoat1"

typedef enum
{
	K_PACKING,
	K_DRIPS,
	K_RUNS,
	K_LETS_GO,
	K_FALLS,
	K_RISES,
	K_OIL_FOULS,
	K_OIL_OPENS,
	K_RINSES,
	K_DARKER,
	K_OPENS,
	K_SKIN,
	N_K
} CoatK;

static const struct
{
	const gchar *name;
	const gchar *unit;
	gdouble      value;
	gdouble      low;
	gdouble      high;
	const gchar *meaning;
} constants[N_K] = {
	{ "packing", "1", 0.6, 0.05, 0.95, "share of a wet lock that is hair; the rest is water that no dripping gets out (a guess: 0.91 for straight ones in the best order)" },
	{ "drips-in", "s", 2.0, 0.01, 1e4, "in which two thirds of what is too much drip from the tips (a guess)" },
	{ "runs", "m/s", 0.05, 1e-6, 100.0, "how fast what is too much runs down in it (a guess; a film of 0.2 mm on a wall runs 0.13, Nusselt)" },
	{ "lets-go", "s", 3.0, 0.01, 1e4, "in which a coat that repels drives two thirds of the water out again (a guess)" },
	{ "falls-in", "s", 0.5, 0.001, 1e6, "in which it falls together when it gets wet (a guess)" },
	{ "stands-up-in", "s", 120.0, 0.001, 1e9, "in which it stands up again once it is dry (a guess)" },
	{ "oil-fouls", "kg/m2", 1e-3, 1e-9, 100.0, "of oil that cover two thirds of the fibres (a guess: sheens of 3 um spoil feathers, Murphy and others 2022)" },
	{ "oil-opens", "1", 9.0, 0.0, 1e3, "how much wider the gaps get where oil glues the fibres, by what they are (a guess)" },
	{ "rinses", "1", 1.0, 0.0, 1e3, "how well water that runs through takes soap along, by what the coat holds (a guess)" },
	{ "darker", "1", 0.6, 0.0, 1.0, "how much darker wet hair is (a guess)" },
	{ "opens-in", "s", 1.0, 0.01, 1e4, "in which hair that fell together stands up under water, where nothing draws it together (a guess)" },
	{ "skin-darker", "1", 0.25, 0.0, 1.0, "how much darker wet skin is that one sees between the locks (a guess)" }
};

struct _LrgCoatWater
{
	GObject              parent_instance;
	LrgConditionSurface *surface;
	const LrgConditionLevel *level;
	LrgCoatTraits        traits;
	gdouble              k[N_K];
	gdouble              factor;       /* how fast drying and soaking go */
	guint                n;

	/* by spot */
	gfloat              *regain;       /* kg by kg of dry fibre */
	gfloat              *between;      /* kg/m2 */
	gfloat              *grease;
	gfloat              *soap;
	gfloat              *oil;          /* kg/m2 */
	gfloat              *flat;
	gfloat              *height;       /* m against gravity in the world */
	LrgCoatWetting      *wetting;
	guint8              *stale;        /* its wetting has to be worked out again */
	gfloat              *shown;        /* 4: clump, dark, gloss, flat when the stamp was set */
	guint32             *stamp;
	gfloat              *told;         /* 2: the angles the drops know */
	gfloat              *move;         /* scratch */

	gfloat               matrix[16];
	gdouble              up[3];
	gdouble              gravity;
	gdouble              bath;
	gdouble              bath_speed;
	LrgConditionWeather  weather;
	gdouble              evaporates;   /* kg/(m2 s) off a wet plate */
	gdouble              lacks;        /* kg/m3 of vapour the air could still take */
	gboolean             quiet;        /* dry, as damp as the air, and nothing comes */

	gdouble              arrived, ran_off, dripped, shaken, dried;

	LrgSurfaceDrops     *drops;
	gdouble              drinks;       /* s of the last step, for the drops */
};

G_DEFINE_FINAL_TYPE (LrgCoatWater, lrg_coat_water, G_TYPE_OBJECT)

GType
lrg_coat_channel_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_COAT_FIBRE, "LRG_COAT_FIBRE", "fibre" },
			{ LRG_COAT_BETWEEN, "LRG_COAT_BETWEEN", "between" },
			{ LRG_COAT_AIR, "LRG_COAT_AIR", "air" },
			{ LRG_COAT_GREASE, "LRG_COAT_GREASE", "grease" },
			{ LRG_COAT_SOAP, "LRG_COAT_SOAP", "soap" },
			{ LRG_COAT_OIL, "LRG_COAT_OIL", "oil" },
			{ LRG_COAT_FLAT, "LRG_COAT_FLAT", "flat" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCoatChannel", values));
	}
	return type;
}

void
_lrg_coat_know (void)
{
	guint i;

	lrg_substance_part_register (COAT_PART, "hair, fur, wool and feathers keep water out or let it in, clump, get heavy, drip and dry; the factor is how fast they dry");
	for (i = 0; i < N_K; i++)
		lrg_substance_part_register_setting (COAT_PART, constants[i].name, constants[i].unit, constants[i].value, constants[i].meaning);
}

static void
lrg_coat_water_dispose (GObject *object)
{
	LrgCoatWater *self = LRG_COAT_WATER (object);

	lrg_coat_water_set_drops (self, NULL);
	g_clear_object (&self->surface);
	G_OBJECT_CLASS (lrg_coat_water_parent_class)->dispose (object);
}

static void
lrg_coat_water_finalize (GObject *object)
{
	LrgCoatWater *self = LRG_COAT_WATER (object);

	g_free (self->regain);
	g_free (self->between);
	g_free (self->grease);
	g_free (self->soap);
	g_free (self->oil);
	g_free (self->flat);
	g_free (self->height);
	g_free (self->wetting);
	g_free (self->stale);
	g_free (self->shown);
	g_free (self->stamp);
	g_free (self->told);
	g_free (self->move);
	G_OBJECT_CLASS (lrg_coat_water_parent_class)->finalize (object);
}

static void
lrg_coat_water_class_init (LrgCoatWaterClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_coat_water_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_coat_water_finalize;
}

static void
lrg_coat_water_init (LrgCoatWater *self)
{
	guint i;

	for (i = 0; i < N_K; i++)
		self->k[i] = constants[i].value;
	self->factor = 1.0;
	self->bath = -G_MAXDOUBLE;
}

LrgCoatWater *
lrg_coat_water_new (LrgConditionSurface *surface,
                    const LrgCoatTraits *traits)
{
	LrgCoatWater *self;
	guint         i;

	g_return_val_if_fail (LRG_IS_CONDITION_SURFACE (surface), NULL);
	g_return_val_if_fail (traits != NULL, NULL);

	self = (LrgCoatWater *) g_object_new (LRG_TYPE_COAT_WATER, NULL);
	self->surface = (LrgConditionSurface *) g_object_ref (surface);
	self->traits = *traits;
	self->n = lrg_condition_surface_get_n_cells (surface);
	self->level = _lrg_condition_surface_level (surface, self->n);
	self->regain = g_new (gfloat, self->n);
	self->between = g_new0 (gfloat, self->n);
	self->grease = g_new (gfloat, self->n);
	self->soap = g_new0 (gfloat, self->n);
	self->oil = g_new0 (gfloat, self->n);
	self->flat = g_new0 (gfloat, self->n);
	self->height = g_new0 (gfloat, self->n);
	self->wetting = g_new0 (LrgCoatWetting, self->n);
	self->stale = g_new (guint8, self->n);
	self->shown = g_new0 (gfloat, (gsize) self->n * 4);
	self->stamp = g_new0 (guint32, self->n);
	self->told = g_new0 (gfloat, (gsize) self->n * 2);
	self->move = g_new0 (gfloat, (gsize) self->n * 2);
	memset (self->stale, 1, self->n);
	for (i = 0; i < self->n; i++)
	{
		self->regain[i] = (gfloat) lrg_coat_law_get_regain (traits, 0.5);
		self->grease[i] = 1.0f;
	}
	lrg_coat_water_set_pose (self, NULL, NULL);
	lrg_coat_water_set_weather (self, NULL);
	return self;
}

LrgConditionSurface *
lrg_coat_water_get_surface (LrgCoatWater *self)
{
	g_return_val_if_fail (LRG_IS_COAT_WATER (self), NULL);
	return self->surface;
}

const LrgCoatTraits *
lrg_coat_water_get_traits (LrgCoatWater *self)
{
	g_return_val_if_fail (LRG_IS_COAT_WATER (self), NULL);
	return &self->traits;
}

void
lrg_coat_water_set_owner (LrgCoatWater *self,
                          GObject      *thing)
{
	guint i;

	g_return_if_fail (LRG_IS_COAT_WATER (self));
	g_return_if_fail (thing == NULL || G_IS_OBJECT (thing));
	self->quiet = FALSE;
	for (i = 0; i < N_K; i++)
	{
		const gdouble v = lrg_substance_part_get_setting (thing, COAT_PART, constants[i].name);

		self->k[i] = isfinite (v) ? CLAMP (v, constants[i].low, constants[i].high) : constants[i].value;
	}
	self->factor = lrg_substance_part_get_factor (thing, COAT_PART);
	if (!isfinite (self->factor) || self->factor < 0.0)
		self->factor = 1.0;
	self->traits.packing = self->k[K_PACKING];
	memset (self->stale, 1, self->n);
}

void
lrg_coat_water_set_pose (LrgCoatWater *self,
                         const gfloat *matrix,
                         const gfloat *gravity)
{
	static const gfloat same[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	gdouble             g[3] = { 0.0, -9.81, 0.0 };
	guint               i;

	g_return_if_fail (LRG_IS_COAT_WATER (self));
	memcpy (self->matrix, matrix != NULL ? matrix : same, sizeof self->matrix);
	for (i = 0; gravity != NULL && i < 3; i++)
		g[i] = isfinite (gravity[i]) ? gravity[i] : 0.0;
	self->gravity = sqrt (g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
	for (i = 0; i < 3; i++)
		self->up[i] = self->gravity > 1e-6 ? -g[i] / self->gravity : 0.0;
	for (i = 0; i < self->n; i++)
	{
		const gfloat *p = &self->level->position[i * 3];
		const gfloat *m = self->matrix;

		self->height[i] = (gfloat) (self->up[0] * (m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12]) +
		                            self->up[1] * (m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13]) +
		                            self->up[2] * (m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]));
	}
}

void
lrg_coat_water_set_bath (LrgCoatWater *self,
                         gdouble       level,
                         gdouble       speed)
{
	g_return_if_fail (LRG_IS_COAT_WATER (self));
	level = isnan (level) ? -G_MAXDOUBLE : level;
	speed = isfinite (speed) ? CLAMP (fabs (speed), 0.0, 100.0) : 0.0;
	/* told again what it is: a dry coat stays quiet */
	if (level == self->bath && speed == self->bath_speed)
		return;
	self->quiet = FALSE;
	self->bath = level;
	self->bath_speed = speed;
}

void
_lrg_coat_water_get_bath (LrgCoatWater *self,
                          gdouble      *level,
                          gdouble      *speed)
{
	*level = self->bath;
	*speed = self->bath_speed;
}

void
lrg_coat_water_set_weather (LrgCoatWater              *self,
                            const LrgConditionWeather *weather)
{
	LrgConditionWeather room;

	g_return_if_fail (LRG_IS_COAT_WATER (self));
	if (weather == NULL)
	{
		lrg_condition_weather_init (&room);
		weather = &room;
	}
	if (self->evaporates > 0.0 && memcmp (&self->weather, weather, sizeof *weather) == 0)
		return;
	self->quiet = FALSE;
	self->weather = *weather;
	self->evaporates = MAX (_lrg_condition_drying_of (weather, 0.3), 0.0);
	self->lacks = MAX (lrg_surface_drops_get_vapour_difference (weather->temperature, weather->temperature, weather->humidity), 0.0);
}

static const LrgCoatWetting *
wetting_at (LrgCoatWater *self,
            guint         i)
{
	if (self->stale[i])
	{
		const gdouble oil = 1.0 - lrg_det_exp (-self->oil[i] / self->k[K_OIL_FOULS]);

		_lrg_coat_law_get_wetting (&self->traits, self->grease[i], self->soap[i], oil, self->k[K_OIL_OPENS], &self->wetting[i]);
		self->stale[i] = 0;
	}
	return &self->wetting[i];
}

/* how fast water goes through it, m/s, for a pressure over so much of it: pores as wide as
 * its gaps (Poiseuille), and no faster than it would fall */
static gdouble
seeps (LrgCoatWater *self,
       gdouble       pressure,
       gdouble       way)
{
	const gdouble gap = self->traits.gap;
	const gdouble open = MAX (1.0 - self->traits.mass / self->traits.density / self->traits.depth, 0.05);

	return MIN (gap * gap / 8.0 * open * pressure / (WATER_THICK * MAX (way, 0.1e-3)), sqrt (2.0 * pressure / WATER_DENSITY));
}

/* The spots of a patch and how much of it each is; one at least.  Free with g_free(). */
static guint
patch (LrgCoatWater *self,
       const gfloat *position,
       gdouble       radius,
       guint       **out_cells,
       gfloat      **out_shares)
{
	guint   *cells = g_new (guint, self->n);
	gfloat  *shares = g_new (gfloat, self->n);
	gdouble  sum = 0.0;
	guint    n = 0, i;

	for (i = 0; i < self->n; i++)
	{
		gdouble w = self->level->area[i];

		if (position != NULL)
		{
			const gfloat *p = &self->level->position[i * 3];
			const gdouble x = p[0] - position[0], y = p[1] - position[1], z = p[2] - position[2];
			const gdouble d = (x * x + y * y + z * z) / MAX (radius * radius, 1e-12);

			if (!(d < 1.0))
				continue;
			w *= 1.0 - d * d;
		}
		cells[n] = i;
		shares[n++] = (gfloat) w;
		sum += w;
	}
	if (n == 0 || !(sum > 0.0))
	{
		n = 1;
		cells[0] = position != NULL ? lrg_condition_surface_find_cell (self->surface, position) : 0;
		shares[0] = 1.0f;
		sum = 1.0;
	}
	for (i = 0; i < n; i++)
		shares[i] = (gfloat) (shares[i] / sum);
	*out_cells = cells;
	*out_shares = shares;
	return n;
}

static gdouble
room_at (LrgCoatWater *self,
         guint         i)
{
	return MAX (lrg_coat_law_get_room (&self->traits) - self->between[i], 0.0);
}

/* @amount kg/m2 come upon the spot @i with @speed; what would get in, kg/m2 */
static gdouble
gets_in (LrgCoatWater *self,
        guint         i,
        gdouble       amount,
        gdouble       speed)
{
	const LrgCoatWetting *w = wetting_at (self, i);
	const gdouble         push = 0.5 * WATER_DENSITY * speed * speed;
	const gdouble         x = push - w->pressure;
	gdouble               in = 0.0;

	if (w->pressure <= 0.0)
		in = amount;
	else if (x > 0.0)
	{
		/* as long as it takes to come: a film of so much, or for a jet all of it */
		const gdouble lasts = MAX (amount / WATER_DENSITY / MAX (speed, 1e-3), 0.0);
		const gdouble gap = self->traits.gap;
		const gdouble way = MIN (sqrt (2.0 * gap * gap / 8.0 * x * lasts / WATER_THICK), sqrt (2.0 * x / WATER_DENSITY) * lasts);

		in = MIN (way * WATER_DENSITY, amount);
	}
	return MIN (in, room_at (self, i));
}

gdouble
lrg_coat_water_splash (LrgCoatWater *self,
                       const gfloat *position,
                       gdouble       radius,
                       gdouble       amount,
                       gdouble       speed)
{
	g_autofree guint  *cells = NULL;
	g_autofree gfloat *shares = NULL;
	gdouble            in = 0.0;
	guint              n, i;

	g_return_val_if_fail (LRG_IS_COAT_WATER (self), 0.0);
	if (!(amount > 0.0) || !isfinite (amount))
		return 0.0;
	speed = isfinite (speed) ? CLAMP (fabs (speed), 0.0, 1000.0) : 0.0;
	n = patch (self, position, radius, &cells, &shares);
	for (i = 0; i < n; i++)
	{
		const gdouble area = self->level->area[cells[i]];

		const gdouble gets = gets_in (self, cells[i], amount * shares[i] / MAX (area, 1e-12), speed);

		self->between[cells[i]] += (gfloat) gets;
		in += area * gets;
	}
	self->quiet = FALSE;
	self->arrived += in;
	self->ran_off += amount - in;
	return in;
}

void
lrg_coat_water_wash (LrgCoatWater *self,
                     const gfloat *position,
                     gdouble       radius,
                     gdouble       strength)
{
	g_autofree guint  *cells = NULL;
	g_autofree gfloat *shares = NULL;
	guint              n, i;

	g_return_if_fail (LRG_IS_COAT_WATER (self));
	strength = isfinite (strength) ? CLAMP (strength, 0.0, 1.0) : 0.0;
	n = patch (self, position, radius, &cells, &shares);
	for (i = 0; i < n; i++)
	{
		const guint c = cells[i];

		self->quiet = FALSE;
		self->grease[c] *= (gfloat) (1.0 - strength);
		self->oil[c] *= (gfloat) (1.0 - strength);
		self->soap[c] = (gfloat) MAX (self->soap[c], strength);
		self->stale[c] = 1;
	}
}

void
lrg_coat_water_add_oil (LrgCoatWater *self,
                        const gfloat *position,
                        gdouble       radius,
                        gdouble       amount)
{
	g_autofree guint  *cells = NULL;
	g_autofree gfloat *shares = NULL;
	guint              n, i;

	g_return_if_fail (LRG_IS_COAT_WATER (self));
	if (!(amount > 0.0) || !isfinite (amount))
		return;
	self->quiet = FALSE;
	n = patch (self, position, radius, &cells, &shares);
	for (i = 0; i < n; i++)
	{
		self->oil[cells[i]] += (gfloat) (amount * shares[i] / MAX (self->level->area[cells[i]], 1e-12f));
		self->stale[cells[i]] = 1;
	}
}

void
lrg_coat_water_preen (LrgCoatWater *self,
                      const gfloat *position,
                      gdouble       radius,
                      gdouble       share)
{
	g_autofree guint  *cells = NULL;
	g_autofree gfloat *shares = NULL;
	guint              n, i;

	g_return_if_fail (LRG_IS_COAT_WATER (self));
	share = isfinite (share) ? CLAMP (share, 0.0, 1.0) : 0.0;
	n = patch (self, position, radius, &cells, &shares);
	for (i = 0; i < n; i++)
	{
		const guint c = cells[i];

		self->quiet = FALSE;
		self->grease[c] = (gfloat) MIN (self->grease[c] + share, 1.0);
		if (self->between[c] < 0.05 * lrg_coat_law_get_held (&self->traits))
			self->flat[c] *= (gfloat) (1.0 - share);
		self->stale[c] = 1;
	}
}

gdouble
lrg_coat_water_shake (LrgCoatWater *self,
                      gdouble       acceleration)
{
	const gdouble held = lrg_coat_law_get_held (&self->traits);
	gdouble       went = 0.0;
	guint         i;

	g_return_val_if_fail (LRG_IS_COAT_WATER (self), 0.0);
	for (i = 0; i < self->n; i++)
	{
		const LrgCoatWetting *w = wetting_at (self, i);
		const gdouble         left = MIN (self->between[i], held * lrg_coat_law_get_shaken (w, acceleration));

		went += (self->between[i] - left) * self->level->area[i];
		self->between[i] = (gfloat) left;
		/* it stands up a little with it */
		if (acceleration > 50.0)
			self->flat[i] *= 0.6f;
	}
	self->shaken += went;
	return went;
}

/* Under water: where it is pressed harder than it bears it comes in.  A coat that reaches
 * up into the air, or lies higher elsewhere, lets its air out there; what cannot get out
 * is only pressed together. */
static void
soak_in_bath (LrgCoatWater *self,
              gdouble       dt)
{
	const gdouble room = lrg_coat_law_get_room (&self->traits);
	const gdouble moves = 0.5 * WATER_DENSITY * self->bath_speed * self->bath_speed;
	gdouble       top = -G_MAXDOUBLE;
	guint         i;

	for (i = 0; i < self->n; i++)
		top = MAX (top, self->height[i]);
	top = MIN (top, self->bath);
	for (i = 0; i < self->n; i++)
	{
		const LrgCoatWetting *w;
		gdouble               x, in;

		if (!(self->height[i] < self->bath))
			continue;
		w = wetting_at (self, i);
		x = WATER_DENSITY * self->gravity * (top - self->height[i]) + moves - w->pressure;
		if (x > 0.0)
		{
			in = MIN (seeps (self, x, self->between[i] / WATER_DENSITY) * WATER_DENSITY * dt, room - self->between[i]);
			in = MAX (in, 0.0);
			self->between[i] += (gfloat) in;
			self->arrived += in * self->level->area[i];
		}
		else if (w->returns && self->between[i] > 0.0f)
		{
			const gdouble out = self->between[i] * (1.0 - lrg_det_exp (-dt / self->k[K_LETS_GO]));

			self->between[i] -= (gfloat) out;
			self->dripped += out * self->level->area[i];
		}
		/* clean water rinses it */
		if (self->soap[i] > 0.0f)
		{
			self->soap[i] *= (gfloat) lrg_det_exp (-dt * (0.05 + self->bath_speed) * self->k[K_RINSES]);
			if (self->soap[i] < 0.01f)
				self->soap[i] = 0.0f;
			self->stale[i] = 1;
		}
	}
}

/* Above water: what is too much runs down and drips. */
static void
run_down (LrgCoatWater *self,
          gdouble       dt)
{
	const LrgConditionLevel *l = self->level;
	const gdouble            held = lrg_coat_law_get_held (&self->traits);
	const gdouble            room = lrg_coat_law_get_room (&self->traits);
	gfloat                  *move = self->move;       /* kg that leave a spot */
	gfloat                  *slope = self->move + self->n;
	gboolean                 any = FALSE;
	guint                    i, k;

	for (i = 0; i < self->n; i++)
	{
		const LrgCoatWetting *w;
		gdouble               over;

		move[i] = slope[i] = 0.0f;
		if (!(self->between[i] > 0.0f) || self->height[i] < self->bath)
			continue;
		w = wetting_at (self, i);
		if (w->returns)
		{
			/* it lets go of all of it */
			over = self->between[i] * (1.0 - lrg_det_exp (-dt / self->k[K_LETS_GO]));
			self->between[i] -= (gfloat) over;
			self->dripped += over * l->area[i];
			continue;
		}
		over = self->between[i] - held;
		if (over > 0.0)
		{
			move[i] = (gfloat) (over * l->area[i]);
			any = TRUE;
		}
	}
	if (!any || !(self->gravity > 0.0))
		return;
	for (k = 0; k < l->n_links; k++)
	{
		const guint   a = l->link[k * 2], b = l->link[k * 2 + 1];
		const gdouble fall = (self->height[a] - self->height[b]) / MAX (l->step[k], 1e-6f) * l->reach[k];

		slope[fall > 0.0 ? a : b] += (gfloat) fabs (fall);
	}
	for (k = 0; k < l->n_links; k++)
	{
		const guint   a = l->link[k * 2], b = l->link[k * 2 + 1];
		const gdouble fall = (self->height[a] - self->height[b]) / MAX (l->step[k], 1e-6f) * l->reach[k];
		const guint   from = fall > 0.0 ? a : b, to = fall > 0.0 ? b : a;
		gdouble       goes;

		if (!(move[from] > 0.0f) || !(slope[from] > 0.0f))
			continue;
		/* by how steep it is there, and never more than there is */
		goes = move[from] * (1.0 - lrg_det_exp (-dt * self->k[K_RUNS] * MIN (slope[from], 1.0f) / MAX (l->step[k], 1e-4f))) * fabs (fall) / slope[from];
		goes = MIN (goes, MAX (room - self->between[to], 0.0) * l->area[to]);
		if (self->height[to] < self->bath)
			goes = 0.0;
		self->between[from] -= (gfloat) (goes / l->area[from]);
		self->between[to] += (gfloat) (goes / l->area[to]);
	}
	for (i = 0; i < self->n; i++)
	{
		const gdouble over = self->between[i] - held;
		gdouble       hangs, goes;

		if (!(over > 0.0) || !(move[i] > 0.0f))
			continue;
		/* all of it at the lowest places, elsewhere what hangs off the tips */
		hangs = slope[i] < 0.05f || l->rim[i] ? 1.0 : 0.3;
		goes = over * (1.0 - lrg_det_exp (-dt * hangs / self->k[K_DRIPS]));
		self->between[i] -= (gfloat) goes;
		self->dripped += goes * l->area[i];
		if (self->soap[i] > 0.0f)
		{
			self->soap[i] *= (gfloat) lrg_det_exp (-goes / MAX (held, 1e-6) * self->k[K_RINSES]);
			if (self->soap[i] < 0.01f)
				self->soap[i] = 0.0f;
			self->stale[i] = 1;
		}
	}
}

/* Into the fibres and into the air. */
static void
soak_and_dry (LrgCoatWater *self,
              gdouble       dt)
{
	const LrgCoatTraits *t = &self->traits;
	const gdouble        held = lrg_coat_law_get_held (t);
	const gdouble        dry_mass = t->mass / (1.0 + lrg_coat_law_get_regain (t, 0.5));
	const gdouble        with_air = MIN (lrg_coat_law_get_regain (t, self->weather.humidity), t->soaks);
	/* the still air on a wet plate, as a thickness */
	const gdouble        still = self->evaporates > 1e-12 ? AIR_THICK * self->lacks / self->evaporates : 1.0;
	const gdouble        fast = dt * self->factor;
	guint                i;

	for (i = 0; i < self->n; i++)
	{
		const gboolean under = self->height[i] < self->bath;
		const gdouble  area = self->level->area[i];
		gdouble        w = self->between[i];
		gdouble        r = self->regain[i];
		gdouble        can;

		if (w > 0.0)
		{
			/* a fibre that water touches fills up, as far as there is water */
			const gdouble touched = MIN (w / MAX (0.1 * held, 1e-9), 1.0);

			if (r < t->soaks)
			{
				const gdouble next = t->soaks * _lrg_coat_law_soak_on (t, r / t->soaks, fast * touched);
				const gdouble in = MIN ((next - r) * dry_mass, w);

				w -= in;
				r += in / dry_mass;
			}
		}
		if (!under && (w > 0.0 || fabs (r - with_air) > 1e-5))
		{
			/* the outermost dries first; from further in the vapour has a longer way */
			const gdouble deep = t->depth * (1.0 - self->flat[i] * (1.0 - t->wet_depth)) * CLAMP (1.0 - w / MAX (held, 1e-9), 0.0, 1.0);

			can = self->evaporates * still / (still + deep) * fast;
			if (w > 0.0)
			{
				const gdouble goes = MIN (can, w);

				w -= goes;
				can -= goes;
				self->dried += goes * area;
			}
			if (!(w > 0.0) && r > with_air)
			{
				/* as it filled, so it empties */
				const gdouble span = MAX (t->soaks - with_air, 1e-6);
				const gdouble gone = CLAMP ((t->soaks - r) / span, 0.0, 1.0);
				const gdouble next = t->soaks - span * _lrg_coat_law_soak_on (t, gone, fast);
				const gdouble goes = CLAMP ((r - next) * dry_mass, 0.0, can);

				r -= goes / dry_mass;
				self->dried += goes * area;
			}
			else if (!(w > 0.0) && r < with_air)
			{
				/* and takes from damp air, no faster than that brings it */
				const gdouble next = with_air * _lrg_coat_law_soak_on (t, r / MAX (with_air, 1e-6), fast);
				const gdouble comes = MIN ((next - r) * dry_mass, AIR_THICK * self->weather.humidity * 0.017 / (still + deep) * fast);

				r += MAX (comes, 0.0) / dry_mass;
				self->dried -= MAX (comes, 0.0) * area;
			}
		}
		if (w < 1e-7)
		{
			self->dried += w * area;
			w = 0.0;
		}
		self->between[i] = (gfloat) w;
		self->regain[i] = (gfloat) r;

		/* it falls together, and stands up when it is dry */
		{
			const gdouble to = under ? 0.0 : CLAMP (w / MAX (0.5 * held, 1e-9), 0.0, 1.0);
			const gdouble in = to > self->flat[i] ? self->k[K_FALLS] : under ? MIN (self->k[K_OPENS], self->k[K_RISES]) : self->k[K_RISES];

			self->flat[i] += (gfloat) ((to - self->flat[i]) * (1.0 - lrg_det_exp (-dt / in)));
		}
	}
}

static void
look_at (LrgCoatWater *self,
         guint         i,
         LrgCoatLook  *look)
{
	const LrgCoatTraits  *t = &self->traits;
	const LrgCoatWetting *w = wetting_at (self, i);
	const gdouble         held = MAX (lrg_coat_law_get_held (t), 1e-9);
	const gdouble         full = CLAMP (self->between[i] / held, 0.0, 1.0);
	/* as it is kept, so that a dry one is dry to the bit */
	const gdouble         room = (gfloat) lrg_coat_law_get_regain (t, 0.5);
	const gdouble         in = CLAMP ((self->regain[i] - room) / MAX (t->soaks - room, 1e-6), 0.0, 1.0);
	const gdouble         oil = 1.0 - lrg_det_exp (-self->oil[i] / self->k[K_OIL_FOULS]);
	const gdouble         under = self->height[i] < self->bath ? 1.0 : 0.0;

	/* bridges of water draw hairs together at once; when they dry the lock stays for a
	 * while as the fibres are damp */
	look->clump = (gfloat) MAX (MAX (sqrt (full), 0.35 * in), 0.9 * oil);
	look->clump *= (gfloat) (1.0 - under * (1.0 - oil));
	look->dark = (gfloat) (self->k[K_DARKER] * MAX (MAX (sqrt (full), 0.4 * in), oil));
	/* what shines is the skin of the water, and under water it has none */
	look->gloss = (gfloat) MAX (sqrt (full) * (1.0 - under), 0.8 * oil);
	if (w->returns)
		look->clump *= 0.3f;
	look->flat = self->flat[i];
	look->heavy = (gfloat) ((t->mass + self->between[i] + (self->regain[i] - room) * t->mass / (1.0 + room) + self->oil[i]) / MAX (t->mass, 1e-9));
	look->soft = (gfloat) CLAMP (1.0 + (t->wet_stiffness / MAX (t->stiffness, 1.0) - 1.0) * (self->regain[i] - room) / MAX (t->soaks - room, 1e-6), 0.0, 2.0);
}

/* Which spots look different, and what the beads on them have to know. */
static void
stamp (LrgCoatWater *self)
{
	guint i, k;

	for (i = 0; i < self->n; i++)
	{
		gfloat     *shown = &self->shown[i * 4];
		LrgCoatLook look;
		gfloat      now[4];

		look_at (self, i, &look);
		now[0] = look.clump;
		now[1] = look.dark;
		now[2] = look.gloss;
		now[3] = look.flat;
		for (k = 0; k < 4; k++)
			if (fabsf (now[k] - shown[k]) > 0.03f || (now[k] == 0.0f && shown[k] != 0.0f))
			{
				memcpy (shown, now, sizeof now);
				self->stamp[i]++;
				break;
			}
		if (self->drops != NULL)
		{
			const LrgCoatWetting *w = &self->wetting[i];
			gfloat               *told = &self->told[i * 2];
			gfloat                on = (gfloat) w->apparent, off = (gfloat) w->apparent_receding;

			/* a drop on wet hair lies on water */
			if (self->between[i] > 0.0f && !w->returns)
			{
				on = MIN (on, 40.0f);
				off = MIN (off, 5.0f);
			}
			/* what lies on a coat that drinks is a bead for as long as it lies there, no
			 * sheet as thin as air */
			on = MAX (on, 30.0f);
			off = MIN (off, on - 5.0f);
			if (fabsf (on - told[0]) > 2.0f || fabsf (off - told[1]) > 2.0f)
			{
				told[0] = on;
				told[1] = off;
				lrg_surface_drops_set_angles_at (self->drops, &self->level->position[i * 3], 0.75 * sqrt (self->level->area[i]), on, off);
			}
		}
	}
}

/* A drop gives what lies over the middle of it.  Where hair is soaked drops run together to
 * a sheet wider than many spots; that goes in wherever it lies, all at once when there is
 * room for all of it. */
static void
sheets_go_in (LrgCoatWater *self,
              gdouble       dt)
{
	const LrgSurfaceDrop *drops;
	g_autofree gfloat    *wide = NULL;
	gfloat                inverse[16];
	guint                 n = 0, many = 0, i, k;

	if (self->drops == NULL || !lrg_math3d_invert (self->matrix, inverse))
		return;
	drops = lrg_surface_drops_get_drops (self->drops, &n);
	for (i = 0; i < n; i++)
		if (drops[i].radius > 0.01f)
		{
			if (wide == NULL)
				wide = g_new (gfloat, (gsize) n * 5);
			memcpy (wide + many * 5, drops[i].position, 3 * sizeof (gfloat));
			wide[many * 5 + 3] = drops[i].radius;
			wide[many * 5 + 4] = drops[i].volume;
			many++;
		}
	for (i = 0; i < many; i++)
	{
		g_autofree guint  *cells = NULL;
		g_autofree gfloat *shares = NULL;
		gfloat             at[3];
		gdouble            all = 0.0, amount = wide[i * 5 + 4] * WATER_DENSITY;
		guint              c;

		lrg_math3d_transform_point (inverse, wide + i * 5, at);
		c = patch (self, at, wide[i * 5 + 3], &cells, &shares);
		for (k = 0; k < c; k++)
		{
			const guint           j = cells[k];
			const LrgCoatWetting *w = wetting_at (self, j);
			gdouble               draws = -w->pressure;

			if (self->between[j] > 0.0f && !w->returns)
				draws = MAX (draws, 30.0);
			shares[k] = draws > 0.0 ? (gfloat) (MIN (seeps (self, draws, MAX (self->between[j] / WATER_DENSITY, 1e-3)) * WATER_DENSITY * dt, room_at (self, j)) * self->level->area[j]) : 0.0f;
			all += shares[k];
		}
		if (!(all >= amount) || !(amount > 0.0))
			continue;
		amount = lrg_surface_drops_wipe (self->drops, wide + i * 5, 1e-5f) * WATER_DENSITY;
		for (k = 0; k < c; k++)
			self->between[cells[k]] += (gfloat) (MIN (amount / all, 1.0) * shares[k] / self->level->area[cells[k]]);
		self->arrived += MIN (amount, all);
		self->quiet = FALSE;
	}
}

void
lrg_coat_water_advance (LrgCoatWater *self,
                        gdouble       dt)
{
	gboolean runs = FALSE, quiet = TRUE;
	gdouble  damp;
	guint    steps, s, i;

	g_return_if_fail (LRG_IS_COAT_WATER (self));
	if (!(dt > 0.0) || !isfinite (dt))
		return;
	self->drinks = dt;
	if (self->quiet)
		return;
	if (self->weather.rain > 0.0)
		for (i = 0; i < self->n; i++)
		{
			const gfloat *n = &self->level->normal[i * 3];
			const gfloat *m = self->matrix;
			const gdouble x = m[0] * n[0] + m[4] * n[1] + m[8] * n[2], y = m[1] * n[0] + m[5] * n[1] + m[9] * n[2], z = m[2] * n[0] + m[6] * n[1] + m[10] * n[2];
			const gdouble faces = (x * self->up[0] + y * self->up[1] + z * self->up[2]) / MAX (sqrt (x * x + y * y + z * z), 1e-9);
			const gdouble comes = MAX (faces, 0.0) * self->weather.rain * dt;

			if (comes > 0.0 && self->height[i] >= self->bath)
			{
				/* one drop after the other, each a film of a millimetre while it hits */
				const gdouble in = gets_in (self, i, 1.0, RAIN_SPEED) * MIN (comes, 1.0);

				self->between[i] += (gfloat) in;
				self->arrived += in * self->level->area[i];
				self->ran_off += (comes - in) * self->level->area[i];
			}
		}
	for (i = 0; i < self->n && !runs; i++)
		runs = self->between[i] > 0.0f || self->height[i] < self->bath;
	/* nothing runs in a dry coat: one step does */
	steps = runs ? (guint) CLAMP (ceil (dt / LONGEST_STEP), 1.0, MOST_STEPS) : 1;
	for (s = 0; s < steps; s++)
	{
		const gdouble h = dt / steps;

		if (self->bath > -G_MAXDOUBLE)
			soak_in_bath (self, h);
		run_down (self, h);
		soak_and_dry (self, h);
	}
	sheets_go_in (self, dt);
	stamp (self);
	damp = MIN (lrg_coat_law_get_regain (&self->traits, self->weather.humidity), self->traits.soaks);
	for (i = 0; i < self->n && quiet; i++)
		quiet = !(self->between[i] > 0.0f) && self->flat[i] < 1e-3f && fabs (self->regain[i] - damp) < 1e-4;
	self->quiet = quiet && self->bath == -G_MAXDOUBLE && !(self->weather.rain > 0.0);
}

static gdouble
value_at (LrgCoatWater   *self,
          LrgCoatChannel  channel,
          guint           i)
{
	const LrgCoatTraits *t = &self->traits;
	const gdouble        room = (gfloat) lrg_coat_law_get_regain (t, 0.5);

	switch (channel)
	{
	case LRG_COAT_FIBRE:   return (self->regain[i] - room) * t->mass / (1.0 + room);
	case LRG_COAT_BETWEEN: return self->between[i];
	case LRG_COAT_AIR:     return 1.0 - CLAMP (self->between[i] / MAX (lrg_coat_law_get_room (t), 1e-9), 0.0, 1.0);
	case LRG_COAT_GREASE:  return self->grease[i];
	case LRG_COAT_SOAP:    return self->soap[i];
	case LRG_COAT_OIL:     return self->oil[i];
	case LRG_COAT_FLAT:    return self->flat[i];
	default:               return 0.0;
	}
}

gdouble
lrg_coat_water_get (LrgCoatWater   *self,
                    LrgCoatChannel  channel,
                    gint            cell)
{
	gdouble sum = 0.0, area = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_COAT_WATER (self), 0.0);
	g_return_val_if_fail (cell < (gint) self->n, 0.0);
	if (cell >= 0)
		return value_at (self, channel, (guint) cell);
	for (i = 0; i < self->n; i++)
	{
		sum += value_at (self, channel, i) * self->level->area[i];
		area += self->level->area[i];
	}
	return sum / MAX (area, 1e-12);
}

void
lrg_coat_water_get_wetting (LrgCoatWater   *self,
                            guint           cell,
                            LrgCoatWetting *wetting)
{
	g_return_if_fail (LRG_IS_COAT_WATER (self) && wetting != NULL);
	g_return_if_fail (cell < self->n);
	*wetting = *wetting_at (self, cell);
}

gdouble
_lrg_coat_water_get_skin_dark (LrgCoatWater *self,
                               guint         cell)
{
	const gdouble held = MAX (lrg_coat_law_get_held (&self->traits), 1e-9);

	/* below water nobody sees a wet spot: all of it is */
	if (cell >= self->n || self->height[cell] < self->bath)
		return 0.0;
	return self->k[K_SKIN] * sqrt (CLAMP (self->between[cell] / held, 0.0, 1.0));
}

void
lrg_coat_water_get_look (LrgCoatWater *self,
                         guint         cell,
                         LrgCoatLook  *look)
{
	g_return_if_fail (LRG_IS_COAT_WATER (self) && look != NULL);
	g_return_if_fail (cell < self->n);
	look_at (self, cell, look);
}

void
lrg_coat_water_get_totals (LrgCoatWater  *self,
                           LrgCoatTotals *totals)
{
	const LrgCoatTraits *t;
	gdouble              room, area = 0.0, warm = 0.0, top = -G_MAXDOUBLE;
	guint                i;

	g_return_if_fail (LRG_IS_COAT_WATER (self) && totals != NULL);
	t = &self->traits;
	room = lrg_coat_law_get_room (t);
	memset (totals, 0, sizeof *totals);
	totals->arrived = self->arrived;
	totals->ran_off = self->ran_off;
	totals->dripped = self->dripped;
	totals->shaken = self->shaken;
	totals->dried = self->dried;
	for (i = 0; i < self->n; i++)
		top = MAX (top, self->height[i]);
	for (i = 0; i < self->n; i++)
	{
		const gdouble  a = self->level->area[i];
		const gboolean under = self->height[i] < self->bath;
		const gdouble  stands = 1.0 - self->flat[i] * (1.0 - t->wet_depth);
		const gdouble  full = CLAMP (self->between[i] / MAX (room, 1e-9), 0.0, 1.0);
		/* its air is as hard pressed as the water at its highest place */
		const gdouble  pressed = under ? AIR_PRESSURE / (AIR_PRESSURE + WATER_DENSITY * self->gravity * MAX (self->bath - MIN (top, self->bath), 0.0)) : 1.0;
		const gdouble  air = MAX (room - self->between[i], 0.0) / WATER_DENSITY * pressed * stands;

		area += a;
		totals->fibre += a * value_at (self, LRG_COAT_FIBRE, i);
		totals->between += a * self->between[i];
		totals->oil += a * self->oil[i];
		totals->air += a * air;
		if (under)
			totals->buoyancy += a * self->gravity * (air * WATER_DENSITY - t->mass * (1.0 - WATER_DENSITY / t->density));
		if (self->between[i] > 0.0f)
			totals->wet += a;
		warm += a / MAX (lrg_coat_law_get_insulation (t, stands * (under ? pressed : 1.0), MIN (full / stands, 1.0)), 1e-6);
	}
	totals->mass = totals->fibre + totals->between + totals->oil;
	totals->insulation = area / MAX (warm, 1e-12);
	totals->wet /= MAX (area, 1e-12);
}

const guint32 *
lrg_coat_water_get_stamps (LrgCoatWater *self,
                           guint        *n_cells)
{
	g_return_val_if_fail (LRG_IS_COAT_WATER (self) && n_cells != NULL, NULL);
	*n_cells = self->n;
	return self->stamp;
}

/* ==========================================================================
 * With others
 * ========================================================================== */

/* What the drops on a spot give to the coat. */
static gdouble
drink (const gfloat *rest,
       gdouble       radius,
       gdouble       amount,
       gpointer      data)
{
	LrgCoatWater         *self = LRG_COAT_WATER (data);
	const guint           i = lrg_condition_surface_find_cell (self->surface, rest);
	const LrgCoatWetting *w = wetting_at (self, i);
	const gdouble         area = self->level->area[i];
	gdouble               in, draws = -w->pressure;

	/* water goes to water: hairs that are wet and hold on to it take what lies on them,
	 * by the height of a drop */
	if (self->between[i] > 0.0f && !w->returns)
		draws = MAX (draws, 30.0);
	if (!(draws > 0.0))
		return 0.0;
	/* no more than goes through the whole spot in a step */
	in = MIN (amount, seeps (self, draws, MAX (self->between[i] / WATER_DENSITY, 1e-3)) * WATER_DENSITY * area * MAX (self->drinks, 1.0 / 60.0));
	in = MIN (in, room_at (self, i) * area);
	self->between[i] += (gfloat) (in / area);
	self->quiet = FALSE;
	self->arrived += in;
	return in;
}

void
lrg_coat_water_set_drops (LrgCoatWater    *self,
                          LrgSurfaceDrops *drops)
{
	guint i;

	g_return_if_fail (LRG_IS_COAT_WATER (self));
	g_return_if_fail (drops == NULL || LRG_IS_SURFACE_DROPS (drops));
	if (drops == self->drops)
		return;
	if (self->drops != NULL)
	{
		lrg_surface_drops_set_drink (self->drops, NULL, NULL, NULL);
		g_clear_object (&self->drops);
	}
	if (drops == NULL)
		return;
	self->drops = (LrgSurfaceDrops *) g_object_ref (drops);
	/* what it drinks is for the coat to say, spot by spot; the drops would have it drink
	 * ever slower, as a brick does, while a coat hands on what it got */
	lrg_surface_drops_set_soaking (drops, 1e3, 1e6);
	lrg_surface_drops_set_drink (drops, drink, self, NULL);
	for (i = 0; i < self->n * 2; i++)
		self->told[i] = -1000.0f;
	stamp (self);
}

gdouble
lrg_coat_water_rest_in_condition (LrgCoatWater      *self,
                                  LrgConditionStore *store,
                                  guint32            id)
{
	const gdouble room = lrg_coat_law_get_regain (&self->traits, 0.5);
	gdouble       gave = 0.0;
	gint          water;
	guint         i;

	g_return_val_if_fail (LRG_IS_COAT_WATER (self), 0.0);
	g_return_val_if_fail (LRG_IS_CONDITION_STORE (store), 0.0);
	water = lrg_condition_kinds_find_channel (lrg_condition_store_get_kinds (store), LRG_CONDITION_WATER);
	if (water < 0)
		return 0.0;
	for (i = 0; i < self->n; i++)
	{
		const gdouble area = self->level->area[i];
		const gdouble fibre = MAX (value_at (self, LRG_COAT_FIBRE, i), 0.0);
		const gdouble all = (fibre + self->between[i]) * area;
		gdouble       took, left;

		if (!(all > 0.0))
			continue;
		took = lrg_condition_store_happen (store, id, (guint) water, &self->level->position[i * 3], 0.25 * sqrt (area), all);
		took = CLAMP (took, 0.0, all);
		gave += took;
		/* what the condition had no room for stays between them */
		left = (all - took) / area;
		self->between[i] = (gfloat) left;
		if (fibre > 0.0)
			self->regain[i] = (gfloat) room;
	}
	self->dripped += gave;
	stamp (self);
	return gave;
}

gdouble
lrg_coat_water_wake_from_condition (LrgCoatWater      *self,
                                    LrgConditionStore *store,
                                    guint32            id)
{
	const LrgConditionKinds *kinds;
	const LrgCondition      *condition;
	g_autofree gdouble      *there = NULL;
	gdouble                  took = 0.0, dry_mass, room;
	gint                     water;
	guint                    i;

	g_return_val_if_fail (LRG_IS_COAT_WATER (self), 0.0);
	g_return_val_if_fail (LRG_IS_CONDITION_STORE (store), 0.0);
	kinds = lrg_condition_store_get_kinds (store);
	water = lrg_condition_kinds_find_channel ((LrgConditionKinds *) kinds, LRG_CONDITION_WATER);
	condition = lrg_condition_store_look (store, id);
	if (water < 0 || condition == NULL)
		return 0.0;
	room = lrg_coat_law_get_regain (&self->traits, 0.5);
	dry_mass = self->traits.mass / (1.0 + room);
	there = g_new0 (gdouble, self->n);
	for (i = 0; i < self->n; i++)
		there[i] = lrg_condition_get_detail (condition) >= self->n ? lrg_condition_get_at (condition, (guint) water, i) : lrg_condition_get (condition, (guint) water);
	for (i = 0; i < self->n; i++)
	{
		const gdouble area = self->level->area[i];
		gdouble       got, in;

		if (!(there[i] * area > 1e-9))
			continue;
		got = -lrg_condition_store_happen (store, id, (guint) water, &self->level->position[i * 3], 0.25 * sqrt (area), -there[i] * area) / area;
		got = CLAMP (got, 0.0, there[i]);
		took += got * area;
		/* the fibres have theirs, the rest is between */
		in = MIN (got, MAX (self->traits.soaks - self->regain[i], 0.0) * dry_mass);
		self->regain[i] += (gfloat) (in / dry_mass);
		self->between[i] += (gfloat) (got - in);
	}
	self->quiet = FALSE;
	self->arrived += took;
	stamp (self);
	return took;
}

GBytes *
lrg_coat_water_save (LrgCoatWater *self)
{
	GByteArray   *out;
	const gfloat *all[6];
	guint32       n;
	guint         k;

	g_return_val_if_fail (LRG_IS_COAT_WATER (self), NULL);
	all[0] = self->regain;
	all[1] = self->between;
	all[2] = self->grease;
	all[3] = self->soap;
	all[4] = self->oil;
	all[5] = self->flat;
	out = g_byte_array_new ();
	n = GUINT32_TO_LE (self->n);
	g_byte_array_append (out, (const guint8 *) SAVED, 8);
	g_byte_array_append (out, (const guint8 *) &n, 4);
	for (k = 0; k < 6; k++)
	{
		gboolean same = TRUE;
		guint    i, many;
		guint8   head;

		for (i = 1; same && i < self->n; i++)
			same = all[k][i] == all[k][0];
		head = same ? 1 : 0;
		many = same ? 1 : self->n;
		g_byte_array_append (out, &head, 1);
		for (i = 0; i < many; i++)
		{
			union { gfloat f; guint32 u; } v;

			v.f = all[k][i];
			v.u = GUINT32_TO_LE (v.u);
			g_byte_array_append (out, (const guint8 *) &v.u, 4);
		}
	}
	return g_byte_array_free_to_bytes (out);
}

gboolean
lrg_coat_water_load (LrgCoatWater  *self,
                     GBytes        *bytes,
                     GError       **error)
{
	static const gdouble most[6] = { 100.0, 1e5, 1.0, 1.0, 1e5, 1.0 };
	g_autofree gfloat   *read = NULL;
	gfloat              *all[6];
	const guint8        *data, *end;
	gsize                size;
	guint32              n;
	guint                k, i;

	g_return_val_if_fail (LRG_IS_COAT_WATER (self), FALSE);
	g_return_val_if_fail (bytes != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	data = (const guint8 *) g_bytes_get_data (bytes, &size);
	if (size < 12 || memcmp (data, SAVED, 8) != 0)
	{
		g_set_error_literal (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_CORRUPT, "This is no saved coat");
		return FALSE;
	}
	end = data + size;
	memcpy (&n, data + 8, 4);
	n = GUINT32_FROM_LE (n);
	data += 12;
	if (n != self->n)
	{
		g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID, "The saved coat has %u spots, this one %u", n, self->n);
		return FALSE;
	}
	read = g_new (gfloat, (gsize) n * 6);
	for (k = 0; k < 6; k++)
	{
		const guint many = data < end && *data == 1 ? 1 : n;

		if (data >= end || *data > 1 || (gsize) (end - data) < 1 + (gsize) many * 4)
			goto broken;
		data++;
		for (i = 0; i < many; i++, data += 4)
		{
			union { gfloat f; guint32 u; } v;

			memcpy (&v.u, data, 4);
			v.u = GUINT32_FROM_LE (v.u);
			if (!isfinite (v.f) || v.f < 0.0f || v.f > most[k])
				goto broken;
			read[(gsize) k * n + i] = v.f;
		}
		for (i = many; i < n; i++)
			read[(gsize) k * n + i] = read[(gsize) k * n];
	}
	if (data != end)
		goto broken;
	all[0] = self->regain;
	all[1] = self->between;
	all[2] = self->grease;
	all[3] = self->soap;
	all[4] = self->oil;
	all[5] = self->flat;
	for (k = 0; k < 6; k++)
		memcpy (all[k], read + (gsize) k * n, n * sizeof (gfloat));
	self->quiet = FALSE;
	memset (self->stale, 1, n);
	stamp (self);
	return TRUE;

broken:
	g_set_error_literal (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_CORRUPT, "The saved coat is broken");
	return FALSE;
}
