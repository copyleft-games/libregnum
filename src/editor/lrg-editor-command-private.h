/* lrg-editor-command-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the editor alone tells its commands.  Never installed.
 */

#pragma once

#include "lrg-editor-command.h"

G_BEGIN_DECLS

/* The command changes a file beside the level (a material, project.ryaml): it is a step to
 * undo like any other, but a level is not unsaved because of it. */
G_GNUC_INTERNAL void     _lrg_editor_command_set_beside    (LrgEditorCommand *self);
/* Whether the level is another one after the command; of a group, any of its children. */
G_GNUC_INTERNAL gboolean _lrg_editor_command_changes_level (LrgEditorCommand *self);

G_END_DECLS
