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
#include <glib/gstdio.h>
#include <string.h>

#define STORE_KEY "lrg-editor-sculptor"

/* the shape after steps that were dropped cannot be told from others */
#define STATE_UNKNOWN G_MAXUINT64

/* One .rmesh file being sculpted.  It stays until the level goes, whatever
 * the nodes show meanwhile: unsaved work must not depend on them. */
typedef struct
{
	gchar             *path;
	LrgMeshSculpt     *sculpt;
	guint64            saved;           /* revision on disk */
	guint64            saved_state;     /* and its state, see state_of() */
	guint64            autosaved;       /* revision in the autosave, 0 for none */
	guint64            last_step;       /* that is in the editor's history */
} File;

/* What places and draws the sculpt of one node. */
typedef struct
{
	File                     *file;     /* of the store */
	LrgEntity3D              *entity;
	LrgMeshRendererComponent *renderer;
	LrgSculptComponent       *comp;
	gfloat                    matrix[16];
	gboolean                  placed;
} Entry;

typedef struct
{
	GHashTable        *files;       /* path -> File */
	GHashTable        *entries;     /* LrgNode* -> Entry */
	LrgSculptSettings *settings;
	gchar             *base_dir;
	gboolean           locked;
} Store;

/* ==========================================================================
 * SculptStep: one entry of the history
 * ========================================================================== */

#define SCULPT_TYPE_STEP (sculpt_step_get_type ())
G_DECLARE_FINAL_TYPE (SculptStep, sculpt_step, SCULPT, STEP, GObject)

struct _SculptStep
{
	GObject        parent_instance;

