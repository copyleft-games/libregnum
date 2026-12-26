/* lrg-blood-floor.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Pools are kept in spots of 5 mm, in tiles that are made where something is: water
 * and what is dissolved in it by square metre, which flow together down the slope of
 * their surface (a thick film, 1 / 3 of h^3 g / nu) and onto dry floor only where they
 * are deeper than its contact angle holds.  Stains of drops and prints are kept as
 * shapes: a few bytes each, sharp from near.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../graphics/lrg-hash-noise-private.h"
#include "lrg-blood.h"
#include "lrg-substance-library.h"
#include "lrg-wound-private.h"
#include "lrg-wound-settings-private.h"

#define N         (128)                          /* spots along a tile */
#define CELL      ((gfloat) (LRG_BLOOD_TILE / N))
#define CELL_AREA (CELL * CELL)
#define DENSITY   (1060.0f)
#define FLOW      (3.6e5f)                       /* g / 3 nu, 1/(m s), at 9 mPa s: slow blood is thicker */
#define STILL     (12u)
#define WET       (0.02f)                        /* kg/m2: less is not a pool */
#define MOST_TILES (256u)
#define MOST_ROOM  (16)                          /* tiles that older blood makes room for at once */
#define FARTHEST   (1e5f)                        /* m from the middle of the plane: beyond it spots cannot be counted */
#define LARGEST    (5.0f)                        /* m, half of the longest print */
#define LARGEST_DROP (0.5f)                      /* m, half of the widest stain of a drop */
#define CLEAN      (1e-4f)                       /* kg/m2 of a spot that nobody can see */
#define FAINT      (2e-5f)                       /* the same of a stain */
#define TIDIES     (5.0)                         /* s between two looks for tiles with nothing on them */
#define FADES      (0.02)                        /* of its red: less is no other picture */
#define SAVE_FORMAT "(yddddda(iiayayayayay)a(dddddddddyyu))"

typedef struct
{
	gint    ix;
	gint    iz;
	gfloat  water[N * N];     /* kg/m2 */
	gfloat  solid[N * N];
	gfloat  sunk_water[N * N];
	gfloat  sunk_solid[N * N];
	gfloat  age[N * N];       /* s, the mean of what is there */
	guint8  row[N];           /* something is in it or beside it */
	gfloat  height[N * N];    /* m, of the bare floor: always the same ones */
	gfloat  hold[N * N];      /* kg/m2 that stand there before they run on */
	guint   version;
	gdouble shown_for;        /* s since the version changed */
	gdouble quiet;            /* s nothing came or moved */
	guint   awake;            /* small steps it is looked at still: 0 when all of it holds */
	guint8  moves[N];         /* the same by row */
	gdouble owed;             /* s of drying not worked out yet */
	gboolean flat;            /* over the limit: it dries, and flows no more */
	guint64 born;
	guint64 touched;          /* the turn blood came to it last: whose is lowest makes room first */
	gdouble faded;            /* how brown its youngest blood was when the version changed */
	gboolean full;            /* there is something on it; only while tiles are looked through */
} Tile;

typedef enum { STAIN_DROP, STAIN_SOLE, STAIN_HAND, STAIN_SMEAR } StainKind;

typedef struct
{
	gfloat  u;                /* m on the plane */
	gfloat  v;
	gfloat  half[2];          /* m along and across */
	gfloat  turn;             /* radians */
	gfloat  water;            /* kg */
	gfloat  solid;
	gfloat  speed;            /* m/s it landed with */
	gdouble born;             /* on the clock of the floor */
	guint32 seed;
	guint8  kind;
	guint8  skew;             /* 0 round .. 255 a long tail */
} Stain;

struct _LrgBloodFloor
{
	GObject           parent_instance;

	LrgWoundSettings *settings;
	gfloat            origin[3];
	gfloat            normal[3];
	gfloat            along[3];
	gfloat            across[3];
	gboolean          level;

	gfloat            capacity;       /* kg/m2 */
	gfloat            uptake;         /* kg/(m2 s^1/2) */
	gfloat            spread;         /* m2/s in it */
	gfloat            hold;           /* kg/m2 that stand before they run on */
	gfloat            under[3];       /* its colour */
	gfloat            rough;          /* 0 .. 1: how ragged edges are */
	gfloat            joints[2];
	gfloat            joint_width;
	gfloat            joint_depth;
	gdouble           drying;         /* kg/(m2 s) of a wide wet surface */

	GPtrArray        *tiles;
	GHashTable       *index;          /* (ix, iz) packed -> Tile */
	GArray           *stains;
	guint             first_stain;    /* the oldest, when the ring is full */
	gdouble           clock;
	guint64           last;
	guint64           turn;           /* counts what came, for Tile.touched */
	guint             versions;       /* no two pictures of any two tiles have the same */
	gdouble           tidied;         /* on the clock: when tiles were looked through last */
	LrgBloodTotals    totals;
};

G_DEFINE_FINAL_TYPE (LrgBloodFloor, lrg_blood_floor, G_TYPE_OBJECT)

GType
lrg_blood_print_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_BLOOD_PRINT_SOLE, "LRG_BLOOD_PRINT_SOLE", "sole" }, { LRG_BLOOD_PRINT_HAND, "LRG_BLOOD_PRINT_HAND", "hand" },
			{ LRG_BLOOD_PRINT_SMEAR, "LRG_BLOOD_PRINT_SMEAR", "smear" }, { 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgBloodPrint", values));
	}
	return (GType) type;
}

/* ==========================================================================
 * Chance
 * ========================================================================== */

static gfloat
chance (gint    x,
        gint    y,
        guint32 seed)
{
	return (gfloat) (lrg_hash_mix ((guint32) x * 0x8da6b343U ^ (guint32) y * 0xd8163841U ^ seed * 0xcb1ab31fU) >> 8) / 16777216.0f;
}

/* smooth, -1 .. 1, one hill each unit */
static gfloat
noise (gfloat  x,
       gfloat  y,
       guint32 seed)
{
	const gfloat fx = floorf (x);
	const gfloat fy = floorf (y);
	const gint   ix = (gint) fx;
	const gint   iy = (gint) fy;
	gfloat       u = x - fx;
	gfloat       v = y - fy;

	u = u * u * (3.0f - 2.0f * u);
	v = v * v * (3.0f - 2.0f * v);
	return 2.0f * ((1.0f - v) * ((1.0f - u) * chance (ix, iy, seed) + u * chance (ix + 1, iy, seed))
	               + v * ((1.0f - u) * chance (ix, iy + 1, seed) + u * chance (ix + 1, iy + 1, seed))) - 1.0f;
}

static void lay_floors (LrgBloodFloor *self);

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_blood_floor_finalize (GObject *object)
{
	LrgBloodFloor *self = LRG_BLOOD_FLOOR (object);

	g_clear_object (&self->settings);
	g_hash_table_unref (self->index);
	g_ptr_array_unref (self->tiles);
	g_array_unref (self->stains);
	G_OBJECT_CLASS (lrg_blood_floor_parent_class)->finalize (object);
}

static void
lrg_blood_floor_class_init (LrgBloodFloorClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_blood_floor_finalize;
}

static void
lrg_blood_floor_init (LrgBloodFloor *self)
{
	self->tiles = g_ptr_array_new_with_free_func (g_free);
	self->index = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->stains = g_array_new (FALSE, FALSE, sizeof (Stain));
	self->drying = 2.9e-5;      /* 22 degrees, half as damp as it can be, a still room */
	(void) lrg_blood_floor_set_material (self, "tile");
}

LrgBloodFloor *
lrg_blood_floor_new (const gfloat *origin,
                     const gfloat *normal)
{
	LrgBloodFloor *self = g_object_new (LRG_TYPE_BLOOD_FLOOR, NULL);
	gfloat         length;
	guint          k;

	g_return_val_if_fail (origin != NULL && normal != NULL, self);

	length = sqrtf (normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
	for (k = 0; k < 3; k++)
	{
		self->origin[k] = isfinite (origin[k]) ? origin[k] : 0.0f;
		self->normal[k] = length > 1e-6f && isfinite (length) ? normal[k] / length : k == 1 ? 1.0f : 0.0f;
	}
	/* along x where that lies in it, else along z */
	{
		const gfloat axis[3] = { fabsf (self->normal[0]) < 0.9f ? 1.0f : 0.0f, 0.0f, fabsf (self->normal[0]) < 0.9f ? 0.0f : 1.0f };
		const gfloat d = axis[0] * self->normal[0] + axis[2] * self->normal[2];

		for (k = 0; k < 3; k++)
			self->along[k] = axis[k] - d * self->normal[k];
		length = sqrtf (self->along[0] * self->along[0] + self->along[1] * self->along[1] + self->along[2] * self->along[2]);
		for (k = 0; k < 3; k++)
			self->along[k] /= length;
	}
	/* on a floor: x and z */
	self->across[0] = self->along[1] * self->normal[2] - self->along[2] * self->normal[1];
	self->across[1] = self->along[2] * self->normal[0] - self->along[0] * self->normal[2];
	self->across[2] = self->along[0] * self->normal[1] - self->along[1] * self->normal[0];
	self->level = self->normal[1] > 0.94f;
	return self;
}

void
lrg_blood_floor_set_settings (LrgBloodFloor    *self,
                              LrgWoundSettings *settings)
{
	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self));
	g_set_object (&self->settings, settings);
}

void
lrg_blood_floor_set_substance (LrgBloodFloor       *self,
                               LrgSubstanceAskFunc  ask,
                               gpointer             substance)
{
	gdouble density;
	gdouble capacity;
	gdouble uptake;
	gdouble angle;
	gdouble deep;

	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self) && ask != NULL);

	density = ask (substance, "density", NAN, NAN, NAN);
	capacity = ask (substance, "water-capacity", NAN, NAN, NAN);
	uptake = ask (substance, "water-uptake", NAN, NAN, NAN);
	angle = ask (substance, "water-angle", NAN, NAN, NAN);
	density = density > 0.0 && isfinite (density) ? density : 2000.0;
	capacity = capacity > 0.0 && isfinite (capacity) ? capacity : 0.0;
	uptake = uptake > 0.0 && isfinite (uptake) ? uptake : 0.0;
	/* it goes some millimetres deep before it sets, further where it goes fast; the pile
	 * of a carpet is open from above: guesses */
	deep = CLAMP (uptake * 0.2, 2e-4, 0.02);
	if (capacity > 0.9)
	{
		deep = 0.006;
		uptake *= 6.0;
	}
	self->capacity = (gfloat) (capacity * density * deep);
	self->uptake = (gfloat) (uptake * LRG_BLOOD_BY_WATER);
	self->spread = (gfloat) (capacity > 0.0 ? CLAMP (uptake * uptake / (capacity * density * capacity * density) / 0.45, 0.0, 1e-5)
	                                          * LRG_BLOOD_BY_WATER * LRG_BLOOD_BY_WATER : 0.0);
	/* 2 lc sin (a / 2): blood on something smooth has 36 degrees; by how much worse than
	 * tile water wets it more */
	angle = _lrg_wound_settings_k (self->settings, WOUND_K_POOL_ANGLE) + (isfinite (angle) ? 0.5 * MAX (angle - 60.0, 0.0) : 0.0);
	self->hold = (gfloat) (2.0 * 2.337e-3 * sin (0.5 * CLAMP (angle, 5.0, 170.0) * G_PI / 180.0) * DENSITY);
	self->rough = (gfloat) CLAMP (uptake * 4.0, 0.0, 1.0);
	lay_floors (self);
}

static void
color_of (LrgSubstance *substance,
          gfloat       *out)
{
	gfloat rgba[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
	guint  k;

	(void) lrg_substance_get_color (substance, lrg_substance_property_find ("color"), rgba);
	for (k = 0; k < 3; k++)
		out[k] = rgba[k] <= 0.04045f ? rgba[k] / 12.92f : powf ((rgba[k] + 0.055f) / 1.055f, 2.4f);
}

gboolean
lrg_blood_floor_set_material (LrgBloodFloor *self,
                              const gchar   *name)
{
	LrgSubstance *substance;

	g_return_val_if_fail (LRG_IS_BLOOD_FLOOR (self), FALSE);

	substance = name != NULL ? lrg_substance_library_get (lrg_substance_library_get_default (), name, NULL) : NULL;
	if (substance == NULL)
		return FALSE;
	lrg_blood_floor_set_substance (self, lrg_substance_ask, substance);
	color_of (substance, self->under);
	return TRUE;
}

void
lrg_blood_floor_set_joints (LrgBloodFloor *self,
                            const gfloat  *spacing,
                            gdouble        width,
                            gdouble        depth)
{
	guint k;

	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self) && spacing != NULL);
	for (k = 0; k < 2; k++)
		self->joints[k] = isfinite (spacing[k]) && spacing[k] > 0.01f ? spacing[k] : 0.0f;
	self->joint_width = (gfloat) (isfinite (width) ? CLAMP (width, 0.0, 0.1) : 0.0);
	self->joint_depth = (gfloat) (isfinite (depth) ? CLAMP (depth, 0.0, 0.1) : 0.0);
	lay_floors (self);
}

