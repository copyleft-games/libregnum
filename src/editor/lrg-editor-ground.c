/* lrg-editor-ground.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ground that gives in the editor, without any window.
 *
 * The ground of the level stands in a world of its own ("the stage"): a copy of the
 * ground3d, of its beds and of the terrain that it follows.  It is made anew when one of
 * them changes, so a brush, a dry run and the picture all ask the same LrgGround that the
 * game will make.  Whatever is done to it is either made its shape (an undo step), or gone
 * after lrg_ground_clear().
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <gio/gio.h>

#include "lrg-editor-ground-private.h"
#include "lrg-editor-bench-private.h"
#include "lrg-editor-command.h"
#include "lrg-editor-math.h"
#include "../automotive/lrg-vehicle-systems.h"
#include "../core/lrg-engine.h"
#include "../ground/lrg-ground-component-private.h"
#include "../ground/lrg-ground-private.h"
#include "../level/lrg-level-instantiate.h"
#include "../level/lrg-level.h"
#include "../level/lrg-node-visual.h"
#include "../world3d/components/lrg-terrain-component.h"
#ifdef LRG_BUILD_EDITOR_UI
#include "ui/lrg-editor-terrain-panel.h"
#endif

#define STORE_KEY   "lrg-editor-ground"
#define GROUND_NAME "ground"
#define REST        (300 * G_TIME_SPAN_MILLISECOND)      /* after the last change of a terrain */
#define TICK        (1.0 / 60.0)
#define SETTLE      (600u)           /* ticks that a stroke or a dry run may slide for */
#define SPACING     (0.25)           /* of the radius, between two dabs */
#define MOST_DABS   (4096u)          /* of one call */

/* ==========================================================================
 * Things to add
 * ========================================================================== */

typedef struct
{
	EditorGroundItem is;
	const gchar     *name;
	const gchar     *components;
} Item;

#define BED(name) EDITOR_GROUND_PATCH ":size-x=8;size-z=8;soil=" name

static const Item items[] = {
	{ { "ground-yard", "Ground with Beds", "40 x 40 m of loam, with beds of sand, mud and gravel in it" }, "Ground", EDITOR_GROUND_TYPE ":size-x=40;size-z=40" },
	{ { "ground-field", "Ground", "40 x 40 m of loam that gives" }, "Ground", EDITOR_GROUND_TYPE ":size-x=40;size-z=40" },
	{ { NULL, NULL, NULL }, NULL, NULL },
	{ { "ground-bed-sand", "Sand Bed", "0.4 m of sand" }, "Sand Bed", BED ("sand") ";depth=0.4;blend=1.5" },
	{ { "ground-bed-gravel", "Gravel Bed", "0.3 m of gravel" }, "Gravel Bed", BED ("gravel") ";depth=0.3;blend=1" },
	{ { "ground-bed-loam", "Loam Bed", "0.5 m of loam" }, "Loam Bed", BED ("loam") ";depth=0.5;blend=1" },
	{ { "ground-bed-clay", "Clay Bed", "0.5 m of clay" }, "Clay Bed", BED ("clay") ";depth=0.5;blend=1" },
	{ { "ground-bed-mud", "Mud Bed", "0.3 m of mud that a car gets stuck in" }, "Mud Bed", BED ("mud") ";depth=0.3;blend=1.5" },
	{ { "ground-bed-snow", "Snow Bed", "0.3 m of fresh snow" }, "Snow Bed", BED ("snow") ";depth=0.3;blend=2" }
};

static EditorGroundItem listed[G_N_ELEMENTS (items)];

const EditorGroundItem *
editor_ground_items (guint *out_n)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (items); i++)
		listed[i] = items[i].is;
	*out_n = G_N_ELEMENTS (items);
	return listed;
}

static const Item *
item_of (const gchar *id)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (items); i++)
		if (items[i].is.id != NULL && g_strcmp0 (items[i].is.id, id) == 0)
			return &items[i];
	return NULL;
}

gboolean
editor_ground_has_item (const gchar *id)
{
	return item_of (id) != NULL;
}

const gchar *
editor_ground_soil_name (guint soil)
{
	static const gchar *const names[] = { "sand", "gravel", "loam", "clay", "mud", "snow" };

	return soil < G_N_ELEMENTS (names) ? names[soil] : "?";
}

