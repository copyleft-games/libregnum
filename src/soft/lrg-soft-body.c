/* lrg-soft-body.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftBody: a cage of cubes for a closed mesh, and what one can do with it.  How it
 * moves is in lrg-soft-cage.c.
 */

#include "config.h"

#include <gio/gio.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-soft-private.h"

#define MOST_CELLS  (32768u)
#define MOST_FRAMES (4096u)
#define SLACKENS    (0.1)           /* s, and */
#define TIGHTENS    (2.0)           /* s, a guess */
#define LIMP        (300.0)         /* Pa: film that lies in folds, a guess */
#define RAYS        (4u)            /* across a cube each way */

G_DEFINE_FINAL_TYPE (LrgSoftBody, lrg_soft_body, LRG_TYPE_SOFT_THING)

/* ==== the mesh ==== */

typedef struct
{
	const gfloat  *points;
	guint          n_points;
	const guint32 *triangles;
	guint          n_triangles;
} Mesh;

static guint
hash_place (gconstpointer key)
{
	const guint32 *p = key;

	return (p[0] * 73856093u) ^ (p[1] * 19349663u) ^ (p[2] * 83492791u);
}

static gboolean
same_place (gconstpointer a,
            gconstpointer b)
{
	return memcmp (a, b, 3 * sizeof (gfloat)) == 0;
}

static guint
hash_edge (gconstpointer key)
{
	const guint64 v = *(const guint64 *) key;

	return (guint) (v ^ (v >> 29)) * 2654435761u;
}

/* every edge has one triangle on each side; corners at one place count as one */
static gboolean
is_closed (const Mesh *mesh)
{
	g_autoptr(GHashTable) places = g_hash_table_new (hash_place, same_place);
	g_autoptr(GHashTable) edges = g_hash_table_new_full (hash_edge, g_int64_equal, g_free, NULL);
	g_autofree guint     *same = g_new (guint, mesh->n_points);
	g_autofree gfloat    *clean = g_new (gfloat, 3 * mesh->n_points);
	GHashTableIter        iter;
	gpointer              key, value;
	guint                 i, k;

	for (i = 0; i < 3 * mesh->n_points; i++)
		clean[i] = mesh->points[i] + 0.0f;          /* no -0 */
	for (i = 0; i < mesh->n_points; i++)
	{
		gpointer first = g_hash_table_lookup (places, clean + 3 * i);

		if (first == NULL)
			g_hash_table_insert (places, clean + 3 * i, GUINT_TO_POINTER (i + 1u));
		same[i] = first != NULL ? GPOINTER_TO_UINT (first) - 1u : i;
	}
	for (i = 0; i < mesh->n_triangles; i++)
		for (k = 0; k < 3; k++)
		{
			const guint a = same[mesh->triangles[3 * i + k]], b = same[mesh->triangles[3 * i + (k + 1u) % 3u]];
			guint64    *edge;
			gint        sum;

			if (a == b)
				continue;
			edge = g_new (guint64, 1);
			*edge = ((guint64) MIN (a, b) << 32) | MAX (a, b);
			sum = GPOINTER_TO_INT (g_hash_table_lookup (edges, edge)) + (a < b ? 1 : -1);
			g_hash_table_replace (edges, edge, GINT_TO_POINTER (sum));
		}
	g_hash_table_iter_init (&iter, edges);
	while (g_hash_table_iter_next (&iter, &key, &value))
		if (GPOINTER_TO_INT (value) != 0)
			return FALSE;
	return g_hash_table_size (edges) > 0;
}

static gint
compare_numbers (gconstpointer a,
                 gconstpointer b)
{
	const gdouble x = *(const gdouble *) a, y = *(const gdouble *) b;

	return x < y ? -1 : x > y;
}

/* where a line upwards goes in and out of the mesh */
static void
find_crossings (const Mesh *mesh,
                gdouble     x,
                gdouble     y,
                GArray     *out)
{
	guint i;

	g_array_set_size (out, 0);
	for (i = 0; i < mesh->n_triangles; i++)
	{
		const gfloat *a = mesh->points + 3 * mesh->triangles[3 * i];
		const gfloat *b = mesh->points + 3 * mesh->triangles[3 * i + 1];
		const gfloat *c = mesh->points + 3 * mesh->triangles[3 * i + 2];
		const gdouble u = (b[0] - x) * (c[1] - y) - (b[1] - y) * (c[0] - x);
		const gdouble v = (c[0] - x) * (a[1] - y) - (c[1] - y) * (a[0] - x);
		const gdouble w = (a[0] - x) * (b[1] - y) - (a[1] - y) * (b[0] - x);
		const gdouble sum = u + v + w;
		gdouble       z;

		if ((u >= 0.0) != (v >= 0.0) || (v >= 0.0) != (w >= 0.0) || sum == 0.0)
			continue;
		z = (u * a[2] + v * b[2] + w * c[2]) / sum;
		g_array_append_val (out, z);
	}
	g_array_sort (out, compare_numbers);
}

static gdouble
find_distance (const gdouble *p,
               const gfloat  *a,
               const gfloat  *b,
               const gfloat  *c)
{
	const gdouble ab[3] = { (gdouble) b[0] - a[0], (gdouble) b[1] - a[1], (gdouble) b[2] - a[2] };
	const gdouble ac[3] = { (gdouble) c[0] - a[0], (gdouble) c[1] - a[1], (gdouble) c[2] - a[2] };
	const gdouble ap[3] = { p[0] - a[0], p[1] - a[1], p[2] - a[2] };
	const gdouble aa = soft_dot (ab, ab), bb = soft_dot (ac, ac), ab_ac = soft_dot (ab, ac);
	const gdouble d1 = soft_dot (ab, ap), d2 = soft_dot (ac, ap);
	const gdouble whole = aa * bb - ab_ac * ab_ac;
	gdouble       best = G_MAXDOUBLE;
	guint         i, k;

	if (whole > 0.0)
	{
		const gdouble s = (bb * d1 - ab_ac * d2) / whole, t = (aa * d2 - ab_ac * d1) / whole;

		if (s >= 0.0 && t >= 0.0 && s + t <= 1.0)
		{
			gdouble off[3];

			for (k = 0; k < 3; k++)
				off[k] = ap[k] - s * ab[k] - t * ac[k];
			return soft_length (off);
		}
	}
	for (i = 0; i < 3; i++)
	{
		const gfloat *from = i == 0 ? a : i == 1 ? b : c, *to = i == 0 ? b : i == 1 ? c : a;
		gdouble       way[3], off[3], t;

		for (k = 0; k < 3; k++)
		{
			way[k] = (gdouble) to[k] - from[k];
			off[k] = p[k] - from[k];
		}
		t = soft_dot (way, way) > 0.0 ? CLAMP (soft_dot (off, way) / soft_dot (way, way), 0.0, 1.0) : 0.0;
		for (k = 0; k < 3; k++)
			off[k] -= t * way[k];
		best = MIN (best, soft_length (off));
	}
	return best;
}

/* ==== the cage ==== */

/* how much of each cube is within the mesh */
static void
fill_cubes (LrgSoftBody   *self,
            const Mesh    *mesh,
            const gdouble *low,
            gdouble       *out)
{
	g_autoptr(GArray) crossings = g_array_new (FALSE, FALSE, sizeof (gdouble));
	const gdouble     s = self->size;
	gint              x, y, z;
	guint             i;

	for (y = 0; y < self->cage[1] * (gint) RAYS; y++)
		for (x = 0; x < self->cage[0] * (gint) RAYS; x++)
		{
			/* a little off the middle, so as to miss edges */
			find_crossings (mesh, low[0] + s * (x + 0.5031) / RAYS, low[1] + s * (y + 0.4957) / RAYS, crossings);
			for (i = 0; i + 1u < crossings->len; i += 2)
			{
				const gdouble from = (g_array_index (crossings, gdouble, i) - low[2]) / s, to = (g_array_index (crossings, gdouble, i + 1u) - low[2]) / s;

				for (z = MAX ((gint) from, 0); z < self->cage[2] && z < to; z++)
					out[x / (gint) RAYS + self->cage[0] * (y / (gint) RAYS + self->cage[1] * z)] += (MIN (to, z + 1.0) - MAX (from, (gdouble) z)) / (RAYS * RAYS);
			}
		}
}

