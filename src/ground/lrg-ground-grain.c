/* lrg-ground-grain.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Grain is made of noise and of cells: each cell of a grid has a point somewhere in it, and
 * what is nearest to a point is its stone.  How much farther the second nearest is tells how
 * far it is to the gap between them, so stones get flat tops and tight gaps.  All of it
 * repeats after one side of the picture.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../graphics/lrg-hash-noise-private.h"
#include "lrg-ground-grain.h"

#define N GRAIN_SIZE

static gfloat
ease (gfloat x)
{
	x = CLAMP (x, 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

/* Noise of 0 to 1 with @cells along a side. */
static gfloat
noise (guint32 seed,
       guint   cells,
       gfloat  u,
       gfloat  v)
{
	const gfloat x = u * (gfloat) cells;
	const gfloat y = v * (gfloat) cells;
	const guint  i = (guint) x;
	const guint  k = (guint) y;
	const gfloat f = ease (x - (gfloat) i);
	const gfloat g = ease (y - (gfloat) k);
	const guint  i1 = (i + 1u) % cells;
	const guint  k1 = (k + 1u) % cells;
	const gfloat a = lrg_hash_unit (lrg_hash_mix (seed ^ lrg_hash_mix (i % cells * 7919u + k % cells * 104729u)));
	const gfloat b = lrg_hash_unit (lrg_hash_mix (seed ^ lrg_hash_mix (i1 * 7919u + k % cells * 104729u)));
	const gfloat c = lrg_hash_unit (lrg_hash_mix (seed ^ lrg_hash_mix (i % cells * 7919u + k1 * 104729u)));
	const gfloat d = lrg_hash_unit (lrg_hash_mix (seed ^ lrg_hash_mix (i1 * 7919u + k1 * 104729u)));

	return (a + (b - a) * f) * (1.0f - g) + (c + (d - c) * f) * g;
}

/* Noise in @octaves, each twice as fine and half as strong. */
static gfloat
rough (guint32 seed,
       guint   cells,
       guint   octaves,
       gfloat  u,
       gfloat  v)
{
	gfloat sum = 0.0f;
	gfloat all = 0.0f;
	gfloat share = 1.0f;

	for (; octaves > 0u; octaves--, cells *= 2u, share *= 0.5f, seed += 77u)
	{
		sum += share * noise (seed, cells, u, v);
		all += share;
	}
	return sum / all;
}

typedef struct
{
	gfloat gap;             /* 0 in the gap between two stones, up to some 1 within one */
	gfloat near;            /* how far its point is, in cells */
	gfloat chance[2];       /* its own numbers, 0 to 1 */
} Stone;

static void
find_stone (guint32  seed,
            guint    cells,
            gfloat   u,
            gfloat   v,
            Stone   *out)
{
	const gfloat x = u * (gfloat) cells;
	const gfloat y = v * (gfloat) cells;
	const gint   i = (gint) floorf (x);
	const gint   k = (gint) floorf (y);
	gfloat       first = 1e9f;
	gfloat       second = 1e9f;
	guint32      whose = 0;
	gint         di;
	gint         dk;

	for (dk = -1; dk <= 1; dk++)
		for (di = -1; di <= 1; di++)
		{
			const guint   ci = (guint) (i + di + (gint) cells) % cells;
			const guint   ck = (guint) (k + dk + (gint) cells) % cells;
			const guint32 h = lrg_hash_mix (seed ^ lrg_hash_mix (ci * 7919u + ck * 104729u));
			const gfloat  dx = (gfloat) (i + di) + 0.02f + 0.96f * lrg_hash_unit (h) - x;
			const gfloat  dy = (gfloat) (k + dk) + 0.02f + 0.96f * lrg_hash_unit (lrg_hash_mix (h + 1u)) - y;
			const gfloat  d = dx * dx + dy * dy;

			if (d < first)
			{
				second = first;
				first = d;
				whose = h;
			}
			else if (d < second)
				second = d;
		}
	out->near = sqrtf (first);
	out->gap = sqrtf (second) - out->near;
	out->chance[0] = lrg_hash_unit (lrg_hash_mix (whose + 2u));
	out->chance[1] = lrg_hash_unit (lrg_hash_mix (whose + 3u));
}

