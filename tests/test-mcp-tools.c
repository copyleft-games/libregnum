/* test-mcp-tools.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Unit tests for MCP tool groups.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <string.h>

#ifdef LRG_ENABLE_MCP

/* ==========================================================================
 * Test Fixtures
 * ========================================================================== */

typedef struct
{
	LrgMcpInputTools      *input_tools;
	LrgMcpScreenshotTools *screenshot_tools;
	LrgMcpEngineTools     *engine_tools;
	LrgMcpEcsTools        *ecs_tools;
	LrgMcpSaveTools       *save_tools;
	LrgMcpDebugTools      *debug_tools;
} ToolsFixture;

static void
tools_fixture_set_up (ToolsFixture  *fixture,
                      gconstpointer  user_data)
{
	fixture->input_tools = lrg_mcp_input_tools_new ();
	fixture->screenshot_tools = lrg_mcp_screenshot_tools_new ();
	fixture->engine_tools = lrg_mcp_engine_tools_new ();
	fixture->ecs_tools = lrg_mcp_ecs_tools_new ();
	fixture->save_tools = lrg_mcp_save_tools_new ();
	fixture->debug_tools = lrg_mcp_debug_tools_new ();

	g_assert_nonnull (fixture->input_tools);
	g_assert_nonnull (fixture->screenshot_tools);
	g_assert_nonnull (fixture->engine_tools);
	g_assert_nonnull (fixture->ecs_tools);
	g_assert_nonnull (fixture->save_tools);
	g_assert_nonnull (fixture->debug_tools);
}

static void
tools_fixture_tear_down (ToolsFixture  *fixture,
                         gconstpointer  user_data)
{
	g_clear_object (&fixture->input_tools);
	g_clear_object (&fixture->screenshot_tools);
	g_clear_object (&fixture->engine_tools);
	g_clear_object (&fixture->ecs_tools);
	g_clear_object (&fixture->save_tools);
	g_clear_object (&fixture->debug_tools);
}

/* ==========================================================================
 * Test Cases - Tool Group Creation
 * ========================================================================== */

static void
test_mcp_input_tools_new (void)
{
	g_autoptr(LrgMcpInputTools) tools = NULL;

	tools = lrg_mcp_input_tools_new ();

	g_assert_nonnull (tools);
	g_assert_true (LRG_IS_MCP_INPUT_TOOLS (tools));
	g_assert_true (LRG_IS_MCP_TOOL_PROVIDER (tools));
}

static void
test_mcp_screenshot_tools_new (void)
{
	g_autoptr(LrgMcpScreenshotTools) tools = NULL;

	tools = lrg_mcp_screenshot_tools_new ();

	g_assert_nonnull (tools);
	g_assert_true (LRG_IS_MCP_SCREENSHOT_TOOLS (tools));
	g_assert_true (LRG_IS_MCP_TOOL_PROVIDER (tools));
}

static void
test_mcp_engine_tools_new (void)
{
	g_autoptr(LrgMcpEngineTools) tools = NULL;

	tools = lrg_mcp_engine_tools_new ();

	g_assert_nonnull (tools);
	g_assert_true (LRG_IS_MCP_ENGINE_TOOLS (tools));
	g_assert_true (LRG_IS_MCP_TOOL_PROVIDER (tools));
}

static void
test_mcp_ecs_tools_new (void)
{
	g_autoptr(LrgMcpEcsTools) tools = NULL;

	tools = lrg_mcp_ecs_tools_new ();

	g_assert_nonnull (tools);
	g_assert_true (LRG_IS_MCP_ECS_TOOLS (tools));
	g_assert_true (LRG_IS_MCP_TOOL_PROVIDER (tools));
}

static void
test_mcp_save_tools_new (void)
{
	g_autoptr(LrgMcpSaveTools) tools = NULL;

	tools = lrg_mcp_save_tools_new ();

	g_assert_nonnull (tools);
	g_assert_true (LRG_IS_MCP_SAVE_TOOLS (tools));
	g_assert_true (LRG_IS_MCP_TOOL_PROVIDER (tools));
}

static void
test_mcp_debug_tools_new (void)
{
	g_autoptr(LrgMcpDebugTools) tools = NULL;

	tools = lrg_mcp_debug_tools_new ();

	g_assert_nonnull (tools);
	g_assert_true (LRG_IS_MCP_DEBUG_TOOLS (tools));
	g_assert_true (LRG_IS_MCP_TOOL_PROVIDER (tools));
}

/* ==========================================================================
 * Test Cases - Tool Provider Interface
 * ========================================================================== */

static void
test_mcp_input_tools_list_tools (ToolsFixture  *fixture,
                                 gconstpointer  user_data)
{
	LrgMcpToolProvider *provider;
	GList *tools;

	provider = LRG_MCP_TOOL_PROVIDER (fixture->input_tools);
	tools = lrg_mcp_tool_provider_list_tools (provider);

	/* Should have multiple input tools registered */
	g_assert_nonnull (tools);
	g_assert_cmpuint (g_list_length (tools), >, 0);

	g_list_free_full (tools, g_object_unref);
}

static void
test_mcp_screenshot_tools_list_tools (ToolsFixture  *fixture,
                                      gconstpointer  user_data)
{
	LrgMcpToolProvider *provider;
	GList *tools;

	provider = LRG_MCP_TOOL_PROVIDER (fixture->screenshot_tools);
	tools = lrg_mcp_tool_provider_list_tools (provider);

	/* Should have screenshot tools registered */
	g_assert_nonnull (tools);
	g_assert_cmpuint (g_list_length (tools), >, 0);

	g_list_free_full (tools, g_object_unref);
}

static void
test_mcp_engine_tools_list_tools (ToolsFixture  *fixture,
                                  gconstpointer  user_data)
{
	LrgMcpToolProvider *provider;
	GList *tools;

	provider = LRG_MCP_TOOL_PROVIDER (fixture->engine_tools);
	tools = lrg_mcp_tool_provider_list_tools (provider);

	/* Should have engine tools registered */
	g_assert_nonnull (tools);
	g_assert_cmpuint (g_list_length (tools), >, 0);

	g_list_free_full (tools, g_object_unref);
}

static void
test_mcp_ecs_tools_list_tools (ToolsFixture  *fixture,
                               gconstpointer  user_data)
{
	LrgMcpToolProvider *provider;
	GList *tools;

	provider = LRG_MCP_TOOL_PROVIDER (fixture->ecs_tools);
	tools = lrg_mcp_tool_provider_list_tools (provider);

	/* Should have ECS tools registered */
	g_assert_nonnull (tools);
	g_assert_cmpuint (g_list_length (tools), >, 0);

	g_list_free_full (tools, g_object_unref);
}

static void
test_mcp_save_tools_list_tools (ToolsFixture  *fixture,
                                gconstpointer  user_data)
{
	LrgMcpToolProvider *provider;
	GList *tools;

	provider = LRG_MCP_TOOL_PROVIDER (fixture->save_tools);
	tools = lrg_mcp_tool_provider_list_tools (provider);

	/* Should have save tools registered */
	g_assert_nonnull (tools);
	g_assert_cmpuint (g_list_length (tools), >, 0);

	g_list_free_full (tools, g_object_unref);
}

static void
test_mcp_debug_tools_list_tools (ToolsFixture  *fixture,
                                 gconstpointer  user_data)
{
	LrgMcpToolProvider *provider;
	GList *tools;

	provider = LRG_MCP_TOOL_PROVIDER (fixture->debug_tools);
	tools = lrg_mcp_tool_provider_list_tools (provider);

	/* Should have debug tools registered */
	g_assert_nonnull (tools);
	g_assert_cmpuint (g_list_length (tools), >, 0);

	g_list_free_full (tools, g_object_unref);
}

