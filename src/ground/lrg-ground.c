/* lrg-ground.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Columns in tiles of 32 by 32.  A tile is made from the cover function when something
 * touches it; everything else is asked for and forgotten.
 *
 * Mass is a whole number of milligrams, so that what leaves one column arrives in others
 * and the books are right without a tolerance.
 *
 * Sinking (Bekker): p = (k_c / b + k_phi) z^n for deep soil.  A layer of h over something
 * firm gives h z / (h + z) instead: the same while z is small, and never more than there
 * is (a guess for its form).  Each layer keeps the most it has borne; from that and from
 * how thick it is now follows how thick it was, so a load only ever does the rest of the
 * way, and the same load twice does nothing.
 *
 * A column at the rim of a print lies under it by a part.  That part goes down, the rest
 * stays, and the column is as high as both on average.  What it keeps as borne is what would
 * have pressed all of it as deep, so here too the same load twice does nothing.
 */

#include "../config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_CORE

#include "lrg-ground.h"
#include "lrg-ground-private.h"
#include "lrg-ground-core-private.h"
#include "../graphics/lrg-hash-noise-private.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../lrg-log.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

#define FARTHEST      (1e6)             /* m from the middle */
#define WIDEST        (256.0)           /* cells that one tool reaches */
#define HEAVIEST      (1e9)             /* kg in one go */
#define THICKEST      (1e3)             /* m of a layer */
#define STARTS        (0.07)            /* rad steeper than where it stops; a guess, as in LrgHeap */
#define PASSES        (8u)              /* of sliding in one step */
#define POST          (1.0)             /* a lone column stands no higher than this times its width; a guess */
#define LUMPS         (0.7)             /* m of a heap that what is left of cohesion holds; a guess
                                         * by which loose loam lies at 37 degrees and clay at 33 */
#define STATE_VERSION (1u)
#define STATE_WEATHER (2u)              /* the same with weather */
#define ENOUGH        (1.03)            /* times as much as the rim of a rut has borne is no more */
#define LIP_WITHIN    (0.15)            /* of a crater's radius that its lip reaches into it; a guess */
#define COVERS        (0.05)            /* m of another soil from which on nothing below comes up; a guess */

typedef struct
{
	gint   x;                       /* the column it leaves or comes to */
	gint   z;
	guint  soil;
	gint64 mass;
} Flow;

/* What a print presses out of columns */
typedef struct
{
	gint64  aside[SOILS];           /* mg that come up beside it */
	gint64  below[SOILS];           /* that stay below what covers them, and go aside there */
	gdouble depth[SOILS];           /* m below the print that the deepest of it came from */
	gint64  all;
} Pushed;

static void lrg_ground_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGround, lrg_ground, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_ground_stateful_init))

G_DEFINE_QUARK (lrg-ground-error-quark, lrg_ground_error)

GType
lrg_ground_soil_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GROUND_SOIL_SAND, "LRG_GROUND_SOIL_SAND", "sand" },
			{ LRG_GROUND_SOIL_GRAVEL, "LRG_GROUND_SOIL_GRAVEL", "gravel" },
			{ LRG_GROUND_SOIL_LOAM, "LRG_GROUND_SOIL_LOAM", "loam" },
			{ LRG_GROUND_SOIL_CLAY, "LRG_GROUND_SOIL_CLAY", "clay" },
			{ LRG_GROUND_SOIL_MUD, "LRG_GROUND_SOIL_MUD", "mud" },
			{ LRG_GROUND_SOIL_SNOW, "LRG_GROUND_SOIL_SNOW", "snow" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgGroundSoilKind", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* ==== soils ==== */

void
lrg_ground_soil_init (LrgGroundSoil     *soil,
                      LrgGroundSoilKind  kind)
{
	/* k_c, k_phi, n: table A2 of Abdolmohammadi et al. 2025 (arXiv 2506.22579), which
	 * collects them: LLL dry sand, clay ("Earth"), lean clay of WES with 32 % of water, soft
	 * snow.  Loam with its friction, cohesion and shear, and those three of clay: table VI
	 * of arXiv 1908.00130.  Gravel: compact dry sand of the first table, a guess.  Cohesion
	 * of mud: Vardanega and Gan 2023, where a soil begins to flow.  Densities follow
	 * data/materials, with their water; loose, tightest, packs and what is left are guesses. */
	static const LrgGroundSoil known[] = {
		/* density loose tightest packs angle cohesion k_c k_phi n shear */
		{ 1600.0, 1450.0, 1850.0, 0.35, 0.576, 0.0, 990.0, 1520e3, 1.10, 0.025 },
		{ 1750.0, 1600.0, 1950.0, 0.30, 0.663, 0.0, 95.7e3, 3270e3, 1.15, 0.020 },
		{ 1500.0, 1250.0, 1900.0, 0.55, 0.5061, 1700.0, 5300.0, 1515e3, 0.70, 0.025 },
		{ 1750.0, 1450.0, 2000.0, 0.40, 0.2269, 4140.0, 13200.0, 692.2e3, 0.50, 0.010 },
		{ 1780.0, 1700.0, 1900.0, 0.10, 0.105, 1700.0, 1520.0, 119e3, 0.15, 0.010 },
		{ 150.0, 100.0, 550.0, 0.95, 0.344, 500.0, 6160.0, 149e3, 1.53, 0.040 },
	};

	g_return_if_fail (soil != NULL);
	*soil = known[CLAMP ((gint) kind, 0, (gint) G_N_ELEMENTS (known) - 1)];
}

gboolean
lrg_ground_soil_check (const LrgGroundSoil  *soil,
                       GError              **error)
{
	const struct { const gchar *name; gdouble value; gdouble low; gdouble high; } bounds[] = {
		{ "density", soil != NULL ? soil->density : NAN, 1.0, 3e4 },
		{ "loose", soil != NULL ? soil->loose : NAN, 1.0, 3e4 },
		{ "tightest", soil != NULL ? soil->tightest : NAN, 1.0, 3e4 },
		{ "packs", soil != NULL ? soil->packs : NAN, 0.0, 1.0 },
		{ "angle", soil != NULL ? soil->angle : NAN, 0.0, 1.4 },
		{ "cohesion", soil != NULL ? soil->cohesion : NAN, 0.0, 1e8 },
		{ "k_c", soil != NULL ? soil->k_c : NAN, 0.0, 1e12 },
		{ "k_phi", soil != NULL ? soil->k_phi : NAN, 1.0, 1e12 },
		{ "n", soil != NULL ? soil->n : NAN, 0.05, 5.0 },
		{ "shear", soil != NULL ? soil->shear : NAN, 1e-5, 10.0 },
	};
	guint i;

	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	for (i = 0; i < G_N_ELEMENTS (bounds); i++)
		if (!(bounds[i].value >= bounds[i].low && bounds[i].value <= bounds[i].high))
		{
			g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE,
			             "%s of a soil is %g, not within %g and %g", bounds[i].name, bounds[i].value, bounds[i].low, bounds[i].high);
			return FALSE;
		}
	if (soil->loose > soil->density || soil->density > soil->tightest)
	{
		g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE,
		             "A soil is %g kg/m3 loose, %g as it lies and %g at its tightest: they have to rise",
		             soil->loose, soil->density, soil->tightest);
		return FALSE;
	}
	return TRUE;
}

gdouble
lrg_ground_soil_get_sinkage (const LrgGroundSoil *soil,
                             gdouble              width,
                             gdouble              pressure)
{
	gdouble stiffness;

	g_return_val_if_fail (soil != NULL, 0.0);
	if (!(pressure > 0.0))
		return 0.0;
	stiffness = soil->k_c / (width >= 1e-3 ? width : 1e-3) + soil->k_phi;
	/* n of 0.05 makes a power of 20: kept where numbers are numbers */
	return MIN (lrg_det_pow (MIN (pressure / stiffness, 1e6), 1.0 / soil->n), 1e6);
}

gdouble
lrg_ground_soil_get_shear (const LrgGroundSoil *soil,
                           gdouble              pressure,
                           gdouble              slip)
{
	g_return_val_if_fail (soil != NULL, 0.0);
	if (!(slip > 0.0))
		return 0.0;
	return (soil->cohesion + (pressure > 0.0 ? pressure : 0.0) * lrg_det_tan (soil->angle)) *
	       -lrg_det_expm1 (-MIN (slip / soil->shear, 700.0));
}

/* ==== tiles and columns ==== */

static gint
floor_div (gint a,
           gint b)
{
	return a >= 0 ? a / b : -((b - 1 - a) / b);
}

/* The number of the column nearest to @where */
static gint
nearest (const LrgGround *self,
         gdouble          where)
{
	where = where >= -FARTHEST ? MIN (where, FARTHEST) : -FARTHEST;
	return (gint) floor (where / self->cell + 0.5);
}

static gdouble
top_of (const Column *c)
{
	gdouble top = c->floor;
	guint   i;

	for (i = 0; i < c->n; i++)
		top += c->layers[i].thickness;
	return top;
}

/* What is at a place by nature; @damp: its water, or NULL.  @shaped: what was shaped by hand
 * is nature too */
static void
make_nature (LrgGround *self,
             gint       x,
             gint       z,
             gboolean   shaped,
             Column    *c,
             Damp      *damp)
{
	LrgGroundCover cover;
	gdouble        deep = 0.0;
	guint          i;

	memset (c, 0, sizeof *c);
	memset (&cover, 0, sizeof cover);
	if (self->func != NULL)
		self->func (x * self->cell, z * self->cell, &cover, self->func_data);
	if (!(fabs (cover.surface) <= FARTHEST))
		cover.surface = 0.0;
	for (i = 0; i < MIN (cover.n_layers, LAYERS); i++)
	{
		Layer  *layer = &c->layers[c->n];
		gdouble thickness = cover.thickness[i];
		gint64  mass;

		if (!(thickness > 1e-4) || cover.soils[i] >= self->n_soils)
			continue;
		thickness = MIN (thickness, THICKEST);
		mass = (gint64) floor (thickness * self->area * self->soils[cover.soils[i]].density * MG + 0.5);
		if (mass <= 0)
			continue;
		layer->mass = mass;
		layer->thickness = (gfloat) thickness;
		c->soils[c->n++] = (guint8) cover.soils[i];
		deep += layer->thickness;
	}
	if (shaped && self->shape != NULL)
		_lrg_ground_shape_cover (self->shape, x, z, c, &deep);
	c->floor = (gfloat) (cover.surface - deep);
	c->natural = (gfloat) top_of (c);
	if (self->weather != NULL)
		_lrg_ground_weather_cover (self, c, damp);
}

static void
make_column (LrgGround *self,
             gint       x,
             gint       z,
             Column    *c,
             Damp      *damp)
{
	make_nature (self, x, z, TRUE, c, damp);
}

/* Where a tile is among the others, or where it would be. */
static guint
place_of (LrgGround *self,
          gint       x,
          gint       z,
          gboolean  *out_there)
{
	guint low = 0;
	guint high = self->tiles->len;

	while (low < high)
	{
		const guint middle = (low + high) / 2u;
		const Tile *tile = g_ptr_array_index (self->tiles, middle);

		if (tile->z < z || (tile->z == z && tile->x < x))
			low = middle + 1u;
		else
			high = middle;
	}
	*out_there = FALSE;
	if (low < self->tiles->len)
	{
		const Tile *tile = g_ptr_array_index (self->tiles, low);

		*out_there = tile->x == x && tile->z == z;
	}
	return low;
}

static Tile *
find_tile (LrgGround *self,
           gint       x,
           gint       z)
{
	gboolean there;
	guint    at;

	if (self->last != NULL && self->last->x == x && self->last->z == z)
		return self->last;
	at = place_of (self, x, z, &there);
	if (!there)
		return NULL;
	self->last = g_ptr_array_index (self->tiles, at);
	return self->last;
}

static Tile *
need_tile (LrgGround *self,
           gint       x,
           gint       z)
{
	Tile    *tile = find_tile (self, x, z);
	Damp    *damps = NULL;
	gboolean there;
	guint    i;
	guint    k;

	if (tile != NULL)
		return tile;
	tile = g_new0 (Tile, 1);
	tile->x = x;
	tile->z = z;
	tile->revision = ++self->revision;
	if (self->weather != NULL)
		damps = _lrg_ground_weather_add_tile (self, tile);
	for (i = 0; i < TILE * TILE; i++)
	{
		Column *c = &tile->columns[i];

		make_column (self, x * TILE + (gint) (i % TILE), z * TILE + (gint) (i / TILE), c, damps != NULL ? &damps[i] : NULL);
		for (k = 0; k < c->n; k++)
		{
			self->books[c->soils[k]].natural += c->layers[k].mass;
			self->books[c->soils[k]].present += c->layers[k].mass;
		}
	}
	if (damps != NULL)
		_lrg_ground_weather_count_tile (self, tile);
	g_ptr_array_insert (self->tiles, (gint) place_of (self, x, z, &there), tile);
	self->last = tile;
	return tile;
}

/* A column to change: its tile is made if there is none. */
static Column *
need_column (LrgGround *self,
             gint       x,
             gint       z)
{
	const gint tx = floor_div (x, TILE);
	const gint tz = floor_div (z, TILE);
	Tile      *tile = need_tile (self, tx, tz);

	return &tile->columns[(z - tz * TILE) * TILE + (x - tx * TILE)];
}

/* A column to look at; @spare is where a natural one is put. */
static const Column *
see_column (LrgGround *self,
            gint       x,
            gint       z,
            Column    *spare)
{
	const gint tx = floor_div (x, TILE);
	const gint tz = floor_div (z, TILE);
	Tile      *tile = find_tile (self, tx, tz);

	if (tile != NULL)
		return &tile->columns[(z - tz * TILE) * TILE + (x - tx * TILE)];
	make_column (self, x, z, spare, NULL);
	return spare;
}

static void
wake (LrgGround *self,
      gint       x,
      gint       z)
{
	const gint tx = floor_div (x, TILE);
	const gint tz = floor_div (z, TILE);
	Tile      *tile = need_tile (self, tx, tz);

	tile->awake[z - tz * TILE] |= 1u << (x - tx * TILE);
	if (tile->sky != NULL)
		_lrg_ground_weather_wake (tile, (guint) (z - tz * TILE), 1u << (x - tx * TILE));
}

/* A column is another now: it is drawn again, and it and those round it may slide. */
static void
touch (LrgGround *self,
       gint       x,
       gint       z)
{
	const gint tx = floor_div (x, TILE);
	const gint tz = floor_div (z, TILE);
	Tile      *tile = need_tile (self, tx, tz);
	gint       i;

	tile->touched[z - tz * TILE] |= 1u << (x - tx * TILE);
	tile->revision = ++self->revision;
	/* most have all their neighbours in the same tile */
	if (tile->sky == NULL && x - tx * TILE > 0 && x - tx * TILE < TILE - 1 && z - tz * TILE > 0 && z - tz * TILE < TILE - 1)
	{
		const guint32 bits = 7u << (x - tx * TILE - 1);

		for (i = -1; i <= 1; i++)
			tile->awake[z - tz * TILE + i] |= bits;
		return;
	}
	for (i = 0; i < 9; i++)
		wake (self, x + i % 3 - 1, z + i / 3 - 1);
}

/* ==== more and less of a column ==== */

static void
drop_layer (Column *c,
            guint   which)
{
	guint i;

	for (i = which; i + 1u < c->n; i++)
	{
		c->layers[i] = c->layers[i + 1u];
		c->soils[i] = c->soils[i + 1u];
	}
	c->n--;
	memset (&c->layers[c->n], 0, sizeof (Layer));
	c->soils[c->n] = 0;
}

/* Lays @mass, @thickness high, on a layer that is there. */
static void
thicken (Layer  *layer,
         gint64  mass,
         gdouble thickness,
         gdouble borne)
{
	const gdouble all = (gdouble) layer->mass + (gdouble) mass;

	/* what is new on it has not borne what lies below it has */
	layer->borne = (gfloat) ((layer->borne * (gdouble) layer->mass + borne * (gdouble) mass) / all);
	layer->thickness = (gfloat) (layer->thickness + thickness);
	layer->mass += mass;
}

/* Whether a layer is nearer to how it lies when it was dug than to how it was by nature */
static gboolean
is_loose (const LrgGround *self,
          const Column    *c,
          guint            which)
{
	const LrgGroundSoil *soil = &self->soils[c->soils[which]];
	const Layer         *layer = &c->layers[which];

	return (gdouble) layer->mass / (MG * self->area * layer->thickness) < 0.5 * (soil->loose + soil->density);
}

/* Makes room for one more layer: of two layers of the same soil the upper one goes to the
 * lower.  Returns whether there is room.
 *
 * Loose soil only goes down past loose soil.  Below firm soil it would lift that, which then
 * stands as a wall where a heap has to run out. */
