/* lrg-wayland.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The window's Wayland connection, from the window library raylib carries.
 */

#include "config.h"

#include <raylib.h>

#include "lrg-wayland-private.h"

#ifdef LRG_HAS_WAYLAND_INPUT

/* GLFW's own header is raylib's, not ours to include */
#define GLFW_PLATFORM_WAYLAND (0x00060003)
extern int    glfwGetPlatform          (void);
extern void * glfwGetCurrentContext    (void);
extern void * glfwGetWaylandDisplay    (void);
extern void * glfwGetWaylandWindow     (void *window);

static gboolean
on_wayland (void)
{
	return IsWindowReady () && glfwGetPlatform () == GLFW_PLATFORM_WAYLAND;
}

gpointer
_lrg_wayland_window_display (void)
{
	return on_wayland () ? glfwGetWaylandDisplay () : NULL;
}

gpointer
_lrg_wayland_window_surface (void)
{
	return on_wayland () ? glfwGetWaylandWindow (glfwGetCurrentContext ()) : NULL;
}

#endif /* LRG_HAS_WAYLAND_INPUT */