/* ==========================================================================
 * Test Cases - Tool Group Names
 * ========================================================================== */

static void
test_mcp_input_tools_group_name (ToolsFixture  *fixture,
                                 gconstpointer  user_data)
{
	LrgMcpToolGroup *group;
	const gchar *name;

	group = LRG_MCP_TOOL_GROUP (fixture->input_tools);
	name = lrg_mcp_tool_group_get_group_name (group);

	g_assert_nonnull (name);
	g_assert_cmpstr (name, ==, "input");
}

static void
test_mcp_screenshot_tools_group_name (ToolsFixture  *fixture,
                                      gconstpointer  user_data)
{
	LrgMcpToolGroup *group;
	const gchar *name;

	group = LRG_MCP_TOOL_GROUP (fixture->screenshot_tools);
	name = lrg_mcp_tool_group_get_group_name (group);

	g_assert_nonnull (name);
	g_assert_cmpstr (name, ==, "screenshot");
}

static void
test_mcp_engine_tools_group_name (ToolsFixture  *fixture,
                                  gconstpointer  user_data)
{
	LrgMcpToolGroup *group;
	const gchar *name;

	group = LRG_MCP_TOOL_GROUP (fixture->engine_tools);
	name = lrg_mcp_tool_group_get_group_name (group);

	g_assert_nonnull (name);
	g_assert_cmpstr (name, ==, "engine");
}

static void
test_mcp_ecs_tools_group_name (ToolsFixture  *fixture,
                               gconstpointer  user_data)
{
	LrgMcpToolGroup *group;
	const gchar *name;

	group = LRG_MCP_TOOL_GROUP (fixture->ecs_tools);
	name = lrg_mcp_tool_group_get_group_name (group);

	g_assert_nonnull (name);
	g_assert_cmpstr (name, ==, "ecs");
}

static void
test_mcp_save_tools_group_name (ToolsFixture  *fixture,
                                gconstpointer  user_data)
{
	LrgMcpToolGroup *group;
	const gchar *name;

	group = LRG_MCP_TOOL_GROUP (fixture->save_tools);
	name = lrg_mcp_tool_group_get_group_name (group);

	g_assert_nonnull (name);
	g_assert_cmpstr (name, ==, "save");
}

static void
test_mcp_debug_tools_group_name (ToolsFixture  *fixture,
                                 gconstpointer  user_data)
{
	LrgMcpToolGroup *group;
	const gchar *name;

	group = LRG_MCP_TOOL_GROUP (fixture->debug_tools);
	name = lrg_mcp_tool_group_get_group_name (group);

	g_assert_nonnull (name);
	g_assert_cmpstr (name, ==, "debug");
}

/* ==========================================================================
 * Main
 * ========================================================================== */

/* Calls tools through their public provider interface and parses real results. */
static JsonObject *
call_json (LrgMcpToolProvider *provider,
           const gchar *tool,
           const gchar *arguments)
{
    g_autoptr(JsonParser) parser = json_parser_new ();
    g_autoptr(JsonParser) output = json_parser_new ();
    g_autoptr(McpToolResult) result = NULL;
    g_autoptr(GError) error = NULL;
    JsonObject *text;

    g_assert_true (json_parser_load_from_data (parser, arguments, -1, &error));
    result = lrg_mcp_tool_provider_call_tool (provider, tool,
                                             json_node_get_object (json_parser_get_root (parser)), &error);
    g_assert_no_error (error);
    g_assert_nonnull (result);
    g_assert_false (mcp_tool_result_get_is_error (result));
    text = json_array_get_object_element (mcp_tool_result_get_content (result), 0);
    g_assert_true (json_parser_load_from_data (output, json_object_get_string_member (text, "text"), -1, &error));
    g_assert_no_error (error);
    return json_object_ref (json_node_get_object (json_parser_get_root (output)));
}

static void
call_error (LrgMcpToolProvider *provider,
            const gchar *tool,
            const gchar *arguments,
            GQuark domain,
            gint code)
{
    g_autoptr(JsonParser) parser = json_parser_new ();
    g_autoptr(McpToolResult) result = NULL;
    g_autoptr(GError) error = NULL;

    g_assert_true (json_parser_load_from_data (parser, arguments, -1, &error));
    result = lrg_mcp_tool_provider_call_tool (provider, tool,
                                             json_node_get_object (json_parser_get_root (parser)), &error);
    g_assert_null (result);
    g_assert_error (error, domain, code);
}

