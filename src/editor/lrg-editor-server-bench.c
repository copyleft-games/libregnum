/* lrg-editor-server-bench.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The substance.* IPC methods: materials, their tests, their files and the switches of
 * the parts.  They do what the panel "Test bench" does, without it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-bench-private.h"
#include "lrg-editor-selection.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "../level/lrg-node.h"
#include "../substance/lrg-substance-bench-private.h"
#include "../substance/lrg-substance-private.h"

#define MOST_AT_ONCE (16u)    /* materials in one substance.test: the editor waits for them */

static LrgSubstance *
need_material (LrgEditorServer  *server,
               JsonObject       *params,
               const gchar      *key,
               GError          **error)
{
	const gchar       *name;
	LrgSubstance      *substance;
	g_autoptr(GError)  local = NULL;

	if (!sp_str (params, key, TRUE, &name, error))
		return NULL;
	substance = lrg_substance_library_get (editor_bench_library (lrg_editor_server_get_project_dir (server)), name, &local);
	if (substance == NULL)
		sp_fail (error, local);
	return substance;
}

static void
fail (GError       **error,
      const GError  *local)
{
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "%s", local->message);
}

/* what the test bench is asked for besides: each parameter that is not one of @known is
 * an option, "thickness": "4 mm"; for @kind alone when that is said */
static gboolean
set_options (LrgSubstanceBench   *bench,
             const gchar         *kind,
             JsonObject          *params,
             const gchar *const  *known,
             GError             **error)
{
	g_autoptr(GList) members = params != NULL ? json_object_get_members (params) : NULL;
	GList           *m;

	for (m = members; m != NULL; m = m->next)
	{
		JsonNode         *node = json_object_get_member (params, m->data);
		g_autofree gchar *text = NULL;
		g_autofree gchar *name = NULL;
		g_autoptr(GError) local = NULL;

		if (g_strv_contains (known, m->data))
			continue;
		if (JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) == G_TYPE_STRING)
			text = json_node_dup_string (node);
		else if (JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) != G_TYPE_BOOLEAN)
		{
			gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];

			text = g_strdup (g_ascii_dtostr (buffer, sizeof buffer, json_node_get_double (node)));
		}
		else
			return sp_bad (error, m->data, "a number or a text with a unit");
		if (kind != NULL && strchr (m->data, '.') == NULL && lrg_substance_test_describe_option (kind, m->data, NULL, NULL, NULL, NULL) != NULL)
			name = g_strdup_printf ("%s.%s", kind, (const gchar *) m->data);
		if (!lrg_substance_bench_set (bench, name != NULL ? name : m->data, text, &local))
		{
			fail (error, local);
			return FALSE;
		}
	}
	return TRUE;
}

/* substance.list {search?} */
static JsonNode *
m_list (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgSubstanceLibrary *library = editor_bench_library (lrg_editor_server_get_project_dir (server));
	const gchar         *search = NULL;
	g_auto(GStrv)        names = NULL;
	g_auto(GStrv)        problems = NULL;
	JsonObject          *o;
	JsonArray           *a;
	guint                i;

	if (!sp_str (params, "search", FALSE, &search, error))
		return NULL;
	names = lrg_substance_library_list (library);
	o = json_object_new ();
	a = json_array_new ();
	for (i = 0; names[i] != NULL; i++)
	{
		LrgSubstance     *s = lrg_substance_library_get (library, names[i], NULL);
		JsonObject       *r;
		g_autofree gchar *all = NULL;
		g_autofree gchar *path = NULL;

		if (s == NULL)
			continue;
		all = g_strjoin (" ", names[i], lrg_substance_get_title (s), lrg_substance_get_class_name (s), NULL);
		if (search != NULL && !g_str_match_string (search, all, TRUE))
			continue;
		path = lrg_substance_get_path (s);
		r = json_object_new ();
		json_object_set_string_member (r, "name", names[i]);
		json_object_set_string_member (r, "title", lrg_substance_get_title (s));
		json_object_set_string_member (r, "class", lrg_substance_get_class_name (s));
		json_object_set_boolean_member (r, "of_engine", path != NULL && _lrg_substance_library_is_foreign (library, path));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "materials", a);
	a = json_array_new ();
	problems = lrg_substance_library_get_problems (library);
	for (i = 0; problems[i] != NULL; i++)
		json_array_add_string_element (a, problems[i]);
	json_object_set_array_member (o, "problems", a);
	return sp_node (o);
}

