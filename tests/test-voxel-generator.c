/* test-voxel-generator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelGenerator and LrgVoxelNoiseGenerator: determinism (seeds,
 * order, threads, a golden file of chunk checksums), terrain heights,
 * biomes, the sea, caves, ores, trees and stamps across chunk borders,
 * smooth biomes' density, the empty-sky fast path, the recipe document
 * and its errors, the cell hash, and named generator factories (a
 * .rvworld with `generator:`).
 *
 * Regenerate tests/golden/voxel-generator.golden with LRG_UPDATE_GOLDEN=1
 * only when a generator change is intended, and say so in the commit.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define GOLDEN_NAME "voxel-generator.golden"

typedef struct
{
	LrgVoxelBlockRegistry *reg;
	guint16 stone;
	guint16 dirt;
	guint16 grass;
	guint16 sand;
	guint16 snow;
	guint16 water;
	guint16 log;
	guint16 leaves;
	guint16 ore;
	guint16 rock;
	guint16 marker;
} Reg;

static void
reg_init (Reg *r)
{
	r->reg = lrg_voxel_block_registry_new ();
	r->stone = lrg_voxel_block_registry_add (r->reg, "stone", NULL);
	r->dirt = lrg_voxel_block_registry_add (r->reg, "dirt", NULL);
	r->grass = lrg_voxel_block_registry_add (r->reg, "grass", NULL);
	r->sand = lrg_voxel_block_registry_add (r->reg, "sand", NULL);
	r->snow = lrg_voxel_block_registry_add (r->reg, "snow", NULL);
	r->water = lrg_voxel_block_registry_add (r->reg, "water", NULL);
	lrg_voxel_block_registry_set_render_mode (r->reg, r->water, LRG_VOXEL_RENDER_LIQUID);
	r->log = lrg_voxel_block_registry_add (r->reg, "log", NULL);
	r->leaves = lrg_voxel_block_registry_add (r->reg, "leaves", NULL);
	lrg_voxel_block_registry_set_render_mode (r->reg, r->leaves, LRG_VOXEL_RENDER_CUTOUT);
	r->ore = lrg_voxel_block_registry_add (r->reg, "ore", NULL);
	r->rock = lrg_voxel_block_registry_add (r->reg, "rock", NULL);
	lrg_voxel_block_registry_set_smooth (r->reg, r->rock, TRUE);
	r->marker = lrg_voxel_block_registry_add (r->reg, "marker", NULL);
}

static const gchar *recipe =
	"generator: noise\n"
	"seed: 4242\n"
	"terrain: { base: 30, amplitude: 12, scale: 0.015, octaves: 4 }\n"
	"mountains: { amplitude: 30, scale: 0.004 }\n"
	"sea: { level: 26, block: water }\n"
	"caves: { scale: 0.04, threshold: 0.09, min-depth: 4 }\n"
	"biome-scale: 0.004\n"
	"biomes:\n"
	"  - name: tundra\n"
	"    temperature: [0.0, 0.3]\n"
	"    surface: snow\n"
	"    filler: dirt\n"
	"    stone: stone\n"
	"  - name: desert\n"
	"    temperature: [0.7, 1.0]\n"
	"    moisture: [0.0, 0.5]\n"
	"    surface: sand\n"
	"    filler: sand\n"
	"    filler-depth: 4\n"
	"    stone: stone\n"
	"  - name: forest\n"
	"    surface: grass\n"
	"    filler: dirt\n"
	"    stone: stone\n"
	"    trees: { density: 0.3, log: log, leaves: leaves }\n"
	"ores:\n"
	"  - { block: ore, chance: 0.02, min-y: -64, max-y: 20 }\n";

static LrgVoxelNoiseGenerator *
recipe_generator (Reg *r)
{
	LrgVoxelNoiseGenerator *gen = lrg_voxel_noise_generator_new (r->reg, 0);
	g_autoptr(GError) error = NULL;

	g_assert_true (lrg_voxel_noise_generator_load_from_data (gen, recipe, -1, &error));
	g_assert_no_error (error);
	return gen;
}

/* flat_generator:
 * Terrain at exactly @base with nothing else. */
static LrgVoxelNoiseGenerator *
flat_generator (Reg  *r,
                gfloat base)
{
	LrgVoxelNoiseGenerator *gen = lrg_voxel_noise_generator_new (r->reg, 9);

	lrg_voxel_noise_generator_set_terrain (gen, base, 0.0f, 0.01f, 1);
	return gen;
}

/* ==========================================================================
 * Determinism
 * ========================================================================== */

