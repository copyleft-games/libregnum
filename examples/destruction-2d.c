/* destruction-2d.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * 2D destruction with libregnum: a cannon on the hills shells pixel
 * terrain (LrgDestructibleTerrain2D: craters, a rock arch that falls in
 * pieces), a tile fortress (LrgDestructibleTilemap: cracked stages,
 * rubble, towers that come down when their feet go, a rampart that
 * snaps) and its glass windows (LrgSpriteShatter), all in one
 * LrgDestructionWorld over an LrgPhysicsWorld with its contact solver on.
 *
 * The world is in 32 units a metre (the tiles' pixel size): every
 * destructible gets units-per-meter 32 and gravity is 9.81 x 32.
 *
 * Keys: left click fires a shell at the mouse, right click drops a bomb
 * there, middle click digs, Tab toggles the fortress stress overlay,
 * R restores everything, Esc quits.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

static const gchar *license_text =
	"destruction-2d - libregnum 2D destruction example\n"
	"Copyright (C) 2026 Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published\n"
	"by the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define UPM          (32.0f)            /* world units in a metre */
#define TOUR_FRAMES  (300)              /* frames each view gets in --tour (5 s) */
#define SELF_TEST_TOUR_FRAMES (120)      /* the self-test's shorter tour stops */
#define WORLD_W      (2240)
#define WORLD_H      (1088)
#define PIXEL        (4.0f)             /* terrain pixel, world units */
#define TERRAIN_TOP  (168.0f)
#define TERRAIN_W    (560)
#define TERRAIN_H    (230)
#define MAP_W        (70)
#define MAP_H        (34)
#define PLATEAU_Y    (832.0f)           /* the fortress ground, world y */
#define STEP         (1.0f / 60.0f)
#define MAX_SHELLS   (16)
#define MAX_PUFFS    (256)

/* tile ids (1-based, as layers store them) */
enum
{
	T_STONE = 1,
	T_STONE_CRACKED,
	T_RUBBLE,
	T_FOUNDATION,
	T_WOOD,
	T_WOOD_CRACKED,
	T_CRENEL,
	T_COUNT = T_CRENEL
};

typedef struct
{
	gboolean alive;
	gfloat   x;
	gfloat   y;
	gfloat   vx;
	gfloat   vy;
	gdouble  energy;
	gdouble  radius;
} Shell;

typedef struct
{
	gfloat x;
	gfloat y;
	gfloat vx;
	gfloat vy;
	gfloat age;
	gfloat life;
	gfloat size;
	guint8 rgb[3];
} Puff;

typedef struct
{
	LrgPhysicsWorld          *physics;
	LrgDestructionWorld      *destruction;
	LrgDestructibleTerrain2D *ground;
	LrgTilemap               *map;
	LrgTilemapLayer          *layer;
	LrgDestructibleTilemap   *fort;
	GPtrArray                *windows;    /* LrgSpriteShatter* */
	Shell                     shells[MAX_SHELLS];
	Puff                      puffs[MAX_PUFFS];
	guint                     next_puff;
	gboolean                  stress_overlay;
	guint                     max_islands;
	gboolean                  textures;
} Scene;

/* ==========================================================================
 * Art: generated tiles and glass
 * ========================================================================== */

static guint32
hash2 (guint32 x,
       guint32 y)
{
	guint32 h = x * 374761393u + y * 668265263u;

	h = (h ^ (h >> 13)) * 1274126177u;
	return h ^ (h >> 16);
}

static void
put (guint8 *img,
     gint    stride,
     gint    x,
     gint    y,
     gint    r,
     gint    g,
     gint    b,
     gint    a)
{
	guint8 *p = img + 4 * (y * stride + x);

	p[0] = (guint8) CLAMP (r, 0, 255);
	p[1] = (guint8) CLAMP (g, 0, 255);
	p[2] = (guint8) CLAMP (b, 0, 255);
	p[3] = (guint8) CLAMP (a, 0, 255);
}

#define ATLAS_PAD    (2)                 /* extruded border round each tile */
#define ATLAS_PITCH  (32 + 2 * ATLAS_PAD)
#define ATLAS_W      (4 * ATLAS_PITCH)
#define ATLAS_H      (2 * ATLAS_PITCH)

/* paint_tile:
 * One 32 x 32 tile of the tileset image (4 columns), then its edge
 * pixels copied outwards into the padding, so a camera at a fractional
 * zoom never samples the neighbouring tile (seams). */