/* substance.get {material, property?} */
static JsonNode *
m_get (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	LrgSubstance     *s = need_material (server, params, "material", error);
	const gchar      *only = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *data = NULL;
	JsonObject       *o;
	JsonArray        *a;
	guint             i;

	if (s == NULL || !sp_str (params, "property", FALSE, &only, error))
		return NULL;
	o = json_object_new ();
	path = lrg_substance_get_path (s);
	data = lrg_substance_to_data (s);
	json_object_set_string_member (o, "name", lrg_substance_get_name (s));
	json_object_set_string_member (o, "title", lrg_substance_get_title (s));
	json_object_set_string_member (o, "class", lrg_substance_get_class_name (s));
	if (path != NULL)
		json_object_set_string_member (o, "path", path);
	json_object_set_string_member (o, "text", data);
	a = json_array_new ();
	for (i = 1; i <= lrg_substance_property_get_count (); i++)
	{
		const LrgSubstanceProperty *p = lrg_substance_property_get (i);
		JsonObject                 *r;
		gfloat                      color[4];

		if (lrg_substance_get_origin (s, i) == LRG_SUBSTANCE_ORIGIN_UNKNOWN || (only != NULL && strcmp (only, p->name) != 0))
			continue;
		r = json_object_new ();
		json_object_set_string_member (r, "property", p->name);
		if (lrg_substance_get_text (s, i) != NULL)
			json_object_set_string_member (r, "text", lrg_substance_get_text (s, i));
		else if (lrg_substance_get_color (s, i, color))
		{
			g_autofree gchar *hex = g_strdup_printf ("#%02x%02x%02x", (guint) (color[0] * 255.0f + 0.5f), (guint) (color[1] * 255.0f + 0.5f), (guint) (color[2] * 255.0f + 0.5f));

			json_object_set_string_member (r, "text", hex);
		}
		else
		{
			const gdouble     value = lrg_substance_get (s, i);
			g_autofree gchar *text = lrg_substance_format_number (value, p->unit);

			if (isfinite (value))
				json_object_set_double_member (r, "value", value);
			json_object_set_string_member (r, "unit", p->unit);
			json_object_set_string_member (r, "text", text);
		}
		json_object_set_string_member (r, "origin", sp_nick (LRG_TYPE_SUBSTANCE_ORIGIN, lrg_substance_get_origin (s, i)));
		json_object_set_boolean_member (r, "guess", lrg_substance_is_guess (s, i));
		if (lrg_substance_get_source (s, i) != NULL)
			json_object_set_string_member (r, "source", lrg_substance_get_source (s, i));
		if (lrg_substance_get_giver (s, i) != NULL)
			json_object_set_string_member (r, "from", lrg_substance_get_giver (s, i));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "properties", a);
	return sp_node (o);
}

/* substance.make {title, like} */
static JsonNode *
m_make (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	const gchar       *title;
	const gchar       *like;
	g_autofree gchar  *path = NULL;
	g_autofree gchar  *name = NULL;
	g_autoptr(GError)  local = NULL;
	JsonObject        *o;

	if (!sp_str (params, "title", TRUE, &title, error) || !sp_str (params, "like", TRUE, &like, error))
		return NULL;
	path = editor_bench_make (lrg_editor_server_get_editor (server), lrg_editor_server_get_project_dir (server), title, like, &name, &local);
	if (path == NULL)
	{
		fail (error, local);
		return NULL;
	}
	o = json_object_new ();
	json_object_set_string_member (o, "name", name);
	json_object_set_string_member (o, "path", path);
	return sp_node (o);
}