static gboolean
make_room (const LrgGround *self,
           Column          *c)
{
	guint i;
	guint k;

	if (c->n < LAYERS)
		return TRUE;
	for (i = c->n; i-- > 1u && is_loose (self, c, i);)
		for (k = i; k-- > 0u && is_loose (self, c, k);)
			if (c->soils[i] == c->soils[k])
			{
				thicken (&c->layers[k], c->layers[i].mass, c->layers[i].thickness, c->layers[i].borne);
				drop_layer (c, i);
				return TRUE;
			}
	if (is_loose (self, c, c->n - 1u))
		return FALSE;
	for (i = c->n; i-- > 1u;)
		for (k = i; k-- > 0u;)
			if (c->soils[i] == c->soils[k])
			{
				thicken (&c->layers[k], c->layers[i].mass, c->layers[i].thickness, c->layers[i].borne);
				drop_layer (c, i);
				return TRUE;
			}
	return FALSE;
}

/* Lets @mass of a soil fall on a column, loose.  The books of what is present are the
 * caller's, but for soil that is mixed into another. */
static void
put (LrgGround *self,
     Column    *c,
     guint      soil,
     gint64     mass)
{
	const gdouble thickness = (gdouble) mass / (MG * self->area * self->soils[soil].loose);
	gboolean      room;

	if (mass <= 0)
		return;
	/* Loose soil on firm soil of its kind is a layer of its own: it slides and gives as what
	 * it is, not as the mean of both, which would stand like a wall. */
	if (c->n > 0 && c->soils[c->n - 1u] == soil && is_loose (self, c, c->n - 1u))
	{
		thicken (&c->layers[c->n - 1u], mass, thickness, 0.0);
		return;
	}
	room = make_room (self, c);
	/* without room, or when making room brought loose soil of its kind to the top */
	if (c->n > 0 && c->soils[c->n - 1u] == soil && (!room || is_loose (self, c, c->n - 1u)))
	{
		thicken (&c->layers[c->n - 1u], mass, thickness, 0.0);
		return;
	}
	if (!room)
	{
		Layer      *layer = &c->layers[c->n - 1u];
		const guint top = c->soils[c->n - 1u];

		/* it is mixed with the one on top, and is then what most of it is */
		if (layer->mass < mass)
		{
			self->books[top].taken += layer->mass;
			self->books[top].present -= layer->mass;
			self->books[soil].added += layer->mass;
			self->books[soil].present += layer->mass;
			c->soils[c->n - 1u] = (guint8) soil;
			layer->thickness = (gfloat) ((gdouble) layer->mass / (MG * self->area * self->soils[soil].loose));
			thicken (layer, mass, thickness, 0.0);
		}
		else
		{
			self->books[soil].taken += mass;
			self->books[soil].present -= mass;
			self->books[top].added += mass;
			self->books[top].present += mass;
			/* as loose as that lies: denser, the mixture would count as half firm */
			thicken (layer, mass, (gdouble) mass / (MG * self->area * self->soils[top].loose), 0.0);
		}
		return;
	}
	c->soils[c->n] = (guint8) soil;
	c->layers[c->n].mass = mass;
	c->layers[c->n].thickness = (gfloat) thickness;
	c->layers[c->n].borne = 0.0f;
	c->n++;
}

/* Takes @mass off a layer, which stays as dense as it is. */
static void
take (Column *c,
      guint   which,
      gint64  mass)
{
	Layer *layer = &c->layers[which];

	if (mass >= layer->mass)
	{
		drop_layer (c, which);
		return;
	}
	layer->thickness = (gfloat) (layer->thickness * ((gdouble) (layer->mass - mass) / (gdouble) layer->mass));
	layer->mass -= mass;
	if (!(layer->thickness > 0.0f))
		layer->thickness = G_MINFLOAT;
}

/* ==== the object ==== */

static void
forget (LrgGround *self)
{
	g_ptr_array_set_size (self->tiles, 0);
	self->last = NULL;
	memset (self->books, 0, sizeof self->books);
	if (self->weather != NULL)
		_lrg_ground_weather_forget (self);
	self->revision++;
}

static void
lrg_ground_finalize (GObject *object)
{
	LrgGround *self = LRG_GROUND (object);

	if (self->func_destroy != NULL)
		self->func_destroy (self->func_data);
	g_ptr_array_unref (self->tiles);
	g_array_unref (self->leaves);
	g_array_unref (self->comes);
	g_clear_object (&self->shape);
	_lrg_ground_weather_free (self);
	G_OBJECT_CLASS (lrg_ground_parent_class)->finalize (object);
}

static void
lrg_ground_class_init (LrgGroundClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_ground_finalize;
}

static void
lrg_ground_init (LrgGround *self)
{
	self->cell = 0.1;
	self->area = 0.01;
	self->gravity = 9.80665;
	self->tiles = g_ptr_array_new_with_free_func (_lrg_ground_weather_free_tile);
	self->leaves = g_array_new (FALSE, FALSE, sizeof (Flow));
	self->comes = g_array_new (FALSE, FALSE, sizeof (Flow));
}

LrgGround *
lrg_ground_new (gdouble cell)
{
	LrgGround *self = g_object_new (LRG_TYPE_GROUND, NULL);

	self->cell = cell >= 0.005 ? MIN (cell, 2.0) : 0.005;
	self->area = self->cell * self->cell;
	return self;
}

gdouble
lrg_ground_get_cell (LrgGround *self)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), 0.0);
	return self->cell;
}

gboolean
lrg_ground_add_soil (LrgGround            *self,
                     const LrgGroundSoil  *soil,
                     guint                *out_index,
                     GError              **error)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	g_return_val_if_fail (soil != NULL, FALSE);
	if (!lrg_ground_soil_check (soil, error))
		return FALSE;
	if (self->n_soils >= SOILS)
	{
		g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_FULL, "There are %u soils already", SOILS);
		return FALSE;
	}
	self->soils[self->n_soils] = *soil;
	self->rubs[self->n_soils] = lrg_det_tan (soil->angle);
	self->stands[self->n_soils] = lrg_det_tan (0.25 * G_PI + 0.5 * soil->angle);
	if (out_index != NULL)
		*out_index = self->n_soils;
	self->n_soils++;
	return TRUE;
}

guint
lrg_ground_get_n_soils (LrgGround *self)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), 0);
	return self->n_soils;
}

gboolean
lrg_ground_get_soil (LrgGround     *self,
                     guint          index,
                     LrgGroundSoil *out)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (index >= self->n_soils)
		return FALSE;
	*out = self->soils[index];
	return TRUE;
}

void
lrg_ground_set_cover_func (LrgGround          *self,
                           LrgGroundCoverFunc  func,
                           gpointer            user_data,
                           GDestroyNotify      destroy)
{
	g_return_if_fail (LRG_IS_GROUND (self));
	if (self->func_destroy != NULL)
		self->func_destroy (self->func_data);
	self->func = func;
	self->func_data = user_data;
	self->func_destroy = destroy;
	forget (self);
}

void
lrg_ground_set_gravity (LrgGround *self,
                        gdouble    gravity)
{
	g_return_if_fail (LRG_IS_GROUND (self));
	self->gravity = gravity >= 0.0 ? MIN (gravity, 1e4) : 0.0;
}

/* ==== looking at it ==== */

gdouble
lrg_ground_get_height (LrgGround *self,
                       gdouble    x,
                       gdouble    z)
{
	Column  spare;
	gdouble u;
	gdouble v;
	gdouble h[4];
	gint    i;
	gint    k;

	g_return_val_if_fail (LRG_IS_GROUND (self), 0.0);
	x = (x >= -FARTHEST ? MIN (x, FARTHEST) : -FARTHEST) / self->cell;
	z = (z >= -FARTHEST ? MIN (z, FARTHEST) : -FARTHEST) / self->cell;
	i = (gint) floor (x);
	k = (gint) floor (z);
	u = x - i;
	v = z - k;
	h[0] = top_of (see_column (self, i, k, &spare));
	h[1] = top_of (see_column (self, i + 1, k, &spare));
	h[2] = top_of (see_column (self, i, k + 1, &spare));
	h[3] = top_of (see_column (self, i + 1, k + 1, &spare));
	return (h[0] * (1.0 - u) + h[1] * u) * (1.0 - v) + (h[2] * (1.0 - u) + h[3] * u) * v;
}

gdouble
lrg_ground_get_floor (LrgGround *self,
                      gdouble    x,
                      gdouble    z)
{
	Column spare;

	g_return_val_if_fail (LRG_IS_GROUND (self), 0.0);
	return see_column (self, nearest (self, x), nearest (self, z), &spare)->floor;
}

guint
lrg_ground_get_layers (LrgGround      *self,
                       gdouble         x,
                       gdouble         z,
                       LrgGroundLayer *layers)
{
	Column        spare;
	const Column *c;
	guint         i;

	g_return_val_if_fail (LRG_IS_GROUND (self), 0);
	g_return_val_if_fail (layers != NULL, 0);
	c = see_column (self, nearest (self, x), nearest (self, z), &spare);
	memset (layers, 0, LAYERS * sizeof *layers);
	for (i = 0; i < c->n; i++)
	{
		layers[i].soil = c->soils[i];
		layers[i].thickness = c->layers[i].thickness;
		layers[i].mass = (gdouble) c->layers[i].mass / (MG * self->area);
		layers[i].density = layers[i].mass / layers[i].thickness;
		layers[i].borne = c->layers[i].borne;
	}
	return c->n;
}

/* The uppermost layer below @n that is more than a film.  Wheels that slip throw some
 * hundredths of a millimetre of gravel over snow: that is there, and nobody sees it.  Where
 * all are films it is the upper one. */
static guint
find_seen (const Column *c,
           guint         n)
{
	guint i;

	for (i = n; i-- > 0u;)
		if (c->layers[i].thickness >= LRG_GROUND_FILM)
			return i;
	return n - 1u;
}

void
_lrg_ground_read (LrgGround     *self,
                  gint           column,
                  gint           row,
                  guint          n_x,
                  guint          n_z,
                  LrgGroundCell *cells)
{
	guint i;
	guint k;

	for (k = 0; k < n_z; k++)
	{
		const gint  z = row + (gint) k;
		const gint  tz = floor_div (z, TILE);
		const Tile *tile = NULL;

		for (i = 0; i < n_x; i++)
		{
			const gint     x = column + (gint) i;
			const gint     tx = floor_div (x, TILE);
			LrgGroundCell *cell = &cells[k * n_x + i];
			Column         spare;
			const Column  *c = &spare;

			/* the same one for all of its columns */
			if (i == 0 || x == tx * TILE)
				tile = find_tile (self, tx, tz);
			memset (cell, 0, sizeof *cell);
			if (tile != NULL)
			{
				c = &tile->columns[(z - tz * TILE) * TILE + (x - tx * TILE)];
				cell->touched = (tile->touched[z - tz * TILE] >> (x - tx * TILE)) & 1u;
				if (tile->shown != NULL && ((tile->shown[z - tz * TILE] >> (x - tx * TILE)) & 1u) != 0)
					cell->touched |= 2u;
			}
			else
				make_column (self, x, z, &spare, NULL);
			cell->height = (gfloat) top_of (c);
			cell->natural = c->natural;
			cell->soil = cell->below = G_MAXUINT8;
			if (c->n > 0)
			{
				guint        at = find_seen (c, c->n);
				const Layer *top = &c->layers[at];

				cell->soil = c->soils[at];
				cell->thickness = top->thickness;
				cell->density = (gfloat) ((gdouble) top->mass / (MG * self->area * top->thickness));
				if (at > 0)
					cell->below = c->soils[find_seen (c, at)];
			}
		}
	}
}

guint
_lrg_ground_get_revision (LrgGround *self)
{
	return self->revision;
}

/* ==== standing on it ==== */

typedef LrgGroundPrint Print;

/* How far outside of the print a column is, m; below 0: within */
static gdouble
beside (const LrgGround *self,
        const Print     *print,
        gint             x,
        gint             z)
{
	const gdouble dx = x * self->cell - print->x;
	const gdouble dz = z * self->cell - print->z;
	const gdouble u = fabs (dx * print->c + dz * print->s) - print->half[0];
	const gdouble v = fabs (dz * print->c - dx * print->s) - print->half[1];

	return u > 0.0 && v > 0.0 ? sqrt (u * u + v * v) : MAX (u, v);
}

/* The part of a cell that is on the inner side of a line, whose middle is @in cells inside of
 * it.  @c, @s: which way the line looks */
static gdouble
part_inside (gdouble in,
             gdouble c,
             gdouble s)
{
	const gdouble big = MAX (fabs (c), fabs (s));
	const gdouble small = MIN (fabs (c), fabs (s));
	const gdouble far = fabs (in);
	const gdouble left = 0.5 * (big + small) - far;
	gdouble       part;

	/* a cell whose side lies on the line is all in or all out, whatever rounding says */
	if (left <= 1e-6)
		return in > 0.0 ? 1.0 : 0.0;
	/* a corner is cut off, or a side */
	part = far > 0.5 * (big - small) ? 1.0 - left * left / (2.0 * big * small) : 0.5 + far / big;
	return in > 0.0 ? part : 1.0 - part;
}

/* The part of a cell that lies in a print, along it and across it; both together are the part
 * of its area, but at a corner of a print that is turned only about */
static void
find_cover (const LrgGround *self,
            const Print     *print,
            gint             x,
            gint             z,
            gdouble         *along,
            gdouble         *across)
{
	const gdouble dx = x * self->cell - print->x;
	const gdouble dz = z * self->cell - print->z;
	const gdouble u = fabs (dx * print->c + dz * print->s);
	const gdouble v = fabs (dz * print->c - dx * print->s);

	*along = part_inside ((print->half[0] - u) / self->cell, print->c, print->s) + part_inside ((print->half[0] + u) / self->cell, print->c, print->s) - 1.0;
	*across = part_inside ((print->half[1] - v) / self->cell, print->c, print->s) + part_inside ((print->half[1] + v) / self->cell, print->c, print->s) - 1.0;
	*along = MAX (*along, 0.0);
	*across = MAX (*across, 0.0);
}

/* As if all of a layer went down by this part of the way, when only @share of its area goes
 * all of it.  @thick: m before it bore anything; @deep: m that it would sink without end */
static gdouble
part_of_way (gdouble share,
             gdouble thick,
             gdouble deep)
{
	return share * thick / (thick + (1.0 - share) * deep);
}

/* lrg_det_pow() for a base above 0; the same bits, whether it was known or not */
static gdouble
find_power (LrgGround *self,
            gdouble    base,
            gdouble    exponent)
{
	const gfloat narrow = (gfloat) base;
	guint32      bits;
	Known       *is;

	memcpy (&bits, &narrow, sizeof bits);
	is = &self->known[(bits * 2654435761u) >> 24];
	if (is->base != base || is->exponent != exponent)
	{
		is->base = base;
		is->exponent = exponent;
		is->power = lrg_det_pow (base, exponent);
	}
	return is->power;
}

/* As lrg_ground_soil_get_sinkage() */
static gdouble
find_sinkage (LrgGround           *self,
              const LrgGroundSoil *soil,
              gdouble              width,
              gdouble              pressure)
{
	const gdouble stiffness = soil->k_c / MAX (width, 1e-3) + soil->k_phi;

	return pressure > 0.0 ? MIN (find_power (self, MIN (pressure / stiffness, 1e6), 1.0 / soil->n), 1e6) : 0.0;
}

/* Lays @masses down over columns by their shares, to the milligram */
static void
spread (LrgGround    *self,
        const GArray *flows,
        const gint64 *masses,
        gdouble       shares)
{
	guint i;
	guint k;

	for (i = 0; i < SOILS; i++)
	{
		gint64 left = masses[i];

		for (k = 0; k < flows->len && left > 0; k++)
		{
			const Flow *to = &g_array_index (flows, Flow, k);
			/* a flow's mass is its share here, in millionths */
			gint64      mass = k + 1u == flows->len ? left : MIN ((gint64) ((gdouble) masses[i] * (gdouble) to->mass / shares), left);

			if (mass <= 0)
				continue;
			put (self, need_column (self, to->x, to->z), i, mass);
			touch (self, to->x, to->z);
			left -= mass;
		}
	}
}

/* Puts @mass of a soil into a layer of it that lies below another soil, which it lifts.
 * Returns whether there is one. */
static gboolean
put_below (LrgGround *self,
           Column    *c,
           guint      soil,
           gint64     mass)
{
	guint i;

	for (i = c->n; i-- > 0u;)
		if (c->soils[i] == soil)
		{
			Layer *layer = &c->layers[i];

			/* as dense as it is there */
			thicken (layer, mass, layer->thickness * ((gdouble) mass / (gdouble) layer->mass), layer->borne);
			return TRUE;
		}
	return FALSE;
}

/* Lays what a print pushed out round it: what came from the top first, what came from below
 * on it, and what stayed below its cover into the same layer there. */
