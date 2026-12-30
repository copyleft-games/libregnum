/* lrg-world3d-renderer-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the film renderer needs of LrgWorld3DRenderer.  Internal.
 */

#pragma once

#include "lrg-world3d-renderer.h"
#include "components/lrg-skinned-model-component.h"
#include "../graphics/lrg-ray-scene-private.h"

G_BEGIN_DECLS

/*
 * _lrg_world3d_renderer_set_sampling:
 * While on, the views drawn are samples of pictures somebody else averages
 * and exposes: no history between them, no camera shot, lens, shutter or
 * change of the exposure, and the game's own history stays as it is.
 * @plain: the scene is drawn into the target itself, for its depth, without
 * anything done to the picture.
 */
G_GNUC_INTERNAL
void _lrg_world3d_renderer_set_sampling (LrgWorld3DRenderer *self,
                                         gboolean            sampling,
                                         gboolean            plain);

/*
 * _lrg_render_list_set_keep:
 * From the next lrg_world3d_collect_render() on, what is nearer than
 * @distance to the eye is in @self though it is out of sight, in no category:
 * mirrors show it.  0 leaves it out, as ever.
 */
G_GNUC_INTERNAL
void _lrg_render_list_set_keep (LrgRenderList *self,
                                gfloat         distance);

/* Whether @item is in sight itself: lrg_render_list_accepts() also takes what
 * only mirrors and shadows show. */
G_GNUC_INTERNAL
gboolean _lrg_render_list_sees (LrgRenderList       *self,
                                const LrgRenderItem *item);

/* Every item, whatever its category; see lrg_render_list_get_total_items(). */
G_GNUC_INTERNAL
const LrgRenderItem * _lrg_render_list_peek_item (LrgRenderList *self,
                                                  guint          index);

/* Several components may share one skinned mesh: gives it @component's pose. */
G_GNUC_INTERNAL
void _lrg_skinned_model_component_pose_mesh (LrgSkinnedModelComponent *component);

/*
 * A simpler @model with the same bones, which rays meet in the place of
 * @self's own, with a material (nullable) for each of its meshes.  NULL: rays
 * meet its own.
 */
G_GNUC_INTERNAL
void _lrg_skinned_model_component_set_stand_in (LrgSkinnedModelComponent *self,
                                                GrlModel                 *model,
                                                GPtrArray                *materials);
G_GNUC_INTERNAL
GrlModel * _lrg_skinned_model_component_get_stand_in (LrgSkinnedModelComponent  *self,
                                                      GPtrArray                **out_materials);

/* The vertices and normals of mesh @mesh_index of @model were changed at rest, on the
 * processor: the next pose goes by them. */
G_GNUC_INTERNAL
void _lrg_skinned_model_component_mesh_changed (LrgSkinnedModelComponent *self,
                                                GrlModel                 *model,
                                                gint                      mesh_index);

/* While the graphics card poses @self: the vertices and normals of @mesh (a
 * raylib Mesh) in that pose.  FALSE when nothing was written. */
G_GNUC_INTERNAL
gboolean _lrg_skinned_model_component_pose_on_cpu (LrgSkinnedModelComponent *self,
                                                   gconstpointer             mesh,
                                                   gfloat                   *positions,
                                                   gfloat                   *normals);

/* Rain on the glass of @entity is drawn by a component of its own: the renderer puts none on
 * it while @dry. */
G_GNUC_INTERNAL
void _lrg_world3d_renderer_set_dry (LrgEntity3D *entity,
                                    gboolean     dry);

/* What the rays of the last frame could hit; FALSE without ray tracing. */
G_GNUC_INTERNAL
gboolean _lrg_world3d_renderer_get_ray_stats (LrgWorld3DRenderer *self,
                                              LrgRaySceneStats   *out);

G_END_DECLS
