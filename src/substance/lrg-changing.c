/* lrg-changing.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgChanging.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-change-private.h"

#define MOST_CELLS 64u
#define WATER_HEAT 4186.0               /* J/(kg K) */
#define FREEZING   334e3                /* J/kg */
#define VAPOUR     2.26e6               /* J/kg at 373 K; a tenth more at 293 is left out */
#define SIGMA      5.670374e-8
#define MOST_STEPS 4000.0               /* in one call */

typedef struct
{
	gdouble temperature;
	gdouble water;
	gdouble ripeness;
	gdouble hottest;
	gdouble slack;                  /* strain it has yielded by */
	gdouble stress;
	gdouble steam;                  /* kg/(m3 s) that boil now */
	guint32 flaws;                  /* bits */
	gdouble ice;                    /* kg/kg: the part of its water that is frozen */
	gdouble inside;                 /* kg/kg of gas it made and holds in its bubbles */
	gdouble swell;                  /* m3 by m3 it was */
	gdouble would;                  /* and if all of it were soft still */
	gdouble from;                   /* m from the middle, of its inner face */
	gdouble to;
	gdouble volume;                 /* share of all */
	/* worked out in each step */
	gdouble capacity;               /* J/K by kg of the dry thing it was */
	gdouble conductivity;
} Cell;

struct _LrgChanging
{
	GObject           parent_instance;

	LrgChange        *change;
	LrgChangingShape  shape;
	gdouble           size;
	gdouble           density;              /* kg/m3 it was, dry */
	guint             n;                    /* cells, the first at the surface */
	guint             n_phases;
	guint             n_steps;
	Cell             *cells;
	gdouble          *shares;               /* kg by kg it was: cell, phase */
	gdouble          *memory;               /* cell, step */
	gdouble          *coldest;              /* K each phase has been at since it was made: cell, phase */
	gdouble           leaves;               /* kg by kg that dry from the first cell in this step */
	gdouble           pace;                 /* s of the last little step */
	gdouble           wider;                /* m by m it was, along the way inwards */
	gdouble           larger;               /* m2 by m2 of its faces */
	LrgChangeAround   below;                /* the inner end of a layer */
	gboolean          has_below;
	gdouble           vapour;
	gdouble           gas;
	gdouble           heat;
	gdouble           taken;
};

G_DEFINE_FINAL_TYPE (LrgChanging, lrg_changing, G_TYPE_OBJECT)
G_DEFINE_BOXED_TYPE (LrgChangeAround, lrg_change_around, lrg_change_around_copy, lrg_change_around_free)

GType
lrg_changing_shape_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CHANGING_PLATE, "LRG_CHANGING_PLATE", "plate" },
			{ LRG_CHANGING_LAYER, "LRG_CHANGING_LAYER", "layer" },
			{ LRG_CHANGING_BAR, "LRG_CHANGING_BAR", "bar" },
			{ LRG_CHANGING_BALL, "LRG_CHANGING_BALL", "ball" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgChangingShape", values));
	}
	return type;
}

void
lrg_change_around_init (LrgChangeAround *self)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->temperature = 293.15;
	self->film = 8.0;
	self->emissivity = 0.9;
	self->vapour = 1170.0;
	self->pressure = 101325.0;
}