static void
test_determinism (void)
{
	Reg r;
	g_autoptr(LrgVoxelNoiseGenerator) a = NULL;
	g_autoptr(LrgVoxelNoiseGenerator) b = NULL;
	gint cx;

	reg_init (&r);
	a = recipe_generator (&r);
	b = recipe_generator (&r);
	g_assert_cmpuint (lrg_voxel_generator_get_seed (LRG_VOXEL_GENERATOR (a)), ==, 4242);

	/* same seed: same chunks, in either order */
	for (cx = 3; cx >= -3; cx--)
	{
		g_autoptr(LrgVoxelChunk) ca = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (a), cx, 0, -cx);
		g_autoptr(LrgVoxelChunk) cb = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (b), cx, 0, -cx);

		g_assert_true (lrg_voxel_chunk_equal (ca, cb));
	}
	/* a different seed: a different world */
	lrg_voxel_generator_set_seed (LRG_VOXEL_GENERATOR (b), 4243);
	{
		g_autoptr(LrgVoxelChunk) ca = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (a), 0, 0, 0);
		g_autoptr(LrgVoxelChunk) cb = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (b), 0, 0, 0);

		g_assert_false (lrg_voxel_chunk_equal (ca, cb));
	}
	g_clear_object (&r.reg);
}

typedef struct
{
	LrgVoxelGenerator *gen;
	guint64            sums[16];
} ThreadJob;

static gpointer
generate_thread (gpointer data)
{
	ThreadJob *job = data;
	guint      i;

	for (i = 0; i < 16; i++)
	{
		g_autoptr(LrgVoxelChunk) c = lrg_voxel_generator_generate (job->gen, (gint) (i % 4) - 2, 0,
		                                                           (gint) (i / 4) - 2);

		job->sums[i] = lrg_voxel_chunk_checksum (c);
	}
	return NULL;
}

static void
test_threads (void)
{
	Reg r;
	g_autoptr(LrgVoxelNoiseGenerator) gen = NULL;
	ThreadJob jobs[4];
	GThread  *threads[4];
	guint     i;

	reg_init (&r);
	gen = recipe_generator (&r);
	for (i = 0; i < 4; i++)
	{
		jobs[i].gen = LRG_VOXEL_GENERATOR (gen);
		threads[i] = g_thread_new ("generate", generate_thread, &jobs[i]);
	}
	for (i = 0; i < 4; i++)
		g_thread_join (threads[i]);
	for (i = 1; i < 4; i++)
		g_assert_cmpmem (jobs[0].sums, sizeof (jobs[0].sums), jobs[i].sums, sizeof (jobs[i].sums));
	g_clear_object (&r.reg);
}

static void
test_golden (void)
{
	Reg r;
	g_autoptr(LrgVoxelNoiseGenerator) gen = NULL;
	g_autoptr(GString) text = g_string_new ("# chunk checksums of the test recipe (tests/test-voxel-generator.c)\n");
	g_autofree gchar *golden = NULL;
	g_autofree gchar *expected = NULL;
	gint cx;
	gint cy;

	reg_init (&r);
	gen = recipe_generator (&r);
	for (cy = -1; cy <= 1; cy++)
		for (cx = -2; cx <= 2; cx++)
		{
			g_autoptr(LrgVoxelChunk) c = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (gen), cx, cy, cx * 3);

			g_string_append_printf (text, "%d %d %d %016" G_GINT64_MODIFIER "x\n", cx, cy, cx * 3,
			                        lrg_voxel_chunk_checksum (c));
		}

	/* -ffp-contract=off keeps the noise identical on x86-64 and aarch64 */
	golden = g_test_build_filename (G_TEST_DIST, "golden", GOLDEN_NAME, NULL);
	if (g_getenv ("LRG_UPDATE_GOLDEN") != NULL)
	{
		g_assert_true (g_file_set_contents (golden, text->str, -1, NULL));
		g_test_message ("wrote %s", golden);
	}
	g_assert_true (g_file_get_contents (golden, &expected, NULL, NULL));
	g_assert_cmpstr (text->str, ==, expected);
	g_clear_object (&r.reg);
}

/* ==========================================================================
 * Terrain features
 * ========================================================================== */

/* world_of:
 * A world filled with the generator's chunks in a box. */
static LrgVoxelWorld *
world_of (LrgVoxelGenerator *gen,
          gint               cx0,
          gint               cx1,
          gint               cy0,
          gint               cy1,
          gint               cz0,
          gint               cz1)
{
	LrgVoxelWorld *world = lrg_voxel_world_new ();
	gint cx;
	gint cy;
	gint cz;

	for (cz = cz0; cz <= cz1; cz++)
		for (cy = cy0; cy <= cy1; cy++)
			for (cx = cx0; cx <= cx1; cx++)
			{
				g_autoptr(LrgVoxelChunk) c = lrg_voxel_generator_generate (gen, cx, cy, cz);

				lrg_voxel_world_insert_chunk (world, cx, cy, cz, c);
			}
	return world;
}