static void
make_inside (LrgSoftBody   *self,
             const Mesh    *mesh,
             const gdouble *low)
{
	g_autoptr(GArray) crossings = g_array_new (FALSE, FALSE, sizeof (gdouble));
	const gdouble     far = 2.5 * self->size;
	gint              per = 2;
	gint              x, y, z;
	guint             i, k;

	/* Twice for each cube, and as often as every 3.4 cm: between two samples an edge is cut off,
	 * and the edge of a mattress came through its blanket. */
	while (per < 8 && self->size / per > 0.0341 && (per + 1.0) * self->cage[0] * (per + 1.0) * self->cage[1] * (per + 1.0) * self->cage[2] < 3e5)
		per++;
	self->grain = self->size / per;
	for (k = 0; k < 3; k++)
	{
		self->room[k] = per * self->cage[k] + 2 * per + 1;
		self->origin[k] = low[k] - per * self->grain;
	}
	self->inside = g_new (gfloat, (gsize) self->room[0] * self->room[1] * self->room[2]);
	for (i = 0; i < (guint) (self->room[0] * self->room[1] * self->room[2]); i++)
		self->inside[i] = (gfloat) far;
	for (i = 0; i < mesh->n_triangles; i++)
	{
		const gfloat *t[3];
		gdouble       box[2][3];
		gint          from[3], to[3];

		for (k = 0; k < 3; k++)
			t[k] = mesh->points + 3 * mesh->triangles[3 * i + k];
		for (k = 0; k < 3; k++)
		{
			box[0][k] = MIN (t[0][k], MIN (t[1][k], t[2][k]));
			box[1][k] = MAX (t[0][k], MAX (t[1][k], t[2][k]));
			from[k] = MAX ((gint) floor ((MIN (t[0][k], MIN (t[1][k], t[2][k])) - far - self->origin[k]) / self->grain), 0);
			to[k] = MIN ((gint) ceil ((MAX (t[0][k], MAX (t[1][k], t[2][k])) + far - self->origin[k]) / self->grain), self->room[k] - 1);
		}
		for (z = from[2]; z <= to[2]; z++)
			for (y = from[1]; y <= to[1]; y++)
				for (x = from[0]; x <= to[0]; x++)
				{
					const gdouble p[3] = { self->origin[0] + x * self->grain, self->origin[1] + y * self->grain, self->origin[2] + z * self->grain };
					gfloat       *value = &self->inside[x + self->room[0] * (y + self->room[1] * z)];
					gdouble       least = 0.0;

					/* most are farther than what is known already, by the box around them alone */
					for (k = 0; k < 3; k++)
					{
						const gdouble off = MAX (MAX (box[0][k] - p[k], p[k] - box[1][k]), 0.0);

						least += off * off;
					}
					if (least > (gdouble) *value * *value * (1.0 + 1e-6))
						continue;
					*value = MIN (*value, (gfloat) find_distance (p, t[0], t[1], t[2]));
				}
	}
	for (y = 0; y < self->room[1]; y++)
		for (x = 0; x < self->room[0]; x++)
		{
			find_crossings (mesh, self->origin[0] + (x + 0.0031) * self->grain, self->origin[1] + (y - 0.0043) * self->grain, crossings);
			for (z = 0; z < self->room[2]; z++)
			{
				const gdouble at = self->origin[2] + z * self->grain;
				guint         before = 0;

				while (before < crossings->len && g_array_index (crossings, gdouble, before) < at)
					before++;
				if ((before & 1u) == 0)
					self->inside[x + self->room[0] * (y + self->room[1] * z)] *= -1.0f;
			}
		}
}

/* the cell for a place, and its shares of the corners; of cubes that are none the nearest */
static guint
find_cell (const LrgSoftBody *self,
           const gdouble     *low,
           const gdouble     *p,
           gfloat            *out_shares)
{
	gint    at[3];
	gint    best = -1;
	gdouble nearest = G_MAXDOUBLE;
	gdouble t[3];
	gint    x, y, z, reach;
	guint   c, k;

	for (k = 0; k < 3; k++)
		at[k] = CLAMP ((gint) floor ((p[k] - low[k]) / self->size), 0, self->cage[k] - 1);
	for (reach = 0; best < 0; reach++)
		for (z = MAX (at[2] - reach, 0); z <= MIN (at[2] + reach, self->cage[2] - 1); z++)
			for (y = MAX (at[1] - reach, 0); y <= MIN (at[1] + reach, self->cage[1] - 1); y++)
				for (x = MAX (at[0] - reach, 0); x <= MIN (at[0] + reach, self->cage[0] - 1); x++)
				{
					const gint    cell = self->cell_at[x + self->cage[0] * (y + self->cage[1] * z)];
					const gdouble off[3] = { p[0] - low[0] - self->size * (x + 0.5), p[1] - low[1] - self->size * (y + 0.5), p[2] - low[2] - self->size * (z + 0.5) };

					if (cell >= 0 && soft_dot (off, off) < nearest)
					{
						nearest = soft_dot (off, off);
						best = cell;
					}
				}
	for (k = 0; k < 3; k++)
		t[k] = (p[k] - self->rest[3 * self->cells[8 * best] + k]) / self->size;
	for (c = 0; c < 8; c++)
		out_shares[c] = (gfloat) (((c & 1u) != 0 ? t[0] : 1.0 - t[0]) * ((c & 2u) != 0 ? t[1] : 1.0 - t[1]) * ((c & 4u) != 0 ? t[2] : 1.0 - t[2]));
	return (guint) best;
}

guint
_lrg_soft_body_find_cell (const LrgSoftBody *self,
                          const gdouble     *p,
                          gfloat            *out_shares)
{
	return find_cell (self, self->low_rest, p, out_shares);
}

typedef struct
{
	gdouble place[3];
	gdouble out;          /* how good it is; below 0: none */
} Sample;

/* places on the mesh, somewhat closer than the corners of the cage: of those near each
 * other that which is furthest out, so that corners and edges have theirs */
static void
spread_skin (LrgSoftBody   *self,
             const Mesh    *mesh,
             const gdouble *low,
             const gdouble *high,
             gdouble        apart_by,
             guint         *out_n,
             guint        **out_cell,
             gfloat       **out_shares)
{
	/* so that they lie the same from both sides, or something round would jump aside */
	const gint          n[3] = { (gint) ceil ((high[0] - low[0]) / (apart_by) - 1e-3) + 1, (gint) ceil ((high[1] - low[1]) / (apart_by) - 1e-3) + 1,
		                         (gint) ceil ((high[2] - low[2]) / (apart_by) - 1e-3) + 1 };
	const gdouble       apart[3] = { (high[0] - low[0]) / (n[0] - 1), (high[1] - low[1]) / (n[1] - 1), (high[2] - low[2]) / (n[2] - 1) };
	g_autofree Sample  *samples = g_new (Sample, (gsize) n[0] * n[1] * n[2]);
	guint               i, k;
	gint                a, b;

	for (i = 0; i < (guint) (n[0] * n[1] * n[2]); i++)
		samples[i].out = -1.0;
	for (i = 0; i < mesh->n_triangles; i++)
	{
		const gfloat *t[3];
		gdouble       longest = 0.0;
		gint          parts;

		for (k = 0; k < 3; k++)
			t[k] = mesh->points + 3 * mesh->triangles[3 * i + k];
		for (k = 0; k < 3; k++)
			longest = MAX (longest, sqrt (lrg_det_square (t[k][0] - t[(k + 1u) % 3u][0]) + lrg_det_square (t[k][1] - t[(k + 1u) % 3u][1]) + lrg_det_square (t[k][2] - t[(k + 1u) % 3u][2])));
		parts = CLAMP ((gint) ceil (longest / (0.4 * apart_by)), 1, 400);
		for (a = 0; a <= parts; a++)
			for (b = 0; b <= parts - a; b++)
			{
				const gdouble u = (gdouble) a / parts, v = (gdouble) b / parts;
				gdouble       p[3], off[3], beside[3], score;
				gint          at[3];
				Sample       *sample;

				for (k = 0; k < 3; k++)
				{
					p[k] = (1.0 - u - v) * t[0][k] + u * t[1][k] + v * t[2][k];
					off[k] = p[k] - 0.5 * (low[k] + high[k]);
					at[k] = CLAMP ((gint) floor ((p[k] - low[k]) / apart[k] + 0.5), 0, n[k] - 1);
					beside[k] = p[k] - low[k] - apart[k] * at[k];
				}
				sample = &samples[at[0] + n[0] * (at[1] + n[1] * at[2])];
				/* of places as far out, as on a ball, that in the middle of the square */
				score = soft_length (off) + 0.3 * (apart_by - soft_length (beside));
				if (score > sample->out + 1e-6 * self->size)
				{
					memcpy (sample->place, p, sizeof p);
					sample->out = score;
				}
			}
	}
	*out_n = 0;
	for (i = 0; i < (guint) (n[0] * n[1] * n[2]); i++)
		*out_n += samples[i].out >= 0.0;
	*out_cell = g_new (guint, *out_n);
	*out_shares = g_new (gfloat, 8 * *out_n);
	*out_n = 0;
	for (i = 0; i < (guint) (n[0] * n[1] * n[2]); i++)
		if (samples[i].out >= 0.0)
		{
			(*out_cell)[*out_n] = find_cell (self, low, samples[i].place, *out_shares + 8 * *out_n);
			(*out_n)++;
		}
}

/* which way the skin looks at its places */
static gfloat *
find_ways_out (LrgSoftBody  *self,
               guint         n,
               const guint  *cell,
               const gfloat *shares)
{
	gfloat *way = g_new (gfloat, 3 * n);
	guint   i, c, k;

	for (i = 0; i < n; i++)
	{
		gdouble p[3] = { 0.0, 0.0, 0.0 };

		for (c = 0; c < 8; c++)
			for (k = 0; k < 3; k++)
				p[k] += shares[8 * i + c] * self->rest[3 * self->cells[8 * cell[i] + c] + k];
		_lrg_soft_body_find_way_out (self, p, way + 3 * i);
	}
	return way;
}

