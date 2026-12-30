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

/* A touch may also be with the cell of a party: @n_others and up are those, in order.
 * All of them at once, so that it does not matter who comes first: each against its
 * touches, and their nodes against each other's. */
G_GNUC_INTERNAL void    _lrg_crumple_step_all (const CrumpleParty *parties,
                                               guint               n_parties,
                                               LrgCrumpleBody     *others,
                                               guint               n_others,
                                               gdouble             seconds);

/* The nodes of a zone: the first @count / (layers + 1) of them are on the cell. */
G_GNUC_INTERNAL void    _lrg_crumple_get_range (LrgCrumple *self,
                                                guint       zone,
                                                guint      *first,
                                                guint      *count);

/* Where the zone of a node that touches looks, and @side: the side of it that the node is on,
 * or zeros; in the frame of the cell.  FALSE for the others. */
G_GNUC_INTERNAL gboolean _lrg_crumple_get_facing (LrgCrumple *self,
                                                  guint       node,
                                                  gdouble    *out,
                                                  gdouble    *side);

/* Puts a node @moved m from where it was made, at rest: what somebody else worked out. */
G_GNUC_INTERNAL void     _lrg_crumple_put_node   (LrgCrumple    *self,
                                                  guint          node,
                                                  const gdouble *moved);

G_END_DECLS
