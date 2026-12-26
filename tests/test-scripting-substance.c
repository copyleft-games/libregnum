/* test-scripting-substance.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Laws of joints and changes that a script adds, and a level that one works:
 * tests/fixtures/substance.py and substance.lua, which docs/modules/substance/extend.org
 * shows.
 */

#include <libregnum.h>
#include <string.h>

#if defined (LRG_HAS_PYTHON) && defined (LRG_HAS_GI)
static void
test_python (void)
{
	g_autoptr(LrgScriptingPyGObject) python = lrg_scripting_pygobject_new ();
	g_autoptr(GError)                error = NULL;
	g_auto(GValue)                   done = G_VALUE_INIT;

	lrg_scripting_load_file (LRG_SCRIPTING (python), "fixtures/substance.py", &error);
	g_assert_no_error (error);
	g_assert_true (lrg_scripting_get_global (LRG_SCRIPTING (python), "substance_done", &done, &error));
	g_assert_cmpstr (g_value_get_string (&done), ==, "blows");
}
#endif

#ifdef LRG_HAS_LUAJIT
/* An entity with one component, which the script knows as @name. */
static LrgComponent *
give (LrgScriptingLua *lua,
      LrgRegistry     *registry,
      LrgWorld3D      *world,
      const gchar     *name,
      const gchar     *type,
      const gfloat    *at)
{
	g_autoptr(LrgEntity3D) entity = lrg_entity3d_new_with_name (name);
	g_auto(GValue)         value = G_VALUE_INIT;
	g_autoptr(GError)      error = NULL;
	LrgComponent          *part = g_object_new (lrg_registry_lookup (registry, type), NULL);

	lrg_entity3d_set_position (entity, at);
	g_assert_true (lrg_entity3d_add_component (entity, part));
	lrg_world3d_add_entity (world, entity);
	g_value_init (&value, G_TYPE_OBJECT);
	g_value_take_object (&value, part);
	g_assert_true (lrg_scripting_set_global (LRG_SCRIPTING (lua), name, &value, &error));
	g_assert_no_error (error);
	return part;
}

static void
test_lua (void)
{
	g_autoptr(LrgScriptingLua) lua = lrg_scripting_lua_new ();
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(GError)          error = NULL;
	g_auto(GValue)             done = G_VALUE_INIT;
	g_autoptr(LrgRegistry)     registry = lrg_registry_new ();
	static const gfloat        places[5][3] = { { 0, 0, 0 }, { 0, 3, 0 }, { 5, 3, 0 }, { 10, 1, 0 }, { 20, 0, 0 } };
	static const gchar *const  names[5][2] = { { "rules", "material-parts3d" }, { "screws", "fastening3d" }, { "rope", "strap3d" }, { "roll", "change3d" }, { "pit", "heap3d" } };
	LrgComponent              *parts[5];
	guint                      i;

	lrg_registry_register_builtin (registry);
	lrg_world3d_ensure_physics (world);
	lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "", NULL);
	for (i = 0; i < 5; i++)
		parts[i] = give (lua, registry, world, names[i][0], names[i][1], places[i]);
	/* what the first one says is for all below it */
	for (i = 1; i < 5; i++)
	{
		g_autoptr(LrgEntity3D) child = g_object_ref (lrg_component_get_entity (parts[i]));

		lrg_world3d_remove_entity (world, child);
		lrg_entity3d_add_child (lrg_component_get_entity (parts[0]), child);
	}
	for (i = 1; i < 3; i++)
	{
		g_autoptr(LrgColliderComponent3D) box = lrg_collider_component3d_new_box (0.2f, 0.01f, 0.1f);
		g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);

		lrg_entity3d_add_component (lrg_component_get_entity (parts[i]), LRG_COMPONENT (box));
		lrg_entity3d_add_component (lrg_component_get_entity (parts[i]), LRG_COMPONENT (body));
		g_object_set (body, "mass", 30.0f, NULL);
	}
	g_object_set (parts[1], "law", "screw", "axis-y", 1.0f, "sounds", FALSE, NULL);
	g_object_set (parts[2], "to-x", 5.0f, "to-y", 5.0f, "length", 2.0f, "sounds", FALSE, NULL);
	g_object_set (parts[3], "rule-path", "../data/changes/bread.change.yaml", "shape", 3u, "size", 0.05f, "film", 25.0f, NULL);
	g_object_set (parts[4], "depth", 0.2f, "walls", TRUE, NULL);
	lrg_scripting_load_file (LRG_SCRIPTING (lua), "fixtures/substance.lua", &error);
	g_assert_no_error (error);
	lrg_scripting_lua_register_update_hook (lua, "update");
	for (i = 0; i < 70 * 60; i++)
	{
		lrg_scripting_lua_update (lua, 1.0f / 60.0f);
		lrg_world3d_fixed_update (world, 1.0f / 60.0f);
	}
	g_assert_true (lrg_scripting_load_string (LRG_SCRIPTING (lua), "report", "report()", &error));
	g_assert_no_error (error);
	g_assert_true (lrg_scripting_get_global (LRG_SCRIPTING (lua), "substance_done", &done, &error));
	g_assert_true (g_value_get_boolean (&done));
}