const SoftSkin *
_lrg_soft_body_get_fine_skin (LrgSoftBody *self,
                              gdouble      radius)
{
	/* between four of them something round is in by a tenth of its radius at the most */
	const guint        level = radius >= 2.5 * self->size ? 0u : radius >= 0.75 * self->size ? 1u : 2u;
	g_autofree gfloat *points = NULL;
	g_autofree guint  *cell = NULL;
	g_autofree gfloat *shares = NULL;
	SoftSkin          *skin;
	Mesh               mesh;
	guint              i, c, k;

	if (level == 0)
		return NULL;
	if (self->fine[level - 1u] != NULL)
		return self->fine[level - 1u];
	points = g_new0 (gfloat, 3 * self->n_vertices);
	for (i = 0; i < self->n_vertices; i++)
		for (c = 0; c < 8; c++)
			for (k = 0; k < 3; k++)
				points[3 * i + k] += self->shares[8 * i + c] * (gfloat) self->rest[3 * self->cells[8 * self->in_cell[i] + c] + k];
	mesh.points = points;
	mesh.n_points = self->n_vertices;
	mesh.triangles = self->triangles;
	mesh.n_triangles = self->n_triangles;
	skin = self->fine[level - 1u] = g_new0 (SoftSkin, 1);
	skin->part = level == 1u ? 0.25 : 0.0625;
	spread_skin (self, &mesh, self->mesh_low, self->mesh_high, (level == 1u ? 0.3 : 0.15) * self->size, &skin->n, &cell, &shares);
	/* those of a cube beside each other */
	skin->first = g_new0 (guint, self->n_cells + 2u);
	skin->cell = g_new (guint, MAX (skin->n, 1u));
	skin->shares = g_new (gfloat, 8 * MAX (skin->n, 1u));
	for (i = 0; i < skin->n; i++)
		skin->first[cell[i] + 2u]++;
	for (c = 0; c < self->n_cells; c++)
		skin->first[c + 2u] += skin->first[c + 1u];
	for (i = 0; i < skin->n; i++)
	{
		const guint at = skin->first[cell[i] + 1u]++;

		skin->cell[at] = cell[i];
		memcpy (skin->shares + 8 * at, shares + 8 * i, 8 * sizeof (gfloat));
	}
	skin->way = find_ways_out (self, skin->n, skin->cell, skin->shares);
	if (self->ways != NULL)
		_lrg_soft_body_mark_fine (self);
	return skin;
}


static void
set_error (GError      **error,
           const gchar  *why)
{
	g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, why);
}

/* what share of each cube is skin */
static void
spread_shell (const LrgSoftBody *self,
              gfloat            *out)
{
	g_autofree gdouble *points = g_new (gdouble, 3 * self->n_vertices);
	guint               i, c, k;

	memset (out, 0, self->n_cells * sizeof *out);
	for (i = 0; i < self->n_vertices; i++)
		for (k = 0; k < 3; k++)
		{
			points[3 * i + k] = 0.0;
			for (c = 0; c < 8; c++)
				points[3 * i + k] += self->shares[8 * i + c] * self->rest[3 * self->cells[8 * self->in_cell[i] + c] + k];
		}
	for (i = 0; i < self->n_triangles; i++)
	{
		const guint *t = self->triangles + 3 * i;
		gdouble      a[3], b[3], n[3];
		gint         parts, p, q;

		for (k = 0; k < 3; k++)
		{
			a[k] = points[3 * t[1] + k] - points[3 * t[0] + k];
			b[k] = points[3 * t[2] + k] - points[3 * t[0] + k];
		}
		soft_cross (a, b, n);
		parts = CLAMP ((gint) ceil (MAX (soft_length (a), soft_length (b)) / (0.25 * self->size)), 1, 200);
		for (p = 0; p < parts; p++)
			for (q = 0; q < parts; q++)
			{
				const gdouble u0 = (p + 0.5) / parts, v0 = (q + 0.5) / parts;
				const gdouble u = u0 + v0 > 1.0 ? 1.0 - u0 : u0, v = u0 + v0 > 1.0 ? 1.0 - v0 : v0;
				gdouble       at[3];
				gfloat        shares[8];

				for (k = 0; k < 3; k++)
					at[k] = points[3 * t[0] + k] + u * a[k] + v * b[k];
				c = find_cell (self, self->low_rest, at, shares);
				out[c] += (gfloat) (0.5 * soft_length (n) * self->shell / (parts * parts) / lrg_det_cube (self->size));
			}
	}
}

/* what fills it: all of it, or a skin */
static void
set_fill (LrgSoftBody *self)
{
	guint c;

	/* what is in a cover says it itself */
	if (self->stuffed != NULL)
		return;
	if (self->shell <= 0.0)
	{
		for (c = 0; c < self->n_cells; c++)
			self->fill[c] = MAX (self->solid[c], 0.02f);
		return;
	}
	spread_shell (self, self->fill);
	/* cubes with nothing but gas still have to hang together a little */
	for (c = 0; c < self->n_cells; c++)
		self->fill[c] = CLAMP (self->fill[c], 1e-3f, 1.0f);
}

LrgSoftBody *
lrg_soft_body_new (const LrgStuff *stuff,
                   const gfloat   *points,
                   guint           n_floats,
                   const guint32  *triangles,
                   guint           n_indices,
                   gdouble         cell,
                   GError        **error)
{
	g_autoptr(LrgSoftBody) self = NULL;
	g_autofree gdouble    *fill = NULL;
	g_autofree gint       *corner_at = NULL;
	const Mesh             mesh = { points, n_floats / 3u, triangles, n_indices / 3u };
	gdouble                low[3], high[3];
	gdouble                longest = 0.0;
	gdouble                cubes = 1.0;
	guint                  i, c, k;
	gint                   x, y, z;

	g_return_val_if_fail (stuff != NULL && points != NULL && triangles != NULL, NULL);
	if (mesh.n_points < 4 || mesh.n_triangles < 4 || n_floats % 3u != 0 || n_indices % 3u != 0)
	{
		set_error (error, "a soft body needs a mesh with an inside");
		return NULL;
	}
	for (i = 0; i < n_floats; i++)
		if (!isfinite (points[i]))
		{
			set_error (error, "a corner of the mesh is nowhere");
			return NULL;
		}
	for (i = 0; i < n_indices; i++)
		if (triangles[i] >= mesh.n_points)
		{
			set_error (error, "a triangle has a corner that is not there");
			return NULL;
		}
	if (!is_closed (&mesh))
	{
		set_error (error, "the mesh of a soft body has to be closed: an edge has a triangle on one side only");
		return NULL;
	}
	for (k = 0; k < 3; k++)
	{
		low[k] = G_MAXDOUBLE;
		high[k] = -G_MAXDOUBLE;
		for (i = 0; i < mesh.n_points; i++)
		{
			low[k] = MIN (low[k], points[3 * i + k]);
			high[k] = MAX (high[k], points[3 * i + k]);
		}
		longest = MAX (longest, high[k] - low[k]);
	}
	if (!(cell > 0.0) || !isfinite (cell))
		cell = longest / 6.0;
	if (!(cell > 0.0))
	{
		set_error (error, "a soft body has to have a size");
		return NULL;
	}
	self = g_object_new (LRG_TYPE_SOFT_BODY, NULL);
	/* whole cubes along the longest side */
	self->size = longest / MAX (floor (longest / cell + 0.5), 1.0);
	for (k = 0; k < 3; k++)
	{
		self->cage[k] = MAX ((gint) ceil ((high[k] - low[k]) / self->size - 1e-3), 1);
		cubes *= self->cage[k];
		/* in the middle of its cage */
		self->low_rest[k] = 0.5 * (low[k] + high[k] - self->size * self->cage[k]);
	}
	if (cubes > MOST_CELLS)
	{
		set_error (error, "a cage of more than 32768 cubes: make the cell larger");
		return NULL;
	}
	fill = g_new0 (gdouble, (gsize) cubes);
	fill_cubes (self, &mesh, self->low_rest, fill);
	self->cell_at = g_new (gint, (gsize) cubes);
	corner_at = g_new (gint, (gsize) (self->cage[0] + 1) * (self->cage[1] + 1) * (self->cage[2] + 1));
	for (i = 0; i < (guint) ((self->cage[0] + 1) * (self->cage[1] + 1) * (self->cage[2] + 1)); i++)
		corner_at[i] = -1;
	for (i = 0; i < (guint) cubes; i++)
		self->cell_at[i] = fill[i] > 1e-3 ? (gint) self->n_cells++ : -1;
	if (self->n_cells == 0)
	{
		set_error (error, "the mesh of a soft body has no inside, or is inside out");
		return NULL;
	}
	self->cells = g_new (guint, 8 * self->n_cells);
	self->solid = g_new (gfloat, self->n_cells);
	self->fill = g_new0 (gfloat, self->n_cells);
	self->rest = g_new (gdouble, 24 * self->n_cells);
	for (z = 0; z < self->cage[2]; z++)
		for (y = 0; y < self->cage[1]; y++)
			for (x = 0; x < self->cage[0]; x++)
			{
				const guint at = (guint) (x + self->cage[0] * (y + self->cage[1] * z));

				if (self->cell_at[at] < 0)
					continue;
				self->solid[self->cell_at[at]] = (gfloat) MIN (fill[at], 1.0);
				for (c = 0; c < 8; c++)
				{
					const gint p[3] = { x + (gint) (c & 1u), y + (gint) (c >> 1 & 1u), z + (gint) (c >> 2 & 1u) };
					gint      *corner = &corner_at[p[0] + (self->cage[0] + 1) * (p[1] + (self->cage[1] + 1) * p[2])];

					if (*corner < 0)
					{
						*corner = (gint) self->n;
						for (k = 0; k < 3; k++)
							self->rest[3 * self->n + k] = self->low_rest[k] + self->size * p[k];
						self->n++;
					}
					self->cells[8 * self->cell_at[at] + c] = (guint) *corner;
				}
			}
	self->x = g_memdup2 (self->rest, 3 * self->n * sizeof (gdouble));
	self->x1 = g_memdup2 (self->rest, 3 * self->n * sizeof (gdouble));
	self->xs = g_new0 (gdouble, 3 * self->n);
	self->v = g_new0 (gdouble, 3 * self->n);
	self->v1 = g_new0 (gdouble, 3 * self->n);
	self->vh = g_new0 (gdouble, 3 * self->n);
	self->still = g_new0 (gdouble, 3 * self->n);
	self->g = g_new0 (gdouble, 3 * self->n);
	self->gas_way = g_new0 (gdouble, 3 * self->n);
	self->block = g_new0 (gdouble, 9 * self->n);
	self->mass = g_new0 (gdouble, self->n);
	self->held = g_new (guint, self->n);
	self->held_at = g_new0 (gdouble, 3 * self->n);
	for (i = 0; i < self->n; i++)
		self->held[i] = SOFT_NO_FRAME;
	self->turn = g_new0 (gdouble, 4 * self->n_cells);
	self->matrix = g_new0 (gfloat, 9 * self->n_cells);
	for (c = 0; c < self->n_cells; c++)
		self->turn[4 * c + 3] = self->matrix[9 * c] = self->matrix[9 * c + 4] = self->matrix[9 * c + 8] = 1.0f;
	self->strained = g_new0 (gfloat, 24 * self->n_cells);
	self->strained1 = g_new0 (gfloat, 24 * self->n_cells);
	self->swell = g_new0 (gfloat, 24 * self->n_cells);
	self->set = g_new0 (gdouble, 6 * self->n_cells);
	self->firm = g_new0 (gfloat, self->n_cells);
	self->was_even = g_new0 (gdouble, self->n_cells);
	self->boxes = g_new0 (gfloat, 6 * self->n_cells);
	/* the mesh in it */
	self->n_vertices = mesh.n_points;
	self->n_triangles = mesh.n_triangles;
	self->triangles = g_memdup2 (triangles, n_indices * sizeof *triangles);
	self->in_cell = g_new (guint, self->n_vertices);
	self->shares = g_new (gfloat, 8 * self->n_vertices);
	self->out_x = g_new0 (gfloat, 3 * self->n_vertices);
	self->out_v = g_new0 (gfloat, 3 * self->n_vertices);
	self->out_n = g_new0 (gfloat, 3 * self->n_vertices);
	for (i = 0; i < self->n_vertices; i++)
	{
		const gdouble p[3] = { points[3 * i], points[3 * i + 1], points[3 * i + 2] };

		self->in_cell[i] = find_cell (self, self->low_rest, p, self->shares + 8 * i);
	}
	memcpy (self->mesh_low, low, sizeof self->mesh_low);
	memcpy (self->mesh_high, high, sizeof self->mesh_high);
	spread_skin (self, &mesh, low, high, 0.6 * self->size, &self->n_skin, &self->skin_cell, &self->skin_shares);
	make_inside (self, &mesh, self->low_rest);
	self->skin_way = find_ways_out (self, self->n_skin, self->skin_cell, self->skin_shares);
	self->volume = _lrg_soft_body_measure_volume (self);
	self->gas = 1.0;
	_lrg_soft_thing_look (LRG_SOFT_THING (self))->stuff = lrg_stuff_copy (stuff);
	_lrg_soft_read_numbers (stuff, &self->numbers);
	set_fill (self);
	_lrg_soft_body_refresh (self);
	return g_steal_pointer (&self);
}

