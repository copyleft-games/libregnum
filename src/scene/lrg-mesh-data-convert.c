/* lrg-mesh-data-convert.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshData to and from LrgUvMesh, raylib meshes, GrlModel and
 * LrgBakeBvh.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>

#include "lrg-mesh-data.h"
#include "lrg-mesh-data-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-mesh-simplify.h"
#include "../graphics/lrg-gpu-thread-private.h"

/* ==========================================================================
 * LrgUvMesh
 * ========================================================================== */

LrgMeshData *
lrg_mesh_data_new_from_uv_mesh (LrgUvMesh *mesh)
{
	LrgMeshData   *self;
	const gfloat  *values;
	const guint32 *indices;
	gsize          n;

	g_return_val_if_fail (LRG_IS_UV_MESH (mesh), NULL);

	self = lrg_mesh_data_new ();
	values = lrg_uv_mesh_get_positions (mesh, &n);
	lrg_mesh_data_set_positions (self, values, n);
	indices = lrg_uv_mesh_get_indices (mesh, &n);
	lrg_mesh_data_set_indices (self, indices, n);
	values = lrg_uv_mesh_get_normals (mesh, &n);
	lrg_mesh_data_set_normals (self, values, n);
	values = lrg_uv_mesh_get_uvs (mesh, &n);
	lrg_mesh_data_set_uvs (self, values, n);
	values = lrg_uv_mesh_get_uv2 (mesh, &n);
	lrg_mesh_data_set_uv2 (self, values, n);
	return self;
}

LrgUvMesh *
lrg_mesh_data_to_uv_mesh (const LrgMeshData  *self,
                          GError            **error)
{
	LrgUvMesh     *mesh;
	const gfloat  *values;
	const guint32 *indices;
	gsize          n_floats;
	gsize          n;

	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	indices = lrg_mesh_data_get_indices (self, &n);
	if (indices == NULL)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "The mesh has no triangles");
		return NULL;
	}
	if (!_lrg_mesh_data_check_indices (self, NULL, error))
		return NULL;
	values = lrg_mesh_data_get_positions (self, &n_floats);
	mesh = lrg_uv_mesh_new (values, n_floats, indices, n);
	if (mesh == NULL)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "The triangles were refused");
		return NULL;
	}
	values = lrg_mesh_data_get_normals (self, &n);
	lrg_uv_mesh_set_normals (mesh, values, n);
	values = lrg_mesh_data_get_uvs (self, &n);
	lrg_uv_mesh_set_uvs (mesh, values, n);
	values = lrg_mesh_data_get_uv2 (self, &n);
	lrg_uv_mesh_set_uv2 (mesh, values, n);
	return mesh;
}

gboolean
lrg_mesh_data_unwrap (LrgMeshData       *self,
                      LrgUvUnwrap       *unwrap,
                      LrgMeshAttribute   target,
                      GError           **error)
{
	g_autoptr(LrgUvUnwrap) fallback = NULL;
	g_autoptr(LrgUvMesh)   in = NULL;
	g_autoptr(LrgUvMesh)   out = NULL;
	const guint32         *xrefs;
	const guint32         *indices;
	const gfloat          *uv;
	guint                  n_vertices;
	gsize                  n_indices;
	gsize                  n_floats;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (unwrap == NULL || LRG_IS_UV_UNWRAP (unwrap), FALSE);
	g_return_val_if_fail (target == LRG_MESH_ATTRIBUTE_UV || target == LRG_MESH_ATTRIBUTE_UV2, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (unwrap == NULL)
		unwrap = fallback = lrg_uv_unwrap_new ();
	in = lrg_mesh_data_to_uv_mesh (self, error);
	if (in == NULL)
		return FALSE;
	out = lrg_uv_unwrap_run (unwrap, in, error);
	if (out == NULL)
		return FALSE;

	/* The unwrapper keeps the triangles and splits vertices; replay the
	 * splits here, where every attribute and layer can follow. */
	xrefs = lrg_uv_unwrap_get_xrefs (unwrap, &n_vertices);
	indices = lrg_uv_mesh_get_indices (out, &n_indices);
	uv = lrg_uv_mesh_get_uv2 (out, &n_floats);
	if (xrefs == NULL || uv == NULL || n_indices != self->n_indices)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "The unwrapper changed the triangles");
		return FALSE;
	}
	_lrg_mesh_data_drop_faces (self);
	_lrg_mesh_data_gather_vertices (self, xrefs, n_vertices);
	memcpy (self->indices, indices, n_indices * sizeof (guint32));
	if (target == LRG_MESH_ATTRIBUTE_UV)
	{
		lrg_mesh_data_set_uvs (self, uv, n_floats);
		lrg_mesh_data_remove_attribute (self, LRG_MESH_ATTRIBUTE_TANGENT);
	}
	else
		lrg_mesh_data_set_uv2 (self, uv, n_floats);
	return TRUE;
}