LrgChangeAround *
lrg_change_around_copy (const LrgChangeAround *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_change_around_free (LrgChangeAround *self)
{
	g_free (self);
}

/* Pa of vapour over water: Magnus, by Alduchov and Eskridge (1996), below the
 * boiling point; above it by the heat it takes */
static gdouble
vapour_pressure (gdouble temperature)
{
	const gdouble c = CLAMP (temperature, 200.0, 373.15) - 273.15;
	const gdouble p = 610.94 * exp (17.625 * c / (243.04 + c));

	return temperature > 373.15 ? p * exp (VAPOUR / 461.5 * (1.0 / 373.15 - 1.0 / temperature)) : p;
}

static gdouble
boiling_point (gdouble pressure)
{
	return 1.0 / (1.0 / 373.15 - 461.5 / VAPOUR * log (CLAMP (pressure, 100.0, 2e7) / 101325.0));
}

/* ==== numbers of what a cell is ==== */

static gdouble
mix_of (LrgChanging *self,
        guint        cell,
        PhaseNumber  which,
        const gchar *name,
        gdouble      otherwise)
{
	const Cell    *c = &self->cells[cell];
	const gdouble *shares = self->shares + cell * self->n_phases;
	/* a crack goes through what is brittle, however tough the rest is */
	const gboolean weakest = name == NULL ? which == PHASE_TOUGHNESS || which == PHASE_BREAKS : g_str_equal (name, "toughness") || g_str_equal (name, "strain-at-break");
	gdouble        sum = 0.0;
	gdouble        mass = 0.0;
	guint          p;

	for (p = 0; p < self->n_phases; p++)
	{
		const Phase *phase = &g_array_index (self->change->phases, Phase, p);
		gdouble      x;

		if (shares[p] <= 1e-12)
			continue;
		x = _lrg_change_phase_number (phase, name == NULL ? phase->fast[which] : _lrg_change_find_curve (phase, name), name != NULL ? name : "", c->temperature, c->water,
		                              c->ripeness);
		if (name == NULL && which == PHASE_SOFTENS)
			/* what is left of its strength: a line down to where it is soft */
			x = isfinite (x) ? CLAMP ((x - c->temperature) / MAX (x - 293.15, 1.0), 0.02, 1.0) : 1.0;
		else if (name == NULL && !isfinite (x) && (which == PHASE_EXPANSION || which == PHASE_SWELLS || which == PHASE_SHRINKS || which == PHASE_SETS))
			x = 0.0;                /* what says nothing of it does not do it */
		if (!isfinite (x))
			continue;
		sum += weakest ? shares[p] / MAX (x, 1e-12) : shares[p] * x;
		mass += shares[p];
	}
	return mass > 0.0 ? (weakest ? mass / sum : sum / mass) : otherwise;
}

static gdouble
dry_mass (const LrgChanging *self,
          guint              cell)
{
	const gdouble *shares = self->shares + cell * self->n_phases;
	gdouble        sum = 0.0;
	guint          p;

	for (p = 0; p < self->n_phases; p++)
		sum += shares[p];
	return sum;
}

static void
work_out (LrgChanging *self,
          guint        i)
{
	Cell *c = &self->cells[i];

	c->capacity = MAX (dry_mass (self, i) * mix_of (self, i, PHASE_HEAT_CAPACITY, NULL, 1000.0), 1.0) + c->water * WATER_HEAT;
	c->conductivity = MAX (mix_of (self, i, PHASE_CONDUCTIVITY, NULL, 1.0), 1e-4);
	c->conductivity += 0.6 * MIN (c->water, 0.5);
}

static void
lrg_changing_finalize (GObject *object)
{
	LrgChanging *self = LRG_CHANGING (object);

	g_clear_object (&self->change);
	g_free (self->cells);
	g_free (self->shares);
	g_free (self->memory);
	g_free (self->coldest);
	G_OBJECT_CLASS (lrg_changing_parent_class)->finalize (object);
}

static void
lrg_changing_class_init (LrgChangingClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_changing_finalize;
}

static void
lrg_changing_init (LrgChanging *self)
{
	self->pace = 1e-3;
	self->wider = self->larger = 1.0;
}

LrgChanging *
lrg_changing_new (LrgChange        *change,
                  LrgChangingShape  shape,
                  gdouble           size,
                  guint             cells)
{
	LrgChanging *self;
	const guint  power = shape == LRG_CHANGING_BAR ? 2u : shape == LRG_CHANGING_BALL ? 3u : 1u;
	gdouble      reach;
	guint        i;

	g_return_val_if_fail (LRG_IS_CHANGE (change), NULL);
	self = g_object_new (LRG_TYPE_CHANGING, NULL);
	self->change = g_object_ref (change);
	self->shape = shape;
	self->size = make_within (size, 1e-6, 1e3);
	self->n = CLAMP (cells, 1u, MOST_CELLS);
	self->n_phases = change->phases->len;
	self->n_steps = change->n_steps;
	self->cells = g_new0 (Cell, self->n);
	self->shares = g_new0 (gdouble, self->n * self->n_phases);
	self->memory = g_new0 (gdouble, self->n * MAX (self->n_steps, 1u));
	self->coldest = g_new0 (gdouble, self->n * self->n_phases);
	reach = shape == LRG_CHANGING_LAYER ? self->size : 0.5 * self->size;
	for (i = 0; i < self->n; i++)
	{
		Cell *c = &self->cells[i];

		c->to = reach * (1.0 - (gdouble) i / self->n);
		c->from = i + 1u < self->n ? reach * (1.0 - (gdouble) (i + 1u) / self->n) : 0.0;
		c->volume = (pow (c->to, power) - pow (c->from, power)) / pow (reach, power);
		c->temperature = c->hottest = 293.15;
		c->water = change->water;
		c->swell = c->would = 1.0;
		c->ripeness = change->ripeness;
		self->shares[i * self->n_phases + change->first] = 1.0;
	}
	for (i = 0; i < self->n * self->n_phases; i++)
		self->coldest[i] = 293.15;
	self->density = make_within (mix_of (self, 0, PHASE_DENSITY, NULL, 1000.0), 0.1, 1e5);
	return self;
}

LrgChange *
lrg_changing_get_change (LrgChanging *self)
{
	g_return_val_if_fail (LRG_IS_CHANGING (self), NULL);
	return self->change;
}

void
lrg_changing_set_temperature (LrgChanging *self,
                              gdouble      temperature)
{
	guint i;

	g_return_if_fail (LRG_IS_CHANGING (self));
	if (!(temperature > 0.0) || !isfinite (temperature))
		return;
	for (i = 0; i < self->n * self->n_phases; i++)
		self->coldest[i] = MIN (self->coldest[i], temperature);
	for (i = 0; i < self->n; i++)
	{
		self->cells[i].temperature = MIN (temperature, 1e5);
		self->cells[i].hottest = MAX (self->cells[i].hottest, temperature);
	}
}

void
lrg_changing_set_water (LrgChanging *self,
                        gdouble      water)
{
	guint i;

	g_return_if_fail (LRG_IS_CHANGING (self));
	for (i = 0; i < self->n; i++)
	{
		self->cells[i].water = make_within (water, 0.0, 100.0);
		self->cells[i].ice = 0.0;
	}
}

void
lrg_changing_set_below (LrgChanging           *self,
                        const LrgChangeAround *below)
{
	g_return_if_fail (LRG_IS_CHANGING (self));
	self->has_below = below != NULL && self->shape == LRG_CHANGING_LAYER;
	if (self->has_below)
	{
		self->below = *below;
		self->below.temperature = make_within (below->temperature, 1.0, 1e5);
		self->below.film = make_within (below->film, 0.0, 1e7);
		self->below.emissivity = make_within (below->emissivity, 0.0, 1.0);
	}
}

/* How far something that rises has moved its cells apart. */
static gdouble
thick (const LrgChanging *self,
       guint              cell)
{
	const Cell *c = &self->cells[cell];

	return (c->to - c->from) * (self->shape == LRG_CHANGING_PLATE || self->shape == LRG_CHANGING_LAYER ? c->swell : self->wider);
}

static gdouble
liquid_share (const Cell *cell)
{
	return cell->ice > 0.0 && cell->water > 0.0 ? 1.0 - MIN (cell->ice / cell->water, 1.0) : 1.0;
}

/* ==== time ==== */

/* (a, b, c) x = d, one row each; @a[0] and @c[n - 1] are not read */
static void
solve_row (gdouble *a,
           gdouble *b,
           gdouble *c,
           gdouble *d,
           guint    n)
{
	guint i;

	for (i = 1; i < n; i++)
	{
		const gdouble m = a[i] / b[i - 1u];

		b[i] -= m * c[i - 1u];
		d[i] -= m * d[i - 1u];
	}
	d[n - 1u] /= b[n - 1u];
	for (i = n - 1u; i-- > 0;)
		d[i] = (d[i] - c[i] * d[i + 1u]) / b[i];
}

/* m2 of the face between a cell and the one within it, by m3 of all; of the
 * surface for G_MAXUINT */
static gdouble
face_of (const LrgChanging *self,
         guint              cell)
{
	const guint   power = self->shape == LRG_CHANGING_BAR ? 2u : self->shape == LRG_CHANGING_BALL ? 3u : 1u;
	const gdouble reach = self->cells[0].to;
	const gdouble x = cell == G_MAXUINT ? reach : self->cells[cell].from;

	return self->larger * power * pow (x / reach, power - 1u) / reach;
}

/* How fast the surface dries, or is dewed, by m3 of the whole. */
static void
find_drying (LrgChanging           *self,
             const LrgChangeAround *around,
             gdouble               *out_goes,
             gdouble               *out_steep)
{
	const Cell   *outer = &self->cells[0];
	const gdouble t = MIN (outer->temperature, boiling_point (around->pressure));
	const gdouble p = vapour_pressure (t);
	const gdouble holds = MAX (mix_of (self, 0, PHASE_HOLDS, NULL, 0.0), 0.0);
	/* what is bound gives less off than open water, and takes some from the air */
	const gdouble active = holds > 0.0 ? -expm1 (-outer->water / holds) : outer->water > 0.0 ? 1.0 : 0.0;
	/* film of heat and film of vapour are one (Lewis): kg/(m2 s) by Pa */
	const gdouble film = 0.622 * around->film / (1005.0 * around->pressure) * face_of (self, G_MAXUINT);

	*out_goes = *out_steep = 0.0;
	if (film <= 0.0 || around->vapour < 0.0 || (outer->water <= 0.0 && (holds <= 0.0 ? around->vapour <= p : around->vapour <= 0.0)))
		return;
	*out_goes = film * (active * p - around->vapour);
	*out_steep = film * MAX (active, 1e-3) * p * VAPOUR / (461.5 * t * t);
}

static void
warm (LrgChanging           *self,
      const LrgChangeAround *around,
      gdouble                dt)
{
	const guint n = self->n;
	gdouble     a[MOST_CELLS] = { 0.0 };
	gdouble     b[MOST_CELLS] = { 0.0 };
	gdouble     c[MOST_CELLS] = { 0.0 };
	gdouble     d[MOST_CELLS] = { 0.0 };
	gdouble     before[MOST_CELLS];
	gdouble     goes = 0.0;         /* kg/(m3 s) that dry, by m3 of the whole */
	gdouble     steep = 0.0;        /* and more of it for each kelvin */
	guint       i;

	find_drying (self, around, &goes, &steep);
	/* Everything by m3 of the whole.  The surface takes heat through half its own
	 * cell. */
	for (i = 0; i < n; i++)
	{
		Cell *cell = &self->cells[i];

		before[i] = cell->temperature;
		b[i] = cell->capacity * self->density * cell->volume / dt;
		d[i] = b[i] * cell->temperature + around->mixing * self->density * cell->volume;
	}
	{
		Cell         *outer = &self->cells[0];
		const gdouble t = outer->temperature;
		const gdouble ta = around->temperature;
		const gdouble film = around->film + around->emissivity * SIGMA * (t * t + ta * ta) * (t + ta);
		const gdouble half = 0.5 * thick (self, 0) / outer->conductivity;
		const gdouble g = face_of (self, G_MAXUINT) / (1.0 / MAX (film, 1e-12) + half);

		b[0] += g;
		d[0] += g * ta;
		/* what dries takes its heat at the same time: J/K and J of it in this step */
		if (steep > 0.0)
		{
			b[0] += VAPOUR * steep;
			d[0] += VAPOUR * (steep * t - goes);
		}
	}
	if (self->has_below)
	{
		const Cell   *inner = &self->cells[n - 1u];
		const gdouble t = inner->temperature;
		const gdouble tb = self->below.temperature;
		const gdouble film = self->below.film + self->below.emissivity * SIGMA * (t * t + tb * tb) * (t + tb);
		const gdouble g = 1.0 / self->cells[0].to / (1.0 / MAX (film, 1e-12) + 0.5 * thick (self, n - 1u) / inner->conductivity);

		b[n - 1u] += g;
		d[n - 1u] += g * tb;
	}
	for (i = 0; i + 1u < n; i++)
	{
		const Cell   *one = &self->cells[i];
		const Cell   *two = &self->cells[i + 1u];
		const gdouble g = face_of (self, i) / (0.5 * thick (self, i) / one->conductivity + 0.5 * thick (self, i + 1u) / two->conductivity);

		b[i] += g;
		c[i] = -g;
		b[i + 1u] += g;
		a[i + 1u] = -g;
	}
	solve_row (a, b, c, d, n);
	for (i = 0; i < n; i++)
	{
		Cell *cell = &self->cells[i];

		cell->temperature = make_within (d[i], 0.1, 1e5);
	}
	self->leaves = 0.0;
	if (steep > 0.0)
	{
		Cell         *outer = &self->cells[0];
		const gdouble holds = MAX (mix_of (self, 0, PHASE_HOLDS, NULL, 0.0), 0.0);
		const gdouble p = vapour_pressure (MIN (outer->temperature, boiling_point (around->pressure)));
		const gdouble rests = around->vapour >= 0.999 * p ? HUGE_VAL : -holds * log1p (-around->vapour / p);
		const gdouble wants = (goes + steep * (outer->temperature - before[0])) * dt / (self->density * outer->volume);

		/* It dries as far as the air lets it, or takes as much; dew that is more
		 * than it can hold drips off and is not for here.  The heat of what did not
		 * go after all stays. */
		if (wants > 0.0)
			self->leaves = MIN (wants, isfinite (rests) ? CLAMP (outer->water - rests, 0.0, outer->water) : 0.0);
		else
			self->leaves = outer->water > 5.0 ? 0.0 : MAX (wants, MIN (outer->water - rests, 0.0));
		outer->temperature += (wants - self->leaves) * VAPOUR / outer->capacity;
		self->heat += outer->volume * self->leaves * VAPOUR;
	}
	for (i = 0; i < n; i++)
		/* what came in is what they have more */
		self->heat += self->cells[i].volume * self->cells[i].capacity * (self->cells[i].temperature - before[i]);
}

/* Water in a cell freezes and melts at 273.15 K, held up by the heat of it. */
static void
freeze (LrgChanging *self)
{
	guint i;

	for (i = 0; i < self->n; i++)
	{
		Cell   *cell = &self->cells[i];
		gdouble more;

		if (cell->ice > cell->water)
		{
			/* it went off as vapour */
			cell->ice = cell->water;
		}
		if (cell->water <= 0.0 || (cell->temperature >= 273.15 && cell->ice <= 0.0) || (cell->temperature < 273.15 && cell->ice >= cell->water))
			continue;
		more = CLAMP ((273.15 - cell->temperature) * cell->capacity / FREEZING, -cell->ice, cell->water - cell->ice);
		cell->ice += more;
		cell->temperature += more * FREEZING / cell->capacity;
		self->taken -= cell->volume * more * FREEZING;
	}
}

/* What has bubbles grows by them while it is soft: the gas in them by its warmth, by the
 * vapour that joins it, and by what yeast makes.  What has set stays as it is, and lets
 * the gas out.  Returns the most any part grew. */
static gdouble
rise (LrgChanging           *self,
      const LrgChangeAround *around)
{
	const gdouble share = self->change->gas_share;
	const gdouble dry_air = 101325.0 - 2339.0;      /* at first: 20 degrees, damp */
	gdouble       all = 0.0;
	gdouble       most = 0.0;
	guint         i;

	if (share <= 0.0)
		return 0.0;
	for (i = 0; i < self->n; i++)
	{
		Cell         *cell = &self->cells[i];
		const gdouble before = cell->swell;
		const gdouble set = make_within (mix_of (self, i, PHASE_SETS, NULL, 0.0), 0.0, 1.0);
		const gdouble vapour = cell->water > 0.0 ? vapour_pressure (cell->temperature) : 0.0;
		/* mol by mol at first: CO2 has 188.9 J/(kg K) */
		const gdouble amount = 1.0 + cell->inside * self->density * 188.9 * 293.15 / (dry_air * share);
		const gdouble room = MAX (around->pressure - vapour, 0.1 * around->pressure);
		/* walls of bubbles tear when they are stretched too far */
		const gdouble gas = MIN (amount * cell->temperature / 293.15 * dry_air / room, 5.0);
		const gdouble kept = cell->inside * (1.0 - set);

		const gdouble would = 1.0 - share + share * gas;

		/* only what comes on top moves the part that is still soft */
		cell->swell = MAX (cell->swell + (1.0 - set) * (would - cell->would), 0.05);
		cell->would = would;
		if (kept < cell->inside && set > 0.0)
		{
			self->gas += cell->volume * (cell->inside - kept);
			cell->inside = kept;
		}
		all += cell->volume * cell->swell;
		most = MAX (most, fabs (cell->swell - before));
	}
	if (self->shape == LRG_CHANGING_BAR)
		self->wider = self->larger = sqrt (all);
	else if (self->shape == LRG_CHANGING_BALL)
	{
		self->wider = cbrt (all);
		self->larger = self->wider * self->wider;
	}
	return most;
}

/* What is hotter than its water can be gives steam.  Asked for twice in a step: for what
 * the warmth of the step does, and for the water that its changes set free.  Left for the
 * step after, that would come off in the time of that one, which may be a frame. */
static void
boil (LrgChanging           *self,
      const LrgChangeAround *around,
      gdouble                dt)
{
	guint i;

	for (i = 0; i < self->n; i++)
	{
		Cell         *cell = &self->cells[i];
		const gdouble over = cell->temperature - boiling_point (around->pressure);
		gdouble       boils;

		if (over <= 0.0 || cell->water <= 0.0)
			continue;
		boils = MIN (cell->water, over * cell->capacity / VAPOUR);
		cell->water -= boils;
		cell->temperature -= boils * VAPOUR / cell->capacity;
		cell->capacity -= boils * WATER_HEAT;
		self->heat -= cell->volume * boils * WATER_HEAT * cell->temperature;
		cell->steam += boils * self->density / dt;
		self->vapour += cell->volume * boils;
	}
}

/* Water goes to where less is, and from the surface into the air. */
static void
dry (LrgChanging           *self,
     const LrgChangeAround *around,
     gdouble                dt)
{
	const guint n = self->n;
	Cell       *outer = &self->cells[0];
	gdouble     wettest = 0.0;
	gdouble     carried = 0.0;
	gdouble     all = 0.0;
	guint       i;

	for (i = 0; i < n; i++)
	{
		wettest = MAX (wettest, self->cells[i].water);
		self->cells[i].steam = 0.0;
	}
	if (wettest <= 0.0 && self->leaves == 0.0)
		return;
	/* its heat of boiling is gone since warm() */
	outer->water = MAX (outer->water - self->leaves, 0.0);
	outer->capacity -= self->leaves * WATER_HEAT;
	self->vapour += outer->volume * self->leaves;
	self->heat -= outer->volume * self->leaves * WATER_HEAT * outer->temperature;
	if (n > 1u && wettest > 0.0)
	{
		gdouble a[MOST_CELLS] = { 0.0 };
		gdouble b[MOST_CELLS] = { 0.0 };
		gdouble c[MOST_CELLS] = { 0.0 };
		gdouble d[MOST_CELLS] = { 0.0 };

		for (i = 0; i < n; i++)
		{
			b[i] = self->cells[i].volume / dt;
			d[i] = b[i] * self->cells[i].water;
		}
		for (i = 0; i + 1u < n; i++)
		{
			const gdouble one = liquid_share (&self->cells[i]) * MAX (mix_of (self, i, PHASE_DRAWS, NULL, 1e-9), 0.0);
			const gdouble two = liquid_share (&self->cells[i + 1u]) * MAX (mix_of (self, i + 1u, PHASE_DRAWS, NULL, 1e-9), 0.0);
			const gdouble way = 0.5 * (thick (self, i) + thick (self, i + 1u));
			const gdouble g = face_of (self, i) * (one + two > 0.0 ? 2.0 * one * two / (one + two) : 0.0) / way;

			b[i] += g;
			c[i] = -g;
			b[i + 1u] += g;
			a[i + 1u] = -g;
		}
		solve_row (a, b, c, d, n);
		for (i = 0; i < n; i++)
		{
			Cell         *cell = &self->cells[i];
			const gdouble more = MAX (d[i], 0.0) - cell->water;

			cell->water += more;
			cell->capacity += more * WATER_HEAT;
			carried += cell->volume * more * WATER_HEAT * cell->temperature;
			all += cell->volume * cell->capacity;
		}
		/* water comes with the heat of where it was: nothing is made on the way */
		for (i = 0; i < n; i++)
			self->cells[i].temperature = MAX (self->cells[i].temperature - carried / all, 1.0);
	}
	boil (self, around, dt);
}

static gdouble
turn (LrgChanging           *self,
      const LrgChangeAround *around,
      gdouble                dt)
{
	gdouble most = 0.0;
	guint   i;
	guint   s;

	for (i = 0; i < self->n; i++)
	{
		Cell    *cell = &self->cells[i];
		gdouble *shares = self->shares + i * self->n_phases;
		gdouble *coldest = self->coldest + i * self->n_phases;
		gdouble  first = cell->temperature;     /* before its steps warm it */
		guint    p;

		for (s = 0; s < self->n_steps; s++)
		{
			const Step   *step = &g_array_index (self->change->steps, Step, s);
			LrgChangeCase what;
			gdouble       part;
			gdouble       mass;
			gdouble       old;

			if (shares[step->from] <= 1e-12)
				continue;
			what.change = self->change;
			what.step = s;
			what.temperature = cell->temperature;
			what.coldest = coldest[step->from];
			what.seconds = dt;
			what.pressure = around->press;
			what.water = cell->water * liquid_share (cell);
			what.mixing = around->mixing;
			what.share = shares[step->from];
			what.done = shares[step->to];
			what.ripeness = cell->ripeness;
			what.heat_capacity = cell->capacity;
			what.heat = step->heat;
			what.memory = &self->memory[i * self->n_steps + s];
			part = make_within (step->law (&what, step->user_data), 0.0, 1.0);
			mass = part * shares[step->from];
			if (step->water < 0.0)
				/* it cannot bind more water than there is */
				mass = MIN (mass, cell->water / -step->water);
			if (mass <= 0.0)
				continue;
			most = MAX (most, mass);
			shares[step->from] -= mass;
			old = shares[step->to];
			shares[step->to] += mass * (1.0 - step->water - step->gas - step->also_share);
			if (step->also >= 0)
				shares[step->also] += mass * step->also_share;
			if (shares[step->to] > old)
			{
				const gdouble made = shares[step->to];

				/* what is new has not been cold yet, and is not ripe */
				coldest[step->to] = (coldest[step->to] * old + cell->temperature * (made - old)) / made;
				if (step->fresh)
					cell->ripeness = (cell->ripeness * old + self->change->ripeness * (made - old)) / made;
			}
			cell->water += mass * step->water;
			if (self->change->gas_share > 0.0 && step->from == step->to)
				cell->inside += mass * step->gas;       /* yeast: into its bubbles */
			else
				self->gas += cell->volume * mass * step->gas;
			self->taken += cell->volume * mass * step->heat;
			cell->temperature = make_within (cell->temperature - mass * step->heat / cell->capacity, 0.1, 1e5);
		}
		/* what it is made of now holds another heat at the same temperature: that
		 * is a part of what its steps give and take */
		{
			const gdouble was = cell->capacity;

			work_out (self, i);
			self->taken -= cell->volume * (cell->capacity - was) * cell->temperature;
		}
		if (self->change->ripens)
		{
			const Step   *step = &g_array_index (self->change->steps, Step, self->n_steps);
			LrgChangeCase what = { 0 };
			gdouble       more;

			what.change = self->change;
			what.step = self->n_steps;
			what.temperature = cell->temperature;
			what.coldest = cell->temperature;
			what.seconds = dt;
			what.water = cell->water;
			what.ripeness = cell->ripeness;
			more = step->law (&what, step->user_data);
			if (isfinite (more))
				cell->ripeness += more;
		}
		for (p = 0; p < self->n_phases; p++)
			coldest[p] = MIN (coldest[p], MIN (first, cell->temperature));
		cell->hottest = MAX (cell->hottest, cell->temperature);
	}
	return most;
}

/* Parts that would like to be longer than others press, the others pull.  All of
 * a section keep one length. */
static void
strain (LrgChanging *self,
        gdouble      dt)
{
	gdouble free[MOST_CELLS];
	gdouble stiff[MOST_CELLS];
	gdouble mean = 0.0;
	gdouble sum = 0.0;
	guint   i;
	guint   f;

	if (self->change->flaws->len == 0)
		return;
	for (i = 0; i < self->n; i++)
	{
		const Cell *cell = &self->cells[i];

		free[i] = mix_of (self, i, PHASE_EXPANSION, NULL, 0.0) * (cell->temperature - self->change->reference) + mix_of (self, i, PHASE_SWELLS, NULL, 0.0) -
		          mix_of (self, i, PHASE_SHRINKS, NULL, 0.0) * MAX (self->change->water - cell->water, 0.0) + cell->slack;
		stiff[i] = mix_of (self, i, PHASE_STIFFNESS, NULL, 0.0) / (1.0 - make_within (mix_of (self, i, PHASE_POISSON, NULL, 0.25), 0.0, 0.49));
		/* what is hot or cracked holds little */
		stiff[i] *= cell->flaws != 0 ? 1e-3 : 1.0;
		mean += stiff[i] * cell->volume * free[i];
		sum += stiff[i] * cell->volume;
	}
	mean = sum > 0.0 ? mean / sum : 0.0;
	for (i = 0; i < self->n; i++)
	{
		Cell         *cell = &self->cells[i];
		const gdouble cools = mix_of (self, i, PHASE_SOFTENS, NULL, 1.0);
		const gdouble breaks = mix_of (self, i, PHASE_BREAKS, NULL, 0.0);
		const gdouble tension = mix_of (self, i, PHASE_TENSION, NULL, HUGE_VAL);
		const gdouble tough = mix_of (self, i, PHASE_TOUGHNESS, NULL, HUGE_VAL);
		const gdouble yields = breaks >= 0.01 || cools < 0.5 ? mix_of (self, i, PHASE_YIELD, NULL, tension) * cools : HUGE_VAL;
		LrgFlawCase   what;

		cell->stress = stiff[i] * (mean - free[i]);
		if (fabs (cell->stress) > yields && stiff[i] > 0.0)
		{
			/* it gives, and keeps that */
			cell->slack += (fabs (cell->stress) - yields) / stiff[i] * (cell->stress > 0.0 ? 1.0 : -1.0);
			cell->stress = copysign (yields, cell->stress);
		}
		what.change = self->change;
		what.temperature = cell->temperature;
		what.water = cell->water;
		what.stress = cell->stress;
		/* a flaw of a twentieth of a millimetre is always there */
		what.strength = MIN (tension, tough / (1.12 * sqrt (G_PI * 5e-5)));
		what.steam = cell->steam;
		what.ice = cell->ice;
		what.compression = mix_of (self, i, PHASE_COMPRESSION, NULL, 0.0);
		what.depth = self->cells[0].to - 0.5 * (cell->from + cell->to);
		what.seconds = dt;
		for (f = 0; f < self->change->flaws->len; f++)
		{
			const Flaw *flaw = &g_array_index (self->change->flaws, Flaw, f);

			what.flaw = f;
			if ((cell->flaws & (1u << f)) == 0 && flaw->law (&what, flaw->user_data) >= 1.0)
			{
				cell->flaws |= 1u << f;
				/* a crack lets go of what has pulled it open */
				cell->slack += stiff[i] > 0.0 ? cell->stress / stiff[i] : 0.0;
				cell->stress = 0.0;
			}
		}
	}
}

void
lrg_changing_step (LrgChanging           *self,
                   const LrgChangeAround *around,
                   gdouble                seconds)
{
	LrgChangeAround sane;
	gdouble         left;
	guint           i;

	g_return_if_fail (LRG_IS_CHANGING (self) && around != NULL);
	if (!(seconds > 0.0) || !isfinite (seconds))
		return;
	sane.temperature = make_within (around->temperature, 1.0, 1e5);
	sane.film = make_within (around->film, 0.0, 1e7);
	sane.emissivity = make_within (around->emissivity, 0.0, 1.0);
	sane.vapour = around->vapour < 0.0 ? -1.0 : make_within (around->vapour, 0.0, 1e7);
	sane.pressure = make_within (around->pressure, 100.0, 1e9);
	sane.press = make_within (around->press, 0.0, 1e12);
	sane.mixing = make_within (around->mixing, 0.0, 1e6);
	left = seconds;
	while (left > 0.0)
	{
		gdouble before[MOST_CELLS];
		gdouble warmed[MOST_CELLS];
		gdouble moved = 0.0;
		gdouble turned;
		gdouble wet = self->cells[0].water;
		gdouble dt = CLAMP (self->pace, seconds / MOST_STEPS, left);

		for (i = 0; i < self->n; i++)
		{
			work_out (self, i);
			before[i] = self->cells[i].temperature;
		}
		if (left - dt < 1e-9 * seconds)
			dt = left;
		{
			/* a sudden quench: no more than ten kelvin at a time at the surface */
			const Cell   *outer = &self->cells[0];
			const gdouble g = face_of (self, G_MAXUINT) / (1.0 / MAX (sane.film, 1e-12) + 0.5 * thick (self, 0) / outer->conductivity);
			const gdouble rate = g * fabs (sane.temperature - outer->temperature) / (outer->capacity * self->density * outer->volume);

			if (rate * dt > 10.0)
				dt = MAX (10.0 / rate, MIN (left, seconds / MOST_STEPS));
		}
		warm (self, &sane, dt);
		for (i = 0; i < self->n; i++)
			warmed[i] = self->cells[i].temperature;
		dry (self, &sane, dt);
		freeze (self);
		turned = turn (self, &sane, dt);
		boil (self, &sane, dt);
		turned = MAX (turned, 0.5 * rise (self, &sane));
		/* a skin that dries is to be seen drying */
		turned = MAX (turned, 2.0 * fabs (self->cells[0].water - wet));
		strain (self, dt);
		for (i = 0; i < self->n; i++)
		{
			const gdouble by = fabs (self->cells[i].temperature - before[i]);

			/* Heat that melts and boils is taken after the step has let in as much as
			 * comes into something that warms up: less than comes.  Two kelvin of it are
			 * enough at a time. */
			moved = MAX (moved, MAX (by, 4.0 * MIN (warmed[i] - before[i], warmed[i] - self->cells[i].temperature)));
		}
		self->pace = dt * CLAMP (MIN (8.0 / MAX (moved, 1e-9), 0.05 / MAX (turned, 1e-9)), 0.25, 1.6);
		self->pace = CLAMP (self->pace, 1e-5, 3600.0);
		left -= dt;
	}
}

/* ==== asking ==== */

static guint
cell_at (const LrgChanging *self,
         gdouble            depth)
{
	return MIN ((guint) (make_within (depth, 0.0, 1.0) * self->n), self->n - 1u);
}

#define MEAN_OF(self, depth, expression) \
	G_STMT_START { \
		gdouble mean_sum = 0.0; \
		guint   i; \
		if (depth >= 0.0) \
		{ \
			i = cell_at (self, depth); \
			return expression; \
		} \
		for (i = 0; i < self->n; i++) \
			mean_sum += self->cells[i].volume * (expression); \
		return mean_sum; \
	} G_STMT_END

gdouble
lrg_changing_get_temperature (LrgChanging *self,
                              gdouble      depth)
{
	g_return_val_if_fail (LRG_IS_CHANGING (self), 0.0);
	MEAN_OF (self, depth, self->cells[i].temperature);
}

gdouble
lrg_changing_get_water (LrgChanging *self,
                        gdouble      depth)
{
	g_return_val_if_fail (LRG_IS_CHANGING (self), 0.0);
	MEAN_OF (self, depth, self->cells[i].water);
}

gdouble
lrg_changing_get_ripeness (LrgChanging *self,
                           gdouble      depth)
{
	g_return_val_if_fail (LRG_IS_CHANGING (self), 0.0);
	MEAN_OF (self, depth, self->cells[i].ripeness);
}

static gdouble
share_of (LrgChanging *self,
          guint        phase,
          gdouble      depth)
{
	gdouble part = 0.0;
	gdouble all = 0.0;
	guint   i;

	for (i = 0; i < self->n; i++)
		if (depth < 0.0 || i == cell_at (self, depth))
		{
			part += self->cells[i].volume * self->shares[i * self->n_phases + phase];
			all += self->cells[i].volume * dry_mass (self, i);
		}
	return all > 0.0 ? part / all : 0.0;
}

gdouble
lrg_changing_get_share (LrgChanging *self,
                        const gchar *phase,
                        gdouble      depth)
{
	gint which;

	g_return_val_if_fail (LRG_IS_CHANGING (self), 0.0);
	which = lrg_change_find_phase (self->change, phase);
	return which >= 0 ? share_of (self, (guint) which, depth) : 0.0;
}

const gchar *
lrg_changing_get_name (LrgChanging *self,
                       gdouble      depth)
{
	const Phase *phase;
	gdouble      most = -1.0;
	guint        which = 0;
	guint        p;

	g_return_val_if_fail (LRG_IS_CHANGING (self), NULL);
	for (p = 0; p < self->n_phases; p++)
	{
		const gdouble share = share_of (self, p, depth);

		if (share > most)
		{
			most = share;
			which = p;
		}
	}
	phase = &g_array_index (self->change->phases, Phase, which);
	return phase->becomes != NULL ? phase->becomes : phase->name;
}

gdouble
lrg_changing_get_flaw (LrgChanging *self,
                       const gchar *name)
{
	gdouble sum = 0.0;
	guint   f;
	guint   i;

	g_return_val_if_fail (LRG_IS_CHANGING (self) && name != NULL, 0.0);
	for (f = 0; f < self->change->flaws->len; f++)
		if (g_str_equal (g_array_index (self->change->flaws, Flaw, f).name, name))
			for (i = 0; i < self->n; i++)
				if (self->cells[i].flaws & (1u << f))
					sum += self->cells[i].volume;
	return MIN (sum, 1.0);
}

gdouble
lrg_changing_get_stress (LrgChanging *self,
                         gdouble      depth)
{
	g_return_val_if_fail (LRG_IS_CHANGING (self), 0.0);
	return self->cells[cell_at (self, depth)].stress;
}

gdouble
lrg_changing_get_mass (LrgChanging *self)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_CHANGING (self), 0.0);
	for (i = 0; i < self->n; i++)
		sum += self->cells[i].volume * (dry_mass (self, i) + self->cells[i].water + self->cells[i].inside);
	return sum;
}

