/* lrg-editor-vehicle.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Vehicles in the editor, without any window.  The cars are those of the vehicle
 * folders, and the systems those of lrg_vehicle_system_list(): nothing here has a list
 * of either.
 */

#include "config.h"

#include <errno.h>
#include <math.h>
#include <string.h>
#include <gio/gio.h>

#include "lrg-editor-vehicle-private.h"
#include "lrg-editor-bench-private.h"
#include "lrg-editor-vehicle-setup-private.h"
#include "lrg-editor-math.h"
#include "lrg-editor-server.h"
#include "../core/lrg-data-folders-private.h"
#include "../core/lrg-engine.h"
#include "../level/lrg-level.h"
#include "../level/lrg-level-instantiate.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-rigid-body-component.h"

#define VEHICLE_TYPE "motor-vehicle3d"
#define SURFACE_TYPE "drive-surface3d"
#define FOLDER       "vehicles"
#define TOUCHES      (0.02f)     /* m over the road that a collider needs at least */

static const gchar *const aid_names[] = { "anti-lock", "traction", "stability", "launch", "steer-help", NULL };

/* ==========================================================================
 * Things to add
 * ========================================================================== */

typedef struct
{
	const gchar *id;
	const gchar *label;
	const gchar *what;
	const gchar *values;         /* of its drive-surface3d */
	gfloat       color[4];
} Surface;

/* The numbers are those of docs/modules/automotive/component.org. */
static const Surface surfaces[] = {
	{ "surface-asphalt", "Asphalt", "Dry: a tire grips as well as it can", "friction=1", { 0.22f, 0.22f, 0.24f, 1.0f } },
	{ "surface-wet-asphalt", "Wet Asphalt", "Seven tenths of the grip", "friction=0.7", { 0.12f, 0.13f, 0.16f, 1.0f } },
	{ "surface-gravel", "Gravel", "Six tenths of the grip", "friction=0.6", { 0.48f, 0.43f, 0.36f, 1.0f } },
	{ "surface-packed-snow", "Packed Snow", "Three tenths of the grip", "friction=0.3", { 0.88f, 0.90f, 0.94f, 1.0f } },
	{ "surface-ice", "Ice", "A tenth of the grip", "friction=0.1", { 0.62f, 0.78f, 0.88f, 1.0f } }
};

static void
item_free (gpointer data)
{
	EditorVehicleItem *item = data;

	g_free (item->id);
	g_free (item->label);
	g_free (item->what);
	g_free (item->prefab);
	g_free (item);
}

static EditorVehicleItem *
add_item (GPtrArray   *items,
          const gchar *id,
          const gchar *label,
          const gchar *what,
          const gchar *prefab)
{
	EditorVehicleItem *item = g_new0 (EditorVehicleItem, 1);

	item->id = g_strdup (id);
	item->label = g_strdup (label);
	item->what = g_strdup (what);
	item->prefab = g_strdup (prefab);
	g_ptr_array_add (items, item);
	return item;
}

static gint
by_name (gconstpointer a,
         gconstpointer b)
{
	return strcmp (*(const gchar *const *) a, *(const gchar *const *) b);
}

/* Every NAME of the vehicle folders with NAME/NAME@ending.  The first folder that has one
 * counts, as when the game looks for it.  @out_files: nullable, name to file. */
static GPtrArray *
find_names (const gchar  *ending,
            GHashTable  **out_files)
{
	g_autoptr(GPtrArray)  folders = _lrg_data_folders ("LRG_VEHICLE_PATH", FOLDER);
	g_autoptr(GHashTable) files = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	GPtrArray            *names = g_ptr_array_new_with_free_func (g_free);
	guint                 i;

	for (i = 0; i < folders->len; i++)
	{
		g_autoptr(GDir)  dir = g_dir_open (g_ptr_array_index (folders, i), 0, NULL);
		const gchar     *name;

		while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
		{
			g_autofree gchar *base = g_strconcat (name, ending, NULL);
			g_autofree gchar *file = g_build_filename (g_ptr_array_index (folders, i), name, base, NULL);

			if (g_hash_table_contains (files, name) || !g_file_test (file, G_FILE_TEST_IS_REGULAR))
				continue;
			g_ptr_array_add (names, g_strdup (name));
			g_hash_table_insert (files, g_strdup (name), g_steal_pointer (&file));
		}
	}
	g_ptr_array_sort (names, by_name);
	if (out_files != NULL)
		*out_files = g_steal_pointer (&files);
	return names;
}

gchar **
editor_vehicle_names (void)
{
	GPtrArray *names = find_names (".vehicle.yaml", NULL);

	g_ptr_array_set_free_func (names, NULL);
	g_ptr_array_add (names, NULL);
	return (gchar **) g_ptr_array_free (names, FALSE);
}

/* "sports-car" is shown as "Sports Car" */
static gchar *
title_of (const gchar *name)
{
	gchar *title = g_strdup (name);
	gchar *c;

	for (c = title; *c != '\0'; c++)
	{
		if (*c == '-' || *c == '_')
			*c = ' ';
		else if (c == title || c[-1] == ' ')
			*c = g_ascii_toupper (*c);
	}
	return title;
}

GPtrArray *
editor_vehicle_items (void)
{
	GPtrArray            *items = g_ptr_array_new_with_free_func (item_free);
	g_autoptr(GHashTable) files = NULL;
	g_autoptr(GPtrArray)  names = find_names (".rprefab", &files);
	const EditorTowingItem *towing;
	guint                 i, n;

	for (i = 0; i < names->len; i++)
	{
		const gchar      *name = g_ptr_array_index (names, i);
		g_autofree gchar *id = g_strconcat ("vehicle-", name, NULL);
		g_autofree gchar *label = title_of (name);

		add_item (items, id, label, "A car that drives, with its model", g_hash_table_lookup (files, name));
	}
	add_item (items, "vehicle-chassis", "Empty Chassis", "A body, a collider and wheels, to build a car on", NULL);
	add_item (items, "vehicle-line", "Line to Drive", "Four places in a curve, for a motor-driver3d", NULL);
	add_item (items, NULL, NULL, NULL, NULL);
	for (i = 0; i < G_N_ELEMENTS (surfaces); i++)
		add_item (items, surfaces[i].id, surfaces[i].label, surfaces[i].what, NULL);
	add_item (items, NULL, NULL, NULL, NULL);
	towing = editor_towing_items (&n);
	for (i = 0; i < n; i++)
		add_item (items, towing[i].id, towing[i].label, towing[i].what, NULL);
	return items;
}

