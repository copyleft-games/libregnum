/* lrg-bond-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * For LrgAirComponent, which saves what is in vessels and pipes with the air.  Not
 * installed.
 */

#pragma once

#include "lrg-bond-component.h"

G_BEGIN_DECLS

G_GNUC_INTERNAL gchar * _lrg_bond_component_save    (LrgBondComponent *self);
G_GNUC_INTERNAL void    _lrg_bond_component_restore (LrgBondComponent *self,
                                                     const gchar      *text);

G_END_DECLS
