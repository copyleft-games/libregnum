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
/* Whether @point is in a place with walls that keep the liquids of the fields out,
 * and what is in it instead: nothing when @out has its surface at its floor.
 * @body: who asks, G_MAXUINT for nobody. */
typedef gboolean (*LrgBuoyancyInsideFunc) (guint            body,
                                           const gfloat    *point,
                                           LrgLiquidSample *out,
                                           gpointer         user_data);
G_GNUC_INTERNAL void                _lrg_buoyancy_set_inside_func (LrgBuoyancy           *buoyancy,
                                                                   LrgBuoyancyInsideFunc  func,
                                                                   gpointer               data);
/* The highest liquid at a point, of all fields that are there; that of a ship for a
 * point in one.  And without looking for ships. */
G_GNUC_INTERNAL gboolean            _lrg_buoyancy_sample       (LrgBuoyancy     *buoyancy,
                                                                const gfloat    *point,
                                                                LrgLiquidSample *out);
G_GNUC_INTERNAL gboolean            _lrg_buoyancy_sample_sea   (LrgBuoyancy     *buoyancy,
                                                                const gfloat    *point,
                                                                LrgLiquidSample *out);
G_GNUC_INTERNAL void                _lrg_liquid_basin_set_depth (LrgLiquidBasin *basin,
                                                                 gfloat          depth);

G_END_DECLS
