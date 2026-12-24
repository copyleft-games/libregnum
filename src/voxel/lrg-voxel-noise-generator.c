/* lrg-voxel-noise-generator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The stock voxel world generator. Every decision is a pure function of
 * the settings, the seed and integer world coordinates, so chunks can be
 * generated in any order on any thread and always agree at their
 * borders:
 *
 *   height(x, z) = base + amplitude * fbm(x, z)
 *                  + mountains * smoothstep(clamp(2 fbm_mask(x, z), 0, 1))
 *   biome(x, z)  = first biome containing (temperature, moisture), where
 *                  temperature drops with height so peaks get snow
 *   solid(x,y,z) = d >= 0, d = min(height - y, cave distance)
 *
 * Smooth biomes store 128 + 64 d as density, which the surface-nets
 * mesher interpolates. Trees and stamps are placed per grid cell of the
 * xz plane from a hash of the cell, and every chunk they overlap stamps
 * its own part.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-voxel-noise-generator.h"
#include "lrg-voxel-private.h"
#include "lrg-voxel-yaml-private.h"
#include "../shading/lrg-noise-private.h"
#include "../lrg-log.h"

#define TREE_CELL        (6)
#define TREE_LEAF_RADIUS (2.6)
#define TREE_REACH       (12)
#define STAMP_CELL       (16)
#define CAVE_SHARPNESS   (14.0f)

typedef struct
{
	gchar   *name;
	gfloat   t_min;
	gfloat   t_max;
	gfloat   m_min;
	gfloat   m_max;
	guint16  surface;
	guint16  filler;
	guint16  stone;
	guint    filler_depth;
	gboolean smooth;
	gfloat   tree_density;
	guint16  log;
	guint16  leaves;
} Biome;

typedef struct
{
	guint16 block;
	gfloat  chance;
	gint    min_y;
	gint    max_y;
} Ore;

typedef struct
{
	LrgVoxelVolume *volume;
	gfloat          chance;
	gint            anchor_x;
	gint            anchor_z;
	gint            sink;
	guint           size[3];
} Stamp;

struct _LrgVoxelNoiseGenerator
{
	LrgVoxelGenerator      parent_instance;

	LrgVoxelBlockRegistry *registry;
	gfloat                 base;
	gfloat                 amplitude;
	gfloat                 scale;
	guint                  octaves;
	gfloat                 mountain_amp;
	gfloat                 mountain_scale;
	gint                   sea_level;
	guint16                water;
	gboolean               caves;
	gfloat                 cave_scale;
	gfloat                 cave_threshold;
	guint                  cave_min_depth;
	gfloat                 biome_scale;
	GArray                *biomes;   /* Biome */
	GArray                *ores;     /* Ore */
	GArray                *stamps;   /* Stamp */
	Biome                  fallback;
};

G_DEFINE_FINAL_TYPE (LrgVoxelNoiseGenerator, lrg_voxel_noise_generator, LRG_TYPE_VOXEL_GENERATOR)

static void
biome_clear (gpointer data)
{
	g_clear_pointer (&((Biome *) data)->name, g_free);
}

static void
stamp_clear (gpointer data)
{
	g_clear_object (&((Stamp *) data)->volume);
}

/* ==========================================================================
 * Fields
 * ========================================================================== */

/* biome_of:
 * The biome a temperature and moisture select. */
static const Biome *
biome_of (LrgVoxelNoiseGenerator *self,
          gfloat                  t,
          gfloat                  m,
          guint                  *out_index)
{
	guint i;

	for (i = 0; i < self->biomes->len; i++)
	{
		const Biome *b = &g_array_index (self->biomes, Biome, i);

		if (t >= b->t_min && t <= b->t_max && m >= b->m_min && m <= b->m_max)
		{
			if (out_index != NULL)
				*out_index = i;
			return b;
		}
	}
	if (out_index != NULL)
		*out_index = 0;
	return (self->biomes->len > 0) ? &g_array_index (self->biomes, Biome, 0) : &self->fallback;
}

gfloat
lrg_voxel_noise_generator_height_at (LrgVoxelNoiseGenerator *self,
                                     gfloat                  x,
                                     gfloat                  z)
{
	guint32 seed;
	gfloat  h;

	g_return_val_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self), 0.0f);

	seed = lrg_voxel_generator_get_seed (LRG_VOXEL_GENERATOR (self));
	h = self->base + self->amplitude *
	    _lrg_noise_fbm2_rounded (x * self->scale, z * self->scale, (gint) self->octaves, 2.0f, 0.5f, 0.0f, seed);
	if (self->mountain_amp > 0.0f)
	{
		gfloat mask = _lrg_noise_fbm2_rounded (x * self->mountain_scale + 101.3f, z * self->mountain_scale - 47.9f,
		                                       4, 2.0f, 0.5f, 0.0f, seed + 1);

		/* smoothstep of the mask: ranges rise smoothly to at most the amplitude */
		mask = CLAMP (mask * 2.0f, 0.0f, 1.0f);
		h += self->mountain_amp * mask * mask * (3.0f - 2.0f * mask);
	}
	return h;
}

/* climate:
 * Temperature and moisture of a column (0..1); height cools it. */