static void
test_heights_and_sea (void)
{
	Reg r;
	g_autoptr(LrgVoxelNoiseGenerator) gen = NULL;
	g_autoptr(LrgVoxelWorld) world = NULL;
	gint x;
	gint z;
	guint water_columns = 0;

	reg_init (&r);
	gen = lrg_voxel_noise_generator_new (r.reg, 5);
	lrg_voxel_noise_generator_set_terrain (gen, 20.0f, 14.0f, 0.03f, 4);
	lrg_voxel_noise_generator_set_sea (gen, 18, r.water);
	world = world_of (LRG_VOXEL_GENERATOR (gen), 0, 1, 0, 1, 0, 1);

	for (z = 0; z < 64; z += 3)
		for (x = 0; x < 64; x += 3)
		{
			gint top = (gint) floorf (lrg_voxel_noise_generator_height_at (gen, (gfloat) x, (gfloat) z));
			gint y;

			/* ground up to floor (height), nothing solid above it but water */
			g_assert_cmpuint (lrg_voxel_world_get_voxel (world, x, top, z), !=, 0);
			g_assert_cmpuint (lrg_voxel_world_get_voxel (world, x, top, z), !=, r.water);
			for (y = top + 1; y < 64; y++)
			{
				guint16 id = lrg_voxel_world_get_voxel (world, x, y, z);

				if (y <= 18)
					g_assert_cmpuint (id, ==, r.water);
				else
					g_assert_cmpuint (id, ==, 0);
			}
			if (top < 18)
				water_columns++;
			/* the default biome: grass on dirt on stone (sand under water) */
			if (top >= 18 && top >= 4)
			{
				g_assert_cmpuint (lrg_voxel_world_get_voxel (world, x, top, z), ==, r.grass);
				g_assert_cmpuint (lrg_voxel_world_get_voxel (world, x, top - 2, z), ==, r.dirt);
				g_assert_cmpuint (lrg_voxel_world_get_voxel (world, x, top - 4, z), ==, r.stone);
			}
		}
	g_assert_cmpuint (water_columns, >, 0);
	g_assert_cmpuint (lrg_voxel_noise_generator_get_biome_count (gen), ==, 0);
	g_assert_cmpstr (lrg_voxel_noise_generator_get_biome_name (gen, 0), ==, "default");
	g_clear_object (&r.reg);
}

static void
test_biomes (void)
{
	Reg r;
	g_autoptr(LrgVoxelNoiseGenerator) gen = NULL;
	guint seen[3] = { 0, 0, 0 };
	gint x;
	gint z;

	reg_init (&r);
	gen = recipe_generator (&r);
	g_assert_cmpuint (lrg_voxel_noise_generator_get_biome_count (gen), ==, 3);
	g_assert_cmpstr (lrg_voxel_noise_generator_get_biome_name (gen, 1), ==, "desert");
	g_assert_null (lrg_voxel_noise_generator_get_biome_name (gen, 7));

	/* a wide sample shows every biome, and each column wears its surface */
	for (z = -2000; z <= 2000; z += 97)
		for (x = -2000; x <= 2000; x += 89)
		{
			guint b = lrg_voxel_noise_generator_biome_at (gen, x, z);

			g_assert_cmpuint (b, <, 3);
			seen[b]++;
		}
	g_assert_cmpuint (seen[0], >, 0);
	g_assert_cmpuint (seen[1], >, 0);
	g_assert_cmpuint (seen[2], >, 0);

	for (z = -600; z <= 600; z += 150)
		for (x = -600; x <= 600; x += 150)
		{
			gint    cx = lrg_voxel_floor_div (x, 5);
			gint    cz = lrg_voxel_floor_div (z, 5);
			gfloat  h = lrg_voxel_noise_generator_height_at (gen, (gfloat) x, (gfloat) z);
			gint    top = (gint) floorf (h);
			gint    cy = lrg_voxel_floor_div (top, 5);
			guint   b = lrg_voxel_noise_generator_biome_at (gen, x, z);
			guint16 want = (b == 0) ? r.snow : (b == 1) ? r.sand : r.grass;
			g_autoptr(LrgVoxelChunk) c = NULL;
			guint16 got;

			if (top <= 26)
				continue;   /* under the sea the surface is filler */
			c = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (gen), cx, cy, cz);
			got = lrg_voxel_chunk_get (c, (guint) (x & 31), (guint) (top & 31), (guint) (z & 31));
			/* a cave may open the surface: then it is air */
			if (got != 0)
				g_assert_cmpuint (got, ==, want);
		}
	g_clear_object (&r.reg);
}

