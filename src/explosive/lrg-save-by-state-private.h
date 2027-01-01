/* lrg-save-by-state-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Saved games of what keeps an LrgSimStateful anyway: the same bytes, as text.
 */

#pragma once

#include "../replay/lrg-sim-stateful.h"
#include "../save/lrg-saveable.h"
#include "../ecs/lrg-component.h"
#include "../save/lrg-save-context.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

/* The id for lrg_saveable_get_save_id(), kept in *@inout_id: @kind and the entity it is on. */
static inline const gchar *
save_by_state_get_id (LrgComponent *component,
                      const gchar  *kind,
                      gchar       **inout_id)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);

	if (entity == NULL)
		return kind;
	g_free (*inout_id);
	*inout_id = g_strconcat (kind, "-", lrg_entity3d_ensure_guid (entity), NULL);
	return *inout_id;
}

static inline gboolean
save_by_state (LrgSaveable    *saveable,
               LrgSaveContext *context,
               const gchar    *kind)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)         bytes = NULL;
	g_autofree gchar         *text = NULL;
	gconstpointer             data;
	gsize                     size;

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (saveable), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, kind, text);
	return TRUE;
}

static inline gboolean
load_by_state (LrgSaveable     *saveable,
               LrgSaveContext  *context,
               const gchar     *kind,
               GError         **error)
{
	const gchar              *text = lrg_save_context_read_string (context, kind, NULL);
	g_autoptr(LrgStateBuffer) buffer = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	guchar                   *data;
	gsize                     size;

	if (text == NULL)
		return TRUE;
	data = g_base64_decode (text, &size);
	bytes = g_bytes_new_take (data, size);
	buffer = lrg_state_buffer_new_from_bytes (bytes);
	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (saveable), buffer, error);
}

/* The three vfuncs of a type whose instances have a member save_id. */
#define SAVE_BY_STATE(Type, cast, kind) \
	static const gchar *saveable_get_id (LrgSaveable *saveable) { Type *self = cast (saveable); return save_by_state_get_id (LRG_COMPONENT (saveable), kind, &self->save_id); } \
	static gboolean     saveable_save (LrgSaveable *saveable, LrgSaveContext *context, GError **error) { (void) error; return save_by_state (saveable, context, kind); } \
	static gboolean     saveable_load (LrgSaveable *saveable, LrgSaveContext *context, GError **error) { return load_by_state (saveable, context, kind, error); } \
	static void         saveable_init (LrgSaveableInterface *iface) { iface->get_save_id = saveable_get_id; iface->save = saveable_save; iface->load = saveable_load; }

G_END_DECLS
