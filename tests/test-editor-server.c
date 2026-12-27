/* test-editor-server.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests for LrgEditorServer: the JSON-lines IPC protocol, both in-process
 * (lrg_editor_server_dispatch) and over a real Unix socket, including
 * events, Emacs open-file routing, log streaming and socket lifecycle.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>
#include <json-glib/json-glib.h>
#include <string.h>
#include <libregnum.h>

/* ==========================================================================
 * Fixture
 * ========================================================================== */

typedef struct
{
	LrgEditor       *editor;
	LrgEditorServer *server;
	gchar           *dir;
} Fixture;

static void
fixture_setup (Fixture       *f,
               gconstpointer  data)
{
	f->editor = lrg_editor_new ();
	f->server = lrg_editor_server_new (f->editor);
	f->dir = g_dir_make_tmp ("lrg-server-XXXXXX", NULL);
	lrg_editor_server_set_project_dir (f->server, f->dir);
}

static void
remove_tree (const gchar *dir)
{
	g_autoptr(GDir) d = g_dir_open (dir, 0, NULL);
	const gchar    *name;

	while (d != NULL && (name = g_dir_read_name (d)) != NULL)
	{
		g_autofree gchar *p = g_build_filename (dir, name, NULL);

		if (g_file_test (p, G_FILE_TEST_IS_DIR))
			remove_tree (p);
		else
			g_unlink (p);
	}
	g_rmdir (dir);
}

static void
fixture_teardown (Fixture       *f,
                  gconstpointer  data)
{
	lrg_editor_server_stop (f->server);
	g_clear_object (&f->server);
	g_clear_object (&f->editor);
	remove_tree (f->dir);
	g_free (f->dir);
}

/* Dispatches @request and returns the parsed response object. */
static JsonNode *
call (Fixture     *f,
      const gchar *request)
{
	g_autofree gchar     *line = lrg_editor_server_dispatch (f->server, request);
	g_autoptr(JsonParser) parser = json_parser_new ();

	g_assert_nonnull (line);
	g_assert_null (strchr (line, '\n'));
	g_assert_true (json_parser_load_from_data (parser, line, -1, NULL));
	return json_node_copy (json_parser_get_root (parser));
}

/* Returns the "result" member, asserting there was no error. */
static JsonNode *
result_of (JsonNode *resp)
{
	JsonObject *obj = json_node_get_object (resp);

	if (json_object_has_member (obj, "error"))
		g_error ("unexpected error: %s",
		         json_object_get_string_member (json_object_get_object_member (obj, "error"), "message"));
	return json_object_get_member (obj, "result");
}

static const gchar *
error_code_of (JsonNode *resp)
{
	JsonObject *obj = json_node_get_object (resp);

	g_assert_true (json_object_has_member (obj, "error"));
	return json_object_get_string_member (json_object_get_object_member (obj, "error"), "code");
}

/* ==========================================================================
 * In-process protocol
 * ========================================================================== */

static void
test_protocol_basics (Fixture       *f,
                      gconstpointer  data)
{
	g_autoptr(JsonNode) r = NULL;
	g_autofree gchar   *none = NULL;

	r = call (f, "{\"id\":1,\"method\":\"ping\"}");
	g_assert_cmpstr (json_node_get_string (result_of (r)), ==, "pong");
	g_assert_cmpint (json_object_get_int_member (json_node_get_object (r), "id"), ==, 1);
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":\"abc\",\"method\":\"hello\",\"params\":{\"client\":\"test\"}}");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (result_of (r)), "server"),
	                 ==, "libregnum-editor");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (r), "id"), ==, "abc");
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":2,\"method\":\"nope\"}");
	g_assert_cmpstr (error_code_of (r), ==, "method-not-found");
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{not json");
	g_assert_cmpstr (error_code_of (r), ==, "parse");
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "[1,2]");
	g_assert_cmpstr (error_code_of (r), ==, "invalid-request");
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":3,\"method\":\"node.get\",\"params\":5}");
	g_assert_cmpstr (error_code_of (r), ==, "invalid-params");
	g_clear_pointer (&r, json_node_unref);

	/* Notifications (no id) produce no response. */
	none = lrg_editor_server_dispatch (f->server, "{\"method\":\"ping\"}");
	g_assert_null (none);

	r = call (f, "{\"id\":4,\"method\":\"methods\"}");
	g_assert_cmpuint (json_array_get_length (json_node_get_array (result_of (r))), >, 30);
}