static const EditorVehicleItem *
item_of (GPtrArray   *items,
         const gchar *id)
{
	guint i;

	for (i = 0; i < items->len; i++)
		if (((EditorVehicleItem *) g_ptr_array_index (items, i))->id != NULL && g_strcmp0 (((EditorVehicleItem *) g_ptr_array_index (items, i))->id, id) == 0)
			return g_ptr_array_index (items, i);
	return NULL;
}

gboolean
editor_vehicle_has_item (const gchar *id)
{
	g_autoptr(GPtrArray) items = NULL;

	/* most ids are asked for in vain: do not look at folders for those */
	if (id == NULL || (!g_str_has_prefix (id, "vehicle-") && !g_str_has_prefix (id, "surface-") && !g_str_has_prefix (id, "towing-")))
		return FALSE;
	items = editor_vehicle_items ();
	return item_of (items, id) != NULL;
}

/* Copies the files of a folder that are not there yet.  Vehicle files stay behind: a name
 * in vehicle-path finds those of the engine, and a copy that changes nothing misleads. */
static gboolean
copy_folder (const gchar  *from,
             const gchar  *to,
             GError      **error)
{
	g_autoptr(GDir)  dir = g_dir_open (from, 0, error);
	const gchar     *name;

	if (dir == NULL)
		return FALSE;
	if (g_mkdir_with_parents (to, 0755) != 0)
	{
		const gint saved = errno;

		g_set_error (error, G_IO_ERROR, g_io_error_from_errno (saved), "Cannot create %s: %s", to, g_strerror (saved));
		return FALSE;
	}
	while ((name = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *a = g_build_filename (from, name, NULL);
		g_autofree gchar *b = g_build_filename (to, name, NULL);
		g_autoptr(GFile)  source = g_file_new_for_path (a);
		g_autoptr(GFile)  target = g_file_new_for_path (b);

		if (!g_file_test (a, G_FILE_TEST_IS_REGULAR) || g_file_test (b, G_FILE_TEST_EXISTS) || g_str_has_suffix (name, ".vehicle.yaml"))
			continue;
		if (!g_file_copy (source, target, G_FILE_COPY_TARGET_DEFAULT_PERMS, NULL, NULL, NULL, error))
			return FALSE;
	}
	return TRUE;
}

/* The prefab of a car inside of the project, with every folder that it names. */
static gchar *
bring_along (const gchar  *project_dir,
             const gchar  *prefab,
             GError      **error)
{
	g_autofree gchar      *base = g_path_get_basename (prefab);
	g_autofree gchar      *folder = g_path_get_dirname (prefab);
	g_autofree gchar      *name = g_path_get_basename (folder);
	g_autofree gchar      *all = g_path_get_dirname (folder);
	g_autofree gchar      *there = g_build_filename (project_dir, FOLDER, name, base, NULL);
	g_autofree gchar      *text = NULL;
	g_autoptr(GHashTable)  done = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	g_autoptr(GRegex)      regex = NULL;
	g_autoptr(GMatchInfo)  match = NULL;
	g_autofree gchar      *own = NULL;

	if (g_file_test (there, G_FILE_TEST_IS_REGULAR))
		return g_steal_pointer (&there);
	if (!g_file_get_contents (prefab, &text, NULL, error))
		return NULL;
	regex = g_regex_new ("\\b" FOLDER "/([A-Za-z0-9_-]+)/", 0, 0, NULL);
	for (g_regex_match (regex, text, 0, &match); g_match_info_matches (match); g_match_info_next (match, NULL))
	{
		gchar            *other = g_match_info_fetch (match, 1);
		g_autofree gchar *from = g_build_filename (all, other, NULL);
		g_autofree gchar *to = g_build_filename (project_dir, FOLDER, other, NULL);

		if (!g_hash_table_add (done, other) || strcmp (other, name) == 0 || !g_file_test (from, G_FILE_TEST_IS_DIR))
			continue;
		if (!copy_folder (from, to, error))
			return NULL;
	}
	/* last, for it is by this one that the next car sees that all is there */
	own = g_build_filename (project_dir, FOLDER, name, NULL);
	return copy_folder (folder, own, error) ? g_steal_pointer (&there) : NULL;
}

static void
add_child (LrgNode *parent,
           LrgNode *child)
{
	lrg_node_add_child (parent, child);
	g_object_unref (child);
}

/* A body that can be driven at once, on the wheels of the first car there is. */
static LrgNode *
make_chassis (void)
{
	static const gfloat           none[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	static const gfloat           box[3] = { 3.8f, 0.7f, 1.6f };
	static const gfloat           paint[4] = { 0.62f, 0.64f, 0.68f, 1.0f };
	static const gfloat           rubber[4] = { 0.09f, 0.09f, 0.10f, 1.0f };
	LrgNode                      *car = NULL;
	LrgNode                      *body = NULL;
	g_autoptr(GHashTable)         files = NULL;
	g_autoptr(GPtrArray)          names = find_names (".vehicle.yaml", &files);
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	g_autofree gchar             *parts = NULL;
	const gchar                  *name = NULL;
	LrgMotorVehicleSpec           spec;
	guint                         i;

	/* the plainest is a better begin than the first by its letters */
	for (i = 0; i < names->len && def == NULL; i++)
		if (strcmp (g_ptr_array_index (names, i), "hatchback") == 0)
			def = lrg_motor_vehicle_def_new_from_file (g_hash_table_lookup (files, name = g_ptr_array_index (names, i)), NULL);
	for (i = 0; i < names->len && def == NULL; i++)
		def = lrg_motor_vehicle_def_new_from_file (g_hash_table_lookup (files, name = g_ptr_array_index (names, i)), NULL);
	parts = g_strdup_printf ("rigid-body3d:body-kind=dynamic|collider3d:kind=box;half-extent-x=1.9;half-extent-y=0.35;half-extent-z=0.8;offset-y=0.75|"
	                         VEHICLE_TYPE ":vehicle-path=%s", def != NULL ? name : "");
	car = editor_air_make_node ("Chassis", parts, none, none);
	body = editor_air_make_node ("body", "", box, paint);
	lrg_node_set_location_xyz (body, 0.0f, 0.75f, 0.0f);
	add_child (car, body);
	if (def == NULL)
		return car;
	lrg_motor_vehicle_def_get_spec (def, &spec);
	for (i = 0; i < spec.n_axles * 2u; i++)
	{
		const LrgMotorAxleSpec *axle = &spec.axles[i / 2u];
		gdouble                 radius;
		const gdouble           height = editor_vehicle_hub_height (axle, &radius);
		const gfloat            round[3] = { (gfloat) radius, -1.0f, (gfloat) axle->tire.width };
		g_autofree gchar       *side = editor_vehicle_wheel_name (i / 2u, spec.n_axles, i % 2u);
		g_autofree gchar       *of_wheel = g_strconcat ("wheel-", side, NULL);
		LrgNode                *wheel = lrg_node_new (of_wheel);
		LrgNode                *tire = editor_air_make_node ("tire", "", round, rubber);

		lrg_node_set_location_xyz (wheel, (gfloat) axle->along, (gfloat) height, (gfloat) (i % 2u == 0 ? -0.5 : 0.5) * (gfloat) axle->suspension.track);
		/* a cylinder stands, and a wheel rolls about its own Z */
		lrg_node_set_rotation_xyz (tire, (gfloat) G_PI_2, 0.0f, 0.0f);
		add_child (wheel, tire);
		add_child (car, wheel);
	}
	return car;
}

LrgNode *
editor_vehicle_create (LrgEditor    *editor,
                       const gchar  *project_dir,
                       const gchar  *id,
                       const gfloat *at,
                       LrgNode      *parent,
                       GError      **error)
{
	static const gfloat      plate[3] = { 20.0f, 0.1f, 20.0f };
	g_autoptr(GPtrArray)     items = editor_vehicle_items ();
	const EditorVehicleItem *item = item_of (items, id);
	g_autoptr(LrgNode)       node = NULL;
	guint                    i;

	if (item == NULL || lrg_editor_get_level (editor) == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND,
		             item == NULL ? "There is no vehicle and no surface '%s'" : "Open a level first, to put '%s' into it", id);
		return NULL;
	}
	if (g_str_has_prefix (item->id, "towing-"))
		return editor_towing_create (editor, project_dir, id, at, parent, error);
	if (item->prefab != NULL)
	{
		g_autofree gchar *there = NULL;

		if (project_dir == NULL)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
			             "Open a project or save the level first: the files of the %s are put into its folder", item->label);
			return NULL;
		}
		there = bring_along (project_dir, item->prefab, error);
		if (there == NULL)
			return NULL;
		lrg_editor_begin_group (editor, "Add a Vehicle");
		node = lrg_editor_instantiate_prefab (editor, there, parent, error);
		if (node != NULL)
		{
			g_object_ref (node);
			(void) lrg_editor_transform_node (editor, node, at, NULL, NULL, FALSE);
		}
		lrg_editor_end_group (editor);
		return node;
	}
	if (strcmp (item->id, "vehicle-chassis") == 0)
	{
		node = make_chassis ();
		lrg_node_set_location_xyz (node, at[0], at[1], at[2]);
	}
	if (strcmp (item->id, "vehicle-line") == 0)
	{
		node = editor_drivers_make_line ();
		lrg_node_set_location_xyz (node, at[0], at[1], at[2]);
	}
	for (i = 0; node == NULL && i < G_N_ELEMENTS (surfaces); i++)
	{
		g_autofree gchar *parts = NULL;

		if (strcmp (surfaces[i].id, id) != 0)
			continue;
		parts = g_strdup_printf ("rigid-body3d:body-kind=static|collider3d:kind=box;half-extent-x=10;half-extent-y=0.05;half-extent-z=10|"
		                         SURFACE_TYPE ":%s", surfaces[i].values);
		node = editor_air_make_node (surfaces[i].label, parts, plate, surfaces[i].color);
		/* 2 cm out of the ground: seen, and no step for a wheel */
		lrg_node_set_location_xyz (node, at[0], at[1] + (parent == NULL ? -0.03f : 0.0f), at[2]);
	}
	lrg_editor_begin_group (editor, strcmp (item->id, "vehicle-chassis") == 0 ? "Add a Vehicle" : strcmp (item->id, "vehicle-line") == 0 ? "Add a Line to Drive" : "Add a Drive Surface");
	lrg_editor_insert_node (editor, node, parent, -1);
	lrg_editor_end_group (editor);
	return node;         /* the level holds it */
}