void
lrg_blood_floor_set_air (LrgBloodFloor *self,
                         gdouble        difference,
                         gdouble        transfer)
{
	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self));
	if (isfinite (difference * transfer))
		self->drying = CLAMP (difference * transfer, 0.0, 1.0);
}

/* ==========================================================================
 * Tiles
 * ========================================================================== */

/* How much lower than the floor beside it a joint is there, m. */
static gfloat
joint_at (LrgBloodFloor *self,
          gint           x,
          gint           y)
{
	const gfloat at[2] = { ((gfloat) x + 0.5f) * CELL, ((gfloat) y + 0.5f) * CELL };
	gfloat       deep = 0.0f;
	guint        k;

	for (k = 0; k < 2; k++)
		if (self->joints[k] > 0.0f)
		{
			const gfloat far = fabsf (at[k] - self->joints[k] * roundf (at[k] / self->joints[k]));

			if (far < 0.5f * MAX (self->joint_width, CELL))
				deep = MAX (deep, MIN (self->joint_depth, 1e-3f) * MIN (1.0f, self->joint_width / CELL + 0.3f));
		}
	return deep;
}

/* noise() at (@u[x], @v[y]) for all spots of a tile, times @gain, onto @out: what its hills
 * have in common is worked out once. */
static void
add_hills (gfloat       *out,
           const gfloat *u,
           const gfloat *v,
           guint32       seed,
           gfloat        gain)
{
	gint   cell[N];
	gfloat across[N];
	guint  x;
	guint  y;

	for (x = 0; x < N; x++)
	{
		const gfloat f = floorf (u[x]);
		const gfloat t = u[x] - f;

		cell[x] = (gint) f;
		across[x] = t * t * (3.0f - 2.0f * t);
	}
	for (y = 0; y < N; y++)
	{
		const gfloat f = floorf (v[y]);
		const gint   iy = (gint) f;
		gfloat       t = v[y] - f;
		gfloat       corner[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

		t = t * t * (3.0f - 2.0f * t);
		for (x = 0; x < N; x++)
		{
			const gfloat s = across[x];

			if (x == 0 || cell[x] != cell[x - 1])
			{
				corner[0] = chance (cell[x], iy, seed);
				corner[1] = chance (cell[x] + 1, iy, seed);
				corner[2] = chance (cell[x], iy + 1, seed);
				corner[3] = chance (cell[x] + 1, iy + 1, seed);
			}
			out[y * N + x] += gain * (2.0f * ((1.0f - t) * ((1.0f - s) * corner[0] + s * corner[1]) + t * ((1.0f - s) * corner[2] + s * corner[3])) - 1.0f);
		}
	}
}

/* How high the floor is, m: no floor is level, and joints are low; and how much stands
 * where before it runs on. */
static void
lay_floor (LrgBloodFloor *self,
           Tile          *tile)
{
	static const gfloat height_every[3] = { 0.31f, 0.083f, 0.02f };
	static const gfloat hold_every[2] = { 0.23f, 0.09f };
	const gfloat        height_much[3] = { 4.5e-4f, 1.6e-4f, 3e-4f * self->rough };
	const gfloat        hold_much[2] = { 0.14f, 0.20f };       /* a guess, the same for all: nothing was found on it */
	const gboolean      jointed = self->joints[0] > 0.0f || self->joints[1] > 0.0f;
	gfloat              u[N];
	gfloat              v[N];
	guint               k;
	gint                i;

	if (!self->level)
		return;
	memset (tile->height, 0, sizeof tile->height);
	for (i = 0; i < N * N; i++)
		tile->hold[i] = 1.0f;
	for (k = 0; k < 3; k++)
	{
		for (i = 0; i < N; i++)
		{
			u[i] = ((gfloat) (tile->ix * N + i) + 0.5f) * CELL / height_every[k];
			v[i] = ((gfloat) (tile->iz * N + i) + 0.5f) * CELL / height_every[k];
		}
		add_hills (tile->height, u, v, 11 + k, height_much[k]);
	}
	/* an edge sticks more here than there */
	for (k = 0; k < 2; k++)
	{
		for (i = 0; i < N; i++)
		{
			u[i] = (gfloat) (tile->ix * N + i) * hold_every[k];
			v[i] = (gfloat) (tile->iz * N + i) * hold_every[k];
		}
		add_hills (tile->hold, u, v, 21 + k, hold_much[k]);
	}
	for (i = 0; i < N * N; i++)
	{
		const gfloat joint = jointed ? joint_at (self, tile->ix * N + i % N, tile->iz * N + i / N) : 0.0f;

		tile->height[i] -= joint;
		/* a joint fills, and leads some of it on; but the edge of a pool pulls itself round
		 * over it, so that what stands in a joint alone runs hardly further than what is
		 * beside it (how much: a guess) */
		tile->hold[i] = 0.85f * DENSITY * joint + self->hold * tile->hold[i];
	}
}

/* What the floor is made of changed. */
static void
lay_floors (LrgBloodFloor *self)
{
	guint i;

	for (i = 0; i < self->tiles->len; i++)
		lay_floor (self, g_ptr_array_index (self->tiles, i));
}

static Tile *
tile_at (LrgBloodFloor *self,
         gint           ix,
         gint           iz,
         gboolean       make)
{
	const gint64 key = ((gint64) ix << 32) | (guint32) iz;
	Tile        *tile = g_hash_table_lookup (self->index, &key);

	if (tile != NULL || !make || self->tiles->len >= MOST_TILES)
		return tile;
	tile = g_new0 (Tile, 1);
	tile->ix = ix;
	tile->iz = iz;
	tile->born = ++self->last;
	tile->version = ++self->versions;
	tile->touched = ++self->turn;
	tile->owed = 0.02 * (gdouble) (tile->born % 5);
	lay_floor (self, tile);
	g_ptr_array_add (self->tiles, tile);
	g_hash_table_insert (self->index, g_memdup2 (&key, sizeof key), tile);
	return tile;
}

static void
onto_plane (LrgBloodFloor *self,
            const gfloat  *p,
            gfloat        *u,
            gfloat        *v)
{
	gfloat q[3];
	guint  k;

	for (k = 0; k < 3; k++)
		q[k] = p[k] - self->origin[k];
	*u = q[0] * self->along[0] + q[1] * self->along[1] + q[2] * self->along[2];
	*v = q[0] * self->across[0] + q[1] * self->across[1] + q[2] * self->across[2];
}

/* Whether spots and tiles can be counted there: beyond, numbers no longer go into ours. */
static gboolean
is_within (gfloat u,
           gfloat v)
{
	return fabsf (u) <= FARTHEST && fabsf (v) <= FARTHEST;
}

/* The spot (x, y) counted over all tiles. */
static Tile *
spot_at (LrgBloodFloor *self,
         gint           x,
         gint           y,
         gboolean       make,
         guint         *cell)
{
	const gint ix = x >= 0 ? x / N : -((-x + N - 1) / N);
	const gint iz = y >= 0 ? y / N : -((-y + N - 1) / N);

	*cell = (guint) (y - iz * N) * N + (guint) (x - ix * N);
	return tile_at (self, ix, iz, make);
}

static void
add_to_spot (LrgBloodFloor *self,
             Tile          *tile,
             guint          cell,
             gfloat         water,
             gfloat         solid,
             gfloat         age)
{
	const gfloat was = tile->water[cell] + tile->solid[cell];
	const gfloat more = water + solid;

	if (!(more > 0.0f))
		return;
	tile->age[cell] = (tile->age[cell] * was + age * more) / (was + more);
	tile->water[cell] += water;
	tile->solid[cell] += solid;
	tile->row[cell / N] = 1;
	tile->quiet = 0.0;
	tile->touched = ++self->turn;
	tile->awake = STILL;
	tile->moves[cell / N] = STILL;
}

/* Puts kg in a disc of the grid; what finds no tile is counted as taken away. */
static void
add_disc (LrgBloodFloor *self,
          gfloat         u,
          gfloat         v,
          gfloat         radius,
          gfloat         water,
          gfloat         solid,
          gfloat         age)
{
	const gfloat reach = MAX (radius, 0.6f * CELL);
	const gint   x0 = (gint) floorf ((u - reach) / CELL);
	const gint   x1 = (gint) floorf ((u + reach) / CELL);
	const gint   y0 = (gint) floorf ((v - reach) / CELL);
	const gint   y1 = (gint) floorf ((v + reach) / CELL);
	gfloat       sum = 0.0f;
	gint         x;
	gint         y;
	guint        turn;

	for (turn = 0; turn < 2; turn++)
		for (y = y0; y <= y1; y++)
			for (x = x0; x <= x1; x++)
			{
				const gfloat du = ((gfloat) x + 0.5f) * CELL - u;
				const gfloat dv = ((gfloat) y + 0.5f) * CELL - v;
				const gfloat w = MAX (1.0f - (du * du + dv * dv) / (reach * reach), 0.0f) + 1e-4f;
				guint        cell;
				Tile        *tile;

				if (turn == 0)
				{
					sum += w;
					continue;
				}
				tile = spot_at (self, x, y, TRUE, &cell);
				if (tile != NULL)
					add_to_spot (self, tile, cell, water * w / sum / CELL_AREA, solid * w / sum / CELL_AREA, age);
				else
					self->totals.taken += (water + solid) * w / sum;
			}
}

/* ==========================================================================
 * Stains
 * ========================================================================== */

/* The tiles round a place: the first and the last along, the first and the last across. */
static void
box_of (gfloat  u,
        gfloat  v,
        gfloat  reach,
        gint   *box)
{
	box[0] = (gint) floorf ((u - reach) / (gfloat) LRG_BLOOD_TILE);
	box[1] = (gint) floorf ((u + reach) / (gfloat) LRG_BLOOD_TILE);
	box[2] = (gint) floorf ((v - reach) / (gfloat) LRG_BLOOD_TILE);
	box[3] = (gint) floorf ((v + reach) / (gfloat) LRG_BLOOD_TILE);
}

/* The tiles a stain is seen on. */
static gfloat
reach_of (const Stain *stain)
{
	return 1.6f * MAX (stain->half[0], stain->half[1]) + 0.004f;
}

static gboolean
is_in_box (const Tile *tile,
           const gint *box)
{
	return tile->ix >= box[0] && tile->ix <= box[1] && tile->iz >= box[2] && tile->iz <= box[3];
}

static void
touch_around (LrgBloodFloor *self,
              const Stain   *stain,
              gboolean       make)
{
	gint box[4];
	gint x;
	gint y;

	box_of (stain->u, stain->v, reach_of (stain), box);
	for (y = box[2]; y <= box[3]; y++)
		for (x = box[0]; x <= box[1]; x++)
		{
			Tile *tile = tile_at (self, x, y, make);

			if (tile != NULL)
			{
				tile->version = ++self->versions;
				tile->shown_for = 0.0;
				if (make)
					tile->touched = ++self->turn;
			}
		}
}

/* Takes stains away: those that reach onto @under, or without one those that nobody sees
 * any more.  The others stay in the order they came in. */
static void
drop_stains (LrgBloodFloor *self,
             const Tile    *under)
{
	const guint n = self->stains->len;
	GArray     *kept = NULL;
	guint       i;

	for (i = 0; i < n; i++)
	{
		/* a full ring has its oldest somewhere in the middle */
		const Stain *stain = &g_array_index (self->stains, Stain, (self->first_stain + i) % n);
		gint         box[4];
		gboolean     goes;

		if (under != NULL)
		{
			box_of (stain->u, stain->v, reach_of (stain), box);
			goes = is_in_box (under, box);
		}
		else
			goes = stain->water + stain->solid < FAINT * (gfloat) G_PI * stain->half[0] * stain->half[1];
		if (goes && kept == NULL)
		{
			guint k;

			kept = g_array_new (FALSE, FALSE, sizeof (Stain));
			for (k = 0; k < i; k++)
				g_array_append_val (kept, g_array_index (self->stains, Stain, (self->first_stain + k) % n));
		}
		if (goes)
		{
			self->totals.taken += stain->water + stain->solid;
			touch_around (self, stain, FALSE);
		}
		else if (kept != NULL)
			g_array_append_vals (kept, stain, 1);
	}
	if (kept == NULL)
		return;
	g_array_unref (self->stains);
	self->stains = kept;
	self->first_stain = 0;
}

/* Gives a tile back; what is still on it counts as taken away. */
static void
let_go_of (LrgBloodFloor *self,
           guint          number)
{
	Tile        *tile = g_ptr_array_index (self->tiles, number);
	const gint64 key = ((gint64) tile->ix << 32) | (guint32) tile->iz;
	gdouble      sum = 0.0;
	guint        i;

	for (i = 0; i < N * N; i++)
		sum += tile->water[i] + tile->solid[i] + tile->sunk_water[i] + tile->sunk_solid[i];
	self->totals.taken += sum * CELL_AREA;
	g_hash_table_remove (self->index, &key);
	g_ptr_array_remove_index (self->tiles, number);
}

/* Whether a spot of the field has something on it or in it; @wet: that may still run on. */
static gboolean
has_any (const Tile *tile,
         gboolean    wet)
{
	guint i;

	for (i = 0; i < N * N; i++)
	{
		if (tile->row[i / N] == 0)
		{
			i += N - 1;
			continue;
		}
		if (tile->water[i] + tile->sunk_water[i] + (wet ? 0.0f : tile->solid[i] + tile->sunk_solid[i]) > CLEAN)
			return TRUE;
	}
	return FALSE;
}

/* Whether a pool beside it may still come over. */
static gboolean
is_awaited (LrgBloodFloor *self,
            const Tile    *tile)
{
	gint x;
	gint y;

	for (y = -1; y <= 1; y++)
		for (x = -1; x <= 1; x++)
		{
			const Tile *other = tile_at (self, tile->ix + x, tile->iz + y, FALSE);

			if (other != NULL && other != tile && has_any (other, TRUE))
				return TRUE;
		}
	return FALSE;
}

void
_lrg_blood_floor_tidy (LrgBloodFloor *self)
{
	guint i;

	self->tidied = self->clock;
	drop_stains (self, NULL);
	for (i = 0; i < self->tiles->len; i++)
	{
		Tile *tile = g_ptr_array_index (self->tiles, i);

		tile->full = has_any (tile, FALSE);
	}
	for (i = 0; i < self->stains->len; i++)
	{
		const Stain *stain = &g_array_index (self->stains, Stain, i);
		gint         box[4];
		gint         x;
		gint         y;

		box_of (stain->u, stain->v, reach_of (stain), box);
		for (y = box[2]; y <= box[3]; y++)
			for (x = box[0]; x <= box[1]; x++)
			{
				Tile *tile = tile_at (self, x, y, FALSE);

				if (tile != NULL)
					tile->full = TRUE;
			}
	}
	for (i = self->tiles->len; i-- > 0;)
	{
		const Tile *tile = g_ptr_array_index (self->tiles, i);

		if (!tile->full && !is_awaited (self, tile))
			let_go_of (self, i);
	}
}

/* Gives back the tile that no blood came to for longest, and the stains on it.  One within
 * @box is needed. */
static gboolean
let_go_oldest (LrgBloodFloor *self,
               const gint    *box)
{
	gint  oldest = -1;
	guint i;

	for (i = 0; i < self->tiles->len; i++)
	{
		const Tile *tile = g_ptr_array_index (self->tiles, i);

		if ((box == NULL || !is_in_box (tile, box))
		    && (oldest < 0 || tile->touched < ((const Tile *) g_ptr_array_index (self->tiles, oldest))->touched))
			oldest = (gint) i;
	}
	if (oldest < 0)
		return FALSE;
	drop_stains (self, g_ptr_array_index (self->tiles, oldest));
	let_go_of (self, (guint) oldest);
	return TRUE;
}

gboolean
_lrg_blood_floor_let_go_oldest (LrgBloodFloor *self)
{
	return let_go_oldest (self, NULL);
}

guint64
_lrg_blood_floor_get_tile_name (LrgBloodFloor *self,
                                guint          tile)
{
	return tile < self->tiles->len ? ((const Tile *) g_ptr_array_index (self->tiles, tile))->born : 0;
}

static guint
count_missing (LrgBloodFloor *self,
               const gint    *box)
{
	guint n = 0;
	gint  x;
	gint  y;

	for (y = box[2]; y <= box[3]; y++)
		for (x = box[0]; x <= box[1]; x++)
			n += tile_at (self, x, y, FALSE) == NULL;
	return n;
}

/* Room for tiles at a place where blood is about to come, or it would never be seen there:
 * of tiles with nothing on them, else of the oldest.  Stains and tiles may be gone after
 * this: call it before pointers to them are taken. */
static void
make_room (LrgBloodFloor *self,
           gfloat         u,
           gfloat         v,
           gfloat         reach)
{
	gint box[4];

	if (self->tiles->len + MOST_ROOM <= MOST_TILES)
		return;
	box_of (u, v, reach, box);
	/* something as large as that does without */
	if ((box[1] - box[0] + 1) * (box[3] - box[2] + 1) > MOST_ROOM || self->tiles->len + count_missing (self, box) <= MOST_TILES)
		return;
	if (self->clock > self->tidied + 1.0)
		_lrg_blood_floor_tidy (self);
	while (self->tiles->len + count_missing (self, box) > MOST_TILES)
		if (!let_go_oldest (self, box))
			break;
}

static void
add_stain (LrgBloodFloor *self,
           const Stain   *stain)
{
	const guint most = _lrg_wound_settings_limit (self->settings, WOUND_LIMIT_STAINS);

	make_room (self, stain->u, stain->v, reach_of (stain));
	if (self->stains->len < most)
	{
		g_array_append_val (self->stains, *stain);
	}
	else
	{
		/* the oldest goes; what it held is gone with it, as if somebody had wiped it */
		Stain *old = &g_array_index (self->stains, Stain, self->first_stain % self->stains->len);

		touch_around (self, old, FALSE);
		self->totals.taken += old->water + old->solid;
		*old = *stain;
		self->first_stain = (self->first_stain + 1) % self->stains->len;
	}
	touch_around (self, stain, TRUE);
}

/* The mass of the pool at a place, kg/m2. */
static gfloat
pool_at (LrgBloodFloor *self,
         gfloat         u,
         gfloat         v)
{
	guint cell;
	Tile *tile = spot_at (self, (gint) floorf (u / CELL), (gint) floorf (v / CELL), FALSE, &cell);

	return tile != NULL ? tile->water[cell] + tile->solid[cell] : 0.0f;
}

void
lrg_blood_floor_add_drop (LrgBloodFloor *self,
                          const gfloat  *position,
                          const gfloat  *velocity,
                          gdouble        volume)
{
	const gdouble solids = _lrg_wound_settings_k (self->settings, WOUND_K_SOLIDS);
	Stain         stain;
	gfloat        fast;
	gfloat        down;
	gfloat        a;
	gfloat        b;
	gdouble       width;
	gdouble       length;
	gfloat        mass;
	guint         i;

	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self) && position != NULL && velocity != NULL);

	if (!(volume > 0.0) || !isfinite (volume) || !isfinite (position[0] + position[1] + position[2]))
		return;
	volume = MIN (volume, 1.0);
	memset (&stain, 0, sizeof stain);
	onto_plane (self, position, &stain.u, &stain.v);
	if (!is_within (stain.u, stain.v))
		return;
	mass = (gfloat) (volume * DENSITY);
	self->totals.added += mass;
	/* before stains are gone through: some may have to go for it */
	make_room (self, stain.u, stain.v, 0.05f);
	fast = sqrtf (velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
	if (!isfinite (fast))
		fast = 0.0f;
	down = fast > 1e-4f ? fabsf (velocity[0] * self->normal[0] + velocity[1] * self->normal[1] + velocity[2] * self->normal[2]) / fast : 1.0f;
	a = velocity[0] * self->along[0] + velocity[1] * self->along[1] + velocity[2] * self->along[2];
	b = velocity[0] * self->across[0] + velocity[1] * self->across[1] + velocity[2] * self->across[2];

	/* onto a pool */
	if (self->level && pool_at (self, stain.u, stain.v) > 0.25f * self->hold)
	{
		add_disc (self, stain.u, stain.v, 0.006f, mass * (gfloat) (1.0 - solids), mass * (gfloat) solids, 0.0f);
		return;
	}
	/* onto stains that are wet: more than some drops at one place are a pool */
	if (self->level)
	{
		const gfloat go = 0.85f;     /* the shape of what was there stays below it */
		gfloat       there = 0.0f;
		guint        turn;

		for (turn = 0; turn < 2; turn++)
		{
			for (i = 0; i < self->stains->len; i++)
			{
				Stain       *old = &g_array_index (self->stains, Stain, i);
				const gfloat du = old->u - stain.u;
				const gfloat dv = old->v - stain.v;
				const gfloat r2 = old->half[0] * old->half[1];

				if (old->kind != STAIN_DROP || du * du + dv * dv > r2 || old->water < 0.4f * (old->water + old->solid))
					continue;
				if (turn == 0)
				{
					there += (old->water + old->solid) / ((gfloat) G_PI * r2);
					continue;
				}
				add_disc (self, old->u, old->v, 0.9f * sqrtf (r2), old->water * go, old->solid * go, (gfloat) (self->clock - old->born));
				old->water *= 1.0f - go;
				old->solid *= 1.0f - go;
				touch_around (self, old, TRUE);
			}
			if (!(there > 0.30f * self->hold))
				break;
		}
		if (turn == 2)
		{
			add_disc (self, stain.u, stain.v, 0.006f, mass * (gfloat) (1.0 - solids), mass * (gfloat) solids, 0.0f);
			return;
		}
	}
	lrg_blood_get_stain (volume, fast, asin (CLAMP (down, 0.0f, 1.0f)), &width, &length);
	/* threads take from the edge: a stain on cloth or a rough floor is smaller */
	stain.half[0] = MIN (0.5f * (gfloat) (length * (1.0 - 0.25 * self->rough)), LARGEST_DROP);
	stain.half[1] = MIN (0.5f * (gfloat) (width * (1.0 - 0.25 * self->rough)), LARGEST_DROP);
	stain.turn = atan2f (b, a);
	stain.speed = fast * down;
	stain.skew = (guint8) (255.0f * CLAMP (1.0f - down, 0.0f, 1.0f));
	stain.water = mass * (gfloat) (1.0 - solids);
	stain.solid = mass * (gfloat) solids;
	stain.born = self->clock;
	stain.seed = lrg_hash_mix ((guint32) ++self->last * 2654435761U ^ (guint32) (gint) (stain.u * 1e4f));
	add_stain (self, &stain);
}

