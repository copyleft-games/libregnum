/* lrg-backdrop-scenery.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What stands around the viewer of LrgBackdrop.
 *
 * Trees are heaps of balls (or a ragged cone) on rings around the viewer,
 * shaded as solids and frayed by noise; hills are outlines that wind
 * around a circle, so the panorama has no seam; mountains are a height
 * field and the city a grid of boxes, both traced by rays; the ground is
 * the plane under the eye.  Everything is lit by the sun and the mean
 * light of the sky and fades into the haze with its distance.
 */

#include "config.h"

#include "lrg-backdrop-private.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "../shading/lrg-noise.h"

#define MAX_BALLS  (18)
#define MAX_LAYERS (8)

typedef struct
{
	gfloat x;
	gfloat y;
	gfloat z;   /* towards the viewer */
	gfloat r;
} Ball;

typedef struct
{
	gfloat   s;         /* place on the ring, in cells */
	gfloat   height;
	gfloat   half;      /* half of the greatest width */
	gfloat   depth;     /* the greatest is in front */
	gfloat   trunk;     /* half width */
	gboolean conifer;
	gboolean bush;
	guint32  seed;
	LrgBdVec tint;
	guint    n_balls;
	Ball     balls[MAX_BALLS];
} Tree;

typedef struct
{
	gfloat  distance;
	gfloat  base;       /* height of its ground above the viewer's */
	guint   n;
	Tree   *trees;      /* height 0: a gap */
} TreeLayer;

struct _LrgBdScene
{
	LrgBackdropScenery  kind;
	const LrgBdSky     *sky;
	LrgBdSkyFunc        behind;
	gpointer            user_data;
	gboolean            far_only;
	guint32             seed;
	gfloat              snow;                 /* 0 to 1 */
	guint               n_layers;
	TreeLayer           layers[MAX_LAYERS];   /* near ones first */
};

/* ==========================================================================
 * Light
 * ========================================================================== */

/* a matte surface; @visible is the share of the sun it sees and @open the
 * share of the sky */
static LrgBdVec
shade (const LrgBdSky *sky,
       LrgBdVec        albedo,
       LrgBdVec        normal,
       gfloat          visible,
       gfloat          open)
{
	gfloat sun = MAX (bd_dot (normal, sky->sun), 0.0f) * visible;
	LrgBdVec light = bd_mix (sky->ambient_down, sky->ambient_up, 0.5f + 0.5f * normal.y);

	light = bd_mad (bd_mul (light, open), sky->sun_ground, sun);
	return bd_had (albedo, light);
}

/* the colour distance fades to */
static LrgBdVec
haze_color (const LrgBdSky *sky,
            LrgBdVec        dir)
{
	LrgBdVec flat = bd_normalize (bd_vec (dir.x, 0.035f, dir.z));

	if (sky->overcast)
		return bd_mul (sky->overcast_zenith, 0.38f);
	return _lrg_bd_sky_air (sky, flat);
}

static LrgBdVec
hazed (const LrgBdSky *sky,
       LrgBdVec        color,
       LrgBdVec        dir,
       gfloat          distance)
{
	gfloat k = 2.2e-5f + 5.0e-4f * powf (sky->haze, 2.5f);

	return bd_mix (color, haze_color (sky, dir), 1.0f - expf (-k * distance));
}

/* noise around the horizon without a seam: @frequency cycles per radian */
static gfloat
ring_noise (LrgBdVec dir,
            gfloat   frequency,
            gint     octaves,
            gfloat   pixel,
            guint32  seed)
{
	gfloat flat = sqrtf (dir.x * dir.x + dir.z * dir.z);

	if (flat < 1e-6f)
		return 0.0f;
	return lrg_noise_fbm3 (dir.x / flat * frequency, 3.7f, dir.z / flat * frequency, octaves, 2.0f, 0.5f,
	                       pixel * frequency, seed);
}

/* ==========================================================================
 * Trees
 * ========================================================================== */

static void
grow_tree (Tree     *tree,
           guint32   h,
           gfloat    height,
           gboolean  conifer,
           gboolean  bush)
{
	static const guint32 leaves[5] = { 0x55683a, 0x65743f, 0x4a5f38, 0x727a48, 0x586337 };
	static const guint32 needles[2] = { 0x36502f, 0x2d4730 };
	guint32 state = h;
	gfloat rx;
	gfloat ry;
	gfloat cy;
	guint i;

	memset (tree, 0, sizeof (*tree));
	tree->height = height;
	tree->conifer = conifer;
	tree->bush = bush;
	tree->seed = lrg_hash_next (&state);
	tree->depth = lrg_hash_next_unit (&state);
	tree->tint = conifer ? bd_hex (needles[lrg_hash_next (&state) % 2]) :
	                       bd_hex (leaves[lrg_hash_next (&state) % 5]);
	tree->tint = bd_mul (tree->tint, 0.8f + 0.45f * lrg_hash_next_unit (&state));
	if (conifer)
	{
		tree->half = height * (0.15f + 0.06f * lrg_hash_next_unit (&state));
		tree->trunk = height * 0.012f;
		return;
	}
	rx = height * (bush ? 0.55f + 0.4f * lrg_hash_next_unit (&state) :
	                      0.27f + 0.12f * lrg_hash_next_unit (&state));
	ry = height * (bush ? 0.5f : 0.36f + 0.05f * lrg_hash_next_unit (&state));
	cy = height - ry;
	tree->half = rx * 1.15f;
	tree->trunk = bush ? 0.0f : height * (0.012f + 0.01f * lrg_hash_next_unit (&state));
	tree->n_balls = MAX_BALLS;
	for (i = 0; i < MAX_BALLS; i++)
	{
		Ball *ball = &tree->balls[i];
		/* spread over the shell of the crown */
		gfloat y = 1.0f - 2.0f * (i + 0.5f) / MAX_BALLS;
		gfloat a = i * 2.39996f + 6.28f * lrg_hash_next_unit (&state);
		gfloat flat = sqrtf (1.0f - y * y);
		gfloat r = 0.3f + 0.2f * lrg_hash_next_unit (&state);
		gfloat out = 1.0f - 0.8f * r - 0.2f * lrg_hash_next_unit (&state);

		ball->r = r * rx;
		ball->x = rx * out * flat * cosf (a);
		ball->z = rx * out * flat * sinf (a);
		ball->y = cy + ry * out * y;
	}
}

static void
plant_layer (LrgBdScene *scene,
             gfloat      distance,
             gfloat      base,
             gfloat      spacing,
             gfloat      height,
             gfloat      density,
             gfloat      conifers,
             gboolean    bush)
{
	TreeLayer *layer;
	guint32 seed = lrg_hash_mix (scene->seed ^ (0x7ee5u + scene->n_layers * 977u));
	guint i;

	g_return_if_fail (scene->n_layers < MAX_LAYERS);

	layer = &scene->layers[scene->n_layers++];
	layer->distance = distance;
	layer->base = base;
	layer->n = MAX (8, (guint) (2.0f * LRG_BD_PI * distance / spacing));
	layer->trees = g_new0 (Tree, layer->n);
	for (i = 0; i < layer->n; i++)
	{
		guint32 h = lrg_hash_2d (seed, i, 11);
		gfloat az = (i + 0.5f) / layer->n * 2.0f * LRG_BD_PI;
		LrgBdVec dir = bd_vec (sinf (az), 0.0f, -cosf (az));
		/* trees come in groups of a kind and a size */
		gfloat group = 0.5f + 0.7f * ring_noise (dir, 3.0f, 2, 0.0f, scene->seed ^ 0x67u);
		gfloat sort = 0.5f + 0.9f * ring_noise (dir, 2.0f, 3, 0.0f, scene->seed ^ 0x68u);
		gfloat size = 0.62f + 0.38f * group + 0.32f * (lrg_hash_unit (h) - 0.5f);

		if (lrg_hash_unit (lrg_hash_mix (h ^ 1u)) > density * (0.5f + group))
			continue;
		grow_tree (&layer->trees[i], lrg_hash_mix (h ^ 2u), height * size,
		           sort * 0.7f + 0.3f * lrg_hash_unit (lrg_hash_mix (h ^ 3u)) < conifers, bush);
		layer->trees[i].s = i + 0.5f + 0.7f * (lrg_hash_unit (lrg_hash_mix (h ^ 4u)) - 0.5f);
	}
}

/* How much of the ground snow covers where @noise is about -1 to 1: patches, then all of it */
static gfloat
snow_cover (const LrgBdScene *scene,
            gfloat            noise)
{
	return bd_smooth (1.0f - 1.3f * scene->snow, 1.3f - 1.3f * scene->snow, 0.5f + 0.45f * bd_clamp (noise, -1.0f, 1.0f)) *
	       bd_clamp (4.0f * scene->snow, 0.0f, 1.0f);
}

static LrgBdVec
snow_color (void)
{
	return bd_vec (0.80f, 0.83f, 0.88f);
}