static void
test_caves_and_ores (void)
{
	Reg r;
	g_autoptr(LrgVoxelNoiseGenerator) gen = NULL;
	g_autoptr(LrgVoxelWorld) world = NULL;
	guint underground_air = 0;
	guint stone = 0;
	guint ore = 0;
	gint x;
	gint y;
	gint z;

	reg_init (&r);
	gen = lrg_voxel_noise_generator_new (r.reg, 77);
	lrg_voxel_noise_generator_set_terrain (gen, 60.0f, 4.0f, 0.02f, 2);
	lrg_voxel_noise_generator_set_caves (gen, TRUE, 0.05f, 0.12f, 6);
	lrg_voxel_noise_generator_add_ore (gen, r.ore, 0.05f, 0, 40);
	world = world_of (LRG_VOXEL_GENERATOR (gen), 0, 1, 0, 1, 0, 1);

	for (z = 0; z < 64; z++)
		for (x = 0; x < 64; x++)
		{
			gint top = (gint) floorf (lrg_voxel_noise_generator_height_at (gen, (gfloat) x, (gfloat) z));

			for (y = 0; y <= top; y++)
			{
				guint16 id = lrg_voxel_world_get_voxel (world, x, y, z);

				/* min-depth: the top 6 voxels are never carved */
				if (y > top - 6)
					g_assert_cmpuint (id, !=, 0);
				if (id == 0)
					underground_air++;
				else if (id == r.stone)
					stone++;
				else if (id == r.ore)
				{
					ore++;
					g_assert_cmpint (y, <=, 40);
				}
			}
		}
	g_assert_cmpuint (underground_air, >, 500);
	/* about 5% of eligible stone became ore */
	g_assert_cmpfloat ((gdouble) ore / (gdouble) (ore + stone), >, 0.02);
	g_assert_cmpfloat ((gdouble) ore / (gdouble) (ore + stone), <, 0.06);
	g_clear_object (&r.reg);
}

static void
test_trees_cross_borders (void)
{
	Reg r;
	g_autoptr(LrgVoxelNoiseGenerator) gen = NULL;
	g_autoptr(LrgVoxelWorld) world = NULL;
	guint logs = 0;
	guint leaves = 0;
	guint border_logs = 0;
	gint  x;
	gint  y;
	gint  z;
	guint b;

	reg_init (&r);
	gen = flat_generator (&r, 20.0f);
	b = lrg_voxel_noise_generator_add_biome (gen, "woods", 0, 1, 0, 1, r.grass, r.dirt, 3, r.stone);
	lrg_voxel_noise_generator_set_biome_trees (gen, b, 1.0f, r.log, r.leaves);
	world = world_of (LRG_VOXEL_GENERATOR (gen), -1, 1, 0, 0, -1, 1);

	for (z = -32; z < 64; z++)
		for (y = 0; y < 32; y++)
			for (x = -32; x < 64; x++)
			{
				guint16 id = lrg_voxel_world_get_voxel (world, x, y, z);

				if (id == r.log)
				{
					guint16 below = lrg_voxel_world_get_voxel (world, x, y - 1, z);

					logs++;
					/* trunks stand on grass or on more trunk */
					g_assert_true (below == r.log || below == r.grass);
					if ((x & 31) == 0 || (x & 31) == 31 || (z & 31) == 0 || (z & 31) == 31)
						border_logs++;
				}
				else if (id == r.leaves)
				{
					leaves++;
					g_assert_cmpint (y, >, 20);
				}
			}
	/* one tree per 6 x 6 cell: about 256 trees over 96 x 96 */
	g_assert_cmpuint (logs, >, 4 * 200);
	g_assert_cmpuint (leaves, >, logs);
	g_assert_cmpuint (border_logs, >, 0);

	/* the canopy of a tree next to a border reaches into the other chunk,
	 * and that chunk generated it on its own: regenerate one chunk and
	 * compare with the world assembled from neighbours */
	{
		g_autoptr(LrgVoxelChunk) again = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (gen), 0, 0, 0);

		g_assert_true (lrg_voxel_chunk_equal (again, lrg_voxel_world_get_chunk (world, 0, 0, 0)));
	}
	g_clear_object (&r.reg);
}

static void
test_stamps (void)
{
	Reg r;
	g_autoptr(LrgVoxelNoiseGenerator) gen = NULL;
	g_autoptr(LrgVoxelVolume) stamp = lrg_voxel_volume_new (1, 2, 1);
	g_autoptr(LrgVoxelWorld) world = NULL;
	g_autoptr(GArray) coords = NULL;
	guint markers = 0;
	guint i;

	reg_init (&r);
	gen = flat_generator (&r, 10.0f);
	/* a two-voxel post sunk one voxel into the ground */
	lrg_voxel_volume_fill (stamp, r.marker);
	lrg_voxel_noise_generator_add_stamp (gen, stamp, 1.0f, 0, 0, 1);
	world = world_of (LRG_VOXEL_GENERATOR (gen), 0, 1, 0, 0, 0, 1);
	coords = lrg_voxel_world_get_chunk_coords (world);
	for (i = 0; i + 2 < coords->len; i += 3)
		markers += lrg_voxel_chunk_count_id (lrg_voxel_world_get_chunk (world, g_array_index (coords, gint, i),
		                                                                g_array_index (coords, gint, i + 1),
		                                                                g_array_index (coords, gint, i + 2)),
		                                     r.marker);
	/*
	 * Sixteen 16 x 16 cells in the 64 x 64 area, one post each. A post's
	 * sunk half meets grass (stamps only fill air), so one marker each.
	 */
	g_assert_cmpuint (markers, ==, 16);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 0, 10, 0), ==, r.grass);
	g_clear_object (&r.reg);
}

