/* lrg-air-poisson-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * div (g grad x) = b on a box of cells with an open share g of each face: what
 * makes a flow keep its volume.  Conjugate gradients with one multigrid cycle
 * as preconditioner, so that thin walls and small gaps cost little more than
 * open space.  Used by the wind over a level and by smoke.
 */

#pragma once

#include <glib.h>
#include "../core/lrg-worker-team-private.h"

G_BEGIN_DECLS

typedef struct _AirPoisson AirPoisson;

/* @team may be NULL, and has to outlive it. */
G_GNUC_INTERNAL AirPoisson * _lrg_air_poisson_new      (const gint       *n,
                                                        LrgWorkerTeam    *team);
G_GNUC_INTERNAL void         _lrg_air_poisson_free     (AirPoisson       *self);

/* The open share of the faces to the next cell along x, y and z (n[0] n[1]
 * n[2] numbers each, cell x + n[0] (y + n[1] z)), and of those of the six
 * sides, behind which x is 0: one bit of @open_sides each (as LrgAirSides),
 * open where the cell beside it is not in @solid.  In @solid cells x is 0. */
G_GNUC_INTERNAL void         _lrg_air_poisson_set_faces (AirPoisson      *self,
                                                         const gfloat *const *g,
                                                         guint            open_sides,
                                                         const guint8    *solid);

/* Solves for @x, which holds a first guess.  Returns the root mean square of
 * what is left over against that of @b. */
G_GNUC_INTERNAL gdouble      _lrg_air_poisson_solve    (AirPoisson       *self,
                                                        const gfloat     *b,
                                                        gfloat           *x,
                                                        gdouble           tolerance,
                                                        guint             most,
                                                        guint            *out_turns);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (AirPoisson, _lrg_air_poisson_free)

G_END_DECLS
