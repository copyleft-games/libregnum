/* lrg-gauge-set.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../ui/lrg-widget.h"
#include "lrg-gauge.h"
#include "lrg-motor-vehicle.h"

G_BEGIN_DECLS

/**
 * lrg_gauge_spec_fit:
 * @spec: (inout): a gauge
 * @vehicle: what it is built into
 *
 * Makes a rev counter end a little after the engine does, with its red where the limit is.
 * Other gauges stay as they are.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_spec_fit (LrgGaugeSpec              *spec,
                         const LrgMotorVehicleSpec *vehicle);

#define LRG_TYPE_GAUGE_SET (lrg_gauge_set_get_type ())

/**
 * LrgGaugeSet:
 *
 * Gauges that belong together, each with a place: a dashboard or a HUD. It is made by hand
 * or read from a `.gauges.yaml`. Places are in units of the set; lrg_gauge_set_paint()
 * makes them as large as its box.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGaugeSet, lrg_gauge_set, LRG, GAUGE_SET, GObject)

/**
 * lrg_gauge_set_new:
 * @width: of the whole, in units of your own
 * @height: of the whole
 *
 * Returns: (transfer full): a set without gauges
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGaugeSet * lrg_gauge_set_new (gdouble width,
                                 gdouble height);

/**
 * lrg_gauge_set_new_from_data:
 * @data: YAML
 * @length: its length, or -1
 * @source: (nullable): what errors call it
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the set, or %NULL with %LRG_GAUGE_ERROR_FILE
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGaugeSet * lrg_gauge_set_new_from_data (const gchar  *data,
                                           gssize        length,
                                           const gchar  *source,
                                           GError      **error);

/**
 * lrg_gauge_set_new_from_file:
 * @path: a `.gauges.yaml`
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the set, or %NULL
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGaugeSet * lrg_gauge_set_new_from_file (const gchar  *path,
                                           GError      **error);

/**
 * lrg_gauge_set_add:
 * @self: an #LrgGaugeSet
 * @name: (nullable): to find it by
 * @gauge: the gauge
 * @x: left edge, in units of the set
 * @y: upper edge
 * @width: of its box
 * @height: of its box
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_set_add (LrgGaugeSet *self,
                        const gchar *name,
                        LrgGauge    *gauge,
                        gdouble      x,
                        gdouble      y,
                        gdouble      width,
                        gdouble      height);

/**
 * lrg_gauge_set_get_n_gauges:
 * @self: an #LrgGaugeSet
 *
 * Returns: how many there are
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
guint lrg_gauge_set_get_n_gauges (LrgGaugeSet *self);

/**
 * lrg_gauge_set_get_gauge:
 * @self: an #LrgGaugeSet
 * @index: 0 and up
 *
 * Returns: (transfer none) (nullable): that one, or %NULL after the last
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGauge * lrg_gauge_set_get_gauge (LrgGaugeSet *self,
                                    guint        index);

/**
 * lrg_gauge_set_find:
 * @self: an #LrgGaugeSet
 * @name: of a gauge
 *
 * Returns: (transfer none) (nullable): the first with that name
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGauge * lrg_gauge_set_find (LrgGaugeSet *self,
                               const gchar *name);

/**
 * lrg_gauge_set_get_size:
 * @self: an #LrgGaugeSet
 * @width: (out) (optional): in its units
 * @height: (out) (optional): in its units
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_set_get_size (LrgGaugeSet *self,
                             gdouble     *width,
                             gdouble     *height);

/**
 * lrg_gauge_set_set_reading:
 * @self: an #LrgGaugeSet
 * @reading: a car
 *
 * Gives each gauge what it shows. Those that show %LRG_GAUGE_SHOWS_VALUE keep theirs.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_set_set_reading (LrgGaugeSet         *self,
                                const LrgCarReading *reading);

/**
 * lrg_gauge_set_set_light:
 * @self: an #LrgGaugeSet
 * @light: 0 to 1, for all of them
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_set_set_light (LrgGaugeSet *self,
                              gdouble      light);

/**
 * lrg_gauge_set_step:
 * @self: an #LrgGaugeSet
 * @seconds: of the time that is seen
 *
 * Returns: %TRUE when the picture is another one now
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gauge_set_step (LrgGaugeSet *self,
                             gdouble      seconds);

/**
 * lrg_gauge_set_jump:
 * @self: an #LrgGaugeSet
 *
 * Puts all needles where they are going.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_set_jump (LrgGaugeSet *self);

/**
 * lrg_gauge_set_paint:
 * @self: an #LrgGaugeSet
 * @list: where to
 * @x: left edge
 * @y: upper edge
 * @width: of the box
 * @height: of the box; the set keeps its shape and is in the middle
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_set_paint (LrgGaugeSet  *self,
                          LrgPaintList *list,
                          gfloat        x,
                          gfloat        y,
                          gfloat        width,
                          gfloat        height);

#define LRG_TYPE_GAUGE_PANEL (lrg_gauge_panel_get_type ())

/**
 * LrgGaugePanel:
 *
 * A widget with an #LrgGaugeSet, for a HUD. Give the set a new reading each frame; the
 * canvas moves the needles.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGaugePanel, lrg_gauge_panel, LRG, GAUGE_PANEL, LrgWidget)

/**
 * lrg_gauge_panel_new:
 * @set: (nullable): the gauges
 *
 * Returns: (transfer full): a new #LrgGaugePanel
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGaugePanel * lrg_gauge_panel_new (LrgGaugeSet *set);

/**
 * lrg_gauge_panel_get_set:
 * @self: an #LrgGaugePanel
 *
 * Returns: (transfer none) (nullable): its gauges
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGaugeSet * lrg_gauge_panel_get_set (LrgGaugePanel *self);

/**
 * lrg_gauge_panel_set_set:
 * @self: an #LrgGaugePanel
 * @set: (nullable): the gauges
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_panel_set_set (LrgGaugePanel *self,
                              LrgGaugeSet   *set);

G_END_DECLS