/* a leafy surface: half of the light goes round or through the leaves */
static LrgBdVec
foliage (const LrgBdSky *sky,
         LrgBdVec        tint,
         LrgBdVec        normal,
         gfloat          open,
         gfloat          sunlit)
{
	gfloat ndl = bd_dot (normal, sky->sun);
	gfloat front = bd_clamp (0.25f + 0.75f * ndl, 0.0f, 1.0f);
	gfloat back = bd_clamp (-ndl, 0.0f, 1.0f);
	const LrgBdVec through = { 1.45f, 1.4f, 0.6f };
	LrgBdVec light = bd_mix (sky->ambient_down, sky->ambient_up, 0.5f + 0.5f * normal.y);
	LrgBdVec c;

	light = bd_mad (bd_mul (light, open), sky->sun_ground, front * sunlit);
	c = bd_had (tint, light);
	return bd_add (c, bd_mul (bd_had (bd_had (tint, through), sky->sun_ground), 0.35f * back * sunlit));
}

/* @x and @y are metres from the foot of the tree in the plane that faces
 * the viewer */
static LrgBdLayer
sample_tree (const LrgBdScene *scene,
             const Tree       *tree,
             gfloat            x,
             gfloat            y,
             LrgBdVec          flat,
             LrgBdVec          right,
             gfloat            footprint)
{
	LrgBdLayer out = { { 0.0f, 0.0f, 0.0f }, 0.0f };
	gfloat scale = tree->bush ? 3.2f : tree->conifer ? 1.4f : 1.15f;
	gfloat seed_x = (tree->seed & 1023u) * 1.7f;
	gfloat leaf;
	gfloat coarse;
	gfloat best = -1e9f;
	gfloat cover = 0.0f;
	LrgBdVec n = { 0.0f, 0.0f, 1.0f };
	LrgBdVec world;
	LrgBdVec c;
	gfloat open;
	guint i;

	if (y < -0.5f || y > tree->height * 1.08f || fabsf (x) > tree->half * 1.3f)
		return out;
	leaf = lrg_noise_fbm2 (x * scale + seed_x, y * scale, 5, 2.1f, 0.68f, footprint * scale, tree->seed);

	if (tree->conifer)
	{
		gfloat up = y / tree->height;
		/* tiers of branches that hang at their ends */
		gfloat tiers = 9.0f + (tree->seed >> 10) % 6;
		gfloat tier = up * tiers + 0.35f * fabsf (x) / tree->half + 0.8f * leaf;
		gfloat f = tier - floorf (tier);
		gfloat w = tree->half * powf (MAX (1.0f - up, 0.0f), 0.85f) * (1.08f - 0.42f * f) *
		           (1.0f + 0.55f * leaf);
		gfloat soft = 0.05f * tree->half + footprint;

		if (up > 0.05f)
			cover = bd_smooth (soft, -soft, fabsf (x) - w) * MIN (1.0f, w / soft);
		if (cover > 0.0f)
		{
			gfloat q = bd_clamp (x / MAX (w, 1e-3f), -1.0f, 1.0f);

			n = bd_normalize (bd_vec (q * 0.9f, 0.45f - 0.5f * f, sqrtf (MAX (0.0f, 1.0f - q * q)) + 0.2f));
			open = (0.35f + 0.65f * (1.0f - f)) * (0.55f + 0.45f * up);
			world = bd_add (bd_add (bd_mul (right, n.x), bd_vec (0.0f, n.y, 0.0f)), bd_mul (flat, -n.z));
			c = foliage (scene->sky, bd_mul (tree->tint, 0.85f + 0.9f * leaf), world, open, open);
			out.color = bd_mul (c, cover);
			out.alpha = cover;
		}
	}
	else
	{
		coarse = lrg_noise_simplex2 (x * scale * 0.55f + seed_x, y * scale * 0.55f + 9.0f, tree->seed ^ 5u);
		for (i = 0; i < tree->n_balls; i++)
		{
			const Ball *ball = &tree->balls[i];
			gfloat dx = x - ball->x;
			gfloat dy = y - ball->y;
			gfloat r = ball->r * (1.0f + 0.75f * leaf + 0.18f * coarse);
			gfloat d2 = dx * dx + dy * dy;
			gfloat z;
			gfloat soft;

			if (r <= 0.0f || d2 > (r + footprint) * (r + footprint))
				continue;
			soft = MAX (footprint, 0.03f * ball->r);
			cover = MAX (cover, bd_smooth (r + soft, r - soft, sqrtf (d2)));
			z = ball->z + sqrtf (MAX (0.0f, ball->r * ball->r - d2)) + 0.5f * leaf * ball->r;
			if (z > best)
			{
				best = z;
				n = bd_normalize (bd_vec (dx / ball->r, dy / ball->r + 0.15f,
				                          sqrtf (MAX (0.0f, 1.0f - d2 / (ball->r * ball->r)))));
				/* and of the crown as a whole */
				n = bd_normalize (bd_vec (n.x + 0.7f * x / tree->half,
				                          n.y + 0.9f * (y / tree->height - 0.55f), n.z));
			}
		}
		if (cover > 0.0f)
		{
			gfloat up = bd_clamp (y / tree->height, 0.0f, 1.0f);

			/* gaps between leaves are dark, and so is the inside */
			open = bd_clamp ((0.3f + 0.7f * bd_smooth (0.1f, 0.85f, up)) *
			                 (0.62f + 1.1f * leaf + 0.3f * best / MAX (tree->half, 1e-3f)), 0.08f, 1.15f);
			world = bd_add (bd_add (bd_mul (right, n.x), bd_vec (0.0f, n.y, 0.0f)), bd_mul (flat, -n.z));
			c = bd_mul (tree->tint, 0.9f + 0.7f * leaf + 0.15f * coarse);
			/* it lies on what looks up, not under it */
			if (scene->snow > 0.0f)
				c = bd_mix (c, snow_color (), 0.85f * scene->snow * bd_smooth (-0.25f, 0.55f, world.y + 0.8f * leaf));
			c = foliage (scene->sky, c, world, open,
			             bd_clamp (0.25f + 1.0f * open, 0.0f, 1.0f));
			out.color = bd_mul (c, cover);
			out.alpha = cover;
		}
	}
	if (out.alpha < 1.0f && tree->trunk > 0.0f && y < tree->height * 0.62f)
	{
		gfloat w = tree->trunk * (1.25f - 0.8f * y / tree->height) + 0.3f * tree->trunk * expf (-3.0f * y);
		/* narrower than a pixel: thinner, not wider */
		gfloat edge = bd_clamp ((w - fabsf (x - 0.25f * tree->trunk * leaf)) / footprint + 0.5f, 0.0f,
		                        MIN (1.0f, 2.0f * w / footprint));
		gfloat q = bd_clamp (x / w, -1.0f, 1.0f);

		if (edge > 0.0f)
		{
			const LrgBdVec bark = { 0.12f, 0.095f, 0.072f };

			world = bd_add (bd_mul (right, q), bd_mul (flat, -sqrtf (1.0f - q * q)));
			c = shade (scene->sky, bd_mul (bark, 0.9f + 0.8f * leaf), world, 0.45f, 0.5f);
			out.color = bd_mad (out.color, c, (1.0f - out.alpha) * edge);
			out.alpha += (1.0f - out.alpha) * edge;
		}
	}
	return out;
}

static LrgBdLayer
sample_trees (const LrgBdScene *scene,
              const TreeLayer  *layer,
              LrgBdVec          dir,
              gfloat            pixel)
{
	LrgBdLayer out = { { 0.0f, 0.0f, 0.0f }, 0.0f };
	gfloat len = sqrtf (dir.x * dir.x + dir.z * dir.z);
	LrgBdVec flat;
	LrgBdVec right;
	const Tree *found[7];
	gfloat at[7];
	guint n = 0;
	gfloat y;
	gfloat s;
	gfloat cell = 2.0f * LRG_BD_PI * layer->distance / layer->n;
	gint c;
	guint i;
	guint k;

	if (len < 0.3f)
		return out;
	flat = bd_vec (dir.x / len, 0.0f, dir.z / len);
	right = bd_vec (-flat.z, 0.0f, flat.x);
	y = dir.y / len * layer->distance + LRG_BD_EYE - layer->base;
	if (y < -0.5f || y > 40.0f)
		return out;
	s = (atan2f (dir.x, -dir.z) / (2.0f * LRG_BD_PI)) * layer->n;
	s = s < 0.0f ? s + layer->n : s;
	for (c = -3; c <= 3; c++)
	{
		gint index = (gint) floorf (s) + c;
		const Tree *tree = &layer->trees[(index + (gint) layer->n) % (gint) layer->n];
		gfloat x;

		if (tree->height <= 0.0f)
			continue;
		/* the place of the neighbour across the seam */
		x = (s - (tree->s + (gfloat) (index < 0 ? -(gint) layer->n : index >= (gint) layer->n ? (gint) layer->n : 0))) *
		    cell;
		if (fabsf (x) > tree->half * 1.3f)
			continue;
		/* sorted from the front */
		for (i = 0; i < n && found[i]->depth > tree->depth; i++)
			;
		for (k = n; k > i; k--)
		{
			found[k] = found[k - 1];
			at[k] = at[k - 1];
		}
		found[i] = tree;
		at[i] = x;
		n++;
	}
	for (i = 0; i < n && out.alpha < 0.995f; i++)
	{
		LrgBdLayer one = sample_tree (scene, found[i], at[i], y, flat, right, layer->distance * pixel);

		out.color = bd_mad (out.color, one.color, 1.0f - out.alpha);
		out.alpha += (1.0f - out.alpha) * one.alpha;
	}
	if (out.alpha > 0.0f)
		out.color = bd_mix (out.color, bd_mul (haze_color (scene->sky, dir), out.alpha),
		                    1.0f - expf (-(2.2e-5f + 5.0e-4f * powf (scene->sky->haze, 2.5f)) * layer->distance));
	return out;
}

