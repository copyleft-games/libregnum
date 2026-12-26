/* lrg-gpu-skin-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Skins the meshes of a model on the graphics card once a frame, into the
 * vertex buffers the model is drawn from.  Every pass after that (shadows,
 * prepass, velocity, colour) draws an ordinary mesh with any shader.  Not
 * installed.
 */

#pragma once

#include <glib.h>
#include <raylib.h>

G_BEGIN_DECLS

/* Bones a palette may have (3 vec4 each in one uniform block of 16 KiB). */
#define LRG_GPU_SKIN_MAX_BONES (256)

typedef struct _LrgGpuSkin LrgGpuSkin;

/* The resting shape of the meshes of @model that have bones, or NULL when
 * the context has no transform feedback or nothing can be skinned.  The
 * model must outlive every call but the free. */
G_GNUC_INTERNAL LrgGpuSkin * _lrg_gpu_skin_new (const Model *model);

/* Writes the pose into the vertex buffers of the model.  @palette: 16
 * floats per bone, column-major. */
G_GNUC_INTERNAL void _lrg_gpu_skin_run (LrgGpuSkin   *self,
                                        const gfloat *palette,
                                        guint         n_bones);

/* Another resting shape for one mesh of the model, whose vertices and normals have changed;
 * _lrg_gpu_skin_run() has to follow. */
G_GNUC_INTERNAL void _lrg_gpu_skin_change_rest (LrgGpuSkin *self,
                                                gint        mesh_index,
                                                const Mesh *mesh);

G_GNUC_INTERNAL void _lrg_gpu_skin_free (LrgGpuSkin *self);

G_END_DECLS