void
lrg_changing_get_given (LrgChanging *self,
                        gdouble     *out_vapour,
                        gdouble     *out_gas,
                        gdouble     *out_heat,
                        gdouble     *out_steps)
{
	g_return_if_fail (LRG_IS_CHANGING (self));
	if (out_vapour != NULL)
		*out_vapour = self->vapour;
	if (out_gas != NULL)
		*out_gas = self->gas;
	if (out_heat != NULL)
		*out_heat = self->heat;
	if (out_steps != NULL)
		*out_steps = self->taken;
}

gdouble
lrg_changing_get_heat (LrgChanging *self)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_CHANGING (self), 0.0);
	for (i = 0; i < self->n; i++)
	{
		work_out (self, i);
		sum += self->cells[i].volume * self->cells[i].capacity * self->cells[i].temperature;
	}
	return sum;
}

/* A flaw may leave only a part of all that holds: `leaves`. */
static gdouble
what_is_left (const LrgChanging *self,
              guint              cell,
              const gchar       *property)
{
	static const gchar *const holds[] = { "tensile-strength", "compressive-strength", "shear-strength", "bending-strength", "yield-strength", "stiffness", NULL };
	gdouble                   left = 1.0;
	guint                     f;

	if (self->cells[cell].flaws == 0 || !g_strv_contains (holds, property))
		return 1.0;
	for (f = 0; f < self->change->flaws->len; f++)
		if (self->cells[cell].flaws & (1u << f))
			left *= make_within (lrg_change_get_flaw_number (self->change, f, "leaves", 1.0), 0.0, 1.0);
	return left;
}

