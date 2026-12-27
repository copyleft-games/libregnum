/* lrg-nav-agent-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Internal LrgNavAgent hooks for LrgNavAgentComponent.  Not installed,
 * not introspected.
 */

#pragma once

#include "lrg-nav-agent.h"

G_BEGIN_DECLS

/*
 * _lrg_nav_agent_follow_position:
 * Moves the agent to @position (snapped to the mesh when near it)
 * without stopping it or replanning: the body that carries the agent
 * (a dynamic rigid body) moved it.
 */
void _lrg_nav_agent_follow_position (LrgNavAgent  *self,
                                     const gfloat *position);

/*
 * _lrg_nav_agent_get_facing, _lrg_nav_agent_set_facing:
 * Where the entity of the agent looks, in radians about +Y with 0 for
 * +Z.  The agent itself does nothing with it but to save it with the rest.
 */
gfloat _lrg_nav_agent_get_facing (LrgNavAgent *self);

void _lrg_nav_agent_set_facing (LrgNavAgent *self,
                                gfloat       facing);

/*
 * _lrg_nav_agent_get_wish, _lrg_nav_agent_set_wish:
 * Where its component is to send it as soon as there is a mesh, or %NULL.
 * The agent only saves it with the rest.
 */
gboolean _lrg_nav_agent_get_wish (LrgNavAgent *self,
                                  gfloat      *out);

void _lrg_nav_agent_set_wish (LrgNavAgent  *self,
                              const gfloat *place);

G_END_DECLS