static void
spread_pushed (LrgGround    *self,
               const GArray *flows,
               Pushed       *pushed,
               gdouble       shares)
{
	gboolean done[SOILS] = { FALSE };
	guint    n;
	guint    i;
	guint    k;

	if (pushed->all == 0)
		return;
	for (i = 0; i < SOILS; i++)
	{
		gint64 left = pushed->below[i];

		for (k = 0; k < flows->len && left > 0; k++)
		{
			const Flow  *to = &g_array_index (flows, Flow, k);
			const gint64 mass = MIN ((gint64) ((gdouble) pushed->below[i] * (gdouble) to->mass / shares), left);

			if (mass <= 0 || !put_below (self, need_column (self, to->x, to->z), i, mass))
				continue;
			touch (self, to->x, to->z);
			left -= mass;
		}
		/* where there is no such layer it has to come up; and what rounding has left */
		pushed->aside[i] += left;
	}
	for (n = 0; n < SOILS; n++)
	{
		gint64 masses[SOILS] = { 0 };
		guint  next = SOILS;

		for (i = 0; i < SOILS; i++)
			if (!done[i] && pushed->aside[i] > 0 && (next == SOILS || pushed->depth[i] < pushed->depth[next]))
				next = i;
		if (next == SOILS)
			break;
		done[next] = TRUE;
		masses[next] = pushed->aside[next];
		spread (self, flows, masses, shares);
	}
}

/* Presses a column with @pressure over a print, of which @along times @across is under it;
 * @pushed: gets what goes out sideways, or NULL to only ask; @changed: set when the column is
 * another now, also when it only has borne more; @work: gets J/m2, or NULL.  Returns m that its top goes down.
 *
 * A layer with another soil on it is pressed too, but nothing of it can get out: it packs
 * until it is at its tightest, and what is left then goes aside below its cover. */
static gdouble
sink (LrgGround   *self,
      Column      *c,
      const Print *print,
      gdouble      pressure,
      gdouble      along,
      gdouble      across,
      Pushed      *pushed,
      gboolean    *changed,
      gdouble     *work)
{
	const gdouble share = along * across;
	gdouble above = 0.0;            /* m of soil that the load has spread through */
	gdouble under = 0.0;            /* m of that which are ground and not snow */
	gdouble cover = 0.0;            /* m of it that are another soil than the layer */
	const gboolean weathered = IS_WEATHERED (c);
	gdouble went = 0.0;
	guint   i;

	for (i = c->n; i-- > 0u;)
	{
		Layer               *layer = &c->layers[i];
		const LrgGroundSoil *soil = &self->soils[c->soils[i]];
		/* it spreads by one in two on each side */
		const gdouble        long_x = 2.0 * print->half[0] + above;
		const gdouble        long_z = 2.0 * print->half[1] + above;
		gdouble              p = pressure * 4.0 * print->half[0] * print->half[1] / (long_x * long_z);
		const gdouble        now = layer->thickness;
		const gdouble        width = MIN (long_x, long_z);
		gdouble              then = now;
		gdouble              bears;      /* what it will have borne */
		gdouble              was = 0.0;
		gdouble              deep = 0.0;
		gboolean             gives = FALSE;

		if (i + 1u < c->n && c->soils[i] != c->soils[i + 1u])
			cover = above;
		/* What lies loose at the rim on soil that the print has pressed already lies beside
		 * the print: it is not pressed over and over. */
		if (share < 1.0 && i > 0 && is_loose (self, c, i) &&
		    c->layers[i - 1u].borne * ENOUGH * ENOUGH >= p * find_power (self, share, self->soils[c->soils[i - 1u]].n))
			;
		else if (weathered && p > 0.0)
		{
			/* What it has borne is kept as the way that it went, told in the strength that
			 * it has by nature: so ground that got wet gives again. */
			was = lrg_ground_soil_get_sinkage (soil, width, layer->borne);
			deep = _lrg_ground_weather_get_sinkage (self, c, i, under, width, long_x * long_z, p);
			gives = deep > was * (1.0 + 1e-6) + 1e-9;
		}
		/* At the rim a little more is not worth the work: nobody sees it. */
		else if (p > layer->borne && (share >= 1.0 || p * find_power (self, share, soil->n) > layer->borne * ENOUGH))
		{
			was = find_sinkage (self, soil, width, layer->borne);
			deep = find_sinkage (self, soil, width, p);
			gives = TRUE;
		}
		if (gives)
		{
			/* how thick it was before it bore anything: now = h h / (h + was) */
			const gdouble h = 0.5 * (now + sqrt (now * now + 4.0 * now * was));
			gdouble       rim = 1.0;

			if (share < 1.0)
			{
				const gdouble part = part_of_way (share, h, deep);

				if (part * deep <= was * ENOUGH)
				{
					if (weathered && !_lrg_ground_weather_is_snow (self, c->soils[i]))
						under += now;
					above += now;
					continue;
				}
				/* What is under it bears all of the pressure.  Along the way the rest comes
				 * under it later. */
				if (work != NULL && across < 1.0)
					rim = find_power (self, part_of_way (across, h, deep), -soil->n);
				p *= find_power (self, part, soil->n);
				deep *= part;
			}
			bears = p;
			if (weathered && pushed != NULL)
				bears = MIN ((soil->k_c / MAX (width, 1e-3) + soil->k_phi) * lrg_det_pow (deep, soil->n), 1e30);
			then = MIN (h * h / (h + deep), now);
			/* the mean of k z^n over the way, for the way that it is */
			if (work != NULL && weathered)
			{
				const gdouble part = was / deep;

				*work += rim * (now - then) * p * (1.0 - part * lrg_det_pow (part, soil->n)) / ((soil->n + 1.0) * (1.0 - part));
			}
			else if (work != NULL && deep > was)
				*work += rim * (now - then) * (p * deep - layer->borne * was) / ((soil->n + 1.0) * (deep - was));
			if (pushed != NULL)
			{
				const gdouble most = then * self->area * soil->tightest * MG;
				const gdouble open = MAX (1.0 - cover / COVERS, 0.0);
				gdouble       stays = (gdouble) layer->mass * (1.0 - open * (1.0 - soil->packs) * (now - then) / now);
				gint64        goes;
				gint64        up;

				stays = MIN (stays, most);
				goes = CLAMP (layer->mass - (gint64) stays, 0, layer->mass);
				up = open >= 1.0 ? goes : (gint64) ((gdouble) goes * open);
				*changed = TRUE;
				pushed->aside[c->soils[i]] += up;
				pushed->below[c->soils[i]] += goes - up;
				pushed->depth[c->soils[i]] = MAX (pushed->depth[c->soils[i]], above);
				pushed->all += goes;
				layer->borne = (gfloat) bears;
				layer->thickness = (gfloat) then;
				layer->mass -= goes;
				if (layer->mass <= 0 || !(layer->thickness > 0.0f))
				{
					/* nothing is left between what presses and what lies below */
					pushed->aside[c->soils[i]] += layer->mass;
					pushed->all += layer->mass;
					then = 0.0;
					drop_layer (c, i);
				}
			}
			went += now - then;
		}
		if (weathered && !_lrg_ground_weather_is_snow (self, c->n > i ? c->soils[i] : G_MAXUINT))
			under += then;
		above += then;
	}
	return went;
}

/* A column under a shape */
typedef struct
{
	gint    x;
	gint    z;
	gdouble share;          /* of it that is under the shape */
	gdouble gap;            /* m that the shape has to go down until it touches */
	gdouble now;            /* m of its uppermost layer, */
	gdouble whole;          /* and before it bore anything */
	gdouble stiffness;
	gdouble n;
	gdouble borne;
} Below;

/* What a column bears when the shape has gone @by into it, Pa */
static gdouble
find_bearing (LrgGround   *self,
              const Below *one,
              gdouble      by)
{
	gdouble then;

	if (!(by > 0.0) || !(one->now > 0.0))
		return 0.0;
	then = MAX (one->now - by, 0.02 * one->now);
	return MAX (one->stiffness * find_power (self, one->whole * one->whole / then - one->whole, one->n), one->borne);
}

/* How far each place of @map is from the nearest 0 in it, in fifths of a column, there and
 * back over it (a chamfer of 5 and 7); 255 is far. */
static void
find_near (guint8 *map,
           gint    wide,
           gint    deep)
{
	gint x;
	gint z;
	gint pass;

	for (pass = 0; pass < 2; pass++)
		for (z = 0; z < deep; z++)
			for (x = 0; x < wide; x++)
			{
				const gint step = pass == 0 ? -1 : 1;
				const gint a = pass == 0 ? x : wide - 1 - x;
				const gint b = pass == 0 ? z : deep - 1 - z;
				guint8    *at = &map[b * wide + a];
				gint       near = *at;

				if (x > 0)
					near = MIN (near, at[step] + 5);
				if (z > 0)
					near = MIN (near, at[step * wide] + 5);
				if (x > 0 && z > 0)
					near = MIN (near, at[step * wide + step] + 7);
				if (x < wide - 1 && z > 0)
					near = MIN (near, at[step * wide - step] + 7);
				*at = (guint8) near;
			}
}

/* What all columns bear when the shape is @by below where it touched; @enough: no more is of
 * interest */
static gdouble
bear_all (LrgGround    *self,
          const GArray *below,
          gdouble       by,
          gdouble       enough)
{
	gdouble bears = 0.0;
	guint   i;

	for (i = 0; i < below->len && bears < enough; i++)
	{
		const Below *one = &g_array_index (below, Below, i);

		/* the firm floor bears anything */
		if (by > one->gap)
			bears += one->now > 0.0 ? one->share * self->area * find_bearing (self, one, by - one->gap) : enough;
	}
	return MIN (bears, enough);
}

#define GUESS_KINDS (4u)        /* soils that a guess tells apart, */
#define GUESS_NODES (256u)      /* places at which the curve of each is worked out, */
#define GUESS_OVER  (4.0)       /* and to how many times the mean pressure */

/* What one soil bears by how far something went into it */
typedef struct
{
	gdouble stiffness;
	gdouble n;
	gdouble far;                            /* m, where the table ends */
	gdouble bears[GUESS_NODES + 1u];        /* Pa, at the squares of i / GUESS_NODES */
} Curve;

/* find_bearing(), read off a curve */
static inline gdouble
read_bearing (LrgGround   *self,
              const Curve *curve,
              const Below *one,
              gdouble      by)
{
	const gdouble then = MAX (one->now - by, 0.02 * one->now);
	const gdouble way = one->whole * one->whole / then - one->whole;
	gdouble       at;
	guint         node;

	if (!(way < curve->far))
		return find_bearing (self, one, by);
	if (!(way > 0.0))
		return one->borne;
	at = sqrt (way / curve->far) * GUESS_NODES;
	node = MIN ((guint) at, GUESS_NODES - 1u);
	/* straight between two places */
	at = (at * at - (gdouble) node * node) / (2.0 * node + 1.0);
	return MAX (curve->bears[node] + at * (curve->bears[node + 1u] - curve->bears[node]), one->borne);
}

/* About how far a shape goes down until the columns bear @force, or 0 when they are of too
 * many soils.  The power of each column at each look is what such a search costs, and it is the
 * same curve for all columns of a soil: it is worked out at some places, closer where it
 * begins, and read off between them. */
static gdouble
guess_way (LrgGround    *self,
           const GArray *below,
           gdouble       most,
           gdouble       force)
{
	Curve              curves[GUESS_KINDS];
	g_autofree guint8 *kind = g_new (guint8, below->len);
	const gdouble      pressure = GUESS_OVER * force / (self->area * below->len);
	gdouble            least = 0.0;
	guint              n = 0;
	guint              pass;
	guint              i;
	guint              k;

	for (i = 0; i < below->len; i++)
	{
		const Below *one = &g_array_index (below, Below, i);

		kind[i] = 0;
		if (!(one->now > 0.0))
			continue;
		for (k = 0; k < n; k++)
			if (curves[k].stiffness == one->stiffness && curves[k].n == one->n)
				break;
		kind[i] = (guint8) k;
		if (k < n)
			continue;
		if (n == GUESS_KINDS || !(one->stiffness > 0.0) || !(one->n > 0.0))
			return 0.0;
		curves[k].stiffness = one->stiffness;
		curves[k].n = one->n;
		curves[k].far = find_power (self, pressure / one->stiffness, 1.0 / one->n);
		if (!(curves[k].far > 0.0) || !isfinite (curves[k].far))
			return 0.0;
		n++;
		for (pass = 0; pass <= GUESS_NODES; pass++)
			curves[k].bears[pass] = one->stiffness * lrg_det_pow (curves[k].far * lrg_det_square ((gdouble) pass / GUESS_NODES), one->n);
	}
	for (pass = 0; pass < 40u && most - least > 1e-6; pass++)
	{
		const gdouble by = 0.5 * (least + most);
		gdouble       bears = 0.0;

		for (i = 0; i < below->len && bears < force; i++)
		{
			const Below *one = &g_array_index (below, Below, i);

			if (by > one->gap)
				bears += one->now > 0.0 ? one->share * self->area * read_bearing (self, &curves[kind[i]], one, by - one->gap) : force;
		}
		if (bears < force)
			least = by;
		else
			most = by;
	}
	return 0.5 * (least + most);
}

/* As spread_pushed(), for columns so fine that a milligram of rounding in each of them would be
 * a tower on the last: each gets what is due up to it, less what those before it got. */
static void
spread_evenly (LrgGround    *self,
               const GArray *flows,
               const Pushed *pushed,
               gdouble       shares)
{
	guint i;
	guint k;

	for (i = 0; i < SOILS; i++)
	{
		gdouble due = 0.0;
		gint64  below = 0;
		gint64  aside = 0;

		if (pushed->below[i] + pushed->aside[i] <= 0)
			continue;
		for (k = 0; k < flows->len; k++)
		{
			const Flow   *to = &g_array_index (flows, Flow, k);
			Column       *c = need_column (self, to->x, to->z);
			const gboolean last = k + 1u == flows->len;
			gint64        under;
			gint64        over;

			due += (gdouble) to->mass;
			under = (last ? pushed->below[i] : (gint64) ((gdouble) pushed->below[i] * due / shares)) - below;
			over = (last ? pushed->aside[i] : (gint64) ((gdouble) pushed->aside[i] * due / shares)) - aside;
			below += under;
			aside += over;
			if (under > 0 && !put_below (self, c, i, under))
				over += under;
			if (over > 0)
				put (self, c, i, over);
			if (under > 0 || over > 0)
				touch (self, to->x, to->z);
		}
	}
}

#define SHAPE_RIM   (0.03)      /* m round a shape where what it pushes out comes to lie, */
#define SHAPE_WIDE  (0.08)      /* and when it goes deep, as far as it is deep, to this; guesses */
#define SETTLES     (12u)       /* times that columns even out */
#define SETTLES_TO  (1.7)       /* what holds together stands as steep as that beside a print; a guess */

/* How steep the uppermost layer of a column stands: by its angle, or steeper when it holds
 * together. */
static gdouble
find_steep (LrgGround    *self,
            const Column *c)
{
	const LrgGroundSoil *soil = &self->soils[c->soils[c->n - 1u]];
	const gdouble        rubs = self->rubs[c->soils[c->n - 1u]];

	if (!(self->gravity > 0.0))
		return SETTLES_TO;
	/* m that a cut of it stands (Rankine): some cm are enough for a print */
	return MAX (rubs, MIN (rubs + 4.0 * soil->cohesion / (soil->density * self->gravity) / SHAPE_RIM, SETTLES_TO));
}

/* What a shape has left is ragged: walls of single columns, and lumps beside them.  From a
 * column that stands higher over its neighbour than its soil can, a part goes there, for all
 * of them at once, so that it does not matter which comes first.  Nothing is lost. */
