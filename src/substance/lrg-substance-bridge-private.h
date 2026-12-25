/* lrg-substance-bridge-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The bridge for things that are not as dry and warm as a room.  Private.
 */

#pragma once

#include "lrg-substance-bridge.h"

G_BEGIN_DECLS

typedef struct
{
	gdouble temperature;         /* K */
	gdouble wetness;             /* kg/kg */
} BridgeState;

/* @state: %NULL for dry and warm as a room */
G_GNUC_INTERNAL
LrgDestructionMaterial * _lrg_substance_make_destruction_material_in (LrgSubstance      *self,
                                                                      const BridgeState *state);
G_GNUC_INTERNAL
LrgFireProfile *         _lrg_substance_make_fire_profile_in         (LrgSubstance      *self,
                                                                      const BridgeState *state);
G_GNUC_INTERNAL
gboolean                 _lrg_substance_fill_hull_material_in        (LrgSubstance      *self,
                                                                      const BridgeState *state,
                                                                      LrgHullMaterial   *out);

G_END_DECLS
