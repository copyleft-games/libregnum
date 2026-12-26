/* lrg-ballistics.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The rules by which things fly, lose their balance and glance off: the part
 * "ballistics" of LrgSubstanceParts, asked once for a level or a thing and then the
 * same for as long as somebody holds it, on any thread.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

typedef struct _LrgBallistics LrgBallistics;

LRG_AVAILABLE_IN_ALL
GType lrg_ballistics_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BALLISTICS (lrg_ballistics_get_type ())

/**
 * lrg_ballistics_new_for:
 * @thing: (nullable): an #LrgEntity3D, an #LrgWorld3D, or %NULL for the game
 *
 * What the part "ballistics" says there: the switch, the factor (how strongly what is
 * met throws a flight off its balance) and each constant.  It does not change any more;
 * ask again when lrg_substance_parts_get_generation() is another number.  On the thread
 * that steps the world.
 *
 * Returns: (transfer full): the rules
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgBallistics * lrg_ballistics_new_for (GObject *thing);

/**
 * lrg_ballistics_ref:
 * @self: an #LrgBallistics
 *
 * Returns: (transfer full): @self
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgBallistics * lrg_ballistics_ref (LrgBallistics *self);

/**
 * lrg_ballistics_unref:
 * @self: (transfer full) (nullable): an #LrgBallistics
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_ballistics_unref (LrgBallistics *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgBallistics, lrg_ballistics_unref)

/**
 * lrg_ballistics_is_on:
 * @self: (nullable): an #LrgBallistics
 *
 * Returns: whether somebody switched the part on there
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ballistics_is_on (const LrgBallistics *self);

/**
 * lrg_ballistics_get_constant:
 * @self: (nullable): an #LrgBallistics; %NULL for the real values
 * @name: a setting of the part, "factor" for its factor
 *
 * Returns: its value, %NAN when there is none of that name
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ballistics_get_constant (const LrgBallistics *self,
                                     const gchar         *name);

G_END_DECLS
