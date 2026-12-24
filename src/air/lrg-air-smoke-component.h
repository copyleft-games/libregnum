/* lrg-air-smoke-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSmokeComponent: something that smokes, warms or blows, in a level with
 * an LrgAirFlowComponent whose `smoke` is on.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_SMOKE_COMPONENT (lrg_air_smoke_component_get_type ())

/**
 * LrgAirSmokeComponent:
 *
 * A component (`air-smoke3d` in levels): a source of smoke, heat and wind at
 * its entity.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirSmokeComponent, lrg_air_smoke_component, LRG, AIR_SMOKE_COMPONENT, LrgComponent)

/**
 * lrg_air_smoke_component_new:
 *
 * Returns: (transfer full): a new #LrgAirSmokeComponent
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirSmokeComponent * lrg_air_smoke_component_new (void);

G_END_DECLS
