/* lrg-editor-hair-panel-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-editor-hair-panel.h"
#include "../lrg-editor-hair-head-private.h"

G_BEGIN_DECLS

/* the head moves, or something waits to be written */
G_GNUC_INTERNAL gboolean         editor_hair_panel_wants_frame (LrgEditorApp *app);
/* before the window goes */
G_GNUC_INTERNAL void             editor_hair_panel_release_gpu (LrgEditorApp *app);
G_GNUC_INTERNAL EditorHairHead * editor_hair_panel_peek_head   (LrgEditorHairPanel *self);

G_END_DECLS
