/* lrg-air-flow-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-air-flow-component.h"

G_BEGIN_DECLS

/* The air of a level for a component that asks every step.  Looking for it goes
 * through all of the level, so it is remembered in @known, and with none there
 * it looks once in 30 calls (@wait).  Not a reference: its entity holds it. */
G_GNUC_INTERNAL LrgAirFlowComponent * _lrg_air_flow_component_seek  (GWeakRef            *known,
                                                                     guint               *wait,
                                                                     LrgWorld3D          *world);

/* Hot gas and soot that are there at once: a shot, a blast.  The box of
 * detailed air comes there; without one the room gets it all. */
G_GNUC_INTERNAL void                  _lrg_air_flow_component_burst (LrgAirFlowComponent *self,
                                                                     const gfloat        *point,
                                                                     gfloat               radius,
                                                                     const gfloat        *velocity,
                                                                     gfloat               soot,
                                                                     gfloat               joules);

/* Something of the level that does something to the air until it is told to stop:
 * a component that is switched off, or whose entity is, is not asked any more
 * and cannot stop by itself.  @rest is called once then, and @component has to
 * ask to be watched again when it goes on.  Not a reference. */
G_GNUC_INTERNAL void                  _lrg_air_flow_component_watch (LrgAirFlowComponent *self,
                                                                     LrgComponent        *component,
                                                                     void               (*rest) (LrgComponent *component));

/* The detailed air works every @every steps, 1 for each. */
G_GNUC_INTERNAL void                  _lrg_air_flow_component_set_pace (LrgAirFlowComponent *self,
                                                                        guint                every);

/* Milliseconds of the calling thread since the last call: rooms, wind and
 * bodies, and the detailed air. */
G_GNUC_INTERNAL void                  _lrg_air_flow_component_take_cost (LrgAirFlowComponent *self,
                                                                         gdouble             *out_rooms,
                                                                         gdouble             *out_smoke);

G_END_DECLS