static LrgNode *
make_node (const Item *item)
{
	static const gfloat none[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

	return editor_air_make_node (item->name, item->components, none, none);
}

/* The index of its component of that type, or -1 */
static gint
index_of (LrgNode     *node,
          const gchar *type)
{
	GPtrArray *all = lrg_node_get_components (node);
	guint      i;

	for (i = 0; all != NULL && i < all->len; i++)
		if (g_strcmp0 (lrg_component_desc_get_type_name (g_ptr_array_index (all, i)), type) == 0)
			return (gint) i;
	return -1;
}

static LrgComponentDesc *
desc_of (LrgNode     *node,
         const gchar *type)
{
	const gint index = index_of (node, type);

	return index < 0 ? NULL : g_ptr_array_index (lrg_node_get_components (node), (guint) index);
}

typedef struct
{
	const gchar *type;           /* of a component */
	const gchar *terrain;        /* or: the name of a node that shows one; "" for any */
	gboolean     hidden;         /* also what is not there in a game */
	GPtrArray   *out;
} Search;

static void
search (LrgNode *node,
        Search  *what)
{
	GPtrArray     *children = lrg_node_get_children (node);
	LrgNodeVisual *visual = lrg_node_get_visual (node);
	guint          i;

	if (!what->hidden && !lrg_node_get_visible (node))
		return;
	if (what->type != NULL && index_of (node, what->type) >= 0)
		g_ptr_array_add (what->out, node);
	if (what->terrain != NULL && visual != NULL && lrg_node_visual_get_kind (visual) == LRG_NODE_VISUAL_TERRAIN &&
	    (*what->terrain == '\0' || g_strcmp0 (lrg_node_get_name (node), what->terrain) == 0))
		g_ptr_array_add (what->out, node);
	for (i = 0; children != NULL && i < children->len; i++)
		search (g_ptr_array_index (children, i), what);
}

static GPtrArray *
find_all (LrgEditor   *editor,
          const gchar *type,
          const gchar *terrain,
          gboolean     hidden)
{
	LrgLevel *level = lrg_editor_get_level (editor);
	Search    what = { type, terrain, hidden, g_ptr_array_new () };

	if (level != NULL)
		search (lrg_level_get_root (level), &what);
	return what.out;
}

GPtrArray *
editor_ground_find_all (LrgEditor   *editor,
                        const gchar *type)
{
	return find_all (editor, type, NULL, TRUE);
}

LrgNode *
editor_ground_node (LrgEditor *editor)
{
	g_autoptr(GPtrArray) all = find_all (editor, EDITOR_GROUND_TYPE, NULL, FALSE);

	return all->len > 0 ? g_ptr_array_index (all, 0) : NULL;
}

/* A ground at @at.  When a terrain is there it follows that. */
static LrgNode *
insert_ground (LrgEditor    *editor,
               const Item   *item,
               const gfloat *at,
               LrgNode      *parent)
{
	g_autoptr(GPtrArray) terrains = find_all (editor, NULL, "", FALSE);
	g_autoptr(LrgNode)   node = make_node (item);

	if (terrains->len > 0 && lrg_node_get_name (g_ptr_array_index (terrains, 0)) != NULL)
		lrg_component_desc_set_string (desc_of (node, EDITOR_GROUND_TYPE), "terrain", lrg_node_get_name (g_ptr_array_index (terrains, 0)));
	lrg_node_set_location_xyz (node, at[0], at[1], at[2]);
	lrg_editor_insert_node (editor, node, parent, -1);
	return node;         /* the level holds it */
}

LrgNode *
editor_ground_create (LrgEditor    *editor,
                      const gchar  *id,
                      const gfloat *at,
                      LrgNode      *parent)
{
	static const guint        beds[] = { 3, 7, 4 };        /* sand, mud, gravel */
	const Item               *item = item_of (id);
	const gboolean            bed = item != NULL && g_str_has_prefix (id, "ground-bed-");
	LrgNode                  *made;
	guint                     i;

	if (item == NULL || lrg_editor_get_level (editor) == NULL)
		return NULL;
	lrg_editor_begin_group (editor, "Add Ground");
	/* a bed lies in ground */
	if (bed && editor_ground_node (editor) == NULL)
		(void) insert_ground (editor, &items[1], at, NULL);
	if (bed)
	{
		g_autoptr(LrgNode) node = make_node (item);

		lrg_node_set_location_xyz (node, at[0], at[1], at[2]);
		lrg_editor_insert_node (editor, node, parent, -1);
		made = node;
	}
	else
		made = insert_ground (editor, item, at, parent);
	for (i = 0; strcmp (id, "ground-yard") == 0 && i < G_N_ELEMENTS (beds); i++)
	{
		g_autoptr(LrgNode) node = make_node (&items[beds[i]]);

		lrg_node_set_location_xyz (node, 11.0f * ((gfloat) i - 1.0f), 0.0f, 0.0f);
		lrg_editor_insert_node (editor, node, made, -1);
	}
	lrg_editor_select (editor, made, FALSE);
	lrg_editor_end_group (editor);
	return made;
}

/* ==========================================================================
 * In the inspector
 * ========================================================================== */

static const EditorAirField fields[] = {
	{ EDITOR_GROUND_TYPE, "size-x", "Along x (m)", "Ground", "range:1,512,1" },
	{ EDITOR_GROUND_TYPE, "size-z", "Along z (m)", "Ground", "range:1,512,1" },
	{ EDITOR_GROUND_TYPE, "soil", "Soil", "Ground", NULL },
	{ EDITOR_GROUND_TYPE, "depth", "Thickness (m)", "Ground", "range:0,10,0.05" },
	{ EDITOR_GROUND_TYPE, "firmness", "Firmness", "Ground", "range:0.001,10,0.01" },
	{ EDITOR_GROUND_TYPE, "terrain", "Follows terrain", "Ground", NULL },
	{ EDITOR_GROUND_TYPE, "cell", "Columns every (m)", "Ground", "range:0.02,2,0.01" },
	{ EDITOR_GROUND_TYPE, "shaped", "Shaped by", "Ground", NULL },
	{ EDITOR_GROUND_TYPE, "solid", "Bears bodies", "In the Game", NULL },
	{ EDITOR_GROUND_TYPE, "drawn", "Drawn", "In the Game", NULL },
	{ EDITOR_GROUND_TYPE, "prints", "Treads leave prints", "In the Game", NULL },
	{ EDITOR_GROUND_TYPE, "spray", "Spray of wheels", "In the Game", "range:0,1,0.05" },
	{ EDITOR_GROUND_PATCH, "soil", "Soil", "Bed", NULL },
	{ EDITOR_GROUND_PATCH, "depth", "Thickness (m)", "Bed", "range:0,10,0.05" },
	{ EDITOR_GROUND_PATCH, "size-x", "Along x (m)", "Bed", "range:0,512,0.5" },
	{ EDITOR_GROUND_PATCH, "size-z", "Along z (m)", "Bed", "range:0,512,0.5" },
	{ EDITOR_GROUND_PATCH, "blend", "Runs out over (m)", "Bed", "range:0,50,0.1" }
};

static const EditorAirPreset presets[] = {
	{ EDITOR_GROUND_TYPE, "Field: half a metre of loam", "soil=loam;depth=0.5" },
	{ EDITOR_GROUND_TYPE, "Building site: two metres of clay", "soil=clay;depth=2" },
	{ EDITOR_GROUND_TYPE, "Beach: a metre of sand", "soil=sand;depth=1" },
	{ EDITOR_GROUND_TYPE, "Winter: snow", "soil=snow;depth=0.3" },
	{ EDITOR_GROUND_TYPE, "Hard, only beds give", "depth=0" },
	{ EDITOR_GROUND_TYPE, "Fine: a column every 5 cm", "cell=0.05" },
	{ EDITOR_GROUND_TYPE, "Coarse: a column every 25 cm", "cell=0.25" },
	{ EDITOR_GROUND_PATCH, "Mud hole", "soil=mud;depth=0.3;blend=1.5" },
	{ EDITOR_GROUND_PATCH, "Deep mud", "soil=mud;depth=0.8;blend=2" },
	{ EDITOR_GROUND_PATCH, "Sand pit", "soil=sand;depth=0.4;blend=1.5" },
	{ EDITOR_GROUND_PATCH, "Gravel trap", "soil=gravel;depth=0.4;blend=1" },
	{ EDITOR_GROUND_PATCH, "Snow drift", "soil=snow;depth=0.6;blend=3" }
};

gboolean
editor_ground_is_type (const gchar *type)
{
	return g_strcmp0 (type, EDITOR_GROUND_TYPE) == 0 || g_strcmp0 (type, EDITOR_GROUND_PATCH) == 0;
}

const EditorAirField *
editor_ground_field (const gchar *type,
                     const gchar *property)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		if (g_strcmp0 (fields[i].type, type) == 0 && g_strcmp0 (fields[i].property, property) == 0)
			return &fields[i];
	return NULL;
}

const EditorAirPreset *
editor_ground_presets (const gchar *type,
                       guint       *out_n)
{
	const EditorAirPreset *first = NULL;
	guint                  i;

	*out_n = 0;
	for (i = 0; i < G_N_ELEMENTS (presets); i++)
		if (g_strcmp0 (presets[i].type, type) == 0)
		{
			if (first == NULL)
				first = &presets[i];
			(*out_n)++;
		}
	return first;
}

/* ==========================================================================
 * The store
 * ========================================================================== */

/* One .rground file */
typedef struct
{
	gchar          *path;        /* where it is, or will be */
	LrgGroundShape *shape;       /* NULL: none, or it cannot be read */
	LrgGroundShape *saved;       /* what the file has */
	gchar          *error;       /* why it cannot be read */
	gboolean        ours;        /* made by this editor: its name may be taken again */
	gsize           bytes;       /* that @weighed takes */
	LrgGroundShape *weighed;
} File;

typedef struct
{
	LrgEditor          *editor;      /* not owned: it owns this */
	LrgWorld3DRenderer *resolver;    /* weak */
	GHashTable         *files;       /* path to File */
	guint               revision;

	/* the stage */
	LrgWorld3D         *world;
	LrgGroundComponent *component;   /* of that */
	LrgEntity3D        *terrain;     /* of the terrain store, lent to it */
	LrgTerrainAsset    *asset;       /* whose changes it hears */
	gulong              asset_id;
	gint64              asset_changed;       /* 0: it did not */
	gchar              *signature;
	gchar              *trouble;

	/* what is done to it now */
	gboolean            stroking;
	LrgGroundBrush      brush;
	gdouble             last[2];
	gboolean            has_last;
	guint               dabs;
	gboolean            tried;
	LrgGroundEjecta    *ejecta;
	gboolean            flies;
} Store;

static void
file_free (gpointer data)
{
	File *file = data;

	g_free (file->path);
	g_free (file->error);
	g_clear_object (&file->shape);
	g_clear_object (&file->saved);
	g_clear_object (&file->weighed);
	g_free (file);
}