static void
climate (LrgVoxelNoiseGenerator *self,
         gfloat                  x,
         gfloat                  z,
         gfloat                  h,
         gfloat                 *out_t,
         gfloat                 *out_m)
{
	guint32 seed = lrg_voxel_generator_get_seed (LRG_VOXEL_GENERATOR (self));
	gfloat  t;
	gfloat  m;

	t = 0.5f + 0.75f * _lrg_noise_fbm2_rounded (x * self->biome_scale + 300.0f, z * self->biome_scale - 211.0f,
	                                            3, 2.0f, 0.5f, 0.0f, seed + 2);
	m = 0.5f + 0.75f * _lrg_noise_fbm2_rounded (x * self->biome_scale - 613.0f, z * self->biome_scale + 77.0f,
	                                            3, 2.0f, 0.5f, 0.0f, seed + 3);
	t -= MAX (h - self->base, 0.0f) / 120.0f;
	*out_t = CLAMP (t, 0.0f, 1.0f);
	*out_m = CLAMP (m, 0.0f, 1.0f);
}

guint
lrg_voxel_noise_generator_biome_at (LrgVoxelNoiseGenerator *self,
                                    gint                    x,
                                    gint                    z)
{
	gfloat h;
	gfloat t;
	gfloat m;
	guint  index;

	g_return_val_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self), 0);

	h = lrg_voxel_noise_generator_height_at (self, (gfloat) x, (gfloat) z);
	climate (self, (gfloat) x, (gfloat) z, h, &t, &m);
	biome_of (self, t, m, &index);
	return index;
}

/* cave_distance:
 * Signed distance-like value to the nearest tunnel (negative inside). */
static gfloat
cave_distance (LrgVoxelNoiseGenerator *self,
               guint32                 seed,
               gint                    x,
               gint                    y,
               gint                    z)
{
	gfloat s = self->cave_scale;
	gfloat n1 = _lrg_noise_fbm3_rounded ((gfloat) x * s, (gfloat) y * s * 1.6f, (gfloat) z * s, 3, 2.0f, 0.5f, 0.0f,
	                                     seed + 11);
	gfloat n2 = _lrg_noise_fbm3_rounded ((gfloat) x * s + 31.7f, (gfloat) y * s * 1.6f, (gfloat) z * s - 12.1f, 3, 2.0f,
	                                     0.5f, 0.0f, seed + 23);

	return (MAX (fabsf (n1), fabsf (n2)) - self->cave_threshold) * CAVE_SHARPNESS;
}

/* ==========================================================================
 * Generation
 * ========================================================================== */

typedef struct
{
	gfloat       h;
	gint         top;
	const Biome *biome;
} Column;

/* put_if_air:
 * Writes @id at world cell (@x, @y, @z) when it lies in the chunk at
 * (@bx, @by, @bz) and holds air. */
static inline void
put_if_air (guint16 *ids,
            gint     bx,
            gint     by,
            gint     bz,
            gint     x,
            gint     y,
            gint     z,
            guint16  id,
            gboolean force)
{
	gint lx = x - bx;
	gint ly = y - by;
	gint lz = z - bz;
	guint i;

	if (lx < 0 || ly < 0 || lz < 0 || lx >= LRG_VOXEL_CHUNK_SIZE || ly >= LRG_VOXEL_CHUNK_SIZE ||
	    lz >= LRG_VOXEL_CHUNK_SIZE)
		return;
	i = lrg_voxel_chunk_index ((guint) lx, (guint) ly, (guint) lz);
	if (force || ids[i] == LRG_VOXEL_AIR)
		ids[i] = id;
}

/* place_trees:
 * Every tree whose canopy or trunk reaches this chunk: canopies first
 * (into air only), then trunks, so overlaps resolve the same way in
 * every chunk. */
static void
place_trees (LrgVoxelNoiseGenerator *self,
             guint32                 seed,
             gint                    bx,
             gint                    by,
             gint                    bz,
             guint16                *ids)
{
	gint pass;
	gint gx;
	gint gz;
	gint gx_lo = (gint) floor ((gdouble) (bx - 4) / TREE_CELL);
	gint gx_hi = (gint) floor ((gdouble) (bx + LRG_VOXEL_CHUNK_SIZE + 3) / TREE_CELL);
	gint gz_lo = (gint) floor ((gdouble) (bz - 4) / TREE_CELL);
	gint gz_hi = (gint) floor ((gdouble) (bz + LRG_VOXEL_CHUNK_SIZE + 3) / TREE_CELL);

	for (pass = 0; pass < 2; pass++)
		for (gz = gz_lo; gz <= gz_hi; gz++)
			for (gx = gx_lo; gx <= gx_hi; gx++)
			{
				guint32 hsh = lrg_voxel_hash3 (gx, 0x7ee, gz, seed);
				gfloat  roll = (gfloat) (hsh & 0xffff) / 65536.0f;
				gint    tx = gx * TREE_CELL + (gint) ((hsh >> 16) % TREE_CELL);
				gint    tz = gz * TREE_CELL + (gint) ((hsh >> 24) % TREE_CELL);
				gint    th = 4 + (gint) (lrg_voxel_hash3 (tx, 1, tz, seed) % 3);
				gfloat  h;
				gfloat  t;
				gfloat  m;
				gint    base;
				const Biome *b;

				h = lrg_voxel_noise_generator_height_at (self, (gfloat) tx, (gfloat) tz);
				climate (self, (gfloat) tx, (gfloat) tz, h, &t, &m);
				b = biome_of (self, t, m, NULL);
				if (b->tree_density <= 0.0f || roll >= b->tree_density || b->log == LRG_VOXEL_AIR)
					continue;
				base = (gint) floorf (h) + 1;
				if (self->water != LRG_VOXEL_AIR && base <= self->sea_level + 1)
					continue;
				if (base + th + 3 < by || base > by + LRG_VOXEL_CHUNK_SIZE)
					continue;

				if (pass == 0)
				{
					gdouble cx = tx + 0.5;
					gdouble cy = base + th + 0.5;
					gdouble cz = tz + 0.5;
					gint    r = (gint) ceil (TREE_LEAF_RADIUS);
					gint    x;
					gint    y;
					gint    z;

					for (z = tz - r; z <= tz + r; z++)
						for (y = base + th - r; y <= base + th + r; y++)
							for (x = tx - r; x <= tx + r; x++)
							{
								gdouble dx = x + 0.5 - cx;
								gdouble dy = (y + 0.5 - cy) * 1.2;
								gdouble dz = z + 0.5 - cz;

								if (dx * dx + dy * dy + dz * dz <= TREE_LEAF_RADIUS * TREE_LEAF_RADIUS)
									put_if_air (ids, bx, by, bz, x, y, z, b->leaves, FALSE);
							}
				}
				else
				{
					gint y;

					for (y = base; y < base + th; y++)
						put_if_air (ids, bx, by, bz, tx, y, tz, b->log, TRUE);
				}
			}
}

