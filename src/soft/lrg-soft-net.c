/* lrg-soft-net.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A message is little endian: "LSOF", the version (u32), a kind (u32: 1 events, 2 state), which
 * host it is from (u64: another number each time one begins), its number (u64), how many entries follow (u32), and those: GUID, name, which component it is
 * (u32) and its state.  Nothing is believed: lengths are checked against what is left, states
 * by who reads them.
 */

#include "config.h"

#include <math.h>

#include <gio/gio.h>

#include "../lrg-log.h"
#include "../replay/lrg-state-buffer.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-cushion-component.h"
#include "lrg-inflatable-component.h"
#include "lrg-rod-component.h"
#include "lrg-soft-body-component.h"
#include "lrg-soft-level-private.h"
#include "lrg-soft-net.h"
#include "lrg-spring-component.h"

#define MAGIC   0x464f534cu            /* LSOF */
#define VERSION 2u                     /* another one for each change of what is sent */
#define MOST    (1u << 20)             /* things in a message; what of news does not fit goes with the next one */
#define LONGEST (1u << 26)             /* bytes of one of them */
#define NEWS    (0.005)                /* a strain that is worth telling */
#define KINDS   5u

enum { MESSAGE_EVENTS = 1, MESSAGE_STATE = 2 };

typedef struct
{
	gchar  *guid;
	gchar  *name;
	guint   kind;
	GBytes *what;
} Entry;

struct _LrgSoftNet
{
	GObject     parent_instance;
	LrgWorld3D *world;           /* weak */
	gboolean    host;
	guint64     number;          /* of the last message of events, told or heard */
	guint64     host_is;         /* which one that is; 0: nothing was heard yet */
	gboolean    missing;
	GPtrArray  *waiting;         /* Entry: of things that are not here, or not made yet; NULL: none */
};

G_DEFINE_FINAL_TYPE (LrgSoftNet, lrg_soft_net, G_TYPE_OBJECT)

static GType
get_kind (guint            kind,
          const SoftTold **out_told)
{
	switch (kind)
	{
	case 0: *out_told = _lrg_rod_component_told (); return LRG_TYPE_ROD_COMPONENT;
	case 1: *out_told = _lrg_spring_component_told (); return LRG_TYPE_SPRING_COMPONENT;
	case 2: *out_told = _lrg_soft_body_component_told (); return LRG_TYPE_SOFT_BODY_COMPONENT;
	case 3: *out_told = _lrg_cushion_component_told (); return LRG_TYPE_CUSHION_COMPONENT;
	default: *out_told = _lrg_inflatable_component_told (); return LRG_TYPE_INFLATABLE_COMPONENT;
	}
}

static void
entry_free (gpointer data)
{
	Entry *entry = data;

	if (entry == NULL)
		return;
	g_free (entry->guid);
	g_free (entry->name);
	g_clear_pointer (&entry->what, g_bytes_unref);
	g_free (entry);
}

static void
lrg_soft_net_dispose (GObject *object)
{
	LrgSoftNet *self = LRG_SOFT_NET (object);

	if (self->world != NULL && g_object_get_data (G_OBJECT (self->world), SOFT_NET_KEY) == self)
		g_object_set_data (G_OBJECT (self->world), SOFT_NET_KEY, NULL);
	g_clear_weak_pointer (&self->world);
	g_clear_pointer (&self->waiting, g_ptr_array_unref);
	G_OBJECT_CLASS (lrg_soft_net_parent_class)->dispose (object);
}

static void
lrg_soft_net_class_init (LrgSoftNetClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_soft_net_dispose;
}

static void
lrg_soft_net_init (LrgSoftNet *self)
{
}

LrgSoftNet *
lrg_soft_net_new (LrgWorld3D *world,
                  gboolean    host)
{
	LrgSoftNet *self;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	self = g_object_new (LRG_TYPE_SOFT_NET, NULL);
	g_set_weak_pointer (&self->world, world);
	self->host = host;
	self->missing = !host;
	/* a host that begins anew counts from 0 again, and nobody is to take that for old news */
	while (host && self->host_is == 0)
		self->host_is = ((guint64) g_random_int () << 32) | g_random_int ();
	g_object_set_data (G_OBJECT (world), SOFT_NET_KEY, self);
	return self;
}

gboolean
lrg_soft_net_is_host (LrgSoftNet *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_NET (self), FALSE);
	return self->host;
}

gboolean
lrg_soft_net_needs_state (LrgSoftNet *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_NET (self), FALSE);
	return self->missing;
}

/* ==== the host ==== */