void
lrg_blood_floor_pour (LrgBloodFloor *self,
                      const gfloat  *position,
                      gdouble        radius,
                      gdouble        volume)
{
	const gdouble solids = _lrg_wound_settings_k (self->settings, WOUND_K_SOLIDS);
	gfloat        u;
	gfloat        v;

	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self) && position != NULL);

	if (!(volume > 0.0) || !isfinite (volume) || !isfinite (position[0] + position[1] + position[2]))
		return;
	volume = MIN (volume, 1.0);
	onto_plane (self, position, &u, &v);
	if (!is_within (u, v))
		return;
	make_room (self, u, v, isfinite (radius) ? (gfloat) CLAMP (radius, 0.002, 0.5) : 0.005f);
	self->totals.added += volume * DENSITY;
	add_disc (self, u, v, isfinite (radius) ? (gfloat) CLAMP (radius, 0.002, 0.5) : 0.005f, (gfloat) (volume * DENSITY * (1.0 - solids)),
	          (gfloat) (volume * DENSITY * solids), 0.0f);
}

/* How much of a sole, a hand or a smear is there, 0 .. 1; x along, y across, -1 .. 1. */
static gfloat
print_shape (guint   kind,
             gfloat  x,
             gfloat  y,
             guint32 seed)
{
	const gfloat rag = 0.5f + 0.5f * noise (x * 9.0f, y * 5.0f, seed);

	if (fabsf (x) > 1.0f || fabsf (y) > 1.0f)
		return 0.0f;
	if (kind == STAIN_SOLE)
	{
		/* ball, waist, heel; and a profile across */
		const gfloat wide = x > 0.05f ? 0.55f + 0.43f * sqrtf (MAX (1.0f - (x - 0.45f) * (x - 0.45f) / 0.31f, 0.0f)) : x > -0.35f ? 0.52f
		                    : 0.70f * sqrtf (MAX (1.0f - (x + 0.62f) * (x + 0.62f) / 0.15f, 0.0f));
		const gfloat bars = x * 11.0f - floorf (x * 11.0f);

		return fabsf (y) < wide && bars > 0.28f && !(x > -0.30f && x < -0.02f) ? 0.35f + 0.65f * rag : 0.0f;
	}
	if (kind == STAIN_HAND)
	{
		guint i;

		if (x < 0.05f)
			return (x + 0.45f) * (x + 0.45f) / 0.27f + y * y / 0.5f < 1.0f ? 0.3f + 0.7f * rag : 0.0f;
		for (i = 0; i < 4; i++)
		{
			const gfloat at = -0.54f + 0.36f * (gfloat) i;

			if (fabsf (y - at) < 0.13f && x < 0.80f + 0.20f * (i == 1 || i == 2))
				return 0.3f + 0.7f * rag;
		}
		return 0.0f;
	}
	/* streaks along the way, thinner to its end */
	{
		const gfloat lines = 0.5f + 0.5f * noise (y * 14.0f, x * 1.2f, seed);
		const gfloat edge = MIN (1.0f, 6.0f * (1.0f - fabsf (y)));

		return edge * CLAMP (lines * 1.5f - 0.25f - 0.35f * (0.5f + 0.5f * x), 0.0f, 1.0f);
	}
}