/* place_stamps:
 * Every stamp that reaches this chunk, into air only. */
static void
place_stamps (LrgVoxelNoiseGenerator *self,
              guint32                 seed,
              gint                    bx,
              gint                    by,
              gint                    bz,
              guint16                *ids)
{
	guint s;

	for (s = 0; s < self->stamps->len; s++)
	{
		const Stamp *st = &g_array_index (self->stamps, Stamp, s);
		gint reach = (gint) MAX (st->size[0], st->size[2]) + 1;
		gint gx_lo = (gint) floor ((gdouble) (bx - reach) / STAMP_CELL);
		gint gx_hi = (gint) floor ((gdouble) (bx + LRG_VOXEL_CHUNK_SIZE + reach) / STAMP_CELL);
		gint gz_lo = (gint) floor ((gdouble) (bz - reach) / STAMP_CELL);
		gint gz_hi = (gint) floor ((gdouble) (bz + LRG_VOXEL_CHUNK_SIZE + reach) / STAMP_CELL);
		gint gx;
		gint gz;

		for (gz = gz_lo; gz <= gz_hi; gz++)
			for (gx = gx_lo; gx <= gx_hi; gx++)
			{
				guint32 hsh = lrg_voxel_hash3 (gx, 0x5a + (gint) s, gz, seed);
				gfloat  roll = (gfloat) (hsh & 0xffff) / 65536.0f;
				gint    px = gx * STAMP_CELL + (gint) ((hsh >> 16) % STAMP_CELL);
				gint    pz = gz * STAMP_CELL + (gint) ((hsh >> 24) % STAMP_CELL);
				gint    oy;
				gint    ox;
				gint    oz;
				guint   x;
				guint   y;
				guint   z;

				if (roll >= st->chance)
					continue;
				oy = (gint) floorf (lrg_voxel_noise_generator_height_at (self, (gfloat) px, (gfloat) pz)) + 1 -
				     st->sink;
				if (self->water != LRG_VOXEL_AIR && oy + st->sink <= self->sea_level + 1)
					continue;
				ox = px - st->anchor_x;
				oz = pz - st->anchor_z;
				if (oy > by + LRG_VOXEL_CHUNK_SIZE || oy + (gint) st->size[1] < by)
					continue;
				for (z = 0; z < st->size[2]; z++)
					for (y = 0; y < st->size[1]; y++)
						for (x = 0; x < st->size[0]; x++)
						{
							guint16 id = lrg_voxel_volume_get (st->volume, (gint) x, (gint) y, (gint) z);

							if (id != LRG_VOXEL_AIR)
								put_if_air (ids, bx, by, bz, ox + (gint) x, oy + (gint) y, oz + (gint) z, id,
								            FALSE);
						}
			}
	}
}

