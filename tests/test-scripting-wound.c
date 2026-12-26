/* test-scripting-wound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Wounds from a script: tests/fixtures/wound.py checks what it does itself.
 */

#include <glib.h>
#include <libregnum.h>

#if defined (LRG_HAS_PYTHON) && defined (LRG_HAS_GI)
static void
test_python (void)
{
	g_autoptr(LrgScriptingPyGObject) python = lrg_scripting_pygobject_new ();
	g_autoptr(GError)                error = NULL;
	g_auto(GValue)                   done = G_VALUE_INIT;

	lrg_scripting_load_file (LRG_SCRIPTING (python), "fixtures/wound.py", &error);
	g_assert_no_error (error);
	g_assert_true (lrg_scripting_get_global (LRG_SCRIPTING (python), "wound_done", &done, &error));
	g_assert_true (g_value_get_boolean (&done));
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
	g_test_add_func ("/scripting/wound/python", test_python);
#endif
	return g_test_run ();
}
