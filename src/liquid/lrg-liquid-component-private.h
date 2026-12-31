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
/* What bodies of @physics float by; NULL in a world without a liquid. */
G_GNUC_INTERNAL LrgBuoyancy *       _lrg_liquid_floating_peek  (LrgDynamicsWorld  *physics);

/* Also makes the particles and shaders of a component, behind a loading screen. */
G_GNUC_INTERNAL void                _lrg_liquid_particles_component_prepare (LrgLiquidParticlesComponent *self);
G_GNUC_INTERNAL void                _lrg_liquid_particles_prepare     (LrgLiquidParticles *self);
/* What particles carry, on the card (8 floats each beside each slot), or read
 * for drawing: as lrg_liquid_particles_read_loads(), but the last number is
 * warmth as the card has it.  NULL when they carry nothing. */
G_GNUC_INTERNAL LrgGpuBuffer *      _lrg_liquid_particles_get_load_buffer (LrgLiquidParticles *self);
G_GNUC_INTERNAL gboolean            _lrg_liquid_particles_get_box (LrgLiquidParticles *self, gfloat *min, gfloat *max);
/* Whether somebody has said how it wets what is solid. */
G_GNUC_INTERNAL gboolean            _lrg_liquid_particles_get_clings (LrgLiquidParticles *self);
/* until the next lrg_liquid_particles_set_wetting() nothing clings */
G_GNUC_INTERNAL void                _lrg_liquid_particles_stop_clinging (LrgLiquidParticles *self);
G_GNUC_INTERNAL const gfloat *      _lrg_liquid_particles_read_raw_loads  (LrgLiquidParticles *self,
                                                                           guint              *out_n);
/* The mesh of a liquid with all it blends with. */
G_GNUC_INTERNAL LrgMeshData *       _lrg_liquid_particles_create_body    (LrgLiquidParticles *self,
                                                                           guint               liquid);
/* The hottest that it can be, by all that was said, K. */
G_GNUC_INTERNAL gfloat              _lrg_liquid_particles_get_hottest     (LrgLiquidParticles *self);

/* Draws a surface that is where it is, after what is solid. */
G_GNUC_INTERNAL void                _lrg_liquid_collect_surface (LrgComponent    *component,
                                                                 LrgEntity3D     *entity,
                                                                 LrgWaterSurface *surface,
                                                                 gfloat           time,
                                                                 LrgRenderList   *list);

/* lrg_liquid_particles_set_snapshot() for what changed between two corners. */
G_GNUC_INTERNAL void                _lrg_liquid_particles_set_offline (LrgLiquidParticles *self,
                                                                       gboolean            offline);
/* lrg_liquid_particles_set_snapshot() for what changed between two corners. */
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
/* Room that a body takes whose lift somebody else works out (a swimmer), m3 at @at:
 * the liquid makes way for it as for any other. */
G_GNUC_INTERNAL void                _lrg_buoyancy_tell_room    (LrgBuoyancy  *buoyancy,
                                                                guint         body,
                                                                const gfloat *at,
                                                                gfloat        radius,
                                                                gdouble       volume);
/* The highest liquid at a point, of all fields that are there; that of a ship for a
 * point in one.  And without looking for ships: @out_full says whether it stands up to a
 * ceiling there; then its surface is as high as what presses on it would lift it in a pipe
 * to the open, with the air that is shut in over it. */
G_GNUC_INTERNAL gboolean            _lrg_buoyancy_sample       (LrgBuoyancy     *buoyancy,
                                                                const gfloat    *point,
                                                                LrgLiquidSample *out);
G_GNUC_INTERNAL gboolean            _lrg_buoyancy_sample_sea   (LrgBuoyancy     *buoyancy,
                                                                const gfloat    *point,
                                                                LrgLiquidSample *out,
                                                                gboolean        *out_full);
/* N s given to the liquid that stands at @point, over a circle of @radius. */
G_GNUC_INTERNAL void                _lrg_buoyancy_push         (LrgBuoyancy     *buoyancy,
                                                                const gfloat    *point,
                                                                gfloat           radius,
                                                                const gfloat    *impulse);
G_GNUC_INTERNAL void                _lrg_liquid_basin_set_depth (LrgLiquidBasin *basin,
                                                                 gfloat          depth);

G_END_DECLS
