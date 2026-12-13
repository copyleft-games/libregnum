/* lrg-editor-voxel-store.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The editor's voxel store: loaded worlds keyed by path, model proxies
 * keyed by node, the shared brush, and saving. It hangs off the editor
 * as object data, so every caller with the editor sees the same worlds.
 * A world is dirty while its edit counter differs from the one recorded
 * when it was loaded or last saved.
 */

#include "config.h"

#include <string.h>

#include "lrg-editor-voxel-store.h"
#include "lrg-editor.h"
#include "lrg-editor-math.h"
#include "lrg-node.h"
#include "lrg-node-visual.h"
#include "../world3d/lrg-entity3d.h"
#include "../voxel/lrg-voxel-model.h"

#define STORE_KEY "lrg-editor-voxel-store"

typedef struct
{
	LrgVoxelWorldComponent *comp;
	LrgEntity3D            *entity;    /* holds the component for collect_render */
	guint64                 saved_edits;
} WorldEntry;

typedef struct
{
	LrgEntity3D            *entity;
	LrgVoxelModelComponent *comp;
	gchar                  *path;
	gfloat                  matrix[16];
	gboolean                placed;
} ModelProxy;

typedef struct
{
	LrgEditor           *editor;      /* weak: the store dies with it */
	GHashTable          *worlds;      /* path -> WorldEntry */
	GHashTable          *proxies;     /* LrgNode* -> ModelProxy */
	LrgEditorVoxelBrush *brush;
	gchar               *base_dir;
	gulong               saved_id;
} Store;

static void
world_entry_free (gpointer data)
{
	WorldEntry *w = data;

	g_clear_object (&w->entity);
	g_clear_object (&w->comp);
	g_free (w);
}

static void
model_proxy_free (gpointer data)
{
	ModelProxy *p = data;

	g_clear_object (&p->entity);
	g_clear_object (&p->comp);
	g_free (p->path);
	g_free (p);
}

static void proxy_node_gone (gpointer data, GObject *node);

static void
store_free (gpointer data)
{
	Store         *store = data;
	GHashTableIter it;
	gpointer       node;

	/* nodes outliving the editor must not call back into the store */
	g_hash_table_iter_init (&it, store->proxies);
	while (g_hash_table_iter_next (&it, &node, NULL))
		g_object_weak_unref (G_OBJECT (node), proxy_node_gone, store);
	g_hash_table_destroy (store->proxies);
	g_hash_table_destroy (store->worlds);
	g_clear_object (&store->brush);
	g_free (store->base_dir);
	g_free (store);
}

static void
on_editor_saved (LrgEditor   *editor,
                 const gchar *path,
                 gpointer     user_data)
{
	g_autoptr(GError) error = NULL;

	if (!lrg_editor_voxel_store_save_all (editor, &error))
		g_warning ("Voxel world save: %s", error->message);
}

/* store_of:
 * The editor's store, made on first use. */
static Store *
store_of (LrgEditor *editor)
{
	Store *store = g_object_get_data (G_OBJECT (editor), STORE_KEY);

	if (store != NULL)
		return store;
	store = g_new0 (Store, 1);
	store->editor = editor;
	store->worlds = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, world_entry_free);
	store->proxies = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, model_proxy_free);
	store->brush = lrg_editor_voxel_brush_new (editor, NULL);
	store->saved_id = g_signal_connect (editor, "saved", G_CALLBACK (on_editor_saved), NULL);
	g_object_set_data_full (G_OBJECT (editor), STORE_KEY, store, store_free);
	return store;
}

/* proxy_node_gone:
 * A model node was finalized: drop its proxy. */
static void
proxy_node_gone (gpointer  data,
                 GObject  *node)
{
	Store *store = data;

	g_hash_table_remove (store->proxies, node);
}

gchar *
lrg_editor_voxel_node_path (LrgEditor *editor,
                            LrgNode   *node)
{
	LrgNodeVisual     *visual;
	LrgNodeVisualKind  kind;
	const gchar       *ref;
	const gchar       *level_path;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (LRG_IS_NODE (node), NULL);

	visual = lrg_node_get_visual (node);
	kind = (visual != NULL) ? lrg_node_visual_get_kind (visual) : LRG_NODE_VISUAL_NONE;
	if (kind != LRG_NODE_VISUAL_VOXEL_WORLD && kind != LRG_NODE_VISUAL_VOXEL_MODEL)
		return NULL;
	ref = lrg_node_visual_get_asset (visual);
	if (ref == NULL || *ref == '\0')
		return NULL;
	if (g_path_is_absolute (ref))
		return g_strdup (ref);
	/* relative to the level's directory, as the runtime resolves it, then
	 * to the project */
	level_path = lrg_editor_get_path (editor);
	if (level_path != NULL)
	{
		g_autofree gchar *dir = g_path_get_dirname (level_path);
		g_autofree gchar *path = g_build_filename (dir, ref, NULL);
		Store            *store = store_of (editor);

		if (g_file_test (path, G_FILE_TEST_IS_REGULAR) || store->base_dir == NULL)
			return g_steal_pointer (&path);
	}
	if (store_of (editor)->base_dir != NULL)
		return g_build_filename (store_of (editor)->base_dir, ref, NULL);
	return g_strdup (ref);
}

