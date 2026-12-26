/* lrg-editor-bench-work.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The job's thread has a bench of its own.  Materials are read there while the window may
 * change them, which they are made for; whoever does so makes the numbers outdated, and
 * they are dropped.  Tests a game has registered are for the main thread: the job asks for
 * them (elsewhere()), and the main thread does them one at a time, from its main loop or
 * while it waits for the job.
 */

#include "config.h"

#include <math.h>

#include "lrg-editor-bench-work-private.h"
#include "lrg-editor-job-private.h"
#include "../substance/lrg-substance-bench-private.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-private.h"

typedef enum
{
	CALL_ASKED,
	CALL_TAKEN,               /* the main thread is at it: what it points to must stay */
	CALL_DONE
} CallState;

/* A test for the main thread, on the stack of the job's. */
typedef struct
{
	LrgSubstanceBench  *bench;
	const gchar        *kind;
	LrgSubstance       *substance;
	LrgSubstanceTest   *result;
	GError            **error;
	gboolean            held;
	CallState           state;
} Call;

/* What the thread and the main thread share. */
typedef struct
{
	gatomicrefcount    refs;
	EditorBenchTask    task;
	LrgSubstanceBench *bench;
	gchar             *kind;          /* nullable */
	LrgSubstance     **substances;    /* nullable each */
	guint              n;
	gboolean           with_measured;
	GMainContext      *context;       /* of the main thread */

	/* written by the thread before @done, read by others after it */
	LrgSubstanceTest **tests;
	GError           **errors;
	GPtrArray        **measured;
	GPtrArray         *doubts;
	gchar             *report;
	gboolean           complete;

	GMutex             lock;
	GCond              cond;
	gboolean           done;
	Call              *call;          /* nullable */
} Shared;

struct _EditorBenchWork
{
	Shared              *shared;
	LrgEditorJob        *job;         /* nullable: it was done at once */
	LrgSubstanceLibrary *library;
	gulong               changed;
	gulong               pairs_changed;
	gboolean             outdated;
	gint64               begun;
};

/* ==========================================================================
 * What is shared
 * ========================================================================== */

static void
measured_free (gpointer data)
{
	EditorBenchMeasured *self = data;

	g_object_unref (self->curve);
	g_free (self);
}

static Shared *
shared_ref (Shared *self)
{
	g_atomic_ref_count_inc (&self->refs);
	return self;
}

static void
shared_unref (gpointer data)
{
	Shared *self = data;
	guint   i;

	if (!g_atomic_ref_count_dec (&self->refs))
		return;
	for (i = 0; i < self->n; i++)
	{
		g_clear_object (&self->substances[i]);
		g_clear_object (&self->tests[i]);
		g_clear_error (&self->errors[i]);
		g_clear_pointer (&self->measured[i], g_ptr_array_unref);
	}
	g_free (self->substances);
	g_free (self->tests);
	g_free (self->errors);
	g_free (self->measured);
	g_clear_pointer (&self->doubts, g_ptr_array_unref);
	g_free (self->report);
	g_free (self->kind);
	g_object_unref (self->bench);
	g_main_context_unref (self->context);
	g_mutex_clear (&self->lock);
	g_cond_clear (&self->cond);
	g_free (self);
}

/* ==========================================================================
 * Tests for the main thread
 * ========================================================================== */

/* On the main thread: does what the job asks for, if it still does. */
static void
serve (Shared *self)
{
	Call *call;

	g_mutex_lock (&self->lock);
	call = self->call;
	if (call == NULL || call->state != CALL_ASKED)
	{
		g_mutex_unlock (&self->lock);
		return;
	}
	call->state = CALL_TAKEN;
	g_mutex_unlock (&self->lock);

	call->held = _lrg_substance_bench_call (call->bench, call->kind, call->substance, call->result, call->error);

	g_mutex_lock (&self->lock);
	call->state = CALL_DONE;
	g_cond_broadcast (&self->cond);
	g_mutex_unlock (&self->lock);
}

static gboolean
on_serve (gpointer data)
{
	serve (data);
	return G_SOURCE_REMOVE;
}

/* On whichever thread cancels. */
static void
on_cancelled (GCancellable *cancellable,
              gpointer      data)
{
	Shared *self = data;

	g_mutex_lock (&self->lock);
	g_cond_broadcast (&self->cond);
	g_mutex_unlock (&self->lock);
}