LrgSoftBody *
lrg_soft_body_new_box (const LrgStuff *stuff,
                       const gfloat   *half,
                       gdouble         cell)
{
	g_autoptr(GArray) points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) triangles = g_array_new (FALSE, FALSE, sizeof (guint32));
	gdouble           longest;
	guint             side, k;

	g_return_val_if_fail (stuff != NULL && half != NULL, NULL);
	for (k = 0; k < 3; k++)
		if (!(half[k] > 0.0f) || !isfinite (half[k]))
			return NULL;
	longest = 2.0 * MAX (half[0], MAX (half[1], half[2]));
	if (!(cell > 0.0) || !isfinite (cell))
		cell = longest / 6.0;
	for (side = 0; side < 6; side++)
	{
		const guint a = side / 2u, b = (a + 1u) % 3u, c = (a + 2u) % 3u;
		const guint nb = CLAMP ((guint) ceil (2.0 * half[b] / cell - 1e-3), 1u, 64u), nc = CLAMP ((guint) ceil (2.0 * half[c] / cell - 1e-3), 1u, 64u);
		const guint first = points->len / 3u;
		guint       i, j;

		for (j = 0; j <= nc; j++)
			for (i = 0; i <= nb; i++)
			{
				gfloat p[3];

				p[a] = side % 2u == 0 ? -half[a] : half[a];
				/* the same number from both sides of an edge */
				p[b] = i == 0 ? -half[b] : i == nb ? half[b] : half[b] * (2.0f * (gfloat) i / (gfloat) nb - 1.0f);
				p[c] = j == 0 ? -half[c] : j == nc ? half[c] : half[c] * (2.0f * (gfloat) j / (gfloat) nc - 1.0f);
				g_array_append_vals (points, p, 3);
			}
		for (j = 0; j < nc; j++)
			for (i = 0; i < nb; i++)
			{
				const guint32 p = first + i + (nb + 1u) * j;
				const guint32 one[6] = { p, p + 1u, p + nb + 2u, p, p + nb + 2u, p + nb + 1u };
				const guint32 other[6] = { p, p + nb + 2u, p + 1u, p, p + nb + 1u, p + nb + 2u };

				g_array_append_vals (triangles, side % 2u == 1u ? one : other, 6);
			}
	}
	return lrg_soft_body_new (stuff, (const gfloat *) points->data, points->len, (const guint32 *) triangles->data, triangles->len, cell, NULL);
}

LrgSoftBody *
lrg_soft_body_new_ball (const LrgStuff *stuff,
                        gdouble         radius,
                        gdouble         cell)
{
	g_autoptr(GArray) points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) triangles = g_array_new (FALSE, FALSE, sizeof (guint32));
	guint             parts, side, i, j;

	g_return_val_if_fail (stuff != NULL, NULL);
	if (!(radius > 0.0) || !isfinite (radius))
		return NULL;
	if (!(cell > 0.0) || !isfinite (cell))
		cell = radius / 3.0;
	parts = CLAMP ((guint) ceil (2.0 * radius / cell), 6u, 40u);
	/* a cube blown up to a ball: its triangles are of one size, nearly */
	for (side = 0; side < 6; side++)
	{
		const guint   a = side / 2u, b = (a + 1u) % 3u, c = (a + 2u) % 3u;
		const guint32 first = points->len / 3u;

		for (j = 0; j <= parts; j++)
			for (i = 0; i <= parts; i++)
			{
				const gdouble u = lrg_det_tan (0.25 * G_PI * (2.0 * i / parts - 1.0)), v = lrg_det_tan (0.25 * G_PI * (2.0 * j / parts - 1.0));
				gdouble       p[3];
				gfloat        out[3];

				p[a] = side % 2u == 0 ? -1.0 : 1.0;
				p[b] = i == 0 ? -1.0 : i == parts ? 1.0 : u;
				p[c] = j == 0 ? -1.0 : j == parts ? 1.0 : v;
				out[0] = (gfloat) (radius * p[0] / soft_length (p));
				out[1] = (gfloat) (radius * p[1] / soft_length (p));
				out[2] = (gfloat) (radius * p[2] / soft_length (p));
				g_array_append_vals (points, out, 3);
			}
		for (j = 0; j < parts; j++)
			for (i = 0; i < parts; i++)
			{
				const guint32 p = first + i + (parts + 1u) * j;
				const guint32 one[6] = { p, p + 1u, p + parts + 2u, p, p + parts + 2u, p + parts + 1u };
				const guint32 other[6] = { p, p + parts + 2u, p + 1u, p, p + parts + 1u, p + parts + 2u };

				g_array_append_vals (triangles, side % 2u == 1u ? one : other, 6);
			}
	}
	return lrg_soft_body_new (stuff, (const gfloat *) points->data, points->len, (const guint32 *) triangles->data, triangles->len, cell, NULL);
}

