/* lrg-render-quality.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRenderQuality: how good a frame of #LrgWorld3DRenderer looks and what
 * it costs, in one object.
 *
 * A level (low, medium, high, ultra, photoreal) sets every property:
 * shadows, ambient occlusion, indirect light, reflections, antialiasing,
 * exposure, bloom and so on.  Setting a property afterwards overrides it;
 * overrides survive a change of the level and are all a file holds besides
 * the level.
 *
 *   quality = lrg_render_quality_new (LRG_RENDER_QUALITY_LEVEL_HIGH);
 *   g_object_set (quality, "motion-blur", FALSE, NULL);
 *   lrg_world3d_renderer_set_quality (renderer, quality);
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../settings/lrg-graphics-settings.h"

G_BEGIN_DECLS

/**
 * LrgRenderQualityLevel:
 * @LRG_RENDER_QUALITY_LEVEL_OFF: nothing beyond what the renderer itself is
 *   set to: the same pixels as without a quality object
 * @LRG_RENDER_QUALITY_LEVEL_LOW: light brighter than white, a tone map and
 *   FXAA; no pass over the screen's geometry
 * @LRG_RENDER_QUALITY_LEVEL_MEDIUM: adds layered materials, SSAO, temporal
 *   antialiasing, automatic exposure, bloom and motion blur
 * @LRG_RENDER_QUALITY_LEVEL_HIGH: adds soft and contact shadows, ambient
 *   occlusion with one bounce of light from the screen, and reflections
 * @LRG_RENDER_QUALITY_LEVEL_ULTRA: the same with more samples and the
 *   indirect light at full resolution
 * @LRG_RENDER_QUALITY_LEVEL_PHOTOREAL: the most samples, the real sun's
 *   penumbra and the AgX film curve: for cutscenes, photo modes and fast
 *   machines
 *
 * The presets of #LrgRenderQuality.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_RENDER_QUALITY_LEVEL_OFF,
	LRG_RENDER_QUALITY_LEVEL_LOW,
	LRG_RENDER_QUALITY_LEVEL_MEDIUM,
	LRG_RENDER_QUALITY_LEVEL_HIGH,
	LRG_RENDER_QUALITY_LEVEL_ULTRA,
	LRG_RENDER_QUALITY_LEVEL_PHOTOREAL
} LrgRenderQualityLevel;

LRG_AVAILABLE_IN_ALL
GType lrg_render_quality_level_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RENDER_QUALITY_LEVEL (lrg_render_quality_level_get_type ())

/**
 * LrgAmbientOcclusionMode:
 * @LRG_AMBIENT_OCCLUSION_OFF: none (the renderer's own SSAO switch still
 *   counts)
 * @LRG_AMBIENT_OCCLUSION_SSAO: #LrgSsao
 * @LRG_AMBIENT_OCCLUSION_GROUND_TRUTH: the share of the sky each point
 *   sees, integrated over the horizon of the depth buffer
 *
 * How the corners of a scene darken.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_AMBIENT_OCCLUSION_OFF,
	LRG_AMBIENT_OCCLUSION_SSAO,
	LRG_AMBIENT_OCCLUSION_GROUND_TRUTH
} LrgAmbientOcclusionMode;

LRG_AVAILABLE_IN_ALL
GType lrg_ambient_occlusion_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AMBIENT_OCCLUSION_MODE (lrg_ambient_occlusion_mode_get_type ())

/**
 * LrgRenderQualityError:
 * @LRG_RENDER_QUALITY_ERROR_PARSE: the text is not YAML
 * @LRG_RENDER_QUALITY_ERROR_INVALID: an unknown level or key, or a value of
 *   the wrong kind
 * @LRG_RENDER_QUALITY_ERROR_IO: the file cannot be read or written
 *
 * What can go wrong with a quality file.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_RENDER_QUALITY_ERROR_PARSE,
	LRG_RENDER_QUALITY_ERROR_INVALID,
	LRG_RENDER_QUALITY_ERROR_IO
} LrgRenderQualityError;

#define LRG_RENDER_QUALITY_ERROR (lrg_render_quality_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_render_quality_error_quark (void);

#define LRG_TYPE_RENDER_QUALITY (lrg_render_quality_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgRenderQuality, lrg_render_quality, LRG, RENDER_QUALITY, GObject)

/**
 * lrg_render_quality_new:
 * @level: the preset to start from
 *
 * Creates a quality without overrides.
 *
 * Returns: (transfer full): a new #LrgRenderQuality
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRenderQuality * lrg_render_quality_new (LrgRenderQualityLevel level);

/**
 * lrg_render_quality_new_from_settings:
 * @settings: a game's graphics settings
 *
 * The quality a settings menu asks for: the quality preset picks the level.
 * Motion blur follows its switch, and a shadow quality of 0 is no shadows.
 * With a custom preset the texture quality picks the level, and shadow
 * quality, bloom, ambient occlusion and "no antialiasing" override it (any
 * other antialiasing leaves the choice to the level).  Connect it to
 * the settings' `changed` signal, or build a new one there.
 *
 * Returns: (transfer full): a new #LrgRenderQuality
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRenderQuality * lrg_render_quality_new_from_settings (LrgGraphicsSettings *settings);

/**
 * lrg_render_quality_new_from_data:
 * @data: YAML text
 * @length: its length in bytes, or -1 when it ends with a 0
 * @error: (nullable): return location for a #LrgRenderQualityError
 *
 * Reads a quality: either a level's name alone (`photoreal`) or a mapping
 * with `level` and the property names (underscores or dashes) that differ
 * from it.
 *
 * Returns: (transfer full) (nullable): the quality, or %NULL with @error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRenderQuality * lrg_render_quality_new_from_data (const gchar  *data,
                                                     gssize        length,
                                                     GError      **error);

/**
 * lrg_render_quality_new_from_file:
 * @path: a YAML file
 * @error: (nullable): return location for a #LrgRenderQualityError
 *
 * Reads a file, see lrg_render_quality_new_from_data().
 *
 * Returns: (transfer full) (nullable): the quality, or %NULL with @error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRenderQuality * lrg_render_quality_new_from_file (const gchar  *path,
                                                     GError      **error);

/**
 * lrg_render_quality_save_to_data:
 * @self: an #LrgRenderQuality
 *
 * The level and the overrides as YAML.
 *
 * Returns: (transfer full): the text
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_render_quality_save_to_data (LrgRenderQuality *self);

/**
 * lrg_render_quality_save_to_file:
 * @self: an #LrgRenderQuality
 * @path: the file to write
 * @error: (nullable): return location for a #LrgRenderQualityError
 *
 * Writes lrg_render_quality_save_to_data() to a file.
 *
 * Returns: %TRUE when it was written
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_render_quality_save_to_file (LrgRenderQuality  *self,
                                          const gchar       *path,
                                          GError           **error);

/**
 * lrg_render_quality_copy:
 * @self: an #LrgRenderQuality
 *
 * Returns: (transfer full): the same level and overrides in a new object
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRenderQuality * lrg_render_quality_copy (LrgRenderQuality *self);

/**
 * lrg_render_quality_get_level:
 * @self: an #LrgRenderQuality
 *
 * Returns: the preset below the overrides
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRenderQualityLevel lrg_render_quality_get_level (LrgRenderQuality *self);

/**
 * lrg_render_quality_set_level:
 * @self: an #LrgRenderQuality
 * @level: a preset
 *
 * Gives every property that is not overridden the preset's value.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_render_quality_set_level (LrgRenderQuality      *self,
                                   LrgRenderQualityLevel  level);

/**
 * lrg_render_quality_is_overridden:
 * @self: an #LrgRenderQuality
 * @name: a property name
 *
 * Returns: whether the property was set apart from the level
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_render_quality_is_overridden (LrgRenderQuality *self,
                                           const gchar      *name);

/**
 * lrg_render_quality_revert:
 * @self: an #LrgRenderQuality
 * @name: (nullable): a property name, or %NULL for all of them
 *
 * Gives the property the level's value again.
 *
 * Returns: whether anything was overridden
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_render_quality_revert (LrgRenderQuality *self,
                                    const gchar      *name);

/**
 * lrg_render_quality_list_overrides:
 * @self: an #LrgRenderQuality
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of the
 *   overridden properties
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_render_quality_list_overrides (LrgRenderQuality *self);

G_END_DECLS
