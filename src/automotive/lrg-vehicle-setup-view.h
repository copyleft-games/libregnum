/* lrg-vehicle-setup-view.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVehicleSetupView: the screen on which somebody sets up their car.
 *
 * docs/modules/automotive/tuning.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ui/lrg-container.h"
#include "lrg-vehicle-bench.h"
#include "lrg-vehicle-setup.h"

G_BEGIN_DECLS

#define LRG_TYPE_VEHICLE_SETUP_VIEW (lrg_vehicle_setup_view_get_type ())

/**
 * LrgVehicleSetupView:
 *
 * A widget for an #LrgCanvas: a tab for each group of an #LrgVehicleSetup with a slider for
 * each thing in it, and beside them what the test bench says of the vehicle as
 * its file has it and with the setup. It works with a mouse, keys and a pad.
 *
 * It changes the setup that it was given, at once. #LrgVehicleSetupView::apply says that
 * somebody wants to drive with it.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVehicleSetupView, lrg_vehicle_setup_view, LRG, VEHICLE_SETUP_VIEW, LrgContainer)

/**
 * lrg_vehicle_setup_view_new:
 * @setup: (transfer none): what it shows and changes
 *
 * Returns: (transfer full): the screen
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleSetupView * lrg_vehicle_setup_view_new (LrgVehicleSetup *setup);

/**
 * lrg_vehicle_setup_view_get_setup:
 * @self: an #LrgVehicleSetupView
 *
 * Returns: (transfer none): the setup
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleSetup * lrg_vehicle_setup_view_get_setup (LrgVehicleSetupView *self);

/**
 * lrg_vehicle_setup_view_get_control:
 * @self: an #LrgVehicleSetupView
 * @name: of an item, as `axle:1/bar`
 *
 * Returns: (transfer none) (nullable): the #LrgSlider of it; for one with choices it
 *   goes over their numbers
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgWidget * lrg_vehicle_setup_view_get_control (LrgVehicleSetupView *self,
                                                const gchar         *name);

/**
 * lrg_vehicle_setup_view_show:
 * @self: an #LrgVehicleSetupView
 * @group: as `Rear axle`
 *
 * Opens the tab of a group.
 *
 * Returns: %FALSE when there is no such group
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_setup_view_show (LrgVehicleSetupView *self,
                                      const gchar         *group);

/**
 * lrg_vehicle_setup_view_set_bench:
 * @self: an #LrgVehicleSetupView
 * @bench: what the next comparison tests, and on what road
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_setup_view_set_bench (LrgVehicleSetupView        *self,
                                       const LrgVehicleBenchSetup *bench);

/**
 * lrg_vehicle_setup_view_compare:
 * @self: an #LrgVehicleSetupView
 * @error: (nullable): return location for a #GError
 *
 * What the button "Compare" does: puts the vehicle of the file and the one with the setup
 * on the bench. That is done bit by bit in the frames that follow, some milliseconds each,
 * so a menu goes on moving. One that is under way begins anew.
 *
 * Returns: %FALSE with an error of lrg_vehicle_setup_apply() or lrg_vehicle_bench_begin()
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_setup_view_compare (LrgVehicleSetupView  *self,
                                         GError              **error);

/**
 * lrg_vehicle_setup_view_is_comparing:
 * @self: an #LrgVehicleSetupView
 *
 * Returns: whether the bench still runs
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_setup_view_is_comparing (LrgVehicleSetupView *self);

/**
 * lrg_vehicle_setup_view_is_current:
 * @self: an #LrgVehicleSetupView
 *
 * Returns: whether the numbers of the bench are those of the setup as it is now
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_setup_view_is_current (LrgVehicleSetupView *self);

/**
 * lrg_vehicle_setup_view_get_result:
 * @self: an #LrgVehicleSetupView
 * @with_setup: %FALSE for the vehicle as its file has it
 * @out: (out caller-allocates): what the bench said
 *
 * Returns: %FALSE before a comparison is done
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_setup_view_get_result (LrgVehicleSetupView   *self,
                                            gboolean               with_setup,
                                            LrgVehicleBenchResult *out);

G_END_DECLS
