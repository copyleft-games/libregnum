/* lrg-muzzle-flash.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gas comes out hot and with fuel left in it, and burns once more with the air: a ragged
 * tongue, brightest a little before the muzzle, with some shorter ones to the sides.
 */

#include "config.h"

#include <math.h>

#include "../graphics/lrg-hash-noise-private.h"
#include "lrg-muzzle-flash-private.h"

#define ALONG  (26u)
#define ACROSS (14u)
#define SHEETS (4u)
#define HALF   (0.42f)        /* of the length, to each side */

gdouble
_lrg_muzzle_flash_get_length (gdouble gas,
                              gdouble pressure)
{
	/* by the cube root of the energy that comes out: 8 cm for a pistol in .45, 40 for a .50;
	 * a guess after photographs without a flash hider */
	return 0.17 * cbrt (MAX (gas, 0.0) * 1e3 * MAX (pressure, 0.0) / 50e6);
}

/* 0 to 1, rough, in patches of size 1 */
static gfloat
patch (guint32 seed,
       gfloat  x,
       gfloat  y)
{
	const gfloat fx = floorf (x);
	const gfloat fy = floorf (y);
	const gfloat tx = (x - fx) * (x - fx) * (3.0f - 2.0f * (x - fx));
	const gfloat ty = (y - fy) * (y - fy) * (3.0f - 2.0f * (y - fy));
	const gfloat a = lrg_hash_unit (lrg_hash_2d (seed, (gint64) fx, (gint64) fy));
	const gfloat b = lrg_hash_unit (lrg_hash_2d (seed, (gint64) fx + 1, (gint64) fy));
	const gfloat c = lrg_hash_unit (lrg_hash_2d (seed, (gint64) fx, (gint64) fy + 1));
	const gfloat d = lrg_hash_unit (lrg_hash_2d (seed, (gint64) fx + 1, (gint64) fy + 1));

	return (a + tx * (b - a)) * (1.0f - ty) + (c + tx * (d - c)) * ty;
}

/* how bright it is at @z along and @r across, both by its length */
static gfloat
glow (guint32 seed,
      gfloat  z,
      gfloat  r)
{
	const gfloat ragged = 0.6f * patch (seed, z * 5.0f, r * 14.0f + 9.0f) + 0.4f * patch (seed + 1u, z * 11.0f, r * 30.0f + 5.0f);
	const gfloat wide = 0.045f + 0.15f * powf (sinf ((gfloat) G_PI * powf (CLAMP (z, 0.0f, 1.0f), 0.65f)), 1.2f) * (0.55f + 0.9f * ragged);
	const gfloat side = expf (-(r * r) / (wide * wide));
	/* there at once, and torn to pieces towards the end */
	const gfloat front = CLAMP (z / 0.03f, 0.0f, 1.0f) * powf (MAX (1.0f - z, 0.0f), 1.1f);
	const gfloat holes = CLAMP ((ragged - 0.62f * z) * 2.2f + 0.25f, 0.0f, 1.0f);

	/* nothing is left at the edges of the sheet: they would be seen */
	const gfloat edge = MAX (1.0f - (r / HALF) * (r / HALF), 0.0f);

	return front * side * holes * edge * edge;
}

LrgMeshData *
_lrg_muzzle_flash_make_mesh (guint32 luck)
{
	const guint        n = SHEETS * (ALONG + 1u) * (ACROSS + 1u);
	const guint        m = SHEETS * ALONG * ACROSS * 6u;
	g_autofree gfloat *positions = g_new (gfloat, 3u * n);
	g_autofree gfloat *normals = g_new0 (gfloat, 3u * n);
	g_autofree gfloat *colors = g_new (gfloat, 4u * n);
	g_autofree guint32 *indices = g_new (guint32, m);
	LrgMeshData       *mesh = lrg_mesh_data_new ();
	guint              s, i, k, at = 0, to = 0;

	for (s = 0; s < SHEETS; s++)
	{
		const gfloat angle = (gfloat) G_PI * ((gfloat) s + 0.35f * lrg_hash_unit (lrg_hash_2d (luck, s, 77))) / SHEETS;
		/* tongues of their own, some of them shorter and to the side */
		const gfloat lean = s == 0 ? 0.0f : 0.35f * (lrg_hash_unit (lrg_hash_2d (luck, s, 78)) - 0.5f);
		const gfloat size = s == 0 ? 1.0f : 0.55f + 0.4f * lrg_hash_unit (lrg_hash_2d (luck, s, 79));
		const guint32 seed = luck * 131u + s * 17u;
		const guint  first = at;

		for (i = 0; i <= ALONG; i++)
			for (k = 0; k <= ACROSS; k++, at++)
			{
				const gfloat z = (gfloat) i / ALONG;
				const gfloat r = HALF * (2.0f * (gfloat) k / ACROSS - 1.0f);
				const gfloat much = 0.55f * glow (seed, z, r);     /* four of them add up */
				const gfloat across = (r + lean * z) * size;

				positions[3u * at] = across * cosf (angle);
				positions[3u * at + 1u] = across * sinf (angle);
				positions[3u * at + 2u] = -z * size;
				normals[3u * at + 2u] = 1.0f;
				/* nearly white where it is hottest, then yellow, orange and a dull red */
				colors[4u * at] = CLAMP (1.9f * much, 0.0f, 1.0f);
				colors[4u * at + 1u] = CLAMP (1.35f * powf (much, 1.5f), 0.0f, 1.0f);
				colors[4u * at + 2u] = CLAMP (0.9f * powf (much, 2.6f), 0.0f, 1.0f);
				colors[4u * at + 3u] = CLAMP (1.6f * much, 0.0f, 1.0f);
			}
		for (i = 0; i < ALONG; i++)
			for (k = 0; k < ACROSS; k++)
			{
				const guint32 a = first + i * (ACROSS + 1u) + k;
				const guint32 b = a + ACROSS + 1u;

				indices[to++] = a;
				indices[to++] = b;
				indices[to++] = a + 1u;
				indices[to++] = a + 1u;
				indices[to++] = b;
				indices[to++] = b + 1u;
			}
	}
	(void) lrg_mesh_data_set_positions (mesh, positions, 3u * n);
	(void) lrg_mesh_data_set_normals (mesh, normals, 3u * n);
	(void) lrg_mesh_data_set_colors (mesh, colors, 4u * n);
	(void) lrg_mesh_data_set_indices (mesh, indices, m);
	return mesh;
}
