/* lrg-editor-server-vehicle.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The vehicle.* IPC methods: which vehicles there are, what their files say, adding one,
 * what of it is simulated and what will not work.  The Vehicle panel uses the same
 * functions; vehicle.show, vehicle.state and vehicle.drive are its own, for they ask the
 * level that plays.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-vehicle-private.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "lrg-editor-server-vehicle-private.h"
#include "lrg-editor-selection.h"
#include "lrg-editor-vehicle-setup-private.h"

gdouble
editor_vehicle_rounded (gdouble v)
{
	/* four digits are plenty, and JSON has no numbers that are none */
	gdouble scale;

	if (!isfinite (v) || fabs (v) < 1e-6)
		return 0.0;
	scale = pow (10.0, 3.0 - floor (log10 (fabs (v))));
	return floor (v * scale + 0.5) / scale;
}

static void
set_number (JsonObject  *o,
            const gchar *key,
            gdouble      v)
{
	json_object_set_double_member (o, key, editor_vehicle_rounded (v));
}

static void
set_text (JsonObject  *o,
          const gchar *key,
          const gchar *text)
{
	if (text != NULL && *text != '\0')
		json_object_set_string_member (o, key, text);
}

LrgNode *
editor_vehicle_named (LrgEditor   *editor,
                      JsonObject  *params,
                      GError     **error)
{
	g_autoptr(GPtrArray)  all = NULL;
	const gchar          *ref;
	LrgNode              *node;
	LrgNode              *car;

	if (!sp_str (params, "node", FALSE, &ref, error))
		return NULL;
	if (ref != NULL)
	{
		node = lrg_editor_find_node (editor, ref);
		if (node == NULL)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
			return NULL;
		}
		car = editor_vehicle_of (node);
		if (car == NULL)
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "'%s' has no motor-vehicle3d", lrg_node_get_name (node));
		return car;
	}
	car = editor_vehicle_of (lrg_editor_selection_get_primary (lrg_editor_get_selection (editor)));
	if (car != NULL)
		return car;
	/* the only one is meant when none is selected */
	all = editor_vehicle_in_level (editor);
	if (all->len == 1)
		return g_ptr_array_index (all, 0);
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	             all->len == 0 ? "There is no vehicle in this level" : "Which one? Name the node: there are %u vehicles", all->len);
	return NULL;
}

/* vehicle.list: what is in the level, and what can be added */
static JsonNode *
m_list (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor            *editor = lrg_editor_server_get_editor (server);
	g_autoptr(GPtrArray)  cars = editor_vehicle_in_level (editor);
	g_autoptr(GPtrArray)  items = editor_vehicle_items ();
	g_auto(GStrv)         names = editor_vehicle_names ();
	JsonObject           *o = json_object_new ();
	JsonArray            *a = json_array_new ();
	guint                 i;

	for (i = 0; i < cars->len; i++)
	{
		LrgNode    *node = g_ptr_array_index (cars, i);
		JsonObject *r = json_object_new ();

		json_object_set_string_member (r, "node", lrg_node_get_guid (node));
		json_object_set_string_member (r, "name", lrg_node_get_name (node));
		json_object_set_string_member (r, "vehicle", editor_air_word (editor_vehicle_desc (node, NULL), "vehicle-path", ""));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "in_level", a);
	a = json_array_new ();
	for (i = 0; i < items->len; i++)
	{
		const EditorVehicleItem *item = g_ptr_array_index (items, i);
		JsonObject              *r;

		if (item->id == NULL)
			continue;
		r = json_object_new ();
		json_object_set_string_member (r, "kind", item->id);
		json_object_set_string_member (r, "label", item->label);
		json_object_set_string_member (r, "what", item->what);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "items", a);
	a = json_array_new ();
	for (i = 0; names[i] != NULL; i++)
		json_array_add_string_element (a, names[i]);
	json_object_set_array_member (o, "files", a);
	return sp_node (o);
}