/* Rods, springs and soft bodies are objects with properties like any other. */
static void
test_soft (void)
{
	g_autoptr(LrgScriptingLua) lua = lrg_scripting_lua_new ();
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(GError)          error = NULL;
	g_auto(GValue)             done = G_VALUE_INIT;
	g_autoptr(LrgRegistry)     registry = lrg_registry_new ();
	static const gfloat        places[4][3] = { { 0, 0, 0 }, { 0, 3, 0 }, { 5, 3, 0 }, { 10, 1, 0 } };
	static const gchar *const  names[4][2] = { { "rules", "material-parts3d" }, { "pole", "rod3d" }, { "coil", "spring3d" }, { "pillow", "softbody3d" } };
	LrgComponent              *parts[4];
	guint                      i;

	lrg_registry_register_builtin (registry);
	lrg_world3d_ensure_physics (world);
	lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "", NULL);
	for (i = 0; i < 4; i++)
		parts[i] = give (lua, registry, world, names[i][0], names[i][1], places[i]);
	for (i = 1; i < 4; i++)
	{
		g_autoptr(LrgEntity3D) child = g_object_ref (lrg_component_get_entity (parts[i]));

		lrg_world3d_remove_entity (world, child);
		lrg_entity3d_add_child (lrg_component_get_entity (parts[0]), child);
	}
	{
		g_autoptr(LrgColliderComponent3D) box = lrg_collider_component3d_new_box (0.1f, 0.1f, 0.1f);
		g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);

		lrg_entity3d_add_component (lrg_component_get_entity (parts[2]), LRG_COMPONENT (box));
		lrg_entity3d_add_component (lrg_component_get_entity (parts[2]), LRG_COMPONENT (body));
	}
	g_object_set (parts[2], "to-x", 5.0f, "to-y", 3.5f, NULL);
	lrg_scripting_load_file (LRG_SCRIPTING (lua), "fixtures/soft.lua", &error);
	g_assert_no_error (error);
	lrg_scripting_lua_register_update_hook (lua, "soft_update");
	for (i = 0; i < 60; i++)
	{
		lrg_scripting_lua_update (lua, 1.0f / 60.0f);
		lrg_world3d_fixed_update (world, 1.0f / 60.0f);
	}
	g_assert_true (lrg_scripting_load_string (LRG_SCRIPTING (lua), "report", "soft_report()", &error));
	g_assert_no_error (error);
	g_assert_true (lrg_scripting_get_global (LRG_SCRIPTING (lua), "soft_done", &done, &error));
	g_assert_true (g_value_get_boolean (&done));
}

