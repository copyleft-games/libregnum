/* lrg-binaural-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Several LrgBinaural with one head: making its filters takes some hundredths of
 * a second, sharing them nothing.
 */

#pragma once

#include "lrg-binaural.h"

G_BEGIN_DECLS

/* Another with the head and the rate of @other. */
G_GNUC_INTERNAL
LrgBinaural *_lrg_binaural_new_like  (LrgBinaural *other,
                                      guint        n_sources);

/* As lrg_binaural_set_head() with that of @other, which has the same rate. */
G_GNUC_INTERNAL
void         _lrg_binaural_take_head (LrgBinaural *self,
                                      LrgBinaural *other);

/* No head waits to be taken by the next render. */
G_GNUC_INTERNAL
gboolean     _lrg_binaural_is_settled (LrgBinaural *self);

G_END_DECLS
