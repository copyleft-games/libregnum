/* lrg-glance-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-glance.h"
#include "lrg-substance.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

G_GNUC_INTERNAL
LrgGlanceCase *_lrg_glance_case_copy        (LrgGlanceCase *self);
G_GNUC_INTERNAL
LrgGlance     *_lrg_glance_copy             (LrgGlance     *self);
/* a dry face of @substance (nullable) */
G_GNUC_INTERNAL
void           _lrg_glance_side_init        (LrgTouchSide  *self,
                                             LrgSubstance  *substance,
                                             gdouble        temperature);
/* a jacket of copper over what @load says its body bears */
G_GNUC_INTERNAL
void           _lrg_glance_side_init_bullet (LrgTouchSide  *self,
                                             const LrgLoad *load);
/* @comes: NULL for a bullet; FALSE without @struck, with the rest filled in */
G_GNUC_INTERNAL
gboolean       _lrg_glance_case_init_with   (LrgGlanceCase *self,
                                             const LrgLoad *load,
                                             LrgSubstance  *comes,
                                             LrgSubstance  *struck,
                                             gdouble        thickness);
/* an LrgSubstanceAskFunc: water, which is no material of the library */
G_GNUC_INTERNAL
gdouble        _lrg_glance_ask_water        (gpointer       substance,
                                             const gchar   *property,
                                             gdouble        temperature,
                                             gdouble        wetness,
                                             gdouble        rate);
/* What a body of a level is made of: what it says itself, else a material of the library for
 * the kind the air knows it by.  (transfer full) (nullable) */
G_GNUC_INTERNAL
LrgSubstance  *_lrg_glance_find_made        (LrgWorld3D    *world,
                                             guint          body);

G_END_DECLS
