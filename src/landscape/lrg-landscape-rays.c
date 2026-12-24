/* lrg-landscape-rays.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A landscape for ray traced reflections (LrgRayScene): squares of the ground
 * around the eye in the mean colours of what lies there, and the plants in
 * their coarsest detail.  The grass is in the colour of its ground.
 */

#include "config.h"

#include <string.h>

#include "lrg-landscape-private.h"
#include "../core/lrg-math3d.h"

/* squares near the eye, and the larger ones around them */
#define TILE_CELLS (16)
#define TILE_SMALL (32.0f)
#define TILE_LARGE (64.0f)
#define TILE_NEAR  (30.0f)
/* the stand-in lies this far below the ground: its cells are larger */
#define TILE_SINK  (0.04f)
/* squares that were not wanted for as many frames are dropped */
#define TILE_KEEP  (600)

typedef struct
{
	gint    x, z;
	guint   large;
} TileKey;

typedef struct
{
	TileKey  key;
	guint    seen;
	gfloat  *positions;
	gfloat  *normals;
	guint8  *colors;
	gfloat   low, high;
} Tile;

typedef struct
{
	guint    n_vertices, n_indices;
	gfloat  *positions;      /* these three: the mesh's own, which outlives us */
	gfloat  *normals;
	gfloat  *texcoords;
	guint8  *colors;         /* ours */
	guint16 *indices;
} Leafy;

struct _LandRays
{
	LandData   *land;
	gfloat      mean[LAND_N_GROUNDS][3];
	GHashTable *tiles;
	guint16     indices[TILE_CELLS * TILE_CELLS * 6];
	guint       frame;
	GHashTable *shapes;      /* LrgMeshData * -> Leafy */
};

static guint
tile_hash (gconstpointer key)
{
	const TileKey *k = (const TileKey *) key;

	return lrg_hash_2d (k->large, k->x, k->z);
}

static gboolean
tile_equal (gconstpointer a,
            gconstpointer b)
{
	return memcmp (a, b, sizeof (TileKey)) == 0;
}

static void
tile_free (gpointer data)
{
	Tile *tile = (Tile *) data;

	g_free (tile->positions);
	g_free (tile->normals);
	g_free (tile->colors);
	g_free (tile);
}

static void
leafy_free (gpointer data)
{
	Leafy *leafy = (Leafy *) data;

	g_free (leafy->colors);
	g_free (leafy->indices);
	g_free (leafy);
}

LandRays *
_lrg_land_rays_new (LandData          *land,
                    const LandGrounds *grounds)
{
	LandRays   *self = g_new0 (LandRays, 1);
	const gsize n = (gsize) grounds->size * grounds->size;
	gsize       i;
	guint       kind, c, x, z, at = 0;

	self->land = _lrg_land_data_ref (land);
	self->tiles = g_hash_table_new_full (tile_hash, tile_equal, NULL, tile_free);
	self->shapes = g_hash_table_new_full (NULL, NULL, NULL, leafy_free);
	for (kind = 0; kind < LAND_N_GROUNDS; kind++)
	{
		gdouble sum[3] = { 0.0, 0.0, 0.0 };

		for (i = 0; i < n; i += 61)
			for (c = 0; c < 3; c++)
				sum[c] += grounds->color[(kind * n + i) * 4 + c] / 255.0;
		for (c = 0; c < 3; c++)
			self->mean[kind][c] = (gfloat) (sum[c] / (gdouble) ((n + 60) / 61));
	}
	for (z = 0; z < TILE_CELLS; z++)
		for (x = 0; x < TILE_CELLS; x++)
		{
			const guint16 a = (guint16) (z * (TILE_CELLS + 1) + x), b = (guint16) (a + 1);
			const guint16 d = (guint16) (a + TILE_CELLS + 1), e = (guint16) (d + 1);

			self->indices[at++] = a, self->indices[at++] = d, self->indices[at++] = e;
			self->indices[at++] = a, self->indices[at++] = e, self->indices[at++] = b;
		}
	return self;
}

