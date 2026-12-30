/* lrg-editor-server-vehicle-setup.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * vehicle.setup and vehicle.bench.  A setup is a file that the node names in setup-path; so
 * vehicle.setup changes that file, and the level only when the node did not name it yet.
 */

#include "config.h"

#include <string.h>

#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "lrg-editor-server-vehicle-private.h"
#include "lrg-editor-vehicle-setup-private.h"

#define ENDING ".setup.yaml"

/* ==========================================================================
 * Files
 * ========================================================================== */

/* As motor-vehicle3d finds it, and beside the level and in the project before that. */
static gchar *
find_setup (LrgEditor   *editor,
            const gchar *project_dir,
            LrgNode     *node,
            const gchar *path)
{
	const gchar      *level = lrg_editor_get_path (editor);
	g_autofree gchar *folder = level != NULL ? g_path_get_dirname (level) : NULL;
	const gchar      *places[2];
	guint             i;

	places[0] = folder;
	places[1] = project_dir;
	if (strpbrk (path, "./\\") == NULL)
	{
		/* a name: beside the file of the vehicle */
		g_autofree gchar              *car = NULL;
		g_autoptr(LrgMotorVehicleDef)  def = editor_vehicle_load (editor, project_dir, node, &car, NULL);
		g_autofree gchar              *dir = def != NULL ? g_path_get_dirname (car) : NULL;
		g_autofree gchar              *name = g_strconcat (path, ENDING, NULL);

		return dir != NULL ? g_build_filename (dir, name, NULL) : g_steal_pointer (&name);
	}
	for (i = 0; i < G_N_ELEMENTS (places) && !g_path_is_absolute (path); i++)
	{
		g_autofree gchar *file = places[i] != NULL ? g_build_filename (places[i], path, NULL) : NULL;

		if (file != NULL && g_file_test (file, G_FILE_TEST_IS_REGULAR))
			return g_steal_pointer (&file);
	}
	return g_strdup (path);
}

LrgVehicleSetup *
editor_vehicle_setup_load (LrgEditor           *editor,
                           const gchar         *project_dir,
                           LrgNode             *node,
                           LrgMotorVehicleDef  *def,
                           GError             **error)
{
	const gchar      *path = editor_air_word (editor_vehicle_desc (node, NULL), "setup-path", "");
	g_autofree gchar *file = NULL;

	if (*path == '\0')
		return lrg_vehicle_setup_new (def);
	file = find_setup (editor, project_dir, node, path);
	return lrg_vehicle_setup_new_from_file (def, file, error);
}

/* "Red Car" is red-car */
static gchar *
file_name_of (LrgNode *node)
{
	g_autofree gchar *name = g_ascii_strdown (lrg_node_get_name (node), -1);

	g_strcanon (name, "abcdefghijklmnopqrstuvwxyz0123456789-_", '-');
	return g_strconcat ("setups/", *name != '\0' ? name : "vehicle", ENDING, NULL);
}

gchar *
editor_vehicle_setup_save (LrgEditor        *editor,
                           const gchar      *project_dir,
                           LrgNode          *node,
                           LrgVehicleSetup  *setup,
                           const gchar      *file,
                           GError          **error)
{
	guint             index = 0;
	LrgComponentDesc *desc = editor_vehicle_desc (node, &index);
	g_autofree gchar *path = g_strdup (file != NULL ? file : editor_air_word (desc, "setup-path", ""));
	g_autofree gchar *to = NULL;
	g_auto(GValue)    value = G_VALUE_INIT;

	/* a name is one of the engine's own files, and those are not to be written */
	if (*path == '\0' || strpbrk (path, "./\\") == NULL)
	{
		g_free (path);
		path = file_name_of (node);
	}
	if (!g_path_is_absolute (path) && project_dir == NULL)
	{
		g_set_error_literal (error, G_FILE_ERROR, G_FILE_ERROR_INVAL, "The level has to be saved before its vehicles can have setups");
		return NULL;
	}
	to = g_path_is_absolute (path) ? g_strdup (path) : find_setup (editor, project_dir, node, path);
	if (!g_path_is_absolute (to))
	{
		g_autofree gchar *full = g_build_filename (project_dir, path, NULL);

		g_free (to);
		to = g_steal_pointer (&full);
	}
	if (!sp_make_parent (to, error) || !lrg_vehicle_setup_save (setup, to, error))
		return NULL;
	if (strcmp (path, editor_air_word (desc, "setup-path", "")) != 0)
	{
		g_value_init (&value, G_TYPE_STRING);
		g_value_set_string (&value, path);
		(void) lrg_editor_set_component_value (editor, node, index, "setup-path", &value, FALSE);
	}
	return g_steal_pointer (&path);
}