static void
paint_tile (guint8 *img,
            gint    index)
{
	gint ox = (index % 4) * ATLAS_PITCH + ATLAS_PAD;
	gint oy = (index / 4) * ATLAS_PITCH + ATLAS_PAD;
	gint x;
	gint y;

	for (y = 0; y < 32; y++)
		for (x = 0; x < 32; x++)
		{
			gint n = (gint) (hash2 ((guint32) (x + ox), (guint32) (y + oy)) % 24) - 12;
			gint row = y / 8;
			gint brick_x = (x + (row % 2) * 8) % 16;
			gint mortar = (y % 8 == 0) || brick_x == 0;
			gint r = 0;
			gint g = 0;
			gint b = 0;
			gint a = 255;

			switch (index + 1)
			{
			case T_STONE:
			case T_STONE_CRACKED:
			case T_CRENEL:
				r = mortar ? 88 : 150 + n;
				g = mortar ? 84 : 146 + n;
				b = mortar ? 80 : 138 + n;
				if (index + 1 == T_STONE_CRACKED &&
				    (abs (x - 6 - y / 2) < 1 || abs (x - 24 + y / 3) < 1 || (y > 18 && abs (x - y + 4) < 1)))
					r = g = b = 40;
				if (index + 1 == T_CRENEL && y < 12 && (x / 8) % 2 == 1)
					a = 0;
				break;
			case T_RUBBLE:
				a = y < 18 ? 0 : 255;
				r = 110 + n;
				g = 104 + n;
				b = 96 + n;
				if (y >= 18 && (hash2 ((guint32) x / 5, (guint32) y / 4) & 3) == 0)
					r = g = b = 80 + n;
				if (y < 26 && (x < 4 + (y - 18) || x > 27 - (y - 18)))
					a = 0;
				break;
			case T_FOUNDATION:
				r = mortar ? 40 : 70 + n / 2;
				g = mortar ? 38 : 66 + n / 2;
				b = mortar ? 44 : 76 + n / 2;
				break;
			case T_WOOD:
			case T_WOOD_CRACKED:
				r = 138 + n + ((y % 10 == 0) ? -40 : 0);
				g = 96 + n + ((y % 10 == 0) ? -30 : 0);
				b = 56 + n / 2;
				if (index + 1 == T_WOOD_CRACKED && abs (x - 16 - (y - 16) / 2) < 1)
					r = g = b = 30;
				break;
			default:
				a = 0;
				break;
			}
			put (img, ATLAS_W, ox + x, oy + y, r, g, b, a);
		}
	/* extrude the edges into the padding */
	for (y = -ATLAS_PAD; y < 32 + ATLAS_PAD; y++)
		for (x = -ATLAS_PAD; x < 32 + ATLAS_PAD; x++)
		{
			gint sx = CLAMP (x, 0, 31);
			gint sy = CLAMP (y, 0, 31);

			if (sx == x && sy == y)
				continue;
			memcpy (img + 4 * ((oy + y) * ATLAS_W + ox + x), img + 4 * ((oy + sy) * ATLAS_W + ox + sx), 4);
		}
}

static GrlTexture *
make_tileset_texture (void)
{
	g_autofree guint8   *img = g_new0 (guint8, ATLAS_W * ATLAS_H * 4);
	g_autoptr(GrlImage)  image = NULL;
	gint                 i;

	for (i = 0; i < T_COUNT; i++)
		paint_tile (img, i);
	image = grl_image_new_from_pixels (ATLAS_W, ATLAS_H, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, img);
	return grl_texture_new_from_image (image);
}

static GrlTexture *
make_glass_texture (void)
{
	g_autofree guint8   *img = g_new0 (guint8, 64 * 64 * 4);
	g_autoptr(GrlImage)  image = NULL;
	gint                 x;
	gint                 y;

	for (y = 0; y < 64; y++)
		for (x = 0; x < 64; x++)
		{
			gboolean frame = x < 3 || y < 3 || x > 60 || y > 60 || (x > 30 && x < 34) || (y > 30 && y < 34);
			gboolean shine = abs ((x + y) - 40) < 3 || abs ((x + y) - 50) < 1;

			if (frame)
				put (img, 64, x, y, 92, 64, 40, 255);
			else
				put (img, 64, x, y, shine ? 235 : 150 + y / 2, shine ? 245 : 200 + y / 3, 250, shine ? 230 : 150);
		}
	image = grl_image_new_from_pixels (64, 64, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, img);
	return grl_texture_new_from_image (image);
}

/* ==========================================================================
 * The scene
 * ========================================================================== */

static gint
surface_row (gint col)
{
	gfloat x = col * PIXEL;
	gfloat y;

	if (x >= 1150.0f)
		y = PLATEAU_Y;
	else if (x >= 1000.0f)
		/* a slope up to the plateau */
		y = 760.0f + (PLATEAU_Y - 760.0f) * (x - 1000.0f) / 150.0f;
	else
		y = 700.0f + 60.0f * sinf (x / 140.0f) + 18.0f * sinf (x / 41.0f + 1.0f);
	return (gint) ((y - TERRAIN_TOP) / PIXEL);
}

