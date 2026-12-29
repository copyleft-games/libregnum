/* lrg-person-skin.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The middle level of detail of somebody, moved by their flesh and then by their bones, as
 * the graphics card does it with what is drawn.  It is worked out only in frames in which
 * something is near enough to lie on it, and then once.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../animation/lrg-rig-private.h"
#include "../scene/lrg-mesh-data.h"
#include "../scene/lrg-mesh-surface.h"
#include "../soft/lrg-flesh-private.h"
#include "lrg-person-hair-private.h"
#include "lrg-person-private.h"
#include "../scene/lrg-texel-map-private.h"
#include "lrg-person-skin-private.h"

#define REACH    LRG_PERSON_SKIN_REACH
#define LEVEL    (0u)         /* of detail: that of who is near */
#define UNDER    (0.022f)     /* m: skin that has clothes this near over it is not met */
#define UNDER_HAIR (0.012f)   /* m: and for hair */
#define HAIR_NEAR  (0.040f)   /* m from skin within which hair lies on it */
#define HAIR_THICK (0.014f)   /* m that hair is thick where cloth lies on it (a guess: 100000 hairs of 25 cm pressed to a tenth of their room) */
#define LIMB (0.12f)          /* m: thicker is no arm */
#define HEM      (0.07f)      /* m */
#define LONGEST  (0.05f)      /* m: of an edge; a face is found by its corners, within REACH */
#define WELD     (1e-4f)      /* m */
#define LAIN_ON  (G_MAXUINT32 - 1u)  /* a mark: they lie on it, or it is between two of their limbs */
#define THROUGH  (0.2f)       /* m: as far as something may be in a body and still belong on it */
#define HARDLY   (0.04f)      /* m */
#define AROUND   (0.45f)      /* m from a bone at which its skin may be */
#define MOST_CELLS (60000.0f)
#define FASTEST  (8.0f)       /* m/s of skin that takes cloth along: more is a jump */

struct _PersonSkin
{
	gint      others;         /* who use it besides its owner */
	LrgFlesh *flesh;          /* nullable */
	LrgRig   *rig;
	gfloat    swell;
	guint     n;              /* places */
	guint     n_faces;
	gfloat   *rest;           /* 3 */
	gfloat   *rest_normals;   /* 3 */
	guint16  *joints;         /* 4 */
	gfloat   *weights;        /* 4 */
	gint16   *who;            /* 4: columns of flesh */
	gfloat   *share;          /* 4 */
	guint32  *faces;          /* 3 */
	guint32  *first;          /* of each place in @around; n + 1 */
	guint32  *around;         /* faces round it */

	guint     n_bones;
	gfloat   *palette;        /* 16 a bone */
	gfloat   *before;
	gfloat    dt;             /* s between them, 0: there was none before */
	gboolean  posed;
	gboolean  stale;

	/* as it stands */
	gfloat   *moved;          /* 3, on the body as it was made */
	gfloat   *at;             /* 3, in the world */
	gfloat   *velocity;       /* 3 */
	gfloat   *normals;        /* 3 */
	gfloat    low[3];         /* of the grid */
	guint     size[3];
	GArray   *beds;           /* nullable */
	GArray   *cells;          /* guint32: first of each in @listed */
	guint32  *listed;
	gfloat    edge;           /* m, of a cell */
	gfloat   *sorted;         /* where those are, in that order */

	gfloat   *pad;            /* m that hair holds cloth off, nullable */

	/* of one made for hair */
	guint16  *most;           /* the bone that moves each place most */
	gfloat   *reach;          /* m from the joint of each bone to its farthest place */
	guint8   *is_out;         /* places that are nowhere near */
	gfloat   *round;          /* m: half as thick as a limb or a finger is there, 0: flat enough */
};

