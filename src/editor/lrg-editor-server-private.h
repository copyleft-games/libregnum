/* lrg-editor-server-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Internal hooks between the IPC server and the files that add built-in
 * method groups to it.
 */

#pragma once

#include "lrg-editor-server.h"

G_BEGIN_DECLS

/* lrg-editor-server-tools.c: tilemap.* and timeline.* methods. */
G_GNUC_INTERNAL void editor_server_register_tools (LrgEditorServer *self);
G_GNUC_INTERNAL void editor_server_register_voxel_tools (LrgEditorServer *self);
/* lrg-editor-server-destruction.c: destruction.* methods (0.16). */
G_GNUC_INTERNAL void editor_server_register_destruction (LrgEditorServer *self);
/* lrg-editor-server-studio.c: job.*, mesh.*, groom.*, texture.*, backdrop.*,
 * sprite.bake and generate.*. */
G_GNUC_INTERNAL void editor_server_register_studio (LrgEditorServer *self);
/* lrg-editor-server-sculpt.c: sculpt.*, mesh.sculpt, mesh.boolean,
 * mesh.remesh, mesh.rig, mesh.paint and mesh.bake. */
G_GNUC_INTERNAL void editor_server_register_sculpt (LrgEditorServer *self);
/* lrg-editor-server-render.c: render.*. */
G_GNUC_INTERNAL void editor_server_register_render (LrgEditorServer *self);
/* lrg-editor-server-air.c: air.*. */
G_GNUC_INTERNAL void editor_server_register_air (LrgEditorServer *self);
/* lrg-editor-server-bench.c: substance.*. */
G_GNUC_INTERNAL void editor_server_register_bench (LrgEditorServer *self);
/* lrg-editor-server-pixel.c: pixel.*. */
G_GNUC_INTERNAL void editor_server_register_pixel (LrgEditorServer *self);

G_END_DECLS