LrgSoftBody *
lrg_soft_body_new_pillow (const LrgStuff *stuff,
                          const gfloat   *half,
                          gdouble         cell)
{
	g_autoptr(GArray) points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) triangles = g_array_new (FALSE, FALSE, sizeof (guint32));
	guint             n[2], side, i, j, k;

	g_return_val_if_fail (stuff != NULL && half != NULL, NULL);
	for (k = 0; k < 3; k++)
		if (!(half[k] > 0.0f) || !isfinite (half[k]))
			return NULL;
	if (!(cell > 0.0) || !isfinite (cell))
		cell = MAX (half[0], half[2]) / 4.0;
	for (k = 0; k < 2; k++)
		n[k] = CLAMP (2u * (guint) ceil (half[2 * k] / (0.4 * cell)), 8u, 64u);
	for (side = 0; side < 2; side++)
	{
		const guint32 first = points->len / 3u;

		for (j = 0; j <= n[1]; j++)
			for (i = 0; i <= n[0]; i++)
			{
				/* closer to each other near the seam, where it is round */
				const gdouble u = -lrg_det_cos (G_PI * i / n[0]), v = -lrg_det_cos (G_PI * j / n[1]);
				const gdouble high = lrg_det_pow ((1.0 - lrg_det_cube (fabs (u))) * (1.0 - lrg_det_cube (fabs (v))), 0.5);
				/* filled, its sides are drawn in between the corners */
				const gdouble in = 0.06;
				const gdouble x = half[0] * u * (1.0 - in * (1.0 - v * v)), z = half[2] * v * (1.0 - in * (1.0 - u * u));
				gfloat        p[3];

				p[0] = (gfloat) x;
				p[1] = i == 0 || j == 0 || i == n[0] || j == n[1] ? 0.0f : (gfloat) (side == 0 ? -high * half[1] : high * half[1]);
				p[2] = (gfloat) z;
				g_array_append_vals (points, p, 3);
			}
		for (j = 0; j < n[1]; j++)
			for (i = 0; i < n[0]; i++)
			{
				const guint32 p = first + i + (n[0] + 1u) * j, q = p + n[0] + 1u;
				const guint32 up[6] = { p, q + 1u, p + 1u, p, q, q + 1u };
				const guint32 down[6] = { p, p + 1u, q + 1u, p, q + 1u, q };

				g_array_append_vals (triangles, side == 1u ? up : down, 6);
			}
	}
	return lrg_soft_body_new (stuff, (const gfloat *) points->data, points->len, (const guint32 *) triangles->data, triangles->len, cell, NULL);
}

/* ==== where it is ==== */

static void
wake_body (LrgSoftBody *self)
{
	self->asleep = FALSE;
	self->quiet = 0;
}

static gboolean
matrix_is_good (const gfloat *matrix)
{
	guint i;

	for (i = 0; i < 16; i++)
		if (!isfinite (matrix[i]))
			return FALSE;
	return TRUE;
}

static void
grip (LrgSoftBody *self,
      guint        i)
{
	gdouble x[3] = { 0.0, 0.0, 0.0 }, q[4] = { 0.0, 0.0, 0.0, 1.0 }, way[3];
	guint   k;

	if (self->held[i] < self->frames->len && g_array_index (self->frames, SoftFrame, self->held[i]).known)
	{
		memcpy (x, g_array_index (self->frames, SoftFrame, self->held[i]).x, sizeof x);
		memcpy (q, g_array_index (self->frames, SoftFrame, self->held[i]).q, sizeof q);
	}
	for (k = 0; k < 3; k++)
		way[k] = self->x[3 * i + k] - x[k];
	soft_quat_apply_back (q, way, self->held_at + 3 * i);
}

void
lrg_soft_body_place (LrgSoftBody  *self,
                     const gfloat *matrix)
{
	gdouble x[3], q[4], r[9];
	guint   i, c, k;

	g_return_if_fail (LRG_IS_SOFT_BODY (self));
	g_return_if_fail (matrix != NULL && matrix_is_good (matrix));
	_lrg_soft_read_matrix (matrix, x, q);
	for (i = 0; i < self->n; i++)
	{
		soft_quat_apply (q, self->rest + 3 * i, self->x + 3 * i);
		for (k = 0; k < 3; k++)
		{
			self->x1[3 * i + k] = self->x[3 * i + k] += x[k];
			self->v[3 * i + k] = self->v1[3 * i + k] = 0.0;
		}
		if (self->held[i] != SOFT_NO_FRAME)
			grip (self, i);
	}
	soft_quat_to_matrix (q, r);
	for (c = 0; c < self->n_cells; c++)
	{
		memcpy (self->turn + 4 * c, q, sizeof q);
		for (k = 0; k < 9; k++)
			self->matrix[9 * c + k] = (gfloat) r[k];
	}
	memset (self->strained, 0, 24 * self->n_cells * sizeof (gfloat));
	memset (self->strained1, 0, 24 * self->n_cells * sizeof (gfloat));
	self->fresh = TRUE;
	self->told = FALSE;
	wake_body (self);
}

void
_lrg_soft_body_put (LrgSoftBody  *self,
                    guint         frame,
                    const gfloat *matrix)
{
	if (frame < self->frames->len)
		g_array_index (self->frames, SoftFrame, frame).known = FALSE;
	lrg_soft_body_set_frame (self, frame, matrix);
	lrg_soft_body_place (self, matrix);
}

static void
find_middle (const LrgSoftBody *self,
             const gdouble     *of,
             gdouble           *out)
{
	gdouble mass = 0.0;
	guint   i, k;

	out[0] = out[1] = out[2] = 0.0;
	for (i = 0; i < self->n; i++)
	{
		mass += self->mass[i];
		for (k = 0; k < 3; k++)
			out[k] += self->mass[i] * of[3 * i + k];
	}
	for (k = 0; k < 3; k++)
		out[k] /= mass;
}

void
lrg_soft_body_get_place (LrgSoftBody *self,
                         gfloat      *out_matrix)
{
	gdouble rest[3], now[3], f[9] = { 0.0 }, q[4], r[9], away[3];
	guint   i, j, k;

	g_return_if_fail (LRG_IS_SOFT_BODY (self));
	g_return_if_fail (out_matrix != NULL);
	find_middle (self, self->rest, rest);
	find_middle (self, self->x, now);
	for (i = 0; i < self->n; i++)
		for (j = 0; j < 3; j++)
			for (k = 0; k < 3; k++)
				f[3 * j + k] += self->mass[i] * (self->x[3 * i + j] - now[j]) * (self->rest[3 * i + k] - rest[k]);
	memcpy (q, self->turn + 4 * (self->n_cells / 2u), sizeof q);
	_lrg_soft_find_turn (f, q);
	soft_quat_to_matrix (q, r);
	soft_matrix_apply (r, rest, away);
	memset (out_matrix, 0, 16 * sizeof *out_matrix);
	for (j = 0; j < 3; j++)
	{
		for (k = 0; k < 3; k++)
			out_matrix[4 * k + j] = (gfloat) r[3 * j + k];
		out_matrix[12 + j] = (gfloat) (now[j] - away[j]);
	}
	out_matrix[15] = 1.0f;
}

void
lrg_soft_body_set_velocity (LrgSoftBody  *self,
                            const gfloat *velocity,
                            const gfloat *spin)
{
	gdouble middle[3];
	gdouble w[3] = { 0.0, 0.0, 0.0 };
	guint   i, k;

	g_return_if_fail (LRG_IS_SOFT_BODY (self));
	g_return_if_fail (velocity != NULL);
	find_middle (self, self->x, middle);
	for (k = 0; k < 3 && spin != NULL; k++)
		w[k] = spin[k];
	for (i = 0; i < self->n; i++)
	{
		gdouble arm[3], own[3];

		for (k = 0; k < 3; k++)
			arm[k] = self->x[3 * i + k] - middle[k];
		soft_cross (w, arm, own);
		for (k = 0; k < 3; k++)
			self->v[3 * i + k] = velocity[k] + own[k];
	}
	self->fresh = TRUE;
	self->told = FALSE;
	wake_body (self);
}

/* ==== gas ==== */

gboolean
lrg_soft_body_set_gas (LrgSoftBody *self,
                       gdouble      skin,
                       gdouble      pressure,
                       gdouble      leak)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), FALSE);
	if (!(skin >= 0.0) || !isfinite (skin) || !isfinite (pressure) || pressure <= -101325.0 || pressure > 1e8 || !(leak >= 0.0) || !isfinite (leak) || skin > self->size)
		return FALSE;
	self->shell = skin;
	self->pressure = skin > 0.0 ? pressure : 0.0;
	self->leak = leak;
	self->gas = 1.0;
	self->hole = 0.0;
	g_clear_pointer (&self->film, g_free);
	set_fill (self);
	self->pace = 0.0;
	_lrg_soft_body_refresh (self);
	wake_body (self);
	return TRUE;
}

gdouble
lrg_soft_body_get_pressure (LrgSoftBody *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0.0);
	if (self->shell <= 0.0)
		return 0.0;
	return (101325.0 + self->pressure) * self->gas * lrg_det_pow (self->volume / MAX (_lrg_soft_body_measure_volume (self), 0.05 * self->volume), 1.4) - 101325.0;
}

gdouble
lrg_soft_body_get_volume (LrgSoftBody *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0.0);
	return _lrg_soft_body_measure_volume (self);
}

void
lrg_soft_body_set_leak (LrgSoftBody *self,
                        gdouble      area)
{
	g_return_if_fail (LRG_IS_SOFT_BODY (self));
	g_return_if_fail (area >= 0.0 && isfinite (area));
	self->hole = area;
	if (area > 0.0)
		wake_body (self);
}

gdouble
lrg_soft_body_get_leak (LrgSoftBody *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0.0);
	return self->hole;
}

/* J/(kg K) of air, and a room: known */
#define AIR_CONSTANT (287.05)
#define ROOM         (293.15)

gdouble
lrg_soft_body_get_gas (LrgSoftBody *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0.0);
	return self->shell > 0.0 ? (101325.0 + self->pressure) * self->gas * self->volume / (AIR_CONSTANT * ROOM) : 0.0;
}