static void
on_terrain_changed (Store *store)
{
	store->asset_changed = g_get_monotonic_time ();
}

/* Whatever was going on on it is gone too. */
static void
drop_stage (Store *store)
{
	g_clear_object (&store->ejecta);
	store->stroking = store->tried = store->flies = FALSE;
	if (store->component != NULL)
		/* it gives back the hole that it cut into the terrain */
		_lrg_ground_component_give_shape (store->component, NULL);
	store->component = NULL;
	if (store->terrain != NULL)
		(void) lrg_world3d_remove_entity (store->world, store->terrain);
	g_clear_object (&store->terrain);
	if (store->asset != NULL)
		g_signal_handler_disconnect (store->asset, store->asset_id);
	g_clear_object (&store->asset);
	store->asset_changed = 0;
	g_clear_object (&store->world);
	g_clear_pointer (&store->signature, g_free);
	g_clear_pointer (&store->trouble, g_free);
	store->revision++;
}

static void
store_free (gpointer data)
{
	Store *store = data;

	drop_stage (store);
	g_clear_weak_pointer (&store->resolver);
	g_hash_table_unref (store->files);
	g_free (store);
}

static void
on_level_replaced (LrgEditor *editor,
                   LrgLevel  *level,
                   Store     *store)
{
	drop_stage (store);
	g_hash_table_remove_all (store->files);
}

static Store *
store_of (LrgEditor *editor)
{
	Store *store = g_object_get_data (G_OBJECT (editor), STORE_KEY);

	if (store == NULL)
	{
		store = g_new0 (Store, 1);
		store->editor = editor;
		store->files = g_hash_table_new_full (g_str_hash, g_str_equal, NULL, file_free);
		g_object_set_data_full (G_OBJECT (editor), STORE_KEY, store, store_free);
		g_signal_connect (editor, "level-replaced", G_CALLBACK (on_level_replaced), store);
	}
	return store;
}

void
editor_ground_set_resolver (LrgEditor          *editor,
                            LrgWorld3DRenderer *resolver)
{
	g_set_weak_pointer (&store_of (editor)->resolver, resolver);
}

/* ---- files ---- */

static gchar *
path_of (LrgEditor   *editor,
         const gchar *name)
{
	const gchar      *level = lrg_editor_get_path (editor);
	g_autofree gchar *dir = NULL;

	if (level == NULL || g_path_is_absolute (name))
		return g_strdup (name);
	dir = g_path_get_dirname (level);
	return g_build_filename (dir, name, NULL);
}

static File *
file_at (Store       *store,
         const gchar *path)
{
	File *file = g_hash_table_lookup (store->files, path);

	if (file == NULL)
	{
		file = g_new0 (File, 1);
		file->path = g_strdup (path);
		g_hash_table_insert (store->files, file->path, file);
	}
	return file;
}

/* The file of the ground, read when it was not yet.  NULL: it names none. */
static File *
file_of (Store   *store,
         LrgNode *node)
{
	const gchar      *name = node != NULL ? editor_air_word (desc_of (node, EDITOR_GROUND_TYPE), "shaped", "") : "";
	g_autofree gchar *path = NULL;
	File             *file;

	if (*name == '\0')
		return NULL;
	path = path_of (store->editor, name);
	file = g_hash_table_lookup (store->files, path);
	if (file == NULL)
	{
		g_autoptr(GError) error = NULL;

		file = file_at (store, path);
		file->shape = lrg_ground_shape_new_from_file (path, &error);
		if (file->shape != NULL)
			file->saved = g_object_ref (file->shape);
		else
			file->error = g_strdup (error->message);
	}
	return file;
}

/* A name beside the level that nothing has yet */
static gchar *
new_name (Store *store)
{
	g_autofree gchar *base = g_path_get_basename (lrg_editor_get_path (store->editor));
	gchar            *dot = strrchr (base, '.');
	guint             i;

	if (dot != NULL && dot != base)
		*dot = '\0';
	for (i = 1;; i++)
	{
		g_autofree gchar *name = i == 1u ? g_strconcat (base, ".rground", NULL) : g_strdup_printf ("%s-%u.rground", base, i);
		g_autofree gchar *path = path_of (store->editor, name);
		File             *file = g_hash_table_lookup (store->files, path);

		if (file != NULL ? file->ours && file->shape == NULL : !g_file_test (path, G_FILE_TEST_EXISTS))
			return g_steal_pointer (&name);
	}
}

/* ---- undo ---- */

#define SHAPE_TYPE_UNDO (shape_undo_get_type ())
G_DECLARE_FINAL_TYPE (ShapeUndo, shape_undo, SHAPE, UNDO, GObject)

/* A step in the history: which shape a file has before and after it */
struct _ShapeUndo
{
	GObject         parent_instance;

	LrgEditor      *editor;      /* weak */
	gchar          *path;
	LrgGroundShape *before;
	LrgGroundShape *after;
	gboolean        applied;
};

G_DEFINE_FINAL_TYPE (ShapeUndo, shape_undo, G_TYPE_OBJECT)

static void
shape_undo_set_property (GObject      *object,
                         guint         prop_id,
                         const GValue *value,
                         GParamSpec   *pspec)
{
	ShapeUndo      *self = SHAPE_UNDO (object);
	LrgGroundShape *is;
	File           *file;

	if (prop_id != 1)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	self->applied = g_value_get_boolean (value);
	if (self->editor == NULL)
		return;
	file = file_at (store_of (self->editor), self->path);
	is = self->applied ? self->after : self->before;
	g_set_object (&file->shape, is);
	g_clear_pointer (&file->error, g_free);
}