static void
settle (LrgGround  *self,
        const gint *low,
        const gint *high)
{
	static const gint     ways[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	const gint            wide = high[0] - low[0] + 1;
	const gint            deep = high[1] - low[1] + 1;
	g_autofree gdouble   *tops = g_new (gdouble, (gsize) wide * (gsize) deep);
	g_autofree gdouble   *steep = g_new (gdouble, (gsize) wide * (gsize) deep);
	g_autofree gint64    *comes = g_new (gint64, (gsize) wide * (gsize) deep);
	g_autofree Column   **columns = g_new (Column *, (gsize) wide * (gsize) deep);
	g_autofree guint8    *moved = g_new0 (guint8, (gsize) wide * (gsize) deep);
	g_autofree guint8    *looks = g_new (guint8, (gsize) wide * (gsize) deep);
	guint                 pass;
	gint                  x;
	gint                  z;
	guint                 w;

	for (z = 0; z < deep; z++)
		for (x = 0; x < wide; x++)
			columns[z * wide + x] = need_column (self, low[0] + x, low[1] + z);
	/* Nothing goes from a column when neither it nor one beside it is another than the last
	 * time: only those are looked at.  Which soil lies on top stays. */
	memset (looks, 1, (gsize) wide * (gsize) deep);
	for (z = 0; z < wide * deep; z++)
	{
		tops[z] = top_of (columns[z]);
		steep[z] = columns[z]->n > 0 ? find_steep (self, columns[z]) * self->cell : G_MAXDOUBLE;
		comes[z] = 0;
	}
	for (pass = 0; pass < SETTLES; pass++)
	{
		gboolean any = FALSE;

		for (z = 0; z < deep; z++)
			for (x = 0; x < wide; x++)
			{
				const gint    at = z * wide + x;
				Column       *c = columns[at];
				const Layer  *layer;
				gint64        left;

				if (!looks[at] || c->n == 0)
					continue;
				layer = &c->layers[c->n - 1u];
				left = layer->mass / 2;
				for (w = 0; w < 4u; w++)
				{
					const gint a = x + ways[w][0];
					const gint b = z + ways[w][1];
					const gint to = b * wide + a;
					gdouble    over;
					gint64     mass;

					if (a < 0 || b < 0 || a >= wide || b >= deep || columns[to]->n == 0 || columns[to]->soils[columns[to]->n - 1u] != c->soils[c->n - 1u])
						continue;
					/* as steep as it is by nature it stands */
					over = tops[at] - tops[to] - MAX (steep[at], (gdouble) c->natural - columns[to]->natural);
					if (over < 1e-4)
						continue;
					mass = MIN ((gint64) ((gdouble) layer->mass * MIN (0.2 * over / layer->thickness, 1.0)), left);
					if (mass <= 0)
						continue;
					left -= mass;
					comes[at] -= mass;
					comes[to] += mass;
					any = TRUE;
				}
			}
		if (!any)
			break;
		memset (looks, 0, (gsize) wide * (gsize) deep);
		for (z = 0; z < wide * deep; z++)
		{
			Layer *layer;

			if (comes[z] == 0)
				continue;
			/* as dense as it lies there */
			layer = &columns[z]->layers[columns[z]->n - 1u];
			layer->thickness = (gfloat) ((gdouble) layer->thickness * (gdouble) (layer->mass + comes[z]) / (gdouble) layer->mass);
			layer->mass += comes[z];
			moved[z] = 1;
			comes[z] = 0;
			tops[z] = top_of (columns[z]);
			looks[z] = 1;
			if (z % wide > 0)
				looks[z - 1] = 1;
			if (z % wide < wide - 1)
				looks[z + 1] = 1;
			if (z >= wide)
				looks[z - wide] = 1;
			if (z < wide * (deep - 1))
				looks[z + wide] = 1;
		}
	}
	for (z = 0; z < wide * deep; z++)
		if (moved[z])
			touch (self, low[0] + z % wide, low[1] + z / wide);
}


gdouble
lrg_ground_press_shape (LrgGround          *self,
                        gdouble             x,
                        gdouble             z,
                        gdouble             half_x,
                        gdouble             half_z,
                        gdouble             turn,
                        gdouble             tilt,
                        LrgGroundShapeFunc  func,
                        gpointer            user_data,
                        gdouble             force)
{
	g_autoptr(GArray)  below = NULL;
	g_autoptr(GArray)  sides = NULL;
	g_autofree guint8 *under = NULL;
	Pushed             pushed;
	Print              print;
	gdouble            steep;
	gdouble            first = -G_MAXDOUBLE;
	gdouble            least = 0.0;
	gdouble            most;
	gdouble            shares = 0.0;
	gdouble            reach;
	guint              top_soil = G_MAXUINT;
	gint               from[2] = { G_MAXINT, G_MAXINT };
	gint               to[2] = { G_MININT, G_MININT };
	gint               rim;
	gint               low[2];
	gint               high[2];
	gint               wide;
	gint               ix;
	gint               iz;
	guint              i;

	g_return_val_if_fail (LRG_IS_GROUND (self), 0.0);
	g_return_val_if_fail (func != NULL, 0.0);
	if (!(fabs (x) <= FARTHEST) || !(fabs (z) <= FARTHEST) || !(fabs (turn) <= 1e6) || !(fabs (tilt) <= 1.5) || !(half_x > 0.0) || !(half_z > 0.0) || !(force > 0.0))
		return 0.0;
	force = MIN (force, 1e12);
	memset (&pushed, 0, sizeof pushed);
	print.x = x;
	print.z = z;
	print.c = lrg_det_cos (turn);
	print.s = lrg_det_sin (turn);
	print.half[0] = MIN (half_x, 0.25 * WIDEST * self->cell);
	print.half[1] = MIN (half_z, 0.25 * WIDEST * self->cell);
	steep = lrg_det_tan (tilt);
	rim = (gint) CLAMP (ceil (SHAPE_WIDE / self->cell), 1.0, 16.0);
	reach = sqrt (lrg_det_square (print.half[0]) + lrg_det_square (print.half[1])) + rim * self->cell;
	low[0] = nearest (self, x - reach);
	low[1] = nearest (self, z - reach);
	high[0] = nearest (self, x + reach);
	high[1] = nearest (self, z + reach);
	wide = high[0] - low[0] + 1;
	under = g_malloc ((gsize) wide * (gsize) (high[1] - low[1] + 1));
	memset (under, 0xff, (gsize) wide * (gsize) (high[1] - low[1] + 1));
	below = g_array_new (FALSE, FALSE, sizeof (Below));

	for (iz = low[1]; iz <= high[1]; iz++)
		for (ix = low[0]; ix <= high[0]; ix++)
		{
			Below         one = { ix, iz, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
			const Column *c;
			gdouble       sum = 0.0;
			guint         k;
			guint         in = 0;

			/* most of the square round it is not under it, however it is turned */
			if (fabs ((ix * self->cell - x) * print.c + (iz * self->cell - z) * print.s) > half_x + self->cell ||
			    fabs ((iz * self->cell - z) * print.c - (ix * self->cell - x) * print.s) > half_z + self->cell)
				continue;
			/* four looks at each */
			for (k = 0; k < 4u; k++)
			{
				const gdouble dx = (ix + (k % 2u ? 0.25 : -0.25)) * self->cell - x;
				const gdouble dz = (iz + (k / 2u ? 0.25 : -0.25)) * self->cell - z;
				const gdouble along = dx * print.c + dz * print.s;
				const gdouble aside = dz * print.c - dx * print.s;
				gdouble       height = 0.0;

				if (fabs (along) > half_x || fabs (aside) > half_z || !func (along, aside, &height, user_data) || !isfinite (height))
					continue;
				sum += height + along * steep;
				in++;
			}
			if (in == 0)
				continue;
			under[(iz - low[1]) * wide + ix - low[0]] = 0;
			c = need_column (self, ix, iz);
			one.share = 0.25 * in;
			/* how high it would have to stand for the shape to touch it: turned round below */
			one.gap = top_of (c) - sum / in;
			if (c->n > 0)
			{
				const Layer         *layer = &c->layers[c->n - 1u];
				const LrgGroundSoil *soil = &self->soils[c->soils[c->n - 1u]];
				const gdouble        was = find_sinkage (self, soil, 2.0 * print.half[1], layer->borne);

				one.now = layer->thickness;
				one.whole = 0.5 * (one.now + sqrt (one.now * one.now + 4.0 * one.now * was));
				one.stiffness = soil->k_c / MAX (2.0 * print.half[1], 1e-3) + soil->k_phi;
				one.n = soil->n;
				one.borne = layer->borne;
			}
			/* a column that is half under it went half the way: it says nothing of where the
			 * shape touches */
			if (in == 4u)
				first = MAX (first, one.gap);
			if (c->n > 0 && ix == nearest (self, x) && iz == nearest (self, z))
				top_soil = c->soils[c->n - 1u];
			else if (c->n > 0 && top_soil == G_MAXUINT)
				top_soil = c->soils[c->n - 1u];
			g_array_append_val (below, one);
		}
	if (below->len == 0)
		return 0.0;
	for (i = 0; first == -G_MAXDOUBLE && i < below->len; i++)
		first = MAX (first, g_array_index (below, Below, i).gap);
	most = 0.0;
	for (i = 0; i < below->len; i++)
	{
		Below *one = &g_array_index (below, Below, i);

		one->gap = MAX (first - one->gap, 0.0);
		most = MAX (most, one->gap + one->now);
	}
	/* Down until all that it touches bears it: the deeper the more does.  False position,
	 * which halves the end that stays (Illinois), needs a third of the looks that halving
	 * the way does. */
	{
		const gdouble guess = guess_way (self, below, most, force);
		gdouble       under_it = -force;
		gdouble       over_it = G_MAXDOUBLE;
		gint          side = 0;

		/* A guess is good when it bears a little below it and does not a little above: two
		 * looks.  When it is not, the next ones go on from it, each four times as far. */
		if (guess > 0.0)
		{
			gdouble step = 9e-6;
			gdouble by = guess + step;

			while (by > least && by < most)
			{
				const gdouble bears = bear_all (self, below, by, 1e3 * force) - force;

				if (bears < 0.0)
				{
					least = by;
					under_it = bears;
					if (over_it < G_MAXDOUBLE)
						break;
					step *= 4.0;
					by += step;
				}
				else
				{
					most = by;
					over_it = bears;
					if (least > 0.0)
						break;
					by -= by > guess ? 2.0 * step : step;
					step *= 4.0;
				}
			}
		}
		if (over_it == G_MAXDOUBLE)
			over_it = bear_all (self, below, most, 1e3 * force) - force;

		for (i = 0; i < 40u && over_it > 0.0 && most - least > 2e-5; i++)
		{
			gdouble by = i % 3u == 2u ? 0.5 * (least + most) : (least * over_it - most * under_it) / (over_it - under_it);
			gdouble bears;

			by = CLAMP (by, least + 1e-3 * (most - least), most - 1e-3 * (most - least));
			bears = bear_all (self, below, by, 1e3 * force) - force;
			if (bears < 0.0)
			{
				least = by;
				under_it = bears;
				if (side < 0)
					over_it *= 0.5;
				side = -1;
			}
			else
			{
				most = by;
				over_it = bears;
				if (side > 0)
					under_it *= 0.5;
				side = 1;
			}
		}
	}
	for (i = 0; i < below->len; i++)
	{
		const Below *one = &g_array_index (below, Below, i);
		gboolean     changed = FALSE;

		if (most <= one->gap || !(one->now > 0.0))
			continue;
		(void) sink (self, need_column (self, one->x, one->z), &print, find_bearing (self, one, most - one->gap), 1.0, one->share, &pushed, &changed, NULL);
		if (changed)
			touch (self, one->x, one->z);
	}
	if (pushed.all <= 0)
		return most;
	/* Only what lies on top comes up beside something so small; the soil under snow stays
	 * under it. */
	for (i = 0; i < SOILS; i++)
	{
		if (i == top_soil)
			continue;
		pushed.below[i] += pushed.aside[i];
		pushed.aside[i] = 0;
	}
	/* what was pushed out stands up round it, most of it close by */
	rim = (gint) CLAMP (ceil (CLAMP (most, SHAPE_RIM, SHAPE_WIDE) / self->cell), 1.0, 16.0);
	find_near (under, wide, high[1] - low[1] + 1);
	sides = g_array_new (FALSE, FALSE, sizeof (Flow));
	for (iz = low[1]; iz <= high[1]; iz++)
		for (ix = low[0]; ix <= high[0]; ix++)
		{
			/* fifths of a column */
			const gdouble near = 0.2 * under[(iz - low[1]) * wide + ix - low[0]];
			const Flow    side = { ix, iz, 0, (gint64) (1e6 * (1.0 - (near - 0.5) / (rim + 0.5))) };

			if (!(near > 0.0) || near > rim || side.mass <= 0)
				continue;
			shares += (gdouble) side.mass;
			g_array_append_val (sides, side);
		}
	spread_evenly (self, sides, &pushed, shares);
	/* only as far as something came to lie: elsewhere no tile has to be made */
	for (i = 0; i < sides->len; i++)
	{
		const Flow *side = &g_array_index (sides, Flow, i);

		from[0] = MIN (from[0], side->x);
		from[1] = MIN (from[1], side->z);
		to[0] = MAX (to[0], side->x);
		to[1] = MAX (to[1], side->z);
	}
	if (from[0] <= to[0])
		settle (self, from, to);
	return most;
}

gdouble
lrg_ground_press (LrgGround *self,
                  gdouble    x,
                  gdouble    z,
                  gdouble    half_x,
                  gdouble    half_z,
                  gdouble    turn,
                  gdouble    force)
{
	typedef struct { gint x; gint z; gdouble off; gdouble share; gboolean rim; gboolean bears; } Under;
	g_autoptr(GArray) under = NULL;
	g_autoptr(GArray) ring = NULL;
	Pushed  pushed;
	Print   print;
	gdouble pressure;
	gdouble wide;
	gdouble reach;
	gdouble went = 0.0;
	gdouble sum[6] = { 0.0 };
	gdouble shares = 0.0;
	gdouble slope[2];
	gdouble mean;
	gdouble most = 0.0;             /* of a column that is under it */
	gdouble all = 0.0;              /* columns under it */
	gdouble bears;                  /* columns that bear it */
	guint   i;
	guint   pass;
	gint    low[2];
	gint    high[2];
	gint    ix;
	gint    iz;

	g_return_val_if_fail (LRG_IS_GROUND (self), 0.0);
	if (!(fabs (x) <= FARTHEST) || !(fabs (z) <= FARTHEST) || !(fabs (turn) <= 1e6) || !(half_x > 0.0) || !(half_z > 0.0) || !(force > 0.0))
		return 0.0;
	memset (&pushed, 0, sizeof pushed);
	print.x = x;
	print.z = z;
	print.c = lrg_det_cos (turn);
	print.s = lrg_det_sin (turn);
	/* nothing is smaller than a column */
	print.half[0] = CLAMP (half_x, 0.5 * self->cell, 0.25 * WIDEST * self->cell);
	print.half[1] = CLAMP (half_z, 0.5 * self->cell, 0.25 * WIDEST * self->cell);
	pressure = MIN (force, 1e12) / (4.0 * print.half[0] * print.half[1]);
	/* what is pushed out lies as far round it as it is wide */
	wide = MAX (2.0 * MIN (print.half[0], print.half[1]), 1.5 * self->cell);
	reach = sqrt (lrg_det_square (print.half[0]) + lrg_det_square (print.half[1])) + wide + self->cell;
	low[0] = nearest (self, x - reach);
	low[1] = nearest (self, z - reach);
	high[0] = nearest (self, x + reach);
	high[1] = nearest (self, z + reach);
	under = g_array_new (FALSE, FALSE, sizeof (Under));
	ring = g_array_new (FALSE, FALSE, sizeof (Under));
	for (iz = low[1]; iz <= high[1]; iz++)
		for (ix = low[0]; ix <= high[0]; ix++)
		{
			const gdouble d = beside (self, &print, ix, iz);
			Under         one = { ix, iz, 0.0, 0.0, FALSE, TRUE };
			gdouble       along;
			gdouble       across;

			if (d >= wide + 0.5 * self->cell)
				continue;
			find_cover (self, &print, ix, iz, &along, &across);
			one.share = along * across;
			if (one.share > 0.0)
			{
				most = MAX (most, one.share);
				all += one.share;
				g_array_append_val (under, one);
			}
			if (one.share < 1.0)
			{
				/* most right beside it, and at the rim on what is not under it */
				one.share = (1.0 - one.share) * (1.0 - MAX (d - 0.5 * self->cell, 0.0) / wide);
				g_array_append_val (ring, one);
			}
		}

	/* What presses lies along the ground: how far each column stands out of the plane
	 * through all of them.  How high a column at the rim is says little about the part of
	 * it that is under the print, so those with all of it under count, or with most. */
	for (i = 0; i < under->len; i++)
	{
		Under        *one = &g_array_index (under, Under, i);
		const gdouble dx = one->x * self->cell - x;
		const gdouble dz = one->z * self->cell - z;

		one->off = top_of (need_column (self, one->x, one->z));
		one->rim = one->share < (most >= 1.0 ? 1.0 : 0.5 * most);
		if (one->rim)
			continue;
		sum[0] += one->share * one->off;
		sum[1] += one->share * dx;
		sum[2] += one->share * dz;
		sum[3] += one->share;
	}
	for (i = 0; i < 3u; i++)
		sum[i] /= sum[3];
	{
		gdouble xx = 0.0, zz = 0.0, xz = 0.0, xh = 0.0, zh = 0.0, det;

		for (i = 0; i < under->len; i++)
		{
			const Under  *one = &g_array_index (under, Under, i);
			const gdouble dx = one->x * self->cell - x - sum[1];
			const gdouble dz = one->z * self->cell - z - sum[2];

			if (one->rim)
				continue;
			xx += one->share * dx * dx;
			zz += one->share * dz * dz;
			xz += one->share * dx * dz;
			xh += one->share * dx * (one->off - sum[0]);
			zh += one->share * dz * (one->off - sum[0]);
		}
		det = xx * zz - xz * xz;
		if (det > 1e-6 * self->area * self->area)
		{
			slope[0] = (xh * zz - zh * xz) / det;
			slope[1] = (zh * xx - xh * xz) / det;
		}
		else
		{
			/* they are in one line */
			slope[0] = xx + zz > 0.0 ? xh / (xx + zz) : 0.0;
			slope[1] = xx + zz > 0.0 ? zh / (xx + zz) : 0.0;
		}
	}
	for (i = 0; i < under->len; i++)
	{
		Under *one = &g_array_index (under, Under, i);

		one->off -= sum[0] + slope[0] * (one->x * self->cell - x - sum[1]) + slope[1] * (one->z * self->cell - z - sum[2]);
		/* what stands higher there stands beside it */
		if (one->rim)
			one->off = MIN (one->off, 0.0);
	}
	/* Columns that it does not come down to bear nothing; the others bear more. */
	bears = all;
	for (pass = 0; pass < 3u; pass++)
	{
		const gdouble p = pressure * all / bears;
		gdouble       still = 0.0;
		gboolean      fewer = FALSE;

		mean = 0.0;
		for (i = 0; i < under->len; i++)
		{
			const Under *one = &g_array_index (under, Under, i);

			if (one->bears)
				mean += one->share * (one->off - sink (self, need_column (self, one->x, one->z), &print, p, 1.0, 1.0, NULL, NULL, NULL));
		}
		mean /= bears;
		for (i = 0; i < under->len; i++)
		{
			Under *one = &g_array_index (under, Under, i);

			if (!one->bears)
				continue;
			if (one->off >= mean - 1e-9)
				still += one->share;
			else
			{
				one->bears = FALSE;
				fewer = TRUE;
			}
		}
		if (!fewer || !(still > 0.0))
			break;
		bears = still;
	}
	bears = 0.0;
	for (i = 0; i < under->len; i++)
		bears += g_array_index (under, Under, i).bears ? g_array_index (under, Under, i).share : 0.0;
	if (!(bears > 0.0))
		return 0.0;
	pressure *= all / bears;
	mean = 0.0;
	for (i = 0; i < under->len; i++)
	{
		const Under *one = &g_array_index (under, Under, i);
		gboolean     changed = FALSE;
		gdouble      by;

		if (!one->bears)
			continue;
		by = sink (self, need_column (self, one->x, one->z), &print, pressure, 1.0, one->share, &pushed, &changed, NULL);
		if (changed)
			touch (self, one->x, one->z);
		/* how deep it went is seen where all of a column went */
		if (!one->rim)
		{
			went += by;
			mean += one->share;
		}
	}
	{
		g_autoptr(GArray) sides = g_array_new (FALSE, FALSE, sizeof (Flow));

		shares = 0.0;
		for (i = 0; i < ring->len; i++)
		{
			const Under *one = &g_array_index (ring, Under, i);
			const Flow   side = { one->x, one->z, 0, (gint64) (1e6 * one->share) };

			if (side.mass <= 0)
				continue;
			shares += (gdouble) side.mass;
			g_array_append_val (sides, side);
		}
		spread_pushed (self, sides, &pushed, shares);
	}
	return mean > 0.0 ? went / mean : 0.0;
}

/* ==== for wheels and tools ==== */

gdouble
_lrg_ground_get_pressed (LrgGround            *self,
                         gdouble               x,
                         gdouble               z,
                         const LrgGroundPrint *foot,
                         gdouble               pressure)
{
	gdouble h[4];
	gdouble u;
	gdouble v;
	gint    i;
	gint    k;
	guint   w;

	x = (x >= -FARTHEST ? MIN (x, FARTHEST) : -FARTHEST) / self->cell;
	z = (z >= -FARTHEST ? MIN (z, FARTHEST) : -FARTHEST) / self->cell;
	i = (gint) floor (x);
	k = (gint) floor (z);
	u = x - i;
	v = z - k;
	for (w = 0; w < 4u; w++)
	{
		Column spare;
		/* only asked: a copy, or a column of a tile that sink() leaves alone */
		Column c = *see_column (self, i + (gint) (w & 1u), k + (gint) (w >> 1), &spare);

		h[w] = top_of (&c);
		if (pressure > 0.0)
			h[w] -= sink (self, &c, foot, pressure, 1.0, 1.0, NULL, NULL, NULL);
	}
	return (h[0] * (1.0 - u) + h[1] * u) * (1.0 - v) + (h[2] * (1.0 - u) + h[3] * u) * v;
}

void
_lrg_ground_find_column (LrgGround *self,
                         gdouble    x,
                         gdouble    z,
                         gint      *column,
                         gint      *row)
{
	*column = nearest (self, x);
	*row = nearest (self, z);
}

void
_lrg_ground_get_tops (LrgGround *self,
                      gint       x,
                      gint       z,
                      guint      n_x,
                      guint      n_z,
                      gfloat    *out)
{
	Column spare;
	guint  i;
	guint  k;

	for (k = 0; k < n_z; k++)
		for (i = 0; i < n_x; i++)
			out[k * n_x + i] = (gfloat) top_of (see_column (self, x + (gint) i, z + (gint) k, &spare));
}

guint
_lrg_ground_get_soil_at (LrgGround *self,
                         gdouble    x,
                         gdouble    z,
                         gdouble    depth)
{
	Column        spare;
	const Column *c = see_column (self, nearest (self, x), nearest (self, z), &spare);
	guint         i;

	for (i = c->n; i-- > 0u;)
	{
		depth -= c->layers[i].thickness;
		if (depth < 0.0)
			return c->soils[i];
	}
	return G_MAXUINT;
}

guint
_lrg_ground_get_soil_under (LrgGround            *self,
                            gdouble               x,
                            gdouble               z,
                            const LrgGroundPrint *foot,
                            gdouble               pressure,
                            gdouble               depth)
{
	Column   spare;
	Column   c = *see_column (self, nearest (self, x), nearest (self, z), &spare);
	Pushed   pushed;
	gboolean changed;
	guint    i;

	/* a copy is pressed: the ground stays as it is */
	memset (&pushed, 0, sizeof pushed);
	(void) sink (self, &c, foot, pressure, 1.0, 1.0, &pushed, &changed, NULL);
	for (i = c.n; i-- > 0u;)
	{
		depth -= c.layers[i].thickness;
		if (depth < 0.0)
			return c.soils[i];
	}
	return G_MAXUINT;
}

/* The columns whose cells a print and @more m round it can reach */
static void
find_reach (const LrgGround      *self,
            const LrgGroundPrint *print,
            gdouble               more,
            gint                 *low,
            gint                 *high)
{
	const gdouble x = fabs (print->c) * print->half[0] + fabs (print->s) * print->half[1] + more + 0.5 * self->cell;
	const gdouble z = fabs (print->s) * print->half[0] + fabs (print->c) * print->half[1] + more + 0.5 * self->cell;

	low[0] = nearest (self, print->x - x);
	low[1] = nearest (self, print->z - z);
	high[0] = nearest (self, print->x + x);
	high[1] = nearest (self, print->z + z);
}

gdouble
_lrg_ground_press_strip (LrgGround            *self,
                         const LrgGroundPrint *strip,
                         const LrgGroundPrint *foot,
                         gdouble               pressure)
{
	g_autoptr(GArray) sides = g_array_new (FALSE, FALSE, sizeof (Flow));
	const gdouble  wide = MAX (2.0 * strip->half[1], 1.5 * self->cell);
	LrgGroundPrint print = *strip;
	Pushed         pushed;
	gdouble        work = 0.0;
	gdouble        shares = 0.0;
	gint           low[2];
	gint           high[2];
	gint           x;
	gint           z;

	memset (&pushed, 0, sizeof pushed);
	/* no rut is narrower than a column */
	print.half[1] = MAX (print.half[1], 0.5 * self->cell);
	find_reach (self, &print, wide, low, high);
	for (z = low[1]; z <= high[1]; z++)
		for (x = low[0]; x <= high[0]; x++)
		{
			const gdouble dx = x * self->cell - print.x;
			const gdouble dz = z * self->cell - print.z;
			const gdouble v = fabs (dz * print.c - dx * print.s) - print.half[1];
			gboolean      changed = FALSE;
			gdouble       along;
			gdouble       across;
			Column        spare;

			if (v >= wide)
				continue;
			find_cover (self, &print, x, z, &along, &across);
			/* The ends move on with every step.  They go by halves of a column: finer than
			 * that is not seen, and every bit of the way costs as much as all of it. */
			along = floor (2.0 * along + 0.5) * 0.5;
			if (along <= 0.0)
				continue;
			if (across < 1.0 && along >= 1.0)
			{
				/* Beside it, and at the rim on what is not under it; at its ends not before
				 * the rim is as deep as it will be. */
				const Flow side = { x, z, 0, (gint64) (1e6 * (1.0 - across) * (1.0 - MAX (v, 0.0) / wide)) };

				if (side.mass > 0)
				{
					shares += (gdouble) side.mass;
					g_array_append_val (sides, side);
				}
			}
			/* bare floor needs no tile */
			if (across <= 0.0 || see_column (self, x, z, &spare)->n == 0)
				continue;
			(void) sink (self, need_column (self, x, z), foot, pressure, along, across, &pushed, &changed, &work);
			if (changed)
				touch (self, x, z);
		}
	if (sides->len == 0 && pushed.all > 0)
	{
		/* a strip that is shorter than a column can have none beside it */
		const Flow side = { nearest (self, strip->x), nearest (self, strip->z), 0, 1 };

		shares = 1.0;
		g_array_append_val (sides, side);
	}
	spread_pushed (self, sides, &pushed, shares);
	return work * self->area;
}

gdouble
_lrg_ground_throw (LrgGround            *self,
                   const LrgGroundPrint *from,
                   const LrgGroundPrint *to,
                   gdouble               thickness)
{
	g_autoptr(GArray) falls = NULL;
	gint64  masses[SOILS] = { 0 };
	gint64  all = 0;
	gdouble dug = 0.0;              /* m, of all whole columns */
	gdouble shares = 0.0;
	guint   whole = 0;
	guint   pass;
	gint    low[2];
	gint    high[2];
	gint    x;
	gint    z;

	find_reach (self, from, 0.0, low, high);
	/* Columns with all of them under it first: at the rim no more goes than did there, or a
	 * wheel that has come down to the floor would dig on beside it. */
	for (pass = 0; pass < 2u; pass++)
	{
		if (pass == 1 && whole > 0)
			thickness = dug / whole;
		for (z = low[1]; z <= high[1]; z++)
			for (x = low[0]; x <= high[0]; x++)
			{
				gdouble  left;
				gdouble  along;
				gdouble  across;
				gint64   got = 0;
				Column   spare;
				Column  *c;

				find_cover (self, from, x, z, &along, &across);
				left = thickness * along * across;
				if (!(left > 0.0) || (along * across >= 1.0) != (pass == 0))
					continue;
				whole += pass == 0 ? 1u : 0u;
				if (see_column (self, x, z, &spare)->n == 0)
					continue;
				c = need_column (self, x, z);
				while (c->n > 0 && left > 0.0)
				{
					const guint   soil = c->soils[c->n - 1u];
					const Layer  *layer = &c->layers[c->n - 1u];
					const gdouble thick = layer->thickness;
					const gint64  mass = left >= thick ? layer->mass : (gint64) ((gdouble) layer->mass * left / thick);

					if (pass == 0)
						dug += MIN (left, thick);
					if (mass > 0)
					{
						masses[soil] += mass;
						got += mass;
						take (c, c->n - 1u, mass);
					}
					left -= thick;
				}
				if (got > 0)
					touch (self, x, z);
				all += got;
			}
	}
	if (all == 0)
		return 0.0;
	falls = g_array_new (FALSE, FALSE, sizeof (Flow));
	find_reach (self, to, 0.0, low, high);
	for (z = low[1]; z <= high[1]; z++)
		for (x = low[0]; x <= high[0]; x++)
		{
			Flow    fall = { x, z, 0, 0 };
			gdouble along;
			gdouble across;

			find_cover (self, to, x, z, &along, &across);
			fall.mass = (gint64) (1e6 * along * across);
			if (fall.mass <= 0)
				continue;
			shares += (gdouble) fall.mass;
			g_array_append_val (falls, fall);
		}
	if (falls->len == 0)
	{
		const Flow fall = { nearest (self, to->x), nearest (self, to->z), 0, 1 };

		shares = 1.0;
		g_array_append_val (falls, fall);
	}
	spread (self, falls, masses, shares);
	return (gdouble) all / MG;
}

gdouble
_lrg_ground_get_gravity (LrgGround *self)
{
	return self->gravity;
}

guint
_lrg_ground_get_soil_at_height (LrgGround *self,
                                gdouble    x,
                                gdouble    z,
                                gdouble    y,
                                gdouble   *tight)
{
	Column        spare;
	const Column *c = see_column (self, nearest (self, x), nearest (self, z), &spare);
	gdouble       low = c->floor;
	guint         i;

	*tight = 1.0;
	/* a hair below the floor is the floor's rounding */
	if (y < low - 1e-3)
		return G_MAXUINT;
	for (i = 0; i < c->n; i++)
	{
		const Layer *layer = &c->layers[i];

		low += layer->thickness;
		if (y < low || i + 1u == c->n)
		{
			*tight = (gdouble) layer->mass / (MG * self->area * layer->thickness * self->soils[c->soils[i]].density);
			return c->soils[i];
		}
	}
	return G_MAXUINT;
}

/* The tangent at which loose soil comes to rest.  What holds firm soil together is gone from
 * it, but what is left holds it in lumps, and lumps lie steeper than the soil rubs: up to 45
 * degrees.  Sand and gravel have none and lie as they rub; mud nearly so. */
static gdouble
rest_of (const LrgGround     *self,
         const LrgGroundSoil *soil,
         gdouble              rubs)
{
	if (!(soil->cohesion > 0.0) || !(self->gravity > 0.0))
		return rubs;
	return MAX (rubs, MIN (rubs + soil->cohesion / (soil->loose * self->gravity * LUMPS), 1.0));
}

static gdouble
find_rest (const LrgGround *self,
           guint            which)
{
	return rest_of (self, &self->soils[which], self->rubs[which]);
}

/* Gives the columns of @falls their shares of @volume (m3), so that it comes to lie as a heap
 * against the face: down from it by @slope.  Returns the sum of the shares. */
static gdouble
heap_up (LrgGround           *self,
         const LrgGroundEdge *edge,
         GArray              *falls,
         gdouble              volume,
         gdouble              slope)
{
	g_autofree gdouble *level = g_new (gdouble, falls->len);
	gdouble             low = G_MAXDOUBLE;
	gdouble             high = -G_MAXDOUBLE;
	gdouble             sum = 0.0;
	guint               i;
	guint               pass;

	/* how high the heap has to be at the face until it reaches each */
	for (i = 0; i < falls->len; i++)
	{
		const Flow   *fall = &g_array_index (falls, Flow, i);
		const gdouble along = (fall->x * self->cell - edge->at[0]) * edge->ahead[0] + (fall->z * self->cell - edge->at[2]) * edge->ahead[1];
		Column        spare;

		level[i] = top_of (see_column (self, fall->x, fall->z, &spare)) + slope * along;
		low = MIN (low, level[i]);
		high = MAX (high, level[i]);
	}
	high += volume / (self->area * falls->len);
	for (pass = 0; pass < 24u; pass++)
	{
		const gdouble middle = 0.5 * (low + high);
		gdouble       holds = 0.0;

		for (i = 0; i < falls->len; i++)
			holds += MAX (middle - level[i], 0.0);
		if (holds * self->area < volume)
			low = middle;
		else
			high = middle;
	}
	for (i = 0; i < falls->len; i++)
	{
		Flow *fall = &g_array_index (falls, Flow, i);

		/* in nanometres: one step may bring very little */
		fall->mass = (gint64) (1e9 * MAX (high - level[i], 0.0));
		sum += (gdouble) fall->mass;
	}
	if (sum > 0.0)
		return sum;
	g_array_index (falls, Flow, 0).mass = 1;
	return 1.0;
}

gdouble
_lrg_ground_shift (LrgGround           *self,
                   const LrgGroundEdge *edge,
                   gdouble              back,
                   gdouble              reach,
                   gdouble              room,
                   LrgGroundCut        *cut)
{
	const guint          n = (guint) CLAMP (ceil (edge->width / self->cell), 1.0, WIDEST);
	const LrgGroundPrint print = { edge->at[0] + 0.5 * (reach - back) * edge->ahead[0], edge->at[2] + 0.5 * (reach - back) * edge->ahead[1],
	                               edge->ahead[0], edge->ahead[1], { 0.5 * (reach + back), 0.5 * edge->width } };
	g_autofree gint64   *lifted = g_new0 (gint64, (gsize) n * SOILS);
	g_autoptr(GArray)    falls = g_array_new (FALSE, FALSE, sizeof (Flow));
	g_autoptr(GArray)    behind = g_array_new (FALSE, FALSE, sizeof (Flow));
	gint64               over[SOILS] = { 0 };
	gint64               all = 0;
	gint64               too_much = 0;
	gdouble              part = 0.0;
	guint                i;
	guint                k;
	gint                 low[2];
	gint                 high[2];
	gint                 x;
	gint                 z;

	back = MIN (back, WIDEST * self->cell);
	find_reach (self, &print, self->cell, low, high);
	for (z = low[1]; z <= high[1]; z++)
		for (x = low[0]; x <= high[0]; x++)
		{
			const gdouble dx = x * self->cell - edge->at[0];
			const gdouble dz = z * self->cell - edge->at[2];
			const gdouble along = dx * edge->ahead[0] + dz * edge->ahead[1];
			const gdouble aside = dz * edge->ahead[0] - dx * edge->ahead[1];
			gdouble       y = edge->at[1] + aside * edge->tilt;
			const guint   place = (guint) CLAMP ((aside / edge->width + 0.5) * n, 0.0, (gdouble) (n - 1u));
			gdouble       across;
			gdouble       face;
			gdouble       above;
			gdouble       left;
			gboolean      any = FALSE;
			Column        spare;
			Column       *c;

			if (along > 0.0)
			{
				if (fabs (aside) > 0.5 * edge->width)
					continue;
				/* here what is pushed comes to lie, most of it at the face */
				if (along <= reach)
				{
					const Flow fall = { x, z, place, 1 };

					g_array_append_val (falls, fall);
				}
				continue;
			}
			if (along < -back)
			{
				const Flow fall = { x, z, 0, 1 };

				if (fabs (aside) <= 0.5 * edge->width && along >= -back - 1.5 * self->cell)
					g_array_append_val (behind, fall);
				continue;
			}
			across = part_inside (0.5 * edge->width / self->cell - fabs (aside) / self->cell, edge->ahead[0], edge->ahead[1]) +
			         part_inside (0.5 * edge->width / self->cell + fabs (aside) / self->cell, edge->ahead[0], edge->ahead[1]) - 1.0;
			if (across <= 0.0)
				continue;
			face = y + edge->height;
			if (across < 1.0)
			{
				/* Past the end of the edge: a part of it is cut and the rest stands as what is
				 * beside it, so it comes to lie between both, however often the edge goes by. */
				const gdouble out = (aside < 0.0 ? -1.0 : 1.0) * (0.5 * edge->width + 1.5 * self->cell);
				const gdouble stands = lrg_ground_get_height (self, edge->at[0] + along * edge->ahead[0] - out * edge->ahead[1],
				                                              edge->at[2] + along * edge->ahead[1] + out * edge->ahead[0]);

				y += (1.0 - across) * MAX (stands - y, 0.0);
			}
			if (top_of (see_column (self, x, z, &spare)) <= y + 1e-4 || see_column (self, x, z, &spare)->n == 0)
				continue;
			c = need_column (self, x, z);
			left = top_of (c) - y;
			above = MIN (left, left + y - face);
			while (c->n > 0 && left > 0.0)
			{
				const guint   soil = c->soils[c->n - 1u];
				const Layer  *layer = &c->layers[c->n - 1u];
				const gdouble thick = layer->thickness;
				/* what flows over the face first */
				const gdouble want = above > 0.0 ? MIN (above, left) : left;
				const gint64  mass = want >= thick ? layer->mass : (gint64) ((gdouble) layer->mass * want / thick);

				if (mass > 0)
				{
					if (above > 0.0)
					{
						over[soil] += mass;
						too_much += mass;
					}
					else
					{
						lifted[place * SOILS + soil] += mass;
						all += mass;
					}
					take (c, c->n - 1u, mass);
					any = TRUE;
				}
				above -= MIN (want, thick);
				left -= MIN (want, thick);
			}
			if (any)
				touch (self, x, z);
		}
	if (all + too_much == 0)
		return 0.0;
	/* into the tool: the same part of everything */
	if (room > 0.0 && all > 0)
		part = MIN (room * MG / (gdouble) all, 1.0);
	for (i = 0; i < n; i++)
	{
		g_autoptr(GArray) here = NULL;
		gdouble           shares = 0.0;
		gdouble           volume = 0.0;
		gdouble           slope = 0.0;
		gint64            some = 0;

		for (k = 0; k < SOILS; k++)
		{
			gint64 *is = &lifted[i * SOILS + k];
			gint64  goes = part >= 1.0 ? *is : (gint64) ((gdouble) *is * part);

			*is -= goes;
			some += *is;
			if (*is > 0)
			{
				volume += (gdouble) *is / (MG * self->soils[k].loose);
				slope += (gdouble) *is * find_rest (self, k);
			}
			self->books[k].taken += goes;
			self->books[k].present -= goes;
			cut->masses[k] += (gdouble) goes / MG;
			cut->taken += (gdouble) goes / MG;
		}
		if (some == 0)
			continue;
		cut->pushed += (gdouble) some / MG;
		here = g_array_new (FALSE, FALSE, sizeof (Flow));
		for (k = 0; k < falls->len; k++)
		{
			const Flow *fall = &g_array_index (falls, Flow, k);

			if (fall->soil != i)
				continue;
			g_array_append_val (here, *fall);
		}
		if (here->len == 0)
		{
			/* a slice that is narrower than a column: straight ahead */
			const gdouble aside = ((i + 0.5) / n - 0.5) * edge->width;
			const Flow    fall = { nearest (self, edge->at[0] + self->cell * edge->ahead[0] - aside * edge->ahead[1]),
			                       nearest (self, edge->at[2] + self->cell * edge->ahead[1] + aside * edge->ahead[0]), i, 1 };

			g_array_append_val (here, fall);
		}
		shares = heap_up (self, edge, here, volume, slope / (gdouble) some);
		spread (self, here, &lifted[i * SOILS], shares);
	}
	if (too_much > 0)
	{
		cut->over += (gdouble) too_much / MG;
		if (behind->len == 0)
		{
			const Flow fall = { nearest (self, edge->at[0] - (back + self->cell) * edge->ahead[0]), nearest (self, edge->at[2] - (back + self->cell) * edge->ahead[1]), 0, 1 };

			g_array_append_val (behind, fall);
		}
		spread (self, behind, over, behind->len);
	}
	return (gdouble) (all + too_much) / MG;
}

/* ==== for blasts ==== */

gdouble
_lrg_ground_blow_out (LrgGround *self,
                      gdouble    x,
                      gdouble    z,
                      gdouble    radius,
                      gdouble    depth,
                      gdouble    volume,
                      gdouble    pressed,
                      gdouble    lip,
                      gint64    *thrown,
                      gdouble   *deepest)
{
	const gdouble     far = MAX (1.6 * radius, radius + 1.5 * self->cell);
	g_autoptr(GArray) bowl = g_array_new (FALSE, FALSE, sizeof (Flow));
	g_autoptr(GArray) ring = g_array_new (FALSE, FALSE, sizeof (Flow));
	gint64            round[SOILS] = { 0 };
	gdouble           sum = 0.0;
	gdouble           shares = 0.0;
	gdouble           gone = 0.0;
	guint             i;
	guint             k;
	gint              ix;
	gint              iz;

	*deepest = 0.0;
	for (iz = nearest (self, z - far); iz <= nearest (self, z + far); iz++)
		for (ix = nearest (self, x - far); ix <= nearest (self, x + far); ix++)
		{
			const gdouble dx = ix * self->cell - x;
			const gdouble dz = iz * self->cell - z;
			const gdouble r = sqrt (dx * dx + dz * dz);
			const gdouble share = 1.0 - r * r / (radius * radius);
			/* the lip begins within the bowl, or a bare ring would be left between them */
			const gdouble heap = r < radius ? 1.0 - (radius - r) / (LIP_WITHIN * radius) : (far - r) / (far - radius);
			/* shares in millionths */
			const Flow    one = { ix, iz, 0, (gint64) (1e6 * share) };
			const Flow    two = { ix, iz, 0, (gint64) (1e6 * heap) };

			if (one.mass > 0)
			{
				g_array_append_val (bowl, one);
				sum += share;
			}
			if (two.mass > 0)
			{
				g_array_append_val (ring, two);
				shares += (gdouble) two.mass;
			}
		}
	if (bowl->len == 0)
	{
		/* smaller than a column */
		const Flow one = { nearest (self, x), nearest (self, z), 0, 1000000 };

		g_array_append_val (bowl, one);
		sum = 1.0;
	}
	/* columns are coarse: as deep as gives the volume, but no spike */
	depth = MIN (volume / (sum * self->area), 2.0 * depth);
	for (i = 0; i < bowl->len; i++)
	{
		const Flow *one = &g_array_index (bowl, Flow, i);
		gdouble     left = depth * (gdouble) one->mass / 1e6;
		gdouble     went = 0.0;
		gint64      out[SOILS] = { 0 };
		Column      spare;
		Column     *c;

		if (see_column (self, one->x, one->z, &spare)->n == 0)
			continue;
		c = need_column (self, one->x, one->z);
		while (c->n > 0 && left > 0.0)
		{
			const guint   soil = c->soils[c->n - 1u];
			const Layer  *layer = &c->layers[c->n - 1u];
			const gdouble thick = layer->thickness;
			const gint64  mass = left >= thick ? layer->mass : (gint64) ((gdouble) layer->mass * left / thick);

			went += MIN (left, thick);
			left -= thick;
			if (mass <= 0)
				continue;
			out[soil] += mass;
			take (c, c->n - 1u, mass);
		}
		if (c->n > 0)
		{
			/* into what lies below the bowl, if it is the same soil */
			const guint   soil = c->soils[c->n - 1u];
			Layer        *layer = &c->layers[c->n - 1u];
			const gdouble room = layer->thickness * self->area * self->soils[soil].tightest * MG - (gdouble) layer->mass;
			const gint64  goes = (gint64) MIN ((gdouble) out[soil] * pressed, MAX (room, 0.0));

			layer->mass += goes;
			out[soil] -= goes;
		}
		for (k = 0; k < SOILS; k++)
		{
			const gint64 goes = ring->len > 0 ? (gint64) ((gdouble) out[k] * lip) : 0;

			round[k] += goes;
			thrown[k] += out[k] - goes;
			self->books[k].taken += out[k] - goes;
			self->books[k].present -= out[k] - goes;
		}
		*deepest = MAX (*deepest, went);
		gone += went * self->area;
		if (self->weather != NULL)
			_lrg_ground_weather_break (self, one->x, one->z, went, FALSE);
		touch (self, one->x, one->z);
	}
	spread (self, ring, round, shares);
	return gone;
}

gdouble
_lrg_ground_loosen (LrgGround *self,
                    gdouble    x,
                    gdouble    z,
                    gdouble    radius,
                    gdouble    y,
                    gdouble    part)
{
	gdouble highest = 0.0;
	gint    ix;
	gint    iz;

	for (iz = nearest (self, z - radius); iz <= nearest (self, z + radius); iz++)
		for (ix = nearest (self, x - radius); ix <= nearest (self, x + radius); ix++)
		{
			const gdouble dx = ix * self->cell - x;
			const gdouble dz = iz * self->cell - z;
			const gdouble share = part * (1.0 - (dx * dx + dz * dz) / (radius * radius));
			gdouble       low;
			gdouble       rose = 0.0;
			Column        spare;
			Column       *c;
			guint         i;

			if (share <= 0.0 || see_column (self, ix, iz, &spare)->n == 0)
				continue;
			c = need_column (self, ix, iz);
			low = c->floor;
			for (i = 0; i < c->n; i++)
			{
				Layer        *layer = &c->layers[i];
				const gdouble thick = layer->thickness;
				const gdouble loose = (gdouble) layer->mass / (MG * self->area * self->soils[c->soils[i]].loose);
				const gdouble above = CLAMP ((low + thick - y) / thick, 0.0, 1.0);

				low += thick;
				if (loose <= thick || above <= 0.0)
					continue;
				layer->thickness = (gfloat) (thick + share * above * (loose - thick));
				/* what is loose has to be pressed again */
				layer->borne = 0.0f;
				rose += layer->thickness - thick;
			}
			if (rose <= 0.0)
				continue;
			highest = MAX (highest, rose);
			if (self->weather != NULL)
				_lrg_ground_weather_break (self, ix, iz, 0.0, share > 0.25);
			touch (self, ix, iz);
		}
	return highest;
}

/* ==== more and less of it ==== */

/* Lays @mass of a soil round a place as the heap that it comes to rest as, on what is there,
 * when it would otherwise stand higher than @high in the middle.  Returns whether it did. */
static gboolean
pour_heap (LrgGround *self,
           gdouble    x,
           gdouble    z,
           guint      soil,
           gint64     mass,
           gdouble    high)
{
	const gdouble slope = find_rest (self, soil);
	const gdouble cells = (gdouble) mass / (MG * self->area * self->soils[soil].loose);
	const gint    middle[2] = { nearest (self, x), nearest (self, z) };
	/* a cone of it on flat ground, and a bit */
	gint          n = 2 + (gint) MIN (ceil (lrg_det_cbrt (3.0 * cells * self->area / (G_PI * MAX (slope, 0.01))) / self->cell), 0.5 * WIDEST);

	/* wider until all of it fits */
	for (;; n = MIN (n + n / 2, (gint) (0.5 * WIDEST)))
	{
		const gint          side = 2 * n + 1;
		g_autofree gdouble *level = NULL;
		gdouble             low;
		gdouble             top;
		gdouble             edge = G_MAXDOUBLE;
		gint                ring;
		gint                i;
		guint               pass;

		level = g_new (gdouble, (gsize) side * (gsize) side);
		/* How high its top has to be until it comes to each column.  From the middle on:
		 * it does not get past what is higher than it. */
		for (ring = 0; ring <= n; ring++)
			for (i = 0; i < MAX (8 * ring, 1); i++)
			{
				const gint    along = i % MAX (2 * ring, 1) - ring;
				const gint    turn = i / MAX (2 * ring, 1);
				const gint    dx = turn == 0 ? along : turn == 1 ? ring : turn == 2 ? -along : -ring;
				const gint    dz = turn == 0 ? -ring : turn == 1 ? along : turn == 2 ? ring : -along;
				const gdouble off[2] = { (middle[0] + dx) * self->cell - x, (middle[1] + dz) * self->cell - z };
				Column        spare;
				gdouble       is = top_of (see_column (self, middle[0] + dx, middle[1] + dz, &spare)) + slope * sqrt (off[0] * off[0] + off[1] * off[1]);

				if (ring > 0)
				{
					/* the next one to the middle; both sides are rounded alike */
					const gint in_x = (dx < 0 ? -1 : 1) * ((ABS (dx) * (ring - 1) * 2 + ring) / (2 * ring));
					const gint in_z = (dz < 0 ? -1 : 1) * ((ABS (dz) * (ring - 1) * 2 + ring) / (2 * ring));

					is = MAX (is, level[(in_z + n) * side + in_x + n]);
				}
				level[(dz + n) * side + dx + n] = is;
				if (ring == n)
					edge = MIN (edge, is);
			}
		low = level[n * side + n];
		if (low >= high)
			return FALSE;
		top = high;
		for (pass = 0; pass < 32u; pass++)
		{
			const gdouble at = pass == 0 ? high : 0.5 * (low + top);
			gdouble       holds = 0.0;

			for (i = 0; i < side * side; i++)
				holds += MAX (at - level[i], 0.0);
			if (holds >= cells)
				top = at;
			else if (pass == 0)
				/* the heap would be higher still: it has room where it falls */
				break;
			else
				low = at;
		}
		if (top > edge && n < (gint) (0.5 * WIDEST))
			continue;
		if (pass == 0)
			return FALSE;
		{
			g_autoptr(GArray) falls = g_array_new (FALSE, FALSE, sizeof (Flow));
			gint64            masses[SOILS] = { 0 };
			gdouble           shares = 0.0;

			masses[soil] = mass;
			for (i = 0; i < side * side; i++)
			{
				/* in nanometres: one step may bring very little */
				const Flow fall = { middle[0] + i % side - n, middle[1] + i / side - n, soil, (gint64) (1e9 * MAX (top - level[i], 0.0)) };

				if (fall.mass <= 0)
					continue;
				shares += (gdouble) fall.mass;
				g_array_append_val (falls, fall);
			}
			if (falls->len == 0)
				return FALSE;
			spread (self, falls, masses, shares);
			return TRUE;
		}
	}
}

/* What a column gets of something that comes apart: ragged at the edge and uneven within.  Only
 * whole numbers and sums, so that it is the same everywhere. */
static gdouble
find_scrap (gint    ix,
            gint    iz,
            gdouble dx,
            gdouble dz,
            gdouble radius,
            guint   soil)
{
	const gdouble lobe = radius * (0.4 + 0.6 * lrg_value_noise (0x5c0u + soil, 2.6 * dx / radius + 0.37 * ix, 2.6 * dz / radius + 0.37 * iz));
	const gdouble share = 1.0 - (dx * dx + dz * dz) / (lobe * lobe);

	return share > 0.0 ? share * (0.15 + 0.85 * lrg_hash_unit (lrg_hash_2d (0x91u + soil, ix, iz))) : 0.0;
}

static gdouble
pour (LrgGround *self,
      gdouble    x,
      gdouble    z,
      gdouble    radius,
      guint      soil,
      gdouble    mass,
      gboolean   ragged)
{
	gint64  all;
	gint64  left;
	gdouble sum = 0.0;
	guint   pass;
	gint    low[2];
	gint    high[2];
	gint    ix;
	gint    iz;

	if (soil >= self->n_soils || !(fabs (x) <= FARTHEST) || !(fabs (z) <= FARTHEST) || !(mass > 0.0))
		return 0.0;
	all = (gint64) floor (MIN (mass, HEAVIEST) * MG + 0.5);
	if (all <= 0)
		return 0.0;
	left = all;
	/* at least the nearest column is in it */
	radius = radius >= 0.75 * self->cell ? MIN (radius, 0.5 * WIDEST * self->cell) : 0.75 * self->cell;
	low[0] = nearest (self, x - radius);
	low[1] = nearest (self, z - radius);
	high[0] = nearest (self, x + radius);
	high[1] = nearest (self, z + radius);
	for (pass = 0; pass < 2u; pass++)
	{
		if (pass == 1 && !(sum > 0.0))
		{
			/* too small to come apart */
			ragged = FALSE;
			pass = 0;
		}
		/* What is too steep to stay where it falls does so on its way down already, and not as
		 * a tower that is there for a second. */
		if (pass == 1 && self->gravity > 0.0)
		{
			const gdouble slope = find_rest (self, soil);
			const gdouble thick = (gdouble) all / (MG * self->area * self->soils[soil].loose * sum);
			const gint    at[2] = { nearest (self, x), nearest (self, z) };
			Column        spare;
			const gdouble top = top_of (see_column (self, at[0], at[1], &spare)) + thick;
			gdouble       beside = top;
			guint         w;

			for (w = 0; w < 4u; w++)
				beside = MIN (beside, top_of (see_column (self, at[0] + (w == 0) - (w == 1), at[1] + (w == 2) - (w == 3), &spare)));
			if ((2.0 * thick > slope * radius || top - beside > slope * self->cell) && pour_heap (self, x, z, soil, all, top))
			{
				left = 0;
				break;
			}
		}
		for (iz = low[1]; iz <= high[1]; iz++)
			for (ix = low[0]; ix <= high[0]; ix++)
			{
				const gdouble dx = ix * self->cell - x;
				const gdouble dz = iz * self->cell - z;
				const gdouble share = ragged ? find_scrap (ix, iz, dx, dz, radius, soil) : 1.0 - (dx * dx + dz * dz) / (radius * radius);
				gint64        part;

				if (share <= 0.0)
					continue;
				if (pass == 0)
				{
					sum += share;
					continue;
				}
				part = MIN ((gint64) ((gdouble) all * share / sum), left);
				if (part <= 0)
					continue;
				put (self, need_column (self, ix, iz), soil, part);
				touch (self, ix, iz);
				left -= part;
			}
	}
	if (left > 0)
	{
		ix = nearest (self, x);
		iz = nearest (self, z);
		put (self, need_column (self, ix, iz), soil, left);
		touch (self, ix, iz);
	}
	self->books[soil].added += all;
	self->books[soil].present += all;
	return (gdouble) all / MG;
}

gdouble
lrg_ground_pour (LrgGround *self,
                 gdouble    x,
                 gdouble    z,
                 gdouble    radius,
                 guint      soil,
                 gdouble    mass)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), 0.0);
	return pour (self, x, z, radius, soil, mass, FALSE);
}

