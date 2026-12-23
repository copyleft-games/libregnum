/* lrg-texel-map.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Texel coverage of a mesh's uvs, and helpers of the mesh tools.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-texel-map-private.h"

/* A triangle may repeat the texture this often, a map look at so many texels
 * and hold so many samples (these, and 16 per texel) before the uvs are
 * called a mistake: a small file must not fill the memory. */
#define MAX_REPEAT    (64.0)
#define MAX_SAMPLES   ((gdouble) 0x10000000)
#define MAX_VISITS    (16.0 * MAX_SAMPLES)
#define SPARE_SAMPLES ((gdouble) 0x1000000)

typedef struct
{
	gdouble x[3];
	gdouble y[3];
	gdouble area;
} UvTriangle;

/* The triangle in texels; FALSE without area or with bad values. */
static gboolean
uv_triangle (const gfloat  *uvs,
             const guint32 *corner,
             guint          width,
             guint          height,
             UvTriangle    *out)
{
	guint i;

	for (i = 0; i < 3; i++)
	{
		out->x[i] = (gdouble) uvs[(gsize) corner[i] * 2] * width;
		out->y[i] = (gdouble) uvs[(gsize) corner[i] * 2 + 1] * height;
		if (!isfinite (out->x[i]) || !isfinite (out->y[i]))
			return FALSE;
	}
	out->area = (out->x[1] - out->x[0]) * (out->y[2] - out->y[0]) -
	            (out->x[2] - out->x[0]) * (out->y[1] - out->y[0]);
	return fabs (out->area) > 1e-12;
}

static void
add_sample (LrgTexelMap *map,
            GArray      *samples,
            guint32      texel,
            guint32      triangle,
            gdouble      u,
            gdouble      v)
{
	LrgTexelSample sample;

	sample.texel = texel;
	sample.triangle = triangle;
	sample.u = (gfloat) CLAMP (u, 0.0, 1.0);
	sample.v = (gfloat) CLAMP (v, 0.0, 1.0 - (gdouble) sample.u);
	if (map->first[texel] == LRG_TEXEL_NONE)
		map->first[texel] = samples->len;
	g_array_append_val (samples, sample);
}

static gint64
wrap_index (gint64 i,
            gint64 n)
{
	i %= n;
	return i < 0 ? i + n : i;
}

/* The weights of the point of @tri nearest to (x, y), and that point. */
static void
nearest_in_triangle (const UvTriangle *tri,
                     gdouble           x,
                     gdouble           y,
                     gdouble          *u,
                     gdouble          *v,
                     gdouble          *nx,
                     gdouble          *ny)
{
	gdouble best = G_MAXDOUBLE;
	guint   i;

	/* the caller knows (x, y) is outside, so it is on an edge */
	for (i = 0; i < 3; i++)
	{
		guint   j = (i + 1) % 3;
		gdouble dx = tri->x[j] - tri->x[i];
		gdouble dy = tri->y[j] - tri->y[i];
		gdouble square = dx * dx + dy * dy;
		gdouble t = square > 0.0 ? ((x - tri->x[i]) * dx + (y - tri->y[i]) * dy) / square : 0.0;
		gdouble px;
		gdouble py;
		gdouble weight[3] = { 0.0, 0.0, 0.0 };

		t = CLAMP (t, 0.0, 1.0);
		px = tri->x[i] + dx * t;
		py = tri->y[i] + dy * t;
		if ((px - x) * (px - x) + (py - y) * (py - y) >= best)
			continue;
		best = (px - x) * (px - x) + (py - y) * (py - y);
		weight[i] = 1.0 - t;
		weight[j] = t;
		*u = weight[1];
		*v = weight[2];
		*nx = px;
		*ny = py;
	}
}

