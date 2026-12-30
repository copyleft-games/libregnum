/* lrg-crumple-private.h - many frames in one crash
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-crumple.h"

G_BEGIN_DECLS

/* One of those that crash together. */
typedef struct
{
	LrgCrumple            *frame;
	LrgCrumpleBody        *cell;
	const LrgCrumpleTouch *touches;     /* one for each node, or NULL */
} CrumpleParty;

/* All of them at once, so that it does not matter who comes first: each against its
 * touches, and their nodes against each other's. */
G_GNUC_INTERNAL void    _lrg_crumple_step_all (const CrumpleParty *parties,
                                               guint               n_parties,
                                               LrgCrumpleBody     *others,
                                               guint               n_others,
                                               gdouble             seconds);

G_END_DECLS
