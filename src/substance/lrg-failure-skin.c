/* lrg-failure-skin.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Scars on any mesh.  Each is worked into the mesh as it is by then: triangles near it are
 * halved until they are small enough, cut where the scar opens a hole, and pushed down
 * into craters and along with dents, all in the frame of the hit.  What a scar costs
 * depends on the scar, not on how many there are or how large the mesh is.
 */

#include "config.h"

#include <string.h>

#include "lrg-failure-skin-private.h"

#define MOST_ROUNDS (40u)
#define MOST_LOCAL  (6000u)      /* triangles of one scar */

typedef struct
{
	gdouble  p[3];
	gfloat   n[3];
	gfloat   uv[2];
	gfloat   light;              /* that gets there, 1 in the open */
	guint32  weld;               /* the same for all corners at one place */
	gboolean moved;
} SkinVertex;

enum { KIND_SKIN, KIND_INSIDE, KIND_CRACK };

typedef struct
{
	guint32 v[3];
	guint16 slot;                /* of the mesh it came from */
	guint8  kind;
} SkinTriangle;

struct _FailureSkin
{
	GArray   *vertices;          /* SkinVertex */
	GArray   *triangles;         /* SkinTriangle */
	guint32   n_welds;
	guint     n_slots;
	gchar   **slot_names;
	gdouble   wall;              /* m, of what is a skin with nothing in it; 0: solid */
	gdouble   detail;
	guint     n_scars;           /* worked in */
};

#define V(self, i) (&g_array_index ((self)->vertices, SkinVertex, i))
#define T(self, i) (&g_array_index ((self)->triangles, SkinTriangle, i))

/* ==========================================================================
 * Making one
 * ========================================================================== */

typedef struct { gint64 k[3]; } Place;

static guint
place_hash (gconstpointer data)
{
	const Place *place = data;

	return (guint) (place->k[0] * 73856093) ^ (guint) (place->k[1] * 19349663) ^ (guint) (place->k[2] * 83492791);
}

static gboolean
place_equal (gconstpointer a,
             gconstpointer b)
{
	return memcmp (a, b, sizeof (Place)) == 0;
}

FailureSkin *
_lrg_failure_skin_new (const LrgMeshData *mesh,
                       gdouble            wall,
                       gdouble            detail)
{
	FailureSkin          *self = g_new0 (FailureSkin, 1);
	gsize                 n_floats = 0;
	gsize                 n_normals = 0;
	gsize                 n_uvs = 0;
	gsize                 n_indices = 0;
	const gfloat         *p = lrg_mesh_data_get_positions (mesh, &n_floats);
	const gfloat         *n = lrg_mesh_data_get_normals (mesh, &n_normals);
	const gfloat         *uv = lrg_mesh_data_get_uvs (mesh, &n_uvs);
	const guint32        *t = lrg_mesh_data_get_indices (mesh, &n_indices);
	const guint           n_vertices = (guint) (n_floats / 3u);
	const guint           n_parts = lrg_mesh_data_get_n_submeshes (mesh);
	g_autoptr(GHashTable) places = g_hash_table_new (place_hash, place_equal);
	g_autofree Place     *keys = g_new0 (Place, MAX (n_vertices, 1u));
	guint                 i;
	guint                 k;

	self->wall = wall;
	self->detail = CLAMP (detail, 0.05, 4.0);
	self->vertices = g_array_sized_new (FALSE, TRUE, sizeof (SkinVertex), n_vertices + 256u);
	self->triangles = g_array_sized_new (FALSE, TRUE, sizeof (SkinTriangle), (guint) (n_indices / 3u) + 512u);
	self->n_slots = MAX (lrg_mesh_data_get_n_material_slots (mesh), 1u);
	self->slot_names = g_new0 (gchar *, self->n_slots + 1u);
	for (i = 0; i < self->n_slots; i++)
	{
		const gchar *name = i < lrg_mesh_data_get_n_material_slots (mesh) ? lrg_mesh_data_get_material_slot_name (mesh, i) : NULL;

		self->slot_names[i] = g_strdup (name != NULL ? name : "skin");
	}
	for (i = 0; i < n_vertices; i++)
	{
		SkinVertex vertex;
		gpointer   found = NULL;

		memset (&vertex, 0, sizeof vertex);
		vertex.light = 1.0f;
		for (k = 0; k < 3; k++)
		{
			vertex.p[k] = p[3u * i + k];
			vertex.n[k] = n != NULL && 3u * i + k < n_normals ? n[3u * i + k] : 0.0f;
			/* a hundredth of a millimetre */
			keys[i].k[k] = (gint64) floor (CLAMP (vertex.p[k], -1e9, 1e9) * 1e5 + 0.5);
		}
		for (k = 0; k < 2; k++)
			vertex.uv[k] = uv != NULL && 2u * i + k < n_uvs ? uv[2u * i + k] : 0.0f;
		if (g_hash_table_lookup_extended (places, &keys[i], NULL, &found))
			vertex.weld = GPOINTER_TO_UINT (found);
		else
		{
			vertex.weld = self->n_welds++;
			g_hash_table_insert (places, &keys[i], GUINT_TO_POINTER (vertex.weld));
		}
		g_array_append_val (self->vertices, vertex);
	}
	for (i = 0; i + 2u < n_indices; i += 3u)
	{
		SkinTriangle triangle;
		guint        slot = 0;

		if (t[i] >= n_vertices || t[i + 1u] >= n_vertices || t[i + 2u] >= n_vertices)
			continue;
		if (n_parts > 0)
			(void) lrg_mesh_data_get_submesh (mesh, MIN (lrg_mesh_data_get_triangle_submesh (mesh, i / 3u), n_parts - 1u), NULL, &slot, NULL, NULL);
		memset (&triangle, 0, sizeof triangle);
		memcpy (triangle.v, t + i, sizeof triangle.v);
		triangle.slot = (guint16) MIN (slot, self->n_slots - 1u);
		g_array_append_val (self->triangles, triangle);
	}
	return self;
}

void
_lrg_failure_skin_free (FailureSkin *self)
{
	if (self == NULL)
		return;
	g_array_unref (self->vertices);
	g_array_unref (self->triangles);
	g_strfreev (self->slot_names);
	g_free (self);
}

