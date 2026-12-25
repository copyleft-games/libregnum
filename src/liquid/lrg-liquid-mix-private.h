/* lrg-liquid-mix-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What becomes of several liquids in one LrgLiquidParticles, and of what they
 * carry: those that do not mix part, those that do blend, and heat, salt, dye
 * and mud go with them.  Private.
 */

#pragma once

#include <glib.h>

#include "../core/lrg-worker-team-private.h"
#include "../graphics/lrg-gpu-compute.h"
#include "lrg-liquid-box-private.h"
#include "lrg-liquid.h"
#include "lrg-liquid-matter.h"

G_BEGIN_DECLS

#define LIQUID_MIX_LIQUIDS (4)
#define LIQUID_MIX_MATTERS (3)
#define LIQUID_MIX_LOAD    (8)     /* numbers a particle carries */
#define LIQUID_MIX_STRIDE  (20)    /* numbers of a particle */

/* A particle's numbers that this fills in: its density by that of the first
 * liquid, the logarithm of its viscosity, its tension against air. */
#define LIQUID_MIX_WEIGHT  (11)
#define LIQUID_MIX_THICK   (15)
#define LIQUID_MIX_TENSION (19)

/* A liquid that stands more than this before it flows, in Pa, is treated so. */
#define LIQUID_YIELDS (0.1f)

typedef struct _LiquidMix LiquidMix;

/* What is around the liquid. */
typedef struct
{
	gfloat air_temperature;      /* K */
	gfloat air_transfer;         /* W/(m2 K); 0: none, and no radiation */
	gfloat wall_temperature;
	gfloat wall_transfer;
} LiquidMixAround;

/* Where the step finds what it needs, on the processor. */
typedef struct
{
	LrgWorkerTeam *team;
	gfloat        *particles;
	const guint32 *order;        /* particles by layer of cells */
	const guint32 *layer;
	const gfloat  *u;            /* of the last step */
	const gfloat  *cell;
	const guint8  *solid;
	gfloat         dt;
	const gfloat  *gravity;
	guint          slots;
} LiquidMixStep;

G_GNUC_INTERNAL LiquidMix *    _lrg_liquid_mix_new         (const gint    *n,
                                                            const gfloat  *origin,
                                                            gfloat         dx,
                                                            guint          max,
                                                            LrgGpuCompute *compute,
                                                            LiquidBox     *box,
                                                            GError       **error);
G_GNUC_INTERNAL void           _lrg_liquid_mix_free        (LiquidMix *self);

/* The liquids, checked; they are kept by the caller. */
G_GNUC_INTERNAL void           _lrg_liquid_mix_set_liquids (LiquidMix         *self,
                                                            LrgLiquid * const *liquids,
                                                            guint              n);
G_GNUC_INTERNAL guint          _lrg_liquid_mix_add_matter  (LiquidMix             *self,
                                                            const LrgLiquidMatter *matter);
G_GNUC_INTERNAL const LrgLiquidMatter * _lrg_liquid_mix_get_matter (LiquidMix *self,
                                                                    guint      number);
G_GNUC_INTERNAL guint          _lrg_liquid_mix_get_n_matters (LiquidMix *self);
G_GNUC_INTERNAL void           _lrg_liquid_mix_set_around  (LiquidMix             *self,
                                                            const LiquidMixAround *around);

/* How many liquids that keep apart there are, and whether particles have
 * numbers of their own (else those of their liquid hold). */
G_GNUC_INTERNAL guint          _lrg_liquid_mix_get_n_phases (LiquidMix *self);
G_GNUC_INTERNAL gboolean       _lrg_liquid_mix_is_loaded    (LiquidMix *self);
G_GNUC_INTERNAL void           _lrg_liquid_mix_set_loaded   (LiquidMix *self);

/* The longest step that tension between liquids stands, s. */
G_GNUC_INTERNAL gfloat         _lrg_liquid_mix_get_most_dt (LiquidMix *self);

/* A new particle in a slot. */
G_GNUC_INTERNAL void           _lrg_liquid_mix_put_fresh   (LiquidMix    *self,
                                                            guint         slot,
                                                            guint         liquid,
                                                            gfloat        temperature,
                                                            const gfloat *matter);
/* Heat (@matter below 0, J) or matter (kg) for the liquid in a ball, at the
 * next step in which there is some. */
