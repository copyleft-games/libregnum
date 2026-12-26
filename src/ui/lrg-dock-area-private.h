/* lrg-dock-area-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-dock-area.h"

G_BEGIN_DECLS

/* Between the two many panels come and go, and all is laid out, and listeners are told, once
 * at the end: each of forty panels that are docked one after the other lays out all that are
 * there already. */
G_GNUC_INTERNAL void _lrg_dock_area_hold    (LrgDockArea *self);
G_GNUC_INTERNAL void _lrg_dock_area_let_go  (LrgDockArea *self);

G_END_DECLS