static void
test_node_methods (Fixture       *f,
                   gconstpointer  data)
{
	g_autoptr(JsonNode) r = NULL;
	JsonObject         *node;
	LrgNode            *house, *door;
	g_autofree gchar   *req = NULL;

	r = call (f, "{\"id\":1,\"method\":\"node.create\",\"params\":{\"name\":\"House\","
	             "\"primitive\":\"cube\",\"location\":[1,2,3],\"rotation_degrees\":[0,90,0]}}");
	node = json_node_get_object (result_of (r));
	g_assert_cmpstr (json_object_get_string_member (node, "name"), ==, "House");
	g_assert_cmpstr (json_object_get_string_member (json_object_get_object_member (node, "visual"),
	                                                "primitive"), ==, "cube");
	house = lrg_editor_find_node (f->editor, "House");
	g_assert_nonnull (house);
	g_assert_cmpfloat_with_epsilon (lrg_node_get_location (house)->y, 2.0f, 1e-5);
	g_assert_cmpfloat_with_epsilon (lrg_node_get_rotation (house)->y, G_PI_2, 1e-5);
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":2,\"method\":\"node.create\",\"params\":{\"name\":\"Door\",\"parent\":\"House\","
	             "\"kind\":\"light\"}}");
	door = lrg_editor_find_node (f->editor, "House/Door");
	g_assert_nonnull (door);
	g_clear_pointer (&r, json_node_unref);

	/* node.set is one undo step for all fields. */
	req = g_strdup_printf ("{\"id\":3,\"method\":\"node.set\",\"params\":{\"node\":\"%s\","
	                       "\"name\":\"Door2\",\"scale\":[2,2,2],\"visual\":{\"color\":[1,0,0]}}}",
	                       lrg_node_get_guid (door));
	r = call (f, req);
	result_of (r);
	g_clear_pointer (&r, json_node_unref);
	g_assert_cmpstr (lrg_node_get_name (door), ==, "Door2");
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, 3);
	{
		gfloat cr, cg, cb, ca;

		lrg_material3d_get_color (lrg_node_visual_get_material (lrg_node_get_visual (door)),
		                          &cr, &cg, &cb, &ca);
		g_assert_cmpfloat (cr, ==, 1.0f);
		g_assert_cmpfloat (cg, ==, 0.0f);
	}

	/* A bad field rejects the whole request and changes nothing. */
	r = call (f, "{\"id\":4,\"method\":\"node.set\",\"params\":{\"node\":\"House\",\"name\":\"X\","
	             "\"location\":[1,2]}}");
	g_assert_cmpstr (error_code_of (r), ==, "invalid-params");
	g_clear_pointer (&r, json_node_unref);
	g_assert_cmpstr (lrg_node_get_name (house), ==, "House");
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, 3);

	r = call (f, "{\"id\":5,\"method\":\"node.get\",\"params\":{\"node\":\"Missing\"}}");
	g_assert_cmpstr (error_code_of (r), ==, "not-found");
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":6,\"method\":\"node.tree\"}");
	{
		JsonArray  *top = json_node_get_array (result_of (r));
		JsonObject *h = json_array_get_object_element (top, 0);

		g_assert_cmpuint (json_array_get_length (top), ==, 1);
		g_assert_cmpuint (json_array_get_length (json_object_get_array_member (h, "nodes")), ==, 1);
	}
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":7,\"method\":\"node.list\"}");
	{
		JsonArray  *list = json_node_get_array (result_of (r));
		JsonObject *d = json_array_get_object_element (list, 1);

		g_assert_cmpuint (json_array_get_length (list), ==, 2);
		g_assert_cmpstr (json_object_get_string_member (d, "path"), ==, "House/Door2");
		g_assert_cmpint (json_object_get_int_member (d, "depth"), ==, 1);
		g_assert_cmpstr (json_object_get_string_member (d, "parent"), ==, lrg_node_get_guid (house));
	}
	g_clear_pointer (&r, json_node_unref);

	/* Move out keeping world placement, then delete via the selection. */
	r = call (f, "{\"id\":8,\"method\":\"node.move\",\"params\":{\"node\":\"House/Door2\"}}");
	g_assert_true (json_node_get_boolean (result_of (r)));
	g_clear_pointer (&r, json_node_unref);
	g_assert_null (lrg_node_get_parent (lrg_node_get_parent (door)));

	r = call (f, "{\"id\":9,\"method\":\"node.move\",\"params\":{\"node\":\"House\",\"parent\":\"House\"}}");
	g_assert_cmpstr (error_code_of (r), ==, "invalid-params");
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":10,\"method\":\"node.duplicate\",\"params\":{\"node\":\"House\"}}");
	g_assert_cmpuint (json_array_get_length (json_node_get_array (result_of (r))), ==, 1);
	g_clear_pointer (&r, json_node_unref);
	g_assert_nonnull (lrg_editor_find_node (f->editor, "House2"));

	r = call (f, "{\"id\":11,\"method\":\"node.delete\"}");   /* the selection (House2) */
	g_assert_true (json_node_get_boolean (result_of (r)));
	g_clear_pointer (&r, json_node_unref);
	g_assert_null (lrg_editor_find_node (f->editor, "House2"));

	r = call (f, "{\"id\":12,\"method\":\"node.find\",\"params\":{\"query\":\"door\"}}");
	g_assert_cmpuint (json_array_get_length (json_node_get_array (result_of (r))), ==, 1);
}

static void
test_component_script_methods (Fixture       *f,
                               gconstpointer  data)
{
	g_autoptr(JsonNode) r = NULL;
	LrgNode            *n;
	LrgComponentDesc   *desc;
	LrgScriptBinding   *script;

	r = call (f, "{\"id\":1,\"method\":\"node.create\",\"params\":{\"name\":\"N\"}}");
	g_clear_pointer (&r, json_node_unref);
	n = lrg_editor_find_node (f->editor, "N");

	r = call (f, "{\"id\":2,\"method\":\"component.add\",\"params\":{\"node\":\"N\",\"type\":\"health\","
	             "\"props\":{\"max\":10,\"regen\":0.5,\"boss\":true,\"tag\":\"x\"}}}");
	result_of (r);
	g_clear_pointer (&r, json_node_unref);
	desc = g_ptr_array_index (lrg_node_get_components (n), 0);
	g_assert_cmpint (g_value_get_int64 (lrg_component_desc_get_value (desc, "max")), ==, 10);
	g_assert_cmpfloat (g_value_get_double (lrg_component_desc_get_value (desc, "regen")), ==, 0.5);

	r = call (f, "{\"id\":3,\"method\":\"component.set\",\"params\":{\"node\":\"N\",\"key\":\"max\",\"value\":20}}");
	g_clear_pointer (&r, json_node_unref);
	desc = g_ptr_array_index (lrg_node_get_components (n), 0);
	g_assert_cmpint (g_value_get_int64 (lrg_component_desc_get_value (desc, "max")), ==, 20);

	r = call (f, "{\"id\":4,\"method\":\"component.set\",\"params\":{\"node\":\"N\",\"key\":\"tag\",\"value\":null}}");
	g_clear_pointer (&r, json_node_unref);
	desc = g_ptr_array_index (lrg_node_get_components (n), 0);
	g_assert_false (lrg_component_desc_has (desc, "tag"));

	r = call (f, "{\"id\":5,\"method\":\"node.get\",\"params\":{\"node\":\"N\"}}");
	{
		JsonObject *o = json_node_get_object (result_of (r));
		JsonObject *c = json_array_get_object_element (json_object_get_array_member (o, "components"), 0);

		g_assert_cmpstr (json_object_get_string_member (c, "type"), ==, "health");
		g_assert_true (json_object_get_boolean_member (json_object_get_object_member (c, "props"), "boss"));
	}
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":6,\"method\":\"script.add\",\"params\":{\"node\":\"N\",\"script\":\"ai.py\"}}");
	g_clear_pointer (&r, json_node_unref);
	script = g_ptr_array_index (lrg_node_get_scripts (n), 0);
	g_assert_cmpint (lrg_script_binding_get_language (script), ==, LRG_SCRIPT_LANGUAGE_PYTHON);

	r = call (f, "{\"id\":7,\"method\":\"script.add\",\"params\":{\"node\":\"N\",\"script\":\"a\",\"language\":\"klingon\"}}");
	g_assert_cmpstr (error_code_of (r), ==, "invalid-params");
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":8,\"method\":\"script.remove\",\"params\":{\"node\":\"N\",\"index\":3}}");
	g_assert_cmpstr (error_code_of (r), ==, "not-found");
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":9,\"method\":\"component.remove\",\"params\":{\"node\":\"N\",\"index\":0}}");
	result_of (r);
	g_assert_cmpuint (lrg_node_get_components (n)->len, ==, 0);
}