gdouble
lrg_changing_get_swell (LrgChanging *self,
                        gdouble      depth)
{
	g_return_val_if_fail (LRG_IS_CHANGING (self), 0.0);
	MEAN_OF (self, depth, self->cells[i].swell);
}

gdouble
lrg_changing_get_ice (LrgChanging *self,
                      gdouble      depth)
{
	g_return_val_if_fail (LRG_IS_CHANGING (self), 0.0);
	MEAN_OF (self, depth, self->cells[i].ice);
}

gdouble
lrg_changing_get_depth_of (LrgChanging *self,
                           const gchar *phase,
                           gdouble      share)
{
	gdouble deep = 0.0;
	gint    which;
	guint   i;

	g_return_val_if_fail (LRG_IS_CHANGING (self), 0.0);
	which = lrg_change_find_phase (self->change, phase);
	share = make_within (share, 0.0, 1.0);
	for (i = 0; which >= 0 && i < self->n; i++)
	{
		const gdouble here = self->shares[i * self->n_phases + (guint) which] / MAX (dry_mass (self, i), 1e-12);

		if (here >= share)
			deep += thick (self, i);
		else
		{
			/* the last one of them is not through */
			if (share > 0.0 && i > 0)
				deep += thick (self, i) * here / share * 0.5;
			break;
		}
	}
	return deep;
}

