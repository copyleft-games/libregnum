/* lrg-voxel-fluid-types.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The fluid cell state (amount, flow, source packed into 16 bits) and
 * #LrgVoxelFluidParams. Layout of a fluid cell's state:
 *
 *   bits  0-11  amount in millibuckets; 0 stands for a full cell (1000),
 *               so generated still water needs no state layer
 *   bits 12-14  LrgVoxelFluidFlow (0 at rest)
 *   bit     15  source: refilled to full after every step
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>

#include "lrg-voxel-fluid-types.h"
#include "lrg-voxel-types.h"
#include "../lrg-log.h"

#define AMOUNT_MASK  (0x0fffu)
#define FLOW_SHIFT   (12)
#define FLOW_MASK    (0x7u)
#define SOURCE_BIT   (0x8000u)

GType
lrg_voxel_fluid_flow_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_VOXEL_FLUID_FLOW_NONE, "LRG_VOXEL_FLUID_FLOW_NONE", "none" },
			{ LRG_VOXEL_FLUID_FLOW_POS_X, "LRG_VOXEL_FLUID_FLOW_POS_X", "pos-x" },
			{ LRG_VOXEL_FLUID_FLOW_NEG_X, "LRG_VOXEL_FLUID_FLOW_NEG_X", "neg-x" },
			{ LRG_VOXEL_FLUID_FLOW_POS_Z, "LRG_VOXEL_FLUID_FLOW_POS_Z", "pos-z" },
			{ LRG_VOXEL_FLUID_FLOW_NEG_Z, "LRG_VOXEL_FLUID_FLOW_NEG_Z", "neg-z" },
			{ LRG_VOXEL_FLUID_FLOW_DOWN, "LRG_VOXEL_FLUID_FLOW_DOWN", "down" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgVoxelFluidFlow", values);

		g_once_init_leave (&type_id, t);
	}
	return type_id;
}

GType
lrg_voxel_fluid_emitter_kind_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_VOXEL_FLUID_EMITTER_SPLASH, "LRG_VOXEL_FLUID_EMITTER_SPLASH", "splash" },
			{ LRG_VOXEL_FLUID_EMITTER_IMPACT, "LRG_VOXEL_FLUID_EMITTER_IMPACT", "impact" },
			{ LRG_VOXEL_FLUID_EMITTER_FLOW, "LRG_VOXEL_FLUID_EMITTER_FLOW", "flow" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgVoxelFluidEmitterKind", values);

		g_once_init_leave (&type_id, t);
	}
	return type_id;
}

/* ==========================================================================
 * Emitters (0.28): plain values, copied with memdup
 * ========================================================================== */

G_DEFINE_BOXED_TYPE (LrgVoxelFluidEmitter, lrg_voxel_fluid_emitter, lrg_voxel_fluid_emitter_copy,
                     lrg_voxel_fluid_emitter_free)

LrgVoxelFluidEmitter *
lrg_voxel_fluid_emitter_copy (const LrgVoxelFluidEmitter *emitter)
{
	g_return_val_if_fail (emitter != NULL, NULL);

	return (LrgVoxelFluidEmitter *) g_memdup2 (emitter, sizeof (LrgVoxelFluidEmitter));
}

void
lrg_voxel_fluid_emitter_free (LrgVoxelFluidEmitter *emitter)
{
	g_free (emitter);
}

/* ==========================================================================
 * Cell state
 * ========================================================================== */

guint
lrg_voxel_fluid_state_get_amount (guint16 state)
{
	guint a = (guint) state & AMOUNT_MASK;

	return (a == 0) ? LRG_VOXEL_FLUID_FULL : a;
}

LrgVoxelFluidFlow
lrg_voxel_fluid_state_get_flow (guint16 state)
{
	guint f = ((guint) state >> FLOW_SHIFT) & FLOW_MASK;

	return (f <= LRG_VOXEL_FLUID_FLOW_DOWN) ? (LrgVoxelFluidFlow) f : LRG_VOXEL_FLUID_FLOW_NONE;
}