/* On the job's thread (SubstanceBenchElsewhere). */
static gboolean
elsewhere (LrgSubstanceBench  *bench,
           const gchar        *kind,
           LrgSubstance       *substance,
           LrgSubstanceTest   *result,
           gpointer            user_data,
           GError            **error)
{
	Shared       *self = user_data;
	GCancellable *cancellable = _lrg_substance_bench_get_cancellable (bench);
	Call          call = { bench, kind, substance, result, error, FALSE, CALL_ASKED };
	GSource      *source;
	gulong        watch;

	g_mutex_lock (&self->lock);
	self->call = &call;
	/* one who waits for the job takes it at once, the main loop when it comes by */
	g_cond_broadcast (&self->cond);
	g_mutex_unlock (&self->lock);
	source = g_idle_source_new ();
	g_source_set_priority (source, G_PRIORITY_DEFAULT);
	g_source_set_callback (source, on_serve, shared_ref (self), shared_unref);
	g_source_attach (source, self->context);

	watch = g_cancellable_connect (cancellable, G_CALLBACK (on_cancelled), self, NULL);
	g_mutex_lock (&self->lock);
	while (call.state == CALL_TAKEN || (call.state == CALL_ASKED && !g_cancellable_is_cancelled (cancellable)))
		g_cond_wait (&self->cond, &self->lock);
	self->call = NULL;
	g_mutex_unlock (&self->lock);
	g_cancellable_disconnect (cancellable, watch);

	g_source_destroy (source);
	g_source_unref (source);
	return call.state == CALL_DONE && call.held;
}

/* ==========================================================================
 * The work itself
 * ========================================================================== */

/* the measured curves of a test, and how far off each is */
static GPtrArray *
find_measured (Shared           *self,
               LrgSubstance     *substance,
               LrgSubstanceTest *test)
{
	g_autoptr(GPtrArray) curves = lrg_substance_bench_find_curves (self->bench, self->kind, substance);
	GPtrArray           *out = g_ptr_array_new_with_free_func (measured_free);
	guint                i;

	for (i = 0; i < curves->len; i++)
	{
		EditorBenchMeasured *one = g_new0 (EditorBenchMeasured, 1);

		one->curve = g_object_ref (g_ptr_array_index (curves, i));
		one->off = lrg_substance_bench_compare (self->bench, test, one->curve);
		g_ptr_array_add (out, one);
	}
	return out;
}

/* On the job's thread, or on the main one with @job NULL. */
static void
work (Shared       *self,
      LrgEditorJob *job)
{
	guint i;

	switch (self->task)
	{
	case EDITOR_BENCH_TESTS:
		for (i = 0; i < self->n; i++)
		{
			if (job != NULL)
				lrg_editor_job_report (job, (gdouble) i / self->n, self->substances[i] != NULL ? lrg_substance_get_title (self->substances[i]) : NULL);
			if (self->substances[i] == NULL)
				g_set_error_literal (&self->errors[i], LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "this material is not there any more");
			else
				self->tests[i] = lrg_substance_bench_run (self->bench, self->kind, self->substances[i], &self->errors[i]);
			if (self->tests[i] != NULL && self->with_measured)
				self->measured[i] = find_measured (self, self->substances[i], self->tests[i]);
		}
		break;
	case EDITOR_BENCH_GUESSES:
		self->doubts = lrg_substance_bench_find_doubts (self->bench, self->substances[0], self->kind);
		self->complete = lrg_substance_bench_get_complete (self->bench);
		break;
	case EDITOR_BENCH_REPORT:
	default:
		self->report = lrg_substance_bench_report (self->bench, self->substances[0]);
		self->complete = lrg_substance_bench_get_complete (self->bench);
		/* a torso of a report is of no use to anybody */
		if (lrg_substance_bench_is_cancelled (self->bench))
			g_clear_pointer (&self->report, g_free);
		break;
	}
}

static gboolean
run (LrgEditorJob  *job,
     GCancellable  *cancellable,
     gpointer       user_data,
     GError       **error)
{
	Shared *self = user_data;

	_lrg_substance_library_tell_later (TRUE);
	lrg_substance_bench_set_cancellable (self->bench, cancellable);
	_lrg_substance_bench_set_elsewhere (self->bench, elsewhere, self);
	work (self, job);
	_lrg_substance_bench_set_elsewhere (self->bench, NULL, NULL);
	_lrg_substance_library_tell_later (FALSE);

	g_mutex_lock (&self->lock);
	self->done = TRUE;
	g_cond_broadcast (&self->cond);
	g_mutex_unlock (&self->lock);
	return !g_cancellable_set_error_if_cancelled (cancellable, error);
}

/* ==========================================================================
 * The main thread's side
 * ========================================================================== */

static void
on_materials_changed (EditorBenchWork *self)
{
	self->outdated = TRUE;
	editor_bench_work_stop (self);
}

/* "Heat and cool: Oak, Mild steel", for a list of jobs */
static gchar *
make_label (const Shared *self)
{
	const gchar *title = self->kind != NULL ? lrg_substance_test_describe_kind (self->kind, NULL) : NULL;
	GString     *text = g_string_new (self->task == EDITOR_BENCH_TESTS   ? title != NULL ? title : self->kind :
	                                  self->task == EDITOR_BENCH_GUESSES ? "Guesses that matter" : "Report");
	guint        i;

	for (i = 0; i < self->n; i++)
		if (self->substances[i] != NULL)
			g_string_append_printf (text, "%s%s", i == 0 ? ": " : ", ", lrg_substance_get_title (self->substances[i]));
	return g_string_free (text, FALSE);
}

