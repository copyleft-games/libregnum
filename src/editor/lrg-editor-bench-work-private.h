/* lrg-editor-bench-work-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the test bench works out beside the window: tests, the search for guesses that
 * matter, and the report, each as a job of the editor (lrg-editor-job.h) that the panel
 * and the substance.* methods wait for without standing still.
 */

#pragma once

#include "lrg-editor.h"
#include "lrg-editor-job.h"
#include "../substance/lrg-substance-bench.h"

G_BEGIN_DECLS

typedef enum
{
	EDITOR_BENCH_TESTS,       /* one test of some materials */
	EDITOR_BENCH_GUESSES,     /* lrg_substance_bench_find_doubts() */
	EDITOR_BENCH_REPORT       /* lrg_substance_bench_report() */
} EditorBenchTask;

/* Belongs to the main thread; freed at any time, whether it is done or not. */
typedef struct _EditorBenchWork EditorBenchWork;

/* A measured curve that is told of beside a test. */
typedef struct
{
	LrgMeasuredCurve *curve;
	gdouble           off;    /* NaN: it cannot be compared */
} EditorBenchMeasured;

/* Starts: @bench is copied, so its options may change afterwards.  @kind: the test, for
 * guesses and a report nullable for all.  @substances: @n of them, one but for tests; NULL
 * stands for one that has gone.  @measured: tests are held against what was measured, too.
 * @editor: nullable, then all is done before this returns.  NULL with @error when too much
 * is under way already; it may be tried again a moment later. */
G_GNUC_INTERNAL
EditorBenchWork * editor_bench_work_start (LrgEditor            *editor,
                                           LrgSubstanceBench    *bench,
                                           EditorBenchTask       task,
                                           const gchar          *kind,
                                           LrgSubstance *const  *substances,
                                           guint                 n,
                                           gboolean              measured,
                                           GError              **error);
/* Cancels it if it is not done, and forgets what it would have said. */
G_GNUC_INTERNAL
void editor_bench_work_free (EditorBenchWork *self);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (EditorBenchWork, editor_bench_work_free)

/* Waits up to @seconds (0: only looks; INFINITY), and does meanwhile what the tests of a
 * game need the main thread for.  Returns whether it is done, or was stopped. */
G_GNUC_INTERNAL
gboolean editor_bench_work_wait (EditorBenchWork *self,
                                 gdouble          seconds);
/* It ends as soon as it notices; what a search has found by then is kept. */
G_GNUC_INTERNAL
void editor_bench_work_stop (EditorBenchWork *self);
/* A material has changed since it began: the numbers are of no use, or a mixture.  It was
 * cancelled then, and is to be started anew. */
G_GNUC_INTERNAL
gboolean editor_bench_work_is_outdated (EditorBenchWork *self);
/* s since it began */
G_GNUC_INTERNAL
gdouble editor_bench_work_get_age (EditorBenchWork *self);

/* ---- once it is done ---- */

/* borrowed; NULL with @out_error (borrowed): why there is none */
G_GNUC_INTERNAL
LrgSubstanceTest * editor_bench_work_get_test (EditorBenchWork  *self,
                                               guint             index,
                                               const GError    **out_error);
/* EditorBenchMeasured; borrowed, nullable */
G_GNUC_INTERNAL
GPtrArray * editor_bench_work_get_measured (EditorBenchWork *self,
                                            guint            index);
/* LrgSubstanceDoubt; borrowed.  @out_complete: FALSE when the search was stopped or ran
 * out of time. */
G_GNUC_INTERNAL
GPtrArray * editor_bench_work_get_doubts (EditorBenchWork *self,
                                          gboolean        *out_complete);
/* borrowed; NULL when it was stopped */
G_GNUC_INTERNAL
const gchar * editor_bench_work_get_report (EditorBenchWork *self);

G_END_DECLS
