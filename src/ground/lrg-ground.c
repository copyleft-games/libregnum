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
 */

#include "../config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_CORE

#include "lrg-ground.h"
#include "lrg-ground-private.h"
#include "lrg-ground-core-private.h"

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
#define STATE_VERSION (1u)
#define STATE_WEATHER (2u)              /* the same with weather */

typedef struct
{
	gint   x;                       /* the column it leaves or comes to */
	gint   z;
	guint  soil;
	gint64 mass;
} Flow;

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

/* What is at a place by nature; @damp: its water, or NULL. */
static void
make_column (LrgGround *self,
             gint       x,
             gint       z,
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
	c->floor = (gfloat) (cover.surface - deep);
	c->natural = (gfloat) top_of (c);
	if (self->weather != NULL)
		_lrg_ground_weather_cover (self, c, damp);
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

/* Makes room for one more layer: of two layers of the same soil the upper one goes to the
 * lower.  Returns whether there is room. */
static gboolean
make_room (Column *c)
{
	guint i;
	guint k;

	if (c->n < LAYERS)
		return TRUE;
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
	guint         was;

	if (mass <= 0)
		return;
	if (c->n > 0 && c->soils[c->n - 1u] == soil)
	{
		Layer               *top = &c->layers[c->n - 1u];
		const LrgGroundSoil *is = &self->soils[soil];

		/* Loose soil on firm soil of its kind is a layer of its own while there is room for
		 * one: it slides and gives as what it is, not as the mean of both. */
		if (c->n == LAYERS || (gdouble) top->mass / (MG * self->area * top->thickness) < 0.5 * (is->loose + is->density))
		{
			thicken (top, mass, thickness, 0.0);
			return;
		}
	}
	was = c->n;
	if (!make_room (c))
	{
		const guint top = c->soils[c->n - 1u];

		/* a fifth soil: it is mixed into the one on top */
		self->books[soil].taken += mass;
		self->books[soil].present -= mass;
		self->books[top].added += mass;
		self->books[top].present += mass;
		thicken (&c->layers[c->n - 1u], mass, thickness, 0.0);
		return;
	}
	if (c->n < was && c->soils[c->n - 1u] == soil)
	{
		/* making room brought it to the top */
		thicken (&c->layers[c->n - 1u], mass, thickness, 0.0);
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

	self->cell = cell >= 0.02 ? MIN (cell, 2.0) : 0.02;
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
			}
			else
				make_column (self, x, z, &spare, NULL);
			cell->height = (gfloat) top_of (c);
			cell->natural = c->natural;
			cell->soil = cell->below = G_MAXUINT8;
			if (c->n > 0)
			{
				const Layer *top = &c->layers[c->n - 1u];

				cell->soil = c->soils[c->n - 1u];
				cell->thickness = top->thickness;
				cell->density = (gfloat) ((gdouble) top->mass / (MG * self->area * top->thickness));
			}
			if (c->n > 1u)
				cell->below = c->soils[c->n - 2u];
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

/* Presses a column with @pressure over a print; @pushed: gets the mass of each soil that
 * goes out sideways, or NULL to only ask; @changed: set when the column is another now,
 * also when it only has borne more; @work: gets J/m2, or NULL.  Returns m that its top goes
 * down. */
static gdouble
sink (LrgGround   *self,
      Column      *c,
      const Print *print,
      gdouble      pressure,
      gint64      *pushed,
      gboolean    *changed,
      gdouble     *work)
{
	gdouble above = 0.0;            /* m of soil that the load has spread through */
	gdouble under = 0.0;            /* m of that which are ground and not snow */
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
		const gdouble        p = pressure * 4.0 * print->half[0] * print->half[1] / (long_x * long_z);
		const gdouble        now = layer->thickness;
		const gdouble        width = MIN (long_x, long_z);
		gdouble              then = now;
		gdouble              bears = p;  /* what it will have borne */
		gdouble              was = 0.0;
		gdouble              deep = 0.0;
		gboolean             gives = p > layer->borne;

		if (weathered && p > 0.0)
		{
			/* What it has borne is kept as the way that it went, told in the strength that
			 * it has by nature: so ground that got wet gives again. */
			was = lrg_ground_soil_get_sinkage (soil, width, layer->borne);
			deep = _lrg_ground_weather_get_sinkage (self, c, i, under, width, long_x * long_z, p);
			gives = deep > was * (1.0 + 1e-6) + 1e-9;
			if (gives && pushed != NULL)
				bears = MIN ((soil->k_c / MAX (width, 1e-3) + soil->k_phi) * lrg_det_pow (deep, soil->n), 1e30);
		}
		else if (gives)
		{
			was = lrg_ground_soil_get_sinkage (soil, width, layer->borne);
			deep = lrg_ground_soil_get_sinkage (soil, width, p);
		}
		if (gives)
		{
			/* how thick it was before it bore anything: now = h h / (h + was) */
			const gdouble h = 0.5 * (now + sqrt (now * now + 4.0 * now * was));

			then = MIN (h * h / (h + deep), now);
			/* the mean of k z^n over the way, for the way that it is */
			if (work != NULL && weathered)
			{
				const gdouble part = was / deep;

				*work += (now - then) * p * (1.0 - part * lrg_det_pow (part, soil->n)) / ((soil->n + 1.0) * (1.0 - part));
			}
			else if (work != NULL && deep > was)
				*work += (now - then) * (p * deep - layer->borne * was) / ((soil->n + 1.0) * (deep - was));
			if (pushed != NULL)
			{
				const gdouble most = then * self->area * soil->tightest * MG;
				gdouble       stays = (gdouble) layer->mass * (1.0 - (1.0 - soil->packs) * (now - then) / now);
				gint64        goes;

				stays = MIN (stays, most);
				goes = CLAMP (layer->mass - (gint64) stays, 0, layer->mass);
				*changed = TRUE;
				pushed[c->soils[i]] += goes;
				layer->borne = (gfloat) bears;
				layer->thickness = (gfloat) then;
				layer->mass -= goes;
				if (layer->mass <= 0 || !(layer->thickness > 0.0f))
				{
					/* nothing is left between what presses and what lies below */
					pushed[c->soils[i]] += layer->mass;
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

gdouble
lrg_ground_press (LrgGround *self,
                  gdouble    x,
                  gdouble    z,
                  gdouble    half_x,
                  gdouble    half_z,
                  gdouble    turn,
                  gdouble    force)
{
	typedef struct { gint x; gint z; gdouble off; gdouble share; gboolean bears; } Under;
	g_autoptr(GArray) under = NULL;
	g_autoptr(GArray) ring = NULL;
	gint64  pushed[SOILS] = { 0 };
	Print   print;
	gdouble pressure;
	gdouble wide;
	gdouble reach;
	gdouble went = 0.0;
	gdouble sum[6] = { 0.0 };
	gdouble shares = 0.0;
	gdouble slope[2];
	gdouble mean;
	guint   bears;
	guint   i;
	guint   pass;
	gint    low[2];
	gint    high[2];
	gint    ix;
	gint    iz;

	g_return_val_if_fail (LRG_IS_GROUND (self), 0.0);
	if (!(fabs (x) <= FARTHEST) || !(fabs (z) <= FARTHEST) || !(fabs (turn) <= 1e6) || !(half_x > 0.0) || !(half_z > 0.0) || !(force > 0.0))
		return 0.0;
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
			Under         one = { ix, iz, 0.0, 0.0, TRUE };

			if (d <= 1e-9)
				g_array_append_val (under, one);
			else if (d > 0.5 * self->cell && d < wide + 0.5 * self->cell)
			{
				/* most right beside it */
				one.share = 1.0 - (d - 0.5 * self->cell) / wide;
				shares += one.share;
				g_array_append_val (ring, one);
			}
		}
	if (under->len == 0)
	{
		/* turned, a print of one column can lie between them */
		Under one = { nearest (self, x), nearest (self, z), 0.0, 0.0, TRUE };

		g_array_append_val (under, one);
	}

	/* What presses lies along the ground: how far each column stands out of the plane
	 * through all of them. */
	for (i = 0; i < under->len; i++)
	{
		Under        *one = &g_array_index (under, Under, i);
		const gdouble dx = one->x * self->cell - x;
		const gdouble dz = one->z * self->cell - z;

		one->off = top_of (need_column (self, one->x, one->z));
		sum[0] += one->off;
		sum[1] += dx;
		sum[2] += dz;
	}
	for (i = 0; i < 3u; i++)
		sum[i] /= under->len;
	{
		gdouble xx = 0.0, zz = 0.0, xz = 0.0, xh = 0.0, zh = 0.0, det;

		for (i = 0; i < under->len; i++)
		{
			const Under  *one = &g_array_index (under, Under, i);
			const gdouble dx = one->x * self->cell - x - sum[1];
			const gdouble dz = one->z * self->cell - z - sum[2];

			xx += dx * dx;
			zz += dz * dz;
			xz += dx * dz;
			xh += dx * (one->off - sum[0]);
			zh += dz * (one->off - sum[0]);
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
	}
	/* Columns that it does not come down to bear nothing; the others bear more. */
	bears = under->len;
	for (pass = 0; pass < 3u; pass++)
	{
		const gdouble p = pressure * under->len / bears;
		guint         still = 0;

		mean = 0.0;
		for (i = 0; i < under->len; i++)
		{
			const Under *one = &g_array_index (under, Under, i);

			if (one->bears)
				mean += one->off - sink (self, need_column (self, one->x, one->z), &print, p, NULL, NULL, NULL);
		}
		mean /= bears;
		for (i = 0; i < under->len; i++)
		{
			Under *one = &g_array_index (under, Under, i);

			one->bears = one->bears && one->off >= mean - 1e-9;
			still += one->bears ? 1u : 0u;
		}
		if (still == bears || still == 0)
			break;
		bears = still;
	}
	bears = 0;
	for (i = 0; i < under->len; i++)
		bears += g_array_index (under, Under, i).bears ? 1u : 0u;
	if (bears == 0)
		return 0.0;
	pressure *= (gdouble) under->len / bears;
	for (i = 0; i < under->len; i++)
	{
		const Under *one = &g_array_index (under, Under, i);
		gboolean     changed = FALSE;

		if (!one->bears)
			continue;
		went += sink (self, need_column (self, one->x, one->z), &print, pressure, pushed, &changed, NULL);
		if (changed)
			touch (self, one->x, one->z);
	}
	for (i = 0; i < SOILS; i++)
	{
		gint64 left = pushed[i];
		guint  k;

		for (k = 0; k < ring->len && left > 0; k++)
		{
			const Under *one = &g_array_index (ring, Under, k);
			gint64       mass = (gint64) ((gdouble) pushed[i] * one->share / shares);

			/* the last gets what rounding has left */
			mass = k + 1u == ring->len ? left : MIN (mass, left);
			if (mass <= 0)
				continue;
			put (self, need_column (self, one->x, one->z), i, mass);
			touch (self, one->x, one->z);
			left -= mass;
		}
	}
	return went / bears;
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
			h[w] -= sink (self, &c, foot, pressure, NULL, NULL, NULL);
	}
	return (h[0] * (1.0 - u) + h[1] * u) * (1.0 - v) + (h[2] * (1.0 - u) + h[3] * u) * v;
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

/* The columns that a print and @more m round it can reach */
static void
find_reach (const LrgGround      *self,
            const LrgGroundPrint *print,
            gdouble               more,
            gint                 *low,
            gint                 *high)
{
	const gdouble x = fabs (print->c) * print->half[0] + fabs (print->s) * print->half[1] + more;
	const gdouble z = fabs (print->s) * print->half[0] + fabs (print->c) * print->half[1] + more;

	low[0] = nearest (self, print->x - x);
	low[1] = nearest (self, print->z - z);
	high[0] = nearest (self, print->x + x);
	high[1] = nearest (self, print->z + z);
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

gdouble
_lrg_ground_press_strip (LrgGround            *self,
                         const LrgGroundPrint *strip,
                         const LrgGroundPrint *foot,
                         gdouble               pressure)
{
	g_autoptr(GArray) sides = g_array_new (FALSE, FALSE, sizeof (Flow));
	const gdouble wide = MAX (2.0 * strip->half[1], 1.5 * self->cell);
	gint64        pushed[SOILS] = { 0 };
	gdouble       work = 0.0;
	gdouble       shares = 0.0;
	gint64        all = 0;
	guint         i;
	gint          low[2];
	gint          high[2];
	gint          x;
	gint          z;

	find_reach (self, strip, wide, low, high);
	for (z = low[1]; z <= high[1]; z++)
		for (x = low[0]; x <= high[0]; x++)
		{
			const gdouble dx = x * self->cell - strip->x;
			const gdouble dz = z * self->cell - strip->z;
			const gdouble u = fabs (dx * strip->c + dz * strip->s) - strip->half[0];
			const gdouble v = fabs (dz * strip->c - dx * strip->s) - strip->half[1];
			gboolean      changed = FALSE;
			Column        spare;

			if (u > 1e-9)
				continue;
			if (v > 1e-9)
			{
				const Flow side = { x, z, 0, (gint64) (1e6 * (1.0 - v / wide)) };

				if (v < wide && side.mass > 0)
				{
					shares += (gdouble) side.mass;
					g_array_append_val (sides, side);
				}
				continue;
			}
			/* bare floor needs no tile */
			if (see_column (self, x, z, &spare)->n == 0)
				continue;
			(void) sink (self, need_column (self, x, z), foot, pressure, pushed, &changed, &work);
			if (changed)
				touch (self, x, z);
		}
	for (i = 0; i < SOILS; i++)
		all += pushed[i];
	if (sides->len == 0 && all > 0)
	{
		/* a strip that is shorter than a column can have none beside it */
		const Flow side = { nearest (self, strip->x), nearest (self, strip->z), 0, 1 };

		shares = 1.0;
		g_array_append_val (sides, side);
	}
	spread (self, sides, pushed, shares);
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
	gint    low[2];
	gint    high[2];
	gint    x;
	gint    z;

	find_reach (self, from, 0.0, low, high);
	for (z = low[1]; z <= high[1]; z++)
		for (x = low[0]; x <= high[0]; x++)
		{
			gdouble  left = thickness;
			gint64   got = 0;
			Column   spare;
			Column  *c;

			if (beside (self, from, x, z) > 1e-9 || see_column (self, x, z, &spare)->n == 0)
				continue;
			c = need_column (self, x, z);
			while (c->n > 0 && left > 0.0)
			{
				const guint   soil = c->soils[c->n - 1u];
				const Layer  *layer = &c->layers[c->n - 1u];
				const gdouble thick = layer->thickness;
				const gint64  mass = left >= thick ? layer->mass : (gint64) ((gdouble) layer->mass * left / thick);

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
	if (all == 0)
		return 0.0;
	falls = g_array_new (FALSE, FALSE, sizeof (Flow));
	find_reach (self, to, 0.0, low, high);
	for (z = low[1]; z <= high[1]; z++)
		for (x = low[0]; x <= high[0]; x++)
		{
			const Flow fall = { x, z, 0, 1 };

			if (beside (self, to, x, z) <= 1e-9)
				g_array_append_val (falls, fall);
		}
	if (falls->len == 0)
	{
		const Flow fall = { nearest (self, to->x), nearest (self, to->z), 0, 1 };

		g_array_append_val (falls, fall);
	}
	spread (self, falls, masses, falls->len);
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
			const gdouble y = edge->at[1] + aside * edge->tilt;
			const guint   place = (guint) CLAMP ((aside / edge->width + 0.5) * n, 0.0, (gdouble) (n - 1u));
			gdouble       above;
			gdouble       left;
			gboolean      any = FALSE;
			Column        spare;
			Column       *c;

			if (fabs (aside) > 0.5 * edge->width)
				continue;
			if (along > 0.0)
			{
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

				if (along >= -back - 1.5 * self->cell)
					g_array_append_val (behind, fall);
				continue;
			}
			if (top_of (see_column (self, x, z, &spare)) <= y + 1e-4 || see_column (self, x, z, &spare)->n == 0)
				continue;
			c = need_column (self, x, z);
			left = top_of (c) - y;
			above = left - edge->height;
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
				slope += (gdouble) *is * lrg_det_tan (self->soils[k].angle);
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
			const gdouble share = r < radius ? 1.0 - r * r / (radius * radius) : (far - r) / (far - radius);
			/* shares in millionths */
			const Flow    one = { ix, iz, 0, (gint64) (1e6 * share) };

			if (one.mass <= 0)
				continue;
			g_array_append_val (r < radius ? bowl : ring, one);
			if (r < radius)
				sum += share;
			else
				shares += (gdouble) one.mass;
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
			touch (self, ix, iz);
		}
	return highest;
}

/* ==== more and less of it ==== */

gdouble
lrg_ground_pour (LrgGround *self,
                 gdouble    x,
                 gdouble    z,
                 gdouble    radius,
                 guint      soil,
                 gdouble    mass)
{
	gint64  all;
	gint64  left;
	gdouble sum = 0.0;
	guint   pass;
	gint    low[2];
	gint    high[2];
	gint    ix;
	gint    iz;

	g_return_val_if_fail (LRG_IS_GROUND (self), 0.0);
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
		for (iz = low[1]; iz <= high[1]; iz++)
			for (ix = low[0]; ix <= high[0]; ix++)
			{
				const gdouble dx = ix * self->cell - x;
				const gdouble dz = iz * self->cell - z;
				const gdouble share = 1.0 - (dx * dx + dz * dz) / (radius * radius);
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

	self->work++;
	if (c->n == 0)
		return FALSE;
	layer = &c->layers[c->n - 1u];
	soil = &self->soils[c->soils[c->n - 1u]];
	if (IS_WEATHERED (c))
	{
		_lrg_ground_weather_get_strength (self, c, c->n - 1u, &now);
		soil = &now;
	}
	density = (gdouble) layer->mass / (MG * self->area * layer->thickness);
	stops = lrg_det_tan (soil->angle);
	starts = lrg_det_tan (MIN (soil->angle + STARTS, 1.5));
	/* Rankine: a cut stands to 4 c / (rho g) tan (45 + phi / 2) */
	upright = self->gravity > 0.0 ? 4.0 * _lrg_ground_soil_get_cohesion (soil, density) / (density * self->gravity) * lrg_det_tan (0.25 * G_PI + 0.5 * soil->angle) : 1e9;
	top = top_of (c);
	for (w = 0; w < 8u; w++)
	{
		const gdouble d = self->cell * (w < 4u ? 1.0 : G_SQRT2);
		Column        spare;
		const Column *to = see_column (self, x + ways[w][0], z + ways[w][1], &spare);
		const gdouble drop = top - top_of (to);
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
	if (gone == 0)
		return FALSE;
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
static const gchar *
load_column (LrgGround      *self,
             LrgStateBuffer *buffer,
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
		if (c->soils[k] >= self->n_soils)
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
			wrong = load_column (next, buffer, &tile->columns[i]);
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