	LrgMeshSculpt *sculpt;
	guint64        step;       /* its number: the sculpt may have dropped it */
	gboolean       applied;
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

/* A number for the shape there is: the same after undo as before the step. */
static guint64
state_of (LrgMeshSculpt *sculpt)
{
	if (sculpt->history_at > 0)
		return last_step (sculpt);
	/* step 1 begins at the shape of the file */
	return sculpt->n_steps == 0 || step_at (sculpt, 0) == 1 ? 0 : STATE_UNKNOWN;
}

static gboolean
is_unsaved (const File *file)
{
	guint64 state = state_of (file->sculpt);

	return file->sculpt->in_stroke || (lrg_mesh_sculpt_get_revision (file->sculpt) != file->saved &&
	                                   (state == STATE_UNKNOWN || state != file->saved_state));
}

static void
sculpt_step_set_property (GObject      *object,
                          guint         id,
                          const GValue *value,
                          GParamSpec   *pspec)
{
	SculptStep    *self = SCULPT_STEP (object);
	LrgMeshSculpt *sculpt = self->sculpt;
	gboolean       want = g_value_get_boolean (value);

	if (want == self->applied)
		return;
	self->applied = want;
	/* undo in the middle of a stroke: that one was not finished, so it goes */
	if (sculpt->in_stroke)
		lrg_mesh_sculpt_cancel_stroke (sculpt);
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
	g_clear_object (&SCULPT_STEP (object)->sculpt);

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
	g_free (entry);
}

static void
file_free (gpointer data)
{
	File *file = (File *) data;

	g_clear_object (&file->sculpt);
	g_free (file->path);
	g_free (file);
}

static void
node_gone (gpointer  data,
           GObject  *node)
{
	g_hash_table_remove (((Store *) data)->entries, node);
}

/* Forgets everything that is open. */
static void
store_clear (Store *store)
{
	GHashTableIter iter;
	gpointer       node;

	/* nodes that live on must not call back */
	g_hash_table_iter_init (&iter, store->entries);
	while (g_hash_table_iter_next (&iter, &node, NULL))
		g_object_weak_unref (G_OBJECT (node), node_gone, store);
	g_hash_table_remove_all (store->entries);
	g_hash_table_remove_all (store->files);
}

static void
store_free (gpointer data)
{
	Store *store = (Store *) data;

	store_clear (store);
	g_hash_table_unref (store->entries);
	g_hash_table_unref (store->files);
	g_clear_object (&store->settings);
	g_free (store->base_dir);
	g_free (store);
}

/* The history went with the level, and so do the sculpts: what was not saved
 * was asked about before. */
static void
on_level_replaced (LrgEditor *editor,
                   LrgLevel  *level,
                   gpointer   user_data)
{
	store_clear ((Store *) user_data);
}

static Store *
store_of (LrgEditor *editor)
{
	Store *store = (Store *) g_object_get_data (G_OBJECT (editor), STORE_KEY);

	if (store != NULL)
		return store;
	store = g_new0 (Store, 1);
	store->files = g_hash_table_new_full (g_str_hash, g_str_equal, NULL, file_free);
	store->entries = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, entry_free);
	store->settings = lrg_sculpt_settings_new ();
	g_object_set (store->settings, "radius", 0.15f, "front-only", TRUE, NULL);
	g_signal_connect (editor, "level-replaced", G_CALLBACK (on_level_replaced), store);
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

void
editor_sculptor_set_locked (LrgEditor *editor,
                            gboolean   locked)
{
	store_of (editor)->locked = locked;
}

gboolean
editor_sculptor_get_locked (LrgEditor *editor)
{
	return store_of (editor)->locked;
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
	LrgNodeVisual    *visual = lrg_node_get_visual (node);
	const gchar      *asset = visual != NULL ? lrg_node_visual_get_asset (visual) : NULL;
	g_autofree gchar *path = NULL;

	if (visual == NULL || lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_MESH_ASSET || asset == NULL ||
	    !g_str_has_suffix (asset, ".rmesh"))
		return NULL;
	path = resolve (editor, asset);
	return g_canonicalize_filename (path, NULL);
}

/* The folder new files go to and are named from: the project's, or that of
 * the level. */
static gchar *
file_dir (LrgEditor *editor)
{
	const gchar *level = lrg_editor_get_path (editor);
	Store       *store = store_of (editor);

	if (store->base_dir != NULL)
		return g_canonicalize_filename (store->base_dir, NULL);
	if (level == NULL)
		return NULL;
	{
		g_autofree gchar *full = g_canonicalize_filename (level, NULL);

		return g_path_get_dirname (full);
	}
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

/* A copy of the mesh a node shows that has no .rmesh file. */
static LrgMeshData *
node_mesh (LrgEditor  *editor,
           LrgNode    *node,
           GError    **error)
{
	LrgNodeVisual          *visual = lrg_node_get_visual (node);
	g_autofree gchar       *source = NULL;
	g_autoptr(EditorModel)  model = NULL;

	if (lrg_node_visual_get_kind (visual) == LRG_NODE_VISUAL_PRIMITIVE)
	{
		Entry       *entry = entry_new (node);
		LrgMeshData *mesh = NULL;

		/* the component knows how to make these with even triangles */
		lrg_mesh_renderer_component_set_primitive (entry->renderer, lrg_node_visual_get_primitive (visual));
		if (lrg_sculpt_component_start (entry->comp, error))
			mesh = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (lrg_sculpt_component_get_sculpt (entry->comp)));
		entry_free (entry);
		return mesh;
	}
	source = resolve (editor, lrg_node_visual_get_asset (visual));
	model = editor_model_load (source, error);
	return model != NULL ? lrg_mesh_data_copy (model->mesh) : NULL;
}

/* Makes a new file with the mesh a node shows. */
static gchar *
make_file (LrgEditor    *editor,
           LrgNode      *node,
           const gchar  *base,
           GError      **error)
{
	g_autofree gchar       *dir = g_build_filename (base, "sculpts", NULL);
	g_autofree gchar       *stem = g_ascii_strdown (lrg_node_get_name (node), -1);
	g_autofree gchar       *path = NULL;
	g_autoptr(LrgMeshData)  mesh = node_mesh (editor, node, error);
	gchar                  *c;
	guint                   i;

	if (mesh == NULL)
		return NULL;

	for (c = stem; *c != '\0'; c++)
		if (!g_ascii_isalnum (*c))
			*c = '-';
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

/* The sculpt of a file, read from @source when it is not open yet. */
static File *
open_file (LrgEditor    *editor,
           const gchar  *path,
           const gchar  *source,
           GError      **error)
{
	Store                    *store = store_of (editor);
	File                     *file = (File *) g_hash_table_lookup (store->files, path);
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(LrgMeshSculpt)  sculpt = NULL;
	gchar                    *contents = NULL;
	gsize                     length = 0;

	if (file != NULL)
		return file;
	if (!g_file_get_contents (source, &contents, &length, error))
		return NULL;
	bytes = g_bytes_new_take (contents, length);
	sculpt = lrg_mesh_sculpt_new_from_bytes (bytes, NULL, error);
	if (sculpt == NULL)
	{
		g_prefix_error (error, "%s: ", source);
		return NULL;
	}
	lrg_mesh_sculpt_set_settings (sculpt, store->settings);
	file = g_new0 (File, 1);
	file->path = g_strdup (path);
	file->saved = lrg_mesh_sculpt_get_revision (sculpt);
	file->sculpt = (LrgMeshSculpt *) g_steal_pointer (&sculpt);
	g_hash_table_insert (store->files, file->path, file);
	return file;
}

LrgSculptComponent *
lrg_editor_sculptor_open (LrgEditor  *editor,
                          LrgNode    *node,
                          GError    **error)
{
	g_autofree gchar *path = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (LRG_IS_NODE (node), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!lrg_editor_sculptor_can_open (editor, node))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Node '%s' does not show a mesh",
		             lrg_node_get_name (node));
		return NULL;
	}
	path = sculpt_path (editor, node);
	if (path == NULL)
	{
		g_autoptr(LrgNodeVisual)  visual = NULL;
		g_autofree gchar         *dir = file_dir (editor);

		if (dir == NULL)
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME,
			             "Sculpting '%s' makes a new file: save the level or open a project first, so that it has a place",
			             lrg_node_get_name (node));
			return NULL;
		}
		path = make_file (editor, node, dir, error);
		if (path == NULL)
			return NULL;
		visual = lrg_node_visual_copy (lrg_node_get_visual (node));
		lrg_node_visual_set_kind (visual, LRG_NODE_VISUAL_MESH_ASSET);
		/* path is dir/sculpts/NAME.rmesh; dir may be the root folder */
		lrg_node_visual_set_asset (visual, strrchr (path, G_DIR_SEPARATOR) - strlen ("sculpts"));
		lrg_editor_set_visual (editor, node, visual);
	}
	if (open_file (editor, path, path, error) == NULL)
		return NULL;
	return lrg_editor_sculptor_get_component (editor, node);
}

