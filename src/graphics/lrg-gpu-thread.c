/* lrg-gpu-thread.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Which threads may use the GPU; see the header.
 */

#include "config.h"

#include <raylib.h>

#define LRG_GPU_THREAD_IMPLEMENTATION
#include "lrg-gpu-thread-private.h"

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