static void
cross (const gfloat *a,
       const gfloat *b,
       gfloat       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

static gfloat
dot (const gfloat *a,
     const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static gfloat
unit (gfloat *v)
{
	const gfloat l = sqrtf (dot (v, v));
	guint        k;

	for (k = 0; k < 3 && l > 1e-12f; k++)
		v[k] /= l;
	return l;
}

/* ==========================================================================
 * What it is made of
 * ========================================================================== */

typedef struct
{
	GArray     *rest;
	GArray     *joints;
	GArray     *weights;
	GArray     *faces;
	GHashTable *known;        /* place -> number + 1, within one part */
} Sewn;

static guint32
sew (Sewn              *in,
     const LrgMeshData *mesh,
     guint32            v)
{
	const gfloat  *p = lrg_mesh_data_get_positions (mesh, NULL) + 3 * (gsize) v;
	const guint16 *joints = lrg_mesh_data_get_joints (mesh, NULL);
	const gfloat  *weights = lrg_mesh_data_get_weights (mesh, NULL);
	const gint64   a = (gint64) floorf (p[0] / WELD), b = (gint64) floorf (p[1] / WELD), c = (gint64) floorf (p[2] / WELD);
	gint64        *key = g_new (gint64, 1);
	guint          number;

	*key = ((a & 0x1fffff) << 42) | ((b & 0x1fffff) << 21) | (c & 0x1fffff);
	number = GPOINTER_TO_UINT (g_hash_table_lookup (in->known, key));
	if (number > 0)
	{
		g_free (key);
		return number - 1;
	}
	number = in->rest->len / 3;
	g_array_append_vals (in->rest, p, 3);
	g_array_append_vals (in->joints, joints + 4 * (gsize) v, 4);
	g_array_append_vals (in->weights, weights + 4 * (gsize) v, 4);
	g_hash_table_insert (in->known, key, GUINT_TO_POINTER (number + 1));
	return number;
}

/* the place half way between two, once for each pair */
static guint32
halve (Sewn       *in,
       GHashTable *halves,
       guint32     a,
       guint32     b)
{
	const guint64 key = ((guint64) MIN (a, b) << 32) | MAX (a, b);
	const guint32 ends[2] = { a, b };
	guint16       joints[8], out_joints[4] = { 0, 0, 0, 0 };
	gfloat        weights[8], out_weights[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, p[3], all = 0.0f;
	gint64       *own;
	guint         number = GPOINTER_TO_UINT (g_hash_table_lookup (halves, &key)), n = 0, e, i, k;

	if (number > 0)
		return number - 1;
	for (k = 0; k < 3; k++)
		p[k] = 0.5f * (g_array_index (in->rest, gfloat, 3 * a + k) + g_array_index (in->rest, gfloat, 3 * b + k));
	for (e = 0; e < 2; e++)
		for (k = 0; k < 4; k++)
		{
			const guint16 joint = g_array_index (in->joints, guint16, 4 * ends[e] + k);
			const gfloat  w = g_array_index (in->weights, gfloat, 4 * ends[e] + k);

			for (i = 0; i < n && joints[i] != joint; i++)
				;
			if (i == n)
			{
				joints[n] = joint;
				weights[n++] = 0.0f;
			}
			weights[i] += 0.5f * w;
		}
	/* the four that hold it most */
	for (k = 0; k < 4 && k < n; k++)
	{
		guint most = 0;

		for (i = 1; i < n; i++)
			if (weights[i] > weights[most])
				most = i;
		out_joints[k] = joints[most];
		out_weights[k] = MAX (weights[most], 0.0f);
		weights[most] = -1.0f;
		all += out_weights[k];
	}
	for (k = 0; k < 4 && all > 0.0f; k++)
		out_weights[k] /= all;
	number = in->rest->len / 3;
	g_array_append_vals (in->rest, p, 3);
	g_array_append_vals (in->joints, out_joints, 4);
	g_array_append_vals (in->weights, out_weights, 4);
	own = g_new (gint64, 1);
	memcpy (own, &key, sizeof *own);
	g_hash_table_insert (halves, own, GUINT_TO_POINTER (number + 1));
	return number;
}

/* Trousers have faces as long as a thigh.  Whether an edge is halved goes by the edge alone,
 * so that both of its faces agree and no slit opens. */
static void
halve_long_edges (Sewn *in)
{
	guint turn, f, k, j;

	for (turn = 0; turn < 5; turn++)
	{
		g_autoptr(GHashTable) halves = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
		GArray               *faces = g_array_sized_new (FALSE, FALSE, sizeof (guint32), in->faces->len);

		for (f = 0; f + 2 < in->faces->len; f += 3)
		{
			guint32  t[3], half[3];
			gboolean is_long[3];
			guint    many = 0;

			for (k = 0; k < 3; k++)
				t[k] = g_array_index (in->faces, guint32, f + k);
			for (k = 0; k < 3; k++)
			{
				gfloat d = 0.0f;

				for (j = 0; j < 3; j++)
				{
					const gfloat x = g_array_index (in->rest, gfloat, 3 * t[k] + j) - g_array_index (in->rest, gfloat, 3 * t[(k + 1) % 3] + j);

					d += x * x;
				}
				is_long[k] = d > LONGEST * LONGEST;
				many += is_long[k];
				half[k] = is_long[k] ? halve (in, halves, t[k], t[(k + 1) % 3]) : 0;
			}
			if (many == 0)
				g_array_append_vals (faces, t, 3);
			else if (many == 3)
			{
				const guint32 own[12] = { t[0], half[0], half[2], half[0], t[1], half[1], half[2], half[1], t[2], half[0], half[1], half[2] };

				g_array_append_vals (faces, own, 12);
			}
			else
			{
				/* turned so that edge 0 is halved, and with two of them edge 1 as well */
				for (k = 0; !(is_long[k] && (many == 1 || is_long[(k + 1) % 3])); k++)
					;
				if (many == 1)
				{
					const guint32 own[6] = { t[k], half[k], t[(k + 2) % 3], half[k], t[(k + 1) % 3], t[(k + 2) % 3] };

					g_array_append_vals (faces, own, 6);
				}
				else
				{
					const guint32 a = t[k], b = t[(k + 1) % 3], c = t[(k + 2) % 3], ab = half[k], bc = half[(k + 1) % 3];
					const guint32 own[9] = { ab, b, bc, a, ab, bc, a, bc, c };

					g_array_append_vals (faces, own, 9);
				}
			}
		}
		g_array_unref (in->faces);
		in->faces = faces;
		if (g_hash_table_size (halves) == 0)
			break;
	}
}

/* Something of the body lies between this face and the open: a shirt over skin, or the
 * inside of a shirt.  From below whatever is outermost, one looks at the back of it. */
static gboolean
is_under (LrgMeshSurface *all,
          const gfloat   *a,
          const gfloat   *b,
          const gfloat   *c,
          gfloat          room)
{
	gfloat       u[3], v[3], n[3], from[3];
	LrgMeshPoint hit;
	guint        k;

	for (k = 0; k < 3; k++)
	{
		u[k] = b[k] - a[k];
		v[k] = c[k] - a[k];
	}
	cross (u, v, n);
	if (unit (n) < 1e-12f)
		return TRUE;
	for (k = 0; k < 3; k++)
		from[k] = (a[k] + b[k] + c[k]) / 3.0f + 5e-4f * n[k];
	return lrg_mesh_surface_ray_cast (all, from, n, room, &hit) && (hit.backface || hit.distance < 0.6f * room);
}

/* Whether what is seen of this part comes as near as a hem goes up when somebody bends or
 * lies down: then it is bare. */
static gboolean
is_at_hem (const gfloat  *p,
           const guint32 *t,
           gsize          n_t,
           const guint8  *under,
           const gfloat  *at)
{
	gsize f;

	/* one of three is enough: they are millimetres apart */
	for (f = 0; f + 2 < n_t; f += 9)
	{
		const gfloat *q = p + 3 * (gsize) t[f];

		if (!under[f / 3] && (q[0] - at[0]) * (q[0] - at[0]) + (q[1] - at[1]) * (q[1] - at[1]) + (q[2] - at[2]) * (q[2] - at[2]) < HEM * HEM)
			return TRUE;
	}
	return FALSE;
}

static void
list_faces (PersonSkin *self)
{
	guint f, k, v;

	self->first = g_new0 (guint32, self->n + 1);
	self->around = g_new (guint32, 3 * MAX (self->n_faces, 1u));
	for (f = 0; f < 3 * self->n_faces; f++)
		self->first[self->faces[f] + 1]++;
	for (v = 0; v < self->n; v++)
		self->first[v + 1] += self->first[v];
	{
		g_autofree guint32 *next = g_memdup2 (self->first, self->n * sizeof (guint32));

		for (f = 0; f < self->n_faces; f++)
			for (k = 0; k < 3; k++)
				self->around[next[self->faces[3 * f + k]]++] = f;
	}
}

static void
find_normals (const PersonSkin *self,
              const gfloat     *at,
              gfloat           *normals)
{
	guint f, k, j;

	memset (normals, 0, 3 * (gsize) self->n * sizeof *normals);
	for (f = 0; f < self->n_faces; f++)
	{
		const guint32 *t = self->faces + 3 * f;
		gfloat         u[3], v[3], n[3];

		for (k = 0; k < 3; k++)
		{
			u[k] = at[3 * t[1] + k] - at[3 * t[0] + k];
			v[k] = at[3 * t[2] + k] - at[3 * t[0] + k];
		}
		cross (u, v, n);
		for (j = 0; j < 3; j++)
			for (k = 0; k < 3; k++)
				normals[3 * t[j] + k] += n[k];
	}
	for (f = 0; f < self->n; f++)
		(void) unit (normals + 3 * f);
}

static void find_round (PersonSkin *self, LrgMeshSurface *all);

/* A person with all clothes on as one surface, and which of its triangles lie under others: what
 * hair lies on asks for it, and what cloth does.  Found once for each person, for that takes long. */
typedef struct
{
	GMutex          lock;
	LrgMeshSurface *surface;     /* NULL: there is nothing */
	gboolean        made;
	guint8        **under[2];    /* by part and triangle: for cloth, for hair */
	guint           n_parts;
} Everything;

typedef struct
{
	LrgMeshSurface *surface;
	const gfloat   *p;
	const guint32  *t;
	gfloat          room;
	guint8         *under;
} Looking;

static void
free_everything (gpointer data)
{
	Everything *all = data;
	guint       i, k;

	for (k = 0; k < 2; k++)
	{
		for (i = 0; all->under[k] != NULL && i < all->n_parts; i++)
			g_free (all->under[k][i]);
		g_free (all->under[k]);
	}
	g_clear_object (&all->surface);
	g_mutex_clear (&all->lock);
	g_free (all);
}

static void
look_range (gsize    first,
            gsize    last,
            gpointer data)
{
	const Looking *it = data;
	gsize          f;

	for (f = first; f < last; f++)
		it->under[f] = is_under (it->surface, it->p + 3 * (gsize) it->t[3 * f], it->p + 3 * (gsize) it->t[3 * f + 1], it->p + 3 * (gsize) it->t[3 * f + 2], it->room);
}

/* the mesh of a part that something can lie on, or NULL */
static const LrgMeshData *
find_ground (LrgPerson *person,
             guint      part)
{
	const LrgMeshData *mesh = lrg_person_get_part_mesh (person, part, LEVEL);
	const LrgMeshData *skin;
	gfloat             low[3], high[3];
	guint              layer;

	if (mesh == NULL || lrg_mesh_data_get_n_vertices (mesh) == 0)
		mesh = lrg_person_get_part_mesh (person, part, 0);
	/* cards of hair are no ground, and eyes and teeth are in the head already */
	if (mesh == NULL || lrg_mesh_data_get_joints (mesh, NULL) == NULL || lrg_mesh_data_get_weights (mesh, NULL) == NULL ||
	    _lrg_person_get_part_coat (person, part, &layer, &skin) != NULL || !lrg_mesh_data_get_bounds (mesh, low, high) ||
	    MAX (MAX (high[0] - low[0], high[1] - low[1]), high[2] - low[2]) < 0.05f)
		return NULL;
	return mesh;
}

static Everything *
get_everything (LrgPerson *person,
                gboolean   for_hair)
{
	static GMutex making;
	Everything   *all;
	guint         i;

	g_mutex_lock (&making);
	all = g_object_get_data (G_OBJECT (person), "lrg-person-everything");
	if (all == NULL)
	{
		all = g_new0 (Everything, 1);
		g_mutex_init (&all->lock);
		all->n_parts = lrg_person_get_n_parts (person);
		g_object_set_data_full (G_OBJECT (person), "lrg-person-everything", all, free_everything);
	}
	g_mutex_unlock (&making);
	g_mutex_lock (&all->lock);
	if (!all->made)
	{
		g_autoptr(LrgMeshData) sum = lrg_mesh_data_new ();

		for (i = 0; i < all->n_parts; i++)
		{
			const LrgMeshData *mesh = find_ground (person, i);
			const guint32     *t;
			gsize              n_t, f;
			guint              first;

			if (mesh == NULL)
				continue;
			t = lrg_mesh_data_get_indices (mesh, &n_t);
			first = lrg_mesh_data_add_vertices (sum, lrg_mesh_data_get_positions (mesh, NULL), 3 * (gsize) lrg_mesh_data_get_n_vertices (mesh));
			for (f = 0; f + 2 < n_t; f += 3)
				lrg_mesh_data_add_triangle (sum, first + t[f], first + t[f + 1], first + t[f + 2]);
		}
		all->surface = lrg_mesh_surface_new (sum, NULL, NULL);
		all->made = TRUE;
	}
	if (all->surface != NULL && all->under[for_hair] == NULL)
	{
		all->under[for_hair] = g_new0 (guint8 *, MAX (all->n_parts, 1u));
		for (i = 0; i < all->n_parts; i++)
		{
			const LrgMeshData *mesh = find_ground (person, i);
			Looking            it;
			gsize              n_t;

			if (mesh == NULL)
				continue;
			it.surface = all->surface;
			it.p = lrg_mesh_data_get_positions (mesh, NULL);
			it.t = lrg_mesh_data_get_indices (mesh, &n_t);
			it.room = for_hair ? UNDER_HAIR : UNDER;
			it.under = all->under[for_hair][i] = g_new0 (guint8, n_t / 3 + 1);
			/* each looks for itself: the same on any number of threads */
			_lrg_parallel_for (n_t / 3, 1024, MIN (g_get_num_processors (), 8u), look_range, &it);
		}
	}
	g_mutex_unlock (&all->lock);
	return all->surface != NULL ? all : NULL;
}

static PersonSkin *
skin_new (LrgPerson *person,
          LrgRig    *rig,
          LrgFlesh  *flesh,
          gfloat     swell,
          gboolean   for_hair)
{
	Everything *all = get_everything (person, for_hair);
	Sewn        in;
	PersonSkin *self = NULL;
	guint       i, k;

	memset (&in, 0, sizeof in);
	in.rest = g_array_new (FALSE, FALSE, sizeof (gfloat));
	in.joints = g_array_new (FALSE, FALSE, sizeof (guint16));
	in.weights = g_array_new (FALSE, FALSE, sizeof (gfloat));
	in.faces = g_array_new (FALSE, FALSE, sizeof (guint32));
	for (i = 0; all != NULL && i < all->n_parts; i++)
	{
		const LrgMeshData *mesh = find_ground (person, i);
		const guint8      *under = all->under[for_hair][i];
		const gfloat      *p;
		const guint32     *t;
		gsize              n_t, f;

		if (mesh == NULL)
			continue;
		p = lrg_mesh_data_get_positions (mesh, NULL);
		t = lrg_mesh_data_get_indices (mesh, &n_t);
		in.known = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
		/* hair gets behind a collar that stands off, but not into a shirt that lies on */
		for (f = 0; f + 2 < n_t; f += 3)
		{
			guint32 own[3];

			if (under[f / 3] && (for_hair || !is_at_hem (p, t, n_t, under, p + 3 * (gsize) t[f])))
				continue;
			for (k = 0; k < 3; k++)
				own[k] = sew (&in, mesh, t[f + k]);
			if (own[0] != own[1] && own[1] != own[2] && own[2] != own[0])
				g_array_append_vals (in.faces, own, 3);
		}
		g_clear_pointer (&in.known, g_hash_table_unref);
	}
	if (in.faces->len > 0)
	{
		if (!for_hair)
			halve_long_edges (&in);
		self = g_new0 (PersonSkin, 1);
		self->flesh = flesh != NULL ? g_object_ref (flesh) : NULL;
		self->rig = g_object_ref (rig);
		self->swell = swell;
		self->n = in.rest->len / 3;
		self->n_faces = in.faces->len / 3;
		g_debug ("person: what cloth lies on has %u corners and %u faces of %u", self->n, self->n_faces, lrg_mesh_data_get_n_triangles (lrg_mesh_surface_get_mesh (all->surface)));
		self->rest = (gfloat *) (gpointer) g_array_free (g_steal_pointer (&in.rest), FALSE);
		self->joints = (guint16 *) (gpointer) g_array_free (g_steal_pointer (&in.joints), FALSE);
		self->weights = (gfloat *) (gpointer) g_array_free (g_steal_pointer (&in.weights), FALSE);
		self->faces = (guint32 *) (gpointer) g_array_free (g_steal_pointer (&in.faces), FALSE);
		self->who = g_new (gint16, 4 * (gsize) self->n);
		self->share = g_new (gfloat, 4 * (gsize) self->n);
		if (flesh != NULL)
			_lrg_flesh_bind (flesh, self->rest, self->n, self->who, self->share);
		list_faces (self);
		self->rest_normals = g_new (gfloat, 3 * (gsize) self->n);
		find_normals (self, self->rest, self->rest_normals);
		if (for_hair)
			find_round (self, all->surface);
		self->moved = g_new0 (gfloat, 3 * (gsize) self->n);
		self->at = g_new0 (gfloat, 3 * (gsize) self->n);
		self->velocity = g_new0 (gfloat, 3 * (gsize) self->n);
		self->normals = g_new0 (gfloat, 3 * (gsize) self->n);
		self->listed = g_new (guint32, self->n);
		self->sorted = g_new (gfloat, 3 * (gsize) MAX (self->n, 1u));
		self->cells = g_array_new (FALSE, TRUE, sizeof (guint32));
		self->n_bones = lrg_rig_get_n_bones (rig);
		self->palette = g_new0 (gfloat, 16 * (gsize) self->n_bones);
		self->before = g_new0 (gfloat, 16 * (gsize) self->n_bones);
	}
	g_clear_pointer (&in.rest, g_array_unref);
	g_clear_pointer (&in.joints, g_array_unref);
	g_clear_pointer (&in.weights, g_array_unref);
	g_clear_pointer (&in.faces, g_array_unref);
	return self;
}

/* another one of the same person: it is bound alike */
void
_lrg_person_skin_set_flesh (PersonSkin *self,
                            LrgFlesh   *flesh)
{
	g_set_object (&self->flesh, flesh);
}

PersonSkin *
_lrg_person_skin_new (LrgPerson *person,
                      LrgFlesh  *flesh,
                      gfloat     swell)
{
	return skin_new (person, flesh->rig, flesh, swell, FALSE);
}

/* How thick somebody is at place @v, through skin and clothes, m; 0 when that is more than a
 * limb is. */
static gfloat
find_thickness (const PersonSkin *self,
                LrgMeshSurface   *all,
                guint             v)
{
	gfloat from[3], way[3], went = 0.0f, last = 0.0f;
	guint  k, turn;

	for (k = 0; k < 3; k++)
	{
		way[k] = -self->rest_normals[3 * v + k];
		from[k] = self->rest[3 * v + k] + 5e-4f * way[k];
	}
	for (turn = 0; turn < 8 && went < LIMB; turn++)
	{
		LrgMeshPoint hit;

		if (!lrg_mesh_surface_ray_cast (all, from, way, LIMB - went, &hit))
			break;
		went += hit.distance + 5e-4f;
		if (hit.backface)
			last = went;
		for (k = 0; k < 3; k++)
			from[k] = hit.position[k] + 5e-4f * way[k];
	}
	return last;
}

/* Fingers and arms are round: hair goes round them, where before a chest or a collar what is
 * near is as good as flat.  Round is what bends as much as it is thick. */
typedef struct
{
	PersonSkin     *self;
	LrgMeshSurface *all;
} Rounding;

static void
round_range (gsize    first,
             gsize    last,
             gpointer data)
{
	PersonSkin     *self = ((Rounding *) data)->self;
	LrgMeshSurface *all = ((Rounding *) data)->all;
	guint           v, i, k;

	for (v = (guint) first; v < last; v++)
	{
		gfloat       bent = 0.0f, thick;
		guint        n = 0;

		for (i = self->first[v]; i < self->first[v + 1]; i++)
			for (k = 0; k < 3; k++)
			{
				const guint32 o = self->faces[3 * (gsize) self->around[i] + k];
				gfloat        x[3], m[3], l;
				guint         c;

				if (o == v)
					continue;
				for (c = 0; c < 3; c++)
				{
					x[c] = self->rest[3 * o + c] - self->rest[3 * v + c];
					m[c] = self->rest_normals[3 * o + c] - self->rest_normals[3 * v + c];
				}
				l = sqrtf (dot (x, x));
				if (l < 1e-5f)
					continue;
				bent += sqrtf (dot (m, m)) / l;
				n++;
			}
		if (n == 0)
			continue;
		/* round one way and straight the other: two thirds of it in the mean */
		bent *= 1.57f / (gfloat) n;
		if (!(bent > 1.5f / LIMB))
			continue;
		thick = find_thickness (self, all, v);
		if (thick > 0.0f && bent * 0.5f * thick > 0.4f && bent * 0.5f * thick < 3.0f)
			self->round[v] = CLAMP (0.5f * thick, 0.005f, 0.5f * LIMB);
	}
}

static void
find_round (PersonSkin     *self,
            LrgMeshSurface *all)
{
	Rounding job = { self, all };

	self->round = g_new0 (gfloat, MAX (self->n, 1u));
	_lrg_parallel_for (self->n, 512, MIN (g_get_num_processors (), 8u), round_range, &job);
}

PersonSkin *
_lrg_person_skin_new_for_hair (LrgPerson *person,
                               LrgRig    *rig,
                               LrgFlesh  *flesh,
                               gfloat     swell)
{
	PersonSkin      *self = skin_new (person, rig, flesh, swell, TRUE);
	const LrgRigBone *bones;
	guint             n, v, j, k;

	if (self == NULL)
		return NULL;
	/* how far from the joint of each bone its skin is */
	bones = _lrg_rig_get_bones (rig, &n);
	self->most = g_new (guint16, self->n);
	self->reach = g_new0 (gfloat, MAX (self->n_bones, 1u));
	self->is_out = g_new0 (guint8, MAX (self->n, 1u));
	for (v = 0; v < self->n; v++)
	{
		gfloat d = 0.0f;
		guint  most = 0;

		for (j = 1; j < 4; j++)
			if (self->weights[4 * v + j] > self->weights[4 * v + most])
				most = j;
		self->most[v] = MIN (self->joints[4 * v + most], (guint16) (self->n_bones - 1u));
		for (k = 0; k < 3; k++)
			d += (self->rest[3 * v + k] - bones[self->most[v]].at[k]) * (self->rest[3 * v + k] - bones[self->most[v]].at[k]);
		self->reach[self->most[v]] = MAX (self->reach[self->most[v]], sqrtf (d));
	}
	return self;
}

void
_lrg_person_skin_free (PersonSkin *self)
{
	if (self == NULL)
		return;
	/* somebody still looks at it: they free it */
	if (g_atomic_int_add (&self->others, -1) > 0)
		return;
	g_clear_object (&self->flesh);
	g_object_unref (self->rig);
	g_array_unref (self->cells);
	g_clear_pointer (&self->beds, g_array_unref);
	g_free (self->rest);
	g_free (self->rest_normals);
	g_free (self->joints);
	g_free (self->weights);
	g_free (self->who);
	g_free (self->share);
	g_free (self->faces);
	g_free (self->first);
	g_free (self->around);
	g_free (self->palette);
	g_free (self->before);
	g_free (self->moved);
	g_free (self->at);
	g_free (self->velocity);
	g_free (self->normals);
	g_free (self->listed);
	g_free (self->sorted);
	g_free (self->pad);
	g_free (self->most);
	g_free (self->reach);
	g_free (self->is_out);
	g_free (self->round);
	g_free (self);
}

guint
_lrg_person_skin_get_n (PersonSkin *self,
                        guint      *out_triangles)
{
	if (out_triangles != NULL)
		*out_triangles = self->n_faces;
	return self->n;
}

static gboolean find (PersonSkin *self, const gfloat *point, guint32 *mark, gfloat *out_plane, gfloat *out_velocity);

/* ==========================================================================
 * As it stands
 * ========================================================================== */

void
_lrg_person_skin_pose (PersonSkin   *self,
                       const gfloat *palette,
                       guint         n_bones,
                       gfloat        dt)
{
	gfloat *was = self->before;

	if (n_bones < self->n_bones)
		return;
	self->before = self->palette;
	self->palette = was;
	memcpy (self->palette, palette, 16 * (gsize) self->n_bones * sizeof (gfloat));
	self->dt = self->posed && dt > 1e-5f ? dt : 0.0f;
	self->posed = TRUE;
	self->stale = TRUE;
}

/* where @p of the body as it was made is, by the bones of place @v */
static void
carry (const PersonSkin *self,
       const gfloat     *palette,
       guint             v,
       const gfloat     *p,
       gfloat            one,
       gfloat           *out)
{
	guint j, k;

	out[0] = out[1] = out[2] = 0.0f;
	for (j = 0; j < 4; j++)
	{
		const gfloat  w = self->weights[4 * v + j];
		const gfloat *m = palette + 16 * (gsize) self->joints[4 * v + j];

		if (w <= 0.0f || self->joints[4 * v + j] >= self->n_bones)
			continue;
		for (k = 0; k < 3; k++)
			out[k] += w * (m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + one * m[12 + k]);
	}
}

/* the cells within @reach of a place; FALSE: there are none */
static gboolean
cells_within (const PersonSkin *self,
              const gfloat     *point,
              gfloat            reach,
              gint             *from,
              gint             *to)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		from[k] = MAX ((gint) floorf ((point[k] - reach - self->low[k]) / self->edge), 0);
		to[k] = MIN ((gint) floorf ((point[k] + reach - self->low[k]) / self->edge), (gint) self->size[k] - 1);
		if (from[k] > to[k])
			return FALSE;
	}
	return TRUE;
}

static guint
cell_of (const PersonSkin *self,
         const gfloat     *p,
         gint             *out)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		out[k] = (gint) floorf ((p[k] - self->low[k]) / self->edge);
		if (out[k] < 0 || (guint) out[k] >= self->size[k])
			return G_MAXUINT;
	}
	return ((guint) out[2] * self->size[1] + (guint) out[1]) * self->size[0] + (guint) out[0];
}