/* ==========================================================================
 * vehicle.setup
 * ========================================================================== */

/* {name: value}: numbers, words of a choice, and true or false for on and off */
static gboolean
read_set (JsonObject       *params,
          LrgVehicleSetup  *setup,
          GError          **error)
{
	g_autoptr(GList)  names = NULL;
	g_autoptr(GError) local = NULL;
	JsonObject       *set;
	GList            *l;

	if (!sp_has (params, "set"))
		return TRUE;
	if (!JSON_NODE_HOLDS_OBJECT (json_object_get_member (params, "set")))
		return sp_bad (error, "set", "an object of names and values");
	set = json_object_get_object_member (params, "set");
	names = json_object_get_members (set);
	for (l = names; l != NULL; l = l->next)
	{
		const gchar *name = l->data;
		JsonNode    *node = json_object_get_member (set, name);
		const GType  type = JSON_NODE_HOLDS_VALUE (node) ? json_node_get_value_type (node) : G_TYPE_INVALID;
		gboolean     good;

		if (type == G_TYPE_STRING)
			good = lrg_vehicle_setup_set_text (setup, name, json_node_get_string (node), &local);
		else if (type == G_TYPE_BOOLEAN)
			good = lrg_vehicle_setup_set_text (setup, name, json_node_get_boolean (node) ? "on" : "off", &local);
		else if (type == G_TYPE_INT64 || type == G_TYPE_DOUBLE)
			good = lrg_vehicle_setup_set_value (setup, name, json_node_get_double (node), &local);
		else
			return sp_bad (error, name, "a number or a word");
		if (!good)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "%s", local->message);
			return FALSE;
		}
	}
	return TRUE;
}

/* reset: a name, or true for all */
static gboolean
read_reset (JsonObject       *params,
            LrgVehicleSetup  *setup,
            GError          **error)
{
	JsonNode *node = sp_has (params, "reset") ? json_object_get_member (params, "reset") : NULL;

	if (node == NULL)
		return TRUE;
	if (JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) == G_TYPE_BOOLEAN)
	{
		if (json_node_get_boolean (node))
			lrg_vehicle_setup_reset (setup, NULL);
		return TRUE;
	}
	if (!JSON_NODE_HOLDS_VALUE (node) || json_node_get_value_type (node) != G_TYPE_STRING || lrg_vehicle_setup_find (setup, json_node_get_string (node)) < 0)
		return sp_bad (error, "reset", "true, or the name of one thing that can be set");
	lrg_vehicle_setup_reset (setup, json_node_get_string (node));
	return TRUE;
}

