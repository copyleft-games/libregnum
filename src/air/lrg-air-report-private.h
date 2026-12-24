/* lrg-air-report-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "lrg-air-report.h"
#include "lrg-air-surface-component.h"

G_BEGIN_DECLS

/* lrg-air-grid-world.c: the material the grid gives an entity, and why; @more is
 * the name of what it is drawn with. */
/* Whether what the component says is a material that there is. */
G_GNUC_INTERNAL gboolean _lrg_air_surface_component_is_known (LrgAirSurfaceComponent *self);

G_GNUC_INTERNAL LrgAirMaterial * _lrg_air_material_of_entity (LrgEntity3D              *entity,
                                                              const gchar              *more,
                                                              LrgAirGuessKind          *out_kind);
G_GNUC_INTERNAL gchar          * _lrg_air_name_of_material   (LrgMeshRendererComponent *mr);

G_END_DECLS