G_GNUC_INTERNAL void           _lrg_liquid_mix_give        (LiquidMix    *self,
                                                            const gfloat *center,
                                                            gfloat        radius,
                                                            gint          matter,
                                                            gdouble       amount);

/* Before particles go to the grid: lets them blend, exchange and settle, gives
 * them their numbers, and says where those that part go (get_drift()). */
G_GNUC_INTERNAL void           _lrg_liquid_mix_step        (LiquidMix           *self,
                                                            const LiquidMixStep *step);
G_GNUC_INTERNAL const gfloat * _lrg_liquid_mix_get_drift   (LiquidMix *self);     /* 3 a particle, m */
G_GNUC_INTERNAL const gfloat * _lrg_liquid_mix_get_tension (LiquidMix *self);     /* against air, 1 a node, N/m */

/* The pull of the surfaces between liquids on the faces. */
G_GNUC_INTERNAL void           _lrg_liquid_mix_pull        (LiquidMix     *self,
                                                            LrgWorkerTeam *team,
                                                            const gint    *busy,
                                                            gfloat        *u,
                                                            const gfloat  *blend,
                                                            gfloat         dt);

/* Makes the programs that are needed by now, on the graphics card. */
G_GNUC_INTERNAL void           _lrg_liquid_mix_get_ready   (LiquidMix *self);

/* The same on the graphics card.  @u and @cell are of the last step. */
G_GNUC_INTERNAL void           _lrg_liquid_mix_step_gpu    (LiquidMix    *self,
                                                            LrgGpuBuffer *particles,
                                                            LrgGpuBuffer *u,
                                                            LrgGpuBuffer *cell,
                                                            LrgGpuBuffer *solid,
                                                            guint         slots,
                                                            gfloat        dt,
                                                            const gfloat *gravity);
G_GNUC_INTERNAL void           _lrg_liquid_mix_pull_gpu    (LiquidMix    *self,
                                                            LrgGpuBuffer *u,
                                                            LrgGpuBuffer *blend,
                                                            gfloat        dt);
/* 4 floats a particle; and 4 a node, the shares of the phases.  NULL while
 * there is one phase. */
G_GNUC_INTERNAL LrgGpuBuffer * _lrg_liquid_mix_get_drift_buffer (LiquidMix *self);
G_GNUC_INTERNAL LrgGpuBuffer * _lrg_liquid_mix_get_part_buffer  (LiquidMix *self);
/* 8 floats a particle, or NULL. */
G_GNUC_INTERNAL LrgGpuBuffer * _lrg_liquid_mix_get_load_buffer  (LiquidMix *self);
/* The tension of each phase against air. */
G_GNUC_INTERNAL void           _lrg_liquid_mix_get_tensions     (LiquidMix *self,
                                                                 gfloat    *out);
/* All particles on the card are to be as their liquid is, at the next step. */
G_GNUC_INTERNAL void           _lrg_liquid_mix_fill             (LiquidMix *self);

/* The load of a slot: shares of the liquids, matter in kg/m3, and the
 * temperature in kelvin.  On the card fetch() reads them first and waits. */
G_GNUC_INTERNAL gboolean       _lrg_liquid_mix_fetch       (LiquidMix    *self,
                                                            LrgGpuBuffer *particles,
                                                            guint         slots);
G_GNUC_INTERNAL void           _lrg_liquid_mix_get_load    (LiquidMix *self,
                                                            guint      slot,
                                                            gfloat    *out);
/* Its warmth as it is kept: degrees Celsius with the heat of melting. */
G_GNUC_INTERNAL gfloat         _lrg_liquid_mix_get_warmth  (LiquidMix *self,
                                                            guint      slot);
/* Heat of a load in J/m3, counted from 0 degrees Celsius as liquid. */
G_GNUC_INTERNAL gdouble        _lrg_liquid_mix_get_heat    (LiquidMix *self,
                                                            guint      slot);

/* What a blend of such shares and matter takes from light, 1/m, and its deep
 * colour. */
G_GNUC_INTERNAL void           _lrg_liquid_mix_get_look    (LiquidMix    *self,
                                                            const gfloat *load,
                                                            gfloat       *out_absorption,
                                                            gfloat       *out_color);
G_END_DECLS
