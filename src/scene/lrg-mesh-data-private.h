/* lrg-mesh-data-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Storage of LrgMeshData, shared by lrg-mesh-data.c (storage),
 * lrg-mesh-data-ops.c (geometry) and lrg-mesh-data-convert.c.
 *
 * Invariants:
 *  - attrs[POSITION] and every other non-NULL attribute and layer have
 *    room for cap_vertices values, of which n_vertices are set.
 *  - submeshes is NULL (one implicit submesh) or partitions the index
 *    list in order.
 *  - faces_authored: faces / n_faces hold the caller's polygons and
 *    indices their fans.  Otherwise faces is a cache of
 *    lrg_mesh_data_get_faces(), dropped by every triangle edit.
 *  - Indices can be out of range only through set_faces() and through
 *    set_vertices() with fewer vertices.
 */

#pragma once

#include "lrg-mesh-data.h"

G_BEGIN_DECLS

#define LRG_MESH_N_ATTRIBUTES      (8)
#define LRG_MESH_MAX_MATERIAL_SLOT (65535u)

typedef struct
{
	gchar  *name;
	guint   n_components;
	gfloat  default_value;
	gfloat *data;
} LrgMeshLayer;

typedef struct
{
	gchar *name;
	guint  slot;
	gsize  first;    /* into indices */
	gsize  count;
} LrgMeshSubmesh;

struct _LrgMeshData
{
	guint      n_vertices;
	guint      cap_vertices;
	gpointer   attrs[LRG_MESH_N_ATTRIBUTES];
	GPtrArray *layers;       /* LrgMeshLayer*, never NULL */

	guint32   *indices;
	gsize      n_indices;
	gsize      cap_indices;

	GArray    *submeshes;    /* LrgMeshSubmesh; NULL = one implicit */
	GPtrArray *slots;        /* gchar* or NULL entries, never NULL */

	gint      *faces;
	guint      n_faces;
	guint      total_face_indices;
	gboolean   faces_authored;
	gboolean   smooth;
	gboolean   reverse_winding;
};

/* The clear function of the submeshes array. */
G_GNUC_INTERNAL void _lrg_mesh_submesh_clear (gpointer data);

/* Bytes of one vertex of @attribute, and its number of values. */
G_GNUC_INTERNAL gsize _lrg_mesh_attribute_stride (LrgMeshAttribute attribute);
G_GNUC_INTERNAL guint _lrg_mesh_attribute_components (LrgMeshAttribute attribute);

/* Grows (with defaults) or shrinks every vertex array. */
G_GNUC_INTERNAL void _lrg_mesh_data_resize_vertices (LrgMeshData *self,
                                                     guint        n_vertices);

/* Creates @attribute with defaults when absent; returns its array. */
G_GNUC_INTERNAL gpointer _lrg_mesh_data_ensure_attribute (LrgMeshData      *self,
                                                          LrgMeshAttribute  attribute);

/* The triangles are about to change: forget the polygons. */
G_GNUC_INTERNAL void _lrg_mesh_data_drop_faces (LrgMeshData *self);

/* Replaces the vertices: new vertex i is a copy of old vertex source[i]. */
G_GNUC_INTERNAL void _lrg_mesh_data_gather_vertices (LrgMeshData   *self,
                                                     const guint32 *source,
                                                     guint          n_vertices);

/* Appends copies of existing vertices (splits). */
G_GNUC_INTERNAL void _lrg_mesh_data_duplicate_vertices (LrgMeshData   *self,
                                                        const guint32 *source,
                                                        guint          n_added);

/* Index of the first triangle corner out of range, or n_indices. */
G_GNUC_INTERNAL gsize _lrg_mesh_data_find_bad_index (const LrgMeshData *self);

/* find_bad_index() as a check that sets @error, and warns when @function
 * is not NULL (for callers without a GError). */
G_GNUC_INTERNAL gboolean _lrg_mesh_data_check_indices (const LrgMeshData  *self,
                                                       const gchar        *function,
                                                       GError            **error);

G_GNUC_INTERNAL const LrgMeshLayer * _lrg_mesh_data_find_layer (const LrgMeshData *self,
                                                                const gchar       *name);

/* The chunks lrg_mesh_data_to_model() uploads: at most 65535 vertices,
 * with normals.  Bakers use them too, so a bake without a window sees the
 * same vertices in the same order as one of the uploaded model. */
G_GNUC_INTERNAL GPtrArray * _lrg_mesh_data_model_chunks (const LrgMeshData *self);

/* Smooth normals at existing vertices, never splitting. */
G_GNUC_INTERNAL void _lrg_mesh_data_smooth_normals (LrgMeshData *self);

G_END_DECLS
