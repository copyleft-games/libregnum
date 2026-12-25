/* lrg-gpu-thread.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Which threads may use the GPU, and what they draw in; see the header.
 */

#include "config.h"

#include <raylib.h>

#define LRG_GPU_THREAD_IMPLEMENTATION
#include "lrg-gpu-thread-private.h"

#ifdef LRG_PLATFORM_ANDROID
#include <EGL/egl.h>
#else
/* linked into libregnum through raylib's desktop platform */
typedef struct GLFWwindow GLFWwindow;
GLFWwindow * glfwGetCurrentContext    (void);
void *       glfwGetWindowUserPointer (GLFWwindow *window);
void         glfwSetWindowUserPointer (GLFWwindow *window,
                                       void       *pointer);
#endif

static GPrivate forbidden;

void
_lrg_gpu_forbid_thread (void)
{
	g_private_set (&forbidden, GINT_TO_POINTER (1));
}

gboolean
_lrg_gpu_ready (void)
{
	return g_private_get (&forbidden) == NULL && IsWindowReady ();
}

#ifdef LRG_PLATFORM_ANDROID
gconstpointer
_lrg_gpu_window_context (void)
{
	return _lrg_gpu_ready () ? (gconstpointer) eglGetCurrentContext () : NULL;
}
#else
gconstpointer
_lrg_gpu_window_context (void)
{
	/* A window's address will not do: the next one often gets the same.  So
	 * each carries a mark, and marks are never freed, for as long as one is
	 * there no other has its address.  A few bytes for each window. */
	static GMutex  lock;
	static GSList *marks = NULL;
	GLFWwindow    *window;
	gpointer       mark;

	if (!_lrg_gpu_ready ())
		return NULL;
	window = glfwGetCurrentContext ();
	if (window == NULL)
		/* raylib without GLFW: there is one window, and it stays */
		return &lock;
	mark = glfwGetWindowUserPointer (window);
	/* a program that keeps something of its own there is left alone */
	if (mark == NULL)
	{
		mark = g_new0 (guint64, 1);
		g_mutex_lock (&lock);
		marks = g_slist_prepend (marks, mark);
		g_mutex_unlock (&lock);
		glfwSetWindowUserPointer (window, mark);
	}
	return mark;
}
#endif