static void
test_edit_and_level_methods (Fixture       *f,
                             gconstpointer  data)
{
	g_autoptr(JsonNode) r = NULL;
	g_autofree gchar   *path = g_build_filename (f->dir, "a.rlevel", NULL);
	/* the path as a JSON string body: Windows paths hold backslashes */
	g_autofree gchar   *path_json = g_strescape (path, NULL);
	g_autofree gchar   *req = NULL;
	g_autofree gchar   *clip = NULL;

	r = call (f, "{\"id\":1,\"method\":\"node.create\",\"params\":{\"name\":\"A\"}}");
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":2,\"method\":\"node.create\",\"params\":{\"name\":\"B\"}}");
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":3,\"method\":\"edit.history\"}");
	{
		JsonObject *h = json_node_get_object (result_of (r));

		g_assert_cmpint (json_object_get_int_member (h, "current"), ==, 2);
		g_assert_cmpstr (json_array_get_string_element (json_object_get_array_member (h, "steps"), 1),
		                 ==, "Add B");
	}
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":4,\"method\":\"edit.undo\"}");
	g_assert_true (json_node_get_boolean (result_of (r)));
	g_clear_pointer (&r, json_node_unref);
	g_assert_null (lrg_editor_find_node (f->editor, "B"));

	r = call (f, "{\"id\":5,\"method\":\"edit.jump\",\"params\":{\"index\":2}}");
	g_clear_pointer (&r, json_node_unref);
	g_assert_nonnull (lrg_editor_find_node (f->editor, "B"));

	r = call (f, "{\"id\":6,\"method\":\"selection.set\",\"params\":{\"nodes\":[\"A\"]}}");
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":7,\"method\":\"edit.copy\"}");
	clip = g_strdup (json_node_get_string (result_of (r)));
	g_clear_pointer (&r, json_node_unref);
	g_assert_nonnull (strstr (clip, "A"));
	r = call (f, "{\"id\":8,\"method\":\"edit.paste\",\"params\":{\"parent\":\"B\"}}");
	g_assert_cmpuint (json_array_get_length (json_node_get_array (result_of (r))), ==, 1);
	g_clear_pointer (&r, json_node_unref);
	g_assert_nonnull (lrg_editor_find_node (f->editor, "B/A"));

	r = call (f, "{\"id\":9,\"method\":\"selection.set\",\"params\":{\"nodes\":[\"nope\"]}}");
	g_assert_cmpstr (error_code_of (r), ==, "not-found");
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":10,\"method\":\"tool.set\",\"params\":{\"tool\":\"rotate\",\"space\":\"local\",\"snap\":true}}");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (result_of (r)), "tool"), ==, "rotate");
	g_clear_pointer (&r, json_node_unref);
	g_assert_cmpint (lrg_editor_get_space (f->editor), ==, LRG_EDITOR_SPACE_LOCAL);
	g_assert_true (lrg_editor_get_snap_enabled (f->editor));

	/* Save with a relative path (resolved against the project). */
	r = call (f, "{\"id\":11,\"method\":\"level.save\",\"params\":{\"path\":\"a.rlevel\"}}");
	g_assert_cmpstr (json_node_get_string (result_of (r)), ==, path);
	g_clear_pointer (&r, json_node_unref);
	g_assert_true (g_file_test (path, G_FILE_TEST_EXISTS));

	r = call (f, "{\"id\":12,\"method\":\"node.create\",\"params\":{\"name\":\"C\"}}");
	g_clear_pointer (&r, json_node_unref);

	/* Opening over unsaved changes needs force. */
	req = g_strdup_printf ("{\"id\":13,\"method\":\"level.open\",\"params\":{\"path\":\"%s\"}}", path_json);
	r = call (f, req);
	g_assert_cmpstr (error_code_of (r), ==, "failed");
	g_clear_pointer (&r, json_node_unref);
	g_free (req);
	req = g_strdup_printf ("{\"id\":14,\"method\":\"level.open\",\"params\":{\"path\":\"%s\",\"force\":true}}", path_json);
	r = call (f, req);
	result_of (r);
	g_clear_pointer (&r, json_node_unref);
	g_assert_null (lrg_editor_find_node (f->editor, "C"));

	r = call (f, "{\"id\":15,\"method\":\"editor.info\"}");
	{
		JsonObject *info = json_node_get_object (result_of (r));

		g_assert_false (json_object_get_boolean_member (info, "dirty"));
		g_assert_cmpstr (json_object_get_string_member (info, "level"), ==, path);
		g_assert_cmpint (json_object_get_int_member (info, "nodes"), ==, 3);
	}
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":16,\"method\":\"level.serialize\"}");
	g_assert_nonnull (strstr (json_node_get_string (result_of (r)), "type: level"));
}

/* ==========================================================================
 * Socket transport
 * ========================================================================== */

typedef struct
{
	GSocketConnection *conn;
	GDataInputStream  *in;
	GOutputStream     *out;
	GQueue             lines;     /* gchar* */
	gboolean           reading;
	gboolean           eof;
} TestClient;

static void
on_test_line (GObject      *source,
              GAsyncResult *result,
              gpointer      user_data)
{
	TestClient *c = user_data;
	gchar      *line = g_data_input_stream_read_line_finish_utf8 (c->in, result, NULL, NULL);

	c->reading = FALSE;
	if (line == NULL)
		c->eof = TRUE;
	else
		g_queue_push_tail (&c->lines, line);
}

