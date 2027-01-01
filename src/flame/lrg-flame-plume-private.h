/* lrg-flame-plume-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Smoke that has left the box of its fire, under the open sky: puffs that rise as a bent plume
 * does.  Only seen.
 */

#pragma once

#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

#define FLAME_TYPE_PLUME (_lrg_flame_plume_get_type ())
G_DECLARE_FINAL_TYPE (LrgFlamePlume, _lrg_flame_plume, LRG, FLAME_PLUME, LrgComponent)

/* Smoke that leaves a fire in one step */
typedef struct
{
	gfloat  at[3];
	gfloat  radius;             /* m, of the plume there */
	gfloat  up;                 /* m/s */
	gdouble smoke;              /* kg/s */
	gdouble watts;              /* that go up with it */
	gfloat  color[3];
	gboolean pale;              /* it only scatters light, as mist does: soot is in no part of it */
} FlameFume;

G_GNUC_INTERNAL LrgFlamePlume * _lrg_flame_plume_new       (void);
/* Each source has its own number, 0 to 7: it says when the next puff of it is due. */
G_GNUC_INTERNAL void            _lrg_flame_plume_give      (LrgFlamePlume   *self,
                                                            guint            source,
                                                            const FlameFume *fume,
                                                            gfloat           dt);
G_GNUC_INTERNAL void            _lrg_flame_plume_step      (LrgFlamePlume   *self,
                                                            const gfloat    *wind,
                                                            gfloat           dt);
/* Draws one of so many puffs, as much thicker; from three on without soft edges */
G_GNUC_INTERNAL void            _lrg_flame_plume_set_every (LrgFlamePlume *self,
                                                            guint          every);
G_GNUC_INTERNAL guint           _lrg_flame_plume_get_count (LrgFlamePlume   *self);
/* The puff that was made last but @back others: FALSE when there is none */
G_GNUC_INTERNAL gboolean        _lrg_flame_plume_get_puff  (LrgFlamePlume   *self,
                                                            guint            back,
                                                            gfloat          *out_at,
                                                            gfloat          *out_radius);

G_END_DECLS
