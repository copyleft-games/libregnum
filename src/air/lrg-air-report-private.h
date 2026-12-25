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

/* lrg_air_report_new() in three steps, for whoever cannot wait: the slow part goes
 * on the threads of a grid of its own.  Unlike there the level's air is not set
 * up, so nothing starts that only a game needs.
 *
 * begin: reads the level.  Guesses and box are there from now on.
 * turn: to be called now and then; TRUE when there is nothing left to wait for.
 * end: says what is wrong; the rest, if there is one, is waited for.  The grid goes
 * and the snapshot stays.
 *
 * All on the thread of @world, which must stay as it is until the end. */
G_GNUC_INTERNAL LrgAirReport * _lrg_air_report_begin (LrgWorld3D   *world);
G_GNUC_INTERNAL gboolean       _lrg_air_report_turn  (LrgAirReport *self);
G_GNUC_INTERNAL void           _lrg_air_report_end   (LrgAirReport *self,
                                                      LrgWorld3D   *world);

/* Whether the level has moving air: an air3d that is on, or an air-flow3d. */
G_GNUC_INTERNAL gboolean       _lrg_air_report_has_flow (LrgAirReport *self);

G_END_DECLS
