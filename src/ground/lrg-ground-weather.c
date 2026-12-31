/* lrg-ground-weather.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Weather on ground that gives.
 *
 * Ground that nothing touched is not worked out place by place: for each soil that can lie
 * on top there is one column that stands for all of it, and one more for where snow lies on
 * it by nature.  A tile takes its columns from these when it is made and goes its own way
 * from then on.  So a field of any size costs 34 columns in two seconds at most.
 *
 * Tiles take turns.  What falls and shines is summed up, and each tile keeps the sums of its
 * last turn; the difference is its due.  With a budget a turn goes on over several calls, row
 * by row, up to the sums that were there when it began.  Rain is made whole micrograms from the sums and not
 * from the steps, so nothing is lost to rounding however short a step is.
 *
 * Strength is not looked up in the water: a column keeps three bytes that say what weather
 * has made of it, and whoever holds the column, or a copy of it, knows.
 */

#include "../config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_CORE

#include "lrg-ground-weather.h"
#include "lrg-ground-core-private.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../lrg-log.h"

#define UG           (1e9)      /* micrograms in a kilogram */
#define FIRM         SOILS      /* the place of the firm floor among the soils */
#define TURN         (2.0)      /* s between two turns of a tile, at least */
#define TURNS        (4u)       /* tiles in one call */
#define LONG_TURN    (900.0)    /* s that are worked out in one go; longer ones in up to eight */
#define PARTS        (8u)

/* water in the ground */
#define ACTIVE       (0.2)      /* m of ground that rain and sun reach; a guess */
#define FREEZING     (273.15)
#define FUSION       (3.34e8)   /* J to melt a m3 of water that is frozen */
#define SENSIBLE     (5e6)      /* J/m3 that frozen ground is colder by; keeps dry ground finite.  A guess */
#define K_FROZEN     (2.2)      /* W/(m K); between those of sandy loam wet (1.5) and saturated frozen
                                 * soil (2.9), Johansen's law in Bonan's tables */
#define K_THAWED     (1.5)
#define K_ICE        (2.29)     /* CLM technical note */
#define DEEPEST      (2.0)      /* m that frost goes */
#define ABSORBS      (0.8)      /* of the sun by wet ground; a guess */
#define NET          (0.6)      /* of the sun that is left to dry it, after what is thrown back and
                                 * what the ground radiates; a guess */

/* snow */
#define PACKED       (350.0)    /* kg/m3 from which on what freezes in snow is ice; a guess */
#define SNOW_ALBEDO  (0.7)      /* a guess: 0.9 new, 0.4 old and dirty */
#define ICE_DENSITY  (917.0)
#define IRREDUCIBLE  (0.033)    /* of its pores that snow holds water in (Anderson 1976, by CLM) */
#define SLIPPERY     (0.5)      /* kg/m2 of ice that make a place slippery; a guess */
#define HARD_ICE     (3.0)      /* kg/m2 that make packed snow hard; a guess */

/* strength */
#define PLATE        (1e6)      /* Pa: a plate of ice h thick bears this times h^2 (Gold 1971: 0.34 to
                                 * 0.98 MPa are used on ice roads).  For frozen ground a guess */
#define FROZEN_HOLD  (1e6)      /* Pa that hold frozen ground together against a blade; a guess */
#define ICE_DRY      (0.15)     /* friction: glare ice 0.1 to 0.2, wet ice below 0.1 (VTI) */
#define ICE_WET      (0.08)
#define ICE_SHEAR    (0.005)    /* m; a guess */
#define SOAKED_GRIP  (0.85)     /* of the grip that is left under a centimetre of water; a guess */

/* standing water */
#define FILM         (0.001)    /* m that the roughness of ground holds back; a guess */
#define SHEDS        (240.0)    /* s in which more than that leaves ground that nothing touched, as
                                 * the field beside it has no more; what is near a rut is quicker
                                 * there.  A guess */
#define FLOW_TURN    (0.05)     /* s for a cell: water runs at 2 m/s where cells are 0.1 m.  A guess */
#define FLOW_PASSES  (4u)
#define FLOW_WORK    (4096u)    /* columns in one call */
#define ROW_WORK     (4u)       /* columns that a row of nothing but copies counts as */
#define LEVEL        (2e-4)     /* m that water may stand uneven by */

/* untouched ground that rises or falls with its snow */
#define SEEN_LIFT    (0.001)    /* m until who draws it is told */
#define TOLD_LIFT    (0.005)    /* m until who stands on it is */

/* mud */
#define FLOWS_BELOW  (0.2)      /* rad: soil with less friction than that creeps; a guess */
#define MUD_THICK    (3e5)      /* Pa s of creeping mud; a guess: a rut closes in minutes */
#define MUD_DEEP     (0.4)      /* m that creep together, at most; a guess */

/* What has come down and shone since weather began, for each m2 */
typedef struct
{
	gdouble time;           /* s */
	gdouble rain;           /* kg */
	gdouble snow;           /* kg */
	gdouble dry;            /* kg that could dry */
	gdouble melt;           /* kg of snow that could melt */
	gdouble warm;           /* K s of the ground above freezing */
	gdouble cold;           /* K s below */
	gdouble air;            /* J/K that the air could take */
} Sums;

#define N_SUMS 8u

/* The same for one column in one turn */
typedef struct
{
	gdouble time;
	gint64  rain;           /* ug */
	gint64  snow;           /* mg */
	gint64  dry;            /* ug */
	gint64  melt;           /* mg */
	gdouble warm;
	gdouble cold;
	gdouble resist;         /* m2 K/W to the air */
} Due;

/* What a turn did */
typedef struct
{
	gint64 rained;          /* ug, as all but the last three */
	gint64 melted;
	gint64 frozen;
	gint64 dried;
	gint64 drained;
	gint64 ran;
	gint64 snow_in;         /* mg */
	gint64 snow_out;
	gint64 unused;          /* mg that could have melted */
} Tally;

typedef struct
{
	gint64 natural;
	gint64 rained;
	gint64 melted;
	gint64 frozen;
	gint64 dried;
	gint64 drained;
	gint64 ran;
	gint64 taken;
	gint64 present;
} WaterBooks;

#define N_WATER 9u

/* The column that stands for all untouched ground of a kind: a metre of the soil, with half
 * a metre of snow on it for where the cover has some */
typedef struct
{
	Column   c;
	Damp     d;
	gint64   lost;          /* mg that snow of the cover has lost, also what it did not have */
	gboolean old;           /* whether snow of the cover is left */
	gboolean used;
	gdouble  seen;          /* m, its top as who draws was told of it */
	gdouble  told;          /* and as who stands on it was; neither is saved */
} Place;

struct _Weather
{
	Sums       now;
	Sums       field_done;
	Place      field[SOILS + 1u][2];
	WaterBooks water;
	gint64     natural[SOILS];      /* as it was loaded */
	gint       turn[2];             /* z and x of the tile that had the last turn */
	gint       flow[2];             /* and the one that water ran in */
	gdouble    flow_time;
	guint      revision;            /* of the field */
	guint      lift;                /* and of how high it lies */
	guint      rises;               /* the same for who draws it */
	guint64    work;
	GArray    *flows;               /* of Run */
	GArray    *creeps;              /* of Creep */
	GPtrArray *list;
	LrgGroundSoil *blends[SOILS];   /* each soil as it is at each softness, once it was asked for */
};

struct _Sky
{
	Sums    done;
	Sums    until;                  /* where the turn that goes on ends */
	guint   row;                    /* that it goes on with; from TILE on: mud creeps; 0: none goes on */
	guint   revision;
	guint32 runs[TILE];             /* water may run there */
	guint32 creeps[TILE];           /* mud may */
	guint32 look[TILE * TILE];      /* as it was seen last */
	gfloat  tops[TILE * TILE];
	Damp    damps[TILE * TILE];
};

struct _Wettings
{
	LrgGroundWetting wet[SOILS];
	gboolean         there[SOILS];
	guint            snow;
};

typedef struct
{
	Tile  *from;
	Tile  *to;                      /* NULL: over the edge */
	guint  from_index;
	guint  to_index;
	gint64 mass;
} Run;

typedef struct
{
	gint    x;
	gint    z;
	gint    to_x;
	gint    to_z;
	gint64  mass;
} Creep;

/* ==== weather ==== */

void
lrg_ground_weather_init (LrgGroundWeather *weather)
{
	g_return_if_fail (weather != NULL);
	weather->temperature = FREEZING + 10.0;
	weather->humidity = 0.75;
	weather->rain = 0.0;
	weather->snowfall = 0.0;
	weather->sun = 0.0;
	weather->wind = 2.0;
}

void
lrg_ground_weather_init_from_surroundings (LrgGroundWeather      *weather,
                                           const LrgSurroundings *surroundings,
                                           gdouble                wind)
{
	gdouble snows;

	g_return_if_fail (weather != NULL && surroundings != NULL);
	snows = CLAMP ((FREEZING + 2.0 - surroundings->temperature) / 2.0, 0.0, 1.0);
	weather->temperature = surroundings->temperature;
	weather->humidity = surroundings->humidity;
	weather->rain = surroundings->rain * (1.0 - snows);
	weather->snowfall = surroundings->rain * snows;
	weather->sun = surroundings->sun;
	weather->wind = wind;
}

typedef struct
{
	const gchar *name;
	gdouble      value;
	gdouble      low;
	gdouble      high;
} Bound;

static gboolean
check_bounds (const Bound  *bounds,
              guint         n,
              const gchar  *what,
              GError      **error)
{
	guint i;

	for (i = 0; i < n; i++)
		if (!(bounds[i].value >= bounds[i].low && bounds[i].value <= bounds[i].high))
		{
			g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE, "%s of %s is %g, not within %g and %g",
			             bounds[i].name, what, bounds[i].value, bounds[i].low, bounds[i].high);
			return FALSE;
		}
	return TRUE;
}

gboolean
lrg_ground_weather_check (const LrgGroundWeather  *weather,
                          GError                 **error)
{
	g_return_val_if_fail (weather != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	{
		const Bound bounds[] = {
			{ "temperature", weather->temperature, 150.0, 350.0 },
			{ "humidity", weather->humidity, 0.0, 1.0 },
			{ "rain", weather->rain, 0.0, 0.01 },
			{ "snowfall", weather->snowfall, 0.0, 0.01 },
			{ "sun", weather->sun, 0.0, 2000.0 },
			{ "wind", weather->wind, 0.0, 100.0 },
		};

		return check_bounds (bounds, G_N_ELEMENTS (bounds), "weather", error);
	}
}

/* ==== wettings ==== */

void
lrg_ground_wetting_init (LrgGroundWetting  *wetting,
                         LrgGroundSoilKind  kind)
{
	/* Pores, soaks and sucks: porosity, hydraulic conductivity and suction at the wetting
	 * front of sand, sandy loam and clay by Rawls, Brakensiek and Miller 1983 (11.78, 1.09
	 * and 0.03 cm/h; 4.95, 11.01 and 31.63 cm).  Keeps: field capacity,
	 * the middle of table 19 of FAO paper 56; least: half of its wilting point, as there.
	 * Natural of mud: 32 % of water by mass, as its soil was measured with.  All of gravel,
	 * the other naturals, drains (what lies below a track lets through, not the soil itself)
	 * and heaves are guesses. */
	static const gdouble known[][8] = {
		/* natural least keeps pores soaks drains heaves sucks */
		{ 0.05, 0.02, 0.12, 0.437, 3.27e-5, 3e-5, 0.0, 0.0495 },
		{ 0.04, 0.01, 0.06, 0.35, 1e-3, 1e-3, 0.0, 0.0 },
		{ 0.20, 0.055, 0.23, 0.453, 3.03e-6, 1e-7, 0.6, 0.1101 },
		{ 0.33, 0.11, 0.36, 0.475, 8.3e-8, 1e-8, 0.5, 0.3163 },
		{ 0.43, 0.11, 0.36, 0.475, 8.3e-8, 1e-8, 0.5, 0.3163 },
	};
	const gdouble *is;

	g_return_if_fail (wetting != NULL);
	if (kind < LRG_GROUND_SOIL_SAND || kind > LRG_GROUND_SOIL_MUD)
		kind = LRG_GROUND_SOIL_SAND;
	is = known[kind];
	wetting->natural = is[0];
	wetting->least = is[1];
	wetting->keeps = is[2];
	wetting->pores = is[3];
	wetting->soaks = is[4];
	wetting->drains = is[5];
	wetting->heaves = is[6];
	wetting->sucks = is[7];
	lrg_ground_soil_init (&wetting->dry, kind);
	lrg_ground_soil_init (&wetting->wet, kind);
	switch (kind)
	{
	case LRG_GROUND_SOIL_SAND:
		/* it drains: a guess that it gives a little more when it is full */
		wetting->wet.k_c *= 0.8;
		wetting->wet.k_phi *= 0.8;
		break;
	case LRG_GROUND_SOIL_GRAVEL:
		wetting->wet.k_c *= 0.9;
		wetting->wet.k_phi *= 0.9;
		break;
	default:
		/* loam and clay full of water are mud */
		lrg_ground_soil_init (&wetting->wet, LRG_GROUND_SOIL_MUD);
		if (kind == LRG_GROUND_SOIL_MUD)
			lrg_ground_soil_init (&wetting->dry, LRG_GROUND_SOIL_CLAY);
		/* baked by the sun: guesses */
		wetting->dry.k_c *= 2.0;
		wetting->dry.k_phi *= 2.0;
		wetting->dry.cohesion *= 2.0;
		break;
	}
}

gboolean
lrg_ground_wetting_check (const LrgGroundWetting  *wetting,
                          GError                 **error)
{
	g_return_val_if_fail (wetting != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	{
		const Bound bounds[] = {
			{ "least", wetting->least, 0.0, 0.98 },
			{ "natural", wetting->natural, wetting->least, 0.99 },
			{ "keeps", wetting->keeps, wetting->least + 1e-3, 0.99 },
			{ "pores", wetting->pores, MAX (wetting->natural, wetting->keeps) + 1e-3, 1.0 },
			{ "soaks", wetting->soaks, 0.0, 1.0 },
			{ "drains", wetting->drains, 0.0, 1.0 },
			{ "sucks", wetting->sucks, 0.0, 100.0 },
			{ "heaves", wetting->heaves, 0.0, 1.0 },
		};

		if (!check_bounds (bounds, G_N_ELEMENTS (bounds), "a wetting", error))
			return FALSE;
	}
	return lrg_ground_soil_check (&wetting->dry, error) && lrg_ground_soil_check (&wetting->wet, error);
}

static Wettings *
need_wettings (LrgGround *self)
{
	if (self->wettings == NULL)
	{
		self->wettings = g_new0 (Wettings, 1);
		self->wettings->snow = G_MAXUINT;
	}
	return self->wettings;
}

static gboolean
check_early (LrgGround  *self,
             guint       soil,
             GError    **error)
{
	if (self->weather != NULL)
	{
		g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE, "There is weather already: this has to be said before");
		return FALSE;
	}
	if (soil >= self->n_soils)
	{
		g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE, "There is no soil %u, only %u of them", soil, self->n_soils);
		return FALSE;
	}
	return TRUE;
}

