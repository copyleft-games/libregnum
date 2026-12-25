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
 *   X11 only                  with WAYLAND_DISPLAY unset, libwayland still
 *                             tries $XDG_RUNTIME_DIR/wayland-0, which is
 *                             the same desktop.  GLFW is told to use X11,
 *                             so a test that forgets to look at DISPLAY
 *                             gets no window instead of one over there.
 *   LRG_ASSET_CACHE=off       unless it is set already, as xrun.sh does:
 *                             no test reads or writes the user's cache.
 *
 * A test that must really spawn a program (test-editor-tools, which spawns
 * `true`) unsets the variable around that one call.
 */

#include <glib.h>

/* Read by test-editor-tools to prove the guard is linked in. */
const gchar lrg_test_guard_marker[] = "lrg-test-guard";

/*
 * GLFW is inside libregnum.  Weak: a test that links no libregnum has no
 * window to open either.  macOS has no X11, and no Wayland to be kept off.
 */
#if defined (G_OS_UNIX) && !defined (__APPLE__)
#define GUARD_GLFW_PLATFORM     (0x00050003)
#define GUARD_GLFW_PLATFORM_X11 (0x00060004)
extern void glfwInitHint (int hint, int value) __attribute__ ((weak));
#endif

static void lrg_test_guard_init (void) __attribute__ ((constructor));

/*
 * lrg_test_guard_init:
 *
 * Runs before main(). Sets LRG_EXTERNAL_EDITOR=none, overwriting any value
 * from the caller's environment: a test never opens a real editor. Takes a
 * live session's displays away, and the user's asset cache. The hint for GLFW
 * is kept until the window is made, whichever test makes it.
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
#ifdef GUARD_GLFW_PLATFORM
	if (glfwInitHint != NULL)
		glfwInitHint (GUARD_GLFW_PLATFORM, GUARD_GLFW_PLATFORM_X11);
#endif
	g_setenv ("LRG_ASSET_CACHE", "off", FALSE);
}