static JsonArray *
systems_to_json (LrgEditor   *editor,
                 const gchar *project_dir,
                 LrgNode     *node)
{
	const gchar * const *systems = lrg_vehicle_system_list ();
	JsonArray           *a = json_array_new ();
	guint                i;

	for (i = 0; systems[i] != NULL; i++)
	{
		g_autofree gchar   *meaning = lrg_substance_part_describe (systems[i], NULL);
		g_autofree gchar   *cost = lrg_substance_part_describe_cost (systems[i]);
		const gchar        *who = "";
		LrgSubstanceSwitch  own = LRG_SUBSTANCE_SWITCH_UNSAID;
		const gboolean      on = editor_vehicle_decide (editor, project_dir, node, systems[i], &who, &own);
		JsonObject         *r = json_object_new ();

		json_object_set_string_member (r, "system", systems[i]);
		json_object_set_boolean_member (r, "on", on);
		json_object_set_string_member (r, "said_by", *who != '\0' ? who : "nobody");
		json_object_set_string_member (r, "own", own == LRG_SUBSTANCE_SWITCH_ON ? "on" : own == LRG_SUBSTANCE_SWITCH_OFF ? "off" : "unsaid");
		set_text (r, "meaning", meaning);
		set_text (r, "cost", cost);
		json_array_add_object_element (a, r);
	}
	return a;
}

static JsonArray *
findings_to_json (LrgEditor   *editor,
                  const gchar *project_dir,
                  LrgNode     *node)
{
	static const gchar *const weights[] = { "info", "warning", "error" };
	g_autoptr(GArray)         findings = editor_vehicle_check (editor, project_dir, node);
	JsonArray                *a = json_array_new ();
	guint                     i;

	for (i = 0; i < findings->len; i++)
	{
		const EditorVehicleFinding *finding = &g_array_index (findings, EditorVehicleFinding, i);
		JsonObject                 *r = json_object_new ();

		json_object_set_string_member (r, "severity", weights[finding->weight]);
		json_object_set_string_member (r, "kind", finding->kind);
		json_object_set_string_member (r, "text", finding->text);
		set_text (r, "node", finding->guid);
		json_array_add_object_element (a, r);
	}
	return a;
}

/* [rpm, N m, kW] from @low to @high, of the electric motor or of the engine alone. */
static JsonArray *
curve_to_json (const LrgMotorVehicleSpec *spec,
               gdouble                    low,
               gdouble                    high,
               gboolean                   electric)
{
	JsonArray *a = json_array_new ();
	guint      i;

	for (i = 0; i <= 20u; i++)
	{
		const gdouble rpm = low + (high - low) * i / 20.0;
		gdouble       motor;
		const gdouble both = editor_vehicle_torque (spec, rpm, &motor);
		const gdouble torque = electric ? motor : both - motor;
		JsonArray    *point = json_array_new ();

		json_array_add_double_element (point, editor_vehicle_rounded (rpm));
		json_array_add_double_element (point, editor_vehicle_rounded (torque));
		json_array_add_double_element (point, editor_vehicle_rounded (torque * rpm * G_PI / 30000.0));
		json_array_add_array_element (a, point);
	}
	return a;
}