void
lrg_blood_floor_press (LrgBloodFloor *self,
                       LrgBloodPrint  print,
                       const gfloat  *position,
                       const gfloat  *direction,
                       const gfloat  *size,
                       gdouble       *carried)
{
	const gdouble solids = _lrg_wound_settings_k (self->settings, WOUND_K_SOLIDS);
	Stain         stain;
	gdouble       have;
	gdouble       taken = 0.0;
	gdouble       leaves;
	gdouble       most;
	gfloat        a;
	gfloat        b;
	gfloat        c;
	gfloat        s;
	gint          x;
	gint          y;
	gint          reach;

	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self) && position != NULL && direction != NULL && size != NULL && carried != NULL);
	g_return_if_fail ((guint) print <= LRG_BLOOD_PRINT_SMEAR);

	have = isfinite (*carried) ? CLAMP (*carried, 0.0, 10.0) : 0.0;
	if (!isfinite (position[0] + position[1] + position[2]) || !(size[0] > 0.0f) || !(size[1] > 0.0f) || size[0] > 10.0f || size[1] > 10.0f)
		return;
	memset (&stain, 0, sizeof stain);
	onto_plane (self, position, &stain.u, &stain.v);
	if (!is_within (stain.u, stain.v))
		return;
	a = direction[0] * self->along[0] + direction[1] * self->along[1] + direction[2] * self->along[2];
	b = direction[0] * self->across[0] + direction[1] * self->across[1] + direction[2] * self->across[2];
	stain.kind = (guint8) (STAIN_SOLE + print);
	stain.turn = isfinite (a + b) ? atan2f (b, a) : 0.0f;
	stain.half[0] = 0.5f * size[0];
	stain.half[1] = 0.5f * size[1];
	stain.seed = lrg_hash_mix ((guint32) ++self->last * 2654435761U);
	c = cosf (stain.turn);
	s = sinf (stain.turn);

	/* it takes a third of what is wet below it, up to a film of 0.1 mm: guesses */
	most = MAX (0.1 * stain.half[0] * stain.half[1] * 4.0 * 0.6 - have, 0.0);
	reach = (gint) ceilf (hypotf (stain.half[0], stain.half[1]) / CELL) + 1;
	for (y = -reach; y <= reach; y++)
		for (x = -reach; x <= reach; x++)
		{
			const gint   gx = (gint) floorf (stain.u / CELL) + x;
			const gint   gy = (gint) floorf (stain.v / CELL) + y;
			const gfloat du = ((gfloat) gx + 0.5f) * CELL - stain.u;
			const gfloat dv = ((gfloat) gy + 0.5f) * CELL - stain.v;
			const gfloat p = (c * du + s * dv) / stain.half[0];
			const gfloat q = (-s * du + c * dv) / stain.half[1];
			guint        cell;
			Tile        *tile;
			gdouble      take;
			gfloat       all;

			if (fabsf (p) > 1.0f || fabsf (q) > 1.0f)
				continue;
			tile = spot_at (self, gx, gy, FALSE, &cell);
			if (tile == NULL)
				continue;
			all = tile->water[cell] + tile->solid[cell];
			/* what has set sticks to nothing */
			if (all < WET || tile->water[cell] < 0.5f * all)
				continue;
			take = MIN (0.33 * all * CELL_AREA, most - taken);
			if (take <= 0.0)
				continue;
			taken += take;
			tile->water[cell] -= (gfloat) (take / CELL_AREA) * tile->water[cell] / all;
			tile->solid[cell] = MAX (tile->solid[cell] - (gfloat) (take / CELL_AREA) * tile->solid[cell] / all, 0.0f);
			tile->quiet = 0.0;
			tile->shown_for = 0.0;
			tile->version = ++self->versions;
		}
	/* and leaves two fifths of what it brought */
	leaves = 0.4 * have;
	if (leaves > 1e-8)
	{
		stain.water = (gfloat) (leaves * (1.0 - solids));
		stain.solid = (gfloat) (leaves * solids);
		stain.born = self->clock;
		self->totals.added += leaves;
		add_stain (self, &stain);
	}
	else
		leaves = 0.0;
	self->totals.taken += taken;
	*carried = have - leaves + taken;
}

/* How far blood has set, 0 .. 1. */
static gfloat
set_by (gfloat age,
        gfloat gel)
{
	const gfloat t = age / gel;

	return t <= 0.0f ? 0.0f : t * t * t * t / (1.0f + t * t * t * t);
}

/* How much of what lies there @depth m of rain take away: fresh blood goes with the first
 * millimetres, what has set with some more, a dry stain last (guesses). */
static gfloat
washed (gfloat depth,
        gfloat set,
        gfloat wet)
{
	const gfloat deep = 0.0012f + 0.006f * set + 0.012f * set * (1.0f - CLAMP (wet, 0.0f, 1.0f));

	return -expm1f (-depth / deep);
}

void
lrg_blood_floor_rain (LrgBloodFloor *self,
                      const gfloat  *position,
                      gdouble        radius,
                      gdouble        depth)
{
	const gfloat gel = (gfloat) _lrg_wound_settings_k (self->settings, WOUND_K_GEL_TIME);
	gfloat       u;
	gfloat       v;
	gfloat       deep;
	gint         x;
	gint         y;
	guint        i;

	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self) && position != NULL);

	if (!(depth > 0.0) || !isfinite (depth) || !(radius > 0.0) || !isfinite (radius) || !isfinite (position[0] + position[1] + position[2]))
		return;
	deep = (gfloat) MIN (depth, 1.0);
	radius = MIN (radius, 1e4);
	onto_plane (self, position, &u, &v);
	for (i = 0; i < self->tiles->len; i++)
	{
		Tile    *tile = g_ptr_array_index (self->tiles, i);
		gboolean any = FALSE;

		if (hypotf (((gfloat) tile->ix + 0.5f) * (gfloat) LRG_BLOOD_TILE - u, ((gfloat) tile->iz + 0.5f) * (gfloat) LRG_BLOOD_TILE - v)
		    > (gfloat) radius + 0.71f * (gfloat) LRG_BLOOD_TILE)
			continue;
		for (y = 0; y < N; y++)
			for (x = 0; tile->row[y] != 0 && x < N; x++)
			{
				const guint  c = (guint) (y * N + x);
				const gfloat all = tile->water[c] + tile->solid[c];
				const gfloat sunk = tile->sunk_water[c] + tile->sunk_solid[c];
				const gfloat du = ((gfloat) (tile->ix * N + x) + 0.5f) * CELL - u;
				const gfloat dv = ((gfloat) (tile->iz * N + y) + 0.5f) * CELL - v;
				gfloat       goes;

				if (all + sunk <= 0.0f || du * du + dv * dv > (gfloat) (radius * radius))
					continue;
				any = TRUE;
				goes = washed (deep, set_by (tile->age[c], gel), all > 0.0f ? tile->water[c] / all : 0.0f);
				self->totals.taken += goes * all * CELL_AREA;
				tile->water[c] *= 1.0f - goes;
				tile->solid[c] *= 1.0f - goes;
				/* what is in the floor goes a fifth as fast */
				goes = washed (0.2f * deep, 1.0f, 0.5f);
				self->totals.taken += goes * sunk * CELL_AREA;
				tile->sunk_water[c] *= 1.0f - goes;
				tile->sunk_solid[c] *= 1.0f - goes;
			}
		if (any)
		{
			tile->version = ++self->versions;
			tile->shown_for = 0.0;
		}
	}
	for (i = 0; i < self->stains->len; i++)
	{
		Stain       *stain = &g_array_index (self->stains, Stain, i);
		const gfloat all = stain->water + stain->solid;
		gfloat       goes;

		if (all <= 0.0f || hypotf (stain->u - u, stain->v - v) > (gfloat) radius)
			continue;
		goes = washed (deep, set_by ((gfloat) (self->clock - stain->born), gel), stain->water / all);
		self->totals.taken += goes * all;
		stain->water *= 1.0f - goes;
		stain->solid *= 1.0f - goes;
		touch_around (self, stain, FALSE);
	}
}

/* ==========================================================================
 * Time
 * ========================================================================== */

typedef struct
{
	Tile  *tile;
	Tile  *right;
	Tile  *below;
	Tile  *corner;
	Tile  *left;
	Tile  *other;     /* below and to the left */
} Around;

static Tile *
beside (LrgBloodFloor *self,
        const Around  *a,
        gint           x,
        gint           y,
        guint         *cell)
{
	*cell = (guint) (y & (N - 1)) * N + (guint) (x & (N - 1));
	if (x >= N)
		return y >= N ? a->corner : a->right;
	if (x < 0)
		return y >= N ? a->other : a->left;
	return y >= N ? a->below : a->tile;
}

/* How much of what lies around a spot is wet, 0 .. 1: an edge pulls itself straight, so
 * a bay fills before a tongue grows. */
static gfloat
wet_around (LrgBloodFloor *self,
            const Tile    *tile,
            guint          cell)
{
	const gint x = (gint) (cell % N);
	const gint y = (gint) (cell / N);
	guint      n = 0;
	gint       i;
	gint       j;

	for (j = -5; j <= 5; j++)
		for (i = -5; i <= 5; i++)
			if ((i != 0 || j != 0) && i * i + j * j < 27)
			{
				if (x + i >= 0 && x + i < N && y + j >= 0 && y + j < N)
					n += tile->water[(y + j) * N + x + i] > WET;
				else
				{
					guint c;
					Tile *other = spot_at (self, tile->ix * N + x + i, tile->iz * N + y + j, FALSE, &c);

					n += other != NULL && other->water[c] > WET;
				}
			}
	return (gfloat) n / 88.0f;
}

/* What an edge holds, by what a straight one does: a tongue holds more, a bay less. */
#define EDGE_LEAST (0.47f)
#define EDGE_MOST  (2.10f)
#define EDGE_ROUND (2.20f)