static TestClient *
test_client_connect (const gchar *path)
{
	g_autoptr(GSocketClient)  client = g_socket_client_new ();
	g_autoptr(GSocketAddress) addr = g_unix_socket_address_new (path);
	TestClient               *c = g_new0 (TestClient, 1);

	c->conn = g_socket_client_connect (client, G_SOCKET_CONNECTABLE (addr), NULL, NULL);
	g_assert_nonnull (c->conn);
	c->in = g_data_input_stream_new (g_io_stream_get_input_stream (G_IO_STREAM (c->conn)));
	c->out = g_io_stream_get_output_stream (G_IO_STREAM (c->conn));
	g_queue_init (&c->lines);
	return c;
}

static void
test_client_free (TestClient *c)
{
	g_io_stream_close (G_IO_STREAM (c->conn), NULL, NULL);
	/* Let a pending read observe the close. */
	while (c->reading)
		g_main_context_iteration (NULL, TRUE);
	g_object_unref (c->in);
	g_object_unref (c->conn);
	g_queue_clear_full (&c->lines, g_free);
	g_free (c);
}

/* Returns the next line, pumping the main loop (server + client). */
static gchar *
test_client_next (TestClient *c)
{
	gint64 deadline = g_get_monotonic_time () + 60 * G_USEC_PER_SEC;

	while (g_queue_is_empty (&c->lines) && !c->eof)
	{
		if (!c->reading)
		{
			c->reading = TRUE;
			g_data_input_stream_read_line_async (c->in, G_PRIORITY_DEFAULT, NULL, on_test_line, c);
		}
		g_main_context_iteration (NULL, TRUE);
		g_assert_cmpint (g_get_monotonic_time (), <, deadline);
	}

	return g_queue_pop_head (&c->lines);
}

static void
test_client_write (TestClient  *c,
                   const gchar *line)
{
	g_autofree gchar *msg = g_strconcat (line, "\n", NULL);

	g_assert_true (g_output_stream_write_all (c->out, msg, strlen (msg), NULL, NULL, NULL));
}

/* Sends a request and returns the response, queueing events in @events. */
static JsonNode *
test_client_call (TestClient  *c,
                  const gchar *request,
                  GPtrArray   *events)
{
	test_client_write (c, request);

	for (;;)
	{
		g_autofree gchar     *line = test_client_next (c);
		g_autoptr(JsonParser) p = json_parser_new ();
		JsonObject           *obj;

		g_assert_nonnull (line);
		g_assert_true (json_parser_load_from_data (p, line, -1, NULL));
		obj = json_node_get_object (json_parser_get_root (p));
		if (json_object_has_member (obj, "event"))
		{
			if (events != NULL)
				g_ptr_array_add (events, g_strdup (json_object_get_string_member (obj, "event")));
			continue;
		}
		return json_node_copy (json_parser_get_root (p));
	}
}

static void
pump (guint ms)
{
	gint64 deadline = g_get_monotonic_time () + ms * 1000;

	while (g_get_monotonic_time () < deadline)
		g_main_context_iteration (NULL, FALSE);
}

static void
test_socket_roundtrip_and_events (Fixture       *f,
                                  gconstpointer  data)
{
	g_autofree gchar    *path = g_build_filename (f->dir, "run", "editor.sock", NULL);
	g_autoptr(GError)    error = NULL;
	g_autoptr(GPtrArray) events = g_ptr_array_new_with_free_func (g_free);
	g_autoptr(JsonNode)  r = NULL;
	TestClient          *c;
	gboolean             saw_selection = FALSE;
	gboolean             saw_changed = FALSE;
	guint                i;

	g_assert_true (lrg_editor_server_start (f->server, path, &error));
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_editor_server_get_socket_path (f->server), ==, path);

	c = test_client_connect (path);
	r = test_client_call (c, "{\"id\":1,\"method\":\"hello\",\"params\":{\"client\":\"t\"}}", events);
	g_assert_cmpint (json_object_get_int_member (json_node_get_object (result_of (r)), "protocol"), ==,
	                 LRG_EDITOR_SERVER_PROTOCOL_VERSION);
	g_clear_pointer (&r, json_node_unref);
	g_assert_cmpuint (lrg_editor_server_get_n_clients (f->server), ==, 1);

	/* Two requests in one write are both answered, in order. */
	test_client_write (c, "{\"id\":10,\"method\":\"ping\"}\n{\"id\":11,\"method\":\"ping\"}");
	{
		g_autofree gchar *a = test_client_next (c);
		g_autofree gchar *b = test_client_next (c);

		g_assert_nonnull (strstr (a, "\"id\":10"));
		g_assert_nonnull (strstr (b, "\"id\":11"));
	}

	/* Edits made elsewhere (here: in-process) stream events. */
	{
		g_autofree gchar *x = lrg_editor_server_dispatch (f->server,
			"{\"id\":2,\"method\":\"node.create\",\"params\":{\"name\":\"E\"}}");
	}
	pump (50);
	r = test_client_call (c, "{\"id\":3,\"method\":\"ping\"}", events);
	g_clear_pointer (&r, json_node_unref);
	for (i = 0; i < events->len; i++)
	{
		saw_selection |= g_strcmp0 (g_ptr_array_index (events, i), "selection") == 0;
		saw_changed |= g_strcmp0 (g_ptr_array_index (events, i), "changed") == 0;
	}
	g_assert_true (saw_selection);
	g_assert_true (saw_changed);

	/* Restricting subscriptions filters events. */
	g_ptr_array_set_size (events, 0);
	r = test_client_call (c, "{\"id\":4,\"method\":\"hello\",\"params\":{\"subscribe\":[\"saved\"]}}", events);
	g_clear_pointer (&r, json_node_unref);
	{
		g_autofree gchar *x = lrg_editor_server_dispatch (f->server,
			"{\"id\":5,\"method\":\"node.create\",\"params\":{\"name\":\"F\"}}");
	}
	pump (50);
	r = test_client_call (c, "{\"id\":6,\"method\":\"ping\"}", events);
	g_assert_cmpuint (events->len, ==, 0);

	test_client_free (c);
	pump (50);
	g_assert_cmpuint (lrg_editor_server_get_n_clients (f->server), ==, 0);
}