static void
noise_generate_chunk (LrgVoxelGenerator *generator,
                      gint               cx,
                      gint               cy,
                      gint               cz,
                      LrgVoxelChunk     *chunk)
{
	LrgVoxelNoiseGenerator *self = LRG_VOXEL_NOISE_GENERATOR (generator);
	g_autofree Column  *cols = NULL;
	g_autofree guint16 *ids = NULL;
	g_autofree guint8  *dens = NULL;
	guint32  seed = lrg_voxel_generator_get_seed (generator);
	gint     bx = cx * LRG_VOXEL_CHUNK_SIZE;
	gint     by = cy * LRG_VOXEL_CHUNK_SIZE;
	gint     bz = cz * LRG_VOXEL_CHUNK_SIZE;
	gint     max_top = G_MININT;
	gboolean smooth = FALSE;
	guint    stamp_reach = 0;
	guint    i;
	gint     lx;
	gint     ly;
	gint     lz;

	/* columns: height and biome */
	cols = g_new (Column, LRG_VOXEL_CHUNK_SIZE * LRG_VOXEL_CHUNK_SIZE);
	for (lz = 0; lz < LRG_VOXEL_CHUNK_SIZE; lz++)
		for (lx = 0; lx < LRG_VOXEL_CHUNK_SIZE; lx++)
		{
			Column *c = &cols[lx + LRG_VOXEL_CHUNK_SIZE * lz];
			gfloat  t;
			gfloat  m;

			c->h = lrg_voxel_noise_generator_height_at (self, (gfloat) (bx + lx), (gfloat) (bz + lz));
			c->top = (gint) floorf (c->h);
			climate (self, (gfloat) (bx + lx), (gfloat) (bz + lz), c->h, &t, &m);
			c->biome = biome_of (self, t, m, NULL);
			max_top = MAX (max_top, c->top);
			if (c->biome->smooth)
				smooth = TRUE;
		}

	/* nothing reaches a chunk high above the terrain and the sea */
	for (i = 0; i < self->stamps->len; i++)
		stamp_reach = MAX (stamp_reach, g_array_index (self->stamps, Stamp, i).size[1]);
	if (by > max_top + TREE_REACH + (gint) stamp_reach &&
	    (self->water == LRG_VOXEL_AIR || by > self->sea_level))
		return;

	ids = g_new0 (guint16, LRG_VOXEL_CHUNK_VOLUME);
	if (smooth)
		dens = g_new0 (guint8, LRG_VOXEL_CHUNK_VOLUME);

	/* voxels: terrain, caves, sea, ores */
	for (lz = 0; lz < LRG_VOXEL_CHUNK_SIZE; lz++)
		for (ly = 0; ly < LRG_VOXEL_CHUNK_SIZE; ly++)
			for (lx = 0; lx < LRG_VOXEL_CHUNK_SIZE; lx++)
			{
				const Column *c = &cols[lx + LRG_VOXEL_CHUNK_SIZE * lz];
				const Biome  *b = c->biome;
				gint    x = bx + lx;
				gint    y = by + ly;
				gint    z = bz + lz;
				guint   idx = lrg_voxel_chunk_index ((guint) lx, (guint) ly, (guint) lz);
				gfloat  d = c->h - (gfloat) y;
				guint16 id = LRG_VOXEL_AIR;

				if (self->caves && (gfloat) y < c->h - (gfloat) self->cave_min_depth && d > -2.0f)
					d = MIN (d, cave_distance (self, seed, x, y, z));

				if (d >= 0.0f)
				{
					gint depth = c->top - y;

					if (depth <= 0)
						id = (self->water != LRG_VOXEL_AIR && c->top < self->sea_level) ? b->filler : b->surface;
					else if (depth <= (gint) b->filler_depth)
						id = b->filler;
					else
					{
						guint o;

						id = b->stone;
						for (o = 0; o < self->ores->len; o++)
						{
							const Ore *ore = &g_array_index (self->ores, Ore, o);
							guint32    hsh;

							if (y < ore->min_y || y > ore->max_y)
								continue;
							hsh = lrg_voxel_hash3 (x, y, z, seed + 97 * (o + 1));
							if ((gfloat) (hsh & 0xffffff) / 16777216.0f < ore->chance)
							{
								id = ore->block;
								break;
							}
						}
					}
				}
				else if (self->water != LRG_VOXEL_AIR && y <= self->sea_level && y > c->top)
					id = self->water;
				ids[idx] = id;

				if (dens != NULL)
				{
					if (b->smooth)
						dens[idx] = (guint8) CLAMP ((gint) lrintf (128.0f + 64.0f * d), 0, 255);
					else
						dens[idx] = (d >= 0.0f) ? 255 : 0;
					/* the stored density and the id must agree on inside */
					if (d >= 0.0f && dens[idx] < LRG_VOXEL_DENSITY_ISO)
						dens[idx] = LRG_VOXEL_DENSITY_ISO;
					else if (d < 0.0f && dens[idx] >= LRG_VOXEL_DENSITY_ISO)
						dens[idx] = LRG_VOXEL_DENSITY_ISO - 1;
				}
			}

	/* decorations that cross chunk borders */
	place_trees (self, seed, bx, by, bz, ids);
	place_stamps (self, seed, bx, by, bz, ids);

	lrg_voxel_chunk_set_ids (chunk, ids);
	if (dens != NULL)
		memcpy (lrg_voxel_chunk_get_density_data (chunk), dens, LRG_VOXEL_CHUNK_VOLUME);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_noise_generator_finalize (GObject *object)
{
	LrgVoxelNoiseGenerator *self = LRG_VOXEL_NOISE_GENERATOR (object);

	g_clear_object (&self->registry);
	g_clear_pointer (&self->biomes, g_array_unref);
	g_clear_pointer (&self->ores, g_array_unref);
	g_clear_pointer (&self->stamps, g_array_unref);
	g_clear_pointer (&self->fallback.name, g_free);

	G_OBJECT_CLASS (lrg_voxel_noise_generator_parent_class)->finalize (object);
}

static void
lrg_voxel_noise_generator_class_init (LrgVoxelNoiseGeneratorClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_noise_generator_finalize;
	LRG_VOXEL_GENERATOR_CLASS (klass)->generate_chunk = noise_generate_chunk;
}

/* reset_settings:
 * The defaults of a new generator. */
static void
reset_settings (LrgVoxelNoiseGenerator *self)
{
	self->base = 24.0f;
	self->amplitude = 10.0f;
	self->scale = 0.012f;
	self->octaves = 5;
	self->mountain_amp = 0.0f;
	self->mountain_scale = 0.003f;
	self->sea_level = 0;
	self->water = LRG_VOXEL_AIR;
	self->caves = FALSE;
	self->cave_scale = 0.035f;
	self->cave_threshold = 0.07f;
	self->cave_min_depth = 5;
	self->biome_scale = 0.0025f;
	g_array_set_size (self->biomes, 0);
	g_array_set_size (self->ores, 0);
	g_array_set_size (self->stamps, 0);
}

static void
lrg_voxel_noise_generator_init (LrgVoxelNoiseGenerator *self)
{
	self->biomes = g_array_new (FALSE, TRUE, sizeof (Biome));
	g_array_set_clear_func (self->biomes, biome_clear);
	self->ores = g_array_new (FALSE, TRUE, sizeof (Ore));
	self->stamps = g_array_new (FALSE, TRUE, sizeof (Stamp));
	g_array_set_clear_func (self->stamps, stamp_clear);
	reset_settings (self);
}

/* block_or_one:
 * A registry id by name, or 1 when the name is missing. */
static guint16
block_or_one (LrgVoxelBlockRegistry *reg,
              const gchar           *name)
{
	guint16 id = lrg_voxel_block_registry_lookup (reg, name);

	if (id != LRG_VOXEL_AIR)
		return id;
	return (lrg_voxel_block_registry_get_count (reg) > 1) ? 1 : LRG_VOXEL_AIR;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgVoxelNoiseGenerator *
lrg_voxel_noise_generator_new (LrgVoxelBlockRegistry *registry,
                               guint32                seed)
{
	LrgVoxelNoiseGenerator *self;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (registry), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_NOISE_GENERATOR, "seed", seed, NULL);
	self->registry = g_object_ref (registry);
	self->fallback.name = g_strdup ("default");
	self->fallback.t_min = 0.0f;
	self->fallback.t_max = 1.0f;
	self->fallback.m_min = 0.0f;
	self->fallback.m_max = 1.0f;
	self->fallback.surface = block_or_one (registry, "grass");
	self->fallback.filler = block_or_one (registry, "dirt");
	self->fallback.stone = block_or_one (registry, "stone");
	self->fallback.filler_depth = 3;
	self->fallback.smooth = lrg_voxel_block_registry_is_smooth (registry, self->fallback.surface);
	return self;
}

void
lrg_voxel_noise_generator_set_terrain (LrgVoxelNoiseGenerator *self,
                                       gfloat                  base,
                                       gfloat                  amplitude,
                                       gfloat                  scale,
                                       guint                   octaves)
{
	g_return_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self));

	if (isfinite (base))
		self->base = base;
	if (isfinite (amplitude))
		self->amplitude = MAX (amplitude, 0.0f);
	if (isfinite (scale) && scale > 0.0f)
		self->scale = scale;
	self->octaves = CLAMP (octaves, 1u, 12u);
}

