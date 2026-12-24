/* lrg-sculpt-settings.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSculptSettings - everything that is set on a sculpt brush, as an object
 * with properties that is loaded from and saved to YAML (a brush preset);
 * LrgSculptStroke - a finished stroke that can be stored, sent and done
 * again.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "lrg-mesh-sculpt.h"

G_BEGIN_DECLS

/* ==========================================================================
 * LrgSculptSettings
 * ========================================================================== */

#define LRG_TYPE_SCULPT_SETTINGS (lrg_sculpt_settings_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSculptSettings, lrg_sculpt_settings, LRG, SCULPT_SETTINGS, GObject)

/**
 * lrg_sculpt_settings_new:
 *
 * Creates the settings of a plain draw brush.  Everything is a property.
 *
 * Returns: (transfer full): new #LrgSculptSettings
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptSettings * lrg_sculpt_settings_new (void);

/**
 * lrg_sculpt_settings_new_for_brush:
 * @brush: a brush
 *
 * Creates settings that suit @brush: its falloff, spacing and strength.
 *
 * Returns: (transfer full): new #LrgSculptSettings
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptSettings * lrg_sculpt_settings_new_for_brush (LrgSculptBrush brush);

/**
 * lrg_sculpt_settings_new_from_data:
 * @data: YAML text
 * @length: its length, or -1 when it ends with a 0
 * @error: (nullable): return location for a #GError
 *
 * Reads a brush preset: the names of the properties and their values.
 * Unknown names and values out of range are errors.  An alpha is not
 * loaded: see lrg_sculpt_settings_load_alpha().
 *
 * Returns: (transfer full) (nullable): the settings, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptSettings * lrg_sculpt_settings_new_from_data (const gchar  *data,
                                                       gssize        length,
                                                       GError      **error);

/**
 * lrg_sculpt_settings_new_from_file:
 * @path: a YAML file
 * @error: (nullable): return location for a #GError
 *
 * Reads a brush preset and the alpha image it names, relative to the file.
 *
 * Returns: (transfer full) (nullable): the settings, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptSettings * lrg_sculpt_settings_new_from_file (const gchar  *path,
                                                       GError      **error);

/**
 * lrg_sculpt_settings_save_to_data:
 * @self: an #LrgSculptSettings
 * @length: (out) (optional): length of the text
 * @error: (nullable): return location for a #GError
 *
 * Writes the properties that differ from their defaults, and the brush.
 *
 * Returns: (transfer full) (nullable): YAML text, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_sculpt_settings_save_to_data (LrgSculptSettings  *self,
                                          gsize              *length,
                                          GError            **error);

/**
 * lrg_sculpt_settings_save_to_file:
 * @self: an #LrgSculptSettings
 * @path: the file to write
 * @error: (nullable): return location for a #GError
 *
 * Writes a brush preset.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_settings_save_to_file (LrgSculptSettings  *self,
                                           const gchar        *path,
                                           GError            **error);

/**
 * lrg_sculpt_settings_copy:
 * @self: an #LrgSculptSettings
 *
 * Returns: (transfer full): a copy, with the alpha
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptSettings * lrg_sculpt_settings_copy (LrgSculptSettings *self);

/**
 * lrg_sculpt_settings_set_alpha:
 * @self: an #LrgSculptSettings
 * @values: (array length=n_values) (nullable): brightness, row by row from
 *   the top, or %NULL for a round brush without a picture
 * @n_values: length of @values
 * @width: pixels in a row, 1 .. 4096; the height follows and has the same
 *   limit
 *
 * Gives the brush a picture: black does nothing, white everything.
 *
 * Returns: %FALSE, with nothing changed, when the size is wrong
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_settings_set_alpha (LrgSculptSettings *self,
                                        const guint8      *values,
                                        gsize              n_values,
                                        guint              width);

/**
 * lrg_sculpt_settings_get_alpha:
 * @self: an #LrgSculptSettings
 * @n_values: (out) (optional): length of the values
 * @width: (out) (optional): pixels in a row
 *
 * Returns: (transfer none) (array length=n_values) (nullable): the picture
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const guint8 * lrg_sculpt_settings_get_alpha (LrgSculptSettings *self,
                                              gsize             *n_values,
                                              guint             *width);

/**
 * lrg_sculpt_settings_load_alpha:
 * @self: an #LrgSculptSettings
 * @directory: (nullable): what a relative #LrgSculptSettings:alpha is
 *   relative to
 * @error: (nullable): return location for a #GError
 *
 * Loads the PNG file named by #LrgSculptSettings:alpha.  Without a name
 * there is nothing to do.  Needs no window.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_settings_load_alpha (LrgSculptSettings  *self,
                                         const gchar        *directory,
                                         GError            **error);

/* ==========================================================================
 * LrgSculptStroke
 * ========================================================================== */

#define LRG_TYPE_SCULPT_STROKE (lrg_sculpt_stroke_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSculptStroke, lrg_sculpt_stroke, LRG, SCULPT_STROKE, GObject)

/**
 * lrg_sculpt_stroke_new_from_bytes:
 * @bytes: what lrg_sculpt_stroke_to_bytes() gave
 * @error: (nullable): return location for a #GError
 *
 * Reads a stroke, for instance one from another player.  Everything in it
 * is checked.
 *
 * Returns: (transfer full) (nullable): the stroke, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptStroke * lrg_sculpt_stroke_new_from_bytes (GBytes  *bytes,
                                                    GError **error);

/**
 * lrg_sculpt_stroke_to_bytes:
 * @self: an #LrgSculptStroke
 *
 * Writes the stroke: the settings that are not the defaults, and about 40
 * bytes for each dab, whatever the size of the mesh.
 *
 * Returns: (transfer full): the bytes, the same on every machine
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_sculpt_stroke_to_bytes (LrgSculptStroke *self);

/**
 * lrg_sculpt_stroke_get_n_dabs:
 * @self: an #LrgSculptStroke
 *
 * Returns: the number of dabs
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sculpt_stroke_get_n_dabs (LrgSculptStroke *self);

/**
 * lrg_sculpt_stroke_get_bounds:
 * @self: an #LrgSculptStroke
 * @out_min: (out caller-allocates) (array fixed-size=3): lowest corner
 * @out_max: (out caller-allocates) (array fixed-size=3): highest corner
 *
 * The box around everything the dabs reach on their own side, without
 * symmetry.  A game that takes strokes from others can check where, and
 * how large, they are; what they cost also depends on their brushes, see
 * lrg_sculpt_stroke_get_brush().
 *
 * Returns: %FALSE when there are no dabs
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sculpt_stroke_get_bounds (LrgSculptStroke *self,
                                       gfloat          *out_min,
                                       gfloat          *out_max);

/**
 * lrg_sculpt_stroke_get_n_brushes:
 * @self: an #LrgSculptStroke
 *
 * Returns: how many brushes the stroke was made with, one unless the
 *   settings were changed in the middle of it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sculpt_stroke_get_n_brushes (LrgSculptStroke *self);

/**
 * lrg_sculpt_stroke_get_brush:
 * @self: an #LrgSculptStroke
 * @index: which one, below lrg_sculpt_stroke_get_n_brushes()
 *
 * Gets a brush of the stroke, to look at.  Before doing a stroke somebody
 * sent, a game can refuse one with a brush it does not have, with more
 * mirror planes and repeats than it wants to pay for, or with detail.
 *
 * Returns: (transfer full) (nullable): a copy of the settings, or %NULL
 *   when there is no such brush
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptSettings * lrg_sculpt_stroke_get_brush (LrgSculptStroke *self,
                                                 guint            index);

G_END_DECLS