/* ==========================================================================
 * From raylib
 * ========================================================================== */

LrgMeshData *
lrg_mesh_data_new_from_raylib (gconstpointer   mesh,
                               GError        **error)
{
	const Mesh            *m = (const Mesh *) mesh;
	g_autoptr(LrgMeshData) self = NULL;
	gsize                  n;
	gsize                  i;

	g_return_val_if_fail (mesh != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (m->vertices == NULL || m->vertexCount <= 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "The mesh has no vertices in CPU memory");
		return NULL;
	}
	n = (gsize) m->vertexCount;
	self = lrg_mesh_data_new ();
	lrg_mesh_data_set_positions (self, m->vertices, n * 3);
	lrg_mesh_data_set_normals (self, m->normals, n * 3);
	lrg_mesh_data_set_uvs (self, m->texcoords, n * 2);
	lrg_mesh_data_set_uv2 (self, m->texcoords2, n * 2);
	lrg_mesh_data_set_tangents (self, m->tangents, n * 4);
	if (m->colors != NULL)
	{
		gfloat *colors = lrg_mesh_data_edit_colors (self);

		for (i = 0; i < n; i++)
		{
			gfloat display[4];
			gint   c;

			for (c = 0; c < 4; c++)
				display[c] = m->colors[i * 4 + (gsize) c] / 255.0f;
			lrg_mesh_data_color_from_srgb (display, colors + i * 4);
		}
	}
	if (m->boneIndices != NULL && m->boneWeights != NULL)
	{
		guint16 *joints = lrg_mesh_data_edit_joints (self);

		for (i = 0; i < n * 4; i++)
			joints[i] = m->boneIndices[i];
		lrg_mesh_data_set_weights (self, m->boneWeights, n * 4);
	}

	self->n_indices = m->indices != NULL ? (gsize) MAX (m->triangleCount, 0) * 3 : n / 3 * 3;
	self->cap_indices = self->n_indices;
	self->indices = g_new (guint32, MAX (self->n_indices, 1));
	for (i = 0; i < self->n_indices; i++)
		self->indices[i] = m->indices != NULL ? m->indices[i] : (guint32) i;
	if (!_lrg_mesh_data_check_indices (self, NULL, error))
		return NULL;
	return g_steal_pointer (&self);
}

LrgMeshData *
lrg_mesh_data_new_from_mesh (GrlMesh  *mesh,
                             GError  **error)
{
	g_return_val_if_fail (GRL_IS_MESH (mesh), NULL);

	return lrg_mesh_data_new_from_raylib (grl_mesh_get_handle (mesh), error);
}

/* A raylib matrix (row-major struct layout m0, m4, ...) as 16
 * column-major floats. */
static void
matrix_to_floats (const Matrix *m,
                  gfloat       *out)
{
	const gfloat values[16] = {
		m->m0, m->m1, m->m2, m->m3, m->m4, m->m5, m->m6, m->m7,
		m->m8, m->m9, m->m10, m->m11, m->m12, m->m13, m->m14, m->m15
	};

	memcpy (out, values, sizeof values);
}