/* puts @behind under @front */
static void
under (LrgBdLayer *front,
       LrgBdLayer  behind)
{
	front->color = bd_mad (front->color, behind.color, 1.0f - front->alpha);
	front->alpha += (1.0f - front->alpha) * behind.alpha;
}

static LrgBdLayer
solid (LrgBdVec color)
{
	LrgBdLayer out;

	out.color = color;
	out.alpha = 1.0f;
	return out;
}

/* ==========================================================================
 * Ground
 * ========================================================================== */

/* blades as streaks up the image; each doubling of the distance has its
 * own set, so they stay as wide as grass */
static gfloat
blades (LrgBdVec dir,
        gfloat   distance,
        gfloat   pixel,
        guint32  seed)
{
	gfloat level = log2f (MAX (distance, 0.5f));
	gfloat base = floorf (level);
	gfloat f = level - base;
	gfloat sum = 0.0f;
	gint i;

	f = f * f * (3.0f - 2.0f * f);
	for (i = 0; i < 2; i++)
	{
		gfloat l = base + i;
		gfloat across = 32.0f * exp2f (l);
		gfloat flat = sqrtf (dir.x * dir.x + dir.z * dir.z);
		gfloat n = lrg_noise_fbm3 (dir.x / flat * across, level * 7.0f, dir.z / flat * across, 2, 2.0f, 0.6f,
		                           pixel * across, seed + (guint32) (gint32) l * 31u);

		sum += (i == 0 ? 1.0f - f : f) * n;
	}
	return sum;
}

static LrgBdVec
grass (const LrgBdScene *scene,
       LrgBdVec          dir,
       gfloat            distance,
       gfloat            pixel,
       gboolean          flowers)
{
	static const guint32 petals[4] = { 0xf4f1e8, 0xf2cf3a, 0xc85a86, 0x7c6bc4 };
	gfloat x = dir.x * distance;
	gfloat z = dir.z * distance;
	/* the pixel is long in depth and narrow across; the mean of the two
	 * keeps some grain without shimmer */
	gfloat f = distance * pixel / sqrtf (MAX (-dir.y, 0.002f));
	gfloat big = lrg_noise_fbm2 (x * 0.045f, z * 0.045f, 4, 2.0f, 0.5f, f * 0.045f, scene->seed ^ 0x9a1u);
	gfloat small = lrg_noise_fbm2 (x * 0.9f, z * 0.9f, 5, 2.0f, 0.6f, f * 0.9f, scene->seed ^ 0x9a2u);
	gfloat blade = blades (dir, distance, pixel, scene->seed ^ 0x9a3u);
	LrgBdVec c = bd_mix (bd_hex (0x56693a), bd_hex (0x80834f), bd_clamp (0.45f + 0.9f * big + 0.5f * small, 0.0f, 1.0f));
	LrgBdVec n = bd_normalize (bd_vec (0.35f * small, 1.0f, 0.35f * blade));
	gfloat open = bd_clamp (0.8f + 0.55f * small + 0.75f * blade, 0.15f, 1.35f);

	c = bd_mix (c, bd_hex (0xa79a5a), bd_smooth (0.25f, 0.7f, blade + 0.4f * big));
	if (flowers && distance < 45.0f)
	{
		const gfloat cell = 0.34f;
		gint64 cx = (gint64) floorf (x / cell);
		gint64 cz = (gint64) floorf (z / cell);
		gint i;
		gint k;

		for (k = -1; k <= 1; k++)
			for (i = -1; i <= 1; i++)
			{
				guint32 h = lrg_hash_2d (scene->seed ^ 0xf10u, cx + i, cz + k);
				gfloat fx = (cx + i + lrg_hash_unit (h)) * cell;
				gfloat fz = (cz + k + lrg_hash_unit (lrg_hash_mix (h ^ 1u))) * cell;
				gfloat many = 0.5f + 0.9f * lrg_noise_simplex2 (fx * 0.12f, fz * 0.12f, scene->seed ^ 0xf11u);
				gfloat r = 0.016f + 0.016f * lrg_hash_unit (lrg_hash_mix (h ^ 2u));
				gfloat flat = sqrtf (dir.x * dir.x + dir.z * dir.z);
				gfloat across;
				gfloat along;
				gfloat d;
				gfloat soft = 0.5f * distance * pixel;

				if (lrg_hash_unit (lrg_hash_mix (h ^ 3u)) > 0.55f * many)
					continue;
				/* a flower stands up: its circle faces the eye */
				across = ((x - fx) * -dir.z + (z - fz) * dir.x) / flat;
				along = ((x - fx) * dir.x + (z - fz) * dir.z) / flat * MAX (-dir.y, 0.02f);
				d = sqrtf (across * across + along * along);
				d = bd_clamp ((r - d) / (2.0f * soft) + 0.5f, 0.0f, 1.0f) *
				    MIN (1.0f, r * r / (soft * soft));
				if (d > 0.0f)
				{
					LrgBdVec p = bd_hex (petals[lrg_hash_mix (h ^ 4u) % 4]);

					c = bd_mix (c, p, d);
					open = open + (1.1f - open) * d;
				}
			}
	}
	if (scene->snow > 0.0f)
	{
		const gfloat cover = snow_cover (scene, big + 0.5f * small);

		if (cover > 0.0f)
		{
			/* blades that stand out of it, near by */
			const gfloat out = bd_smooth (0.35f, 0.7f, blade) * (1.0f - 0.6f * scene->snow) * bd_smooth (60.0f, 15.0f, distance);
			LrgBdVec     lies = shade (scene->sky, snow_color (), bd_normalize (bd_vec (0.10f * small, 1.0f, 0.10f * big)), 1.0f, 1.0f);

			return bd_mix (shade (scene->sky, c, n, MIN (open, 1.0f), open), lies, cover * (1.0f - out));
		}
	}
	/* blades stand up and catch a low sun that only grazes the ground */
	return bd_add (shade (scene->sky, c, n, MIN (open, 1.0f), open),
	               bd_mul (bd_had (c, scene->sky->sun_ground),
	                       0.3f * bd_clamp (1.0f - 1.6f * scene->sky->sun.y, 0.0f, 1.0f) * open));
}

/* an outline of hills; @height and @rough in metres */
static LrgBdLayer
hills (const LrgBdScene *scene,
       LrgBdVec          dir,
       gfloat            pixel,
       gfloat            distance,
       gfloat            height,
       gfloat            wooded,
       guint32           seed)
{
	LrgBdLayer out = { { 0.0f, 0.0f, 0.0f }, 0.0f };
	gfloat flat = sqrtf (dir.x * dir.x + dir.z * dir.z);
	gfloat y;
	gfloat top;
	gfloat trees;
	gfloat f = distance * pixel;
	gfloat below;
	gfloat slope;
	gfloat field;
	gfloat dark;
	LrgBdVec c;
	LrgBdVec right;
	LrgBdVec n;

	if (flat < 0.3f)
		return out;
	y = dir.y / flat * distance;
	if (y > height * 1.6f)
		return out;
	top = height * (0.55f + 0.75f * ring_noise (dir, 2.2f, 5, pixel, seed));
	/* the outline of a wood along the ridge */
	trees = wooded * bd_smooth (0.0f, 0.25f, ring_noise (dir, 7.0f, 3, pixel, seed ^ 1u) + 0.1f);
	top += trees * 9.0f * (1.0f + 0.8f * ring_noise (dir, 0.12f * distance, 3, pixel, seed ^ 2u));
	below = top - y;
	out.alpha = bd_clamp (below / f + 0.5f, 0.0f, 1.0f);
	if (out.alpha <= 0.0f)
		return out;
	/* fields and woods lie on the slope: shorter upwards than across */
	field = lrg_noise_fbm3 (dir.x / flat * 8.0f, 2.2f * below / height, dir.z / flat * 8.0f, 4, 2.0f, 0.5f,
	                        pixel * 8.0f, seed ^ 3u);
	dark = lrg_noise_fbm3 (dir.x / flat * 13.0f, 4.0f * below / height, dir.z / flat * 13.0f, 5, 2.0f, 0.55f,
	                       pixel * 13.0f, seed ^ 4u);
	c = bd_mix (bd_hex (0x5f7a30), bd_hex (0x9a9450), bd_smooth (-0.2f, 0.35f, field));
	/* woods and hedges in dark patches */
	c = bd_mix (c, bd_hex (0x33491f), MAX (bd_smooth (0.02f, 0.2f, dark) * 0.85f,
	                                       trees * bd_smooth (13.0f, 7.0f, below)));
	if (scene->snow > 0.0f)
	{
		/* fields are white, woods only dusted */
		const gfloat wood = MAX (bd_smooth (0.02f, 0.2f, dark) * 0.85f, trees * bd_smooth (13.0f, 7.0f, below));

		c = bd_mix (c, snow_color (), snow_cover (scene, field + 0.5f * dark) * (1.0f - 0.72f * wood));
	}
	right = bd_vec (-dir.z / flat, 0.0f, dir.x / flat);
	slope = 6.0f * (ring_noise (bd_add (dir, bd_mul (right, 0.02f)), 2.2f, 3, pixel, seed) -
	                ring_noise (dir, 2.2f, 3, pixel, seed));
	n = bd_normalize (bd_add (bd_vec (-0.45f * dir.x / flat, 1.0f, -0.45f * dir.z / flat), bd_mul (right, -slope)));
	c = hazed (scene->sky, shade (scene->sky, c, n, 1.0f, 1.0f), dir, distance);
	out.color = bd_mul (c, out.alpha);
	return out;
}

