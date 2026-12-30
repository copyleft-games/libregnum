/* lrg-tire-marks-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTireMarksComponent: the rubber that sliding tires leave on the ground.
 *
 * docs/modules/automotive/marks.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_TIRE_MARKS_COMPONENT (lrg_tire_marks_component_get_type ())

/**
 * LrgTireMarksComponent:
 *
 * `tire-marks3d` in levels, on the entity of a #LrgMotorVehicleComponent or on one below
 * it. Where a tire of the vehicle slides or spins on firm ground it leaves a dark mark as
 * wide as what touches the ground. The marks stay where they are, darken what the ground
 * shows with its light and shadows, and the oldest go when there are too many.
 *
 * They are only looks: they never change what the vehicle does, and no save has them.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTireMarksComponent, lrg_tire_marks_component, LRG, TIRE_MARKS_COMPONENT, LrgComponent)

/**
 * lrg_tire_marks_component_new:
 *
 * Returns: (transfer full): a new #LrgTireMarksComponent
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgTireMarksComponent * lrg_tire_marks_component_new (void);

/**
 * lrg_tire_marks_component_get_n_pieces:
 * @self: an #LrgTireMarksComponent
 *
 * Returns: how many pieces its marks have, at most #LrgTireMarksComponent:max-pieces
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
guint lrg_tire_marks_component_get_n_pieces (LrgTireMarksComponent *self);

/**
 * lrg_tire_marks_component_get_piece:
 * @self: an #LrgTireMarksComponent
 * @index: which one; 0 is the newest
 * @corners: (out caller-allocates) (array fixed-size=12) (optional): m in the world:
 *   where it begins, left and right, and where it ends, left and right, as x, y, z
 * @darkness: (out) (optional): 0 to 1, how much rubber lies at its end
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tire_marks_component_get_piece (LrgTireMarksComponent *self,
                                             guint                  index,
                                             gfloat                *corners,
                                             gfloat                *darkness);

/**
 * lrg_tire_marks_component_clear:
 * @self: an #LrgTireMarksComponent
 *
 * Takes all of its marks away.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_marks_component_clear (LrgTireMarksComponent *self);

G_END_DECLS
