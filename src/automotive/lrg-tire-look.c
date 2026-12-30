/* lrg-tire-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The tread is pressed in as far as the ground is, with round shoulders in front and behind;
 * between it and the rim the sidewall gets shorter and goes outward.  The simulation says
 * how far the hub has come down (lrg_tire_get_deflection()), which is by load and pressure;
 * how far the sidewall bulges for it is a guess from pictures of tires with little air.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <raylib.h>

#include "lrg-tire-look-private.h"
#include "../graphics/lrg-mesh-simplify.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/components/lrg-mesh-renderer-component-private.h"

#define BULGE     (0.70f)      /* m outward on each side for each m that it is pressed in */
#define SHOULDER  (0.30f)      /* how round the ends of the flat place are, of the depth */
#define SPREAD    (1.10f)      /* the same of the bulge, which reaches further */
#define MOST      (0.85f)      /* of the sidewall: then it lies on the rim */
#define EDGE      (0.030f)     /* m: longer edges of the mesh are halved, or it could not bend */
#define MOST_VERTICES 60000
#define REACH     (0.62f)      /* cosine: further round the tire than this nothing changes */
#define SECTORS   64
#define LEAST     (0.0004f)    /* m: less cannot be seen */

typedef struct
{
	GrlMesh *mesh;
	gfloat  *rest;             /* positions and then normals of the round tire */
	guint    begins[SECTORS + 1];   /* its vertices are in this order, going round */
	guint64  bent;             /* the sectors that are not as they were made */
	guint    n;
	guint    drawn;            /* the revision its buffers are of */
} Part;

struct _LrgTireLook
{
	LrgMeshRendererComponent *renderer;    /* weak */
	GrlModel                 *model;       /* the round one, to see that it is still that */
	GArray                   *parts;       /* Part */
	LrgTireShape              shape;
	guint                     revision;
	gboolean                  given;       /* the renderer draws ours */
	gboolean                  failed;
	LrgMeshData              *data;        /* for those who read triangles */
	guint                     data_revision;
};

void
_lrg_tire_look_bend (const LrgTireShape *shape,
                     const gfloat       *point,
                     const gfloat       *normal,
                     gfloat             *out,
                     gfloat             *out_normal)
{
	const gfloat give = shape->radius - shape->stands;
	const gfloat wall = MAX (shape->radius - shape->rim, 1e-3f);
	const gfloat far = sqrtf (point[0] * point[0] + point[1] * point[1]);
	gfloat       away[2];
	gfloat       toward, fade, deep, share, side, soft, wide;
	gfloat       pressed, by_deep, bulge, bulge_by_deep, form;
	gfloat       deep_round, deep_z, r;

	memmove (out, point, 3 * sizeof *out);
	if (normal != NULL)
		memmove (out_normal, normal, 3 * sizeof *out_normal);
	if (give < LEAST || far <= shape->rim)
		return;
	away[0] = point[0] / far;
	away[1] = point[1] / far;
	toward = away[0] * shape->down[0] + away[1] * shape->down[1];
	if (toward < REACH)
		return;
	/* how far the ground reaches into the round tire on the ray through this point */
	deep = shape->radius - (shape->stands - point[2] * shape->down[2]) / toward;
	soft = sqrtf (deep * deep + SHOULDER * SHOULDER * give * give);
	wide = sqrtf (deep * deep + SPREAD * SPREAD * give * give);
	/* nothing at the edge of what is looked at */
	fade = MIN ((toward - REACH) * 6.0f, 1.0f);
	pressed = fade * MIN (0.5f * (deep + soft), MOST * wall);
	bulge = fade * BULGE * MIN (0.5f * (deep + wide), MOST * wall);
	share = MIN ((far - shape->rim) / wall, 1.0f);
	/* most in the middle of the sidewall, nothing at the rim and under the tread */
	form = 4.0f * share * (1.0f - share);
	side = CLAMP (point[2] / (0.5f * shape->width), -1.0f, 1.0f);
	r = far - pressed * share;
	out[0] = away[0] * r;
	out[1] = away[1] * r;
	out[2] = point[2] + bulge * form * side;
	if (normal == NULL)
		return;

	/* The normal goes by the cofactors of how the place changes with the place it was at,
	 * told outward, round the axle and along it.  The fade is left out of that. */
	by_deep = 0.5f * fade * (1.0f + deep / soft);
	bulge_by_deep = 0.5f * fade * BULGE * (1.0f + deep / wide);
	/* a step round the axle, and one along it */
	deep_round = (shape->stands - point[2] * shape->down[2]) / (toward * toward) * (away[0] * shape->down[1] - away[1] * shape->down[0]) / far;
	deep_z = shape->down[2] / toward;
	{
		const gfloat a = 1.0f - pressed / wall;
		const gfloat b = -share * by_deep * deep_round;
		const gfloat c = -share * by_deep * deep_z;
		const gfloat e = r / far;
		const gfloat g = bulge * side * 4.0f * (1.0f - 2.0f * share) / wall;
		const gfloat h = form * side * bulge_by_deep * deep_round;
		const gfloat i = 1.0f + bulge * form / (0.5f * shape->width) + form * side * bulge_by_deep * deep_z;
		const gfloat n_r = normal[0] * away[0] + normal[1] * away[1];
		const gfloat n_t = normal[1] * away[0] - normal[0] * away[1];
		const gfloat n_z = normal[2];
		const gfloat to_r = e * i * n_r - e * g * n_z;
		const gfloat to_t = (c * h - b * i) * n_r + (a * i - c * g) * n_t + (b * g - a * h) * n_z;
		const gfloat to_z = -c * e * n_r + a * e * n_z;
		const gfloat size = sqrtf (to_r * to_r + to_t * to_t + to_z * to_z);

		if (!(size > 1e-9f))
			return;
		out_normal[0] = (to_r * away[0] - to_t * away[1]) / size;
		out_normal[1] = (to_r * away[1] + to_t * away[0]) / size;
		out_normal[2] = to_z / size;
	}
}

