/* lrg-flame-component.h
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
#include "../world3d/lrg-world3d.h"
#include "lrg-burn.h"
#include "../explosive/lrg-quench.h"
#include "lrg-flame.h"

G_BEGIN_DECLS

/**
 * LRG_FLAME_SYSTEM_FLAMES:
 *
 * The switch for burning gas in the fires of a `fire3d`.  Off: small pictures of flames, as
 * before 0.54.  A `flame3d` burns without it.
 *
 * Since: 0.54
 */
#define LRG_FLAME_SYSTEM_FLAMES "flames"

#define LRG_TYPE_FLAME_COMPONENT (lrg_flame_component_get_type ())

/**
 * LrgFlameComponent:
 *
 * `flame3d` in levels: something that gives off gas that burns: a log, a burner, a pool of
 * oil.  What burns alike and stands near each other shares one #LrgFlame, which follows the
 * wind of the level's air, goes round what is solid, lights the level and gives its smoke to
 * the smoke of that air.  Without a graphics card that can compute nothing is seen.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFlameComponent, lrg_flame_component, LRG, FLAME_COMPONENT, LrgComponent)

/**
 * lrg_flame_component_new:
 * @kind: what burns
 * @watts: heat that it gives
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
LrgFlameComponent * lrg_flame_component_new (LrgFlameKind kind,
                                             gdouble      watts);

/**
 * lrg_flame_component_get_flame:
 * @self: an #LrgFlameComponent
 *
 * Returns: (transfer none) (nullable): the box that it burns in, which others may burn in too
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
LrgFlame * lrg_flame_component_get_flame (LrgFlameComponent *self);

/**
 * lrg_flame_component_set_fuel:
 * @self: an #LrgFlameComponent
 * @fuel: (nullable): a fuel of your own, or %NULL for that of its kind
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_component_set_fuel (LrgFlameComponent  *self,
                                   const LrgFlameFuel *fuel);

/**
 * lrg_flame_component_set_detail:
 * @world: a level
 * @detail: 0.25 to 1; 1 is how it begins
 *
 * How fine the flames of a level are worked out and drawn, a setting for the graphics card of
 * who plays. With less the cells are larger by as much and fewer, light is looked for at fewer
 * places and for fewer pixels, and from 0.6 down gas and embers go on in every second step. From
 * 0.3 down they do in every third, the air over them does not shimmer and their light throws no
 * shadows. What burns, how hot it is and for how long stays the same. Flames that burn begin
 * anew.
 *
 * Since: 0.56.2
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_component_set_detail (LrgWorld3D *world,
                                     gfloat      detail);

/**
 * lrg_flame_component_get_detail:
 * @world: a level
 *
 * Returns: what lrg_flame_component_set_detail() set, or 1
 *
 * Since: 0.56.2
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_flame_component_get_detail (LrgWorld3D *world);

/**
 * lrg_flame_component_set_offline:
 * @world: a level
 * @offline: whether its flames wait for the graphics card in each step
 *
 * For films, which come out the same each time then.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_component_set_offline (LrgWorld3D *world,
                                      gboolean    offline);

/**
 * lrg_flame_component_light:
 * @self: an #LrgFlameComponent
 *
 * Holds a flame to it.
 *
 * Returns: %FALSE when nothing is left of it that could burn
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flame_component_light (LrgFlameComponent *self);

/**
 * lrg_flame_component_put_out:
 * @self: an #LrgFlameComponent
 *
 * Puts it out.  With #LrgFlameComponent:catches it burns again when enough shines on it.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_component_put_out (LrgFlameComponent *self);

/**
 * lrg_flame_component_get_phase:
 * @self: an #LrgFlameComponent
 *
 * Returns: what it does now
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
LrgBurnPhase lrg_flame_component_get_phase (LrgFlameComponent *self);

/**
 * lrg_flame_component_get_heat:
 * @self: an #LrgFlameComponent
 * @out_flux: (out) (optional): W/m2 that shine on it from other fires and hot smoke
 * @out_air: (out) (optional): the share of its gas there was air for
 * @out_burnt: (out) (optional): kg of it that are gone
 *
 * The same on every machine, with or without a graphics card.
 *
 * Returns: W that it gives
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_flame_component_get_heat (LrgFlameComponent *self,
                                      gdouble           *out_flux,
                                      gdouble           *out_air,
                                      gdouble           *out_burnt);

/**
 * lrg_flame_component_quench:
 * @self: an #LrgFlameComponent
 * @agent: with what
 * @kg: how much of it reaches the fire in this step
 *
 * Fights it: a bucket of water at once, or what a `sprayer3d` brings it step by step.  What becomes
 * of it follows from lrg_quench_step() and #LrgFlameComponent:fuel-class.  On something that does
 * not burn yet, water stays for some minutes and keeps it from catching fire.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_component_quench (LrgFlameComponent *self,
                                 LrgQuenchAgent     agent,
                                 gdouble            kg);

/**
 * lrg_flame_component_cover:
 * @self: an #LrgFlameComponent
 * @share: how much of it lies under a blanket or a lid, 0 to 1
 *
 * Smothers it, or takes the blanket away again.  Burning fat has to stay covered for a quarter of
 * an hour, or it lights again.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_component_cover (LrgFlameComponent *self,
                                gdouble            share);

/**
 * lrg_flame_component_get_fought:
 * @self: an #LrgFlameComponent
 * @out_state: (out caller-allocates) (optional): how far that has come
 *
 * Returns: whether somebody fought it, and it is still cold, wet or covered by that
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flame_component_get_fought (LrgFlameComponent *self,
                                         LrgQuenchState    *out_state);

G_END_DECLS
