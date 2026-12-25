/* lrg-worker-team-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A team of threads for loops that are run thousands of times a second:
 * the threads stay, and wait a moment on the processor before they sleep.
 * _lrg_parallel_for() starts its threads anew each time, which is right for
 * work that takes longer than that.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef struct _LrgWorkerTeam LrgWorkerTeam;

/* Works on [first, last); @worker numbers the thread, 0 is the caller. */
typedef void (*LrgWorkerFunc) (guint    first,
                               guint    last,
                               guint    worker,
                               gpointer user_data);

/* @n_threads counts the caller; 0: as many as there are processors, at most
 * 16. */
G_GNUC_INTERNAL LrgWorkerTeam * _lrg_worker_team_new    (guint          n_threads);
G_GNUC_INTERNAL void            _lrg_worker_team_free   (LrgWorkerTeam *team);
G_GNUC_INTERNAL guint           _lrg_worker_team_get_n  (LrgWorkerTeam *team);

/* Runs @func over [0, n) in pieces of @grain and returns when all is done.
 * One thread at a time may call it. */
G_GNUC_INTERNAL void            _lrg_worker_team_run    (LrgWorkerTeam *team,
                                                         guint          n,
                                                         guint          grain,
                                                         LrgWorkerFunc  func,
                                                         gpointer       user_data);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgWorkerTeam, _lrg_worker_team_free)

G_END_DECLS
