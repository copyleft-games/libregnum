/* lrg-test-guard.c - Keep every test binary off the desktop
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * tests/Makefile links this object into every test binary. Its constructor
 * runs before main(), so no test has to remember to set anything itself,
 * and a test binary run by hand (outside `make run`) is covered too.
 *
 * What it does:
 *   LRG_EXTERNAL_EDITOR=none  lrg_external_editor_open() starts nothing,
 *                             so no test opens $VISUAL (an Emacs frame)
 *                             or the desktop default application.
 *   no DISPLAY on a session   WAYLAND_DISPLAY means somebody's desktop:
 *                             both are unset, and what needs a window
 *                             skips.  build-aux/xrun.sh gives tests an X
 *                             server of their own, without that variable.
 *   LRG_ASSET_CACHE=off       unless it is set already, as xrun.sh does:
 *                             no test reads or writes the user's cache.
 *
 * A test that must really spawn a program (test-editor-tools, which spawns
 * `true`) unsets the variable around that one call.
 */

#include <glib.h>

/* Read by test-editor-tools to prove the guard is linked in. */
const gchar lrg_test_guard_marker[] = "lrg-test-guard";

static void lrg_test_guard_init (void) __attribute__ ((constructor));

/*
 * lrg_test_guard_init:
 *
 * Runs before main(). Sets LRG_EXTERNAL_EDITOR=none, overwriting any value
 * from the caller's environment: a test never opens a real editor. Takes a
 * live session's displays away, and the user's asset cache.
 */
static void
lrg_test_guard_init (void)
{
	const gchar *wayland = g_getenv ("WAYLAND_DISPLAY");

	g_setenv ("LRG_EXTERNAL_EDITOR", "none", TRUE);
	if (wayland != NULL && *wayland != '\0')
	{
		g_unsetenv ("WAYLAND_DISPLAY");
		g_unsetenv ("DISPLAY");
	}
	g_setenv ("LRG_ASSET_CACHE", "off", FALSE);
}
