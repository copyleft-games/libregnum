/* lrg-vehicle-setup-view-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the setup screen and the page Tune of the editor paint and write alike.
 */

#pragma once

#include "../paint/lrg-paint-list.h"
#include "../ui/lrg-theme.h"
#include "lrg-vehicle-bench.h"
#include "lrg-vehicle-setup.h"

G_BEGIN_DECLS

/* A value of @item with its unit and as many decimals as a step has, or its choice. */
G_GNUC_INTERNAL gchar * _lrg_vehicle_setup_write_value  (const LrgVehicleSetupItem *item,
                                                         gdouble                    value);
/* A row of the bench, "0 to 100 km/h, s"; @speed: m/s that was tested at. */
G_GNUC_INTERNAL gchar * _lrg_vehicle_bench_write_label  (const LrgVehicleBenchRow  *row,
                                                         gdouble                    speed);
/* Not one that was not tested, or fuel for a car that burns none. */
G_GNUC_INTERNAL gboolean _lrg_vehicle_bench_is_shown    (const LrgVehicleBenchRow  *row,
                                                         guint                      i,
                                                         const LrgVehicleBenchResult results[2]);
/* "6.24", and "+0.11" or "=" for the change; @good: 1 for better, -1 for worse, else 0 */
G_GNUC_INTERNAL gchar * _lrg_vehicle_bench_write_number (gdouble                    value);
G_GNUC_INTERNAL gchar * _lrg_vehicle_bench_write_change (const LrgVehicleBenchRow  *row,
                                                         gdouble                    from,
                                                         gdouble                    to,
                                                         gint                      *good);
/* The pull at the wheels over the speed, a line for each gear: pale for @benches[0], the
 * file, in the accent for @benches[1], the setup. */
G_GNUC_INTERNAL void    _lrg_vehicle_bench_paint_pulls  (LrgVehicleBench *const     benches[2],
                                                         LrgPaintList              *list,
                                                         LrgTheme                  *theme,
                                                         gfloat                     x,
                                                         gfloat                     y,
                                                         gfloat                     width,
                                                         gfloat                     height);

G_END_DECLS
