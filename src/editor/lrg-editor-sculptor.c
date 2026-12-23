/* lrg-editor-sculptor.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The editor's sculpts.  They hang off the editor as object data.  Each has
 * an entity of its own with a mesh renderer and an LrgSculptComponent, which
 * the scene renderer draws in the node's place.  A step in the editor's
 * history is a set-property command on a small private object, the same
 * scheme the voxel brush uses; it undoes and redoes the sculpt's own step.
 */

#include "config.h"

#include <glib/gstdio.h>
#include <string.h>

#include "lrg-editor-sculptor.h"
#include "lrg-editor-sculptor-private.h"
#include "lrg-editor.h"
#include "lrg-editor-command.h"
#include "lrg-editor-math.h"
#include "lrg-editor-server-model-private.h"
#include "../level/lrg-node.h"
#include "../level/lrg-node-visual.h"
#include "../modelling/lrg-mesh-recipe.h"
#include "../modelling/lrg-mesh-sculpt-private.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-entity3d.h"

#define STORE_KEY "lrg-editor-sculptor"

typedef struct
{
	gchar                    *path;
	LrgEntity3D              *entity;
	LrgMeshRendererComponent *renderer;
	LrgSculptComponent       *comp;
	gfloat                    matrix[16];
	gboolean                  placed;
	guint64                   saved;        /* revision on disk */
	guint64                   last_step;    /* that is in the editor's history */
} Entry;

typedef struct
{
	GHashTable        *entries;     /* LrgNode* -> Entry */
	LrgSculptSettings *settings;
	gchar             *base_dir;
} Store;

/* ==========================================================================
 * SculptStep: one entry of the history
 * ========================================================================== */

#define SCULPT_TYPE_STEP (sculpt_step_get_type ())
G_DECLARE_FINAL_TYPE (SculptStep, sculpt_step, SCULPT, STEP, GObject)

struct _SculptStep
{
	GObject             parent_instance;

	LrgSculptComponent *comp;
	guint64             step;       /* its number: the sculpt may have dropped it */
	gboolean            applied;
};

G_DEFINE_FINAL_TYPE (SculptStep, sculpt_step, G_TYPE_OBJECT)

/* The number of a step, 0 when there is none at @index. */
static guint64
step_at (LrgMeshSculpt *sculpt,
         guint          index)
{
	return index < sculpt->history->len ? ((const ScEdit *) g_ptr_array_index (sculpt->history, index))->id : 0;
}

/* The last step done. */
static guint64
last_step (LrgMeshSculpt *sculpt)
{
	return sculpt->history_at > 0 ? step_at (sculpt, sculpt->history_at - 1) : 0;
}

static void
sculpt_step_set_property (GObject      *object,
                          guint         id,
                          const GValue *value,
                          GParamSpec   *pspec)
{
	SculptStep    *self = SCULPT_STEP (object);
	LrgMeshSculpt *sculpt = lrg_sculpt_component_get_sculpt (self->comp);
	gboolean       want = g_value_get_boolean (value);

	if (want == self->applied)
		return;
	self->applied = want;
	/* undo in the middle of a stroke: that one was not finished, so it goes */
	if (sculpt->in_stroke)
	{
		guint64 before = last_step (sculpt);

		lrg_sculpt_component_end_stroke (self->comp);
		if (last_step (sculpt) != before)
			lrg_mesh_sculpt_undo (sculpt);
	}
	/* a step the sculpt no longer keeps stays as it is */
	if (!want && last_step (sculpt) == self->step)
		lrg_mesh_sculpt_undo (sculpt);
	else if (want && step_at (sculpt, sculpt->history_at) == self->step)
		lrg_mesh_sculpt_redo (sculpt);
}

static void
sculpt_step_get_property (GObject    *object,
                          guint       id,
                          GValue     *value,
                          GParamSpec *pspec)
{
	g_value_set_boolean (value, SCULPT_STEP (object)->applied);
}