static JsonObject *
setup_to_json (LrgVehicleSetup *setup)
{
	JsonObject *o = json_object_new ();
	JsonArray  *a = json_array_new ();
	guint       i, k;

	for (i = 0; i < lrg_vehicle_setup_get_n_items (setup); i++)
	{
		LrgVehicleSetupItem  item;
		JsonObject          *r = json_object_new ();

		(void) lrg_vehicle_setup_get_item (setup, i, &item);
		json_object_set_string_member (r, "name", item.name);
		json_object_set_string_member (r, "group", item.group);
		json_object_set_string_member (r, "label", item.label);
		if (item.choices != NULL)
		{
			g_autofree gchar *text = lrg_vehicle_setup_get_text (setup, item.name);
			JsonArray        *choices = json_array_new ();

			for (k = 0; item.choices[k] != NULL; k++)
				json_array_add_string_element (choices, item.choices[k]);
			json_object_set_string_member (r, "value", text);
			json_object_set_string_member (r, "usual", item.choices[(guint) item.usual]);
			json_object_set_array_member (r, "choices", choices);
		}
		else
		{
			json_object_set_double_member (r, "value", editor_vehicle_rounded (lrg_vehicle_setup_get_value (setup, item.name)));
			json_object_set_double_member (r, "usual", editor_vehicle_rounded (item.usual));
			json_object_set_double_member (r, "least", editor_vehicle_rounded (item.least));
			json_object_set_double_member (r, "most", editor_vehicle_rounded (item.most));
			json_object_set_double_member (r, "step", item.step);
			json_object_set_string_member (r, "unit", item.unit);
		}
		json_object_set_boolean_member (r, "set", lrg_vehicle_setup_is_set (setup, item.name));
		json_array_add_object_element (a, r);
	}
	json_object_set_int_member (o, "n_set", lrg_vehicle_setup_get_n_set (setup));
	json_object_set_array_member (o, "items", a);
	return o;
}

/* vehicle.setup {node?, reset?, set?, file?}: all is read before anything is written */
JsonNode *
editor_vehicle_setup_method (LrgEditorServer   *server,
                             JsonObject        *params,
                             LrgNode          **out_node,
                             LrgVehicleSetup  **out_setup,
                             GError           **error)
{
	LrgEditor                     *editor = lrg_editor_server_get_editor (server);
	const gchar                   *project = lrg_editor_server_get_project_dir (server);
	LrgNode                       *node = editor_vehicle_named (editor, params, error);
	g_autoptr(LrgMotorVehicleDef)  def = NULL;
	g_autoptr(LrgMotorVehicleDef)  tuned = NULL;
	g_autoptr(LrgVehicleSetup)     setup = NULL;
	g_autoptr(GError)              local = NULL;
	g_autofree gchar              *path = NULL;
	const gchar                   *file;
	const gboolean                 all = sp_has (params, "reset") && json_node_get_value_type (json_object_get_member (params, "reset")) == G_TYPE_BOOLEAN;
	JsonObject                    *o;

	if (out_node != NULL)
		*out_node = node;
	if (node == NULL || !sp_str (params, "file", FALSE, &file, error))
		return NULL;
	if (file != NULL && !g_str_has_suffix (file, ENDING))
	{
		sp_bad (error, "file", "a file name ending in " ENDING);
		return NULL;
	}
	def = editor_vehicle_load (editor, project, node, NULL, &local);
	if (def == NULL)
		return sp_fail (error, local);
	setup = editor_vehicle_setup_load (editor, project, node, def, &local);
	/* a damaged file does not stand in the way of a new beginning */
	if (setup == NULL && all)
		setup = lrg_vehicle_setup_new (def);
	else if (setup == NULL)
		return sp_fail (error, local);
	g_clear_error (&local);
	if (!read_reset (params, setup, error) || !read_set (params, setup, error))
		return NULL;
	/* each value may be good, and the vehicle none */
	tuned = lrg_vehicle_setup_apply (setup, &local);
	if (tuned == NULL)
		return sp_fail (error, local);
	if (sp_has (params, "set") || sp_has (params, "reset") || file != NULL)
	{
		path = editor_vehicle_setup_save (editor, project, node, setup, file, &local);
		if (path == NULL)
			return sp_fail (error, local);
		if (out_setup != NULL)
			*out_setup = g_object_ref (setup);
	}
	o = setup_to_json (setup);
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	json_object_set_string_member (o, "file", editor_air_word (editor_vehicle_desc (node, NULL), "setup-path", ""));
	return sp_node (o);
}