static void
test_smooth_biome (void)
{
	Reg r;
	g_autoptr(LrgVoxelNoiseGenerator) gen = NULL;
	g_autoptr(LrgVoxelChunk) chunk = NULL;
	guint x;
	guint y;
	guint z;
	guint solid = 0;

	reg_init (&r);
	gen = lrg_voxel_noise_generator_new (r.reg, 3);
	lrg_voxel_noise_generator_set_terrain (gen, 16.0f, 6.0f, 0.05f, 3);
	lrg_voxel_noise_generator_add_biome (gen, "hills", 0, 1, 0, 1, r.rock, r.rock, 2, r.rock);
	chunk = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (gen), 0, 0, 0);
	g_assert_true (lrg_voxel_chunk_has_density (chunk));

	/* the stored density agrees with the ids about inside */
	for (z = 0; z < 32; z++)
		for (y = 0; y < 32; y++)
			for (x = 0; x < 32; x++)
			{
				guint16 id = lrg_voxel_chunk_get (chunk, x, y, z);
				guint8  d = lrg_voxel_chunk_get_density (chunk, x, y, z);

				if (id != 0)
				{
					solid++;
					g_assert_cmpuint (d, >=, LRG_VOXEL_DENSITY_ISO);
				}
				else
					g_assert_cmpuint (d, <, LRG_VOXEL_DENSITY_ISO);
			}
	g_assert_cmpuint (solid, >, 1000);
	g_clear_object (&r.reg);
}

static void
test_sky_fast_path (void)
{
	Reg r;
	g_autoptr(LrgVoxelNoiseGenerator) gen = NULL;
	g_autoptr(LrgVoxelChunk) sky = NULL;
	g_autoptr(LrgVoxelChunk) base = NULL;

	reg_init (&r);
	gen = lrg_voxel_noise_generator_new (r.reg, 1);
	sky = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (gen), 0, 40, 0);
	g_assert_true (lrg_voxel_chunk_is_empty (sky));
	g_assert_true (lrg_voxel_chunk_is_uniform (sky, NULL));
	/* deep underground without caves is solid */
	base = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (gen), 0, -3, 0);
	g_assert_cmpuint (lrg_voxel_chunk_count_non_air (base), ==, LRG_VOXEL_CHUNK_VOLUME);

	/* a generator that does nothing gives air */
	{
		g_autoptr(LrgVoxelGenerator) plain = g_object_new (LRG_TYPE_VOXEL_GENERATOR, NULL);
		g_autoptr(LrgVoxelChunk) c = lrg_voxel_generator_generate (plain, 0, 0, 0);

		g_assert_true (lrg_voxel_chunk_is_empty (c));
	}
	g_clear_object (&r.reg);
}

/* ==========================================================================
 * Recipe
 * ========================================================================== */

static void
test_recipe_errors (void)
{
	static const gchar *const bad[] = {
		"generator: caves\n",
		"weather: 1\n",
		"terrain: { base: 1, wobble: 2 }\n",
		"terrain: { octaves: 40 }\n",
		"sea: { level: 4, block: lava }\n",
		"biomes:\n  - { name: a, surface: grass, filler: dirt }\n",
		"biomes:\n  - { surface: grass, filler: dirt, stone: stone }\n",
		"biomes:\n  - { name: a, temperature: [0.8, 0.2], surface: grass, filler: dirt, stone: stone }\n",
		"biomes:\n  - { name: a, surface: grass, filler: dirt, stone: stone, trees: { density: 2, log: log, leaves: leaves } }\n",
		"ores:\n  - { block: gold }\n",
		"caves: { threshold: -1 }\n",
		"seed: -4\n",
		"[1, 2]\n"
	};
	Reg r;
	guint i;

	reg_init (&r);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgVoxelNoiseGenerator) gen = lrg_voxel_noise_generator_new (r.reg, 11);
		g_autoptr(LrgVoxelChunk) before = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (gen), 0, 0, 0);
		g_autoptr(LrgVoxelChunk) after = NULL;
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_voxel_noise_generator_load_from_data (gen, bad[i], -1, &error));
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
		/* nothing changed */
		g_assert_cmpuint (lrg_voxel_generator_get_seed (LRG_VOXEL_GENERATOR (gen)), ==, 11);
		after = lrg_voxel_generator_generate (LRG_VOXEL_GENERATOR (gen), 0, 0, 0);
		g_assert_true (lrg_voxel_chunk_equal (before, after));
	}
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_voxel_noise_generator_new_from_file (r.reg, "/nonexistent.rvgen", &error));
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO);
	}
	g_clear_object (&r.reg);
}