void
lrg_voxel_noise_generator_set_mountains (LrgVoxelNoiseGenerator *self,
                                         gfloat                  amplitude,
                                         gfloat                  scale)
{
	g_return_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self));

	self->mountain_amp = (isfinite (amplitude) && amplitude > 0.0f) ? amplitude : 0.0f;
	if (isfinite (scale) && scale > 0.0f)
		self->mountain_scale = scale;
}

void
lrg_voxel_noise_generator_set_sea (LrgVoxelNoiseGenerator *self,
                                   gint                    level,
                                   guint16                 water)
{
	g_return_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self));

	self->sea_level = level;
	self->water = water;
}

void
lrg_voxel_noise_generator_set_caves (LrgVoxelNoiseGenerator *self,
                                     gboolean                enabled,
                                     gfloat                  scale,
                                     gfloat                  threshold,
                                     guint                   min_depth)
{
	g_return_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self));

	self->caves = enabled ? TRUE : FALSE;
	if (isfinite (scale) && scale > 0.0f)
		self->cave_scale = scale;
	if (isfinite (threshold) && threshold >= 0.0f)
		self->cave_threshold = threshold;
	self->cave_min_depth = min_depth;
}

void
lrg_voxel_noise_generator_set_biome_scale (LrgVoxelNoiseGenerator *self,
                                           gfloat                  scale)
{
	g_return_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self));

	if (isfinite (scale) && scale > 0.0f)
		self->biome_scale = scale;
}

void
lrg_voxel_noise_generator_clear_biomes (LrgVoxelNoiseGenerator *self)
{
	g_return_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self));

	g_array_set_size (self->biomes, 0);
}

guint
lrg_voxel_noise_generator_add_biome (LrgVoxelNoiseGenerator *self,
                                     const gchar            *name,
                                     gfloat                  temperature_min,
                                     gfloat                  temperature_max,
                                     gfloat                  moisture_min,
                                     gfloat                  moisture_max,
                                     guint16                 surface,
                                     guint16                 filler,
                                     guint                   filler_depth,
                                     guint16                 stone)
{
	Biome b;

	g_return_val_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self), 0);

	memset (&b, 0, sizeof (b));
	b.name = g_strdup ((name != NULL) ? name : "biome");
	b.t_min = temperature_min;
	b.t_max = temperature_max;
	b.m_min = moisture_min;
	b.m_max = moisture_max;
	b.surface = surface;
	b.filler = filler;
	b.filler_depth = filler_depth;
	b.stone = stone;
	b.smooth = lrg_voxel_block_registry_is_smooth (self->registry, surface);
	g_array_append_val (self->biomes, b);
	return self->biomes->len - 1;
}

void
lrg_voxel_noise_generator_set_biome_trees (LrgVoxelNoiseGenerator *self,
                                           guint                   biome,
                                           gfloat                  density,
                                           guint16                 log,
                                           guint16                 leaves)
{
	Biome *b;

	g_return_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self));
	g_return_if_fail (biome < self->biomes->len);

	b = &g_array_index (self->biomes, Biome, biome);
	b->tree_density = isfinite (density) ? CLAMP (density, 0.0f, 1.0f) : 0.0f;
	b->log = log;
	b->leaves = leaves;
}

guint
lrg_voxel_noise_generator_get_biome_count (LrgVoxelNoiseGenerator *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self), 0);

	return self->biomes->len;
}