/* ==========================================================================
 * Mountains
 * ========================================================================== */

static inline gfloat
sq (gfloat x)
{
	return x * x;
}

static gfloat
mountain_height (const LrgBdScene *scene,
                 gfloat            x,
                 gfloat            z,
                 gint              octaves,
                 gfloat            footprint)
{
	gfloat rise = bd_smooth (2000.0f, 9000.0f, sqrtf (x * x + z * z));
	gfloat freq = 1.0f / 4200.0f;
	gfloat amp = 1.0f;
	gfloat sum = 0.0f;
	gfloat massif;
	gfloat bx;
	gfloat bz;
	gint i;

	if (rise <= 0.0f)
		return 0.0f;
	/* massifs with passes between them, bent so that ridges wind */
	massif = 0.5f + 0.62f * lrg_noise_fbm2 (x / 8500.0f, z / 8500.0f, 2, 2.0f, 0.5f, 0.0f, scene->seed ^ 0x30fu);
	massif = bd_clamp (massif, 0.12f, 1.1f);
	bx = 420.0f * lrg_noise_simplex2 (x / 2600.0f, z / 2600.0f, scene->seed ^ 0x301u);
	bz = 420.0f * lrg_noise_simplex2 (x / 2600.0f, z / 2600.0f, scene->seed ^ 0x300u);
	x += bx;
	z += bz;
	for (i = 0; i < octaves; i++)
	{
		gfloat w = 1.0f - bd_smooth (0.25f, 0.5f, freq * footprint);
		gfloat n;

		if (w <= 0.0f)
			break;
		/* ridges; the coarse ones are blunt, or they would be needles.
		 * Turned by 37 degrees each time to hide the lattice */
		n = 1.0f - sqrtf (sq (lrg_noise_simplex2 (x * freq, z * freq, scene->seed + 0x302u + i)) +
		                  (i == 0 ? 0.03f : 0.004f));
		/* valleys are filled with rubble: detail grows with the height */
		sum += amp * (n - 0.6f) * w * (i == 0 ? 1.0f : bd_clamp (0.35f + 0.9f * (sum + 0.3f), 0.1f, 1.2f));
		n = x * 0.8f - z * 0.6f;
		z = x * 0.6f + z * 0.8f;
		x = n;
		freq *= 2.03f;
		amp *= 0.4f;
	}
	return MAX (0.0f, rise * massif * (2350.0f + 2700.0f * sum));
}

static LrgBdLayer
mountains (const LrgBdScene *scene,
           LrgBdVec          dir,
           gfloat            pixel)
{
	LrgBdLayer out = { { 0.0f, 0.0f, 0.0f }, 0.0f };
	gfloat t = 2200.0f;
	gfloat last = t;
	gfloat h = 0.0f;
	gfloat y = 0.0f;
	gfloat f;
	gfloat e;
	gfloat visible = 1.0f;
	gfloat rock;
	gfloat snow;
	gfloat wood;
	LrgBdVec p;
	LrgBdVec n;
	LrgBdVec c;
	guint i;

	if (dir.y > 0.6f || dir.y < -0.02f)
		return out;
	for (i = 0; i < 260 && t < 42000.0f; i++)
	{
		y = dir.y * t;
		h = mountain_height (scene, dir.x * t, dir.z * t, y > 6500.0f ? 0 : 7, t * pixel);
		if (y > 6500.0f)
			return out;
		if (h > y)
			break;
		last = t;
		t += MAX (0.32f * (y - h), 0.004f * t);
	}
	if (h <= y || t >= 42000.0f)
		return out;
	for (i = 0; i < 6; i++)
	{
		gfloat mid = 0.5f * (last + t);

		if (mountain_height (scene, dir.x * mid, dir.z * mid, 7, mid * pixel) > dir.y * mid)
			t = mid;
		else
			last = mid;
	}
	p = bd_mul (dir, t);
	f = MAX (t * pixel, 4.0f);
	e = f;
	h = mountain_height (scene, p.x, p.z, 9, f);
	n = bd_normalize (bd_vec (h - mountain_height (scene, p.x + e, p.z, 9, f), e,
	                          h - mountain_height (scene, p.x, p.z + e, 9, f)));
	/* its own shadow */
	if (scene->sky->sun.y > 0.0f && bd_max3 (scene->sky->sun_ground) > 0.0f)
	{
		gfloat s = 120.0f;

		for (i = 0; i < 18 && visible > 0.0f; i++)
		{
			LrgBdVec q = bd_mad (p, scene->sky->sun, s);
			gfloat over = q.y - mountain_height (scene, q.x, q.z, 5, 60.0f);

			visible = MIN (visible, bd_clamp (over / (0.05f * s) + 1.0f, 0.0f, 1.0f));
			s *= 1.35f;
		}
	}
	rock = lrg_noise_fbm3 (p.x * 0.004f, p.y * 0.012f, p.z * 0.004f, 6, 2.0f, 0.6f, f * 0.008f, scene->seed ^ 0x310u);
	c = bd_mix (bd_hex (0x5d5650), bd_hex (0x8d857a), bd_clamp (0.5f + rock, 0.0f, 1.0f));
	/* woods and pastures on the lower slopes, snow above on what is not
	 * too steep to hold it */
	wood = bd_smooth (0.35f, 0.62f, n.y + 0.25f * rock) * bd_smooth (1350.0f, 850.0f, p.y + 350.0f * rock);
	c = bd_mix (c, bd_mix (bd_hex (0x2f4423), bd_hex (0x6f7d3c), bd_smooth (0.05f, 0.4f, rock + 0.2f)), wood);
	if (scene->snow > 0.0f)
	{
		/* it comes down the slopes, and what stands there is dusted */
		const gfloat line = 1900.0f * scene->snow;

		c = bd_mix (c, snow_color (), 0.45f * scene->snow * wood);
		snow = bd_smooth (1150.0f - line, 1750.0f - line, p.y + 600.0f * rock) * (1.0f - 0.55f * wood) *
		       bd_smooth (0.3f, 0.5f, n.y + 0.25f * rock);
	}
	else
		snow = bd_smooth (1150.0f, 1750.0f, p.y + 600.0f * rock) * bd_smooth (0.3f, 0.5f, n.y + 0.25f * rock);
	c = bd_mix (c, bd_vec (0.86f, 0.89f, 0.94f), snow);
	c = shade (scene->sky, c, n, visible, 0.9f);
	return solid (hazed (scene->sky, c, dir, t));
}

/* ==========================================================================
 * City
 * ========================================================================== */

#define BLOCK (38.0f)

typedef struct
{
	gfloat   x0, x1, z0, z1;
	gfloat   top;
	/* the upper part, narrower; none when top2 is not above top */
	gfloat   inset;
	gfloat   top2;
	guint32  seed;
} Building;

/* the building on a block of the grid, FALSE for an open one */
static gboolean
get_building (const LrgBdScene *scene,
              gint              cx,
              gint              cz,
              Building         *out)
{
	gfloat x = (cx + 0.5f) * BLOCK;
	gfloat z = (cz + 0.5f) * BLOCK;
	guint32 h = lrg_hash_2d (scene->seed ^ 0xc17u, cx, cz);
	gfloat centre;
	gfloat u;
	gfloat gap;

	if (x * x + z * z < 62.0f * 62.0f || lrg_hash_unit (h) < 0.1f)
		return FALSE;
	/* towers stand together */
	centre = bd_smooth (-0.05f, 0.55f, lrg_noise_simplex2 (x / 620.0f + 0.4f, z / 620.0f, scene->seed ^ 0xc18u));
	u = lrg_hash_unit (lrg_hash_mix (h ^ 1u));
	gap = 4.5f + 4.0f * lrg_hash_unit (lrg_hash_mix (h ^ 2u));
	out->x0 = cx * BLOCK + gap;
	out->x1 = (cx + 1) * BLOCK - gap;
	out->z0 = cz * BLOCK + gap;
	out->z1 = (cz + 1) * BLOCK - gap;
	out->top = 13.0f + 20.0f * u + 150.0f * centre * u * u;
	out->inset = 3.0f + 4.0f * lrg_hash_unit (lrg_hash_mix (h ^ 3u));
	out->top2 = out->top > 45.0f && (h & 256u) ? out->top * (1.2f + 0.4f * u) : 0.0f;
	out->seed = lrg_hash_mix (h ^ 4u);
	return TRUE;
}