gdouble
_lrg_ground_scatter (LrgGround *self,
                     gdouble    x,
                     gdouble    z,
                     gdouble    radius,
                     guint      soil,
                     gdouble    mass)
{
	return pour (self, x, z, radius, soil, mass, TRUE);
}

gdouble
lrg_ground_dig (LrgGround *self,
                gdouble    x,
                gdouble    z,
                gdouble    radius,
                gdouble    height,
                gdouble   *masses)
{
	gint64 taken[SOILS] = { 0 };
	gint64 all = 0;
	guint  i;
	gint   ix;
	gint   iz;

	g_return_val_if_fail (LRG_IS_GROUND (self), 0.0);
	if (masses != NULL)
		memset (masses, 0, SOILS * sizeof *masses);
	if (!(fabs (x) <= FARTHEST) || !(fabs (z) <= FARTHEST) || !(radius > 0.0) || isnan (height))
		return 0.0;
	radius = CLAMP (radius, 0.75 * self->cell, 0.5 * WIDEST * self->cell);
	for (iz = nearest (self, z - radius); iz <= nearest (self, z + radius); iz++)
		for (ix = nearest (self, x - radius); ix <= nearest (self, x + radius); ix++)
		{
			const gdouble dx = ix * self->cell - x;
			const gdouble dz = iz * self->cell - z;
			Column        spare;
			Column       *c;
			gdouble       over;
			gboolean      any = FALSE;

			if (dx * dx + dz * dz > radius * radius)
				continue;
			/* what is not reached is not made */
			if (top_of (see_column (self, ix, iz, &spare)) <= height)
				continue;
			c = need_column (self, ix, iz);
			over = top_of (c) - height;
			while (c->n > 0 && over > 0.0)
			{
				const guint  soil = c->soils[c->n - 1u];
				const Layer *layer = &c->layers[c->n - 1u];
				const gdouble thick = layer->thickness;
				const gint64 mass = over >= thick ? layer->mass : (gint64) ((gdouble) layer->mass * over / thick);

				if (mass > 0)
				{
					taken[soil] += mass;
					take (c, c->n - 1u, mass);
					any = TRUE;
				}
				over -= thick;
			}
			if (any)
				touch (self, ix, iz);
		}
	for (i = 0; i < SOILS; i++)
	{
		self->books[i].taken += taken[i];
		self->books[i].present -= taken[i];
		all += taken[i];
		if (masses != NULL)
			masses[i] = (gdouble) taken[i] / MG;
	}
	return (gdouble) all / MG;
}