static void
test_socket_open_file_routing (Fixture       *f,
                               gconstpointer  data)
{
	g_autofree gchar             *path = g_build_filename (f->dir, "e.sock", NULL);
	g_autoptr(LrgEditorSettings)  settings = lrg_editor_settings_new ();
	g_autoptr(LrgExternalEditor)  ext = lrg_external_editor_new (settings);
	g_autoptr(GError)             error = NULL;
	g_autoptr(JsonNode)           r = NULL;
	g_autofree gchar             *line = NULL;
	TestClient                   *c;

	g_object_set (settings, "external-editor", "emacsclient", NULL);
	lrg_editor_server_set_external_editor (f->server, ext);
	g_assert_true (lrg_editor_server_start (f->server, path, &error));

	c = test_client_connect (path);
	r = test_client_call (c, "{\"id\":1,\"method\":\"hello\",\"params\":{\"client\":\"emacs\","
	                         "\"capabilities\":[\"open-file\"],\"subscribe\":[]}}", NULL);
	g_clear_pointer (&r, json_node_unref);
	g_assert_true (lrg_editor_server_has_capability (f->server, "open-file"));

	/* The launcher hands the request to the connected Emacs. */
	g_assert_true (lrg_external_editor_open (ext, "/tmp/game/player.lua", 12, 4, &error));
	g_assert_no_error (error);
	line = test_client_next (c);
	g_assert_nonnull (strstr (line, "\"event\":\"open-file\""));
	g_assert_nonnull (strstr (line, "player.lua"));
	g_assert_nonnull (strstr (line, "\"line\":12"));

	/* file.open goes the same way, resolving relative paths against the
	 * project. */
	g_clear_pointer (&line, g_free);
	r = test_client_call (c, "{\"id\":2,\"method\":\"file.open\",\"params\":{\"path\":\"s/x.lua\",\"line\":3}}", NULL);
	g_clear_pointer (&r, json_node_unref);
	pump (20);

	test_client_free (c);
}

static void
on_dispatched (GObject      *source,
               GAsyncResult *result,
               gpointer      user_data)
{
	g_autoptr(GError) error = NULL;
	gchar            *line = lrg_editor_server_dispatch_finish (LRG_EDITOR_SERVER (source), result, &error);

	*(gchar **) user_data = error != NULL ? g_strdup_printf ("stopped: %s", error->message) : line != NULL ? line : g_strdup ("nothing");
}

static gchar *
dispatch_late (Fixture     *f,
               const gchar *request,
               gboolean     stop)
{
	gchar *line = NULL;

	lrg_editor_server_dispatch_async (f->server, request, NULL, on_dispatched, &line);
	g_assert_null (line);
	if (stop)
		lrg_editor_server_stop (f->server);
	while (line == NULL)
		g_main_context_iteration (NULL, TRUE);
	return line;
}

/* Work that takes long keeps nobody waiting but the one who asked for it, and he
 * gets his answers in the order of his requests. */
static void
test_socket_late_answers (Fixture       *f,
                          gconstpointer  data)
{
	static const gchar field[] =
		"type: level\nname: field\ndefault_view: 3d\nnodes:\n"
		"  - {name: Grass field, transform: {location: [0, -0.1, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 700, size_y: 0.2, size_z: 700}}}\n"
		"  - {name: Brick wall, transform: {location: [0, 1, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 4, size_y: 2, size_z: 0.2}}}\n";
	static const gchar change[] = "{\"id\":7,\"method\":\"node.create\",\"params\":{\"name\":\"E\"}}";
	g_autofree gchar   *path = g_build_filename (f->dir, "late.sock", NULL);
	g_autofree gchar   *level = g_build_filename (f->dir, "field.rlevel", NULL);
	g_autofree gchar   *open = g_strdup_printf ("{\"id\":1,\"method\":\"level.open\",\"params\":{\"path\":\"%s\"}}",
	                                            g_strdelimit (level, "\\", '/'));
	g_autoptr(GError)   error = NULL;
	TestClient         *a;
	TestClient         *b;
	gdouble             alone;
	gint64              began;
	guint               n = 0;
	guint               most = 0;
	guint               tries;

	g_assert_true (g_file_set_contents (level, field, -1, NULL));
	g_assert_true (lrg_editor_server_start (f->server, path, &error));
	g_assert_no_error (error);
	a = test_client_connect (path);
	b = test_client_connect (path);
	/* once in a program, and not what is measured */
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_assert_no_error (error);
	json_node_unref (test_client_call (a, open, NULL));
	json_node_unref (test_client_call (a, "{\"id\":2,\"method\":\"hello\",\"params\":{\"subscribe\":[]}}", NULL));
	json_node_unref (test_client_call (b, "{\"id\":3,\"method\":\"hello\",\"params\":{\"subscribe\":[]}}", NULL));

	/* how long one takes when there is nothing else to do */
	began = g_get_monotonic_time ();
	for (n = 0; n < 20; n++)
		json_node_unref (test_client_call (a, "{\"id\":4,\"method\":\"ping\"}", NULL));
	alone = (gdouble) (g_get_monotonic_time () - began) / 20000.0;

	/* a machine that is busy with something else may give this program no time just then:
	 * the best of some tries counts, and one that keeps others waiting has none */
	for (tries = 0; tries < 5 && most <= 5; tries++)
	{
		if (tries > 0)
			json_node_unref (test_client_call (a, change, NULL));
		test_client_write (b, "{\"id\":10,\"method\":\"air.info\"}\n{\"id\":11,\"method\":\"ping\"}");
		b->reading = TRUE;
		g_data_input_stream_read_line_async (b->in, G_PRIORITY_DEFAULT, NULL, on_test_line, b);
		began = g_get_monotonic_time ();
		for (n = 0; g_queue_is_empty (&b->lines); n++)
			json_node_unref (test_client_call (a, "{\"id\":4,\"method\":\"ping\"}", NULL));
		g_test_message ("%u answers meanwhile, %.1f ms; one alone takes %.1f ms", n, (gdouble) (g_get_monotonic_time () - began) / 1000.0, alone);
		most = MAX (most, n);
		{
			g_autofree gchar *first = test_client_next (b);
			g_autofree gchar *second = test_client_next (b);

			g_assert_nonnull (strstr (first, "\"id\":10"));
			g_assert_nonnull (strstr (first, "\"rooms\""));
			g_assert_nonnull (strstr (second, "\"id\":11"));
		}
	}
	g_assert_cmpuint (most, >, 5);

	/* the one who asked hangs up */
	json_node_unref (test_client_call (a, change, NULL));
	test_client_write (b, "{\"id\":12,\"method\":\"air.info\"}");
	json_node_unref (test_client_call (a, "{\"id\":5,\"method\":\"ping\"}", NULL));
	test_client_free (b);
	{
		g_autoptr(JsonNode) r = test_client_call (a, "{\"id\":6,\"method\":\"air.info\"}", NULL);

		g_assert_true (json_object_has_member (json_node_get_object (result_of (r)), "rooms"));
	}
	pump (50);
	g_assert_cmpuint (lrg_editor_server_get_n_clients (f->server), ==, 1);

	/* a program in the same process: ordinary methods, no id, and the end */
	{
		g_autofree gchar *ping = dispatch_late (f, "{\"id\":8,\"method\":\"ping\"}", FALSE);
		g_autofree gchar *wrong = dispatch_late (f, "{\"id\":9,\"method\":\"no.such\"}", FALSE);
		g_autofree gchar *none = dispatch_late (f, "{\"method\":\"air.info\"}", FALSE);
		g_autofree gchar *stopped = NULL;

		g_assert_nonnull (strstr (ping, "\"id\":8"));
		g_assert_nonnull (strstr (wrong, "\"error\""));
		g_assert_cmpstr (none, ==, "nothing");
		json_node_unref (test_client_call (a, change, NULL));
		test_client_write (a, "{\"id\":13,\"method\":\"air.info\"}");
		pump (5);
		/* the look that 13 began may be over by now, and would answer 14 at once:
		 * after another change 14 has to begin one of its own */
		g_free (lrg_editor_server_dispatch (f->server, change));
		stopped = dispatch_late (f, "{\"id\":14,\"method\":\"air.info\"}", TRUE);
		g_assert_true (g_str_has_prefix (stopped, "stopped: "));
	}
	test_client_free (a);
}

