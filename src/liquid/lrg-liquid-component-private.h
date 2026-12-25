/* lrg-liquid-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the liquid components of one world share.  Not installed.
 */

#pragma once

#include "../graphics/lrg-water-surface.h"
#include "../ecs/lrg-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-buoyancy.h"
#include "lrg-liquid-particles.h"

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

/* Draws a surface that is where it is, after what is solid. */
G_GNUC_INTERNAL void                _lrg_liquid_collect_surface (LrgComponent    *component,
                                                                 LrgEntity3D     *entity,
                                                                 LrgWaterSurface *surface,
                                                                 gfloat           time,
                                                                 LrgRenderList   *list);

/* lrg_liquid_particles_set_snapshot() for what changed between two corners. */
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