static void
add_touched (LrgTexelMap   *map,
             GArray        *samples,
             const gfloat  *uvs,
             const guint32 *indices,
             guint          n_triangles,
             gboolean       wrap)
{
	guint                 width = map->width;
	guint                 height = map->height;
	gsize                 n = (gsize) width * height;
	g_autofree gfloat    *distance = g_new (gfloat, n);
	g_autoptr(GHashTable) claims = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
	guint                 t;
	gsize                 i;

	for (i = 0; i < n; i++)
		distance[i] = 1.0f;
	for (t = 0; t < n_triangles; t++)
	{
		UvTriangle tri;
		gint64     x0;
		gint64     x1;
		gint64     y0;
		gint64     y1;
		gint64     x;
		gint64     y;

		if (!uv_triangle (uvs, indices + (gsize) t * 3, width, height, &tri))
			continue;
		x0 = (gint64) floor (MAX (MIN (tri.x[0], MIN (tri.x[1], tri.x[2])), wrap ? -1e15 : 0.0));
		y0 = (gint64) floor (MAX (MIN (tri.y[0], MIN (tri.y[1], tri.y[2])), wrap ? -1e15 : 0.0));
		x1 = (gint64) floor (MIN (MAX (tri.x[0], MAX (tri.x[1], tri.x[2])), wrap ? 1e15 : width - 1.0));
		y1 = (gint64) floor (MIN (MAX (tri.y[0], MAX (tri.y[1], tri.y[2])), wrap ? 1e15 : height - 1.0));
		for (y = y0; y <= y1; y++)
			for (x = x0; x <= x1; x++)
			{
				guint32         texel = (guint32) (wrap_index (y, height) * width + wrap_index (x, width));
				LrgTexelSample *claim;
				gdouble         u = 0.0;
				gdouble         v = 0.0;
				gdouble         nx = 0.0;
				gdouble         ny = 0.0;
				gfloat          d;

				if (map->first[texel] != LRG_TEXEL_NONE)
					continue;
				nearest_in_triangle (&tri, x + 0.5, y + 0.5, &u, &v, &nx, &ny);
				nx = fabs (nx - x - 0.5);
				ny = fabs (ny - y - 0.5);
				d = (gfloat) sqrt (nx * nx + ny * ny);
				if (nx > 0.4999 || ny > 0.4999 || d >= distance[texel])
					continue;
				distance[texel] = d;
				claim = g_hash_table_lookup (claims, GUINT_TO_POINTER (texel));
				if (claim == NULL)
				{
					claim = g_new (LrgTexelSample, 1);
					g_hash_table_insert (claims, GUINT_TO_POINTER (texel), claim);
				}
				claim->triangle = t;
				claim->u = (gfloat) u;
				claim->v = (gfloat) v;
			}
	}
	/* in texel order, so that a run does not depend on the hash table */
	for (i = 0; i < n; i++)
	{
		const LrgTexelSample *claim;

		if (distance[i] >= 1.0f)
			continue;
		claim = g_hash_table_lookup (claims, GUINT_TO_POINTER ((guint32) i));
		if (claim != NULL)
			add_sample (map, samples, (guint32) i, claim->triangle, claim->u, claim->v);
	}
}