/* substance.set {material, property, value (null takes the line out), source?} */
static JsonNode *
m_set (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	LrgSubstance      *s = need_material (server, params, "material", error);
	const gchar       *property;
	const gchar       *source = NULL;
	g_autofree gchar  *value = NULL;
	g_autoptr(GError)  local = NULL;
	JsonNode          *node;
	JsonObject        *o;
	g_autofree gchar  *data = NULL;
	guint              handle;

	if (s == NULL || !sp_str (params, "property", TRUE, &property, error) || !sp_str (params, "source", FALSE, &source, error))
		return NULL;
	node = json_object_has_member (params, "value") ? json_object_get_member (params, "value") : NULL;
	if (node == NULL)
	{
		sp_bad (error, "value", "given; null takes the line out");
		return NULL;
	}
	if (JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) == G_TYPE_STRING)
		value = json_node_dup_string (node);
	else if (JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) != G_TYPE_BOOLEAN)
	{
		gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];

		value = g_strdup (g_ascii_dtostr (buffer, sizeof buffer, json_node_get_double (node)));
	}
	else if (!JSON_NODE_HOLDS_NULL (node))
	{
		sp_bad (error, "value", "a number, a text with a unit, or null");
		return NULL;
	}
	/* an empty text is what a command line has for null */
	if (!editor_bench_change (lrg_editor_server_get_editor (server), s, property, value != NULL && *value != '\0' ? value : NULL, source, &local))
	{
		fail (error, local);
		return NULL;
	}
	o = json_object_new ();
	handle = lrg_substance_property_find (property);
	if (handle != 0)
	{
		g_autofree gchar *now = lrg_substance_describe (s, handle);

		json_object_set_string_member (o, "now", now);
	}
	data = lrg_substance_to_data (s);
	json_object_set_string_member (o, "text", data);
	return sp_node (o);
}

/* substance.tests */
static JsonNode *
m_tests (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_auto(GStrv)                kinds = lrg_substance_test_list_group (NULL);
	JsonObject                  *o = json_object_new ();
	JsonArray                   *a = json_array_new ();
	guint                        i;
	guint                        k;

	for (i = 0; kinds[i] != NULL; i++)
	{
		g_auto(GStrv)  options = lrg_substance_test_list_options (kinds[i]);
		const gchar   *meaning;
		const gchar   *title = lrg_substance_test_describe_kind (kinds[i], &meaning);
		JsonObject    *r = json_object_new ();
		JsonArray     *list = json_array_new ();

		json_object_set_string_member (r, "test", kinds[i]);
		json_object_set_string_member (r, "title", title);
		json_object_set_string_member (r, "meaning", meaning);
		for (k = 0; options[k] != NULL; k++)
		{
			JsonObject       *q = json_object_new ();
			const gchar      *unit;
			const gchar      *choices;
			gdouble           from;
			gdouble           to;
			const gchar      *about = lrg_substance_test_describe_option (kinds[i], options[k], &unit, &from, &to, &choices);
			g_autofree gchar *word = lrg_substance_bench_get_word (bench, kinds[i], options[k]);

			json_object_set_string_member (q, "option", options[k]);
			json_object_set_string_member (q, "usual", word);
			json_object_set_string_member (q, "meaning", about);
			if (unit != NULL)
			{
				json_object_set_string_member (q, "unit", unit);
				json_object_set_double_member (q, "from", from);
				json_object_set_double_member (q, "to", to);
			}
			else
				json_object_set_string_member (q, "choices", choices != NULL ? choices : "any material");
			json_array_add_object_element (list, q);
		}
		json_object_set_array_member (r, "options", list);
		json_object_set_string_member (r, "group", lrg_substance_test_get_group (kinds[i]));
		{
			g_auto(GStrv)  presets = lrg_substance_test_list_presets (kinds[i]);
			JsonArray     *begin = json_array_new ();

			for (k = 0; presets[k] != NULL; k++)
			{
				JsonObject  *q = json_object_new ();
				const gchar *material;
				const gchar *settings = lrg_substance_test_describe_preset (kinds[i], presets[k], &material);

				json_object_set_string_member (q, "preset", presets[k]);
				json_object_set_string_member (q, "material", material);
				json_object_set_string_member (q, "settings", settings);
				json_array_add_object_element (begin, q);
			}
			json_object_set_array_member (r, "presets", begin);
		}
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "tests", a);
	return sp_node (o);
}