/* the nearest crossing with a box that stands on the ground */
static gboolean
hit_box (LrgBdVec  o,
         LrgBdVec  d,
         gfloat    x0,
         gfloat    x1,
         gfloat    z0,
         gfloat    z1,
         gfloat    top,
         gfloat   *out_t,
         LrgBdVec *out_n)
{
	gfloat lo[3];
	gfloat hi[3];
	const gfloat *op = &o.x;
	const gfloat *dp = &d.x;
	gfloat enter = 1e-3f;
	gfloat leave = 1e9f;
	gint axis = -1;
	gint i;

	lo[0] = x0;
	hi[0] = x1;
	lo[1] = -LRG_BD_EYE - 1.0f;
	hi[1] = top - LRG_BD_EYE;
	lo[2] = z0;
	hi[2] = z1;
	for (i = 0; i < 3; i++)
	{
		gfloat a;
		gfloat b;

		if (fabsf (dp[i]) < 1e-9f)
		{
			if (op[i] < lo[i] || op[i] > hi[i])
				return FALSE;
			continue;
		}
		a = (lo[i] - op[i]) / dp[i];
		b = (hi[i] - op[i]) / dp[i];
		if (MIN (a, b) > enter)
		{
			enter = MIN (a, b);
			axis = i;
		}
		leave = MIN (leave, MAX (a, b));
	}
	if (axis < 0 || enter >= leave)
		return FALSE;
	*out_t = enter;
	*out_n = bd_vec (axis == 0 ? (d.x > 0.0f ? -1.0f : 1.0f) : 0.0f, axis == 1 ? (d.y > 0.0f ? -1.0f : 1.0f) : 0.0f,
	                 axis == 2 ? (d.z > 0.0f ? -1.0f : 1.0f) : 0.0f);
	return TRUE;
}

/* walks the grid of blocks */
static gboolean
hit_city (const LrgBdScene *scene,
          LrgBdVec          o,
          LrgBdVec          d,
          guint             max_blocks,
          gfloat           *out_t,
          LrgBdVec         *out_n,
          Building         *out_building)
{
	gint cx = (gint) floorf (o.x / BLOCK);
	gint cz = (gint) floorf (o.z / BLOCK);
	gint step_x = d.x > 0.0f ? 1 : -1;
	gint step_z = d.z > 0.0f ? 1 : -1;
	gfloat dtx = fabsf (d.x) > 1e-9f ? BLOCK / fabsf (d.x) : 1e9f;
	gfloat dtz = fabsf (d.z) > 1e-9f ? BLOCK / fabsf (d.z) : 1e9f;
	gfloat tx = fabsf (d.x) > 1e-9f ? ((cx + (step_x > 0)) * BLOCK - o.x) / d.x : 1e9f;
	gfloat tz = fabsf (d.z) > 1e-9f ? ((cz + (step_z > 0)) * BLOCK - o.z) / d.z : 1e9f;
	gfloat t = 0.0f;
	guint i;

	for (i = 0; i < max_blocks; i++)
	{
		Building b;
		gfloat best = 1e9f;
		gfloat hit;
		LrgBdVec n;

		/* above every roof, or under the street */
		if (o.y + d.y * t > 300.0f || (d.y < 0.0f && o.y + d.y * t < -LRG_BD_EYE))
			return FALSE;
		if (get_building (scene, cx, cz, &b))
		{
			if (hit_box (o, d, b.x0, b.x1, b.z0, b.z1, b.top, &hit, &n) && hit < best)
			{
				best = hit;
				*out_n = n;
			}
			if (b.top2 > b.top && hit_box (o, d, b.x0 + b.inset, b.x1 - b.inset, b.z0 + b.inset, b.z1 - b.inset,
			                               b.top2, &hit, &n) && hit < best)
			{
				best = hit;
				*out_n = n;
			}
			if (best < 1e9f)
			{
				*out_t = best;
				*out_building = b;
				return TRUE;
			}
		}
		if (tx < tz)
		{
			t = tx;
			tx += dtx;
			cx += step_x;
		}
		else
		{
			t = tz;
			tz += dtz;
			cz += step_z;
		}
	}
	return FALSE;
}

/* 1 on [a, 1 - a] of each unit, averaged over a pixel */
static gfloat
panes (gfloat x,
       gfloat a,
       gfloat footprint)
{
	gfloat w = 1.0f - 2.0f * a;
	gfloat x0 = x - 0.5f * footprint;
	gfloat x1 = x + 0.5f * footprint;

	if (footprint < 1e-5f)
		return x - floorf (x) > a && x - floorf (x) < 1.0f - a ? 1.0f : 0.0f;
	x0 = floorf (x0) * w + bd_clamp (x0 - floorf (x0) - a, 0.0f, w);
	x1 = floorf (x1) * w + bd_clamp (x1 - floorf (x1) - a, 0.0f, w);
	return bd_clamp ((x1 - x0) / footprint, 0.0f, 1.0f);
}

static LrgBdVec
facade (const LrgBdScene *scene,
        const Building   *b,
        LrgBdVec          p,
        LrgBdVec          n,
        LrgBdVec          dir,
        gfloat            t,
        gfloat            pixel,
        gfloat            visible)
{
	static const guint32 walls[6] = { 0xb5a58c, 0x9c6f56, 0xc9c2b4, 0x8a8d90, 0xa89a86, 0x74695f };
	const gfloat floor_height = 3.4f;
	gfloat height = p.y + LRG_BD_EYE;
	gboolean glass = b->top > 50.0f && (b->seed & 3u) != 0;
	gfloat wide = glass ? 1.7f : 2.6f + 1.2f * lrg_hash_unit (b->seed);
	gfloat along = fabsf (n.x) > 0.5f ? p.z - b->z0 : p.x - b->x0;
	gfloat facing = MAX (fabsf (bd_dot (n, dir)), 0.05f);
	gfloat f = t * pixel;
	gfloat u = along / wide;
	gfloat v = height / floor_height;
	gfloat pane;
	gfloat fade;
	gfloat dirt = lrg_noise_fbm3 (p.x * 0.12f, p.y * 0.05f, p.z * 0.12f, 4, 2.0f, 0.5f, f * 0.12f, b->seed);
	LrgBdVec wall = bd_mul (bd_hex (glass ? 0x6f7880 : walls[b->seed % 6]), 1.0f + 0.4f * dirt);
	LrgBdVec mirror;
	LrgBdVec r;
	LrgBdVec c;
	gfloat fresnel;
	gfloat lamp;
	guint32 room;

	c = shade (scene->sky, wall, n, visible, 0.45f + 0.35f * bd_clamp (height / 30.0f, 0.0f, 1.0f));
	if (n.y > 0.5f)
		return c;
	pane = panes (u, glass ? 0.05f : 0.25f, f / facing / wide) * panes (v, glass ? 0.12f : 0.24f, f / floor_height);
	/* shops on the ground floor */
	if (!glass && height < floor_height)
		pane = panes (u * 0.5f, 0.08f, 0.5f * f / facing / wide) * panes (v, 0.12f, f / floor_height);
	if (pane <= 0.0f)
		return c;
	/* the glass mirrors the sky and is dark behind */
	r = bd_mad (dir, n, -2.0f * bd_dot (dir, n));
	/* each pane sits a little askew */
	room = lrg_hash_2d (b->seed ^ (n.x > 0.5f ? 1u : n.x < -0.5f ? 2u : n.z > 0.5f ? 3u : 4u),
	                    (gint64) floorf (u), (gint64) floorf (v));
	fade = 1.0f - bd_smooth (0.3f, 0.8f, f / wide);
	r.x += fade * 0.05f * (lrg_hash_unit (lrg_hash_mix (room ^ 1u)) - 0.5f);
	r.y += fade * 0.05f * (lrg_hash_unit (lrg_hash_mix (room ^ 2u)) - 0.5f);
	r.y = MAX (r.y, 0.03f);
	mirror = scene->behind (bd_normalize (r), scene->user_data);
	fresnel = (glass ? 0.22f : 0.08f) + 0.7f * powf (1.0f - facing, 5.0f);
	mirror = bd_mul (mirror, fresnel);
	mirror = bd_mad (mirror, bd_vec (0.02f, 0.025f, 0.03f), bd_luminance (scene->sky->ambient_up));
	/* someone is home; the glow is far weaker than daylight */
	lamp = lrg_hash_unit (lrg_hash_mix (room ^ 3u));
	lamp = fade * (lamp < 0.24f ? 0.3f + 2.5f * lamp : 0.0f) + (1.0f - fade) * 0.14f;
	mirror = bd_mad (mirror, bd_mix (bd_vec (1.0f, 0.62f, 0.28f), bd_vec (0.9f, 0.85f, 0.72f),
	                                 lrg_hash_unit (lrg_hash_mix (room ^ 4u))),
	                 0.01f * lamp);
	return bd_mix (c, mirror, pane);
}

