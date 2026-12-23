/* lrg-editor-server-model-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Models as the studio IPC methods pass them around: a mesh with its
 * materials and their images, read from and written to files
 * (lrg-editor-server-studio.c).
 */

#pragma once

#include <graylib.h>
#include <json-glib/json-glib.h>

#include "lrg-editor-server.h"
#include "../graphics/lrg-material.h"
#include "../level/lrg-node.h"
#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

typedef struct
{
	LrgMaterial     *material;
	LrgMaterialSlot  slot;
	GrlImage        *image;
} ModelImage;

typedef struct
{
	LrgMeshData *mesh;
	GPtrArray   *materials;   /* LrgMaterial or NULL, by slot */
	GPtrArray   *images;      /* ModelImage */
} EditorModel;

/* the endings editor_model_save() knows */
G_GNUC_INTERNAL extern const gchar *const editor_model_exts[];

/* Takes MESH. */
G_GNUC_INTERNAL EditorModel * editor_model_new       (LrgMeshData *mesh);
G_GNUC_INTERNAL void          editor_model_free      (EditorModel *model);
G_GNUC_INTERNAL void          editor_model_add_image (EditorModel *model, LrgMaterial *material, LrgMaterialSlot slot,
                                                      GrlImage *image);
G_GNUC_INTERNAL EditorModel * editor_model_load      (const gchar *path, GError **error);
G_GNUC_INTERNAL gboolean      editor_model_save      (EditorModel *model, const gchar *path, gboolean nearest,
                                                      GError **error);
G_GNUC_INTERNAL JsonObject *  editor_mesh_to_json    (const LrgMeshData *mesh);

/* The model file of a mesh-asset node, or NULL with an error. */
G_GNUC_INTERNAL gchar *       editor_node_model      (LrgEditorServer *server, const gchar *ref, LrgNode **out_node,
                                                      GError **error);
/* PATH as a level refers to it: relative below the project. */
G_GNUC_INTERNAL gchar *       editor_asset_ref       (LrgEditorServer *server, const gchar *path);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (EditorModel, editor_model_free)

G_END_DECLS