/* What the file says. */
static void
file_to_json (JsonObject         *o,
              LrgMotorVehicleDef *def)
{
	LrgMotorVehicleSpec spec;
	JsonObject         *part;
	JsonArray          *a;
	gfloat              centre[3];
	guint               i;

	lrg_motor_vehicle_def_get_spec (def, &spec);
	set_text (o, "title", lrg_motor_vehicle_def_get_name (def));
	set_number (o, "mass", lrg_motor_vehicle_def_get_mass (def, centre, NULL));
	a = json_array_new ();
	for (i = 0; i < 3; i++)
		json_array_add_double_element (a, editor_vehicle_rounded ((gdouble) centre[i]));
	json_object_set_array_member (o, "centre", a);
	json_object_set_string_member (o, "drives", editor_vehicle_layout (&spec));
	json_object_set_string_member (o, "power", sp_nick (LRG_TYPE_MOTOR_POWER, (gint) spec.power));
	if (spec.power != LRG_MOTOR_POWER_ELECTRIC)
		set_number (o, "tank", spec.tank);

	a = json_array_new ();
	for (i = 0; i < spec.n_axles; i++)
	{
		const LrgMotorAxleSpec *axle = &spec.axles[i];
		gdouble                 radius;
		const gdouble           height = editor_vehicle_hub_height (axle, &radius);
		g_autofree gchar       *left = editor_vehicle_wheel_name (i, spec.n_axles, 0);

		part = json_object_new ();
		*strrchr (left, '-') = '\0';
		json_object_set_string_member (part, "name", left);
		set_number (part, "along", axle->along);
		set_number (part, "height", height);
		set_number (part, "track", axle->suspension.track);
		set_number (part, "radius", radius);
		set_number (part, "steer_degrees", axle->steer * 180.0 / G_PI);
		json_object_set_boolean_member (part, "driven", axle->driven);
		json_object_set_boolean_member (part, "twin", axle->twin > 0.0);
		json_array_add_object_element (a, part);
	}
	json_object_set_array_member (o, "axles", a);

	/* each only where there is one */
	if (spec.power != LRG_MOTOR_POWER_ELECTRIC)
	{
		part = json_object_new ();
		json_object_set_string_member (part, "kind", sp_nick (LRG_TYPE_COMBUSTION_KIND, (gint) spec.engine.kind));
		set_number (part, "displacement", spec.engine.displacement);
		json_object_set_int_member (part, "cylinders", spec.engine.cylinders);
		json_object_set_boolean_member (part, "turbo", spec.engine.boost > 0.0);
		set_number (part, "idle_rpm", spec.engine.idle_rpm);
		set_number (part, "limit_rpm", spec.engine.limit_rpm);
		json_object_set_array_member (part, "curve", curve_to_json (&spec, spec.engine.idle_rpm, spec.engine.limit_rpm, FALSE));
		json_object_set_object_member (o, "engine", part);
	}
	if (spec.power != LRG_MOTOR_POWER_COMBUSTION)
	{
		part = json_object_new ();
		set_number (part, "peak_torque", spec.motor.peak_torque);
		set_number (part, "peak_power", spec.motor.peak_power / 1000.0);
		set_number (part, "limit_rpm", spec.motor.limit_rpm);
		set_number (part, "battery", spec.motor.energy);
		json_object_set_array_member (part, "curve", curve_to_json (&spec, 0.0, spec.motor.limit_rpm, TRUE));
		json_object_set_object_member (o, "motor", part);
	}

	part = json_object_new ();
	json_object_set_string_member (part, "kind", sp_nick (LRG_TYPE_GEARBOX_KIND, (gint) spec.gearbox.kind));
	a = json_array_new ();
	for (i = 0; i < spec.gearbox.n_forward; i++)
		json_array_add_double_element (a, editor_vehicle_rounded (spec.gearbox.forward[i]));
	json_object_set_array_member (part, "forward", a);
	json_object_set_int_member (part, "reverse_gears", spec.gearbox.n_reverse);
	json_object_set_object_member (o, "gearbox", part);
}