EditorBenchWork *
editor_bench_work_start (LrgEditor            *editor,
                         LrgSubstanceBench    *bench,
                         EditorBenchTask       task,
                         const gchar          *kind,
                         LrgSubstance *const  *substances,
                         guint                 n,
                         gboolean              measured,
                         GError              **error)
{
	static const gchar *const kinds[] = { "bench.test", "bench.guesses", "bench.report" };
	g_autofree gchar         *label = NULL;
	EditorBenchWork          *self;
	Shared                   *shared;
	LrgEditorJob             *job = NULL;
	guint                     i;

	g_return_val_if_fail (n > 0 && (task == EDITOR_BENCH_TESTS ? kind != NULL : substances[0] != NULL), NULL);
	shared = g_new0 (Shared, 1);
	g_atomic_ref_count_init (&shared->refs);
	g_mutex_init (&shared->lock);
	g_cond_init (&shared->cond);
	shared->task = task;
	shared->bench = _lrg_substance_bench_copy (bench);
	shared->kind = g_strdup (kind);
	shared->n = n;
	shared->with_measured = measured;
	shared->context = g_main_context_ref_thread_default ();
	shared->substances = g_new0 (LrgSubstance *, n);
	shared->tests = g_new0 (LrgSubstanceTest *, n);
	shared->errors = g_new0 (GError *, n);
	shared->measured = g_new0 (GPtrArray *, n);
	shared->complete = TRUE;
	for (i = 0; i < n; i++)
		shared->substances[i] = substances[i] != NULL ? g_object_ref (substances[i]) : NULL;

	if (editor != NULL)
	{
		label = make_label (shared);
		job = editor_job_start_aside (editor, kinds[task], label, run, shared_ref (shared), shared_unref, error);
		if (job == NULL)
		{
			shared_unref (shared);
			return NULL;
		}
	}
	else
	{
		work (shared, NULL);
		shared->done = TRUE;
	}
	self = g_new0 (EditorBenchWork, 1);
	self->shared = shared;
	self->job = job != NULL ? g_object_ref (job) : NULL;
	self->begun = g_get_monotonic_time ();
	/* told on this thread, as all changes of materials are */
	self->library = g_object_ref (lrg_substance_library_get_default ());
	self->changed = g_signal_connect_swapped (self->library, "changed", G_CALLBACK (on_materials_changed), self);
	self->pairs_changed = g_signal_connect_swapped (self->library, "pairs-changed", G_CALLBACK (on_materials_changed), self);
	return self;
}

void
editor_bench_work_free (EditorBenchWork *self)
{
	if (self == NULL)
		return;
	editor_bench_work_stop (self);
	g_clear_signal_handler (&self->changed, self->library);
	g_clear_signal_handler (&self->pairs_changed, self->library);
	g_object_unref (self->library);
	g_clear_object (&self->job);
	shared_unref (self->shared);
	g_free (self);
}

gboolean
editor_bench_work_wait (EditorBenchWork *self,
                        gdouble          seconds)
{
	Shared      *shared = self->shared;
	const gint64 until = isinf (seconds) ? G_MAXINT64 : g_get_monotonic_time () + (gint64) (seconds * G_USEC_PER_SEC);
	gboolean     done;

	g_mutex_lock (&shared->lock);
	while (!shared->done)
	{
		if (seconds > 0.0 && shared->call != NULL && shared->call->state == CALL_ASKED)
		{
			g_mutex_unlock (&shared->lock);
			serve (shared);
			g_mutex_lock (&shared->lock);
			continue;
		}
		if (seconds <= 0.0)
			break;
		if (until == G_MAXINT64)
			g_cond_wait (&shared->cond, &shared->lock);
		else if (!g_cond_wait_until (&shared->cond, &shared->lock, until))
			break;
	}
	done = shared->done;
	g_mutex_unlock (&shared->lock);
	return done;
}

void
editor_bench_work_stop (EditorBenchWork *self)
{
	if (self->job != NULL && !editor_bench_work_wait (self, 0.0))
		g_cancellable_cancel (lrg_editor_job_get_cancellable (self->job));
}

gboolean
editor_bench_work_is_outdated (EditorBenchWork *self)
{
	return self->outdated;
}

gdouble
editor_bench_work_get_age (EditorBenchWork *self)
{
	return (gdouble) (g_get_monotonic_time () - self->begun) / G_USEC_PER_SEC;
}

LrgSubstanceTest *
editor_bench_work_get_test (EditorBenchWork  *self,
                            guint             index,
                            const GError    **out_error)
{
	g_return_val_if_fail (index < self->shared->n, NULL);
	if (out_error != NULL)
		*out_error = self->shared->errors[index];
	return self->shared->tests[index];
}

GPtrArray *
editor_bench_work_get_measured (EditorBenchWork *self,
                                guint            index)
{
	g_return_val_if_fail (index < self->shared->n, NULL);
	return self->shared->measured[index];
}

GPtrArray *
editor_bench_work_get_doubts (EditorBenchWork *self,
                              gboolean        *out_complete)
{
	*out_complete = self->shared->complete;
	return self->shared->doubts;
}

const gchar *
editor_bench_work_get_report (EditorBenchWork *self)
{
	return self->shared->report;
}