/* ==========================================================================
 * Properties
 * ========================================================================== */

gboolean
editor_vehicle_is_type (const gchar *type)
{
	return g_strcmp0 (type, VEHICLE_TYPE) == 0 || g_strcmp0 (type, SURFACE_TYPE) == 0 || editor_towing_is_type (type) || editor_drivers_is_type (type);
}

const gchar * const *
editor_vehicle_aids (void)
{
	return aid_names;
}

static const EditorAirField fields[] = {
	{ VEHICLE_TYPE, "vehicle-path", "Vehicle", "Vehicle", "asset:vehicle" },
	{ VEHICLE_TYPE, "setup-path", "Setup", "Vehicle", "asset:setup" },
	{ VEHICLE_TYPE, "systems", "Simulates", "Vehicle", NULL },
	{ VEHICLE_TYPE, "aids", "Driver aids", "Vehicle", "string-set:anti-lock,traction,stability,launch,steer-help" },
	{ VEHICLE_TYPE, "feels-others", "Counts what lies on it in small steps", "Vehicle", NULL },
	{ VEHICLE_TYPE, "running", "Engine runs", "At First", NULL },
	{ VEHICLE_TYPE, "ignition", "Ignition", "At First", NULL },
	{ VEHICLE_TYPE, "mode", "Gear lever", "At First", NULL },
	{ VEHICLE_TYPE, "hand-brake", "Hand brake", "At First", "range:0,1,0.05" },
	{ VEHICLE_TYPE, "throttle", "Throttle", "Controls", "range:0,1,0.05" },
	{ VEHICLE_TYPE, "brake", "Brake", "Controls", "range:0,1,0.05" },
	{ VEHICLE_TYPE, "clutch", "Clutch", "Controls", "range:0,1,0.05" },
	{ VEHICLE_TYPE, "steer", "Steering", "Controls", "range:-1,1,0.05" },
	{ VEHICLE_TYPE, "starter", "Starter", "Controls", NULL },
	{ SURFACE_TYPE, "friction", "Grip", "Surface", "range:0,10,0.05" },
	{ SURFACE_TYPE, "slide-friction", "Sliding grip", "Surface", "range:0,1,0.05" },
	{ SURFACE_TYPE, "wetness", "Water", "Surface", "range:0,1,0.05" }
};