/* What there is to tell; NULL: nothing. */
static GBytes *
pack (LrgSoftNet *self,
      guint       message)
{
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
	g_autoptr(GPtrArray)      entries = g_ptr_array_new_with_free_func (entry_free);
	guint                     kind, i;

	for (kind = 0; kind < KINDS && self->world != NULL; kind++)
	{
		const SoftTold       *told;
		const GType           type = get_kind (kind, &told);
		g_autoptr(GPtrArray)  things = lrg_world3d_find_with_component (self->world, type);

		for (i = 0; i < things->len && entries->len < MOST; i++)
		{
			LrgEntity3D               *entity = g_ptr_array_index (things, i);
			LrgComponent              *component = lrg_entity3d_get_component (entity, type);
			g_autoptr(LrgStateBuffer)  buffer = NULL;
			const gdouble              mark = told->get_mark (component);
			gdouble                   *known = g_object_get_data (G_OBJECT (component), SOFT_NET_KEY);
			Entry                     *entry;

			if (known == NULL)
			{
				known = g_new0 (gdouble, 1);
				g_object_set_data_full (G_OBJECT (component), SOFT_NET_KEY, known, g_free);
			}
			if (message == MESSAGE_EVENTS && fabs (mark - *known) < NEWS)
				continue;
			buffer = lrg_state_buffer_new ();
			if (!told->write (component, buffer))
				continue;
			/* a state goes to one of them: the others are still to be told */
			if (message == MESSAGE_EVENTS)
				*known = mark;
			entry = g_new0 (Entry, 1);
			entry->guid = g_strdup (lrg_entity3d_get_guid (entity) != NULL ? lrg_entity3d_get_guid (entity) : "");
			entry->name = g_strdup (lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "");
			entry->kind = kind;
			entry->what = lrg_state_buffer_to_bytes (buffer);
			g_ptr_array_add (entries, entry);
		}
	}
	if (entries->len >= MOST && message == MESSAGE_STATE)
		lrg_warning (LRG_LOG_DOMAIN_NET, "a level has more than %u soft things: the others are not told of", MOST);
	if (message == MESSAGE_EVENTS)
	{
		if (entries->len == 0)
			return NULL;
		self->number++;
	}
	lrg_state_buffer_write_uint32 (out, MAGIC);
	lrg_state_buffer_write_uint32 (out, VERSION);
	lrg_state_buffer_write_uint32 (out, message);
	lrg_state_buffer_write_uint64 (out, self->host_is);
	lrg_state_buffer_write_uint64 (out, self->number);
	lrg_state_buffer_write_uint32 (out, entries->len);
	for (i = 0; i < entries->len; i++)
	{
		const Entry  *entry = g_ptr_array_index (entries, i);
		gsize         size = 0;
		const guint8 *data = g_bytes_get_data (entry->what, &size);

		lrg_state_buffer_write_string (out, entry->guid);
		lrg_state_buffer_write_string (out, entry->name);
		lrg_state_buffer_write_uint32 (out, entry->kind);
		lrg_state_buffer_write_data (out, data, size);
	}
	return lrg_state_buffer_to_bytes (out);
}

GBytes *
lrg_soft_net_take_events (LrgSoftNet *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_NET (self) && self->host, NULL);
	return pack (self, MESSAGE_EVENTS);
}

GBytes *
lrg_soft_net_make_state (LrgSoftNet *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_NET (self) && self->host, NULL);
	return pack (self, MESSAGE_STATE);
}

/* ==== the guest ==== */

static gboolean
refuse (GError      **error,
        const gchar  *why)
{
	g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "a message about soft things: %s", why);
	return FALSE;
}

/* FALSE: it is not here, or not made yet */
static gboolean
play (LrgSoftNet  *self,
      const Entry *entry)
{
	LrgEntity3D               *thing = *entry->guid != '\0' ? lrg_world3d_find_by_guid (self->world, entry->guid) : NULL;
	const SoftTold            *told;
	const GType                type = get_kind (entry->kind, &told);
	LrgComponent              *component;
	g_autoptr(LrgStateBuffer)  buffer = NULL;

	if (thing == NULL && *entry->name != '\0')
		thing = lrg_world3d_find_by_name (self->world, entry->name);
	component = thing != NULL ? lrg_entity3d_get_component (thing, type) : NULL;
	if (component == NULL)
		return FALSE;
	buffer = lrg_state_buffer_new_from_bytes (entry->what);
	if (!told->read (component, buffer))
	{
		g_autoptr(LrgStateBuffer) own = lrg_state_buffer_new ();

		if (!told->write (component, own))
			return FALSE;
		/* it is here, and is another one than there: asking again would bring the same */
		lrg_debug (LRG_LOG_DOMAIN_NET, "\"%s\" is made otherwise than that of the host", entry->name);
	}
	return TRUE;
}

