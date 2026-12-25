/* lrg-editor-job.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorJob - long work started from the editor, its panels or an IPC
 * client: a render, a bake, a mesh build, a generation.  A job has a number,
 * progress, an optional picture of how far it is, a result, and can be
 * cancelled.  The job.* IPC methods show and cancel jobs.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>
#include <graylib.h>
#include <json-glib/json-glib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"

G_BEGIN_DECLS

/**
 * LrgEditorJobState:
 * @LRG_EDITOR_JOB_RUNNING: at work
 * @LRG_EDITOR_JOB_DONE: finished; the result is there
 * @LRG_EDITOR_JOB_FAILED: stopped by an error
 * @LRG_EDITOR_JOB_CANCELLED: stopped on request
 *
 * What a job is doing.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_EDITOR_JOB_RUNNING,
	LRG_EDITOR_JOB_DONE,
	LRG_EDITOR_JOB_FAILED,
	LRG_EDITOR_JOB_CANCELLED
} LrgEditorJobState;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_job_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_JOB_STATE (lrg_editor_job_state_get_type ())

#define LRG_TYPE_EDITOR_JOB (lrg_editor_job_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorJob, lrg_editor_job, LRG, EDITOR_JOB, GObject)

/**
 * LrgEditorJobFunc:
 * @job: the job
 * @cancellable: cancelled when the job is
 * @user_data: (closure): data given to lrg_editor_job_start()
 * @error: return location for a #GError
 *
 * The work of a job, on a thread of its own.  It must not touch the editor
 * or its level: take what it needs along in @user_data.  It must not use the
 * GPU either.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
typedef gboolean (*LrgEditorJobFunc) (LrgEditorJob  *job,
                                      GCancellable  *cancellable,
                                      gpointer       user_data,
                                      GError       **error);

/**
 * lrg_editor_job_start:
 * @editor: the editor the job belongs to
 * @kind: what it does, usually the IPC method that started it
 *   ("mesh.build")
 * @label: a line for people ("Build duck.glb")
 * @func: (scope notified) (closure user_data) (destroy destroy): the work
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data, on the main thread
 * @error: return location for a #GError
 *
 * Starts work on a thread.  At most %LRG_EDITOR_JOB_MAX_RUNNING jobs run at
 * a time.  #LrgEditorJob::finished comes on the main context this was called
 * on.
 *
 * Returns: (transfer none) (nullable): the job, kept by the editor, or %NULL
 *   with @error set (@user_data is freed then)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorJob * lrg_editor_job_start (LrgEditor         *editor,
                                     const gchar       *kind,
                                     const gchar       *label,
                                     LrgEditorJobFunc   func,
                                     gpointer           user_data,
                                     GDestroyNotify     destroy,
                                     GError           **error);

/**
 * LRG_EDITOR_JOB_MAX_RUNNING:
 *
 * How many jobs an editor runs at a time.
 *
 * Since: 0.34
 */
#define LRG_EDITOR_JOB_MAX_RUNNING (4)