const EditorAirField *
editor_vehicle_field (const gchar *type,
                      const gchar *property)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		if (g_strcmp0 (fields[i].type, type) == 0 && g_strcmp0 (fields[i].property, property) == 0)
			return &fields[i];
	return editor_drivers_is_type (type) ? editor_drivers_field (type, property) : editor_towing_field (type, property);
}

static const EditorAirPreset presets[] = {
	{ VEHICLE_TYPE, "Easy: all aids, nothing wears", "systems=simple;aids=all" },
	{ VEHICLE_TYPE, "As it was built", "systems=unsaid;aids=" },
	{ VEHICLE_TYPE, "All systems, no aids", "systems=full;aids=none" },
	{ VEHICLE_TYPE, "For drifting", "aids=anti-lock, steer-help" },
	{ VEHICLE_TYPE, "Parked, engine off", "running=FALSE;ignition=FALSE;mode=park;hand-brake=1" },
	{ VEHICLE_TYPE, "Ready to drive", "running=TRUE;ignition=TRUE;mode=drive;hand-brake=0" },
	{ SURFACE_TYPE, "Asphalt", "friction=1;slide-friction=0;wetness=0" },
	{ SURFACE_TYPE, "Wet asphalt", "friction=0.7;slide-friction=0;wetness=0" },
	{ SURFACE_TYPE, "Gravel", "friction=0.6;slide-friction=0;wetness=0" },
	{ SURFACE_TYPE, "Packed snow", "friction=0.3;slide-friction=0;wetness=0" },
	{ SURFACE_TYPE, "Ice", "friction=0.1;slide-friction=0;wetness=0" }
};

const EditorAirPreset *
editor_vehicle_presets (const gchar *type,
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
	if (first != NULL)
		return first;
	return editor_drivers_is_type (type) ? editor_drivers_presets (type, out_n) : editor_towing_presets (type, out_n);
}

/* ==========================================================================
 * One vehicle
 * ========================================================================== */

LrgComponentDesc *
editor_vehicle_desc (LrgNode *node,
                     guint   *out_index)
{
	LrgComponentDesc *desc = lrg_node_find_component (node, VEHICLE_TYPE);

	if (desc != NULL && out_index != NULL)
		(void) g_ptr_array_find (lrg_node_get_components (node), desc, out_index);
	return desc;
}

LrgNode *
editor_vehicle_of (LrgNode *node)
{
	while (node != NULL && editor_vehicle_desc (node, NULL) == NULL)
		node = lrg_node_get_parent (node);
	return node;
}

static gboolean
collect (LrgNode  *node,
         gpointer  data)
{
	if (editor_vehicle_desc (node, NULL) != NULL)
		g_ptr_array_add (data, node);
	return TRUE;
}

GPtrArray *
editor_vehicle_in_level (LrgEditor *editor)
{
	GPtrArray *all = g_ptr_array_new ();
	LrgLevel  *level = lrg_editor_get_level (editor);

	if (level != NULL && lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), collect, all);
	return all;
}

/* Where a path leads that is not absolute: as the level will look for it. */
static gchar *
find_beside (LrgEditor   *editor,
             const gchar *project_dir,
             const gchar *path)
{
	const gchar      *level = lrg_editor_get_path (editor);
	g_autofree gchar *folder = level != NULL ? g_path_get_dirname (level) : NULL;
	const gchar      *places[2];
	guint             i;

	places[0] = folder;
	places[1] = project_dir;
	for (i = 0; i < 2; i++)
	{
		g_autofree gchar *file = places[i] != NULL ? g_build_filename (places[i], path, NULL) : NULL;

		if (file != NULL && g_file_test (file, G_FILE_TEST_IS_REGULAR))
			return g_steal_pointer (&file);
	}
	return g_strdup (path);
}

