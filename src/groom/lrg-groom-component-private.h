/* lrg-groom-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * For the renderers inside the library that take meshes, not render items.
 * Not installed.
 */

#pragma once

#include "lrg-groom-component.h"

G_BEGIN_DECLS

/* One layer of the coat in the entity's space as it is now, bent by the
 * wind and the entity's motion, and the material it is drawn with (a new
 * reference, or NULL).  Works without a window.  NULL without a coat or for
 * a layer it does not have. */
G_GNUC_INTERNAL LrgMeshData * _lrg_groom_component_build_layer (LrgGroomComponent  *self,
                                                                guint               layer,
                                                                LrgGroomDetail      detail,
                                                                LrgMaterial       **out_material);

/* A number for the mesh lrg_groom_component_build_layer() would make in full
 * detail, never used for another one; 0 while it changes from frame to
 * frame (wind, motion) or may have changed. */
G_GNUC_INTERNAL guint64 _lrg_groom_component_get_layer_serial (LrgGroomComponent *self,
                                                               guint              layer);

/* The material of _lrg_groom_component_build_layer() alone. */
G_GNUC_INTERNAL LrgMaterial * _lrg_groom_component_get_layer_material (LrgGroomComponent *self,
                                                                       guint              layer,
                                                                       LrgGroomDetail     detail);

G_GNUC_INTERNAL guint64 _lrg_groom_coat_get_layer_serial (LrgGroomCoat *coat,
                                                          guint         layer);

/* The mean linear colour of the coat and, last, the share of the skin it
 * hides: how a skin stands in for its coat.  FALSE without a coat, or when
 * the skin has its colours already (#LrgGroomComponent:tint-skin). */
G_GNUC_INTERNAL gboolean _lrg_groom_component_get_tint (LrgGroomComponent *self,
                                                        gfloat            *out);
G_GNUC_INTERNAL void _lrg_groom_coat_get_tint (LrgGroomCoat *coat,
                                               gfloat       *out);

/* Draws the coat without one of its layers. */
G_GNUC_INTERNAL void _lrg_groom_component_leave_out (LrgGroomComponent *self,
                                                     guint              layer);

/* How the joints of the skin stand under the coat, in the frame in which @frame is its
 * entity, once a step: without it wet skin between the locks of a skin with joints keeps
 * its colour. */
G_GNUC_INTERNAL void _lrg_groom_component_bend_skin (LrgGroomComponent *self,
                                                     const gfloat      *pose,
                                                     guint              n_joints,
                                                     const gfloat      *frame);

/* Hair on an entity of its own belongs to @whose: their bodies are no obstacles to it. */
G_GNUC_INTERNAL void _lrg_groom_component_set_whose (LrgGroomComponent *self,
                                                     LrgEntity3D       *whose);

G_END_DECLS