static void
shape_undo_get_property (GObject    *object,
                         guint       prop_id,
                         GValue     *value,
                         GParamSpec *pspec)
{
	if (prop_id == 1)
		g_value_set_boolean (value, SHAPE_UNDO (object)->applied);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
shape_undo_finalize (GObject *object)
{
	ShapeUndo *self = SHAPE_UNDO (object);

	g_clear_weak_pointer (&self->editor);
	g_clear_object (&self->before);
	g_clear_object (&self->after);
	g_free (self->path);
	G_OBJECT_CLASS (shape_undo_parent_class)->finalize (object);
}

static void
shape_undo_class_init (ShapeUndoClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->set_property = shape_undo_set_property;
	object_class->get_property = shape_undo_get_property;
	object_class->finalize = shape_undo_finalize;
	g_object_class_install_property (object_class, 1, g_param_spec_boolean ("applied", NULL, NULL, FALSE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
shape_undo_init (ShapeUndo *self)
{
}

static void
execute_shape (Store          *store,
               File           *file,
               LrgGroundShape *after,
               const gchar    *label)
{
	g_autoptr(ShapeUndo) undo = g_object_new (SHAPE_TYPE_UNDO, NULL);
	g_auto(GValue)       no = G_VALUE_INIT;
	g_auto(GValue)       yes = G_VALUE_INIT;
	LrgEditorCommand    *command;

	g_set_weak_pointer (&undo->editor, store->editor);
	undo->path = g_strdup (file->path);
	undo->before = file->shape != NULL ? g_object_ref (file->shape) : NULL;
	undo->after = g_object_ref (after);
	g_value_init (&no, G_TYPE_BOOLEAN);
	g_value_init (&yes, G_TYPE_BOOLEAN);
	g_value_set_boolean (&yes, TRUE);
	command = lrg_editor_command_new_set_property (G_OBJECT (undo), "applied", &no, &yes);
	lrg_editor_command_set_label (command, label);
	lrg_editor_execute (store->editor, command);
}

/* ==========================================================================
 * The stage
 * ========================================================================== */

/* Whether a terrain at that place can be cut: _lrg_terrain_component_set_cut() */
static gboolean
stands_straight (const gfloat *m)
{
	return fabsf (m[1]) + fabsf (m[2]) + fabsf (m[4]) + fabsf (m[6]) + fabsf (m[8]) + fabsf (m[9]) <= 1e-5f && m[0] > 0.0f && m[10] > 0.0f;
}

static LrgNode *
terrain_node (LrgEditor *editor,
              LrgNode   *ground)
{
	const gchar          *name = editor_air_word (desc_of (ground, EDITOR_GROUND_TYPE), "terrain", "");
	g_autoptr(GPtrArray)  all = *name != '\0' ? find_all (editor, NULL, name, FALSE) : NULL;

	return all != NULL && all->len > 0 ? g_ptr_array_index (all, 0) : NULL;
}

/* The one that the scene shows, for its cut and its asset are one */
static LrgTerrainComponent *
terrain_of (Store   *store,
            LrgNode *ground)
{
#ifdef LRG_BUILD_EDITOR_UI
	LrgNode *node = terrain_node (store->editor, ground);
	gfloat   m[16];

	if (node == NULL)
		return NULL;
	lrg_editor_node_get_world_matrix (node, m);
	return stands_straight (m) ? (LrgTerrainComponent *) lrg_editor_terrain_node_component (store->editor, store->resolver, node) : NULL;
#else
	return NULL;
#endif
}

static void
sign (GString     *out,
      LrgNode     *node,
      const gchar *type)
{
	LrgComponentDesc *desc = desc_of (node, type);
	GList            *keys = lrg_component_desc_get_sorted_keys (desc);
	GList            *l;
	gfloat            m[16];
	guint             i;

	lrg_editor_node_get_world_matrix (node, m);
	for (i = 0; i < 16u; i++)
		g_string_append_printf (out, "%a ", (gdouble) m[i]);
	for (l = keys; l != NULL; l = l->next)
	{
		g_autofree gchar *text = NULL;

		if (strcmp (l->data, "shaped") == 0)
			continue;
		text = g_strdup_value_contents (lrg_component_desc_get_value (desc, l->data));
		g_string_append_printf (out, "%s=%s;", (const gchar *) l->data, text);
	}
	g_list_free (keys);
	g_string_append_c (out, '\n');
}

/* A node of the stage: that component of @node, and nothing else */
static void
add_copy (LrgLevel    *level,
          LrgNode     *node,
          const gchar *type,
          const gchar *name,
          gboolean     flat)
{
	g_autoptr(LrgNode)          copy = lrg_node_new (name);
	g_autoptr(LrgComponentDesc) desc = lrg_component_desc_copy (desc_of (node, type));

	(void) lrg_component_desc_remove (desc, "shaped");
	if (flat)
		(void) lrg_component_desc_remove (desc, "terrain");
	lrg_node_add_component (copy, desc);
	lrg_node_add_child (lrg_level_get_root (level), copy);
}

/* What is on the stage stands where the level has it: a node knows no matrix, but its
 * entity does. */
static void
place (LrgWorld3D *world,
       GType       type,
       GPtrArray  *nodes)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, type);
	guint                i;

	for (i = 0; all != NULL && i < all->len; i++)
	{
		LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (all, i));
		const guint  which = (guint) g_ascii_strtoull (lrg_entity3d_get_name (entity) + strlen (GROUND_NAME), NULL, 10);
		gfloat       m[16];

		lrg_editor_node_get_world_matrix (g_ptr_array_index (nodes, which), m);
		lrg_entity3d_set_local_matrix (entity, m);
	}
}

static void
build_stage (Store   *store,
             LrgNode *node)
{
	g_autoptr(LrgLevel)   level = lrg_level_new (GROUND_NAME);
	g_autoptr(GPtrArray)  beds = find_all (store->editor, EDITOR_GROUND_PATCH, NULL, FALSE);
	g_autoptr(GPtrArray)  self = g_ptr_array_new ();
	g_autoptr(GPtrArray)  made = NULL;
	g_autoptr(GError)     error = NULL;
	LrgTerrainComponent  *terrain = terrain_of (store, node);
	guint                 i;

	if (lrg_engine_get_registry (lrg_engine_get_default ()) == NULL && !lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		store->trouble = g_strdup (error->message);
		return;
	}
	add_copy (level, node, EDITOR_GROUND_TYPE, GROUND_NAME "0", terrain == NULL);
	for (i = 0; i < beds->len; i++)
	{
		g_autofree gchar *name = g_strdup_printf (GROUND_NAME "%u", i);

		add_copy (level, g_ptr_array_index (beds, i), EDITOR_GROUND_PATCH, name, FALSE);
	}
	store->world = lrg_world3d_new ();
	if (!lrg_level_instantiate_3d_with_base_dir (level, store->world, NULL, NULL, &error))
	{
		store->trouble = g_strdup (error->message);
		return;
	}
	g_ptr_array_add (self, node);
	place (store->world, LRG_TYPE_GROUND_COMPONENT, self);
	place (store->world, LRG_TYPE_GROUND_PATCH_COMPONENT, beds);
	if (terrain != NULL)
	{
		const gchar *name = editor_air_word (desc_of (node, EDITOR_GROUND_TYPE), "terrain", "");

		store->terrain = g_object_ref (lrg_component_get_entity (LRG_COMPONENT (terrain)));
		lrg_entity3d_set_name (store->terrain, name);
		lrg_world3d_add_entity (store->world, store->terrain);
		store->asset = g_object_ref (lrg_terrain_component_get_asset (terrain));
		store->asset_id = g_signal_connect_swapped (store->asset, "region-changed", G_CALLBACK (on_terrain_changed), store);
	}
	made = lrg_world3d_get_components_of_type (store->world, LRG_TYPE_GROUND_COMPONENT);
	if (made == NULL || made->len == 0)
		store->trouble = g_strdup ("The ground cannot be made");
	else
		store->component = g_ptr_array_index (made, 0);
}

static gboolean
is_changed (LrgGroundComponent *component)
{
	LrgGroundDrawing drawn;

	g_object_get (component, "drawn", &drawn, NULL);
	return drawn == LRG_GROUND_DRAWING_TOUCHED;
}

/* The ground has the shape that its file has. */
static void
give_shape (Store *store,
            File  *file)
{
	LrgGroundShape    *shape = file != NULL ? file->shape : NULL;
	LrgGround         *ground = lrg_ground_component_get_ground (store->component);
	g_autoptr(GError)  error = NULL;

	g_clear_pointer (&store->trouble, g_free);
	if (ground == NULL)
	{
		store->trouble = g_strdup ("The ground is switched off");
		return;
	}
	if (file != NULL && file->error != NULL)
		store->trouble = g_strdup_printf ("Its shape cannot be read: %s", file->error);
	else if (shape != NULL && fabs (lrg_ground_shape_get_cell (shape) - lrg_ground_get_cell (ground)) > 1e-9)
	{
		store->trouble = g_strdup_printf ("It was shaped with a column every %g m, and has one every %g m now",
		                                  lrg_ground_shape_get_cell (shape), lrg_ground_get_cell (ground));
		shape = NULL;
	}
	if (lrg_ground_get_shape (ground) == shape)
		return;
	store->stroking = store->tried = store->flies = FALSE;
	g_clear_object (&store->ejecta);
	/* what is drawn of a ground that only shows what was touched depends on its shape */
	if (is_changed (store->component))
		_lrg_ground_component_give_shape (store->component, shape);
	else if (!_lrg_ground_change_shape (ground, shape, &error))
		store->trouble = g_strdup (error->message);
	store->revision++;
}

/* The stage as the level is now. */
static gboolean
sync_stage (Store *store)
{
	LrgNode             *node = editor_ground_node (store->editor);
	g_autoptr(GString)   now = NULL;
	g_autoptr(GPtrArray) beds = NULL;
	LrgTerrainComponent *terrain;
	guint                i;

	if (node == NULL)
	{
		if (store->world != NULL)
			drop_stage (store);
		return FALSE;
	}
	now = g_string_new (NULL);
	sign (now, node, EDITOR_GROUND_TYPE);
	beds = find_all (store->editor, EDITOR_GROUND_PATCH, NULL, FALSE);
	for (i = 0; i < beds->len; i++)
		sign (now, g_ptr_array_index (beds, i), EDITOR_GROUND_PATCH);
	terrain = terrain_of (store, node);
	if (terrain != NULL)
	{
		gfloat m[16];

		lrg_entity3d_get_world_matrix (lrg_component_get_entity (LRG_COMPONENT (terrain)), m);
		g_string_append_printf (now, "%p %p", (gpointer) terrain, (gpointer) lrg_terrain_component_get_asset (terrain));
		for (i = 0; i < 16u; i++)
			g_string_append_printf (now, " %a", (gdouble) m[i]);
	}
	if (store->world == NULL || g_strcmp0 (store->signature, now->str) != 0 ||
	    (store->asset_changed != 0 && g_get_monotonic_time () - store->asset_changed > REST))
	{
		drop_stage (store);
		store->signature = g_string_free (g_steal_pointer (&now), FALSE);
		build_stage (store, node);
	}
	if (store->component == NULL)
		return FALSE;
	give_shape (store, file_of (store, node));
	return TRUE;
}

LrgGroundComponent *
editor_ground_get_component (LrgEditor *editor)
{
	Store *store = store_of (editor);

	return sync_stage (store) ? store->component : NULL;
}

LrgGround *
editor_ground_get (LrgEditor *editor)
{
	LrgGroundComponent *component = editor_ground_get_component (editor);

	return component != NULL ? lrg_ground_component_get_ground (component) : NULL;
}

gboolean
editor_ground_is_waiting (LrgEditor *editor)
{
	return store_of (editor)->asset_changed != 0;
}

guint
editor_ground_get_revision (LrgEditor *editor)
{
	return store_of (editor)->revision;
}

const gchar *
editor_ground_get_trouble (LrgEditor *editor)
{
	Store *store = store_of (editor);

	if (!sync_stage (store) && store->trouble == NULL)
		return "There is no ground3d in this level";
	return store->trouble;
}

gboolean
editor_ground_pick (LrgEditor    *editor,
                    const gfloat *origin,
                    const gfloat *direction,
                    gdouble      *out)
{
	LrgGround *ground = editor_ground_get (editor);
	gdouble    low[2];
	gdouble    high[2];
	gdouble    from = 0.0;
	gdouble    to = 1e4;
	gdouble    before;
	gdouble    t;
	gdouble    size = 0.0;
	guint      i;

	if (ground == NULL || !lrg_ground_component_get_area (store_of (editor)->component, &low[0], &low[1], &high[0], &high[1]))
		return FALSE;
	for (i = 0; i < 3u; i++)
		size += (gdouble) direction[i] * direction[i];
	size = sqrt (size);
	if (!(size > 1e-9))
		return FALSE;
	/* only what is over its area */
	for (i = 0; i < 2u; i++)
	{
		const gdouble d = direction[2u * i] / size;
		const gdouble a = origin[2u * i];

		if (fabs (d) < 1e-9)
		{
			if (a < low[i] || a > high[i])
				return FALSE;
			continue;
		}
		from = MAX (from, MIN ((low[i] - a) / d, (high[i] - a) / d));
		to = MIN (to, MAX ((low[i] - a) / d, (high[i] - a) / d));
	}
#define OVER(t) (origin[1] + (t) * direction[1] / size - lrg_ground_get_height (ground, origin[0] + (t) * direction[0] / size, origin[2] + (t) * direction[2] / size))
	if (from > to || OVER (from) < 0.0)
		return FALSE;
	/* far over it nothing is that steep */
	for (t = before = from;;)
	{
		const gdouble over = OVER (t);

		if (over <= 0.0)
			break;
		if (t >= to)
			return FALSE;
		before = t;
		t = MIN (t + CLAMP (0.4 * over, 0.5 * lrg_ground_get_cell (ground), 8.0), to);
	}
	for (i = 0; i < 24u; i++)
	{
		const gdouble middle = 0.5 * (before + t);

		if (OVER (middle) > 0.0)
			before = middle;
		else
			t = middle;
	}
#undef OVER
	for (i = 0; i < 3u; i++)
		out[i] = origin[i] + t * direction[i] / size;
	return TRUE;
}

/* ==========================================================================
 * Its shape
 * ========================================================================== */

static gsize
bytes_of (File *file)
{
	if (file->shape == NULL)
		return 0;
	if (file->weighed != file->shape)
	{
		g_autoptr(GBytes) bytes = lrg_ground_shape_to_bytes (file->shape);

		file->bytes = g_bytes_get_size (bytes);
		g_set_object (&file->weighed, file->shape);
	}
	return file->bytes;
}

LrgGroundShape *
editor_ground_get_shape (LrgEditor    *editor,
                         const gchar **out_name,
                         gboolean     *out_unsaved,
                         gsize        *out_bytes)
{
	LrgNode *node = editor_ground_node (editor);
	File    *file = file_of (store_of (editor), node);

	if (out_name != NULL)
		*out_name = file != NULL ? editor_air_word (desc_of (node, EDITOR_GROUND_TYPE), "shaped", "") : NULL;
	if (out_unsaved != NULL)
		*out_unsaved = file != NULL && file->shape != file->saved;
	if (out_bytes != NULL)
		*out_bytes = file != NULL ? bytes_of (file) : 0;
	return file != NULL ? file->shape : NULL;
}

gboolean
editor_ground_clear_shape (LrgEditor *editor)
{
	LrgNode *node = editor_ground_node (editor);

	if (node == NULL || *editor_air_word (desc_of (node, EDITOR_GROUND_TYPE), "shaped", "") == '\0')
		return FALSE;
	editor_ground_drop (editor);
	return lrg_editor_set_component_value (editor, node, (guint) index_of (node, EDITOR_GROUND_TYPE), "shaped", NULL, FALSE);
}

gboolean
editor_ground_save (LrgEditor    *editor,
                    const gchar  *path,
                    GError      **error)
{
	LrgNode          *node = editor_ground_node (editor);
	const gchar      *name = node != NULL ? editor_air_word (desc_of (node, EDITOR_GROUND_TYPE), "shaped", "") : "";
	g_autofree gchar *dir = NULL;
	g_autofree gchar *target = NULL;
	File             *file = file_of (store_of (editor), node);
	File             *there;
	gboolean          moved;

	/* one that could not be read stays as it is */
	if (file == NULL || file->shape == NULL)
		return TRUE;
	dir = g_path_get_dirname (path);
	target = g_path_is_absolute (name) ? g_strdup (name) : g_build_filename (dir, name, NULL);
	moved = strcmp (target, file->path) != 0;
	if (!moved && file->shape == file->saved)
		return TRUE;
	/* the level goes elsewhere, and what lies there may be of another one */
	if (moved && g_file_test (target, G_FILE_TEST_EXISTS))
	{
		g_autoptr(GBytes) mine = lrg_ground_shape_to_bytes (file->shape);
		g_autofree gchar *is = NULL;
		gsize             n = 0;

		if (!g_file_get_contents (target, &is, &n, error))
			return FALSE;
		if (n != g_bytes_get_size (mine) || memcmp (is, g_bytes_get_data (mine, NULL), n) != 0)
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_EXISTS, "Nothing is saved: the ground is shaped by %s, and there is another file of that name in %s", name, dir);
			return FALSE;
		}
	}
	if (!lrg_ground_shape_save_to_file (file->shape, target, error))
		return FALSE;
	there = file_at (store_of (editor), target);
	g_set_object (&there->shape, file->shape);
	g_set_object (&there->saved, file->shape);
	return TRUE;
}

