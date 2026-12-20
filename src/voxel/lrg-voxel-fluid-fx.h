/* lrg-voxel-fluid-fx.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelFluidFx - splash spray and surface ripples for voxel fluids
 * (0.28). It turns the places where fluid moves (the emitters the mesher
 * finds: a waterfall's foot, a running surface) and the splashes a game
 * asks for (something falling in) into droplets that fly, fall and die
 * where they land, and rings that spread and fade on the surface. Purely
 * visual and client-side: nothing here changes the world.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-voxel-world.h"
#include "lrg-voxel-renderer.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_FLUID_FX (lrg_voxel_fluid_fx_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelFluidFx, lrg_voxel_fluid_fx, LRG, VOXEL_FLUID_FX, GObject)

/**
 * lrg_voxel_fluid_fx_new:
 * @world: (not nullable): the world the effects live in (its registry
 *   gives the fluids' colours and which blocks stop a droplet)
 *
 * Creates the effects with nothing in flight, ambient emitters on, a
 * range of 32 voxels, room for 2048 droplets and 256 rings, and seed 1.
 *
 * Returns: (transfer full): a new #LrgVoxelFluidFx
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelFluidFx *
lrg_voxel_fluid_fx_new (LrgVoxelWorld *world);

/**
 * lrg_voxel_fluid_fx_get_world:
 * @self: an #LrgVoxelFluidFx
 *
 * Returns: (transfer none): the world
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_voxel_fluid_fx_get_world (LrgVoxelFluidFx *self);

/**
 * lrg_voxel_fluid_fx_set_seed:
 * @self: an #LrgVoxelFluidFx
 * @seed: the random seed
 *
 * Restarts the random numbers that place and launch every droplet and
 * ring, so the same calls make the same effects.
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_fx_set_seed (LrgVoxelFluidFx *self,
                             guint64          seed);

/**
 * lrg_voxel_fluid_fx_set_max_particles:
 * @self: an #LrgVoxelFluidFx
 * @max: the most droplets in flight (0 turns spray off)
 *
 * Caps the droplets; new ones are dropped while the cap is reached.
 * Droplets already in flight above a lowered cap fly on.
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_fx_set_max_particles (LrgVoxelFluidFx *self,
                                      guint            max);

/**
 * lrg_voxel_fluid_fx_get_max_particles:
 * @self: an #LrgVoxelFluidFx
 *
 * Returns: the droplet cap
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_fluid_fx_get_max_particles (LrgVoxelFluidFx *self);

/**
 * lrg_voxel_fluid_fx_set_max_ripples:
 * @self: an #LrgVoxelFluidFx
 * @max: the most rings at once (0 turns ripples off)
 *
 * Caps the rings, as lrg_voxel_fluid_fx_set_max_particles() does the
 * droplets.
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_fx_set_max_ripples (LrgVoxelFluidFx *self,
                                    guint            max);

/**
 * lrg_voxel_fluid_fx_get_max_ripples:
 * @self: an #LrgVoxelFluidFx
 *
 * Returns: the ring cap
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_fluid_fx_get_max_ripples (LrgVoxelFluidFx *self);

/**
 * lrg_voxel_fluid_fx_set_range:
 * @self: an #LrgVoxelFluidFx
 * @range: how far from the eye (in voxels, > 0) ambient emitters play
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_fx_set_range (LrgVoxelFluidFx *self,
                              gdouble          range);

/**
 * lrg_voxel_fluid_fx_get_range:
 * @self: an #LrgVoxelFluidFx
 *
 * Returns: the ambient range in voxels
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_voxel_fluid_fx_get_range (LrgVoxelFluidFx *self);

/**
 * lrg_voxel_fluid_fx_set_ambient:
 * @self: an #LrgVoxelFluidFx
 * @ambient: whether the renderer's emitters play by themselves
 *
 * With ambient emitters on, lrg_voxel_fluid_fx_update() reads the fluid
 * emitters near the eye from the renderer (lrg_voxel_renderer_collect_fluid_emitters(),
 * a few times a second) and plays them: spray and rings at the foot of
 * every waterfall, rings drifting down running surfaces. Off, only
 * lrg_voxel_fluid_fx_splash() and lrg_voxel_fluid_fx_ripple() make
 * anything.
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_fx_set_ambient (LrgVoxelFluidFx *self,
                                gboolean         ambient);

/**
 * lrg_voxel_fluid_fx_get_ambient:
 * @self: an #LrgVoxelFluidFx
 *
 * Returns: whether ambient emitters play
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_fluid_fx_get_ambient (LrgVoxelFluidFx *self);

/**
 * lrg_voxel_fluid_fx_set_daylight:
 * @self: an #LrgVoxelFluidFx
 * @daylight: how bright the sky is (0 night .. 1 noon)
 *
 * Droplets and rings are shaded by the light of their cell: its block
 * light, or its sky light times @daylight, whichever is brighter. Fluids
 * that glow (an emission above 0, like lava) are drawn at full
 * brightness.
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_fx_set_daylight (LrgVoxelFluidFx *self,
                                 gfloat           daylight);

/**
 * lrg_voxel_fluid_fx_get_daylight:
 * @self: an #LrgVoxelFluidFx
 *
 * Returns: the daylight factor
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_fluid_fx_get_daylight (LrgVoxelFluidFx *self);

/**
 * lrg_voxel_fluid_fx_splash:
 * @self: an #LrgVoxelFluidFx
 * @x: voxel-space X of the point
 * @y: voxel-space Y of the surface struck
 * @z: voxel-space Z of the point
 * @block: the fluid (its colour); %LRG_VOXEL_AIR reads the fluid under
 *   the point
 * @strength: how hard (0 .. 4: 1 is a person jumping in)
 *
 * A burst of spray, and a ring when the point is on a fluid's surface:
 * something fell in, or broke out.
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_fx_splash (LrgVoxelFluidFx *self,
                           gdouble          x,
                           gdouble          y,
                           gdouble          z,
                           guint16          block,
                           gfloat           strength);

/**
 * lrg_voxel_fluid_fx_ripple:
 * @self: an #LrgVoxelFluidFx
 * @x: voxel-space X of the centre
 * @y: voxel-space Y of the surface
 * @z: voxel-space Z of the centre
 * @block: the fluid (its colour); %LRG_VOXEL_AIR reads the fluid under
 *   the point
 * @size: the ring's final radius in voxels (0.1 .. 4)
 *
 * One ring that spreads to @size and fades: a swimmer's wake, a drop
 * landing.
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_fx_ripple (LrgVoxelFluidFx *self,
                           gdouble          x,
                           gdouble          y,
                           gdouble          z,
                           guint16          block,
                           gfloat           size);

/**
 * lrg_voxel_fluid_fx_update:
 * @self: an #LrgVoxelFluidFx
 * @dt: seconds since the last update (0 holds everything still: a
 *   paused game; longer steps are cut to 0.1)
 * @renderer: (nullable): where ambient emitters come from
 * @eye_x: voxel-space X of the eye
 * @eye_y: voxel-space Y of the eye
 * @eye_z: voxel-space Z of the eye
 *
 * Moves the droplets (gravity and drag; one dies when it enters a solid
 * block or sinks under a fluid's surface, sometimes leaving a small ring;
 * falling columns let it through),
 * spreads and fades the rings, and plays the ambient emitters within
 * range of the eye.
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_fx_update (LrgVoxelFluidFx  *self,
                           gfloat            dt,
                           LrgVoxelRenderer *renderer,
                           gdouble           eye_x,
                           gdouble           eye_y,
                           gdouble           eye_z);

/**
 * lrg_voxel_fluid_fx_draw:
 * @self: an #LrgVoxelFluidFx
 * @renderer: (nullable): the renderer whose origin the world is drawn
 *   around (camera-relative rendering); %NULL draws around (0, 0, 0)
 *
 * Draws the rings (flat on the surface) and the droplets (facing the
 * camera), blended and without writing depth. Call it inside the 3D
 * mode, after the world's transparent pass so rings show on the water.
 * Needs a window; it does nothing while nothing is in flight. It leaves
 * backface culling and depth writes on (rlgl's defaults) and texture 0
 * bound. Its two textures are made on the first draw in the current GL
 * context: free the effects before that window closes, and make new
 * effects for a new window.
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_fx_draw (LrgVoxelFluidFx  *self,
                         LrgVoxelRenderer *renderer);

/**
 * lrg_voxel_fluid_fx_clear:
 * @self: an #LrgVoxelFluidFx
 *
 * Removes every droplet and ring and forgets the ambient emitters (a new
 * world, a teleport).
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_fx_clear (LrgVoxelFluidFx *self);

/**
 * lrg_voxel_fluid_fx_get_particle_count:
 * @self: an #LrgVoxelFluidFx
 *
 * Returns: the droplets in flight
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_fluid_fx_get_particle_count (LrgVoxelFluidFx *self);

/**
 * lrg_voxel_fluid_fx_get_ripple_count:
 * @self: an #LrgVoxelFluidFx
 *
 * Returns: the rings showing
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_fluid_fx_get_ripple_count (LrgVoxelFluidFx *self);

/**
 * lrg_voxel_fluid_fx_get_emitter_count:
 * @self: an #LrgVoxelFluidFx
 *
 * Returns: the ambient emitters in range at the last refresh
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_fluid_fx_get_emitter_count (LrgVoxelFluidFx *self);

/**
 * lrg_voxel_fluid_fx_get_particle:
 * @self: an #LrgVoxelFluidFx
 * @index: which droplet (below lrg_voxel_fluid_fx_get_particle_count())
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional):
 *   its voxel-space position
 * @out_velocity: (out caller-allocates) (array fixed-size=3) (optional):
 *   its velocity in voxels per second
 *
 * Reads one droplet (for tests and debugging overlays).
 *
 * Returns: whether @index names a droplet
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_fluid_fx_get_particle (LrgVoxelFluidFx *self,
                                 guint            index,
                                 gdouble         *out_position,
                                 gfloat          *out_velocity);

/**
 * lrg_voxel_fluid_fx_get_ripple:
 * @self: an #LrgVoxelFluidFx
 * @index: which ring (below lrg_voxel_fluid_fx_get_ripple_count())
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional):
 *   its voxel-space centre
 * @out_radius: (out) (optional): its radius now, in voxels
 * @out_alpha: (out) (optional): its opacity now (0 .. 1)
 *
 * Reads one ring (for tests and debugging overlays).
 *
 * Returns: whether @index names a ring
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_fluid_fx_get_ripple (LrgVoxelFluidFx *self,
                               guint            index,
                               gdouble         *out_position,
                               gfloat          *out_radius,
                               gfloat          *out_alpha);

G_END_DECLS