/* Lays stones over what is there, @high m the highest; only @many of all of them. */
static void
lay_stones (guint32  seed,
            guint    cells,
            gfloat   many,
            gfloat   high,
            gfloat   edge,
            gfloat   u,
            gfloat   v,
            gfloat  *height,
            gfloat  *tone,
            gfloat   tones,
            gboolean round)
{
	const gfloat bend = 0.60f / (gfloat) cells;
	Stone        s;
	gfloat       top;

	/* no two of them are round */
	u += bend * (noise (seed + 11u, cells * 2u, u, v) - 0.5f);
	v += bend * (noise (seed + 12u, cells * 2u, u, v) - 0.5f);
	u -= floorf (u);
	v -= floorf (v);
	find_stone (seed, cells, u, v, &s);
	if (s.chance[0] > many)
		return;
	top = high * (0.45f + 0.55f * s.chance[1]) * powf (ease (s.gap / edge), 0.6f) * (1.0f - 0.30f * MIN (s.near * s.near * 2.0f, 1.0f));
	/* worn by water: a dome, with room to the next one */
	if (round)
		top = high * (0.5f + 0.5f * s.chance[1]) * powf (MAX (1.0f - s.near * s.near / 0.30f, 0.0f), 0.42f) * ease (s.gap / 0.10f);
	if (top > *height)
	{
		*height = top;
		*tone = 0.5f + tones * (s.chance[1] * 7.0f - floorf (s.chance[1] * 7.0f) - 0.5f) + *tone * 0.25f - 0.125f;
	}
}

gfloat
_lrg_ground_get_grain_side (Grain grain)
{
	static const gfloat sides[N_GRAINS] = { 0.64f, 0.80f, 0.64f, 0.80f, 0.80f, 1.10f };

	return sides[CLAMP ((gint) grain, 0, N_GRAINS - 1)];
}

/* m high at a place, and how light it is there */
static gfloat
get_height (Grain   grain,
            gfloat  u,
            gfloat  v,
            gfloat *tone)
{
	gfloat h = 0.0f;

	switch (grain)
	{
	case GRAIN_SAND:
		h = 0.0040f * rough (1u, 14u, 3u, u, v) + 0.0011f * noise (2u, 170u, u, v) + 0.0007f * noise (3u, 256u, u, v);
		*tone = 0.35f + 0.30f * noise (4u, 256u, u, v) * noise (5u, 200u, u, v) * 2.0f + 0.15f * rough (6u, 6u, 3u, u, v);
		break;
	case GRAIN_GRAVEL:
		*tone = rough (7u, 64u, 3u, u, v);
		h = 0.0025f * *tone;
		*tone = 0.25f + 0.3f * *tone;
		lay_stones (24u, 110u, 0.95f, 0.0040f, 0.35f, u, v, &h, tone, 0.55f, TRUE);
		lay_stones (20u, 60u, 0.75f, 0.0070f, 0.30f, u, v, &h, tone, 0.65f, TRUE);
		lay_stones (21u, 38u, 0.55f, 0.0110f, 0.28f, u, v, &h, tone, 0.75f, TRUE);
		lay_stones (22u, 23u, 0.33f, 0.0160f, 0.26f, u, v, &h, tone, 0.80f, TRUE);
		h += 0.0012f * rough (23u, 90u, 2u, u, v);
		break;
	case GRAIN_CRUMBS:
		*tone = 0.30f + 0.40f * rough (30u, 40u, 3u, u, v);
		h = 0.0055f * rough (31u, 9u, 6u, u, v);
		{
			const gfloat base = h;
			gfloat       on = 0.0f;

			lay_stones (32u, 100u, 0.30f, 0.0018f, 0.5f, u, v, &on, tone, 0.20f, FALSE);
			lay_stones (33u, 56u, 0.16f, 0.0036f, 0.5f, u, v, &on, tone, 0.24f, FALSE);
			lay_stones (34u, 30u, 0.07f, 0.0065f, 0.5f, u, v, &on, tone, 0.24f, FALSE);
			h = base + on + 0.0012f * rough (35u, 128u, 2u, u, v) * ease (on / 0.002f);
		}
		break;
	case GRAIN_SMEAR:
		*tone = 0.35f + 0.30f * rough (40u, 9u, 5u, u, v);
		h = 0.0100f * rough (41u, 6u, 3u, u, v) + 0.0016f * rough (42u, 60u, 3u, u, v);
		/* torn and pressed smooth again */
		h += 0.0030f * ease ((rough (43u, 22u, 4u, u, v) - 0.45f) / 0.15f);
		break;
	case GRAIN_SNOW:
		h = 0.0100f * rough (50u, 5u, 3u, u, v) + 0.0014f * rough (51u, 80u, 2u, u, v) + 0.0006f * noise (52u, 256u, u, v);
		*tone = 0.45f + 0.10f * rough (53u, 20u, 3u, u, v);
		/* one crystal in some hundred looks at the eye */
		if (lrg_hash_unit (lrg_hash_mix ((guint32) (u * N) * 7919u + (guint32) (v * N) * 104729u + 54u)) > 0.988f)
			*tone = 1.0f;
		break;
	default:
		*tone = 0.32f + 0.30f * rough (60u, 30u, 4u, u, v);
		h = 0.0070f * rough (61u, 10u, 4u, u, v);
		lay_stones (62u, 44u, 0.80f, 0.014f, 0.45f, u, v, &h, tone, 0.22f, FALSE);
		lay_stones (63u, 25u, 0.55f, 0.026f, 0.45f, u, v, &h, tone, 0.24f, FALSE);
		lay_stones (64u, 13u, 0.32f, 0.044f, 0.42f, u, v, &h, tone, 0.24f, FALSE);
		/* broken, not rolled */
		h += 0.0080f * rough (65u, 36u, 4u, u, v);
		break;
	}
	return h;
}