gdouble
lrg_changing_ask (LrgChanging *self,
                  const gchar *property,
                  gdouble      depth)
{
	gdouble sum = 0.0;
	gdouble all = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_CHANGING (self) && property != NULL, NAN);
	for (i = 0; i < self->n; i++)
		if (depth < 0.0 || i == cell_at (self, depth))
		{
			gdouble x = mix_of (self, i, 0, property, NAN) * what_is_left (self, i, property);

			/* what has risen is as much lighter */
			if (self->cells[i].swell != 1.0 && g_str_equal (property, "density"))
				x /= self->cells[i].swell;

			if (!isfinite (x))
				continue;
			sum += self->cells[i].volume * x;
			all += self->cells[i].volume;
		}
	return all > 0.0 ? sum / all : NAN;
}

typedef struct
{
	LrgChanging *changing;
	gdouble      depth;
} Place;

static gdouble
ask_place (gpointer     substance,
           const gchar *property,
           gdouble      temperature,
           gdouble      wetness,
           gdouble      rate)
{
	const Place *place = substance;

	return lrg_changing_ask (place->changing, property, place->depth);
}

static void
free_place (gpointer data)
{
	g_object_unref (((Place *) data)->changing);
	g_free (data);
}

LrgStuff *
lrg_changing_get_stuff (LrgChanging *self,
                        gdouble      depth)
{
	Place *place;

	g_return_val_if_fail (LRG_IS_CHANGING (self), NULL);
	place = g_new (Place, 1);
	place->changing = g_object_ref (self);
	place->depth = depth;
	return lrg_stuff_new_asking (ask_place, place, free_place);
}

