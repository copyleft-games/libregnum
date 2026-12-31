/* lrg-grenade-component.h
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

G_BEGIN_DECLS

/**
 * LrgGrenadeKind:
 * @LRG_GRENADE_KIND_FRAGMENTATION: blast and pieces of its casing
 * @LRG_GRENADE_KIND_SMOKE: smoke for a minute (#LrgSmokeComponent)
 * @LRG_GRENADE_KIND_FLASH: light and a bang that blind and deafen for a while
 * @LRG_GRENADE_KIND_THERMITE: burns white for half a minute and melts what it lies on
 * @LRG_GRENADE_KIND_INCENDIARY: throws burning liquid about
 *
 * What it does when its fuse is burnt.
 *
 * Since: 0.55
 */
typedef enum
{
	LRG_GRENADE_KIND_FRAGMENTATION,
	LRG_GRENADE_KIND_SMOKE,
	LRG_GRENADE_KIND_FLASH,
	LRG_GRENADE_KIND_THERMITE,
	LRG_GRENADE_KIND_INCENDIARY
} LrgGrenadeKind;

LRG_AVAILABLE_IN_ALL
GType lrg_grenade_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GRENADE_KIND (lrg_grenade_kind_get_type ())

#define LRG_TYPE_GRENADE_COMPONENT (lrg_grenade_component_get_type ())

/**
 * LrgGrenadeComponent:
 *
 * `grenade3d` in levels: a thing that is thrown and does something after some seconds.  It needs a
 * `rigid-body3d` beside it to fly and bounce.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGrenadeComponent, lrg_grenade_component, LRG, GRENADE_COMPONENT, LrgComponent)

/**
 * lrg_grenade_component_new:
 * @kind: which
 *
 * Returns: (transfer full): a new component, whose fuse does not burn yet
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
LrgGrenadeComponent * lrg_grenade_component_new (LrgGrenadeKind kind);

/**
 * lrg_grenade_component_arm:
 * @self: an #LrgGrenadeComponent
 *
 * Its fuse burns from now on.
 *
 * Returns: %FALSE when it does already, or it has gone off
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_grenade_component_arm (LrgGrenadeComponent *self);

/**
 * lrg_grenade_component_throw:
 * @self: an #LrgGrenadeComponent
 * @velocity: (array fixed-size=3): m/s
 *
 * Arms it and gives its body a speed; a good throw is 18 m/s.
 *
 * Returns: %FALSE when it has gone off
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_grenade_component_throw (LrgGrenadeComponent *self,
                                      const gfloat        *velocity);

/**
 * lrg_grenade_component_has_gone_off:
 * @self: an #LrgGrenadeComponent
 *
 * Returns: whether it has
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_grenade_component_has_gone_off (LrgGrenadeComponent *self);

/**
 * lrg_grenade_component_get_melted:
 * @self: an #LrgGrenadeComponent
 *
 * Returns: m of steel that one of thermite has burnt through so far
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_grenade_component_get_melted (LrgGrenadeComponent *self);

/**
 * lrg_grenade_get_flash:
 * @distance: m to it
 * @angle: radians between where one looks and where it is
 * @out_blind: (out) (optional): s until one sees again
 * @out_deaf: (out) (optional): s until one hears well again
 *
 * What a flash grenade does to somebody whom nothing stands between: 6 million candela and 170 dB
 * at a metre and a half.  How long that lasts is a guess after reports of it.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_grenade_get_flash (gdouble  distance,
                            gdouble  angle,
                            gdouble *out_blind,
                            gdouble *out_deaf);

G_END_DECLS