/* ==== sliding ==== */

gdouble
_lrg_ground_soil_get_cohesion (const LrgGroundSoil *soil,
                               gdouble              density)
{
	return soil->cohesion * CLAMP ((density - soil->loose) / MAX (soil->density - soil->loose, 1.0), 0.0, 1.0);
}

/* What leaves a column in this pass; its number is @x, @z.  Returns whether it stays awake. */
static gboolean
slide (LrgGround *self,
       Tile      *tile,
       gint       x,
       gint       z,
       gdouble    part)
{
	static const gint    ways[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
	const gint           row = z - tile->z * TILE;
	const guint32        bit = 1u << (x - tile->x * TILE);
	const Column        *c = &tile->columns[row * TILE + (x - tile->x * TILE)];
	const gdouble        thinnest = 0.004 * self->cell;
	const LrgGroundSoil *soil;
	LrgGroundSoil        now;
	const Layer         *layer;
	gdouble              over[8];
	gdouble              drops[8];
	gdouble              worst = 0.0;
	gdouble              sum = 0.0;
	gdouble              stops;
	gdouble              starts;
	gdouble              upright;
	gdouble              density;
	gdouble              top;
	gdouble              mass;
	gint64               gone = 0;
	gboolean             begins = FALSE;
	guint                w;
	guint                steepest;

	self->work++;
	if (c->n == 0)
		return FALSE;
	layer = &c->layers[c->n - 1u];
	soil = &self->soils[c->soils[c->n - 1u]];
	if (IS_WEATHERED (c))
	{
		_lrg_ground_weather_get_strength (self, c, c->n - 1u, &now);
		soil = &now;
		stops = rest_of (self, soil, lrg_det_tan (soil->angle));
	}
	else
		stops = find_rest (self, c->soils[c->n - 1u]);
	density = (gdouble) layer->mass / (MG * self->area * layer->thickness);
	/* the tangent of both angles together, short of upright */
	starts = (stops + STARTS) / MAX (1.0 - stops * STARTS, 0.1);
	/* Rankine: a cut stands to 4 c / (rho g) tan (45 + phi / 2) */
	upright = self->gravity > 0.0 ? 4.0 * _lrg_ground_soil_get_cohesion (soil, density) / (density * self->gravity) * self->stands[c->soils[c->n - 1u]] : 1e9;
	top = top_of (c);
	for (w = 0; w < 8u; w++)
	{
		Column spare;

		drops[w] = top - top_of (see_column (self, x + ways[w][0], z + ways[w][1], &spare));
	}
	/* That is for a cut with ground behind it.  A post, which stands out to all sides, has
	 * nothing to lean on: how high it can be for its width is a guess. */
	if (MIN (MIN (MIN (drops[0], drops[1]), MIN (drops[2], drops[3])), MIN (MIN (drops[4], drops[5]), MIN (drops[6], drops[7]))) > POST * self->cell)
		upright = MIN (upright, POST * self->cell);
	for (w = 0; w < 8u; w++)
	{
		const gdouble d = self->cell * (w < 4u ? 1.0 : G_SQRT2);
		Column        spare;
		const Column *to = see_column (self, x + ways[w][0], z + ways[w][1], &spare);
		const gdouble drop = drops[w];
		/* as steep as it was by nature it stands */
		const gdouble natural = (gdouble) c->natural - to->natural;

		if (drop > MAX (MAX (starts * d, natural) + 2.5 * thinnest, upright))
			begins = TRUE;
		over[w] = MAX (drop - MAX (stops * d, natural), 0.0);
		worst = MAX (worst, over[w]);
		sum += over[w];
	}
	if (0.45 * worst < thinnest || (!begins && !((tile->moving[row] & bit) != 0 && worst > 0.01 * self->cell && upright < self->cell)))
		return FALSE;
	/* half of the step makes it even; what goes several ways goes to each by its share */
	mass = (gdouble) layer->mass * MIN (0.45 * worst * part / layer->thickness, 1.0);
	for (w = 0; w < 8u; w++)
	{
		Flow flow = { x + ways[w][0], z + ways[w][1], c->soils[c->n - 1u], 0 };

		if (over[w] <= 0.0)
			continue;
		flow.mass = MIN ((gint64) (mass * over[w] / sum), layer->mass - gone);
		if (flow.mass <= 0)
			continue;
		gone += flow.mass;
		g_array_append_val (self->comes, flow);
	}
	if (gone == 0 || (layer->thickness < thinnest && gone < layer->mass))
	{
		/* A film, too thin to go several ways: all that is left of it goes the steepest.
		 * Else it would lie on what it covers for ever, and that could not slide. */
		Flow flow = { 0, 0, c->soils[c->n - 1u], layer->mass - gone };

		for (w = 1, steepest = 0; w < 8u; w++)
			steepest = over[w] > over[steepest] ? w : steepest;
		flow.x = x + ways[steepest][0];
		flow.z = z + ways[steepest][1];
		g_array_append_val (self->comes, flow);
		gone = layer->mass;
	}
	{
		const Flow flow = { x, z, c->soils[c->n - 1u], gone };

		g_array_append_val (self->leaves, flow);
	}
	return TRUE;
}

gboolean
lrg_ground_step (LrgGround *self,
                 gdouble    seconds)
{
	g_autoptr(GPtrArray) awake = NULL;
	gboolean any = FALSE;
	gdouble  left;
	guint    pass;
	guint    i;
	guint    row;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	if (!(seconds > 0.0) || !(self->gravity > 0.0))
		return FALSE;
	awake = g_ptr_array_new ();
	/* as fast as what has slid down half a metre at 30 degrees, or a column if that is more */
	left = MIN (seconds * sqrt (self->gravity * MAX (self->cell, 0.5)) / self->cell, (gdouble) PASSES);
	for (pass = 0; pass < PASSES && left > 0.0; pass++)
	{
		const gdouble part = MIN (left, 1.0);

		left -= part;
		g_ptr_array_set_size (awake, 0);
		for (i = 0; i < self->tiles->len; i++)
		{
			Tile   *tile = g_ptr_array_index (self->tiles, i);
			guint32 bits = 0;

			for (row = 0; row < TILE; row++)
				bits |= tile->awake[row];
			if (bits != 0)
				g_ptr_array_add (awake, tile);
		}
		if (awake->len == 0)
			break;
		g_array_set_size (self->leaves, 0);
		g_array_set_size (self->comes, 0);
		/* all of them look at the ground as it is, then all of it moves: in which order
		 * they are looked at decides nothing */
		for (i = 0; i < awake->len; i++)
		{
			Tile *tile = g_ptr_array_index (awake, i);

			for (row = 0; row < TILE; row++)
			{
				guint32 bits = tile->awake[row];

				while (bits != 0)
				{
					const gint    at = g_bit_nth_lsf (bits, -1);
					const guint32 bit = 1u << at;

					bits &= ~bit;
					if (slide (self, tile, tile->x * TILE + at, tile->z * TILE + (gint) row, part))
						tile->moving[row] |= bit;
					else
					{
						tile->moving[row] &= ~bit;
						tile->awake[row] &= ~bit;
					}
				}
			}
		}
		if (self->leaves->len == 0)
			break;
		any = TRUE;
		for (i = 0; i < self->leaves->len; i++)
		{
			const Flow *flow = &g_array_index (self->leaves, Flow, i);
			Column     *c = need_column (self, flow->x, flow->z);

			take (c, c->n - 1u, flow->mass);
			touch (self, flow->x, flow->z);
		}
		for (i = 0; i < self->comes->len; i++)
		{
			const Flow *flow = &g_array_index (self->comes, Flow, i);

			put (self, need_column (self, flow->x, flow->z), flow->soil, flow->mass);
			touch (self, flow->x, flow->z);
			/* what comes sliding pushes on */
			{
				const gint tx = floor_div (flow->x, TILE);
				const gint tz = floor_div (flow->z, TILE);

				need_tile (self, tx, tz)->moving[flow->z - tz * TILE] |= 1u << (flow->x - tx * TILE);
			}
		}
	}
	return any;
}

/* ==== as it was ==== */

/* Takes a tile out of the books and away. */
static void
drop_tile (LrgGround *self,
           guint      index)
{
	Tile *tile = g_ptr_array_index (self->tiles, index);
	guint i;
	guint k;

	if (self->weather != NULL)
		_lrg_ground_weather_drop_tile (self, tile);
	/* all of it is natural */
	for (i = 0; i < TILE * TILE && self->weather == NULL; i++)
		for (k = 0; k < tile->columns[i].n; k++)
		{
			self->books[tile->columns[i].soils[k]].natural -= tile->columns[i].layers[k].mass;
			self->books[tile->columns[i].soils[k]].present -= tile->columns[i].layers[k].mass;
		}
	self->last = NULL;
	g_ptr_array_remove_index (self->tiles, index);
}

void
lrg_ground_reset (LrgGround *self,
                  gdouble    x,
                  gdouble    z,
                  gdouble    half_x,
                  gdouble    half_z)
{
	gint  low[2];
	gint  high[2];
	guint t;
	guint i;
	guint k;

	g_return_if_fail (LRG_IS_GROUND (self));
	if (!(fabs (x) <= FARTHEST) || !(fabs (z) <= FARTHEST) || !(half_x >= 0.0) || !(half_z >= 0.0))
		return;
	low[0] = nearest (self, x - half_x);
	low[1] = nearest (self, z - half_z);
	high[0] = nearest (self, x + half_x);
	high[1] = nearest (self, z + half_z);
	for (t = self->tiles->len; t-- > 0u;)
	{
		Tile   *tile = g_ptr_array_index (self->tiles, t);
		guint32 left = 0;

		if (tile->x * TILE > high[0] || tile->x * TILE + TILE - 1 < low[0] || tile->z * TILE > high[1] || tile->z * TILE + TILE - 1 < low[1])
			continue;
		for (i = 0; i < TILE * TILE; i++)
		{
			const gint    ix = tile->x * TILE + (gint) (i % TILE);
			const gint    iz = tile->z * TILE + (gint) (i / TILE);
			const guint32 bit = 1u << (i % TILE);
			Column       *c = &tile->columns[i];
			Damp          fresh;

			if (ix < low[0] || ix > high[0] || iz < low[1] || iz > high[1])
			{
				/* what is left beside it may slide onto it */
				if ((tile->touched[i / TILE] & bit) != 0 && ix >= low[0] - 1 && ix <= high[0] + 1 && iz >= low[1] - 1 && iz <= high[1] + 1)
					tile->awake[i / TILE] |= bit;
				continue;
			}
			tile->awake[i / TILE] &= ~bit;
			tile->moving[i / TILE] &= ~bit;
			if ((tile->touched[i / TILE] & bit) == 0)
				continue;
			tile->touched[i / TILE] &= ~bit;
			for (k = 0; k < c->n; k++)
			{
				self->books[c->soils[k]].taken += c->layers[k].mass;
				self->books[c->soils[k]].present -= c->layers[k].mass;
			}
			make_column (self, ix, iz, c, &fresh);
			if (tile->sky != NULL)
				_lrg_ground_weather_reset_column (self, tile, i, &fresh);
			for (k = 0; k < c->n; k++)
			{
				self->books[c->soils[k]].added += c->layers[k].mass;
				self->books[c->soils[k]].present += c->layers[k].mass;
			}
			tile->revision = ++self->revision;
		}
		for (i = 0; i < TILE; i++)
			left |= tile->touched[i] | tile->awake[i];
		if (left == 0)
			drop_tile (self, t);
	}
}

void
_lrg_ground_show (LrgGround *self,
                  gdouble    x,
                  gdouble    z,
                  gdouble    radius)
{
	const gint low[2] = { nearest (self, x - radius), nearest (self, z - radius) };
	const gint high[2] = { nearest (self, x + radius), nearest (self, z + radius) };
	gint       ix;
	gint       iz;

	if (!(radius >= 0.0) || radius > WIDEST * self->cell)
		return;
	for (iz = low[1]; iz <= high[1]; iz++)
		for (ix = low[0]; ix <= high[0]; ix++)
		{
			const gint    tx = floor_div (ix, TILE);
			const gint    tz = floor_div (iz, TILE);
			const guint32 bit = 1u << (ix - tx * TILE);
			Tile         *tile = need_tile (self, tx, tz);

			if (tile->shown == NULL)
				tile->shown = g_new0 (guint32, TILE);
			if ((tile->shown[iz - tz * TILE] & bit) != 0)
				continue;
			tile->shown[iz - tz * TILE] |= bit;
			tile->revision = ++self->revision;
		}
}

void
_lrg_ground_renew (LrgGround *self,
                   gdouble    x0,
                   gdouble    z0,
                   gdouble    x1,
                   gdouble    z1,
                   gdouble    moved)
{
	const gint low[2] = { nearest (self, x0), nearest (self, z0) };
	const gint high[2] = { nearest (self, x1), nearest (self, z1) };
	guint      t;
	guint      i;

	for (t = self->tiles->len; t-- > 0u;)
	{
		const Tile *tile = g_ptr_array_index (self->tiles, t);
		const gint  x = tile->x * TILE;
		const gint  z = tile->z * TILE;
		gboolean    other = FALSE;

		if (x > high[0] || x + TILE - 1 < low[0] || z > high[1] || z + TILE - 1 < low[1])
			continue;
		/* one column in four along each side tells it of all */
		for (i = 0; i < TILE * TILE / 16 && !other; i++)
		{
			const gint a = 4 * (gint) (i % (TILE / 4)) + 2;
			const gint b = 4 * (gint) (i / (TILE / 4)) + 2;
			Column     now;

			make_column (self, x + a, z + b, &now, NULL);
			other = fabs ((gdouble) (now.natural - tile->columns[b * TILE + a].natural)) > moved;
		}
		if (other)
			lrg_ground_reset (self, (x + 0.5 * (TILE - 1)) * self->cell, (z + 0.5 * (TILE - 1)) * self->cell, 0.5 * (TILE - 1) * self->cell, 0.5 * (TILE - 1) * self->cell);
	}
}

void
lrg_ground_clear (LrgGround *self)
{
	g_return_if_fail (LRG_IS_GROUND (self));
	forget (self);
}

/* ==== the books ==== */

gboolean
lrg_ground_get_ledger (LrgGround       *self,
                       guint            soil,
                       LrgGroundLedger *out)
{
	const Books *books;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (soil >= self->n_soils)
		return FALSE;
	books = &self->books[soil];
	out->natural = (gdouble) books->natural / MG;
	out->added = (gdouble) books->added / MG;
	out->taken = (gdouble) books->taken / MG;
	out->present = (gdouble) books->present / MG;
	return TRUE;
}

/* The mass of each soil in all columns */
static void
count (LrgGround *self,
       gint64    *masses)
{
	guint t;
	guint i;
	guint k;

	memset (masses, 0, SOILS * sizeof *masses);
	for (t = 0; t < self->tiles->len; t++)
	{
		const Tile *tile = g_ptr_array_index (self->tiles, t);

		for (i = 0; i < TILE * TILE; i++)
			for (k = 0; k < tile->columns[i].n; k++)
				masses[tile->columns[i].soils[k]] += tile->columns[i].layers[k].mass;
	}
}

gboolean
lrg_ground_balances (LrgGround *self)
{
	gint64 masses[SOILS];
	guint  i;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	count (self, masses);
	for (i = 0; i < SOILS; i++)
	{
		const Books *books = &self->books[i];

		if (masses[i] != books->present || books->natural + books->added - books->taken != books->present)
			return FALSE;
	}
	return TRUE;
}

guint
lrg_ground_get_n_tiles (LrgGround *self)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), 0);
	return self->tiles->len;
}