guint
_lrg_failure_skin_get_n_scars (const FailureSkin *self)
{
	return self->n_scars;
}

guint
_lrg_failure_skin_get_n_triangles (const FailureSkin *self)
{
	return self->triangles->len;
}

/* ==========================================================================
 * The frame of a hit
 * ========================================================================== */

typedef struct
{
	FailureSkin       *skin;
	const FailureScar *scar;      /* at 0, 0, hit from +z */
	FailureShape       shape;
	gdouble            deep;      /* m through it there */
	gdouble            reach;
	GArray            *near;      /* guint: triangles it may touch */
	GHashTable        *halves;    /* pair of corners -> new corner */
} Work;

static void
to_frame (const FailureScar *scar,
          const gdouble     *p,
          gdouble           *out)
{
	const gdouble d[3] = { p[0] - scar->origin[0], p[1] - scar->origin[1], p[2] - scar->origin[2] };
	guint         k;

	for (k = 0; k < 3; k++)
		out[k] = d[0] * scar->axes[3u * k] + d[1] * scar->axes[3u * k + 1u] + d[2] * scar->axes[3u * k + 2u];
}

static void
from_frame (const FailureScar *scar,
            const gdouble     *q,
            gdouble           *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = scar->origin[k] + q[0] * scar->axes[k] + q[1] * scar->axes[3u + k] + q[2] * scar->axes[6u + k];
}

/* how far above and below the hit a surface may lie and still belong to it */
static gdouble
height_of (const Work *work)
{
	return MAX (work->reach, 2e-3);
}

/* whether a triangle is on one of the two faces the scar is on */
static gboolean
is_near (const Work         *work,
         const SkinTriangle *triangle)
{
	const gdouble high = height_of (work);
	gdouble       low[3] = { G_MAXDOUBLE, G_MAXDOUBLE, G_MAXDOUBLE };
	gdouble       top[3] = { -G_MAXDOUBLE, -G_MAXDOUBLE, -G_MAXDOUBLE };
	gdouble       q[3][3];
	guint         i;
	guint         k;

	for (i = 0; i < 3; i++)
	{
		to_frame (work->scar, V (work->skin, triangle->v[i])->p, q[i]);
		for (k = 0; k < 3; k++)
		{
			low[k] = MIN (low[k], q[i][k]);
			top[k] = MAX (top[k], q[i][k]);
		}
	}
	if (low[0] > work->reach || top[0] < -work->reach || low[1] > work->reach || top[1] < -work->reach || low[2] > high || top[2] < -work->deep - high)
		return FALSE;
	/* of a skin the side that was hit alone: the other one is another wall */
	if (work->skin->wall > 0.0)
	{
		const gdouble e[2][2] = { { q[1][0] - q[0][0], q[1][1] - q[0][1] }, { q[2][0] - q[0][0], q[2][1] - q[0][1] } };
		const gdouble facing = e[0][0] * e[1][1] - e[0][1] * e[1][0];

		return facing * (work->scar->inside_out ? -1.0 : 1.0) > 0.0;
	}
	return TRUE;
}

static void
find_near (Work *work)
{
	guint i;

	g_array_set_size (work->near, 0);
	for (i = 0; i < work->skin->triangles->len; i++)
		if (is_near (work, T (work->skin, i)))
			g_array_append_val (work->near, i);
}

/* ==========================================================================
 * Finer triangles
 * ========================================================================== */

static guint64
pair_key (guint32 a,
          guint32 b)
{
	return ((guint64) MIN (a, b) << 32) | MAX (a, b);
}

static gdouble
length_of (const Work *work,
           guint32     a,
           guint32     b)
{
	const gdouble *p = V (work->skin, a)->p;
	const gdouble *q = V (work->skin, b)->p;

	return sqrt ((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]));
}

/* the corner on the way from @a to @b; the same one each time it is asked for */
static guint32
between (Work    *work,
         guint32  a,
         guint32  b,
         gdouble  share)
{
	const guint64 key = pair_key (a, b);
	guint64      *stored;
	gpointer      found;
	SkinVertex    made;
	SkinVertex    p;
	SkinVertex    q;
	gpointer      weld;
	guint64       welded;
	guint         k;

	found = g_hash_table_lookup (work->halves, &key);
	if (found != NULL)
		return GPOINTER_TO_UINT (found) - 1u;
	p = *V (work->skin, a);
	q = *V (work->skin, b);
	memset (&made, 0, sizeof made);
	for (k = 0; k < 3; k++)
	{
		made.p[k] = p.p[k] + share * (q.p[k] - p.p[k]);
		made.n[k] = (gfloat) (p.n[k] + share * (q.n[k] - p.n[k]));
	}
	made.light = (gfloat) (p.light + share * (q.light - p.light));
	for (k = 0; k < 2; k++)
		made.uv[k] = (gfloat) (p.uv[k] + share * (q.uv[k] - p.uv[k]));
	/* two that lie at one place with another normal are halved at one place */
	welded = pair_key (p.weld, q.weld) | (G_GUINT64_CONSTANT (1) << 63);
	weld = g_hash_table_lookup (work->halves, &welded);
	if (weld == NULL)
	{
		made.weld = work->skin->n_welds++;
		stored = g_new (guint64, 1);
		*stored = welded;
		g_hash_table_insert (work->halves, stored, GUINT_TO_POINTER (made.weld + 1u));
	}
	else
		made.weld = GPOINTER_TO_UINT (weld) - 1u;
	g_array_append_val (work->skin->vertices, made);
	stored = g_new (guint64, 1);
	*stored = key;
	g_hash_table_insert (work->halves, stored, GUINT_TO_POINTER (work->skin->vertices->len));
	return work->skin->vertices->len - 1u;
}

static void
put_triangle (Work               *work,
              gint                at,
              const SkinTriangle *like,
              guint32             a,
              guint32             b,
              guint32             c)
{
	SkinTriangle triangle = *like;

	triangle.v[0] = a;
	triangle.v[1] = b;
	triangle.v[2] = c;
	if (at >= 0)
		*T (work->skin, (guint) at) = triangle;
	else
	{
		const guint index = work->skin->triangles->len;

		g_array_append_val (work->skin->triangles, triangle);
		g_array_append_val (work->near, index);
	}
}