static void
work_out (PersonSkin *self)
{
	gfloat   high[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	guint32 *cells;
	guint    v, k, n = 1;

	self->stale = FALSE;
	if (self->flesh != NULL)
		_lrg_flesh_move (self->flesh, self->rest, self->who, self->share, self->moved, self->n, self->swell);
	else
		memcpy (self->moved, self->rest, 3 * (gsize) self->n * sizeof *self->moved);
	self->low[0] = self->low[1] = self->low[2] = G_MAXFLOAT;
	for (v = 0; v < self->n; v++)
	{
		gfloat was[3], *way = self->velocity + 3 * v, *at = self->at + 3 * v;

		carry (self, self->palette, v, self->moved + 3 * v, 1.0f, at);
		memset (way, 0, 3 * sizeof *way);
		if (self->dt > 0.0f)
		{
			carry (self, self->before, v, self->moved + 3 * v, 1.0f, was);
			for (k = 0; k < 3; k++)
				way[k] = (at[k] - was[k]) / self->dt;
			if (!(dot (way, way) < FASTEST * FASTEST))
				memset (way, 0, 3 * sizeof *way);
		}
		for (k = 0; k < 3; k++)
		{
			self->low[k] = MIN (self->low[k], at[k]);
			high[k] = MAX (high[k], at[k]);
		}
	}
	find_normals (self, self->at, self->normals);
	/* cloth lies on the hair and not on the skin below it */
	for (v = 0; self->pad != NULL && v < self->n; v++)
		for (k = 0; k < 3 && self->pad[v] > 0.0f; k++)
		{
			self->at[3 * v + k] += self->pad[v] * self->normals[3 * v + k];
			high[k] = MAX (high[k], self->at[3 * v + k]);
			self->low[k] = MIN (self->low[k], self->at[3 * v + k]);
		}
	/* cells of 2 cm, or as many as may be */
	self->edge = MAX (0.25f * REACH, cbrtf ((high[0] - self->low[0]) * (high[1] - self->low[1]) * (high[2] - self->low[2]) / MOST_CELLS));
	/* somebody whose bones flew apart is no ground */
	for (k = 0; k < 3; k++)
	{
		if (!(high[k] - self->low[k] < 6.0f))
		{
			self->size[0] = self->size[1] = self->size[2] = 0;
			return;
		}
		self->size[k] = (guint) ((high[k] - self->low[k]) / self->edge) + 1u;
		n *= self->size[k];
	}
	g_array_set_size (self->cells, 0);
	g_array_set_size (self->cells, n + 1);
	cells = (guint32 *) (gpointer) self->cells->data;
	for (v = 0; v < self->n; v++)
	{
		gint in[3];

		cells[cell_of (self, self->at + 3 * v, in) + 1]++;
	}
	for (v = 0; v < n; v++)
		cells[v + 1] += cells[v];
	/* backwards, so that the firsts end where they belong */
	for (v = self->n; v-- > 0;)
	{
		gint        in[3];
		const guint c = cell_of (self, self->at + 3 * v, in);

		self->listed[--cells[c + 1]] = v;
		memcpy (self->sorted + 3 * (gsize) cells[c + 1], self->at + 3 * (gsize) v, 3 * sizeof (gfloat));
	}
	for (v = 0; v < n; v++)
		cells[v] = cells[v + 1];
	cells[n] = self->n;
}

void
_lrg_person_skin_pad (PersonSkin   *self,
                      const gfloat *points,
                      guint         n)
{
	guint v, i;

	for (v = 0; v < self->n; v++)
	{
		const gfloat *at = self->rest + 3 * v, *normal = self->rest_normals + 3 * v;
		gfloat        best = HAIR_NEAR * HAIR_NEAR;

		for (i = 0; i < n; i++)
		{
			const gfloat x = points[3 * i] - at[0], y = points[3 * i + 1] - at[1], z = points[3 * i + 2] - at[2], d = x * x + y * y + z * z;

			if (d < best && x * normal[0] + y * normal[1] + z * normal[2] > -0.002f)
				best = d;
		}
		if (!(best < HAIR_NEAR * HAIR_NEAR))
			continue;
		if (self->pad == NULL)
			self->pad = g_new0 (gfloat, self->n);
		/* thinner where it ends */
		self->pad[v] = HAIR_THICK * MIN (2.0f * (1.0f - sqrtf (best) / HAIR_NEAR), 1.0f);
	}
	self->stale = TRUE;
}

static gboolean
get_net (PersonSkin   *self,
                          const gfloat *low,
                          const gfloat *high,
                          const guint8 *leave,
                          GroomNet     *out)
{
	g_autofree guint8 *near_by = NULL;
	const LrgRigBone  *bones;
	gboolean           any = FALSE;
	guint              n, i, k, f, v;

	bones = _lrg_rig_get_bones (self->rig, &n);
	near_by = g_new0 (guint8, MAX (self->n_bones, 1u));
	for (i = 0; i < MIN (n, self->n_bones); i++)
	{
		const gfloat *m = self->palette + 16 * (gsize) i, *p = bones[i].at;
		const gfloat  reach = self->reach[i] * 1.1f + 0.03f;

		for (k = 0; k < 3 && self->reach[i] > 0.0f; k++)
		{
			const gfloat x = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];

			if (!(x > low[k] - reach && x < high[k] + reach))
				break;
		}
		near_by[i] = k == 3;
		any = any || near_by[i];
	}
	if (!any)
		return FALSE;
	if (out == NULL)
		return TRUE;
	for (v = 0; v < self->n; v++)
	{
		const gfloat *p = (self->flesh != NULL ? self->moved : self->rest) + 3 * v;
		gfloat        was[3], *way = self->velocity + 3 * v, *at = self->at + 3 * v;

		self->is_out[v] = !near_by[self->most[v]] || (leave != NULL && leave[v]);
		if (self->is_out[v])
		{
			at[0] = at[1] = at[2] = G_MAXFLOAT;
			continue;
		}
		carry (self, self->palette, v, p, 1.0f, at);
		memset (way, 0, 3 * sizeof *way);
		memset (self->normals + 3 * v, 0, 3 * sizeof *self->normals);
		if (self->dt > 0.0f)
		{
			carry (self, self->before, v, p, 1.0f, was);
			for (k = 0; k < 3; k++)
				way[k] = (at[k] - was[k]) / self->dt;
			if (!(dot (way, way) < FASTEST * FASTEST))
				memset (way, 0, 3 * sizeof *way);
		}
	}
	/* a face with a corner that is out of it counts for the others as it was a moment ago: the
	 * border is where no hair is */
	for (f = 0; f < self->n_faces; f++)
	{
		const guint32 *t = self->faces + 3 * f;
		gfloat         a[3], b[3], c[3];

		if (self->is_out[t[0]] || self->is_out[t[1]] || self->is_out[t[2]])
			continue;
		for (k = 0; k < 3; k++)
		{
			a[k] = self->at[3 * t[1] + k] - self->at[3 * t[0] + k];
			b[k] = self->at[3 * t[2] + k] - self->at[3 * t[0] + k];
		}
		cross (a, b, c);
		for (i = 0; i < 3; i++)
			for (k = 0; k < 3; k++)
				self->normals[3 * t[i] + k] += c[k];
	}
	for (v = 0; v < self->n; v++)
		if (!self->is_out[v])
			(void) unit (self->normals + 3 * v);
	memset (out, 0, sizeof *out);
	out->points = self->at;
	out->normals = self->normals;
	out->velocities = self->velocity;
	out->triangles = self->faces;
	out->first = self->first;
	out->around = self->around;
	out->leave = self->is_out;
	out->round = self->round;
	out->n = self->n;
	out->n_triangles = self->n_faces;
	return TRUE;
}

