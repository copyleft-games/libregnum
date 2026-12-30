/* lrg-mesh-fine.c - copies of meshes that can be bent
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A mesh bends only at its vertices: a flat door has four.  Used by tires and by bodies that
 * crumple.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-mesh-fine-private.h"

static gpointer
copy_array (gconstpointer from,
            gsize         size)
{
	gpointer to = from != NULL ? MemAlloc ((guint) size) : NULL;

	if (to != NULL)
		memcpy (to, from, size);
	return to;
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
refine_once (Fine   *fine,
             gfloat  edge)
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
			cut[k] = get_length (fine, v[k], v[(k + 1) % 3]) > edge;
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
void
_lrg_mesh_refine (const Mesh *is,
                  gfloat      edge,
                  guint       most,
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
			                 g_array_index (fine.triangles, guint32, i % 3 == 2 ? i - 2 : i + 1)) > edge ? 1 : 0;
		if (n == 0 || fine.vertices->len / ROW + n > most || !refine_once (&fine, edge))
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

void
_lrg_mesh_copy_fine (const Mesh *is,
                     gfloat      edge,
                     guint       most,
                     Mesh       *out)
{
	const gsize n = (gsize) MAX (is->vertexCount, 0);
	gint        k;

	if (is->tangents == NULL && is->texcoords2 == NULL)
	{
		_lrg_mesh_refine (is, edge, most, out);
		return;
	}
	memset (out, 0, sizeof *out);
	out->vertexCount = is->vertexCount;
	out->triangleCount = is->triangleCount;
	out->vertices = copy_array (is->vertices, n * 12);
	out->normals = copy_array (is->normals, n * 12);
	out->texcoords = copy_array (is->texcoords, n * 8);
	out->texcoords2 = copy_array (is->texcoords2, n * 8);
	out->tangents = copy_array (is->tangents, n * 16);
	out->colors = copy_array (is->colors, n * 4);
	out->indices = copy_array (is->indices, (gsize) is->triangleCount * 6);
	if (out->indices != NULL)
		return;
	out->indices = MemAlloc ((guint) out->triangleCount * 6);
	for (k = 0; k < out->triangleCount * 3; k++)
		out->indices[k] = (gushort) k;
}
