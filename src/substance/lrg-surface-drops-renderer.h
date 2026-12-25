/* lrg-surface-drops-renderer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSurfaceDropsRenderer: draws the drops and the film of an #LrgSurfaceDrops:
 * lenses that bend what is behind them, throw a shadow and gather the sun in it,
 * and wet surface between them.  #LrgSurfaceDropsComponent (`surface-drops3d` in
 * levels) keeps drops on the mesh beside it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../graphics/lrg-light-set.h"
#include "../liquid/lrg-liquid-matter.h"
#include "lrg-surface-drops.h"

G_BEGIN_DECLS

/**
 * LrgSurfaceDropsQuality:
 * @LRG_SURFACE_DROPS_QUALITY_LOW: they glitter and take colour; what is behind them is
 *   not bent, and they gather no light
 * @LRG_SURFACE_DROPS_QUALITY_HIGH: lenses with the point of the sun and of four lamps,
 *   what they mirror, and the light the larger ones gather
 * @LRG_SURFACE_DROPS_QUALITY_FULL: every pixel under all lamps and shadows
 *
 * How drops are drawn.
 *
 * Since: 0.37
 */
typedef enum
{
	LRG_SURFACE_DROPS_QUALITY_LOW,
	LRG_SURFACE_DROPS_QUALITY_HIGH,
	LRG_SURFACE_DROPS_QUALITY_FULL
} LrgSurfaceDropsQuality;

LRG_AVAILABLE_IN_ALL
GType lrg_surface_drops_quality_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SURFACE_DROPS_QUALITY (lrg_surface_drops_quality_get_type ())

#define LRG_TYPE_SURFACE_DROPS_RENDERER (lrg_surface_drops_renderer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSurfaceDropsRenderer, lrg_surface_drops_renderer, LRG, SURFACE_DROPS_RENDERER, GObject)

/**
 * lrg_surface_drops_renderer_new:
 *
 * Returns: (transfer full): a new #LrgSurfaceDropsRenderer
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgSurfaceDropsRenderer * lrg_surface_drops_renderer_new (void);

/**
 * lrg_surface_drops_renderer_set_smallest:
 * @self: an #LrgSurfaceDropsRenderer
 * @pixels: how wide a drop has to be on the picture to be drawn as one; 2 at
 *   first.  Smaller ones fade into the roughness of the wet surface
 *
 * Weighs quality against time.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_renderer_set_smallest (LrgSurfaceDropsRenderer *self,
                                              gfloat                   pixels);

/**
 * lrg_surface_drops_renderer_set_stain:
 * @self: an #LrgSurfaceDropsRenderer
 * @matter: (nullable): what drops take along, %NULL for mud
 *
 * The colour of what is in the drops, kg/m3 of it as they say.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_renderer_set_stain (LrgSurfaceDropsRenderer *self,
                                           const LrgLiquidMatter   *matter);

/**
 * lrg_surface_drops_renderer_draw:
 * @self: an #LrgSurfaceDropsRenderer
 * @drops: the drops
 * @lights: the lights of the scene
 *
 * Draws them into the frame, after everything solid, with the camera that is
 * set.
 *
 * Returns: how many drops were drawn as such
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_surface_drops_renderer_draw (LrgSurfaceDropsRenderer *self,
                                       LrgSurfaceDrops         *drops,
                                       LrgLightSet             *lights);

/**
 * lrg_surface_drops_renderer_release_gpu:
 * @self: an #LrgSurfaceDropsRenderer
 *
 * Gives back what it has on the graphics card; the next draw makes it anew.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_renderer_release_gpu (LrgSurfaceDropsRenderer *self);

/**
 * lrg_surface_drops_renderer_set_quality:
 * @self: an #LrgSurfaceDropsRenderer
 * @quality: %LRG_SURFACE_DROPS_QUALITY_HIGH at first
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_renderer_set_quality (LrgSurfaceDropsRenderer *self,
                                             LrgSurfaceDropsQuality   quality);

/**
 * lrg_surface_drops_renderer_get_quality:
 * @self: an #LrgSurfaceDropsRenderer
 *
 * Returns: how it draws
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgSurfaceDropsQuality lrg_surface_drops_renderer_get_quality (LrgSurfaceDropsRenderer *self);

G_END_DECLS