/* substance.test {test, material: materials with commas, or preset, points?, wav?, OPTION: ...} */
static JsonNode *
m_test (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	static const gchar *const    known[] = { "test", "material", "preset", "points", "wav", NULL };
	static const gchar *const    exts[] = { ".wav", NULL };
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	LrgSubstanceLibrary         *library = editor_bench_library (lrg_editor_server_get_project_dir (server));
	const gchar                 *kind;
	const gchar                 *materials = NULL;
	const gchar                 *preset = NULL;
	g_autofree gchar            *wav = NULL;
	g_auto(GStrv)                names = NULL;
	gint                         points = 60;
	JsonObject                  *o;
	JsonArray                   *a;
	guint                        i;
	guint                        k;

	if (!sp_str (params, "test", TRUE, &kind, error) || !sp_str (params, "preset", FALSE, &preset, error) || !sp_str (params, "material", preset == NULL, &materials, error) || !sp_int (params, "points", 0, 4096, &points, error)
	    || !sp_out_file (server, params, "wav", FALSE, exts, &wav, error))
		return NULL;
	if (preset != NULL)
	{
		g_autoptr(GError) local = NULL;
		LrgSubstance     *s = lrg_substance_bench_use_preset (bench, kind, preset, &local);

		if (s == NULL)
		{
			fail (error, local);
			return NULL;
		}
		if (materials == NULL)
			materials = lrg_substance_get_name (s);
	}
	/* what is said beside a preset counts more than that */
	if (!set_options (bench, preset != NULL ? kind : NULL, params, known, error))
		return NULL;
	names = g_strsplit (materials, ",", -1);
	if (g_strv_length (names) > MOST_AT_ONCE)
	{
		sp_bad (error, "material", "at most 16 names, with commas between them");
		return NULL;
	}
	o = json_object_new ();
	a = json_array_new ();
	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(GError)           local = NULL;
		LrgSubstance               *s = lrg_substance_library_get (library, g_strstrip (names[i]), &local);
		g_autoptr(LrgSubstanceTest) test = s != NULL ? lrg_substance_bench_run (bench, kind, s, &local) : NULL;
		g_autoptr(GPtrArray)        curves = NULL;
		JsonObject                 *r;
		JsonArray                  *measured;

		if (test == NULL || (i == 0 && wav != NULL && !lrg_substance_test_save_sound (test, wav, 0.7, &local)))
		{
			json_array_unref (a);
			json_object_unref (o);
			fail (error, local);
			return NULL;
		}
		r = _lrg_substance_test_to_json (test, (guint) points);
		curves = lrg_substance_bench_find_curves (bench, kind, s);
		measured = json_array_new ();
		for (k = 0; k < curves->len; k++)
		{
			LrgMeasuredCurve *curve = g_ptr_array_index (curves, k);
			const gdouble     apart = lrg_substance_bench_compare (bench, test, curve);
			JsonObject       *m = json_object_new ();

			json_object_set_string_member (m, "title", lrg_measured_curve_get_title (curve));
			json_object_set_string_member (m, "source", lrg_measured_curve_get_source (curve));
			if (isfinite (apart))
				json_object_set_double_member (m, "off", apart);
			json_array_add_object_element (measured, m);
		}
		json_object_set_array_member (r, "measured", measured);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "results", a);
	if (wav != NULL)
		json_object_set_string_member (o, "wav", wav);
	return sp_node (o);
}

/* substance.report {material, output?, OPTION: ...} */
static JsonNode *
m_report (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	static const gchar *const    known[] = { "material", "output", NULL };
	static const gchar *const    exts[] = { ".org", ".txt", ".md", NULL };
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	LrgSubstance                *s = need_material (server, params, "material", error);
	g_autofree gchar            *output = NULL;
	g_autofree gchar            *text = NULL;
	g_autoptr(GError)            local = NULL;
	JsonObject                  *o;

	if (s == NULL || !sp_out_file (server, params, "output", FALSE, exts, &output, error) || !set_options (bench, NULL, params, known, error))
		return NULL;
	lrg_substance_bench_set_patience (bench, EDITOR_BENCH_PATIENCE);
	text = lrg_substance_bench_report (bench, s);
	if (output != NULL && !g_file_set_contents (output, text, -1, &local))
	{
		fail (error, local);
		return NULL;
	}
	o = json_object_new ();
	if (output != NULL)
		json_object_set_string_member (o, "output", output);
	else
		json_object_set_string_member (o, "text", text);
	return sp_node (o);
}