/* a skin as it stood, for a thread that looks at it later */
typedef struct
{
	PersonSkin  view;       /* what stays is of @of, the rest its own */
	PersonSkin *of;
	guint8     *leave;
	gfloat      low[3];
	gfloat      high[3];
	gfloat      grip;
	gpointer    marks;
} SkinThen;

static void
skin_then_free (gpointer data)
{
	SkinThen *it = data;

	g_free (it->view.palette);
	g_free (it->view.before);
	g_free (it->view.moved);
	g_free (it->leave);
	_lrg_person_skin_free (it->of);
	g_free (it);
}

static void
skin_then_run (GroomSpots *spots,
               gpointer    data,
               gfloat      dt)
{
	SkinThen *it = data;
	GroomNet  net;

	if (!get_net (&it->view, it->low, it->high, it->leave, &net))
		return;
	net.grip = it->grip;
	_lrg_groom_near_net (spots, &net, it->marks, dt);
}

void
_lrg_person_skin_look_later (PersonSkin     *self,
                             LrgGroomMotion *motion,
                             GroomSpots     *spots,
                             const guint8   *leave,
                             gfloat          grip)
{
	const gsize n = self->n, bones = 16 * (gsize) MAX (self->n_bones, 1u) * sizeof (gfloat);
	SkinThen   *it;
	gfloat     *room;

	if (!self->posed || self->most == NULL || !get_net (self, spots->low, spots->high, leave, NULL))
		return;
	it = g_new0 (SkinThen, 1);
	it->view = *self;
	it->of = self;
	g_atomic_int_inc (&self->others);
	it->view.palette = g_memdup2 (self->palette, bones);
	it->view.before = g_memdup2 (self->before, bones);
	it->view.moved = NULL;
	if (self->flesh != NULL)
	{
		it->view.moved = g_new (gfloat, 3 * MAX (n, 1u));
		_lrg_flesh_move (self->flesh, self->rest, self->who, self->share, it->view.moved, self->n, self->swell);
	}
	it->leave = leave != NULL ? g_memdup2 (leave, n) : NULL;
	/* room to work in that is there from step to step */
	room = _lrg_groom_motion_get_marks (motion, (guint8 *) self + 1, (guint) (n * (9 * sizeof (gfloat) + 1)));
	it->view.at = room;
	it->view.velocity = room + 3 * n;
	it->view.normals = room + 6 * n;
	it->view.is_out = (guint8 *) (room + 9 * n);
	memcpy (it->low, spots->low, sizeof it->low);
	memcpy (it->high, spots->high, sizeof it->high);
	it->grip = grip;
	it->marks = _lrg_groom_motion_get_marks (motion, self, 12 * spots->n);
	_lrg_groom_motion_later (motion, skin_then_run, it, skin_then_free);
}