LrgMeshData *
lrg_mesh_data_new_from_model (GrlModel  *model,
                              GError   **error)
{
	g_autoptr(LrgMeshData) self = NULL;
	const Model           *m;
	gfloat                 matrix[16];
	gfloat                 identity[16];
	gint                   i;

	g_return_val_if_fail (GRL_IS_MODEL (model), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	m = (const Model *) grl_model_get_handle (model);
	self = lrg_mesh_data_new ();
	for (i = 0; m != NULL && i < m->meshCount; i++)
	{
		g_autoptr(LrgMeshData) part = NULL;
		gint                   slot = m->meshMaterial != NULL ? m->meshMaterial[i] : 0;

		/* the submesh exists even when the mesh has no CPU data, so that
		 * submesh i stays mesh i */
		lrg_mesh_data_begin_submesh (self, NULL, (guint) CLAMP (slot, 0, (gint) LRG_MESH_MAX_MATERIAL_SLOT));
		if (m->meshes[i].vertices == NULL || m->meshes[i].vertexCount <= 0)
			continue;
		part = lrg_mesh_data_new_from_raylib (&m->meshes[i], error);
		if (part == NULL)
			return NULL;
		lrg_mesh_data_append (self, part, NULL);
	}
	if (self->n_vertices == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "The model has no vertices in CPU memory");
		return NULL;
	}
	matrix_to_floats (&m->transform, matrix);
	lrg_math3d_identity (identity);
	if (memcmp (matrix, identity, sizeof matrix) != 0)
		lrg_mesh_data_transform (self, matrix);
	return g_steal_pointer (&self);
}

/* ==========================================================================
 * To raylib
 * ========================================================================== */

/* MemAlloc'd copy (UnloadMesh() frees it) of an attribute, NULL if absent. */
static gpointer
raylib_attribute (const LrgMeshData *self,
                  LrgMeshAttribute   attribute)
{
	gsize    size = self->n_vertices * _lrg_mesh_attribute_stride (attribute);
	gpointer copy;

	if (self->attrs[attribute] == NULL)
		return NULL;
	copy = MemAlloc ((guint) size);
	memcpy (copy, self->attrs[attribute], size);
	return copy;
}

/* 0 .. 1 to a byte; a value that is not finite becomes 0. */
static guint8
to_byte (gfloat value)
{
	if (!(value > 0.0f))
		return 0;
	return (guint8) (MIN (value, 1.0f) * 255.0f + 0.5f);
}

