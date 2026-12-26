/* lrg-failure-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A message is little endian: "LFAI", the version (u32), a kind (u32: 1 events, 2 state),
 * the number of the last event in it (u64), how many entries follow (u32), and those.
 * Things are called by GUID and by name, as in messages of the air.  Nothing is believed:
 * lengths are checked against what is left, numbers by who reads them
 * (_lrg_failure_sheet_put_scar(), LrgSimStateful).
 */

#include "config.h"

#include <string.h>

#include <gio/gio.h>

#include "lrg-failure-net-private.h"
#include "../destruction/lrg-destructible.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../world3d/lrg-entity3d.h"

#define NET_KEY   "lrg-failure-net"
#define MAGIC     0x4941464cu            /* LFAI */
#define VERSION   1u                     /* another one for each change of what is sent */
#define MOST      4096u                  /* events in a message */
#define MOST_THINGS 65536u               /* things in a state */
#define MOST_WAIT 256u                   /* events that wait for a thing that is not there yet */
/* bytes of one entry: a sheet of 32 layers that are all full of scars has 7 MB */
#define LONGEST   (1u << 23)

enum { MESSAGE_EVENTS = 1, MESSAGE_STATE = 2 };

typedef struct
{
	gchar  *guid;
	gchar  *name;
	guint   layer;
	GBytes *what;                /* a scar, or all of a sheet */
	gboolean whole;              /* the latter */
} Entry;

struct _LrgFailureNet
{
	GObject     parent_instance;
	LrgWorld3D *world;           /* weak */
	gboolean    host;
	GQueue      events;          /* Entry: to be sent, or that wait for their thing */
	guint64     number;          /* of the last event, told or heard */
	gboolean    missing;
	guint       n_states;        /* that were heard */
};

G_DEFINE_FINAL_TYPE (LrgFailureNet, lrg_failure_net, G_TYPE_OBJECT)

static void
entry_free (gpointer data)
{
	Entry *entry = data;

	g_free (entry->guid);
	g_free (entry->name);
	g_clear_pointer (&entry->what, g_bytes_unref);
	g_free (entry);
}

static void
lrg_failure_net_dispose (GObject *object)
{
	LrgFailureNet *self = LRG_FAILURE_NET (object);

	if (self->world != NULL && g_object_get_data (G_OBJECT (self->world), NET_KEY) == self)
		g_object_set_data (G_OBJECT (self->world), NET_KEY, NULL);
	g_clear_weak_pointer (&self->world);
	g_queue_clear_full (&self->events, entry_free);
	G_OBJECT_CLASS (lrg_failure_net_parent_class)->dispose (object);
}

static void
lrg_failure_net_class_init (LrgFailureNetClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_failure_net_dispose;
}

static void
lrg_failure_net_init (LrgFailureNet *self)
{
	g_queue_init (&self->events);
}

LrgFailureNet *
lrg_failure_net_new (LrgWorld3D *world,
                     gboolean    host)
{
	LrgFailureNet *self;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	self = g_object_new (LRG_TYPE_FAILURE_NET, NULL);
	g_set_weak_pointer (&self->world, world);
	self->host = host;
	self->missing = !host;
	g_object_set_data (G_OBJECT (world), NET_KEY, self);
	return self;
}

gboolean
lrg_failure_net_is_host (LrgFailureNet *self)
{
	g_return_val_if_fail (LRG_IS_FAILURE_NET (self), FALSE);
	return self->host;
}

gboolean
lrg_failure_net_needs_state (LrgFailureNet *self)
{
	g_return_val_if_fail (LRG_IS_FAILURE_NET (self), FALSE);
	return self->missing;
}

gboolean
_lrg_failure_net_is_guest (LrgWorld3D *world)
{
	LrgFailureNet *net = world != NULL ? g_object_get_data (G_OBJECT (world), NET_KEY) : NULL;

	return net != NULL && !net->host;
}

/* ==========================================================================
 * The host
 * ========================================================================== */

static Entry *
entry_of (LrgEntity3D *thing)
{
	Entry *entry = g_new0 (Entry, 1);

	entry->guid = g_strdup (lrg_entity3d_get_guid (thing) != NULL ? lrg_entity3d_get_guid (thing) : "");
	entry->name = g_strdup (lrg_entity3d_get_name (thing) != NULL ? lrg_entity3d_get_name (thing) : "");
	return entry;
}

