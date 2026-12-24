/* lrg-liquid-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the liquid components of one world share.  Not installed.
 */

#pragma once

#include "lrg-buoyancy.h"
#include "lrg-liquid-particles.h"
#include "lrg-liquid-renderer.h"

G_BEGIN_DECLS

/* One LrgBuoyancy for a physics world, however many components want bodies to
 * float in it: two would lift them twice. */
typedef struct
{
	guint             users;
	LrgDynamicsWorld *physics;     /* kept by @buoyancy */
	LrgBuoyancy      *buoyancy;
	GHashTable       *basins;      /* LrgWaterComponent -> LrgLiquidBasin */
} LrgLiquidFloating;

G_GNUC_INTERNAL LrgLiquidFloating * _lrg_liquid_floating_join  (LrgDynamicsWorld  *physics);
G_GNUC_INTERNAL void                _lrg_liquid_floating_leave (LrgLiquidFloating *self);

/* lrg_liquid_particles_set_snapshot() for what changed between two corners. */
/* Also makes the particles and shaders of a component, behind a loading screen. */
G_GNUC_INTERNAL void                _lrg_liquid_particles_component_prepare (LrgLiquidParticlesComponent *self);
G_GNUC_INTERNAL void                _lrg_liquid_particles_prepare     (LrgLiquidParticles *self);
/* 0: the card keeps up; up to 3: it saves rounds and steps. */
G_GNUC_INTERNAL guint               _lrg_liquid_particles_get_strain  (LrgLiquidParticles *self);
G_GNUC_INTERNAL void                _lrg_liquid_particles_set_offline (LrgLiquidParticles *self,
                                                                       gboolean            offline);
G_GNUC_INTERNAL void                _lrg_liquid_particles_change_walls (LrgLiquidParticles *self,
                                                                        LrgAirSnapshot     *snapshot,
                                                                        const gfloat       *min,
                                                                        const gfloat       *max);

/* Lets @buoyancy leave a field out, and let go of the bodies in it, while @func
 * says FALSE. */
G_GNUC_INTERNAL void                _lrg_buoyancy_ask_field    (LrgBuoyancy    *buoyancy,
                                                                LrgLiquidField *field,
                                                                GSourceFunc     func,
                                                                gpointer        user_data);
/* The highest liquid at a point, of all fields that are there. */
G_GNUC_INTERNAL gboolean            _lrg_buoyancy_sample       (LrgBuoyancy     *buoyancy,
                                                                const gfloat    *point,
                                                                LrgLiquidSample *out);
G_GNUC_INTERNAL void                _lrg_liquid_basin_set_depth (LrgLiquidBasin *basin,
                                                                 gfloat          depth);

G_END_DECLS
