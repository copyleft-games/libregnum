/* lrg-window-frame.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * On Wayland a compositor may leave the frame of a window to the program
 * (GNOME does).  GLFW then draws a bare grey box, or hands over to
 * libdecor, whose usual plugin loads GTK 3 into the process.  A program
 * that would rather draw a title bar of its own opens an undecorated
 * window, and needs what only the compositor can do for it: moving and
 * resizing by the pointer, and the window's menu.
 *
 * GLFW has no call for these.  Its own fallback frame makes the requests,
 * so what they need is in its window: this file reads it there (and
 * nothing else does).  It is the header that raylib was built with, and
 * what it says is compared with GLFW's public functions first.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_UI

#include <glib.h>

#include "lrg-window-frame.h"
#include "lrg-wayland-private.h"

#ifdef LRG_HAS_WAYLAND_INPUT

/* as raylib is built (its Makefile): the layout of the library's structures
 * depends on both */
#define _GLFW_WAYLAND
#define _GLFW_X11
#include "internal.h"
#include "xdg-shell-client-protocol.h"

/* The window, when it is a Wayland one; NULL otherwise */
static _GLFWwindow *
any_wayland_window (void)
{
	_GLFWwindow *window;

	if (glfwGetPlatform () != GLFW_PLATFORM_WAYLAND)
		return NULL;
	window = (_GLFWwindow *) glfwGetCurrentContext ();
	if (window == NULL || _glfw.wl.display != glfwGetWaylandDisplay () ||
	    window->wl.surface != glfwGetWaylandWindow ((GLFWwindow *) window))
		return NULL;
	return window;
}

/* The same when it has a role that GLFW gave it itself, and not libdecor,
 * which keeps the role to itself */
static _GLFWwindow *
wayland_window (void)
{
	_GLFWwindow *window = any_wayland_window ();

	return window != NULL && window->wl.xdg.toplevel != NULL && _glfw.wl.seat != NULL ? window : NULL;
}

/* From here on the compositor has the pointer: the button is let go there,
 * and nobody would hear of it here. */
static void
let_go (_GLFWwindow *window)
{
	gint button;

	for (button = GLFW_MOUSE_BUTTON_LEFT; button <= GLFW_MOUSE_BUTTON_MIDDLE; button++)
		if (window->mouseButtons[button] == GLFW_PRESS)
			_glfwInputMouseClick (window, button, GLFW_RELEASE, 0);
}

const gchar *
_lrg_wayland_own_text (void)
{
	return wayland_window () != NULL && _glfw.wl.selectionSource != NULL ? _glfw.wl.clipboardString : NULL;
}

#endif /* LRG_HAS_WAYLAND_INPUT */

/**
 * lrg_window_frame_is_ours:
 *
 * Whether the window has no frame unless the program draws one: a Wayland
 * compositor that leaves it to the programs. Everywhere else (X11, Windows,
 * macOS, and compositors that draw frames) the window should stay decorated.
 * Known once there is a window, and while it is not hidden.
 *
 * A program that draws its own opens the window with `FLAG_WINDOW_UNDECORATED`
 * and, when this says %FALSE, clears that flag again.
 *
 * Returns: %TRUE when nobody else draws a frame
 *
 * Since: 0.37.1
 */
gboolean
lrg_window_frame_is_ours (void)
{
#ifdef LRG_HAS_WAYLAND_INPUT
	return wayland_window () != NULL && _glfw.wl.decorationManager == NULL;
#else
	return FALSE;
#endif
}

/**
 * lrg_window_frame_start_move:
 *
 * Lets the pointer carry the window, from a press of the left button until
 * it is let go. Call it while the button is down, on Wayland. The window
 * hears no more of that button: it counts as released at once.
 *
 * Returns: %TRUE when the compositor was asked
 *
 * Since: 0.37.1
 */
gboolean
lrg_window_frame_start_move (void)
{
#ifdef LRG_HAS_WAYLAND_INPUT
	_GLFWwindow *window = wayland_window ();

	if (window == NULL || window->mouseButtons[GLFW_MOUSE_BUTTON_LEFT] != GLFW_PRESS)
		return FALSE;
	xdg_toplevel_move (window->wl.xdg.toplevel, _glfw.wl.seat, _glfw.wl.serial);
	let_go (window);
	return TRUE;
#else
	return FALSE;
#endif
}