gboolean
lrg_ground_set_wetting (LrgGround               *self,
                        guint                    soil,
                        const LrgGroundWetting  *wetting,
                        GError                 **error)
{
	Wettings *wettings;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	if (!check_early (self, soil, error) || (wetting != NULL && !lrg_ground_wetting_check (wetting, error)))
		return FALSE;
	wettings = need_wettings (self);
	wettings->there[soil] = wetting != NULL;
	if (wetting != NULL)
		wettings->wet[soil] = *wetting;
	return TRUE;
}

gboolean
lrg_ground_set_snow (LrgGround  *self,
                     guint       soil,
                     GError    **error)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	if (!check_early (self, soil == G_MAXUINT && self->n_soils > 0 ? 0 : soil, error))
		return FALSE;
	need_wettings (self)->snow = soil;
	return TRUE;
}

void
_lrg_ground_weather_share_wettings (LrgGround *to,
                                    LrgGround *from)
{
	if (from->wettings != NULL)
		*need_wettings (to) = *from->wettings;
}

static const LrgGroundWetting *
find_wetting (const LrgGround *self,
              guint            soil)
{
	return soil < SOILS && self->wettings->there[soil] ? &self->wettings->wet[soil] : NULL;
}

gboolean
_lrg_ground_weather_is_snow (LrgGround *self,
                             guint      soil)
{
	return self->wettings != NULL && soil == self->wettings->snow;
}

/* ==== a column under weather ==== */

/* How many of its layers are not snow on top */
static guint
find_ground (const LrgGround *self,
             const Column    *c)
{
	guint n = c->n;

	while (n > 0 && c->soils[n - 1u] == self->wettings->snow)
		n--;
	return n;
}

/* m of ground that water is counted in */
static gdouble
get_bucket (const Column *c,
            guint         ground)
{
	gdouble deep = 0.0;
	guint   i;

	for (i = 0; i < ground; i++)
		deep += c->layers[i].thickness;
	return MIN (deep, ACTIVE);
}

static gdouble
get_density (const LrgGround *self,
             const Layer     *layer)
{
	return (gdouble) layer->mass / (MG * self->area * layer->thickness);
}

/* A column that wheels and blades went over is often full of layers.  The thinnest one that
 * has another of its soil goes to that: no gram changes its soil, and it stays as high. */
static void
make_room (Column *c)
{
	guint thin = LAYERS;
	guint to = LAYERS;
	guint i;
	guint k;

	for (i = 0; i < c->n; i++)
		for (k = 0; k < c->n; k++)
			if (k != i && c->soils[k] == c->soils[i] && (thin == LAYERS || c->layers[i].thickness < c->layers[thin].thickness || (i == thin && ABS ((gint) k - (gint) i) < ABS ((gint) to - (gint) i))))
			{
				thin = i;
				to = k;
			}
	if (thin == LAYERS)
		return;
	_lrg_ground_core_thicken (&c->layers[to], c->layers[thin].mass, (gdouble) c->layers[thin].thickness, (gdouble) c->layers[thin].borne);
	for (i = thin; i + 1u < c->n; i++)
	{
		c->layers[i] = c->layers[i + 1u];
		c->soils[i] = c->soils[i + 1u];
	}
	/* columns are compared byte by byte */
	c->n--;
	memset (&c->layers[c->n], 0, sizeof c->layers[c->n]);
	c->soils[c->n] = 0;
}

/* Lays new snow on a column.  Returns FALSE when it has no room for a layer more. */
static gboolean
lay_snow (LrgGround *self,
          Column    *c,
          gint64     mass)
{
	const guint   snow = self->wettings->snow;
	const guint   on = c->n - find_ground (self, c);
	const gdouble thickness = (gdouble) mass / (MG * self->area * self->soils[snow].loose);
	Layer        *top;

	if (on > 0)
	{
		const LrgGroundSoil *is = &self->soils[snow];
		const gdouble        density = get_density (self, &c->layers[c->n - 1u]);

		/* two layers of it are enough, but for one that was driven on */
		if (density < 0.5 * (is->loose + is->density) || (on >= 2u && density < 0.75 * PACKED) || c->n == LAYERS)
		{
			_lrg_ground_core_thicken (&c->layers[c->n - 1u], mass, thickness, 0.0);
			return TRUE;
		}
	}
	if (c->n >= LAYERS)
		make_room (c);
	if (c->n >= LAYERS)
		return FALSE;
	top = &c->layers[c->n];
	c->soils[c->n++] = (guint8) snow;
	top->mass = mass;
	top->thickness = (gfloat) thickness;
	top->borne = 0.0f;
	return TRUE;
}

/* How far cold (or warmth) of @k gets below @has m through a cover of @resist, when it can
 * bring @budget (m2 K/W m): Stefan's law, with what lies between. */
static gdouble
creep_in (gdouble k,
          gdouble resist,
          gdouble has,
          gdouble budget)
{
	const gdouble f = budget + has * (0.5 * has / k + resist);

	return k * (sqrt (resist * resist + 2.0 * f / k) - resist);
}

/* What it takes from @has to @to m */
static gdouble
get_cost (gdouble k,
          gdouble resist,
          gdouble has,
          gdouble to)
{
	return (to - has) * (0.5 * (to + has) / k + resist);
}

/* Snow comes to lie closer by itself and by what lies on it: eq. 8.42 to 8.47 of the CLM5
 * technical note, after Anderson 1976 and Vionnet et al. 2012. */
static void
settle_snow (LrgGround *self,
             Column    *c,
             Damp      *d,
             guint      ground,
             const Due *due)
{
	const gdouble most = self->soils[self->wettings->snow].tightest;
	const gdouble chill = due->time > 0.0 ? due->cold / due->time : 0.0;
	gdouble       wet = 0.0;
	gdouble       deep = 0.0;
	gdouble       load = 0.0;
	guint         i;

	for (i = ground; i < c->n; i++)
		deep += c->layers[i].thickness;
	if (deep > 0.0)
		wet = (gdouble) d->melt / (UG * self->area * deep);
	for (i = c->n; i-- > ground;)
	{
		Layer        *layer = &c->layers[i];
		const gdouble mass = (gdouble) layer->mass / (MG * self->area);
		const gdouble density = mass / layer->thickness;
		gdouble       rate;
		gdouble       thick;

		load += 0.5 * mass;
		if (density < most)
		{
			const gdouble stiff = 7.62237e6 * 4.0 / (1.0 + 60.0 * wet / 1000.0) * density / 450.0 * lrg_det_exp (0.1 * chill + 0.023 * density);

			rate = 2.777e-6 * lrg_det_exp (-0.04 * chill - 0.046 * MAX (density - 175.0, 0.0)) * (wet > 10.0 ? 2.0 : 1.0);
			rate += load * self->gravity / stiff;
			thick = layer->thickness * lrg_det_exp (-MIN (rate * due->time, 1.0));
			layer->thickness = (gfloat) MAX (thick, mass / most);
		}
		load += 0.5 * mass;
	}
}

/* Tells the column what the water in it means. */
static void
judge (const LrgGround *self,
       Column          *c,
       const Damp      *d,
       guint            ground)
{
	const LrgGroundWetting *is = ground > 0 ? find_wetting (self, c->soils[ground - 1u]) : NULL;
	const gdouble           bucket = get_bucket (c, ground);
	const gboolean          frozen = d->frost > d->thaw;

	c->soft = 0;
	c->crust = 0;
	c->skin = (gdouble) d->ice / (UG * self->area) >= SLIPPERY ? 128u : 0u;
	if (is == NULL || !(bucket > 0.0))
		return;
	{
		const gdouble full = (gdouble) d->water / (1000.0 * UG * self->area * bucket);
		gdouble       soft = full >= is->natural ? (full - is->natural) / (is->pores - is->natural)
		                                         : (full - is->natural) / MAX (is->natural - is->least, 1e-6);

		soft = CLAMP (soft, -1.0, 1.0);
		if (frozen)
		{
			/* what froze has drawn water up, and it cannot run out below */
			if (d->thaw > 0.0f)
				soft = is->heaves + (1.0 - is->heaves) * MAX (soft, 0.0);
			c->crust = (guint8) MIN ((d->frost - d->thaw) * sqrt (CLAMP (full / is->pores, 0.0, 1.0)) / 0.005, 255.0);
			c->skin |= (guint8) MIN (d->thaw / 0.01 + 0.5, 127.0);
		}
		c->soft = (gint8) (soft >= 0.0 ? 127.0 * soft + 0.5 : 127.0 * soft - 0.5);
	}
}