gboolean
editor_sculptor_hits (LrgEditor    *editor,
                      LrgNode      *node,
                      const gfloat *origin,
                      const gfloat *direction)
{
	g_autofree gchar         *path = sculpt_path (editor, node);
	g_autoptr(LrgMeshData)    mesh = NULL;
	g_autoptr(LrgMeshSculpt)  sculpt = NULL;
	Entry                    *entry;
	gfloat                    world[16];
	gboolean                  hit;

	/* opening that one changes nothing, and the stroke looks by itself */
	if (path != NULL)
		return TRUE;
	if (!lrg_editor_sculptor_can_open (editor, node))
		return FALSE;
	mesh = node_mesh (editor, node, NULL);
	sculpt = mesh != NULL ? lrg_mesh_sculpt_new (mesh, NULL) : NULL;
	/* opening it tells what is wrong */
	if (sculpt == NULL)
		return TRUE;
	entry = entry_new (node);
	lrg_sculpt_component_set_sculpt (entry->comp, sculpt);
	lrg_editor_node_get_world_matrix (node, world);
	lrg_entity3d_set_local_matrix (entry->entity, world);
	hit = lrg_sculpt_component_pick (entry->comp, origin, direction, NULL);
	entry_free (entry);
	return hit;
}

LrgSculptComponent *
lrg_editor_sculptor_get_component (LrgEditor *editor,
                                   LrgNode   *node)
{
	Store            *store;
	File             *file;
	Entry            *entry;
	g_autofree gchar *path = NULL;
	gfloat            world[16];

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (LRG_IS_NODE (node), NULL);

	store = store_of (editor);
	if (g_hash_table_size (store->files) == 0)
		return NULL;
	path = sculpt_path (editor, node);
	file = path != NULL ? (File *) g_hash_table_lookup (store->files, path) : NULL;
	/* shows something else: perhaps only until a redo */
	if (file == NULL)
		return NULL;
	entry = (Entry *) g_hash_table_lookup (store->entries, node);
	if (entry == NULL)
	{
		entry = entry_new (node);
		g_hash_table_insert (store->entries, node, entry);
		g_object_weak_ref (G_OBJECT (node), node_gone, store);
	}
	if (entry->file != file)
	{
		/* nobody goes on with a stroke on the shape before */
		lrg_sculpt_component_cancel_stroke (entry->comp);
		lrg_sculpt_component_set_sculpt (entry->comp, file->sculpt);
		entry->file = file;
	}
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
	File                  *file;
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
	file = entry->file;
	sculpt = file->sculpt;
	/* a new step ends what could be redone, so it is the last there is */
	if (sculpt->history_at != sculpt->history->len || last_step (sculpt) == 0 ||
	    last_step (sculpt) == file->last_step)
		return FALSE;
	file->last_step = last_step (sculpt);
	step = (SculptStep *) g_object_new (SCULPT_TYPE_STEP, NULL);
	step->sculpt = (LrgMeshSculpt *) g_object_ref (sculpt);
	step->step = file->last_step;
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
	Store         *store;
	GHashTableIter iter;
	gpointer       value;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), FALSE);

	/* asked of every editor all the time: do not make a store for it */
	store = (Store *) g_object_get_data (G_OBJECT (editor), STORE_KEY);
	if (store == NULL)
		return FALSE;
	g_hash_table_iter_init (&iter, store->files);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		if (is_unsaved ((const File *) value))
			return TRUE;
	return FALSE;
}