LrgMotorVehicleDef *
editor_vehicle_load (LrgEditor    *editor,
                     const gchar  *project_dir,
                     LrgNode      *node,
                     gchar       **out_file,
                     GError      **error)
{
	LrgComponentDesc      *desc = editor_vehicle_desc (node, NULL);
	const gchar           *path = desc != NULL ? editor_air_word (desc, "vehicle-path", "") : "";
	g_autoptr(GHashTable)  files = NULL;
	g_autoptr(GPtrArray)   names = NULL;
	g_autofree gchar      *file = NULL;
	LrgMotorVehicleDef    *def;

	if (out_file != NULL)
		*out_file = NULL;
	if (*path == '\0')
	{
		g_set_error_literal (error, G_FILE_ERROR, G_FILE_ERROR_INVAL, "No vehicle is chosen: name one in vehicle-path");
		return NULL;
	}
	if (strpbrk (path, "./\\") != NULL)
		file = g_path_is_absolute (path) ? g_strdup (path) : find_beside (editor, project_dir, path);
	else
	{
		names = find_names (".vehicle.yaml", &files);
		file = g_strdup (g_hash_table_lookup (files, path));
		if (file == NULL)
		{
			g_autofree gchar *known = g_strjoinv (", ", (gchar **) (g_ptr_array_add (names, NULL), names->pdata));

			g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT, "No vehicle is called '%s'; there are: %s", path, known);
			return NULL;
		}
	}
	if (!g_file_test (file, G_FILE_TEST_IS_REGULAR))
	{
		g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT, "There is no file '%s'", path);
		return NULL;
	}
	def = lrg_motor_vehicle_def_new_from_file (file, error);
	if (def != NULL && out_file != NULL)
		*out_file = g_steal_pointer (&file);
	return def;
}

gchar *
editor_vehicle_wheel_name (guint axle,
                           guint n_axles,
                           guint side)
{
	const gchar *word = side == 0 ? "left" : "right";

	if (axle == 0)
		return g_strdup_printf ("front-%s", word);
	if (axle + 1u == n_axles)
		return g_strdup_printf ("rear-%s", word);
	return g_strdup_printf ("%u-%s", axle + 1u, word);
}

/* An electric car has an engine in its spec that never runs: nothing here asks that. */
void
editor_vehicle_revs (const LrgMotorVehicleSpec *spec,
                     gdouble                   *low,
                     gdouble                   *high)
{
	const gboolean electric = spec->power == LRG_MOTOR_POWER_ELECTRIC;

	*low = electric ? 0.0 : spec->engine.idle_rpm;
	*high = electric ? spec->motor.limit_rpm : spec->engine.limit_rpm;
}

/* The motor of a hybrid is on the shaft of its engine, so both are added up. */
gdouble
editor_vehicle_torque (const LrgMotorVehicleSpec *spec,
                       gdouble                    rpm,
                       gdouble                   *motor)
{
	const gdouble helps = spec->power != LRG_MOTOR_POWER_COMBUSTION ? lrg_traction_spec_get_torque (&spec->motor, rpm) : 0.0;

	if (motor != NULL)
		*motor = helps;
	return helps + (spec->power != LRG_MOTOR_POWER_ELECTRIC ? lrg_combustion_spec_get_torque (&spec->engine, rpm) : 0.0);
}

const gchar *
editor_vehicle_layout (const LrgMotorVehicleSpec *spec)
{
	guint driven = 0;
	guint i;

	for (i = 0; i < spec->n_axles; i++)
		driven += spec->axles[i].driven ? 1u : 0u;
	if (driven == 0)
		return "no wheels";
	if (driven == spec->n_axles)
		return "all wheels";
	if (driven == 1 && spec->axles[0].driven)
		return "the front wheels";
	return driven == 1 && spec->axles[spec->n_axles - 1u].driven ? "the rear wheels" : "some axles";
}

gdouble
editor_vehicle_hub_height (const LrgMotorAxleSpec *axle,
                           gdouble                *out_radius)
{
	const gdouble radius = axle->tire.rim_radius + axle->tire.sidewall;

	if (out_radius != NULL)
		*out_radius = radius;
	return axle->height > 0.0 ? axle->height : radius;
}

/* ==========================================================================
 * What is simulated
 * ========================================================================== */

LrgVehiclePreset
editor_vehicle_get_preset (LrgNode *node)
{
	LrgComponentDesc     *desc = editor_vehicle_desc (node, NULL);
	g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_VEHICLE_PRESET);
	const GEnumValue     *value = desc != NULL ? g_enum_get_value_by_nick (klass, editor_air_word (desc, "systems", "unsaid")) : NULL;

	return value != NULL ? (LrgVehiclePreset) value->value : LRG_VEHICLE_PRESET_UNSAID;
}

gboolean
editor_vehicle_decide (LrgEditor           *editor,
                       const gchar         *project_dir,
                       LrgNode             *node,
                       const gchar         *system,
                       const gchar        **out_who,
                       LrgSubstanceSwitch  *out_own)
{
	g_autoptr(LrgSubstanceParts)  own = editor_bench_get_parts (editor, project_dir, EDITOR_BENCH_THING, node, NULL);
	LrgSubstanceSwitch            state = own != NULL ? lrg_substance_parts_get (own, system) : LRG_SUBSTANCE_SWITCH_UNSAID;

	if (out_own != NULL)
		*out_own = state;
	if (state == LRG_SUBSTANCE_SWITCH_UNSAID && own != NULL)
		state = lrg_substance_parts_get (own, LRG_SUBSTANCE_PARTS_ALL);
	*out_who = "the vehicle";
	if (state != LRG_SUBSTANCE_SWITCH_UNSAID)
		return state == LRG_SUBSTANCE_SWITCH_ON;
	*out_who = "its preset";
	state = lrg_vehicle_preset_has (editor_vehicle_get_preset (node), system);
	if (state != LRG_SUBSTANCE_SWITCH_UNSAID)
		return state == LRG_SUBSTANCE_SWITCH_ON;
	state = editor_bench_decide (editor, project_dir, lrg_node_get_parent (node), system, out_who);
	if (strcmp (*out_who, "the thing") == 0)
		*out_who = "a thing above it";
	return state == LRG_SUBSTANCE_SWITCH_ON;
}