gboolean
lrg_soft_body_pump (LrgSoftBody *self,
                    gdouble      mass)
{
	gdouble pressure;

	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), FALSE);
	if (self->shell <= 0.0 || !isfinite (mass) || self->volume <= 0.0)
		return FALSE;
	pressure = (101325.0 + self->pressure) * self->gas + mass * AIR_CONSTANT * ROOM / self->volume - 101325.0;
	if (pressure <= -101325.0 || pressure > 1e8)
		return FALSE;
	/* so much more or less presses in it now, and that is what its film is tuned to */
	self->tuned = MAX (self->tuned + mass * AIR_CONSTANT * ROOM / self->volume, 0.0);
	self->pressure = pressure;
	self->gas = 1.0;
	if (self->stuffed != NULL)
		_lrg_soft_body_refresh (self);
	wake_body (self);
	return TRUE;
}

gboolean
lrg_soft_body_set_skin (LrgSoftBody *self,
                        gdouble      keeps,
                        gdouble      eats)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), FALSE);
	if (!(keeps >= 0.0) || !isfinite (keeps) || !isfinite (eats) || (eats != 0.0 && !(eats > keeps)))
		return FALSE;
	self->keeps = keeps;
	self->eats = eats;
	return TRUE;
}

/* m: pressure x this is what pulls at a metre of skin */
static gdouble
find_bend (LrgSoftBody *self)
{
	gdouble all = 0.0;
	guint   c;

	/* the skin is as large as what of the cubes it fills */
	for (c = 0; c < self->n_cells; c++)
		all += self->film[c];
	return 1.5 * self->volume * self->shell / MAX (all * lrg_det_cube (self->size), 1e-12);
}

/* film: as firm as the pressure makes it */
static void
tighten (LrgSoftBody *self,
         gdouble      by)
{
	const gdouble bend = find_bend (self);
	const gdouble now = MAX (lrg_soft_body_get_pressure (self), 0.0);
	const gdouble pull = now * bend;
	/* As firm as what it was pumped up to makes it, and slacker as that is lost.  Never firmer
	 * than that: else a squeeze would tighten it, and that squeeze it more, and so on. */
	const gdouble by_gas = self->pumped ? self->tuned : MIN (now, self->tuned);
	const gdouble firm = MIN (by_gas * bend / self->gives / (self->numbers.stiffness * self->shell), 1.0);
	const gdouble least = LIMP / self->numbers.stiffness;
	guint         c;

	for (c = 0; c < self->n_cells; c++)
	{
		const gdouble goal = MAX (firm * self->film[c], least);

		/* slack at once and tight again slowly, or it would give back more than it took, and a
		 * bed that is nearly empty throws off its load */
		self->fill[c] += (gfloat) ((goal - self->fill[c]) * (goal > self->fill[c] && !self->pumped && by < 1.0 ? by * SLACKENS / TIGHTENS : by));
	}
	self->pumped = FALSE;
	if (pull > self->numbers.breaks * self->shell && !self->guest)
	{
		/* it bursts: a slit as long as it is wide */
		self->ripped++;
		self->hole = MAX (self->hole, 0.1 * lrg_det_pow (self->volume, 2.0 / 3.0));
	}
}

gboolean
lrg_soft_body_set_film (LrgSoftBody *self,
                        gdouble      gives)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), FALSE);
	if (self->shell <= 0.0 || !(gives >= 0.0) || gives > 1.0)
		return FALSE;
	g_clear_pointer (&self->film, g_free);
	set_fill (self);
	self->gives = gives;
	if (gives > 0.0)
	{
		self->film = g_new (gfloat, self->n_cells);
		self->tuned = MAX (self->pressure, 0.0);
		self->pumped = TRUE;
		spread_shell (self, self->film);
		tighten (self, 1.0);
	}
	_lrg_soft_body_refresh (self);
	wake_body (self);
	return TRUE;
}

gboolean
lrg_soft_body_inflate (LrgSoftBody *self,
                       gdouble      pressure)
{
	gdouble rest, now;

	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), FALSE);
	if (self->shell <= 0.0 || !(pressure > -101325.0) || !(pressure < 1e8))
		return FALSE;
	now = MAX (_lrg_soft_body_measure_volume (self), 0.05 * self->volume);
	rest = (101325.0 + pressure) * lrg_det_pow (now / self->volume, 1.4) - 101325.0;
	if (rest <= -101325.0 || rest > 1e8)
		return FALSE;
	self->pressure = rest;
	self->gas = 1.0;
	self->tuned = MAX (pressure, 0.0);
	self->pumped = TRUE;
	if (self->stuffed != NULL)
		_lrg_soft_body_refresh (self);
	wake_body (self);
	return TRUE;
}

void
lrg_soft_body_set_lift (LrgSoftBody *self,
                        gdouble      density,
                        gdouble      drag)
{
	g_return_if_fail (LRG_IS_SOFT_BODY (self));
	g_return_if_fail (density >= 0.0 && isfinite (density) && drag >= 0.0 && isfinite (drag));
	self->lifts = density > 0.0 || drag > 0.0;
	self->gas_density = density;
	self->drag = drag;
	wake_body (self);
}

gdouble
lrg_soft_body_get_load (LrgSoftBody *self,
                        gdouble     *out_rubbed)
{
	if (out_rubbed != NULL)
		*out_rubbed = 0.0;
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0.0);
	if (out_rubbed != NULL && !self->asleep)
		*out_rubbed = self->rubbed;
	return self->borne;
}

/* ==== what holds it ==== */

void
lrg_soft_body_set_frame (LrgSoftBody  *self,
                         guint         frame,
                         const gfloat *matrix)
{
	static const SoftFrame still = { { 0.0, 0.0, 0.0 }, { 0.0, 0.0, 0.0, 1.0 }, { 0.0, 0.0, 0.0 }, { 0.0, 0.0, 0.0, 1.0 }, FALSE };
	SoftFrame             *f;
	gdouble                x[3], q[4], turn[3];

	g_return_if_fail (LRG_IS_SOFT_BODY (self));
	g_return_if_fail (frame < MOST_FRAMES && matrix != NULL && matrix_is_good (matrix));
	while (self->frames->len <= frame)
		g_array_append_val (self->frames, still);
	f = &g_array_index (self->frames, SoftFrame, frame);
	_lrg_soft_read_matrix (matrix, x, q);
	if (!f->known)
	{
		memcpy (f->x0, x, sizeof x);
		memcpy (f->q0, q, sizeof q);
	}
	soft_quat_between (q, f->q, turn);
	if (!f->known || fabs (x[0] - f->x[0]) + fabs (x[1] - f->x[1]) + fabs (x[2] - f->x[2]) > 1e-6 || soft_length (turn) > 1e-5)
		wake_body (self);
	memcpy (f->x, x, sizeof x);
	memcpy (f->q, q, sizeof q);
	f->known = TRUE;
}

guint
lrg_soft_body_hold (LrgSoftBody  *self,
                    const gfloat *low,
                    const gfloat *high,
                    guint         frame)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0);
	g_return_val_if_fail (low != NULL && high != NULL && (frame < MOST_FRAMES || frame == G_MAXUINT), 0);
	for (i = 0; i < self->n; i++)
	{
		const gdouble *x = self->x + 3 * i;

		if (x[0] < low[0] || x[0] > high[0] || x[1] < low[1] || x[1] > high[1] || x[2] < low[2] || x[2] > high[2])
			continue;
		self->held[i] = frame;
		if (frame != SOFT_NO_FRAME)
			grip (self, i);
		n++;
	}
	if (n > 0)
		wake_body (self);
	return n;
}

/* ==== handing out ==== */

static void
tell (LrgSoftBody *self)
{
	guint i, c, k;

	if (self->told)
		return;
	for (i = 0; i < self->n_vertices; i++)
	{
		const guint *corners = self->cells + 8 * self->in_cell[i];

		for (k = 0; k < 3; k++)
		{
			gdouble x = 0.0, v = 0.0;

			for (c = 0; c < 8; c++)
			{
				x += self->shares[8 * i + c] * self->x[3 * corners[c] + k];
				v += self->shares[8 * i + c] * self->v[3 * corners[c] + k];
			}
			self->out_x[3 * i + k] = (gfloat) x;
			self->out_v[3 * i + k] = (gfloat) v;
		}
	}
	memset (self->out_n, 0, 3 * self->n_vertices * sizeof *self->out_n);
	for (i = 0; i < self->n_triangles; i++)
	{
		const guint *t = self->triangles + 3 * i;
		const gfloat *a = self->out_x + 3 * t[0], *b = self->out_x + 3 * t[1], *d = self->out_x + 3 * t[2];
		const gfloat p[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, q[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
		const gfloat n[3] = { p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0] };

		for (c = 0; c < 3; c++)
			for (k = 0; k < 3; k++)
				self->out_n[3 * t[c] + k] += n[k];
	}
	for (i = 0; i < self->n_vertices; i++)
	{
		gfloat      *n = self->out_n + 3 * i;
		const gfloat size = sqrtf (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);

		for (k = 0; k < 3; k++)
			n[k] = size > 0.0f ? n[k] / size : (k == 1 ? 1.0f : 0.0f);
	}
	self->told = TRUE;
}

const guint32 *
lrg_soft_body_get_triangles (LrgSoftBody *self,
                             guint       *out_n_indices)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), NULL);
	if (out_n_indices != NULL)
		*out_n_indices = 3 * self->n_triangles;
	return self->triangles;
}

const gfloat *
lrg_soft_body_get_normals (LrgSoftBody *self,
                           guint       *out_n_floats)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), NULL);
	tell (self);
	if (out_n_floats != NULL)
		*out_n_floats = 3 * self->n_vertices;
	return self->out_n;
}

