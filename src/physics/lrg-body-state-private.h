/* lrg-body-state-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A body exactly as the physics have it, for components that keep the state of theirs:
 * nobody else does that for a rollback.
 */

#pragma once

#include "../replay/lrg-state-buffer.h"
#include "lrg-dynamics.h"

G_BEGIN_DECLS

typedef struct
{
	gfloat   numbers[13];     /* middle of mass, turn, speed, spin */
	guint32  quiet;
	gboolean sleeping;
	gboolean frozen;
} LrgBodyState;

/* FALSE when there is no such body. */
G_GNUC_INTERNAL gboolean _lrg_body_state_get     (LrgDynamicsWorld   *physics,
                                                  guint               body,
                                                  LrgBodyState       *out);
G_GNUC_INTERNAL void     _lrg_body_state_put     (LrgDynamicsWorld   *physics,
                                                  guint               body,
                                                  const LrgBodyState *state);
/* Whether numbers that were read can be a body. */
G_GNUC_INTERNAL gboolean _lrg_body_state_is_sane (const LrgBodyState *state);
G_GNUC_INTERNAL void     _lrg_body_state_write   (const LrgBodyState *state,
                                                  LrgStateBuffer     *buffer);
G_GNUC_INTERNAL void     _lrg_body_state_read    (LrgBodyState       *out,
                                                  LrgStateBuffer     *buffer);

G_END_DECLS