LrgTexelMap *
_lrg_texel_map_new (const LrgMeshData  *mesh,
                    LrgMeshAttribute    target,
                    guint               width,
                    guint               height,
                    gboolean            wrap,
                    gboolean            first_only,
                    GError            **error)
{
	LrgTexelMap       *map;
	GArray            *samples;
	const gfloat      *uvs;
	const guint32     *indices;
	guint              n_triangles = lrg_mesh_data_get_n_triangles (mesh);
	guint              t;
	gdouble            visits = 0.0;
	gdouble            most = MIN (16.0 * width * height + SPARE_SAMPLES, MAX_SAMPLES);
	gboolean           ok = TRUE;

	uvs = target == LRG_MESH_ATTRIBUTE_UV2 ? lrg_mesh_data_get_uv2 (mesh, NULL)
	                                       : lrg_mesh_data_get_uvs (mesh, NULL);
	indices = lrg_mesh_data_get_indices (mesh, NULL);
	if (n_triangles == 0 || indices == NULL)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "The mesh has no triangles");
		return NULL;
	}
	if (uvs == NULL)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
		                     "The mesh has no texture coordinates (see lrg_mesh_data_unwrap())");
		return NULL;
	}

	map = g_new0 (LrgTexelMap, 1);
	map->width = width;
	map->height = height;
	map->first = g_new (guint32, (gsize) width * height);
	memset (map->first, 0xff, (gsize) width * height * sizeof (guint32));
	samples = g_array_new (FALSE, FALSE, sizeof (LrgTexelSample));

	for (t = 0; t < n_triangles && ok; t++)
	{
		UvTriangle tri;
		gdouble    lo_x;
		gdouble    hi_x;
		gdouble    lo_y;
		gdouble    hi_y;
		gint64     x0;
		gint64     x1;
		gint64     y0;
		gint64     y1;
		gint64     x;
		gint64     y;

		if (!uv_triangle (uvs, indices + (gsize) t * 3, width, height, &tri))
			continue;
		lo_x = MIN (tri.x[0], MIN (tri.x[1], tri.x[2]));
		hi_x = MAX (tri.x[0], MAX (tri.x[1], tri.x[2]));
		lo_y = MIN (tri.y[0], MIN (tri.y[1], tri.y[2]));
		hi_y = MAX (tri.y[0], MAX (tri.y[1], tri.y[2]));
		if (!wrap)
		{
			lo_x = MAX (lo_x, 0.0);
			lo_y = MAX (lo_y, 0.0);
			hi_x = MIN (hi_x, (gdouble) width);
			hi_y = MIN (hi_y, (gdouble) height);
			if (lo_x > hi_x || lo_y > hi_y)
				continue;
		}
		if (hi_x - lo_x > MAX_REPEAT * width || hi_y - lo_y > MAX_REPEAT * height ||
		    fabs (lo_x) > 1e15 || fabs (lo_y) > 1e15)
		{
			ok = FALSE;
			break;
		}
		/* before the work, not after: one triangle can be too much */
		visits += (hi_x - lo_x + 2.0) * (hi_y - lo_y + 2.0);
		if (visits > MAX_VISITS ||
		    (!first_only && samples->len + (wrap ? 0.5 * fabs (tri.area) : 0.0) > most))
		{
			ok = FALSE;
			break;
		}
		x0 = (gint64) floor (lo_x - 0.5);
		x1 = (gint64) ceil (hi_x - 0.5);
		y0 = (gint64) floor (lo_y - 0.5);
		y1 = (gint64) ceil (hi_y - 0.5);
		if (!wrap)
		{
			x0 = MAX (x0, 0);
			y0 = MAX (y0, 0);
			x1 = MIN (x1, (gint64) width - 1);
			y1 = MIN (y1, (gint64) height - 1);
		}
		for (y = y0; y <= y1; y++)
		{
			for (x = x0; x <= x1; x++)
			{
				gdouble px = x + 0.5 - tri.x[0];
				gdouble py = y + 0.5 - tri.y[0];
				gdouble u = (px * (tri.y[2] - tri.y[0]) - py * (tri.x[2] - tri.x[0])) / tri.area;
				gdouble v = (py * (tri.x[1] - tri.x[0]) - px * (tri.y[1] - tri.y[0])) / tri.area;
				guint32 texel;

				if (u < -1e-9 || v < -1e-9 || u + v > 1.0 + 1e-9)
					continue;
				texel = (guint32) (wrap_index (y, height) * width + wrap_index (x, width));
				if (!first_only || map->first[texel] == LRG_TEXEL_NONE)
					add_sample (map, samples, texel, t, u, v);
			}
		}
	}

	/*
	 * Texels a triangle only touches, slivers between texel centres among
	 * them: filtering reads those too.  When no centre inside a triangle
	 * claimed the texel, the nearest triangle gets it, at its nearest point.
	 */
	if (ok)
		add_touched (map, samples, uvs, indices, n_triangles, wrap);

	map->n_samples = samples->len;
	map->samples = (LrgTexelSample *) (gpointer) g_array_free (samples, FALSE);
	if (!ok)
	{
		_lrg_texel_map_free (map);
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		                     "The texture coordinates repeat the texture too often");
		return NULL;
	}
	return map;
}

void
_lrg_texel_map_free (LrgTexelMap *map)
{
	if (map == NULL)
		return;
	g_free (map->samples);
	g_free (map->first);
	g_free (map);
}

/* ==========================================================================
 * Gutter
 * ========================================================================== */

/* Takes over a neighbour's source when it is nearer. */
static void
relax (guint32 *source,
       guint    width,
       guint    height,
       gint64   x,
       gint64   y,
       gint     dx,
       gint     dy)
{
	gint64  nx = x + dx;
	gint64  ny = y + dy;
	gsize   at = (gsize) (y * width + x);
	guint32 other;
	gint64  ox;
	gint64  oy;
	gint64  cx;
	gint64  cy;

	if (nx < 0 || ny < 0 || nx >= width || ny >= height)
		return;
	other = source[ny * width + nx];
	if (other == LRG_TEXEL_NONE)
		return;
	if (source[at] == LRG_TEXEL_NONE)
	{
		source[at] = other;
		return;
	}
	ox = (gint64) (other % width) - x;
	oy = (gint64) (other / width) - y;
	cx = (gint64) (source[at] % width) - x;
	cy = (gint64) (source[at] / width) - y;
	if (ox * ox + oy * oy < cx * cx + cy * cy)
		source[at] = other;
}

