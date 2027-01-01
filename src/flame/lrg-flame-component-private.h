/* lrg-flame-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-flame-component.h"

G_BEGIN_DECLS

/* W that it gives now and m that it is wide; FALSE while it does not burn. */
G_GNUC_INTERNAL gboolean _lrg_flame_component_describe (LrgFlameComponent *self,
                                                        gdouble           *watts,
                                                        gdouble           *wide);
/* As lrg_flame_component_put_out(), and tells who listens. */
G_GNUC_INTERNAL void     _lrg_flame_component_blow_out (LrgFlameComponent *self);

/* The fire as lrg_quench_step() sees it: how it would burn if nobody fought it.  Also when it does
 * not burn.  FALSE for what is switched off. */
G_GNUC_INTERNAL gboolean _lrg_flame_component_as_fought (LrgFlameComponent *self,
                                                         LrgQuenchFire     *out_fire,
                                                         gdouble           *out_wide);
/* How it is fought, without a copy */
G_GNUC_INTERNAL const LrgQuenchState * _lrg_flame_component_peek_fought (LrgFlameComponent *self);

G_END_DECLS