void
lrg_editor_voxel_store_set_base_dir (LrgEditor   *editor,
                                     const gchar *dir)
{
	Store *store;

	g_return_if_fail (LRG_IS_EDITOR (editor));
	store = store_of (editor);
	if (g_strcmp0 (store->base_dir, dir) == 0)
		return;
	g_free (store->base_dir);
	store->base_dir = g_strdup (dir);
}

LrgVoxelWorldComponent *
lrg_editor_voxel_store_get_world (LrgEditor    *editor,
                                  const gchar  *path,
                                  GError      **error)
{
	Store      *store;
	WorldEntry *w;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (path != NULL, NULL);

	store = store_of (editor);
	w = g_hash_table_lookup (store->worlds, path);
	if (w != NULL)
		return w->comp;

	w = g_new0 (WorldEntry, 1);
	w->comp = lrg_voxel_world_component_new ();
	/* the editor draws through the scene renderer; no physics bodies */
	g_object_set (w->comp, "physics", FALSE, NULL);
	if (!lrg_voxel_world_component_load_asset (w->comp, path, error))
	{
		world_entry_free (w);
		return NULL;
	}
	w->entity = lrg_entity3d_new_with_name ("voxel-world");
	lrg_entity3d_add_component (w->entity, LRG_COMPONENT (w->comp));
	w->saved_edits = lrg_voxel_world_get_edit_count (lrg_voxel_world_component_get_world (w->comp));
	g_hash_table_insert (store->worlds, g_strdup (path), w);
	return w->comp;
}

LrgVoxelWorldComponent *
lrg_editor_voxel_node_world (LrgEditor *editor,
                             LrgNode   *node)
{
	g_autofree gchar       *path = NULL;
	LrgNodeVisual          *visual;
	LrgVoxelWorldComponent *comp;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (LRG_IS_NODE (node), NULL);

	visual = lrg_node_get_visual (node);
	if (visual == NULL || lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_VOXEL_WORLD)
		return NULL;

	path = lrg_editor_voxel_node_path (editor, node);
	comp = (path != NULL) ? lrg_editor_voxel_store_get_world (editor, path, NULL) : NULL;
	/* the proxy is in no world3d: run its update (relighting edits) here */
	if (comp != NULL)
		lrg_component_update (LRG_COMPONENT (comp), 0.0f);
	return comp;
}

LrgComponent *
lrg_editor_voxel_node_component (LrgEditor *editor,
                                 LrgNode   *node)
{
	g_autofree gchar *path = NULL;
	LrgNodeVisual    *visual;
	Store            *store;
	ModelProxy       *p;
	gfloat            world[16];

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (LRG_IS_NODE (node), NULL);

	visual = lrg_node_get_visual (node);
	if (visual == NULL)
		return NULL;
	if (lrg_node_visual_get_kind (visual) == LRG_NODE_VISUAL_VOXEL_WORLD)
		return (LrgComponent *) lrg_editor_voxel_node_world (editor, node);
	if (lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_VOXEL_MODEL)
		return NULL;
	path = lrg_editor_voxel_node_path (editor, node);
	if (path == NULL)
		return NULL;

	/* one proxy per node, reloaded when the node's file changes */
	store = store_of (editor);
	p = g_hash_table_lookup (store->proxies, node);
	if (p != NULL && g_strcmp0 (p->path, path) != 0)
	{
		g_hash_table_remove (store->proxies, node);
		g_object_weak_unref (G_OBJECT (node), proxy_node_gone, store);
		p = NULL;
	}
	if (p == NULL)
	{
		p = g_new0 (ModelProxy, 1);
		p->path = g_strdup (path);
		p->comp = lrg_voxel_model_component_new ();
		/* the store loads the file itself: a missing or broken model is a
		 * magenta box in the editor, not a runtime warning */
		{
			g_autoptr(LrgVoxelModel) model = lrg_voxel_model_new_from_file (path, NULL);

			if (model != NULL)
				lrg_voxel_model_component_set_model (p->comp, model);
		}
		p->entity = lrg_entity3d_new_with_name (lrg_node_get_name (node));
		lrg_entity3d_add_component (p->entity, LRG_COMPONENT (p->comp));
		g_hash_table_insert (store->proxies, node, p);
		g_object_weak_ref (G_OBJECT (node), proxy_node_gone, store);
	}
	if (lrg_voxel_model_component_get_model (p->comp) == NULL)
		return NULL;
	lrg_editor_node_get_world_matrix (node, world);
	if (!p->placed || memcmp (world, p->matrix, sizeof world) != 0)
	{
		memcpy (p->matrix, world, sizeof world);
		lrg_entity3d_set_local_matrix (p->entity, world);
		p->placed = TRUE;
	}
	return LRG_COMPONENT (p->comp);
}

