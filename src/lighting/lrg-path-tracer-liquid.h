/* lrg-path-tracer-liquid.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquids of LrgLiquidParticles in the path tracer.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../graphics/lrg-material.h"
#include "../liquid/lrg-liquid-particles.h"
#include "lrg-path-tracer.h"

G_BEGIN_DECLS

/**
 * lrg_liquid_setup_material:
 * @self: a liquid
 * @material: what is to look like it
 *
 * Gives a material the liquid's refraction and what it takes from light on the
 * way, so that honey is pale where it is thin and dark where it is deep; milk,
 * mercury and lava, through which nothing is seen, their colour, mirror and
 * glow.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_setup_material (const LrgLiquid *self,
                                LrgMaterial     *material);

/**
 * lrg_path_tracer_add_liquid:
 * @self: an #LrgPathTracer
 * @particles: a liquid
 *
 * Adds the liquid as it is now: a clear body for each of those that keep
 * apart, with its colour.  Blood, dye and mud in it are a cloud that light is
 * scattered in, beside lrg_path_tracer_set_smoke() and those of other liquids.
 * lrg_path_tracer_add_world() does this for every
 * #LrgLiquidParticlesComponent.  On the graphics card this waits.
 *
 * Returns: how many bodies were added
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_add_liquid (LrgPathTracer      *self,
                                  LrgLiquidParticles *particles);

G_END_DECLS
