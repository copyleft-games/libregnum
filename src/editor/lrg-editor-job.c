/* lrg-editor-job.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorJob: numbered, cancellable background work of an editor.
 *
 * The jobs of an editor hang on it as object data, so that the panels, the
 * IPC server and a headless editor see the same list.  What a worker thread
 * writes (progress, stage, result, preview) is behind the job's lock; the
 * state changes on the main context only.
 */

#include "config.h"

#include <math.h>

#include "lrg-editor-job.h"
#include "lrg-editor.h"
#include "lrg-editor-job-private.h"
#include "../graphics/lrg-gpu-thread-private.h"

#define JOBS_KEY      "lrg-editor-jobs"
#define KEEP_FINISHED (32)
/* how long closing an editor waits for a cancelled job */
#define JOIN_SECONDS  (20)

struct _LrgEditorJob
{
	GObject            parent_instance;

	guint              id;
	gchar             *kind;
	gchar             *label;
	LrgEditorJobState  state;
	gchar             *error;
	GCancellable      *cancellable;
	gint64             started;
	gint64             ended;
	gboolean           aside;        /* editor_job_start_aside() */

	/* threaded jobs */
	LrgEditorJobFunc   func;
	gpointer           data;
	GDestroyNotify     destroy;
	GMainContext      *context;
	GError            *thread_error;

	/* behind the lock */
	GMutex             lock;
	GCond              cond;
	gboolean           thread_live;
	gdouble            progress;
	gchar             *stage;
	JsonNode          *result;
	GrlImage          *preview;
	guint              preview_serial;
};

G_DEFINE_FINAL_TYPE (LrgEditorJob, lrg_editor_job, G_TYPE_OBJECT)

enum
{
	SIGNAL_FINISHED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

typedef struct
{
	GPtrArray *jobs;
	guint      next_id;
} JobSet;

GType
lrg_editor_job_state_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_EDITOR_JOB_RUNNING, "LRG_EDITOR_JOB_RUNNING", "running" },
		{ LRG_EDITOR_JOB_DONE, "LRG_EDITOR_JOB_DONE", "done" },
		{ LRG_EDITOR_JOB_FAILED, "LRG_EDITOR_JOB_FAILED", "failed" },
		{ LRG_EDITOR_JOB_CANCELLED, "LRG_EDITOR_JOB_CANCELLED", "cancelled" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgEditorJobState"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * The jobs of an editor
 * ========================================================================== */

/* Nothing may still use the engine when the editor (and with it often the
 * process) goes: cancel everything, then wait for the threads. */
static void
job_set_free (gpointer data)
{
	JobSet *set = data;
	gint64  deadline = g_get_monotonic_time () + JOIN_SECONDS * G_USEC_PER_SEC;
	guint   i;

	for (i = 0; i < set->jobs->len; i++)
		g_cancellable_cancel (((LrgEditorJob *) g_ptr_array_index (set->jobs, i))->cancellable);
	for (i = 0; i < set->jobs->len; i++)
	{
		LrgEditorJob *job = g_ptr_array_index (set->jobs, i);

		g_mutex_lock (&job->lock);
		while (job->thread_live && g_cond_wait_until (&job->cond, &job->lock, deadline))
			;
		g_mutex_unlock (&job->lock);
	}
	g_ptr_array_unref (set->jobs);
	g_free (set);
}

static JobSet *
job_set (LrgEditor *editor)
{
	JobSet *set = g_object_get_data (G_OBJECT (editor), JOBS_KEY);

	if (set == NULL)
	{
		set = g_new0 (JobSet, 1);
		set->jobs = g_ptr_array_new_with_free_func (g_object_unref);
		set->next_id = 1;
		g_object_set_data_full (G_OBJECT (editor), JOBS_KEY, set, job_set_free);
	}
	return set;
}

/* Jobs aside that have ended are nobody's business any more. */
static void
forget_aside (JobSet *set)
{
	guint i;

	for (i = set->jobs->len; i > 0; i--)
	{
		LrgEditorJob *job = g_ptr_array_index (set->jobs, i - 1);

		if (job->aside && job->state != LRG_EDITOR_JOB_RUNNING)
			g_ptr_array_remove_index (set->jobs, i - 1);
	}
}

void
lrg_editor_job_abandon_all (LrgEditor *editor)
{
	JobSet *set;
	guint   i;

	g_return_if_fail (LRG_IS_EDITOR (editor));

	/* a thread has a reference on its job, and so has the source that
	 * finishes it */
	set = g_object_steal_data (G_OBJECT (editor), JOBS_KEY);
	if (set == NULL)
		return;
	for (i = 0; i < set->jobs->len; i++)
		g_cancellable_cancel (((LrgEditorJob *) g_ptr_array_index (set->jobs, i))->cancellable);
	g_ptr_array_unref (set->jobs);
	g_free (set);
}

static LrgEditorJob *
begin (LrgEditor    *editor,
       const gchar  *kind,
       const gchar  *label,
       gboolean      aside,
       GError      **error)
{
	JobSet       *set = job_set (editor);
	LrgEditorJob *job;
	guint         running = 0;
	guint         finished = 0;
	guint         i;

	forget_aside (set);
	for (i = 0; i < set->jobs->len; i++)
	{
		const LrgEditorJob *other = g_ptr_array_index (set->jobs, i);

		if (other->aside != aside)
			continue;
		if (other->state == LRG_EDITOR_JOB_RUNNING)
			running++;
		else
			finished++;
	}
	if (running >= (aside ? EDITOR_JOB_MAX_ASIDE : LRG_EDITOR_JOB_MAX_RUNNING))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_BUSY, "%u jobs are running: wait for one or cancel it", running);
		return NULL;
	}
	for (i = 0; i < set->jobs->len && finished >= KEEP_FINISHED;)
	{
		if (((LrgEditorJob *) g_ptr_array_index (set->jobs, i))->state == LRG_EDITOR_JOB_RUNNING)
		{
			i++;
			continue;
		}
		g_ptr_array_remove_index (set->jobs, i);
		finished--;
	}

	job = g_object_new (LRG_TYPE_EDITOR_JOB, NULL);
	job->id = set->next_id++;
	job->kind = g_strdup (kind);
	job->label = g_strdup (label != NULL ? label : kind);
	job->aside = aside;
	g_ptr_array_add (set->jobs, job);
	return job;
}