/**
 * lrg_window_frame_start_resize:
 * @edges: the edge, or the two edges of a corner, that go with the pointer
 *
 * As lrg_window_frame_start_move(), for the size.
 *
 * Returns: %TRUE when the compositor was asked
 *
 * Since: 0.37.1
 */
gboolean
lrg_window_frame_start_resize (LrgWindowEdges edges)
{
#ifdef LRG_HAS_WAYLAND_INPUT
	_GLFWwindow *window = wayland_window ();
	const guint  both_v = LRG_WINDOW_EDGE_TOP | LRG_WINDOW_EDGE_BOTTOM;
	const guint  both_h = LRG_WINDOW_EDGE_LEFT | LRG_WINDOW_EDGE_RIGHT;

	/* anything else is a protocol error, which ends the program */
	if (edges == LRG_WINDOW_EDGE_NONE || (edges & ~(both_v | both_h)) != 0 ||
	    (edges & both_v) == both_v || (edges & both_h) == both_h)
		return FALSE;
	if (window == NULL || !window->resizable || window->mouseButtons[GLFW_MOUSE_BUTTON_LEFT] != GLFW_PRESS)
		return FALSE;
	/* the values are the protocol's */
	xdg_toplevel_resize (window->wl.xdg.toplevel, _glfw.wl.seat, _glfw.wl.serial, (guint32) edges);
	let_go (window);
	return TRUE;
#else
	(void) edges;
	return FALSE;
#endif
}

/**
 * lrg_window_frame_show_menu:
 * @x: where, in the window's screen coordinates
 * @y: where, in the window's screen coordinates
 *
 * Shows the desktop's menu for the window (minimize, always on top, another
 * workspace). Call it while a mouse button is down, on Wayland.
 *
 * Returns: %TRUE when the compositor was asked
 *
 * Since: 0.37.1
 */
gboolean
lrg_window_frame_show_menu (gint x,
                            gint y)
{
#ifdef LRG_HAS_WAYLAND_INPUT
	_GLFWwindow *window = wayland_window ();

	if (window == NULL)
		return FALSE;
	xdg_toplevel_show_window_menu (window->wl.xdg.toplevel, _glfw.wl.seat, _glfw.wl.serial, x, y);
	let_go (window);
	return TRUE;
#else
	(void) x;
	(void) y;
	return FALSE;
#endif
}

/**
 * lrg_window_frame_set_app_id:
 * @app_id: the program's id: the name of its desktop entry without
 *   ".desktop", such as "org.example.Game"
 *
 * Says which program the window belongs to, so that the desktop shows it with
 * that program's name and icon, on Wayland. Call it once there is a window;
 * the window keeps it when it is hidden and shown again. raylib has no way to
 * say it, and without it a desktop knows the window by its title only.
 *
 * On X11 the window's class is the title it was opened with: name that in
 * the entry's StartupWMClass.
 *
 * Returns: %TRUE when the compositor was told
 *
 * Since: 0.37.3
 */
gboolean
lrg_window_frame_set_app_id (const gchar *app_id)
{
	g_return_val_if_fail (app_id != NULL && app_id[0] != '\0', FALSE);
	g_return_val_if_fail (g_utf8_validate (app_id, -1, NULL), FALSE);

#ifdef LRG_HAS_WAYLAND_INPUT
	{
		_GLFWwindow *window = any_wayland_window ();
		char        *copy;

		if (window == NULL || (window->wl.xdg.toplevel == NULL && window->wl.libdecor.frame == NULL))
			return FALSE;
		/* the window library says it again whenever it makes the window's
		 * role anew, and frees it with the window */
		copy = _glfw_strdup (app_id);
		if (copy == NULL)
			return FALSE;
		_glfw_free (window->wl.appId);
		window->wl.appId = copy;
		/* where libdecor draws the frame, it has the window's role */
		if (window->wl.libdecor.frame != NULL)
			libdecor_frame_set_app_id (window->wl.libdecor.frame, app_id);
		else
			xdg_toplevel_set_app_id (window->wl.xdg.toplevel, app_id);
		return TRUE;
	}
#else
	return FALSE;
#endif
}