/* One turn of a column */
static void
age (LrgGround *self,
     Column    *c,
     Damp      *d,
     const Due *due,
     Tally     *t)
{
	const guint             snow = self->wettings->snow;
	const gdouble           metre = 1000.0 * UG * self->area;    /* ug in a metre of water */
	guint                   ground = find_ground (self, c);
	const LrgGroundWetting *is = ground > 0 ? find_wetting (self, c->soils[ground - 1u]) : NULL;
	const gdouble           bucket = get_bucket (c, ground);
	const gint64            full = is != NULL ? (gint64) (is->pores * bucket * metre) : 0;
	gdouble                 cold = due->cold / FUSION;
	gdouble                 warm = due->warm;
	gdouble                 resist = due->resist;
	gint64                  melt = due->melt;
	guint                   i;

	/* ---- what falls ---- */
	if (due->snow > 0)
	{
		if (snow != G_MAXUINT && lay_snow (self, c, due->snow))
			t->snow_in += due->snow;
		else
		{
			d->stands += due->snow * 1000;
			t->rained += due->snow * 1000;
		}
	}
	t->rained += due->rain;
	if (c->n > ground)
		d->melt += due->rain;
	else
		d->stands += due->rain;

	/* ---- snow ---- */
	while (melt > 0 && c->n > ground)
	{
		const gint64 mass = MIN (melt, c->layers[c->n - 1u].mass);

		_lrg_ground_core_take (c, c->n - 1u, mass);
		d->melt += mass * 1000;
		t->melted += mass * 1000;
		t->snow_out += mass;
		melt -= mass;
	}
	if (c->n > ground)
	{
		gdouble holds = 0.0;
		gdouble densest = 0.0;

		settle_snow (self, c, d, ground, due);
		for (i = ground; i < c->n; i++)
		{
			const gdouble thick = c->layers[i].thickness;
			const gdouble density = get_density (self, &c->layers[i]);
			/* Sturm et al. 1997, equation 4: a line for light snow, a curve above */
			const gdouble k = density < 156.0 ? 0.023 + 0.234e-3 * density : 0.138 - 1.01e-3 * density + 3.233e-6 * density * density;

			holds += IRREDUCIBLE * MAX (1.0 - density / ICE_DENSITY, 0.0) * thick * metre;
			resist += thick / k;
			densest = MAX (densest, density);
		}
		if (d->melt > 0 && cold > 0.0)
		{
			/* through half of the snow, on average */
			const gdouble through = 0.5 * (due->resist + resist);
			const gdouble has = (gdouble) d->melt / metre;
			gint64        freezes = has * through <= cold ? d->melt : (gint64) (cold / through * metre);

			cold = MAX (cold - has * through, 0.0);
			if (densest >= PACKED)
				d->ice += freezes;
			else
			{
				/* it becomes snow, by whole milligrams */
				Layer *top = &c->layers[c->n - 1u];

				freezes -= freezes % 1000;
				if (get_density (self, top) < PACKED)
				{
					top->mass += freezes / 1000;
					t->frozen += freezes;
					t->snow_in += freezes / 1000;
				}
				else
					freezes = 0;
			}
			d->melt -= freezes;
		}
		if ((gdouble) d->ice / (UG * self->area) >= HARD_ICE)
			for (i = ground; i < c->n; i++)
				if (get_density (self, &c->layers[i]) >= PACKED)
					c->layers[i].borne = MAX (c->layers[i].borne, 2e6f);
		if ((gdouble) d->melt > holds)
		{
			const gint64 leaves = d->melt - (gint64) holds;

			d->melt -= leaves;
			d->stands += leaves;
		}
		/* as long as it lies there the ground is no warmer than it */
		warm = 0.0;
	}
	else
	{
		d->stands += d->melt;
		d->melt = 0;
		if (d->ice > 0)
		{
			const gint64 mass = MIN (melt * 1000, d->ice);

			d->ice -= mass;
			d->stands += mass;
			if (melt > 0)
				warm *= 1.0 - (gdouble) mass / 1000.0 / (gdouble) melt;
			if (d->ice > 0)
				warm = 0.0;
			melt -= mass / 1000;
		}
		t->unused += melt;
	}

	/* ---- standing water freezes from above ---- */
	if (cold > 0.0 && d->stands > 0)
	{
		const gdouble has = (gdouble) d->ice / metre;
		const gdouble all = has + (gdouble) d->stands / metre;
		const gdouble to = creep_in (K_ICE, resist, has, cold);

		if (to >= all)
		{
			cold = MAX (cold - get_cost (K_ICE, resist, has, all), 0.0);
			d->ice += d->stands;
			d->stands = 0;
		}
		else
		{
			const gint64 mass = CLAMP ((gint64) ((to - has) * metre), 0, d->stands);

			d->ice += mass;
			d->stands -= mass;
			cold = 0.0;
		}
	}
	resist += (gdouble) d->ice / metre / K_ICE;

	/* ---- frost in the ground ---- */
	if (is != NULL && bucket > 0.0 && (cold > 0.0 || (warm > 0.0 && d->frost > 0.0f)))
	{
		const gdouble latent = (gdouble) d->water / metre / bucket * FUSION + SENSIBLE;

		if (cold > 0.0)
		{
			gdouble budget = cold * FUSION / latent;

			/* what had thawed freezes again before frost goes on */
			if (d->thaw > 0.0f)
			{
				const gdouble back = creep_in (K_FROZEN, resist, 0.0, budget);

				if (back < d->thaw)
				{
					d->thaw = (gfloat) (d->thaw - back);
					budget = 0.0;
				}
				else
				{
					budget = MAX (budget - get_cost (K_FROZEN, resist, 0.0, d->thaw), 0.0);
					d->thaw = 0.0f;
				}
			}
			if (budget > 0.0)
				d->frost = (gfloat) MIN (creep_in (K_FROZEN, resist, d->frost, budget), DEEPEST);
		}
		else
		{
			d->thaw = (gfloat) creep_in (K_THAWED, resist, d->thaw, warm / latent);
			if (d->thaw >= d->frost)
				d->frost = d->thaw = 0.0f;
		}
	}

	/* ---- into the ground, and out of it ---- */
	{
		const gboolean frozen = d->frost > d->thaw;
		const gboolean shut = frozen && d->frost > 0.02f && d->thaw < 0.02f;

		if (d->water > full && !frozen)
		{
			/* there is less ground than there was */
			d->stands += d->water - full;
			d->water = full;
		}
		if (is != NULL && !shut && d->stands > 0 && d->water < full)
		{
			/* Green and Ampt: what has come in already is in the way of the suction that
			 * draws in more.  Taken as a root, which is right at both ends. */
			const gdouble came = MAX ((gdouble) d->water / metre - is->natural * bucket, 0.0);
			const gdouble through = is->soaks * due->time;
			const gdouble in = through + sqrt (came * came + 2.0 * through * is->sucks * (is->pores - is->natural)) - came;
			const gint64  mass = MIN (MIN (d->stands, full - d->water), (gint64) (MIN (in, 1e3) * metre));

			d->stands -= mass;
			d->water += mass;
		}
		if (is != NULL && !frozen && bucket > 0.0)
		{
			const gint64 over = d->water - (gint64) (is->keeps * bucket * metre);

			if (over > 0)
			{
				const gint64 mass = (gint64) ((gdouble) over * -lrg_det_expm1 (-MIN (is->drains * due->time / (bucket * (is->pores - is->keeps)), 700.0)));

				d->water -= mass;
				t->drained += mass;
			}
		}
		if (c->n == ground && due->dry > 0)
		{
			gint64 mass = MIN (due->dry, d->stands);

			d->stands -= mass;
			t->dried += mass;
			mass = due->dry - mass;
			if (mass > 0 && is != NULL && !shut && bucket > 0.0)
			{
				/* the drier it is the less it gives (FAO paper 56, eq. 74, with one stage) */
				const gint64  least = (gint64) (is->least * bucket * metre);
				const gdouble part = (gdouble) (d->water - least) / ((is->keeps - is->least) * bucket * metre);

				if (part > 0.0)
				{
					mass = MIN ((gint64) ((gdouble) mass * MIN (part, 1.0)), d->water - least);
					d->water -= mass;
					t->dried += mass;
				}
			}
		}
	}
	judge (self, c, d, ground);
}

/* ==== how strong it is ==== */

static void
work_out_blend (const LrgGround *self,
       guint            soil,
       gint             soft,
       LrgGroundSoil   *out)
{
	const LrgGroundWetting *is = find_wetting (self, soil);
	const LrgGroundSoil    *from = &self->soils[soil];
	const LrgGroundSoil    *to;
	gdouble                 s;

	*out = *from;
	if (is == NULL || soft == 0)
		return;
	to = soft > 0 ? &is->wet : &is->dry;
	s = MIN (ABS (soft) / 127.0, 1.0);
	/* Stiffness goes as strength does with the water in clay: by the same factor for each
	 * part of water (Wroth and Wood 1978; Vardanega and Haigh 2014).  That the others go in
	 * a straight line is a guess. */
	out->k_phi = from->k_phi * lrg_det_exp (s * lrg_det_log (to->k_phi / from->k_phi));
	out->k_c = from->k_c > 0.0 && to->k_c > 0.0 ? from->k_c * lrg_det_exp (s * lrg_det_log (to->k_c / from->k_c))
	                                             : from->k_c + s * (to->k_c - from->k_c);
	out->n = from->n + s * (to->n - from->n);
	out->angle = from->angle + s * (to->angle - from->angle);
	out->cohesion = from->cohesion + s * (to->cohesion - from->cohesion);
	out->shear = from->shear + s * (to->shear - from->shear);
}

/* The same from a table: wheels ask for it many times in a step. */
static const LrgGroundSoil *
blend (const LrgGround *self,
       guint            soil,
       gint             soft)
{
	LrgGroundSoil **table = &self->weather->blends[soil];
	gint            i;

	if (soft == 0 || find_wetting (self, soil) == NULL)
		return &self->soils[soil];
	if (*table == NULL)
	{
		*table = g_new (LrgGroundSoil, 256);
		for (i = -128; i < 128; i++)
			work_out_blend (self, soil, i, &(*table)[i + 128]);
	}
	return &(*table)[soft + 128];
}

/* m of ground above a layer, without snow */
static gdouble
get_under (const LrgGround *self,
           const Column    *c,
           guint            which)
{
	gdouble under = 0.0;
	guint   i;

	for (i = which + 1u; i < c->n; i++)
		if (c->soils[i] != self->wettings->snow)
			under += c->layers[i].thickness;
	return under;
}

void
_lrg_ground_weather_get_strength (LrgGround     *self,
                                  const Column  *c,
                                  guint          which,
                                  LrgGroundSoil *out)
{
	const guint soil = c->soils[which];
	gdouble     under;

	*out = self->soils[soil];
	if (soil == self->wettings->snow)
		return;
	under = get_under (self, c, which);
	if (c->crust > 0 && under >= (c->skin & 127u) * 0.01 - 1e-6)
	{
		out->cohesion += FROZEN_HOLD;
		out->k_c *= 100.0;
		out->k_phi *= 100.0;
	}
	else if (under < ACTIVE)
		*out = *blend (self, soil, c->soft);
}

/* The same without frost */
static gdouble
sinks (LrgGround           *self,
       const Column        *c,
       guint                which,
       const LrgGroundSoil *now,
       gdouble              part,
       gdouble              width,
       gdouble              pressure)
{
	const gdouble natural = lrg_ground_soil_get_sinkage (&self->soils[c->soils[which]], width, pressure);
	gdouble       is;

	if (now == NULL || !(part > 0.0))
		return natural;
	is = lrg_ground_soil_get_sinkage (now, width, pressure);
	if (c->soft < 0)
		return natural + (MIN (is, natural) - natural) * MIN (part / c->layers[which].thickness, 1.0);
	/* what it gives more it gives only as deep as it is wet: the form of thin layers */
	is = MAX (is - natural, 0.0);
	return natural + part * is / (part + is);
}

gdouble
_lrg_ground_weather_get_sinkage (LrgGround    *self,
                                 const Column *c,
                                 guint         which,
                                 gdouble       under,
                                 gdouble       width,
                                 gdouble       area,
                                 gdouble       pressure)
{
	const guint   soil = c->soils[which];
	const gdouble thick = c->layers[which].thickness;
	const gdouble part = CLAMP (ACTIVE - under, 0.0, thick);
	const LrgGroundSoil *now;
	gdouble       deep = 0.0;

	if (soil == self->wettings->snow || !(pressure > 0.0))
		return lrg_ground_soil_get_sinkage (&self->soils[soil], width, pressure);
	now = c->soft != 0 && part > 0.0 ? blend (self, soil, c->soft) : NULL;
	if (c->crust > 0)
	{
		const gdouble plate = c->crust * 0.005;
		const gdouble thawed = CLAMP ((c->skin & 127u) * 0.01 - under, 0.0, thick);

		/* what has thawed gives, down to the plate; the plate bears what it can */
		if (thawed > 0.0)
		{
			deep = sinks (self, c, which, now, part, width, pressure);
			deep = thawed * deep / (thawed + deep);
		}
		pressure -= PLATE * plate * plate / area;
		if (!(pressure > 0.0))
			return deep;
	}
	return deep + sinks (self, c, which, now, part, width, pressure);
}

/* The water at a place */
static const Damp *
see_damp (LrgGround     *self,
          gint           x,
          gint           z,
          Column        *spare,
          Damp          *spare_damp,
          const Column **out_column)
{
	Tile         *tile;
	const Column *c = _lrg_ground_core_find_column (self, x, z, &tile);

	if (tile != NULL)
	{
		*out_column = c;
		return &tile->sky->damps[c - tile->columns];
	}
	_lrg_ground_core_make_column (self, x, z, spare, spare_damp);
	*out_column = spare;
	return spare_damp;
}

static gint
find_nearest (const LrgGround *self,
              gdouble          where)
{
	where = where >= -1e6 ? MIN (where, 1e6) : -1e6;
	return (gint) floor (where / self->cell + 0.5);
}

/* m that water and ice stand above the top of a column; less than nothing: that far down in
 * its snow, which has room for them between its grains */