static void
send (Mesh  *mesh,
      guint  from,
      guint  to)
{
	if (mesh->vboId == NULL || to <= from)
		return;
	UpdateMeshBuffer (*mesh, 0, mesh->vertices + (gsize) from * 3, (gint) ((to - from) * 12), (gint) (from * 12));
	UpdateMeshBuffer (*mesh, 2, mesh->normals + (gsize) from * 3, (gint) ((to - from) * 12), (gint) (from * 12));
}

static void
bend_part (LrgTireLook *self,
           Part        *part)
{
	Mesh          *mesh = (Mesh *) grl_mesh_get_handle (part->mesh);
	const gfloat  *normals = part->rest + (gsize) part->n * 3;
	const gboolean give = self->shape.radius - self->shape.stands >= LEAST;
	guint          first = G_MAXUINT;
	guint          sector;
	guint          k;

	if (part->drawn == self->revision)
		return;
	part->drawn = self->revision;
	for (sector = 0; sector < SECTORS; sector++)
	{
		const gfloat   middle = ((gfloat) sector + 0.5f) * 2.0f * (gfloat) G_PI / SECTORS;
		const guint64  bit = (guint64) 1 << sector;
		const gboolean bends = give && cosf (middle) * self->shape.down[0] + sinf (middle) * self->shape.down[1] > REACH - 0.06f;

		if (!bends && !(part->bent & bit))
		{
			/* what lies side by side is sent together */
			if (first != G_MAXUINT)
				send (mesh, first, part->begins[sector]);
			first = G_MAXUINT;
			continue;
		}
		if (first == G_MAXUINT)
			first = part->begins[sector];
		if (bends)
			part->bent |= bit;
		else
			part->bent &= ~bit;
		for (k = part->begins[sector]; k < part->begins[sector + 1]; k++)
		{
			const gsize   at = (gsize) k * 3;
			const gfloat *from = part->rest + at;

			if (bends)
				_lrg_tire_look_bend (&self->shape, from, normals + at, mesh->vertices + at, mesh->normals + at);
			else
			{
				memcpy (mesh->vertices + at, from, 3 * sizeof *from);
				memcpy (mesh->normals + at, normals + at, 3 * sizeof *from);
			}
		}
	}
	if (first != G_MAXUINT)
		send (mesh, first, part->n);
}

