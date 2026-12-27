/* test-scripting-life.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Living things from scripts: Python and JavaScript through GObject introspection, Lua
 * through properties.  The scripts are tests/fixtures/life.py, life.js and life.lua,
 * which the documentation shows; they check what they do themselves.
 */

#include <glib.h>
#include <libregnum.h>

#define LEVEL "../examples/data/life/hamlet.rlevel"

static void
start_engine (void)
{
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
}

#if defined (LRG_HAS_GJS) || (defined (LRG_HAS_PYTHON) && defined (LRG_HAS_GI))
static void
set_string (LrgScripting *scripting,
            const gchar  *name,
            const gchar  *text)
{
	g_auto(GValue)    value = G_VALUE_INIT;
	g_autoptr(GError) error = NULL;

	g_value_init (&value, G_TYPE_STRING);
	g_value_set_string (&value, text);
	g_assert_true (lrg_scripting_set_global (scripting, name, &value, &error));
	g_assert_no_error (error);
}
#endif

/* What the page shows are parts of the scripts that run here. */
static void
test_shown (void)
{
	static const struct { const gchar *begin; const gchar *file; } langs[] = {
		{ "#+begin_src python\n", "fixtures/life.py" }, { "#+begin_src js\n", "fixtures/life.js" }, { "#+begin_src lua\n", "fixtures/life.lua" }
	};
	g_autofree gchar *page = NULL;
	guint             i;

	g_assert_true (g_file_get_contents ("../docs/modules/life/scripting.org", &page, NULL, NULL));
	for (i = 0; i < G_N_ELEMENTS (langs); i++)
	{
		g_autofree gchar *script = NULL;
		const gchar      *at = page;
		guint             n = 0;

		g_assert_true (g_file_get_contents (langs[i].file, &script, NULL, NULL));
		while ((at = strstr (at, langs[i].begin)) != NULL)
		{
			const gchar      *from = at + strlen (langs[i].begin);
			const gchar      *to = strstr (from, "#+end_src");
			g_autofree gchar *block = NULL;

			g_assert_nonnull (to);
			block = g_strndup (from, (gsize) (to - from));
			if (strstr (script, block) == NULL)
				g_error ("this is not in %s:\n%s", langs[i].file, block);
			at = to;
			n++;
		}
		g_assert_cmpuint (n, >, 0);
	}
}

#if defined (LRG_HAS_PYTHON) && defined (LRG_HAS_GI)
static void
test_python (void)
{
	g_autoptr(LrgScriptingPyGObject) python = lrg_scripting_pygobject_new ();
	g_autoptr(GError)                error = NULL;
	g_auto(GValue)                   done = G_VALUE_INIT;

	set_string (LRG_SCRIPTING (python), "level_path", LEVEL);
	lrg_scripting_load_file (LRG_SCRIPTING (python), "fixtures/life.py", &error);
	g_assert_no_error (error);
	g_assert_true (lrg_scripting_get_global (LRG_SCRIPTING (python), "life_done", &done, &error));
	g_assert_true (g_value_get_boolean (&done));
}
#endif

#ifdef LRG_HAS_GJS
static void
test_javascript (void)
{
	g_autoptr(LrgScriptingGjs) gjs = lrg_scripting_gjs_new ();
	g_autoptr(GError)          error = NULL;

	set_string (LRG_SCRIPTING (gjs), "level_path", LEVEL);
	lrg_scripting_load_file (LRG_SCRIPTING (gjs), "fixtures/life.js", &error);
	g_assert_no_error (error);
	/* it says so when it is through */
	lrg_scripting_load_string (LRG_SCRIPTING (gjs), "done", "if (globalThis.life_done !== true) throw new Error ('not through');", &error);
	g_assert_no_error (error);
}
#endif

#ifdef LRG_HAS_LUAJIT
static void
hand_over (LrgScriptingLua *lua,
           const gchar     *name,
           LrgWorld3D      *world,
           const gchar     *entity,
           GType            type)
{
	LrgComponent     *component = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, entity), type);
	g_auto(GValue)    value = G_VALUE_INIT;
	g_autoptr(GError) error = NULL;

	g_assert_nonnull (component);
	g_value_init (&value, G_TYPE_OBJECT);
	g_value_set_object (&value, component);
	g_assert_true (lrg_scripting_set_global (LRG_SCRIPTING (lua), name, &value, &error));
	g_assert_no_error (error);
}

static void
test_lua (void)
{
	g_autoptr(LrgScriptingLua) lua = lrg_scripting_lua_new ();
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgLevel)        level = lrg_level_load_world3d (LEVEL, world, &error);
	g_auto(GValue)             done = G_VALUE_INIT;
	LrgLife                   *life;
	LrgLifeReading             tom;
	guint                      i;

	g_assert_no_error (error);
	hand_over (lua, "door", world, "Door", LRG_TYPE_DOOR_COMPONENT);
	hand_over (lua, "table_", world, "Table", LRG_TYPE_PLACE_COMPONENT);
	hand_over (lua, "tom", world, "Tom", LRG_TYPE_CREATURE_COMPONENT);
	lrg_scripting_load_file (LRG_SCRIPTING (lua), "fixtures/life.lua", &error);
	g_assert_no_error (error);
	lrg_scripting_lua_register_update_hook (lua, "update");
	for (i = 0; i < 200; i++)
	{
		lrg_scripting_lua_update (lua, 1.0f / 60.0f);
		lrg_world3d_step (world, 1.0f / 60.0f);
	}
	g_assert_true (lrg_scripting_get_global (LRG_SCRIPTING (lua), "life_done", &done, &error));
	g_assert_no_error (error);
	g_assert_true (g_value_get_boolean (&done));
	/* and it is true of the life itself */
	life = lrg_life_component_get_life (lrg_life_component_find (world));
	g_assert_cmpuint (lrg_life_find_place (life, "Table"), ==, 0);
	g_assert_true (lrg_life_read (life, lrg_life_find (life, "Tom"), &tom));
	g_assert_cmpstr (tom.routine, ==, "night-guard");
}
#endif

int
main (int   argc,
      char *argv[])
{
	g_autofree gchar *typelibs = NULL;

	/* the one of this build and not one that is installed; before any of the
	 * languages makes its repository */
	typelibs = g_canonicalize_filename (g_getenv ("LRG_TYPELIB_PATH") != NULL ? g_getenv ("LRG_TYPELIB_PATH") : "../build/release/gir", NULL);
	g_setenv ("GI_TYPELIB_PATH", typelibs, TRUE);
	g_test_init (&argc, &argv, NULL);
	start_engine ();
	g_test_add_func ("/scripting-life/shown", test_shown);
#ifdef LRG_HAS_LUAJIT
	g_test_add_func ("/scripting-life/lua", test_lua);
#endif
#if defined (LRG_HAS_PYTHON) && defined (LRG_HAS_GI)
	g_test_add_func ("/scripting-life/python", test_python);
#endif
#ifdef LRG_HAS_GJS
	g_test_add_func ("/scripting-life/javascript", test_javascript);
#endif
	return g_test_run ();
}