static void
build_ground (Scene *s)
{
	const guint8 dirt[4] = { 124, 88, 58, 255 };
	const guint8 dirt_dark[4] = { 106, 74, 50, 255 };
	const guint8 grass[4] = { 96, 152, 62, 255 };
	const guint8 stone[4] = { 132, 128, 122, 255 };
	const guint8 bedrock[4] = { 58, 56, 66, 255 };
	gint         col;
	gint         row;

	s->ground = lrg_destructible_terrain2d_new ("ground", TERRAIN_W, TERRAIN_H, PIXEL, NULL);
	g_object_set (s->ground, "units-per-meter", (gdouble) UPM, "min-island", 30u, NULL);
	lrg_destructible_terrain2d_set_origin (s->ground, 0.0f, TERRAIN_TOP);
	lrg_destructible_terrain2d_set_palette (s->ground, 1, dirt, FALSE);
	lrg_destructible_terrain2d_set_palette (s->ground, 2, dirt_dark, FALSE);
	lrg_destructible_terrain2d_set_palette (s->ground, 3, grass, FALSE);
	lrg_destructible_terrain2d_set_palette (s->ground, 4, stone, FALSE);
	lrg_destructible_terrain2d_set_palette (s->ground, 5, bedrock, TRUE);
	for (col = 0; col < TERRAIN_W; col++)
	{
		gint top = surface_row (col);

		for (row = MAX (top, 0); row < TERRAIN_H; row++)
		{
			guint8 v = (hash2 ((guint32) col / 2, (guint32) row / 2) & 3) == 0 ? 2 : 1;

			if (row < top + 3)
				v = 3;
			else if (row > top + 25 + (gint) (4.0f * sinf (col * 0.05f)) &&
			         row < top + 34 + (gint) (3.0f * sinf (col * 0.08f)))
				v = 4;
			if (row >= TERRAIN_H - 10)
				v = 5;
			lrg_destructible_terrain2d_fill_rect (s->ground, col, row, 1, 1, v);
		}
	}
	/* a rock arch between the hills: a slab on two legs over a hollow */
	lrg_destructible_terrain2d_fill_rect (s->ground, 150, 100, 70, 12, 4);
	lrg_destructible_terrain2d_fill_rect (s->ground, 150, 100, 70, 3, 3);
	lrg_destructible_terrain2d_fill_rect (s->ground, 152, 112, 10, (gint) surface_row (157) - 112 + 2, 4);
	lrg_destructible_terrain2d_fill_rect (s->ground, 208, 112, 10, (gint) surface_row (213) - 112 + 2, 4);
	/* nothing between the legs under the slab */
	for (col = 162; col < 208; col++)
		lrg_destructible_terrain2d_fill_rect (s->ground, col, 112, 1, surface_row (col) - 112, 0);
	lrg_destructible_terrain2d_set_physics (s->ground, s->physics);
	lrg_destruction_world_add (s->destruction, LRG_DESTRUCTIBLE (s->ground), NULL);
}

static void
set_tile (Scene *s,
          gint   x,
          gint   y,
          guint  tile)
{
	if (x >= 0 && y >= 0 && x < MAP_W && y < MAP_H)
		lrg_tilemap_layer_set_tile (s->layer, (guint) x, (guint) y, tile);
}

/* build_fort:
 * Two towers joined by a wooden rampart, a keep with two windows. Row 25
 * is the foundation on the plateau (y 800-832). */
static void
build_fort (Scene *s)
{
	g_autoptr(GrlTexture) art = s->textures ? make_tileset_texture () : NULL;
	LrgTileset           *ts;
	gint                  x;
	gint                  y;
	gchar                 num[8];

	/* the tileset takes its own reference to the art */
	ts = art != NULL ? lrg_tileset_new (art, 32, 32) : lrg_tileset_new_empty (32, 32, 4, 8);
	if (art != NULL)
		lrg_tileset_set_margin_spacing (ts, ATLAS_PAD, 2 * ATLAS_PAD);
	g_snprintf (num, sizeof num, "%d", T_STONE_CRACKED);
	lrg_tileset_set_tile_data (ts, T_STONE - 1, "damaged_tile", num);
	lrg_tileset_set_tile_data (ts, T_CRENEL - 1, "damaged_tile", num);
	g_snprintf (num, sizeof num, "%d", T_RUBBLE);
	lrg_tileset_set_tile_data (ts, T_STONE - 1, "destroyed_tile", num);
	lrg_tileset_set_tile_data (ts, T_FOUNDATION - 1, "anchor", "true");
	lrg_tileset_set_tile_data (ts, T_FOUNDATION - 1, "indestructible", "true");
	lrg_tileset_set_tile_data (ts, T_WOOD - 1, "material", "wood");
	g_snprintf (num, sizeof num, "%d", T_WOOD_CRACKED);
	lrg_tileset_set_tile_data (ts, T_WOOD - 1, "damaged_tile", num);
	s->map = lrg_tilemap_new (ts);
	g_object_unref (ts);
	s->layer = lrg_tilemap_layer_new (MAP_W, MAP_H);
	lrg_tilemap_add_layer (s->map, s->layer);

	for (x = 38; x < 58; x++)
		set_tile (s, x, 25, T_FOUNDATION);
	/* towers */
	for (y = 13; y < 25; y++)
		for (x = 38; x < 41; x++)
			set_tile (s, x, y, T_STONE);
	for (y = 13; y < 25; y++)
		for (x = 55; x < 58; x++)
			set_tile (s, x, y, T_STONE);
	for (x = 38; x < 41; x++)
		set_tile (s, x, 12, (x % 2) == 0 ? T_CRENEL : 0);
	for (x = 55; x < 58; x++)
		set_tile (s, x, 12, (x % 2) == 1 ? T_CRENEL : 0);
	/* the rampart between them */
	for (x = 41; x < 55; x++)
		set_tile (s, x, 14, T_WOOD);
	/* the keep, with two window holes */
	for (y = 18; y < 25; y++)
		for (x = 44; x < 52; x++)
			set_tile (s, x, y, T_STONE);
	for (x = 44; x < 52; x++)
		set_tile (s, x, 17, (x % 2) == 0 ? T_CRENEL : 0);
	for (y = 20; y < 22; y++)
	{
		set_tile (s, 45, y, 0);
		set_tile (s, 46, y, 0);
		set_tile (s, 49, y, 0);
		set_tile (s, 50, y, 0);
	}
	s->fort = lrg_destructible_tilemap_new ("fort", s->map, 0, NULL);
	g_object_set (s->fort, "units-per-meter", (gdouble) UPM, NULL);
	lrg_destructible_tilemap_set_physics (s->fort, s->physics);
	lrg_destruction_world_add (s->destruction, LRG_DESTRUCTIBLE (s->fort), NULL);
}