guint8 *
_lrg_person_skin_mark (PersonSkin     *self,
                       const gboolean *bones)
{
	guint8 *marks = g_new0 (guint8, MAX (self->n, 1u));
	guint   v, j;

	for (v = 0; v < self->n; v++)
	{
		guint most = 0;

		for (j = 1; j < 4; j++)
			if (self->weights[4 * v + j] > self->weights[4 * v + most])
				most = j;
		marks[v] = self->joints[4 * v + most] < self->n_bones && bones[self->joints[4 * v + most]];
	}
	return marks;
}

/* the nearest place of a triangle, as shares of its corners (Ericson 2005, 5.1.5) */
static void
nearest_on (const gfloat *p,
            const gfloat *a,
            const gfloat *b,
            const gfloat *c,
            gfloat       *out)
{
	gfloat ab[3], ac[3], ap[3], bp[3], cp[3];
	gfloat d1, d2, d3, d4, d5, d6, va, vb, vc, t;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		ab[k] = b[k] - a[k];
		ac[k] = c[k] - a[k];
		ap[k] = p[k] - a[k];
		bp[k] = p[k] - b[k];
		cp[k] = p[k] - c[k];
	}
	d1 = dot (ab, ap);
	d2 = dot (ac, ap);
	out[0] = 1.0f;
	out[1] = out[2] = 0.0f;
	if (d1 <= 0.0f && d2 <= 0.0f)
		return;
	d3 = dot (ab, bp);
	d4 = dot (ac, bp);
	out[0] = 0.0f;
	if (d3 >= 0.0f && d4 <= d3)
	{
		out[1] = 1.0f;
		return;
	}
	vc = d1 * d4 - d3 * d2;
	if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
	{
		out[1] = d1 / MAX (d1 - d3, 1e-20f);
		out[0] = 1.0f - out[1];
		return;
	}
	d5 = dot (ab, cp);
	d6 = dot (ac, cp);
	if (d6 >= 0.0f && d5 <= d6)
	{
		out[2] = 1.0f;
		return;
	}
	vb = d5 * d2 - d1 * d6;
	if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
	{
		out[2] = d2 / MAX (d2 - d6, 1e-20f);
		out[0] = 1.0f - out[2];
		return;
	}
	va = d3 * d6 - d5 * d4;
	if (va <= 0.0f && d4 - d3 >= 0.0f && d5 - d6 >= 0.0f)
	{
		out[2] = (d4 - d3) / MAX (d4 - d3 + d5 - d6, 1e-20f);
		out[1] = 1.0f - out[2];
		return;
	}
	t = 1.0f / (va + vb + vc);
	out[1] = vb * t;
	out[2] = vc * t;
	out[0] = 1.0f - out[1] - out[2];
}