gboolean
lrg_mesh_data_to_raylib (const LrgMeshData  *self,
                         gpointer            out_mesh,
                         GError            **error)
{
	Mesh          *m = (Mesh *) out_mesh;
	const guint16 *joints;
	const gfloat  *colors;
	guint          highest = 0;
	gsize          i;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (out_mesh != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	memset (m, 0, sizeof (Mesh));
	if (self->n_indices == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "The mesh has no triangles");
		return FALSE;
	}
	if (!_lrg_mesh_data_check_indices (self, NULL, error))
		return FALSE;
	if (self->n_vertices > LRG_MESH_DATA_MAX_CHUNK_VERTICES)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		             "%u vertices do not fit 16-bit indices", self->n_vertices);
		return FALSE;
	}
	joints = (const guint16 *) self->attrs[LRG_MESH_ATTRIBUTE_JOINTS];
	if (self->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS] == NULL)
		joints = NULL;
	for (i = 0; joints != NULL && i < (gsize) self->n_vertices * 4; i++)
		highest = MAX (highest, joints[i]);
	if (highest > 255)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		             "Joint %u: a model has at most 256 joints", highest);
		return FALSE;
	}

	m->vertexCount = (gint) self->n_vertices;
	m->triangleCount = (gint) (self->n_indices / 3);
	m->vertices = (gfloat *) raylib_attribute (self, LRG_MESH_ATTRIBUTE_POSITION);
	m->normals = (gfloat *) raylib_attribute (self, LRG_MESH_ATTRIBUTE_NORMAL);
	m->texcoords = (gfloat *) raylib_attribute (self, LRG_MESH_ATTRIBUTE_UV);
	m->texcoords2 = (gfloat *) raylib_attribute (self, LRG_MESH_ATTRIBUTE_UV2);
	m->tangents = (gfloat *) raylib_attribute (self, LRG_MESH_ATTRIBUTE_TANGENT);
	colors = (const gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_COLOR];
	if (colors != NULL)
	{
		m->colors = (guchar *) MemAlloc (self->n_vertices * 4);
		for (i = 0; i < self->n_vertices; i++)
		{
			gfloat display[4];
			gint   c;

			lrg_mesh_data_color_to_srgb (colors + i * 4, display);
			for (c = 0; c < 4; c++)
				m->colors[i * 4 + (gsize) c] = to_byte (display[c]);
		}
	}
	if (joints != NULL)
	{
		m->boneCount = (gint) highest + 1;
		m->boneIndices = (guchar *) MemAlloc (self->n_vertices * 4);
		for (i = 0; i < (gsize) self->n_vertices * 4; i++)
			m->boneIndices[i] = (guchar) joints[i];
		m->boneWeights = (gfloat *) raylib_attribute (self, LRG_MESH_ATTRIBUTE_WEIGHTS);
	}
	m->indices = (gushort *) MemAlloc ((guint) (self->n_indices * sizeof (gushort)));
	for (i = 0; i < self->n_indices; i++)
		m->indices[i] = (gushort) self->indices[i];
	return TRUE;
}

/* The bytes of a model array grown to @n elements, the new ones zero. */
static gpointer
grow_model_array (gpointer data,
                  gsize    n_old,
                  gsize    n,
                  gsize    size)
{
	guint8 *out = (guint8 *) MemRealloc (data, (guint) (n * size));

	memset (out + n_old * size, 0, (n - n_old) * size);
	return out;
}

GPtrArray *
_lrg_mesh_data_model_chunks (const LrgMeshData *self)
{
	g_autoptr(LrgMeshData) with_normals = NULL;

	if (self->attrs[LRG_MESH_ATTRIBUTE_NORMAL] == NULL)
	{
		with_normals = lrg_mesh_data_copy (self);
		lrg_mesh_data_compute_normals (with_normals, self->smooth ? 180.0f : 0.0f);
		self = with_normals;
	}
	return lrg_mesh_data_split_chunks (self, LRG_MESH_DATA_MAX_CHUNK_VERTICES);
}