/**
 * lrg_editor_job_begin:
 * @editor: the editor the job belongs to
 * @kind: what it does
 * @label: a line for people
 * @error: return location for a #GError
 *
 * Registers a job whose work the caller does itself, for example with an
 * asynchronous function.  End it with lrg_editor_job_finish().
 *
 * Returns: (transfer none) (nullable): the job
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorJob * lrg_editor_job_begin (LrgEditor    *editor,
                                     const gchar  *kind,
                                     const gchar  *label,
                                     GError      **error);

/**
 * lrg_editor_job_abandon_all:
 * @editor: an #LrgEditor that is about to go
 *
 * Cancels every job of @editor and lets go of them. An editor that is freed
 * while jobs run waits for their threads, up to 20 seconds. A host that
 * cannot wait calls this first: the threads end on their own, and what they
 * worked with is freed on the main context then. The process must live on,
 * and that context must be iterated.
 *
 * Since: 0.36.4
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_job_abandon_all (LrgEditor *editor);

/**
 * lrg_editor_job_finish:
 * @self: a running #LrgEditorJob from lrg_editor_job_begin()
 * @error: (nullable): why it stopped, or %NULL when it succeeded
 *
 * Ends a job: %G_IO_ERROR_CANCELLED makes it cancelled, any other error
 * failed.  Main thread only.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_job_finish (LrgEditorJob *self,
                            const GError *error);

/**
 * lrg_editor_job_list:
 * @editor: an #LrgEditor
 *
 * Returns: (transfer container) (element-type LrgEditorJob): the running and
 *   the latest finished jobs, oldest first
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GList * lrg_editor_job_list (LrgEditor *editor);

/**
 * lrg_editor_job_find:
 * @editor: an #LrgEditor
 * @id: a job number, or 0 for the newest job
 *
 * Returns: (transfer none) (nullable): the job
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorJob * lrg_editor_job_find (LrgEditor *editor,
                                    guint      id);

/**
 * lrg_editor_job_find_running:
 * @editor: an #LrgEditor
 * @prefix: the start of a kind, such as "render."
 *
 * Returns: (transfer none) (nullable): a running job of that kind
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorJob * lrg_editor_job_find_running (LrgEditor   *editor,
                                            const gchar *prefix);

/**
 * lrg_editor_job_cancel:
 * @self: an #LrgEditorJob
 *
 * Asks the job to stop.  It ends as soon as its work notices.
 *
 * Returns: %FALSE when it was not running
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_job_cancel (LrgEditorJob *self);

/**
 * lrg_editor_job_get_cancellable:
 * @self: an #LrgEditorJob
 *
 * Returns: (transfer none): what lrg_editor_job_cancel() cancels
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GCancellable * lrg_editor_job_get_cancellable (LrgEditorJob *self);

/**
 * lrg_editor_job_get_id:
 * @self: an #LrgEditorJob
 *
 * Returns: its number, from 1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_job_get_id (LrgEditorJob *self);

/**
 * lrg_editor_job_get_kind:
 * @self: an #LrgEditorJob
 *
 * Returns: what it does
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_job_get_kind (LrgEditorJob *self);

/**
 * lrg_editor_job_get_label:
 * @self: an #LrgEditorJob
 *
 * Returns: the line for people
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_job_get_label (LrgEditorJob *self);

/**
 * lrg_editor_job_get_state:
 * @self: an #LrgEditorJob
 *
 * Returns: whether it runs, and how it ended
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEditorJobState lrg_editor_job_get_state (LrgEditorJob *self);

/**
 * lrg_editor_job_get_error:
 * @self: an #LrgEditorJob
 *
 * Returns: (nullable): why a failed job failed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_editor_job_get_error (LrgEditorJob *self);

/**
 * lrg_editor_job_get_elapsed:
 * @self: an #LrgEditorJob
 *
 * Returns: seconds it has run, or took
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_editor_job_get_elapsed (LrgEditorJob *self);

/**
 * lrg_editor_job_report:
 * @self: an #LrgEditorJob
 * @fraction: how much is done, 0 to 1
 * @stage: (nullable): what it is doing now, or %NULL to keep the last one
 *
 * Reports progress.  Any thread.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_job_report (LrgEditorJob *self,
                            gdouble       fraction,
                            const gchar  *stage);

/**
 * lrg_editor_job_get_progress:
 * @self: an #LrgEditorJob
 *
 * Returns: how much is done, 0 to 1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_editor_job_get_progress (LrgEditorJob *self);

/**
 * lrg_editor_job_dup_stage:
 * @self: an #LrgEditorJob
 *
 * Returns: (transfer full) (nullable): what it is doing
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_editor_job_dup_stage (LrgEditorJob *self);

/**
 * lrg_editor_job_set_result:
 * @self: an #LrgEditorJob
 * @result: (transfer full): a JSON object
 *
 * Sets what the job made, for job.status.  Any thread.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_job_set_result (LrgEditorJob *self,
                                JsonNode     *result);

/**
 * lrg_editor_job_dup_result:
 * @self: an #LrgEditorJob
 *
 * Returns: (transfer full) (nullable): a copy of what the job made, which
 *   shares nothing with it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
JsonNode * lrg_editor_job_dup_result (LrgEditorJob *self);

/**
 * lrg_editor_job_set_preview:
 * @self: an #LrgEditorJob
 * @image: (transfer none): the picture so far (copied)
 *
 * Shows how far the job is.  Any thread.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_job_set_preview (LrgEditorJob *self,
                                 GrlImage     *image);

/**
 * lrg_editor_job_get_preview_serial:
 * @self: an #LrgEditorJob
 *
 * Returns: a number that grows with every preview, 0 without one
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_editor_job_get_preview_serial (LrgEditorJob *self);

/**
 * lrg_editor_job_dup_preview:
 * @self: an #LrgEditorJob
 *
 * Returns: (transfer full) (nullable): a copy of the latest preview
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_editor_job_dup_preview (LrgEditorJob *self);

G_END_DECLS