/* how long an edge may be that comes as near as @d to the middle of the hit */
static gdouble
wanted (const Work *work,
        gdouble     d)
{
	const FailureScar    *scar = work->scar;
	const LrgFailureMark *mark = &scar->mark;
	const gdouble         detail = work->skin->detail;
	gdouble               want = G_MAXDOUBLE;

	if (failure_scar_is_long (scar))
		d = MAX (d - hypot (scar->line[0], scar->line[1]), 0.0);
	if (scar->core > 0.0)
		want = MIN (want, 1.6 * scar->core / detail + 0.45 * MAX (d - 1.2 * MAX (mark->open_radius, mark->through ? 0.0 : mark->radius), 0.0));
	if (scar->rim > 0.0)
		want = MIN (want, 2.0 * scar->rim / detail + 0.45 * MAX (d - 1.2 * MAX (MAX (mark->crater_radius, mark->scab_radius), 0.5 * mark->split_length), 0.0));
	if (mark->dent_depth > 0.0 && d < mark->dent_radius)
		want = MIN (want, (0.1 * mark->dent_radius + 0.25 * d) / detail);
	return want;
}

static gdouble
distance_of (const Work         *work,
             const SkinTriangle *triangle)
{
	gdouble nearest = G_MAXDOUBLE;
	gdouble q[3][3];
	guint   i;
	guint   inside = 0;

	for (i = 0; i < 3; i++)
		to_frame (work->scar, V (work->skin, triangle->v[i])->p, q[i]);
	for (i = 0; i < 3; i++)
	{
		const gdouble *a = q[i];
		const gdouble *b = q[(i + 1u) % 3u];
		const gdouble  e[2] = { b[0] - a[0], b[1] - a[1] };
		const gdouble  l = e[0] * e[0] + e[1] * e[1];
		const gdouble  t = l > 0.0 ? CLAMP (-(a[0] * e[0] + a[1] * e[1]) / l, 0.0, 1.0) : 0.0;

		nearest = MIN (nearest, hypot (a[0] + t * e[0], a[1] + t * e[1]));
		inside += a[0] * b[1] - a[1] * b[0] > 0.0 ? 1u : 0u;
	}
	return inside == 0 || inside == 3 ? 0.0 : nearest;
}

static void
refine (Work *work)
{
	guint round;

	for (round = 0; round < MOST_ROUNDS; round++)
	{
		g_autoptr(GHashTable) marked = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
		g_autofree guint8    *touched = g_new0 (guint8, work->skin->n_welds + 1u);
		const guint           n_near = work->near->len;
		const guint           n_triangles = work->skin->triangles->len;
		const guint           n_before = n_triangles;
		guint                 i;
		guint                 k;

		if (n_near > MOST_LOCAL)
			return;
		for (i = 0; i < n_near; i++)
		{
			const SkinTriangle *triangle = T (work->skin, g_array_index (work->near, guint, i));
			gdouble             longest = 0.0;
			guint               edge = 0;

			for (k = 0; k < 3; k++)
			{
				const gdouble length = length_of (work, triangle->v[k], triangle->v[(k + 1u) % 3u]);

				/* of two as long the one with the lower name, so that neighbours agree */
				if (length > longest * (1.0 + 1e-9))
				{
					longest = length;
					edge = k;
				}
			}
			if (longest > wanted (work, distance_of (work, triangle)))
			{
				const guint32 a = V (work->skin, triangle->v[edge])->weld;
				const guint32 b = V (work->skin, triangle->v[(edge + 1u) % 3u])->weld;
				guint64      *key = g_new (guint64, 1);

				*key = pair_key (a, b);
				touched[a] = touched[b] = 1u;
				g_hash_table_add (marked, key);
			}
		}
		if (g_hash_table_size (marked) == 0)
			return;
		/* all who share such an edge, wherever they are */
		for (i = 0; i < n_before; i++)
		{
			const SkinTriangle old = *T (work->skin, i);
			const guint32      w[3] = { V (work->skin, old.v[0])->weld, V (work->skin, old.v[1])->weld, V (work->skin, old.v[2])->weld };
			guint32            half[3] = { 0, 0, 0 };
			guint              cut = 0;
			guint              n_cut = 0;

			if (touched[w[0]] + touched[w[1]] + touched[w[2]] < 2)
				continue;
			for (k = 0; k < 3; k++)
			{
				const guint64 key = pair_key (w[k], w[(k + 1u) % 3u]);

				if (g_hash_table_contains (marked, &key))
				{
					cut |= 1u << k;
					n_cut++;
				}
			}
			if (n_cut == 0)
				continue;
			for (k = 0; k < 3; k++)
				if (cut & (1u << k))
					half[k] = between (work, old.v[k], old.v[(k + 1u) % 3u], 0.5);
			if (n_cut == 3)
			{
				put_triangle (work, (gint) i, &old, half[0], half[1], half[2]);
				put_triangle (work, -1, &old, old.v[0], half[0], half[2]);
				put_triangle (work, -1, &old, half[0], old.v[1], half[1]);
				put_triangle (work, -1, &old, half[2], half[1], old.v[2]);
			}
			else if (n_cut == 1)
			{
				for (k = 0; !(cut & (1u << k)); k++)
					;
				put_triangle (work, (gint) i, &old, old.v[k], half[k], old.v[(k + 2u) % 3u]);
				put_triangle (work, -1, &old, half[k], old.v[(k + 1u) % 3u], old.v[(k + 2u) % 3u]);
			}
			else
			{
				/* the edge that stays whole, and the corner across from it */
				for (k = 0; (cut & (1u << k)) != 0; k++)
					;
				{
					const guint32 a = old.v[k];
					const guint32 b = old.v[(k + 1u) % 3u];
					const guint32 c = old.v[(k + 2u) % 3u];
					const guint32 m = half[(k + 1u) % 3u];
					const guint32 n = half[(k + 2u) % 3u];

					put_triangle (work, (gint) i, &old, n, m, c);
					if (length_of (work, a, m) < length_of (work, b, n))
					{
						put_triangle (work, -1, &old, a, b, m);
						put_triangle (work, -1, &old, a, m, n);
					}
					else
					{
						put_triangle (work, -1, &old, a, b, n);
						put_triangle (work, -1, &old, b, m, n);
					}
				}
			}
		}
		g_hash_table_remove_all (work->halves);
		find_near (work);
	}
}

