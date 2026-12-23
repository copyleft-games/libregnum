/* lrg-mesh-renderer-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A mesh renderer whose mesh belongs to another component of its entity and
 * changes all the time (sculpting).  Everything that asks the renderer for
 * its mesh data (colliders, the path tracer, exporters) gets the present
 * shape; drawing asks for parts that are already on the GPU.
 */

#pragma once

#include "lrg-mesh-renderer-component.h"

G_BEGIN_DECLS

typedef struct
{
	const LrgMeshData * (*get_mesh)   (gpointer data);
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