gboolean
lrg_ground_get_tile (LrgGround *self,
                     guint      index,
                     gint      *out_column,
                     gint      *out_row,
                     guint     *out_revision)
{
	const Tile *tile;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	if (index >= self->tiles->len)
		return FALSE;
	tile = g_ptr_array_index (self->tiles, index);
	if (out_column != NULL)
		*out_column = tile->x * TILE;
	if (out_row != NULL)
		*out_row = tile->z * TILE;
	if (out_revision != NULL)
		*out_revision = tile->revision;
	return TRUE;
}

guint64
lrg_ground_get_work (LrgGround *self)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), 0);
	return self->work;
}

/* ==== saving ==== */

static const gchar *
lrg_ground_get_state_id (LrgSimStateful *stateful)
{
	return "ground";
}

/* Only columns that were touched: the others come from the cover function again. */
static void
lrg_ground_save_state (LrgSimStateful *stateful,
                       LrgStateBuffer *buffer)
{
	LrgGround *self = LRG_GROUND (stateful);
	guint      t;
	guint      i;
	guint      k;

	lrg_state_buffer_write_uint32 (buffer, self->weather != NULL ? STATE_WEATHER : STATE_VERSION);
	lrg_state_buffer_write_double (buffer, self->cell);
	lrg_state_buffer_write_uint32 (buffer, self->n_soils);
	for (i = 0; i < self->n_soils; i++)
	{
		lrg_state_buffer_write_int64 (buffer, self->books[i].added);
		lrg_state_buffer_write_int64 (buffer, self->books[i].taken);
	}
	if (self->weather != NULL)
		_lrg_ground_weather_save (self, buffer);
	lrg_state_buffer_write_uint32 (buffer, self->tiles->len);
	for (t = 0; t < self->tiles->len; t++)
	{
		const Tile *tile = g_ptr_array_index (self->tiles, t);

		lrg_state_buffer_write_int32 (buffer, tile->x);
		lrg_state_buffer_write_int32 (buffer, tile->z);
		for (i = 0; i < TILE; i++)
		{
			lrg_state_buffer_write_uint32 (buffer, tile->touched[i]);
			lrg_state_buffer_write_uint32 (buffer, tile->awake[i]);
			lrg_state_buffer_write_uint32 (buffer, tile->moving[i]);
		}
		if (tile->sky != NULL)
		{
			/* weather comes to all of them */
			_lrg_ground_weather_save_tile (self, tile, buffer);
			continue;
		}
		for (i = 0; i < TILE * TILE; i++)
		{
			const Column *c = &tile->columns[i];

			if ((tile->touched[i / TILE] & (1u << (i % TILE))) == 0)
				continue;
			lrg_state_buffer_write_uint8 (buffer, c->n);
			for (k = 0; k < c->n; k++)
			{
				lrg_state_buffer_write_uint8 (buffer, c->soils[k]);
				lrg_state_buffer_write_int64 (buffer, c->layers[k].mass);
				lrg_state_buffer_write_float (buffer, c->layers[k].thickness);
				lrg_state_buffer_write_float (buffer, c->layers[k].borne);
			}
		}
	}
}

