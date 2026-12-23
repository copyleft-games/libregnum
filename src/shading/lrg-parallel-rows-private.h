/* lrg-parallel-rows-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Runs a function for every row of an image (or block of an array) on
 * several threads.  Not installed, not introspected.  The rows are handed
 * out through one atomic counter, so the function must only write to its
 * own row; the result then does not depend on the number of threads.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef void (*LrgParallelRowFunc) (guint    row,
                                    gpointer user_data);

typedef struct
{
	LrgParallelRowFunc func;
	gpointer           user_data;
	guint              n_rows;
	gint               next;
} LrgParallelRows;

static inline gpointer
lrg_parallel_rows_worker (gpointer data)
{
	LrgParallelRows *job = (LrgParallelRows *) data;

	for (;;)
	{
		gint row = g_atomic_int_add (&job->next, 1);

		if (row < 0 || (guint) row >= job->n_rows)
			break;
		job->func ((guint) row, job->user_data);
	}
	return NULL;
}

/* returns when every row is done; the caller's thread works too */
static inline void
lrg_parallel_rows (guint              n_rows,
                   LrgParallelRowFunc func,
                   gpointer           user_data)
{
	LrgParallelRows job;
	GThread *threads[32];
	guint n = MIN (g_get_num_processors (), n_rows);
	guint started = 0;
	guint i;

	job.func = func;
	job.user_data = user_data;
	job.n_rows = n_rows;
	job.next = 0;
	n = MIN (n, G_N_ELEMENTS (threads) + 1u);
	for (i = 1; i < n; i++)
	{
		/* no thread to be had: the rows are still all done, more slowly */
		threads[started] = g_thread_try_new ("lrg-rows", lrg_parallel_rows_worker, &job, NULL);
		if (threads[started] == NULL)
			break;
		started++;
	}
	lrg_parallel_rows_worker (&job);
	for (i = 0; i < started; i++)
		g_thread_join (threads[i]);
}

G_END_DECLS