/* the nearest place of face @f, how the skin looks there and goes; the square of how far */
static gfloat
look_at_face (const PersonSkin *self,
              guint             f,
              const gfloat     *point,
              gfloat           *on,
              gfloat           *normal,
              gfloat           *velocity)
{
	const guint32 *t = self->faces + 3 * (gsize) f;
	gfloat         w[3], d = 0.0f;
	guint          k, j;

	nearest_on (point, self->at + 3 * (gsize) t[0], self->at + 3 * (gsize) t[1], self->at + 3 * (gsize) t[2], w);
	for (k = 0; k < 3; k++)
	{
		on[k] = normal[k] = velocity[k] = 0.0f;
		for (j = 0; j < 3; j++)
		{
			on[k] += w[j] * self->at[3 * (gsize) t[j] + k];
			normal[k] += w[j] * self->normals[3 * (gsize) t[j] + k];
			velocity[k] += w[j] * self->velocity[3 * (gsize) t[j] + k];
		}
		d += (on[k] - point[k]) * (on[k] - point[k]);
	}
	return d;
}

gboolean
_lrg_person_skin_find (PersonSkin   *self,
                       const gfloat *point,
                       gfloat       *out_plane,
                       gfloat       *out_velocity)
{
	return find (self, point, NULL, out_plane, out_velocity);
}

