/* lrg-heating.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A thing is cut into layers, each with its masses (material, char, ash, water) and
 * its heat.  The heat is what is kept, and the temperature follows from it: at a
 * melting point, or where water boils, it stands still while the heat goes on.  One
 * step is a backward Euler step, solved by Newton's method for the heat of all layers
 * at once; what then goes over each boundary is taken from one side and given to the
 * other, so that nothing is lost whatever Newton left over.  After it the layers dry,
 * come apart, glow away and run off, each time with the heat that goes along.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ageing-private.h"
#include "lrg-heating.h"
#include "../liquid/lrg-liquid.h"

#define ROOM         (293.15)
#define STEFAN       (5.670374e-8)
#define GRAVITY      (9.80665)
#define MAX_CELLS    (256u)
#define TABLE        (401u)           /* steps of 10 K */
#define TABLE_STEP   (10.0)
#define BOILS        (373.15)
#define WATER_HEAT   (2.257e6)        /* J/kg, to boil it */
#define WATER_WARMTH (4186.0)
#define ASH_WARMTH   (900.0)
#define GAS_WARMTH   (1100.0)         /* J/(kg K), of flames */
#define COAL_HEAT    (32.8e6)         /* J/kg, of carbon */
#define COAL_AIR     (2.667)          /* kg of oxygen for a kg of it */
#define AIR_OXYGEN   (0.233)          /* kg/kg */
#define FLARE_DRAWS  (25.0)           /* W/(m2 K): so hot a flame draws its own air; a guess */

typedef struct
{
	gdouble heat;             /* J, 0 at ROOM, solid and wet as it is */
	gdouble dry;              /* kg */
	gdouble coal;
	gdouble ash;
	gdouble water;
	gdouble temperature;      /* follows from the others */
} Cell;

struct _LrgHeating
{
	GObject              parent_instance;

	LrgSubstanceAskFunc  ask;
	gpointer             substance;
	GDestroyNotify       destroy;
	LrgAgeingSettings   *settings;
	const gdouble       *set;             /* its numbers, by AgeingSetting */
	LrgHeatShape         shape;
	gdouble              thickness;       /* in the beginning */
	guint                n_begun;
	guint                n;
	Cell                *cells;           /* from face 0 in: to face 1, or to the middle */

	/* of the material */
	gdouble              density;
	gdouble              melts;           /* K; HUGE_VAL: never, or it is switched off */
	gdouble              melts_at;        /* as the material has it */
	gdouble              lights_at;
	gdouble              melting_heat;
	gdouble              boil_heat;       /* J/kg to drive its water off: more than boiling where it is held */
	gdouble              lights;          /* K; HUGE_VAL: does not burn */
	gdouble              burning_heat;
	gdouble              coal_share;
	gdouble              ash_share;
	gdouble              slag_share;
	gdouble              soot_share;
	gdouble              flares;          /* K at which a metal burns; HUGE_VAL: it does not */
	gdouble              oxide_gain;      /* kg of oxide by kg of metal */
	gdouble              oxide_smokes;    /* share of it that goes off as smoke */
	gdouble              split_heat;
	gdouble              split_energy;    /* K */
	gdouble              emissivity;
	gdouble              expansion;
	gdouble              poisson;
	gdouble              brittle;         /* Pa it breaks at, HUGE_VAL when it does not */
	gboolean             oxidises;
	gfloat              *warmth;          /* J/kg from ROOM, of TABLE */
	gfloat              *conducts;
	gfloat              *growth;          /* m2/s of oxide, or NULL */
	gfloat              *bears;           /* Pa it yields or breaks at, made when it is asked how it bends */
	gfloat              *stiffs;
	gdouble              bears_to;        /* the melting and lighting points they are for, in one */

	LrgHeatFace          faces[2];
	gdouble              skin[2];
	gdouble              pending[2];      /* J/m2 */
	gdouble              gas[2];          /* kg/(m2 s) that come out of it */
	gdouble              watts[2];
	gboolean             flaming[2];
	gdouble              oxide[2];
	gdouble              film[2];         /* kg/m2 of water that lies on a face */
	gdouble              film_heat[2];    /* J/m2, 0 at ROOM */
	gdouble              boiled[2];       /* kg/(m2 s) of it just now */
	gdouble              gone[2];         /* m3 that are no more there, by the nearest face */
	gboolean             cracked;

	LrgHeatBooks         books;
	LrgHeatBooks         given;           /* of these, to the air */
	gdouble              ready[2];        /* melt and slag to be taken */
	gdouble              ready_temperature;
};

G_DEFINE_FINAL_TYPE (LrgHeating, lrg_heating, G_TYPE_OBJECT)

G_DEFINE_BOXED_TYPE (LrgHeatFace, lrg_heat_face, lrg_heat_face_copy, lrg_heat_face_free)
G_DEFINE_BOXED_TYPE (LrgHeatBooks, lrg_heat_books, lrg_heat_books_copy, lrg_heat_books_free)

GType
lrg_heat_shape_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_HEAT_PLATE, "LRG_HEAT_PLATE", "plate" },
			{ LRG_HEAT_BAR, "LRG_HEAT_BAR", "bar" },
			{ LRG_HEAT_BALL, "LRG_HEAT_BALL", "ball" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgHeatShape", values));
	}
	return type;
}