/* ==========================================================================
 * Cutting
 * ========================================================================== */

typedef gdouble (*ValueFunc) (const Work    *work,
                              const gdouble *q);

/* m to the edge of the hole */
static gdouble
value_open (const Work    *work,
            const gdouble *q)
{
	return _lrg_failure_scar_open (work->scar, &work->shape, q[0], q[1]);
}

/* below 0: broken out, from the face that was hit or from the other */
static gdouble
value_front (const Work    *work,
             const gdouble *q)
{
	gdouble hit;
	gdouble far;

	if (q[2] < -0.5 * work->deep || work->scar->inside_out)
		return 1.0;
	_lrg_failure_scar_missing (work->scar, &work->shape, q[0], q[1], &hit, &far);
	return hit > 0.0 ? -hit - q[2] : 1.0;
}

static gdouble
value_back (const Work    *work,
            const gdouble *q)
{
	gdouble hit;
	gdouble far;

	if (q[2] >= -0.5 * work->deep && !work->scar->inside_out)
		return 1.0;
	_lrg_failure_scar_missing (work->scar, &work->shape, q[0], q[1], &hit, &far);
	return far > 0.0 ? q[2] + work->deep - far : 1.0;
}

typedef struct
{
	gdouble a[3];
	gdouble b[3];
	gboolean back;
} Edge;

/* Cuts triangles along the line where @value is 0.  What is below it is taken away, or
 * becomes @kind.  @edges: where it was cut, for the walls of a hole. */
static void
cut_along (Work      *work,
           ValueFunc  value,
           gint       kind,
           GArray    *edges)
{
	const guint          n_near = work->near->len;
	g_autoptr(GArray)    gone = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GHashTable) known = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	guint                i;
	guint                k;

	(void) known;
	g_hash_table_remove_all (work->halves);
	for (i = 0; i < n_near; i++)
	{
		const guint        index = g_array_index (work->near, guint, i);
		const SkinTriangle old = *T (work->skin, index);
		gdouble            q[3][3];
		gdouble            v[3];
		guint32            in[4];
		guint32            out[4];
		guint              n_in = 0;
		guint              n_out = 0;
		guint32            cuts[2] = { 0, 0 };
		guint              n_cuts = 0;
		SkinTriangle       like = old;

		for (k = 0; k < 3; k++)
		{
			to_frame (work->scar, V (work->skin, old.v[k])->p, q[k]);
			v[k] = value (work, q[k]);
		}
		if (v[0] >= 0.0 && v[1] >= 0.0 && v[2] >= 0.0)
			continue;
		for (k = 0; k < 3; k++)
		{
			const guint next = (k + 1u) % 3u;

			if (v[k] >= 0.0)
				in[n_in++] = old.v[k];
			else
				out[n_out++] = old.v[k];
			if ((v[k] >= 0.0) != (v[next] >= 0.0))
			{
				/* halved from the end with the lower name, that both sides find the
				 * same place */
				const gboolean swap = V (work->skin, old.v[k])->weld > V (work->skin, old.v[next])->weld;
				const guint    a = swap ? next : k;
				const guint    b = swap ? k : next;
				gdouble        low = 0.0;
				gdouble        high = 1.0;
				guint32        at;
				guint          round;

				for (round = 0; round < 10; round++)
				{
					const gdouble t = 0.5 * (low + high);
					const gdouble m[3] = { q[a][0] + t * (q[b][0] - q[a][0]), q[a][1] + t * (q[b][1] - q[a][1]), q[a][2] + t * (q[b][2] - q[a][2]) };

					if ((value (work, m) >= 0.0) == (v[a] >= 0.0))
						low = t;
					else
						high = t;
				}
				at = between (work, old.v[a], old.v[b], CLAMP (0.5 * (low + high), 0.02, 0.98));
				in[n_in++] = at;
				out[n_out++] = at;
				if (n_cuts < 2)
					cuts[n_cuts++] = at;
			}
		}
		if (edges != NULL && n_cuts == 2)
		{
			Edge    edge;
			gdouble m[3];

			memcpy (edge.a, V (work->skin, cuts[0])->p, sizeof edge.a);
			memcpy (edge.b, V (work->skin, cuts[1])->p, sizeof edge.b);
			to_frame (work->scar, edge.a, m);
			edge.back = m[2] < -0.5 * work->deep;
			/* so that the hole is on its left, seen from outside */
			if (v[0] >= 0.0 ? (v[1] >= 0.0) : (v[1] >= 0.0 && v[2] >= 0.0))
			{
				gdouble swap[3];

				memcpy (swap, edge.a, sizeof swap);
				memcpy (edge.a, edge.b, sizeof swap);
				memcpy (edge.b, swap, sizeof swap);
			}
			g_array_append_val (edges, edge);
		}
		/* what stays */
		if (n_in >= 3)
		{
			put_triangle (work, (gint) index, &old, in[0], in[1], in[2]);
			if (n_in == 4)
				put_triangle (work, -1, &old, in[0], in[2], in[3]);
		}
		if (kind < 0)
		{
			if (n_in < 3)
				g_array_append_val (gone, index);
			continue;
		}
		like.kind = (guint8) kind;
		if (n_out >= 3)
		{
			put_triangle (work, n_in < 3 ? (gint) index : -1, &like, out[0], out[1], out[2]);
			if (n_out == 4)
				put_triangle (work, -1, &like, out[0], out[2], out[3]);
		}
	}
	/* the last ones first, so that numbers stay right */
	for (i = gone->len; i > 0; i--)
	{
		const guint index = g_array_index (gone, guint, i - 1u);

		T (work->skin, index)->v[0] = T (work->skin, index)->v[1] = T (work->skin, index)->v[2] = 0;
	}
	g_hash_table_remove_all (work->halves);
	find_near (work);
}

