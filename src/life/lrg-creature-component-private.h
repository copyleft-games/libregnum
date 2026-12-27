/* lrg-creature-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-creature-component.h"
#include "../physics/lrg-dynamics.h"
#include "../replay/lrg-state-buffer.h"

G_BEGIN_DECLS

/* Lives in @life from now on, as @id; NULL and 0 for nowhere. */
G_GNUC_INTERNAL
void _lrg_creature_component_join (LrgCreatureComponent *self,
                                   LrgLife              *life,
                                   guint                 id);
/* The same for one that is new there: it gets its routine. */
G_GNUC_INTERNAL
void _lrg_creature_component_enter (LrgCreatureComponent *self,
                                    LrgLife              *life,
                                    guint                 id);
/* The name it has in the life, or NULL. */
G_GNUC_INTERNAL
const gchar * _lrg_creature_component_get_name (LrgCreatureComponent *self);
G_GNUC_INTERNAL
void _lrg_creature_component_set_name (LrgCreatureComponent *self,
                                       const gchar          *name);
/* It lives nowhere from now on. */
G_GNUC_INTERNAL
void _lrg_creature_component_leave (LrgCreatureComponent *self);
/* Made for one of an ecology: it goes when that one does. */
G_GNUC_INTERNAL
gboolean _lrg_creature_component_is_bred (LrgCreatureComponent *self);
G_GNUC_INTERNAL
void _lrg_creature_component_set_bred (LrgCreatureComponent *self);
/* Its species, read from its file when it has one; NULL with an error said once. */
G_GNUC_INTERNAL
LrgSpecies * _lrg_creature_component_ensure_species (LrgCreatureComponent *self,
                                                     LrgLife              *life);
/* Where its feet are. */
G_GNUC_INTERNAL
void _lrg_creature_component_get_feet (LrgCreatureComponent *self,
                                       gdouble              *out);
/* Of a guest: switched off, for the server has not told of it. */
G_GNUC_INTERNAL
gboolean _lrg_creature_component_is_hidden (LrgCreatureComponent *self);
/* Each step, whether the server says what its life does or not. */
G_GNUC_INTERNAL
void _lrg_creature_component_obey (LrgCreatureComponent *self,
                                   gboolean              told);
/* Before the step: where somebody else has moved it. */
G_GNUC_INTERNAL
void _lrg_creature_component_report (LrgCreatureComponent *self,
                                     gdouble               step);
/* After the step: goes where it wants. */
G_GNUC_INTERNAL
void _lrg_creature_component_follow (LrgCreatureComponent *self,
                                     gdouble               step,
                                     LrgDynamicsWorld     *physics);
/* Puts it, and its agent, where its life says it is. */
G_GNUC_INTERNAL
void _lrg_creature_component_set_down (LrgCreatureComponent *self);
/* What it keeps of its own between two steps, and what the tree beside it does; with
 * @frames also of a tree that thinks once a frame. */
G_GNUC_INTERNAL
void _lrg_creature_component_save (LrgCreatureComponent *self,
                                   LrgStateBuffer       *buffer,
                                   gboolean              frames);
/* @self may be NULL: it is read and left. */
G_GNUC_INTERNAL
gboolean _lrg_creature_component_load (LrgCreatureComponent  *self,
                                       LrgStateBuffer        *buffer,
                                       GError               **error);
/* Tells what the life said of it. */
G_GNUC_INTERNAL
void _lrg_creature_component_tell (LrgCreatureComponent *self,
                                   const gchar          *signal,
                                   LrgLifeAction         action,
                                   const gchar          *cause);

G_END_DECLS
