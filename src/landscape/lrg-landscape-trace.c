/* lrg-landscape-trace.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A landscape for LrgPathTracer: what the shaders of the component make on
 * the graphics card, as meshes and pictures.  The ground is three squares
 * around the eye, each with pictures of its colour, relief and roughness.
 */

#include "config.h"

#include "lrg-landscape-private.h"
#include "../shading/lrg-parallel-rows-private.h"
#include "../weather/lrg-cloud-layer-private.h"

/* ==========================================================================
 * The ground, as land_ground_fragment has it
 * ========================================================================== */

typedef struct
{
	const LandData    *land;
	const LandGrounds *grounds;
	gfloat             wetness;
	gfloat             corner[2];
	gfloat             size;
	guint              n;
	guint8            *color;
	guint8            *relief;
	guint8            *surface;     /* occlusion, roughness, metal */
} Painting;

static gfloat
noise (gfloat x,
       gfloat z)
{
	return (gfloat) lrg_cloud_noise (x + 64.0, z + 64.0);
}

static gfloat
value (gfloat x,
       gfloat y)
{
	return (gfloat) lrg_cloud_value ((gint) floorf (x), (gint) floorf (y));
}

/* Four bytes of a map between its samples. */
static void
map_at (const guint8 *map,
        guint         n,
        gfloat        x,
        gfloat        z,
        gfloat       *out)
{
	const guint   ix = (guint) CLAMP (x, 0.0f, (gfloat) (n - 2)), iz = (guint) CLAMP (z, 0.0f, (gfloat) (n - 2));
	const gfloat  fx = CLAMP (x - (gfloat) ix, 0.0f, 1.0f), fz = CLAMP (z - (gfloat) iz, 0.0f, 1.0f);
	const guint8 *a = map + ((gsize) iz * n + ix) * 4, *b = a + (gsize) n * 4;
	guint         c;

	for (c = 0; c < 4; c++)
		out[c] = ((a[c] * (1.0f - fx) + a[c + 4] * fx) * (1.0f - fz) + (b[c] * (1.0f - fx) + b[c + 4] * fx) * fz) / 255.0f;
}

/* One ground, or where a pixel is larger than its picture its mean colour. */
static void
ground_at (const Painting *p,
           guint           kind,
           gfloat          x,
           gfloat          z,
           gfloat         *color,
           gfloat         *detail)
{
	const guint   n = p->grounds->size;
	const gfloat  scale = p->grounds->scale[kind];
	const guint   ix = (guint) (gint) floorf ((x / scale - floorf (x / scale)) * (gfloat) n) % n;
	const guint   iz = (guint) (gint) floorf ((z / scale - floorf (z / scale)) * (gfloat) n) % n;
	const gsize   at = ((gsize) kind * n * n + (gsize) iz * n + ix) * 4;
	guint         c;

	for (c = 0; c < 4; c++)
	{
		color[c] = p->grounds->color[at + c] / 255.0f;
		detail[c] = p->grounds->detail[at + c] / 255.0f;
	}
}