gboolean
lrg_voxel_fluid_state_is_source (guint16 state)
{
	return ((guint) state & SOURCE_BIT) != 0;
}

guint16
lrg_voxel_fluid_state_new (guint             amount,
                           LrgVoxelFluidFlow flow,
                           gboolean          source)
{
	guint s;

	amount = CLAMP (amount, 1u, (guint) LRG_VOXEL_FLUID_MAX_AMOUNT);
	if ((guint) flow > LRG_VOXEL_FLUID_FLOW_DOWN)
		flow = LRG_VOXEL_FLUID_FLOW_NONE;
	/* a full cell stores 0, so still full water is state 0 */
	s = (amount == LRG_VOXEL_FLUID_FULL) ? 0u : amount;
	s |= ((guint) flow & FLOW_MASK) << FLOW_SHIFT;
	if (source)
		s |= SOURCE_BIT;
	return (guint16) s;
}

gdouble
lrg_voxel_fluid_state_get_level (guint16 state)
{
	guint a;

	if (lrg_voxel_fluid_state_get_flow (state) == LRG_VOXEL_FLUID_FLOW_DOWN)
		return 1.0;
	a = lrg_voxel_fluid_state_get_amount (state);
	return (a >= LRG_VOXEL_FLUID_FULL) ? 1.0 : (gdouble) a / (gdouble) LRG_VOXEL_FLUID_FULL;
}

/* ==========================================================================
 * LrgVoxelFluidParams
 * ========================================================================== */

G_DEFINE_BOXED_TYPE (LrgVoxelFluidParams, lrg_voxel_fluid_params, lrg_voxel_fluid_params_copy,
                     lrg_voxel_fluid_params_free)

LrgVoxelFluidParams *
lrg_voxel_fluid_params_new (void)
{
	LrgVoxelFluidParams *p = g_new0 (LrgVoxelFluidParams, 1);

	lrg_voxel_fluid_params_init (p);
	return p;
}

void
lrg_voxel_fluid_params_init (LrgVoxelFluidParams *params)
{
	g_return_if_fail (params != NULL);

	params->density = 1000.0;
	params->viscosity = 1.0;
	params->min_level = 12;
	params->evaporation = 1;
	params->momentum = 0.35;
	params->interval = 1;
	params->current = 1.6;
}

LrgVoxelFluidParams *
lrg_voxel_fluid_params_copy (const LrgVoxelFluidParams *params)
{
	g_return_val_if_fail (params != NULL, NULL);

	return g_memdup2 (params, sizeof (*params));
}

void
lrg_voxel_fluid_params_free (LrgVoxelFluidParams *params)
{
	g_free (params);
}

gboolean
lrg_voxel_fluid_params_validate (const LrgVoxelFluidParams  *params,
                                 GError                    **error)
{
	g_return_val_if_fail (params != NULL, FALSE);

	if (!isfinite (params->density) || params->density <= 0.0)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		             "fluid density must be above 0 (got %g)", params->density);
		return FALSE;
	}
	if (!isfinite (params->viscosity) || params->viscosity <= 0.0 || params->viscosity > 1.0)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		             "fluid viscosity must be in (0, 1] (got %g)", params->viscosity);
		return FALSE;
	}
	if (params->min_level > LRG_VOXEL_FLUID_FULL || params->evaporation > LRG_VOXEL_FLUID_FULL)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		             "fluid min level and evaporation must be at most %d", LRG_VOXEL_FLUID_FULL);
		return FALSE;
	}
	if (!isfinite (params->momentum) || params->momentum < 0.0 || params->momentum > 1.0)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		             "fluid momentum must be in [0, 1] (got %g)", params->momentum);
		return FALSE;
	}
	if (params->interval < 1 || params->interval > 1000)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		             "fluid interval must be 1 .. 1000 (got %u)", params->interval);
		return FALSE;
	}
	if (!isfinite (params->current) || params->current < 0.0)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		             "fluid current must be at least 0 (got %g)", params->current);
		return FALSE;
	}
	return TRUE;
}