const gchar *
lrg_voxel_noise_generator_get_biome_name (LrgVoxelNoiseGenerator *self,
                                          guint                   biome)
{
	g_return_val_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self), NULL);

	if (biome >= self->biomes->len)
		return (self->biomes->len == 0 && biome == 0) ? self->fallback.name : NULL;
	return g_array_index (self->biomes, Biome, biome).name;
}

void
lrg_voxel_noise_generator_add_ore (LrgVoxelNoiseGenerator *self,
                                   guint16                 block,
                                   gfloat                  chance,
                                   gint                    min_y,
                                   gint                    max_y)
{
	Ore ore;

	g_return_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self));

	ore.block = block;
	ore.chance = isfinite (chance) ? CLAMP (chance, 0.0f, 1.0f) : 0.0f;
	ore.min_y = MIN (min_y, max_y);
	ore.max_y = MAX (min_y, max_y);
	g_array_append_val (self->ores, ore);
}

void
lrg_voxel_noise_generator_add_stamp (LrgVoxelNoiseGenerator *self,
                                     LrgVoxelVolume         *volume,
                                     gfloat                  chance,
                                     gint                    anchor_x,
                                     gint                    anchor_z,
                                     gint                    sink)
{
	Stamp st;

	g_return_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self));
	g_return_if_fail (LRG_IS_VOXEL_VOLUME (volume));

	st.volume = g_object_ref (volume);
	st.chance = isfinite (chance) ? CLAMP (chance, 0.0f, 1.0f) : 0.0f;
	st.anchor_x = anchor_x;
	st.anchor_z = anchor_z;
	st.sink = MAX (sink, 0);
	lrg_voxel_volume_get_size (volume, &st.size[0], &st.size[1], &st.size[2]);
	g_array_append_val (self->stamps, st);
}

/* ==========================================================================
 * Recipe
 * ========================================================================== */

/* want_block:
 * A block name that must exist in the registry. */
static gboolean
want_block (LrgVoxelBlockRegistry  *reg,
            YamlNode               *node,
            const gchar            *what,
            guint16                *out,
            GError                **error)
{
	const gchar *name = lrg_voxel_yaml_scalar (node);
	guint16      id;

	if (name == NULL)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, "%s: expected a block name", what);
		return FALSE;
	}
	id = lrg_voxel_block_registry_lookup (reg, name);
	if (id == LRG_VOXEL_AIR && g_strcmp0 (name, "air") != 0)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, "%s: unknown block '%s'", what, name);
		return FALSE;
	}
	*out = id;
	return TRUE;
}

/* want_range:
 * A [min, max] pair inside 0..1. */
static gboolean
want_range (YamlNode     *node,
            const gchar  *what,
            gfloat       *out_min,
            gfloat       *out_max,
            GError      **error)
{
	gdouble v[2];

	if (!lrg_voxel_yaml_vector (node, what, 2, v, error))
		return FALSE;
	if (v[0] < 0.0 || v[1] > 1.0 || v[0] > v[1])
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, "%s: expected 0 <= min <= max <= 1", what);
		return FALSE;
	}
	*out_min = (gfloat) v[0];
	*out_max = (gfloat) v[1];
	return TRUE;
}

/* opt_double / opt_uint:
 * Optional number keys of a mapping. */
static gboolean
opt_double (YamlMapping  *m,
            const gchar  *key,
            const gchar  *what,
            gdouble       min,
            gdouble       max,
            gfloat       *inout,
            GError      **error)
{
	gdouble v;

	if (!yaml_mapping_has_member (m, key))
		return TRUE;
	if (!lrg_voxel_yaml_double (yaml_mapping_get_member (m, key), what, min, max, &v, error))
		return FALSE;
	*inout = (gfloat) v;
	return TRUE;
}

static gboolean
opt_int (YamlMapping  *m,
         const gchar  *key,
         const gchar  *what,
         gint64        min,
         gint64        max,
         gint         *inout,
         GError      **error)
{
	gint64 v;

	if (!yaml_mapping_has_member (m, key))
		return TRUE;
	if (!lrg_voxel_yaml_int (yaml_mapping_get_member (m, key), what, min, max, &v, error))
		return FALSE;
	*inout = (gint) v;
	return TRUE;
}

/* parse_recipe:
 * Reads a recipe into @self (a scratch generator the caller commits). */