static LrgBdLayer
city (const LrgBdScene *scene,
      LrgBdVec          dir,
      gfloat            pixel)
{
	LrgBdLayer out = { { 0.0f, 0.0f, 0.0f }, 0.0f };
	LrgBdVec eye = { 0.0f, 0.0f, 0.0f };
	LrgBdVec p;
	LrgBdVec n;
	LrgBdVec c;
	Building b;
	Building ignored_building;
	LrgBdVec ignored_n;
	gfloat ignored_t;
	gfloat ground = dir.y < -1e-4f ? -LRG_BD_EYE / dir.y : 1e9f;
	gfloat t = 1e9f;
	gfloat visible = 1.0f;
	gboolean sun = bd_max3 (scene->sky->sun_ground) > 0.0f && scene->sky->sun.y > 0.01f;
	gboolean hit = dir.y < 0.97f && hit_city (scene, eye, dir, 90, &t, &n, &b);

	if (!hit && ground > 6000.0f)
		return out;
	if (hit && t < ground)
	{
		p = bd_mul (dir, t);
		if (sun && bd_dot (n, scene->sky->sun) > 0.0f &&
		    hit_city (scene, bd_mad (p, n, 0.02f), scene->sky->sun, 14, &ignored_t, &ignored_n, &ignored_building))
			visible = 0.0f;
		c = facade (scene, &b, p, n, dir, t, pixel, visible);
	}
	else
	{
		gfloat r;
		gfloat f;
		gfloat grain;
		LrgBdVec stone;

		t = ground;
		p = bd_mul (dir, t);
		r = sqrtf (p.x * p.x + p.z * p.z);
		f = t * pixel / sqrtf (MAX (-dir.y, 0.002f));
		if (sun && hit_city (scene, bd_add (p, bd_vec (0.0f, 0.02f, 0.0f)), scene->sky->sun, 14, &ignored_t,
		                     &ignored_n, &ignored_building))
			visible = 0.0f;
		grain = lrg_noise_fbm2 (p.x * 0.8f, p.z * 0.8f, 6, 2.0f, 0.6f, f * 0.8f, scene->seed ^ 0xc20u);
		if (r < 40.0f)
		{
			/* the square: slabs of two metres */
			gfloat slab = lrg_hash_unit (lrg_hash_2d (scene->seed, (gint64) floorf (p.x / 1.2f),
			                                          (gint64) floorf (p.z / 1.2f)));
			gfloat w = 1.0f - bd_smooth (0.3f, 0.6f, f / 1.2f);
			gfloat joint = panes (p.x / 1.2f, 0.012f, f / 1.2f) * panes (p.z / 1.2f, 0.012f, f / 1.2f);

			stone = bd_mul (bd_hex (0xa39a8c), (0.93f + 0.16f * w * (slab - 0.5f)) * (0.55f + 0.45f * joint));
		}
		else
			/* kerb, then asphalt */
			stone = bd_mix (bd_hex (0x8f8a82), bd_hex (0x47474a), bd_smooth (44.0f, 44.5f, r));
		c = shade (scene->sky, bd_mul (stone, 1.0f + 0.45f * grain), bd_vec (0.0f, 1.0f, 0.0f), visible, 0.8f);
		/* street lamps, which only matter at night */
		c = bd_mad (c, bd_had (stone, bd_vec (1.0f, 0.6f, 0.27f)), 0.0022f * bd_smooth (4.0f, 45.0f, r));
	}
	return solid (hazed (scene->sky, c, dir, t));
}

/* ==========================================================================
 * Waterside
 * ========================================================================== */

/* how far inland a point is, in metres; negative on the water */
static gfloat
inland (const LrgBdScene *scene,
        gfloat            x,
        gfloat            z)
{
	gfloat bend = 1.3f * lrg_noise_fbm2 (x * 0.11f, z * 0.11f, 4, 2.0f, 0.5f, 0.0f, scene->seed ^ 0x3a1u);
	gfloat near_bank = z - 3.6f + bend - 0.004f * x * x;
	gfloat r = sqrtf (x * x + z * z);
	gfloat far_bank = r - 62.0f + 7.0f * bend;

	return MAX (near_bank, far_bank);
}

/* reeds on a ring: single blades that lean, some with a dark head */
static LrgBdLayer
reeds (const LrgBdScene *scene,
       LrgBdVec          dir,
       gfloat            pixel,
       gfloat            distance,
       gfloat            spacing,
       guint32           seed)
{
	LrgBdLayer out = { { 0.0f, 0.0f, 0.0f }, 0.0f };
	gfloat flat = sqrtf (dir.x * dir.x + dir.z * dir.z);
	gint n = (gint) (2.0f * LRG_BD_PI * distance / spacing);
	gfloat y;
	gfloat s;
	gint c;

	if (flat < 0.4f)
		return out;
	y = dir.y / flat * distance + LRG_BD_EYE;
	if (y < 0.0f || y > 2.5f)
		return out;
	s = (atan2f (dir.x, -dir.z) / (2.0f * LRG_BD_PI) + 0.5f) * n;
	for (c = -9; c <= 9 && out.alpha < 0.99f; c++)
	{
		gint index = (gint) floorf (s) + c;
		gint wrapped = ((index % n) + n) % n;
		guint32 h = lrg_hash_2d (seed, wrapped, 3);
		gfloat az = ((wrapped + 0.5f) / n - 0.5f) * 2.0f * LRG_BD_PI;
		gfloat px = sinf (az) * distance;
		gfloat pz = -cosf (az) * distance;
		gfloat height = 1.0f + 1.3f * lrg_hash_unit (h);
		gfloat lean = 0.9f * (lrg_hash_unit (lrg_hash_mix (h ^ 1u)) - 0.5f);
		gfloat up = y / height;
		gfloat x;
		gfloat w;
		gfloat f = distance * pixel;
		gfloat cover;
		gfloat side;
		gboolean head = (h & 7u) == 0;
		LrgBdVec color;
		LrgBdVec normal;

		if (up > 1.0f)
			continue;
		/* they grow along the edge of the water, in stands */
		if (fabsf (inland (scene, px, pz)) > 1.4f ||
		    lrg_noise_simplex2 (px * 0.35f, pz * 0.35f, scene->seed ^ 0x3a7u) < -0.15f + 0.5f * lrg_hash_unit (h ^ 9u))
			continue;
		x = (s - (index + 0.5f + 0.8f * (lrg_hash_unit (lrg_hash_mix (h ^ 2u)) - 0.5f))) * spacing - lean * up * up;
		w = head ? 0.004f : 0.011f * (1.0f - up * up * up);
		color = bd_mix (bd_hex (0x5d7330), bd_hex (0xa9a062), lrg_hash_unit (lrg_hash_mix (h ^ 3u)) * 0.6f + 0.3f * up);
		if (head && up > 0.83f && up < 0.97f)
		{
			w = 0.014f;
			color = bd_hex (0x5a3a22);
		}
		cover = bd_clamp ((w - fabsf (x)) / f + 0.5f, 0.0f, MIN (1.0f, 2.0f * w / f));
		if (cover <= 0.0f)
			continue;
		side = lrg_hash_unit (lrg_hash_mix (h ^ 4u)) * 2.0f - 1.0f;
		normal = bd_normalize (bd_vec (-dir.x + side * dir.z, 0.4f, -dir.z - side * dir.x));
		color = foliage (scene->sky, color, normal, 0.35f + 0.65f * up, 0.4f + 0.6f * up);
		out.color = bd_mad (out.color, color, (1.0f - out.alpha) * cover);
		out.alpha += (1.0f - out.alpha) * cover;
	}
	return out;
}

static LrgBdLayer sample_scene (const LrgBdScene *scene,
                                LrgBdVec          dir,
                                gfloat            pixel,
                                gboolean          reflected);

