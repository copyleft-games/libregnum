/* lrg-sculpt-parts.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSculptParts.  Each part has room for more vertices and triangles than
 * it has, so that added detail seldom needs new buffers.
 */

#include "config.h"

#include <string.h>
#include <raylib.h>

#include "lrg-sculpt-parts-private.h"
#include "../../graphics/lrg-mesh-simplify.h"
#include "../../modelling/lrg-mesh-sculpt-private.h"

/* 16 bit indices */
#define MAX_PART_VERTICES (65535u)

typedef struct
{
	GrlMesh *mesh;
	guint32 *vertices;       /* of the sculpt, by number in the part */
	guint    n_vertices;
	guint    room_vertices;
	guint    room_triangles;
	gfloat  *colors;         /* linear, as last converted */
	guint    attributes;     /* bits the buffers were made for */
	guint64  shape_serial;
	guint64  topology_serial;
} Part;

struct _LrgSculptParts
{
	LrgMeshSculpt *sculpt;
	GPtrArray     *parts;
	guint64        n_bytes;
	guint          n_buffers;
};

static void
part_free (gpointer data)
{
	Part *part = (Part *) data;

	g_clear_object (&part->mesh);
	g_free (part->vertices);
	g_free (part->colors);
	g_free (part);
}

LrgSculptParts *
_lrg_sculpt_parts_new (LrgMeshSculpt *sculpt)
{
	LrgSculptParts *self = g_new0 (LrgSculptParts, 1);

	self->sculpt = (LrgMeshSculpt *) g_object_ref (sculpt);
	self->parts = g_ptr_array_new_with_free_func (part_free);
	return self;
}

void
_lrg_sculpt_parts_free (LrgSculptParts *self)
{
	if (self == NULL)
		return;
	g_object_unref (self->sculpt);
	g_ptr_array_unref (self->parts);
	g_free (self);
}

static guint
attribute_bits (const LrgMeshData *mesh)
{
	return (mesh->attrs[LRG_MESH_ATTRIBUTE_UV] != NULL ? 1u : 0u) |
	       (mesh->attrs[LRG_MESH_ATTRIBUTE_UV2] != NULL ? 2u : 0u) |
	       (mesh->attrs[LRG_MESH_ATTRIBUTE_COLOR] != NULL ? 4u : 0u);
}

/* Copies an attribute of the part's vertices into its own array, and sends
 * it when the part is on the GPU. */
static void
fill (LrgSculptParts   *self,
      Part             *part,
      Mesh             *mesh,
      LrgMeshAttribute  attribute,
      gfloat           *out,
      gint              buffer)
{
	const LrgMeshData *data = self->sculpt->core->mesh;
	const gfloat      *in = (const gfloat *) data->attrs[attribute];
	guint              n = _lrg_mesh_attribute_components (attribute);
	guint              i;

	if (in == NULL || out == NULL)
		return;
	for (i = 0; i < part->n_vertices; i++)
		memcpy (out + (gsize) i * n, in + (gsize) part->vertices[i] * n, n * sizeof (gfloat));
	if (mesh->vboId != NULL)
	{
		UpdateMeshBuffer (*mesh, buffer, out, (gint) (part->n_vertices * n * sizeof (gfloat)), 0);
		self->n_bytes += part->n_vertices * n * sizeof (gfloat);
	}
}

/* Colours are display bytes on the GPU; converting is slow, so only for the
 * ones that changed. */
static void
fill_colors (LrgSculptParts *self,
             Part           *part,
             Mesh           *mesh,
             gboolean        all)
{
	const LrgMeshData *data = self->sculpt->core->mesh;
	const gfloat      *in = (const gfloat *) data->attrs[LRG_MESH_ATTRIBUTE_COLOR];
	gboolean           changed = FALSE;
	guint              i;
	gint               k;

	if (in == NULL || mesh->colors == NULL)
		return;
	for (i = 0; i < part->n_vertices; i++)
	{
		const gfloat *from = in + (gsize) part->vertices[i] * 4;
		gfloat       *last = part->colors + (gsize) i * 4;
		gfloat        display[4];

		if (!all && memcmp (from, last, 4 * sizeof (gfloat)) == 0)
			continue;
		changed = TRUE;
		memcpy (last, from, 4 * sizeof (gfloat));
		lrg_mesh_data_color_to_srgb (from, display);
		for (k = 0; k < 4; k++)
			mesh->colors[i * 4 + (guint) k] = (guchar) (CLAMP (display[k], 0.0f, 1.0f) * 255.0f + 0.5f);
	}
	if (changed && mesh->vboId != NULL)
	{
		UpdateMeshBuffer (*mesh, 3, mesh->colors, (gint) (part->n_vertices * 4), 0);
		self->n_bytes += part->n_vertices * 4;
	}
}