/* vehicle.info {node?} */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor                     *editor = lrg_editor_server_get_editor (server);
	const gchar                   *project_dir = lrg_editor_server_get_project_dir (server);
	LrgNode                       *node = editor_vehicle_named (editor, params, error);
	g_autoptr(LrgMotorVehicleDef)  def = NULL;
	g_autoptr(GError)              local = NULL;
	g_autofree gchar              *file = NULL;
	LrgComponentDesc              *desc;
	JsonObject                    *o;

	if (node == NULL)
		return NULL;
	desc = editor_vehicle_desc (node, NULL);
	def = editor_vehicle_load (editor, project_dir, node, &file, &local);
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	json_object_set_string_member (o, "vehicle", editor_air_word (desc, "vehicle-path", ""));
	set_text (o, "file", file);
	if (def != NULL)
		file_to_json (o, def);
	else
		json_object_set_string_member (o, "error", local->message);
	json_object_set_string_member (o, "aids", *editor_air_word (desc, "aids", "") != '\0' ? editor_air_word (desc, "aids", "") : "as its file says");
	json_object_set_string_member (o, "preset", sp_nick (LRG_TYPE_VEHICLE_PRESET, (gint) editor_vehicle_get_preset (node)));
	json_object_set_array_member (o, "systems", systems_to_json (editor, project_dir, node));
	json_object_set_array_member (o, "findings", findings_to_json (editor, project_dir, node));
	return sp_node (o);
}

/* vehicle.create {kind, location?, parent?} */
static JsonNode *
m_create (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditor         *editor = lrg_editor_server_get_editor (server);
	g_autoptr(GError)  local = NULL;
	const gchar       *kind;
	const gchar       *ref;
	LrgNode           *parent = NULL;
	LrgNode           *node;
	JsonObject        *o;
	gboolean           placed = FALSE;
	gfloat             at[3] = { 0.0f, 0.0f, 0.0f };

	if (!sp_str (params, "kind", TRUE, &kind, error) || !sp_vec (params, "location", 3, at, &placed, error) || !sp_str (params, "parent", FALSE, &ref, error))
		return NULL;
	if (ref != NULL && (parent = lrg_editor_find_node (editor, ref)) == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
		return NULL;
	}
	if (!editor_vehicle_has_item (kind))
	{
		sp_bad (error, "kind", "one of the items of vehicle.list");
		return NULL;
	}
	node = editor_vehicle_create (editor, lrg_editor_server_get_project_dir (server), kind, at, parent, &local);
	if (node == NULL)
		return sp_fail (error, local);
	/* a place that was named is meant exactly */
	if (placed && !g_str_has_prefix (kind, "towing-"))
		lrg_node_set_location_xyz (node, at[0], at[1], at[2]);
	lrg_editor_select (editor, node, FALSE);
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	return sp_node (o);
}

/* vehicle.systems {node?, preset?, system?, state?: on | off | unsaid} */
static JsonNode *
m_systems (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	LrgEditor         *editor = lrg_editor_server_get_editor (server);
	const gchar       *project_dir = lrg_editor_server_get_project_dir (server);
	LrgNode           *node = editor_vehicle_named (editor, params, error);
	g_autoptr(GError)  local = NULL;
	const gchar       *system;
	gint               state = -1;
	gint               preset = -1;
	gboolean           done;
	JsonObject        *o;

	if (node == NULL || !sp_str (params, "system", FALSE, &system, error))
		return NULL;
	/* true and false are as good as "on" and "off": state=on is true to lrgeditorctl */
	if (sp_has (params, "state") && json_node_get_value_type (json_object_get_member (params, "state")) == G_TYPE_BOOLEAN)
		state = json_object_get_boolean_member (params, "state") ? LRG_SUBSTANCE_SWITCH_ON : LRG_SUBSTANCE_SWITCH_OFF;
	else if (!sp_enum (params, "state", LRG_TYPE_SUBSTANCE_SWITCH, &state, error))
		return NULL;
	if (!sp_enum (params, "preset", LRG_TYPE_VEHICLE_PRESET, &preset, error))
		return NULL;
	if ((system != NULL) != (state >= 0))
	{
		sp_bad (error, system != NULL ? "state" : "system", "given with the other one");
		return NULL;
	}
	/* all of it is one step; without a change it is none */
	lrg_editor_begin_group (editor, "Systems of the Vehicle");
	done = system == NULL || editor_vehicle_set_system (editor, project_dir, node, system, (LrgSubstanceSwitch) state, &local);
	if (done && preset >= 0)
		(void) editor_vehicle_set_preset (editor, node, (LrgVehiclePreset) preset);
	lrg_editor_end_group (editor);
	if (!done)
		return sp_fail (error, local);
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	json_object_set_string_member (o, "preset", sp_nick (LRG_TYPE_VEHICLE_PRESET, (gint) editor_vehicle_get_preset (node)));
	json_object_set_array_member (o, "systems", systems_to_json (editor, project_dir, node));
	return sp_node (o);
}