/* triangles without area fall out */
static void
drop_empty (FailureSkin *self)
{
	guint kept = 0;
	guint i;

	for (i = 0; i < self->triangles->len; i++)
	{
		const SkinTriangle *t = T (self, i);

		if (t->v[0] == t->v[1] || t->v[1] == t->v[2] || t->v[0] == t->v[2])
			continue;
		*T (self, kept) = *t;
		kept++;
	}
	g_array_set_size (self->triangles, kept);
}

/* ==========================================================================
 * Moving
 * ========================================================================== */

static void
push_down (Work *work)
{
	const FailureScar *scar = work->scar;
	const gdouble      high = height_of (work);
	const gdouble      way[3] = { scar->way[0], scar->way[1], MIN (scar->way[2], -0.05) };
	guint              i;
	guint              k;

	for (i = 0; i < work->near->len; i++)
	{
		SkinTriangle *triangle = T (work->skin, g_array_index (work->near, guint, i));

		for (k = 0; k < 3; k++)
			V (work->skin, triangle->v[k])->moved = FALSE;
	}
	for (i = 0; i < work->near->len; i++)
	{
		SkinTriangle *triangle = T (work->skin, g_array_index (work->near, guint, i));

		for (k = 0; k < 3; k++)
		{
			SkinVertex *vertex = V (work->skin, triangle->v[k]);
			gdouble     q[3];
			gdouble     hit;
			gdouble     far;
			gdouble     dent;
			gdouble     to;

			if (vertex->moved)
				continue;
			vertex->moved = TRUE;
			to_frame (scar, vertex->p, q);
			if (fabs (q[0]) > work->reach || fabs (q[1]) > work->reach || q[2] > high || q[2] < -work->deep - high)
				continue;
			_lrg_failure_scar_missing (scar, &work->shape, q[0], q[1], &hit, &far);
			dent = _lrg_failure_scar_dent (scar, q[0], q[1]);
			to = q[2];
			if (failure_scar_slid (scar) && hit > 0.0 && !scar->inside_out)
			{
				/* a groove goes along with the shape, which has corners it would come out
				 * of between them, and runs out at its ends */
				const gdouble t = (q[0] * scar->line[0] + q[1] * scar->line[1]) / (scar->line[0] * scar->line[0] + scar->line[1] * scar->line[1]);

				hit *= MAX (1.0 - 0.5 * t * t, 0.0);
				if (q[2] >= -0.5 * work->deep)
					to = q[2] - hit;
			}
			else if (!scar->inside_out && q[2] >= -0.5 * work->deep)
				to = hit > 0.0 ? MIN (q[2], -hit) : q[2] - hit;
			else if (far > 0.0)
				to = MAX (q[2], far - work->deep);
			/* round a hole in a sheet it is drawn in like a funnel */
			if (scar->mark.petals > 0 && scar->mark.open_radius > 0.0)
			{
				const gdouble a = scar->mark.open_radius;
				const gdouble out = 1.0 - (hypot (q[0], q[1]) - a) / (0.6 * a);

				if (out > 0.0)
					dent += 0.55 * a * MIN (out, 1.0) * MIN (out, 1.0);
			}
			/* less light the deeper it is in what is not wide */
			if (fabs (q[2] - to) > 1e-4)
			{
				const LrgFailureMark *mark = &scar->mark;
				const gdouble         deep = fabs (to - q[2]);
				const gdouble         wide = to > q[2] ? MAX (mark->scab_radius, mark->exit_radius)
				                             : mark->stuck && deep > 1.05 * mark->crater_depth ? mark->radius : mark->crater_radius;
				const gdouble         t = deep / MAX (0.9 * wide, 1e-6);

				vertex->light = (gfloat) MAX (1.0 / (1.0 + t * t), 0.002);
			}
			q[0] -= dent * way[0] / way[2];
			q[1] -= dent * way[1] / way[2];
			q[2] = to - dent;
			from_frame (scar, q, vertex->p);
		}
	}
}

static void
add_loose (FailureSkin   *self,
           const gdouble *a,
           const gdouble *b,
           const gdouble *c,
           guint16        slot,
           guint8         kind)
{
	const gdouble *corner[3] = { a, b, c };
	SkinTriangle   triangle;
	guint          i;
	guint          k;

	memset (&triangle, 0, sizeof triangle);
	triangle.slot = slot;
	triangle.kind = kind;
	for (i = 0; i < 3; i++)
	{
		SkinVertex vertex;

		memset (&vertex, 0, sizeof vertex);
		vertex.light = kind == KIND_CRACK ? 1.0f : 0.35f;
		for (k = 0; k < 3; k++)
			vertex.p[k] = corner[i][k];
		vertex.weld = self->n_welds++;
		triangle.v[i] = self->vertices->len;
		g_array_append_val (self->vertices, vertex);
	}
	g_array_append_val (self->triangles, triangle);
}