static void
sculpt_step_finalize (GObject *object)
{
	g_clear_object (&SCULPT_STEP (object)->comp);

	G_OBJECT_CLASS (sculpt_step_parent_class)->finalize (object);
}

static void
sculpt_step_class_init (SculptStepClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->set_property = sculpt_step_set_property;
	object_class->get_property = sculpt_step_get_property;
	object_class->finalize = sculpt_step_finalize;
	g_object_class_install_property (object_class, 1,
	                                 g_param_spec_boolean ("applied", NULL, NULL, TRUE,
	                                                       G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
sculpt_step_init (SculptStep *self)
{
	self->applied = TRUE;
}

/* ==========================================================================
 * The store
 * ========================================================================== */

static void
entry_free (gpointer data)
{
	Entry *entry = (Entry *) data;

	g_clear_object (&entry->comp);
	g_clear_object (&entry->renderer);
	g_clear_object (&entry->entity);
	g_free (entry->path);
	g_free (entry);
}

static void
node_gone (gpointer  data,
           GObject  *node)
{
	g_hash_table_remove (((Store *) data)->entries, node);
}

static void
store_free (gpointer data)
{
	Store         *store = (Store *) data;
	GHashTableIter iter;
	gpointer       node;

	/* nodes that outlive the editor must not call back */
	g_hash_table_iter_init (&iter, store->entries);
	while (g_hash_table_iter_next (&iter, &node, NULL))
		g_object_weak_unref (G_OBJECT (node), node_gone, store);
	g_hash_table_unref (store->entries);
	g_clear_object (&store->settings);
	g_free (store->base_dir);
	g_free (store);
}

static void
on_saved (LrgEditor   *editor,
          const gchar *path,
          gpointer     user_data)
{
	g_autoptr(GError) error = NULL;

	if (!lrg_editor_sculptor_save_all (editor, &error))
		g_warning ("Saving sculpts: %s", error->message);
}

static Store *
store_of (LrgEditor *editor)
{
	Store *store = (Store *) g_object_get_data (G_OBJECT (editor), STORE_KEY);

	if (store != NULL)
		return store;
	store = g_new0 (Store, 1);
	store->entries = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, entry_free);
	store->settings = lrg_sculpt_settings_new ();
	g_object_set (store->settings, "radius", 0.15f, "front-only", TRUE, NULL);
	g_signal_connect (editor, "saved", G_CALLBACK (on_saved), NULL);
	g_object_set_data_full (G_OBJECT (editor), STORE_KEY, store, store_free);
	return store;
}

void
lrg_editor_sculptor_set_base_dir (LrgEditor   *editor,
                                  const gchar *dir)
{
	g_return_if_fail (LRG_IS_EDITOR (editor));

	g_set_str (&store_of (editor)->base_dir, dir);
}

/* The file a reference of the level means: next to the level as the runtime
 * looks, then in the project. */
static gchar *
resolve (LrgEditor   *editor,
         const gchar *ref)
{
	const gchar *level = lrg_editor_get_path (editor);
	Store       *store = store_of (editor);

	if (ref == NULL || *ref == '\0' || g_path_is_absolute (ref))
		return g_strdup (ref);
	if (level != NULL)
	{
		g_autofree gchar *dir = g_path_get_dirname (level);
		g_autofree gchar *path = g_build_filename (dir, ref, NULL);

		if (g_file_test (path, G_FILE_TEST_IS_REGULAR) || store->base_dir == NULL)
			return g_steal_pointer (&path);
	}
	return store->base_dir != NULL ? g_build_filename (store->base_dir, ref, NULL) : g_strdup (ref);
}

/* The .rmesh a node shows, or NULL. */
static gchar *
sculpt_path (LrgEditor *editor,
             LrgNode   *node)
{
	LrgNodeVisual *visual = lrg_node_get_visual (node);
	const gchar   *asset = visual != NULL ? lrg_node_visual_get_asset (visual) : NULL;

	if (visual == NULL || lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_MESH_ASSET || asset == NULL ||
	    !g_str_has_suffix (asset, ".rmesh"))
		return NULL;
	return resolve (editor, asset);
}

/* ==========================================================================
 * Opening
 * ========================================================================== */

gboolean
lrg_editor_sculptor_can_open (LrgEditor *editor,
                              LrgNode   *node)
{
	LrgNodeVisual *visual;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), FALSE);
	g_return_val_if_fail (LRG_IS_NODE (node), FALSE);

	visual = lrg_node_get_visual (node);
	if (visual == NULL)
		return FALSE;
	if (lrg_node_visual_get_kind (visual) == LRG_NODE_VISUAL_MESH_ASSET)
		return lrg_node_visual_get_asset (visual) != NULL;
	if (lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_PRIMITIVE)
		return FALSE;
	switch (lrg_node_visual_get_primitive (visual))
	{
	case LRG_PRIMITIVE_CUBE:
	case LRG_PRIMITIVE_UV_SPHERE:
	case LRG_PRIMITIVE_ICO_SPHERE:
	case LRG_PRIMITIVE_CYLINDER:
	case LRG_PRIMITIVE_CONE:
	case LRG_PRIMITIVE_TORUS:
	case LRG_PRIMITIVE_PLANE:
		return TRUE;
	default:
		return FALSE;
	}
}