/* What has nobody to go to yet is kept; only the last of each thing. */
static void
keep (LrgSoftNet *self,
      Entry      *entry)
{
	guint i;

	if (self->waiting == NULL)
		self->waiting = g_ptr_array_new_with_free_func (entry_free);
	for (i = 0; i < self->waiting->len; i++)
	{
		const Entry *old = g_ptr_array_index (self->waiting, i);

		if (old->kind == entry->kind && g_str_equal (old->guid, entry->guid) && g_str_equal (old->name, entry->name))
		{
			g_ptr_array_remove_index (self->waiting, i);
			break;
		}
	}
	g_ptr_array_add (self->waiting, entry);
}

void
_lrg_soft_net_catch_up (LrgWorld3D *level)
{
	LrgSoftNet *self = g_object_get_data (G_OBJECT (level), SOFT_NET_KEY);
	guint       i;

	if (G_LIKELY (self == NULL || self->waiting == NULL))
		return;
	for (i = self->waiting->len; i-- > 0;)
		if (play (self, g_ptr_array_index (self->waiting, i)))
			g_ptr_array_remove_index (self->waiting, i);
	if (self->waiting->len == 0)
		g_clear_pointer (&self->waiting, g_ptr_array_unref);
}

gboolean
lrg_soft_net_apply (LrgSoftNet  *self,
                    GBytes      *bytes,
                    GError     **error)
{
	g_autoptr(LrgStateBuffer) in = NULL;
	g_autoptr(GPtrArray)      entries = g_ptr_array_new_with_free_func (entry_free);
	guint32                   message, n, i;
	guint64                   number, host_is;

	g_return_val_if_fail (LRG_IS_SOFT_NET (self) && !self->host && bytes != NULL, FALSE);
	in = lrg_state_buffer_new_from_bytes (bytes);
	if (lrg_state_buffer_read_uint32 (in) != MAGIC)
		return refuse (error, "it is none");
	if (lrg_state_buffer_read_uint32 (in) != VERSION)
		return refuse (error, "it is of another version");
	message = lrg_state_buffer_read_uint32 (in);
	host_is = lrg_state_buffer_read_uint64 (in);
	number = lrg_state_buffer_read_uint64 (in);
	n = lrg_state_buffer_read_uint32 (in);
	if ((message != MESSAGE_EVENTS && message != MESSAGE_STATE) || n > MOST || host_is == 0 || !lrg_state_buffer_check (in, NULL))
		return refuse (error, "its head makes no sense");
	for (i = 0; i < n; i++)
	{
		Entry *entry = g_new0 (Entry, 1);

		g_ptr_array_add (entries, entry);
		entry->guid = lrg_state_buffer_read_string (in);
		entry->name = lrg_state_buffer_read_string (in);
		entry->kind = lrg_state_buffer_read_uint32 (in);
		entry->what = lrg_state_buffer_read_data (in);
		if (!lrg_state_buffer_check (in, NULL) || entry->guid == NULL || entry->name == NULL || entry->what == NULL || entry->kind >= KINDS ||
		    g_bytes_get_size (entry->what) > LONGEST || !g_utf8_validate (entry->guid, -1, NULL) || !g_utf8_validate (entry->name, -1, NULL))
			return refuse (error, "it breaks off");
	}
	if (self->host_is != 0 && host_is != self->host_is)
	{
		/* another host: what is known of the last one says nothing about it */
		if (message == MESSAGE_EVENTS)
		{
			self->missing = TRUE;
			return TRUE;
		}
		self->number = 0;
	}
	self->host_is = host_is;
	/* older than what is known: it was on its way too long */
	if (self->world == NULL || number < self->number || (message == MESSAGE_EVENTS && number == self->number))
		return TRUE;
	if (message == MESSAGE_EVENTS && number > self->number + 1u)
		self->missing = TRUE;
	if (message == MESSAGE_STATE)
	{
		self->missing = FALSE;
		g_clear_pointer (&self->waiting, g_ptr_array_unref);
	}
	for (i = 0; i < n; i++)
	{
		Entry *entry = g_ptr_array_index (entries, i);

		if (play (self, entry))
			continue;
		/* it may still come, or be switched on again */
		keep (self, entry);
		entries->pdata[i] = NULL;
	}
	self->number = number;
	return TRUE;
}