static void
test_hash (void)
{
	guint buckets[16];
	gint  i;

	memset (buckets, 0, sizeof (buckets));
	g_assert_cmpuint (lrg_voxel_hash3 (1, 2, 3, 4), ==, lrg_voxel_hash3 (1, 2, 3, 4));
	g_assert_cmpuint (lrg_voxel_hash3 (1, 2, 3, 4), !=, lrg_voxel_hash3 (1, 2, 3, 5));
	g_assert_cmpuint (lrg_voxel_hash3 (1, 2, 3, 4), !=, lrg_voxel_hash3 (2, 1, 3, 4));
	for (i = 0; i < 16000; i++)
		buckets[lrg_voxel_hash3 (i, -i, i * 3, 9) & 15]++;
	for (i = 0; i < 16; i++)
	{
		g_assert_cmpuint (buckets[i], >, 850);
		g_assert_cmpuint (buckets[i], <, 1150);
	}
}

/* ==========================================================================
 * Named generator factories
 * ========================================================================== */

/* TestFlatGenerator:
 * A tiny generator for the factory tests: chunk row 0 gets a slab of one
 * block, FLAT_HEIGHT voxels thick; everything else stays air. */
#define FLAT_HEIGHT (4)

#define TEST_TYPE_FLAT_GENERATOR (test_flat_generator_get_type ())
G_DECLARE_FINAL_TYPE (TestFlatGenerator, test_flat_generator, TEST, FLAT_GENERATOR, LrgVoxelGenerator)

struct _TestFlatGenerator
{
	LrgVoxelGenerator parent_instance;
	guint16           block;
};

G_DEFINE_FINAL_TYPE (TestFlatGenerator, test_flat_generator, LRG_TYPE_VOXEL_GENERATOR)

static void
test_flat_generator_generate_chunk (LrgVoxelGenerator *gen,
                                    gint               cx,
                                    gint               cy,
                                    gint               cz,
                                    LrgVoxelChunk     *chunk)
{
	TestFlatGenerator *self = TEST_FLAT_GENERATOR (gen);
	gint x;
	gint y;
	gint z;

	if (cy != 0)
		return;
	for (y = 0; y < FLAT_HEIGHT; y++)
		for (z = 0; z < LRG_VOXEL_CHUNK_SIZE; z++)
			for (x = 0; x < LRG_VOXEL_CHUNK_SIZE; x++)
				lrg_voxel_chunk_set (chunk, x, y, z, self->block);
}

static void
test_flat_generator_class_init (TestFlatGeneratorClass *klass)
{
	LRG_VOXEL_GENERATOR_CLASS (klass)->generate_chunk = test_flat_generator_generate_chunk;
}

static void
test_flat_generator_init (TestFlatGenerator *self)
{
}

/* FactoryProbe:
 * The factory's user data: the block it fills with and what it saw on
 * its last call. destroyed counts destroy notifies (the probe lives on
 * the test's stack, so the notify only counts). */
typedef struct
{
	const gchar           *block_name;
	guint                  calls;
	guint                  destroyed;
	guint32                seed;
	gchar                 *recipe;
	gchar                 *base_dir;
	LrgVoxelBlockRegistry *registry;
	gboolean               fail_silently;
} FactoryProbe;

static LrgVoxelGenerator *
flat_factory (LrgVoxelBlockRegistry  *registry,
              const gchar            *recipe,
              guint32                 seed,
              const gchar            *base_dir,
              gpointer                user_data,
              GError                **error)
{
	FactoryProbe      *probe = (FactoryProbe *) user_data;
	TestFlatGenerator *gen;

	probe->calls++;
	probe->seed = seed;
	probe->registry = registry;
	g_free (probe->recipe);
	probe->recipe = g_strdup (recipe);
	g_free (probe->base_dir);
	probe->base_dir = g_strdup (base_dir);
	if (probe->fail_silently)
		return NULL;

	gen = (TestFlatGenerator *) g_object_new (TEST_TYPE_FLAT_GENERATOR, NULL);
	gen->block = lrg_voxel_block_registry_lookup (registry, probe->block_name);
	lrg_voxel_generator_set_seed (LRG_VOXEL_GENERATOR (gen), seed);
	return LRG_VOXEL_GENERATOR (gen);
}

static void
probe_destroyed (gpointer data)
{
	((FactoryProbe *) data)->destroyed++;
}

static void
probe_clear (FactoryProbe *probe)
{
	g_clear_pointer (&probe->recipe, g_free);
	g_clear_pointer (&probe->base_dir, g_free);
}

/* load_flat:
 * Loads a .rvworld into a fresh component and streams the chunks around
 * the origin. Returns NULL (with error) when loading fails. */
static LrgVoxelWorldComponent *
load_flat (const gchar  *path,
           GError      **error)
{
	g_autoptr(LrgVoxelWorldComponent) comp = lrg_voxel_world_component_new ();
	LrgVoxelStreamer *streamer;

	g_object_set (comp, "physics", FALSE, NULL);
	if (!lrg_voxel_world_component_load_asset (comp, path, error))
		return NULL;
	streamer = lrg_voxel_world_component_get_streamer (comp);
	g_assert_nonnull (streamer);
	lrg_voxel_streamer_add_viewer (streamer, 8.0, 2.0, 8.0);
	g_assert_true (lrg_voxel_streamer_wait_idle (streamer, 20000));
	return g_steal_pointer (&comp);
}