void
_lrg_land_rays_free (LandRays *self)
{
	if (self == NULL)
		return;
	g_hash_table_unref (self->tiles);
	g_hash_table_unref (self->shapes);
	_lrg_land_data_unref (self->land);
	g_free (self);
}

/* The mean colour of the ground at @x, @z, as on the screen. */
static void
color_at (const LandRays *self,
          gfloat          x,
          gfloat          z,
          guint8         *out)
{
	const LandData *land = self->land;
	const guint     n = land->n;
	const guint     ix = (guint) CLAMP ((x + land->half) / land->cell + 0.5f, 0.0f, (gfloat) (n - 1));
	const guint     iz = (guint) CLAMP ((z + land->half) / land->cell + 0.5f, 0.0f, (gfloat) (n - 1));
	const gsize     at = (gsize) iz * n + ix;
	const guint8   *splat = land->splat + at * 4, *tint = land->tint + at * 4;
	const gfloat    verge = fabsf (land->road[at * 2]) - 0.5f * land->road_width;
	const gfloat    bank = fabsf (land->map[at * 4 + 2] / 255.0f - 0.5f) * 32.0f - 0.5f * land->stream_width;
	gfloat          k[LAND_N_GROUNDS], total = 0.0f, color[3] = { 0.0f, 0.0f, 0.0f };
	guint           i, c;

	k[1] = splat[0] / 255.0f;
	k[2] = splat[1] / 255.0f;
	k[3] = splat[2] / 255.0f;
	k[4] = splat[3] / 255.0f;
	k[0] = MAX (1.0f - k[1] - k[2] - k[3] - k[4], 0.0f);
	k[5] = land->road_width > 0.0f ? 8.0f * CLAMP (0.5f - verge, 0.0f, 1.0f) : 0.0f;
	for (i = 0; i < LAND_N_GROUNDS; i++)
		total += k[i];
	for (i = 0; i < LAND_N_GROUNDS; i++)
		for (c = 0; c < 3; c++)
			color[c] += k[i] / MAX (total, 1e-6f) * self->mean[i][c] * (i < 3 ? 2.0f * tint[c] / 255.0f : 1.0f);
	if (land->stream_width > 0.0f && bank < 0.0f)
		color[0] = 0.20f, color[1] = 0.21f, color[2] = 0.15f;
	for (c = 0; c < 3; c++)
		out[c] = (guint8) (CLAMP (color[c], 0.0f, 1.0f) * 255.0f + 0.5f);
	out[3] = 255;
}

static Tile *
get_tile (LandRays *self,
          gint      x,
          gint      z,
          gboolean  large)
{
	const TileKey key = { x, z, large ? 1u : 0u };
	const gfloat  size = large ? TILE_LARGE : TILE_SMALL, cell = size / TILE_CELLS;
	Tile         *tile = (Tile *) g_hash_table_lookup (self->tiles, &key);
	guint         ix, iz, i;

	if (tile != NULL)
	{
		tile->seen = self->frame;
		return tile;
	}
	tile = g_new0 (Tile, 1);
	tile->key = key;
	tile->seen = self->frame;
	tile->positions = g_new (gfloat, (TILE_CELLS + 1) * (TILE_CELLS + 1) * 3);
	tile->normals = g_new (gfloat, (TILE_CELLS + 1) * (TILE_CELLS + 1) * 3);
	tile->colors = g_new (guint8, (TILE_CELLS + 1) * (TILE_CELLS + 1) * 4);
	tile->low = G_MAXFLOAT;
	tile->high = -G_MAXFLOAT;
	for (iz = i = 0; iz <= TILE_CELLS; iz++)
		for (ix = 0; ix <= TILE_CELLS; ix++, i++)
		{
			const gfloat px = (gfloat) x * size + (gfloat) ix * cell, pz = (gfloat) z * size + (gfloat) iz * cell;
			gfloat       y = 0.0f, side[4];
			GroomV3      n;

			(void) _lrg_land_height (self->land, px, pz, &y);
			side[0] = side[1] = side[2] = side[3] = y;
			(void) _lrg_land_height (self->land, px - cell, pz, &side[0]);
			(void) _lrg_land_height (self->land, px + cell, pz, &side[1]);
			(void) _lrg_land_height (self->land, px, pz - cell, &side[2]);
			(void) _lrg_land_height (self->land, px, pz + cell, &side[3]);
			n = gv_unit_or (gv (side[0] - side[1], 2.0f * cell, side[2] - side[3]), gv (0.0f, 1.0f, 0.0f));
			tile->positions[i * 3] = px;
			tile->positions[i * 3 + 1] = y - TILE_SINK;
			tile->positions[i * 3 + 2] = pz;
			tile->normals[i * 3] = n.x;
			tile->normals[i * 3 + 1] = n.y;
			tile->normals[i * 3 + 2] = n.z;
			tile->low = MIN (tile->low, y);
			tile->high = MAX (tile->high, y);
			color_at (self, px, pz, tile->colors + i * 4);
		}
	g_hash_table_insert (self->tiles, &tile->key, tile);
	return tile;
}

