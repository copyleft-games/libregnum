/* lrg-measured-curve.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeasuredCurve: what somebody measured, from a small text file that says where it is
 * from, to be laid over what a test says:
 *
 *   type: measured-curve
 *   title: Natural rubber, pulled
 *   source: Treloar 1944, Trans. Faraday Soc. 40, 59
 *   test: pull
 *   material: rubber
 *   x: strain
 *   y: stress, MPa
 *   points: [ [0, 0], [0.02, 0.026], ... ]
 *
 * Files are called NAME.measured.yaml and lie beside the materials.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-substance-test.h"

G_BEGIN_DECLS

#define LRG_TYPE_MEASURED_CURVE (lrg_measured_curve_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMeasuredCurve, lrg_measured_curve, LRG, MEASURED_CURVE, GObject)

/**
 * lrg_measured_curve_new_from_data:
 * @data: the text of a file
 * @length: its bytes, -1 when it ends with a zero
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the curve; %NULL with @error set when the text
 *   makes no sense or names no source
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgMeasuredCurve * lrg_measured_curve_new_from_data (const gchar  *data,
                                                     gssize        length,
                                                     GError      **error);

/**
 * lrg_measured_curve_new_from_file:
 * @path: (type filename): a file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the curve
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgMeasuredCurve * lrg_measured_curve_new_from_file (const gchar  *path,
                                                     GError      **error);

/**
 * lrg_measured_curve_get_title:
 * @self: an #LrgMeasuredCurve
 *
 * Returns: what it is, for people
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_measured_curve_get_title (LrgMeasuredCurve *self);

/**
 * lrg_measured_curve_get_source:
 * @self: an #LrgMeasuredCurve
 *
 * Returns: who measured it and where it is written
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_measured_curve_get_source (LrgMeasuredCurve *self);

/**
 * lrg_measured_curve_get_note:
 * @self: an #LrgMeasuredCurve
 *
 * Returns: (nullable): what else has to be known: how it was measured
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_measured_curve_get_note (LrgMeasuredCurve *self);

/**
 * lrg_measured_curve_get_kind:
 * @self: an #LrgMeasuredCurve
 *
 * Returns: the test it belongs to
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_measured_curve_get_kind (LrgMeasuredCurve *self);

/**
 * lrg_measured_curve_get_material:
 * @self: an #LrgMeasuredCurve
 *
 * Returns: the name of the material it was measured on
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_measured_curve_get_material (LrgMeasuredCurve *self);

/**
 * lrg_measured_curve_get_points:
 * @self: an #LrgMeasuredCurve
 * @out_n_points: (out): how many
 * @out_x: (out) (optional) (transfer none): what goes along
 * @out_x_unit: (out) (optional) (transfer none): its unit
 * @out_y: (out) (optional) (transfer none): what goes up
 * @out_y_unit: (out) (optional) (transfer none): its unit
 *
 * Returns: (transfer none) (array length=out_n_points): its points, in these units
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgSubstancePoint * lrg_measured_curve_get_points (LrgMeasuredCurve  *self,
                                                         guint             *out_n_points,
                                                         const gchar      **out_x,
                                                         const gchar      **out_x_unit,
                                                         const gchar      **out_y,
                                                         const gchar      **out_y_unit);

G_END_DECLS