static gdouble
get_level (const LrgGround *self,
           const Column    *c,
           const Damp      *d)
{
	const gdouble all = (gdouble) (d->stands + d->ice) / (1000.0 * UG * self->area);
	gdouble       deep = 0.0;
	gdouble       room = 0.0;
	guint         i;

	for (i = find_ground (self, c); i < c->n; i++)
	{
		deep += c->layers[i].thickness;
		room += c->layers[i].thickness * MAX (1.0 - get_density (self, &c->layers[i]) / ICE_DENSITY, 0.05);
	}
	return all >= room ? all - room : -deep * (1.0 - all / room);
}

/* m of that which are water */
static gdouble
get_water (const LrgGround *self,
           const Column    *c,
           const Damp      *d)
{
	return d->stands > 0 ? CLAMP (get_level (self, c, d), 0.0, (gdouble) d->stands / (1000.0 * UG * self->area)) : 0.0;
}

gboolean
_lrg_ground_get_tread (LrgGround            *self,
                       gdouble               x,
                       gdouble               z,
                       const LrgGroundPrint *foot,
                       gdouble               pressure,
                       gdouble               sunk,
                       gdouble               lug,
                       guint                *out_soil,
                       LrgGroundSoil        *out)
{
	const gdouble depth = sunk + lug;
	Column        spare;
	Damp          spare_damp;
	const Column *c;
	const Damp   *d;
	gdouble       loose = 0.0;
	gdouble       under = 0.0;
	gdouble       snow = 0.0;
	guint         i;

	if (self->weather == NULL)
	{
		*out_soil = _lrg_ground_get_soil_under (self, x, z, foot, pressure, lug);
		return *out_soil < self->n_soils && lrg_ground_get_soil (self, *out_soil, out);
	}
	d = see_damp (self, find_nearest (self, x), find_nearest (self, z), &spare, &spare_damp, &c);
	if ((c->skin & 128u) != 0)
	{
		for (i = c->n; i-- > 0u && c->soils[i] == self->wettings->snow && get_density (self, &c->layers[i]) < PACKED;)
			loose += c->layers[i].thickness;
		if (depth >= loose)
		{
			/* ice, on whatever it lies */
			*out_soil = self->wettings->snow < self->n_soils ? self->wettings->snow : (c->n > 0 ? c->soils[c->n - 1u] : 0u);
			lrg_ground_soil_init (out, LRG_GROUND_SOIL_SNOW);
			if (*out_soil < self->n_soils)
				*out = self->soils[*out_soil];
			out->cohesion = 0.0;
			out->angle = lrg_det_atan (d->stands > 0 ? ICE_WET : ICE_DRY);
			out->shear = ICE_SHEAR;
			return *out_soil < self->n_soils;
		}
	}
	*out_soil = _lrg_ground_get_soil_under (self, x, z, foot, pressure, lug);
	for (i = c->n; i-- > 0u && *out_soil < self->n_soils;)
	{
		gdouble into;

		if (c->soils[i] != *out_soil)
		{
			*(c->soils[i] == self->wettings->snow ? &snow : &under) += c->layers[i].thickness;
			continue;
		}
		/* how far below the top of the ground it bites */
		into = MAX (depth - snow, under);
		_lrg_ground_weather_get_strength (self, c, i, out);
		if (c->crust > 0 && c->soils[i] != self->wettings->snow && into >= (c->skin & 127u) * 0.01 - 1e-6)
		{
			/* a tread does not bite into what is frozen */
			*out = self->soils[*out_soil];
			out->cohesion = 0.0;
			out->shear = 0.5 * out->shear;
		}
		{
			const gdouble water = get_water (self, c, d);

			if (water > 0.0)
			{
				const gdouble part = 1.0 - (1.0 - SOAKED_GRIP) * MIN (water / 0.01, 1.0);

				out->angle = lrg_det_atan (part * lrg_det_tan (out->angle));
				out->cohesion *= part;
			}
		}
		return TRUE;
	}
	*out_soil = G_MAXUINT;
	return FALSE;
}

gboolean
_lrg_ground_get_cut (LrgGround     *self,
                     gdouble        x,
                     gdouble        z,
                     gdouble        y,
                     guint          which,
                     LrgGroundSoil *out)
{
	Column        spare;
	const Column *c;
	gdouble       low;
	gdouble       top;
	guint         i;

	if (!lrg_ground_get_soil (self, which, out))
		return FALSE;
	if (self->weather == NULL)
		return TRUE;
	c = _lrg_ground_core_see_column (self, find_nearest (self, x), find_nearest (self, z), &spare);
	low = c->floor;
	top = _lrg_ground_core_get_top (c);
	for (i = 0; i < c->n; i++)
	{
		low += c->layers[i].thickness;
		if (y < low || i + 1u == c->n)
		{
			_lrg_ground_weather_get_strength (self, c, i, out);
			/* an edge that goes below what has thawed cuts what is frozen */
			if (c->crust > 0 && c->soils[i] != self->wettings->snow && top - y >= (c->skin & 127u) * 0.01 && out->cohesion < FROZEN_HOLD)
				out->cohesion += FROZEN_HOLD;
			return TRUE;
		}
	}
	return TRUE;
}

/* ==== ground that nothing touched ==== */

static void
use_place (LrgGround *self,
           guint      soil,
           guint      snowy)
{
	Place *place = &self->weather->field[soil][snowy];
	Column *c = &place->c;

	place->used = TRUE;
	if (soil != FIRM)
	{
		const LrgGroundWetting *is = find_wetting (self, soil);

		c->soils[0] = (guint8) soil;
		c->layers[0].thickness = 1.0f;
		c->layers[0].mass = (gint64) (self->area * self->soils[soil].density * MG);
		c->n = 1;
		if (is != NULL)
			place->d.water = (gint64) (is->natural * ACTIVE * 1000.0 * UG * self->area);
	}
	if (snowy != 0)
	{
		c->soils[c->n] = (guint8) self->wettings->snow;
		c->layers[c->n].thickness = 0.5f;
		c->layers[c->n].mass = (gint64) (0.5 * self->area * self->soils[self->wettings->snow].density * MG);
		c->n++;
		place->old = TRUE;
	}
	place->seen = place->told = _lrg_ground_core_get_top (c);
}

static void
use_places (LrgGround *self)
{
	guint soil;
	guint snowy;

	for (soil = 0; soil <= FIRM; soil++)
		for (snowy = 0; snowy < 2u; snowy++)
			if (!self->weather->field[soil][snowy].used && (soil < self->n_soils || soil == FIRM) &&
			    soil != self->wettings->snow && (snowy == 0 || self->wettings->snow != G_MAXUINT))
				use_place (self, soil, snowy);
}

void
_lrg_ground_weather_cover (LrgGround *self,
                           Column    *c,
                           Damp      *damp)
{
	const guint  ground = find_ground (self, c);
	const Place *place = &self->weather->field[ground > 0 ? c->soils[ground - 1u] : FIRM][ground < c->n ? 1 : 0];
	const guint  first = place->c.n > 0 && place->c.soils[0] != self->wettings->snow ? 1u : 0u;
	const guint  fresh = first + (place->old ? 1u : 0u);
	gdouble      bucket;
	guint        i;

	if (damp != NULL)
		memset (damp, 0, sizeof *damp);
	if (!place->used)
		return;
	if (ground < c->n)
	{
		const LrgGroundSoil *snow = &self->soils[self->wettings->snow];
		gint64               lost = place->lost;

		/* the snow of the cover: as much less and as much closer as that which stands for it */
		while (lost > 0 && c->n > ground)
		{
			const gint64 mass = MIN (lost, c->layers[c->n - 1u].mass);

			_lrg_ground_core_take (c, c->n - 1u, mass);
			lost -= mass;
		}
		if (place->old)
			for (i = ground; i < c->n; i++)
				c->layers[i].thickness = (gfloat) (c->layers[i].thickness * snow->density / get_density (self, &place->c.layers[first]));
	}
	for (i = fresh; i < place->c.n; i++)
	{
		const Layer *layer = &place->c.layers[i];

		if (c->n < LAYERS)
		{
			c->soils[c->n] = (guint8) self->wettings->snow;
			c->layers[c->n++] = *layer;
		}
		else if (c->soils[c->n - 1u] == self->wettings->snow)
			_lrg_ground_core_thicken (&c->layers[c->n - 1u], layer->mass, layer->thickness, layer->borne);
	}
	c->soft = place->c.soft;
	c->crust = place->c.crust;
	c->skin = place->c.skin;
	if (damp == NULL)
		return;
	*damp = place->d;
	/* thinner ground has less in it */
	bucket = get_bucket (c, ground);
	if (bucket < ACTIVE)
		damp->water = (gint64) ((gdouble) damp->water * (bucket / ACTIVE));
	if (c->n == ground)
	{
		damp->stands += damp->melt;
		damp->melt = 0;
	}
}

/* ==== sums and turns ==== */

static void
sum_up (Sums                   *sums,
        const LrgGroundWeather *weather,
        gdouble                 seconds)
{
	const gdouble t = weather->temperature - FREEZING;
	/* McAdams: air on a smooth plate, made for less than 5 m/s */
	const gdouble air = 5.7 + 3.8 * MIN (weather->wind, 30.0);
	/* the sun warms the ground as air would that is so much warmer */
	const gdouble ground = t + ABSORBS * weather->sun / air;
	/* Penman's law for open water as Shuttleworth wrote it in 1993, mm a day; the pressure
	 * of vapour and its slope from FAO paper 56 */
	const gdouble at = CLAMP (t, -60.0, 60.0);
	const gdouble vapour = 0.6108 * lrg_det_exp (17.27 * at / (at + 237.3));
	const gdouble slope = 4098.0 * vapour / lrg_det_square (at + 237.3);
	const gdouble gamma = 0.0665;
	const gdouble dries = (slope * NET * weather->sun * 0.0864 + gamma * 6.43 * (1.0 + 0.536 * weather->wind) * vapour * (1.0 - weather->humidity)) /
	                      (2.45 * (slope + gamma));

	sums->time += seconds;
	sums->rain += 1000.0 * weather->rain * seconds;
	sums->snow += 1000.0 * weather->snowfall * seconds;
	sums->dry += dries / 86400.0 * seconds;
	/* Pellicciotti et al. 2005: 0.05 mm/(h K) and 0.0094 mm m2/(h W).  That it starts
	 * at 1 degree is from memory and was not found in the paper. */
	if (t > 1.0)
		sums->melt += (0.05 * t + 0.0094 * (1.0 - SNOW_ALBEDO) * weather->sun) / 3600.0 * seconds;
	sums->warm += MAX (ground, 0.0) * seconds;
	sums->cold += MAX (-ground, 0.0) * seconds;
	sums->air += air * seconds;
}

static gint64
whole (gdouble was,
       gdouble now,
       gdouble unit)
{
	return MAX ((gint64) floor (now * unit) - (gint64) floor (was * unit), 0);
}

/* Cuts what lies between two sums into parts.  Returns how many. */
static guint
divide (const LrgGround *self,
        const Sums      *was,
        const Sums      *now,
        Due             *dues)
{
	const guint n = (guint) CLAMP (ceil ((now->time - was->time) / LONG_TURN), 1.0, (gdouble) PARTS);
	Sums        from = *was;
	guint       i;

	for (i = 0; i < n; i++)
	{
		const gdouble u = (gdouble) (i + 1u) / n;
		Sums          to = *now;
		Due          *due = &dues[i];

		if (i + 1u < n)
		{
			to.time = was->time + u * (now->time - was->time);
			to.rain = was->rain + u * (now->rain - was->rain);
			to.snow = was->snow + u * (now->snow - was->snow);
			to.dry = was->dry + u * (now->dry - was->dry);
			to.melt = was->melt + u * (now->melt - was->melt);
			to.warm = was->warm + u * (now->warm - was->warm);
			to.cold = was->cold + u * (now->cold - was->cold);
			to.air = was->air + u * (now->air - was->air);
		}
		due->time = to.time - from.time;
		due->rain = whole (from.rain, to.rain, self->area * UG);
		due->snow = whole (from.snow, to.snow, self->area * MG);
		due->dry = whole (from.dry, to.dry, self->area * UG);
		due->melt = whole (from.melt, to.melt, self->area * MG);
		due->warm = MAX (to.warm - from.warm, 0.0);
		due->cold = MAX (to.cold - from.cold, 0.0);
		due->resist = to.air > from.air ? due->time / (to.air - from.air) : 1.0 / 5.7;
		from = to;
	}
	return n;
}