/* substance.guesses {material, test?} */
static JsonNode *
m_guesses (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	LrgSubstance                *s = need_material (server, params, "material", error);
	const gchar                 *kind = NULL;
	g_autoptr(GPtrArray)         doubts = NULL;
	JsonObject                  *o;
	JsonArray                   *a;
	guint                        i;

	if (s == NULL || !sp_str (params, "test", FALSE, &kind, error))
		return NULL;
	if (kind != NULL && lrg_substance_test_describe_kind (kind, NULL) == NULL)
	{
		g_auto(GStrv)     kinds = lrg_substance_test_list_group (NULL);
		g_autofree gchar *all = g_strjoinv (", ", kinds);
		g_autofree gchar *one = g_strconcat ("one of ", all, NULL);

		sp_bad (error, "test", one);
		return NULL;
	}
	lrg_substance_bench_set_patience (bench, EDITOR_BENCH_PATIENCE);
	doubts = lrg_substance_bench_find_doubts (bench, s, kind);
	o = json_object_new ();
	a = json_array_new ();
	for (i = 0; i < doubts->len; i++)
	{
		const LrgSubstanceDoubt *doubt = g_ptr_array_index (doubts, i);
		g_autofree gchar        *now = lrg_substance_describe (s, lrg_substance_property_find (doubt->property));
		JsonObject              *r = json_object_new ();

		json_object_set_string_member (r, "property", doubt->property);
		json_object_set_string_member (r, "now", now);
		json_object_set_string_member (r, "test", doubt->kind);
		json_object_set_string_member (r, "number", doubt->number);
		json_object_set_double_member (r, "effect", doubt->effect);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "guesses", a);
	json_object_set_boolean_member (o, "complete", lrg_substance_bench_get_complete (bench));
	return sp_node (o);
}

/* substance.users {material} */
static JsonNode *
m_users (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgSubstance        *s = need_material (server, params, "material", error);
	g_autoptr(GPtrArray) users = NULL;
	JsonObject          *o;
	JsonArray           *things;
	JsonArray           *materials;
	guint                i;

	if (s == NULL)
		return NULL;
	users = editor_bench_find_users (lrg_editor_server_get_editor (server), lrg_substance_get_name (s));
	o = json_object_new ();
	things = json_array_new ();
	materials = json_array_new ();
	for (i = 0; i < users->len; i++)
	{
		const EditorBenchUser *user = g_ptr_array_index (users, i);
		JsonObject            *r;

		if (user->guid == NULL)
		{
			json_array_add_string_element (materials, user->name);
			continue;
		}
		r = json_object_new ();
		json_object_set_string_member (r, "node", user->guid);
		json_object_set_string_member (r, "name", user->name);
		json_object_set_string_member (r, "property", user->what);
		json_array_add_object_element (things, r);
	}
	json_object_set_array_member (o, "things", things);
	json_object_set_array_member (o, "materials", materials);
	return sp_node (o);
}

/* substance.give {material, node?}: makes a thing of it, the selected one when none is said */
static JsonNode *
m_give (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor         *editor = lrg_editor_server_get_editor (server);
	LrgSubstance      *s = need_material (server, params, "material", error);
	g_autoptr(GError)  local = NULL;
	const gchar       *ref = NULL;
	LrgNode           *node = NULL;
	JsonObject        *o;

	if (s == NULL || !sp_str (params, "node", FALSE, &ref, error))
		return NULL;
	if (ref != NULL && (node = lrg_editor_find_node (editor, ref)) == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
		return NULL;
	}
	if (!editor_bench_give (editor, node, lrg_substance_get_name (s), &local))
	{
		fail (error, local);
		return NULL;
	}
	if (node == NULL)
		node = lrg_editor_selection_get_primary (lrg_editor_get_selection (editor));
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "material", lrg_substance_get_name (s));
	return sp_node (o);
}

