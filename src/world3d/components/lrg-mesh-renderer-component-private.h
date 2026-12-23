/* lrg-mesh-renderer-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Internal queries of LrgMeshRendererComponent.  Not installed.
 */

#pragma once

#include "lrg-mesh-renderer-component.h"

G_BEGIN_DECLS

/* The number of the mesh lrg_mesh_renderer_component_set_mesh_data() gave
 * it: never used again for another one of the process, 0 = none.  The mesh
 * does not change while its number stays. */
G_GNUC_INTERNAL guint64 _lrg_mesh_renderer_component_get_mesh_data_serial (LrgMeshRendererComponent *self);

G_END_DECLS
