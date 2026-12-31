/* lrg-blowout-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-blowout-component.h"
#include "lrg-snuff.h"

G_BEGIN_DECLS

/* What a blast has to blow out; FALSE while it does not burn. */
G_GNUC_INTERNAL gboolean _lrg_blowout_component_describe (LrgBlowoutComponent *self,
                                                          LrgSnuffFire        *out);

/* @kg of water hit its steel in this step. */
G_GNUC_INTERNAL void     _lrg_blowout_component_wet      (LrgBlowoutComponent *self,
                                                          gdouble              kg);

G_END_DECLS