/* An entity with the mesh @node shows, and a sculpt that is not started. */
static Entry *
entry_new (LrgNode *node)
{
	Entry *entry = g_new0 (Entry, 1);

	entry->entity = lrg_entity3d_new_with_name (lrg_node_get_name (node));
	entry->renderer = lrg_mesh_renderer_component_new ();
	entry->comp = lrg_sculpt_component_new ();
	lrg_entity3d_add_component (entry->entity, LRG_COMPONENT (entry->renderer));
	lrg_entity3d_add_component (entry->entity, LRG_COMPONENT (entry->comp));
	return entry;
}

/* Makes a new file with the mesh a node shows. */
static gchar *
make_file (LrgEditor  *editor,
           LrgNode    *node,
           GError    **error)
{
	LrgNodeVisual          *visual = lrg_node_get_visual (node);
	g_autofree gchar       *dir = NULL;
	g_autofree gchar       *stem = g_ascii_strdown (lrg_node_get_name (node), -1);
	g_autofree gchar       *path = NULL;
	g_autoptr(LrgMeshData)  mesh = NULL;
	gchar                  *c;
	guint                   i;

	if (lrg_node_visual_get_kind (visual) == LRG_NODE_VISUAL_PRIMITIVE)
	{
		Entry *entry = entry_new (node);

		/* the component knows how to make these with even triangles */
		lrg_mesh_renderer_component_set_primitive (entry->renderer, lrg_node_visual_get_primitive (visual));
		if (lrg_sculpt_component_start (entry->comp, error))
			mesh = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (lrg_sculpt_component_get_sculpt (entry->comp)));
		entry_free (entry);
	}
	else
	{
		g_autofree gchar       *source = resolve (editor, lrg_node_visual_get_asset (visual));
		g_autoptr(EditorModel)  model = editor_model_load (source, error);

		if (model != NULL)
			mesh = lrg_mesh_data_copy (model->mesh);
	}
	if (mesh == NULL)
		return NULL;

	for (c = stem; *c != '\0'; c++)
		if (!g_ascii_isalnum (*c))
			*c = '-';
	dir = g_build_filename (store_of (editor)->base_dir != NULL ? store_of (editor)->base_dir : ".", "sculpts", NULL);
	if (g_mkdir_with_parents (dir, 0755) != 0)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot create %s", dir);
		return NULL;
	}
	for (i = 1; path == NULL; i++)
	{
		g_autofree gchar *name = i == 1 ? g_strconcat (*stem != '\0' ? stem : "sculpt", ".rmesh", NULL)
		                                : g_strdup_printf ("%s-%u.rmesh", *stem != '\0' ? stem : "sculpt", i);

		path = g_build_filename (dir, name, NULL);
		if (g_file_test (path, G_FILE_TEST_EXISTS))
			g_clear_pointer (&path, g_free);
	}
	if (!lrg_mesh_data_save_to_file (mesh, path, error))
		return NULL;
	return g_steal_pointer (&path);
}