/* FALSE: rays do not find it so far. */
static gboolean
add_tile (LandRays     *self,
          LrgRayScene  *rays,
          const gfloat *origin,
          gint          x,
          gint          z,
          gboolean      large)
{
	const Tile *tile = get_tile (self, x, z, large);
	LrgRayThing thing;

	memset (&thing, 0, sizeof thing);
	thing.shape.positions = tile->positions;
	thing.shape.normals = tile->normals;
	thing.shape.colors = tile->colors;
	thing.shape.indices = self->indices;
	thing.shape.n_vertices = (TILE_CELLS + 1) * (TILE_CELLS + 1);
	thing.shape.n_indices = G_N_ELEMENTS (self->indices);
	thing.shape_key = ((guint64) (self->land->serial * 2u + (large ? 1u : 0u)) << 40) ^ G_GUINT64_CONSTANT (0x9e3779b97f4a7c15) ^
	                  ((guint64) (guint16) x << 16) ^ (guint64) (guint16) z;
	thing.thing_key = thing.shape_key;
	thing.revision = 1;
	/* its cells are flat where the ground is not: a ray that starts below it
	 * goes out through it */
	thing.one_sided = TRUE;
	lrg_math3d_identity (thing.world);
	memcpy (thing.world + 12, origin, 3 * sizeof (gfloat));
	thing.material.color[0] = thing.material.color[1] = thing.material.color[2] = 1.0f;
	thing.material.roughness = 0.9f;
	return _lrg_ray_scene_add (rays, &thing);
}

static gboolean
drop_tile (gpointer key,
           gpointer value,
           gpointer data)
{
	return ((const Tile *) value)->seen + TILE_KEEP < ((const LandRays *) data)->frame;
}

/* From the eye to a square of @size. */
static gfloat
away_from (const gfloat *eye,
           gfloat        x,
           gfloat        z,
           gfloat        size)
{
	return hypotf (MAX (MAX (x - eye[0], eye[0] - x - size), 0.0f), MAX (MAX (z - eye[2], eye[2] - z - size), 0.0f));
}

void
_lrg_land_rays_add_ground (LandRays     *self,
                           LrgRayScene  *rays,
                           const gfloat *origin,
                           const gfloat *eye,
                           gfloat        distance)
{
	const gfloat at[3] = { eye[0] - origin[0], eye[1] - origin[1], eye[2] - origin[2] };
	const gint   x0 = (gint) floorf ((at[0] - distance) / TILE_LARGE), x1 = (gint) floorf ((at[0] + distance) / TILE_LARGE);
	const gint   z0 = (gint) floorf ((at[2] - distance) / TILE_LARGE), z1 = (gint) floorf ((at[2] + distance) / TILE_LARGE);
	gint         x, z, i;

	self->frame++;
	for (z = z0; z <= z1; z++)
		for (x = x0; x <= x1; x++)
		{
			const gfloat wx = (gfloat) x * TILE_LARGE, wz = (gfloat) z * TILE_LARGE;
			const gfloat away = away_from (at, wx, wz, TILE_LARGE);
			gboolean     all = TRUE;

			if (away > distance || wx < -self->land->half || wz < -self->land->half ||
			    wx + TILE_LARGE > self->land->half || wz + TILE_LARGE > self->land->half)
				continue;
			if (away < TILE_NEAR)
				for (i = 0; i < 4; i++)
					all = add_tile (self, rays, origin, x * 2 + (i & 1), z * 2 + (i >> 1), FALSE) && all;
			if (away >= TILE_NEAR || !all)
				(void) add_tile (self, rays, origin, x, z, TRUE);
		}
	if (self->frame % 60 == 0)
		(void) g_hash_table_foreach_remove (self->tiles, drop_tile, self);
}

