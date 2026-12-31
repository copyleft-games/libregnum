/* lrg-sprayer-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../ecs/lrg-component.h"
#include "lrg-quench.h"

G_BEGIN_DECLS

/**
 * LrgSprayerPreset:
 * @LRG_SPRAYER_PRESET_NONE: as its properties say
 * @LRG_SPRAYER_PRESET_WATER: a hand extinguisher with 6 l of water
 * @LRG_SPRAYER_PRESET_POWDER: one with 6 kg of ABC powder
 * @LRG_SPRAYER_PRESET_CO2: one with 5 kg of carbon dioxide
 * @LRG_SPRAYER_PRESET_FOAM: one with 6 l of foam
 * @LRG_SPRAYER_PRESET_HOSE: a hose of the fire brigade, 300 l/min in a jet, without end
 *
 * What a sprayer is like.
 *
 * Since: 0.55
 */
typedef enum
{
	LRG_SPRAYER_PRESET_NONE,
	LRG_SPRAYER_PRESET_WATER,
	LRG_SPRAYER_PRESET_POWDER,
	LRG_SPRAYER_PRESET_CO2,
	LRG_SPRAYER_PRESET_FOAM,
	LRG_SPRAYER_PRESET_HOSE
} LrgSprayerPreset;

LRG_AVAILABLE_IN_ALL
GType lrg_sprayer_preset_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SPRAYER_PRESET (lrg_sprayer_preset_get_type ())

#define LRG_TYPE_SPRAYER_COMPONENT (lrg_sprayer_component_get_type ())

/**
 * LrgSprayerComponent:
 *
 * `sprayer3d` in levels: a nozzle that throws water, powder, carbon dioxide, foam or sand along the
 * -Z of its entity while it is on.  What it does to the fires in its way is worked out by
 * lrg_quench_step(), the same on every machine; what is seen of it changes nothing.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSprayerComponent, lrg_sprayer_component, LRG, SPRAYER_COMPONENT, LrgComponent)

/**
 * lrg_sprayer_component_new:
 * @preset: what it is like
 *
 * Returns: (transfer full): a new component, which is off
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
LrgSprayerComponent * lrg_sprayer_component_new (LrgSprayerPreset preset);

/**
 * lrg_sprayer_component_get_landing:
 * @self: an #LrgSprayerComponent
 * @out_point: (out caller-allocates) (array fixed-size=3): m, in the world
 *
 * Where the middle of its jet ends, on or off: on the first solid thing in its way, or where it has
 * fallen apart.  For a mark to aim with.
 *
 * Returns: whether it ends on something
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sprayer_component_get_landing (LrgSprayerComponent *self,
                                            gfloat              *out_point);

G_END_DECLS