static void
test_socket_lifecycle (Fixture       *f,
                       gconstpointer  data)
{
	g_autofree gchar           *path = g_build_filename (f->dir, "l.sock", NULL);
	g_autoptr(GError)           error = NULL;
	g_autoptr(LrgEditor)        ed2 = lrg_editor_new ();
	g_autoptr(LrgEditorServer)  srv2 = lrg_editor_server_new (ed2);

	/* A stale file is replaced. */
	g_assert_true (g_file_set_contents (path, "stale", -1, NULL));
	g_assert_true (lrg_editor_server_start (f->server, path, &error));
	g_assert_no_error (error);

	/* A live socket is not stolen. */
	g_assert_false (lrg_editor_server_start (srv2, path, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_ADDRESS_IN_USE);

	lrg_editor_server_stop (f->server);
	g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));
	g_assert_null (lrg_editor_server_get_socket_path (f->server));
}

static void
test_log_methods (Fixture       *f,
                  gconstpointer  data)
{
	g_autoptr(LrgEditorLog) log = lrg_editor_log_new (3);
	g_autoptr(JsonNode)     r = NULL;
	JsonArray              *arr;
	guint                   i;

	lrg_editor_server_set_log (f->server, log);
	for (i = 0; i < 5; i++)
	{
		g_autofree gchar *m = g_strdup_printf ("line %u", i);

		lrg_editor_log_append (log, G_LOG_LEVEL_WARNING, "game", m);
	}
	g_assert_cmpuint (lrg_editor_log_get_n_records (log), ==, 3);
	g_assert_cmpuint (lrg_editor_log_count_level (log, G_LOG_LEVEL_WARNING), ==, 3);

	r = call (f, "{\"id\":1,\"method\":\"log.tail\",\"params\":{\"count\":2}}");
	arr = json_node_get_array (result_of (r));
	g_assert_cmpuint (json_array_get_length (arr), ==, 2);
	g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (arr, 1), "message"),
	                 ==, "line 4");
	g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (arr, 1), "level"),
	                 ==, "warning");

	/* The running per-level tallies follow records out of the ring. */
	lrg_editor_log_append (log, G_LOG_LEVEL_CRITICAL, "game", "bad");
	lrg_editor_log_append (log, G_LOG_LEVEL_MESSAGE, "game", "hello");
	g_assert_cmpuint (lrg_editor_log_count_level (log, G_LOG_LEVEL_WARNING), ==, 1);
	g_assert_cmpuint (lrg_editor_log_count_level (log, G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL), ==, 1);
	g_assert_cmpuint (lrg_editor_log_count_level (log, G_LOG_LEVEL_WARNING | G_LOG_LEVEL_MESSAGE), ==, 2);
	g_assert_cmpuint (lrg_editor_log_count_level (log, G_LOG_LEVEL_DEBUG), ==, 0);

	lrg_editor_log_clear (log);
	g_assert_cmpuint (lrg_editor_log_get_n_records (log), ==, 0);
	g_assert_cmpuint (lrg_editor_log_count_level (log, G_LOG_LEVEL_MASK), ==, 0);
	lrg_editor_log_append (log, G_LOG_LEVEL_WARNING, "game", "again");
	g_assert_cmpuint (lrg_editor_log_count_level (log, G_LOG_LEVEL_WARNING), ==, 1);
	pump (10);
}

static JsonNode *
custom_method (LrgEditorServer  *server,
               JsonObject       *params,
               gpointer          user_data,
               GError          **error)
{
	(*(guint *) user_data)++;
	if (params != NULL && json_object_has_member (params, "fail"))
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "boom");
		return NULL;
	}
	return NULL;   /* null result */
}

static void
test_custom_methods (Fixture       *f,
                     gconstpointer  data)
{
	g_autoptr(JsonNode) r = NULL;
	guint               calls = 0;

	lrg_editor_server_register_method (f->server, "play.start", custom_method, &calls, NULL);
	r = call (f, "{\"id\":1,\"method\":\"play.start\"}");
	g_assert_true (JSON_NODE_HOLDS_NULL (result_of (r)));
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":2,\"method\":\"play.start\",\"params\":{\"fail\":1}}");
	g_assert_cmpstr (error_code_of (r), ==, "failed");
	g_assert_cmpuint (calls, ==, 2);
}

/* ==========================================================================
 * Editor tools: tilemap.* and timeline.*
 * ========================================================================== */

static gint64
int_member (JsonNode    *node,
            const gchar *key)
{
	return json_object_get_int_member (json_node_get_object (node), key);
}

