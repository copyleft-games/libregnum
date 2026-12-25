/* lrg-impact-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the materials of LrgImpact are, for those who look for the nearest.
 */

#pragma once

#include "lrg-impact.h"

G_BEGIN_DECLS

/* E in Pa, density in kg/m3, hardness in Pa, loss factor */
G_GNUC_INTERNAL
void _lrg_impact_material_get_numbers (LrgImpactMaterial  material,
                                       gdouble           *out);

G_END_DECLS
