/* lrg-life-watch-private.h - what of a level creatures get to know
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../replay/lrg-state-buffer.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-life.h"

G_BEGIN_DECLS

typedef struct _LrgLifeWatch LrgLifeWatch;

G_GNUC_INTERNAL
LrgLifeWatch * _lrg_life_watch_new (LrgLife *life);
G_GNUC_INTERNAL
void _lrg_life_watch_free (LrgLifeWatch *self);
/* Looks around in @world, and listens to it from now on.  @creatures are the
 * LrgCreatureComponents that live. */
G_GNUC_INTERNAL
void _lrg_life_watch_step (LrgLifeWatch *self,
                           LrgWorld3D   *world,
                           GPtrArray    *creatures,
                           gdouble       dt,
                           gboolean      deterministic);
/* Listens to nothing any more, and takes its fires out of the life. */
G_GNUC_INTERNAL
void _lrg_life_watch_let_go (LrgLifeWatch *self);
G_GNUC_INTERNAL
void _lrg_life_watch_save (LrgLifeWatch   *self,
                           LrgStateBuffer *buffer);
/* Reads it without taking it; NULL for a damaged one, and @lamps is as it was. */
G_GNUC_INTERNAL
GArray * _lrg_life_watch_read (LrgStateBuffer *buffer,
                               gdouble        *waited,
                               GByteArray    **lamps);
G_GNUC_INTERNAL
void _lrg_life_watch_take (LrgLifeWatch *self,
                           GArray       *fires,
                           GByteArray   *lamps,
                           gdouble       waited);

G_END_DECLS