guint
lrg_soft_body_get_cage (LrgSoftBody *self,
                        gdouble     *out_cell)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0);
	if (out_cell != NULL)
		*out_cell = self->size;
	return self->n_cells;
}

gdouble
lrg_soft_body_get_dent (LrgSoftBody *self)
{
	gdouble largest = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0.0);
	for (i = 0; i < 6 * self->n_cells; i++)
		largest = MAX (largest, fabs (self->set[i]));
	return largest;
}

void
lrg_soft_body_smooth_out (LrgSoftBody *self)
{
	g_return_if_fail (LRG_IS_SOFT_BODY (self));
	memset (self->set, 0, 6 * self->n_cells * sizeof *self->set);
	wake_body (self);
}

/* Through a sharp edge: 0.61 of the hole, as fast as Saint-Venant and Wantzel have it, and no
 * faster than sound (known).  Also while it sleeps. */
static void
blow_off (LrgSoftBody *self,
          gdouble      dt)
{
	const gdouble inner = 101325.0 + lrg_soft_body_get_pressure (self), outer = 101325.0;
	const gdouble by = MAX (MIN (inner, outer) / MAX (inner, outer), 0.5283);
	const gdouble flow = 0.61 * self->hole * MAX (inner, outer) * sqrt (2.0 * 3.5 / (AIR_CONSTANT * ROOM) * MAX (lrg_det_pow (by, 2.0 / 1.4) - lrg_det_pow (by, 2.4 / 1.4), 0.0));
	const gdouble whole = (101325.0 + self->pressure) * self->volume / (AIR_CONSTANT * ROOM);
	const gdouble before = self->gas;
	/* no further than to where nothing drives it any more */
	const gdouble even = self->gas * outer / inner;

	if (inner >= outer)
		self->gas = MAX (self->gas - flow * dt / whole, MIN (even, self->gas));
	else
		self->gas = MIN (self->gas + flow * dt / whole, MIN (even, 1.0));
	self->lost += fabs (self->gas - before) / MAX (before, 1e-9);
	if (self->asleep && self->lost > 1e-4)
	{
		self->lost = 0.0;
		wake_body (self);
	}
}

void
_lrg_soft_body_end_step (LrgSoftBody *self,
                         gdouble      dt)
{
	guint i;

	if (self->shell > 0.0 && self->hole > 0.0)
		blow_off (self, dt);
	if (self->film != NULL && !self->asleep)
		tighten (self, MIN (dt / SLACKENS, 1.0));
	if (self->stuffed != NULL)
		_lrg_soft_stuffed_end (self, dt);
	if (_lrg_soft_thing_look (LRG_SOFT_THING (self))->heat != NULL)
		_lrg_soft_thing_warm (LRG_SOFT_THING (self), dt);

	for (i = 0; i < self->frames->len; i++)
	{
		SoftFrame *frame = &g_array_index (self->frames, SoftFrame, i);

		memcpy (frame->x0, frame->x, sizeof frame->x);
		memcpy (frame->q0, frame->q, sizeof frame->q);
	}
	self->told = FALSE;
}

/* ==== as a thing ==== */

static const gfloat *
body_get_points (LrgSoftThing *thing,
                 guint        *out_n_floats)
{
	LrgSoftBody *self = LRG_SOFT_BODY (thing);

	tell (self);
	*out_n_floats = 3 * self->n_vertices;
	return self->out_x;
}

static const gfloat *
body_get_velocities (LrgSoftThing *thing,
                     guint        *out_n_floats)
{
	LrgSoftBody *self = LRG_SOFT_BODY (thing);

	tell (self);
	*out_n_floats = 3 * self->n_vertices;
	return self->out_v;
}

static gdouble
body_get_mass (LrgSoftThing *thing)
{
	LrgSoftBody *self = LRG_SOFT_BODY (thing);
	gdouble      all = 0.0;
	guint        i;

	for (i = 0; i < self->n; i++)
		all += self->mass[i];
	return all;
}

static void
body_get_energy (LrgSoftThing *thing,
                 gdouble      *out_moving,
                 gdouble      *out_strained)
{
	LrgSoftBody *self = LRG_SOFT_BODY (thing);
	guint        i;

	for (i = 0; i < self->n; i++)
		*out_moving += 0.5 * self->mass[i] * soft_dot (self->v + 3 * i, self->v + 3 * i);
	*out_strained = _lrg_soft_body_measure_energy (self);
}

static gboolean
body_push (LrgSoftThing  *thing,
           guint          point,
           const gdouble *impulse)
{
	LrgSoftBody *self = LRG_SOFT_BODY (thing);
	const guint *corners;
	const gfloat *shares;
	gdouble      weight = 0.0;
	guint        c, k;

	if (point >= self->n_vertices)
		return FALSE;
	corners = self->cells + 8 * self->in_cell[point];
	shares = self->shares + 8 * point;
	/* to all corners of its cell, by share and mass: the sum is the impulse */
	for (c = 0; c < 8; c++)
		weight += MAX (shares[c], 0.0f) * self->mass[corners[c]];
	for (c = 0; c < 8 && weight > 0.0; c++)
		for (k = 0; k < 3; k++)
		{
			const gdouble by = MAX (shares[c], 0.0f) * impulse[k] / weight;

			self->v[3 * corners[c] + k] += by;
			self->v1[3 * corners[c] + k] += by;
		}
	wake_body (self);
	self->told = FALSE;
	return TRUE;
}

static gboolean
body_is_asleep (LrgSoftThing *thing)
{
	return LRG_SOFT_BODY (thing)->asleep;
}

static void
body_wake (LrgSoftThing *thing)
{
	wake_body (LRG_SOFT_BODY (thing));
}

static void
body_renew (LrgSoftThing *thing)
{
	LrgSoftBody *self = LRG_SOFT_BODY (thing);

	_lrg_soft_read_numbers (_lrg_soft_thing_look (thing)->stuff, &self->numbers);
	_lrg_soft_body_refresh (self);
}

static void
body_save (LrgSoftThing   *thing,
           LrgStateBuffer *buffer)
{
	LrgSoftBody  *self = LRG_SOFT_BODY (thing);
	const gdouble own[] = { self->shell, self->pressure, self->leak, self->gas, self->pace, self->h, self->swing[0], self->swing[1] };
	guint         i;

	const gboolean more = self->stuffed != NULL || self->hole > 0.0 || self->film != NULL;

	const gboolean torn = self->ways != NULL;

	lrg_state_buffer_write_uint32 (buffer, (more ? 3u : 2u) | (torn ? 8u : 0u));
	lrg_state_buffer_write_uint32 (buffer, self->n);
	lrg_state_buffer_write_uint32 (buffer, self->n_cells);
	lrg_state_buffer_write_uint32 (buffer, self->frames->len);
	lrg_state_buffer_write_uint32 (buffer, self->quiet);
	lrg_state_buffer_write_uint8 (buffer, (guint8) ((self->fresh ? 1u : 0u) | (self->asleep ? 2u : 0u) | (self->leant ? 4u : 0u) | (self->lately ? 8u : 0u)));
	_lrg_soft_write (buffer, own, G_N_ELEMENTS (own));
	_lrg_soft_write (buffer, self->x, 3 * self->n);
	_lrg_soft_write (buffer, self->v, 3 * self->n);
	_lrg_soft_write (buffer, self->x1, 3 * self->n);
	_lrg_soft_write (buffer, self->v1, 3 * self->n);
	_lrg_soft_write (buffer, self->held_at, 3 * self->n);
	_lrg_soft_write (buffer, self->turn, 4 * self->n_cells);
	_lrg_soft_write (buffer, self->set, 6 * self->n_cells);
	for (i = 0; i < self->n; i++)
		lrg_state_buffer_write_uint32 (buffer, self->held[i]);
	for (i = 0; i < 24 * self->n_cells; i++)
	{
		lrg_state_buffer_write_float (buffer, self->strained[i]);
		lrg_state_buffer_write_float (buffer, self->strained1[i]);
	}
	for (i = 0; i < self->frames->len; i++)
	{
		const SoftFrame *f = &g_array_index (self->frames, SoftFrame, i);

		_lrg_soft_write (buffer, f->x, 3);
		_lrg_soft_write (buffer, f->q, 4);
		lrg_state_buffer_write_boolean (buffer, f->known);
	}
	if (torn)
		_lrg_soft_body_save_ways (self, buffer);
	if (!more)
		return;
	_lrg_soft_write (buffer, &self->hole, 1);
	_lrg_soft_write (buffer, &self->gives, 1);
	_lrg_soft_write (buffer, &self->tuned, 1);
	lrg_state_buffer_write_uint32 (buffer, self->ripped);
	lrg_state_buffer_write_boolean (buffer, self->stuffed != NULL);
	if (self->stuffed != NULL)
		_lrg_soft_stuffed_save (self, buffer);
}