static void
step_field (LrgGround *self)
{
	Weather *weather = self->weather;
	const gint64 film = (gint64) (FILM * 1000.0 * UG * self->area);
	Due      dues[PARTS];
	gboolean changed = FALSE;
	gboolean lifted = FALSE;
	gboolean rises = FALSE;
	guint    n;
	guint    soil;
	guint    snowy;
	guint    i;

	use_places (self);
	n = divide (self, &weather->field_done, &weather->now, dues);
	for (soil = 0; soil <= FIRM; soil++)
		for (snowy = 0; snowy < 2u; snowy++)
		{
			Place       *place = &weather->field[soil][snowy];
			const guint  first = soil != FIRM ? 1u : 0u;
			const Column was = place->c;
			const gint64 stood = place->d.stands;

			if (!place->used)
				continue;
			for (i = 0; i < n; i++)
			{
				const gint64 had = place->old ? place->c.layers[first].mass : 0;
				Tally        tally = { 0 };

				age (self, &place->c, &place->d, &dues[i], &tally);
				weather->work++;
				if (place->old)
				{
					/* New snow lies on it as a layer of its own, always: so what is
					 * less than there was has melted. */
					place->old = place->c.n > first && tally.unused == 0;
					place->lost += had - (place->old ? MIN (place->c.layers[first].mass, had) : 0);
				}
				if (snowy != 0 && !place->old)
					place->lost = MIN (place->lost + tally.unused, G_GINT64_CONSTANT (1) << 60);
				/* flat ground keeps a film; the rest runs off */
				place->d.stands = MIN (place->d.stands, film);
			}
			if (was.soft != place->c.soft || was.crust != place->c.crust || was.skin != place->c.skin || (stood > film / 2) != (place->d.stands > film / 2))
				changed = TRUE;
			{
				const gdouble top = _lrg_ground_core_get_top (&place->c);

				if (fabs (top - place->seen) > SEEN_LIFT)
				{
					place->seen = top;
					changed = TRUE;
					rises = TRUE;
				}
				if (fabs (top - place->told) > TOLD_LIFT)
				{
					place->told = top;
					lifted = TRUE;
				}
			}
		}
	weather->field_done = weather->now;
	if (changed)
		weather->revision = ++self->revision;
	if (rises)
		weather->rises = ++self->revision;
	if (lifted)
		weather->lift = ++self->revision;
}

/* Whether a column looks another way; counts as seen then */
static gboolean
see_look (LrgGround *self,
          Tile      *tile,
          guint      index)
{
	Sky          *sky = tile->sky;
	const Column *c = &tile->columns[index];
	const Damp   *d = &sky->damps[index];
	const guint32 water = (guint32) MIN (get_water (self, c, d) * 1000.0 + 0.5, 1023.0);
	const guint32 ice = (guint32) MIN ((gdouble) d->ice / (1e6 * self->area * 1000.0) + 0.5, 63.0);
	const guint32 look = water | ice << 10 | (guint32) ((c->soft + 128) >> 3) << 16 | (guint32) (c->crust >> 3) << 21 | (guint32) (c->skin >> 2) << 26;

	if (sky->look[index] == look)
		return FALSE;
	sky->look[index] = look;
	return TRUE;
}

static gboolean
is_same (const Column *a,
         const Column *b)
{
	return memcmp (a->layers, b->layers, sizeof a->layers) == 0 && memcmp (a->soils, b->soils, sizeof a->soils) == 0 &&
	       a->n == b->n && a->soft == b->soft && a->crust == b->crust && a->skin == b->skin;
}

static void
add_tally (Tally       *to,
           const Tally *t)
{
	to->rained += t->rained;
	to->melted += t->melted;
	to->frozen += t->frozen;
	to->dried += t->dried;
	to->drained += t->drained;
	to->ran += t->ran;
	to->snow_in += t->snow_in;
	to->snow_out += t->snow_out;
}

/* ==== mud creeps ==== */

/* Bingham: mud that lies D deep moves where rho g D times its slope is more than what holds
 * it, and as fast as the rest divided by its thickness. */