LrgSculptComponent *
lrg_editor_sculptor_open (LrgEditor  *editor,
                          LrgNode    *node,
                          GError    **error)
{
	Store                    *store;
	Entry                    *entry;
	LrgSculptComponent       *open;
	g_autofree gchar         *path = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(LrgMeshSculpt)  sculpt = NULL;
	gchar                    *contents = NULL;
	gsize                     length = 0;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (LRG_IS_NODE (node), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	open = lrg_editor_sculptor_get_component (editor, node);
	if (open != NULL)
		return open;
	if (!lrg_editor_sculptor_can_open (editor, node))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Node '%s' does not show a mesh",
		             lrg_node_get_name (node));
		return NULL;
	}
	store = store_of (editor);
	path = sculpt_path (editor, node);
	if (path == NULL)
	{
		g_autoptr(LrgNodeVisual) visual = NULL;
		gsize                    n = store->base_dir != NULL ? strlen (store->base_dir) : 0;

		path = make_file (editor, node, error);
		if (path == NULL)
			return NULL;
		visual = lrg_node_visual_copy (lrg_node_get_visual (node));
		lrg_node_visual_set_kind (visual, LRG_NODE_VISUAL_MESH_ASSET);
		lrg_node_visual_set_asset (visual, n > 0 && g_str_has_prefix (path, store->base_dir) &&
		                           path[n] == G_DIR_SEPARATOR ? path + n + 1 : path);
		lrg_editor_set_visual (editor, node, visual);
	}
	if (!g_file_get_contents (path, &contents, &length, error))
		return NULL;
	bytes = g_bytes_new_take (contents, length);
	sculpt = lrg_mesh_sculpt_new_from_bytes (bytes, NULL, error);
	if (sculpt == NULL)
	{
		g_prefix_error (error, "%s: ", path);
		return NULL;
	}
	lrg_mesh_sculpt_set_settings (sculpt, store->settings);
	entry = entry_new (node);
	entry->path = g_steal_pointer (&path);
	entry->saved = lrg_mesh_sculpt_get_revision (sculpt);
	lrg_sculpt_component_set_sculpt (entry->comp, sculpt);
	if (g_hash_table_contains (store->entries, node))
		g_object_weak_unref (G_OBJECT (node), node_gone, store);
	g_hash_table_replace (store->entries, node, entry);
	g_object_weak_ref (G_OBJECT (node), node_gone, store);
	return lrg_editor_sculptor_get_component (editor, node);
}

LrgSculptComponent *
lrg_editor_sculptor_get_component (LrgEditor *editor,
                                   LrgNode   *node)
{
	Store            *store;
	Entry            *entry;
	g_autofree gchar *path = NULL;
	gfloat            world[16];

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (LRG_IS_NODE (node), NULL);

	store = store_of (editor);
	entry = (Entry *) g_hash_table_lookup (store->entries, node);
	if (entry == NULL)
		return NULL;
	/* shows something else now: perhaps only until a redo */
	path = sculpt_path (editor, node);
	if (g_strcmp0 (path, entry->path) != 0)
		return NULL;
	lrg_editor_node_get_world_matrix (node, world);
	if (!entry->placed || memcmp (world, entry->matrix, sizeof world) != 0)
	{
		memcpy (entry->matrix, world, sizeof world);
		lrg_entity3d_set_local_matrix (entry->entity, world);
		entry->placed = TRUE;
	}
	return entry->comp;
}