static gpointer
copy_array (gconstpointer from,
            gsize         size)
{
	gpointer to = from != NULL ? MemAlloc ((guint) size) : NULL;

	if (to != NULL)
		memcpy (to, from, size);
	return to;
}

static void
reorder (gpointer       array,
         gsize          size,
         const guint32 *to,
         guint          n)
{
	g_autofree guint8 *was = array != NULL ? g_memdup2 (array, size * n) : NULL;
	guint              i;

	for (i = 0; was != NULL && i < n; i++)
		memcpy ((guint8 *) array + size * to[i], was + size * i, size);
}

/* Sorts the vertices by where they are round the axle, for only those near the ground move,
 * and only they are sent. */
static void
sort_mesh (Mesh  *mesh,
           guint *begins)
{
	const guint          n = (guint) mesh->vertexCount;
	g_autofree guint8   *of = g_new (guint8, n);
	g_autofree guint32  *to = g_new (guint32, n);
	guint                next[SECTORS];
	guint                i;

	memset (begins, 0, (SECTORS + 1) * sizeof *begins);
	for (i = 0; i < n; i++)
	{
		const gfloat turn = atan2f (mesh->vertices[i * 3 + 1], mesh->vertices[i * 3]) / (2.0f * (gfloat) G_PI);

		of[i] = (guint8) ((guint) ((turn < 0.0f ? turn + 1.0f : turn) * SECTORS) % SECTORS);
		begins[of[i] + 1u]++;
	}
	for (i = 0; i < SECTORS; i++)
	{
		begins[i + 1] += begins[i];
		next[i] = begins[i];
	}
	for (i = 0; i < n; i++)
		to[i] = next[of[i]]++;
	reorder (mesh->vertices, 12, to, n);
	reorder (mesh->normals, 12, to, n);
	reorder (mesh->texcoords, 8, to, n);
	reorder (mesh->texcoords2, 8, to, n);
	reorder (mesh->tangents, 16, to, n);
	reorder (mesh->colors, 4, to, n);
	for (i = 0; i < (guint) mesh->triangleCount * 3; i++)
		mesh->indices[i] = (gushort) to[mesh->indices[i]];
}

static void
drop_parts (LrgTireLook *self)
{
	guint i;

	for (i = 0; i < self->parts->len; i++)
	{
		Part *part = &g_array_index (self->parts, Part, i);

		g_clear_object (&part->mesh);
		g_free (part->rest);
	}
	g_array_set_size (self->parts, 0);
	g_clear_object (&self->model);
	g_clear_pointer (&self->data, lrg_mesh_data_free);
}

/* What a mesh is made of while its edges are halved */
typedef struct
{
	GArray *vertices;          /* gfloat[ROW]: place, normal, texcoords, colour */
	GArray *triangles;         /* guint32[3] */
} Fine;

#define ROW 12

static gfloat
get_length (const Fine *fine,
            guint32     a,
            guint32     b)
{
	const gfloat *all = (const gfloat *) fine->vertices->data;
	gfloat        sum = 0.0f;
	guint         k;

	for (k = 0; k < 3; k++)
	{
		const gfloat off = all[a * ROW + k] - all[b * ROW + k];

		sum += off * off;
	}
	return sqrtf (sum);
}

/* The vertex in the middle of an edge: the same one for both of its triangles. */
static guint32
halve (Fine       *fine,
       GHashTable *middles,
       guint32     a,
       guint32     b)
{
	const guint64 name = ((guint64) MIN (a, b) << 32) | MAX (a, b);
	gpointer      known;
	gfloat        row[ROW];
	gfloat        size;
	guint32       at;
	guint         k;

	if (g_hash_table_lookup_extended (middles, &name, NULL, &known))
		return GPOINTER_TO_UINT (known);
	for (k = 0; k < ROW; k++)
		row[k] = 0.5f * (g_array_index (fine->vertices, gfloat, a * ROW + k) + g_array_index (fine->vertices, gfloat, b * ROW + k));
	size = sqrtf (row[3] * row[3] + row[4] * row[4] + row[5] * row[5]);
	for (k = 3; k < 6 && size > 1e-6f; k++)
		row[k] /= size;
	at = fine->vertices->len / ROW;
	g_array_append_vals (fine->vertices, row, ROW);
	g_hash_table_insert (middles, g_memdup2 (&name, sizeof name), GUINT_TO_POINTER (at));
	return at;
}