/* an edit has to be meshed: the world is not settled until it was drawn */
static void
world_edit_unsettles (LrgVoxelWorldComponent *comp)
{
	LrgVoxelWorld *world = lrg_voxel_world_component_get_world (comp);

	lrg_voxel_world_set_voxel (world, 3, FLAT_HEIGHT, 3, lrg_voxel_world_get_voxel (world, 3, 0, 3));
	g_assert_false (lrg_voxel_world_component_is_settled (comp));
}

static void
test_factory_rvworld (void)
{
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-genfactory-XXXXXX", NULL);
	g_autofree gchar *blocks = g_build_filename (dir, "blocks.yaml", NULL);
	g_autofree gchar *seeded = g_build_filename (dir, "seeded.rvworld", NULL);
	g_autofree gchar *plain = g_build_filename (dir, "plain.rvworld", NULL);
	g_autofree gchar *recipe = g_build_filename (dir, "flat.recipe", NULL);
	g_autoptr(GError) error = NULL;
	FactoryProbe      a = { "stone", 0, 0, 0, NULL, NULL, NULL, FALSE };
	FactoryProbe      b = { "dirt", 0, 0, 0, NULL, NULL, NULL, FALSE };
	guint16           stone;
	guint16           dirt;

	g_assert_true (g_file_set_contents (blocks, "blocks:\n  - name: stone\n    color: \"#808080\"\n"
	                                    "  - name: dirt\n    color: \"#806040\"\n", -1, NULL));
	/* the recipe file need not exist: the factory gets the resolved path */
	g_assert_true (g_file_set_contents (seeded, "rvworld: 1\nblocks: blocks.yaml\ngenerator: test-flat\n"
	                                    "recipe: flat.recipe\nseed: 5\nload-radius: 1\n"
	                                    "height-range: [-1, 1]\nlighting: false\n", -1, NULL));
	g_assert_true (g_file_set_contents (plain, "rvworld: 1\nblocks: blocks.yaml\ngenerator: test-flat\n"
	                                    "load-radius: 1\nheight-range: [0, 0]\nlighting: false\n", -1, NULL));

	/* --- unknown name: an error naming it and the module hint --- */
	g_assert_null (load_flat (seeded, &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED);
	g_assert_nonnull (strstr (error->message, "test-flat"));
	g_assert_nonnull (strstr (error->message, "module"));
	g_clear_error (&error);

	/* --- registered: chunks come from the factory's generator --- */
	lrg_voxel_generator_register_factory ("test-flat", flat_factory, &a, probe_destroyed);
	{
		g_autoptr(LrgVoxelWorldComponent) comp = load_flat (seeded, &error);
		LrgVoxelWorld *world;

		g_assert_no_error (error);
		g_assert_nonnull (comp);
		world = lrg_voxel_world_component_get_world (comp);
		stone = lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "stone");
		dirt = lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "dirt");
		g_assert_cmpuint (stone, !=, 0);
		g_assert_cmpuint (dirt, !=, 0);
		g_assert_cmpuint (a.calls, ==, 1);
		g_assert_cmpuint (a.seed, ==, 5);
		g_assert_cmpstr (a.base_dir, ==, dir);
		g_assert_cmpstr (a.recipe, ==, recipe);
		g_assert_true (a.registry == lrg_voxel_world_get_registry (world));
		g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 3, 0, 3), ==, stone);
		g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 3, FLAT_HEIGHT - 1, 3), ==, stone);
		g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 3, FLAT_HEIGHT, 3), ==, 0);
		/* a neighbouring chunk, generated too */
		g_assert_cmpuint (lrg_voxel_world_get_voxel (world, LRG_VOXEL_CHUNK_SIZE + 5, 1, 3), ==, stone);
		g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 3, -3, 3), ==, 0);
	}

	/* --- drawn on demand: not settled until drawn often enough --- */
	{
		g_autoptr(LrgVoxelWorldComponent) comp = lrg_voxel_world_component_new ();
		g_autoptr(LrgEntity3D) entity = lrg_entity3d_new ();
		g_autoptr(LrgRenderList) list = lrg_render_list_new ();
		guint draws = 0;

		g_object_set (comp, "physics", FALSE, NULL);
		g_assert_true (lrg_voxel_world_component_load_asset (comp, seeded, &error));
		g_assert_no_error (error);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (comp));
		g_assert_false (lrg_voxel_world_component_is_settled (comp));
		while (!lrg_voxel_world_component_is_settled (comp) && draws < 5000)
		{
			lrg_component_collect_render (LRG_COMPONENT (comp), list);
			draws++;
			g_usleep (500);
		}
		g_assert_true (lrg_voxel_world_component_is_settled (comp));
		g_assert_cmpuint (draws, >, 1);
		world_edit_unsettles (comp);
		a.calls = 1;   /* the counts below are load_flat()'s */
	}

	/* --- no seed, no recipe: seed 0 and a NULL recipe --- */
	{
		g_autoptr(LrgVoxelWorldComponent) comp = load_flat (plain, &error);

		g_assert_no_error (error);
		g_assert_nonnull (comp);
		g_assert_cmpuint (a.calls, ==, 2);
		g_assert_cmpuint (a.seed, ==, 0);
		g_assert_null (a.recipe);
		g_assert_cmpstr (a.base_dir, ==, dir);
	}

	/* --- re-registering replaces the factory and frees the old data --- */
	lrg_voxel_generator_register_factory ("test-flat", flat_factory, &b, probe_destroyed);
	g_assert_cmpuint (a.destroyed, ==, 1);
	{
		g_autoptr(LrgVoxelWorldComponent) comp = load_flat (seeded, &error);

		g_assert_no_error (error);
		g_assert_nonnull (comp);
		g_assert_cmpuint (a.calls, ==, 2);
		g_assert_cmpuint (b.calls, ==, 1);
		g_assert_cmpuint (lrg_voxel_world_get_voxel (lrg_voxel_world_component_get_world (comp), 3, 0, 3), ==,
		                  dirt);
	}

	/* --- a factory returning NULL without an error still fails cleanly --- */
	b.fail_silently = TRUE;
	g_assert_null (load_flat (plain, &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_FAILED);
	g_assert_nonnull (strstr (error->message, "test-flat"));
	g_clear_error (&error);
	b.fail_silently = FALSE;

	/* --- unregistering: the data is freed, the name is unknown again --- */
	g_assert_true (lrg_voxel_generator_unregister_factory ("test-flat"));
	g_assert_cmpuint (b.destroyed, ==, 1);
	g_assert_false (lrg_voxel_generator_unregister_factory ("test-flat"));
	g_assert_null (load_flat (plain, &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED);
	g_clear_error (&error);
	g_assert_cmpuint (a.destroyed, ==, 1);
	g_assert_cmpuint (b.destroyed, ==, 1);

	probe_clear (&a);
	probe_clear (&b);
	g_remove (blocks);
	g_remove (seeded);
	g_remove (plain);
	g_rmdir (dir);
}

static void
test_factory_direct (void)
{
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelGenerator)     gen = NULL;
	g_autoptr(LrgVoxelChunk)         chunk = NULL;
	g_autoptr(GError)                error = NULL;
	FactoryProbe probe = { "stone", 0, 0, 0, NULL, NULL, NULL, FALSE };
	guint16      stone;

	stone = lrg_voxel_block_registry_add (reg, "stone", NULL);

	/* unknown names fail without calling anything */
	g_assert_null (lrg_voxel_generator_new_from_factory ("test-direct", reg, NULL, 1, "/", &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED);
	g_clear_error (&error);

	/* the arguments reach the factory unchanged; the seed is its to apply */
	lrg_voxel_generator_register_factory ("test-direct", flat_factory, &probe, NULL);
	gen = lrg_voxel_generator_new_from_factory ("test-direct", reg, "/r/x.rvgen", 77, "/r", &error);
	g_assert_no_error (error);
	g_assert_true (TEST_IS_FLAT_GENERATOR (gen));
	g_assert_cmpuint (lrg_voxel_generator_get_seed (gen), ==, 77);
	g_assert_cmpstr (probe.recipe, ==, "/r/x.rvgen");
	g_assert_cmpstr (probe.base_dir, ==, "/r");
	g_assert_true (probe.registry == reg);
	chunk = lrg_voxel_generator_generate (gen, 0, 0, 0);
	g_assert_cmpuint (lrg_voxel_chunk_get (chunk, 0, 0, 0), ==, stone);

	/* a NULL destroy notify is allowed */
	g_assert_true (lrg_voxel_generator_unregister_factory ("test-direct"));
	g_assert_cmpuint (probe.destroyed, ==, 0);
	probe_clear (&probe);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/generator/determinism", test_determinism);
	g_test_add_func ("/voxel/generator/threads", test_threads);
	g_test_add_func ("/voxel/generator/golden", test_golden);
	g_test_add_func ("/voxel/generator/heights-and-sea", test_heights_and_sea);
	g_test_add_func ("/voxel/generator/biomes", test_biomes);
	g_test_add_func ("/voxel/generator/caves-and-ores", test_caves_and_ores);
	g_test_add_func ("/voxel/generator/trees-cross-borders", test_trees_cross_borders);
	g_test_add_func ("/voxel/generator/stamps", test_stamps);
	g_test_add_func ("/voxel/generator/smooth-biome", test_smooth_biome);
	g_test_add_func ("/voxel/generator/sky-fast-path", test_sky_fast_path);
	g_test_add_func ("/voxel/generator/recipe-errors", test_recipe_errors);
	g_test_add_func ("/voxel/generator/hash", test_hash);
	g_test_add_func ("/voxel/generator/factory-rvworld", test_factory_rvworld);
	g_test_add_func ("/voxel/generator/factory-direct", test_factory_direct);

	return g_test_run ();
}