/* from the edge of a hole in front to that behind */
static void
line_hole (Work   *work,
           GArray *edges)
{
	const FailureScar *scar = work->scar;
	const guint        n_bins = 48;
	gdouble            bins[48];
	guint              counts[48];
	const gboolean     hollow = work->skin->wall > 0.0;
	guint              i;
	guint              k;
	gdouble            mean = 0.0;
	guint              n_back = 0;

	memset (bins, 0, sizeof bins);
	memset (counts, 0, sizeof counts);
	for (i = 0; i < edges->len; i++)
	{
		const Edge *edge = &g_array_index (edges, Edge, i);
		gdouble     q[3];

		if (!edge->back)
			continue;
		to_frame (scar, edge->a, q);
		k = (guint) ((atan2 (q[1], q[0]) / (2.0 * G_PI) + 0.5) * n_bins) % n_bins;
		bins[k] += q[2];
		counts[k]++;
		mean += q[2];
		n_back++;
	}
	mean = n_back > 0 ? mean / n_back : -work->deep;
	for (i = 0; i < edges->len; i++)
	{
		const Edge *edge = &g_array_index (edges, Edge, i);
		gdouble     low[2][3];
		guint       end;

		if (edge->back && !hollow)
			continue;
		for (end = 0; end < 2; end++)
		{
			gdouble q[3];
			gdouble dent;
			gdouble hit;
			gdouble far;

			to_frame (scar, end == 0 ? edge->a : edge->b, q);
			k = (guint) ((atan2 (q[1], q[0]) / (2.0 * G_PI) + 0.5) * n_bins) % n_bins;
			_lrg_failure_scar_missing (scar, &work->shape, q[0], q[1], &hit, &far);
			dent = _lrg_failure_scar_dent (scar, q[0], q[1]) + (scar->mark.petals > 0 ? 0.55 * scar->mark.open_radius : 0.0);
			if (hollow)
				/* behind the skin, or before it when it came from inside */
				q[2] += scar->inside_out ? work->skin->wall : -work->skin->wall;
			else
				q[2] = counts[k] > 0 ? bins[k] / counts[k] : mean;
			if (!hollow && far > 0.0)
				q[2] = MAX (q[2], far - work->deep);
			q[2] -= dent;
			from_frame (scar, q, low[end]);
		}
		{
			gdouble top[2][3];

			for (end = 0; end < 2; end++)
			{
				gdouble q[3];
				gdouble dent;
				gdouble hit;
				gdouble far;

				to_frame (scar, end == 0 ? edge->a : edge->b, q);
				_lrg_failure_scar_missing (scar, &work->shape, q[0], q[1], &hit, &far);
				dent = _lrg_failure_scar_dent (scar, q[0], q[1]) + (scar->mark.petals > 0 ? 0.55 * scar->mark.open_radius : 0.0);
				if (!scar->inside_out && hit > 0.0)
					q[2] = MIN (q[2], -hit);
				q[2] -= dent;
				from_frame (scar, q, top[end]);
			}
			add_loose (work->skin, top[0], top[1], low[1], 0, KIND_INSIDE);
			add_loose (work->skin, top[0], low[1], low[0], 0, KIND_INSIDE);
		}
	}
}

