/* lrg-warm-body.h - an animal that keeps itself warm
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What it burns against what the air, the wind, the rain and the sun take and give: when
 * it freezes, when it is too hot, and what that costs it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-outdoors.h"

G_BEGIN_DECLS

typedef struct _LrgWarmBody LrgWarmBody;

/**
 * LrgWarmBody:
 * @mass: in kg
 * @normal: how warm it is inside when it is well, in kelvin
 * @burns: what it burns at rest, by that of a mammal of its mass (Kleiber): 1 fasting and
 *   still, about 1.7 for a cow that eats
 * @shivers: the most it can burn against the cold, by the same measure
 * @coat: how thick its fur, feathers or clothes are, m
 * @conductivity: of the dry coat, W/(m K)
 * @pants: the most water it can evaporate against the heat, by what it burns at rest
 *
 * A body, as far as warmth goes.
 *
 * Since: 0.43
 */
struct _LrgWarmBody
{
	gdouble mass;
	gdouble normal;
	gdouble burns;
	gdouble shivers;
	gdouble coat;
	gdouble conductivity;
	gdouble pants;
};

typedef struct _LrgWarmth LrgWarmth;

/**
 * LrgWarmth:
 * @core: how warm it is inside, in kelvin
 * @wet: how wet its coat is, 0 to 1
 * @burned: all that it burned so far, J
 * @water: all water that it lost by sweat, breath and panting, kg
 * @effort: what it burns now by what it burns at rest: 1 when it is at ease
 * @skin: how warm the outside of its coat is, in kelvin
 *
 * How it is with a body now.
 *
 * Since: 0.43
 */
struct _LrgWarmth
{
	gdouble core;
	gdouble wet;
	gdouble burned;
	gdouble water;
	gdouble effort;
	gdouble skin;
};

/**
 * lrg_warm_body_init:
 * @self: (out caller-allocates): what to fill
 * @mass: in kg
 *
 * A mammal at 38.5 °C, in a coat of 2 cm of dry fur.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_warm_body_init (LrgWarmBody *self,
                         gdouble      mass);

/**
 * lrg_warmth_init:
 * @self: (out caller-allocates): what to fill
 * @body: whose it is
 *
 * Well and dry.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_warmth_init (LrgWarmth         *self,
                      const LrgWarmBody *body);

/**
 * lrg_warm_body_get_resting:
 * @self: an #LrgWarmBody
 *
 * Returns: what it burns at rest, W: 3.39 by its mass to three quarters
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_warm_body_get_resting (const LrgWarmBody *self);

/**
 * lrg_warm_body_get_surface:
 * @self: an #LrgWarmBody
 *
 * Returns: its skin, m2: 0.1 by its mass to two thirds (Meeh)
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_warm_body_get_surface (const LrgWarmBody *self);

/**
 * lrg_warm_body_get_loss:
 * @self: an #LrgWarmBody
 * @there: what it is like where it is
 * @wet: how wet its coat is, 0 to 1
 * @core: how warm it is inside, in kelvin
 * @out_skin: (out) (optional): how warm the outside of its coat gets, in kelvin
 * @out_dries: (out) (optional): the water that dries off its coat, kg/s
 *
 * Returns: the heat that goes through its coat, W; below 0 when it is warmed
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_warm_body_get_loss (const LrgWarmBody   *self,
                                const LrgConditions *there,
                                gdouble              wet,
                                gdouble              core,
                                gdouble             *out_skin,
                                gdouble             *out_dries);

/**
 * lrg_warm_body_get_critical:
 * @self: an #LrgWarmBody
 * @there: what it is like, but for the temperature
 * @wet: how wet its coat is, 0 to 1
 *
 * Below this it has to burn more to stay warm: what biologists call its lower critical
 * temperature.
 *
 * Returns: in kelvin
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_warm_body_get_critical (const LrgWarmBody   *self,
                                    const LrgConditions *there,
                                    gdouble              wet);

/**
 * lrg_warm_body_step:
 * @self: an #LrgWarmBody
 * @warmth: (inout): how it is with it
 * @there: what it is like where it is
 * @work: what it burns more for moving, W
 * @dt: seconds that go by, 0 or more; a long time is cut up
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_warm_body_step (const LrgWarmBody   *self,
                         LrgWarmth           *warmth,
                         const LrgConditions *there,
                         gdouble              work,
                         gdouble              dt);

G_END_DECLS