/* Numbers the vertices of @leaf in the order its triangles use them and
 * writes the triangles. */
static guint16 *
number_vertices (LrgSculptCore *core,
                 Part          *part,
                 const ScLeaf  *leaf)
{
	guint16 *indices = (guint16 *) MemAlloc (MAX (leaf->tris.n, 1) * 3 * (guint) sizeof (guint16));
	guint    i;

	part->vertices = g_renew (guint32, part->vertices, MAX ((gsize) leaf->tris.n * 3, 1));
	part->n_vertices = 0;
	for (i = 0; i < leaf->tris.n * 3; i++)
	{
		guint32 v = core->mesh->indices[(gsize) leaf->tris.items[i / 3] * 3 + i % 3];

		if (core->mark[v] == SC_NONE)
		{
			core->mark[v] = part->n_vertices;
			part->vertices[part->n_vertices++] = v;
		}
		indices[i] = (guint16) core->mark[v];
	}
	for (i = 0; i < part->n_vertices; i++)
		core->mark[part->vertices[i]] = SC_NONE;
	return indices;
}

/* New buffers, with room to grow. */
static void
make_buffers (LrgSculptParts *self,
              Part           *part,
              guint           n_triangles,
              guint16        *indices)
{
	const LrgMeshData *data = self->sculpt->core->mesh;
	g_autoptr(GError)  error = NULL;
	Mesh               mesh;
	Mesh              *handle;

	g_clear_object (&part->mesh);
	part->room_vertices = MIN (part->n_vertices + part->n_vertices / 2 + 64, MAX_PART_VERTICES);
	part->room_triangles = n_triangles + n_triangles / 2 + 64;
	part->attributes = attribute_bits (data);
	memset (&mesh, 0, sizeof mesh);
	mesh.vertexCount = (gint) part->room_vertices;
	mesh.triangleCount = (gint) part->room_triangles;
	/* MemAlloc() clears */
	mesh.vertices = (gfloat *) MemAlloc (part->room_vertices * 12);
	mesh.normals = (gfloat *) MemAlloc (part->room_vertices * 12);
	if (part->attributes & 1)
		mesh.texcoords = (gfloat *) MemAlloc (part->room_vertices * 8);
	if (part->attributes & 2)
		mesh.texcoords2 = (gfloat *) MemAlloc (part->room_vertices * 8);
	if (part->attributes & 4)
	{
		mesh.colors = (guchar *) MemAlloc (part->room_vertices * 4);
		part->colors = g_renew (gfloat, part->colors, (gsize) part->room_vertices * 4);
	}
	mesh.indices = (gushort *) MemAlloc (part->room_triangles * 3 * (guint) sizeof (gushort));
	memcpy (mesh.indices, indices, (gsize) n_triangles * 3 * sizeof (gushort));
	fill (self, part, &mesh, LRG_MESH_ATTRIBUTE_POSITION, mesh.vertices, 0);
	fill (self, part, &mesh, LRG_MESH_ATTRIBUTE_NORMAL, mesh.normals, 0);
	fill (self, part, &mesh, LRG_MESH_ATTRIBUTE_UV, mesh.texcoords, 0);
	fill (self, part, &mesh, LRG_MESH_ATTRIBUTE_UV2, mesh.texcoords2, 0);
	fill_colors (self, part, &mesh, TRUE);
	part->mesh = lrg_mesh_simplify_wrap_raylib_mesh (&mesh, &error);
	if (part->mesh == NULL)
	{
		g_debug ("LrgSculptParts: %s", error->message);
		return;
	}
	self->n_buffers++;
	self->n_bytes += (gsize) part->room_vertices * 24 + (gsize) part->room_triangles * 6;
	handle = (Mesh *) grl_mesh_get_handle (part->mesh);
	handle->vertexCount = (gint) part->n_vertices;
	handle->triangleCount = (gint) n_triangles;
}

