/* lrg-flame-embers-private.h - glowing bits that a fire throws up
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

typedef struct _FlameEmbers FlameEmbers;

/* What is seen of them hangs below @parent. */
G_GNUC_INTERNAL FlameEmbers * _lrg_flame_embers_new    (LrgEntity3D  *parent);
G_GNUC_INTERNAL void          _lrg_flame_embers_free   (FlameEmbers  *self);
/* @many more fly up from @from, a place in the fire of @kilowatts that stands on @floor_ */
G_GNUC_INTERNAL void          _lrg_flame_embers_throw  (FlameEmbers  *self,
                                                        const gfloat *from,
                                                        gfloat        kilowatts,
                                                        gfloat        floor_,
                                                        guint         many);
/* @wind: m/s at 2 m; @middle: of the fire.  They are drawn as long as they fly in @dt. */
G_GNUC_INTERNAL void          _lrg_flame_embers_step   (FlameEmbers  *self,
                                                        const gfloat *wind,
                                                        const gfloat *middle,
                                                        gfloat        dt);
G_GNUC_INTERNAL guint         _lrg_flame_embers_count  (FlameEmbers  *self);

G_END_DECLS