static gboolean
bad_state (GError      **error,
           const gchar  *what)
{
	g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE, "The state of the ground is damaged: %s", what);
	return FALSE;
}

/* Reads one touched column.  Returns what is wrong with it, or NULL. */
const gchar *
_lrg_ground_core_load_column (LrgStateBuffer *buffer,
                              guint           n_soils,
                              Column         *c)
{
	const guint n = lrg_state_buffer_read_uint8 (buffer);
	guint       k;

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
		if (c->soils[k] >= n_soils)
			return "a soil that is not there";
		/* the limit of mass keeps the sums of all columns within 64 bits */
		if (layer->mass <= 0 || layer->mass > (gint64) (2.0 * HEAVIEST * MG) || !(layer->thickness > 0.0f && layer->thickness <= 1e9f) ||
		    !(layer->borne >= 0.0f && layer->borne <= 1e30f))
			return "a layer that cannot be";
	}
	return NULL;
}

static gboolean
lrg_ground_load_state (LrgSimStateful  *stateful,
                       LrgStateBuffer  *buffer,
                       GError         **error)
{
	LrgGround           *self = LRG_GROUND (stateful);
	g_autoptr(LrgGround) next = NULL;
	const guint32        version = lrg_state_buffer_read_uint32 (buffer);
	const gdouble        cell = lrg_state_buffer_read_double (buffer);
	const guint32        n_soils = lrg_state_buffer_read_uint32 (buffer);
	gint64               masses[SOILS];
	guint32              n;
	guint                t;
	guint                i;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if ((version != STATE_VERSION && version != STATE_WEATHER) || cell != self->cell || n_soils != self->n_soils)
	{
		g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE,
		             "The state is of another ground: version %u, cells of %g m and %u soils, not %u, %g and %u",
		             version, cell, n_soils, STATE_VERSION, self->cell, self->n_soils);
		return FALSE;
	}
	/* made beside it, so that a damaged state changes nothing */
	next = lrg_ground_new (self->cell);
	next->cell = self->cell;
	next->area = self->area;
	memcpy (next->soils, self->soils, sizeof next->soils);
	next->n_soils = self->n_soils;
	next->func = self->func;
	next->func_data = self->func_data;
	g_set_object (&next->shape, self->shape);
	next->revision = self->revision;
	_lrg_ground_weather_share_wettings (next, self);
	for (i = 0; i < n_soils; i++)
	{
		next->books[i].added = lrg_state_buffer_read_int64 (buffer);
		next->books[i].taken = lrg_state_buffer_read_int64 (buffer);
	}
	if (version == STATE_WEATHER)
	{
		const gchar *wrong = _lrg_ground_weather_load (next, buffer);

		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		if (wrong != NULL)
			return bad_state (error, wrong);
	}
	n = lrg_state_buffer_read_uint32 (buffer);
	for (t = 0; t < n; t++)
	{
		const gint tx = lrg_state_buffer_read_int32 (buffer);
		const gint tz = lrg_state_buffer_read_int32 (buffer);
		const gint far = (gint) (FARTHEST / self->cell) / TILE + 64;
		Tile      *tile;

		/* before any tile is made, or a damaged count would make them for ever */
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		if (tx < -far || tx > far || tz < -far || tz > far)
			return bad_state (error, "a tile that is too far away");
		if (find_tile (next, tx, tz) != NULL)
			return bad_state (error, "a tile that is there twice");
		tile = need_tile (next, tx, tz);
		for (i = 0; i < TILE; i++)
		{
			tile->touched[i] = lrg_state_buffer_read_uint32 (buffer);
			tile->awake[i] = lrg_state_buffer_read_uint32 (buffer);
			tile->moving[i] = lrg_state_buffer_read_uint32 (buffer);
		}
		if (tile->sky != NULL)
		{
			const gchar *wrong = _lrg_ground_weather_load_tile (next, tile, buffer);

			if (!lrg_state_buffer_check (buffer, error))
				return FALSE;
			if (wrong != NULL)
				return bad_state (error, wrong);
			continue;
		}
		for (i = 0; i < TILE * TILE; i++)
		{
			const gchar *wrong;

			if ((tile->touched[i / TILE] & (1u << (i % TILE))) == 0)
				continue;
			wrong = _lrg_ground_core_load_column (buffer, n_soils, &tile->columns[i]);
			if (!lrg_state_buffer_check (buffer, error))
				return FALSE;
			if (wrong != NULL)
				return bad_state (error, wrong);
		}
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	count (next, masses);
	if (next->weather != NULL)
	{
		const gchar *wrong = _lrg_ground_weather_check_books (next);

		if (wrong != NULL)
			return bad_state (error, wrong);
	}
	for (i = 0; i < SOILS; i++)
	{
		next->books[i].present = masses[i];
		/* as unsigned numbers: damaged ones may run over */
		if ((guint64) next->books[i].natural + (guint64) next->books[i].added - (guint64) next->books[i].taken != (guint64) masses[i])
			return bad_state (error, "its books are wrong, or the cover is another");
	}
	{
		GPtrArray *tiles = self->tiles;

		self->tiles = next->tiles;
		next->tiles = tiles;
	}
	{
		/* a state without weather ends it */
		Weather *weather = self->weather;

		self->weather = next->weather;
		next->weather = weather;
	}
	memcpy (self->books, next->books, sizeof self->books);
	self->revision = next->revision;
	self->last = NULL;
	next->last = NULL;
	return TRUE;
}

static void
lrg_ground_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_ground_get_state_id;
	iface->save_state = lrg_ground_save_state;
	iface->load_state = lrg_ground_load_state;
}

/* ==== for shapes ==== */

/* Another nature: what was done is forgotten. */
void
_lrg_ground_core_forget (LrgGround *self)
{
	forget (self);
}

void
_lrg_ground_core_make_bare (LrgGround *self,
                            gint       x,
                            gint       z,
                            Column    *c,
                            gdouble   *deep)
{
	guint i;

	make_nature (self, x, z, FALSE, c, NULL);
	*deep = 0.0;
	for (i = 0; i < c->n; i++)
		*deep += c->layers[i].thickness;
}

Column *
_lrg_ground_core_need_column (LrgGround *self,
                              gint       x,
                              gint       z)
{
	return need_column (self, x, z);
}

void
_lrg_ground_core_replace (LrgGround    *self,
                          gint          x,
                          gint          z,
                          const Column *now)
{
	const gint    tx = floor_div (x, TILE);
	const gint    tz = floor_div (z, TILE);
	Tile         *tile = need_tile (self, tx, tz);
	const guint   row = (guint) (z - tz * TILE);
	const guint   index = row * TILE + (guint) (x - tx * TILE);
	const guint32 bit = 1u << (x - tx * TILE);
	Column       *c = &tile->columns[index];
	Damp          fresh;
	guint         k;

	tile->awake[row] &= ~bit;
	tile->moving[row] &= ~bit;
	if (now == NULL && (tile->touched[row] & bit) == 0)
		return;
	for (k = 0; k < c->n; k++)
	{
		self->books[c->soils[k]].taken += c->layers[k].mass;
		self->books[c->soils[k]].present -= c->layers[k].mass;
	}
	if (now == NULL)
	{
		tile->touched[row] &= ~bit;
		make_column (self, x, z, c, &fresh);
		if (tile->sky != NULL)
			_lrg_ground_weather_reset_column (self, tile, index, &fresh);
	}
	else
	{
		tile->touched[row] |= bit;
		memcpy (c->layers, now->layers, sizeof c->layers);
		memcpy (c->soils, now->soils, sizeof c->soils);
		c->n = now->n;
	}
	for (k = 0; k < c->n; k++)
	{
		self->books[c->soils[k]].added += c->layers[k].mass;
		self->books[c->soils[k]].present += c->layers[k].mass;
	}
	tile->revision = ++self->revision;
}

gint
_lrg_ground_core_get_nearest (LrgGround *self,
                              gdouble    where)
{
	return nearest (self, where);
}

gboolean
_lrg_ground_core_make_room (LrgGround *self,
                            Column    *c)
{
	return make_room (self, c);
}

/* ==== for weather ==== */

Column *
_lrg_ground_core_find_column (LrgGround  *self,
                              gint        x,
                              gint        z,
                              Tile      **out_tile)
{
	const gint tx = floor_div (x, TILE);
	const gint tz = floor_div (z, TILE);
	Tile      *tile = find_tile (self, tx, tz);

	*out_tile = tile;
	return tile != NULL ? &tile->columns[(z - tz * TILE) * TILE + (x - tx * TILE)] : NULL;
}

const Column *
_lrg_ground_core_see_column (LrgGround *self,
                             gint       x,
                             gint       z,
                             Column    *spare)
{
	return see_column (self, x, z, spare);
}

void
_lrg_ground_core_make_column (LrgGround *self,
                              gint       x,
                              gint       z,
                              Column    *c,
                              Damp      *damp)
{
	make_column (self, x, z, c, damp);
}

gdouble
_lrg_ground_core_get_top (const Column *c)
{
	return top_of (c);
}

void
_lrg_ground_core_put (LrgGround *self,
                      Column    *c,
                      guint      soil,
                      gint64     mass)
{
	put (self, c, soil, mass);
}

void
_lrg_ground_core_take (Column *c,
                       guint   which,
                       gint64  mass)
{
	take (c, which, mass);
}

void
_lrg_ground_core_thicken (Layer  *layer,
                          gint64  mass,
                          gdouble thickness,
                          gdouble borne)
{
	thicken (layer, mass, thickness, borne);
}

void
_lrg_ground_core_touch (LrgGround *self,
                        gint       x,
                        gint       z)
{
	touch (self, x, z);
}
