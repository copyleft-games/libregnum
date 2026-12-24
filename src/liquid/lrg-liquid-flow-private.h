/* lrg-liquid-flow-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Several boxes of particles can take what falls out of one flow.  Not
 * installed.
 */

#pragma once

#include "../air/lrg-air-share-private.h"
#include "lrg-liquid-flow.h"

G_BEGIN_DECLS

/* Offers falls of at least @min_height to @func too, after those that came
 * before; one for each @user_data. */
G_GNUC_INTERNAL void _lrg_liquid_flow_add_taker    (LrgLiquidFlow      *self,
                                                    LrgLiquidSpillFunc  func,
                                                    gfloat              min_height,
                                                    gpointer            user_data);
G_GNUC_INTERNAL void _lrg_liquid_flow_remove_taker (LrgLiquidFlow      *self,
                                                    gpointer            user_data);

/* Volume that has its own warmth (K) and matter (kg/m3 of the flow's own
 * kinds), and what kinds these are. */
G_GNUC_INTERNAL gfloat _lrg_liquid_flow_add_loaded (LrgLiquidFlow *self,
                                                    const gfloat  *point,
                                                    gfloat         radius,
                                                    gfloat         volume,
                                                    const gfloat  *velocity,
                                                    gdouble        temperature,
                                                    const gdouble *matter);
G_GNUC_INTERNAL const LrgLiquidMatter * _lrg_liquid_flow_get_matter (LrgLiquidFlow *self,
                                                                     guint          number);
G_GNUC_INTERNAL gboolean _lrg_liquid_flow_is_warm (LrgLiquidFlow *self);

/* How many times it was advanced: whoever takes what falls can tell that it was
 * forgotten itself. */
G_GNUC_INTERNAL guint32 _lrg_liquid_flow_get_round (LrgLiquidFlow *self);

/* A source that is wider or points elsewhere, and one that is gone: its number
 * goes to the next that is added. */
G_GNUC_INTERNAL void _lrg_liquid_flow_shape_source (LrgLiquidFlow *self,
                                                    guint          source,
                                                    gfloat         radius,
                                                    const gfloat  *velocity);
G_GNUC_INTERNAL void _lrg_liquid_flow_drop_source  (LrgLiquidFlow *self,
                                                    guint          source);

/* Fills @out with AirPool: boxes of what is at least @least metres deep, its
 * surface in steps of @step, so that it changes seldom. */
G_GNUC_INTERNAL void _lrg_liquid_flow_find_pools   (LrgLiquidFlow      *self,
                                                    gdouble             least,
                                                    gdouble             step,
                                                    GArray             *out);

/* For saved games: every wet column, and back.  Text that is none changes
 * nothing and gives FALSE. */
G_GNUC_INTERNAL gchar *  _lrg_liquid_flow_to_text   (LrgLiquidFlow *self);
G_GNUC_INTERNAL gboolean _lrg_liquid_flow_from_text (LrgLiquidFlow *self,
                                                     const gchar   *text);

/* The mean speed of all the liquid on the floors, m/s. */
G_GNUC_INTERNAL gdouble  _lrg_liquid_flow_get_unrest   (LrgLiquidFlow *self);

/* lrg-liquid-component.c: likewise, when the component has a flow or gets
 * one. */
G_GNUC_INTERNAL gchar *  _lrg_liquid_component_save    (gpointer     component);
G_GNUC_INTERNAL void     _lrg_liquid_component_restore (gpointer     component,
                                                        const gchar *text);

G_END_DECLS