static gboolean
parse_recipe (LrgVoxelNoiseGenerator  *self,
              YamlMapping             *root,
              GError                 **error)
{
	static const gchar *const root_keys[] = {
		"generator", "seed", "terrain", "mountains", "sea", "caves", "biome-scale", "biomes", "ores", NULL
	};
	static const gchar *const terrain_keys[] = { "base", "amplitude", "scale", "octaves", NULL };
	static const gchar *const mountain_keys[] = { "amplitude", "scale", NULL };
	static const gchar *const sea_keys[] = { "level", "block", NULL };
	static const gchar *const cave_keys[] = { "enabled", "scale", "threshold", "min-depth", NULL };
	static const gchar *const biome_keys[] = {
		"name", "temperature", "moisture", "surface", "filler", "filler-depth", "stone", "trees", NULL
	};
	static const gchar *const tree_keys[] = { "density", "log", "leaves", NULL };
	static const gchar *const ore_keys[] = { "block", "chance", "min-y", "max-y", NULL };
	LrgVoxelBlockRegistry *reg = self->registry;

	if (!lrg_voxel_yaml_check_keys (root, root_keys, "recipe", error))
		return FALSE;
	if (yaml_mapping_has_member (root, "generator") &&
	    g_strcmp0 (lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "generator")), "noise") != 0)
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		                     "recipe.generator: only \"noise\" is supported");
		return FALSE;
	}
	if (yaml_mapping_has_member (root, "seed"))
	{
		guint64 seed;

		if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (root, "seed"), "recipe.seed", G_MAXUINT32,
		                          &seed, error))
			return FALSE;
		lrg_voxel_generator_set_seed (LRG_VOXEL_GENERATOR (self), (guint32) seed);
	}
	if (yaml_mapping_has_member (root, "terrain"))
	{
		YamlMapping *m = lrg_voxel_yaml_mapping (yaml_mapping_get_member (root, "terrain"), "terrain", error);
		gint octaves = (gint) self->octaves;

		if (m == NULL || !lrg_voxel_yaml_check_keys (m, terrain_keys, "terrain", error) ||
		    !opt_double (m, "base", "terrain.base", -1e6, 1e6, &self->base, error) ||
		    !opt_double (m, "amplitude", "terrain.amplitude", 0.0, 1e5, &self->amplitude, error) ||
		    !opt_double (m, "scale", "terrain.scale", 1e-6, 10.0, &self->scale, error) ||
		    !opt_int (m, "octaves", "terrain.octaves", 1, 12, &octaves, error))
			return FALSE;
		self->octaves = (guint) octaves;
	}
	if (yaml_mapping_has_member (root, "mountains"))
	{
		YamlMapping *m = lrg_voxel_yaml_mapping (yaml_mapping_get_member (root, "mountains"), "mountains", error);

		if (m == NULL || !lrg_voxel_yaml_check_keys (m, mountain_keys, "mountains", error) ||
		    !opt_double (m, "amplitude", "mountains.amplitude", 0.0, 1e5, &self->mountain_amp, error) ||
		    !opt_double (m, "scale", "mountains.scale", 1e-6, 10.0, &self->mountain_scale, error))
			return FALSE;
	}
	if (yaml_mapping_has_member (root, "sea"))
	{
		YamlMapping *m = lrg_voxel_yaml_mapping (yaml_mapping_get_member (root, "sea"), "sea", error);

		if (m == NULL || !lrg_voxel_yaml_check_keys (m, sea_keys, "sea", error) ||
		    !opt_int (m, "level", "sea.level", -1000000, 1000000, &self->sea_level, error) ||
		    !want_block (reg, yaml_mapping_get_member (m, "block"), "sea.block", &self->water, error))
			return FALSE;
	}
	if (yaml_mapping_has_member (root, "caves"))
	{
		YamlMapping *m = lrg_voxel_yaml_mapping (yaml_mapping_get_member (root, "caves"), "caves", error);
		gint min_depth = (gint) self->cave_min_depth;

		self->caves = TRUE;
		if (m == NULL || !lrg_voxel_yaml_check_keys (m, cave_keys, "caves", error) ||
		    (yaml_mapping_has_member (m, "enabled") &&
		     !lrg_voxel_yaml_bool (yaml_mapping_get_member (m, "enabled"), "caves.enabled", &self->caves, error)) ||
		    !opt_double (m, "scale", "caves.scale", 1e-6, 10.0, &self->cave_scale, error) ||
		    !opt_double (m, "threshold", "caves.threshold", 0.0, 1.0, &self->cave_threshold, error) ||
		    !opt_int (m, "min-depth", "caves.min-depth", 0, 1000, &min_depth, error))
			return FALSE;
		self->cave_min_depth = (guint) min_depth;
	}
	if (yaml_mapping_has_member (root, "biome-scale"))
	{
		gdouble v;

		if (!lrg_voxel_yaml_double (yaml_mapping_get_member (root, "biome-scale"), "recipe.biome-scale", 1e-7, 10.0,
		                            &v, error))
			return FALSE;
		self->biome_scale = (gfloat) v;
	}
	if (yaml_mapping_has_member (root, "biomes"))
	{
		YamlSequence *seq = lrg_voxel_yaml_sequence (yaml_mapping_get_member (root, "biomes"), "biomes", error);
		guint         i;

		if (seq == NULL)
			return FALSE;
		for (i = 0; i < yaml_sequence_get_length (seq); i++)
		{
			YamlMapping *m = lrg_voxel_yaml_mapping (yaml_sequence_get_element (seq, i), "biomes[]", error);
			const gchar *name;
			gfloat t0 = 0.0f, t1 = 1.0f, m0 = 0.0f, m1 = 1.0f;
			guint16 surface;
			guint16 filler;
			guint16 stone;
			gint depth = 3;
			guint index;

			if (m == NULL || !lrg_voxel_yaml_check_keys (m, biome_keys, "biomes[]", error))
				return FALSE;
			name = lrg_voxel_yaml_scalar (yaml_mapping_get_member (m, "name"));
			if (name == NULL)
			{
				g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, "biomes[].name: missing");
				return FALSE;
			}
			if ((yaml_mapping_has_member (m, "temperature") &&
			     !want_range (yaml_mapping_get_member (m, "temperature"), "biomes[].temperature", &t0, &t1, error)) ||
			    (yaml_mapping_has_member (m, "moisture") &&
			     !want_range (yaml_mapping_get_member (m, "moisture"), "biomes[].moisture", &m0, &m1, error)) ||
			    !want_block (reg, yaml_mapping_get_member (m, "surface"), "biomes[].surface", &surface, error) ||
			    !want_block (reg, yaml_mapping_get_member (m, "filler"), "biomes[].filler", &filler, error) ||
			    !want_block (reg, yaml_mapping_get_member (m, "stone"), "biomes[].stone", &stone, error) ||
			    !opt_int (m, "filler-depth", "biomes[].filler-depth", 0, 64, &depth, error))
				return FALSE;
			index = lrg_voxel_noise_generator_add_biome (self, name, t0, t1, m0, m1, surface, filler,
			                                             (guint) depth, stone);
			if (yaml_mapping_has_member (m, "trees"))
			{
				YamlMapping *tm = lrg_voxel_yaml_mapping (yaml_mapping_get_member (m, "trees"), "biomes[].trees",
				                                          error);
				gfloat  density = 0.0f;
				guint16 log;
				guint16 leaves;

				if (tm == NULL || !lrg_voxel_yaml_check_keys (tm, tree_keys, "biomes[].trees", error) ||
				    !opt_double (tm, "density", "biomes[].trees.density", 0.0, 1.0, &density, error) ||
				    !want_block (reg, yaml_mapping_get_member (tm, "log"), "biomes[].trees.log", &log, error) ||
				    !want_block (reg, yaml_mapping_get_member (tm, "leaves"), "biomes[].trees.leaves", &leaves,
				                 error))
					return FALSE;
				lrg_voxel_noise_generator_set_biome_trees (self, index, density, log, leaves);
			}
		}
	}
	if (yaml_mapping_has_member (root, "ores"))
	{
		YamlSequence *seq = lrg_voxel_yaml_sequence (yaml_mapping_get_member (root, "ores"), "ores", error);
		guint         i;

		if (seq == NULL)
			return FALSE;
		for (i = 0; i < yaml_sequence_get_length (seq); i++)
		{
			YamlMapping *m = lrg_voxel_yaml_mapping (yaml_sequence_get_element (seq, i), "ores[]", error);
			guint16 block;
			gfloat  chance = 0.01f;
			gint    lo = -1000000;
			gint    hi = 1000000;

			if (m == NULL || !lrg_voxel_yaml_check_keys (m, ore_keys, "ores[]", error) ||
			    !want_block (reg, yaml_mapping_get_member (m, "block"), "ores[].block", &block, error) ||
			    !opt_double (m, "chance", "ores[].chance", 0.0, 1.0, &chance, error) ||
			    !opt_int (m, "min-y", "ores[].min-y", -1000000, 1000000, &lo, error) ||
			    !opt_int (m, "max-y", "ores[].max-y", -1000000, 1000000, &hi, error))
				return FALSE;
			lrg_voxel_noise_generator_add_ore (self, block, chance, lo, hi);
		}
	}
	return TRUE;
}

