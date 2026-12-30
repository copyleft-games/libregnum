/* lrg-tire-look-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A tire that is flat where it stands: the mesh of its renderer, bent by how far it gives.
 * Only a picture; nothing of it comes back into the simulation.  Not installed.
 */

#pragma once

#include "../world3d/components/lrg-mesh-renderer-component.h"

G_BEGIN_DECLS

typedef struct _LrgTireLook LrgTireLook;

/* What a tire does at a moment, as its mesh lies: turned with it, the axle along Z */
typedef struct
{
	gfloat radius;          /* m, without a load */
	gfloat rim;             /* m, radius of the rim */
	gfloat width;           /* m, over the sidewalls */
	gfloat down[3];         /* to the ground, of length 1 */
	gfloat stands;          /* m from the hub to the ground that way; @radius or more: in the air */
	gfloat twin;            /* m between the middles of twins, which are one mesh; 0: one tire */
} LrgTireShape;

/* Where a point of a round tire is with @shape, and its normal; without one both are NULL. */
G_GNUC_INTERNAL void _lrg_tire_look_bend (const LrgTireShape *shape,
                                          const gfloat       *point,
                                          const gfloat       *normal,
                                          gfloat             *out,
                                          gfloat             *out_normal);

G_GNUC_INTERNAL LrgTireLook * _lrg_tire_look_new  (LrgMeshRendererComponent *renderer);
/* Gives the renderer its own mesh back. */
G_GNUC_INTERNAL void          _lrg_tire_look_free (LrgTireLook *self);

/* Before each picture; costs nothing but a comparison while the tire does not turn. */
G_GNUC_INTERNAL void          _lrg_tire_look_set  (LrgTireLook        *self,
                                                   const LrgTireShape *shape);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgTireLook, _lrg_tire_look_free)

G_END_DECLS
