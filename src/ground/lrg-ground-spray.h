/* lrg-ground-spray.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What wheels and tools throw up: clods, stones, drops of mud and dust.  Only to be seen: it
 * weighs nothing and the ground does not get it back.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "lrg-ground-renderer.h"

G_BEGIN_DECLS

#define LRG_TYPE_GROUND_SPRAY (lrg_ground_spray_get_type ())

/**
 * LrgGroundSpray:
 *
 * Lumps and dust of the soils of an #LrgGround, in the looks that its #LrgGroundRenderer
 * has for them.  Implements #LrgPrewarmable.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroundSpray, lrg_ground_spray, LRG, GROUND_SPRAY, GObject)

/**
 * lrg_ground_spray_new:
 * @renderer: whose ground and whose looks
 *
 * Has room for 3000 lumps.  Needs no window.
 *
 * Returns: (transfer full): it, with nothing in the air
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundSpray * lrg_ground_spray_new (LrgGroundRenderer *renderer);

/**
 * lrg_ground_spray_set_room:
 * @self: an #LrgGroundSpray
 * @lumps: how many there are at most, 0 to 20000; the oldest go first
 * @puffs: how many puffs of dust of each soil, 0 to 2000; 300 at first
 *
 * Takes away all that there is.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_spray_set_room (LrgGroundSpray *self,
                                guint           lumps,
                                guint           puffs);

/**
 * lrg_ground_spray_set_seed:
 * @self: an #LrgGroundSpray
 * @seed: where its chances begin
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_spray_set_seed (LrgGroundSpray *self,
                                guint64         seed);

/**
 * lrg_ground_spray_set_wind:
 * @self: an #LrgGroundSpray
 * @wind: (array fixed-size=3): m/s, which takes the dust with it
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_spray_set_wind (LrgGroundSpray *self,
                                const gfloat   *wind);

/**
 * lrg_ground_spray_throw:
 * @self: an #LrgGroundSpray
 * @place: (array fixed-size=3): m, where it leaves the ground
 * @velocity: (array fixed-size=3): m/s; each lump gets a little more or less of it
 * @mass: kg
 * @soil: which soil of the ground
 *
 * Throws some.  What is too little for a lump waits until there is enough.  For a wheel
 * @mass is the `thrown' of its #LrgGroundTrack.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_spray_throw (LrgGroundSpray *self,
                             const gdouble  *place,
                             const gdouble  *velocity,
                             gdouble         mass,
                             guint           soil);

/**
 * lrg_ground_spray_step:
 * @self: an #LrgGroundSpray
 * @seconds: how long, at most 0.1
 *
 * Lets it fly and fall.  Lumps stay where they come down.  Only reads the ground.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_spray_step (LrgGroundSpray *self,
                            gdouble         seconds);

/**
 * lrg_ground_spray_clear:
 * @self: an #LrgGroundSpray
 *
 * Takes away all lumps and all dust.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_spray_clear (LrgGroundSpray *self);

/**
 * lrg_ground_spray_count:
 * @self: an #LrgGroundSpray
 * @out_flying: (out) (optional): lumps in the air
 * @out_lying: (out) (optional): lumps on the ground
 * @out_puffs: (out) (optional): puffs of dust
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_spray_count (LrgGroundSpray *self,
                             guint          *out_flying,
                             guint          *out_lying,
                             guint          *out_puffs);

/**
 * lrg_ground_spray_draw:
 * @self: an #LrgGroundSpray
 * @lights: what lights it, after lrg_light_set_apply()
 *
 * Draws the lumps and then the dust, with the matrices that rlgl has.  After all that is
 * not to be seen through; dust fades where it meets something.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_spray_draw (LrgGroundSpray *self,
                            LrgLightSet    *lights);

/**
 * lrg_ground_spray_draw_depth:
 * @self: an #LrgGroundSpray
 * @shadows: (nullable): as for lrg_ground_renderer_draw_depth()
 *
 * Draws the lumps for a shadow map.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_spray_draw_depth (LrgGroundSpray    *self,
                                  LrgShadowRenderer *shadows);

/**
 * lrg_ground_spray_release_gpu:
 * @self: an #LrgGroundSpray
 *
 * Gives back all that it has on the graphics chip, before the window closes.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_spray_release_gpu (LrgGroundSpray *self);

G_END_DECLS