/* substance.compare {x, y}: two properties of all materials, for a chart */
static JsonNode *
m_compare (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	LrgSubstanceLibrary *library = editor_bench_library (lrg_editor_server_get_project_dir (server));
	const gchar         *names[2];
	guint                handles[2];
	g_auto(GStrv)        all = NULL;
	JsonObject          *o;
	JsonArray           *a;
	guint                i;

	if (!sp_str (params, "x", TRUE, &names[0], error) || !sp_str (params, "y", TRUE, &names[1], error))
		return NULL;
	for (i = 0; i < 2; i++)
	{
		handles[i] = lrg_substance_property_find (names[i]);
		if (handles[i] == 0 || lrg_substance_property_get (handles[i])->kind != LRG_SUBSTANCE_KIND_NUMBER)
		{
			sp_bad (error, i == 0 ? "x" : "y", "a property that is a number, like density");
			return NULL;
		}
	}
	all = lrg_substance_library_list (library);
	o = json_object_new ();
	json_object_set_string_member (o, "x_unit", lrg_substance_property_get (handles[0])->unit);
	json_object_set_string_member (o, "y_unit", lrg_substance_property_get (handles[1])->unit);
	a = json_array_new ();
	for (i = 0; all[i] != NULL; i++)
	{
		LrgSubstance *s = lrg_substance_library_get (library, all[i], NULL);
		JsonObject   *r;

		if (s == NULL || !isfinite (lrg_substance_get (s, handles[0])) || !isfinite (lrg_substance_get (s, handles[1])))
			continue;
		r = json_object_new ();
		json_object_set_string_member (r, "material", all[i]);
		json_object_set_string_member (r, "class", lrg_substance_get_class_name (s));
		json_object_set_double_member (r, "x", lrg_substance_get (s, handles[0]));
		json_object_set_double_member (r, "y", lrg_substance_get (s, handles[1]));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "materials", a);
	return sp_node (o);
}

/* ---- switches ---- */

static const gchar *const whose_names[] = { "project", "level", "thing" };

/* "node" stands for a thing, "whose" for the others; the level when neither is said */
static gboolean
read_whose (LrgEditorServer   *server,
            JsonObject        *params,
            EditorBenchWhose  *out,
            LrgNode          **out_node,
            GError           **error)
{
	const gchar *whose = NULL;
	const gchar *ref = NULL;
	guint        i;

	*out = EDITOR_BENCH_LEVEL;
	*out_node = NULL;
	if (!sp_str (params, "whose", FALSE, &whose, error) || !sp_str (params, "node", FALSE, &ref, error))
		return FALSE;
	if (ref != NULL)
	{
		*out = EDITOR_BENCH_THING;
		*out_node = lrg_editor_find_node (lrg_editor_server_get_editor (server), ref);
		if (*out_node == NULL)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
			return FALSE;
		}
		return TRUE;
	}
	for (i = 0; whose != NULL && i < G_N_ELEMENTS (whose_names); i++)
		if (strcmp (whose, whose_names[i]) == 0)
		{
			*out = (EditorBenchWhose) i;
			return TRUE;
		}
	return whose == NULL || sp_bad (error, "whose", "project, level or thing");
}