gboolean
editor_vehicle_set_system (LrgEditor           *editor,
                           const gchar         *project_dir,
                           LrgNode             *node,
                           const gchar         *system,
                           LrgSubstanceSwitch   state,
                           GError             **error)
{
	g_autoptr(LrgSubstanceParts)  parts = NULL;
	g_autofree gchar             *label = NULL;
	gboolean                      done;

	if (!g_strv_contains (lrg_vehicle_system_list (), system))
	{
		g_autofree gchar *all = g_strjoinv (", ", (gchar **) lrg_vehicle_system_list ());

		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "There is no system '%s'; there are: %s", system, all);
		return FALSE;
	}
	parts = editor_bench_get_parts (editor, project_dir, EDITOR_BENCH_THING, node, error);
	if (parts == NULL)
		return FALSE;
	lrg_substance_parts_set (parts, system, state);
	label = g_strdup_printf ("System %s: %s", system, state == LRG_SUBSTANCE_SWITCH_ON ? "On" : state == LRG_SUBSTANCE_SWITCH_OFF ? "Off" : "As Others Say");
	lrg_editor_begin_group (editor, label);
	done = editor_bench_set_parts (editor, project_dir, EDITOR_BENCH_THING, node, parts, error);
	lrg_editor_end_group (editor);
	return done;
}

gboolean
editor_vehicle_set_preset (LrgEditor        *editor,
                           LrgNode          *node,
                           LrgVehiclePreset  preset)
{
	g_auto(GValue) value = G_VALUE_INIT;
	guint          index = 0;

	if (editor_vehicle_desc (node, &index) == NULL)
		return FALSE;
	g_value_init (&value, LRG_TYPE_VEHICLE_PRESET);
	g_value_set_enum (&value, (gint) preset);
	return lrg_editor_set_component_value (editor, node, index, "systems", &value, FALSE);
}

/* ==========================================================================
 * What will not work
 * ========================================================================== */

static void
finding_clear (gpointer data)
{
	g_free (((EditorVehicleFinding *) data)->text);
}

void
editor_vehicle_find_fault (GArray              *out,
                           EditorVehicleWeight  weight,
                           const gchar         *kind,
                           LrgNode             *node,
                           const gchar         *format,
                           ...)
{
	EditorVehicleFinding finding = { weight, kind, NULL, "" };
	va_list              args;

	va_start (args, format);
	finding.text = g_strdup_vprintf (format, args);
	va_end (args);
	if (node != NULL)
		g_strlcpy (finding.guid, lrg_node_get_guid (node), sizeof finding.guid);
	g_array_append_val (out, finding);
}

/* shorter here */
#define find_fault editor_vehicle_find_fault

static gint
worst_first (gconstpointer a,
             gconstpointer b)
{
	return (gint) ((const EditorVehicleFinding *) b)->weight - (gint) ((const EditorVehicleFinding *) a)->weight;
}

static gboolean
is_mesh (const gchar *kind)
{
	return g_strcmp0 (kind, "mesh") == 0 || g_strcmp0 (kind, "convex") == 0;
}

/* The colliders that hold of one node: only those on the node of a body are part of it.
 * @out_meshes: nullable, how many are a mesh, whose shape is only known in the game. */
static guint
count_solid (LrgNode *node,
             guint   *out_meshes)
{
	GPtrArray      *components = lrg_node_get_components (node);
	LrgNodePhysics *physics = lrg_node_get_physics (node);
	guint           solid = 0;
	guint           meshes = 0;
	guint           i;

	for (i = 0; i < components->len; i++)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);

		if (g_strcmp0 (lrg_component_desc_get_type_name (desc), "collider3d") != 0 || editor_air_number (desc, "trigger") != 0.0)
			continue;
		solid++;
		meshes += is_mesh (editor_air_word (desc, "kind", "box")) ? 1u : 0u;
	}
	for (i = 0; physics != NULL && i < lrg_node_physics_get_shapes (physics)->len; i++)
	{
		LrgNodePhysicsShape     *is = g_ptr_array_index (lrg_node_physics_get_shapes (physics), i);
		const LrgCollider3DKind  kind = lrg_node_physics_shape_get_kind (is);

		if (lrg_node_physics_shape_get_trigger (is))
			continue;
		solid++;
		meshes += kind == LRG_COLLIDER3D_MESH || kind == LRG_COLLIDER3D_CONVEX ? 1u : 0u;
	}
	if (out_meshes != NULL)
		*out_meshes = meshes;
	return solid;
}

/* Colliders below a vehicle that belong to no body: each stands in the car as a wall. */
static void
check_loose (LrgNode *node,
             LrgNode *car,
             GArray  *out)
{
	GPtrArray *children = lrg_node_get_children (node);
	guint      i;

	for (i = 0; i < children->len; i++)
	{
		LrgNode *child = g_ptr_array_index (children, i);

		if (lrg_node_get_physics (child) == NULL && lrg_node_find_component (child, "rigid-body3d") == NULL && count_solid (child, NULL) > 0)
			find_fault (out, EDITOR_VEHICLE_ERROR, "loose-collider", child,
			            "The collider of %s is no part of %s but a wall inside of it: put it on %s itself, with an offset", lrg_node_get_name (child),
			            lrg_node_get_name (car), lrg_node_get_name (car));
		check_loose (child, car, out);
	}
}

/* A copy of a vehicle that has nothing but its body and the colliders that are no mesh. */
static LrgNode *
copy_bare (LrgNode *node)
{
	LrgNode        *copy = lrg_node_new (lrg_node_get_name (node));
	LrgNodePhysics *physics;
	guint           i;

	lrg_node_copy_state (copy, node);
	lrg_node_set_visual (copy, NULL);
	for (i = lrg_node_get_scripts (copy)->len; i-- > 0;)
		(void) lrg_node_remove_script_at (copy, i);
	for (i = lrg_node_get_components (copy)->len; i-- > 0;)
	{
		LrgComponentDesc *desc = g_ptr_array_index (lrg_node_get_components (copy), i);
		const gchar      *type = lrg_component_desc_get_type_name (desc);

		if (g_strcmp0 (type, "rigid-body3d") != 0 && (g_strcmp0 (type, "collider3d") != 0 || is_mesh (editor_air_word (desc, "kind", "box"))))
			(void) lrg_node_remove_component_at (copy, i);
	}
	if (lrg_node_get_physics (copy) != NULL)
	{
		physics = lrg_node_physics_copy (lrg_node_get_physics (copy));
		for (i = lrg_node_physics_get_joints (physics)->len; i-- > 0;)
			(void) lrg_node_physics_remove_joint_at (physics, i);
		for (i = lrg_node_physics_get_shapes (physics)->len; i-- > 0;)
		{
			const LrgCollider3DKind kind = lrg_node_physics_shape_get_kind (g_ptr_array_index (lrg_node_physics_get_shapes (physics), i));

			if (kind == LRG_COLLIDER3D_MESH || kind == LRG_COLLIDER3D_CONVEX)
				(void) lrg_node_physics_remove_shape_at (physics, i);
		}
		lrg_node_set_physics (copy, physics);
		g_object_unref (physics);
	}
	/* its place says nothing of how it is built, but its size does */
	lrg_node_set_location_xyz (copy, 0.0f, 0.0f, 0.0f);
	lrg_node_set_rotation_xyz (copy, 0.0f, 0.0f, 0.0f);
	return copy;
}