void
editor_ground_give_play (LrgEditor  *editor,
                         LrgWorld3D *world)
{
	Store                *store = store_of (editor);
	File                 *file = file_of (store, editor_ground_node (editor));
	g_autoptr(GPtrArray)  all = NULL;

	if (file == NULL || file->shape == NULL || file->shape == file->saved)
		return;
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_GROUND_COMPONENT);
	if (all != NULL && all->len > 0)
		_lrg_ground_component_give_shape (g_ptr_array_index (all, 0), file->shape);
}

/* ==========================================================================
 * Strokes
 * ========================================================================== */

/* Until nothing slides, but not for ever */
static gboolean
settle (LrgGround *ground)
{
	guint i;

	for (i = 0; i < SETTLE; i++)
		if (!lrg_ground_step (ground, TICK))
			return TRUE;
	return FALSE;
}

gboolean
editor_ground_begin_stroke (LrgEditor             *editor,
                            const LrgGroundBrush  *brush,
                            GError               **error)
{
	Store       *store = store_of (editor);
	const gchar *trouble;

	if (store->stroking)
		(void) editor_ground_end_stroke (editor, FALSE, FALSE, NULL, NULL);
	/* the terrain may have been changed a moment ago */
	if (store->asset_changed != 0)
		store->asset_changed = 1;
	trouble = editor_ground_get_trouble (editor);
	if (trouble == NULL && lrg_editor_get_path (editor) == NULL)
		trouble = "Save the level first: what is shaped is a file beside it";
	if (trouble != NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, trouble);
		return FALSE;
	}
	editor_ground_drop (editor);
	store->brush = *brush;
	(void) lrg_ground_component_get_area (store->component, &store->brush.low[0], &store->brush.low[1], &store->brush.high[0], &store->brush.high[1]);
	store->stroking = TRUE;
	store->has_last = FALSE;
	store->dabs = 0;
	return TRUE;
}

