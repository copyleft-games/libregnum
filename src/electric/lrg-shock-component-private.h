/* lrg-shock-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the wiring of a level asks of the people in it.
 */

#pragma once

#include "lrg-electric-leaks-private.h"
#include "lrg-shock-component.h"

G_BEGIN_DECLS

typedef struct _LrgShockState LrgShockState;

/* When it was looked for what is wet: what each limb touches now. */
G_GNUC_INTERNAL void _lrg_shock_component_look    (LrgShockComponent *self,
                                                   LrgWiring         *wiring,
                                                   LrgElectricLeaks  *leaks,
                                                   LrgWorld3D        *world,
                                                   GPtrArray         *parts,
                                                   gdouble            soil);
/* Before each step of the wiring, and after it. */
G_GNUC_INTERNAL void _lrg_shock_component_prepare (LrgShockComponent *self,
                                                   LrgWiring         *wiring,
                                                   LrgElectricLeaks  *leaks);
G_GNUC_INTERNAL void _lrg_shock_component_finish  (LrgShockComponent *self,
                                                   LrgWiring         *wiring,
                                                   LrgElectricLeaks  *leaks,
                                                   gdouble            step);
/* Takes its hands off @wiring. */
G_GNUC_INTERNAL void _lrg_shock_component_release (LrgShockComponent *self,
                                                   LrgWiring         *wiring);

G_GNUC_INTERNAL void            _lrg_shock_component_save (LrgShockComponent   *self,
                                                           LrgStateBuffer      *buffer);
/* %NULL when it is damaged. */
G_GNUC_INTERNAL LrgShockState * _lrg_shock_state_load     (LrgStateBuffer      *buffer);
G_GNUC_INTERNAL void            _lrg_shock_state_free     (LrgShockState       *state);
/* %NULL: as new.  The circuit has the state that belongs to it already. */
G_GNUC_INTERNAL void            _lrg_shock_component_take (LrgShockComponent   *self,
                                                           const LrgShockState *state,
                                                           LrgWiring           *wiring);

G_END_DECLS