/* m over its origin where the colliders of a vehicle end.  They are asked for by the
 * physics themselves: offsets, turns and sizes are theirs to know. */
static gboolean
lowest_point (LrgNode     *node,
              const gchar *project_dir,
              gfloat      *out_y)
{
	static const gfloat    still[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgLevel)    level = lrg_level_new ("vehicle");
	g_autoptr(LrgWorld3D)  world = NULL;
	g_autoptr(GPtrArray)   bodies = NULL;
	LrgNode               *copy;
	gfloat                 min[3];
	gfloat                 max[3];

	if (lrg_engine_get_registry (lrg_engine_get_default ()) == NULL && !lrg_engine_startup (lrg_engine_get_default (), NULL))
		return FALSE;
	copy = copy_bare (node);
	lrg_node_add_child (lrg_level_get_root (level), copy);
	g_object_unref (copy);
	world = lrg_world3d_new ();
	if (!lrg_level_instantiate_3d_with_base_dir (level, world, NULL, project_dir, NULL))
		return FALSE;
	/* a body is made by the first step, and is not to fall in it */
	(void) lrg_dynamics_world_set_gravity (lrg_world3d_ensure_physics (world), still, NULL);
	lrg_world3d_fixed_update (world, 1.0f / 30.0f);
	bodies = lrg_world3d_get_components_of_type (world, LRG_TYPE_RIGID_BODY_COMPONENT);
	if (bodies->len == 0 || lrg_rigid_body_component_get_body_id (g_ptr_array_index (bodies, 0)) == LRG_PHYSICS_NO_BODY)
		return FALSE;
	if (!lrg_dynamics_world_get_body_aabb (lrg_world3d_ensure_physics (world), lrg_rigid_body_component_get_body_id (g_ptr_array_index (bodies, 0)),
	                                       min, max, NULL))
		return FALSE;
	*out_y = min[1];
	return TRUE;
}

/* Whether a name was meant for a wheel: "hub-..." is, "wheel-arch-front" is not. */
static gboolean
means_wheel (const gchar *name)
{
	g_autofree gchar *low = g_ascii_strdown (name, -1);
	g_auto(GStrv)     words = NULL;
	gboolean          side = FALSE;

	g_strdelimit (low, "_ .", '-');
	words = g_strsplit (low, "-", -1);
	if (strcmp (words[0], "hub") == 0)
		return words[1] != NULL;
	if (strcmp (words[0], "wheel") != 0 || g_strv_length (words) != 3u)
		return FALSE;
	side = strcmp (words[2], "left") == 0 || strcmp (words[2], "right") == 0 || strcmp (words[2], "l") == 0 || strcmp (words[2], "r") == 0;
	return side || strcmp (words[1], "front") == 0 || strcmp (words[1], "rear") == 0 || g_ascii_isdigit (words[1][0]);
}

typedef struct
{
	GArray  *out;
	guint    n_axles;
	guint    found;
	LrgNode *car;
} Hubs;

static void
check_names (LrgNode *node,
             Hubs    *hubs)
{
	GPtrArray *children = lrg_node_get_children (node);
	guint      i;
	guint      w;

	for (i = 0; i < children->len; i++)
	{
		LrgNode     *child = g_ptr_array_index (children, i);
		const gchar *name = lrg_node_get_name (child);
		gboolean     fits = FALSE;

		for (w = 0; !fits && name != NULL && w < hubs->n_axles * 2u; w++)
		{
			g_autofree gchar *side = editor_vehicle_wheel_name (w / 2u, hubs->n_axles, w % 2u);
			g_autofree gchar *number = g_strdup_printf ("%u-%s", w / 2u + 1u, w % 2u == 0 ? "left" : "right");
			const gchar      *rest = g_str_has_prefix (name, "hub-") ? name + 4 : g_str_has_prefix (name, "wheel-") ? name + 6 : "";

			fits = strcmp (rest, side) == 0 || strcmp (rest, number) == 0;
		}
		if (fits)
			hubs->found++;
		else if (name != NULL && means_wheel (name))
			find_fault (hubs->out, EDITOR_VEHICLE_WARNING, "wrong-name", child,
			            "%s is no wheel of %s: with %u axles they are hub-front-left to hub-rear-right%s, or by number hub-1-left to hub-%u-right", name,
			            lrg_node_get_name (hubs->car), hubs->n_axles, hubs->n_axles > 2 ? " with numbers between" : "", hubs->n_axles);
		check_names (child, hubs);
	}
}

