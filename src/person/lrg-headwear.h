/* lrg-headwear.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hats, caps, helmets, crowns, headbands, hoods, glasses, headphones: a mesh that is made for
 * one head and fitted to any other, with what it is made of and how firmly it sits.
 * docs/modules/person/headwear.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

#define LRG_TYPE_HEADWEAR (lrg_headwear_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHeadwear, lrg_headwear, LRG, HEADWEAR, GObject)

/**
 * LrgHeadBlow:
 * @force: N, the most that pressed on the head
 * @acceleration: m/s2 of the head at that moment, without what the neck holds
 * @time: s that it took, about
 * @speed: m/s the head had after it
 * @taken: J that what is worn took
 * @pressed: m by which that was pressed together
 * @is_through: it was pressed flat, and the rest of the blow came through as on a bare head
 * @dazes: 0 .. 1: how likely somebody loses consciousness
 *
 * A blow on a head.
 *
 * Since: 0.40
 */
typedef struct
{
	gdouble  force;
	gdouble  acceleration;
	gdouble  time;
	gdouble  speed;
	gdouble  taken;
	gdouble  pressed;
	gboolean is_through;
	gdouble  dazes;
} LrgHeadBlow;

/**
 * lrg_headwear_new:
 *
 * Returns: (transfer full): something to wear, without a mesh yet
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgHeadwear * lrg_headwear_new (void);

/**
 * lrg_headwear_new_from_file:
 * @path: (type filename): a file with a list of them (`type: headwear-list`)
 * @name: (nullable): which one; %NULL for the first
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): that one
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgHeadwear * lrg_headwear_new_from_file (const gchar  *path,
                                          const gchar  *name,
                                          GError      **error);

/**
 * lrg_headwear_new_for_name:
 * @name: `hat:cap` for one of the engine, `FILE#NAME` for one of a file
 * @folder: (nullable) (type filename): where names of files begin
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): that one
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgHeadwear * lrg_headwear_new_for_name (const gchar  *name,
                                         const gchar  *folder,
                                         GError      **error);

/**
 * lrg_headwear_list_presets:
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of those of the engine
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_headwear_list_presets (void);

/**
 * lrg_headwear_build_mesh:
 * @self: an #LrgHeadwear
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): its mesh, on the head it was made for
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_headwear_build_mesh (LrgHeadwear  *self,
                                       GError      **error);

/**
 * lrg_headwear_fit:
 * @self: an #LrgHeadwear
 * @head: the head that is to wear it, which looks along x
 * @spare: m of room on all sides, for much hair or a loose fit
 * @tilt: (nullable) (array fixed-size=3): degrees it is turned about x, y and z
 * @place: (nullable) (array fixed-size=3): m it is moved
 * @matrix: (out caller-allocates) (array fixed-size=16): what its mesh is moved with
 * @error: (nullable): return location for a #GError
 *
 * Makes it as long and as wide as that head needs it.
 *
 * Returns: %FALSE for what is no head
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_headwear_fit (LrgHeadwear        *self,
                           const LrgMeshData  *head,
                           gfloat              spare,
                           const gfloat       *tilt,
                           const gfloat       *place,
                           gfloat             *matrix,
                           GError            **error);

/**
 * lrg_headwear_get_mass:
 * @self: an #LrgHeadwear
 *
 * Returns: kg: #LrgHeadwear:mass, or what its layers weigh over half of its surface
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_headwear_get_mass (LrgHeadwear *self);

/**
 * lrg_headwear_get_hold:
 * @self: an #LrgHeadwear
 *
 * Returns: N at which it begins to slide off: its fit, its weight and its strap
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_headwear_get_hold (LrgHeadwear *self);

/**
 * lrg_headwear_get_pull:
 * @self: an #LrgHeadwear
 * @speed: m/s of the wind
 *
 * Returns: N with which wind lifts and drags it: half of density times speed squared, times
 *   its #LrgHeadwear:sail
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_headwear_get_pull (LrgHeadwear *self,
                               gdouble      speed);

/**
 * lrg_headwear_take_blow:
 * @self: (nullable): what is worn, %NULL for a bare head
 * @mass: kg of what strikes; a hard thing
 * @speed: m/s
 * @radius: m, how round it is there
 * @blow: (out caller-allocates): what the head got
 *
 * How a blow on a head goes.  A bare one is a spring of scalp and bone.  Under a helmet its
 * shell spreads the blow and its soft layer is crushed at the strength of its material, so
 * the head gets the same momentum by a smaller force over a longer time, until the layer is
 * pressed flat.  The constants are in the docs, with those that are guesses.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_headwear_take_blow (LrgHeadwear *self,
                             gdouble      mass,
                             gdouble      speed,
                             gdouble      radius,
                             LrgHeadBlow *blow);

G_END_DECLS