LrgEditorJob *
lrg_editor_job_begin (LrgEditor    *editor,
                      const gchar  *kind,
                      const gchar  *label,
                      GError      **error)
{
	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (kind != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return begin (editor, kind, label, FALSE, error);
}

GList *
lrg_editor_job_list (LrgEditor *editor)
{
	JobSet *set;
	GList  *out = NULL;
	guint   i;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);

	set = job_set (editor);
	forget_aside (set);
	for (i = set->jobs->len; i > 0; i--)
		out = g_list_prepend (out, g_ptr_array_index (set->jobs, i - 1));
	return out;
}

LrgEditorJob *
lrg_editor_job_find (LrgEditor *editor,
                     guint      id)
{
	JobSet *set;
	guint   i;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);

	set = job_set (editor);
	forget_aside (set);
	if (id == 0)
	{
		for (i = set->jobs->len; i > 0; i--)
			if (!((LrgEditorJob *) g_ptr_array_index (set->jobs, i - 1))->aside)
				return g_ptr_array_index (set->jobs, i - 1);
		return set->jobs->len > 0 ? g_ptr_array_index (set->jobs, set->jobs->len - 1) : NULL;
	}
	for (i = 0; i < set->jobs->len; i++)
	{
		LrgEditorJob *job = g_ptr_array_index (set->jobs, i);

		if (job->id == id)
			return job;
	}
	return NULL;
}

LrgEditorJob *
lrg_editor_job_find_running (LrgEditor   *editor,
                             const gchar *prefix)
{
	JobSet *set;
	guint   i;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (prefix != NULL, NULL);

	set = job_set (editor);
	for (i = 0; i < set->jobs->len; i++)
	{
		LrgEditorJob *job = g_ptr_array_index (set->jobs, i);

		if (job->state == LRG_EDITOR_JOB_RUNNING && g_str_has_prefix (job->kind, prefix))
			return job;
	}
	return NULL;
}

/* ==========================================================================
 * Running
 * ========================================================================== */

void
lrg_editor_job_finish (LrgEditorJob *self,
                       const GError *error)
{
	g_return_if_fail (LRG_IS_EDITOR_JOB (self));
	g_return_if_fail (self->state == LRG_EDITOR_JOB_RUNNING);

	self->ended = g_get_monotonic_time ();
	if (error == NULL)
	{
		lrg_editor_job_report (self, 1.0, NULL);
		self->state = LRG_EDITOR_JOB_DONE;
	}
	else if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		self->state = LRG_EDITOR_JOB_CANCELLED;
	else
	{
		self->state = LRG_EDITOR_JOB_FAILED;
		self->error = g_strdup (error->message);
	}
	g_object_ref (self);
	g_signal_emit (self, signals[SIGNAL_FINISHED], 0);
	g_object_unref (self);
}