LrgTexelCopy *
_lrg_texel_gutter (const guint8 *covered,
                   guint         width,
                   guint         height,
                   guint         padding,
                   gsize        *out_n)
{
	g_autofree guint32 *source = g_new (guint32, (gsize) width * height);
	GArray             *copies = g_array_new (FALSE, FALSE, sizeof (LrgTexelCopy));
	gsize               n = (gsize) width * height;
	gsize               i;
	gint64              x;
	gint64              y;

	for (i = 0; i < n; i++)
		source[i] = covered[i] ? (guint32) i : LRG_TEXEL_NONE;

	/* two sweeps that hand the nearest covered texel on (8SSEDT) */
	for (y = 0; y < height; y++)
	{
		for (x = 0; x < width; x++)
		{
			relax (source, width, height, x, y, -1, 0);
			relax (source, width, height, x, y, 0, -1);
			relax (source, width, height, x, y, -1, -1);
			relax (source, width, height, x, y, 1, -1);
		}
		for (x = (gint64) width - 1; x >= 0; x--)
			relax (source, width, height, x, y, 1, 0);
	}
	for (y = (gint64) height - 1; y >= 0; y--)
	{
		for (x = (gint64) width - 1; x >= 0; x--)
		{
			relax (source, width, height, x, y, 1, 0);
			relax (source, width, height, x, y, 0, 1);
			relax (source, width, height, x, y, 1, 1);
			relax (source, width, height, x, y, -1, 1);
		}
		for (x = 0; x < width; x++)
			relax (source, width, height, x, y, -1, 0);
	}

	for (i = 0; i < n; i++)
	{
		LrgTexelCopy copy;
		gint64       dx;
		gint64       dy;

		if (covered[i] || source[i] == LRG_TEXEL_NONE)
			continue;
		dx = (gint64) (source[i] % width) - (gint64) (i % width);
		dy = (gint64) (source[i] / width) - (gint64) (i / width);
		if (dx * dx + dy * dy > (gint64) padding * padding)
			continue;
		copy.texel = (guint32) i;
		copy.source = source[i];
		g_array_append_val (copies, copy);
	}
	*out_n = copies->len;
	return (LrgTexelCopy *) (gpointer) g_array_free (copies, FALSE);
}

/* ==========================================================================
 * Positions
 * ========================================================================== */

guint
_lrg_position_map (const gfloat *positions,
                   guint         n_vertices,
                   guint32      *out_map)
{
	g_autofree guint32 *table = NULL;
	g_autofree guint32 *keep = g_new (guint32, MAX (n_vertices, 1));
	gsize               size = 16;
	guint               n = 0;
	guint               i;

	while (size < (gsize) n_vertices * 2)
		size *= 2;
	table = g_new (guint32, size);
	memset (table, 0xff, size * sizeof (guint32));

	for (i = 0; i < n_vertices; i++)
	{
		const gfloat *p = positions + (gsize) i * 3;
		guint32       bits[3];
		gfloat        value[3];
		guint64       hash = 14695981039346656037u;
		gsize         slot;
		guint         c;

		for (c = 0; c < 3; c++)
			value[c] = p[c] + 0.0f;   /* -0 is 0 */
		memcpy (bits, value, sizeof bits);
		for (c = 0; c < 3; c++)
			hash = (hash ^ bits[c]) * 1099511628211u;
		hash ^= hash >> 29;
		for (slot = (gsize) hash & (size - 1); table[slot] != G_MAXUINT32; slot = (slot + 1) & (size - 1))
		{
			const gfloat *q = positions + (gsize) keep[table[slot]] * 3;

			if (p[0] == q[0] && p[1] == q[1] && p[2] == q[2])
				break;
		}
		if (table[slot] == G_MAXUINT32)
		{
			keep[n] = i;
			table[slot] = n++;
		}
		out_map[i] = table[slot];
	}
	return n;
}

/* ==========================================================================
 * Threads
 * ========================================================================== */

typedef struct
{
	gsize        n;
	gsize        grain;
	LrgRangeFunc func;
	gpointer     user_data;
	gint         next;       /* atomic: the next piece */
} ParallelJob;

static gpointer
parallel_worker (gpointer data)
{
	ParallelJob *job = (ParallelJob *) data;

	for (;;)
	{
		gsize first = (gsize) g_atomic_int_add (&job->next, 1) * job->grain;

		if (first >= job->n)
			return NULL;
		job->func (first, MIN (first + job->grain, job->n), job->user_data);
	}
}

void
_lrg_parallel_for (gsize        n,
                   gsize        grain,
                   guint        n_threads,
                   LrgRangeFunc func,
                   gpointer     user_data)
{
	GThread    *threads[64];
	ParallelJob job;
	guint       n_started = 0;
	guint       i;

	if (n == 0)
		return;
	job.n = n;
	/* few enough pieces to count in an int */
	job.grain = MAX (MAX (grain, 1), n / 1000000);
	job.func = func;
	job.user_data = user_data;
	job.next = 0;

	if (n_threads == 0)
		n_threads = g_get_num_processors ();
	n_threads = MIN (n_threads, G_N_ELEMENTS (threads));
	n_threads = (guint) MIN ((gsize) n_threads, (n + job.grain - 1) / job.grain);
	for (i = 1; i < n_threads; i++)
	{
		GThread *thread = g_thread_try_new ("lrg-mesh-tool", parallel_worker, &job, NULL);

		if (thread == NULL)
			break;
		threads[n_started++] = thread;
	}
	parallel_worker (&job);
	for (i = 0; i < n_started; i++)
		g_thread_join (threads[i]);
}