gboolean
lrg_voxel_noise_generator_load_from_data (LrgVoxelNoiseGenerator  *self,
                                          const gchar             *data,
                                          gssize                   length,
                                          GError                 **error)
{
	g_autoptr(YamlParser)             parser = NULL;
	g_autoptr(LrgVoxelNoiseGenerator) scratch = NULL;
	YamlMapping *root;
	guint        i;

	g_return_val_if_fail (LRG_IS_VOXEL_NOISE_GENERATOR (self), FALSE);
	g_return_val_if_fail (data != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	parser = yaml_parser_new ();
	root = lrg_voxel_yaml_load_root (parser, data, length, "recipe", error);
	if (root == NULL)
		return FALSE;

	/* parse into a scratch generator, then copy over: all or nothing */
	scratch = lrg_voxel_noise_generator_new (self->registry,
	                                         lrg_voxel_generator_get_seed (LRG_VOXEL_GENERATOR (self)));
	if (!parse_recipe (scratch, root, error))
		return FALSE;

	self->base = scratch->base;
	self->amplitude = scratch->amplitude;
	self->scale = scratch->scale;
	self->octaves = scratch->octaves;
	self->mountain_amp = scratch->mountain_amp;
	self->mountain_scale = scratch->mountain_scale;
	self->sea_level = scratch->sea_level;
	self->water = scratch->water;
	self->caves = scratch->caves;
	self->cave_scale = scratch->cave_scale;
	self->cave_threshold = scratch->cave_threshold;
	self->cave_min_depth = scratch->cave_min_depth;
	self->biome_scale = scratch->biome_scale;
	g_array_set_size (self->biomes, 0);
	for (i = 0; i < scratch->biomes->len; i++)
	{
		Biome b = g_array_index (scratch->biomes, Biome, i);

		b.name = g_strdup (b.name);
		g_array_append_val (self->biomes, b);
	}
	g_array_set_size (self->ores, 0);
	g_array_append_vals (self->ores, scratch->ores->data, scratch->ores->len);
	lrg_voxel_generator_set_seed (LRG_VOXEL_GENERATOR (self),
	                              lrg_voxel_generator_get_seed (LRG_VOXEL_GENERATOR (scratch)));
	return TRUE;
}

LrgVoxelNoiseGenerator *
lrg_voxel_noise_generator_new_from_file (LrgVoxelBlockRegistry  *registry,
                                         const gchar            *path,
                                         GError                **error)
{
	g_autoptr(LrgVoxelNoiseGenerator) self = NULL;
	g_autofree gchar *data = NULL;
	g_autoptr(GError) local = NULL;
	gsize len;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (registry), NULL);
	g_return_val_if_fail (path != NULL, NULL);

	if (!g_file_get_contents (path, &data, &len, &local))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO, "Cannot read recipe '%s': %s", path,
		             local->message);
		return NULL;
	}
	self = lrg_voxel_noise_generator_new (registry, 0);
	if (!lrg_voxel_noise_generator_load_from_data (self, data, (gssize) len, error))
		return NULL;
	return g_steal_pointer (&self);
}