static gboolean
body_load (LrgSoftThing   *thing,
           LrgStateBuffer *buffer)
{
	LrgSoftBody        *self = LRG_SOFT_BODY (thing);
	g_autofree gdouble *corners = g_new (gdouble, 15 * self->n);
	g_autofree gdouble *cells = g_new (gdouble, 10 * self->n_cells);
	g_autofree guint   *held = g_new (guint, self->n);
	g_autofree gfloat  *strained = g_new (gfloat, 48 * self->n_cells);
	g_autoptr(GArray)   frames = g_array_new (FALSE, FALSE, sizeof (SoftFrame));
	gdouble             own[8];
	guint               n_frames, i, k;
	guint8              flags;
	guint               version;
	gdouble             hole = 0.0, gives = 0.0, tuned = 0.0;
	guint               ripped = 0;
	gpointer            stuffed = NULL;
	gboolean            torn;
	g_autoptr(GPtrArray) ways = NULL;

	if (lrg_state_buffer_get_remaining (buffer) < 21u)
		return FALSE;
	version = lrg_state_buffer_read_uint32 (buffer);
	torn = (version & 8u) != 0;
	version &= ~8u;
	if ((version != 2u && version != 3u) || (version == 2u && self->stuffed != NULL) || lrg_state_buffer_read_uint32 (buffer) != self->n || lrg_state_buffer_read_uint32 (buffer) != self->n_cells)
		return FALSE;
	n_frames = lrg_state_buffer_read_uint32 (buffer);
	(void) lrg_state_buffer_read_uint32 (buffer);
	flags = lrg_state_buffer_read_uint8 (buffer);
	if (n_frames > MOST_FRAMES || !_lrg_soft_read (buffer, own, G_N_ELEMENTS (own)) || !_lrg_soft_read (buffer, corners, 15 * self->n) ||
	    !_lrg_soft_read (buffer, cells, 10 * self->n_cells))
		return FALSE;
	if (own[0] < 0.0 || own[0] > self->size || own[1] <= -101325.0 || own[1] > 1e8 || own[2] < 0.0 || own[3] < 0.0 || own[3] > 1.0 || own[4] < 0.0 || own[5] < 0.0 || own[6] < 0.0 || own[7] < 0.0)
		return FALSE;
	if (lrg_state_buffer_get_remaining (buffer) < 4u * self->n + 4u * 48u * self->n_cells)
		return FALSE;
	for (i = 0; i < self->n; i++)
	{
		held[i] = lrg_state_buffer_read_uint32 (buffer);
		if (held[i] != SOFT_NO_FRAME && held[i] >= MOST_FRAMES)
			return FALSE;
	}
	for (i = 0; i < 24 * self->n_cells; i++)
	{
		strained[i] = lrg_state_buffer_read_float (buffer);
		strained[24 * self->n_cells + i] = lrg_state_buffer_read_float (buffer);
		if (!isfinite (strained[i]) || !isfinite (strained[24 * self->n_cells + i]))
			return FALSE;
	}
	for (i = 0; i < 6 * self->n_cells; i++)
		if (fabs (cells[4 * self->n_cells + i]) > 5.0)
			return FALSE;
	for (i = 0; i < self->n_cells; i++)
		if (!soft_quat_is_good (cells + 4 * i))
			return FALSE;
	for (i = 0; i < n_frames; i++)
	{
		SoftFrame f;

		if (!_lrg_soft_read (buffer, f.x, 3) || !_lrg_soft_read (buffer, f.q, 4) || !soft_quat_is_good (f.q) || lrg_state_buffer_get_remaining (buffer) < 1u)
			return FALSE;
		f.known = lrg_state_buffer_read_boolean (buffer);
		memcpy (f.x0, f.x, sizeof f.x);
		memcpy (f.q0, f.q, sizeof f.q);
		g_array_append_val (frames, f);
	}
	if (torn && (ways = _lrg_soft_body_read_ways (buffer)) == NULL)
		return FALSE;
	if (version == 3u)
	{
		if (!_lrg_soft_read (buffer, &hole, 1) || hole < 0.0 || !_lrg_soft_read (buffer, &gives, 1) || gives < 0.0 || gives > 1.0 || !_lrg_soft_read (buffer, &tuned, 1) || !(tuned >= 0.0) || lrg_state_buffer_get_remaining (buffer) < 5u)
			return FALSE;
		ripped = lrg_state_buffer_read_uint32 (buffer);
		if (lrg_state_buffer_read_boolean (buffer) != (self->stuffed != NULL))
			return FALSE;
		if (self->stuffed != NULL && (stuffed = _lrg_soft_stuffed_read (self, buffer)) == NULL)
			return FALSE;
	}
	/* all good */
	self->hole = hole;
	if (stuffed != NULL)
		_lrg_soft_stuffed_take (self, stuffed);
	if (own[0] != self->shell)
	{
		self->shell = own[0];
		g_clear_pointer (&self->film, g_free);
		set_fill (self);
	}
	self->pressure = own[1];
	self->leak = own[2];
	self->gas = own[3];
	self->pace = own[4];
	self->h = own[5];
	self->swing[0] = own[6];
	self->swing[1] = own[7];
	self->leant = (flags & 4u) != 0;
	self->quiet = 0;
	self->fresh = (flags & 1u) != 0;
	self->lately = (flags & 8u) != 0;
	self->asleep = (flags & 2u) != 0;
	memcpy (self->x, corners, 3 * self->n * sizeof (gdouble));
	memcpy (self->v, corners + 3 * self->n, 3 * self->n * sizeof (gdouble));
	memcpy (self->x1, corners + 6 * self->n, 3 * self->n * sizeof (gdouble));
	memcpy (self->v1, corners + 9 * self->n, 3 * self->n * sizeof (gdouble));
	memcpy (self->held_at, corners + 12 * self->n, 3 * self->n * sizeof (gdouble));
	memcpy (self->turn, cells, 4 * self->n_cells * sizeof (gdouble));
	memcpy (self->set, cells + 4 * self->n_cells, 6 * self->n_cells * sizeof (gdouble));
	memcpy (self->held, held, self->n * sizeof *held);
	memcpy (self->strained, strained, 24 * self->n_cells * sizeof (gfloat));
	memcpy (self->strained1, strained + 24 * self->n_cells, 24 * self->n_cells * sizeof (gfloat));
	for (i = 0; i < self->n_cells; i++)
	{
		gdouble r[9];

		soft_quat_to_matrix (self->turn + 4 * i, r);
		for (k = 0; k < 9; k++)
			self->matrix[9 * i + k] = (gfloat) r[k];
	}
	g_array_set_size (self->frames, 0);
	if (frames->len > 0)
		g_array_append_vals (self->frames, frames->data, frames->len);
	self->ripped = ripped;
	if (self->shell > 0.0 && gives != self->gives)
		(void) lrg_soft_body_set_film (self, gives);
	self->tuned = tuned;
	self->pumped = FALSE;
	if (self->film != NULL)
		tighten (self, 1.0);
	_lrg_soft_body_take_ways (self, g_steal_pointer (&ways));
	_lrg_soft_body_refresh (self);
	self->asleep = (flags & 2u) != 0;
	return TRUE;
}

static const SoftKind body_kind = {
	body_get_points,
	body_get_velocities,
	body_get_mass,
	body_get_energy,
	body_push,
	body_is_asleep,
	body_wake,
	body_renew,
	body_save,
	body_load
};

static void
lrg_soft_body_finalize (GObject *object)
{
	LrgSoftBody *self = LRG_SOFT_BODY (object);
	guint        i;

	g_free (self->cells);
	g_free (self->rest);
	g_free (self->x);
	g_free (self->v);
	g_free (self->x1);
	g_free (self->v1);
	g_free (self->xs);
	g_free (self->vh);
	g_free (self->still);
	g_free (self->mass);
	g_free (self->held);
	g_free (self->held_at);
	g_free (self->solid);
	g_free (self->fill);
	g_free (self->turn);
	g_free (self->matrix);
	g_free (self->strained);
	g_free (self->strained1);
	g_free (self->set);
	g_free (self->swell);
	g_free (self->firm);
	g_free (self->was_even);
	g_free (self->boxes);
	g_free (self->triangles);
	g_free (self->in_cell);
	g_free (self->shares);
	g_free (self->out_x);
	g_free (self->out_v);
	g_free (self->out_n);
	g_free (self->skin_cell);
	g_free (self->skin_shares);
	g_free (self->skin_way);
	g_free (self->skin_gone);
	for (i = 0; i < SOFT_FINE_SKINS; i++)
		if (self->fine[i] != NULL)
		{
			g_free (self->fine[i]->first);
			g_free (self->fine[i]->cell);
			g_free (self->fine[i]->shares);
			g_free (self->fine[i]->way);
			g_free (self->fine[i]->gone);
			g_free (self->fine[i]);
		}
	g_free (self->sums);
	g_free (self->first_beside);
	g_clear_pointer (&self->besides, g_array_unref);
	g_free (self->whole_points);
	g_free (self->whole_triangles);
	g_clear_pointer (&self->ways, g_ptr_array_unref);
	g_clear_pointer (&self->tries, g_ptr_array_unref);
	g_free (self->inside);
	g_free (self->cell_at);
	g_free (self->gas_way);
	g_free (self->film);
	g_free (self->g);
	g_free (self->block);
	g_clear_pointer (&self->touches, g_array_unref);
	g_array_unref (self->frames);
	_lrg_soft_stuffed_free (self->stuffed);
	G_OBJECT_CLASS (lrg_soft_body_parent_class)->finalize (object);
}

static void
lrg_soft_body_class_init (LrgSoftBodyClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_soft_body_finalize;
}

static void
lrg_soft_body_init (LrgSoftBody *self)
{
	_lrg_soft_thing_look (LRG_SOFT_THING (self))->kind = &body_kind;
	self->frames = g_array_new (FALSE, FALSE, sizeof (SoftFrame));
	self->fresh = TRUE;
	self->tame = 1.0;
}