LrgSection *
lrg_changing_make_section (LrgChanging *self,
                           gdouble      width)
{
	const gboolean both = self != NULL && self->shape != LRG_CHANGING_LAYER;
	LrgSection    *section;
	gdouble        crack = 0.0;
	guint          i;
	guint          k;

	g_return_val_if_fail (LRG_IS_CHANGING (self), NULL);
	section = lrg_section_new ();
	/* cracks go in from the surface */
	for (i = 0; i < self->n; i++)
		if (self->cells[i].flaws != 0)
			crack += self->cells[i].to - self->cells[i].from;
	/* from one face through the middle to the other; neighbours that are alike
	 * are one layer, so that a crack runs through them */
	for (k = 0; k < (both ? 2u : 1u) * self->n;)
	{
		const guint         first = k < self->n ? k : 2u * self->n - 1u - k;
		const gdouble       yield = lrg_changing_ask (self, "yield-strength", (first + 0.5) / self->n);
		const gdouble       tough = lrg_changing_ask (self, "toughness", (first + 0.5) / self->n);
		g_autoptr(LrgStuff) stuff = lrg_changing_get_stuff (self, (first + 0.5) / self->n);
		gdouble             thickness = 0.0;

		do
		{
			const guint cell = k < self->n ? k : 2u * self->n - 1u - k;

			if (fabs (lrg_changing_ask (self, "yield-strength", (cell + 0.5) / self->n) - yield) > 0.1 * fabs (yield) ||
			    fabs (lrg_changing_ask (self, "toughness", (cell + 0.5) / self->n) - tough) > 0.1 * fabs (tough))
				break;
			thickness += self->cells[cell].to - self->cells[cell].from;
			k++;
		} while (k < (both ? 2u : 1u) * self->n);
		if (thickness <= 0.0)
		{
			/* what has no such numbers goes cell by cell */
			thickness = self->cells[first].to - self->cells[first].from;
			k++;
		}
		if (crack > 0.0)
			lrg_stuff_set_number (stuff, "roughness-depth", crack);
		lrg_section_add_layer (section, stuff, thickness, width, 0.0);
	}
	return section;
}