LrgHeatFace *
lrg_heat_face_copy (const LrgHeatFace *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_heat_face_free (LrgHeatFace *self)
{
	g_free (self);
}

LrgHeatBooks *
lrg_heat_books_copy (const LrgHeatBooks *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_heat_books_free (LrgHeatBooks *self)
{
	g_free (self);
}

void
lrg_heat_face_init (LrgHeatFace *self,
                    gdouble      temperature,
                    gdouble      transfer)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->temperature = self->radiant = self->touching = temperature;
	self->transfer = transfer;
	self->oxygen = 1.0;
}

static void
lrg_heating_finalize (GObject *object)
{
	LrgHeating *self = LRG_HEATING (object);

	if (self->destroy != NULL)
		self->destroy (self->substance);
	g_clear_object (&self->settings);
	g_free (self->cells);
	g_free (self->warmth);
	g_free (self->conducts);
	g_free (self->growth);
	g_free (self->bears);
	g_free (self->stiffs);
	G_OBJECT_CLASS (lrg_heating_parent_class)->finalize (object);
}

enum
{
	SIGNAL_LIT,
	SIGNAL_CRACKED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lrg_heating_class_init (LrgHeatingClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_heating_finalize;

	/**
	 * LrgHeating::lit:
	 * @self: an #LrgHeating
	 * @face: 0 or 1
	 * @burning: whether flames began there, or went out
	 *
	 * Emitted at the end of an advance.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_LIT] = g_signal_new ("lit", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2,
	                                    G_TYPE_UINT, G_TYPE_BOOLEAN);
	/**
	 * LrgHeating::cracked:
	 * @self: an #LrgHeating
	 * @stress: that broke it, Pa
	 *
	 * Emitted once, at the end of the advance in which uneven warmth broke it.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_CRACKED] = g_signal_new ("cracked", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1,
	                                        G_TYPE_DOUBLE);
}

static void
lrg_heating_init (LrgHeating *self)
{
}

/* ==========================================================================
 * The material
 * ========================================================================== */

static gdouble
ask_at (LrgHeating  *self,
        const gchar *property,
        gdouble      temperature)
{
	return self->ask (self->substance, property, temperature, 0.0, 0.0);
}

/* between points of a table by degrees C */
static gdouble
between (const gdouble (*points)[2],
         guint           n,
         gdouble         x)
{
	guint i;

	if (x <= points[0][0])
		return points[0][1];
	for (i = 1; i < n; i++)
		if (x <= points[i][0])
			return points[i - 1][1] + (points[i][1] - points[i - 1][1]) * (x - points[i - 1][0]) / (points[i][0] - points[i - 1][0]);
	return points[n - 1][1];
}

/* What a material has of a property at @temperature.  One that is told without its
 * change by heat has that of its kind: a metal by its way to the melting point, as
 * steel in EN 1993-1-2, one that burns by its way to the charring, as wood in EN
 * 1995-1-2. */
static gdouble
hot (LrgHeating  *self,
     const gchar *property,
     gdouble      temperature)
{
	static const gdouble metal[][2] = { { 0.25, 1 }, { 0.32, 0.78 }, { 0.388, 0.47 }, { 0.455, 0.23 }, { 0.522, 0.11 }, { 0.589, 0.06 }, { 0.72, 0.02 }, { 0.95, 0 } };
	static const gdouble metal_stiff[][2] = { { 0.053, 1 }, { 0.25, 0.7 }, { 0.32, 0.6 }, { 0.388, 0.31 }, { 0.455, 0.13 }, { 0.522, 0.09 }, { 0.95, 0 } };
	static const gdouble wood[][2] = { { 0, 1 }, { 0.286, 0.65 }, { 1, 0 } };
	static const gdouble wood_pressed[][2] = { { 0, 1 }, { 0.286, 0.25 }, { 1, 0 } };
	static const gdouble wood_stiff[][2] = { { 0, 1 }, { 0.286, 0.5 }, { 1, 0 } };
	const gdouble cold = ask_at (self, property, ROOM);
	const gdouble value = ask_at (self, property, temperature);
	const gboolean stiff = strcmp (property, "stiffness") == 0;
	gdouble        end, way;

	if (!isfinite (value) || (!stiff && !g_str_has_suffix (property, "-strength") && strcmp (property, "hardness") != 0))
		return value;
	if (temperature >= self->melts)
		return 0.0;
	end = MIN (self->melts, self->lights);
	if (!isfinite (end) || end <= ROOM + 1.0)
		return value;
	/* it is told */
	if (fabs (ask_at (self, property, 0.6 * end + 0.4 * ROOM) - cold) > 1e-3 * fabs (cold))
		return temperature >= self->lights ? 0.0 : value;
	way = (temperature - ROOM) / (end - ROOM);
	if (isfinite (self->lights) && self->coal_share > 0.0)
		return value * (stiff ? between (wood_stiff, 3, way) : strcmp (property, "compressive-strength") == 0 ? between (wood_pressed, 3, way) :
		                between (wood, 3, way));
	return value * (stiff ? between (metal_stiff, 7, way) : between (metal, 8, way));
}

static void
learn (LrgHeating *self)
{
	const gdouble tensile = ask_at (self, "tensile-strength", ROOM);
	const gdouble stretch = ask_at (self, "strain-at-break", ROOM);
	const gdouble softens = ask_at (self, "softening-point", ROOM);
	gdouble       sum = 0.0;
	guint         i;

	self->density = ageing_within (ageing_or (ask_at (self, "density", ROOM), 1000.0), 0.01, 1e5);
	self->melts = ask_at (self, "melting-point", ROOM);
	/* it need not melt at one point: softened it runs as well */
	if (!isfinite (self->melts) || self->melts < 10.0)
		self->melts = isfinite (softens) && softens > 10.0 && isfinite (ask_at (self, "melt-viscosity", ROOM)) ? softens : HUGE_VAL;
	self->melting_heat = ageing_within (ageing_or (ask_at (self, "melting-heat", ROOM), 0.0), 0.0, 1e8);
	self->lights = ask_at (self, "ignition-point", ROOM);
	self->burning_heat = ageing_within (ageing_or (ask_at (self, "burning-heat", ROOM), 0.0), 0.0, 1.5e8);
	if (!isfinite (self->lights) || self->lights < 200.0 || self->burning_heat <= 0.0)
		self->lights = HUGE_VAL;
	/* what burns to something heavier than itself is a metal that burns to its oxide: no
	 * gas comes out of it and it leaves no char */
	self->oxide_gain = ageing_or (ask_at (self, "burning-gain", ROOM), 0.0);
	self->oxide_smokes = ageing_within (ageing_or (ask_at (self, "oxide-smoke-share", ROOM), 0.4), 0.0, 1.0);
	self->flares = HUGE_VAL;
	if (self->oxide_gain > 1.01)
	{
		self->oxide_gain = MIN (self->oxide_gain, 10.0);
		self->flares = self->lights;
		self->lights = HUGE_VAL;
	}
	self->melts_at = self->melts;
	self->lights_at = self->lights;
	self->ash_share = ageing_within (ageing_or (ask_at (self, "ash-share", ROOM), 0.0), 0.0, 1.0);
	self->coal_share = MAX (ageing_within (ageing_or (ask_at (self, "char-share", ROOM), 0.0), 0.0, 1.0) - self->ash_share, 0.0);
	self->slag_share = ageing_within (ageing_or (ask_at (self, "slag-share", ROOM), 0.0), 0.0, 1.0);
	/* what makes much heat of a gram makes much soot too: a guess between wood and
	 * polyethylene (Tewarson: 0.015 and 0.060) */
	self->soot_share = ageing_within (ageing_or (ask_at (self, "soot-share", ROOM), 0.015 + 0.045 * ageing_ramp (self->burning_heat, 17e6, 44e6)), 0.0, 0.3);
	self->split_heat = ageing_within (ageing_or (ask_at (self, "pyrolysis-heat", ROOM), self->coal_share > 0.05 ? 0.3e6 : 1.1e6), -2e6, 1e7);
	self->split_energy = ageing_within (ageing_or (ask_at (self, "pyrolysis-energy", ROOM), 150e3), 1e4, 1e6) / 8.314462618;
	self->emissivity = ageing_within (ageing_or (ask_at (self, "emissivity", ROOM), 0.9), 0.0, 1.0);
	self->expansion = ageing_or (ask_at (self, "expansion", ROOM), 0.0);
	self->poisson = ageing_within (ageing_or (ask_at (self, "poisson-ratio", ROOM), 0.3), -0.9, 0.5);
	self->brittle = isfinite (tensile) && tensile > 0.0 && isfinite (stretch) && stretch < 0.01 && self->coal_share <= 0.0 ? tensile : HUGE_VAL;

	self->warmth = g_new (gfloat, TABLE);
	self->conducts = g_new (gfloat, TABLE);
	self->oxidises = isfinite (ask_at (self, "oxide-growth", ROOM));
	self->growth = self->oxidises ? g_new (gfloat, TABLE) : NULL;
	for (i = 0; i < TABLE; i++)
	{
		const gdouble t = MAX (i * TABLE_STEP, 1.0);

		self->warmth[i] = (gfloat) sum;
		sum += TABLE_STEP * ageing_within (ageing_or (ask_at (self, "heat-capacity", (i + 0.5) * TABLE_STEP), 1000.0), 10.0, 1e6);
		self->conducts[i] = (gfloat) ageing_within (ageing_or (ask_at (self, "conductivity", t), 1.0), 1e-4, 1e5);
		if (self->growth != NULL)
			self->growth[i] = (gfloat) ageing_within (ask_at (self, "oxide-growth", t), 0.0, 1e-6);
	}
	/* counted from room temperature */
	sum = self->warmth[29] + (self->warmth[30] - self->warmth[29]) * (ROOM - 290.0) / TABLE_STEP;
	for (i = 0; i < TABLE; i++)
		self->warmth[i] -= (gfloat) sum;
}

static gdouble
look_up (const gfloat *table,
         gdouble       temperature,
         gdouble      *out_slope)
{
	const gdouble x = MAX (temperature, 0.0) / TABLE_STEP;
	const guint   i = MIN ((guint) MIN (x, 1e6), TABLE - 2u);
	const gdouble step = (gdouble) table[i + 1] - table[i];

	if (out_slope != NULL)
		*out_slope = step / TABLE_STEP;
	return table[i] + step * (x - i);
}

/* Char: EN 1995-1-2, tables B.1 and B.2, for wood; other char is much the same.  The
 * 0.35 and 1.50 W/(m K) it has for 800 and 1200 degrees C are no measured ones: they stand
 * for cracks, and for char that burns away, as its note says.  That is reckoned by
 * itself here (glow()), so there are 0.20 and 0.35, near to charcoal: an estimate. */
static gdouble
coal_conducts (gdouble temperature)
{
	static const gdouble points[][2] = { { 350, 0.07 }, { 500, 0.09 }, { 800, 0.20 }, { 1200, 0.35 } };

	return between (points, 4, temperature - AGEING_ICE);
}

static gdouble
coal_warmth (gdouble  temperature,
             gdouble *out_slope)
{
	/* 850 J/(kg K) at 350 degrees C to 1650 at 800, as a straight line and its sum */
	const gdouble t = ageing_within (temperature, 0.0, 1073.15);
	const gdouble from = ROOM;
	const gdouble c0 = 850.0 - 623.15 * 1.78;

	if (out_slope != NULL)
		*out_slope = MAX (c0 + 1.78 * t, 700.0);
	/* 700 up to 540 K */
	if (temperature <= 538.8)
		return 700.0 * (temperature - from);
	return 700.0 * (538.8 - from) + c0 * (t - 538.8) + 0.89 * (t * t - 538.8 * 538.8) + 1650.0 * MAX (temperature - 1073.15, 0.0);
}

/* ==========================================================================
 * Layers
 * ========================================================================== */

static gdouble
warm (const LrgHeating *self,
      const Cell       *c,
      gdouble           temperature,
      gdouble          *out_slope)
{
	gdouble a, b = 0.0;
	gdouble heat = c->dry * look_up (self->warmth, temperature, &a);

	if (c->coal > 0.0)
		heat += c->coal * coal_warmth (temperature, &b);
	if (out_slope != NULL)
		*out_slope = c->dry * a + c->coal * b + c->ash * ASH_WARMTH + c->water * WATER_WARMTH;
	return heat + (c->ash * ASH_WARMTH + c->water * WATER_WARMTH) * (temperature - ROOM);
}

/* The temperature of a layer with @heat, how much of its water boils and of its
 * material is molten, and by how much a joule warms it. */
static gdouble
state (const LrgHeating *self,
       const Cell       *c,
       gdouble           heat,
       gdouble           guess,
       gdouble          *out_boiled,
       gdouble          *out_molten,
       gdouble          *out_by_joule)
{
	gdouble  t, slope, low = 0.0, high = 1e5;
	gdouble  boiled = 0.0;
	gdouble  molten = 0.0;
	gdouble  stands = 0.0;
	guint    i;

	for (i = 0; i < 2; i++)
	{
		/* the lower of the two points first */
		const gboolean water = (i == 0) == (BOILS < self->melts);
		const gdouble  point = water ? BOILS : self->melts;
		const gdouble  takes = water ? c->water * self->boil_heat : c->dry * self->melting_heat;
		const gdouble  mass = water ? c->water : c->dry;
		gdouble        at, share;

		if (mass <= 0.0 || !isfinite (point))
			continue;
		at = warm (self, c, point, NULL);
		if (heat <= at)
			break;
		share = takes > 0.0 ? MIN ((heat - at) / takes, 1.0) : 1.0;
		if (water)
			boiled = share;
		else
			molten = share;
		if (share < 1.0)
		{
			stands = point;
			break;
		}
		heat -= takes;
	}
	if (out_boiled != NULL)
		*out_boiled = boiled;
	if (out_molten != NULL)
		*out_molten = molten;
	if (stands > 0.0)
	{
		if (out_by_joule != NULL)
			*out_by_joule = 0.0;
		return stands;
	}
	t = ageing_within (guess, 1.0, 9e4);
	slope = 1.0;
	for (i = 0; i < 60; i++)
	{
		const gdouble off = warm (self, c, t, &slope) - heat;
		gdouble       next;

		if (off > 0.0)
			high = t;
		else
			low = t;
		if (fabs (off) <= 1e-12 * (fabs (heat) + slope))
			break;
		next = t - off / MAX (slope, 1e-300);
		if (!(next > low && next < high))
			next = 0.5 * (low + high);
		if (next == t)
			break;
		t = next;
	}
	if (out_by_joule != NULL)
		*out_by_joule = 1.0 / MAX (slope, 1e-300);
	return t;
}

static gdouble
bulk_coal (const LrgHeating *self)
{
	return self->density * MAX (self->coal_share, 1e-3);
}

static gdouble
volume (const LrgHeating *self,
        const Cell       *c)
{
	return c->dry / self->density + c->coal / bulk_coal (self);
}

static gdouble
charred (const LrgHeating *self,
         const Cell       *c)
{
	const gdouble coal = c->coal / bulk_coal (self);
	const gdouble all = coal + c->dry / self->density;

	return all > 0.0 ? coal / all : 0.0;
}

/* the distance from the middle for a volume, and the area there */
static gdouble
radius_of (const LrgHeating *self,
           gdouble           v)
{
	return self->shape == LRG_HEAT_BAR ? sqrt (MAX (v, 0.0) / G_PI) : cbrt (MAX (v, 0.0) * 3.0 / (4.0 * G_PI));
}

typedef struct
{
	gdouble wide[MAX_CELLS];       /* of each layer */
	gdouble area[MAX_CELLS + 1];   /* before each, and after the last */
	gdouble all;                   /* volume */
	gdouble across;                /* thickness, or the radius */
} Places;

static void
measure (const LrgHeating *self,
         Places           *p)
{
	gdouble v = 0.0;
	gdouble r = 0.0;
	guint   j;

	p->area[self->n] = self->shape == LRG_HEAT_PLATE ? 1.0 : 0.0;
	p->across = 0.0;
	for (j = self->n; j-- > 0;)
	{
		const gdouble own = volume (self, &self->cells[j]);

		v += own;
		if (self->shape == LRG_HEAT_PLATE)
		{
			p->wide[j] = own;
			p->area[j] = 1.0;
		}
		else
		{
			const gdouble outer = radius_of (self, v);

			p->wide[j] = outer - r;
			p->area[j] = self->shape == LRG_HEAT_BAR ? 2.0 * G_PI * outer : 4.0 * G_PI * outer * outer;
			r = outer;
		}
		p->across += p->wide[j];
	}
	p->all = v;
}

/* what of it is switched on in @set, which stays as long as it is used */
static void
attend_to (LrgHeating    *self,
           const gdouble *set)
{
	self->set = set;
	self->melts = self->set[SET_MELTING] > 0.0 ? self->melts_at : HUGE_VAL;
	self->lights = self->set[SET_CHARRING] > 0.0 ? self->lights_at : HUGE_VAL;
}

/* what of it is switched on now */
static void
attend (LrgHeating *self)
{
	attend_to (self, _lrg_ageing_settings_get_values (self->settings));
}

void
lrg_heating_set_settings (LrgHeating        *self,
                          LrgAgeingSettings *settings)
{
	g_return_if_fail (LRG_IS_HEATING (self));
	g_return_if_fail (settings == NULL || LRG_IS_AGEING_SETTINGS (settings));
	if (settings == NULL)
		settings = lrg_ageing_settings_get_default ();
	g_set_object (&self->settings, settings);
	attend (self);
}

LrgAgeingSettings *
_lrg_heating_get_settings (LrgHeating *self)
{
	return self->settings;
}

/* J/kg to drive off @wetness kg of water by kg: what is bound in crystals ("bound-water")
 * takes more than what is only in the pores ("bound-water-heat"). */
static gdouble
boil_heat_of (LrgHeating *self,
              gdouble     wetness)
{
	const gdouble bound = MIN (ageing_within (ageing_or (ask_at (self, "bound-water", ROOM), 0.0), 0.0, 10.0), wetness);
	const gdouble held = ageing_within (ageing_or (ask_at (self, "bound-water-heat", ROOM), WATER_HEAT), 0.0, 2e7);

	return wetness > 0.0 ? WATER_HEAT + bound / wetness * (held - WATER_HEAT) : WATER_HEAT;
}

LrgHeating *
lrg_heating_new (LrgSubstanceAskFunc ask,
                 gpointer            substance,
                 GDestroyNotify      destroy,
                 LrgHeatShape        shape,
                 gdouble             thickness,
                 gdouble             wetness,
                 gdouble             temperature,
                 guint               cells)
{
	return _lrg_heating_new_apart (ask, substance, destroy, shape, thickness, wetness, temperature, cells, NULL);
}

LrgHeating *
_lrg_heating_new_apart (LrgSubstanceAskFunc ask,
                        gpointer            substance,
                        GDestroyNotify      destroy,
                        LrgHeatShape        shape,
                        gdouble             thickness,
                        gdouble             wetness,
                        gdouble             temperature,
                        guint               cells,
                        LrgAgeingSettings  *settings)
{
	gdouble     of_game[SET_N];
	LrgHeating *self;
	gdouble     across, outer;
	guint       j;

	g_return_val_if_fail (ask != NULL, NULL);
	self = g_object_new (LRG_TYPE_HEATING, NULL);
	self->ask = ask;
	self->substance = substance;
	self->destroy = destroy;
	self->shape = CLAMP (shape, LRG_HEAT_PLATE, LRG_HEAT_BALL);
	self->thickness = ageing_within (thickness, 1e-7, 1e3);
	temperature = ageing_within (ageing_or (temperature, ROOM), 1.0, 5000.0);
	wetness = ageing_within (wetness, 0.0, 100.0);
	self->settings = g_object_ref (settings != NULL ? settings : lrg_ageing_settings_get_default ());
	learn (self);
	/* it begins by what is on in the game either way, or it would be cut into other cells */
	if (settings != NULL)
	{
		_lrg_ageing_settings_look (lrg_ageing_settings_get_default (), of_game);
		attend_to (self, of_game);
	}
	else
		attend (self);
	self->boil_heat = boil_heat_of (self, wetness);
	across = self->shape == LRG_HEAT_PLATE ? self->thickness : 0.5 * self->thickness;
	/* what conducts badly is hot outside and cold inside: layers of 1.5 mm, and of 0.8
	 * for what burns, or its flames would pulse as layer after layer goes */
	if (cells == 0)
		cells = (guint) ageing_within (across / (look_up (self->conducts, ROOM, NULL) >= 3.0 ? 6e-3 : isfinite (self->lights) ? 0.8e-3 : 1.5e-3), 8.0, 96.0);
	self->n = self->n_begun = CLAMP (cells, 4u, MAX_CELLS);
	self->cells = g_new0 (Cell, self->n);
	outer = across;
	for (j = 0; j < self->n; j++)
	{
		const gdouble inner = across * (self->n - 1 - j) / self->n;
		const gdouble v = self->shape == LRG_HEAT_PLATE ? outer - inner :
		                  self->shape == LRG_HEAT_BAR ? G_PI * (outer * outer - inner * inner) :
		                  4.0 / 3.0 * G_PI * (outer * outer * outer - inner * inner * inner);
		Cell         *c = &self->cells[j];

		c->dry = v * self->density;
		c->water = c->dry * wetness;
		c->temperature = temperature;
		c->heat = warm (self, c, temperature, NULL);
		if (temperature > self->melts)
			c->heat += c->dry * self->melting_heat;
		if (temperature > BOILS)
			c->heat += c->water * self->boil_heat;
		outer = inner;
	}
	lrg_heat_face_init (&self->faces[0], temperature, 5.0);
	self->faces[1] = self->faces[0];
	self->skin[0] = self->skin[1] = temperature;
	if (settings != NULL)
		attend (self);
	return self;
}

static guint
n_faces (const LrgHeating *self)
{
	return self->shape == LRG_HEAT_PLATE ? 2u : 1u;
}

void
lrg_heating_set_face (LrgHeating        *self,
                      guint              face,
                      const LrgHeatFace *around)
{
	LrgHeatFace *f;

	g_return_if_fail (LRG_IS_HEATING (self));
	g_return_if_fail (around != NULL);
	if (face >= n_faces (self))
		return;
	f = &self->faces[face];
	*f = *around;
	f->temperature = ageing_within (ageing_or (f->temperature, ROOM), 1.0, 2e4);
	f->radiant = ageing_within (ageing_or (f->radiant, f->temperature), 0.0, 2e4);
	f->touching = ageing_within (ageing_or (f->touching, f->temperature), 1.0, 2e4);
	f->transfer = ageing_within (f->transfer, 0.0, 1e6);
	f->touch = ageing_within (f->touch, 0.0, 1e8);
	f->flux = ageing_within (ageing_or (f->flux, 0.0), 0.0, 1e10);
	f->oxygen = ageing_within (f->oxygen, 0.0, 5.0);
	f->fall = ageing_within (f->fall, 0.0, 1e4);
}

void
lrg_heating_get_face (LrgHeating  *self,
                      guint        face,
                      LrgHeatFace *out)
{
	g_return_if_fail (LRG_IS_HEATING (self));
	g_return_if_fail (out != NULL);
	*out = self->faces[MIN (face, 1u)];
}

void
lrg_heating_give_heat (LrgHeating *self,
                       guint       face,
                       gdouble     joules)
{
	g_return_if_fail (LRG_IS_HEATING (self));
	if (face < n_faces (self) && isfinite (joules))
		self->pending[face] = CLAMP (self->pending[face] + joules, -1e15, 1e15);
}

void
lrg_heating_wet (LrgHeating *self,
                 gdouble     wetness)
{
	guint j;

	g_return_if_fail (LRG_IS_HEATING (self));
	wetness = ageing_within (wetness, 0.0, 100.0);
	self->boil_heat = boil_heat_of (self, wetness);
	for (j = 0; j < self->n; j++)
	{
		Cell         *c = &self->cells[j];
		const gdouble water = c->dry * wetness;

		if (c->temperature >= BOILS)
			continue;
		c->heat += (water - c->water) * WATER_WARMTH * (c->temperature - ROOM);
		c->water = water;
	}
}

void
lrg_heating_splash (LrgHeating *self,
                    guint       face,
                    gdouble     water,
                    gdouble     temperature)
{
	g_return_if_fail (LRG_IS_HEATING (self));
	water = ageing_within (water, 0.0, 1e4);
	if (face >= n_faces (self) || !(water > 0.0) || self->n == 0)
		return;
	attend (self);
	if (!(self->set[SET_HEAT] > 0.0))
		return;
	self->film[face] += water;
	self->film_heat[face] += water * WATER_WARMTH * (ageing_within (ageing_or (temperature, ROOM), 273.15, BOILS) - ROOM);
}

gdouble
lrg_heating_get_film (LrgHeating *self,
                      guint       face)
{
	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	return self->film[face == 1 ? 1 : 0];
}

/* ==========================================================================
 * A step
 * ========================================================================== */

/* how much gas that comes out of a face keeps the air off it (Spalding) */
static gdouble
blown (gdouble gas,
       gdouble transfer)
{
	const gdouble x = transfer > 0.0 ? gas * GAS_WARMTH / transfer : 0.0;

	return x < 1e-6 ? 1.0 - 0.5 * x : x > 500.0 ? 0.0 : x / expm1 (x);
}

/* J/m2 more that the water on a face takes until it has all gone */
static gdouble
film_takes (const LrgHeating *self,
            guint             face)
{
	return self->film[face] * (WATER_WARMTH * (BOILS - ROOM) + WATER_HEAT) - self->film_heat[face];
}

/* W/m2 that water on a face of the temperature @skin takes: Incropera, figure 10.4 and
 * section 10.4, water at one atmosphere.  The cube of the degrees (Rohsenow, 836 kW/m2 at
 * 18), at most 1.26 MW/m2 (Zuber), 19 kW/m2 where it begins to float on its steam at 120, and
 * from there on through that film and by its glow (Bromley, 39 kW/m2 at 155).  Water that is
 * not hot yet takes heat from colder faces too, by 1000 W/(m2 K), and @takes is all it can
 * take in this step. */
static gdouble
film_boils (const LrgHeating *self,
            guint             face,
            gdouble           skin,
            gdouble           takes,
            gdouble          *out_slope)
{
	static const gdouble points[][2] = { { 20.6, 1.26e6 }, { 30, 1.26e6 }, { 60, 1.4e5 }, { 120, 1.9e4 }, { 155, 3.9e4 }, { 400, 9.8e4 }, { 700, 1.8e5 }, { 1000, 3.1e5 }, { 3000, 5e6 } };
	const gdouble        over = skin - BOILS;
	const gdouble        water = self->film[face] > 0.0 ? MIN (ROOM + self->film_heat[face] / (self->film[face] * WATER_WARMTH), BOILS) : skin;
	gdouble              q;

	*out_slope = 0.0;
	if (!(self->film[face] > 0.0))
		return 0.0;
	if (over <= 0.0)
	{
		q = 1000.0 * (skin - water);
		*out_slope = 1000.0;
	}
	else if (over < 20.6)
	{
		q = 836e3 * (over / 18.0) * (over / 18.0) * (over / 18.0) + 1000.0 * (skin - water);
		*out_slope = 3.0 * 836e3 / 18.0 * (over / 18.0) * (over / 18.0) + 1000.0;
	}
	else
	{
		q = between (points, G_N_ELEMENTS (points), over);
		*out_slope = between (points, G_N_ELEMENTS (points), over + 0.5) - between (points, G_N_ELEMENTS (points), over - 0.5);
	}
	if (q > takes)
	{
		*out_slope = 0.0;
		return takes;
	}
	return q;
}

/* W/m2 that go into a face of the temperature @skin, and how that changes with it */
static gdouble
into_face (const LrgHeating *self,
           guint             face,
           gdouble           skin,
           gdouble           extra,
           gdouble          *out_slope,
           gdouble          *out_air)       /* of it, from the air and its own flame */
{
	const LrgHeatFace *f = &self->faces[face];
	const gdouble      h = f->transfer * blown (self->gas[face], f->transfer);
	const guint        j = face == 0 ? 0 : self->n - 1;
	const gdouble      e = self->emissivity + (0.9 - self->emissivity) * charred (self, &self->cells[j]);
	gdouble            hot_by = 0.0;
	gdouble            shine = 0.0;

	/* a flame of its own right at it is as hot as the oxygen that comes to it makes
	 * it, three tenths being shone away, some of that at the face */
	if (self->flaming[face] && isfinite (self->flares))
	{
		/* no flame of a metal is hotter than its oxide boils: some 3400 K */
		shine = e * MIN (self->set[SET_FLAME_SHINE] * self->watts[face], self->set[SET_FLAME_MOST]);
		hot_by = MAX (MIN (AIR_OXYGEN * MIN (f->oxygen, 1.0) * self->burning_heat / (self->oxide_gain - 1.0) * 0.7 / GAS_WARMTH, 3400.0 - f->temperature), 0.0);
	}
	else if (self->flaming[face])
	{
		shine = e * MIN (self->set[SET_FLAME_SHINE] * self->watts[face], self->set[SET_FLAME_MOST]);
		hot_by = AIR_OXYGEN * MIN (f->oxygen, 1.0) * self->set[SET_OXYGEN_HEAT] * 0.7 / GAS_WARMTH;
	}
	if (out_air != NULL)
		*out_air = h * (f->temperature + hot_by - skin) + shine;
	*out_slope = -(h + 4.0 * e * STEFAN * skin * skin * skin + f->touch);
	return h * (f->temperature + hot_by - skin) + e * STEFAN * (f->radiant * f->radiant * f->radiant * f->radiant - skin * skin * skin * skin) +
	       e * f->flux + f->touch * (f->touching - skin) + shine + extra;
}

/* W/m2 into the outermost layer through the half of it before its middle, how that
 * changes with its temperature, and the skin between. */
static gdouble
through_skin (const LrgHeating *self,
              guint             face,
              gdouble           layer,
              gdouble           half,          /* m2 K/W */
              gdouble           extra,
              gdouble           takes,         /* W/m2 that water on it can */
              gdouble          *skin,
              gdouble          *out_slope)
{
	gdouble wet_slope;
	gdouble t = *skin;
	gdouble q = 0.0;
	gdouble slope = 0.0;
	gdouble low = 0.0;
	gdouble high = 1e5;
	guint   i;

	for (i = 0; i < 40; i++)
	{
		gdouble off, next;

		q = into_face (self, face, t, extra, &slope, NULL) - film_boils (self, face, t, takes, &wet_slope);
		slope = MIN (slope - wet_slope, 0.0);
		off = q - (t - layer) / half;
		if (off > 0.0)
			low = t;
		else
			high = t;
		next = t - off / (slope - 1.0 / half);
		if (!(next > low && next < high))
			next = 0.5 * (low + high);
		if (fabs (next - t) < 1e-9 * t)
		{
			t = next;
			break;
		}
		t = next;
	}
	*skin = t;
	*out_slope = slope / (1.0 - slope * half);
	/* the side that is less sharp in t says how much it is */
	return -slope * half < 1.0 ? into_face (self, face, t, extra, &slope, NULL) - film_boils (self, face, t, takes, &wet_slope) : (t - layer) / half;
}

static void
lose (LrgHeating *self,
      guint       j,
      gdouble     v)
{
	const guint face = n_faces (self) == 1 || j < (self->n + 1) / 2 ? 0 : 1;

	self->gone[face] += v;
}

/* Char glows where air comes to it.  Returns the W/m2 of it. */
static gdouble
glow (LrgHeating   *self,
      const Places *p,
      guint         face,
      gdouble       dt)
{
	const LrgHeatFace *f = &self->faces[face];
	const gdouble      area = p->area[face == 0 ? 0 : self->n];
	const gdouble      reach = f->transfer / GAS_WARMTH;
	gdouble            takes, left, burnt = 0.0;
	guint              i;

	if (!(self->set[SET_GLOWING] > 0.0) || self->flaming[face] || self->coal_share <= 0.0 || self->skin[face] < 550.0 || f->oxygen <= 0.0 || reach <= 0.0)
		return 0.0;
	/* how fast it comes, and how fast it is taken: as fast at 800 K */
	takes = self->set[SET_GLOW_RATE] * exp (-self->set[SET_GLOW_ENERGY] / self->skin[face]);
	takes = AIR_OXYGEN * MIN (f->oxygen, 4.0) * blown (self->gas[face], f->transfer) / (1.0 / takes + 1.0 / reach) * self->set[SET_GLOWING];
	left = takes / COAL_AIR * area * dt;
	for (i = 0; i < self->n && left > 0.0; i++)
	{
		const guint   j = face == 0 ? i : self->n - 1 - i;
		Cell         *c = &self->cells[j];
		const gdouble mass = MIN (c->coal, left);
		const gdouble along = mass * coal_warmth (c->temperature, NULL);

		/* not under what is still whole */
		if (charred (self, c) < 0.5)
			break;
		c->coal -= mass;
		c->heat -= along;
		self->books.heat_off += along;
		burnt += mass;
		left -= mass;
		lose (self, j, mass / bulk_coal (self));
	}
	self->books.char_burnt += burnt;
	self->books.oxygen += burnt * COAL_AIR;
	self->books.carbon_dioxide += burnt * (1.0 + COAL_AIR);
	self->books.heat_glow += burnt * COAL_HEAT;
	return area > 0.0 ? burnt * COAL_HEAT / (area * dt) : 0.0;
}

/* Heat goes through all layers. */
static void
conduct (LrgHeating   *self,
         const Places *p,
         const gdouble *extra,
         gdouble       dt)
{
	const guint n = self->n;
	gdouble     between_them[MAX_CELLS];     /* W/K over the boundary after each */
	gdouble     own[MAX_CELLS];              /* conductivity */
	gdouble     heat[MAX_CELLS];
	gdouble     t[MAX_CELLS];
	gdouble     by_joule[MAX_CELLS];
	gdouble     low[MAX_CELLS], middle[MAX_CELLS], high[MAX_CELLS], off[MAX_CELLS];
	gdouble     skin[2] = { self->skin[0], self->skin[1] };
	gdouble     q[2] = { 0.0, 0.0 };
	gdouble     slope[2] = { 0.0, 0.0 };
	const gdouble takes[2] = { film_takes (self, 0) / dt, film_takes (self, 1) / dt };
	guint       round;
	guint       j;
	guint       k;

	for (j = 0; j < n; j++)
	{
		const Cell   *c = &self->cells[j];
		const gdouble share = charred (self, c);

		own[j] = look_up (self->conducts, c->temperature, NULL) * (1.0 - share);
		if (share > 0.0)
			own[j] += coal_conducts (c->temperature) * share;
		heat[j] = c->heat;
		t[j] = c->temperature;
	}
	for (j = 0; j + 1 < n; j++)
		between_them[j] = p->area[j + 1] / (0.5 * p->wide[j] / own[j] + 0.5 * p->wide[j + 1] / own[j + 1]);
	between_them[n - 1] = 0.0;

	for (round = 0; round < 25; round++)
	{
		gdouble worst = 0.0;

		for (j = 0; j < n; j++)
			t[j] = state (self, &self->cells[j], heat[j], t[j], NULL, NULL, &by_joule[j]);
		for (k = 0; k < n_faces (self); k++)
		{
			const guint c = k == 0 ? 0 : n - 1;

			q[k] = through_skin (self, k, t[c], 0.5 * p->wide[c] / own[c], extra[k], takes[k], &skin[k], &slope[k]);
		}
		for (j = 0; j < n; j++)
		{
			const gdouble before = j > 0 ? between_them[j - 1] : 0.0;
			const gdouble after = between_them[j];
			gdouble       flow = 0.0;
			gdouble       d = before + after;

			if (j > 0)
				flow += before * (t[j - 1] - t[j]);
			if (j + 1 < n)
				flow += after * (t[j + 1] - t[j]);
			if (j == 0)
			{
				flow += p->area[0] * q[0];
				d -= p->area[0] * slope[0];
			}
			if (j == n - 1 && n_faces (self) == 2)
			{
				flow += p->area[n] * q[1];
				d -= p->area[n] * slope[1];
			}
			off[j] = heat[j] - self->cells[j].heat - dt * flow;
			middle[j] = 1.0 + dt * d * by_joule[j];
			low[j] = j > 0 ? -dt * before * by_joule[j - 1] : 0.0;
			high[j] = j + 1 < n ? -dt * after * by_joule[j + 1] : 0.0;
			worst = MAX (worst, fabs (off[j]) / (fabs (heat[j]) + self->cells[j].dry * 1e4 + 1e-30));
		}
		if (worst < 1e-10)
			break;
		for (j = 1; j < n; j++)
		{
			const gdouble w = low[j] / middle[j - 1];

			middle[j] -= w * high[j - 1];
			off[j] -= w * off[j - 1];
		}
		off[n - 1] /= middle[n - 1];
		for (j = n - 1; j-- > 0;)
			off[j] = (off[j] - high[j] * off[j + 1]) / middle[j];
		for (j = 0; j < n; j++)
			heat[j] -= off[j];
	}
	/* what goes over the boundaries at these temperatures, from one to the other */
	for (j = 0; j + 1 < n; j++)
	{
		const gdouble over = dt * between_them[j] * (t[j] - t[j + 1]);

		self->cells[j].heat -= over;
		self->cells[j + 1].heat += over;
	}
	for (k = 0; k < n_faces (self); k++)
	{
		const gdouble in = dt * p->area[k == 0 ? 0 : n] * q[k];
		gdouble       air, unused;
		const gdouble wet = film_boils (self, k, skin[k], takes[k], &unused) * dt;

		self->cells[k == 0 ? 0 : n - 1].heat += in;
		/* what the water took is in it, and goes off with its steam */
		self->books.heat_in += in + wet * p->area[k == 0 ? 0 : n];
		self->film_heat[k] += wet;
		(void) into_face (self, k, skin[k], extra[k], &unused, &air);
		self->books.heat_shone += in + (wet - dt * air) * p->area[k == 0 ? 0 : n];
		self->skin[k] = skin[k];
	}
	for (j = 0; j < n; j++)
		self->cells[j].temperature = t[j];
}

/* What a kg of the gas that comes out of it is: how much of it is carbon and hydrogen,
 * by how much oxygen it wants (Huggett), as from wood to polyethylene hydrogen goes with
 * that; the rest is oxygen.  Returns the J that burning all of it gives. */
gdouble
_lrg_heating_get_gas (const LrgHeating *self,
                      gdouble          *out_carbon,
                      gdouble          *out_hydrogen)
{
	const gdouble rest = MAX (1.0 - self->coal_share - self->ash_share, 1e-3);
	/* what the char keeps of the heat is not in the gas */
	const gdouble heat = MAX (self->burning_heat - self->coal_share * COAL_HEAT, 0.0) / rest;
	const gdouble wants = heat / self->set[SET_OXYGEN_HEAT];

	*out_hydrogen = 0.0035 + 0.0421 * MIN (wants, 3.6);
	*out_carbon = ageing_within ((wants + 1.0 - 9.0 * *out_hydrogen) / (1.0 + COAL_AIR), 0.0, 1.0 - *out_hydrogen);
	return heat;
}

/* What comes out of it, and whether it burns: @gas in kg over dt for each face. */
static void
burn (LrgHeating   *self,
      const Places *p,
      const gdouble *gas,
      gdouble       dt)
{
	gdouble       carbon, hydrogen;
	guint         k;

	_lrg_heating_get_gas (self, &carbon, &hydrogen);
	for (k = 0; k < n_faces (self); k++)
	{
		const LrgHeatFace *f = &self->faces[k];
		const gdouble      area = p->area[k == 0 ? 0 : self->n];

		self->gas[k] = area > 0.0 ? gas[k] / (area * dt) : 0.0;
		self->watts[k] = 0.0;
		if (self->flaming[k])
			self->flaming[k] = self->set[SET_BURNING] > 0.0 && self->gas[k] >= self->set[SET_FIRE_END] && f->oxygen >= self->set[SET_FLAME_AIR];
		else
			self->flaming[k] = self->set[SET_BURNING] > 0.0 && self->gas[k] >= self->set[SET_FIRE_POINT] && f->oxygen >= self->set[SET_FLAME_AIR] && (f->flame || self->skin[k] >= self->lights + 150.0 || f->temperature >= 800.0);
		if (self->flaming[k])
		{
			/* with little air more of it stays half burnt */
			const gdouble poor = ageing_ramp (1.0 - f->oxygen, 0.0, 0.4);
			const gdouble soot = MIN (gas[k] * self->soot_share * (1.0 + poor), 0.5 * gas[k] * carbon);
			const gdouble monoxide = MIN (gas[k] * (0.005 + 0.1 * poor), 0.4 * gas[k] * carbon / 0.429);
			const gdouble dioxide = MAX (gas[k] * carbon - soot - 0.429 * monoxide, 0.0) * 3.667;
			const gdouble vapour = 9.0 * hydrogen * gas[k];
			const gdouble oxygen = MAX (soot + monoxide + dioxide + vapour - gas[k], 0.0);

			self->books.burnt += gas[k];
			self->books.soot += soot;
			self->books.carbon_monoxide += monoxide;
			self->books.carbon_dioxide += dioxide;
			self->books.vapour += vapour;
			self->books.oxygen += oxygen;
			/* what stays soot and monoxide has not given its heat */
			self->books.heat_flame += oxygen * self->set[SET_OXYGEN_HEAT];
			self->watts[k] = area > 0.0 ? oxygen * self->set[SET_OXYGEN_HEAT] / (area * dt) : 0.0;
		}
		else
			self->books.smoke += gas[k];
	}
}

/* The water that has boiled off the faces. */
static void
steam_off (LrgHeating   *self,
           const Places *p,
           gdouble       dt)
{
	guint k;

	for (k = 0; k < n_faces (self); k++)
	{
		const gdouble area = p->area[k == 0 ? 0 : self->n];
		const gdouble hot = self->film[k] * WATER_WARMTH * (BOILS - ROOM);
		gdouble       mass;

		self->boiled[k] = 0.0;
		if (!(self->film[k] > 0.0) || self->film_heat[k] <= hot)
			continue;
		mass = (self->film_heat[k] - hot) / WATER_HEAT;
		if (mass > self->film[k] * (1.0 - 1e-9))
			mass = self->film[k];
		/* each kilogram takes with it what all of them were warmed by, too */
		self->books.heat_off += area * (mass == self->film[k] ? self->film_heat[k] : mass * (WATER_HEAT + WATER_WARMTH * (BOILS - ROOM)));
		self->books.steam += area * mass;
		self->film[k] -= mass;
		self->film_heat[k] = self->film[k] * WATER_WARMTH * (BOILS - ROOM);
		self->boiled[k] = mass / dt;
	}
}

/* A metal that burns: its vapour meets the oxygen that comes to it, right at the face, and
 * becomes white smoke and a crust of oxide.  Air brings as much oxygen as it brings heat
 * (Spalding).  Steam gives up its own at once, and its hydrogen burns above: as much oxygen
 * from the air in the end, and far quicker. */
static void
flare (LrgHeating   *self,
       const Places *p,
       gdouble       dt)
{
	guint k;
	guint i;

	for (k = 0; k < n_faces (self); k++)
	{
		const LrgHeatFace *f = &self->faces[k];
		const gdouble      area = p->area[k == 0 ? 0 : self->n];
		const gdouble      wants = self->oxide_gain - 1.0;
		gdouble            brings, left, burnt = 0.0;

		self->watts[k] = 0.0;
		self->flaming[k] = self->set[SET_BURNING] > 0.0 && f->oxygen >= 0.25 * self->set[SET_FLAME_AIR] && area > 0.0 &&
		                   self->skin[k] >= self->flares - (self->flaming[k] ? 80.0 : 0.0);
		if (!self->flaming[k])
			continue;
		brings = MAX (f->transfer, FLARE_DRAWS) / GAS_WARMTH * log1p (AIR_OXYGEN * MIN (f->oxygen, 4.0) / wants);
		brings += self->boiled[k] * 0.8881 / wants;
		left = brings * area * dt;
		for (i = 0; i < self->n && left > 0.0; i++)
		{
			const guint   j = k == 0 ? i : self->n - 1 - i;
			Cell         *c = &self->cells[j];
			const gdouble mass = MIN (c->dry, left);
			gdouble       molten, along;

			if (mass <= 0.0)
				continue;
			state (self, c, c->heat, c->temperature, NULL, &molten, NULL);
			along = mass * (look_up (self->warmth, c->temperature, NULL) + molten * self->melting_heat);
			lose (self, j, mass / self->density);
			c->dry -= mass;
			c->heat -= along;
			self->books.heat_off += along;
			burnt += mass;
			left -= mass;
		}
		self->books.burnt += burnt;
		self->books.oxygen += burnt * wants;
		self->books.oxide += burnt * self->oxide_gain * (1.0 - self->oxide_smokes);
		self->books.oxide_smoke += burnt * self->oxide_gain * self->oxide_smokes;
		self->books.heat_flame += burnt * self->burning_heat;
		self->watts[k] = burnt * self->burning_heat / (area * dt);
	}
}

/* Heat takes the material of a layer apart: into char, ash and gas.  Returns kg of
 * the gas. */
static gdouble
split (LrgHeating *self,
       guint       j,
       gdouble     dt)
{
	Cell         *c = &self->cells[j];
	const gdouble was = c->temperature;
	const gdouble rest = 1.0 - self->coal_share - self->ash_share;
	const gdouble molten = was > self->melts ? self->melting_heat : 0.0;
	gdouble       low = MAX (0.5 * was, 1.0);
	gdouble       high = was;
	gdouble       t = was;
	gdouble       mass = 0.0;
	Cell          after = *c;
	guint         i;

	if (c->dry <= 0.0 || was < 0.55 * self->lights)
		return 0.0;
	/* what it takes cools the layer, and that slows it: solved together, as a layer
	 * of plastic would else be gone at once */
	for (i = 0; i < 48; i++)
	{
		const gdouble speed = exp (MIN (-self->split_energy * (1.0 / t - 1.0 / self->lights), 40.0)) / 60.0 * self->set[SET_CHARRING];
		gdouble       off;

		mass = c->dry * -expm1 (-MIN (speed * dt, 700.0));
		after.dry = c->dry - mass;
		after.coal = c->coal + mass * self->coal_share;
		after.ash = c->ash + mass * self->ash_share;
		off = warm (self, &after, t, NULL) + after.dry * molten + mass * self->split_heat + mass * rest * (look_up (self->warmth, t, NULL) + molten) - c->heat;
		if (i == 0 && off <= 0.0)
			break;
		if (off > 0.0)
			high = t;
		else
			low = t;
		if (high - low < 1e-7 * was)
			break;
		t = 0.5 * (low + high);
	}
	if (mass <= 1e-12 * c->dry)
		return 0.0;
	/* the last crumbs go too */
	if (after.dry < 1e-6 * mass)
	{
		mass = c->dry;
		after.dry = 0.0;
		after.coal = c->coal + mass * self->coal_share;
		after.ash = c->ash + mass * self->ash_share;
	}
	after.heat = c->heat - mass * self->split_heat - mass * rest * (look_up (self->warmth, t, NULL) + molten);
	self->books.heat_split += mass * self->split_heat;
	self->books.heat_off += mass * rest * (look_up (self->warmth, t, NULL) + molten);
	lose (self, j, MAX (volume (self, c) - volume (self, &after), 0.0));
	*c = after;
	c->temperature = state (self, c, c->heat, t, NULL, NULL, NULL);
	return mass * rest;
}

/* What is molten at a face runs down it as a film does (Nusselt), and off. */
static void
run_off (LrgHeating   *self,
         const Places *p,
         guint         face,
         gdouble       dt)
{
	const LrgHeatFace *f = &self->faces[face];
	const gdouble      area = p->area[face == 0 ? 0 : self->n];
	gdouble            film = 0.0;
	gdouble            hottest = 0.0;
	gdouble            thick, film_after, left;
	guint              i;

	if (f->fall <= 0.0 || !isfinite (self->melts) || area <= 0.0 || self->skin[face] < self->melts - 50.0)
		return;
	for (i = 0; i < self->n; i++)
	{
		const Cell *c = &self->cells[face == 0 ? i : self->n - 1 - i];
		gdouble     molten;

		state (self, c, c->heat, c->temperature, NULL, &molten, NULL);
		film += c->dry * molten / self->density / area;
		hottest = MAX (hottest, c->temperature);
		if (molten < 1.0)
			break;
	}
	if (film <= self->set[SET_MELT_FILM])
		return;
	thick = ask_at (self, "melt-viscosity", hottest);
	/* metals and glass that nobody told of run like water and honey; what burns is of
	 * long molecules */
	thick = ageing_within (ageing_or (thick, isfinite (self->lights) ? 200.0 : 5e-3), 1e-5, 1e15);
	film_after = film / sqrt (1.0 + 2.0 * self->density * GRAVITY / (3.0 * thick * f->fall) * film * film * dt);
	left = (film - MAX (film_after, self->set[SET_MELT_FILM])) * self->density * area;
	for (i = 0; i < self->n && left > 0.0; i++)
	{
		const guint j = face == 0 ? i : self->n - 1 - i;
		Cell       *c = &self->cells[j];
		gdouble     molten, mass, along;

		state (self, c, c->heat, c->temperature, NULL, &molten, NULL);
		mass = MIN (c->dry * molten, left);
		if (mass <= 0.0)
			break;
		along = mass * (look_up (self->warmth, c->temperature, NULL) + self->melting_heat);
		lose (self, j, mass / self->density);
		c->dry -= mass;
		c->heat -= along;
		self->books.heat_off += along;
		self->books.heat_melt += along;
		self->books.melt += mass * (1.0 - self->slag_share);
		self->books.slag += mass * self->slag_share;
		self->ready_temperature = (self->ready_temperature * (self->ready[0] + self->ready[1]) + c->temperature * mass) / (self->ready[0] + self->ready[1] + mass);
		self->ready[0] += mass * (1.0 - self->slag_share);
		self->ready[1] += mass * self->slag_share;
		left -= mass;
	}
}

/* m3 of a layer of @layers, on the average, when it is @thickness thick */
static gdouble
layer_of (LrgHeatShape shape,
          gdouble      thickness,
          guint        layers)
{
	return (shape == LRG_HEAT_PLATE ? thickness : shape == LRG_HEAT_BAR ? 0.25 * G_PI * thickness * thickness : G_PI / 6.0 * thickness * thickness * thickness) / layers;
}

/* Layers of which next to nothing is left join the next one, or are gone. */
static void
join (LrgHeating *self)
{
	const gdouble whole = layer_of (self->shape, self->thickness, self->n_begun);
	guint j;

	for (j = 0; j < self->n;)
	{
		Cell *c = &self->cells[j];

		/* the inner ones of a ball are small from the beginning */
		if (volume (self, c) > (self->shape == LRG_HEAT_PLATE ? 0.05 : 1e-6) * whole)
		{
			j++;
			continue;
		}
		if (self->n > 1)
		{
			Cell *to = j + 1 < self->n ? c + 1 : c - 1;

			to->heat += c->heat;
			to->dry += c->dry;
			to->coal += c->coal;
			to->ash += c->ash;
			to->water += c->water;
			to->temperature = state (self, to, to->heat, to->temperature, NULL, NULL, NULL);
			memmove (c, c + 1, (self->n - 1 - j) * sizeof *c);
			self->n--;
			continue;
		}
		/* the last of it: its ash lies there; the rest of a gram goes off as smoke, but
		 * what does not burn has run off */
		self->books.ash += c->ash;
		if (!isfinite (self->lights_at) && isfinite (self->melts))
		{
			self->books.melt += c->dry * (1.0 - self->slag_share);
			self->books.slag += c->dry * self->slag_share;
			self->books.heat_melt += c->heat;
			self->ready[0] += c->dry * (1.0 - self->slag_share);
			self->ready[1] += c->dry * self->slag_share;
			if (!(self->ready_temperature > 0.0))
				self->ready_temperature = c->temperature;
			self->books.smoke += c->coal;
		}
		else
			self->books.smoke += c->dry + c->coal;
		self->books.steam += c->water;
		self->books.heat_off += c->heat;
		self->n = 0;
	}
}

static gdouble
pull_of (LrgHeating   *self,
         const Places *p,
         gdouble      *out_depth)
{
	const gdouble stiff = ask_at (self, "stiffness", ROOM);
	const gdouble by = stiff * self->expansion / (1.0 - self->poisson);
	gdouble       mean = 0.0;
	gdouble       tilt = 0.0;
	gdouble       most = 0.0;
	gdouble       x = 0.0;
	guint         j;

	if (out_depth != NULL)
		*out_depth = 0.0;
	if (!isfinite (by) || self->n == 0 || p->all <= 0.0)
		return 0.0;
	for (j = 0; j < self->n; j++)
	{
		mean += self->cells[j].temperature * volume (self, &self->cells[j]) / p->all;
		if (self->shape == LRG_HEAT_PLATE)
			tilt += self->cells[j].temperature * p->wide[j] * (x + 0.5 * p->wide[j] - 0.5 * p->across);
		x += p->wide[j];
	}
	tilt *= 12.0 / (p->across * p->across * p->across);
	x = 0.0;
	for (j = 0; j < self->n + 2; j++)
	{
		/* both skins, and the middles of the layers */
		const gboolean skin = j >= self->n;
		const gdouble  at = j == self->n ? 0.0 : j == self->n + 1 ? p->across : x + 0.5 * p->wide[j];
		const gdouble  t = !skin ? self->cells[j].temperature : j == self->n ? self->skin[0] : n_faces (self) == 2 ? self->skin[1] : self->cells[self->n - 1].temperature;
		const gdouble  pull = by * (mean + tilt * (at - 0.5 * p->across) - t);

		if (pull > most)
		{
			most = pull;
			if (out_depth != NULL)
				*out_depth = at;
		}
		if (!skin)
			x += p->wide[j];
	}
	return most;
}

static void
step (LrgHeating *self,
      gdouble     dt)
{
	Places  p;
	gdouble extra[2] = { 0.0, 0.0 };
	gdouble gas[2] = { 0.0, 0.0 };
	guint   k;
	guint   j;

	measure (self, &p);
	for (k = 0; k < n_faces (self); k++)
		extra[k] = glow (self, &p, k, dt) + self->pending[k] / dt;
	/* pending heat is entered with what comes through the face, glowing is not */
	for (k = 0; k < n_faces (self); k++)
	{
		const gdouble own = (extra[k] - self->pending[k] / dt) * p.area[k == 0 ? 0 : self->n] * dt;

		self->books.heat_in -= own;
		self->books.heat_shone -= own;
	}
	self->pending[0] = self->pending[1] = 0.0;
	conduct (self, &p, extra, dt);

	for (j = 0; j < self->n; j++)
	{
		Cell   *c = &self->cells[j];
		gdouble boiled = 0.0;

		c->temperature = state (self, c, c->heat, c->temperature, &boiled, NULL, NULL);
		if (boiled > 0.0 && c->water > 0.0)
		{
			const gdouble mass = c->water * boiled;
			/* what broke its bonds is gone too, though it warms no steam */
			const gdouble along = mass * (self->boil_heat + WATER_WARMTH * (BOILS - ROOM));

			c->water -= mass;
			c->heat -= along;
			self->books.heat_off += along;
			self->books.steam += mass;
		}
	}
	steam_off (self, &p, dt);
	if (isfinite (self->flares))
		flare (self, &p, dt);
	if (isfinite (self->lights))
	{
		const gboolean both = n_faces (self) == 2 && self->skin[0] > 500.0 && self->skin[1] > 500.0;
		const guint    hotter = n_faces (self) == 2 && self->skin[1] > self->skin[0] ? 1 : 0;

		for (j = 0; j < self->n; j++)
			gas[both ? (j < self->n / 2 ? 0 : 1) : hotter] += split (self, j, dt);
		burn (self, &p, gas, dt);
	}
	if (self->brittle < HUGE_VAL && !self->cracked && self->set[SET_HEAT_CRACKS] > 0.0)
	{
		const gdouble most = pull_of (self, &p, NULL);

		self->cracked = most > self->brittle;
	}
	for (k = 0; k < n_faces (self); k++)
		run_off (self, &p, k, dt);
	if (self->growth != NULL && self->set[SET_SCALE] > 0.0)
		for (k = 0; k < n_faces (self); k++)
			if (self->faces[k].oxygen > 0.0)
				self->oxide[k] = sqrt (self->oxide[k] * self->oxide[k] + 2.0 * look_up (self->growth, self->skin[k], NULL) * dt * self->set[SET_SCALE]);
	join (self);
}

/* whether nothing goes on */
static gboolean
rests (LrgHeating *self)
{
	guint k;
	guint j;

	if (self->n == 0)
		return TRUE;
	for (k = 0; k < n_faces (self); k++)
	{
		const LrgHeatFace *f = &self->faces[k];

		if (self->film[k] > 0.0 && fabs (self->film_heat[k] / (self->film[k] * WATER_WARMTH) + ROOM - self->skin[k]) > 0.02)
			return FALSE;
		if (self->pending[k] != 0.0 || f->flux > 0.0 || self->flaming[k] || self->gas[k] > 0.0 || f->temperature > 340.0 ||
		    fabs (f->temperature - self->skin[k]) > 0.02 || fabs (f->radiant - self->skin[k]) > 0.02 ||
		    (f->touch > 0.0 && fabs (f->touching - self->skin[k]) > 0.02))
			return FALSE;
	}
	for (j = 0; j < self->n; j++)
		if (fabs (self->cells[j].temperature - self->skin[0]) > 0.02)
			return FALSE;
	return TRUE;
}

/* The longest good step just now: so long that heat goes over a few layers, and less
 * where things come apart and flames feed back. */
static gdouble
longest_step (LrgHeating *self)
{
	const gdouble far = self->shape == LRG_HEAT_PLATE ? 1.0 : 6.0 * self->thickness;
	gdouble       finest = 1e9;
	guint         i;

	const gdouble hot = MAX (self->skin[0], self->skin[1]);

	if (hot > 0.8 * MIN (self->lights, self->flares))
		return 0.25;
	/* water that boils off is a matter of moments */
	if ((self->film[0] > 0.0 || self->film[1] > 0.0) && hot > BOILS)
		return 0.05;
	for (i = 0; i < self->n; i += MAX (self->n / 8, 1u))
	{
		const gdouble wide = volume (self, &self->cells[i]) / far;
		gdouble       slope;

		look_up (self->warmth, self->cells[i].temperature, &slope);
		finest = MIN (finest, wide * wide * self->density * MAX (slope, 10.0) / look_up (self->conducts, self->cells[i].temperature, NULL));
	}
	return ageing_within (4.0 * finest, 0.02, 5.0);
}

void
lrg_heating_advance (LrgHeating *self,
                     gdouble     dt)
{
	_lrg_heating_advance (self, dt, NULL);
}

void
_lrg_heating_advance (LrgHeating   *self,
                      gdouble       dt,
                      GCancellable *cancellable)
{
	gboolean was_cracked;
	gboolean was[2];
	guint    i;

	g_return_if_fail (LRG_IS_HEATING (self));
	if (!(dt > 0.0) || !isfinite (dt))
		return;
	attend (self);
	dt *= self->set[SET_HEAT];
	if (!(dt > 0.0) || rests (self))
		return;
	was_cracked = self->cracked;
	was[0] = self->flaming[0];
	was[1] = self->flaming[1];
	/* a day at once is a rough day: no more than some two thousand steps */
	for (i = 0; dt > 0.0 && self->n > 0 && !g_cancellable_is_cancelled (cancellable); i++)
	{
		const gdouble longest = MAX (longest_step (self), dt / MAX (2000.0 - i, 1.0));
		const gdouble now = dt > 1.0001 * longest ? dt / ceil (dt / longest - 1e-4) : dt;

		step (self, now);
		dt = now < dt ? dt - now : 0.0;
	}
	if (self->n == 0)
	{
		self->flaming[0] = self->flaming[1] = FALSE;
		self->gas[0] = self->gas[1] = self->watts[0] = self->watts[1] = 0.0;
	}
	g_object_ref (self);
	for (i = 0; i < 2; i++)
		if (was[i] != self->flaming[i])
			g_signal_emit (self, signals[SIGNAL_LIT], 0, i, self->flaming[i]);
	if (self->cracked && !was_cracked)
		g_signal_emit (self, signals[SIGNAL_CRACKED], 0, self->brittle);
	g_object_unref (self);
}

/* The outermost layer at a face: its temperature, m2 K/W from its middle to the skin,
 * and J/(m2 K) of it, or of as much as heat reaches in @dt */
static gdouble
outermost (LrgHeating *self,
           guint       face,
           gdouble     dt,
           gdouble    *out_half,
           gdouble    *out_holds)
{
	const guint   j = face == 0 ? 0 : self->n - 1;
	const Cell   *c = &self->cells[j];
	const gdouble conducts = look_up (self->conducts, c->temperature, NULL);
	gdouble       slope, holds;
	Places        p;

	measure (self, &p);
	warm (self, c, c->temperature, &slope);
	holds = slope / MAX (volume (self, c), 1e-300);
	*out_half = 0.5 * p.wide[j] / conducts;
	*out_holds = MAX (slope / MAX (p.area[face == 0 ? 0 : self->n], 1e-300), sqrt (conducts * holds * dt));
	return c->temperature;
}

/* Heat goes from one thing to another over @conducts W/K for @dt: @area of a face of
 * @self is as much as is there for each square metre that it is reckoned for, and so of
 * @other.  Returns the J that went to @self. */
gdouble
_lrg_heating_exchange (LrgHeating *self,
                       guint       face,
                       gdouble     area,
                       LrgHeating *other,
                       guint       other_face,
                       gdouble     other_area,
                       gdouble     conducts,
                       gdouble     dt)
{
	gdouble own, its, half[2], holds[2], both, over;

	attend (self);
	attend (other);
	if (!(self->set[SET_HEAT] > 0.0) || !(other->set[SET_HEAT] > 0.0))
		return 0.0;
	if (!(dt > 0.0) || !isfinite (dt) || !(conducts > 0.0) || !(area > 0.0) || !(other_area > 0.0) || self == other || self->n == 0 || other->n == 0 ||
	    face >= n_faces (self) || other_face >= n_faces (other))
		return 0.0;
	/* two layers that come to one temperature: they cannot pass each other */
	own = outermost (self, face, dt, &half[0], &holds[0]);
	its = outermost (other, other_face, dt, &half[1], &holds[1]);
	both = 1.0 / (holds[0] * area) + 1.0 / (holds[1] * other_area);
	over = (its - own) / both * -expm1 (-dt * both / (1.0 / conducts + half[0] / area + half[1] / other_area));
	self->pending[face] += over / area;
	other->pending[other_face] -= over / other_area;
	return over;
}

gdouble
lrg_heating_touch (LrgHeating *self,
                   guint       face,
                   LrgHeating *other,
                   guint       other_face,
                   gdouble     touch,
                   gdouble     dt)
{
	g_return_val_if_fail (LRG_IS_HEATING (self) && LRG_IS_HEATING (other), 0.0);
	return _lrg_heating_exchange (self, face, 1.0, other, other_face, 1.0, ageing_within (touch, 0.0, 1e12), dt);
}

/* For as long as @self is there. */
LrgHeating *
_lrg_heating_new_like (LrgHeating *self)
{
	LrgHeating *like = lrg_heating_new (self->ask, self->substance, NULL, self->shape, self->thickness, 0.0, ROOM, self->n_begun);

	lrg_heating_set_settings (like, self->settings);
	return like;
}

/* The flames of @self shine at @other: @joules that the air of its room does not get. */
void
_lrg_heating_shine_at (LrgHeating *self,
                       gdouble     area,
                       LrgHeating *other,
                       guint       other_face,
                       gdouble     other_area,
                       gdouble     joules)
{
	if (!(area > 0.0) || !(other_area > 0.0) || !(joules > 0.0) || !isfinite (joules) || other_face >= n_faces (other) || other->n == 0)
		return;
	other->pending[other_face] += joules / other_area;
	self->given.heat_flame += joules / area;
}

/* As many layers as in the beginning, each as thick as the others, with what was there. */
static void
layer_anew (LrgHeating *self)
{
	g_autofree Cell *now = g_new0 (Cell, self->n_begun);
	gdouble          all = 0.0;
	gdouble          each, full = 0.0;
	guint            i;
	guint            j = 0;

	for (i = 0; i < self->n; i++)
		all += volume (self, &self->cells[i]);
	each = all / self->n_begun;
	if (!(each > 0.0))
		return;
	for (i = 0; i < self->n; i++)
	{
		const Cell   *from = &self->cells[i];
		const gdouble has = volume (self, from);
		gdouble       left = has;

		while (left > 0.0)
		{
			const gboolean last = j + 1 == self->n_begun;
			const gdouble  takes = last ? left : MIN (left, each - full);
			const gdouble  share = takes / has;
			Cell          *to = &now[j];

			to->heat += from->heat * share;
			to->dry += from->dry * share;
			to->coal += from->coal * share;
			to->ash += from->ash * share;
			to->water += from->water * share;
			to->temperature = from->temperature;
			left -= takes;
			full += takes;
			if (!last && full >= each * (1.0 - 1e-12))
			{
				j++;
				full = 0.0;
			}
			if (left <= 1e-12 * has)
				break;
		}
	}
	self->n = 0;
	for (i = 0; i < self->n_begun; i++)
		if (now[i].dry + now[i].coal > 0.0)
		{
			now[i].temperature = state (self, &now[i], now[i].heat, now[i].temperature, NULL, NULL, NULL);
			self->cells[self->n++] = now[i];
		}
}

void
lrg_heating_add (LrgHeating *self,
                 guint       face,
                 gdouble     mass,
                 gdouble     temperature)
{
	Cell    more = { 0 };
	Cell   *to;
	gdouble all = 0.0;
	guint   i;

	g_return_if_fail (LRG_IS_HEATING (self));
	mass = ageing_within (mass, 0.0, 1e9);
	if (!(mass > 0.0) || self->shape != LRG_HEAT_PLATE || face > 1)
		return;
	attend (self);
	temperature = ageing_within (ageing_or (temperature, ROOM), 1.0, 5000.0);
	self->thickness = MIN (self->thickness + mass / self->density, 1e3);
	more.dry = mass;
	more.temperature = temperature;
	more.heat = mass * look_up (self->warmth, temperature, NULL) + (temperature >= self->melts ? mass * self->melting_heat : 0.0);
	if (self->n == 0)
	{
		self->cells[0] = more;
		self->n = 1;
		self->skin[0] = self->skin[1] = temperature;
		layer_anew (self);
		return;
	}
	to = &self->cells[face == 0 ? 0 : self->n - 1];
	to->heat += more.heat;
	to->dry += more.dry;
	to->temperature = state (self, to, to->heat, to->temperature, NULL, NULL, NULL);
	for (i = 0; i < self->n; i++)
		all += volume (self, &self->cells[i]);
	if (volume (self, to) > 2.5 * all / self->n || self->n < self->n_begun / 2)
		layer_anew (self);
}

/* It covers @by times as much ground, and is as much thinner.  What it is told by the square
 * metre goes along, so that the area by that stays what it was. */
void
_lrg_heating_spread (LrgHeating *self,
                     gdouble     by)
{
	gdouble *book = (gdouble *) &self->books;
	gdouble *given = (gdouble *) &self->given;
	guint    i;

	if (!(by > 0.0) || !isfinite (by) || self->shape != LRG_HEAT_PLATE)
		return;
	for (i = 0; i < self->n; i++)
	{
		self->cells[i].heat /= by;
		self->cells[i].dry /= by;
		self->cells[i].coal /= by;
		self->cells[i].ash /= by;
		self->cells[i].water /= by;
	}
	for (i = 0; i < sizeof self->books / sizeof (gdouble); i++)
	{
		book[i] /= by;
		given[i] /= by;
	}
	for (i = 0; i < 2; i++)
	{
		self->pending[i] /= by;
		self->gone[i] /= by;
		self->ready[i] /= by;
		self->film[i] /= by;
		self->film_heat[i] /= by;
	}
	self->thickness /= by;
}

/* ==========================================================================
 * What it is like
 * ========================================================================== */

gdouble
lrg_heating_get_temperature (LrgHeating *self,
                             gdouble     depth)
{
	Places  p;
	gdouble x = 0.0;
	gdouble before_x = 0.0;
	gdouble before;
	guint   j;

	g_return_val_if_fail (LRG_IS_HEATING (self), ROOM);
	if (self->n == 0)
		return self->faces[0].temperature;
	measure (self, &p);
	if (isnan (depth))
	{
		gdouble sum = 0.0;

		for (j = 0; j < self->n; j++)
			sum += self->cells[j].temperature * volume (self, &self->cells[j]);
		return sum / p.all;
	}
	depth = MAX (depth, 0.0);
	before = self->skin[0];
	for (j = 0; j < self->n; j++)
	{
		const gdouble at = x + 0.5 * p.wide[j];

		if (depth <= at)
			return before + (self->cells[j].temperature - before) * (depth - before_x) / MAX (at - before_x, 1e-30);
		before = self->cells[j].temperature;
		before_x = at;
		x += p.wide[j];
	}
	if (n_faces (self) == 1)
		return before;
	return before + (self->skin[1] - before) * ageing_within ((depth - before_x) / MAX (x - before_x, 1e-30), 0.0, 1.0);
}

gdouble
lrg_heating_get_face_temperature (LrgHeating *self,
                                  guint       face)
{
	g_return_val_if_fail (LRG_IS_HEATING (self), ROOM);
	return self->skin[face == 1 && n_faces (self) == 2 ? 1 : 0];
}

gdouble
lrg_heating_get_thickness (LrgHeating *self)
{
	Places p;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	if (self->n == 0)
		return 0.0;
	measure (self, &p);
	return self->shape == LRG_HEAT_PLATE ? p.across : 2.0 * p.across;
}

/* m3 of a layer that are neither char nor molten */
static gdouble
sound (LrgHeating *self,
       guint       j)
{
	const Cell *c = &self->cells[j];
	gdouble     molten;

	state (self, c, c->heat, c->temperature, NULL, &molten, NULL);
	return c->dry / self->density * (1.0 - molten);
}

gdouble
lrg_heating_get_sound_thickness (LrgHeating *self)
{
	gdouble v = 0.0;
	guint   j;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	for (j = 0; j < self->n; j++)
		v += sound (self, j);
	return self->shape == LRG_HEAT_PLATE ? v : 2.0 * radius_of (self, v);
}

gdouble
lrg_heating_get_char_depth (LrgHeating *self,
                            guint       face)
{
	gdouble deep, whole = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	if (n_faces (self) == 1)
	{
		for (i = 0; i < self->n; i++)
			whole += self->cells[i].dry / self->density;
		return MAX (0.5 * self->thickness - radius_of (self, whole), 0.0);
	}
	face = MIN (face, 1u);
	deep = self->gone[face];
	for (i = 0; i < self->n; i++)
	{
		const Cell   *c = &self->cells[face == 0 ? i : self->n - 1 - i];
		const gdouble share = charred (self, c);

		if (share < 0.01)
			break;
		deep += share * volume (self, c);
	}
	return deep;
}

gdouble
lrg_heating_get_molten_share (LrgHeating *self)
{
	gdouble all = 0.0;
	gdouble liquid = 0.0;
	guint   j;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	for (j = 0; j < self->n; j++)
	{
		all += volume (self, &self->cells[j]);
		liquid += self->cells[j].dry / self->density - sound (self, j);
	}
	return all > 0.0 ? ageing_within (liquid / all, 0.0, 1.0) : 0.0;
}

gboolean
lrg_heating_is_burning (LrgHeating *self,
                        guint       face,
                        gdouble    *out_watts)
{
	g_return_val_if_fail (LRG_IS_HEATING (self), FALSE);
	face = MIN (face, 1u);
	if (out_watts != NULL)
		*out_watts = self->watts[face];
	return self->flaming[face];
}

gdouble
lrg_heating_get_stress (LrgHeating *self,
                        gdouble    *out_depth)
{
	Places p;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	measure (self, &p);
	return pull_of (self, &p, out_depth);
}

gboolean
lrg_heating_is_cracked (LrgHeating *self)
{
	g_return_val_if_fail (LRG_IS_HEATING (self), FALSE);
	return self->cracked;
}

/* EN 1993-1-2, 3.2.2: stress for a strain of steel at some temperature */
static gdouble
stress_of (gdouble strain,
           gdouble stiff,
           gdouble even,           /* up to there it goes in a straight line */
           gdouble yields)
{
	const gdouble e = fabs (strain);
	const gdouble e_even = stiff > 0.0 ? even / stiff : 0.0;
	gdouble       s;

	if (yields <= 0.0 || stiff <= 0.0)
		return 0.0;
	if (e <= e_even)
		s = stiff * e;
	else if (e >= 0.02 || yields - even <= 1e-9 * yields)
		s = yields;
	else
	{
		const gdouble y = yields - even;
		const gdouble w = 0.02 - e_even;
		const gdouble below = w * stiff - 2.0 * y;
		const gdouble c = below > 0.0 ? y * y / below : 0.0;
		const gdouble a = sqrt (w * (w + c / stiff));
		const gdouble b = sqrt (c * w * stiff + c * c);

		s = below > 0.0 ? even - c + b / a * sqrt (MAX (a * a - (0.02 - e) * (0.02 - e), 0.0)) : even + y * (e - e_even) / w;
	}
	return strain < 0.0 ? -s : s;
}

typedef struct
{
	guint   n;
	gdouble at[MAX_CELLS];
	gdouble wide[MAX_CELLS];
	gdouble stiff[MAX_CELLS];
	gdouble even[MAX_CELLS];
	gdouble yields[MAX_CELLS];
	gdouble grown[MAX_CELLS];
	gdouble across;
} Section;

/* asks the material once for how strong it is, hot and cold */
static void
learn_strength (LrgHeating *self)
{
	const gdouble to = MIN (self->melts, 1e6) + 1e7 * MIN (self->lights, 1e6);
	guint         i;

	if (self->bears != NULL && self->bears_to == to)
		return;
	if (self->bears == NULL)
	{
		self->bears = g_new (gfloat, TABLE);
		self->stiffs = g_new (gfloat, TABLE);
	}
	self->bears_to = to;
	for (i = 0; i < TABLE; i++)
	{
		const gdouble t = MAX (i * TABLE_STEP, 1.0);
		gdouble       yields = hot (self, "yield-strength", t);

		if (!isfinite (yields))
			yields = hot (self, "bending-strength", t);
		if (!isfinite (yields))
			yields = hot (self, "tensile-strength", t);
		self->bears[i] = (gfloat) ageing_within (ageing_or (yields, 0.0), 0.0, 1e15);
		self->stiffs[i] = (gfloat) ageing_within (ageing_or (hot (self, "stiffness", t), 0.0), 0.0, 1e15);
	}
}

static void
cut (LrgHeating *self,
     Section    *s)
{
	Places  p;
	gdouble x = 0.0;
	guint   j;

	learn_strength (self);
	measure (self, &p);
	s->n = self->n;
	s->across = p.across;
	for (j = 0; j < self->n; j++)
	{
		const Cell   *c = &self->cells[j];
		const gdouble share = p.wide[j] > 0.0 ? sound (self, j) / volume (self, c) : 0.0;
		const gdouble yields = c->temperature >= self->melts ? 0.0 : look_up (self->bears, c->temperature, NULL);
		/* the straight part of the curve gets shorter up to 400 degrees C and stays so */
		const gdouble way = isfinite (self->melts) ? (c->temperature - ROOM) / (self->melts - ROOM) : 0.0;

		s->at[j] = x + 0.5 * p.wide[j] - 0.5 * p.across;
		s->wide[j] = p.wide[j] * share;
		s->yields[j] = MAX (yields, 0.0);
		s->stiff[j] = c->temperature >= self->melts ? 0.0 : MAX (look_up (self->stiffs, c->temperature, NULL), 0.0);
		s->even[j] = s->yields[j] * (1.0 - 0.58 * ageing_within ((way - 0.053) / 0.197, 0.0, 1.0));
		s->grown[j] = self->expansion * (c->temperature - ROOM);
		x += p.wide[j];
	}
}

/* The next try between two that lie on both sides of nothing: by the straight line
 * between them, where the caller halves an end that stayed twice (Illinois); and every
 * fourth time the middle. */
static gdouble
between_two (gdouble low,
             gdouble at_low,
             gdouble high,
             gdouble at_high,
             guint   round)
{
	const gdouble way = at_high - at_low;
	const gdouble x = round % 4 == 3 || !(way > 0.0) ? 0.5 * (low + high) : low - at_low * (high - low) / way;

	return x > low && x < high ? x : 0.5 * (low + high);
}

/* what a bend with a stretch in its middle pulls with, and its moment */
static gdouble
pull_and_moment (const Section *s,
                 gdouble        middle,
                 gdouble        bend,
                 gdouble       *out_moment)
{
	gdouble force = 0.0;
	gdouble moment = 0.0;
	guint   j;

	/* two places in each layer (Gauss), as the stress is not the same all through it */
	for (j = 0; j < 2 * s->n; j++)
	{
		const guint   l = j / 2;
		const gdouble at = s->at[l] + (j % 2 == 0 ? -0.288675 : 0.288675) * s->wide[l];
		const gdouble f = 0.5 * s->wide[l] * stress_of (middle + bend * at - s->grown[l], s->stiff[l], s->even[l], s->yields[l]);

		force += f;
		moment += f * at;
	}
	*out_moment = moment;
	return force;
}

/* the moment of a bend, with nothing pulling at the ends */
static gdouble
moment_of (const Section *s,
           gdouble        bend)
{
	gdouble low = -0.2 - fabs (bend) * s->across;
	gdouble high = -low;
	gdouble moment;
	gdouble at_low = pull_and_moment (s, low, bend, &moment);
	gdouble at_high = pull_and_moment (s, high, bend, &moment);
	gdouble most = MAX (fabs (at_low), fabs (at_high));
	gint    side = 0;
	guint   i;

	for (i = 0; i < 60; i++)
	{
		const gdouble middle = between_two (low, at_low, high, at_high, i);
		const gdouble force = pull_and_moment (s, middle, bend, &moment);
		const gint    now = force > 0.0 ? 1 : -1;

		if (fabs (force) <= 1e-8 * most || high - low < 1e-12)
			break;
		if (now > 0)
		{
			high = middle;
			at_high = force;
			at_low *= side == now ? 0.5 : 1.0;
		}
		else
		{
			low = middle;
			at_low = force;
			at_high *= side == now ? 0.5 : 1.0;
		}
		side = now;
	}
	return moment;
}

gdouble
lrg_heating_get_moment (LrgHeating *self)
{
	Section s;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	if (self->n == 0 || self->shape != LRG_HEAT_PLATE)
		return 0.0;
	cut (self, &s);
	/* so far that all of it yields */
	return s.across > 0.0 ? moment_of (&s, 0.6 / s.across) : 0.0;
}

gdouble
lrg_heating_get_bow (LrgHeating *self,
                     gdouble     moment)
{
	Section s;
	gdouble low, high, at_low, at_high;
	gint    side = 0;
	guint   i;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	if (!isfinite (moment))
		return HUGE_VAL;
	if (self->n == 0 || self->shape != LRG_HEAT_PLATE)
		return moment == 0.0 ? 0.0 : HUGE_VAL;
	cut (self, &s);
	if (s.across <= 0.0)
		return moment == 0.0 ? 0.0 : HUGE_VAL;
	high = 0.6 / s.across;
	low = -high;
	at_high = moment_of (&s, high) - moment;
	at_low = moment_of (&s, low) - moment;
	if (at_high <= 0.0 || at_low >= 0.0)
		return moment == 0.0 ? 0.0 : HUGE_VAL;
	/* where it bears far more, it bends in a straight line, near to nothing */
	for (i = 0; i < 60 && high - low > 1e-9 / s.across; i++)
	{
		const gdouble middle = between_two (low, at_low, high, at_high, i);
		const gdouble off = moment_of (&s, middle) - moment;
		const gint    now = off > 0.0 ? 1 : -1;

		if (fabs (off) <= 1e-6 * fabs (moment))
			return middle;
		if (now < 0)
		{
			low = middle;
			at_low = off;
			at_high *= side == now ? 0.5 : 1.0;
		}
		else
		{
			high = middle;
			at_high = off;
			at_low *= side == now ? 0.5 : 1.0;
		}
		side = now;
	}
	return 0.5 * (low + high);
}

/* What a thin film on a metal makes of light (Airy; Born and Wolf): the oxide of iron
 * has a refractive index of 2.5 or so and swallows little of the red. */
static gdouble
film_reflects (gdouble oxide,
               gdouble wave,
               gdouble index,
               gdouble swallows,
               gdouble metal,
               gdouble metal_k)
{
	/* r01 of air and film, r12 of film and metal, both looked at straight */
	const gdouble a = 1.0 + index, ka = swallows;
	const gdouble r1_re = ((1.0 - index) * a - ka * ka) / (a * a + ka * ka);
	const gdouble r1_im = -(ka * a + (1.0 - index) * ka) / (a * a + ka * ka);
	const gdouble b = index + metal, kb = swallows + metal_k;
	const gdouble d = index - metal, kd = swallows - metal_k;
	const gdouble r2_re = (d * b + kd * kb) / (b * b + kb * kb);
	const gdouble r2_im = (kd * b - d * kb) / (b * b + kb * kb);
	const gdouble turn = 4.0 * G_PI * index * oxide / wave;
	const gdouble fade = exp (-4.0 * G_PI * swallows * oxide / wave);
	/* with n + i k the wave goes on as exp (+i turn) */
	const gdouble c = cos (turn) * fade, s = sin (turn) * fade;
	const gdouble e_re = r2_re * c - r2_im * s, e_im = r2_re * s + r2_im * c;
	const gdouble up_re = r1_re + e_re, up_im = r1_im + e_im;
	const gdouble down_re = 1.0 + r1_re * e_re - r1_im * e_im, down_im = r1_re * e_im + r1_im * e_re;

	return (up_re * up_re + up_im * up_im) / (down_re * down_re + down_im * down_im);
}

gdouble
lrg_heating_get_tint (LrgHeating *self,
                      guint       face,
                      gdouble    *out_color)
{
	/* red, green and blue, each by three waves of it, in nm; iron there: n and k (Johnson and Christy 1974) */
	static const gdouble waves[3][3] = { { 595, 615, 640 }, { 520, 540, 560 }, { 440, 455, 475 } };
	static const gdouble iron[3][2] = { { 2.88, 3.05 }, { 2.75, 3.05 }, { 2.50, 2.75 } };
	gdouble oxide, index, swallows;
	guint   c;
	guint   i;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	oxide = self->oxide[face == 1 && n_faces (self) == 2 ? 1 : 0];
	if (out_color == NULL)
		return oxide;
	index = ageing_within (ageing_or (ask_at (self, "oxide-refraction", ROOM), 2.5), 1.0, 5.0);
	swallows = ageing_within (ageing_or (ask_at (self, "oxide-absorption", ROOM), 0.25), 0.0, 3.0);
	for (c = 0; c < 3; c++)
	{
		gdouble with = 0.0;
		gdouble without = 0.0;

		for (i = 0; i < 3; i++)
		{
			/* the blue is swallowed more */
			with += film_reflects (oxide, waves[c][i] * 1e-9, index, swallows * (1.0 + 0.5 * c), iron[c][0], iron[c][1]);
			without += film_reflects (0.0, waves[c][i] * 1e-9, index, swallows * (1.0 + 0.5 * c), iron[c][0], iron[c][1]);
		}
		/* as a screen has it */
		out_color[c] = pow (ageing_within (with / without, 0.0, 1.0), 1.0 / 2.2);
	}
	return oxide;
}

gdouble
lrg_heating_ask (gpointer     heating,
                 const gchar *property,
                 gdouble      temperature,
                 gdouble      wetness,
                 gdouble      rate)
{
	static const gchar * const colors[] = { "red", "green", "blue" };
	LrgHeating *self = heating;
	gdouble     sum = 0.0;
	gdouble     whole = 0.0;
	guint       c;
	guint       j;

	g_return_val_if_fail (LRG_IS_HEATING (self), NAN);
	g_return_val_if_fail (property != NULL, NAN);
	if (strcmp (property, "thickness") == 0)
		return lrg_heating_get_sound_thickness (self);
	if (strcmp (property, "temperature") == 0)
		return lrg_heating_get_temperature (self, NAN);
	for (c = 0; c < 3; c++)
		if (strcmp (property, colors[c]) == 0)
		{
			gdouble tint[3];
			gdouble value = ageing_within (ageing_or (self->ask (self->substance, property, ROOM, wetness, rate), 0.55), 0.0, 1.0);
			gdouble coal, ash;

			/* ash is what is left where all is burnt */
			if (self->n == 0)
				return self->ash_share > 0.0 ? 0.72 - 0.02 * c : value;
			lrg_heating_get_tint (self, 0, tint);
			value *= tint[c];
			/* white oxide, from a twentieth of a kilogram on the square metre on */
			if (self->books.oxide > 0.0)
				value += (0.93 - value) * (1.0 - exp (-self->books.oxide / (0.05 * (self->shape == LRG_HEAT_PLATE ? 1.0 : MAX (self->thickness, 1e-6)))));
			coal = charred (self, &self->cells[0]);
			/* fresh char hides the ash that is in it; that shows as the coal glows away */
			{
				const gdouble fresh = self->ash_share / MAX (self->ash_share + self->coal_share, 1e-30);

				ash = self->cells[0].ash / MAX (self->cells[0].coal + self->cells[0].ash, 1e-30);
				ash = ageing_within ((ash - fresh) / MAX (1.0 - fresh, 1e-6), 0.0, 1.0) * ageing_ramp (coal, 0.5, 1.0);
			}
			/* it browns before it is black */
			value *= 1.0 - (0.25 + 0.15 * c) * ageing_ramp (coal, 0.0, 0.15);
			value += (0.045 - value) * ageing_ramp (coal, 0.05, 0.5);
			return value + (0.70 - 0.02 * c - value) * ageing_ramp (ash, 0.15, 0.8);
		}
	for (j = 0; j < self->n; j++)
	{
		const gdouble v = sound (self, j);
		const gdouble value = v > 0.0 ? hot (self, property, self->cells[j].temperature) : 0.0;

		sum += v * value;
		whole += v;
	}
	return whole > 0.0 ? sum / whole : self->ask (self->substance, property, self->skin[0], wetness, rate);
}

gdouble
lrg_heating_take_melt (LrgHeating *self,
                       gdouble    *out_slag,
                       gdouble    *out_temperature)
{
	gdouble mass;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	mass = self->ready[0];
	if (out_slag != NULL)
		*out_slag = self->ready[1];
	if (out_temperature != NULL)
		*out_temperature = self->ready_temperature > 0.0 ? self->ready_temperature : self->skin[0];
	self->ready[0] = self->ready[1] = self->ready_temperature = 0.0;
	return mass;
}

LrgHeatBooks *
_lrg_heating_get_given (LrgHeating *self)
{
	return &self->given;
}

gdouble *
_lrg_heating_get_ready (LrgHeating *self,
                        gdouble    *out_temperature)
{
	*out_temperature = self->ready_temperature > 0.0 ? self->ready_temperature : self->skin[0];
	return self->ready;
}

gdouble
_lrg_heating_get_lost (LrgHeating *self)
{
	return MAX (self->thickness - lrg_heating_get_sound_thickness (self), 0.0);
}

gdouble
_lrg_heating_ask_cold (LrgHeating  *self,
                       const gchar *property)
{
	return ask_at (self, property, ROOM);
}

void
lrg_heating_get_books (LrgHeating   *self,
                       LrgHeatBooks *out)
{
	guint j;

	g_return_if_fail (LRG_IS_HEATING (self));
	g_return_if_fail (out != NULL);
	*out = self->books;
	if (self->n > 0 && (self->film[0] > 0.0 || self->film[1] > 0.0))
	{
		Places p;

		measure (self, &p);
		out->water += self->film[0] * p.area[0] + self->film[1] * p.area[self->n];
		out->heat_stored += self->film_heat[0] * p.area[0] + self->film_heat[1] * p.area[self->n];
	}
	for (j = 0; j < self->n; j++)
	{
		out->solid += self->cells[j].dry;
		out->char_left += self->cells[j].coal;
		out->ash += self->cells[j].ash;
		out->water += self->cells[j].water;
		out->heat_stored += self->cells[j].heat;
	}
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

#define SAVED_TYPE "(sduuadad)"

static guint
collect (LrgHeating *self,
         gdouble   **slots)
{
	gdouble *book = (gdouble *) &self->books;
	gdouble *given = (gdouble *) &self->given;
	guint    n = 0;
	guint    i;

	for (i = 0; i < sizeof self->books / sizeof (gdouble); i++)
	{
		slots[n++] = &book[i];
		slots[n++] = &given[i];
	}
	for (i = 0; i < 2; i++)
	{
		slots[n++] = &self->skin[i];
		slots[n++] = &self->pending[i];
		slots[n++] = &self->gas[i];
		slots[n++] = &self->watts[i];
		slots[n++] = &self->oxide[i];
		slots[n++] = &self->gone[i];
		slots[n++] = &self->film[i];
		slots[n++] = &self->film_heat[i];
		slots[n++] = &self->ready[i];
	}
	slots[n++] = &self->ready_temperature;
	return n;
}

gchar *
lrg_heating_save (LrgHeating *self)
{
	g_autoptr(GVariant) saved = NULL;
	gdouble            *slots[80];
	gdouble             values[80];
	guint               n;
	guint               i;

	g_return_val_if_fail (LRG_IS_HEATING (self), NULL);
	n = collect (self, slots);
	for (i = 0; i < n; i++)
		values[i] = *slots[i];
	saved = g_variant_new ("(sduu@ad@ad)", "heating-2", self->thickness, self->n_begun,
	                       (self->flaming[0] ? 1u : 0u) | (self->flaming[1] ? 2u : 0u) | (self->cracked ? 4u : 0u),
	                       g_variant_new_fixed_array (G_VARIANT_TYPE_DOUBLE, values, n, sizeof (gdouble)),
	                       g_variant_new_fixed_array (G_VARIANT_TYPE_DOUBLE, self->cells, self->n * 6, sizeof (gdouble)));
	g_variant_ref_sink (saved);
	return g_variant_print (saved, TRUE);
}

gboolean
lrg_heating_load (LrgHeating  *self,
                  const gchar *text)
{
	g_autoptr(GVariant) saved = NULL;
	g_autoptr(GVariant) values = NULL;
	g_autoptr(GVariant) cells = NULL;
	const gchar        *kind;
	const gdouble      *v;
	const Cell         *c;
	gdouble            *slots[80];
	gdouble             thickness, least;
	gsize               n_values, n_cells;
	guint               begun, flags;
	guint               n;
	guint               i;

	g_return_val_if_fail (LRG_IS_HEATING (self), FALSE);
	if (text == NULL)
		return FALSE;
	saved = g_variant_parse (G_VARIANT_TYPE (SAVED_TYPE), text, NULL, NULL, NULL);
	if (saved == NULL)
		return FALSE;
	g_variant_get (saved, "(&sduu@ad@ad)", &kind, &thickness, &begun, &flags, &values, &cells);
	v = g_variant_get_fixed_array (values, &n_values, sizeof (gdouble));
	c = g_variant_get_fixed_array (cells, &n_cells, sizeof (gdouble));
	n = collect (self, slots);
	if (strcmp (kind, "heating-2") != 0 || begun < 4 || begun > MAX_CELLS || !(thickness > 0.0 && thickness <= 1e3) || n_values != n ||
	    n_cells % 6 != 0 || n_cells / 6 > begun)
		return FALSE;
	/* a layer with nothing in it is as hot as one likes; join() lets none get near this */
	least = 1e-9 * layer_of (self->shape, thickness, begun);
	for (i = 0; i < n; i++)
		if (!isfinite (v[i]) || fabs (v[i]) > 1e20)
			return FALSE;
	n_cells /= 6;
	for (i = 0; i < n_cells; i++)
		if (!isfinite (c[i].heat) || fabs (c[i].heat) > 1e18 || !(c[i].dry >= 0.0 && c[i].coal >= 0.0 && c[i].ash >= 0.0 && c[i].water >= 0.0) ||
		    !(volume (self, &c[i]) > least) || !(c[i].dry + c[i].coal + c[i].ash + c[i].water < 1e12) || !(c[i].temperature > 0.0 && c[i].temperature < 1e5))
			return FALSE;
	for (i = 0; i < n; i++)
		*slots[i] = v[i];
	for (i = 0; i < 2; i++)
	{
		self->skin[i] = ageing_within (self->skin[i], 1.0, 1e5);
		self->gas[i] = ageing_within (self->gas[i], 0.0, 1e3);
		self->oxide[i] = ageing_within (self->oxide[i], 0.0, 1.0);
		self->film[i] = ageing_within (self->film[i], 0.0, 1e6);
		self->film_heat[i] = ageing_within (self->film_heat[i], -self->film[i] * WATER_WARMTH * 20.0, self->film[i] * WATER_WARMTH * (BOILS - ROOM));
		self->pending[i] = CLAMP (self->pending[i], -1e15, 1e15);
		self->watts[i] = ageing_within (self->watts[i], 0.0, 1e12);
		self->ready[i] = ageing_within (self->ready[i], 0.0, 1e12);
	}
	self->ready_temperature = ageing_within (self->ready_temperature, 0.0, 1e5);
	self->thickness = thickness;
	if (begun != self->n_begun)
	{
		g_free (self->cells);
		self->cells = g_new0 (Cell, begun);
		self->n_begun = begun;
	}
	if (n_cells > 0)
		memcpy (self->cells, c, n_cells * sizeof *c);
	self->n = (guint) n_cells;
	self->flaming[0] = (flags & 1u) != 0;
	self->flaming[1] = (flags & 2u) != 0;
	self->cracked = (flags & 4u) != 0;
	/* the temperatures are those of the heat, whatever stood there */
	for (i = 0; i < self->n; i++)
		self->cells[i].temperature = state (self, &self->cells[i], self->cells[i].heat, self->cells[i].temperature, NULL, NULL, NULL);
	return TRUE;
}