/* substance.parts {node?} */
static JsonNode *
m_parts (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditor        *editor = lrg_editor_server_get_editor (server);
	const gchar      *project = lrg_editor_server_get_project_dir (server);
	g_auto(GStrv)     parts = lrg_substance_part_list ();
	EditorBenchWhose  whose;
	LrgNode          *node;
	JsonObject       *o;
	JsonArray        *a;
	guint             i;
	guint             w;

	if (!read_whose (server, params, &whose, &node, error))
		return NULL;
	o = json_object_new ();
	a = json_array_new ();
	for (i = 0; parts[i] != NULL; i++)
	{
		JsonObject       *r = json_object_new ();
		g_autofree gchar *meaning = lrg_substance_part_describe (parts[i], NULL);
		g_autofree gchar *cost = lrg_substance_part_describe_cost (parts[i]);
		g_auto(GStrv)     settings = lrg_substance_part_list_settings (parts[i]);
		JsonArray        *list = json_array_new ();
		guint             k;

		json_object_set_string_member (r, "part", parts[i]);
		json_object_set_string_member (r, "does", meaning != NULL ? meaning : "");
		json_object_set_string_member (r, "costs", cost != NULL ? cost : "");
		for (k = 0; settings[k] != NULL; k++)
		{
			g_autofree gchar *about = lrg_substance_part_describe (parts[i], settings[k]);
			g_autofree gchar *line = g_strdup_printf ("%s: %s", settings[k], about);

			json_array_add_string_element (list, line);
		}
		json_object_set_array_member (r, "settings", list);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "parts", a);
	for (w = 0; w < G_N_ELEMENTS (whose_names); w++)
	{
		g_autoptr(LrgSubstanceParts) said = editor_bench_get_parts (editor, project, (EditorBenchWhose) w, node, NULL);
		g_autofree gchar            *text = said != NULL ? lrg_substance_parts_get_text (said) : NULL;

		if (text != NULL)
			json_object_set_string_member (o, whose_names[w], text);
	}
	return sp_node (o);
}

/* substance.switch {part, state: on, off or unsaid, factor?, whose?, node?} */
static JsonNode *
m_switch (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditor                    *editor = lrg_editor_server_get_editor (server);
	const gchar                  *project = lrg_editor_server_get_project_dir (server);
	g_auto(GStrv)                 parts = lrg_substance_part_list ();
	g_autoptr(LrgSubstanceParts)  said = NULL;
	g_autoptr(GError)             local = NULL;
	g_autofree gchar             *text = NULL;
	const gchar                  *part;
	EditorBenchWhose              whose;
	LrgNode                      *node;
	gint                          state = -1;
	gdouble                       factor = NAN;
	JsonObject                   *o;

	if (!sp_str (params, "part", TRUE, &part, error) || !sp_enum (params, "state", LRG_TYPE_SUBSTANCE_SWITCH, &state, error)
	    || !sp_num (params, "factor", 0.0, 1e9, &factor, error) || !read_whose (server, params, &whose, &node, error))
		return NULL;
	if (strcmp (part, LRG_SUBSTANCE_PARTS_ALL) != 0 && !g_strv_contains ((const gchar *const *) parts, part))
	{
		g_autofree gchar *names = g_strjoinv (", ", parts);

		sp_bad (error, "part", names);
		return NULL;
	}
	if (state < 0 && isnan (factor))
	{
		sp_bad (error, "state", "on, off or unsaid (or a factor)");
		return NULL;
	}
	said = editor_bench_get_parts (editor, project, whose, node, &local);
	if (said != NULL)
	{
		if (state >= 0)
			lrg_substance_parts_set (said, part, (LrgSubstanceSwitch) state);
		if (!isnan (factor))
			lrg_substance_parts_set_factor (said, part, factor);
	}
	if (said == NULL || !editor_bench_set_parts (editor, project, whose, node, said, &local))
	{
		fail (error, local);
		return NULL;
	}
	text = lrg_substance_parts_get_text (said);
	o = json_object_new ();
	json_object_set_string_member (o, whose_names[whose], text);
	return sp_node (o);
}

void
editor_server_register_bench (LrgEditorServer *self)
{
	static const struct { const gchar *name; LrgEditorServerMethod func; } table[] = {
		{ "substance.list", m_list }, { "substance.get", m_get }, { "substance.make", m_make }, { "substance.set", m_set },
		{ "substance.tests", m_tests }, { "substance.test", m_test }, { "substance.report", m_report }, { "substance.guesses", m_guesses },
		{ "substance.users", m_users }, { "substance.give", m_give }, { "substance.compare", m_compare }, { "substance.parts", m_parts }, { "substance.switch", m_switch }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		lrg_editor_server_register_method (self, table[i].name, table[i].func, NULL, NULL);
}