GrlModel *
lrg_mesh_data_to_model (const LrgMeshData  *self,
                        GError            **error)
{
	g_autoptr(GPtrArray)   chunks = NULL;
	g_autoptr(GPtrArray)   meshes = NULL;
	GrlModel              *model;
	Model                 *handle;
	guint                  n_slots;
	guint                  i;

	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (self->n_indices == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "The mesh has no triangles");
		return NULL;
	}
	if (!_lrg_mesh_data_check_indices (self, NULL, error))
		return NULL;
	if (!IsWindowReady ())
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_NO_GPU,
		                     "A graphics context is required to upload a mesh");
		return NULL;
	}

	chunks = _lrg_mesh_data_model_chunks (self);
	meshes = g_ptr_array_new_with_free_func (g_object_unref);
	for (i = 0; i < chunks->len; i++)
	{
		Mesh     mesh;
		GrlMesh *uploaded;

		if (!lrg_mesh_data_to_raylib ((const LrgMeshData *) g_ptr_array_index (chunks, i), &mesh, error))
			return NULL;
		uploaded = lrg_mesh_simplify_wrap_raylib_mesh (&mesh, error);
		if (uploaded == NULL)
			return NULL;
		g_ptr_array_add (meshes, uploaded);
	}

	/*
	 * graylib makes models of one mesh.  Such a model borrows the mesh:
	 * when it goes it clears its mesh structs without freeing what they
	 * point to, and drops its reference on the GrlMesh.  So the other
	 * chunks can sit in the same array as borrowed structs, with the
	 * GrlMesh objects that own them kept alive by the model.
	 */
	model = grl_model_new_from_mesh (GRL_MESH (g_ptr_array_index (meshes, 0)));
	handle = (Model *) grl_model_get_handle (model);
	n_slots = lrg_mesh_data_get_n_material_slots (self);
	handle->meshes = (Mesh *) grow_model_array (handle->meshes, 1, meshes->len, sizeof (Mesh));
	handle->meshMaterial = (gint *) grow_model_array (handle->meshMaterial, 1, meshes->len, sizeof (gint));
	handle->materials = (Material *) grow_model_array (handle->materials, 1, n_slots, sizeof (Material));
	for (i = 1; i < n_slots; i++)
		handle->materials[i] = LoadMaterialDefault ();
	handle->materialCount = (gint) n_slots;
	for (i = 0; i < meshes->len; i++)
	{
		guint slot = 0;

		lrg_mesh_data_get_submesh ((const LrgMeshData *) g_ptr_array_index (chunks, i), 0,
		                           NULL, &slot, NULL, NULL);
		handle->meshes[i] = *(const Mesh *) grl_mesh_get_handle (GRL_MESH (g_ptr_array_index (meshes, i)));
		handle->meshMaterial[i] = (gint) slot;
	}
	handle->meshCount = (gint) meshes->len;
	g_object_set_data_full (G_OBJECT (model), "lrg-mesh-data-chunks", g_steal_pointer (&meshes),
	                        (GDestroyNotify) g_ptr_array_unref);
	return model;
}

/* ==========================================================================
 * LrgBakeBvh
 * ========================================================================== */

LrgBakeBvh *
lrg_mesh_data_to_bvh (const LrgMeshData  *self,
                      GError            **error)
{
	static const gfloat  nowhere[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgBakeBvh) bvh = NULL;
	g_autofree guint32   *patched = NULL;
	const gfloat         *positions;
	const gfloat         *anchor = nowhere;
	g_autofree gfloat    *extended = NULL;
	gsize                 n_floats;
	gsize                 t;
	gsize                 i;

	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!_lrg_mesh_data_check_indices (self, NULL, error))
		return NULL;
	bvh = lrg_bake_bvh_new ();
	if (self->n_indices == 0)
		return g_steal_pointer (&bvh);

	/* NaN bounds would spoil the tree: collapse such triangles to a point
	 * of the mesh, which keeps the numbering and never hits. */
	positions = lrg_mesh_data_get_positions (self, &n_floats);
	for (t = 0; t < self->n_indices; t += 3)
	{
		gboolean finite = TRUE;

		for (i = 0; i < 9; i++)
			finite = finite && isfinite (positions[(gsize) self->indices[t + i / 3] * 3 + i % 3]);
		if (finite)
		{
			if (anchor == nowhere)
				anchor = positions + (gsize) self->indices[t] * 3;
			continue;
		}
		if (patched == NULL)
			patched = (guint32 *) g_memdup2 (self->indices, self->n_indices * sizeof (guint32));
		patched[t] = patched[t + 1] = patched[t + 2] = self->n_vertices;
	}
	if (patched != NULL)
	{
		extended = g_new (gfloat, n_floats + 3);
		memcpy (extended, positions, n_floats * sizeof (gfloat));
		memcpy (extended + n_floats, anchor, 3 * sizeof (gfloat));
		positions = extended;
		n_floats += 3;
	}
	if (!lrg_bake_bvh_build (bvh, positions, n_floats, patched != NULL ? patched : self->indices,
	                         self->n_indices))
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		                     "The hierarchy could not be built");
		return NULL;
	}
	return g_steal_pointer (&bvh);
}