static void
build_windows (Scene *s)
{
	g_autoptr(GrlTexture) glass = s->textures ? make_glass_texture () : NULL;
	const gfloat          at[2][2] = { { 46.0f * 32.0f, 21.0f * 32.0f }, { 50.0f * 32.0f, 21.0f * 32.0f } };
	gint                  i;

	s->windows = g_ptr_array_new_with_free_func (g_object_unref);
	for (i = 0; i < 2; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("window-%d", i);
		LrgSpriteShatter *w = lrg_sprite_shatter_new (id, 64.0f, 64.0f, NULL);

		g_object_set (w, "units-per-meter", (gdouble) UPM, "pieces", 24u, "seed", (guint64) (11 + i), NULL);
		lrg_sprite_shatter_set_transform (w, at[i][0], at[i][1], 0.0f);
		lrg_sprite_shatter_set_texture (w, glass, NULL);
		lrg_sprite_shatter_set_physics (w, s->physics);
		lrg_destruction_world_add (s->destruction, LRG_DESTRUCTIBLE (w), NULL);
		g_ptr_array_add (s->windows, w);
	}
}

static void
scene_init (Scene    *s,
            gboolean  textures)
{
	memset (s, 0, sizeof (*s));
	s->textures = textures;
	s->physics = lrg_physics_world_new ();
	g_object_set (s->physics, "contact-solver", TRUE, NULL);
	lrg_physics_world_set_gravity (s->physics, 0.0f, 9.81f * UPM);
	lrg_physics_world_set_time_step (s->physics, STEP);
	s->destruction = lrg_destruction_world_new ();
	build_ground (s);
	build_fort (s);
	build_windows (s);
	lrg_destructible_terrain2d_update (s->ground);
}

static void
scene_clear (Scene *s)
{
	lrg_destructible_terrain2d_release_gpu (s->ground);
	g_clear_pointer (&s->windows, g_ptr_array_unref);
	g_clear_object (&s->fort);
	g_clear_object (&s->layer);
	g_clear_object (&s->map);
	g_clear_object (&s->ground);
	g_clear_object (&s->destruction);
	g_clear_object (&s->physics);
}

static void
restore_all (Scene *s)
{
	lrg_destruction_world_restore_all (s->destruction);
	memset (s->shells, 0, sizeof (s->shells));
	memset (s->puffs, 0, sizeof (s->puffs));
}

/* ==========================================================================
 * Shells, blasts and dust
 * ========================================================================== */

static void
puff (Scene  *s,
      gfloat  x,
      gfloat  y,
      gfloat  speed,
      guint   n,
      guint8  r,
      guint8  g,
      guint8  b)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		Puff   *p = &s->puffs[s->next_puff++ % MAX_PUFFS];
		guint32 h = hash2 (s->next_puff, i);
		gfloat  a = (h % 628) / 100.0f;
		gfloat  v = speed * (0.3f + (h >> 10) % 100 / 140.0f);

		p->x = x;
		p->y = y;
		p->vx = cosf (a) * v;
		p->vy = sinf (a) * v - speed * 0.3f;
		p->age = 0.0f;
		p->life = 0.8f + (h >> 20) % 100 / 80.0f;
		p->size = 6.0f + (h >> 4) % 10;
		p->rgb[0] = r;
		p->rgb[1] = g;
		p->rgb[2] = b;
	}
}

static void
blast (Scene   *s,
       gfloat   x,
       gfloat   y,
       gdouble  radius,
       gdouble  energy)
{
	g_autoptr(LrgDamageEvent) e = NULL;
	gdouble                   at[3] = { x, y, 0.0 };

	e = lrg_damage_event_new_explosion (at, radius, energy);
	lrg_destruction_world_apply_damage (s->destruction, e, NULL);
	puff (s, x, y, 260.0f, 28, 120, 100, 80);
	puff (s, x, y, 120.0f, 10, 250, 190, 90);
}