gboolean
editor_ground_is_stroking (LrgEditor *editor)
{
	return store_of (editor)->stroking;
}

static guint
dab (Store   *store,
     gdouble  x,
     gdouble  z)
{
	LrgGround *ground = lrg_ground_component_get_ground (store->component);

	store->last[0] = x;
	store->last[1] = z;
	if (!store->has_last && !isfinite (store->brush.height))
		/* as high as where it began */
		store->brush.height = lrg_ground_get_height (ground, x, z);
	store->has_last = TRUE;
	store->dabs++;
	return lrg_ground_dab (ground, &store->brush, x, z);
}

guint
editor_ground_stroke_to (LrgEditor *editor,
                         gdouble    x,
                         gdouble    z,
                         gboolean   always)
{
	Store        *store = store_of (editor);
	const gdouble spacing = MAX (SPACING * store->brush.radius, 0.01);
	gdouble       way;
	guint         changed = 0;
	guint         n;

	if (!sync_stage (store) || !store->stroking || !isfinite (x) || !isfinite (z))
		return 0;
	if (!store->has_last)
		changed = dab (store, x, z);
	else
	{
		for (n = 0; n < MOST_DABS && (way = hypot (x - store->last[0], z - store->last[1])) >= spacing * (1.0 - 1e-9); n++)
			changed += dab (store, store->last[0] + (x - store->last[0]) * spacing / way, store->last[1] + (z - store->last[1]) * spacing / way);
		if (n == 0 && always)
			changed = dab (store, x, z);
	}
	if (changed > 0)
		store->revision++;
	return changed;
}

gboolean
editor_ground_stroke_step (LrgEditor *editor,
                           gdouble    seconds)
{
	Store *store = store_of (editor);

	if (!store->stroking || !sync_stage (store) || !store->stroking || !lrg_ground_step (lrg_ground_component_get_ground (store->component), CLAMP (seconds, 0.0, 0.1)))
		return FALSE;
	store->revision++;
	return TRUE;
}

/* What a stroke did, and nature that is what it left. */
static gboolean
commit (Store               *store,
        EditorGroundStroke  *out,
        GError             **error)
{
	static const gchar *const labels[] = { "Raise Ground", "Pour Soil", "Dig", "Flatten Ground", "Smooth Ground", "Paint Soil", "Restore Ground" };
	LrgGround                *ground = lrg_ground_component_get_ground (store->component);
	LrgNode                  *node = editor_ground_node (store->editor);
	g_autoptr(LrgGroundShape) shape = NULL;
	g_autofree gchar         *name = NULL;
	g_autofree gchar         *path = NULL;
	LrgGroundChange           change;
	File                     *file;
	guint                     i;

	_lrg_ground_compare (ground, &change);
	out->columns = change.columns;
	for (i = 0; i < lrg_ground_get_n_soils (ground); i++)
	{
		LrgGroundLedger ledger;

		if (lrg_ground_get_ledger (ground, i, &ledger))
		{
			out->added[i] = ledger.added;
			out->taken[i] = ledger.taken;
		}
	}
	if (change.columns == 0)
		return FALSE;
	shape = lrg_ground_shape_new_from_ground (ground, error);
	if (shape == NULL)
		return FALSE;
	file = file_of (store, node);
	lrg_editor_begin_group (store->editor, labels[MIN ((guint) store->brush.mode, G_N_ELEMENTS (labels) - 1u)]);
	if (file == NULL)
	{
		g_auto(GValue) value = G_VALUE_INIT;

		name = new_name (store);
		path = path_of (store->editor, name);
		file = file_at (store, path);
		file->ours = TRUE;
		execute_shape (store, file, shape, "Shape");
		g_value_init (&value, G_TYPE_STRING);
		g_value_set_string (&value, name);
		(void) lrg_editor_set_component_value (store->editor, node, (guint) index_of (node, EDITOR_GROUND_TYPE), "shaped", &value, FALSE);
	}
	else
		execute_shape (store, file, shape, "Shape");
	lrg_editor_end_group (store->editor);
	return TRUE;
}

gboolean
editor_ground_end_stroke (LrgEditor           *editor,
                          gboolean             keep,
                          gboolean             settles,
                          EditorGroundStroke  *out,
                          GError             **error)
{
	Store              *store = store_of (editor);
	EditorGroundStroke  did;
	LrgGround          *ground;
	gboolean            done;

	memset (&did, 0, sizeof did);
	if (out != NULL)
		*out = did;
	/* the ground itself may have gone while it was painted */
	if (!store->stroking || !sync_stage (store) || !store->stroking)
		return FALSE;
	ground = lrg_ground_component_get_ground (store->component);
	did.dabs = store->dabs;
	did.rests = keep && settles ? settle (ground) : TRUE;
	done = keep && commit (store, &did, error);
	store->stroking = FALSE;
	if (!done)
		lrg_ground_clear (ground);
	store->revision++;
	(void) sync_stage (store);
	if (out != NULL)
		*out = did;
	return done;
}

/* ==========================================================================
 * What lies somewhere
 * ========================================================================== */

static gdouble
sinks (LrgGround *ground,
       gdouble    x,
       gdouble    z,
       gdouble    length,
       gdouble    width,
       gdouble    pressure)
{
	const LrgGroundPrint foot = { x, z, 1.0, 0.0, { 0.5 * length, 0.5 * width } };

	return MAX (lrg_ground_get_height (ground, x, z) - _lrg_ground_get_pressed (ground, x, z, &foot, pressure), 0.0);
}