static void
creep_tile (LrgGround *self,
            Tile      *tile,
            gdouble    seconds)
{
	static const gint ways[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	GArray           *flows = self->weather->creeps;
	Sky              *sky = tile->sky;
	guint             row;
	guint             i;

	g_array_set_size (flows, 0);
	for (row = 0; row < TILE; row++)
	{
		guint32 bits = sky->creeps[row];

		while (bits != 0)
		{
			const guint   column = (guint) g_bit_nth_lsf (bits, -1);
			const guint32 bit = 1u << column;
			const Column *c = &tile->columns[row * TILE + column];
			const gint    x = tile->x * TILE + (gint) column;
			const gint    z = tile->z * TILE + (gint) row;
			const Layer  *layer;
			LrgGroundSoil soil;
			gdouble       density;
			gdouble       deep;
			gdouble       stops;
			gdouble       top;
			gint64        gone = 0;
			guint         w;

			bits &= ~bit;
			sky->creeps[row] &= ~bit;
			if ((tile->touched[row] & bit) == 0 || c->n == 0 || find_wetting (self, c->soils[c->n - 1u]) == NULL)
				continue;
			self->weather->work++;
			_lrg_ground_weather_get_strength (self, c, c->n - 1u, &soil);
			if (soil.angle >= FLOWS_BELOW || soil.cohesion >= FROZEN_HOLD)
				continue;
			layer = &c->layers[c->n - 1u];
			density = get_density (self, layer);
			/* what lies loose on it moves with it */
			deep = 0.0;
			for (i = c->n; i-- > 0u && c->soils[i] == c->soils[c->n - 1u];)
				deep += c->layers[i].thickness;
			deep = MIN (deep, MUD_DEEP);
			/* only what is wet, and what has thawed */
			if (self->soils[c->soils[c->n - 1u]].angle >= FLOWS_BELOW)
				deep = MIN (deep, ACTIVE);
			if (c->crust > 0)
				deep = MIN (deep, (c->skin & 127u) * 0.01);
			if (!(deep > 1e-3) || !(self->gravity > 0.0))
				continue;
			stops = soil.cohesion / (density * self->gravity * deep) + lrg_det_tan (soil.angle);
			top = _lrg_ground_core_get_top (c);
			for (w = 0; w < 4u; w++)
			{
				Creep         creep = { x, z, x + ways[w][0], z + ways[w][1], 0 };
				Tile         *there;
				const Column *to = _lrg_ground_core_find_column (self, creep.to_x, creep.to_z, &there);
				gdouble       over;
				gdouble       high;

				if (to == NULL)
					continue;
				over = top - _lrg_ground_core_get_top (to) - MAX (stops * self->cell, (gdouble) c->natural - to->natural);
				if (!(over > 1e-3))
					continue;
				sky->creeps[row] |= bit;
				high = deep * deep * density * self->gravity * deep * (over / self->cell) / (3.0 * MUD_THICK) * seconds / self->cell;
				high = MIN (high, 0.2 * over);
				creep.mass = MIN ((gint64) ((gdouble) layer->mass * MIN (high / layer->thickness, 1.0)), layer->mass - gone);
				if (creep.mass <= 0)
					continue;
				gone += creep.mass;
				g_array_append_val (flows, creep);
			}
		}
	}
	/* all of it looked at the ground as it was; now it moves */
	for (i = 0; i < flows->len; i++)
	{
		const Creep creep = g_array_index (flows, Creep, i);
		Tile       *there;
		Column     *c = _lrg_ground_core_find_column (self, creep.x, creep.z, &there);
		Column     *to = _lrg_ground_core_find_column (self, creep.to_x, creep.to_z, &there);
		const guint soil = c->soils[c->n - 1u];
		gint64      mass = MIN (creep.mass, c->layers[c->n - 1u].mass);
		gdouble     density = get_density (self, &c->layers[c->n - 1u]);

		_lrg_ground_core_take (c, c->n - 1u, mass);
		/* it lies there as tight as it was: it flowed and did not fall */
		if (to->n > 0 && to->soils[to->n - 1u] == soil)
			_lrg_ground_core_thicken (&to->layers[to->n - 1u], mass, (gdouble) mass / (MG * self->area * density), 0.0);
		else
			_lrg_ground_core_put (self, to, soil, mass);
		_lrg_ground_core_touch (self, creep.x, creep.z);
		_lrg_ground_core_touch (self, creep.to_x, creep.to_z);
	}
}

/* ==== a tile's turn ==== */

/* Goes on with the turn of a tile, or begins one, for as many columns as may be worked out:
 * whole rows, and one pass of its mud after them.  Returns how many it were. */
static guint
step_tile (LrgGround *self,
           Tile      *tile,
           guint      most)
{
	Weather     *weather = self->weather;
	Sky         *sky = tile->sky;
	const gint64 film = (gint64) (FILM * 1000.0 * UG * self->area);
	const guint64 worked = weather->work;
	guint         rows = 0;
	Due          dues[PARTS];
	Tally        all = { 0 };
	Tally        tally = { 0 };
	Column       was;
	Damp         had;
	gboolean     changed = FALSE;
	gboolean     moved = FALSE;
	gboolean     whole_was = FALSE;
	gdouble      sheds;
	guint        n;
	guint        i;
	guint        k;

	if (sky->row == 0)
		sky->until = weather->now;
	memset (&was, 0, sizeof was);
	memset (&had, 0, sizeof had);
	n = divide (self, &sky->done, &sky->until, dues);
	sheds = -lrg_det_expm1 (-MIN ((sky->until.time - sky->done.time) / SHEDS, 700.0));
	for (i = MIN (sky->row, TILE) * TILE; i < TILE * TILE; i++)
	{
		Column       *c = &tile->columns[i];
		Damp         *d = &sky->damps[i];
		const guint32 bit = 1u << (i % TILE);
		const gboolean whole_is = (tile->touched[i / TILE] & bit) == 0;
		const guint32 bytes = (guint32) (guint8) c->soft | (guint32) c->crust << 8 | (guint32) c->skin << 16;

		if (i % TILE == 0)
		{
			if (weather->work - worked + rows * ROW_WORK >= most)
				break;
			rows++;
		}
		/* most columns are as the one before: then so is what becomes of them */
		if ((rows > 1u || i % TILE > 0) && whole_is == whole_was && is_same (c, &was) && memcmp (d, &had, sizeof had) == 0)
		{
			const gfloat floor_y = c->floor;
			const gfloat natural = c->natural;

			*c = c[-1];
			c->floor = floor_y;
			c->natural = natural;
			*d = d[-1];
		}
		else
		{
			was = *c;
			had = *d;
			memset (&tally, 0, sizeof tally);
			for (k = 0; k < n; k++)
				age (self, c, d, &dues[k], &tally);
			if (whole_is && d->stands > film)
			{
				const gint64 mass = (gint64) (sheds * (gdouble) (d->stands - film));

				d->stands -= mass;
				tally.ran += mass;
			}
			whole_was = whole_is;
			weather->work += n;
		}
		add_tally (&all, &tally);
		if (d->stands > film)
			sky->runs[i / TILE] |= bit;
		if (see_look (self, tile, i))
			changed = TRUE;
		{
			const gfloat top = (gfloat) _lrg_ground_core_get_top (c);

			if (fabsf (top - sky->tops[i]) > 0.002f)
			{
				sky->tops[i] = top;
				moved = TRUE;
				tile->awake[i / TILE] |= tile->touched[i / TILE] & bit;
			}
		}
		if (bytes != ((guint32) (guint8) c->soft | (guint32) c->crust << 8 | (guint32) c->skin << 16))
		{
			/* it may not stand any more */
			tile->awake[i / TILE] |= tile->touched[i / TILE] & bit;
			sky->creeps[i / TILE] |= tile->touched[i / TILE] & bit;
		}
	}
	if (rows > 0)
		sky->row = i / TILE;
	weather->water.rained += all.rained;
	weather->water.melted += all.melted;
	weather->water.frozen += all.frozen;
	weather->water.dried += all.dried;
	weather->water.drained += all.drained;
	weather->water.ran += all.ran;
	weather->water.present += all.rained + all.melted - all.frozen - all.dried - all.drained - all.ran;
	if (self->wettings->snow < SOILS)
	{
		Books *books = &self->books[self->wettings->snow];

		books->added += all.snow_in;
		books->taken += all.snow_out;
		books->present += all.snow_in - all.snow_out;
	}
	if (moved)
		tile->revision = ++self->revision;
	if (changed || moved)
		sky->revision = ++self->revision;
	/* ---- its mud, a pass at a time ---- */
	if (sky->row >= TILE)
	{
		const gdouble seconds = sky->until.time - sky->done.time;
		const guint   parts = (guint) CLAMP (ceil (seconds), 1.0, (gdouble) PARTS);

		while (sky->row > 0 && weather->work - worked + rows * ROW_WORK < most)
		{
			guint32 any = 0;

			for (i = 0; i < TILE; i++)
				any |= sky->creeps[i];
			if (any != 0)
				creep_tile (self, tile, seconds / parts);
			sky->row++;
			if (any == 0 || sky->row >= TILE + parts)
			{
				sky->row = 0;
				sky->done = sky->until;
			}
		}
	}
	return (guint) (weather->work - worked) + rows * ROW_WORK;
}

/* ==== water runs ==== */

/* One pass over the water of a tile */
static void
run_tile (LrgGround *self,
          Tile      *tile)
{
	static const gint ways[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	const gdouble     metre = 1000.0 * UG * self->area;
	const gint64      film = (gint64) (FILM * metre);
	GArray           *flows = self->weather->flows;
	Sky              *sky = tile->sky;
	guint             row;
	guint             i;

	g_array_set_size (flows, 0);
	for (row = 0; row < TILE; row++)
	{
		guint32 bits = sky->runs[row];

		while (bits != 0)
		{
			const guint   column = (guint) g_bit_nth_lsf (bits, -1);
			const guint32 bit = 1u << column;
			const guint   index = row * TILE + column;
			const Damp   *d = &sky->damps[index];
			const gint64  free_mass = d->stands - film;
			gdouble       level;
			gdouble       wants[4];
			gdouble       sum = 0.0;
			gint64        gone = 0;
			Run           run[4];
			guint         w;

			bits &= ~bit;
			sky->runs[row] &= ~bit;
			if (free_mass <= 0)
				continue;
			self->weather->work++;
			level = _lrg_ground_core_get_top (&tile->columns[index]) + get_level (self, &tile->columns[index], d);
			for (w = 0; w < 4u; w++)
			{
				const gint    x = tile->x * TILE + (gint) column + ways[w][0];
				const gint    z = tile->z * TILE + (gint) row + ways[w][1];
				const Column *to = _lrg_ground_core_find_column (self, x, z, &run[w].to);
				gdouble       over;

				run[w].from = tile;
				run[w].from_index = index;
				run[w].to_index = 0;
				run[w].mass = 0;
				if (run[w].to != NULL)
				{
					run[w].to_index = (guint) (to - run[w].to->columns);
					over = level - _lrg_ground_core_get_top (to) - get_level (self, to, &run[w].to->sky->damps[run[w].to_index]);
				}
				else
				{
					Column spare;
					Damp   damp;

					/* beyond what was touched it finds its way */
					_lrg_ground_core_make_column (self, x, z, &spare, &damp);
					over = level - _lrg_ground_core_get_top (&spare) - get_level (self, &spare, &damp);
				}
				wants[w] = over > LEVEL ? 0.2 * over * metre : 0.0;
				sum += wants[w];
			}
			if (!(sum > 0.0))
				continue;
			sky->runs[row] |= bit;
			for (w = 0; w < 4u; w++)
			{
				if (!(wants[w] > 0.0))
					continue;
				run[w].mass = MIN ((gint64) (sum > (gdouble) free_mass ? (gdouble) free_mass * (wants[w] / sum) : wants[w]), free_mass - gone);
				if (run[w].mass <= 0)
					continue;
				gone += run[w].mass;
				g_array_append_val (flows, run[w]);
			}
		}
	}
	for (i = 0; i < flows->len; i++)
	{
		const Run *run = &g_array_index (flows, Run, i);

		sky->damps[run->from_index].stands -= run->mass;
		if (run->to == NULL)
		{
			self->weather->water.ran += run->mass;
			self->weather->water.present -= run->mass;
			continue;
		}
		run->to->sky->damps[run->to_index].stands += run->mass;
		run->to->sky->runs[run->to_index / TILE] |= 1u << (run->to_index % TILE);
	}
	for (i = 0; i < flows->len; i++)
	{
		const Run *run = &g_array_index (flows, Run, i);

		if (see_look (self, run->from, run->from_index))
			run->from->sky->revision = ++self->revision;
		if (run->to != NULL && see_look (self, run->to, run->to_index))
			run->to->sky->revision = ++self->revision;
	}
}

static guint
count_runs (const Tile *tile)
{
	guint n = 0;
	guint i;

	for (i = 0; i < TILE; i++)
		n += (guint) __builtin_popcount (tile->sky->runs[i]);
	return n;
}

/* The number of the first tile after one that may be gone */
static guint
find_after (const LrgGround *self,
            const gint      *where)
{
	guint low = 0;
	guint high = self->tiles->len;

	while (low < high)
	{
		const guint middle = (low + high) / 2u;
		const Tile *tile = g_ptr_array_index (self->tiles, middle);

		if (tile->z < where[0] || (tile->z == where[0] && tile->x <= where[1]))
			low = middle + 1u;
		else
			high = middle;
	}
	return low;
}

static void
run_water (LrgGround *self)
{
	Weather *weather = self->weather;
	const guint most = self->weather_budget > 0 ? self->weather_budget : FLOW_WORK;
	guint    work = 0;
	guint    pass;
	guint    i;

	for (pass = 0; pass < FLOW_PASSES && weather->flow_time >= FLOW_TURN; pass++)
	{
		const guint first = find_after (self, weather->flow);
		gboolean    any = FALSE;

		weather->flow_time -= FLOW_TURN;
		for (i = 0; i < self->tiles->len && work < most; i++)
		{
			Tile       *tile = g_ptr_array_index (self->tiles, (first + i) % self->tiles->len);
			const guint n = count_runs (tile);

			if (n == 0)
				continue;
			any = TRUE;
			work += n;
			/* the next call goes on after the last that had its share */
			weather->flow[0] = tile->z;
			weather->flow[1] = tile->x;
			run_tile (self, tile);
		}
		if (!any)
			break;
	}
	/* water that waited does not run faster for it */
	weather->flow_time = MIN (weather->flow_time, FLOW_TURN);
}

/* ==== the object ==== */

static Damp *
add_sky (LrgGround *self,
         Tile      *tile)
{
	tile->sky = g_new0 (Sky, 1);
	/* it begins as the field is, and that is how it was at its last turn */
	tile->sky->done = self->weather->field_done;
	tile->sky->revision = ++self->revision;
	return tile->sky->damps;
}

Damp *
_lrg_ground_weather_add_tile (LrgGround *self,
                              Tile      *tile)
{
	return add_sky (self, tile);
}

static gint64
get_all (const Damp *d)
{
	return d->water + d->melt + d->stands + d->ice;
}

void
_lrg_ground_weather_count_tile (LrgGround *self,
                                Tile      *tile)
{
	guint i;

	for (i = 0; i < TILE * TILE; i++)
	{
		const gint64 all = get_all (&tile->sky->damps[i]);

		self->weather->water.natural += all;
		self->weather->water.present += all;
		tile->sky->tops[i] = (gfloat) _lrg_ground_core_get_top (&tile->columns[i]);
		(void) see_look (self, tile, i);
	}
}

void
_lrg_ground_weather_drop_tile (LrgGround *self,
                               Tile      *tile)
{
	guint i;
	guint k;

	for (i = 0; i < TILE * TILE; i++)
	{
		const Column *c = &tile->columns[i];
		const gint64  all = get_all (&tile->sky->damps[i]);

		self->weather->water.taken += all;
		self->weather->water.present -= all;
		for (k = 0; k < c->n; k++)
		{
			self->books[c->soils[k]].taken += c->layers[k].mass;
			self->books[c->soils[k]].present -= c->layers[k].mass;
		}
	}
}

void
_lrg_ground_weather_forget (LrgGround *self)
{
	memset (&self->weather->water, 0, sizeof self->weather->water);
}

void
_lrg_ground_weather_reset_column (LrgGround  *self,
                                  Tile       *tile,
                                  guint       index,
                                  const Damp *fresh)
{
	Damp        *d = &tile->sky->damps[index];
	const gint64 was = get_all (d);
	const gint64 now = get_all (fresh);

	self->weather->water.taken += was;
	self->weather->water.natural += now;
	self->weather->water.present += now - was;
	*d = *fresh;
	tile->sky->tops[index] = (gfloat) _lrg_ground_core_get_top (&tile->columns[index]);
	if (see_look (self, tile, index))
		tile->sky->revision = ++self->revision;
}

void
_lrg_ground_weather_break (LrgGround *self,
                           gint       x,
                           gint       z,
                           gdouble    gone,
                           gboolean   shattered)
{
	Tile   *tile;
	Column *c = _lrg_ground_core_find_column (self, x, z, &tile);
	Damp   *d;

	if (c == NULL || tile->sky == NULL)
		return;
	d = &tile->sky->damps[c - tile->columns];
	/* the water stays where it was; what froze is as much less, or holds nothing together */
	d->frost = shattered ? 0.0f : MAX (d->frost - (gfloat) gone, 0.0f);
	d->thaw = MIN (MAX (d->thaw - (gfloat) gone, 0.0f), d->frost);
	if (shattered || gone > 0.02)
	{
		d->stands += d->ice;
		d->ice = 0;
	}
	judge (self, c, d, find_ground (self, c));
	if (see_look (self, tile, (guint) (c - tile->columns)))
		tile->sky->revision = ++self->revision;
}

void
_lrg_ground_weather_wake (Tile    *tile,
                          guint    row,
                          guint32  bit)
{
	tile->sky->runs[row] |= bit;
	tile->sky->creeps[row] |= bit;
}

void
_lrg_ground_weather_free_tile (gpointer data)
{
	Tile *tile = data;

	g_free (tile->sky);
	g_free (tile->shown);
	g_free (tile);
}

static void
free_weather (LrgGround *self)
{
	guint i;

	if (self->weather == NULL)
		return;
	g_array_unref (self->weather->flows);
	g_array_unref (self->weather->creeps);
	g_ptr_array_unref (self->weather->list);
	for (i = 0; i < SOILS; i++)
		g_free (self->weather->blends[i]);
	g_clear_pointer (&self->weather, g_free);
}

void
_lrg_ground_weather_free (LrgGround *self)
{
	free_weather (self);
	g_clear_pointer (&self->wettings, g_free);
}

static Weather *
make_weather (LrgGround *self)
{
	(void) need_wettings (self);
	self->weather = g_new0 (Weather, 1);
	self->weather->flows = g_array_new (FALSE, FALSE, sizeof (Run));
	self->weather->creeps = g_array_new (FALSE, FALSE, sizeof (Creep));
	self->weather->list = g_ptr_array_new ();
	return self->weather;
}

static void
begin (LrgGround *self)
{
	guint t;
	guint i;

	(void) make_weather (self);
	use_places (self);
	self->weather->revision = ++self->revision;
	self->weather->lift = self->weather->revision;
	for (t = 0; t < self->tiles->len; t++)
	{
		Tile *tile = g_ptr_array_index (self->tiles, t);

		(void) add_sky (self, tile);
		for (i = 0; i < TILE * TILE; i++)
		{
			const Column *c = &tile->columns[i];
			const guint   ground = find_ground (self, c);
			const Place  *place = &self->weather->field[ground > 0 ? c->soils[ground - 1u] : FIRM][0];

			/* as wet as such soil is by nature */
			tile->sky->damps[i].water = (gint64) ((gdouble) place->d.water * (get_bucket (c, ground) / ACTIVE));
		}
		_lrg_ground_weather_count_tile (self, tile);
	}
}

/* Whether a tile has waited long enough, or is in the middle of its turn */
static gboolean
is_due (const LrgGround *self,
        const Tile      *tile)
{
	return tile->sky->row > 0 || self->weather->now.time - tile->sky->done.time >= TURN;
}

/* Whole turns, of a few tiles.  Returns whether more wait. */
static gboolean
take_turns (LrgGround *self)
{
	Weather    *is = self->weather;
	const guint first = find_after (self, is->turn);
	gboolean    waits = FALSE;
	guint       i;

	/* First who has a turn, then the turns: mud that creeps can make tiles. */
	g_ptr_array_set_size (is->list, 0);
	for (i = 0; i < self->tiles->len; i++)
	{
		Tile *tile = g_ptr_array_index (self->tiles, (first + i) % self->tiles->len);

		if (!is_due (self, tile))
			continue;
		if (is->list->len == TURNS)
		{
			waits = TRUE;
			break;
		}
		g_ptr_array_add (is->list, tile);
	}
	for (i = 0; i < is->list->len; i++)
	{
		Tile *tile = g_ptr_array_index (is->list, i);

		is->turn[0] = tile->z;
		is->turn[1] = tile->x;
		(void) step_tile (self, tile, G_MAXUINT);
	}
	return waits;
}

/* The next part of a turn, and of the next one, as far as the budget goes.  Returns whether
 * more wait. */
static gboolean
take_part (LrgGround *self)
{
	Weather *is = self->weather;
	guint    spent = 0;

	while (TRUE)
	{
		const guint first = find_after (self, is->turn);
		Tile       *next = NULL;
		guint       i;

		/* the one that is in the middle of its turn is the last of this order */
		if (self->tiles->len > 0)
		{
			next = g_ptr_array_index (self->tiles, (first + self->tiles->len - 1u) % self->tiles->len);
			if (next->sky->row == 0)
				next = NULL;
		}
		for (i = 0; next == NULL && i < self->tiles->len; i++)
		{
			Tile *tile = g_ptr_array_index (self->tiles, (first + i) % self->tiles->len);

			if (is_due (self, tile))
				next = tile;
		}
		if (next == NULL)
			return FALSE;
		if (spent >= self->weather_budget)
			return TRUE;
		is->turn[0] = next->z;
		is->turn[1] = next->x;
		spent += step_tile (self, next, self->weather_budget - spent);
	}
}

void
lrg_ground_set_weather_budget (LrgGround *self,
                               guint      columns)
{
	g_return_if_fail (LRG_IS_GROUND (self));
	self->weather_budget = columns;
}

guint
lrg_ground_get_weather_budget (LrgGround *self)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), 0);
	return self->weather_budget;
}

