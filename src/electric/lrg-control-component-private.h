/* lrg-control-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the wiring of a level and its control logic know of each other.
 */

#pragma once

#include "lrg-control-component.h"
#include "../air/lrg-air-flow.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

G_GNUC_INTERNAL const gchar * _lrg_control_part_get_name (LrgControlPartComponent *self);
G_GNUC_INTERNAL gboolean      _lrg_control_part_is_in    (LrgControlPartComponent *self,
                                                          LrgControlNet           *net);
G_GNUC_INTERNAL void          _lrg_control_part_join     (LrgControlPartComponent *self,
                                                          LrgControlNet           *net,
                                                          const gchar             *name);
G_GNUC_INTERNAL void          _lrg_control_part_leave    (LrgControlPartComponent *self);
/* Whether it was described anew since this was last asked; the net has that now. */
G_GNUC_INTERNAL gboolean      _lrg_control_part_take_changed (LrgControlPartComponent *self);
/* After the net was given another state: what waited to be told to it is of no use. */
G_GNUC_INTERNAL void          _lrg_control_part_forget_changed (LrgControlPartComponent *self);
G_GNUC_INTERNAL void          _lrg_control_part_emit     (LrgControlPartComponent *self,
                                                          gdouble                  value);

/* Measures, and gives that to the net.  @flow is NULL where there is no air, or it may not
 * be asked; with @still nothing is taken from what only the picture knows. */
G_GNUC_INTERNAL void          _lrg_sensor_look           (LrgSensorComponent *self,
                                                          LrgWorld3D         *world,
                                                          LrgAirFlow         *flow,
                                                          gboolean            still,
                                                          gdouble             ambient);

/* What it measured. */
G_GNUC_INTERNAL void          _lrg_sensor_put            (LrgSensorComponent *self,
                                                          gdouble             now);

G_END_DECLS