/* vehicle.problems {node?}: of one, or of all in the level */
static JsonNode *
m_problems (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	LrgEditor            *editor = lrg_editor_server_get_editor (server);
	LrgNode              *node = NULL;
	g_autoptr(GPtrArray)  all = NULL;
	JsonObject           *o;

	if (sp_has (params, "node") && (node = editor_vehicle_named (editor, params, error)) == NULL)
		return NULL;
	all = editor_vehicle_in_level (editor);
	o = json_object_new ();
	json_object_set_int_member (o, "vehicles", node != NULL ? 1 : all->len);
	json_object_set_array_member (o, "findings", findings_to_json (editor, lrg_editor_server_get_project_dir (server), node));
	return sp_node (o);
}

/* vehicle.presets {type?}: names for air.preset, which applies one to any component */
static JsonNode *
m_presets (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	static const gchar *const types[] = { "motor-vehicle3d", "drive-surface3d", "tow-anchor3d", "tow-line3d", "vehicle-winch3d", "coupling3d",
	                                     "drive-line3d", "motor-driver3d", "machine-operator3d" };
	const gchar              *only;
	JsonObject               *o;
	guint                     t;
	guint                     i;

	if (!sp_str (params, "type", FALSE, &only, error))
		return NULL;
	o = json_object_new ();
	for (t = 0; t < G_N_ELEMENTS (types); t++)
	{
		guint                  n;
		const EditorAirPreset *presets = editor_vehicle_presets (types[t], &n);
		JsonArray             *a;

		if (only != NULL && strcmp (only, types[t]) != 0)
			continue;
		a = json_array_new ();
		for (i = 0; i < n; i++)
			json_array_add_string_element (a, presets[i].name);
		json_object_set_array_member (o, types[t], a);
	}
	return sp_node (o);
}

gboolean
editor_vehicle_read_crash (JsonObject         *params,
                           LrgCrashTestSetup  *setup,
                           GError            **error)
{
	gdouble      kmh = setup->speed * 3.6;
	gint         side = (gint) setup->side;
	gint         into = (gint) setup->obstacle;
	const gchar *from;

	if (!sp_num (params, "speed", 9.0, 216.0, &kmh, error) || !sp_enum (params, "side", LRG_TYPE_CRASH_SIDE, &side, error) ||
	    !sp_num (params, "overlap", 0.1, 1.0, &setup->overlap, error) || !sp_str (params, "from", FALSE, &from, error) ||
	    !sp_enum (params, "into", LRG_TYPE_CRASH_OBSTACLE, &into, error) || !sp_num (params, "mass", 10.0, 100000.0, &setup->mass, error) ||
	    !sp_bool (params, "yields", &setup->yields, error) || !sp_bool (params, "belted", &setup->belted, error) ||
	    !sp_num (params, "seconds", 0.1, 5.0, &setup->seconds, error))
		return FALSE;
	if (from != NULL && !g_str_equal (from, "left") && !g_str_equal (from, "right"))
	{
		sp_bad (error, "from", "left or right");
		return FALSE;
	}
	if (from != NULL)
		setup->from_right = g_str_equal (from, "right");
	if (sp_has (params, "speed"))
		setup->speed = kmh / 3.6;
	setup->side = (LrgCrashSide) side;
	setup->obstacle = (LrgCrashObstacle) into;
	return TRUE;
}