gboolean
lrg_ground_weather_step (LrgGround              *self,
                         const LrgGroundWeather *weather,
                         gdouble                 seconds)
{
	Weather  *is;
	gboolean  waits;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	g_return_val_if_fail (weather != NULL, FALSE);
	if (!(seconds >= 0.0) || !lrg_ground_weather_check (weather, NULL))
		return FALSE;
	if (self->weather == NULL)
		begin (self);
	is = self->weather;
	seconds = MIN (seconds, 1e7);
	sum_up (&is->now, weather, seconds);
	if (is->now.time - is->field_done.time >= TURN)
		step_field (self);

	waits = self->weather_budget > 0 ? take_part (self) : take_turns (self);
	is->flow_time += MIN (seconds, 10.0);
	run_water (self);
	return waits;
}

gboolean
lrg_ground_has_weather (LrgGround *self)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	return self->weather != NULL;
}

void
lrg_ground_stop_weather (LrgGround *self)
{
	guint t;
	guint i;
	guint k;

	g_return_if_fail (LRG_IS_GROUND (self));
	if (self->weather == NULL)
		return;
	free_weather (self);
	/* What is there stays and counts as touched.  By nature there was what the cover says,
	 * and what the tiles had more than that when they were made has come. */
	for (i = 0; i < SOILS; i++)
	{
		self->books[i].added += self->books[i].natural;
		self->books[i].natural = 0;
	}
	for (t = 0; t < self->tiles->len; t++)
	{
		Tile *tile = g_ptr_array_index (self->tiles, t);

		g_clear_pointer (&tile->sky, g_free);
		for (i = 0; i < TILE * TILE; i++)
		{
			Column *c = &tile->columns[i];
			Column  natural;

			c->soft = 0;
			c->crust = 0;
			c->skin = 0;
			tile->touched[i / TILE] |= 1u << (i % TILE);
			_lrg_ground_core_make_column (self, tile->x * TILE + (gint) (i % TILE), tile->z * TILE + (gint) (i / TILE), &natural, NULL);
			for (k = 0; k < natural.n; k++)
			{
				self->books[natural.soils[k]].natural += natural.layers[k].mass;
				self->books[natural.soils[k]].added -= natural.layers[k].mass;
			}
		}
		for (i = 0; i < TILE; i++)
			tile->awake[i] = G_MAXUINT32;
		tile->revision = ++self->revision;
	}
	for (i = 0; i < SOILS; i++)
		if (self->books[i].added < 0)
		{
			self->books[i].taken -= self->books[i].added;
			self->books[i].added = 0;
		}
	self->revision++;
}

/* ==== looking at it ==== */

static gdouble
get_frozen (const Damp *d)
{
	if (!(d->frost > d->thaw))
		return 0.0;
	return CLAMP ((d->frost - d->thaw) / 0.02, 0.0, 1.0) * CLAMP (1.0 - d->thaw / 0.02, 0.0, 1.0);
}

static gdouble
get_wetness (const LrgGround *self,
             const Column    *c,
             const Damp      *d)
{
	const guint             ground = find_ground (self, c);
	const LrgGroundWetting *is = ground > 0 ? find_wetting (self, c->soils[ground - 1u]) : NULL;
	const gdouble           bucket = get_bucket (c, ground);

	/* what takes no water is wet when there is some on it */
	if (is == NULL || !(bucket > 0.0))
		return d->stands > 0 ? MIN ((gdouble) d->stands / (1000.0 * UG * self->area * FILM), 1.0) : 0.0;
	return CLAMP ((gdouble) d->water / (1000.0 * UG * self->area * bucket * is->pores), 0.0, 1.0);
}

static gdouble
get_snow (const LrgGround *self,
          const Column    *c)
{
	gdouble deep = 0.0;
	guint   i;

	for (i = find_ground (self, c); i < c->n; i++)
		deep += c->layers[i].thickness;
	return deep;
}

gboolean
lrg_ground_get_damp (LrgGround     *self,
                     gdouble        x,
                     gdouble        z,
                     LrgGroundDamp *out)
{
	Column        spare;
	Damp          spare_damp;
	const Column *c;
	const Damp   *d;
	gdouble       metre;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	if (self->weather == NULL)
		return FALSE;
	metre = 1000.0 * UG * self->area;
	d = see_damp (self, find_nearest (self, x), find_nearest (self, z), &spare, &spare_damp, &c);
	out->water = get_water (self, c, d);
	out->ice = (gdouble) d->ice / metre * 1000.0 / ICE_DENSITY;
	out->wetness = get_wetness (self, c, d);
	out->soaked = (gdouble) d->water / metre;
	out->snow = get_snow (self, c);
	out->frost = d->frost;
	out->thawed = d->thaw;
	out->frozen = get_frozen (d);
	return TRUE;
}

gdouble
lrg_ground_get_water (LrgGround *self,
                      gdouble    x,
                      gdouble    z)
{
	Column        spare;
	Damp          spare_damp;
	const Column *c;
	const Damp   *d;

	g_return_val_if_fail (LRG_IS_GROUND (self), 0.0);
	if (self->weather == NULL)
		return 0.0;
	d = see_damp (self, find_nearest (self, x), find_nearest (self, z), &spare, &spare_damp, &c);
	return get_water (self, c, d);
}

gboolean
_lrg_ground_read_damp (LrgGround         *self,
                       gint               column,
                       gint               row,
                       guint              n_x,
                       guint              n_z,
                       LrgGroundDampCell *cells)
{
	guint i;
	guint k;

	memset (cells, 0, sizeof *cells * n_x * n_z);
	if (self->weather == NULL)
		return FALSE;
	for (k = 0; k < n_z; k++)
		for (i = 0; i < n_x; i++)
		{
			LrgGroundDampCell *cell = &cells[k * n_x + i];
			Column             spare;
			Damp               spare_damp;
			const Column      *c;
			const Damp        *d = see_damp (self, column + (gint) i, row + (gint) k, &spare, &spare_damp, &c);

			cell->water = (gfloat) get_water (self, c, d);
			cell->snow = (gfloat) get_snow (self, c);
			cell->wet = (guint8) (255.0 * get_wetness (self, c, d) + 0.5);
			cell->frozen = (guint8) (255.0 * get_frozen (d) + 0.5);
			cell->ice = (guint8) MIN ((gdouble) d->ice / (UG * self->area) + 0.5, 255.0);
		}
	return TRUE;
}

guint
_lrg_ground_get_rise_revision (LrgGround *self,
                               gdouble   *out_rise)
{
	guint i;

	*out_rise = 0.0;
	if (self->weather == NULL)
		return 0;
	/* it falls on all alike */
	for (i = 0; i <= FIRM; i++)
		if (self->weather->field[i][0].used)
			*out_rise = MAX (*out_rise, self->weather->field[i][0].seen);
	return self->weather->rises;
}

gfloat
_lrg_ground_get_natural_wetness (LrgGround *self,
                                 guint      soil)
{
	const LrgGroundWetting *is = self->wettings != NULL ? find_wetting (self, soil) : NULL;

	return is != NULL ? (gfloat) CLAMP (is->natural / is->pores, 0.0, 1.0) : 0.0f;
}

gboolean
_lrg_ground_read_field_damp (LrgGround         *self,
                             LrgGroundDampCell *cells)
{
	guint i;

	memset (cells, 0, sizeof *cells * SOILS);
	if (self->weather == NULL)
		return FALSE;
	for (i = 0; i < SOILS; i++)
	{
		/* the last one is also the firm floor, for who draws */
		const Place *place = &self->weather->field[i + 1u == SOILS && !self->weather->field[i][0].used ? FIRM : i][0];

		if (!place->used)
			continue;
		cells[i].wet = (guint8) (255.0 * get_wetness (self, &place->c, &place->d) + 0.5);
		cells[i].frozen = (guint8) (255.0 * get_frozen (&place->d) + 0.5);
		cells[i].ice = (guint8) MIN ((gdouble) place->d.ice / (UG * self->area) + 0.5, 255.0);
	}
	return TRUE;
}

gboolean
lrg_ground_get_water_ledger (LrgGround            *self,
                             LrgGroundWaterLedger *out)
{
	const WaterBooks *books;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	if (self->weather == NULL)
		return FALSE;
	books = &self->weather->water;
	out->natural = (gdouble) books->natural / UG;
	out->rained = (gdouble) books->rained / UG;
	out->melted = (gdouble) books->melted / UG;
	out->frozen = (gdouble) books->frozen / UG;
	out->dried = (gdouble) books->dried / UG;
	out->drained = (gdouble) books->drained / UG;
	out->ran = (gdouble) books->ran / UG;
	out->taken = (gdouble) books->taken / UG;
	out->present = (gdouble) books->present / UG;
	return TRUE;
}

gboolean
lrg_ground_water_balances (LrgGround *self)
{
	const WaterBooks *books;
	guint64           all = 0;
	guint             t;
	guint             i;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	if (self->weather == NULL)
		return TRUE;
	for (t = 0; t < self->tiles->len; t++)
	{
		const Tile *tile = g_ptr_array_index (self->tiles, t);

		for (i = 0; i < TILE * TILE; i++)
			all += (guint64) get_all (&tile->sky->damps[i]);
	}
	books = &self->weather->water;
	/* as unsigned numbers: damaged ones may run over */
	return all == (guint64) books->present &&
	       (guint64) books->natural + (guint64) books->rained + (guint64) books->melted ==
	       all + (guint64) books->frozen + (guint64) books->dried + (guint64) books->drained + (guint64) books->ran + (guint64) books->taken;
}

guint
lrg_ground_get_weather_revision (LrgGround *self,
                                 gint       tile)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), 0);
	if (self->weather == NULL || tile < -1 || tile >= (gint) self->tiles->len)
		return 0;
	return tile < 0 ? self->weather->revision : ((const Tile *) g_ptr_array_index (self->tiles, (guint) tile))->sky->revision;
}

guint
_lrg_ground_get_lift_revision (LrgGround *self)
{
	return self->weather != NULL ? self->weather->lift : 0;
}

guint64
lrg_ground_get_weather_work (LrgGround *self)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), 0);
	return self->weather != NULL ? self->weather->work : 0;
}

/* ==== saving ==== */

static void
save_sums (const Sums     *sums,
           LrgStateBuffer *buffer)
{
	const gdouble all[N_SUMS] = { sums->time, sums->rain, sums->snow, sums->dry, sums->melt, sums->warm, sums->cold, sums->air };
	guint         i;

	for (i = 0; i < N_SUMS; i++)
		lrg_state_buffer_write_double (buffer, all[i]);
}

/* @most: what they cannot be more than, or NULL */
static const gchar *
load_sums (Sums           *sums,
           const Sums     *most,
           LrgStateBuffer *buffer)
{
	gdouble *all[N_SUMS];
	guint    i;

	all[0] = &sums->time; all[1] = &sums->rain; all[2] = &sums->snow; all[3] = &sums->dry;
	all[4] = &sums->melt; all[5] = &sums->warm; all[6] = &sums->cold; all[7] = &sums->air;
	for (i = 0; i < N_SUMS; i++)
	{
		*all[i] = lrg_state_buffer_read_double (buffer);
		if (!(*all[i] >= 0.0 && *all[i] <= 1e15))
			return "sums of weather that cannot be";
	}
	/* a time that is still to come would never be worked out */
	if (most != NULL && (sums->time > most->time || sums->rain > most->rain || sums->snow > most->snow || sums->dry > most->dry ||
	                     sums->melt > most->melt || sums->warm > most->warm || sums->cold > most->cold || sums->air > most->air))
		return "a turn of weather that is still to come";
	return NULL;
}

