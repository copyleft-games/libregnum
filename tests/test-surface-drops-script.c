/* test-surface-drops-script.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Drops on surfaces from Python and JavaScript, with a rule of the script's own:
 * tests/fixtures/drops.py and drops.js check what they do themselves.
 */

#include <glib.h>
#ifdef LRG_HAS_GJS
#include <dlfcn.h>
#endif
#include <libregnum.h>

#if defined (LRG_HAS_PYTHON) && defined (LRG_HAS_GI)
static void
test_python (void)
{
	g_autoptr(LrgScriptingPyGObject) python = lrg_scripting_pygobject_new ();
	g_autoptr(GError)                error = NULL;
	g_auto(GValue)                   done = G_VALUE_INIT;

	lrg_scripting_load_file (LRG_SCRIPTING (python), "fixtures/drops.py", &error);
	g_assert_no_error (error);
	g_assert_true (lrg_scripting_get_global (LRG_SCRIPTING (python), "drops_done", &done, &error));
	g_assert_true (g_value_get_boolean (&done));
}
#endif

#ifdef LRG_HAS_GJS
static void
test_javascript (void)
{
	g_autoptr(LrgScriptingGjs) gjs = NULL;
	g_autoptr(GError)          error = NULL;

	/* A mesh can come from a model of graylib.  That is inside of our library, but
	 * its typelib asks for its own, and gjs falls over when it is not found. */
	if (dlopen ("../deps/graylib/build/lib/libgraylib.so.0", RTLD_LAZY) == NULL)
	{
		g_test_skip ("no libgraylib.so.0");
		return;
	}
	gjs = lrg_scripting_gjs_new ();

	lrg_scripting_load_file (LRG_SCRIPTING (gjs), "fixtures/drops.js", &error);
	g_assert_no_error (error);
	lrg_scripting_load_string (LRG_SCRIPTING (gjs), "done", "if (globalThis.drops_done !== true) throw new Error ('not through');", &error);
	g_assert_no_error (error);
}
#endif

int
main (int    argc,
      char **argv)
{
	/* the typelib of this build and not one that is installed; before any of the
	 * languages makes its repository */
	g_autofree gchar *typelibs = g_canonicalize_filename (g_getenv ("LRG_TYPELIB_PATH") != NULL ? g_getenv ("LRG_TYPELIB_PATH") : "../build/release/gir", NULL);

	g_setenv ("GI_TYPELIB_PATH", typelibs, TRUE);
	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
#if defined (LRG_HAS_PYTHON) && defined (LRG_HAS_GI)
	g_test_add_func ("/surface-drops/script/python", test_python);
#endif
#ifdef LRG_HAS_GJS
	g_test_add_func ("/surface-drops/script/javascript", test_javascript);
#endif
	return g_test_run ();
}