/* So are pillows and air beds. */
static void
test_cushions (void)
{
	g_autoptr(LrgScriptingLua) lua = lrg_scripting_lua_new ();
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(GError)          error = NULL;
	g_auto(GValue)             done = G_VALUE_INIT;
	g_autoptr(LrgRegistry)     registry = lrg_registry_new ();
	static const gfloat        places[3][3] = { { 0, 0, 0 }, { 0, 1, 0 }, { 5, 1, 0 } };
	static const gchar *const  names[3][2] = { { "rules", "material-parts3d" }, { "pillow", "cushion3d" }, { "bed", "inflatable3d" } };
	LrgComponent              *parts[3];
	guint                      i;

	lrg_registry_register_builtin (registry);
	lrg_world3d_ensure_physics (world);
	lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "", NULL);
	for (i = 0; i < 3; i++)
		parts[i] = give (lua, registry, world, names[i][0], names[i][1], places[i]);
	for (i = 1; i < 3; i++)
	{
		g_autoptr(LrgEntity3D) child = g_object_ref (lrg_component_get_entity (parts[i]));

		lrg_world3d_remove_entity (world, child);
		lrg_entity3d_add_child (lrg_component_get_entity (parts[0]), child);
	}
	lrg_scripting_load_file (LRG_SCRIPTING (lua), "fixtures/cushions.lua", &error);
	g_assert_no_error (error);
	lrg_scripting_lua_register_update_hook (lua, "cushions_update");
	for (i = 0; i < 60; i++)
	{
		lrg_world3d_fixed_update (world, 1.0f / 60.0f);
		lrg_scripting_lua_update (lua, 1.0f / 60.0f);
	}
	g_assert_true (lrg_scripting_load_string (LRG_SCRIPTING (lua), "report", "cushions_report()", &error));
	g_assert_no_error (error);
	g_assert_true (lrg_scripting_get_global (LRG_SCRIPTING (lua), "cushions_done", &done, &error));
	g_assert_true (g_value_get_boolean (&done));
}
#endif

/* What the page shows is part of the script that runs here. */
static void
test_shown (void)
{
	static const gchar *const shown[5][3] = {
		{ "extend", "python", "fixtures/substance.py" }, { "extend", "lua", "fixtures/substance.lua" }, { "bench", "python", "fixtures/substance.py" },
		{ "../soft/index", "lua", "fixtures/soft.lua" }, { "../soft/fillings", "lua", "fixtures/cushions.lua" }
	};
	guint                     k;

	for (k = 0; k < G_N_ELEMENTS (shown); k++)
	{
		g_autofree gchar *name = g_strdup_printf ("../docs/modules/substance/%s.org", shown[k][0]);
		g_autofree gchar *begin = g_strdup_printf ("#+begin_src %s\n", shown[k][1]);
		g_autofree gchar *page = NULL;
		g_autofree gchar *script = NULL;
		const gchar      *at;
		guint             n = 0;

		g_assert_true (g_file_get_contents (name, &page, NULL, NULL));
		g_assert_true (g_file_get_contents (shown[k][2], &script, NULL, NULL));
		for (at = page; (at = strstr (at, begin)) != NULL; n++)
		{
			const gchar      *from = at + strlen (begin);
			const gchar      *to = strstr (from, "#+end_src");
			g_autofree gchar *block = NULL;

			g_assert_nonnull (to);
			block = g_strndup (from, (gsize) (to - from));
			if (strstr (script, block) == NULL)
				g_error ("this is not in %s:\n%s", shown[k][2], block);
			at = to;
		}
		g_assert_cmpuint (n, >, 0);
	}
}

int
main (int   argc,
      char *argv[])
{
	/* the typelib of this build and not one that is installed; before any of the
	 * languages makes its repository */
	g_autofree gchar *typelibs = g_canonicalize_filename (g_getenv ("LRG_TYPELIB_PATH") != NULL ? g_getenv ("LRG_TYPELIB_PATH") : "../build/release/gir", NULL);

	g_setenv ("GI_TYPELIB_PATH", typelibs, TRUE);
	g_test_init (&argc, &argv, NULL);
#if defined (LRG_HAS_PYTHON) && defined (LRG_HAS_GI)
	g_test_add_func ("/scripting/substance/python", test_python);
#endif
#ifdef LRG_HAS_LUAJIT
	g_test_add_func ("/scripting/substance/lua", test_lua);
	g_test_add_func ("/scripting/substance/soft", test_soft);
	g_test_add_func ("/scripting/substance/cushions", test_cushions);
#endif
	g_test_add_func ("/scripting/substance/shown", test_shown);
	return g_test_run ();
}
