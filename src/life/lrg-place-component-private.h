/* lrg-place-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-place-component.h"

G_BEGIN_DECLS

G_GNUC_INTERNAL
LrgLife * _lrg_place_component_get_life (LrgPlaceComponent *self);
/* The name it has in the life, or NULL. */
G_GNUC_INTERNAL
const gchar * _lrg_place_component_get_name (LrgPlaceComponent *self);
/* Is a place of @life from now on; 0 with a life: one that is used up. */
G_GNUC_INTERNAL
void _lrg_place_component_join (LrgPlaceComponent *self,
                                LrgLife           *life,
                                guint              id);
/* Adds it there.  After an error it is not tried again. */
G_GNUC_INTERNAL
gboolean _lrg_place_component_enter (LrgPlaceComponent  *self,
                                     LrgLife            *life,
                                     const gchar        *name,
                                     GError            **error);
G_GNUC_INTERNAL
void _lrg_place_component_leave (LrgPlaceComponent *self);
/* How many were there at the last step. */
G_GNUC_INTERNAL
guint _lrg_place_component_get_users (LrgPlaceComponent *self);
G_GNUC_INTERNAL
void _lrg_place_component_set_users (LrgPlaceComponent *self,
                                     guint              users);
/* Before the step: where its entity is. */
G_GNUC_INTERNAL
void _lrg_place_component_report (LrgPlaceComponent *self);
/* After the step: who came and who went.  A handler may take anything away. */
G_GNUC_INTERNAL
void _lrg_place_component_tell (LrgPlaceComponent *self);

G_END_DECLS