void
_lrg_ground_make_grain (Grain   grain,
                        guint8 *pixels)
{
	g_autofree gfloat *heights = g_new (gfloat, N * N);
	g_autofree gfloat *tones = g_new (gfloat, N * N);
	const gfloat       texel = _lrg_ground_get_grain_side (grain) / (gfloat) N;
	gfloat             low = G_MAXFLOAT;
	gfloat             high = -G_MAXFLOAT;
	guint              i;
	guint              k;

	for (k = 0; k < N; k++)
		for (i = 0; i < N; i++)
		{
			gfloat *h = &heights[k * N + i];

			*h = get_height (grain, (gfloat) i / (gfloat) N, (gfloat) k / (gfloat) N, &tones[k * N + i]);
			low = MIN (low, *h);
			high = MAX (high, *h);
		}
	for (k = 0; k < N; k++)
		for (i = 0; i < N; i++)
		{
			const gfloat h = heights[k * N + i];
			const gfloat x = (heights[k * N + (i + 1u) % N] - heights[k * N + (i + N - 1u) % N]) / (2.0f * texel);
			const gfloat z = (heights[(k + 1u) % N * N + i] - heights[(k + N - 1u) % N * N + i]) / (2.0f * texel);
			guint8      *p = &pixels[(k * N + i) * 4u];

			/* round, as a ball of stones never gets steeper than some 60 degrees */
			p[0] = (guint8) (127.5f + 127.5f * CLAMP (x / sqrtf (1.0f + 0.25f * x * x) / GRAIN_SLOPE, -1.0f, 1.0f));
			p[1] = (guint8) (127.5f + 127.5f * CLAMP (z / sqrtf (1.0f + 0.25f * z * z) / GRAIN_SLOPE, -1.0f, 1.0f));
			p[2] = (guint8) (255.0f * (h - low) / MAX (high - low, 1e-9f));
			p[3] = (guint8) (255.0f * CLAMP (tones[k * N + i], 0.0f, 1.0f));
		}
}

/* The pictures are the same for all ground there is: made once, on threads of their own,
 * and kept. */
static struct
{
	GMutex        lock;
	GThread      *makes[N_GRAINS];
	const guint8 *pixels[N_GRAINS];
	gboolean      begun;
} shared;

static gpointer
make_shared (gpointer data)
{
	guint8 *pixels = g_malloc (N * N * 4u);

	_lrg_ground_make_grain ((Grain) GPOINTER_TO_UINT (data), pixels);
	return pixels;
}

void
_lrg_ground_begin_grains (void)
{
	guint i;

	g_mutex_lock (&shared.lock);
	for (i = 0; i < N_GRAINS && !shared.begun; i++)
		/* without a thread it is made when it is asked for */
		shared.makes[i] = g_thread_try_new ("lrg-ground-grain", make_shared, GUINT_TO_POINTER (i), NULL);
	shared.begun = TRUE;
	g_mutex_unlock (&shared.lock);
}

const guint8 *
_lrg_ground_wait_grain (Grain grain)
{
	const guint8 *pixels;

	g_mutex_lock (&shared.lock);
	if (shared.pixels[grain] == NULL)
	{
		if (shared.makes[grain] != NULL)
			shared.pixels[grain] = g_thread_join (g_steal_pointer (&shared.makes[grain]));
		else
			shared.pixels[grain] = make_shared (GUINT_TO_POINTER ((guint) grain));
	}
	pixels = shared.pixels[grain];
	g_mutex_unlock (&shared.lock);
	return pixels;
}