static JsonNode *
m_setup (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	return editor_vehicle_setup_method (server, params, NULL, NULL, error);
}

/* ==========================================================================
 * vehicle.bench
 * ========================================================================== */

/* tests: ["sprint", "skid-pad"], or the same with commas between them in one string */
static gboolean
read_tests (JsonObject            *params,
            LrgVehicleBenchTests  *tests,
            GError               **error)
{
	g_autoptr(GFlagsClass)  klass = g_type_class_ref (LRG_TYPE_VEHICLE_BENCH_TESTS);
	g_autoptr(GPtrArray)    words = g_ptr_array_new_with_free_func (g_free);
	JsonNode               *node = sp_has (params, "tests") ? json_object_get_member (params, "tests") : NULL;
	guint                   found = 0;
	guint                   i;

	if (node == NULL)
		return TRUE;
	if (JSON_NODE_HOLDS_ARRAY (node))
	{
		JsonArray *a = json_node_get_array (node);

		for (i = 0; i < json_array_get_length (a); i++)
		{
			JsonNode *one = json_array_get_element (a, i);

			g_ptr_array_add (words, g_strdup (JSON_NODE_HOLDS_VALUE (one) && json_node_get_value_type (one) == G_TYPE_STRING ? json_node_get_string (one) : ""));
		}
	}
	else if (JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) == G_TYPE_STRING)
	{
		g_auto(GStrv) parts = g_strsplit (json_node_get_string (node), ",", -1);

		for (i = 0; parts[i] != NULL; i++)
			g_ptr_array_add (words, g_strdup (g_strstrip (parts[i])));
	}
	for (i = 0; i < words->len; i++)
	{
		const GFlagsValue *value = g_flags_get_value_by_nick (klass, g_ptr_array_index (words, i));

		if (value == NULL)
			break;
		found |= value->value;
	}
	if (found == 0 || i < words->len)
		return sp_bad (error, "tests", "some of sprint, top-speed, brakes, skid-pad, step-steer, cruise or all");
	*tests = (LrgVehicleBenchTests) found;
	return TRUE;
}

static JsonObject *
result_to_json (LrgVehicleBench *bench)
{
	JsonObject            *o = json_object_new ();
	LrgVehicleBenchResult  is;
	LrgVehicleBenchRow     row;
	guint                  i;

	lrg_vehicle_bench_get_result (bench, &is);
	for (i = 0; lrg_vehicle_bench_describe (i, &row); i++)
	{
		gdouble value;

		if (lrg_vehicle_bench_result_get (&is, i, &value))
			json_object_set_double_member (o, row.name, editor_vehicle_rounded (value));
	}
	if ((is.done & LRG_VEHICLE_BENCH_SKID_PAD) != 0)
		json_object_set_boolean_member (o, "tips", is.tips);
	return o;
}

/* The pull and the power at the wheels over the speed, for each gear. */
static JsonArray *
pulls_to_json (LrgVehicleBench *bench)
{
	JsonArray *gears = json_array_new ();
	guint      gear, i, n;

	for (gear = 1; gear <= lrg_vehicle_bench_get_n_gears (bench); gear++)
	{
		const LrgVehicleBenchPull *pulls = lrg_vehicle_bench_get_pulls (bench, gear, &n);
		JsonObject                *o = json_object_new ();
		JsonArray                 *speeds = json_array_new (), *forces = json_array_new (), *powers = json_array_new ();

		for (i = 0; i < n; i++)
		{
			json_array_add_double_element (speeds, editor_vehicle_rounded (pulls[i].speed * 3.6));
			json_array_add_double_element (forces, editor_vehicle_rounded (pulls[i].force));
			json_array_add_double_element (powers, editor_vehicle_rounded (pulls[i].power / 1000.0));
		}
		json_object_set_int_member (o, "gear", gear);
		json_object_set_array_member (o, "kmh", speeds);
		json_object_set_array_member (o, "newton", forces);
		json_object_set_array_member (o, "kw", powers);
		json_array_add_object_element (gears, o);
	}
	return gears;
}