/* corners that moved, and those beside them, get new normals */
static void
turn_normals (Work *work)
{
	FailureSkin       *self = work->skin;
	g_autofree gfloat *sums = g_new0 (gfloat, 3u * MAX (self->vertices->len, 1u));
	guint              i;
	guint              k;

	for (i = 0; i < work->near->len; i++)
	{
		const SkinTriangle *t = T (self, g_array_index (work->near, guint, i));
		const gdouble      *a = V (self, t->v[0])->p;
		const gdouble      *b = V (self, t->v[1])->p;
		const gdouble      *c = V (self, t->v[2])->p;
		const gdouble       e[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		const gdouble       f[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		const gdouble       n[3] = { e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0] };

		if (t->kind != KIND_SKIN)
			continue;
		for (k = 0; k < 9; k++)
			sums[3u * t->v[k / 3u] + k % 3u] += (gfloat) (n[k % 3u] * 1e6);
	}
	for (i = 0; i < work->near->len; i++)
	{
		const SkinTriangle *t = T (self, g_array_index (work->near, guint, i));

		for (k = 0; k < 3; k++)
		{
			const gfloat *n = sums + 3u * t->v[k];
			SkinVertex   *vertex = V (self, t->v[k]);
			const gdouble length = sqrt ((gdouble) n[0] * n[0] + (gdouble) n[1] * n[1] + (gdouble) n[2] * n[2]);
			gdouble       q[3];

			if (t->kind != KIND_SKIN || !(length > 0.0))
				continue;
			/* not at the rim of what was looked at: there half of its faces are missing */
			to_frame (work->scar, vertex->p, q);
			if (hypot (q[0], q[1]) > 0.98 * work->reach)
				continue;
			vertex->n[0] = (gfloat) (n[0] / length);
			vertex->n[1] = (gfloat) (n[1] / length);
			vertex->n[2] = (gfloat) (n[2] / length);
		}
	}
}

/* ==========================================================================
 * Cracks, drawn on the surface
 * ========================================================================== */

/* the height of the skin at a place of the frame of the hit */
static gboolean
height_at (const Work *work,
           gdouble     x,
           gdouble     y,
           gdouble    *out)
{
	gdouble best = -G_MAXDOUBLE;
	guint   i;

	for (i = 0; i < work->near->len; i++)
	{
		const SkinTriangle *t = T (work->skin, g_array_index (work->near, guint, i));
		gdouble             q[3][3];
		gdouble             area;
		gdouble             u;
		gdouble             v;
		guint               k;

		if (t->kind == KIND_CRACK)
			continue;
		for (k = 0; k < 3; k++)
			to_frame (work->scar, V (work->skin, t->v[k])->p, q[k]);
		area = (q[1][0] - q[0][0]) * (q[2][1] - q[0][1]) - (q[1][1] - q[0][1]) * (q[2][0] - q[0][0]);
		if (!(area > 1e-14))
			continue;
		u = ((x - q[0][0]) * (q[2][1] - q[0][1]) - (y - q[0][1]) * (q[2][0] - q[0][0])) / area;
		v = ((q[1][0] - q[0][0]) * (y - q[0][1]) - (q[1][1] - q[0][1]) * (x - q[0][0])) / area;
		if (u < -1e-9 || v < -1e-9 || u + v > 1.0 + 1e-9)
			continue;
		best = MAX (best, q[0][2] + u * (q[1][2] - q[0][2]) + v * (q[2][2] - q[0][2]));
	}
	*out = best;
	return best > -0.5 * work->deep - height_of (work) && best > -G_MAXDOUBLE;
}

static void
draw_cracks (Work *work)
{
	const LrgFailureMark *mark = &work->scar->mark;
	const guint           n = MIN (mark->cracks, 24u);
	const guint           steps = 8;
	const gdouble         begin = MAX (MAX (mark->open_radius, mark->crater_radius) * 0.85, 1e-4);
	guint64               luck = work->scar->seed ^ 0x6372616bu;
	const gdouble         turn = 2.0 * G_PI * failure_unit (&luck);
	guint                 i;
	guint                 k;

	if (n == 0 || !(mark->crack_length > begin) || work->scar->inside_out)
		return;
	for (i = 0; i < n; i++)
	{
		const gdouble length = mark->crack_length * (0.45 + 0.55 * failure_unit (&luck));
		gdouble       heading = turn + 2.0 * G_PI * (i + 0.55 * (failure_unit (&luck) - 0.5)) / n;
		gdouble       at[3] = { begin * cos (heading), begin * sin (heading), 0.0 };

		if (!height_at (work, at[0], at[1], &at[2]))
			continue;
		for (k = 0; k < steps; k++)
		{
			const gdouble step = (length - begin) * (2.0 * k + 1.0) / (steps * steps);
			const gdouble half[2] = { 2.5e-4 * (1.0 - 0.7 * k / steps), 2.5e-4 * (1.0 - 0.7 * (k + 1.0) / steps) };
			gdouble       to[3];
			gdouble       q[4][3];
			gdouble       p[4][3];
			guint         c;

			heading += (work->shape.rough ? 0.55 : 0.12) * (failure_unit (&luck) - 0.5);
			to[0] = at[0] + step * cos (heading);
			to[1] = at[1] + step * sin (heading);
			if (hypot (to[0], to[1]) > work->reach || !height_at (work, to[0], to[1], &to[2]))
				break;
			for (c = 0; c < 4; c++)
			{
				const gdouble *end = c == 0 || c == 3 ? at : to;
				const gdouble  side = (c < 2 ? -1.0 : 1.0) * half[c == 0 || c == 3 ? 0 : 1];

				q[c][0] = end[0] - side * sin (heading);
				q[c][1] = end[1] + side * cos (heading);
				q[c][2] = end[2] + 1.5e-4;
				from_frame (work->scar, q[c], p[c]);
			}
			add_loose (work->skin, p[0], p[1], p[2], 0, KIND_CRACK);
			add_loose (work->skin, p[0], p[2], p[3], 0, KIND_CRACK);
			memcpy (at, to, sizeof at);
		}
	}
}

/* ==========================================================================
 * All of it
 * ========================================================================== */

void
_lrg_failure_skin_add (FailureSkin        *self,
                       const FailureScar  *scar,
                       const FailureShape *shape)
{
	const LrgFailureMark *mark = &scar->mark;
	FailureScar           own = *scar;
	Work                  work;

	self->n_scars++;
	own.at[0] = own.at[1] = 0.0;
	own.side = 1.0;
	memset (&work, 0, sizeof work);
	work.skin = self;
	work.scar = &own;
	work.shape = *shape;
	work.shape.thick = MAX (scar->deep, 1e-6);
	work.shape.grain = 0.0;
	work.deep = work.shape.thick;
	_lrg_failure_scar_prepare (&own, &work.shape);
	/* cracks lie on what is there: they need no finer triangles */
	work.reach = own.reach * 1.02 + 1e-4;
	if (mark->cracks > 0)
		work.reach = MAX (work.reach, 1.05 * mark->crack_length);
	work.near = g_array_new (FALSE, FALSE, sizeof (guint));
	work.halves = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	find_near (&work);
	refine (&work);
	work.reach = own.reach * 1.02 + 1e-4;
	find_near (&work);
	{
		g_autoptr(GArray) edges = g_array_new (FALSE, FALSE, sizeof (Edge));

		if (mark->through && mark->open_radius > 0.0)
			cut_along (&work, value_open, -1, edges);
		if (mark->crater_depth > 0.0 || mark->stuck)
			cut_along (&work, value_front, KIND_INSIDE, NULL);
		if (mark->scab_depth > 0.0 || (mark->through && mark->cracks > 0))
			cut_along (&work, value_back, KIND_INSIDE, NULL);
		push_down (&work);
		line_hole (&work, edges);
	}
	turn_normals (&work);
	if (mark->cracks > 0)
	{
		work.reach = MAX (work.reach, 1.05 * mark->crack_length);
		find_near (&work);
		draw_cracks (&work);
	}
	drop_empty (self);
	g_array_unref (work.near);
	g_hash_table_unref (work.halves);
}

LrgMeshData *
_lrg_failure_skin_make_mesh (const FailureSkin *self)
{
	static const gfloat   open_light[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	LrgMeshData          *mesh = lrg_mesh_data_new ();
	const guint           n_slots = self->n_slots + 2u;
	g_autofree guint32   *numbers = g_new0 (guint32, MAX (self->vertices->len, 1u));
	g_autoptr(GArray)     positions = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), 3u * self->vertices->len);
	g_autoptr(GArray)     normals = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), 3u * self->vertices->len);
	g_autoptr(GArray)     uvs = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), 2u * self->vertices->len);
	g_autoptr(GArray)     colors = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), 4u * self->vertices->len);
	g_autoptr(GPtrArray)  slots = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	guint                 i;
	guint                 k;

	for (i = 0; i < n_slots; i++)
		g_ptr_array_add (slots, g_array_new (FALSE, FALSE, sizeof (guint32)));
	for (i = 0; i < self->triangles->len; i++)
	{
		const SkinTriangle *t = T (self, i);
		GArray             *into = g_ptr_array_index (slots, t->kind == KIND_SKIN ? t->slot : self->n_slots + t->kind - 1u);

		if (t->kind == KIND_SKIN)
			for (k = 0; k < 3; k++)
			{
				const SkinVertex *vertex = V (self, t->v[k]);
				guint32           index;

				if (numbers[t->v[k]] == 0)
				{
					const gfloat p[3] = { (gfloat) vertex->p[0], (gfloat) vertex->p[1], (gfloat) vertex->p[2] };

					g_array_append_vals (positions, p, 3);
					g_array_append_vals (normals, vertex->n, 3);
					g_array_append_vals (uvs, vertex->uv, 2);
					g_array_append_vals (colors, open_light, 4);
					numbers[t->v[k]] = positions->len / 3u;
				}
				index = numbers[t->v[k]] - 1u;
				g_array_append_val (into, index);
			}
		else
		{
			const gdouble *a = V (self, t->v[0])->p;
			const gdouble *b = V (self, t->v[1])->p;
			const gdouble *c = V (self, t->v[2])->p;
			const gdouble  e[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
			const gdouble  f[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
			gfloat         n[3] = { (gfloat) (e[1] * f[2] - e[2] * f[1]), (gfloat) (e[2] * f[0] - e[0] * f[2]), (gfloat) (e[0] * f[1] - e[1] * f[0]) };
			const gdouble  length = sqrt ((gdouble) n[0] * n[0] + (gdouble) n[1] * n[1] + (gdouble) n[2] * n[2]);

			if (!(length > 1e-16))
				continue;
			for (k = 0; k < 3; k++)
				n[k] = (gfloat) (n[k] / length);
			for (k = 0; k < 3; k++)
			{
				const gdouble *v = V (self, t->v[k])->p;
				const gfloat   p[3] = { (gfloat) v[0], (gfloat) v[1], (gfloat) v[2] };
				const gfloat   uv[2] = { 2.0f * (p[0] + p[2]), 2.0f * (p[1] + p[2]) };
				const guint32  index = positions->len / 3u;

				g_array_append_vals (positions, p, 3);
				g_array_append_vals (normals, n, 3);
				g_array_append_vals (uvs, uv, 2);
				{
					/* of the wall of a bore, that runs from the day into the dark, the mean */
					const gfloat light = _lrg_failure_light_of (V (self, t->v[0])->light, V (self, t->v[1])->light, V (self, t->v[2])->light);
					const gfloat color[4] = { light, light, light, 1.0f };

					g_array_append_vals (colors, color, 4);
				}
				g_array_append_val (into, index);
			}
		}
	}
	(void) lrg_mesh_data_add_vertices (mesh, (const gfloat *) positions->data, positions->len);
	(void) lrg_mesh_data_set_normals (mesh, (const gfloat *) normals->data, normals->len);
	(void) lrg_mesh_data_set_uvs (mesh, (const gfloat *) uvs->data, uvs->len);
	(void) lrg_mesh_data_set_colors (mesh, (const gfloat *) colors->data, colors->len);
	for (i = 0; i < n_slots; i++)
	{
		const GArray *indices = g_ptr_array_index (slots, i);
		const gchar  *name = i < self->n_slots ? self->slot_names[i] : i == self->n_slots ? "inside" : "crack";

		if (indices->len > 0)
		{
			(void) lrg_mesh_data_begin_submesh (mesh, name, i);
			(void) lrg_mesh_data_add_indices (mesh, (const guint32 *) indices->data, indices->len);
		}
		lrg_mesh_data_set_material_slot_name (mesh, i, name);
	}
	return mesh;
}

/* ==========================================================================
 * A line through a mesh
 * ========================================================================== */

static gint
compare_crossings (gconstpointer a,
                   gconstpointer b)
{
	const FailureCrossing *l = a;
	const FailureCrossing *r = b;

	return l->way < r->way ? -1 : l->way > r->way;
}

/* where a line goes through the faces of @mesh, the nearest first */
GArray *
_lrg_failure_mesh_cross (const LrgMeshData *mesh,
                         const gdouble     *from,
                         const gdouble     *way)
{
	GArray        *out = g_array_new (FALSE, FALSE, sizeof (FailureCrossing));
	gsize          n_floats = 0;
	gsize          n_indices = 0;
	const gfloat  *p = lrg_mesh_data_get_positions (mesh, &n_floats);
	const guint32 *t = lrg_mesh_data_get_indices (mesh, &n_indices);
	const guint    n = (guint) (n_floats / 3u);
	guint          i;
	guint          k;
	guint          kept;

	for (i = 0; i + 2u < n_indices; i += 3u)
	{
		const gfloat   *a;
		const gfloat   *b;
		const gfloat   *c;
		FailureCrossing crossing;
		gdouble         e[3];
		gdouble         f[3];
		gdouble         normal[3];
		gdouble         h[3];
		gdouble         s[3];
		gdouble         q[3];
		gdouble         det;
		gdouble         u;
		gdouble         v;
		gdouble         length;

		if (t[i] >= n || t[i + 1u] >= n || t[i + 2u] >= n)
			continue;
		a = p + 3u * t[i];
		b = p + 3u * t[i + 1u];
		c = p + 3u * t[i + 2u];
		for (k = 0; k < 3; k++)
		{
			e[k] = (gdouble) b[k] - a[k];
			f[k] = (gdouble) c[k] - a[k];
			s[k] = from[k] - a[k];
		}
		h[0] = way[1] * f[2] - way[2] * f[1];
		h[1] = way[2] * f[0] - way[0] * f[2];
		h[2] = way[0] * f[1] - way[1] * f[0];
		det = e[0] * h[0] + e[1] * h[1] + e[2] * h[2];
		normal[0] = e[1] * f[2] - e[2] * f[1];
		normal[1] = e[2] * f[0] - e[0] * f[2];
		normal[2] = e[0] * f[1] - e[1] * f[0];
		length = sqrt (normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
		if (!(length > 0.0) || fabs (det) < 1e-9 * length)
			continue;
		u = (s[0] * h[0] + s[1] * h[1] + s[2] * h[2]) / det;
		if (!(u >= -1e-7) || u > 1.0 + 1e-7)
			continue;
		q[0] = s[1] * e[2] - s[2] * e[1];
		q[1] = s[2] * e[0] - s[0] * e[2];
		q[2] = s[0] * e[1] - s[1] * e[0];
		v = (way[0] * q[0] + way[1] * q[1] + way[2] * q[2]) / det;
		if (!(v >= -1e-7) || u + v > 1.0 + 1e-7)
			continue;
		crossing.way = (f[0] * q[0] + f[1] * q[1] + f[2] * q[2]) / det;
		for (k = 0; k < 3; k++)
			crossing.normal[k] = normal[k] / length;
		crossing.enters = det > 0.0;
		g_array_append_val (out, crossing);
	}
	g_array_sort (out, compare_crossings);
	/* a line through an edge meets both of its triangles */
	kept = 0;
	for (i = 0; i < out->len; i++)
	{
		const FailureCrossing here = g_array_index (out, FailureCrossing, i);

		if (kept > 0 && here.way - g_array_index (out, FailureCrossing, kept - 1u).way < 1e-6
		    && here.enters == g_array_index (out, FailureCrossing, kept - 1u).enters)
			continue;
		g_array_index (out, FailureCrossing, kept) = here;
		kept++;
	}
	g_array_set_size (out, kept);
	return out;
}