void
_lrg_failure_net_tell (LrgWorld3D        *world,
                       LrgEntity3D       *thing,
                       LrgFailureSheet   *sheet,
                       guint              layer)
{
	LrgFailureNet *net = world != NULL ? g_object_get_data (G_OBJECT (world), NET_KEY) : NULL;
	Entry         *entry;

	if (net == NULL || !net->host || thing == NULL)
		return;
	/* nobody takes them: a host that plays alone; who comes later gets a state */
	if (net->events.length >= MOST)
		entry_free (g_queue_pop_head (&net->events));
	entry = entry_of (thing);
	entry->layer = layer;
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		_lrg_failure_sheet_write_last (sheet, buffer);
		entry->what = lrg_state_buffer_to_bytes (buffer);
	}
	net->number++;
	g_queue_push_tail (&net->events, entry);
}

static GBytes *
pack (guint         kind,
      guint64       number,
      const GQueue *entries)
{
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
	const GList              *each;

	lrg_state_buffer_write_uint32 (out, MAGIC);
	lrg_state_buffer_write_uint32 (out, VERSION);
	lrg_state_buffer_write_uint32 (out, kind);
	lrg_state_buffer_write_uint64 (out, number);
	lrg_state_buffer_write_uint32 (out, entries->length);
	for (each = entries->head; each != NULL; each = each->next)
	{
		const Entry *entry = each->data;

		lrg_state_buffer_write_string (out, entry->guid);
		lrg_state_buffer_write_string (out, entry->name);
		lrg_state_buffer_write_uint32 (out, entry->layer);
		{
			gsize         size = 0;
			const guint8 *data = g_bytes_get_data (entry->what, &size);

			lrg_state_buffer_write_data (out, data, size);
		}
	}
	return lrg_state_buffer_to_bytes (out);
}

GBytes *
lrg_failure_net_take_events (LrgFailureNet *self)
{
	GBytes *bytes;

	g_return_val_if_fail (LRG_IS_FAILURE_NET (self) && self->host, NULL);
	if (self->events.length == 0)
		return NULL;
	bytes = pack (MESSAGE_EVENTS, self->number, &self->events);
	g_queue_clear_full (&self->events, entry_free);
	return bytes;
}

GBytes *
lrg_failure_net_make_state (LrgFailureNet *self)
{
	g_autoptr(GPtrArray) things = NULL;
	GQueue               entries = G_QUEUE_INIT;
	GBytes              *bytes;
	guint                i;

	g_return_val_if_fail (LRG_IS_FAILURE_NET (self) && self->host, NULL);
	things = self->world != NULL ? lrg_world3d_find_with_component (self->world, LRG_TYPE_FAILURE_COMPONENT) : NULL;
	for (i = 0; things != NULL && i < things->len; i++)
	{
		LrgEntity3D     *thing = g_ptr_array_index (things, i);
		LrgFailureSheet *sheet = lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (lrg_entity3d_get_component (thing, LRG_TYPE_FAILURE_COMPONENT)));
		Entry           *entry;

		if (sheet == NULL || (lrg_failure_sheet_get_n_scars (sheet) == 0 && !lrg_failure_sheet_is_gone (sheet)))
			continue;
		if (entries.length >= MOST_THINGS)
		{
			g_warning ("LrgFailureNet: more than %u things have scars; the rest are whole for who joins", MOST_THINGS);
			break;
		}
		entry = entry_of (thing);
		{
			g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

			lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (sheet), buffer);
			entry->what = lrg_state_buffer_to_bytes (buffer);
		}
		g_queue_push_tail (&entries, entry);
	}
	/* what is still to be sent is in it already */
	bytes = pack (MESSAGE_STATE, self->number, &entries);
	g_queue_clear_full (&entries, entry_free);
	return bytes;
}

/* ==========================================================================
 * The guest
 * ========================================================================== */