LrgMeshRendererComponent *
editor_sculptor_get_renderer (LrgEditor *editor,
                              LrgNode   *node)
{
	if (lrg_editor_sculptor_get_component (editor, node) == NULL)
		return NULL;
	return ((Entry *) g_hash_table_lookup (store_of (editor)->entries, node))->renderer;
}

LrgSculptSettings *
lrg_editor_sculptor_get_settings (LrgEditor *editor)
{
	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);

	return store_of (editor)->settings;
}

/* ==========================================================================
 * Steps and files
 * ========================================================================== */

gboolean
lrg_editor_sculptor_commit (LrgEditor   *editor,
                            LrgNode     *node,
                            const gchar *label)
{
	Entry                 *entry;
	LrgMeshSculpt         *sculpt;
	g_autoptr(SculptStep)  step = NULL;
	g_auto(GValue)         before = G_VALUE_INIT;
	g_auto(GValue)         after = G_VALUE_INIT;
	LrgEditorCommand      *command;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), FALSE);
	g_return_val_if_fail (LRG_IS_NODE (node), FALSE);
	g_return_val_if_fail (label != NULL, FALSE);

	entry = (Entry *) g_hash_table_lookup (store_of (editor)->entries, node);
	if (entry == NULL)
		return FALSE;
	sculpt = lrg_sculpt_component_get_sculpt (entry->comp);
	/* a new step ends what could be redone, so it is the last there is */
	if (sculpt->history_at != sculpt->history->len || last_step (sculpt) == 0 ||
	    last_step (sculpt) == entry->last_step)
		return FALSE;
	entry->last_step = last_step (sculpt);
	step = (SculptStep *) g_object_new (SCULPT_TYPE_STEP, NULL);
	step->comp = (LrgSculptComponent *) g_object_ref (entry->comp);
	step->step = entry->last_step;
	g_value_init (&before, G_TYPE_BOOLEAN);
	g_value_set_boolean (&before, FALSE);
	g_value_init (&after, G_TYPE_BOOLEAN);
	g_value_set_boolean (&after, TRUE);
	/* executing sets "applied" to what it is already */
	command = lrg_editor_command_new_set_property (G_OBJECT (step), "applied", &before, &after);
	lrg_editor_command_set_label (command, label);
	lrg_editor_execute (editor, command);
	return TRUE;
}

gboolean
lrg_editor_sculptor_is_dirty (LrgEditor *editor)
{
	GHashTableIter iter;
	gpointer       value;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), FALSE);

	g_hash_table_iter_init (&iter, store_of (editor)->entries);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		const Entry *entry = (const Entry *) value;

		if (lrg_mesh_sculpt_get_revision (lrg_sculpt_component_get_sculpt (entry->comp)) != entry->saved)
			return TRUE;
	}
	return FALSE;
}

gboolean
lrg_editor_sculptor_save_all (LrgEditor  *editor,
                              GError    **error)
{
	GHashTableIter iter;
	gpointer       value;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	g_hash_table_iter_init (&iter, store_of (editor)->entries);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		Entry             *entry = (Entry *) value;
		LrgMeshSculpt     *sculpt = lrg_sculpt_component_get_sculpt (entry->comp);
		g_autoptr(GBytes)  bytes = NULL;

		if (lrg_mesh_sculpt_get_revision (sculpt) == entry->saved || sculpt->in_stroke)
			continue;
		bytes = lrg_mesh_sculpt_save (sculpt, NULL);
		if (!g_file_set_contents (entry->path, (const gchar *) g_bytes_get_data (bytes, NULL),
		                          (gssize) g_bytes_get_size (bytes), error))
			return FALSE;
		entry->saved = lrg_mesh_sculpt_get_revision (sculpt);
	}
	return TRUE;
}