/* Back on the main context.  The editor may be gone by now; then nobody
 * else holds the job and finishing it is harmless. */
static gboolean
on_thread_done (gpointer data)
{
	LrgEditorJob *self = data;

	if (self->destroy != NULL)
		self->destroy (g_steal_pointer (&self->data));
	self->destroy = NULL;
	lrg_editor_job_finish (self, self->thread_error);
	return G_SOURCE_REMOVE;
}

static gpointer
job_thread (gpointer data)
{
	LrgEditorJob *self = data;
	GSource      *source;

	/* the editor's window belongs to the main thread */
	_lrg_gpu_forbid_thread ();
	if ((self->aside || !g_cancellable_set_error_if_cancelled (self->cancellable, &self->thread_error)) &&
	    !self->func (self, self->cancellable, self->data, &self->thread_error) && self->thread_error == NULL)
		g_set_error (&self->thread_error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s failed", self->label);

	source = g_idle_source_new ();
	g_source_set_callback (source, on_thread_done, g_object_ref (self), g_object_unref);
	g_source_attach (source, self->context);
	g_source_unref (source);

	g_mutex_lock (&self->lock);
	self->thread_live = FALSE;
	g_cond_broadcast (&self->cond);
	g_mutex_unlock (&self->lock);
	g_object_unref (self);
	return NULL;
}

static LrgEditorJob *
start (LrgEditor         *editor,
       const gchar       *kind,
       const gchar       *label,
       gboolean           aside,
       LrgEditorJobFunc   func,
       gpointer           user_data,
       GDestroyNotify     destroy,
       GError           **error)
{
	LrgEditorJob *job;
	GThread      *thread;

	job = begin (editor, kind, label, aside, error);
	if (job == NULL)
	{
		if (destroy != NULL)
			destroy (user_data);
		return NULL;
	}
	job->func = func;
	job->data = user_data;
	job->destroy = destroy;
	job->context = g_main_context_ref_thread_default ();
	job->thread_live = TRUE;
	thread = g_thread_new ("lrg-editor-job", job_thread, g_object_ref (job));
	g_thread_unref (thread);
	return job;
}

LrgEditorJob *
lrg_editor_job_start (LrgEditor         *editor,
                      const gchar       *kind,
                      const gchar       *label,
                      LrgEditorJobFunc   func,
                      gpointer           user_data,
                      GDestroyNotify     destroy,
                      GError           **error)
{
	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (kind != NULL, NULL);
	g_return_val_if_fail (func != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return start (editor, kind, label, FALSE, func, user_data, destroy, error);
}

LrgEditorJob *
editor_job_start_aside (LrgEditor         *editor,
                        const gchar       *kind,
                        const gchar       *label,
                        LrgEditorJobFunc   func,
                        gpointer           user_data,
                        GDestroyNotify     destroy,
                        GError           **error)
{
	return start (editor, kind, label, TRUE, func, user_data, destroy, error);
}

gboolean
lrg_editor_job_cancel (LrgEditorJob *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), FALSE);

	if (self->state != LRG_EDITOR_JOB_RUNNING)
		return FALSE;
	g_cancellable_cancel (self->cancellable);
	return TRUE;
}

/* ==========================================================================
 * Looking at a job
 * ========================================================================== */

GCancellable *
lrg_editor_job_get_cancellable (LrgEditorJob *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), NULL);
	return self->cancellable;
}

guint
lrg_editor_job_get_id (LrgEditorJob *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), 0);
	return self->id;
}

const gchar *
lrg_editor_job_get_kind (LrgEditorJob *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), NULL);
	return self->kind;
}

const gchar *
lrg_editor_job_get_label (LrgEditorJob *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), NULL);
	return self->label;
}

LrgEditorJobState
lrg_editor_job_get_state (LrgEditorJob *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), LRG_EDITOR_JOB_FAILED);
	return self->state;
}

const gchar *
lrg_editor_job_get_error (LrgEditorJob *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), NULL);
	return self->error;
}

gdouble
lrg_editor_job_get_elapsed (LrgEditorJob *self)
{
	gint64 end;

	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), 0.0);
	end = self->state == LRG_EDITOR_JOB_RUNNING ? g_get_monotonic_time () : self->ended;
	return (gdouble) (end - self->started) / (gdouble) G_USEC_PER_SEC;
}