static void
test_tilemap_methods (Fixture       *f,
                      gconstpointer  data)
{
	g_autoptr(JsonNode) r = NULL;
	JsonObject         *o;
	JsonArray          *layers;
	JsonArray          *row;
	guint               undo0;

	r = call (f, "{\"id\":1,\"method\":\"node.create\",\"params\":{\"name\":\"Map\",\"kind\":\"tilemap\"}}");
	result_of (r);
	g_clear_pointer (&r, json_node_unref);

	/* Not a tilemap / no grid yet. */
	r = call (f, "{\"id\":1,\"method\":\"node.create\",\"params\":{\"name\":\"Plain\"}}");
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":2,\"method\":\"tilemap.get\",\"params\":{\"node\":\"Plain\"}}");
	g_assert_cmpstr (error_code_of (r), ==, "invalid-params");
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":2,\"method\":\"tilemap.get\",\"params\":{\"node\":\"Map\"}}");
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json_node_get_object (result_of (r)),
	                                                                     "layers")), ==, 0);
	g_clear_pointer (&r, json_node_unref);

	/* Configure: size, slicing, a second layer; one undo step. */
	undo0 = lrg_editor_get_undo_count (f->editor);
	r = call (f, "{\"id\":3,\"method\":\"tilemap.configure\",\"params\":{\"node\":\"Map\",\"width\":6,"
	             "\"height\":4,\"tile_width\":8,\"tile_height\":8,\"tile_size\":0.5,\"add_layer\":\"deco\"}}");
	o = json_node_get_object (result_of (r));
	g_assert_cmpint (json_object_get_int_member (o, "width"), ==, 6);
	g_assert_cmpint (json_object_get_int_member (o, "tile_width"), ==, 8);
	g_assert_cmpfloat_with_epsilon (json_object_get_double_member (o, "tile_size"), 0.5, 1e-6);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "layers")), ==, 2);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo0 + 1);
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":3,\"method\":\"tilemap.configure\",\"params\":{\"node\":\"Map\",\"width\":0}}");
	g_assert_cmpstr (error_code_of (r), ==, "invalid-params");
	g_clear_pointer (&r, json_node_unref);

	/* Paint explicit cells on the named layer, then a stroke. */
	r = call (f, "{\"id\":4,\"method\":\"tilemap.paint\",\"params\":{\"node\":\"Map\",\"layer\":\"deco\","
	             "\"tile\":7,\"cells\":[[0,0],[5,3],[9,9]]}}");
	g_assert_cmpint (int_member (result_of (r), "changed"), ==, 2);
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":5,\"method\":\"tilemap.paint\",\"params\":{\"node\":\"Map\",\"tile\":2,"
	             "\"points\":[[0,1],[5,1]]}}");
	g_assert_cmpint (int_member (result_of (r), "changed"), ==, 6);
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":5,\"method\":\"tilemap.paint\",\"params\":{\"node\":\"Map\",\"cells\":[1]}}");
	g_assert_cmpstr (error_code_of (r), ==, "invalid-params");
	g_clear_pointer (&r, json_node_unref);

	/* Rectangle, fill (erase) and pick. */
	r = call (f, "{\"id\":6,\"method\":\"tilemap.rect\",\"params\":{\"node\":\"Map\",\"tile\":3,"
	             "\"x0\":0,\"y0\":2,\"x1\":2,\"y1\":3}}");
	g_assert_cmpint (int_member (result_of (r), "changed"), ==, 6);
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":7,\"method\":\"tilemap.fill\",\"params\":{\"node\":\"Map\",\"erase\":true,"
	             "\"x\":0,\"y\":1}}");
	g_assert_cmpint (int_member (result_of (r), "changed"), ==, 6);
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":8,\"method\":\"tilemap.pick\",\"params\":{\"node\":\"Map\",\"x\":1,\"y\":3}}");
	g_assert_cmpint (int_member (result_of (r), "tile"), ==, 3);
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":8,\"method\":\"tilemap.pick\",\"params\":{\"node\":\"Map\",\"layer\":\"nope\","
	             "\"x\":1,\"y\":3}}");
	g_assert_cmpstr (error_code_of (r), ==, "not-found");
	g_clear_pointer (&r, json_node_unref);

	/* Read back one layer with its cells. */
	r = call (f, "{\"id\":9,\"method\":\"tilemap.get\",\"params\":{\"node\":\"Map\",\"layer\":1}}");
	layers = json_object_get_array_member (json_node_get_object (result_of (r)), "layers");
	g_assert_cmpuint (json_array_get_length (layers), ==, 1);
	o = json_array_get_object_element (layers, 0);
	g_assert_cmpstr (json_object_get_string_member (o, "name"), ==, "deco");
	g_assert_cmpint (json_object_get_int_member (o, "count"), ==, 2);
	row = json_array_get_array_element (json_object_get_array_member (o, "rows"), 3);
	g_assert_cmpint (json_array_get_int_element (row, 5), ==, 7);
	g_clear_pointer (&r, json_node_unref);

	/* Each call above was one undo step: undo the fill. */
	r = call (f, "{\"id\":10,\"method\":\"edit.undo\"}");
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":11,\"method\":\"tilemap.pick\",\"params\":{\"node\":\"Map\",\"x\":4,\"y\":1}}");
	g_assert_cmpint (int_member (result_of (r), "tile"), ==, 2);
}