/* vehicle.bench {node?, reset?, set?, tests?, speed?, turn_speed?, cruise_speed?, friction?,
 * curves?}: the vehicle of the file, and with its setup and what set adds to that when that
 * is something; nothing is written */
static JsonNode *
m_bench (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditor                     *editor = lrg_editor_server_get_editor (server);
	const gchar                   *project = lrg_editor_server_get_project_dir (server);
	LrgNode                       *node = editor_vehicle_named (editor, params, error);
	g_autoptr(LrgMotorVehicleDef)  def = NULL;
	g_autoptr(LrgVehicleSetup)     setup = NULL;
	g_autoptr(GError)              local = NULL;
	LrgVehicleBenchSetup           bench;
	LrgVehicleBenchRow             row;
	gdouble                        speed, turn, cruise;
	gboolean                       curves = FALSE;
	JsonObject                    *o;
	JsonObject                    *units;
	guint                          i, k;

	lrg_vehicle_bench_setup_init (&bench);
	speed = bench.speed * 3.6;
	turn = bench.turn_speed * 3.6;
	cruise = bench.cruise_speed * 3.6;
	/* the bounds are those of the bench */
	if (node == NULL || !read_tests (params, &bench.tests, error) || !sp_num (params, "speed", 11.0, 360.0, &speed, error) ||
	    !sp_num (params, "turn_speed", 18.0, 216.0, &turn, error) || !sp_num (params, "cruise_speed", 11.0, 288.0, &cruise, error) ||
	    !sp_num (params, "friction", 0.05, 1.5, &bench.friction, error) || !sp_bool (params, "curves", &curves, error))
		return NULL;
	bench.speed = speed / 3.6;
	bench.turn_speed = turn / 3.6;
	bench.cruise_speed = cruise / 3.6;
	def = editor_vehicle_load (editor, project, node, NULL, &local);
	if (def == NULL)
		return sp_fail (error, local);
	setup = editor_vehicle_setup_load (editor, project, node, def, &local);
	if (setup == NULL)
		return sp_fail (error, local);
	if (!read_reset (params, setup, error) || !read_set (params, setup, error))
		return NULL;

	o = json_object_new ();
	units = json_object_new ();
	for (i = 0; lrg_vehicle_bench_describe (i, &row); i++)
		json_object_set_string_member (units, row.name, row.unit);
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	json_object_set_object_member (o, "units", units);
	for (k = 0; k < (lrg_vehicle_setup_get_n_set (setup) > 0 ? 2u : 1u); k++)
	{
		g_autoptr(LrgMotorVehicleDef) one = k == 0 ? g_object_ref (def) : lrg_vehicle_setup_apply (setup, &local);
		g_autoptr(LrgVehicleBench)    run = one != NULL ? lrg_vehicle_bench_new (one) : NULL;
		JsonObject                   *is;

		if (run == NULL || !lrg_vehicle_bench_run (run, &bench, &local))
		{
			json_object_unref (o);
			return sp_fail (error, local);
		}
		is = result_to_json (run);
		if (curves)
			json_object_set_array_member (is, "gears", pulls_to_json (run));
		json_object_set_object_member (o, k == 0 ? "file" : "setup", is);
	}
	return sp_node (o);
}

void
editor_server_register_vehicle_setup (LrgEditorServer *self)
{
	lrg_editor_server_register_method (self, "vehicle.setup", m_setup, NULL, NULL);
	lrg_editor_server_register_method (self, "vehicle.bench", m_bench, NULL, NULL);
}