static void
update_part (LrgSculptParts *self,
             Part           *part,
             const ScLeaf   *leaf)
{
	LrgSculptCore *core = self->sculpt->core;
	gboolean       other = part->mesh == NULL || part->topology_serial != leaf->topology_serial ||
	                       part->attributes != attribute_bits (core->mesh);
	Mesh          *handle;

	if (!other && part->shape_serial == leaf->shape_serial)
		return;
	part->topology_serial = leaf->topology_serial;
	part->shape_serial = leaf->shape_serial;
	if (leaf->tris.n == 0)
	{
		g_clear_object (&part->mesh);
		return;
	}
	if (other)
	{
		guint16 *indices = number_vertices (core, part, leaf);

		if (part->n_vertices > MAX_PART_VERTICES)
		{
			/* a leaf has far fewer triangles */
			MemFree (indices);
			g_return_if_reached ();
		}
		if (part->mesh == NULL || part->n_vertices > part->room_vertices || leaf->tris.n > part->room_triangles ||
		    part->attributes != attribute_bits (core->mesh))
		{
			make_buffers (self, part, leaf->tris.n, indices);
			MemFree (indices);
			return;
		}
		handle = (Mesh *) grl_mesh_get_handle (part->mesh);
		memcpy (handle->indices, indices, (gsize) leaf->tris.n * 3 * sizeof (gushort));
		MemFree (indices);
		handle->vertexCount = (gint) part->n_vertices;
		handle->triangleCount = (gint) leaf->tris.n;
		if (handle->vboId != NULL)
			UpdateMeshBuffer (*handle, 6, handle->indices, (gint) (leaf->tris.n * 3 * sizeof (gushort)), 0);
		self->n_bytes += (gsize) leaf->tris.n * 6;
		fill (self, part, handle, LRG_MESH_ATTRIBUTE_UV, handle->texcoords, 1);
		fill (self, part, handle, LRG_MESH_ATTRIBUTE_UV2, handle->texcoords2, 5);
	}
	handle = (Mesh *) grl_mesh_get_handle (part->mesh);
	fill (self, part, handle, LRG_MESH_ATTRIBUTE_POSITION, handle->vertices, 0);
	fill (self, part, handle, LRG_MESH_ATTRIBUTE_NORMAL, handle->normals, 2);
	fill_colors (self, part, handle, other);
}

guint
_lrg_sculpt_parts_update (LrgSculptParts *self)
{
	const LrgSculptCore *core = self->sculpt->core;
	guint                i;

	while (self->parts->len < core->leaves->len)
		g_ptr_array_add (self->parts, g_new0 (Part, 1));
	for (i = 0; i < core->leaves->len; i++)
		update_part (self, (Part *) g_ptr_array_index (self->parts, i),
		             (const ScLeaf *) g_ptr_array_index (core->leaves, i));
	return core->leaves->len;
}

gboolean
_lrg_sculpt_parts_get (LrgSculptParts    *self,
                       guint              index,
                       GrlMesh          **mesh,
                       guint             *material_slot,
                       LrgBoundingBox3D  *bounds)
{
	const Part   *part = (const Part *) g_ptr_array_index (self->parts, index);
	const ScLeaf *leaf = (const ScLeaf *) g_ptr_array_index (self->sculpt->core->leaves, index);

	if (part->mesh == NULL)
		return FALSE;
	*mesh = part->mesh;
	*material_slot = 0;
	lrg_mesh_data_get_submesh (self->sculpt->core->mesh, leaf->submesh, NULL, material_slot, NULL, NULL);
	bounds->min.x = leaf->min[0];
	bounds->min.y = leaf->min[1];
	bounds->min.z = leaf->min[2];
	bounds->max.x = leaf->max[0];
	bounds->max.y = leaf->max[1];
	bounds->max.z = leaf->max[2];
	return TRUE;
}

gboolean
_lrg_sculpt_parts_get_bounds (LrgMeshSculpt    *sculpt,
                              LrgBoundingBox3D *bounds)
{
	const LrgSculptCore *core = sculpt->core;
	gboolean             found = FALSE;
	guint                i;

	for (i = 0; i < core->leaves->len; i++)
	{
		const ScLeaf *leaf = (const ScLeaf *) g_ptr_array_index (core->leaves, i);

		if (leaf->tris.n == 0)
			continue;
		bounds->min.x = found ? MIN (bounds->min.x, leaf->min[0]) : leaf->min[0];
		bounds->min.y = found ? MIN (bounds->min.y, leaf->min[1]) : leaf->min[1];
		bounds->min.z = found ? MIN (bounds->min.z, leaf->min[2]) : leaf->min[2];
		bounds->max.x = found ? MAX (bounds->max.x, leaf->max[0]) : leaf->max[0];
		bounds->max.y = found ? MAX (bounds->max.y, leaf->max[1]) : leaf->max[1];
		bounds->max.z = found ? MAX (bounds->max.z, leaf->max[2]) : leaf->max[2];
		found = TRUE;
	}
	return found;
}

void
_lrg_sculpt_parts_get_counts (const LrgSculptParts *self,
                              guint64              *bytes,
                              guint                *buffers)
{
	*bytes = self->n_bytes;
	*buffers = self->n_buffers;
}
