/* lrg-editor-job-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Jobs that somebody waits for: an answer of a second or so, not a file that is made.
 */

#pragma once

#include "lrg-editor-job.h"

G_BEGIN_DECLS

/* How many of them run at a time, beside LRG_EDITOR_JOB_MAX_RUNNING others: those that were
 * cancelled a moment ago count until their thread is done. */
#define EDITOR_JOB_MAX_ASIDE (8)

/* lrg_editor_job_start() for work whose starter takes the result itself.  It is listed
 * while it runs, so that it can be cancelled from anywhere, and forgotten once it has
 * ended; it takes no place of a render, and "the newest job" is another one as long as
 * there is any.  @func is called even when the job was cancelled before it began. */
G_GNUC_INTERNAL
LrgEditorJob * editor_job_start_aside (LrgEditor         *editor,
                                       const gchar       *kind,
                                       const gchar       *label,
                                       LrgEditorJobFunc   func,
                                       gpointer           user_data,
                                       GDestroyNotify     destroy,
                                       GError           **error);

G_END_DECLS
