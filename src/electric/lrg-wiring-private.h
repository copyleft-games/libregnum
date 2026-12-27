/* lrg-wiring-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-wiring.h"

G_BEGIN_DECLS

/* What happened to a part: kept while it is switched off or changed. */
typedef struct
{
	LrgWiringKind     kind;
	LrgCircuitReading now;
	gdouble           kelvin[2];
	guint             harm;
	gdouble           where;
	gdouble           burnt;
} LrgWiringKept;

G_GNUC_INTERNAL gboolean _lrg_wiring_keep     (LrgWiring           *self,
                                               guint                id,
                                               LrgWiringKept       *out);
G_GNUC_INTERNAL void     _lrg_wiring_put_back (LrgWiring           *self,
                                               guint                id,
                                               const LrgWiringKept *kept);

/* --- LrgElectricNet ---
 * A guest's wiring is @told what happens: nothing in it opens or breaks by itself,
 * and only while the net is @telling can it be switched. */
G_GNUC_INTERNAL void     _lrg_wiring_set_told (LrgWiring           *self,
                                               gboolean             told,
                                               gboolean             telling);
/* lrg_wiring_join() that a guest may do, too: for what a level's names stand for. */
G_GNUC_INTERNAL gboolean _lrg_wiring_join     (LrgWiring           *self,
                                               guint                id,
                                               const gchar         *from,
                                               const gchar         *to);
/* Puts a part into what it is on the host; an arc is drawn where one was there. Does
 * nothing that costs when it is like that already. */
G_GNUC_INTERNAL void     _lrg_wiring_tell     (LrgWiring           *self,
                                               guint                id,
                                               const LrgWiringKept *is);
/* Emits "opened" and "harmed" for what happened on the host */
G_GNUC_INTERNAL void     _lrg_wiring_say      (LrgWiring           *self,
                                               const gchar         *name,
                                               gboolean             opened,
                                               guint                harm);
G_GNUC_INTERNAL void     _lrg_control_net_set_told (LrgControlNet *self,
                                                    gboolean       told);
G_GNUC_INTERNAL void     _lrg_control_net_tell     (LrgControlNet *self,
                                                    const gchar   *name,
                                                    gdouble        value);

/* What lrg_wiring_read() says of the harm and the fire of a part, without the rest. */
G_GNUC_INTERNAL gboolean _lrg_wiring_get_harm (LrgWiring     *self,
                                               guint          id,
                                               guint         *harm,
                                               gdouble       *fire);

G_END_DECLS
