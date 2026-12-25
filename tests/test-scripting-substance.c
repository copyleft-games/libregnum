/* test-scripting-substance.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Laws of joints and changes that a script adds: tests/fixtures/substance.py, which
 * docs/modules/substance/extend.org shows.
 */

#include <libregnum.h>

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
	g_assert_true (g_value_get_boolean (&done));
}
#endif

/* What the page shows is part of the script that runs here. */
static void
test_shown (void)
{
	g_autofree gchar *page = NULL;
	g_autofree gchar *script = NULL;
	const gchar      *at;
	guint             n = 0;

	g_assert_true (g_file_get_contents ("../docs/modules/substance/extend.org", &page, NULL, NULL));
	g_assert_true (g_file_get_contents ("fixtures/substance.py", &script, NULL, NULL));
	for (at = page; (at = strstr (at, "#+begin_src python\n")) != NULL; n++)
	{
		const gchar      *from = at + strlen ("#+begin_src python\n");
		const gchar      *to = strstr (from, "#+end_src");
		g_autofree gchar *block = NULL;

		g_assert_nonnull (to);
		block = g_strndup (from, (gsize) (to - from));
		if (strstr (script, block) == NULL)
			g_error ("this is not in substance.py:\n%s", block);
		at = to;
	}
	g_assert_cmpuint (n, >, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
#if defined (LRG_HAS_PYTHON) && defined (LRG_HAS_GI)
	g_test_add_func ("/scripting/substance/python", test_python);
#endif
	g_test_add_func ("/scripting/substance/shown", test_shown);
	return g_test_run ();
}