/* @mark: (nullable): the face @point was over before.  An arm that moves by more than half of
 * its thickness in a step has what lay on it nearer to its other side: it still belongs on
 * the side where it was. */
static gboolean
find (PersonSkin   *self,
      const gfloat *point,
      guint32      *mark,
      gfloat       *out_plane,
      gfloat       *out_velocity)
{
	const guint32 *cells;
	gfloat         best = REACH * REACH, on[3] = { 0.0f, 0.0f, 0.0f }, normal[3] = { 0.0f, 0.0f, 0.0f }, away[3];
	gint           from[3], to[3], c[3];
	guint          near_by = G_MAXUINT, face = G_MAXUINT, i, k;
	gfloat         far, reach = 0.25f * REACH;

	if (!self->posed)
		return FALSE;
	if (self->stale)
		work_out (self);
	if (self->size[0] == 0)
		return FALSE;
	/* (not one that is no number either) */
	for (k = 0; k < 3; k++)
		if (!(point[k] > self->low[k] - REACH && point[k] < self->low[k] + self->size[k] * self->edge + REACH))
		{
			if (mark != NULL)
				*mark = G_MAXUINT32;
			return FALSE;
		}
	cells = (const guint32 *) (gconstpointer) self->cells->data;
	/* None is further than the corners of the face it was over a step ago; who has none looks further
	 * and further.  Of two that are as near the first in the list counts. */
	if (mark != NULL && *mark < self->n_faces)
	{
		gfloat least = REACH * REACH;

		for (k = 0; k < 3; k++)
		{
			const gfloat *q = self->at + 3 * (gsize) self->faces[3 * (gsize) *mark + k];

			least = MIN (least, (q[0] - point[0]) * (q[0] - point[0]) + (q[1] - point[1]) * (q[1] - point[1]) + (q[2] - point[2]) * (q[2] - point[2]));
		}
		/* a little more, for what is rounded */
		reach = MIN (1.001f * sqrtf (least) + 1e-5f, REACH);
	}
	for (;; reach = MIN (2.0f * reach, REACH))
	{
		if (cells_within (self, point, reach, from, to))
			for (c[2] = from[2]; c[2] <= to[2]; c[2]++)
				for (c[1] = from[1]; c[1] <= to[1]; c[1]++)
				{
					const guint row = ((guint) c[2] * self->size[1] + (guint) c[1]) * self->size[0];

					for (i = cells[row + (guint) from[0]]; i < cells[row + (guint) to[0] + 1u]; i++)
					{
						const gfloat *q = self->sorted + 3 * (gsize) i;
						const gfloat  d = (q[0] - point[0]) * (q[0] - point[0]) + (q[1] - point[1]) * (q[1] - point[1]) + (q[2] - point[2]) * (q[2] - point[2]);

						if (d < best)
						{
							best = d;
							near_by = self->listed[i];
						}
					}
				}
		/* what is nearer than that was all looked at */
		if (reach >= REACH || best < 0.998f * reach * reach)
			break;
	}
	/* the faces round the nearest corner have the nearest place, or one next to it */
	best = G_MAXFLOAT;
	for (i = near_by != G_MAXUINT ? self->first[near_by] : 0; near_by != G_MAXUINT && i < self->first[near_by + 1]; i++)
	{
		gfloat q[3], n[3], v[3];
		const gfloat d = look_at_face (self, self->around[i], point, q, n, v);

		if (d >= best)
			continue;
		best = d;
		face = self->around[i];
		memcpy (on, q, sizeof on);
		memcpy (normal, n, sizeof normal);
		memcpy (out_velocity, v, sizeof v);
	}
	if (mark != NULL && *mark < self->n_faces)
	{
		gfloat       q[3], n[3], v[3];
		const gfloat d = look_at_face (self, *mark, point, q, n, v);
		/* one that is out of all of them went round, unless it is hardly through */
		const gfloat most = face != G_MAXUINT && (point[0] - on[0]) * normal[0] + (point[1] - on[1]) * normal[1] + (point[2] - on[2]) * normal[2] > 0.0f ? HARDLY : THROUGH;

		if (unit (n) > 1e-6f && d < most * most && (point[0] - q[0]) * n[0] + (point[1] - q[1]) * n[1] + (point[2] - q[2]) * n[2] < 0.0f &&
		    /* another side */
		    (face == G_MAXUINT || dot (n, normal) < 0.3f * sqrtf (dot (normal, normal))))
		{
			memcpy (out_plane, n, sizeof n);
			out_plane[3] = dot (n, q);
			memcpy (out_velocity, v, sizeof v);
			return TRUE;
		}
	}
	/* what is in there is on no side yet */
	if (mark != NULL)
		*mark = face != G_MAXUINT && (point[0] - on[0]) * normal[0] + (point[1] - on[1]) * normal[1] + (point[2] - on[2]) * normal[2] > -0.005f ? face : G_MAXUINT32;
	if (face == G_MAXUINT)
		return FALSE;
	if (unit (normal) < 1e-6f)
		return FALSE;
	/* outside, the way out is straight away from the nearest place: over an edge as well */
	for (k = 0; k < 3; k++)
		away[k] = point[k] - on[k];
	far = unit (away);
	if (far > 2e-3f && dot (away, normal) > 0.2f)
		memcpy (normal, away, sizeof normal);
	memcpy (out_plane, normal, sizeof normal);
	out_plane[3] = dot (normal, on);
	return TRUE;
}

void
_lrg_person_skin_set_beds (PersonSkin *self,
                           GArray     *beds)
{
	g_clear_pointer (&self->beds, g_array_unref);
	self->beds = beds != NULL ? g_array_ref (beds) : NULL;
}

/* whether skin that looks down at @point lies on something soft */
static gboolean
is_lain_on (PersonSkin   *self,
            const gfloat *point,
            const gfloat *plane)
{
	guint i;

	if (self->beds == NULL || plane[1] > -0.1f)
		return FALSE;
	for (i = 0; i < self->beds->len; i++)
	{
		const gfloat *b = (const gfloat *) (gconstpointer) self->beds->data + 6 * i;

		if (point[0] > b[0] && point[0] < b[3] && point[1] > b[1] && point[1] < b[4] && point[2] > b[2] && point[2] < b[5])
			return TRUE;
	}
	return FALSE;
}

/* Whether there is less room than @room at @point between the skin with the normal @plane and
 * what looks at it: between two legs, below an arm.  Cloth that thick stays where it opens,
 * and gets no deeper than it is: @plane becomes that. */