/* One small step of all pools: from the higher to the lower of each pair of spots. */
static gboolean
flow_step (LrgBloodFloor *self,
           gfloat         dt)
{
	static const gint steps[4][2] = { { 1, 0 }, { 0, 1 }, { 1, 1 }, { -1, 1 } };
	const gfloat      gel = (gfloat) _lrg_wound_settings_k (self->settings, WOUND_K_GEL_TIME);
	gboolean          moved = FALSE;
	guint             n = self->tiles->len;
	guint             t;

	for (t = 0; t < n; t++)
	{
		Around a;
		gint   x;
		gint   y;

		a.tile = g_ptr_array_index (self->tiles, t);
		if (a.tile->flat || a.tile->awake == 0)
			continue;
		a.tile->awake--;
		{
			gboolean near_right = FALSE;
			gboolean near_low = FALSE;
			gboolean near_left = FALSE;
			guint    i;

			/* neighbours are made when something stands at the border */
			for (i = 0; i < N; i++)
			{
				near_right |= a.tile->water[i * N + N - 1] > WET;
				near_low |= a.tile->water[(N - 1) * N + i] > WET;
				near_left |= a.tile->water[i * N] > WET;
				if (a.tile->row[i] != 0 && a.tile->water[i * N] > 0.6f * self->hold)
					(void) tile_at (self, a.tile->ix - 1, a.tile->iz, TRUE);
				if (a.tile->water[i] > 0.6f * self->hold)
					(void) tile_at (self, a.tile->ix, a.tile->iz - 1, TRUE);
			}
			a.right = tile_at (self, a.tile->ix + 1, a.tile->iz, near_right);
			a.below = tile_at (self, a.tile->ix, a.tile->iz + 1, near_low);
			a.corner = tile_at (self, a.tile->ix + 1, a.tile->iz + 1, near_right && near_low);
			a.left = tile_at (self, a.tile->ix - 1, a.tile->iz, FALSE);
			a.other = tile_at (self, a.tile->ix - 1, a.tile->iz + 1, near_left && near_low);
		}
		for (y = 0; y < N; y++)
		{
			const gboolean here = a.tile->row[y] != 0 || (y + 1 < N ? a.tile->row[y + 1] != 0 : a.below != NULL && a.below->row[0] != 0);

			if (!here && (a.right == NULL || a.right->row[y] == 0))
				continue;
			/* a row where nothing moved for a while, beside others like it, holds */
			if (a.tile->moves[y] > 0)
				a.tile->moves[y]--;
			else if ((y + 1 < N ? a.tile->moves[y + 1] : a.below != NULL ? a.below->moves[0] : 0) == 0
			         && (a.right == NULL || a.right->moves[y] == 0))
				continue;
			for (x = 0; x < N; x++)
			{
				const guint  ca = (guint) (y * N + x);
				const gfloat ma = a.tile->water[ca] + a.tile->solid[ca];
				const gfloat za = a.tile->height[ca];
				guint        k;

				if (ma < WET && x + 1 < N && y + 1 < N && x > 0 && a.tile->water[ca + 1] < WET && a.tile->water[ca + N] < WET
				    && a.tile->water[ca + N + 1] < WET && a.tile->water[ca + N - 1] < WET)
					continue;

				for (k = 0; k < 4; k++)
				{
					guint  cb;
					Tile  *b = beside (self, &a, x + steps[k][0], y + steps[k][1], &cb);
					Tile  *from;
					Tile  *to;
					guint  cf;
					guint  ct;
					gfloat mb;
					gfloat zb;
					gfloat d;
					gfloat m;
					gfloat other;
					gfloat q;
					gfloat share;
					gfloat set;

					if (b == NULL)
						continue;
					mb = b->water[cb] + b->solid[cb];
					if (ma < WET && mb < WET)
						continue;
					zb = b->height[cb];
					d = (ma - mb) / DENSITY + za - zb;
					from = d > 0.0f ? a.tile : b;
					to = d > 0.0f ? b : a.tile;
					cf = d > 0.0f ? ca : cb;
					ct = d > 0.0f ? cb : ca;
					m = d > 0.0f ? ma : mb;
					other = d > 0.0f ? mb : ma;
					d = fabsf (d);
					if (m < WET || d < 2e-6f)
						continue;
					/* onto dry floor only over the edge that holds it.  A straight edge
					 * has 0.42 around it; that it finds the weak places first is made up
					 * for, so that pools are as deep as their angle says */
					if (other < WET && to->sunk_water[ct] < 0.3f * self->capacity
					    && (m < EDGE_LEAST * to->hold[ct]
					        || (m < EDGE_MOST * to->hold[ct]
					            && m < to->hold[ct] * MAX (EDGE_MOST - EDGE_ROUND * wet_around (self, to, ct), EDGE_LEAST))))
						continue;
					set = set_by (from->age[cf], gel);
					if (from->water[cf] < 0.45f * m || set > 0.93f)
						continue;
					q = FLOW * (m / DENSITY) * (m / DENSITY) * (m / DENSITY) * d / CELL_AREA * dt * (1.0f - set) * (1.0f - set) * (k < 2 ? 0.67f : 0.17f);
					/* never past the middle, and a film stays behind */
					q = MIN (q, (k < 2 ? 0.12f : 0.05f) * d);
					q = MIN (q * DENSITY, 0.2f * MAX (m - 0.12f * self->hold, 0.0f));
					if (!(q > 1e-7f))
						continue;
					share = q / m;
					{
						const gfloat w = from->water[cf] * share;
						const gfloat s = from->solid[cf] * share;
						const gfloat age = from->age[cf];

						from->water[cf] -= w;
						from->solid[cf] -= s;
						to->age[ct] = (to->age[ct] * (to->water[ct] + to->solid[ct]) + age * (w + s)) / (to->water[ct] + to->solid[ct] + w + s);
						to->water[ct] += w;
						to->solid[ct] += s;
						to->row[ct / N] = 1;
						if (q > 1e-4f)
						{
							to->awake = from->awake = STILL;
							to->moves[ct / N] = from->moves[cf / N] = STILL;
							to->quiet = from->quiet = 0.0;
							moved = TRUE;
						}
					}
				}
			}
		}
	}
	return moved;
}

/* Down into it, along in it, and into the air. */
static void
sink_and_dry (LrgBloodFloor *self,
              Tile          *tile,
              gdouble        dt)
{
	const gdouble drying = self->drying * _lrg_wound_settings_k (self->settings, WOUND_K_POOL_DRYING);
	const gfloat  gel = (gfloat) _lrg_wound_settings_k (self->settings, WOUND_K_GEL_TIME);
	const gfloat  uptake2 = self->uptake * self->uptake;
	guint         y;
	guint         x;

	for (y = 0; y < N; y++)
	{
		gboolean any = FALSE;

		if (tile->row[y] == 0)
			continue;
		for (x = 0; x < N; x++)
		{
			const guint c = y * N + x;
			gfloat      w = tile->water[c];
			gfloat      s = tile->solid[c];
			gfloat      sunk = tile->sunk_water[c] + tile->sunk_solid[c];
			gfloat      out;

			if (w + s + sunk <= 0.0f)
				continue;
			any = TRUE;
			tile->age[c] += (gfloat) dt;
			if (self->capacity > 0.0f && w > 0.0f && sunk < self->capacity)
			{
				const gfloat set = set_by (tile->age[c], gel);
				gfloat       in = MIN (sqrtf (sunk * sunk + uptake2 * (gfloat) dt * (1.0f - set)), self->capacity) - sunk;

				in = MIN (in, w + s);
				if (in > 0.0f)
				{
					const gfloat share = in / (w + s);

					tile->sunk_water[c] += w * share;
					tile->sunk_solid[c] += s * share;
					w -= w * share;
					s -= s * share;
				}
			}
			/* a rim is dry on more sides; what has set and crusted dries slower */
			{
				const gboolean rim = (x > 0 && tile->water[c - 1] < WET) || (x < N - 1 && tile->water[c + 1] < WET)
				                     || (y > 0 && tile->water[c - N] < WET) || (y < N - 1 && tile->water[c + N] < WET);
				const gfloat   share = w > 0.0f ? w / (w + s) : 0.0f;

				out = (gfloat) (drying * dt) * (rim ? 1.7f : 1.0f) * MIN (1.0f, share / 0.45f);
				out = MIN (out, w);
				w -= out;
				self->totals.dried += out * CELL_AREA;
			}
			if (w + s < WET && tile->sunk_water[c] > 0.0f)
			{
				out = tile->sunk_water[c] * -expm1f ((gfloat) (-drying * dt) * 0.6f / MAX (0.35f * self->capacity, 0.05f));
				tile->sunk_water[c] -= out;
				self->totals.dried += out * CELL_AREA;
			}
			tile->water[c] = w;
			tile->solid[c] = s;
		}
		if (!any)
			tile->row[y] = 0;
	}
}

/* What is sunk in goes from the fuller to the other of two spots of two tiles. */
static void
pass_on (Tile   *a,
         guint   ca,
         Tile   *b,
         guint   cb,
         gfloat  from,
         gfloat  share)
{
	gfloat dw;
	gfloat ds;

	if (a->sunk_water[ca] < b->sunk_water[cb])
	{
		Tile       *tile = a;
		const guint c = ca;

		a = b;
		ca = cb;
		b = tile;
		cb = c;
	}
	if (a->sunk_water[ca] <= from)
		return;
	dw = share * MIN (a->sunk_water[ca] - b->sunk_water[cb], a->sunk_water[ca] - from);
	ds = a->sunk_solid[ca] * dw / a->sunk_water[ca];
	a->sunk_water[ca] -= dw;
	a->sunk_solid[ca] -= ds;
	b->sunk_water[cb] += dw;
	b->sunk_solid[cb] += ds;
	b->row[cb / N] = 1;
}

/* Threads and pores carry it on, to every side: from the fuller of each pair of spots,
 * once it has more than what clings where it is. */
static void
creep_on (LrgBloodFloor *self,
          Tile          *tile,
          gdouble        dt)
{
	const gfloat           along = self->spread * (gfloat) dt / CELL_AREA;
	const gfloat           from = 0.12f * self->capacity;
	const guint            turns = (guint) CLAMP (ceilf (along / 0.2f), 1.0f, 20.0f);
	const gfloat           share = MIN (along / (gfloat) turns, 0.2f);
	g_autofree gfloat     *water = NULL;
	g_autofree gfloat     *solid = NULL;
	gboolean               any = FALSE;
	guint                  i;
	guint                  turn;

	for (i = 0; i < N * N && !any; i++)
		any = tile->sunk_water[i] > from;
	if (!any || share * (gfloat) turns < 1e-5f)
		return;
	water = g_new (gfloat, N * N);
	solid = g_new (gfloat, N * N);
	for (turn = 0; turn < turns; turn++)
	{
		guint x;
		guint y;

		/* from what was there before the step, or it would run on with our loops */
		memcpy (water, tile->sunk_water, sizeof (gfloat) * N * N);
		memcpy (solid, tile->sunk_solid, sizeof (gfloat) * N * N);
		for (y = 0; y < N; y++)
			for (x = 0; x < N; x++)
			{
				const guint c = y * N + x;
				guint       k;

				for (k = 0; k < 2; k++)
				{
					guint  a = c;
					guint  b = k == 0 ? c + 1 : c + N;
					gfloat dw;
					gfloat ds;

					if ((k == 0 && x == N - 1) || (k == 1 && y == N - 1))
						continue;
					if (water[a] < water[b])
					{
						a = b;
						b = c;
					}
					if (water[a] <= from)
						continue;
					dw = share * MIN (water[a] - water[b], water[a] - from);
					ds = solid[a] * dw / water[a];
					tile->sunk_water[a] -= dw;
					tile->sunk_solid[a] -= ds;
					tile->sunk_water[b] += dw;
					tile->sunk_solid[b] += ds;
					tile->row[b / N] = 1;
				}
			}
	}
	/* and over the borders of the tile */
	for (turn = 0; turn < 2; turn++)
	{
		Tile *other = NULL;

		for (i = 0; i < N; i++)
		{
			const guint c = turn == 0 ? i * N + N - 1 : (N - 1) * N + i;
			const guint e = turn == 0 ? i * N : i;

			any = tile->sunk_water[c] > from;
			if (other == NULL)
				other = tile_at (self, tile->ix + (turn == 0), tile->iz + (turn == 1), any);
			if (other != NULL)
				pass_on (tile, c, other, e, from, share);
		}
	}
	/* to the left and up there may be no tile yet */
	for (i = 0; i < N; i++)
	{
		if (tile->sunk_water[i * N] > from && tile_at (self, tile->ix - 1, tile->iz, TRUE) == NULL)
			break;
		if (tile->sunk_water[i] > from && tile_at (self, tile->ix, tile->iz - 1, TRUE) == NULL)
			break;
	}
}

static void
dry_stains (LrgBloodFloor *self,
            gdouble        dt)
{
	const gdouble drying = self->drying * _lrg_wound_settings_k (self->settings, WOUND_K_POOL_DRYING) * 1.5;
	guint         i;

	for (i = 0; i < self->stains->len; i++)
	{
		Stain        *stain = &g_array_index (self->stains, Stain, i);
		const gfloat  area = (gfloat) G_PI * stain->half[0] * stain->half[1] * (stain->kind == STAIN_DROP ? 1.0f : 0.5f);
		const gfloat  all = stain->water + stain->solid;
		gfloat        out;

		if (!(stain->water > 0.0f))
			continue;
		out = MIN ((gfloat) (drying * dt) * area * MIN (1.0f, stain->water / all / 0.3f), stain->water);
		if (stain->water - out < 0.01f * all)
			out = stain->water;
		stain->water -= out;
		self->totals.dried += out;
	}
}

/* Whether a tile where nothing moved looks otherwise than some time ago: as long as
 * something on it is wet, and then each time its youngest blood is browner by what an eye
 * sees.  Without this all pictures were made again for ever. */