static gboolean
solid_at (Scene  *s,
          gfloat  x,
          gfloat  y)
{
	gint  cx;
	gint  cy;
	guint i;

	if (lrg_destructible_terrain2d_get_pixel (s->ground, (gint) floorf (x / PIXEL),
	                                          (gint) floorf ((y - TERRAIN_TOP) / PIXEL)) != 0)
		return TRUE;
	cx = (gint) floorf (x / 32.0f);
	cy = (gint) floorf (y / 32.0f);
	if (cx >= 0 && cy >= 0 && cx < MAP_W && cy < MAP_H && lrg_tilemap_layer_get_tile_id (s->layer, (guint) cx, (guint) cy) != 0)
		return TRUE;
	for (i = 0; i < s->windows->len; i++)
	{
		LrgSpriteShatter *w = g_ptr_array_index (s->windows, i);
		gdouble           lo[3];
		gdouble           hi[3];

		if (lrg_sprite_shatter_is_broken (w))
			continue;
		lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (w), lo, hi);
		/* the bounds are the circumscribed box; shrink to the pane */
		if (x > lo[0] + 13.0 && x < hi[0] - 13.0 && y > lo[1] + 13.0 && y < hi[1] - 13.0)
			return TRUE;
	}
	return x < 0.0f || x > WORLD_W || y > WORLD_H;
}

/* fire:
 * A shell from the cannon that lands on (tx, ty) after @flight seconds. */
static void
fire (Scene   *s,
      gfloat   tx,
      gfloat   ty,
      gfloat   flight,
      gdouble  energy)
{
	const gfloat sx = 120.0f;
	const gfloat sy = 600.0f;
	gfloat       g = 9.81f * UPM;
	guint        i;

	for (i = 0; i < MAX_SHELLS; i++)
		if (!s->shells[i].alive)
		{
			Shell *sh = &s->shells[i];

			sh->alive = TRUE;
			sh->x = sx;
			sh->y = sy;
			sh->vx = (tx - sx) / flight;
			sh->vy = (ty - sy) / flight - 0.5f * g * flight;
			sh->energy = energy;
			sh->radius = 2.2 * UPM;
			puff (s, sx + 20.0f, sy - 12.0f, 90.0f, 8, 200, 200, 200);
			return;
		}
}

static void
scene_step (Scene *s)
{
	guint i;

	for (i = 0; i < MAX_SHELLS; i++)
	{
		Shell *sh = &s->shells[i];
		guint  k;

		if (!sh->alive)
			continue;
		/* small substeps so a shell does not tunnel through a wall */
		for (k = 0; k < 8 && sh->alive; k++)
		{
			sh->vy += 9.81f * UPM * STEP / 8.0f;
			sh->x += sh->vx * STEP / 8.0f;
			sh->y += sh->vy * STEP / 8.0f;
			if (solid_at (s, sh->x, sh->y))
			{
				sh->alive = FALSE;
				blast (s, sh->x, sh->y, sh->radius, sh->energy);
			}
		}
	}
	lrg_physics_world_step (s->physics, STEP);
	lrg_destruction_world_step (s->destruction, STEP);
	s->max_islands = MAX (s->max_islands, lrg_destructible_terrain2d_get_island_count (s->ground));
	for (i = 0; i < MAX_PUFFS; i++)
	{
		Puff *p = &s->puffs[i];

		if (p->age >= p->life)
			continue;
		p->age += STEP;
		p->vy += 40.0f * STEP;
		p->vx *= 0.97f;
		p->vy *= 0.97f;
		p->x += p->vx * STEP;
		p->y += p->vy * STEP;
	}
}

/* ==========================================================================
 * Views: camera and scripted shots
 * ========================================================================== */

typedef struct
{
	const gchar *name;
	gfloat       x;
	gfloat       y;
	gfloat       zoom;
	gboolean     stress;
} View;

static const View views[] = {
	{ "overview", 960.0f, 560.0f, 1.0f, FALSE },
	{ "artillery", 700.0f, 640.0f, 1.6f, FALSE },
	{ "fortress", 1520.0f, 610.0f, 1.55f, FALSE },
	{ "collapse", 1520.0f, 610.0f, 1.55f, FALSE },
	{ "shatter", 1540.0f, 680.0f, 2.6f, FALSE },
	{ "stress", 1520.0f, 610.0f, 1.55f, TRUE },
};

static const View *
find_view (const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (views); i++)
		if (g_strcmp0 (views[i].name, name) == 0)
			return &views[i];
	return NULL;
}

/* script:
 * The scripted shots of a view, by frame. */