static void
check_one (LrgEditor   *editor,
           const gchar *project_dir,
           LrgNode     *node,
           GArray      *out)
{
	const gchar                  *name = lrg_node_get_name (node);
	LrgComponentDesc             *desc = editor_vehicle_desc (node, NULL);
	LrgComponentDesc             *body = lrg_node_find_component (node, "rigid-body3d");
	LrgNodePhysics               *physics = lrg_node_get_physics (node);
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	g_autoptr(GError)             error = NULL;
	g_auto(GStrv)                 aids = NULL;
	const gchar                  *mode;
	GrlVector3                   *scale = lrg_node_get_scale (node);
	guint                         meshes;
	guint                         solid;
	LrgMotorVehicleSpec           spec;
	gfloat                        lowest;
	guint                         i;

	/* the body */
	if (body == NULL && physics == NULL)
		find_fault (out, EDITOR_VEHICLE_ERROR, "no-body", node, "%s has no body, so it stays where it is: give it a rigid-body3d with body-kind dynamic", name);
	else if (body != NULL ? strcmp (editor_air_word (body, "body-kind", "dynamic"), "dynamic") != 0
	                      : lrg_node_physics_get_body_kind (physics) != LRG_DYNAMICS_BODY_DYNAMIC)
		find_fault (out, EDITOR_VEHICLE_ERROR, "not-dynamic", node, "The body of %s does not move: its kind has to be dynamic", name);
	solid = count_solid (node, &meshes);
	if ((body != NULL || physics != NULL) && solid == 0)
		find_fault (out, EDITOR_VEHICLE_ERROR, "no-collider", node, "%s has no collider: walls and the ground go through all of it but its wheels", name);
	check_loose (node, node, out);

	/* its file */
	def = editor_vehicle_load (editor, project_dir, node, NULL, &error);
	if (def == NULL)
		find_fault (out, EDITOR_VEHICLE_ERROR, *editor_air_word (desc, "vehicle-path", "") == '\0' ? "no-file"
		            : g_error_matches (error, G_FILE_ERROR, G_FILE_ERROR_NOENT) ? "missing-file" : "wrong-file", node, "%s: %s", name, error->message);
	else
	{
		Hubs                       hubs = { out, 0, 0, node };
		gdouble                    ground = G_MAXDOUBLE;
		g_autoptr(LrgVehicleSetup) setup = NULL;

		lrg_motor_vehicle_def_get_spec (def, &spec);
		for (i = 0; i < spec.n_axles; i++)
		{
			gdouble       radius;
			const gdouble height = editor_vehicle_hub_height (&spec.axles[i], &radius);

			ground = MIN (ground, height - radius);
		}
		if (solid > meshes && (body != NULL || physics != NULL) && lowest_point (node, project_dir, &lowest)
		    && lowest < (gfloat) ground + TOUCHES)
			find_fault (out, EDITOR_VEHICLE_ERROR, "low-collider", node,
			            "The collider of %s reaches %s the road: it ends %.2f m over where the wheels stand. Let it end about as high as the floor of the car", name,
			            lowest < (gfloat) ground ? "into" : "down to", (gdouble) lowest - ground);
		hubs.n_axles = spec.n_axles;
		setup = editor_vehicle_setup_load (editor, project_dir, node, def, &error);
		if (setup == NULL)
			find_fault (out, EDITOR_VEHICLE_ERROR, "wrong-setup", node, "%s drives without its setup: %s", name, error->message);
		check_names (node, &hubs);
		if (hubs.found == 0)
			find_fault (out, EDITOR_VEHICLE_INFO, "no-wheels", node, "No node below %s is called hub-front-left or wheel-front-left, so no wheel is seen to turn", name);
	}

	/* what the level says of it */
	aids = g_strsplit_set (editor_air_word (desc, "aids", ""), ", ", -1);
	for (i = 0; aids[i] != NULL; i++)
		if (*aids[i] != '\0' && strcmp (aids[i], "all") != 0 && strcmp (aids[i], "none") != 0 && !g_strv_contains (aid_names, aids[i]))
			find_fault (out, EDITOR_VEHICLE_WARNING, "wrong-aid", node, "%s asks for an aid '%s', and there is none", name, aids[i]);
	if (scale != NULL && (fabsf (scale->x - 1.0f) > 1e-3f || fabsf (scale->y - 1.0f) > 1e-3f || fabsf (scale->z - 1.0f) > 1e-3f))
		find_fault (out, EDITOR_VEHICLE_WARNING, "scaled", node, "%s is scaled: that changes its looks and its collider, but not its wheels", name);
	mode = editor_air_word (desc, "mode", "drive");
	if (strcmp (mode, "park") == 0 || strcmp (mode, "neutral") == 0 || editor_air_number (desc, "hand-brake") > 0.0)
		find_fault (out, EDITOR_VEHICLE_INFO, "held", node, "%s does not go at first: its gear lever is in %s, its hand brake at %.0f %%", name, mode,
		            100.0 * editor_air_number (desc, "hand-brake"));
}

GArray *
editor_vehicle_check (LrgEditor   *editor,
                      const gchar *project_dir,
                      LrgNode     *node)
{
	GArray               *out = g_array_new (FALSE, TRUE, sizeof (EditorVehicleFinding));
	LrgLevel             *level = lrg_editor_get_level (editor);
	g_autoptr(GPtrArray)  all = node != NULL ? g_ptr_array_new () : editor_vehicle_in_level (editor);
	guint                 i;

	g_array_set_clear_func (out, finding_clear);
	if (node != NULL)
		g_ptr_array_add (all, node);
	if (all->len > 0 && level != NULL && lrg_level_get_default_2d (level))
		find_fault (out, EDITOR_VEHICLE_ERROR, "plays-flat", NULL, "The level is played in 2D, where vehicles do not drive: set its default view to 3D");
	for (i = 0; i < all->len; i++)
		check_one (editor, project_dir, g_ptr_array_index (all, i), out);
	/* and what hangs on them: below that one, or in all of the level */
	if (node != NULL || (level != NULL && lrg_level_get_root (level) != NULL))
	{
		editor_towing_check (editor, project_dir, node != NULL ? node : lrg_level_get_root (level), out);
		editor_drivers_check (node != NULL ? node : lrg_level_get_root (level), out);
	}
	g_array_sort (out, worst_first);
	return out;
}

/* ==========================================================================
 * While it plays
 * ========================================================================== */

LrgMotorVehicleComponent *
editor_vehicle_playing (LrgWorld3D  *world,
                        const gchar *guid)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (all, i));

		if (entity != NULL && g_strcmp0 (lrg_entity3d_get_guid (entity), guid) == 0)
			return g_ptr_array_index (all, i);
	}
	return NULL;
}