static gboolean
is_crevice (PersonSkin   *self,
            const gfloat *point,
            gfloat        room,
            gfloat       *plane,
            gfloat       *velocity)
{
	const guint32 *cells = (const guint32 *) (gconstpointer) self->cells->data;
	const gfloat   over = dot (plane, point) - plane[3];
	const gfloat   reach = MIN (room - over, REACH);
	gfloat         best = reach * reach, out[3];
	gint           from[3], to[3], c[3];
	guint          facing = G_MAXUINT, i, k;

	/* what is in one of the two, or lies on it more closely than it is thick, comes off first */
	if (!(reach > 0.0f) || over < 0.4f * room)
		return FALSE;
	if (!cells_within (self, point, reach, from, to))
		return FALSE;
	for (c[2] = from[2]; c[2] <= to[2]; c[2]++)
		for (c[1] = from[1]; c[1] <= to[1]; c[1]++)
		{
			const guint row = ((guint) c[2] * self->size[1] + (guint) c[1]) * self->size[0];

			for (i = cells[row + (guint) from[0]]; i < cells[row + (guint) to[0] + 1u]; i++)
			{
				const gfloat *q = self->sorted + 3 * (gsize) i, *n = self->normals + 3 * (gsize) self->listed[i];
				const gfloat  x = q[0] - point[0], y = q[1] - point[1], z = q[2] - point[2];
				const gfloat  d = x * x + y * y + z * z;

				/* it looks here, and lies on the other side of the point */
				if (d < best && dot (n, plane) < -0.3f && x * plane[0] + y * plane[1] + z * plane[2] > 0.0f)
				{
					best = d;
					facing = self->listed[i];
				}
			}
		}
	if (facing == G_MAXUINT)
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		out[k] = plane[k] + self->normals[3 * (gsize) facing + k];
		velocity[k] = 0.5f * (velocity[k] + self->velocity[3 * (gsize) facing + k]);
	}
	/* straight between two walls: against its weight */
	if (unit (out) < 0.3f)
	{
		out[0] = out[2] = 0.0f;
		out[1] = 1.0f;
	}
	memcpy (plane, out, sizeof out);
	plane[3] = dot (out, point);
	return TRUE;
}

/* Whether @cloth is near enough to ask for each of its corners; all is worked out then. */
static gboolean
is_near (PersonSkin *self,
         LrgCloth   *cloth)
{
	gfloat            low[3], high[3];
	const LrgRigBone *bones;
	guint             n, i, k;
	gboolean          near_by = FALSE;

	if (!self->posed || !lrg_cloth_get_bounds (cloth, low, high))
		return FALSE;
	/* by the bones, before all of the skin is */
	bones = _lrg_rig_get_bones (self->rig, &n);
	for (i = 0; i < MIN (n, self->n_bones) && !near_by; i++)
	{
		const gfloat *b = self->palette + 16 * (gsize) i, *p = bones[i].at;

		near_by = TRUE;
		for (k = 0; k < 3; k++)
		{
			const gfloat x = b[k] * p[0] + b[4 + k] * p[1] + b[8 + k] * p[2] + b[12 + k];

			near_by = near_by && x > low[k] - AROUND && x < high[k] + AROUND;
		}
	}
	if (near_by && self->stale)
		work_out (self);
	return near_by && self->size[0] > 0;
}

static gfloat
thickness_of (LrgCloth *cloth)
{
	gfloat thickness = 0.0f;

	g_object_get (cloth, "thickness", &thickness, NULL);
	return MAX (thickness, 0.001f);
}

gboolean
_lrg_person_skin_hold (PersonSkin *self,
                       LrgCloth   *cloth,
                       gfloat      ahead)
{
	gfloat        thickness;
	guint32      *marks;
	const gfloat *at;
	guint         n, i;

	if (!is_near (self, cloth))
		return FALSE;
	thickness = thickness_of (cloth);
	at = lrg_cloth_get_positions (cloth, &n);
	marks = _lrg_cloth_get_ground_marks (cloth, self);
	ahead = CLAMP (ahead, 0.0f, 0.05f);
	for (i = 0; i + 2 < n; i += 3)
	{
		gfloat plane[4], velocity[3];

		if (lrg_cloth_is_pinned (cloth, i / 3) || !find (self, at + i, &marks[i / 3], plane, velocity))
			continue;
		if (is_lain_on (self, at + i, plane))
		{
			/* skin that looks down would push it into the bed: there it is the bed's alone */
			marks[i / 3] = LAIN_ON;
			continue;
		}
		if (is_crevice (self, at + i, 2.0f * thickness, plane, velocity))
		{
			plane[3] += ahead * dot (plane, velocity);
			(void) _lrg_cloth_set_vertex_ground (cloth, i / 3, plane, velocity);
			marks[i / 3] = LAIN_ON;
			continue;
		}
		plane[3] += thickness + ahead * dot (plane, velocity);
		if (!_lrg_cloth_set_vertex_ground (cloth, i / 3, plane, velocity))
			marks[i / 3] = LAIN_ON;
	}
	return TRUE;
}

void
_lrg_person_skin_push (PersonSkin *self,
                       LrgCloth   *cloth)
{
	gfloat        thickness;
	guint32      *marks;
	const gfloat *at;
	guint         n, i, k;

	if (!is_near (self, cloth))
		return;
	thickness = thickness_of (cloth);
	at = lrg_cloth_get_positions (cloth, &n);
	marks = _lrg_cloth_get_ground_marks (cloth, self);
	for (i = 0; i + 2 < n; i += 3)
	{
		gfloat plane[4], velocity[3], by[3], deep;
		guint  tries;

		if (marks[i / 3] == LAIN_ON || lrg_cloth_is_pinned (cloth, i / 3))
			continue;
		/* skin is not flat: what was far in may need more than one */
		for (tries = 0; tries < 4 && find (self, at + i, &marks[i / 3], plane, velocity); tries++)
		{
			deep = plane[3] + thickness - dot (plane, at + i);
			if (deep <= (tries == 0 ? 0.0f : 1e-3f) || is_lain_on (self, at + i, plane))
				break;
			for (k = 0; k < 3; k++)
				by[k] = deep * plane[k];
			_lrg_cloth_shift_vertex (cloth, i / 3, by);
		}
	}
}

/* ==========================================================================
 * Places on it
 * ========================================================================== */

GArray *
_lrg_person_skin_spread (PersonSkin   *self,
                         const gfloat *low,
                         const gfloat *high,
                         gfloat        apart)
{
	GArray *out = g_array_new (FALSE, FALSE, sizeof (guint));
	guint   v, i, k;

	for (v = 0; v < self->n; v++)
	{
		const gfloat *p = self->rest + 3 * v;
		gboolean      fits = TRUE;

		for (k = 0; k < 3 && fits; k++)
			fits = p[k] >= low[k] && p[k] <= high[k];
		for (i = 0; i < out->len && fits; i++)
		{
			const gfloat *q = self->rest + 3 * g_array_index (out, guint, i);

			fits = (p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]) >= apart * apart;
		}
		if (fits)
			g_array_append_val (out, v);
	}
	return out;
}

void
_lrg_person_skin_get (PersonSkin *self,
                      guint       place,
                      gboolean    at_rest,
                      gfloat     *out_position,
                      gfloat     *out_normal)
{
	if (!at_rest && self->stale)
		work_out (self);
	memcpy (out_position, (at_rest ? self->rest : self->at) + 3 * (gsize) place, 3 * sizeof (gfloat));
	memcpy (out_normal, (at_rest ? self->rest_normals : self->normals) + 3 * (gsize) place, 3 * sizeof (gfloat));
}

gfloat
_lrg_person_skin_get_room (PersonSkin   *self,
                           const gfloat *point)
{
	gfloat least = G_MAXFLOAT;
	guint  v;

	for (v = 0; v < self->n; v++)
	{
		const gfloat *p = self->rest + 3 * v;

		least = MIN (least, (p[0] - point[0]) * (p[0] - point[0]) + (p[1] - point[1]) * (p[1] - point[1]) + (p[2] - point[2]) * (p[2] - point[2]));
	}
	return sqrtf (least);
}
