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
G_GNUC_INTERNAL void editor_server_register_power (LrgEditorServer *self);
/* lrg-editor-server-life.c */
G_GNUC_INTERNAL void editor_server_register_life (LrgEditorServer *self);
/* lrg-editor-server-ground.c: ground.*. */
G_GNUC_INTERNAL void editor_server_register_ground (LrgEditorServer *self);
/* lrg-editor-server-vehicle.c: vehicle.*. */
G_GNUC_INTERNAL void editor_server_register_vehicle (LrgEditorServer *self);
/* lrg-editor-foot.c: foot.*. */
G_GNUC_INTERNAL void editor_server_register_foot (LrgEditorServer *self);
/* lrg-editor-firearm.c: firearm.*. */
G_GNUC_INTERNAL void editor_server_register_firearm (LrgEditorServer *self);
/* lrg-editor-fire.c: fire.*. */
G_GNUC_INTERNAL void editor_server_register_fire (LrgEditorServer *self);
/* lrg-editor-blast.c: blast.*. */
G_GNUC_INTERNAL void editor_server_register_blast (LrgEditorServer *self);
/* lrg-editor-fight.c: fight.*. */
G_GNUC_INTERNAL void editor_server_register_fight (LrgEditorServer *self);
/* lrg-editor-server-bench.c: substance.*. */
G_GNUC_INTERNAL void editor_server_register_bench (LrgEditorServer *self);
G_GNUC_INTERNAL void editor_server_register_hair (LrgEditorServer *self);
/* lrg-editor-server-pixel.c: pixel.*. */
G_GNUC_INTERNAL void editor_server_register_pixel (LrgEditorServer *self);

/*
 * Replies that come later, for a method whose work goes on beside the editor.
 *
 * EditorServerTurn: one look whether the work is done.  With @wait the caller
 * cannot go on without the answer, and it is finished now, however long it takes.
 * Returns TRUE when done, with @result or @error as a method has them.
 */
typedef gboolean (*EditorServerTurn) (LrgEditorServer  *server,
                                      gpointer          data,
                                      gboolean          wait,
                                      JsonNode        **result,
                                      GError          **error);

/* The last thing a method does: returns what editor_server_later() returns.  It
 * is done at once when @turn says so or when the caller is one that waits
 * (lrg_editor_server_dispatch()); else @turn is asked again every few
 * milliseconds from the main loop, and the reply goes out when it is done.  @data
 * is freed with @destroy after that, or when the server stops before. */
G_GNUC_INTERNAL JsonNode * editor_server_later (LrgEditorServer   *self,
                                                EditorServerTurn   turn,
                                                gpointer           data,
                                                GDestroyNotify     destroy,
                                                GError           **error);

/* A late answer: the line, NULL for a request without an id, or the error of a
 * server that was stopped before. */
typedef void (*EditorServerReply) (const gchar  *line,
                                   const GError *stopped,
                                   gpointer      user_data);

/* lrg_editor_server_dispatch() for a caller that need not wait: the line, or NULL
 * with @deferred set; then @reply is called once, later. */
G_GNUC_INTERNAL gchar * editor_server_dispatch_later (LrgEditorServer   *self,
                                                      const gchar       *line,
                                                      EditorServerReply  reply,
                                                      gpointer           reply_data,
                                                      gboolean          *deferred);

G_END_DECLS