static void
save_column (const Column   *c,
             const Damp     *d,
             LrgStateBuffer *buffer)
{
	guint k;

	lrg_state_buffer_write_uint8 (buffer, c->n);
	for (k = 0; k < c->n; k++)
	{
		lrg_state_buffer_write_uint8 (buffer, c->soils[k]);
		lrg_state_buffer_write_int64 (buffer, c->layers[k].mass);
		lrg_state_buffer_write_float (buffer, c->layers[k].thickness);
		lrg_state_buffer_write_float (buffer, c->layers[k].borne);
	}
	lrg_state_buffer_write_uint8 (buffer, (guint8) c->soft);
	lrg_state_buffer_write_uint8 (buffer, c->crust);
	lrg_state_buffer_write_uint8 (buffer, c->skin);
	lrg_state_buffer_write_int64 (buffer, d->water);
	lrg_state_buffer_write_int64 (buffer, d->melt);
	lrg_state_buffer_write_int64 (buffer, d->stands);
	lrg_state_buffer_write_int64 (buffer, d->ice);
	lrg_state_buffer_write_float (buffer, d->frost);
	lrg_state_buffer_write_float (buffer, d->thaw);
}

static const gchar *
load_column (const LrgGround *self,
             Column          *c,
             Damp            *d,
             LrgStateBuffer  *buffer)
{
	/* 100 m of water on the largest cell */
	const gint64 most = G_GINT64_CONSTANT (400000000000000);
	const guint  n = lrg_state_buffer_read_uint8 (buffer);
	guint        k;

	if (n > LAYERS)
		return "too many layers";
	memset (c->layers, 0, sizeof c->layers);
	memset (c->soils, 0, sizeof c->soils);
	c->n = (guint8) n;
	for (k = 0; k < n; k++)
	{
		Layer *layer = &c->layers[k];

		c->soils[k] = lrg_state_buffer_read_uint8 (buffer);
		layer->mass = lrg_state_buffer_read_int64 (buffer);
		layer->thickness = lrg_state_buffer_read_float (buffer);
		layer->borne = lrg_state_buffer_read_float (buffer);
		if (c->soils[k] >= self->n_soils)
			return "a soil that is not there";
		/* the same limits as without weather */
		if (layer->mass <= 0 || layer->mass > G_GINT64_CONSTANT (2000000000000000) || !(layer->thickness > 0.0f && layer->thickness <= 1e9f) ||
		    !(layer->borne >= 0.0f && layer->borne <= 1.1e30f))
			return "a layer that cannot be";
	}
	c->soft = (gint8) lrg_state_buffer_read_uint8 (buffer);
	c->crust = lrg_state_buffer_read_uint8 (buffer);
	c->skin = lrg_state_buffer_read_uint8 (buffer);
	d->water = lrg_state_buffer_read_int64 (buffer);
	d->melt = lrg_state_buffer_read_int64 (buffer);
	d->stands = lrg_state_buffer_read_int64 (buffer);
	d->ice = lrg_state_buffer_read_int64 (buffer);
	d->frost = lrg_state_buffer_read_float (buffer);
	d->thaw = lrg_state_buffer_read_float (buffer);
	if (d->water < 0 || d->water > most || d->melt < 0 || d->melt > most || d->stands < 0 || d->stands > most || d->ice < 0 || d->ice > most ||
	    !(d->frost >= 0.0f && d->frost <= (gfloat) DEEPEST) || !(d->thaw >= 0.0f && d->thaw <= d->frost))
		return "water that cannot be";
	return NULL;
}

static guint32
get_wettings_mask (const LrgGround *self)
{
	guint32 mask = 0;
	guint   i;

	for (i = 0; i < SOILS; i++)
		if (self->wettings != NULL && self->wettings->there[i])
			mask |= 1u << i;
	return mask;
}

void
_lrg_ground_weather_save (LrgGround      *self,
                          LrgStateBuffer *buffer)
{
	const Weather *weather = self->weather;
	const gint64   water[N_WATER] = { weather->water.natural, weather->water.rained, weather->water.melted, weather->water.frozen,
	                                  weather->water.dried, weather->water.drained, weather->water.ran, weather->water.taken, weather->water.present };
	guint          i;

	lrg_state_buffer_write_uint32 (buffer, self->wettings->snow);
	lrg_state_buffer_write_uint32 (buffer, get_wettings_mask (self));
	save_sums (&weather->now, buffer);
	save_sums (&weather->field_done, buffer);
	for (i = 0; i < self->n_soils; i++)
		lrg_state_buffer_write_int64 (buffer, self->books[i].natural);
	for (i = 0; i < N_WATER; i++)
		lrg_state_buffer_write_int64 (buffer, water[i]);
	for (i = 0; i < 2u; i++)
	{
		lrg_state_buffer_write_int32 (buffer, weather->turn[i]);
		lrg_state_buffer_write_int32 (buffer, weather->flow[i]);
	}
	lrg_state_buffer_write_double (buffer, weather->flow_time);
	for (i = 0; i < 2u * (SOILS + 1u); i++)
	{
		const Place *place = &weather->field[i / 2u][i % 2u];

		lrg_state_buffer_write_uint8 (buffer, (place->used ? 1u : 0u) | (place->old ? 2u : 0u));
		if (!place->used)
			continue;
		save_column (&place->c, &place->d, buffer);
		lrg_state_buffer_write_int64 (buffer, place->lost);
	}
}

const gchar *
_lrg_ground_weather_load (LrgGround      *self,
                          LrgStateBuffer *buffer)
{
	const guint32 snow = lrg_state_buffer_read_uint32 (buffer);
	const guint32 mask = lrg_state_buffer_read_uint32 (buffer);
	Weather      *weather;
	const gchar  *wrong;
	gint64        water[N_WATER];
	guint         i;

	if (!lrg_state_buffer_check (buffer, NULL))
		return NULL;
	if (snow != (self->wettings != NULL ? self->wettings->snow : G_MAXUINT32) || mask != get_wettings_mask (self))
		return "its weather is that of a ground with other wettings";
	weather = make_weather (self);
	wrong = load_sums (&weather->now, NULL, buffer);
	if (wrong == NULL)
		wrong = load_sums (&weather->field_done, &weather->now, buffer);
	if (wrong != NULL)
		return wrong;
	for (i = 0; i < self->n_soils; i++)
		weather->natural[i] = lrg_state_buffer_read_int64 (buffer);
	for (i = 0; i < N_WATER; i++)
		water[i] = lrg_state_buffer_read_int64 (buffer);
	for (i = 0; i < 2u; i++)
	{
		weather->turn[i] = lrg_state_buffer_read_int32 (buffer);
		weather->flow[i] = lrg_state_buffer_read_int32 (buffer);
	}
	weather->flow_time = lrg_state_buffer_read_double (buffer);
	if (!(weather->flow_time >= 0.0 && weather->flow_time <= 1.0))
		return "water that ran too long";
	for (i = 0; i < 2u * (SOILS + 1u); i++)
	{
		Place       *place = &weather->field[i / 2u][i % 2u];
		const guint  soil = i / 2u;
		const guint8 flags = lrg_state_buffer_read_uint8 (buffer);
		guint        ground;

		if (flags > 3u || flags == 2u)
			return "untouched ground that cannot be";
		if (flags == 0)
			continue;
		place->used = TRUE;
		place->old = (flags & 2u) != 0;
		if (!lrg_state_buffer_check (buffer, NULL))
			return NULL;
		wrong = load_column (self, &place->c, &place->d, buffer);
		if (wrong != NULL)
			return wrong;
		place->lost = lrg_state_buffer_read_int64 (buffer);
		ground = find_ground (self, &place->c);
		/* a layer of its soil, and only snow on that */
		if (soil == FIRM ? ground != 0 : (soil >= self->n_soils || ground != 1u || place->c.soils[0] != soil))
			return "untouched ground of another soil";
		place->seen = place->told = _lrg_ground_core_get_top (&place->c);
		if (place->lost < 0 || (place->old && (i % 2u == 0 || place->c.n == ground)))
			return "untouched snow that cannot be";
	}
	/* Tiles are made next, and count themselves: what was read comes after them. */
	weather->water.natural = water[0];
	weather->water.rained = water[1];
	weather->water.melted = water[2];
	weather->water.frozen = water[3];
	weather->water.dried = water[4];
	weather->water.drained = water[5];
	weather->water.ran = water[6];
	weather->water.taken = water[7];
	weather->water.present = water[8];
	return NULL;
}

void
_lrg_ground_weather_save_tile (LrgGround      *self,
                               const Tile     *tile,
                               LrgStateBuffer *buffer)
{
	const Sky *sky = tile->sky;
	guint      i;

	for (i = 0; i < TILE; i++)
	{
		lrg_state_buffer_write_uint32 (buffer, sky->runs[i]);
		lrg_state_buffer_write_uint32 (buffer, sky->creeps[i]);
	}
	save_sums (&sky->done, buffer);
	lrg_state_buffer_write_uint8 (buffer, (guint8) sky->row);
	if (sky->row > 0)
		save_sums (&sky->until, buffer);
	for (i = 0; i < TILE * TILE; i++)
	{
		const Column *c = &tile->columns[i];
		const Damp   *d = &sky->damps[i];
		/* most are as the one before */
		const gboolean same = i > 0 && is_same (c, c - 1) && memcmp (d, d - 1, sizeof *d) == 0;

		const gboolean slack = sky->tops[i] != (gfloat) _lrg_ground_core_get_top (c);

		lrg_state_buffer_write_uint8 (buffer, (same ? 1u : 0u) | (slack ? 2u : 0u));
		if (!same)
			save_column (c, d, buffer);
		/* from where on it counts as moved */
		if (slack)
			lrg_state_buffer_write_float (buffer, sky->tops[i]);
	}
}

const gchar *
_lrg_ground_weather_load_tile (LrgGround      *self,
                               Tile           *tile,
                               LrgStateBuffer *buffer)
{
	Sky         *sky = tile->sky;
	const gchar *wrong;
	guint        i;

	/* Out of the books again what it was counted with. */
	for (i = 0; i < TILE * TILE; i++)
	{
		self->weather->water.natural -= get_all (&sky->damps[i]);
		self->weather->water.present -= get_all (&sky->damps[i]);
	}
	for (i = 0; i < TILE; i++)
	{
		sky->runs[i] = lrg_state_buffer_read_uint32 (buffer);
		sky->creeps[i] = lrg_state_buffer_read_uint32 (buffer);
	}
	wrong = load_sums (&sky->done, &self->weather->now, buffer);
	if (wrong != NULL)
		return wrong;
	sky->row = lrg_state_buffer_read_uint8 (buffer);
	if (sky->row >= TILE + PARTS)
		return "a turn that never ends";
	if (sky->row > 0)
	{
		wrong = load_sums (&sky->until, &self->weather->now, buffer);
		if (wrong != NULL)
			return wrong;
		if (sky->until.time < sky->done.time)
			return "a turn that ends before it began";
	}
	for (i = 0; i < TILE * TILE; i++)
	{
		Column      *c = &tile->columns[i];
		const guint8 flags = lrg_state_buffer_read_uint8 (buffer);
		const guint8 same = flags & 1u;

		if (!lrg_state_buffer_check (buffer, NULL))
			return NULL;
		if (flags > 3u || (same == 1u && i == 0))
			return "a column that is like none";
		if (same == 1u)
		{
			const gfloat floor_y = c->floor;
			const gfloat natural = c->natural;

			*c = c[-1];
			c->floor = floor_y;
			c->natural = natural;
			sky->damps[i] = sky->damps[i - 1u];
		}
		else
		{
			wrong = load_column (self, c, &sky->damps[i], buffer);
			if (wrong != NULL)
				return wrong;
		}
		sky->tops[i] = (gfloat) _lrg_ground_core_get_top (c);
		if ((flags & 2u) != 0)
		{
			sky->tops[i] = lrg_state_buffer_read_float (buffer);
			if (!(fabsf (sky->tops[i]) <= 1e9f))
				return "a height that cannot be";
		}
		(void) see_look (self, tile, i);
	}
	return NULL;
}

const gchar *
_lrg_ground_weather_check_books (LrgGround *self)
{
	guint i;

	for (i = 0; i < self->n_soils; i++)
		self->books[i].natural = self->weather->natural[i];
	return lrg_ground_water_balances (self) ? NULL : "the books of its water are wrong";
}
