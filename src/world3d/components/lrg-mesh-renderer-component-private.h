/* lrg-mesh-renderer-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Internal queries of LrgMeshRendererComponent, and a mesh renderer whose
 * mesh belongs to another component of its entity and changes all the time
 * (sculpting).  Everything that asks the renderer for its mesh data
 * (colliders, the path tracer, exporters) gets the present shape; drawing
 * asks for parts that are already on the GPU.  Not installed.
 */

#pragma once

#include "lrg-mesh-renderer-component.h"

G_BEGIN_DECLS

/* The number of the mesh lrg_mesh_renderer_component_set_mesh_data() gave
 * it, or of the present shape of a live mesh: never used again for another
 * one of the process, 0 = none.  The mesh does not change while its number
 * stays. */
G_GNUC_INTERNAL guint64 _lrg_mesh_renderer_component_get_mesh_data_serial (LrgMeshRendererComponent *self);

/* The file that a level found for the mesh asset it named, for those who read
 * the triangles themselves; NULL when nobody said.  Forgotten with another
 * asset. */
G_GNUC_INTERNAL void          _lrg_mesh_renderer_component_set_mesh_file (LrgMeshRendererComponent *self,
                                                                          const gchar              *path);
G_GNUC_INTERNAL const gchar * _lrg_mesh_renderer_component_get_mesh_file (LrgMeshRendererComponent *self);

/* A lamp begins to rule how it looks, or ends to: each says so once.  What is
 * ruled stays out of the static batch. */
G_GNUC_INTERNAL void _lrg_mesh_renderer_component_set_ruled (LrgMeshRendererComponent *self,
                                                             gboolean                  ruled);

typedef struct
{
	const LrgMeshData * (*get_mesh)   (gpointer data);
	/* Another number after every change of the shape. */
	guint64             (*get_revision) (gpointer data);
	gboolean            (*get_bounds) (gpointer          data,
	                                   LrgBoundingBox3D *out);

	/* Brings the parts up to date and returns how many there are. */
	guint               (*get_n_parts) (gpointer data);
	/* FALSE for a part with nothing in it. */
	gboolean            (*get_part)   (gpointer           data,
	                                   guint              index,
	                                   GrlMesh          **mesh,
	                                   guint             *material_slot,
	                                   LrgBoundingBox3D  *bounds);
} LrgMeshLive;

/* Draws @live instead of the renderer's own mesh; NULL goes back to that. */
G_GNUC_INTERNAL void _lrg_mesh_renderer_component_set_live (LrgMeshRendererComponent *self,
                                                            const LrgMeshLive        *live,
                                                            gpointer                  data);

G_END_DECLS