/* Halves every edge that is too long.  Only its length decides, so that two triangles always
 * agree, also over a crease, and no gap opens.  Returns whether there was one. */
static gboolean
refine_once (Fine *fine)
{
	g_autoptr(GHashTable) middles = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	GArray               *out = g_array_sized_new (FALSE, FALSE, sizeof (guint32), fine->triangles->len * 2);
	gboolean              any = FALSE;
	guint                 i;
	guint                 k;

	for (i = 0; i < fine->triangles->len; i += 3)
	{
		guint32  v[3];
		guint32  m[3];
		gboolean cut[3];
		guint    n = 0;
		guint    first = 0;

		for (k = 0; k < 3; k++)
			v[k] = g_array_index (fine->triangles, guint32, i + k);
		for (k = 0; k < 3; k++)
		{
			cut[k] = get_length (fine, v[k], v[(k + 1) % 3]) > EDGE;
			m[k] = cut[k] ? halve (fine, middles, v[k], v[(k + 1) % 3]) : 0;
			n += cut[k] ? 1 : 0;
		}
		any = any || n > 0;
		if (n == 0)
			g_array_append_vals (out, v, 3);
		else if (n == 3)
		{
			const guint32 four[12] = { v[0], m[0], m[2], m[0], v[1], m[1], m[2], m[1], v[2], m[0], m[1], m[2] };

			g_array_append_vals (out, four, 12);
		}
		else if (n == 1)
		{
			while (!cut[first])
				first++;
			{
				const guint32 a = v[first], b = v[(first + 1) % 3], c = v[(first + 2) % 3], half = m[first];
				const guint32 two[6] = { a, half, c, half, b, c };

				g_array_append_vals (out, two, 6);
			}
		}
		else
		{
			/* begin behind the edge that stays */
			while (cut[(first + 2) % 3])
				first++;
			{
				const guint32 a = v[first], b = v[(first + 1) % 3], c = v[(first + 2) % 3];
				const guint32 ab = m[first], bc = m[(first + 1) % 3];
				const guint32 three[9] = { ab, b, bc, a, ab, bc, a, bc, c };

				g_array_append_vals (out, three, 9);
			}
		}
	}
	g_array_unref (fine->triangles);
	fine->triangles = out;
	return any;
}

/* @is with edges that can bend, in arrays of raylib. */
static void
refine (const Mesh *is,
        Mesh       *out)
{
	Fine  fine;
	guint i;
	guint pass;
	gint  k;

	fine.vertices = g_array_new (FALSE, TRUE, sizeof (gfloat));
	fine.triangles = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_array_set_size (fine.vertices, (guint) is->vertexCount * ROW);
	for (i = 0; i < (guint) is->vertexCount; i++)
	{
		gfloat *row = &g_array_index (fine.vertices, gfloat, i * ROW);

		memcpy (row, is->vertices + (gsize) i * 3, 3 * sizeof *row);
		memcpy (row + 3, is->normals + (gsize) i * 3, 3 * sizeof *row);
		if (is->texcoords != NULL)
			memcpy (row + 6, is->texcoords + (gsize) i * 2, 2 * sizeof *row);
		for (k = 0; is->colors != NULL && k < 4; k++)
			row[8 + k] = (gfloat) is->colors[i * 4 + (guint) k];
	}
	for (k = 0; k < is->triangleCount * 3; k++)
	{
		const guint32 at = is->indices != NULL ? is->indices[k] : (guint32) k;

		g_array_append_val (fine.triangles, at);
	}
	for (pass = 0; pass < 4; pass++)
	{
		guint n = 0;

		/* no more vertices than an index can name */
		for (i = 0; i < fine.triangles->len; i++)
			n += get_length (&fine, g_array_index (fine.triangles, guint32, i),
			                 g_array_index (fine.triangles, guint32, i % 3 == 2 ? i - 2 : i + 1)) > EDGE ? 1 : 0;
		if (n == 0 || fine.vertices->len / ROW + n > MOST_VERTICES || !refine_once (&fine))
			break;
	}
	memset (out, 0, sizeof *out);
	out->vertexCount = (gint) (fine.vertices->len / ROW);
	out->triangleCount = (gint) (fine.triangles->len / 3);
	out->vertices = MemAlloc ((guint) out->vertexCount * 12);
	out->normals = MemAlloc ((guint) out->vertexCount * 12);
	out->texcoords = MemAlloc ((guint) out->vertexCount * 8);
	out->colors = is->colors != NULL ? MemAlloc ((guint) out->vertexCount * 4) : NULL;
	out->indices = MemAlloc ((guint) out->triangleCount * 6);
	for (i = 0; i < (guint) out->vertexCount; i++)
	{
		const gfloat *row = &g_array_index (fine.vertices, gfloat, i * ROW);

		memcpy (out->vertices + (gsize) i * 3, row, 3 * sizeof *row);
		memcpy (out->normals + (gsize) i * 3, row + 3, 3 * sizeof *row);
		memcpy (out->texcoords + (gsize) i * 2, row + 6, 2 * sizeof *row);
		for (k = 0; out->colors != NULL && k < 4; k++)
			out->colors[i * 4 + (guint) k] = (guchar) (row[8 + k] + 0.5f);
	}
	for (i = 0; i < fine.triangles->len; i++)
		out->indices[i] = (gushort) g_array_index (fine.triangles, guint32, i);
	g_array_unref (fine.vertices);
	g_array_unref (fine.triangles);
}