void
lrg_changing_get_color (LrgChanging *self,
                        gdouble      depth,
                        gdouble     *out_color)
{
	const guint   cell = LRG_IS_CHANGING (self) ? cell_at (self, depth) : 0;
	const GArray *tints;
	gdouble       sum = 0.0;
	guint         p;
	guint         k;

	g_return_if_fail (LRG_IS_CHANGING (self) && out_color != NULL);
	out_color[0] = out_color[1] = out_color[2] = 0.0;
	for (p = 0; p < self->n_phases; p++)
	{
		const Phase  *phase = &g_array_index (self->change->phases, Phase, p);
		const gdouble share = self->shares[cell * self->n_phases + p];

		if (!phase->colored)
			continue;
		sum += share;
		for (k = 0; k < 3; k++)
			out_color[k] += share * phase->color[k];
	}
	for (k = 0; k < 3; k++)
		out_color[k] = sum > 0.0 ? out_color[k] / sum : 0.5;
	tints = self->change->tints;
	if (cell > 0 || tints->len < 10)
		return;
	for (p = 0; p + 9u < tints->len; p += 5)
	{
		const gdouble *a = &g_array_index (tints, gdouble, p);
		const gdouble  s = (self->cells[0].hottest - a[0]) / (a[5] - a[0]);

		if (s < 0.0 || (s > 1.0 && p + 14u < tints->len))
			continue;
		{
			const gdouble t = CLAMP (s, 0.0, 1.0);
			const gdouble share = a[4] + t * (a[9] - a[4]);

			for (k = 0; k < 3; k++)
				out_color[k] += share * (a[1 + k] + t * (a[6 + k] - a[1 + k]) - out_color[k]);
		}
		break;
	}
}