gboolean
editor_ground_probe (LrgEditor         *editor,
                     gdouble            x,
                     gdouble            z,
                     EditorGroundProbe *out)
{
	LrgGround *ground = editor_ground_get (editor);
	gdouble    low[2];
	gdouble    high[2];

	memset (out, 0, sizeof *out);
	if (ground == NULL || !isfinite (x) || !isfinite (z) ||
	    !lrg_ground_component_get_area (store_of (editor)->component, &low[0], &low[1], &high[0], &high[1]) || x < low[0] || x > high[0] || z < low[1] || z > high[1])
		return FALSE;
	out->at[0] = x;
	out->at[1] = z;
	out->height = lrg_ground_get_height (ground, x, z);
	out->floor = lrg_ground_get_floor (ground, x, z);
	out->n = lrg_ground_get_layers (ground, x, z, out->layers);
	out->shaped = _lrg_ground_is_shaped (ground, x, z);
	out->foot = sinks (ground, x, z, 0.28, 0.1, 75.0 * 9.81 / 0.02);
	out->wheel = sinks (ground, x, z, 3500.0 / 2e5 / 0.2, 0.2, 2e5);
	if (sinks (ground, x, z, 0.3, 0.3, 5e6) >= 0.025)
	{
		gdouble a = 0.0;
		gdouble b = 5e6;
		guint   i;

		for (i = 0; i < 40u; i++)
		{
			const gdouble middle = 0.5 * (a + b);

			if (sinks (ground, x, z, 0.3, 0.3, middle) >= 0.025)
				b = middle;
			else
				a = middle;
		}
		out->bears = b;
	}
	return TRUE;
}

gboolean
editor_ground_weigh (LrgEditor        *editor,
                     EditorGroundCost *out)
{
	LrgGround *ground = editor_ground_get (editor);
	gdouble    low[2];
	gdouble    high[2];
	gdouble    cell;

	memset (out, 0, sizeof *out);
	if (ground == NULL || !lrg_ground_component_get_area (store_of (editor)->component, &low[0], &low[1], &high[0], &high[1]))
		return FALSE;
	cell = lrg_ground_get_cell (ground);
	out->area = (high[0] - low[0]) * (high[1] - low[1]);
	out->columns = (guint64) floor ((high[0] - low[0]) / cell + 1.5) * (guint64) floor ((high[1] - low[1]) / cell + 1.5);
	out->tiles = lrg_ground_get_n_tiles (ground);
	out->tile_bytes = _lrg_ground_get_tile_bytes ();
	if (lrg_ground_get_shape (ground) != NULL)
		out->shaped = lrg_ground_shape_get_n_columns (lrg_ground_get_shape (ground));
	(void) editor_ground_get_shape (editor, NULL, NULL, &out->file_bytes);
	_lrg_ground_weigh_shape (ground, out->before, out->now);
	out->balances = lrg_ground_balances (ground);
	return TRUE;
}

/* ==========================================================================
 * Dry runs
 * ========================================================================== */

/* The ground for one, or NULL */
static LrgGround *
begin_trial (LrgEditor  *editor,
             gdouble     x,
             gdouble     z,
             GError    **error)
{
	Store     *store = store_of (editor);
	LrgGround *ground = editor_ground_get (editor);
	gdouble    low[2];
	gdouble    high[2];

	if (ground == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, editor_ground_get_trouble (editor) != NULL ? editor_ground_get_trouble (editor) : "There is no ground");
		return NULL;
	}
	if (store->stroking)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_BUSY, "A stroke is not finished");
		return NULL;
	}
	if (!lrg_ground_component_get_area (store->component, &low[0], &low[1], &high[0], &high[1]) ||
	    !(x >= low[0] && x <= high[0] && z >= low[1] && z <= high[1]))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "There is no ground at %g, %g", x, z);
		return NULL;
	}
	store->tried = TRUE;
	store->flies = TRUE;
	store->revision++;
	return ground;
}

gboolean
editor_ground_try_step (LrgEditor *editor,
                        gdouble    seconds)
{
	Store   *store = store_of (editor);
	gboolean flies;

	if (!store->flies || !sync_stage (store) || !store->flies)
		return FALSE;
	seconds = CLAMP (seconds, 0.0, 0.1);
	flies = store->ejecta != NULL && lrg_ground_ejecta_step (store->ejecta, seconds);
	store->flies = lrg_ground_step (lrg_ground_component_get_ground (store->component), seconds) || flies;
	store->revision++;
	return store->flies;
}

static void
settle_trial (LrgEditor *editor)
{
	guint i;

	for (i = 0; i < 2u * SETTLE; i++)
		if (!editor_ground_try_step (editor, TICK))
			return;
}

gboolean
editor_ground_try_charge (LrgEditor  *editor,
                          gdouble     x,
                          gdouble     z,
                          gdouble     charge,
                          gdouble     buried,
                          gboolean    settles,
                          GError    **error)
{
	Store          *store = store_of (editor);
	LrgGround      *ground = begin_trial (editor, x, z, error);
	LrgGroundBlast  blast;
	LrgGroundCrater crater;

	if (ground == NULL)
		return FALSE;
	if (store->ejecta == NULL)
		store->ejecta = lrg_ground_ejecta_new (ground);
	blast.at[0] = x;
	blast.at[1] = lrg_ground_get_height (ground, x, z) - buried;
	blast.at[2] = z;
	blast.charge = charge;
	blast.seed = 1;
	if (!lrg_ground_ejecta_fire (store->ejecta, &blast, &crater))
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "It leaves no crater: too small, too far from the ground, or nothing there gives");
		return FALSE;
	}
	if (settles)
		settle_trial (editor);
	return TRUE;
}

gboolean
editor_ground_try_wheel (LrgEditor      *editor,
                         const gdouble  *from,
                         const gdouble  *to,
                         gdouble         load,
                         gdouble         width,
                         gdouble         pressure,
                         guint           passes,
                         gboolean        settles,
                         GError        **error)
{
	const gdouble way = hypot (to[0] - from[0], to[1] - from[1]);
	/* what a soft tire stands on */
	const gdouble length = load / (pressure * width);
	const guint   n = (guint) CLAMP (ceil (way / MAX (0.25 * length, 0.02)), 1.0, 20000.0);
	/* its length lies along the way */
	const gdouble turn = way > 0.0 ? atan2 (-(to[1] - from[1]), to[0] - from[0]) : 0.0;
	LrgGround    *ground = begin_trial (editor, from[0], from[1], error);
	guint         pass;
	guint         i;

	if (ground == NULL)
		return FALSE;
	for (pass = 0; pass < passes; pass++)
		for (i = 0; i <= n; i++)
		{
			/* and back again */
			const gdouble u = (pass & 1u) != 0 ? 1.0 - (gdouble) i / n : (gdouble) i / n;

			(void) lrg_ground_press (ground, from[0] + u * (to[0] - from[0]), from[1] + u * (to[1] - from[1]), 0.5 * length, 0.5 * width, turn, load);
		}
	if (settles)
		settle_trial (editor);
	return TRUE;
}

gboolean
editor_ground_is_tried (LrgEditor *editor)
{
	return store_of (editor)->tried;
}