static gboolean
looks_otherwise (LrgBloodFloor *self,
                 Tile          *tile)
{
	gboolean wet = FALSE;
	gdouble  youngest = G_MAXDOUBLE;
	gdouble  fade;
	guint    i;

	for (i = 0; i < N * N && !wet; i++)
	{
		if (tile->row[i / N] == 0)
		{
			i += N - 1;
			continue;
		}
		wet = tile->water[i] + tile->sunk_water[i] > CLEAN;
		if (tile->solid[i] + tile->sunk_solid[i] > CLEAN)
			youngest = MIN (youngest, tile->age[i]);
	}
	for (i = 0; i < self->stains->len && !wet; i++)
	{
		const Stain *stain = &g_array_index (self->stains, Stain, i);
		gint         box[4];

		box_of (stain->u, stain->v, reach_of (stain), box);
		if (!is_in_box (tile, box))
			continue;
		wet = stain->water > 0.0f;
		youngest = MIN (youngest, self->clock - stain->born);
	}
	if (wet)
		return TRUE;
	if (youngest == G_MAXDOUBLE)
		return FALSE;
	fade = lrg_blood_get_fade (self->settings, youngest);
	if (fabs (fade - tile->faded) < FADES)
		return FALSE;
	tile->faded = fade;
	return TRUE;
}

static void
keep_limits (LrgBloodFloor *self)
{
	const guint most = _lrg_wound_settings_limit (self->settings, WOUND_LIMIT_POOLS);
	guint       live = 0;
	guint       i;

	for (i = 0; i < self->tiles->len; i++)
		live += !((Tile *) g_ptr_array_index (self->tiles, i))->flat;
	while (live > most)
	{
		Tile *oldest = NULL;

		for (i = 0; i < self->tiles->len; i++)
		{
			Tile *tile = g_ptr_array_index (self->tiles, i);

			if (!tile->flat && (oldest == NULL || tile->born < oldest->born))
				oldest = tile;
		}
		oldest->flat = TRUE;
		live--;
	}
}

void
lrg_blood_floor_advance (LrgBloodFloor *self,
                         gdouble        dt)
{
	guint steps;
	guint i;

	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self));

	if (!isfinite (dt) || !(dt > 0.0))
		return;
	dt = MIN (dt, 1e7);
	self->clock += dt;
	if (self->level && self->tiles->len > 0)
	{
		/* a pool is where it will be within seconds: more small steps than these change
		 * nothing in a long one */
		steps = (guint) CLAMP (ceil (dt / 0.01), 1.0, MIN (8.0 + 6.0 * dt, 40.0));
		for (i = 0; i < steps; i++)
			if (!flow_step (self, (gfloat) MIN (dt / steps, 0.05)))
				break;
		keep_limits (self);
	}
	for (i = 0; i < self->tiles->len; i++)
	{
		Tile *tile = g_ptr_array_index (self->tiles, i);

		/* a few times a second, the tiles in turn */
		tile->owed += dt;
		if (tile->owed >= (tile->quiet < 1.0 ? 0.1 : 0.5))
		{
			const guint parts = (guint) CLAMP (ceil (tile->owed / 60.0), 1.0, 60.0);
			guint       k;

			for (k = 0; k < parts; k++)
			{
				sink_and_dry (self, tile, tile->owed / parts);
				creep_on (self, tile, tile->owed / parts);
			}
			tile->owed = 0.0;
		}
		tile->quiet += dt;
		tile->shown_for += dt;
		/* moving: at once; drying: now and then */
		if (tile->quiet <= dt || tile->shown_for > 20.0)
		{
			if (tile->quiet <= dt || looks_otherwise (self, tile))
				tile->version = ++self->versions;
			tile->shown_for = 0.0;
		}
	}
	dry_stains (self, dt);
	if (self->clock - self->tidied > TIDIES)
		_lrg_blood_floor_tidy (self);
}

void
lrg_blood_floor_get_totals (LrgBloodFloor  *self,
                            LrgBloodTotals *totals)
{
	gdouble pools = 0.0;
	gdouble sunk = 0.0;
	gdouble stains = 0.0;
	guint   i;
	guint   k;

	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self) && totals != NULL);

	for (i = 0; i < self->tiles->len; i++)
	{
		const Tile *tile = g_ptr_array_index (self->tiles, i);

		for (k = 0; k < N * N; k++)
		{
			pools += tile->water[k] + tile->solid[k];
			sunk += tile->sunk_water[k] + tile->sunk_solid[k];
		}
	}
	for (i = 0; i < self->stains->len; i++)
		stains += g_array_index (self->stains, Stain, i).water + g_array_index (self->stains, Stain, i).solid;
	*totals = self->totals;
	totals->pools = pools * CELL_AREA;
	totals->sunk = sunk * CELL_AREA;
	totals->stains = stains;
}

void
lrg_blood_floor_get_pool (LrgBloodFloor *self,
                          gdouble       *area,
                          gdouble       *depth)
{
	guint   cells = 0;
	gdouble sum = 0.0;
	guint   i;
	guint   k;

	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self));

	for (i = 0; i < self->tiles->len; i++)
	{
		const Tile *tile = g_ptr_array_index (self->tiles, i);

		for (k = 0; k < N * N; k++)
			if (tile->water[k] + tile->solid[k] > 0.1f * self->hold)
			{
				cells++;
				sum += tile->water[k] + tile->solid[k];
			}
	}
	if (area != NULL)
		*area = cells * (gdouble) CELL_AREA;
	if (depth != NULL)
		*depth = cells > 0 ? sum / cells / DENSITY : 0.0;
}

guint
lrg_blood_floor_get_n_stains (LrgBloodFloor *self)
{
	g_return_val_if_fail (LRG_IS_BLOOD_FLOOR (self), 0);
	return self->stains->len;
}

guint
lrg_blood_floor_get_n_tiles (LrgBloodFloor *self)
{
	g_return_val_if_fail (LRG_IS_BLOOD_FLOOR (self), 0);
	return self->tiles->len;
}