/* A copy of each mesh of @model that can be written to. */
static gboolean
copy_model (LrgTireLook *self,
            GrlModel    *model)
{
	const Model *from = (const Model *) grl_model_get_handle (model);
	gint         i;
	gint         k;

	drop_parts (self);
	self->model = (GrlModel *) g_object_ref (model);
	for (i = 0; from != NULL && i < from->meshCount; i++)
	{
		const Mesh       *is = &from->meshes[i];
		const gsize       n = (gsize) MAX (is->vertexCount, 0);
		Part              part;
		Mesh              mesh;
		g_autoptr(GError) error = NULL;

		memset (&part, 0, sizeof part);
		if (n == 0 || n > 65535 || is->vertices == NULL || is->normals == NULL)
			return FALSE;
		/* one with more than a tire of ours has: as it is */
		if (is->tangents == NULL && is->texcoords2 == NULL)
			refine (is, &mesh);
		else
		{
			memset (&mesh, 0, sizeof mesh);
			mesh.vertexCount = is->vertexCount;
			mesh.triangleCount = is->triangleCount;
			mesh.vertices = copy_array (is->vertices, n * 12);
			mesh.normals = copy_array (is->normals, n * 12);
			mesh.texcoords = copy_array (is->texcoords, n * 8);
			mesh.texcoords2 = copy_array (is->texcoords2, n * 8);
			mesh.tangents = copy_array (is->tangents, n * 16);
			mesh.colors = copy_array (is->colors, n * 4);
			mesh.indices = copy_array (is->indices, (gsize) is->triangleCount * 6);
		}
		if (mesh.indices == NULL)
		{
			mesh.indices = MemAlloc ((guint) mesh.triangleCount * 6);
			for (k = 0; k < mesh.triangleCount * 3; k++)
				mesh.indices[k] = (gushort) k;
		}
		sort_mesh (&mesh, part.begins);
		part.n = (guint) mesh.vertexCount;
		part.rest = g_new (gfloat, (gsize) part.n * 6);
		memcpy (part.rest, mesh.vertices, (gsize) part.n * 12);
		memcpy (part.rest + (gsize) part.n * 3, mesh.normals, (gsize) part.n * 12);
		g_debug ("LrgTireLook: %d vertices, %u to bend with", is->vertexCount, part.n);
		part.mesh = lrg_mesh_simplify_wrap_raylib_mesh (&mesh, &error);
		if (part.mesh == NULL)
		{
			g_debug ("LrgTireLook: %s", error->message);
			g_free (part.rest);
			return FALSE;
		}
		g_array_append_val (self->parts, part);
	}
	return self->parts->len > 0;
}

/* ==========================================================================
 * What the renderer asks
 * ========================================================================== */

