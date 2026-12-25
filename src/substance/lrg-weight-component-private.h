/* lrg-weight-component-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What other components of an entity ask its weight3d: cloth, pieces, vehicles,
 * ragdolls, shelves.  All of them go on as they always did when nobody answers.
 */

#pragma once

#include "lrg-weight-component.h"
#include "lrg-weight-settings-private.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

/* The weight3d of @entity; NULL when it has none, when weight is off for it, or when
 * there is nothing to weigh. */
G_GNUC_INTERNAL LrgWeightComponent * _lrg_weight_component_of         (LrgEntity3D        *entity);
G_GNUC_INTERNAL const WeightRules *  _lrg_weight_component_get_rules  (LrgWeightComponent *self);
/* A square metre of the cloth beside it with the water in it, kg; 0 when there is none. */
G_GNUC_INTERNAL gdouble              _lrg_weight_component_get_area_mass (LrgWeightComponent *self);
/* What it weighs with the water in it, but without what is filled into it, kg. */
G_GNUC_INTERNAL gdouble              _lrg_weight_component_get_matter (LrgWeightComponent *self);

G_END_DECLS