static LrgBdVec
water (const LrgBdScene *scene,
       LrgBdVec          dir,
       gfloat            t,
       gfloat            pixel,
       gfloat            shore)
{
	gfloat x = dir.x * t;
	gfloat z = dir.z * t;
	gfloat f = t * pixel / sqrtf (MAX (-dir.y, 0.002f));
	/* gusts: calm and ruffled patches */
	gfloat gust = bd_smooth (-0.3f, 0.5f, lrg_noise_fbm2 (x * 0.05f, z * 0.12f, 3, 2.0f, 0.5f, 0.0f, scene->seed ^ 0x3b0u));
	gfloat height = 0.012f + 0.03f * gust;
	gfloat nx = lrg_noise_fbm2 (x * 0.9f, z * 2.1f, 5, 2.0f, 0.62f, f * 1.5f, scene->seed ^ 0x3b1u);
	gfloat nz = lrg_noise_fbm2 (x * 0.9f + 31.0f, z * 2.1f, 5, 2.0f, 0.62f, f * 1.5f, scene->seed ^ 0x3b2u);
	LrgBdVec n = bd_normalize (bd_vec (nx * height * 2.0f, 1.0f, nz * height * 3.0f));
	gfloat facing = MAX (-bd_dot (dir, n), 0.01f);
	gfloat fresnel = 0.02f + 0.98f * powf (1.0f - facing, 5.0f);
	LrgBdVec r = bd_mad (dir, n, 2.0f * facing);
	LrgBdVec mirror;
	LrgBdVec bed;
	LrgBdLayer seen;
	gfloat depth = bd_clamp (-shore * 0.35f, 0.02f, 3.0f);
	gfloat b;
	gfloat c;
	gfloat s;

	r.y = MAX (r.y, 0.004f);
	r = bd_normalize (r);
	/* what stands on the bank is seen from the place of the reflection,
	 * not from the eye: aim at where the ray meets the bank */
	b = x * r.x + z * r.z;
	c = x * x + z * z - 62.0f * 62.0f;
	s = c < 0.0f ? (-b + sqrtf (b * b - (r.x * r.x + r.z * r.z) * c)) / MAX (r.x * r.x + r.z * r.z, 1e-6f) : 0.0f;
	if (s > 0.0f && s < 1000.0f)
		r = bd_normalize (bd_vec (x + r.x * s, r.y * s - LRG_BD_EYE, z + r.z * s));
	/* waves smaller than a pixel smear the reflection */
	seen = sample_scene (scene, r, MAX (pixel, 0.004f + 0.4f * height), TRUE);
	mirror = bd_mad (seen.color, scene->behind (r, scene->user_data), 1.0f - seen.alpha);
	/* brown-green water over mud */
	bed = shade (scene->sky, bd_hex (0x5b5236), bd_vec (0.0f, 1.0f, 0.0f), 0.6f, 0.8f);
	bed = bd_had (bed, bd_vec (expf (-1.5f * depth), expf (-1.1f * depth), expf (-2.2f * depth)));
	bed = bd_add (bed, shade (scene->sky, bd_mul (bd_vec (0.022f, 0.032f, 0.014f), 1.0f - expf (-1.2f * depth)),
	                          bd_vec (0.0f, 1.0f, 0.0f), 1.0f, 1.0f));
	return bd_mix (bed, mirror, fresnel);
}

/* ==========================================================================
 * Scenes
 * ========================================================================== */

static LrgBdVec
bare_ground (const LrgBdScene *scene,
             LrgBdVec          dir,
             gfloat            t,
             gfloat            pixel)
{
	gfloat f = t * pixel / sqrtf (MAX (-dir.y, 0.002f));
	gfloat x = dir.x * t;
	gfloat z = dir.z * t;
	gfloat big = lrg_noise_fbm2 (x * 0.05f, z * 0.05f, 5, 2.0f, 0.55f, f * 0.05f, scene->seed ^ 0x21u);
	gfloat small = lrg_noise_fbm2 (x * 2.0f, z * 2.0f, 6, 2.0f, 0.6f, f * 2.0f, scene->seed ^ 0x22u);
	LrgBdVec c = bd_mix (bd_hex (0x7c7260), bd_hex (0xa0927a), bd_clamp (0.5f + big, 0.0f, 1.0f));

	if (scene->snow > 0.0f)
		return shade (scene->sky, bd_mix (bd_mul (c, 1.0f + 0.5f * small), snow_color (), snow_cover (scene, big + 0.4f * small)),
		              bd_vec (0.0f, 1.0f, 0.0f), 1.0f, 1.0f);
	return shade (scene->sky, bd_mul (c, 1.0f + 0.5f * small), bd_vec (0.0f, 1.0f, 0.0f), 1.0f, 1.0f);
}

static LrgBdLayer
sample_scene (const LrgBdScene *scene,
              LrgBdVec          dir,
              gfloat            pixel,
              gboolean          reflected)
{
	LrgBdLayer out = { { 0.0f, 0.0f, 0.0f }, 0.0f };
	gfloat t = dir.y < -1e-4f ? -LRG_BD_EYE / dir.y : 1e9f;
	guint i;

	switch (scene->kind)
	{
	case LRG_BACKDROP_SCENERY_CITY:
		return city (scene, dir, pixel);
	case LRG_BACKDROP_SCENERY_MOUNTAINS:
	case LRG_BACKDROP_SCENERY_MEADOW:
	case LRG_BACKDROP_SCENERY_FOREST:
		for (i = 0; i < scene->n_layers && out.alpha < 0.995f; i++)
		{
			/* the ground in front of the trees hides nothing of them */
			if (t < scene->layers[i].distance)
				break;
			under (&out, sample_trees (scene, &scene->layers[i], dir, pixel));
		}
		if (out.alpha >= 0.995f)
			return out;
		if (scene->kind == LRG_BACKDROP_SCENERY_FOREST && !scene->far_only)
		{
			/* the dark under the trees behind the edge */
			gfloat flat = sqrtf (dir.x * dir.x + dir.z * dir.z);
			gfloat distance = 62.0f;
			gfloat top = 8.5f + 5.0f * ring_noise (dir, 7.0f, 4, pixel, scene->seed ^ 0x40u);
			gfloat y = flat > 0.3f ? dir.y / flat * distance + LRG_BD_EYE : 99.0f;
			gfloat a = t > distance ? bd_smooth (top + 2.0f, top - 2.0f, y) : 0.0f;

			if (a > 0.0f)
			{
				LrgBdLayer dark;
				gfloat n = ring_noise (dir, 60.0f, 3, pixel, scene->seed ^ 0x41u);

				dark.color = bd_mul (bd_had (bd_hex (0x3b4a22), scene->sky->ambient_up), a * (0.22f + 0.2f * n));
				dark.alpha = a;
				under (&out, dark);
			}
		}
		if (t < (scene->kind == LRG_BACKDROP_SCENERY_FOREST ? 90.0f : 2500.0f))
		{
			LrgBdVec c = grass (scene, dir, t, pixel, scene->kind == LRG_BACKDROP_SCENERY_MEADOW);

			/* shade and litter under the edge of the wood */
			if (scene->kind == LRG_BACKDROP_SCENERY_FOREST)
				c = bd_mul (c, 1.0f - 0.72f * bd_smooth (26.0f, 40.0f, t));
			under (&out, solid (hazed (scene->sky, c, dir, t)));
			return out;
		}
		if (scene->kind == LRG_BACKDROP_SCENERY_MOUNTAINS)
		{
			under (&out, mountains (scene, dir, pixel));
			under (&out, hills (scene, dir, pixel, 2400.0f, 110.0f, 1.0f, scene->seed ^ 0x51u));
		}
		if (scene->kind == LRG_BACKDROP_SCENERY_MEADOW)
		{
			if (!scene->far_only)
				under (&out, hills (scene, dir, pixel, 700.0f, 48.0f, 0.9f, scene->seed ^ 0x52u));
			under (&out, hills (scene, dir, pixel, 2200.0f, 230.0f, 1.0f, scene->seed ^ 0x53u));
			under (&out, hills (scene, dir, pixel, 6500.0f, 900.0f, 0.6f, scene->seed ^ 0x54u));
		}
		if (dir.y < 0.0f && out.alpha < 1.0f)
			under (&out, solid (haze_color (scene->sky, dir)));
		return out;
	case LRG_BACKDROP_SCENERY_WATERSIDE:
	{
		gfloat shore = 1.0f;
		LrgBdVec c;

		if (!reflected)
		{
			/* fine rings only where the reeds can stand: 4 .. 7 m behind */
			for (i = 0; i < 5; i++)
				if (t > 3.4f + 0.75f * i)
					under (&out, reeds (scene, dir, pixel, 3.4f + 0.75f * i, 0.075f, scene->seed + 0x60u + i));
			if (out.alpha >= 0.995f)
				return out;
		}
		for (i = 0; i < scene->n_layers && out.alpha < 0.995f; i++)
		{
			if (t < scene->layers[i].distance)
				break;
			under (&out, sample_trees (scene, &scene->layers[i], dir, pixel));
		}
		if (out.alpha >= 0.995f)
			return out;
		if (t < 120.0f)
		{
			shore = inland (scene, dir.x * t, dir.z * t);
			if (shore < 0.0f && !reflected)
				c = water (scene, dir, t, pixel, shore);
			else
			{
				c = grass (scene, dir, t, pixel, shore < 40.0f && dir.z > 0.0f);
				/* mud at the edge */
				c = bd_mix (shade (scene->sky, bd_hex (0x5a4d36), bd_vec (0.0f, 1.0f, 0.0f), 0.8f, 0.8f), c,
				            bd_smooth (0.05f, 0.5f, shore));
				c = bd_mul (c, 1.0f - 0.6f * bd_smooth (70.0f, 80.0f, t));
			}
			under (&out, solid (hazed (scene->sky, c, dir, t)));
		}
		else
		{
			under (&out, hills (scene, dir, pixel, 900.0f, 38.0f, 1.0f, scene->seed ^ 0x55u));
			if (dir.y < 0.0f)
				under (&out, solid (bd_mul (bd_had (bd_hex (0x46582a), scene->sky->ambient_up), 0.35f)));
		}
		return out;
	}
	case LRG_BACKDROP_SCENERY_NONE:
	case LRG_BACKDROP_SCENERY_STUDIO:
	default:
		if (dir.y < 0.0f)
			return solid (hazed (scene->sky, bare_ground (scene, dir, MIN (t, 40000.0f), pixel), dir,
			                     MIN (t, 40000.0f)));
		return out;
	}
}

