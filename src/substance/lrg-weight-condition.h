/* lrg-weight-condition.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a thing has been through, as weight.  The only place where #LrgWeight and
 * #LrgCondition know each other.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-condition.h"
#include "lrg-weight-component.h"
#include "lrg-weight.h"

G_BEGIN_DECLS

/**
 * lrg_weight_set_condition:
 * @self: an #LrgWeight
 * @part: its number
 * @kinds: what @condition was made with
 * @condition: what the part has been through
 *
 * Takes over the water in it ("water"), the thickness that rust, wear and the like took and that
 * which is char, and everything else lrg_condition_get_added_mass() counts, as a load
 * on its surface: the "film" of water that stands on it too.  Water sits deep or on top as its materials drink; char keeps the
 * "char-share" of its mass.  A dent does not weigh; see lrg_weight_set_dented().
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_set_condition (LrgWeight          *self,
                               guint               part,
                               LrgConditionKinds  *kinds,
                               const LrgCondition *condition);

/**
 * lrg_weight_component_set_condition:
 * @self: an #LrgWeightComponent
 * @kinds: what @condition was made with
 * @condition: what the thing has been through
 *
 * Sets wetness, loss, char, load and temperature of a thing in a level from its
 * condition.  A film of water that stands on it makes it slippery as #LrgWeightSettings:wet-from
 * has it.  Call it when that has changed; for a condition3d beside it in a level it is done
 * every frame, for what is switched on ("soaking", "decay", "heat").
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_component_set_condition (LrgWeightComponent *self,
                                         LrgConditionKinds  *kinds,
                                         const LrgCondition *condition);

G_END_DECLS