static const LrgMeshData *
live_get_mesh (gpointer data)
{
	LrgTireLook *self = data;
	guint        i;

	if (self->data != NULL && self->data_revision == self->revision)
		return self->data;
	g_clear_pointer (&self->data, lrg_mesh_data_free);
	for (i = 0; i < self->parts->len; i++)
	{
		Part                  *part = &g_array_index (self->parts, Part, i);
		g_autoptr(LrgMeshData) one = NULL;

		bend_part (self, part);
		one = lrg_mesh_data_new_from_mesh (part->mesh, NULL);
		if (one == NULL)
			continue;
		if (self->data == NULL)
			self->data = g_steal_pointer (&one);
		else
			lrg_mesh_data_append (self->data, one, NULL);
	}
	self->data_revision = self->revision;
	return self->data;
}

static guint64
live_get_revision (gpointer data)
{
	return ((LrgTireLook *) data)->revision;
}

static gboolean
live_get_bounds (gpointer          data,
                 LrgBoundingBox3D *out)
{
	const LrgTireLook *self = data;
	const gfloat       side = 0.5f * self->shape.width + BULGE * MAX (self->shape.radius - self->shape.stands, 0.0f) + 0.02f;
	const gfloat       round = self->shape.radius + 0.03f;

	out->min.x = out->min.y = -round;
	out->max.x = out->max.y = round;
	out->min.z = -side;
	out->max.z = side;
	return TRUE;
}

static guint
live_get_n_parts (gpointer data)
{
	return ((LrgTireLook *) data)->parts->len;
}

static gboolean
live_get_part (gpointer           data,
               guint              index,
               GrlMesh          **mesh,
               guint             *material_slot,
               LrgBoundingBox3D  *bounds)
{
	LrgTireLook *self = data;
	Part        *part = &g_array_index (self->parts, Part, index);

	bend_part (self, part);
	*mesh = part->mesh;
	*material_slot = 0;
	return live_get_bounds (self, bounds);
}

static const LrgMeshLive live = { live_get_mesh, live_get_revision, live_get_bounds, live_get_n_parts, live_get_part };

/* ==========================================================================
 * Of the vehicle
 * ========================================================================== */

LrgTireLook *
_lrg_tire_look_new (LrgMeshRendererComponent *renderer)
{
	LrgTireLook *self = g_new0 (LrgTireLook, 1);

	g_set_weak_pointer (&self->renderer, renderer);
	self->parts = g_array_new (FALSE, FALSE, sizeof (Part));
	self->revision = 1;
	return self;
}

void
_lrg_tire_look_free (LrgTireLook *self)
{
	if (self == NULL)
		return;
	if (self->given && self->renderer != NULL)
		_lrg_mesh_renderer_component_set_live (self->renderer, NULL, NULL);
	g_clear_weak_pointer (&self->renderer);
	drop_parts (self);
	g_array_unref (self->parts);
	g_free (self);
}

void
_lrg_tire_look_set (LrgTireLook        *self,
                    const LrgTireShape *shape)
{
	const gboolean round = shape->radius - shape->stands < LEAST;
	const gboolean was = self->shape.radius - self->shape.stands < LEAST;
	GrlModel      *model;
	gfloat         off = 0.0f;
	guint          k;

	if (self->renderer == NULL || self->failed || !IsWindowReady ())
		return;
	/* one that has always been round stays the shared mesh */
	if (round && !self->given)
		return;
	model = lrg_mesh_renderer_component_get_model (self->renderer);
	if (model == NULL)
		return;
	if (model != self->model)
	{
		if (!copy_model (self, model))
		{
			self->failed = TRUE;
			drop_parts (self);
			if (self->given)
				_lrg_mesh_renderer_component_set_live (self->renderer, NULL, NULL);
			self->given = FALSE;
			return;
		}
		self->shape = *shape;
		self->revision++;
		self->given = TRUE;
		_lrg_mesh_renderer_component_set_live (self->renderer, &live, self);
		return;
	}
	/* a tenth of a millimetre at the tread is nothing to draw it again for */
	for (k = 0; k < 3; k++)
		off = MAX (off, fabsf (shape->down[k] - self->shape.down[k]));
	if ((round && was) || (off < 2e-4f && fabsf (shape->stands - self->shape.stands) < 1e-4f && shape->radius == self->shape.radius))
		return;
	self->shape = *shape;
	self->revision++;
}