void
lrg_editor_job_report (LrgEditorJob *self,
                       gdouble       fraction,
                       const gchar  *stage)
{
	g_return_if_fail (LRG_IS_EDITOR_JOB (self));

	g_mutex_lock (&self->lock);
	if (isfinite (fraction))
		self->progress = CLAMP (fraction, 0.0, 1.0);
	if (stage != NULL && g_strcmp0 (stage, self->stage) != 0)
	{
		g_free (self->stage);
		self->stage = g_strdup (stage);
	}
	g_mutex_unlock (&self->lock);
}

gdouble
lrg_editor_job_get_progress (LrgEditorJob *self)
{
	gdouble progress;

	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), 0.0);
	g_mutex_lock (&self->lock);
	progress = self->progress;
	g_mutex_unlock (&self->lock);
	return progress;
}

gchar *
lrg_editor_job_dup_stage (LrgEditorJob *self)
{
	gchar *stage;

	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), NULL);
	g_mutex_lock (&self->lock);
	stage = g_strdup (self->stage);
	g_mutex_unlock (&self->lock);
	return stage;
}

void
lrg_editor_job_set_result (LrgEditorJob *self,
                           JsonNode     *result)
{
	JsonNode *old;

	g_return_if_fail (LRG_IS_EDITOR_JOB (self));
	g_mutex_lock (&self->lock);
	old = self->result;
	self->result = result;
	g_mutex_unlock (&self->lock);
	g_clear_pointer (&old, json_node_unref);
}

JsonNode *
lrg_editor_job_dup_result (LrgEditorJob *self)
{
	g_autofree gchar *text = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), NULL);

	/* json_node_copy() would share the object inside, with the job and
	 * with other threads */
	g_mutex_lock (&self->lock);
	if (self->result != NULL)
		text = json_to_string (self->result, FALSE);
	g_mutex_unlock (&self->lock);
	return text != NULL ? json_from_string (text, NULL) : NULL;
}

void
lrg_editor_job_set_preview (LrgEditorJob *self,
                            GrlImage     *image)
{
	GrlImage *copy;
	GrlImage *old;

	g_return_if_fail (LRG_IS_EDITOR_JOB (self));
	g_return_if_fail (GRL_IS_IMAGE (image));

	copy = grl_image_copy (image);
	g_mutex_lock (&self->lock);
	old = self->preview;
	self->preview = copy;
	self->preview_serial++;
	g_mutex_unlock (&self->lock);
	g_clear_object (&old);
}

guint
lrg_editor_job_get_preview_serial (LrgEditorJob *self)
{
	guint serial;

	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), 0);
	g_mutex_lock (&self->lock);
	serial = self->preview_serial;
	g_mutex_unlock (&self->lock);
	return serial;
}

GrlImage *
lrg_editor_job_dup_preview (LrgEditorJob *self)
{
	GrlImage *image;

	g_return_val_if_fail (LRG_IS_EDITOR_JOB (self), NULL);
	g_mutex_lock (&self->lock);
	image = self->preview != NULL ? grl_image_copy (self->preview) : NULL;
	g_mutex_unlock (&self->lock);
	return image;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_editor_job_finalize (GObject *object)
{
	LrgEditorJob *self = LRG_EDITOR_JOB (object);

	if (self->destroy != NULL)
		self->destroy (self->data);
	g_free (self->kind);
	g_free (self->label);
	g_free (self->error);
	g_free (self->stage);
	g_clear_error (&self->thread_error);
	g_clear_object (&self->cancellable);
	g_clear_object (&self->preview);
	g_clear_pointer (&self->result, json_node_unref);
	g_clear_pointer (&self->context, g_main_context_unref);
	g_mutex_clear (&self->lock);
	g_cond_clear (&self->cond);
	G_OBJECT_CLASS (lrg_editor_job_parent_class)->finalize (object);
}

static void
lrg_editor_job_class_init (LrgEditorJobClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_job_finalize;

	/**
	 * LrgEditorJob::finished:
	 * @self: the job
	 *
	 * The job is done, failed or was cancelled
	 * (lrg_editor_job_get_state()).
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_FINISHED] = g_signal_new ("finished", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                         NULL, G_TYPE_NONE, 0);
}

static void
lrg_editor_job_init (LrgEditorJob *self)
{
	self->state = LRG_EDITOR_JOB_RUNNING;
	self->cancellable = g_cancellable_new ();
	self->started = g_get_monotonic_time ();
	g_mutex_init (&self->lock);
	g_cond_init (&self->cond);
}