gboolean
lrg_blood_floor_get_tile (LrgBloodFloor *self,
                          guint          tile,
                          gfloat        *corner,
                          gfloat        *along,
                          guint         *version)
{
	const Tile *it;
	guint       k;

	g_return_val_if_fail (LRG_IS_BLOOD_FLOOR (self), FALSE);

	if (tile >= self->tiles->len)
		return FALSE;
	it = g_ptr_array_index (self->tiles, tile);
	for (k = 0; k < 3; k++)
	{
		if (corner != NULL)
			corner[k] = self->origin[k] + (gfloat) LRG_BLOOD_TILE * ((gfloat) it->ix * self->along[k] + (gfloat) it->iz * self->across[k]);
		if (along != NULL)
			along[k] = self->along[k];
	}
	if (version != NULL)
		*version = it->version;
	return TRUE;
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

/* What is at a pixel: kg/m2 of fresh blood, how wet, how old, how much shine. */
typedef struct
{
	gfloat mass;
	gfloat wet;       /* by mass */
	gfloat fade;      /* by mass */
	gfloat sunk;      /* of the mass, in the floor and not on it */
	gfloat lift;      /* m, its surface */
} Pixel;

#define BESIDE (4)                /* spots of the neighbours that a picture of a tile needs */
#define WIDE   (N + 2 * BESIDE)

/* All that a picture of a tile needs, taken from the floor in one go: whoever paints with
 * it may do so on any thread while blood goes on coming to the floor. */
struct _BloodPicture
{
	LrgWoundSettings *settings;    /* nobody changes them: they are made anew instead */
	gint              ix;
	gint              iz;
	gfloat            capacity;
	gfloat            hold;
	gfloat            under[3];
	gfloat            rough;
	gdouble           clock;
	GArray           *stains;      /* Stain; those near it */
	guint8            row[N];
	gfloat            spots[WIDE * WIDE][6];
};

/* A spot of the field with its neighbours in other tiles. */
static void
look_at (const BloodPicture *self,
         gint                x,
         gint                y,
         gfloat             *out)
{
	const gint i = x - self->ix * N + BESIDE;
	const gint j = y - self->iz * N + BESIDE;

	if (i < 0 || j < 0 || i >= WIDE || j >= WIDE)
		memset (out, 0, 6 * sizeof (gfloat));
	else
		memcpy (out, self->spots[j * WIDE + i], 6 * sizeof (gfloat));
}

static void
stain_row (const BloodPicture *self,
           const Stain        *stain,
           gfloat              u0,
           gfloat              v,
           gfloat              pixel,
           guint               side,
           Pixel              *row)
{
	const gfloat c = cosf (stain->turn);
	const gfloat s = sinf (stain->turn);
	const gfloat reach = 1.5f * MAX (stain->half[0], stain->half[1]) + 0.002f;
	const gfloat dv = v - stain->v;
	const gfloat skew = (gfloat) stain->skew / 255.0f;
	const gfloat wet = stain->water / (stain->water + stain->solid) / (gfloat) MAX (1.0 - _lrg_wound_settings_k (self->settings, WOUND_K_SOLIDS), 0.01);
	const gfloat fade = (gfloat) lrg_blood_get_fade (self->settings, self->clock - stain->born);
	const gfloat solids = (gfloat) MAX (_lrg_wound_settings_k (self->settings, WOUND_K_SOLIDS), 0.01);
	/* solids say how much blood it was */
	const gfloat blood = stain->solid / solids;
	const gfloat mean = blood / ((gfloat) G_PI * stain->half[0] * stain->half[1] * (stain->kind == STAIN_DROP ? 1.0f : 0.45f));
	const guint  spikes = 7 + stain->seed % 9;
	const gfloat ragged = CLAMP (0.015f + 0.022f * stain->speed, 0.02f, 0.13f) + 0.10f * self->rough;
	gint         x0;
	gint         x1;
	gint         x;

	if (fabsf (dv) > reach)
		return;
	x0 = MAX ((gint) floorf ((stain->u - reach - u0) / pixel), 0);
	x1 = MIN ((gint) ceilf ((stain->u + reach - u0) / pixel), (gint) side - 1);
	for (x = x0; x <= x1; x++)
	{
		const gfloat du = u0 + ((gfloat) x + 0.5f) * pixel - stain->u;
		gfloat       p = (c * du + s * dv) / stain->half[0];
		gfloat       q = (-s * du + c * dv) / stain->half[1];
		gfloat       much = 0.0f;

		if (stain->kind != STAIN_DROP)
			much = print_shape (stain->kind, p, q, stain->seed) * mean;
		else
		{
			gfloat r;
			gfloat phi;
			gfloat edge;
			gfloat soft;
			guint  k;

			/* it is thicker and longer where it went to */
			q *= 1.0f + 0.45f * skew * p;
			r = sqrtf (p * p + q * q);
			phi = atan2f (q, p);
			/* no two alike: low waves, and spines of those that landed hard */
			edge = 1.0f + ragged * (0.55f * sinf (2.0f * phi + (gfloat) (stain->seed & 63)) * 0.6f + 0.35f * sinf (3.0f * phi + (gfloat) (stain->seed >> 6 & 63))
			                        + noise (cosf (phi) * 3.1f + 9.0f, sinf (phi) * 3.1f, stain->seed));
			if (stain->speed > 2.5f)
			{
				const gfloat w = sinf (0.5f * (gfloat) spikes * phi + (gfloat) (stain->seed >> 12 & 63) + 1.3f * noise (cosf (phi) * 1.7f, sinf (phi) * 1.7f, stain->seed ^ 7u));

				edge += 0.035f * MIN (stain->speed - 2.5f, 3.0f) * powf (w * w, 6.0f);
			}
			soft = MAX (pixel / MIN (stain->half[0], stain->half[1]), 0.02f) + 0.10f * self->rough;
			if (r < edge + soft)
			{
				const gfloat in = CLAMP ((edge + 0.5f * soft - r) / soft, 0.0f, 1.0f);
				const gfloat t = MIN (r / edge, 1.0f);

				/* flat, with a rim: what dries carries it there */
				much = in * mean * (0.86f + (0.12f + 0.5f * (1.0f - MIN (wet, 1.0f))) * powf (t, 8.0f));
			}
			/* a few that jumped off */
			for (k = 0; stain->speed > 3.2f && stain->half[1] > 0.004f && k < stain->seed % 4; k++)
			{
				const gfloat at = 6.2832f * chance ((gint) k, 1, stain->seed);
				const gfloat far = 1.12f + 0.32f * chance ((gint) k, 2, stain->seed);
				const gfloat small = 0.025f + 0.045f * chance ((gint) k, 3, stain->seed);
				const gfloat dp = p - far * cosf (at);
				const gfloat dq = q - far * sinf (at);

				if (dp * dp + dq * dq < small * small)
					much = MAX (much, 0.45f * mean);
			}
		}
		if (much > 1e-4f)
		{
			Pixel       *at = &row[x];
			const gfloat sum = at->mass + much;

			at->wet = (at->wet * at->mass + MIN (wet, 1.0f) * much) / sum;
			at->fade = (at->fade * at->mass + fade * much) / sum;
			at->sunk = (at->sunk * at->mass + self->rough * much) / sum;
			at->lift += much / DENSITY * (0.25f + 0.75f * MIN (wet, 1.0f));
			at->mass = sum;
		}
	}
}

/* How far a place is from the next crack, by the size of a flake; and which way that
 * is not. */
static gfloat
crack_at (gfloat  x,
          gfloat  y,
          gfloat *away)
{
	const gint ix = (gint) floorf (x);
	const gint iy = (gint) floorf (y);
	gfloat     best[2] = { G_MAXFLOAT, G_MAXFLOAT };
	gfloat     to[2][2] = { { 0.0f, 0.0f }, { 0.0f, 0.0f } };
	gfloat     length;
	gint       i;
	gint       j;

	for (j = -1; j <= 1; j++)
		for (i = -1; i <= 1; i++)
		{
			const gfloat dx = (gfloat) (ix + i) + 0.1f + 0.8f * chance (ix + i, iy + j, 51) - x;
			const gfloat dy = (gfloat) (iy + j) + 0.1f + 0.8f * chance (ix + i, iy + j, 52) - y;
			const gfloat d = dx * dx + dy * dy;
			const guint  at = d < best[0] ? 0 : 1;

			if (d >= best[1])
				continue;
			if (at == 0)
			{
				best[1] = best[0];
				memcpy (to[1], to[0], sizeof to[0]);
			}
			best[at] = d;
			to[at][0] = dx;
			to[at][1] = dy;
		}
	away[0] = to[0][0] - to[1][0];
	away[1] = to[0][1] - to[1][1];
	length = MAX (sqrtf (away[0] * away[0] + away[1] * away[1]), 1e-4f);
	away[0] /= length;
	away[1] /= length;
	/* half way between the middles of two flakes */
	return 0.5f * (best[1] - best[0]) / length;
}

/* One row of pixels, the pool first. */
static void
look_row (const BloodPicture *self,
          gint                y,
          guint               side,
          Pixel              *row)
{
	const gfloat pixel = (gfloat) LRG_BLOOD_TILE / (gfloat) side;
	const gfloat u0 = (gfloat) self->ix * (gfloat) LRG_BLOOD_TILE;
	const gfloat v = (gfloat) self->iz * (gfloat) LRG_BLOOD_TILE + ((gfloat) y + 0.5f) * pixel;
	const gfloat solids = (gfloat) MAX (_lrg_wound_settings_k (self->settings, WOUND_K_SOLIDS), 0.01);
	const gint   in = CLAMP ((gint) (((gfloat) y + 0.5f) * pixel / CELL), 0, N - 1);
	gboolean     any = FALSE;
	guint        x;
	gint         k;

	memset (row, 0, sizeof (Pixel) * side);
	for (k = MAX (in - 2, 0); k <= MIN (in + 2, N - 1); k++)
		any |= self->row[k] != 0;
	for (x = 0; any && x < side; x++)
	{
		const gfloat u = u0 + ((gfloat) x + 0.5f) * pixel;
		/* edges run by the floor's grain, not by our spots */
		const gfloat wu = u + (0.0010f + 0.0025f * self->rough) * noise (u / 0.0075f, v / 0.0075f, 31) + 0.0007f * self->rough * noise (u / 0.0016f, v / 0.0016f, 33);
		const gfloat wv = v + (0.0010f + 0.0025f * self->rough) * noise (u / 0.0075f, v / 0.0075f, 32) + 0.0007f * self->rough * noise (u / 0.0016f, v / 0.0016f, 34);
		const gfloat a = wu / CELL - 0.5f;
		const gfloat b = wv / CELL - 0.5f;
		const gint   ia = (gint) floorf (a);
		const gint   ib = (gint) floorf (b);
		const gfloat fa = a - (gfloat) ia;
		const gfloat fb = b - (gfloat) ib;
		gfloat       wa[4];
		gfloat       wb[4];
		gfloat       sum[4] = { 0, 0, 0, 0 };
		gfloat       ages = 0.0f;
		gfloat       weight = 0.0f;
		gfloat       low = 0.0f;
		gfloat       on;
		gfloat       sunk;
		gint         i;
		gint         j;

		/* B-splines: no corners */
		wa[0] = (1.0f - fa) * (1.0f - fa) * (1.0f - fa) / 6.0f;
		wa[1] = (3.0f * fa * fa * fa - 6.0f * fa * fa + 4.0f) / 6.0f;
		wa[3] = fa * fa * fa / 6.0f;
		wa[2] = 1.0f - wa[0] - wa[1] - wa[3];
		wb[0] = (1.0f - fb) * (1.0f - fb) * (1.0f - fb) / 6.0f;
		wb[1] = (3.0f * fb * fb * fb - 6.0f * fb * fb + 4.0f) / 6.0f;
		wb[3] = fb * fb * fb / 6.0f;
		wb[2] = 1.0f - wb[0] - wb[1] - wb[3];
		for (j = 0; j < 4; j++)
			for (i = 0; i < 4; i++)
			{
				const gfloat w = wa[i] * wb[j];
				gfloat       it[6];
				gfloat       m;

				look_at (self, ia - 1 + i, ib - 1 + j, it);
				m = it[0] + it[1] + it[2] + it[3];
				sum[0] += w * it[0];
				sum[1] += w * it[1];
				sum[2] += w * it[2];
				sum[3] += w * it[3];
				ages += w * m * it[4];
				low += w * it[5];
				weight += w * m;
			}
		if (weight < 1e-4f)
			continue;
		/* solids tell how much blood it was, and with it whether a spot is covered */
		on = sum[1] / solids;
		sunk = sum[3] / solids;
		{
			const gfloat full = 0.36f * self->hold;
			const gfloat sharp = 0.10f * self->hold;
			const gfloat edge = CLAMP ((on - full + sharp) / (2.0f * sharp), 0.0f, 1.0f);
			const gfloat t = CLAMP ((on - full + sharp) / (0.55f * self->hold), 0.0f, 1.0f);
			const gfloat wet_on = sum[0] / MAX (sum[1] / solids * (1.0f - solids), 1e-6f);
			const gfloat wet_in = sum[2] / MAX (sum[3] / solids * (1.0f - solids), 1e-6f);
			const gfloat pool = edge * on;
			const gfloat inside = self->capacity > 0.0f ? sunk * CLAMP (sunk / (0.15f * self->capacity) - 0.3f, 0.0f, 1.0f) : 0.0f;
			const gfloat all = pool + inside;

			if (all < 1e-4f)
				continue;
			row[x].mass = all;
			row[x].wet = (MIN (wet_on, 1.0f) * pool + MIN (wet_in, 1.0f) * inside) / all;
			row[x].fade = (gfloat) lrg_blood_get_fade (self->settings, ages / weight);
			/* what is under a pool is not seen */
			row[x].sunk = inside / all * (1.0f - edge);
			/* its edge is a quarter of a circle; over a joint it is deeper, and level all the same */
			row[x].lift = edge * (sqrtf (MAX (t * (2.0f - t), 0.0f)) * (sum[0] + sum[1]) / DENSITY + low);
		}
	}
	for (x = 0; x < self->stains->len; x++)
	{
		const Stain *stain = &g_array_index (self->stains, Stain, x);

		stain_row (self, stain, u0, v, pixel, side, row);
	}
}

static guint8
byte_of (gfloat v)
{
	return (guint8) (CLAMP (v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

static gfloat
to_screen (gfloat v)
{
	return v <= 0.0031308f ? 12.92f * v : 1.055f * powf (v, 1.0f / 2.4f) - 0.055f;
}

void
_lrg_blood_picture_paint (const BloodPicture *self,
                          guint               side,
                          guint               first,
                          guint               n_rows,
                          guint8             *color,
                          guint8             *normal,
                          guint8             *orm)
{
	g_autofree Pixel *rows = g_new (Pixel, 3 * side);
	Pixel            *was;
	Pixel            *now;
	Pixel            *next;
	LrgBloodLook      look;
	const gfloat      pixel = (gfloat) LRG_BLOOD_TILE / (gfloat) MAX (side, 1);
	guint             x;
	guint             y;

	_lrg_blood_look_init (&look, self->settings);
	was = rows;
	now = rows + side;
	next = rows + 2 * side;
	look_row (self, (gint) first - 1, side, was);
	look_row (self, (gint) first, side, now);
	for (y = first; y < MIN (first + n_rows, side); y++)
	{
		Pixel *turn;

		look_row (self, (gint) y + 1, side, next);
		for (x = 0; x < side; x++)
		{
			const gsize  at = 4 * ((gsize) y * side + x);
			const Pixel *p = &now[x];
			const gfloat left = now[x > 0 ? x - 1 : 0].lift;
			const gfloat right = now[MIN (x + 1, side - 1)].lift;
			gfloat       n[3];
			gfloat       rgb[3];
			gfloat       covers;
			gfloat       length;
			guint        k;

			_lrg_blood_look_color (&look, p->mass, p->wet, p->fade, self->under, rgb);
			/* a thin edge covers little; the picture under it does the rest */
			covers = 1.0f - expf (-50.0f * p->mass);
			for (k = 0; k < 3; k++)
				/* between grains and fibres light is lost, and some of them stay to be seen (guessed) */
				color[at + k] = byte_of (to_screen (rgb[k] * (1.0f - 0.45f * p->sunk)));
			color[at + 3] = byte_of (covers * (1.0f - 0.20f * p->sunk));
			n[0] = -(right - left) / (2.0f * pixel);
			/* green points to the top of the picture, against the rows */
			n[1] = (next[x].lift - was[x].lift) / (2.0f * pixel);
			n[2] = 1.0f;
			/* what is thick cracks into flakes as it dries: between them the floor is seen,
			 * and their edges curl up (how large they are: by eye) */
			if (p->wet < 0.35f && p->mass > 0.45f && p->sunk < 0.5f)
			{
				gfloat       away[2];
				const gfloat dry = CLAMP ((0.35f - p->wet) / 0.25f, 0.0f, 1.0f) * CLAMP ((p->mass - 0.45f) / 0.3f, 0.0f, 1.0f);
				const gfloat u = (gfloat) self->ix * (gfloat) LRG_BLOOD_TILE + ((gfloat) x + 0.5f) * pixel;
				const gfloat v = (gfloat) self->iz * (gfloat) LRG_BLOOD_TILE + ((gfloat) y + 0.5f) * pixel;
				const gfloat size = 0.0055f + 0.004f * MIN (p->mass, 2.0f);
				const gfloat far = size * crack_at (u / size, v / size, away);
				const gfloat open = 0.00035f * dry;
				const gfloat gap = CLAMP ((open - far) / pixel + 0.5f, 0.0f, 1.0f) * MIN (2.0f * open / pixel, 1.0f);
				const gfloat curl = 0.35f * dry * expf (-far / (0.18f * size));

				n[0] -= curl * away[0];
				n[1] += curl * away[1];
				for (k = 0; k < 3; k++)
					color[at + k] = (guint8) ((gfloat) color[at + k] * (1.0f - 0.55f * gap));
				color[at + 3] = (guint8) ((gfloat) color[at + 3] * (1.0f - 0.35f * gap));
			}
			length = sqrtf (n[0] * n[0] + n[1] * n[1] + 1.0f);
			if (normal != NULL)
			{
				normal[at] = byte_of (0.5f + 0.5f * n[0] / length);
				normal[at + 1] = byte_of (0.5f + 0.5f * n[1] / length);
				normal[at + 2] = byte_of (0.5f + 0.5f / length);
				normal[at + 3] = 255;
			}
			if (orm != NULL)
			{
				/* wet it is a mirror, a skin takes that away, dry it is dull */
				const gfloat shine = CLAMP ((p->wet - 0.25f) / 0.6f, 0.0f, 1.0f) * (1.0f - 0.85f * p->sunk);

				orm[at] = 255;
				orm[at + 1] = byte_of (0.62f - 0.54f * shine);
				orm[at + 2] = 0;
				orm[at + 3] = 255;
			}
		}
		turn = was;
		was = now;
		now = next;
		next = turn;
	}
}

BloodPicture *
_lrg_blood_picture_new (LrgBloodFloor *floor,
                        guint          tile)
{
	const Tile   *it = g_ptr_array_index (floor->tiles, tile);
	BloodPicture *self = g_new (BloodPicture, 1);
	guint         i;
	gint          a;
	gint          b;
	gint          x;
	gint          y;

	self->settings = floor->settings != NULL ? g_object_ref (floor->settings) : NULL;
	self->ix = it->ix;
	self->iz = it->iz;
	self->capacity = floor->capacity;
	self->hold = floor->hold;
	self->rough = floor->rough;
	self->clock = floor->clock;
	memcpy (self->under, floor->under, sizeof self->under);
	memcpy (self->row, it->row, sizeof self->row);
	for (b = -1; b <= 1; b++)
		for (a = -1; a <= 1; a++)
		{
			const Tile *from = a == 0 && b == 0 ? it : tile_at (floor, it->ix + a, it->iz + b, FALSE);

			for (y = MAX (b * N, -BESIDE); y < MIN ((b + 1) * N, N + BESIDE); y++)
				for (x = MAX (a * N, -BESIDE); x < MIN ((a + 1) * N, N + BESIDE); x++)
				{
					gfloat     *out = self->spots[(y + BESIDE) * WIDE + x + BESIDE];
					const guint c = (guint) ((y - b * N) * N + x - a * N);

					if (from == NULL)
					{
						memset (out, 0, 6 * sizeof (gfloat));
						continue;
					}
					out[0] = from->water[c];
					out[1] = from->solid[c];
					out[2] = from->sunk_water[c];
					out[3] = from->sunk_solid[c];
					out[4] = from->age[c];
					out[5] = from->height[c];
				}
		}
	self->stains = g_array_new (FALSE, FALSE, sizeof (Stain));
	for (i = 0; i < floor->stains->len; i++)
	{
		const Stain *stain = &g_array_index (floor->stains, Stain, i);
		const gfloat side = (gfloat) LRG_BLOOD_TILE;
		const gfloat reach = 1.5f * MAX (stain->half[0], stain->half[1]) + 0.01f;

		if (stain->water + stain->solid > 0.0f && fabsf (stain->u - ((gfloat) it->ix + 0.5f) * side) < 0.5f * side + reach
		    && fabsf (stain->v - ((gfloat) it->iz + 0.5f) * side) < 0.5f * side + reach)
			g_array_append_vals (self->stains, stain, 1);
	}
	return self;
}

void
_lrg_blood_picture_free (BloodPicture *self)
{
	g_clear_object (&self->settings);
	g_array_unref (self->stains);
	g_free (self);
}

void
lrg_blood_floor_draw_tile (LrgBloodFloor *self,
                           guint          tile,
                           guint          side,
                           guint          first,
                           guint          n_rows,
                           guint8        *color,
                           guint8        *normal,
                           guint8        *orm)
{
	BloodPicture *picture;

	g_return_if_fail (LRG_IS_BLOOD_FLOOR (self) && color != NULL && side > 0 && side <= 8192);

	if (tile >= self->tiles->len)
		return;
	picture = _lrg_blood_picture_new (self, tile);
	_lrg_blood_picture_paint (picture, side, first, n_rows, color, normal, orm);
	_lrg_blood_picture_free (picture);
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

/* A field as 16 bits each: most of it is nothing, and runs of that are one number. */
static GVariant *
pack (const gfloat *field)
{
	GVariantBuilder builder;
	gfloat          most = 0.0f;
	guint           i = 0;

	for (i = 0; i < N * N; i++)
		most = MAX (most, field[i]);
	g_variant_builder_init (&builder, G_VARIANT_TYPE ("ay"));
	{
		guint8 head[4];
		guint  k;

		memcpy (head, &most, 4);
		for (k = 0; k < 4; k++)
			g_variant_builder_add (&builder, "y", head[k]);
	}
	for (i = 0; most > 0.0f && i < N * N;)
	{
		const guint16 v = (guint16) (field[i] / most * 65535.0f + 0.5f);
		guint         run = 1;

		if (v != 0)
		{
			g_variant_builder_add (&builder, "y", (guint8) (v & 0xff));
			g_variant_builder_add (&builder, "y", (guint8) (v >> 8));
			i++;
			continue;
		}
		while (i + run < N * N && run < 65535 && (guint16) (field[i + run] / most * 65535.0f + 0.5f) == 0)
			run++;
		g_variant_builder_add (&builder, "y", (guint8) 0);
		g_variant_builder_add (&builder, "y", (guint8) 0);
		g_variant_builder_add (&builder, "y", (guint8) (run & 0xff));
		g_variant_builder_add (&builder, "y", (guint8) (run >> 8));
		i += run;
	}
	return g_variant_builder_end (&builder);
}

static gboolean
unpack (GVariant *variant,
        gfloat   *field)
{
	gsize         n = 0;
	const guint8 *data = g_variant_get_fixed_array (variant, &n, 1);
	gfloat        most;
	gsize         at = 4;
	guint         i = 0;

	memset (field, 0, sizeof (gfloat) * N * N);
	if (n < 4)
		return FALSE;
	memcpy (&most, data, 4);
	if (!isfinite (most) || most < 0.0f || most > 1e9f)
		return FALSE;
	while (most > 0.0f && i < N * N)
	{
		guint v;

		if (at + 2 > n)
			return FALSE;
		v = data[at] | (guint) data[at + 1] << 8;
		at += 2;
		if (v != 0)
		{
			field[i++] = most * (gfloat) v / 65535.0f;
			continue;
		}
		if (at + 2 > n)
			return FALSE;
		v = data[at] | (guint) data[at + 1] << 8;
		at += 2;
		if (v == 0)
			return FALSE;
		i += v;
	}
	return at == n && i <= N * N;
}

GBytes *
lrg_blood_floor_save (LrgBloodFloor *self)
{
	GVariantBuilder     tiles;
	GVariantBuilder     stains;
	g_autoptr(GVariant) all = NULL;
	guint               i;

	g_return_val_if_fail (LRG_IS_BLOOD_FLOOR (self), NULL);

	g_variant_builder_init (&tiles, G_VARIANT_TYPE ("a(iiayayayayay)"));
	for (i = 0; i < self->tiles->len; i++)
	{
		const Tile *tile = g_ptr_array_index (self->tiles, i);

		g_variant_builder_add (&tiles, "(ii@ay@ay@ay@ay@ay)", tile->ix, tile->iz, pack (tile->water), pack (tile->solid), pack (tile->sunk_water),
		                       pack (tile->sunk_solid), pack (tile->age));
	}
	g_variant_builder_init (&stains, G_VARIANT_TYPE ("a(dddddddddyyu)"));
	for (i = 0; i < self->stains->len; i++)
	{
		const Stain *s = &g_array_index (self->stains, Stain, i);

		g_variant_builder_add (&stains, "(dddddddddyyu)", (gdouble) s->u, (gdouble) s->v, (gdouble) s->half[0], (gdouble) s->half[1], (gdouble) s->turn,
		                       (gdouble) s->water, (gdouble) s->solid, s->born, (gdouble) s->speed, (guchar) s->kind, (guchar) s->skew, s->seed);
	}
	all = g_variant_ref_sink (g_variant_new (SAVE_FORMAT, (guchar) 1, self->clock, self->totals.added, self->totals.dried, self->totals.taken, 0.0, &tiles, &stains));
	return g_variant_get_data_as_bytes (all);
}

gboolean
lrg_blood_floor_load (LrgBloodFloor  *self,
                      GBytes         *bytes,
                      GError        **error)
{
	g_autoptr(GVariant)     all = NULL;
	g_autoptr(GVariantIter) tiles = NULL;
	g_autoptr(GVariantIter) stains = NULL;
	g_autoptr(GPtrArray)    made = g_ptr_array_new_with_free_func (g_free);
	g_autoptr(GArray)       marks = g_array_new (FALSE, FALSE, sizeof (Stain));
	g_autoptr(GHashTable)   places = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	const guint             most = _lrg_wound_settings_limit (self->settings, WOUND_LIMIT_STAINS);
	GVariant               *f[5];
	gdouble                 v[9];
	gdouble                 head[5] = { 0 };
	guchar                  version = 0;
	guchar                  kind;
	guchar                  skew;
	guint32                 seed;
	gint                    ix;
	gint                    iz;
	gboolean                good;
	guint                   i;

	g_return_val_if_fail (LRG_IS_BLOOD_FLOOR (self) && bytes != NULL, FALSE);

	all = g_variant_ref_sink (g_variant_new_from_bytes (G_VARIANT_TYPE (SAVE_FORMAT), bytes, FALSE));
	good = g_variant_is_normal_form (all);
	if (good)
		g_variant_get (all, SAVE_FORMAT, &version, &head[0], &head[1], &head[2], &head[3], &head[4], &tiles, &stains);
	good = good && version == 1;
	for (i = 0; i < 5; i++)
		good = good && isfinite (head[i]) && head[i] >= 0.0;
	while (good && g_variant_iter_next (tiles, "(ii@ay@ay@ay@ay@ay)", &ix, &iz, &f[0], &f[1], &f[2], &f[3], &f[4]))
	{
		const gint64 place = ((gint64) ix << 32) | (guint32) iz;
		Tile        *tile = g_new0 (Tile, 1);
		gfloat      *to[5] = { tile->water, tile->solid, tile->sunk_water, tile->sunk_solid, tile->age };

		tile->ix = ix;
		tile->iz = iz;
		for (i = 0; i < 5; i++)
		{
			good = good && unpack (f[i], to[i]);
			g_variant_unref (f[i]);
		}
		memset (tile->row, 1, sizeof tile->row);
		g_ptr_array_add (made, tile);
		/* each place once, and none so far off that its spots have no number */
		good = good && made->len <= MOST_TILES && fabs ((gdouble) ix) * LRG_BLOOD_TILE <= FARTHEST && fabs ((gdouble) iz) * LRG_BLOOD_TILE <= FARTHEST
		       && g_hash_table_add (places, g_memdup2 (&place, sizeof place));
		if (good)
			lay_floor (self, tile);
	}
	while (good && g_variant_iter_next (stains, "(dddddddddyyu)", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &kind, &skew, &seed))
	{
		Stain stain;

		for (i = 0; i < 9; i++)
			good = good && isfinite (v[i]) && fabs (v[i]) < 1e12;
		/* none is larger than what lrg_blood_floor_press() and drops leave: a stain is gone
		 * through spot by spot */
		good = good && fabs (v[0]) <= FARTHEST && fabs (v[1]) <= FARTHEST && kind <= STAIN_SMEAR && marks->len < 65536;
		for (i = 2; i < 4; i++)
			good = good && (gfloat) v[i] > 0.0f && v[i] <= (kind == STAIN_DROP ? LARGEST_DROP : LARGEST);
		good = good && v[5] >= 0.0 && v[6] >= 0.0;
		if (!good)
			break;
		memset (&stain, 0, sizeof stain);
		stain.u = (gfloat) v[0];
		stain.v = (gfloat) v[1];
		stain.half[0] = (gfloat) v[2];
		stain.half[1] = (gfloat) v[3];
		stain.turn = (gfloat) v[4];
		stain.water = (gfloat) v[5];
		stain.solid = (gfloat) v[6];
		stain.born = v[7];
		stain.kind = kind;
		stain.seed = seed;
		stain.speed = (gfloat) v[8];
		stain.skew = skew;
		g_array_append_val (marks, stain);
	}
	if (!good)
	{
		g_set_error_literal (error, LRG_ANATOMY_ERROR, LRG_ANATOMY_ERROR_PARSE, "this is no floor with blood on it");
		return FALSE;
	}
	/* as many as may be here; the first of them are the oldest */
	if (marks->len > most)
		g_array_remove_range (marks, 0, marks->len - most);
	g_ptr_array_set_size (self->tiles, 0);
	g_hash_table_remove_all (self->index);
	for (i = 0; i < made->len; i++)
	{
		Tile        *tile = g_ptr_array_index (made, i);
		const gint64 key = ((gint64) tile->ix << 32) | (guint32) tile->iz;

		tile->born = ++self->last;
		tile->version = ++self->versions;
		tile->touched = ++self->turn;
		tile->awake = STILL;
		memset (tile->moves, STILL, sizeof tile->moves);
		g_ptr_array_add (self->tiles, tile);
		g_hash_table_insert (self->index, g_memdup2 (&key, sizeof key), tile);
	}
	g_ptr_array_set_free_func (made, NULL);
	g_array_unref (self->stains);
	self->stains = g_steal_pointer (&marks);
	self->first_stain = 0;
	self->clock = self->tidied = head[0];
	self->totals.added = head[1];
	self->totals.dried = head[2];
	self->totals.taken = head[3];
	return TRUE;
}