static void
test_timeline_methods (Fixture       *f,
                       gconstpointer  data)
{
	g_autoptr(JsonNode) r = NULL;
	JsonObject         *o;
	JsonArray          *arr;

	r = call (f, "{\"id\":1,\"method\":\"node.create\",\"params\":{\"name\":\"Cube\",\"kind\":\"primitive\","
	             "\"location\":[1,2,3]}}");
	g_clear_pointer (&r, json_node_unref);

	r = call (f, "{\"id\":2,\"method\":\"timeline.add\",\"params\":{\"name\":\"bob\",\"length\":2,\"loop\":true}}");
	o = json_node_get_object (result_of (r));
	g_assert_true (json_object_get_boolean_member (o, "loop"));
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":2,\"method\":\"timeline.add\",\"params\":{\"name\":\"bob\"}}");
	g_assert_cmpstr (error_code_of (r), ==, "failed");
	g_clear_pointer (&r, json_node_unref);

	/* Key the current transform (9 channels), then one explicit value. */
	r = call (f, "{\"id\":3,\"method\":\"timeline.key\",\"params\":{\"name\":\"bob\",\"node\":\"Cube\",\"time\":0}}");
	g_assert_cmpint (int_member (result_of (r), "keys"), ==, 9);
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":4,\"method\":\"timeline.key\",\"params\":{\"name\":\"bob\",\"node\":\"Cube\",\"time\":1,"
	             "\"channel\":\"location.y\",\"value\":6,\"easing\":\"ease-in-quad\"}}");
	g_assert_cmpint (int_member (result_of (r), "keys"), ==, 1);
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":4,\"method\":\"timeline.key\",\"params\":{\"name\":\"bob\",\"node\":\"Cube\",\"time\":1,"
	             "\"channel\":\"location.y\",\"easing\":\"wobbly\"}}");
	g_assert_cmpstr (error_code_of (r), ==, "invalid-params");
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":4,\"method\":\"timeline.key\",\"params\":{\"name\":\"bob\",\"node\":\"Cube\",\"time\":1,"
	             "\"channels\":[\"color.r\",\"bogus\"]}}");
	g_assert_cmpstr (error_code_of (r), ==, "invalid-params");
	g_clear_pointer (&r, json_node_unref);

	/* Sampling is pure: halfway between y = 2 and y = 6. */
	r = call (f, "{\"id\":5,\"method\":\"timeline.sample\",\"params\":{\"name\":\"bob\",\"time\":0.5}}");
	arr = json_object_get_array_member (json_node_get_object (result_of (r)), "values");
	g_assert_cmpuint (json_array_get_length (arr), ==, 9);
	g_clear_pointer (&r, json_node_unref);

	/* Ease, move, read back. */
	r = call (f, "{\"id\":6,\"method\":\"timeline.ease\",\"params\":{\"name\":\"bob\",\"node\":\"Cube\",\"time\":0,"
	             "\"channel\":\"location.y\",\"easing\":\"ease-out-cubic\"}}");
	g_assert_cmpint (int_member (result_of (r), "changed"), ==, 1);
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":7,\"method\":\"timeline.move-key\",\"params\":{\"name\":\"bob\",\"node\":\"Cube\","
	             "\"from\":1,\"to\":1.5}}");
	g_assert_cmpint (int_member (result_of (r), "moved"), ==, 1);
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":8,\"method\":\"timeline.get\",\"params\":{\"name\":\"bob\"}}");
	o = json_node_get_object (result_of (r));
	arr = json_object_get_array_member (o, "tracks");
	g_assert_cmpuint (json_array_get_length (arr), ==, 9);
	{
		guint i;
		gboolean found = FALSE;

		for (i = 0; i < json_array_get_length (arr); i++)
		{
			JsonObject *t = json_array_get_object_element (arr, i);
			JsonArray  *keys = json_object_get_array_member (t, "keys");

			if (g_strcmp0 (json_object_get_string_member (t, "channel"), "location.y") != 0)
				continue;
			found = TRUE;
			g_assert_cmpstr (json_object_get_string_member (t, "node_name"), ==, "Cube");
			g_assert_cmpuint (json_array_get_length (keys), ==, 2);
			g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (keys, 0), "easing"), ==,
			                 "ease-out-cubic");
			g_assert_cmpfloat_with_epsilon (json_object_get_double_member (json_array_get_object_element (keys, 1),
			                                                               "time"), 1.5, 1e-5);
		}
		g_assert_true (found);
	}
	g_clear_pointer (&r, json_node_unref);

	/* Settings + rename, remove a key, list, remove the timeline. */
	r = call (f, "{\"id\":9,\"method\":\"timeline.set\",\"params\":{\"name\":\"bob\",\"rename\":\"hop\","
	             "\"autoplay\":true,\"length\":3}}");
	o = json_node_get_object (result_of (r));
	g_assert_cmpstr (json_object_get_string_member (o, "name"), ==, "hop");
	g_assert_true (json_object_get_boolean_member (o, "autoplay"));
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":10,\"method\":\"timeline.unkey\",\"params\":{\"name\":\"hop\",\"node\":\"Cube\","
	             "\"time\":1.5}}");
	g_assert_cmpint (int_member (result_of (r), "removed"), ==, 1);
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":11,\"method\":\"timeline.list\"}");
	arr = json_node_get_array (result_of (r));
	g_assert_cmpuint (json_array_get_length (arr), ==, 1);
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":12,\"method\":\"timeline.remove\",\"params\":{\"name\":\"hop\"}}");
	g_assert_true (json_node_get_boolean (result_of (r)));
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":13,\"method\":\"timeline.get\",\"params\":{\"name\":\"hop\"}}");
	g_assert_cmpstr (error_code_of (r), ==, "not-found");
	g_clear_pointer (&r, json_node_unref);

	/* Undo brings it back. */
	r = call (f, "{\"id\":14,\"method\":\"edit.undo\"}");
	g_clear_pointer (&r, json_node_unref);
	r = call (f, "{\"id\":15,\"method\":\"timeline.list\"}");
	g_assert_cmpuint (json_array_get_length (json_node_get_array (result_of (r))), ==, 1);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

#define ADD(path, fn) g_test_add (path, Fixture, NULL, fixture_setup, fn, fixture_teardown)
	ADD ("/editor-server/protocol/basics", test_protocol_basics);
	ADD ("/editor-server/protocol/nodes", test_node_methods);
	ADD ("/editor-server/protocol/components-scripts", test_component_script_methods);
	ADD ("/editor-server/protocol/edit-level", test_edit_and_level_methods);
	ADD ("/editor-server/protocol/log", test_log_methods);
	ADD ("/editor-server/protocol/custom", test_custom_methods);
	ADD ("/editor-server/protocol/tilemap", test_tilemap_methods);
	ADD ("/editor-server/protocol/timeline", test_timeline_methods);
	ADD ("/editor-server/socket/roundtrip-events", test_socket_roundtrip_and_events);
	ADD ("/editor-server/socket/open-file", test_socket_open_file_routing);
	ADD ("/editor-server/socket/late-answers", test_socket_late_answers);
	ADD ("/editor-server/socket/lifecycle", test_socket_lifecycle);
#undef ADD

	return g_test_run ();
}
