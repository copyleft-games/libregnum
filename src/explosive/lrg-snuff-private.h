/* lrg-snuff-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../world3d/lrg-world3d.h"
#include "lrg-snuff.h"

G_BEGIN_DECLS

/* What a charge of @entity does to the fires of the level where its system `flames` is on: blows
 * out those that are near enough, takes oxygen (`air-outdoors`), and shows gas that burns.
 * Without @decides (a guest in a game over the net) it only shows.  @field is where walls stand in between.  Returns how many went out. */
G_GNUC_INTERNAL guint _lrg_snuff_level (LrgWorld3D    *world,
                                        LrgEntity3D   *entity,
                                        LrgBlastField *field,
                                        const gfloat  *at,
                                        gdouble        tnt,
                                        LrgBlastBurst  burst,
                                        gdouble        shows,
                                        gboolean       decides);

G_END_DECLS