static guint8
byte_of (gfloat v)
{
	return (guint8) (CLAMP (v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* The signed distance from a line between its four samples @r, two rows of
 * two.  Beyond the end of a line, or half way to another, the sign flips
 * between samples that are far from any: only where two of them are no further
 * apart than they say has the line come through.  Elsewhere the distance has no
 * sign.  Keep in step with land_side() in lrg-landscape-glsl-private.h. */
static gfloat
side_at (const gfloat *r,
         gfloat        fx,
         gfloat        fz,
         gfloat        cell)
{
	static const guint pairs[4][2] = { { 0, 1 }, { 2, 3 }, { 0, 2 }, { 1, 3 } };
	gfloat             v[4];
	guint              i;

	memcpy (v, r, sizeof v);
	for (i = 0; i < 4; i++)
	{
		const gfloat a = r[pairs[i][0]], b = r[pairs[i][1]];

		if (a * b < 0.0f && fabsf (a) + fabsf (b) >= 1.05f * cell + 0.3f)
			break;
	}
	if (i < 4)
		for (i = 0; i < 4; i++)
			v[i] = fabsf (v[i]);
	return (v[0] * (1.0f - fx) + v[1] * fx) * (1.0f - fz) + (v[2] * (1.0f - fx) + v[3] * fx) * fz;
}

/* The same for one that is a byte of @map. */
static gfloat
line_at (const LandData *land,
         const guint8   *map,
         gfloat          x,
         gfloat          z,
         guint           channel)
{
	const guint   ix = (guint) CLAMP (x, 0.0f, (gfloat) (land->n - 2)), iz = (guint) CLAMP (z, 0.0f, (gfloat) (land->n - 2));
	const guint8 *a = map + ((gsize) iz * land->n + ix) * 4 + channel;
	gfloat        r[4];
	guint         i;

	for (i = 0; i < 4; i++)
		r[i] = (a[(i & 1) * 4 + (gsize) (i >> 1) * land->n * 4] / 255.0f - 0.5f) * 2.0f * LAND_LINE_REACH;
	return side_at (r, CLAMP (x - (gfloat) ix, 0.0f, 1.0f), CLAMP (z - (gfloat) iz, 0.0f, 1.0f), land->cell);
}

static void
paint_row (guint    row,
           gpointer user_data)
{
	const Painting *p = (const Painting *) user_data;
	const LandData *land = p->land;
	const gfloat    step = p->size / (gfloat) p->n;
	const gfloat    half = MAX (0.5f * land->road_width, 0.01f);
	const gfloat    shoulder = MAX (land->shoulder, 0.01f);
	guint           ix;

	for (ix = 0; ix < p->n; ix++)
	{
		const gfloat x = p->corner[0] + ((gfloat) ix + 0.5f) * step, z = p->corner[1] + ((gfloat) row + 0.5f) * step;
		const gfloat mx = (x + land->half) / land->cell, mz = (z + land->half) / land->cell;
		const gsize  at = ((gsize) row * p->n + ix) * 4;
		const gfloat n1 = noise (x * 1.9f, z * 1.9f), n2 = noise (x * 0.43f, z * 0.43f), n3 = noise (x * 0.11f, z * 0.11f);
		const gfloat rough = (n1 - 0.5f) * 0.5f + (n2 - 0.5f) * 0.7f;
		gfloat       map[4], splat[4], tint[4], k[5], color[4], detail[4], tall, path, bank, side, verge, total = 0.0f;
		gfloat       out[3] = { 0.0f, 0.0f, 0.0f }, bump[2] = { 0.0f, 0.0f }, shine = 0.0f, water = 0.0f, wet = 0.0f, occ = 0.0f;
		guint        i, c;

		map_at (land->map, land->n, mx, mz, map);
		map_at (land->splat, land->n, mx, mz, splat);
		map_at (land->tint, land->n, mx, mz, tint);
		{
			const guint   jx = (guint) CLAMP (mx, 0.0f, (gfloat) (land->n - 2)), jz = (guint) CLAMP (mz, 0.0f, (gfloat) (land->n - 2));
			const gfloat  fx = CLAMP (mx - (gfloat) jx, 0.0f, 1.0f), fz = CLAMP (mz - (gfloat) jz, 0.0f, 1.0f);
			const gfloat *a = land->road + ((gsize) jz * land->n + jx) * 2, *b = a + (gsize) land->n * 2;
			const gfloat  way = (a[1] * (1.0f - fx) + a[3] * fx) * (1.0f - fz) + (b[1] * (1.0f - fx) + b[3] * fx) * fz;
			const gfloat  r[4] = { a[0], a[2], b[0], b[2] };

			side = side_at (r, fx, fz, land->cell);
			verge = fabsf (side) - half;

			for (i = 1; i < 5; i++)
				k[i] = splat[i - 1];
			path = line_at (land, land->tint, mx, mz, 3);
			if (fabsf (path) < 4.0f && land->path_width > 0.0f)
			{
				const gfloat track = (fabsf (path) - 0.27f * land->path_width) / (0.17f * land->path_width);

				k[2] = MAX (k[2], 1.25f * expf (-track * track) + 0.4f * rough);
			}
			bank = fabsf (line_at (land, land->map, mx, mz, 2)) - 0.5f * land->stream_width;
			if (bank < 2.5f)
				k[2] = MAX (k[2], 1.0f - groom_smooth (0.2f, 1.2f, bank + rough));
			if (verge < 4.0f)
			{
				k[3] = MAX (k[3], 1.0f - groom_smooth (shoulder * 0.7f, shoulder * 1.3f + 0.1f, verge + 0.5f * rough));
				k[2] = MAX (k[2], 0.55f * (1.0f - groom_smooth (shoulder, shoulder + 1.1f, verge + rough)));
			}
			k[0] = MAX (1.0f - k[1] - k[2] - k[3] - k[4], 0.0f);
			/* sharper than they are, as heights decide in the shader */
			for (i = 0; i < 5; i++)
			{
				k[i] = MAX (k[i], 0.0f);
				k[i] = k[i] * k[i] * k[i];
				total += k[i];
			}
			for (i = 0; i < 5; i++)
			{
				const gfloat w = k[i] / MAX (total, 1e-6f);

				if (w < 0.01f)
					continue;
				ground_at (p, i, x, z, color, detail);
				for (c = 0; c < 3; c++)
					out[c] += w * color[c] * (i < 3 ? 2.0f * tint[c] : 1.0f);
				bump[0] += w * (detail[0] * 2.0f - 1.0f);
				bump[1] += w * (detail[1] * 2.0f - 1.0f);
				shine += w * detail[2];
				occ += w * detail[3];
			}
			tall = map[3] * k[0] / MAX (total, 1e-6f) * groom_smooth (0.0f, 1.5f, verge) * groom_smooth (0.3f, 1.5f, bank);
			for (c = 0; c < 3; c++)
				out[c] *= (0.90f + 0.20f * n3 + 0.10f * (n2 - 0.5f)) * (1.0f - 0.38f * CLAMP (tall, 0.0f, 1.0f));

			if (verge < 0.9f && land->road_width > 0.0f)
			{
				const gfloat s = side < 0.0f ? 17.0f : 53.0f;
				const gfloat worn = noise (way * 0.8f, s) * 0.30f + noise (way * 4.1f, s) * 0.13f + noise (x * 11.0f, z * 11.0f) * 0.05f;
				const gfloat paved = 1.0f - groom_smooth (-0.03f, 0.03f, verge + worn - 0.14f);
				const gfloat lane = fabsf (fabsf (side) - half * 0.5f);
				const gfloat tyre = expf (-powf ((lane - 0.75f) / 0.28f, 2.0f));
				const gfloat gone = groom_smooth (0.30f, 0.62f, noise (x * 7.0f, z * 7.0f) * 0.45f + n1 * 0.25f +
				                                                noise (x * 0.7f + 30.0f, z * 0.7f + 30.0f) * 0.45f);
				const gfloat hx = floorf (way / 6.5f), hz = floorf (side / 1.75f), ha = value (hx + 11.0f, hz + 100.0f);
				const gfloat dirt = groom_smooth (-0.7f, 0.15f, verge + 0.6f * rough) * 0.55f;
				gfloat       line, tar[3], low, hole = 0.0f;

				ground_at (p, 5, x, z, color, detail);
				line = 1.0f - groom_smooth (0.045f, 0.055f, fabsf (fabsf (side) - (half - 0.38f)));
				if (fabsf (way / 6.0f - floorf (way / 6.0f) - 0.25f) < 0.24f)
					line = MAX (line, 1.0f - groom_smooth (0.05f, 0.06f, fabsf (side)));
				line *= 1.0f - 0.85f * gone;
				if (ha > 0.86f)
				{
					const gfloat qx = way - (hx + 0.3f + 0.4f * value (hx + 71.0f, hz + 5.0f)) * 6.5f;
					const gfloat qz = side - (hz + 0.3f + 0.4f * value (hx + 5.0f, hz + 71.0f)) * 1.75f;
					const gfloat r = hypotf (0.8f * qx, qz) + 0.14f * (n1 - 0.5f) + 0.06f * (noise (x * 9.0f, z * 9.0f) - 0.5f);
					const gfloat size = 0.16f + 2.0f * (ha - 0.86f);

					hole = 1.0f - groom_smooth (size - 0.05f, size, r);
				}
				for (c = 0; c < 3; c++)
				{
					static const gfloat paint[3] = { 0.70f, 0.69f, 0.64f }, mud[3] = { 0.42f, 0.37f, 0.30f };

					tar[c] = color[c] * (1.0f + 0.10f * tyre - 0.07f * expf (-powf (lane / 0.35f, 2.0f))) *
					         (0.84f + 0.32f * noise (x * 0.23f, z * 0.23f) + 0.10f * (n2 - 0.5f));
					tar[c] += (paint[c] * (0.85f + 0.3f * color[3]) - tar[c]) * line;
					tar[c] += (mud[c] * (0.7f + 0.8f * color[3]) - tar[c]) * dirt;
					out[c] += (tar[c] - out[c]) * paved * (1.0f - 0.9f * hole);
				}
				bump[0] += ((detail[0] * 2.0f - 1.0f) * 0.8f - bump[0]) * paved;
				bump[1] += ((detail[1] * 2.0f - 1.0f) * 0.8f - bump[1]) * paved;
				shine += (detail[2] - 0.10f * tyre - shine) * paved;
				low = noise (x * 0.15f + 7.0f, z * 0.15f + 7.0f) * 0.55f + noise (x * 0.52f + 21.0f, z * 0.52f + 21.0f) * 0.33f + n1 * 0.06f +
				      color[3] * 0.05f + 0.10f * groom_smooth (half * 0.62f, half, fabsf (side)) + 0.05f * tyre + 0.55f * hole;
				water = groom_smooth (0.0f, 0.03f, low - (1.0f - 0.72f * p->wetness)) *
				        (1.0f - groom_smooth (0.2f, 0.45f, verge + 0.9f * rough));
				wet = groom_smooth (-0.20f, 0.0f, low - (1.0f - 0.72f * p->wetness));
			}
			else if (splat[2] > 0.4f)
			{
				const gfloat low = noise (x * 0.21f + 7.0f, z * 0.21f + 7.0f) * 0.55f + noise (x * 0.61f + 21.0f, z * 0.61f + 21.0f) * 0.35f +
				                   0.06f;
				const gfloat on = groom_smooth (0.4f, 0.8f, splat[2]);

				water = groom_smooth (0.0f, 0.04f, low - (1.0f - 0.62f * p->wetness)) * on;
				wet = groom_smooth (-0.22f, 0.0f, low - (1.0f - 0.62f * p->wetness)) * on;
			}
		}
		if (p->wetness <= 0.0f)
			water = wet = 0.0f;
		if (bank < 0.0f && land->stream_width > 0.0f)
		{
			out[0] = 0.20f;
			out[1] = 0.21f;
			out[2] = 0.15f;
			water = 1.0f;
			wet = 0.0f;
		}
		shine += (0.42f - shine) * wet * 0.8f;
		shine += (0.045f - shine) * water;
		for (c = 0; c < 3; c++)
			p->color[at + c] = byte_of (out[c] * (1.0f - 0.42f * wet));
		p->color[at + 3] = 255;
		{
			const GroomV3 n = gv_unit_or (gv (bump[0] * 0.8f * (1.0f - water), bump[1] * 0.8f * (1.0f - water), 1.0f), gv (0.0f, 0.0f, 1.0f));

			p->relief[at] = byte_of (n.x * 0.5f + 0.5f);
			/* the pictures of a material have their green upward */
			p->relief[at + 1] = byte_of (0.5f - n.y * 0.5f);
			p->relief[at + 2] = byte_of (n.z * 0.5f + 0.5f);
			p->relief[at + 3] = 255;
		}
		p->surface[at] = byte_of (0.2f + 0.8f * occ);
		p->surface[at + 1] = byte_of (CLAMP (shine, 0.04f, 1.0f));
		p->surface[at + 2] = 0;
		p->surface[at + 3] = 255;
	}
}

/* Upright strips below the rim of a square, for the gaps to the coarser one
 * around it. */
static void
add_skirt (LrgMeshData  *mesh,
           const gfloat *position,
           const gfloat *uv,
           guint         n)
{
	const guint           side = n + 1, count = 4 * side;
	g_autoptr(LrgMeshData) skirt = lrg_mesh_data_new ();
	g_autofree gfloat    *p = g_new (gfloat, (gsize) count * 6);
	g_autofree gfloat    *normal = g_new0 (gfloat, (gsize) count * 6);
	g_autofree gfloat    *t = g_new (gfloat, (gsize) count * 4);
	g_autofree guint32   *index = g_new (guint32, (gsize) 4 * n * 12);
	guint                 edge, i, k, at = 0, used = 0;

	for (edge = 0; edge < 4; edge++)
		for (i = 0; i < side; i++)
		{
			const gsize from = edge == 0 ? i : edge == 1 ? (gsize) n * side + i : edge == 2 ? (gsize) i * side : (gsize) i * side + n;

			for (k = 0; k < 2; k++, at++)
			{
				memcpy (p + at * 3, position + from * 3, 3 * sizeof (gfloat));
				p[at * 3 + 1] -= k * 1.2f;
				normal[at * 3 + 1] = 1.0f;
				memcpy (t + at * 2, uv + from * 2, 2 * sizeof (gfloat));
			}
			if (i > 0)
			{
				const guint32 a = at - 4, quad[12] = { a, a + 1, a + 3, a, a + 3, a + 2, a, a + 3, a + 1, a, a + 2, a + 3 };

				/* seen from both sides */
				memcpy (index + used, quad, sizeof quad);
				used += 12;
			}
		}
	(void) lrg_mesh_data_set_positions (skirt, p, (gsize) at * 3);
	(void) lrg_mesh_data_set_normals (skirt, normal, (gsize) at * 3);
	(void) lrg_mesh_data_set_uvs (skirt, t, (gsize) at * 2);
	(void) lrg_mesh_data_set_indices (skirt, index, used);
	(void) lrg_mesh_data_append (mesh, skirt, NULL);
}

LrgMeshData *
_lrg_landscape_trace_ground (const LandData    *land,
                             const LandGrounds *grounds,
                             gfloat             wetness,
                             const gfloat      *middle,
                             guint              part,
                             GrlImage         **out_images)
{
	/* half the side of each square, its cells, and the pixels of its pictures */
	static const gfloat sizes[LAND_TRACE_PARTS] = { 24.0f, 150.0f, 0.0f };
	static const guint  cells[LAND_TRACE_PARTS] = { 160, 200, 400 };
	static const guint  pixels[LAND_TRACE_PARTS] = { 1536, 1024, 1024 };
	const guint         n = cells[part], side = n + 1;
	const gfloat        half = part == LAND_TRACE_PARTS - 1 ? land->half : sizes[part];
	/* a square lies a little below the finer one within it */
	const gfloat        sink = 0.04f * (gfloat) part;
	LrgMeshData        *mesh = lrg_mesh_data_new ();
	g_autofree gfloat  *position = g_new (gfloat, (gsize) side * side * 3);
	g_autofree gfloat  *uv = g_new (gfloat, (gsize) side * side * 2);
	g_autoptr(GArray)   index = g_array_new (FALSE, FALSE, sizeof (guint32));
	Painting            p;
	guint               ix, iz, i;

	p.land = land;
	p.grounds = grounds;
	p.wetness = wetness;
	p.size = 2.0f * half;
	p.corner[0] = part == LAND_TRACE_PARTS - 1 ? -half : middle[0] - half;
	p.corner[1] = part == LAND_TRACE_PARTS - 1 ? -half : middle[1] - half;
	p.n = pixels[part];
	p.color = (guint8 *) g_malloc ((gsize) p.n * p.n * 4);
	p.relief = (guint8 *) g_malloc ((gsize) p.n * p.n * 4);
	p.surface = (guint8 *) g_malloc ((gsize) p.n * p.n * 4);
	lrg_parallel_rows (p.n, paint_row, &p);
	out_images[0] = grl_image_new_from_pixels ((gint) p.n, (gint) p.n, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, p.color);
	out_images[1] = grl_image_new_from_pixels ((gint) p.n, (gint) p.n, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, p.relief);
	out_images[2] = grl_image_new_from_pixels ((gint) p.n, (gint) p.n, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, p.surface);
	g_free (p.color);
	g_free (p.relief);
	g_free (p.surface);

	for (iz = 0; iz < side; iz++)
		for (ix = 0; ix < side; ix++)
		{
			const gsize  at = (gsize) iz * side + ix;
			const gfloat u = (gfloat) ix / (gfloat) n, v = (gfloat) iz / (gfloat) n;
			gfloat       y = 0.0f;

			position[at * 3] = p.corner[0] + u * p.size;
			position[at * 3 + 2] = p.corner[1] + v * p.size;
			(void) _lrg_land_height (land, CLAMP (position[at * 3], -land->half, land->half),
			                         CLAMP (position[at * 3 + 2], -land->half, land->half), &y);
			position[at * 3 + 1] = y - sink;
			/* below the finer square it must not be a lid on ditches */
			if (part > 0)
			{
				const gfloat inner = sizes[part - 1] - (part == LAND_TRACE_PARTS - 1 ? p.size / (gfloat) n : 0.01f);

				if (fabsf (position[at * 3] - middle[0]) < inner && fabsf (position[at * 3 + 2] - middle[1]) < inner)
					position[at * 3 + 1] -= 0.8f;
			}
			uv[at * 2] = u;
			uv[at * 2 + 1] = v;
		}
	for (iz = 0; iz < n; iz++)
		for (ix = 0; ix < n; ix++)
		{
			const guint32 a = iz * side + ix, b = a + 1, c = a + side, d = c + 1;
			const guint32 quad[6] = { a, c, d, a, d, b };

			/* nothing below the middle of the finer square */
			if (part > 0)
			{
				const gfloat inner = sizes[part - 1] - 2.0f * p.size / (gfloat) n;
				gboolean     within = inner > 0.0f;

				for (i = 0; i < 6 && within; i++)
					within = fabsf (position[quad[i] * 3] - middle[0]) < inner && fabsf (position[quad[i] * 3 + 2] - middle[1]) < inner;
				if (within)
					continue;
			}
			g_array_append_vals (index, quad, 6);
		}
	(void) lrg_mesh_data_set_positions (mesh, position, (gsize) side * side * 3);
	(void) lrg_mesh_data_set_uvs (mesh, uv, (gsize) side * side * 2);
	(void) lrg_mesh_data_set_indices (mesh, (const guint32 *) (gpointer) index->data, index->len);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	if (part < LAND_TRACE_PARTS - 1)
		add_skirt (mesh, position, uv, n);
	return mesh;
}

/* ==========================================================================
 * Grass
 * ========================================================================== */

LrgMeshData *
_lrg_landscape_trace_grass (const LandData    *land,
                            const LandGrounds *grounds,
                            gfloat             height,
                            const gfloat      *middle)
{
	const gfloat        cell = 0.16f, reach = 26.0f;
	const gint          x0 = (gint) floorf ((middle[0] - reach) / cell), x1 = (gint) ceilf ((middle[0] + reach) / cell);
	const gint          z0 = (gint) floorf ((middle[1] - reach) / cell), z1 = (gint) ceilf ((middle[1] + reach) / cell);
	LrgMeshData        *mesh = lrg_mesh_data_new ();
	g_autoptr(GArray)   position = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)   color = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)   index = g_array_new (FALSE, FALSE, sizeof (guint32));
	gfloat              mean[3] = { 0.0f, 0.0f, 0.0f };
	gint                ix, iz;
	guint               b, c, i;

	for (i = 0; i < grounds->size * grounds->size; i += 97)
		for (c = 0; c < 3; c++)
			mean[c] += grounds->color[(gsize) i * 4 + c] / 255.0f;
	for (c = 0; c < 3; c++)
		mean[c] /= (gfloat) ((grounds->size * grounds->size + 96) / 97);
	for (iz = z0; iz <= z1; iz++)
		for (ix = x0; ix <= x1; ix++)
		{
			const guint32 key = lrg_hash_2d (77U, ix, iz);
			const gfloat  x = ((gfloat) ix + groom_rnd (key, 1)) * cell, z = ((gfloat) iz + groom_rnd (key, 2)) * cell;
			const gfloat  away = hypotf (x - middle[0], z - middle[1]);
			const gfloat  mx = (x + land->half) / land->cell, mz = (z + land->half) / land->cell;
			gfloat        map[4], splat[4], tint[4], road, bank, path, tall, grown;

			if (away > reach || fabsf (x) > land->half - land->cell || fabsf (z) > land->half - land->cell ||
			    groom_rnd (key, 3) * reach < away - 0.35f * reach)
				continue;
			map_at (land->map, land->n, mx, mz, map);
			map_at (land->splat, land->n, mx, mz, splat);
			map_at (land->tint, land->n, mx, mz, tint);
			road = fabsf (land->road[((gsize) (mz + 0.5f) * land->n + (gsize) (mx + 0.5f)) * 2]) - 0.5f * land->road_width;
			bank = fabsf (line_at (land, land->map, mx, mz, 2)) - 0.5f * land->stream_width;
			path = fabsf (fabsf (line_at (land, land->tint, mx, mz, 3)) - 0.27f * land->path_width);
			tall = map[3] / 0.7f;
			tall = 0.42f + (tall - 0.42f) * groom_smooth (0.8f, 3.4f, road);
			grown = groom_smooth (land->shoulder * 0.55f, land->shoulder * 1.6f + 0.01f, road + 0.7f * (groom_rnd (key, 4) - 0.5f)) *
			        groom_smooth (0.15f, 0.7f, bank) * (land->path_width > 0.0f ? groom_smooth (0.12f, 0.42f, path / land->path_width) : 1.0f) *
			        (1.0f - groom_smooth (0.35f, 0.75f, splat[1])) * (1.0f - groom_smooth (0.2f, 0.5f, splat[2])) *
			        (1.0f - groom_smooth (0.3f, 0.6f, splat[3]));
			if (grown < 0.05f || groom_rnd (key, 5) > 0.35f + tall)
				continue;
			for (b = 0; b < 4; b++)
			{
				const guint32 one = lrg_hash_mix (key ^ (b * 0x9e3779b9U + 3U));
				const gfloat  heading = groom_rnd (one, 1) * 2.0f * (gfloat) G_PI, lean = 0.2f + 0.8f * groom_rnd (one, 2);
				const gfloat  len = height * (0.30f + 0.85f * tall) * (0.55f + 0.7f * groom_rnd (one, 3)) * sqrtf (grown);
				const gfloat  rx = x + 0.85f * cell * groom_rnd2 (one, 4), rz = z + 0.85f * cell * groom_rnd2 (one, 5);
				const gfloat  cx = cosf (heading), cz = sinf (heading), wide = 0.0055f;
				const gfloat  tone = 0.80f + 0.40f * groom_rnd (one, 6);
				const guint32 first = position->len / 3;
				gfloat        y = 0.0f;
				guint         s;

				(void) _lrg_land_height (land, rx, rz, &y);
				for (s = 0; s < 5; s++)
				{
					static const gfloat ts[5] = { 0.0f, 0.0f, 0.55f, 0.55f, 1.0f };
					const gfloat t = ts[s], w = s == 4 ? 0.0f : (s % 2 == 0 ? -wide : wide) * (1.0f - 0.4f * t);
					const gfloat out = lean * t * t * len * 0.8f;
					const gfloat p[3] = { rx + cx * out - cz * w, y - 0.015f + len * t * (1.0f - 0.32f * lean * lean * t), rz + cz * out + cx * w };
					gfloat       rgba[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
					static const gfloat straw[3] = { 0.62f, 0.55f, 0.34f }, tip[3] = { 1.34f, 1.30f, 1.06f };

					for (c = 0; c < 3; c++)
						rgba[c] = CLAMP ((mean[c] + (straw[c] - mean[c]) * splat[0] * 0.75f) * 2.0f * tint[c] * tone *
						                 (0.70f + (tip[c] - 0.70f) * t), 0.0f, 1.0f);
					lrg_mesh_data_color_from_srgb (rgba, rgba);
					g_array_append_vals (position, p, 3);
					g_array_append_vals (color, rgba, 4);
				}
				{
					const guint32 t[9] = { first, first + 1, first + 3, first, first + 3, first + 2, first + 2, first + 3, first + 4 };

					g_array_append_vals (index, t, 9);
				}
			}
		}
	(void) lrg_mesh_data_set_positions (mesh, (const gfloat *) (gpointer) position->data, position->len);
	(void) lrg_mesh_data_set_colors (mesh, (const gfloat *) (gpointer) color->data, color->len);
	(void) lrg_mesh_data_set_indices (mesh, (const guint32 *) (gpointer) index->data, index->len);
	return mesh;
}