static LrgFailureComponent *
find_thing (LrgFailureNet *self,
            const Entry   *entry)
{
	LrgEntity3D  *thing = *entry->guid != '\0' ? lrg_world3d_find_by_guid (self->world, entry->guid) : NULL;
	LrgComponent *panel;

	if (thing == NULL && *entry->name != '\0')
		thing = lrg_world3d_find_by_name (self->world, entry->name);
	panel = thing != NULL ? lrg_entity3d_get_component (thing, LRG_TYPE_FAILURE_COMPONENT) : NULL;
	if (panel == NULL || !lrg_failure_component_join (LRG_FAILURE_COMPONENT (panel), NULL))
		return NULL;
	return LRG_FAILURE_COMPONENT (panel);
}

/* TRUE when it is done with, for good or bad */
static gboolean
play (LrgFailureNet *self,
      const Entry   *entry)
{
	LrgFailureComponent      *panel = find_thing (self, entry);
	g_autoptr(LrgStateBuffer) buffer = NULL;

	if (panel == NULL)
		return FALSE;
	buffer = lrg_state_buffer_new_from_bytes (entry->what);
	if (entry->whole)
	{
		g_autoptr(GError) error = NULL;

		/* asking again would bring the same: the levels differ */
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_failure_component_get_sheet (panel)), buffer, &error))
			g_debug ("LrgFailureNet: \"%s\" stays as it is: %s", entry->name, error != NULL ? error->message : "its state makes no sense");
	}
	else if (!_lrg_failure_sheet_put_scar (lrg_failure_component_get_sheet (panel), entry->layer, buffer))
		self->missing = TRUE;
	return TRUE;
}

/* What waits for the thing that is called so, in its order: it is there now, or more was
 * heard of it. */
static void
play_waiting (LrgFailureNet *self,
              const gchar   *guid,
              const gchar   *name)
{
	const guint state = self->n_states;
	GQueue      of_it = G_QUEUE_INIT;
	GList      *l;
	Entry      *entry;

	/* Taken out first: who hears of a scar may do anything, end the game or read the next
	 * message too. */
	for (l = self->events.head; l != NULL; )
	{
		GList *next = l->next;

		entry = l->data;
		if ((*guid != '\0' && g_str_equal (entry->guid, guid)) || (*name != '\0' && g_str_equal (entry->name, name)))
		{
			g_queue_unlink (&self->events, l);
			g_queue_push_tail_link (&of_it, l);
		}
		l = next;
	}
	while (of_it.length > 0 && self->world != NULL && self->n_states == state)
	{
		if (!play (self, g_queue_peek_head (&of_it)))
			break;
		entry_free (g_queue_pop_head (&of_it));
	}
	/* a state that came meanwhile has it all */
	while ((entry = g_queue_pop_head (&of_it)) != NULL)
	{
		if (self->world != NULL && self->n_states == state)
			g_queue_push_tail (&self->events, entry);
		else
			entry_free (entry);
	}
}

void
_lrg_failure_net_arrived (LrgWorld3D  *world,
                          LrgEntity3D *thing)
{
	LrgFailureNet *net = world != NULL ? g_object_get_data (G_OBJECT (world), NET_KEY) : NULL;

	if (net == NULL || net->host || net->events.length == 0)
		return;
	{
		g_autoptr(LrgFailureNet) keep = g_object_ref (net);
		Entry                   *called = entry_of (thing);

		play_waiting (net, called->guid, called->name);
		entry_free (called);
	}
}

/* those that waited longest go, when there are too many; a state waits for its things as
 * long as it takes, and there is never more than one */
static void
trim_waiting (LrgFailureNet *self)
{
	guint  n = 0;
	GList *l;

	for (l = self->events.head; l != NULL; l = l->next)
		n += ((Entry *) l->data)->whole ? 0u : 1u;
	for (l = self->events.head; l != NULL && n > MOST_WAIT; )
	{
		GList *next = l->next;

		if (!((Entry *) l->data)->whole)
		{
			entry_free (l->data);
			g_queue_delete_link (&self->events, l);
			n--;
			/* a state has it still */
			self->missing = TRUE;
		}
		l = next;
	}
}

static gboolean
refuse (GQueue      *entries,
        GError     **error,
        const gchar *why)
{
	g_queue_clear_full (entries, entry_free);
	g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "a message about scars: %s", why);
	return FALSE;
}