LrgEditorVoxelBrush *
lrg_editor_voxel_store_get_brush (LrgEditor *editor)
{
	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	return store_of (editor)->brush;
}

gboolean
lrg_editor_voxel_store_is_dirty (LrgEditor   *editor,
                                 const gchar *path)
{
	Store         *store;
	GHashTableIter it;
	gpointer       key;
	gpointer       value;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), FALSE);

	store = store_of (editor);
	g_hash_table_iter_init (&it, store->worlds);
	while (g_hash_table_iter_next (&it, &key, &value))
	{
		WorldEntry *w = value;

		if (path != NULL && g_strcmp0 (path, key) != 0)
			continue;
		if (lrg_voxel_world_get_edit_count (lrg_voxel_world_component_get_world (w->comp)) != w->saved_edits)
			return TRUE;
	}
	return FALSE;
}

/* ensure_regions:
 * A region store for a world, appending a regions directory to its
 * .rvworld when the file has none. */
static LrgVoxelRegionStore *
ensure_regions (const gchar             *path,
                LrgVoxelWorldComponent  *comp,
                GError                 **error)
{
	LrgVoxelRegionStore *store = lrg_voxel_world_component_get_region_store (comp);
	g_autofree gchar    *base = NULL;
	g_autofree gchar    *dir = NULL;
	g_autofree gchar    *name = NULL;
	g_autofree gchar    *text = NULL;
	g_autofree gchar    *full = NULL;
	g_autoptr(LrgVoxelRegionStore) made = NULL;
	g_autoptr(GError)   local = NULL;
	gsize               len = 0;

	if (store != NULL)
		return store;
	base = g_path_get_basename (path);
	dir = g_path_get_dirname (path);
	if (g_str_has_suffix (base, ".rvworld"))
		base[strlen (base) - strlen (".rvworld")] = '\0';
	name = g_strconcat (base, ".regions", NULL);
	if (!g_file_get_contents (path, &text, &len, &local))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO, "%s: %s", path, local->message);
		return NULL;
	}
	full = g_strdup_printf ("%s%sregions: %s\n", text, (len > 0 && text[len - 1] != '\n') ? "\n" : "", name);
	if (!g_file_set_contents (path, full, -1, &local))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO, "%s: %s", path, local->message);
		return NULL;
	}
	{
		g_autofree gchar *rd = g_build_filename (dir, name, NULL);

		made = lrg_voxel_region_store_new (rd);
	}
	lrg_voxel_world_component_set_region_store (comp, made);
	return lrg_voxel_world_component_get_region_store (comp);
}

gboolean
lrg_editor_voxel_store_save_all (LrgEditor  *editor,
                                 GError    **error)
{
	Store         *store;
	GHashTableIter it;
	gpointer       key;
	gpointer       value;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), FALSE);

	store = store_of (editor);
	g_hash_table_iter_init (&it, store->worlds);
	while (g_hash_table_iter_next (&it, &key, &value))
	{
		WorldEntry          *w = value;
		LrgVoxelWorld       *world = lrg_voxel_world_component_get_world (w->comp);
		LrgVoxelRegionStore *regions;

		if (lrg_voxel_world_get_edit_count (world) == w->saved_edits)
			continue;
		regions = ensure_regions (key, w->comp, error);
		if (regions == NULL || !lrg_voxel_region_store_save_world (regions, world, error))
			return FALSE;
		w->saved_edits = lrg_voxel_world_get_edit_count (world);
	}
	return TRUE;
}

void
lrg_editor_voxel_store_forget (LrgEditor   *editor,
                               const gchar *path)
{
	Store *store;

	g_return_if_fail (LRG_IS_EDITOR (editor));

	store = store_of (editor);
	lrg_editor_voxel_brush_set_world (store->brush, NULL);
	if (path == NULL)
		g_hash_table_remove_all (store->worlds);
	else
		g_hash_table_remove (store->worlds, path);
}
