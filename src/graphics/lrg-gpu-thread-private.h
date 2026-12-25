/* lrg-gpu-thread-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Whether the calling thread may use the GPU.  An open window says nothing
 * about that: its GL context belongs to one thread.  Editor jobs work on
 * worlds and materials of their own on other threads while the editor's
 * window is open, and there everything must act as it does without a window.
 *
 * Include it after <raylib.h>: from then on IsWindowReady() is also false on
 * a thread that called _lrg_gpu_forbid_thread().
 *
 * And which GL context that is.  Names of textures and buffers start again
 * from 1 in the next window, so whoever keeps some past the end of theirs
 * would delete or bind what belongs to others.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* This thread never uses the GPU. */
G_GNUC_INTERNAL void     _lrg_gpu_forbid_thread (void);

/* A window is open and this thread was not excluded. */
G_GNUC_INTERNAL gboolean _lrg_gpu_ready         (void);

/* What the current window's GL context is known by: never the same for two
 * windows, also not one after the other; NULL on a thread that has none.
 * Cheap enough to ask before every call. */
G_GNUC_INTERNAL gconstpointer _lrg_gpu_window_context (void);

#ifndef LRG_GPU_THREAD_IMPLEMENTATION
#define IsWindowReady() _lrg_gpu_ready ()
#endif

G_END_DECLS