static void
script (Scene       *s,
        const gchar *view,
        guint        frame)
{
	gboolean all = g_strcmp0 (view, "overview") == 0;

	if (all || g_strcmp0 (view, "artillery") == 0)
	{
		/* two shells into the hills, then charges on both legs of the
		 * arch: the slab comes down as one falling piece */
		if (frame == 2)
			fire (s, 420.0f, surface_row (105) * PIXEL + TERRAIN_TOP, 1.2f, 3.0e5);
		if (frame == 20)
			fire (s, 1000.0f, surface_row (250) * PIXEL + TERRAIN_TOP, 1.4f, 3.0e5);
		if (frame == 50)
			blast (s, 157.0f * PIXEL, 650.0f, 0.9 * UPM, 3.0e5);
		if (frame == 56)
			blast (s, 213.0f * PIXEL, 650.0f, 0.9 * UPM, 3.0e5);
	}
	if (all || g_strcmp0 (view, "fortress") == 0 || g_strcmp0 (view, "collapse") == 0 ||
	    g_strcmp0 (view, "stress") == 0)
	{
		/* the right tower's foot, the keep's wall, the left tower */
		if (frame == 4)
			blast (s, 56.5f * 32.0f, 24.0f * 32.0f, 2.4 * UPM, 4.0e6);
		if (frame == 10)
			blast (s, 55.2f * 32.0f, 22.0f * 32.0f, 2.4 * UPM, 4.0e6);
		if (g_strcmp0 (view, "collapse") == 0 || all)
		{
			if (frame == 30)
				blast (s, 39.5f * 32.0f, 23.5f * 32.0f, 2.4 * UPM, 4.0e6);
			if (frame == 36)
				blast (s, 39.5f * 32.0f, 21.0f * 32.0f, 2.4 * UPM, 4.0e6);
			if (frame == 50)
				blast (s, 44.5f * 32.0f, 19.0f * 32.0f, 2.0 * UPM, 2.0e6);
		}
	}
	if (all || g_strcmp0 (view, "shatter") == 0)
	{
		/* a stone through each pane: small blasts at their centres */
		if (frame == 6)
			blast (s, 46.2f * 32.0f, 21.2f * 32.0f, 1.2 * UPM, 2.0e4);
		if (frame == 30)
			blast (s, 49.8f * 32.0f, 20.8f * 32.0f, 1.2 * UPM, 2.0e4);
	}
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

static void
draw_backdrop (void)
{
	gint i;

	DrawRectangleGradientV (-1200, -600, WORLD_W + 2400, WORLD_H + 1200, (Color) { 92, 150, 220, 255 },
	                        (Color) { 214, 228, 240, 255 });
	DrawCircle (1500, 180, 60, (Color) { 255, 240, 200, 255 });
	DrawCircle (1500, 180, 90, (Color) { 255, 240, 200, 60 });
	/* far hills */
	for (i = 0; i < 64; i++)
	{
		gfloat x0 = i * 42.0f - 200.0f;
		gfloat x1 = x0 + 42.0f;
		gfloat y0 = 560.0f + 70.0f * sinf (x0 / 230.0f) + 20.0f * sinf (x0 / 61.0f);
		gfloat y1 = 560.0f + 70.0f * sinf (x1 / 230.0f) + 20.0f * sinf (x1 / 61.0f);

		DrawTriangle ((Vector2) { x0, y0 }, (Vector2) { x0, 1100.0f }, (Vector2) { x1, y1 }, (Color) { 120, 150, 170, 255 });
		DrawTriangle ((Vector2) { x1, y1 }, (Vector2) { x0, 1100.0f }, (Vector2) { x1, 1100.0f },
		              (Color) { 120, 150, 170, 255 });
	}
}

static void
draw_cannon (void)
{
	DrawCircle (110, 614, 14, (Color) { 50, 40, 30, 255 });
	DrawRectanglePro ((Rectangle) { 110, 606, 46, 14 }, (Vector2) { 0, 7 }, -28.0f, (Color) { 40, 40, 48, 255 });
	DrawCircle (100, 626, 10, (Color) { 90, 60, 30, 255 });
	DrawCircle (124, 626, 10, (Color) { 90, 60, 30, 255 });
}

static void
draw_stress (Scene *s)
{
	LrgStressSolver *solver = lrg_destructible_tilemap_get_solver (s->fort);
	guint            n = lrg_stress_solver_get_bond_count (solver);
	guint            i;

	for (i = 0; i < n; i++)
	{
		guint   a;
		guint   b;
		gint    ax;
		gint    ay;
		gint    bx;
		gint    by;
		gdouble load;
		gfloat  t;

		if (lrg_stress_solver_is_bond_broken (solver, i) || !lrg_stress_solver_get_bond_nodes (solver, i, &a, &b) ||
		    lrg_stress_solver_is_node_removed (solver, a) || lrg_stress_solver_is_node_removed (solver, b) ||
		    !lrg_destructible_tilemap_get_node_cell (s->fort, a, &ax, &ay) ||
		    !lrg_destructible_tilemap_get_node_cell (s->fort, b, &bx, &by))
			continue;
		/* load is stress over strength: green (idle) to red (about to
		 * break), on a square-root scale so small loads still show */
		load = lrg_stress_solver_get_bond_load (solver, i);
		t = (gfloat) CLAMP (sqrt (MAX (load, 0.0)), 0.0, 1.0);
		DrawLineEx ((Vector2) { ax * 32.0f + 16.0f, ay * 32.0f + 16.0f }, (Vector2) { bx * 32.0f + 16.0f, by * 32.0f + 16.0f },
		            4.0f, (Color) { (guint8) (40 + 215 * t), (guint8) (230 - 190 * t), 50, 255 });
	}
}

static void
draw_scene (Scene *s)
{
	guint i;

	draw_backdrop ();
	lrg_destructible_terrain2d_draw (s->ground);
	draw_cannon ();
	lrg_tilemap_draw (s->map);
	lrg_destructible_tilemap_draw_debris (s->fort);
	for (i = 0; i < s->windows->len; i++)
		lrg_sprite_shatter_draw (g_ptr_array_index (s->windows, i));
	if (s->stress_overlay)
		draw_stress (s);
	for (i = 0; i < MAX_SHELLS; i++)
		if (s->shells[i].alive)
			DrawCircle ((gint) s->shells[i].x, (gint) s->shells[i].y, 5.0f, (Color) { 30, 30, 30, 255 });
	for (i = 0; i < MAX_PUFFS; i++)
	{
		Puff  *p = &s->puffs[i];
		gfloat k;

		if (p->age >= p->life)
			continue;
		k = 1.0f - p->age / p->life;
		DrawCircleV ((Vector2) { p->x, p->y }, p->size * (1.6f - k * 0.6f),
		             (Color) { p->rgb[0], p->rgb[1], p->rgb[2], (guint8) (200 * k) });
	}
}

/* ==========================================================================
 * Self-test (headless)
 * ========================================================================== */

static gint
self_test (void)
{
	Scene    s;
	guint    frame;
	guint    solid;
	guint    windows_broken = 0;
	guint    i;
	guint    v;
	gboolean ok = TRUE;

	scene_init (&s, FALSE);
	solid = lrg_destructible_terrain2d_get_solid_count (s.ground);
	for (frame = 0; frame < 300; frame++)
	{
		script (&s, "overview", frame);
		scene_step (&s);
	}
	for (i = 0; i < s.windows->len; i++)
		windows_broken += lrg_sprite_shatter_is_broken (g_ptr_array_index (s.windows, i)) ? 1 : 0;
	g_print ("terrain: %u of %u pixels left, %u outlines, up to %u falling islands\n",
	         lrg_destructible_terrain2d_get_solid_count (s.ground), solid,
	         lrg_destructible_terrain2d_get_outline_count (s.ground), s.max_islands);
	g_print ("fortress: %u tiles broken or fallen, %u debris tiles; windows broken: %u of %u\n",
	         lrg_destructible_tilemap_get_broken_count (s.fort), lrg_destructible_tilemap_get_debris_count (s.fort),
	         windows_broken, s.windows->len);
	if (lrg_destructible_terrain2d_get_solid_count (s.ground) >= solid)
	{
		g_printerr ("self-test: no craters\n");
		ok = FALSE;
	}
	if (s.max_islands == 0)
	{
		g_printerr ("self-test: the arch never fell\n");
		ok = FALSE;
	}
	if (lrg_destructible_tilemap_get_broken_count (s.fort) < 20)
	{
		g_printerr ("self-test: the fortress stood\n");
		ok = FALSE;
	}
	if (windows_broken != s.windows->len)
	{
		g_printerr ("self-test: a window survived\n");
		ok = FALSE;
	}
	restore_all (&s);
	if (lrg_destructible_terrain2d_get_solid_count (s.ground) != solid || lrg_destructible_tilemap_get_broken_count (s.fort) != 0)
	{
		g_printerr ("self-test: restore did not put it back\n");
		ok = FALSE;
	}

	/* the --tour sequence, shorter: every view's script from its frame 0,
	 * then a restore, which must put everything back each time */
	for (v = 0; ok && v < G_N_ELEMENTS (views); v++)
	{
		for (frame = 0; frame < SELF_TEST_TOUR_FRAMES; frame++)
		{
			script (&s, views[v].name, frame);
			scene_step (&s);
		}
		restore_all (&s);
		if (lrg_destructible_terrain2d_get_solid_count (s.ground) != solid ||
		    lrg_destructible_tilemap_get_broken_count (s.fort) != 0)
		{
			g_printerr ("self-test: tour: the restore after %s did not put it back\n", views[v].name);
			ok = FALSE;
		}
	}
	if (ok)
		g_print ("tour: %u views, each restored\n", (guint) G_N_ELEMENTS (views));
	scene_clear (&s);
	if (ok)
		g_print ("self-test: ok\n");
	return ok ? 0 : 1;
}

/* ==========================================================================
 * main
 * ========================================================================== */

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(GrlWindow)      window = NULL;
	g_autofree gchar         *opt_view = NULL;
	g_autofree gchar         *opt_screenshot = NULL;
	gint                      opt_frames = 120;
	gint                      opt_width = 1920;
	gint                      opt_height = 1080;
	gboolean                  opt_self_test = FALSE;
	gboolean                  opt_license = FALSE;
	gboolean                  opt_tour = FALSE;
	Scene                     s;
	const View               *view;
	Camera2D                  cam;
	guint                     frame = 0;
	guint                     view_frame = 0;  /* frames since the view started */
	guint                     tour_index = 0;
	GOptionEntry entries[] = {
		{ "view", 'v', 0, G_OPTION_ARG_STRING, &opt_view,
		  "Camera and scripted shots: overview, artillery, fortress, collapse, shatter, stress", "NAME" },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot,
		  "Run fixed steps, save a PNG after --frames frames and exit", "PATH" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 120)", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &opt_width, "Window width (default 1920)", "W" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &opt_height, "Window height (default 1080)", "H" },
		{ "tour", 't', 0, G_OPTION_ARG_NONE, &opt_tour,
		  "Visit every view in turn with its scripted shots (5 s each, restored between views)", NULL },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Run every scripted shot headless and check them", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- 2D destructible terrain, tilemaps and sprites");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  destruction-2d\n"
		"  destruction-2d --view collapse --frames 150 --screenshot collapse.png\n"
		"  destruction-2d --view artillery --frames 140 --screenshot artillery.png\n"
		"  destruction-2d --tour\n"
		"  destruction-2d --tour --frames 1000 --screenshot tour.png\n"
		"  destruction-2d --self-test\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("%s\n", error->message);
		return 1;
	}
	if (opt_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (opt_self_test)
		return self_test ();
	/* a tour starts at the first view (--view is ignored) */
	view = opt_tour ? &views[0] : find_view (opt_view != NULL ? opt_view : "overview");
	if (view == NULL)
	{
		g_printerr ("destruction-2d: unknown view %s\n", opt_view);
		return 1;
	}

	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (opt_width, opt_height, "libregnum - 2D destruction");
	grl_window_set_target_fps (window, 60);
	scene_init (&s, TRUE);
	s.stress_overlay = view->stress;
	cam.target = (Vector2) { view->x, view->y };
	cam.offset = (Vector2) { opt_width * 0.5f, opt_height * 0.5f };
	cam.rotation = 0.0f;
	cam.zoom = view->zoom * opt_height / 1088.0f;

	while (!grl_window_should_close (window))
	{
		Vector2 mouse = GetScreenToWorld2D (GetMousePosition (), cam);

		/* input (interactive runs only; a tour is hands off) */
		if (opt_screenshot == NULL && !opt_tour)
		{
			if (IsMouseButtonPressed (MOUSE_BUTTON_LEFT))
			{
				gfloat dx = mouse.x - 120.0f;

				fire (&s, mouse.x, mouse.y, CLAMP (fabsf (dx) / 900.0f, 0.5f, 2.0f), 3.0e5);
			}
			if (IsMouseButtonPressed (MOUSE_BUTTON_RIGHT))
				blast (&s, mouse.x, mouse.y, 2.4 * UPM, 4.0e6);
			if (IsMouseButtonDown (MOUSE_BUTTON_MIDDLE))
				lrg_destructible_terrain2d_carve_circle (s.ground, mouse.x, mouse.y, 20.0f);
			if (IsKeyPressed (KEY_TAB))
				s.stress_overlay = !s.stress_overlay;
			if (IsKeyPressed (KEY_R))
				restore_all (&s);
			cam.zoom = CLAMP (cam.zoom * (1.0f + GetMouseWheelMove () * 0.1f), 0.3f, 6.0f);
		}
		script (&s, view->name, view_frame);
		scene_step (&s);

		grl_window_begin_drawing (window);
		ClearBackground ((Color) { 92, 150, 220, 255 });
		BeginMode2D (cam);
		draw_scene (&s);
		EndMode2D ();
		DrawRectangle (12, 12, 760, 64, (Color) { 0, 0, 0, 120 });
		DrawText (TextFormat ("terrain %u px   fortress: %u broken, %u debris   islands %u",
		                      lrg_destructible_terrain2d_get_solid_count (s.ground),
		                      lrg_destructible_tilemap_get_broken_count (s.fort),
		                      lrg_destructible_tilemap_get_debris_count (s.fort),
		                      lrg_destructible_terrain2d_get_island_count (s.ground)),
		          24, 22, 18, RAYWHITE);
		if (opt_tour)
			DrawText (TextFormat ("tour: %s (%u/%u)   Esc: quit", view->name, tour_index + 1,
			                      (guint) G_N_ELEMENTS (views)), 24, 46, 18, RAYWHITE);
		else
			DrawText ("left: shell   right: bomb   middle: dig   Tab: stress   R: restore   wheel: zoom", 24, 46, 18,
			          RAYWHITE);
		if (opt_screenshot != NULL && (gint) frame + 1 >= opt_frames)
		{
			Image image;

			rlDrawRenderBatchActive ();
			image = LoadImageFromScreen ();
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("destruction-2d: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			grl_window_end_drawing (window);
			break;
		}
		grl_window_end_drawing (window);
		frame++;
		view_frame++;

		/* the tour: after TOUR_FRAMES the scene is restored and the next
		 * view starts its script from frame 0 with its own camera */
		if (opt_tour && view_frame >= TOUR_FRAMES)
		{
			tour_index = (tour_index + 1) % G_N_ELEMENTS (views);
			view = &views[tour_index];
			restore_all (&s);
			s.stress_overlay = view->stress;
			cam.target = (Vector2) { view->x, view->y };
			cam.zoom = view->zoom * opt_height / 1088.0f;
			view_frame = 0;
		}
	}
	scene_clear (&s);
	return 0;
}
