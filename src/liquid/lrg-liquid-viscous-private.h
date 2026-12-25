/* lrg-liquid-viscous-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The friction inside of LrgLiquidParticles: all of the stress of a liquid
 * whose thickness differs from place to place, free at its surface and held at
 * walls (Batty and Bridson 2008), solved to a tolerance.  Private.
 */

#pragma once

#include <glib.h>

#include "../core/lrg-worker-team-private.h"
#include "../graphics/lrg-gpu-compute.h"
#include "lrg-liquid-box-private.h"

G_BEGIN_DECLS

typedef struct _LiquidViscous LiquidViscous;

/* The bits of a velocity's fourth number, as lrg-liquid-particles.c has them. */
#define LIQUID_VALID(a) (1 << (a))
#define LIQUID_SHUT(a)  (8 << (a))

/* The share of the way to an empty cell at which the surface lies, by how full
 * both are. */
static inline gfloat
_lrg_liquid_share_of (gfloat here,
                      gfloat there)
{
	here = MIN (here, 1.0f);
	there = MIN (there, 1.0f);
	return CLAMP ((here - 0.5f) / MAX (here - there, 1e-3f), 0.25f, 1.0f);
}

G_GNUC_INTERNAL LiquidViscous * _lrg_liquid_viscous_new  (const gint    *n);
G_GNUC_INTERNAL LiquidViscous * _lrg_liquid_viscous_new_gpu (LrgGpuCompute  *compute,
                                                             const gint     *n,
                                                             LiquidBox      *box,
                                                             GError        **error);
G_GNUC_INTERNAL void            _lrg_liquid_viscous_free (LiquidViscous *self);

/* How exactly, by the forces that are left over against the weight; and the
 * most rounds. */
G_GNUC_INTERNAL void            _lrg_liquid_viscous_set_quality (LiquidViscous *self,
                                                                 gfloat         tolerance,
                                                                 guint          rounds);

/* What each cell and edge holds together, from fillings (@cell, fourth
 * number; third 0: solid) and @blend: density and thickness, viscosity times
 * dt / (density of the first liquid times dx2).  @busy: the nodes that count.
 * @u says which faces are closed, the first number of @fill the filling evened
 * out.  The first number of @cell is the pressure kept, or it is in @pressure:
 * no more than @most, and what friction makes at @speed. */
G_GNUC_INTERNAL void            _lrg_liquid_viscous_prepare (LiquidViscous *self,
                                                             LrgWorkerTeam *team,
                                                             const gint    *busy,
                                                             const gfloat  *u,
                                                             gfloat        *cell,
                                                             const gfloat  *blend,
                                                             const gfloat  *fill,
                                                             gfloat         most,
                                                             gfloat         speed);

/* Makes @u, 4 numbers a node, what friction leaves of it.  @push: gravity times
 * dt, by which errors are measured, and by
 * @speed, which nothing exceeds.  Returns the rounds it took. */
G_GNUC_INTERNAL guint           _lrg_liquid_viscous_solve   (LiquidViscous *self,
                                                             LrgWorkerTeam *team,
                                                             gfloat        *u,
                                                             const gfloat  *push,
                                                             gfloat         speed);

/* The pressure that takes the divergence away that stands in the second number
 * of @cell, with none in the air, into the fourth of @blend, whose second is
 * density and third the blurred filling.  @loose: what part of it may stay, at
 * least. */
G_GNUC_INTERNAL guint           _lrg_liquid_viscous_press   (LiquidViscous *self,
                                                             LrgWorkerTeam *team,
                                                             const gint    *busy,
                                                             const gfloat  *u,
                                                             gfloat        *cell,
                                                             gfloat        *blend,
                                                             gfloat         loose);

/* The thickness of each cell times how full it is, 4 numbers a node. */
G_GNUC_INTERNAL const gfloat *  _lrg_liquid_viscous_get_hold (LiquidViscous *self);

/* The same on the graphics card, with buffers instead of numbers.  @again: in the
 * same step, when @blend no longer has the thickness. */
G_GNUC_INTERNAL void            _lrg_liquid_viscous_prepare_gpu (LiquidViscous *self,
                                                                 LrgGpuBuffer  *u,
                                                                 LrgGpuBuffer  *cell,
                                                                 LrgGpuBuffer  *blend,
                                                                 LrgGpuBuffer  *fill,
                                                                 LrgGpuBuffer  *pressure,
                                                                 gfloat         most,
                                                                 gfloat         speed,
                                                                 gboolean       again);
G_GNUC_INTERNAL void            _lrg_liquid_viscous_solve_gpu   (LiquidViscous *self,
                                                                 LrgGpuBuffer  *u,
                                                                 const gfloat  *push,
                                                                 gfloat         speed);
/* Into the second half of @pressure. */
G_GNUC_INTERNAL void            _lrg_liquid_viscous_press_gpu   (LiquidViscous *self,
                                                                 LrgGpuBuffer  *u,
                                                                 LrgGpuBuffer  *cell,
                                                                 LrgGpuBuffer  *blend,
                                                                 LrgGpuBuffer  *pressure,
                                                                 gfloat         loose);
G_GNUC_INTERNAL LrgGpuBuffer *  _lrg_liquid_viscous_get_hold_gpu (LiquidViscous *self);

/* Rounds of the last solution and what was left of the forces, against the
 * weight; on the card this waits. */
G_GNUC_INTERNAL void            _lrg_liquid_viscous_get_result (LiquidViscous *self,
                                                                guint         *out_rounds,
                                                                gfloat        *out_error);

G_END_DECLS
