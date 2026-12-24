/* lrg-air-pane-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-air-pane-component.h"

G_BEGIN_DECLS

/* Where a pane is that still stands: its middle, the way through it, m2, and
 * how much sooner it breaks than 4 mm of new glass.  FALSE for a broken one. */
G_GNUC_INTERNAL gboolean _lrg_air_pane_component_describe (LrgAirPaneComponent *self,
                                                           gfloat              *out_middle,
                                                           gfloat              *out_normal,
                                                           gdouble             *out_area,
                                                           gdouble             *out_weaker);

/* Breaks it by @pressure; its pieces leave with @velocity (NULL: at rest). */
G_GNUC_INTERNAL void     _lrg_air_pane_component_shatter  (LrgAirPaneComponent *self,
                                                           gdouble              pressure,
                                                           const gfloat        *velocity);

/* Works out now what it would in its first step: some 10 ms for its sound. */
G_GNUC_INTERNAL void     _lrg_air_pane_component_prepare    (LrgAirPaneComponent *self);

/* For saved games: without a sound or shards. */
G_GNUC_INTERNAL gboolean _lrg_air_pane_component_is_broken  (LrgAirPaneComponent *self);
G_GNUC_INTERNAL void     _lrg_air_pane_component_set_broken (LrgAirPaneComponent *self,
                                                             gboolean             broken);

G_END_DECLS