/* @mesh as the scene takes it. */
static const Leafy *
get_leafy (LandRays    *self,
           LrgMeshData *mesh)
{
	Leafy         *leafy = (Leafy *) g_hash_table_lookup (self->shapes, mesh);
	const guint32 *from;
	const gfloat  *color;
	gsize          n = 0, i;

	if (leafy != NULL)
		return leafy;
	leafy = g_new0 (Leafy, 1);
	leafy->n_vertices = MIN (lrg_mesh_data_get_n_vertices (mesh), 65535u);
	leafy->positions = (gfloat *) lrg_mesh_data_get_positions (mesh, NULL);
	leafy->normals = (gfloat *) lrg_mesh_data_get_normals (mesh, NULL);
	leafy->texcoords = (gfloat *) lrg_mesh_data_get_uvs (mesh, NULL);
	color = lrg_mesh_data_get_colors (mesh, NULL);
	leafy->colors = g_new (guint8, MAX ((gsize) leafy->n_vertices * 4, 4));
	/* light, where the scene wants colours of the screen */
	for (i = 0; i < (gsize) leafy->n_vertices * 4; i++)
		leafy->colors[i] = color == NULL || i % 4 == 3 ? 255
			: (guint8) (powf (CLAMP (color[i], 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f + 0.5f);
	from = lrg_mesh_data_get_indices (mesh, &n);
	leafy->indices = g_new (guint16, MAX (n, 1));
	for (i = 0; i < n; i++)
		leafy->indices[i] = (guint16) MIN (from[i], leafy->n_vertices - 1);
	leafy->n_indices = (guint) n;
	g_hash_table_insert (self->shapes, mesh, leafy);
	return leafy;
}

void
_lrg_land_rays_add_plant (LandRays           *self,
                          LrgRayScene        *rays,
                          LrgMeshData        *mesh,
                          guint               texture,
                          const LandInstance *one,
                          const gfloat       *origin)
{
	const Leafy *leafy = get_leafy (self, mesh);
	const gfloat c = one->turn[0] * one->scale, s = one->turn[1] * one->scale;
	const gfloat world[16] = { c, 0.0f, -s, 0.0f, 0.0f, one->scale, 0.0f, 0.0f, s, 0.0f, c, 0.0f,
	                           one->x + origin[0], one->y + origin[1], one->z + origin[2], 1.0f };
	LrgRayThing  thing;

	memset (&thing, 0, sizeof thing);
	thing.shape.positions = leafy->positions;
	thing.shape.normals = leafy->normals;
	thing.shape.texcoords = leafy->texcoords;
	thing.shape.colors = leafy->colors;
	thing.shape.indices = leafy->indices;
	thing.shape.n_vertices = leafy->n_vertices;
	thing.shape.n_indices = leafy->n_indices;
	thing.shape_key = (guint64) (gsize) mesh;
	thing.revision = self->land->serial;
	thing.thing_key = lrg_hash_mix (g_int_hash (&one->x) ^ lrg_hash_mix (g_int_hash (&one->z))) + G_GUINT64_CONSTANT (0x6c616e6400000000);
	memcpy (thing.world, world, sizeof world);
	thing.material.color[0] = thing.material.color[1] = thing.material.color[2] = 1.0f;
	thing.material.roughness = 0.8f;
	thing.material.albedo = texture;
	thing.material.cutoff = 0.4f;
	(void) _lrg_ray_scene_add (rays, &thing);
}
