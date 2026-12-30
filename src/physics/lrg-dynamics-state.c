/* lrg-dynamics-state.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The bodies of a 3D physics world as state for rollback: exact poses, speeds and rest of
 * what moves, and the memory of the solver (see "Contact state" in lrg-dynamics.c).
 *
 * Bodies are told from each other by their place in the list of the world, not by their
 * ids: those differ between worlds that are equal.
 */

#include "config.h"

#include "lrg-dynamics-state.h"
#include "lrg-body-state-private.h"
#include "lrg-dynamics-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

#define STATE_VERSION (1u)

struct _LrgDynamicsState
{
	GObject           parent_instance;

	LrgDynamicsWorld *world;
	GArray           *all;      /* guint: every body, only while a state is written or read */
	GArray           *moving;   /* guint: those of them that are not static */
};

static void lrg_dynamics_state_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDynamicsState, lrg_dynamics_state, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_dynamics_state_stateful_init))

/* Which bodies there are now. */
static void
list_bodies (LrgDynamicsState *self)
{
	guint i;

	g_clear_pointer (&self->all, g_array_unref);
	self->all = lrg_dynamics_world_get_body_ids (self->world);
	g_array_set_size (self->moving, 0);
	for (i = 0; i < self->all->len; i++)
	{
		const guint         id = g_array_index (self->all, guint, i);
		LrgDynamicsBodyKind kind;
		gboolean            active = FALSE;
		LrgBodyState        is;

		if (!lrg_dynamics_world_get_body_kind (self->world, id, &kind, NULL) || kind == LRG_DYNAMICS_BODY_STATIC)
			continue;
		/* a plane has no pose, and what fell out of the world does not come back */
		if (!lrg_dynamics_world_body_is_active (self->world, id, &active, NULL) || !active || !_lrg_body_state_get (self->world, id, &is))
			continue;
		g_array_append_val (self->moving, id);
	}
}

/* The ground and the like: their place in the list, from 1. */
static guint64
name_body (LrgDynamicsWorld *world,
           guint             body,
           gpointer          user_data)
{
	LrgDynamicsState *self = (LrgDynamicsState *) user_data;
	guint             i;

	(void) world;
	for (i = 0; i < self->all->len; i++)
		if (g_array_index (self->all, guint, i) == body)
			return (guint64) i + 1u;
	return 0;
}

static guint
find_body (LrgDynamicsWorld *world,
           guint64           name,
           gpointer          user_data)
{
	LrgDynamicsState *self = (LrgDynamicsState *) user_data;

	(void) world;
	return name >= 1u && name <= self->all->len ? g_array_index (self->all, guint, (guint) name - 1u) : LRG_DYNAMICS_WORLD_BODY;
}

static const gchar *
lrg_dynamics_state_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "dynamics";
}

static void
lrg_dynamics_state_save_state (LrgSimStateful *stateful,
                               LrgStateBuffer *buffer)
{
	LrgDynamicsState      *self = LRG_DYNAMICS_STATE (stateful);
	g_autoptr(GByteArray)  contacts = g_byte_array_new ();
	guint                  i;

	list_bodies (self);
	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->all->len);
	lrg_state_buffer_write_uint32 (buffer, self->moving->len);
	for (i = 0; i < self->moving->len; i++)
	{
		LrgBodyState is;

		(void) _lrg_body_state_get (self->world, g_array_index (self->moving, guint, i), &is);
		_lrg_body_state_write (&is, buffer);
	}
	(void) lrg_dyn_save_contact_state (self->world, (const guint *) (gpointer) self->moving->data, self->moving->len, name_body, self, contacts);
	lrg_state_buffer_write_data (buffer, contacts->data, contacts->len);
}

static gboolean
lrg_dynamics_state_load_state (LrgSimStateful  *stateful,
                               LrgStateBuffer  *buffer,
                               GError         **error)
{
	LrgDynamicsState        *self = LRG_DYNAMICS_STATE (stateful);
	const guint32            version = lrg_state_buffer_read_uint32 (buffer);
	const guint32            n_all = lrg_state_buffer_read_uint32 (buffer);
	const guint32            n_moving = lrg_state_buffer_read_uint32 (buffer);
	g_autofree LrgBodyState *states = NULL;
	g_autoptr(GBytes)        contacts = NULL;
	gconstpointer            data;
	gsize                    size = 0;
	guint                    i;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	list_bodies (self);
	if (version != STATE_VERSION || n_all != self->all->len || n_moving != self->moving->len)
	{
		g_set_error (error, LRG_DYNAMICS_ERROR, LRG_DYNAMICS_ERROR_STATE,
		             "A state (version %u) of %u bodies, %u of which move, is not one of a world with %u and %u",
		             version, n_all, n_moving, self->all->len, self->moving->len);
		return FALSE;
	}
	states = g_new0 (LrgBodyState, n_moving);
	for (i = 0; i < n_moving; i++)
		_lrg_body_state_read (&states[i], buffer);
	contacts = lrg_state_buffer_read_data (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	for (i = 0; i < n_moving; i++)
		if (!_lrg_body_state_is_sane (&states[i]))
		{
			g_set_error (error, LRG_DYNAMICS_ERROR, LRG_DYNAMICS_ERROR_INVALID, "Body %u of the state is nowhere", i);
			return FALSE;
		}
	data = g_bytes_get_data (contacts, &size);
	if (!lrg_dyn_check_contact_state ((const guint8 *) data, size, n_moving))
	{
		g_set_error (error, LRG_DYNAMICS_ERROR, LRG_DYNAMICS_ERROR_INVALID, "The contacts of the state are damaged");
		return FALSE;
	}

	/* from here nothing can go wrong */
	for (i = 0; i < n_moving; i++)
		_lrg_body_state_put (self->world, g_array_index (self->moving, guint, i), &states[i]);
	return lrg_dyn_load_contact_state (self->world, (const guint *) (gpointer) self->moving->data, n_moving, (const guint8 *) data, size,
	                                   find_body, self, NULL, error);
}

static void
lrg_dynamics_state_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_dynamics_state_get_state_id;
	iface->save_state = lrg_dynamics_state_save_state;
	iface->load_state = lrg_dynamics_state_load_state;
}

static void
lrg_dynamics_state_finalize (GObject *object)
{
	LrgDynamicsState *self = LRG_DYNAMICS_STATE (object);

	g_clear_pointer (&self->all, g_array_unref);
	g_clear_pointer (&self->moving, g_array_unref);
	g_clear_object (&self->world);

	G_OBJECT_CLASS (lrg_dynamics_state_parent_class)->finalize (object);
}

static void
lrg_dynamics_state_class_init (LrgDynamicsStateClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_dynamics_state_finalize;
}

static void
lrg_dynamics_state_init (LrgDynamicsState *self)
{
	self->moving = g_array_new (FALSE, FALSE, sizeof (guint));
}

LrgDynamicsState *
lrg_dynamics_state_new (LrgDynamicsWorld *world)
{
	LrgDynamicsState *self;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), NULL);

	self = (LrgDynamicsState *) g_object_new (LRG_TYPE_DYNAMICS_STATE, NULL);
	self->world = (LrgDynamicsWorld *) g_object_ref (world);
	return self;
}

LrgDynamicsWorld *
lrg_dynamics_state_get_world (LrgDynamicsState *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_STATE (self), NULL);
	return self->world;
}
