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

G_END_DECLS