void
lrg_changing_polish (LrgChanging *self)
{
	g_return_if_fail (LRG_IS_CHANGING (self));
	self->cells[0].hottest = self->cells[0].temperature;
}

/* ==== saving ==== */

#define CELL_NUMBERS 10u

static void
cell_numbers (Cell    *cell,
              gdouble **out)
{
	out[0] = &cell->temperature;
	out[1] = &cell->water;
	out[2] = &cell->ripeness;
	out[3] = &cell->hottest;
	out[4] = &cell->slack;
	out[5] = &cell->stress;
	out[6] = &cell->ice;
	out[7] = &cell->inside;
	out[8] = &cell->swell;
	out[9] = &cell->would;
}

void
lrg_changing_save_state (LrgChanging    *self,
                         LrgStateBuffer *buffer)
{
	guint i;
	guint k;

	g_return_if_fail (LRG_IS_CHANGING (self) && LRG_IS_STATE_BUFFER (buffer));
	lrg_state_buffer_write_uint32 (buffer, self->n);
	lrg_state_buffer_write_uint32 (buffer, self->n_phases);
	lrg_state_buffer_write_uint32 (buffer, self->n_steps);
	lrg_state_buffer_write_double (buffer, self->pace);
	lrg_state_buffer_write_double (buffer, self->vapour);
	lrg_state_buffer_write_double (buffer, self->gas);
	lrg_state_buffer_write_double (buffer, self->heat);
	lrg_state_buffer_write_double (buffer, self->taken);
	for (i = 0; i < self->n; i++)
	{
		gdouble *numbers[CELL_NUMBERS];

		cell_numbers (&self->cells[i], numbers);
		for (k = 0; k < CELL_NUMBERS; k++)
			lrg_state_buffer_write_double (buffer, *numbers[k]);
		lrg_state_buffer_write_uint32 (buffer, self->cells[i].flaws);
	}
	for (i = 0; i < self->n * self->n_phases; i++)
	{
		lrg_state_buffer_write_double (buffer, self->shares[i]);
		lrg_state_buffer_write_double (buffer, self->coldest[i]);
	}
	for (i = 0; i < self->n * self->n_steps; i++)
		lrg_state_buffer_write_double (buffer, self->memory[i]);
}

gboolean
lrg_changing_load_state (LrgChanging     *self,
                         LrgStateBuffer  *buffer,
                         GError         **error)
{
	g_autofree Cell    *cells = NULL;
	g_autofree gdouble *shares = NULL;
	g_autofree gdouble *memory = NULL;
	g_autofree gdouble *coldest = NULL;
	gdouble             books[5];
	gboolean            good = TRUE;
	guint               sizes[3];
	guint               i;
	guint               k;

	g_return_val_if_fail (LRG_IS_CHANGING (self) && LRG_IS_STATE_BUFFER (buffer), FALSE);
	for (i = 0; i < 3; i++)
		sizes[i] = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (sizes[0] == self->n && sizes[1] == self->n_phases && sizes[2] == self->n_steps)
	{
		for (i = 0; i < 5; i++)
		{
			books[i] = lrg_state_buffer_read_double (buffer);
			good = good && isfinite (books[i]);
		}
		cells = g_memdup2 (self->cells, self->n * sizeof (Cell));
		shares = g_new0 (gdouble, self->n * self->n_phases);
		memory = g_new0 (gdouble, self->n * MAX (self->n_steps, 1u));
		coldest = g_new0 (gdouble, self->n * self->n_phases);
		for (i = 0; i < self->n; i++)
		{
			gdouble *numbers[CELL_NUMBERS];

			cell_numbers (&cells[i], numbers);
			for (k = 0; k < CELL_NUMBERS; k++)
			{
				*numbers[k] = lrg_state_buffer_read_double (buffer);
				good = good && isfinite (*numbers[k]);
			}
			good = good && cells[i].temperature > 0.0 && cells[i].water >= 0.0 && cells[i].ice >= 0.0 && cells[i].inside >= 0.0 && cells[i].swell > 0.0;
			cells[i].flaws = lrg_state_buffer_read_uint32 (buffer);
		}
		for (i = 0; i < self->n * self->n_phases; i++)
		{
			shares[i] = lrg_state_buffer_read_double (buffer);
			coldest[i] = lrg_state_buffer_read_double (buffer);
			good = good && shares[i] >= 0.0 && isfinite (shares[i]) && isfinite (coldest[i]);
		}
		for (i = 0; i < self->n * self->n_steps; i++)
		{
			memory[i] = lrg_state_buffer_read_double (buffer);
			good = good && isfinite (memory[i]);
		}
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
	}
	else
		good = FALSE;
	if (!good)
	{
		g_set_error_literal (error, LRG_CHANGE_ERROR, LRG_CHANGE_ERROR_INVALID, "this is not the state of such a thing");
		return FALSE;
	}
	self->pace = CLAMP (books[0], 1e-5, 3600.0);
	self->vapour = books[1];
	self->gas = books[2];
	self->heat = books[3];
	self->taken = books[4];
	memcpy (self->cells, cells, self->n * sizeof (Cell));
	{
		gdouble all = 0.0;

		for (i = 0; i < self->n; i++)
			all += self->cells[i].volume * self->cells[i].swell;
		self->wider = self->shape == LRG_CHANGING_BAR ? sqrt (all) : self->shape == LRG_CHANGING_BALL ? cbrt (all) : 1.0;
		self->larger = self->shape == LRG_CHANGING_BALL ? self->wider * self->wider : self->wider;
	}
	memcpy (self->shares, shares, self->n * self->n_phases * sizeof (gdouble));
	memcpy (self->coldest, coldest, self->n * self->n_phases * sizeof (gdouble));
	memcpy (self->memory, memory, self->n * MAX (self->n_steps, 1u) * sizeof (gdouble));
	return TRUE;
}