GPtrArray *
editor_sculptor_list_unsaved (LrgEditor *editor)
{
	GPtrArray     *paths = g_ptr_array_new_with_free_func (g_free);
	GHashTableIter iter;
	gpointer       value;

	g_hash_table_iter_init (&iter, store_of (editor)->files);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		if (is_unsaved ((const File *) value))
			g_ptr_array_add (paths, g_strdup (((const File *) value)->path));
	g_ptr_array_sort_values (paths, (GCompareFunc) g_strcmp0);
	return paths;
}

/* Writes the sculpt of @file to @path. */
static gboolean
write_file (File         *file,
            const gchar  *path,
            GError      **error)
{
	g_autoptr(GBytes)  bytes = lrg_mesh_sculpt_save (file->sculpt, NULL);
	g_autofree gchar  *dir = g_path_get_dirname (path);

	if (g_mkdir_with_parents (dir, 0755) != 0)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot create %s", dir);
		return FALSE;
	}
	return g_file_set_contents (path, (const gchar *) g_bytes_get_data (bytes, NULL),
	                            (gssize) g_bytes_get_size (bytes), error);
}

gboolean
lrg_editor_sculptor_save_all (LrgEditor  *editor,
                              GError    **error)
{
	Store         *store;
	GHashTableIter iter;
	gpointer       value;
	gboolean       ok = TRUE;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	store = (Store *) g_object_get_data (G_OBJECT (editor), STORE_KEY);
	if (store == NULL)
		return TRUE;
	/* one that cannot be written does not keep the others from it */
	g_hash_table_iter_init (&iter, store->files);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		File              *file = (File *) value;
		g_autoptr(GError)  local = NULL;

		if (!is_unsaved (file))
			continue;
		if (file->sculpt->in_stroke)
			g_set_error (&local, G_IO_ERROR, G_IO_ERROR_BUSY, "%s was not saved: a stroke is not finished", file->path);
		else if (write_file (file, file->path, &local))
		{
			file->saved = lrg_mesh_sculpt_get_revision (file->sculpt);
			file->saved_state = state_of (file->sculpt);
		}
		if (local != NULL && ok)
		{
			ok = FALSE;
			g_propagate_error (error, (GError *) g_steal_pointer (&local));
		}
	}
	return ok;
}

/* ==========================================================================
 * Autosave
 * ========================================================================== */

gboolean
editor_sculptor_autosave (LrgEditor           *editor,
                          EditorAutosaveMode   mode,
                          EditorAutosaveName   name,
                          gpointer             user_data,
                          GError             **error)
{
	Store         *store = (Store *) g_object_get_data (G_OBJECT (editor), STORE_KEY);
	GHashTableIter iter;
	gpointer       value;
	gboolean       ok = TRUE;

	if (store == NULL)
		return TRUE;
	g_hash_table_iter_init (&iter, store->files);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		File             *file = (File *) value;
		g_autofree gchar *path = name (file->path, user_data);
		guint64           revision = lrg_mesh_sculpt_get_revision (file->sculpt);

		if (path == NULL)
			continue;
		/* what was undone since must not come back with the level */
		if (mode == EDITOR_AUTOSAVE_DROP || !is_unsaved (file))
		{
			g_unlink (path);
			file->autosaved = 0;
		}
		else if (mode == EDITOR_AUTOSAVE_WRITE && !file->sculpt->in_stroke && file->autosaved != revision)
		{
			if (write_file (file, path, ok ? error : NULL))
				file->autosaved = revision;
			else
				ok = FALSE;
		}
	}
	return ok;
}

gchar *
editor_sculptor_get_path (LrgEditor *editor,
                          LrgNode   *node)
{
	return sculpt_path (editor, node);
}

gboolean
editor_sculptor_restore (LrgEditor    *editor,
                         LrgNode      *node,
                         const gchar  *autosave,
                         GError      **error)
{
	g_autofree gchar *path = sculpt_path (editor, node);
	File             *file;

	g_return_val_if_fail (path != NULL, FALSE);

	/* another node showed it already */
	if (g_hash_table_contains (store_of (editor)->files, path))
		return TRUE;
	file = open_file (editor, path, autosave, error);
	if (file == NULL)
		return FALSE;
	/* the shape is not the one on disk */
	file->saved = G_MAXUINT64;
	file->saved_state = STATE_UNKNOWN;
	return TRUE;
}