gboolean
lrg_failure_net_apply (LrgFailureNet  *self,
                       GBytes         *bytes,
                       GError        **error)
{
	g_autoptr(LrgStateBuffer) in = NULL;
	GQueue                    entries = G_QUEUE_INIT;
	guint32                   kind;
	guint32                   n;
	guint32                   i;
	guint64                   number;
	Entry                    *entry;

	g_return_val_if_fail (LRG_IS_FAILURE_NET (self) && !self->host && bytes != NULL, FALSE);
	in = lrg_state_buffer_new_from_bytes (bytes);
	if (lrg_state_buffer_read_uint32 (in) != MAGIC)
		return refuse (&entries, error, "it is none");
	if (lrg_state_buffer_read_uint32 (in) != VERSION)
		return refuse (&entries, error, "it is of another version");
	kind = lrg_state_buffer_read_uint32 (in);
	number = lrg_state_buffer_read_uint64 (in);
	n = lrg_state_buffer_read_uint32 (in);
	if ((kind != MESSAGE_EVENTS && kind != MESSAGE_STATE) || n > (kind == MESSAGE_STATE ? MOST_THINGS : MOST) || (kind == MESSAGE_EVENTS && number < n) || !lrg_state_buffer_check (in, NULL))
		return refuse (&entries, error, "its head makes no sense");
	for (i = 0; i < n; i++)
	{
		entry = g_new0 (Entry, 1);
		entry->guid = lrg_state_buffer_read_string (in);
		entry->name = lrg_state_buffer_read_string (in);
		entry->layer = lrg_state_buffer_read_uint32 (in);
		entry->what = lrg_state_buffer_read_data (in);
		g_queue_push_tail (&entries, entry);
		if (!lrg_state_buffer_check (in, NULL) || entry->guid == NULL || entry->name == NULL || entry->what == NULL
		    || g_bytes_get_size (entry->what) > LONGEST || !g_utf8_validate (entry->guid, -1, NULL) || !g_utf8_validate (entry->name, -1, NULL))
			return refuse (&entries, error, "it breaks off");
	}
	if (self->world == NULL)
	{
		g_queue_clear_full (&entries, entry_free);
		return TRUE;
	}
	if (kind == MESSAGE_STATE)
	{
		g_autoptr(GPtrArray)     things = lrg_world3d_find_with_component (self->world, LRG_TYPE_FAILURE_COMPONENT);
		g_autoptr(LrgFailureNet) keep = g_object_ref (self);
		guint                    state;

		/* older than what is known: it was on its way too long */
		if (number < self->number && !self->missing)
		{
			g_queue_clear_full (&entries, entry_free);
			return TRUE;
		}
		/* whole again, then as it is there */
		for (i = 0; i < things->len; i++)
		{
			LrgFailureSheet *sheet = lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (lrg_entity3d_get_component (g_ptr_array_index (things, i), LRG_TYPE_FAILURE_COMPONENT)));

			if (sheet != NULL && (lrg_failure_sheet_get_n_scars (sheet) > 0 || lrg_failure_sheet_is_gone (sheet)))
				lrg_destructible_restore (LRG_DESTRUCTIBLE (sheet));
		}
		/* what waits is older than this */
		g_queue_clear_full (&self->events, entry_free);
		state = ++self->n_states;
		self->number = number;
		self->missing = FALSE;
		while ((entry = g_queue_pop_head (&entries)) != NULL)
		{
			entry->whole = TRUE;
			/* the level ended, or a newer one was read, by who hears of it */
			if (self->world == NULL || self->n_states != state || play (self, entry))
				entry_free (entry);
			else
				g_queue_push_tail (&self->events, entry);
		}
		return TRUE;
	}
	/* Events: those that are known already are not played twice, a gap is told of.  In their
	 * order; what is about a thing that is not there yet waits.  A handler may end the
	 * level or read another message in the middle of it. */
	{
		g_autoptr(LrgFailureNet) keep = g_object_ref (self);
		guint64                  each = number - n;

		if (each > self->number)
			self->missing = TRUE;
		while ((entry = g_queue_pop_head (&entries)) != NULL)
		{
			each++;
			if (self->world == NULL || each <= self->number)
			{
				entry_free (entry);
				continue;
			}
			self->number = each;
			play_waiting (self, entry->guid, entry->name);
			if (self->world == NULL || play (self, entry))
				entry_free (entry);
			else
				g_queue_push_tail (&self->events, entry);
		}
		trim_waiting (self);
	}
	return TRUE;
}