void
editor_ground_measure (LrgEditor         *editor,
                       EditorGroundTrial *out)
{
	Store          *store = store_of (editor);
	LrgGroundChange change;

	memset (out, 0, sizeof *out);
	if (!sync_stage (store) || !store->tried)
		return;
	_lrg_ground_compare (lrg_ground_component_get_ground (store->component), &change);
	out->deepest = change.deepest;
	out->highest = change.highest;
	out->gone = change.gone;
	out->risen = change.risen;
	out->width = MAX (change.high[0] - change.low[0], 0.0);
	out->length = MAX (change.high[1] - change.low[1], 0.0);
	out->rests = !store->flies;
}

void
editor_ground_drop (LrgEditor *editor)
{
	Store *store = store_of (editor);

	if (!store->tried)
		return;
	g_clear_object (&store->ejecta);
	store->tried = store->flies = FALSE;
	if (store->component != NULL && lrg_ground_component_get_ground (store->component) != NULL)
		lrg_ground_clear (lrg_ground_component_get_ground (store->component));
	store->revision++;
}

/* ==========================================================================
 * What will not work
 * ========================================================================== */

static void
finding_clear (gpointer data)
{
	g_free (((EditorGroundFinding *) data)->text);
}

static void G_GNUC_PRINTF (5, 6)
find (GArray             *out,
      EditorGroundWeight  weight,
      const gchar        *kind,
      LrgNode            *node,
      const gchar        *format,
      ...)
{
	EditorGroundFinding finding = { weight, kind, NULL, "" };
	va_list             args;

	va_start (args, format);
	finding.text = g_strdup_vprintf (format, args);
	va_end (args);
	if (node != NULL)
		g_strlcpy (finding.guid, lrg_node_get_guid (node), sizeof finding.guid);
	g_array_append_val (out, finding);
}

static gint
by_weight (gconstpointer a,
           gconstpointer b)
{
	return (gint) ((const EditorGroundFinding *) b)->weight - (gint) ((const EditorGroundFinding *) a)->weight;
}

/* Beds that lie outside of the ground, and a shape that does */
static void
check_places (LrgEditor *editor,
              LrgNode   *ground,
              GPtrArray *beds,
              GArray    *out)
{
	Store          *store = store_of (editor);
	LrgGround      *is = lrg_ground_component_get_ground (store->component);
	LrgGroundShape *shape = is != NULL ? lrg_ground_get_shape (is) : NULL;
	gdouble         low[2];
	gdouble         high[2];
	gdouble         a[2];
	gdouble         b[2];
	guint           i;

	if (is == NULL || !lrg_ground_component_get_area (store->component, &low[0], &low[1], &high[0], &high[1]))
		return;
	for (i = 0; i < beds->len; i++)
	{
		LrgNode          *node = g_ptr_array_index (beds, i);
		LrgComponentDesc *desc = desc_of (node, EDITOR_GROUND_PATCH);
		const gdouble     x = 0.5 * editor_air_number (desc, "size-x");
		const gdouble     z = 0.5 * editor_air_number (desc, "size-z");
		gfloat            m[16];
		gdouble           half[2];

		lrg_editor_node_get_world_matrix (node, m);
		half[0] = x * fabs (m[0]) + z * fabs (m[8]);
		half[1] = x * fabs (m[2]) + z * fabs (m[10]);
		if (m[12] + half[0] <= low[0] || m[12] - half[0] >= high[0] || m[14] + half[1] <= low[1] || m[14] - half[1] >= high[1])
			find (out, EDITOR_GROUND_WARNING, "bed", node, "%s lies outside of the ground: nothing of it is there", lrg_node_get_name (node));
		else if (!(editor_air_number (desc, "depth") > 0.0) || !(half[0] > 0.0) || !(half[1] > 0.0))
			find (out, EDITOR_GROUND_WARNING, "bed", node, "%s has no size or no thickness", lrg_node_get_name (node));
	}
	if (shape != NULL && lrg_ground_shape_get_extent (shape, &a[0], &a[1], &b[0], &b[1]) &&
	    (a[0] < low[0] - 1.0 || a[1] < low[1] - 1.0 || b[0] > high[0] + 1.0 || b[1] > high[1] + 1.0))
		find (out, EDITOR_GROUND_WARNING, "shape", ground, "Some of what was shaped lies outside of the ground: it stays where it was shaped when the ground is moved");
}

GArray *
editor_ground_check (LrgEditor   *editor,
                     const gchar *project_dir)
{
	GArray               *out = g_array_new (FALSE, TRUE, sizeof (EditorGroundFinding));
	g_autoptr(GPtrArray)  all = find_all (editor, EDITOR_GROUND_TYPE, NULL, FALSE);
	g_autoptr(GPtrArray)  beds = find_all (editor, EDITOR_GROUND_PATCH, NULL, FALSE);
	LrgNode              *node = all->len > 0 ? g_ptr_array_index (all, 0) : NULL;
	LrgComponentDesc     *desc = node != NULL ? desc_of (node, EDITOR_GROUND_TYPE) : NULL;
	const gchar          *who = "";
	const gchar          *name;
	const gchar          *trouble;
	EditorGroundCost      cost;
	guint                 i;

	g_array_set_clear_func (out, finding_clear);
	if (node == NULL)
	{
		if (beds->len > 0)
			find (out, EDITOR_GROUND_ERROR, "none", g_ptr_array_index (beds, 0), "A bed needs a ground3d around it: there is none in this level");
		return out;
	}
	for (i = 1; i < all->len; i++)
		find (out, EDITOR_GROUND_ERROR, "second", g_ptr_array_index (all, i), "A level has one ground3d: %s does nothing", lrg_node_get_name (g_ptr_array_index (all, i)));
	trouble = editor_ground_get_trouble (editor);
	if (trouble != NULL)
		find (out, EDITOR_GROUND_ERROR, "shape", node, "%s", trouble);
	if (editor_bench_decide (editor, project_dir, node, LRG_VEHICLE_SYSTEM_GROUND, &who) == LRG_SUBSTANCE_SWITCH_OFF)
		find (out, EDITOR_GROUND_WARNING, "off", node, "Ground that gives is switched off by %s: it is not there in the game", who);
	name = editor_air_word (desc, "terrain", "");
	if (*name != '\0')
	{
		LrgNode *terrain = terrain_node (editor, node);
		gfloat   m[16];

		if (terrain != NULL)
			lrg_editor_node_get_world_matrix (terrain, m);
		if (terrain == NULL)
			find (out, EDITOR_GROUND_ERROR, "terrain", node, "No terrain is called \"%s\": the ground is flat", name);
		else if (!stands_straight (m))
			find (out, EDITOR_GROUND_ERROR, "terrain", terrain, "%s is turned: ground follows only one that is not, and is flat", name);
		else if (store_of (editor)->terrain == NULL)
			find (out, EDITOR_GROUND_ERROR, "terrain", terrain, "The terrain %s cannot be read: the ground is flat", name);
	}
	if (strcmp (editor_air_word (desc, "drawn", "all"), "none") == 0)
		find (out, EDITOR_GROUND_INFO, "drawn", node, "It is not drawn: ruts are felt, but not seen");
	if (!(editor_air_number (desc, "depth") > 0.0) && beds->len == 0)
		find (out, EDITOR_GROUND_WARNING, "firm", node, "It has no thickness and no beds: nothing gives");
	if (editor_ground_weigh (editor, &cost) && cost.columns > 4000000u)
		find (out, EDITOR_GROUND_WARNING, "cost", node, "%.1f million columns: where all of it is driven on that takes %.0f MB. A larger cell makes it less",
		      (gdouble) cost.columns / 1e6, (gdouble) cost.columns / (LRG_GROUND_TILE * LRG_GROUND_TILE) * (gdouble) cost.tile_bytes / 1e6);
	if (store_of (editor)->component != NULL)
		check_places (editor, node, beds, out);
	g_array_sort (out, by_weight);
	return out;
}
