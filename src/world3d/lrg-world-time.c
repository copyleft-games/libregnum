/* lrg-world-time.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>

#include "../replay/lrg-replay.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-world-time.h"
#include "lrg-world3d-physics-private.h"

#define STATE_VERSION (1u)

struct _LrgWorldTime
{
	GObject     parent_instance;

	LrgWorld3D *world;
};

static void lrg_world_time_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgWorldTime, lrg_world_time, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_world_time_stateful_init))

static const gchar *
lrg_world_time_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "world-time";
}

static void
lrg_world_time_save_state (LrgSimStateful *stateful,
                           LrgStateBuffer *buffer)
{
	gdouble times[2];
	gfloat  left;

	_lrg_world3d_get_clock (LRG_WORLD_TIME (stateful)->world, &times[0], &times[1], &left);
	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_double (buffer, times[0]);
	lrg_state_buffer_write_double (buffer, times[1]);
	lrg_state_buffer_write_float (buffer, left);
}

static gboolean
lrg_world_time_load_state (LrgSimStateful  *stateful,
                           LrgStateBuffer  *buffer,
                           GError         **error)
{
	const guint32 version = lrg_state_buffer_read_uint32 (buffer);
	const gdouble fixed = lrg_state_buffer_read_double (buffer);
	const gdouble time = lrg_state_buffer_read_double (buffer);
	const gfloat  left = lrg_state_buffer_read_float (buffer);

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || !(fixed >= 0.0) || !isfinite (fixed) || !(time >= 0.0) || !isfinite (time) || !(left >= 0.0f) || !(left < 60.0f))
	{
		g_set_error (error, LRG_REPLAY_ERROR, version == STATE_VERSION ? LRG_REPLAY_ERROR_PARSE : LRG_REPLAY_ERROR_VERSION, "this is no time of a level");
		return FALSE;
	}
	_lrg_world3d_set_clock (LRG_WORLD_TIME (stateful)->world, fixed, time, left);
	return TRUE;
}

static void
lrg_world_time_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_world_time_get_state_id;
	iface->save_state = lrg_world_time_save_state;
	iface->load_state = lrg_world_time_load_state;
}

static void
lrg_world_time_finalize (GObject *object)
{
	g_clear_object (&LRG_WORLD_TIME (object)->world);
	G_OBJECT_CLASS (lrg_world_time_parent_class)->finalize (object);
}

static void
lrg_world_time_class_init (LrgWorldTimeClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_world_time_finalize;
}

static void
lrg_world_time_init (LrgWorldTime *self)
{
	(void) self;
}

LrgWorldTime *
lrg_world_time_new (LrgWorld3D *world)
{
	LrgWorldTime *self;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	self = g_object_new (LRG_TYPE_WORLD_TIME, NULL);
	self->world = g_object_ref (world);
	return self;
}

LrgWorld3D *
lrg_world_time_get_world (LrgWorldTime *self)
{
	g_return_val_if_fail (LRG_IS_WORLD_TIME (self), NULL);
	return self->world;
}
