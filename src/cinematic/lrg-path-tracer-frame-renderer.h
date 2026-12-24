/* lrg-path-tracer-frame-renderer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPathTracerFrameRenderer: an #LrgFrameRenderer that draws with
 * #LrgPathTracer, so a sequence becomes a photoreal film.
 *
 * It needs no window.  The shot's lens, focus and anamorphic squeeze blur
 * every sample; motion blur comes from the film's motion samples.  What
 * of a world is seen is what lrg_path_tracer_add_world() takes.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../lighting/lrg-path-tracer.h"
#include "../postprocess/effects/lrg-tonemap.h"
#include "lrg-frame-renderer.h"

G_BEGIN_DECLS

#define LRG_TYPE_PATH_TRACER_FRAME_RENDERER (lrg_path_tracer_frame_renderer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPathTracerFrameRenderer, lrg_path_tracer_frame_renderer, LRG, PATH_TRACER_FRAME_RENDERER, GObject)

/**
 * lrg_path_tracer_frame_renderer_new:
 * @settings: (nullable) (transfer none): the quality, or %NULL for the
 *   defaults of #LrgPathTracerSettings
 *
 * Creates a frame renderer.  The picture size of @settings is not used, and
 * its samples are those of a whole frame: with motion or lens samples each
 * of them takes its share, at least one path per pixel.  The random numbers
 * follow from its seed, the frame and the sample.  A time limit would make
 * frames differ from run to run.
 *
 * Returns: (transfer full): a new #LrgPathTracerFrameRenderer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPathTracerFrameRenderer * lrg_path_tracer_frame_renderer_new (LrgPathTracerSettings *settings);

/**
 * lrg_path_tracer_frame_renderer_get_settings:
 * @self: an #LrgPathTracerFrameRenderer
 *
 * Returns: (transfer none): the quality settings, free to change between
 *   frames
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPathTracerSettings * lrg_path_tracer_frame_renderer_get_settings (LrgPathTracerFrameRenderer *self);

/**
 * lrg_path_tracer_frame_renderer_get_tracer:
 * @self: an #LrgPathTracerFrameRenderer
 *
 * The path tracer behind it, for its #LrgPathTracer::progress signal and
 * lrg_path_tracer_set_base_dir().  The scene, the camera and the settings
 * are replaced at every frame.
 *
 * Returns: (transfer none): the path tracer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPathTracer * lrg_path_tracer_frame_renderer_get_tracer (LrgPathTracerFrameRenderer *self);

/**
 * lrg_path_tracer_frame_renderer_get_environment:
 * @self: an #LrgPathTracerFrameRenderer
 *
 * Returns: (transfer none) (nullable): the sky of worlds without one
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEnvironment * lrg_path_tracer_frame_renderer_get_environment (LrgPathTracerFrameRenderer *self);

/**
 * lrg_path_tracer_frame_renderer_set_environment:
 * @self: an #LrgPathTracerFrameRenderer
 * @environment: (nullable): the sky and light around a world that has no
 *   #LrgEnvironment of its own, or %NULL for the tracer's flat sky colour
 *
 * At first it is the sky dome #LrgWorld3DRenderer draws behind such a
 * world.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_frame_renderer_set_environment (LrgPathTracerFrameRenderer *self,
                                                     LrgEnvironment             *environment);

/**
 * lrg_path_tracer_frame_renderer_get_tonemap:
 * @self: an #LrgPathTracerFrameRenderer
 *
 * Returns: the curve that fits the light into the picture
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgTonemapOperator lrg_path_tracer_frame_renderer_get_tonemap (LrgPathTracerFrameRenderer *self);

/**
 * lrg_path_tracer_frame_renderer_set_tonemap:
 * @self: an #LrgPathTracerFrameRenderer
 * @op: the curve; %LRG_TONEMAP_OPERATOR_NONE keeps the light as it is, as
 *   real-time drawing without a post chain
 *
 * Sets the curve, applied after the shot's exposure
 * (%LRG_TONEMAP_OPERATOR_ACES at first).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_frame_renderer_set_tonemap (LrgPathTracerFrameRenderer *self,
                                                 LrgTonemapOperator          op);

G_END_DECLS