LrgBdLayer
_lrg_bd_scene_sample (const LrgBdScene *scene,
                      LrgBdVec          dir,
                      gfloat            pixel)
{
	return sample_scene (scene, dir, pixel, FALSE);
}

LrgBdScene *
_lrg_bd_scene_new (LrgBackdropScenery  scenery,
                   gboolean            foreground,
                   const LrgBdSky     *sky,
                   LrgBdSkyFunc        behind,
                   gpointer            user_data)
{
	LrgBdScene *scene = g_new0 (LrgBdScene, 1);

	scene->kind = scenery;
	scene->sky = sky;
	scene->behind = behind;
	scene->user_data = user_data;
	scene->seed = sky->seed;
	scene->far_only = !foreground;
	switch (foreground ? scenery : LRG_BACKDROP_SCENERY_NONE)
	{
	case LRG_BACKDROP_SCENERY_FOREST:
		plant_layer (scene, 33.0f, 0.0f, 2.6f, 1.9f, 0.5f, 0.0f, TRUE);
		plant_layer (scene, 38.0f, 0.0f, 7.0f, 13.0f, 0.62f, 0.3f, FALSE);
		plant_layer (scene, 46.0f, 0.3f, 6.5f, 17.0f, 0.8f, 0.42f, FALSE);
		plant_layer (scene, 57.0f, 0.6f, 7.0f, 20.0f, 0.95f, 0.45f, FALSE);
		plant_layer (scene, 72.0f, 1.0f, 7.5f, 24.0f, 1.0f, 0.5f, FALSE);
		break;
	case LRG_BACKDROP_SCENERY_MEADOW:
		plant_layer (scene, 75.0f, 0.0f, 24.0f, 12.0f, 0.18f, 0.1f, FALSE);
		plant_layer (scene, 150.0f, 0.2f, 3.4f, 3.4f, 0.75f, 0.0f, TRUE);
		plant_layer (scene, 170.0f, 0.4f, 12.0f, 15.0f, 0.5f, 0.2f, FALSE);
		plant_layer (scene, 260.0f, 1.5f, 11.0f, 17.0f, 0.65f, 0.3f, FALSE);
		break;
	case LRG_BACKDROP_SCENERY_MOUNTAINS:
		plant_layer (scene, 130.0f, 0.0f, 15.0f, 20.0f, 0.3f, 0.85f, FALSE);
		plant_layer (scene, 210.0f, 0.5f, 9.0f, 23.0f, 0.6f, 0.85f, FALSE);
		plant_layer (scene, 330.0f, 2.0f, 8.0f, 25.0f, 0.85f, 0.85f, FALSE);
		break;
	case LRG_BACKDROP_SCENERY_WATERSIDE:
		plant_layer (scene, 66.0f, 0.0f, 3.2f, 2.6f, 0.7f, 0.0f, TRUE);
		plant_layer (scene, 72.0f, 0.3f, 7.5f, 13.0f, 0.7f, 0.15f, FALSE);
		plant_layer (scene, 84.0f, 0.7f, 7.5f, 17.0f, 0.9f, 0.3f, FALSE);
		plant_layer (scene, 100.0f, 1.2f, 8.0f, 21.0f, 1.0f, 0.4f, FALSE);
		break;
	case LRG_BACKDROP_SCENERY_NONE:
	case LRG_BACKDROP_SCENERY_CITY:
	case LRG_BACKDROP_SCENERY_STUDIO:
	default:
		break;
	}
	return scene;
}

void
_lrg_bd_scene_set_snow (LrgBdScene *scene,
                        gfloat      snow)
{
	scene->snow = snow;
}

void
_lrg_bd_scene_free (LrgBdScene *scene)
{
	guint i;

	if (scene == NULL)
		return;
	for (i = 0; i < scene->n_layers; i++)
		g_free (scene->layers[i].trees);
	g_free (scene);
}

/* ==========================================================================
 * Studio
 * ========================================================================== */

/* a softbox: where it hangs, its half sizes as tangents, its light */
typedef struct
{
	gfloat   azimuth;     /* degrees from -Z towards +X */
	gfloat   elevation;
	gfloat   width;
	gfloat   height;
	LrgBdVec light;
} Softbox;

static const Softbox softboxes[] = {
	{ -42.0f, 42.0f, 0.46f, 0.46f, { 9.0f, 8.8f, 8.5f } },   /* key */
	{ 68.0f, 16.0f, 0.34f, 0.62f, { 2.0f, 2.1f, 2.3f } },    /* fill */
	{ 152.0f, 34.0f, 0.11f, 0.75f, { 9.0f, 9.2f, 9.8f } },   /* rim */
	{ -140.0f, 26.0f, 0.09f, 0.65f, { 5.0f, 5.0f, 5.2f } },  /* second rim */
	{ 10.0f, 86.0f, 0.6f, 0.16f, { 2.2f, 2.2f, 2.2f } }     /* overhead */
};

static LrgBdVec
softbox_axis (const Softbox *box,
              gfloat         heading,
              guint32        seed)
{
	guint32 h = lrg_hash_2d (seed ^ 0x57du, (gint64) box->azimuth, (gint64) box->elevation);
	/* no two setups are alike; seed 0 is the one written above */
	gfloat az = box->azimuth + (seed != 0 ? 16.0f * (lrg_hash_unit (h) - 0.5f) : 0.0f) - heading;
	gfloat el = box->elevation + (seed != 0 ? 10.0f * (lrg_hash_unit (lrg_hash_mix (h)) - 0.5f) : 0.0f);

	az *= LRG_BD_PI / 180.0f;
	el = MIN (el, 88.0f) * LRG_BD_PI / 180.0f;
	return bd_vec (cosf (el) * sinf (az), sinf (el), -cosf (el) * cosf (az));
}

LrgBdVec
_lrg_bd_studio_key (gfloat  heading,
                    guint32 seed)
{
	return softbox_axis (&softboxes[0], heading, seed);
}

LrgBdVec
_lrg_bd_studio_sample (LrgBdVec dir,
                       gfloat   heading,
                       guint32  seed,
                       gfloat   pixel)
{
	/* a grey sweep: floor, a soft bend, a wall that darkens upwards */
	gfloat wall = 0.045f + 0.11f * expf (-3.2f * fabsf (dir.y + 0.05f));
	gfloat floor_light = 0.17f * bd_smooth (0.02f, -0.7f, dir.y);
	LrgBdVec c = bd_vec (wall + floor_light, wall + floor_light, 1.03f * wall + floor_light);
	guint i;

	for (i = 0; i < G_N_ELEMENTS (softboxes); i++)
	{
		const Softbox *box = &softboxes[i];
		LrgBdVec axis = softbox_axis (box, heading, seed);
		LrgBdVec right = bd_normalize (bd_vec (-axis.z, 0.0f, axis.x));
		LrgBdVec up = bd_vec (right.y * axis.z - right.z * axis.y, right.z * axis.x - right.x * axis.z,
		                      right.x * axis.y - right.y * axis.x);
		gfloat depth = bd_dot (dir, axis);
		gfloat x;
		gfloat y;
		gfloat soft = 0.004f + pixel;
		gfloat a;
		gfloat level;

		if (depth < 0.2f)
			continue;
		x = bd_dot (dir, right) / depth / box->width;
		y = bd_dot (dir, up) / depth / box->height;
		a = bd_smooth (1.0f, 1.0f - 2.0f * soft / box->width, fabsf (x)) *
		    bd_smooth (1.0f, 1.0f - 2.0f * soft / box->height, fabsf (y));
		/* the lamp behind the cloth shows a little */
		level = 0.72f + 0.4f * expf (-1.6f * (x * x + y * y));
		if (a > 0.0f)
			c = bd_mix (c, bd_mul (box->light, level), a);
		else
		{
			/* the black rim that holds the cloth */
			gfloat rim = bd_smooth (1.0f + 0.05f / box->width, 1.0f, fabsf (x)) *
			             bd_smooth (1.0f + 0.05f / box->height, 1.0f, fabsf (y));

			c = bd_mul (c, 1.0f - 0.8f * rim);
		}
	}
	return c;
}