JsonObject *
editor_vehicle_crash_to_json (LrgCrashTest *hall)
{
	static const gchar *const  sides[4] = { "front", "rear", "left", "right" };
	const gchar * const       *broken = lrg_crash_test_get_broken (hall);
	JsonObject                *o = json_object_new ();
	JsonObject                *part;
	JsonArray                 *a = json_array_new ();
	LrgCrashTestResult         is;
	const gfloat              *curve;
	guint                      n;
	guint                      i;

	lrg_crash_test_get_result (hall, &is);
	set_number (o, "hardest_g", is.hardest);
	set_number (o, "mean_g", is.mean);
	set_number (o, "lasted_ms", 1000.0 * is.lasted);
	set_number (o, "back", is.back);
	set_number (o, "bent_kj", is.bent / 1000.0);
	part = json_object_new ();
	for (i = 0; i < 4; i++)
		set_number (part, sides[i], is.crush[i]);
	json_object_set_object_member (o, "shorter", part);
	for (i = 0; i < LRG_OCCUPANT_SEAT_LAST; i++)
	{
		const LrgOccupantLoads *loads = &is.people[i];

		part = json_object_new ();
		set_number (part, "risk", is.risk[i]);
		set_number (part, "hic15", loads->hic15);
		set_number (part, "chest_g", loads->chest);
		set_number (part, "chest_mm", 1000.0 * loads->deflection);
		set_number (part, "neck_n", MAX (loads->neck_tension, loads->neck_compression));
		set_number (part, "thigh_n", loads->femur);
		set_number (part, "belt_n", loads->shoulder_belt);
		json_object_set_object_member (o, sp_nick (LRG_TYPE_OCCUPANT_SEAT, (gint) i), part);
	}
	part = json_object_new ();
	for (i = 0; broken[i] != NULL; i++)
		set_number (part, broken[i], lrg_crash_test_get_amount (hall, broken[i]));
	json_object_set_object_member (o, "broken", part);
	/* 10 ms apart are enough to read; the hardest is above */
	curve = lrg_crash_test_get_curve (hall, &n);
	for (i = 0; i < n; i += LRG_CRASH_TEST_RATE / 100u)
		json_array_add_double_element (a, editor_vehicle_rounded ((gdouble) curve[i]));
	json_object_set_array_member (o, "curve", a);
	return o;
}

/* vehicle.crash {node?, and those of editor_vehicle_read_crash()}: in a hall of its own; the
 * level stays as it is */
static JsonNode *
m_crash (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditor                     *editor = lrg_editor_server_get_editor (server);
	LrgNode                       *node = editor_vehicle_named (editor, params, error);
	g_autoptr(LrgMotorVehicleDef)  def = NULL;
	g_autoptr(LrgCrashTest)        hall = NULL;
	g_autoptr(GError)              local = NULL;
	LrgCrashTestSetup              setup;
	JsonObject                    *o;

	lrg_crash_test_setup_init (&setup);
	if (node == NULL || !editor_vehicle_read_crash (params, &setup, error))
		return NULL;
	def = editor_vehicle_load (editor, lrg_editor_server_get_project_dir (server), node, NULL, &local);
	if (def == NULL)
		return sp_fail (error, local);
	hall = lrg_crash_test_new (def);
	if (!lrg_crash_test_run (hall, &setup, &local))
		return sp_fail (error, local);
	o = editor_vehicle_crash_to_json (hall);
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	return sp_node (o);
}

void
editor_server_register_vehicle (LrgEditorServer *self)
{
	lrg_editor_server_register_method (self, "vehicle.crash", m_crash, NULL, NULL);
	lrg_editor_server_register_method (self, "vehicle.list", m_list, NULL, NULL);
	editor_server_register_vehicle_setup (self);
	lrg_editor_server_register_method (self, "vehicle.info", m_info, NULL, NULL);
	lrg_editor_server_register_method (self, "vehicle.create", m_create, NULL, NULL);
	lrg_editor_server_register_method (self, "vehicle.systems", m_systems, NULL, NULL);
	lrg_editor_server_register_method (self, "vehicle.problems", m_problems, NULL, NULL);
	lrg_editor_server_register_method (self, "vehicle.presets", m_presets, NULL, NULL);
}