static void
test_mcp_ecs_empty_and_invalid (void)
{
    g_autoptr(LrgMcpEcsTools) tools = lrg_mcp_ecs_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    g_autoptr(JsonObject) json = call_json (provider, "lrg_ecs_list_worlds", "{}");

    g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json, "worlds")), ==, 0);
    g_assert_false (json_object_has_member (json, "note"));
    call_error (provider, "lrg_ecs_list_game_objects", "{}", G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    call_error (provider, "lrg_ecs_get_game_object", "{}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_error (provider, "lrg_ecs_get_game_object", "{\"id\":3}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_error (provider, "lrg_ecs_get_game_object", "{\"id\":null}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_error (provider, "lrg_ecs_get_game_object", "{\"id\":\"\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_error (provider, "lrg_ecs_get_game_object", "{\"id\":\"missing\"}", G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    call_error (provider, "lrg_ecs_list_worlds", "{\"typo\":true}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
}

static void
test_mcp_ecs_live_operations (void)
{
    LrgEngine *engine = lrg_engine_get_default ();
    g_autoptr(LrgWorld) world = lrg_world_new ();
    g_autoptr(LrgWorld) shared = lrg_world_new ();
    g_autoptr(LrgGameObject) object = lrg_game_object_new_at (10, 20);
    g_autoptr(LrgTransformComponent) transform = lrg_transform_component_new_at (10, 20);
    g_autoptr(LrgMcpEcsTools) tools = lrg_mcp_ecs_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    g_autoptr(JsonObject) json = NULL;
    g_autofree gchar *id = NULL;
    g_autofree gchar *args = NULL;
    g_autoptr(GrlVector2) scale = NULL;
    JsonObject *entry;

    g_assert_true (lrg_engine_register_world (engine, "main", world));
    lrg_game_object_add_component (object, LRG_COMPONENT (transform));
    lrg_world_add_object (world, object);
    json = call_json (provider, "lrg_ecs_list_worlds", "{}");
    entry = json_array_get_object_element (json_object_get_array_member (json, "worlds"), 0);
    g_assert_cmpstr (json_object_get_string_member (entry, "name"), ==, "main");
    g_assert_cmpint (json_object_get_int_member (entry, "object_count"), ==, 1);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_ecs_list_game_objects", "{}");
    entry = json_array_get_object_element (json_object_get_array_member (json, "objects"), 0);
    id = g_strdup (json_object_get_string_member (entry, "id"));
    g_assert_true (g_uuid_string_is_valid (id));
    g_assert_cmpuint (json_array_get_length (json_object_get_array_member (entry, "components")), ==, 1);
    args = g_strdup_printf ("{\"object_id\":\"%s\",\"x\":42,\"rotation\":30,\"scale_x\":2,\"scale_y\":3}", id);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_ecs_set_transform", args);
    g_assert_cmpfloat (lrg_transform_component_get_local_x (transform), ==, 42);
    g_assert_cmpfloat (lrg_transform_component_get_local_y (transform), ==, 20);
    g_assert_cmpfloat (grl_entity_get_x (GRL_ENTITY (object)), ==, 42);
    scale = lrg_transform_component_get_local_scale (transform);
    g_assert_cmpfloat (grl_vector2_get_x (scale), ==, 2);
    g_assert_cmpfloat (grl_vector2_get_y (scale), ==, 3);
    g_clear_pointer (&args, g_free);
    args = g_strdup_printf ("{\"object_id\":\"%s\",\"x\":99,\"y\":\"bad\"}", id);
    call_error (provider, "lrg_ecs_set_transform", args, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    g_assert_cmpfloat (lrg_transform_component_get_local_x (transform), ==, 42);
    g_clear_pointer (&args, g_free);
    args = g_strdup_printf ("{\"object_id\":\"%s\"}", id);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_ecs_get_transform", args);
    g_assert_cmpfloat (json_object_get_double_member (json, "y"), ==, 20);
    g_clear_pointer (&args, g_free);
    args = g_strdup_printf ("{\"id\":\"%s\"}", id);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_ecs_get_game_object", args);
    g_assert_cmpstr (json_object_get_string_member (json, "id"), ==, id);
    g_clear_pointer (&json, json_object_unref);
    g_assert_true (lrg_engine_register_world (engine, "shared", shared));
    lrg_world_add_object (shared, object);
    json = call_json (provider, "lrg_ecs_destroy_object", args);
    g_assert_cmpuint (lrg_world_get_object_count (shared), ==, 0);
    g_assert_true (lrg_engine_unregister_world (engine, "shared"));
    g_assert_cmpuint (lrg_world_get_object_count (world), ==, 0);
    call_error (provider, "lrg_ecs_destroy_object", args, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_assert_true (lrg_engine_unregister_world (engine, "main"));
}

#define TEST_TYPE_MCP_ENTITY (test_mcp_entity_get_type ())
G_DECLARE_FINAL_TYPE (TestMcpEntity, test_mcp_entity, TEST, MCP_ENTITY, LrgGameObject)
struct _TestMcpEntity
{
    LrgGameObject parent_instance;
};
G_DEFINE_TYPE (TestMcpEntity, test_mcp_entity, LRG_TYPE_GAME_OBJECT)
static void
test_mcp_entity_init (TestMcpEntity *self)
{
    g_autoptr(LrgTransformComponent) transform = lrg_transform_component_new ();
    lrg_game_object_add_component (LRG_GAME_OBJECT (self), LRG_COMPONENT (transform));
}
static void
test_mcp_entity_class_init (TestMcpEntityClass *klass)
{
}

static void
test_mcp_ecs_spawn_with_transform (void)
{
    LrgEngine *engine = lrg_engine_get_default ();
    g_autoptr(LrgWorld) world = lrg_world_new ();
    g_autoptr(LrgMcpEcsTools) tools = lrg_mcp_ecs_tools_new ();
    g_autoptr(JsonObject) json = NULL;
    g_autoptr(GList) objects = NULL;
    LrgTransformComponent *transform;

    g_assert_true (lrg_engine_startup (engine, NULL));
    g_assert_true (lrg_engine_register_world (engine, "with-transform", world));
    lrg_registry_register (lrg_engine_get_registry (engine), "mcp-entity", TEST_TYPE_MCP_ENTITY);
    json = call_json (LRG_MCP_TOOL_PROVIDER (tools), "lrg_ecs_spawn_object", "{\"type\":\"mcp-entity\",\"x\":11,\"y\":22}");
    objects = lrg_world_get_objects (world);
    transform = LRG_TRANSFORM_COMPONENT (lrg_game_object_get_component (objects->data, LRG_TYPE_TRANSFORM_COMPONENT));
    g_assert_cmpfloat (lrg_transform_component_get_local_x (transform), ==, 11);
    g_assert_cmpfloat (lrg_transform_component_get_local_y (transform), ==, 22);
    lrg_transform_component_sync_to_entity (transform);
    g_assert_cmpfloat (grl_entity_get_x (GRL_ENTITY (objects->data)), ==, 11);
    g_assert_true (lrg_engine_unregister_world (engine, "with-transform"));
    lrg_engine_shutdown (engine);
}

static void
test_mcp_ecs_spawn_and_components (void)
{
    LrgEngine *engine = lrg_engine_get_default ();
    g_autoptr(LrgWorld) world = lrg_world_new ();
    g_autoptr(LrgMcpEcsTools) tools = lrg_mcp_ecs_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    g_autoptr(JsonObject) json = NULL;
    g_autofree gchar *id = NULL;
    g_autofree gchar *args = NULL;
    g_autoptr(GList) objects = NULL;
    g_autoptr(LrgTransformComponent) component = lrg_transform_component_new ();
    LrgGameObject *object;

    g_assert_true (lrg_engine_startup (engine, NULL));
    g_assert_true (lrg_engine_register_world (engine, "spawn", world));
    lrg_registry_register (lrg_engine_get_registry (engine), "mcp-test-object", LRG_TYPE_GAME_OBJECT);
    lrg_registry_register (lrg_engine_get_registry (engine), "mcp-bad-object", LRG_TYPE_WORLD);
    call_error (provider, "lrg_ecs_spawn_object", "{\"type\":\"mcp-bad-object\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_error (provider, "lrg_ecs_spawn_object", "{\"type\":\"missing\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    json = call_json (provider, "lrg_ecs_spawn_object", "{\"type\":\"mcp-test-object\",\"x\":12,\"y\":15}");
    id = g_strdup (json_object_get_string_member (json, "id"));
    objects = lrg_world_get_objects (world);
    object = objects->data;
    g_assert_cmpfloat (grl_entity_get_x (GRL_ENTITY (object)), ==, 12);
    g_assert_cmpfloat (grl_entity_get_y (GRL_ENTITY (object)), ==, 15);
    args = g_strdup_printf ("{\"object_id\":\"%s\",\"x\":99,\"scale_x\":2}", id);
    call_error (provider, "lrg_ecs_set_transform", args, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
    g_assert_cmpfloat (grl_entity_get_x (GRL_ENTITY (object)), ==, 12);
    lrg_game_object_add_component (object, LRG_COMPONENT (component));
    g_clear_pointer (&args, g_free);
    args = g_strdup_printf ("{\"object_id\":\"%s\",\"type\":\"LrgTransformComponent\"}", id);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_ecs_get_component", args);
    g_assert_true (json_object_get_boolean_member (json_object_get_object_member (json, "properties"), "enabled"));
    g_clear_pointer (&args, g_free);
    args = g_strdup_printf ("{\"object_id\":\"%s\",\"type\":\"LrgTransformComponent\",\"property\":\"enabled\",\"value\":false}", id);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_ecs_set_component_property", args);
    g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (component)));
    g_clear_pointer (&args, g_free);
    args = g_strdup_printf ("{\"object_id\":\"%s\",\"type\":\"LrgTransformComponent\",\"property\":\"enabled\",\"value\":1}", id);
    call_error (provider, "lrg_ecs_set_component_property", args, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (component)));
    g_clear_pointer (&args, g_free);
    args = g_strdup_printf ("{\"object_id\":\"%s\",\"type\":\"LrgTransformComponent\",\"property\":\"owner\",\"value\":null}", id);
    call_error (provider, "lrg_ecs_set_component_property", args, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    {
        const gchar *properties[] = { "missing", "local-x", "parent" };
        const gchar *values[] = { "1", "1e40", "null" };
        gint codes[] = { G_IO_ERROR_INVALID_ARGUMENT, G_IO_ERROR_INVALID_ARGUMENT, G_IO_ERROR_NOT_SUPPORTED };
        guint i;
        for (i = 0; i < G_N_ELEMENTS (properties); i++)
        {
            g_clear_pointer (&args, g_free);
            args = g_strdup_printf ("{\"object_id\":\"%s\",\"type\":\"LrgTransformComponent\",\"property\":\"%s\",\"value\":%s}", id, properties[i], values[i]);
            call_error (provider, "lrg_ecs_set_component_property", args, G_IO_ERROR, codes[i]);
        }
    }
    g_assert_true (lrg_engine_unregister_world (engine, "spawn"));
    lrg_engine_shutdown (engine);
}

/* A real Saveable proves that load changes live state, beyond file existence. */
#define TEST_TYPE_MCP_STATE (test_mcp_state_get_type ())
G_DECLARE_FINAL_TYPE (TestMcpState, test_mcp_state, TEST, MCP_STATE, GObject)
struct _TestMcpState
{
    GObject parent_instance;
    gint score;
};
static void test_mcp_state_saveable_init (LrgSaveableInterface *iface);
G_DEFINE_TYPE_WITH_CODE (TestMcpState, test_mcp_state, G_TYPE_OBJECT,
                        G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, test_mcp_state_saveable_init))
static const gchar *
test_mcp_state_id (LrgSaveable *self)
{
    return "mcp-state";
}
static gboolean
test_mcp_state_save (LrgSaveable *self, LrgSaveContext *context, GError **error)
{
    lrg_save_context_write_int (context, "score", TEST_MCP_STATE (self)->score);
    return TRUE;
}
static gboolean
test_mcp_state_load (LrgSaveable *self, LrgSaveContext *context, GError **error)
{
    TEST_MCP_STATE (self)->score = lrg_save_context_read_int (context, "score", 0);
    return TRUE;
}
static void
test_mcp_state_saveable_init (LrgSaveableInterface *iface)
{
    iface->get_save_id = test_mcp_state_id;
    iface->save = test_mcp_state_save;
    iface->load = test_mcp_state_load;
}
static void
test_mcp_state_init (TestMcpState *self)
{
}
static void
test_mcp_state_class_init (TestMcpStateClass *klass)
{
}

static void
test_mcp_save_roundtrip (void)
{
    LrgSaveManager *manager = lrg_save_manager_get_default ();
    g_autoptr(LrgMcpSaveTools) tools = lrg_mcp_save_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    g_autoptr(TestMcpState) state = g_object_new (TEST_TYPE_MCP_STATE, NULL);
    g_autofree gchar *previous = g_strdup (lrg_save_manager_get_save_directory (manager));
    g_autofree gchar *directory = g_dir_make_tmp ("lrg-mcp-save-XXXXXX", NULL);
    g_autoptr(JsonObject) json = NULL;

    g_assert_nonnull (directory);
    lrg_save_manager_set_save_directory (manager, directory);
    lrg_save_manager_register (manager, LRG_SAVEABLE (state));
    json = call_json (provider, "lrg_save_list_slots", "{}");
    g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json, "slots")), ==, 0);
    g_assert_false (json_object_has_member (json, "note"));
    call_error (provider, "lrg_save_get_info", "{\"slot\":\"absent\"}", G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    call_error (provider, "lrg_save_create", "{\"slot\":\"../outside\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_error (provider, "lrg_save_load", "{\"slot\":12}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    state->score = 42;
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_save_create", "{\"slot\":\"manual\",\"description\":\"Before boss\"}");
    g_assert_true (lrg_save_manager_slot_exists (manager, "manual"));
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_save_get_info", "{\"slot\":\"manual\"}");
    g_assert_cmpstr (json_object_get_string_member (json, "description"), ==, "Before boss");
    g_assert_nonnull (json_object_get_string_member (json, "timestamp"));
    state->score = 0;
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_save_load", "{\"slot\":\"manual\"}");
    g_assert_cmpint (state->score, ==, 42);
    state->score = 73;
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_save_quick_save", "{}");
    state->score = 9;
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_save_quick_load", "{}");
    g_assert_cmpint (state->score, ==, 73);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_save_list_slots", "{}");
    g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json, "slots")), ==, 2);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_save_delete", "{\"slot\":\"manual\"}");
    g_assert_false (lrg_save_manager_slot_exists (manager, "manual"));
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_save_delete", "{\"slot\":\"quicksave\"}");
    lrg_save_manager_unregister (manager, LRG_SAVEABLE (state));
    lrg_save_manager_set_save_directory (manager, previous);
    g_assert_cmpint (g_rmdir (directory), ==, 0);
}

static void
test_mcp_save_errors (void)
{
    LrgSaveManager *manager = lrg_save_manager_get_default ();
    g_autoptr(LrgMcpSaveTools) tools = lrg_mcp_save_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    g_autofree gchar *previous = g_strdup (lrg_save_manager_get_save_directory (manager));
    g_autofree gchar *directory = g_dir_make_tmp ("lrg-mcp-errors-XXXXXX", NULL);
    g_autofree gchar *path = g_build_filename (directory, "broken.yaml", NULL);
    g_autofree gchar *blocker = g_build_filename (directory, "not-a-directory", NULL);
    g_autoptr(McpToolResult) result = NULL;
    g_autoptr(GError) error = NULL;
    g_autoptr(JsonObject) args = json_object_new ();

    lrg_save_manager_set_save_directory (manager, directory);
    call_error (provider, "lrg_save_delete", "{\"slot\":\"absent\"}", LRG_SAVE_ERROR, LRG_SAVE_ERROR_NOT_FOUND);
    call_error (provider, "lrg_save_load", "{\"slot\":\"absent\"}", LRG_SAVE_ERROR, LRG_SAVE_ERROR_NOT_FOUND);
    call_error (provider, "lrg_save_quick_load", "{}", LRG_SAVE_ERROR, LRG_SAVE_ERROR_NOT_FOUND);
    call_error (provider, "lrg_save_create", "{\"slot\":\"test\",\"description\":false}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_error (provider, "lrg_save_create", "{\"slot\":\"a\\\\b\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    g_assert_true (g_file_set_contents (path, "invalid: [", -1, NULL));
    call_error (provider, "lrg_save_get_info", "{\"slot\":\"broken\"}", G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
    g_assert_true (g_file_set_contents (blocker, "block", -1, NULL));
    lrg_save_manager_set_save_directory (manager, blocker);
    result = lrg_mcp_tool_provider_call_tool (provider, "lrg_save_quick_save", args, &error);
    g_assert_null (result);
    g_assert_nonnull (error);
    g_clear_error (&error);
    result = lrg_mcp_tool_provider_call_tool (provider, "lrg_save_list_slots", args, &error);
    g_assert_null (result);
    g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_DIRECTORY);
    lrg_save_manager_set_save_directory (manager, previous);
    g_assert_cmpint (g_remove (path), ==, 0);
    g_assert_cmpint (g_remove (blocker), ==, 0);
    g_assert_cmpint (g_rmdir (directory), ==, 0);
}

static void
test_mcp_tool_schema_lifecycle (void)
{
    g_autoptr(LrgMcpInputTools) input = lrg_mcp_input_tools_new ();
    g_autoptr(LrgMcpScreenshotTools) screenshot = lrg_mcp_screenshot_tools_new ();
    g_autoptr(LrgMcpDebugTools) debug = lrg_mcp_debug_tools_new ();
    g_autoptr(LrgMcpReelTools) reel = lrg_mcp_reel_tools_new ();
    g_autoptr(LrgMcpEcsTools) ecs = lrg_mcp_ecs_tools_new ();
    g_autoptr(LrgMcpSaveTools) save = lrg_mcp_save_tools_new ();
    LrgMcpToolProvider *providers[] = { LRG_MCP_TOOL_PROVIDER (ecs), LRG_MCP_TOOL_PROVIDER (save),
                                        LRG_MCP_TOOL_PROVIDER (debug) };
    guint expected[] = { 9, 7, 17 };
    guint i;

    /* Every advertised ECS/save operation has a strict object schema.
     * Destruction also lets LeakSanitizer observe schema-root ownership. */
    for (i = 0; i < G_N_ELEMENTS (providers); i++)
    {
        GList *tools = lrg_mcp_tool_provider_list_tools (providers[i]);
        GList *iter;
        g_assert_cmpuint (g_list_length (tools), ==, expected[i]);
        for (iter = tools; iter != NULL; iter = iter->next)
        {
            JsonNode *schema = mcp_tool_get_input_schema (iter->data);
            JsonObject *object;
            g_assert_true (JSON_NODE_HOLDS_OBJECT (schema));
            object = json_node_get_object (schema);
            g_assert_cmpstr (json_object_get_string_member (object, "type"), ==, "object");
            g_assert_false (json_object_get_boolean_member (object, "additionalProperties"));
            g_assert_nonnull (json_object_get_object_member (object, "properties"));
            g_assert_nonnull (json_object_get_array_member (object, "required"));
        }
        g_list_free_full (tools, g_object_unref);
    }
}

/*
 * reel_render advertises the optional "encoder" argument (issue #3), and an
 * encoder this ffmpeg lacks fails the call with an error that names it
 * instead of a bare ffmpeg exit code.
 */
static void
test_mcp_reel_render_encoder (void)
{
    g_autoptr(LrgMcpReelTools) reel = lrg_mcp_reel_tools_new ();
    GList *tools = lrg_mcp_tool_provider_list_tools (LRG_MCP_TOOL_PROVIDER (reel));
    GList *iter;
    gboolean found = FALSE;

    for (iter = tools; iter != NULL; iter = iter->next)
    {
        JsonObject *props;

        if (g_strcmp0 (mcp_tool_get_name (iter->data), "reel_render") != 0)
            continue;
        found = TRUE;
        props = json_object_get_object_member (
            json_node_get_object (mcp_tool_get_input_schema (iter->data)), "properties");
        g_assert_true (json_object_has_member (props, "codec"));
        g_assert_true (json_object_has_member (props, "encoder"));
    }
    g_list_free_full (tools, g_object_unref);
    g_assert_true (found);

    if (!lrg_reel_video_exporter_is_ffmpeg_available ())
    {
        g_test_skip ("ffmpeg not available");
        return;
    }

    {
        g_autoptr(GError) error = NULL;
        g_autofree gchar *dir = g_dir_make_tmp ("mcp-reel-XXXXXX", &error);
        g_autofree gchar *yaml = g_build_filename (dir, "r.yaml", NULL);
        g_autofree gchar *mp4 = g_build_filename (dir, "r.mp4", NULL);
        g_autofree gchar *args = NULL;
        g_autoptr(JsonParser) parser = json_parser_new ();
        g_autoptr(McpToolResult) result = NULL;

        g_assert_no_error (error);
        g_assert_true (g_file_set_contents (yaml,
            "id: r\nwidth: 16\nheight: 16\nfps: 24\nduration-in-frames: 2\n"
            "clips:\n  - type: solid-clip\n    color: \"#ff0000ff\"\n", -1, &error));
        args = g_strdup_printf ("{\"path\": \"%s\", \"output\": \"%s\", "
                                "\"encoder\": \"no_such_encoder\"}", yaml, mp4);
        g_assert_true (json_parser_load_from_data (parser, args, -1, &error));
        result = lrg_mcp_tool_provider_call_tool (LRG_MCP_TOOL_PROVIDER (reel), "reel_render",
                                                 json_node_get_object (json_parser_get_root (parser)),
                                                 &error);
        g_assert_null (result);
        g_assert_nonnull (error);
        g_assert_nonnull (strstr (error->message, "no_such_encoder"));
        g_unlink (yaml);
        g_unlink (mp4);
        g_rmdir (dir);
    }
}

/* Calls a tool whose result is plain text and asserts it succeeded. */
static void
call_ok (LrgMcpToolProvider *provider,
         const gchar *tool,
         const gchar *arguments)
{
    g_autoptr(JsonParser) parser = json_parser_new ();
    g_autoptr(McpToolResult) result = NULL;
    g_autoptr(GError) error = NULL;

    g_assert_true (json_parser_load_from_data (parser, arguments, -1, &error));
    result = lrg_mcp_tool_provider_call_tool (provider, tool,
                                             json_node_get_object (json_parser_get_root (parser)), &error);
    g_assert_no_error (error);
    g_assert_nonnull (result);
    g_assert_false (mcp_tool_result_get_is_error (result));
}

/* TRUE when @array holds the string @value. */
static gboolean
json_array_has_string (JsonArray   *array,
                       const gchar *value)
{
    guint i;

    for (i = 0; i < json_array_get_length (array); i++)
    {
        if (g_strcmp0 (json_array_get_string_element (array, i), value) == 0)
            return TRUE;
    }
    return FALSE;
}

/* Built-in registry names spawn without any application registration. */
static void
test_mcp_ecs_spawn_builtin (void)
{
    LrgEngine *engine = lrg_engine_get_default ();
    g_autoptr(LrgWorld) world = lrg_world_new ();
    g_autoptr(LrgMcpEcsTools) tools = lrg_mcp_ecs_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    g_autoptr(JsonObject) json = NULL;

    g_assert_true (lrg_engine_startup (engine, NULL));
    g_assert_true (lrg_engine_register_world (engine, "builtin", world));
    json = call_json (provider, "lrg_ecs_spawn_object", "{\"type\":\"game-object\",\"x\":3,\"y\":4}");
    g_assert_true (json_object_get_boolean_member (json, "success"));
    g_assert_cmpuint (lrg_world_get_object_count (world), ==, 1);
    /* A built-in that is not a game object is still rejected. */
    call_error (provider, "lrg_ecs_spawn_object", "{\"type\":\"rigid-body\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    g_assert_true (lrg_engine_unregister_world (engine, "builtin"));
    lrg_engine_shutdown (engine);
}

/* Logging, FPS and the profiler section lifecycle through the default profiler. */
static void
test_mcp_debug_profiler (void)
{
    g_autoptr(LrgMcpDebugTools) tools = lrg_mcp_debug_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    LrgProfiler *profiler = lrg_profiler_get_default ();
    g_autoptr(JsonObject) json = NULL;
    JsonArray *sections;
    JsonObject *section = NULL;
    guint i;

    json = call_json (provider, "lrg_debug_log", "{\"message\":\"hello from mcp\",\"level\":\"debug\"}");
    g_assert_true (json_object_get_boolean_member (json, "logged"));
    call_error (provider, "lrg_debug_log", "{\"message\":\"x\",\"level\":\"loud\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_error (provider, "lrg_debug_log", "{\"message\":5}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_error (provider, "lrg_debug_log", "{}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);

    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_debug_get_fps", "{}");
    g_assert_true (json_object_has_member (json, "fps"));
    g_assert_true (json_object_has_member (json, "frame_time_ms"));
    g_assert_false (json_object_has_member (json, "note"));

    /* Stopping a section that never started is NOT_FOUND, not a warning. */
    call_error (provider, "lrg_debug_profiler_stop", "{\"name\":\"mcp-never\"}", G_IO_ERROR, G_IO_ERROR_NOT_FOUND);

    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_debug_profiler_start", "{\"name\":\"mcp-section\"}");
    g_assert_true (lrg_profiler_is_enabled (profiler));
    g_assert_true (lrg_profiler_is_section_active (profiler, "mcp-section"));
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_debug_profiler_report", "{}");
    g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json, "active")), ==, 1);
    g_assert_cmpstr (json_array_get_string_element (json_object_get_array_member (json, "active"), 0), ==, "mcp-section");
    g_usleep (2000);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_debug_profiler_stop", "{\"name\":\"mcp-section\"}");
    g_assert_cmpstr (json_object_get_string_member (json, "name"), ==, "mcp-section");
    g_assert_false (json_object_get_boolean_member (json, "active"));
    g_assert_cmpint (json_object_get_int_member (json, "sample_count"), ==, 1);
    g_assert_cmpfloat (json_object_get_double_member (json, "last_ms"), >=, 1.0);
    g_assert_false (lrg_profiler_is_section_active (profiler, "mcp-section"));

    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_debug_profiler_report", "{}");
    g_assert_true (json_object_get_boolean_member (json, "enabled"));
    sections = json_object_get_array_member (json, "sections");
    for (i = 0; i < json_array_get_length (sections); i++)
    {
        JsonObject *entry = json_array_get_object_element (sections, i);
        if (g_str_equal (json_object_get_string_member (entry, "name"), "mcp-section"))
            section = entry;
    }
    g_assert_nonnull (section);
    g_assert_cmpfloat (json_object_get_double_member (section, "max_ms"), >=, 1.0);

    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_debug_profiler_clear", "{}");
    g_assert_cmpuint (lrg_profiler_get_sample_count (profiler, "mcp-section"), ==, 0);
    lrg_profiler_set_enabled (profiler, FALSE);
}

/* Overlay flags/custom lines and console execution use the real singletons. */
static void
test_mcp_debug_overlay_console (void)
{
    g_autoptr(LrgMcpDebugTools) tools = lrg_mcp_debug_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    LrgDebugOverlay *overlay = lrg_debug_overlay_get_default ();
    LrgDebugOverlayFlags previous = lrg_debug_overlay_get_flags (overlay);
    gboolean was_visible = lrg_debug_overlay_is_visible (overlay);
    g_autoptr(JsonObject) json = NULL;
    JsonArray *entries;
    JsonObject *last;
    JsonArray *flags;

    json = call_json (provider, "lrg_debug_overlay_set",
                      "{\"visible\":true,\"flags\":\"profiler,custom\",\"custom_key\":\"mcp\",\"custom_text\":\"agent was here\"}");
    g_assert_true (lrg_debug_overlay_is_visible (overlay));
    g_assert_cmpuint (lrg_debug_overlay_get_flags (overlay), ==, LRG_DEBUG_OVERLAY_PROFILER | LRG_DEBUG_OVERLAY_CUSTOM);
    flags = json_object_get_array_member (json, "flags");
    g_assert_cmpuint (json_array_get_length (flags), ==, 2);
    g_assert_nonnull (strstr (json_object_get_string_member (json, "text"), "agent was here"));
    call_error (provider, "lrg_debug_overlay_set", "{\"flags\":\"bogus\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_error (provider, "lrg_debug_overlay_set", "{\"custom_text\":\"orphan\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_error (provider, "lrg_debug_overlay_set", "{\"visible\":\"yes\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    g_assert_cmpuint (lrg_debug_overlay_get_flags (overlay), ==, LRG_DEBUG_OVERLAY_PROFILER | LRG_DEBUG_OVERLAY_CUSTOM);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_debug_overlay_set", "{\"custom_key\":\"mcp\"}");
    g_assert_null (strstr (json_object_get_string_member (json, "text"), "agent was here"));
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_debug_overlay_get", "{}");
    g_assert_true (json_object_get_boolean_member (json, "visible"));
    lrg_debug_overlay_set_flags (overlay, previous);
    lrg_debug_overlay_set_visible (overlay, was_visible);

    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_debug_console_execute", "{\"command\":\"echo mcp ping\"}");
    g_assert_cmpstr (json_object_get_string_member (json, "output"), ==, "mcp ping");
    call_error (provider, "lrg_debug_console_execute", "{\"command\":\"no-such-command\"}",
                LRG_DEBUG_ERROR, LRG_DEBUG_ERROR_COMMAND_NOT_FOUND);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_debug_console_get_output", "{\"limit\":1}");
    entries = json_object_get_array_member (json, "entries");
    g_assert_cmpuint (json_array_get_length (entries), ==, 1);
    last = json_array_get_object_element (entries, 0);
    g_assert_true (json_object_get_boolean_member (last, "error"));
    g_assert_nonnull (strstr (json_object_get_string_member (last, "text"), "no-such-command"));
    g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json, "commands")), >=, 4);
}

/* The inspector selects a live object by its MCP id and reports components. */
static void
test_mcp_debug_inspect (void)
{
    LrgEngine *engine = lrg_engine_get_default ();
    g_autoptr(LrgWorld) world = lrg_world_new ();
    g_autoptr(LrgGameObject) object = lrg_game_object_new_at (8, 9);
    g_autoptr(LrgTransformComponent) transform = lrg_transform_component_new_at (8, 9);
    g_autoptr(LrgMcpDebugTools) tools = lrg_mcp_debug_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    LrgInspector *inspector = lrg_inspector_get_default ();
    g_autoptr(JsonObject) json = NULL;
    g_autofree gchar *args = NULL;
    g_autofree gchar *id = NULL;
    JsonObject *selected;

    call_error (provider, "lrg_debug_inspect", "{\"world\":\"missing\"}", G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    lrg_game_object_add_component (object, LRG_COMPONENT (transform));
    lrg_world_add_object (world, object);
    g_assert_true (lrg_engine_register_world (engine, "inspect", world));
    json = call_json (provider, "lrg_debug_inspect", "{\"world\":\"inspect\"}");
    g_assert_cmpint (json_object_get_int_member (json, "object_count"), ==, 1);
    g_assert_true (json_object_get_null_member (json, "selected"));
    {
        g_autoptr(LrgMcpEcsTools) ecs = lrg_mcp_ecs_tools_new ();
        g_autoptr(JsonObject) listing = call_json (LRG_MCP_TOOL_PROVIDER (ecs), "lrg_ecs_list_game_objects",
                                                   "{\"world\":\"inspect\"}");
        JsonObject *entry = json_array_get_object_element (json_object_get_array_member (listing, "objects"), 0);
        id = g_strdup (json_object_get_string_member (entry, "id"));
    }
    args = g_strdup_printf ("{\"object_id\":\"%s\"}", id);
    g_clear_pointer (&json, json_object_unref);
    json = call_json (provider, "lrg_debug_inspect", args);
    g_assert_true (lrg_inspector_get_selected_object (inspector) == object);
    selected = json_object_get_object_member (json, "selected");
    g_assert_cmpstr (json_object_get_string_member (selected, "id"), ==, id);
    g_assert_cmpuint (json_array_get_length (json_object_get_array_member (selected, "component_properties")), ==, 1);
    g_assert_cmpstr (json_object_get_string_member (selected, "info"), !=, "");
    lrg_inspector_set_world (inspector, NULL);
    g_assert_true (lrg_engine_unregister_world (engine, "inspect"));
}

/* A name no button or axis has is an error, not a press of nothing. */
static void
test_mcp_input_unknown_names (void)
{
    static const gchar *const buttons[] = {
        "lrg_input_press_mouse_button", "lrg_input_release_mouse_button",
        "lrg_input_press_gamepad_button", "lrg_input_release_gamepad_button"
    };
    g_autoptr(LrgMcpInputTools) tools = lrg_mcp_input_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    guint i;

    for (i = 0; i < G_N_ELEMENTS (buttons); i++)
    {
        call_error (provider, buttons[i], "{\"button\":\"bogus\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
        call_error (provider, buttons[i], "{\"button\":\"\"}", G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
        call_ok (provider, buttons[i], i < 2 ? "{\"button\":\"middle\"}" : "{\"button\":\"guide\"}");
    }
    call_error (provider, "lrg_input_set_gamepad_axis", "{\"axis\":\"bogus\",\"value\":0.5}",
                G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    call_ok (provider, "lrg_input_set_gamepad_axis", "{\"axis\":\"rt\",\"value\":0.5}");
    call_ok (provider, "lrg_input_clear_all", "{}");
}

/* get_state reports keys, mouse, gamepads and input-map actions. */
static void
test_mcp_input_get_state (void)
{
    g_autoptr(LrgMcpInputTools) tools = lrg_mcp_input_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    LrgMcpServer *server = lrg_mcp_server_get_default ();
    g_autoptr(LrgInputMap) map = lrg_input_map_new ();
    g_autoptr(LrgInputAction) jump = lrg_input_action_new ("jump");
    g_autoptr(LrgInputAction) fire = lrg_input_action_new ("fire");
    LrgInputBinding *binding;
    g_autoptr(JsonObject) json = NULL;
    g_autoptr(JsonObject) empty = NULL;
    JsonObject *mouse;
    JsonArray *pads;
    JsonArray *actions;
    JsonObject *pad;
    JsonObject *action;
    guint i;
    gboolean saw_software = FALSE;

    binding = lrg_input_binding_new_keyboard (GRL_KEY_SPACE, LRG_INPUT_MODIFIER_NONE);
    lrg_input_action_add_binding (jump, binding);
    lrg_input_binding_free (binding);
    binding = lrg_input_binding_new_mouse_button (GRL_MOUSE_BUTTON_RIGHT, LRG_INPUT_MODIFIER_NONE);
    lrg_input_action_add_binding (fire, binding);
    lrg_input_binding_free (binding);
    lrg_input_map_add_action (map, jump);
    lrg_input_map_add_action (map, fire);

    /* Without a map attached, actions are null and nothing is held. */
    empty = call_json (provider, "lrg_input_get_state", "{}");
    g_assert_true (json_object_get_null_member (empty, "actions"));
    g_assert_cmpuint (json_array_get_length (json_object_get_array_member (
        json_object_get_object_member (empty, "injected"), "keys_down")), ==, 0);

    lrg_mcp_server_set_input_map (server, map);
    g_assert_true (lrg_mcp_server_get_input_map (server) == map);
    call_ok (provider, "lrg_input_press_key", "{\"key\":\"space\"}");
    lrg_input_software_press_mouse_button (lrg_mcp_input_tools_get_input_source (tools), GRL_MOUSE_BUTTON_RIGHT);
    lrg_input_software_move_mouse_to (lrg_mcp_input_tools_get_input_source (tools), 120.0f, 45.0f);
    lrg_input_software_press_gamepad_button (lrg_mcp_input_tools_get_input_source (tools), 1, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
    lrg_input_software_set_gamepad_axis (lrg_mcp_input_tools_get_input_source (tools), 1, GRL_GAMEPAD_AXIS_LEFT_X, 0.5f);

    json = call_json (provider, "lrg_input_get_state", "{}");
    g_assert_true (json_array_has_string (json_object_get_array_member (
        json_object_get_object_member (json, "keyboard"), "keys_down"), "space"));
    mouse = json_object_get_object_member (json, "mouse");
    g_assert_cmpfloat (json_object_get_double_member (mouse, "x"), ==, 120.0);
    g_assert_cmpfloat (json_object_get_double_member (mouse, "y"), ==, 45.0);
    g_assert_true (json_object_has_member (json_object_get_object_member (mouse, "wheel"), "y"));
    g_assert_true (json_array_has_string (json_object_get_array_member (mouse, "buttons_down"), "right"));

    pads = json_object_get_array_member (json, "gamepads");
    g_assert_cmpuint (json_array_get_length (pads), ==, 1);
    pad = json_array_get_object_element (pads, 0);
    g_assert_cmpint (json_object_get_int_member (pad, "index"), ==, 1);
    g_assert_false (json_object_get_boolean_member (pad, "connected"));
    g_assert_true (json_array_has_string (json_object_get_array_member (pad, "buttons_down"), "a"));
    g_assert_cmpfloat_with_epsilon (json_object_get_double_member (
        json_object_get_object_member (pad, "axes"), "left_x"), 0.5, 1e-6);

    actions = json_object_get_array_member (json, "actions");
    g_assert_cmpuint (json_array_get_length (actions), ==, 2);
    for (i = 0; i < 2; i++)
    {
        action = json_array_get_object_element (actions, i);
        g_assert_true (json_object_get_boolean_member (action, "down"));
        g_assert_cmpint (json_object_get_int_member (action, "binding_count"), ==, 1);
    }

    for (i = 0; i < json_array_get_length (json_object_get_array_member (json, "sources")); i++)
    {
        JsonObject *source = json_array_get_object_element (json_object_get_array_member (json, "sources"), i);
        if (g_str_equal (json_object_get_string_member (source, "type"), "LrgInputSoftware"))
            saw_software = TRUE;
    }
    g_assert_true (saw_software);
    g_assert_true (json_array_has_string (json_object_get_array_member (
        json_object_get_object_member (json, "injected"), "keys_down"), "space"));

    /* Clearing releases everything; actions follow. */
    g_clear_pointer (&json, json_object_unref);
    call_ok (provider, "lrg_input_clear_all", "{}");
    json = call_json (provider, "lrg_input_get_state", "{}");
    g_assert_false (json_array_has_string (json_object_get_array_member (
        json_object_get_object_member (json, "keyboard"), "keys_down"), "space"));
    g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json, "gamepads")), ==, 0);
    lrg_mcp_server_set_input_map (server, NULL);
}

#ifdef __linux__
#include <linux/input.h>

/* writes @contents to @dir/@file */
static void
steam_fake_file (const gchar *dir,
                 const gchar *file,
                 const gchar *contents)
{
    g_autofree gchar *path = g_build_filename (dir, file, NULL);

    g_assert_true (g_file_set_contents (path, contents, -1, NULL));
}

/* appends one evdev event to @node */
static void
steam_fake_event (const gchar *node,
                  guint16      type,
                  guint16      code,
                  gint32       value)
{
    struct input_event ev;
    FILE *file;

    memset (&ev, 0, sizeof (ev));
    ev.type = type;
    ev.code = code;
    ev.value = value;
    file = fopen (node, "ab");
    g_assert_nonnull (file);
    g_assert_cmpuint (fwrite (&ev, sizeof (ev), 1, file), ==, 1);
    fclose (file);
}

/*
 * get_state on a Valve pad read from evdev: the gamepad entry carries a
 * "steam" object with the family, trackpads, triggers, extra controls and
 * motion.  The pad is a fake sysfs device and event node.
 */
static void
test_mcp_input_get_state_steam (void)
{
    g_autoptr(LrgMcpInputTools) tools = lrg_mcp_input_tools_new ();
    LrgMcpToolProvider *provider = LRG_MCP_TOOL_PROVIDER (tools);
    LrgInputManager *manager = lrg_input_manager_get_default ();
    g_autoptr(LrgInput) steam = NULL;
    g_autoptr(JsonObject) json = NULL;
    g_autofree gchar *root = NULL;
    g_autofree gchar *sysfs = NULL;
    g_autofree gchar *dev = NULL;
    g_autofree gchar *input_dir = NULL;
    g_autofree gchar *id_dir = NULL;
    g_autofree gchar *event_dir = NULL;
    g_autofree gchar *node = NULL;
    JsonArray *pads;
    JsonObject *pad = NULL;
    JsonObject *steam_obj;
    JsonObject *left;
    guint i;

    /* chunk 1: a 2026 Steam Controller (no motion device) */
    root = g_dir_make_tmp ("lrg-mcp-steam-XXXXXX", NULL);
    sysfs = g_build_filename (root, "sys", NULL);
    dev = g_build_filename (root, "dev", NULL);
    input_dir = g_build_filename (sysfs, "class", "input", "input20", NULL);
    id_dir = g_build_filename (input_dir, "id", NULL);
    event_dir = g_build_filename (input_dir, "event20", NULL);
    g_assert_cmpint (g_mkdir_with_parents (id_dir, 0755), ==, 0);
    g_assert_cmpint (g_mkdir_with_parents (event_dir, 0755), ==, 0);
    g_assert_cmpint (g_mkdir_with_parents (dev, 0755), ==, 0);
    steam_fake_file (input_dir, "name", "Steam Controller\n");
    steam_fake_file (id_dir, "vendor", "28de\n");
    steam_fake_file (id_dir, "product", "1302\n");
    node = g_build_filename (dev, "event20", NULL);
    steam_fake_file (dev, "event20", "");

    steam = lrg_input_steam_controller_new_with_roots (sysfs, dev);
    lrg_input_steam_controller_set_rescan_interval (LRG_INPUT_STEAM_CONTROLLER (steam), 0.0);
    g_assert_cmpint (lrg_input_steam_controller_rescan (LRG_INPUT_STEAM_CONTROLLER (steam)), ==, 1);

    /* chunk 2: a grip held, the left pad touched and clicked, a trigger */
    steam_fake_event (node, EV_KEY, BTN_GRIPL2, 1);
    steam_fake_event (node, EV_KEY, BTN_THUMB, 1);
    steam_fake_event (node, EV_ABS, ABS_HAT0X, 16384);
    steam_fake_event (node, EV_ABS, ABS_HAT2X, 32767);
    steam_fake_event (node, EV_SYN, SYN_REPORT, 0);
    lrg_input_poll (steam);
    lrg_input_manager_add_source (manager, steam);

    json = call_json (provider, "lrg_input_get_state", "{}");
    pads = json_object_get_array_member (json, "gamepads");
    for (i = 0; i < json_array_get_length (pads); i++)
    {
        JsonObject *entry = json_array_get_object_element (pads, i);

        if (json_object_get_int_member (entry, "index") == 0)
            pad = entry;
    }
    g_assert_nonnull (pad);
    g_assert_true (json_object_get_boolean_member (pad, "connected"));
    g_assert_cmpstr (json_object_get_string_member (pad, "name"), ==, "Steam Controller");

    /* chunk 3: the steam object */
    steam_obj = json_object_get_object_member (pad, "steam");
    g_assert_nonnull (steam_obj);
    g_assert_cmpstr (json_object_get_string_member (steam_obj, "family"), ==, "steam-controller-2026");
    left = json_object_get_object_member (json_object_get_object_member (steam_obj, "trackpads"), "left");
    g_assert_true (json_object_get_boolean_member (left, "touched"));
    g_assert_true (json_object_get_boolean_member (left, "clicked"));
    g_assert_cmpfloat_with_epsilon (json_object_get_double_member (left, "x"), 16384.0 / 32767.0, 1e-4);
    g_assert_cmpfloat_with_epsilon (json_object_get_double_member (
        json_object_get_object_member (steam_obj, "triggers"), "right"), 1.0, 1e-4);
    g_assert_true (json_array_has_string (json_object_get_array_member (steam_obj, "controls_down"), "back-left-lower"));
    g_assert_true (json_array_has_string (json_object_get_array_member (steam_obj, "controls_down"), "left-trackpad-click"));
    g_assert_true (json_object_get_null_member (steam_obj, "motion"));

    g_assert_true (lrg_input_manager_remove_source (manager, steam));
    g_unlink (node);
    g_rmdir (dev);
}
#endif /* __linux__ */

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
    g_test_add_func ("/mcp/tools/schema-lifecycle", test_mcp_tool_schema_lifecycle);
    g_test_add_func ("/mcp/tools/ecs/empty-and-invalid", test_mcp_ecs_empty_and_invalid);
    g_test_add_func ("/mcp/tools/ecs/live-operations", test_mcp_ecs_live_operations);
    g_test_add_func ("/mcp/tools/ecs/spawn-and-components", test_mcp_ecs_spawn_and_components);
    g_test_add_func ("/mcp/tools/ecs/spawn-with-transform", test_mcp_ecs_spawn_with_transform);
    g_test_add_func ("/mcp/tools/save/roundtrip", test_mcp_save_roundtrip);
    g_test_add_func ("/mcp/tools/save/errors", test_mcp_save_errors);
    g_test_add_func ("/mcp/tools/ecs/spawn-builtin", test_mcp_ecs_spawn_builtin);
    g_test_add_func ("/mcp/tools/debug/profiler", test_mcp_debug_profiler);
    g_test_add_func ("/mcp/tools/debug/overlay-console", test_mcp_debug_overlay_console);
    g_test_add_func ("/mcp/tools/debug/inspect", test_mcp_debug_inspect);
    g_test_add_func ("/mcp/tools/input/get-state", test_mcp_input_get_state);
    g_test_add_func ("/mcp/tools/input/unknown-names", test_mcp_input_unknown_names);
#ifdef __linux__
    g_test_add_func ("/mcp/tools/input/get-state-steam", test_mcp_input_get_state_steam);
#endif


	/* Tool Group Creation */
	g_test_add_func ("/mcp/tools/input/new", test_mcp_input_tools_new);
	g_test_add_func ("/mcp/tools/screenshot/new", test_mcp_screenshot_tools_new);
	g_test_add_func ("/mcp/tools/engine/new", test_mcp_engine_tools_new);
	g_test_add_func ("/mcp/tools/ecs/new", test_mcp_ecs_tools_new);
	g_test_add_func ("/mcp/tools/save/new", test_mcp_save_tools_new);
	g_test_add_func ("/mcp/tools/debug/new", test_mcp_debug_tools_new);
	g_test_add_func ("/mcp/tools/reel/render-encoder", test_mcp_reel_render_encoder);

	/* Tool Provider Interface - List Tools */
	g_test_add ("/mcp/tools/input/list-tools",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_input_tools_list_tools,
	            tools_fixture_tear_down);

	g_test_add ("/mcp/tools/screenshot/list-tools",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_screenshot_tools_list_tools,
	            tools_fixture_tear_down);

	g_test_add ("/mcp/tools/engine/list-tools",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_engine_tools_list_tools,
	            tools_fixture_tear_down);

	g_test_add ("/mcp/tools/ecs/list-tools",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_ecs_tools_list_tools,
	            tools_fixture_tear_down);

	g_test_add ("/mcp/tools/save/list-tools",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_save_tools_list_tools,
	            tools_fixture_tear_down);

	g_test_add ("/mcp/tools/debug/list-tools",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_debug_tools_list_tools,
	            tools_fixture_tear_down);

	/* Tool Group Names */
	g_test_add ("/mcp/tools/input/group-name",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_input_tools_group_name,
	            tools_fixture_tear_down);

	g_test_add ("/mcp/tools/screenshot/group-name",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_screenshot_tools_group_name,
	            tools_fixture_tear_down);

	g_test_add ("/mcp/tools/engine/group-name",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_engine_tools_group_name,
	            tools_fixture_tear_down);

	g_test_add ("/mcp/tools/ecs/group-name",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_ecs_tools_group_name,
	            tools_fixture_tear_down);

	g_test_add ("/mcp/tools/save/group-name",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_save_tools_group_name,
	            tools_fixture_tear_down);

	g_test_add ("/mcp/tools/debug/group-name",
	            ToolsFixture, NULL,
	            tools_fixture_set_up,
	            test_mcp_debug_tools_group_name,
	            tools_fixture_tear_down);

	return g_test_run ();
}

#else /* !LRG_ENABLE_MCP */

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_skip ("MCP support not enabled (build with MCP=1)");
	return 0;
}

#endif /* LRG_ENABLE_MCP */
