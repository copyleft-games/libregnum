/* lrg-electric-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgElectricNet.
 *
 * A message is little endian, as LrgStateBuffer writes: "LPWR" (u32), the version
 * (u8), a kind (u8: 1 events, 2 state), its number (u64), then
 *
 *   u32 parts    string name, from, to, u8 kind, u8 flags, f64 where, volts, ohms,
 *                watts, worn, burnt, level, two temperatures
 *   u32 blocks   string name, f64 value
 *
 * The host does not listen to who switches what, but compares: whatever way a part
 * came to be as it is, it is told once. The message is read to its end before
 * anything changes, and nothing in it is believed.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../replay/lrg-state-buffer.h"
#include "lrg-electric-net.h"
#include "lrg-wiring-private.h"

#define NET_KEY       "lrg-electric-net"
#define MAGIC         0x5257504cu          /* LPWR */
#define VERSION       1u                   /* another one for each change of what is sent */
#define KIND_EVENTS   1u
#define KIND_STATE    2u
#define MOST_PARTS    65536u
#define MOST_NAME     1024u
#define LEAST_KELVIN  1.0                  /* as a saved installation has it */
#define MOST_KELVIN   6000.0
#define VALUE_BY      0.01                 /* share by which a value of a block has to change to be told */

#define FLAG_CLOSED   (1u << 0)
#define FLAG_BROKEN   (1u << 1)
#define FLAG_HARM     (2)                  /* three bits from here */
#define FLAG_OPENED   (1u << 5)            /* it opened by itself */
#define FLAG_ALL      (0x3fu)

typedef struct
{
	gchar         *name;
	gchar         *from;                   /* never NULL, nor is to */
	gchar         *to;
	LrgWiringKept  is;
	guint          flags;
	guint          news;                   /* a guest: harm that it has not had */
	gdouble        volts;
	gdouble        ohms;
	gdouble        watts;
} Entry;

typedef struct
{
	gchar   *name;
	gdouble  value;
} Signal;

struct _LrgElectricNet
{
	GObject     parent_instance;

	LrgWiring  *wiring;
	gboolean    host;
	guint64     number;       /* of the last message made, or taken in */
	/* the host: what the guests were told */
	GHashTable *told;         /* name -> Entry */
	GHashTable *by_itself;    /* names of what opened by itself */
	GHashTable *changed;      /* names of blocks */
	GHashTable *values;       /* name of a block -> gdouble, as it was told */
};

G_DEFINE_FINAL_TYPE (LrgElectricNet, lrg_electric_net, G_TYPE_OBJECT)

static void
entry_free (gpointer data)
{
	Entry *entry = data;

	g_free (entry->name);
	g_free (entry->from);
	g_free (entry->to);
	g_free (entry);
}

static void
signal_free (gpointer data)
{
	g_free (((Signal *) data)->name);
	g_free (data);
}

/* ==========================================================================
 * The host
 * ========================================================================== */

static Entry *
look (LrgWiring *wiring,
      guint      id)
{
	Entry         *entry = g_new0 (Entry, 1);
	LrgWiringPart  part;

	if (!_lrg_wiring_keep (wiring, id, &entry->is) || !lrg_wiring_get (wiring, id, &part))
	{
		entry_free (entry);
		return NULL;
	}
	entry->name = g_strdup (lrg_wiring_get_name (wiring, id));
	entry->from = g_strdup (part.from != NULL ? part.from : "");
	entry->to = g_strdup (part.to != NULL ? part.to : "");
	entry->flags = (entry->is.now.closed ? FLAG_CLOSED : 0u) | (entry->is.now.broken ? FLAG_BROKEN : 0u) |
	               (entry->is.harm << FLAG_HARM);
	/* what a motor makes by turning is worked out by everybody */
	if (part.kind != LRG_WIRING_KIND_MOTOR)
	{
		entry->volts = part.volts;
		entry->ohms = part.ohms;
	}
	entry->watts = part.watts;
	return entry;
}

static gboolean
is_same (const Entry *a,
         const Entry *b)
{
	return a->flags == b->flags && a->is.kind == b->is.kind && a->is.where == b->is.where &&
	       a->volts == b->volts && a->ohms == b->ohms && a->watts == b->watts &&
	       strcmp (a->from, b->from) == 0 && strcmp (a->to, b->to) == 0;
}

static void
write_entry (LrgStateBuffer *out,
             const Entry    *entry,
             guint           flags)
{
	lrg_state_buffer_write_string (out, entry->name);
	lrg_state_buffer_write_string (out, entry->from);
	lrg_state_buffer_write_string (out, entry->to);
	lrg_state_buffer_write_uint8 (out, (guint8) entry->is.kind);
	lrg_state_buffer_write_uint8 (out, (guint8) flags);
	lrg_state_buffer_write_double (out, entry->is.where);
	lrg_state_buffer_write_double (out, entry->volts);
	lrg_state_buffer_write_double (out, entry->ohms);
	lrg_state_buffer_write_double (out, entry->watts);
	lrg_state_buffer_write_double (out, entry->is.now.worn);
	lrg_state_buffer_write_double (out, entry->is.burnt);
	lrg_state_buffer_write_double (out, entry->is.now.level);
	lrg_state_buffer_write_double (out, entry->is.kelvin[0]);
	lrg_state_buffer_write_double (out, entry->is.kelvin[1]);
}

static void
write_head (LrgElectricNet *self,
            LrgStateBuffer *out,
            guint           kind)
{
	lrg_state_buffer_write_uint32 (out, MAGIC);
	lrg_state_buffer_write_uint8 (out, VERSION);
	lrg_state_buffer_write_uint8 (out, (guint8) kind);
	lrg_state_buffer_write_uint64 (out, ++self->number);
}

/* What is worth telling of values that go up and down without going on or off */
static void
find_drifted (LrgElectricNet *self)
{
	LrgControlNet *controls = lrg_wiring_get_controls (self->wiring);
	g_auto(GStrv)  names = lrg_control_net_list (controls);
	guint          i;

	for (i = 0; names != NULL && names[i] != NULL; i++)
	{
		const gdouble *before = g_hash_table_lookup (self->values, names[i]);
		gdouble        value = 0.0;

		if (lrg_control_net_get (controls, names[i], &value) &&
		    (before == NULL || fabs (value - *before) > VALUE_BY * MAX (fabs (*before), 1.0)))
			g_hash_table_add (self->changed, g_strdup (names[i]));
	}
}

/* That is what the guests have from now on */
static void
keep_value (LrgElectricNet *self,
            const gchar    *name)
{
	gdouble value = 0.0;

	if (lrg_control_net_get (lrg_wiring_get_controls (self->wiring), name, &value))
		g_hash_table_replace (self->values, g_strdup (name), g_memdup2 (&value, sizeof value));
}

static void
write_blocks (LrgElectricNet *self,
              LrgStateBuffer *out,
              gboolean        whole)
{
	LrgControlNet  *controls = lrg_wiring_get_controls (self->wiring);
	g_auto(GStrv)   names = lrg_control_net_list (controls);
	guint32         n = 0;
	guint           i;

	for (i = 0; names != NULL && names[i] != NULL; i++)
		if (whole || g_hash_table_contains (self->changed, names[i]))
			n++;
	lrg_state_buffer_write_uint32 (out, n);
	for (i = 0; names != NULL && names[i] != NULL; i++)
		if (whole || g_hash_table_contains (self->changed, names[i]))
		{
			gdouble value = 0.0;

			(void) lrg_control_net_get (controls, names[i], &value);
			lrg_state_buffer_write_string (out, names[i]);
			lrg_state_buffer_write_double (out, value);
			/* a state may get lost, and then it was told to nobody */
			if (!whole)
				keep_value (self, names[i]);
		}
	if (!whole)
		g_hash_table_remove_all (self->changed);
}

GBytes *
lrg_electric_net_take_events (LrgElectricNet *self)
{
	g_autoptr(LrgStateBuffer) out = NULL;
	g_autoptr(GPtrArray)      entries = NULL;
	g_autofree guint         *ids = NULL;
	guint                     n = 0;
	guint                     i;

	g_return_val_if_fail (LRG_IS_ELECTRIC_NET (self), NULL);
	g_return_val_if_fail (self->host, NULL);

	find_drifted (self);
	entries = g_ptr_array_new ();
	ids = lrg_wiring_list (self->wiring, &n);
	for (i = 0; i < n; i++)
	{
		Entry       *now = look (self->wiring, ids[i]);
		const Entry *before = now != NULL ? g_hash_table_lookup (self->told, now->name) : NULL;

		if (now == NULL)
			continue;
		if (before != NULL && is_same (now, before) && !g_hash_table_contains (self->by_itself, now->name))
		{
			entry_free (now);
			continue;
		}
		g_hash_table_replace (self->told, now->name, now);
		g_ptr_array_add (entries, now);
	}
	if (entries->len == 0 && g_hash_table_size (self->changed) == 0)
	{
		/* what opened may have been taken away in the same step */
		g_hash_table_remove_all (self->by_itself);
		return NULL;
	}
	out = lrg_state_buffer_new ();
	write_head (self, out, KIND_EVENTS);
	lrg_state_buffer_write_uint32 (out, entries->len);
	for (i = 0; i < entries->len; i++)
	{
		const Entry *entry = g_ptr_array_index (entries, i);

		write_entry (out, entry, entry->flags | (g_hash_table_contains (self->by_itself, entry->name) ? FLAG_OPENED : 0u));
	}
	write_blocks (self, out, FALSE);
	g_hash_table_remove_all (self->by_itself);
	return lrg_state_buffer_to_bytes (out);
}

GBytes *
lrg_electric_net_make_state (LrgElectricNet *self)
{
	g_autoptr(LrgStateBuffer) out = NULL;
	g_autoptr(GPtrArray)      entries = NULL;
	g_autofree guint         *ids = NULL;
	guint                     n = 0;
	guint                     i;

	g_return_val_if_fail (LRG_IS_ELECTRIC_NET (self), NULL);
	g_return_val_if_fail (self->host, NULL);

	entries = g_ptr_array_new_with_free_func (entry_free);
	ids = lrg_wiring_list (self->wiring, &n);
	for (i = 0; i < n; i++)
	{
		Entry *now = look (self->wiring, ids[i]);

		if (now != NULL)
			g_ptr_array_add (entries, now);
	}
	out = lrg_state_buffer_new ();
	write_head (self, out, KIND_STATE);
	lrg_state_buffer_write_uint32 (out, entries->len);
	for (i = 0; i < entries->len; i++)
		write_entry (out, g_ptr_array_index (entries, i), ((const Entry *) g_ptr_array_index (entries, i))->flags);
	write_blocks (self, out, TRUE);
	return lrg_state_buffer_to_bytes (out);
}

static void
on_opened (LrgWiring   *wiring,
           guint        id,
           const gchar *name,
           gpointer     data)
{
	LrgElectricNet *self = data;

	(void) wiring;
	(void) id;
	g_hash_table_add (self->by_itself, g_strdup (name));
}

static void
on_changed (LrgControlNet *controls,
            const gchar   *name,
            gdouble        value,
            gpointer       data)
{
	LrgElectricNet *self = data;

	(void) controls;
	(void) value;
	g_hash_table_add (self->changed, g_strdup (name));
}

/* ==========================================================================
 * The guest
 * ========================================================================== */

static gboolean
is_from (gdouble value,
         gdouble least,
         gdouble most)
{
	return isfinite (value) && value >= least && value <= most;
}

static gchar *
read_name (LrgStateBuffer *in)
{
	gchar *name = lrg_state_buffer_read_string (in);

	if (name != NULL && *name != '\0' && strlen (name) <= MOST_NAME && g_utf8_validate (name, -1, NULL))
		return name;
	g_free (name);
	return NULL;
}

/* What it is joined to: that may be nothing, but it is always there */
static gchar *
read_end (LrgStateBuffer *in)
{
	gchar *text = lrg_state_buffer_read_string (in);

	if (text != NULL && strlen (text) <= MOST_NAME && g_utf8_validate (text, -1, NULL))
		return text;
	g_free (text);
	return NULL;
}

/* Whether a part of that kind can be like that */
static gboolean
is_possible (const Entry *entry)
{
	const gboolean cable = entry->is.kind == LRG_WIRING_KIND_CABLE;

	/* what has melted or burnt out is open; a harmed cable need not be */
	if (cable)
		return entry->is.now.broken == (entry->is.harm != 0);
	return entry->is.harm == 0 &&
	       (!entry->is.now.broken || (!entry->is.now.closed && (entry->is.kind == LRG_WIRING_KIND_FUSE || entry->is.kind == LRG_WIRING_KIND_LAMP)));
}

static Entry *
read_entry (LrgStateBuffer *in)
{
	Entry *entry = g_new0 (Entry, 1);

	entry->name = read_name (in);
	entry->from = read_end (in);
	entry->to = read_end (in);
	entry->is.kind = (LrgWiringKind) lrg_state_buffer_read_uint8 (in);
	entry->flags = lrg_state_buffer_read_uint8 (in);
	entry->is.where = lrg_state_buffer_read_double (in);
	entry->volts = lrg_state_buffer_read_double (in);
	entry->ohms = lrg_state_buffer_read_double (in);
	entry->watts = lrg_state_buffer_read_double (in);
	entry->is.now.worn = lrg_state_buffer_read_double (in);
	entry->is.burnt = lrg_state_buffer_read_double (in);
	entry->is.now.level = lrg_state_buffer_read_double (in);
	entry->is.kelvin[0] = lrg_state_buffer_read_double (in);
	entry->is.kelvin[1] = lrg_state_buffer_read_double (in);
	entry->is.now.closed = (entry->flags & FLAG_CLOSED) != 0;
	entry->is.now.broken = (entry->flags & FLAG_BROKEN) != 0;
	entry->is.harm = (entry->flags >> FLAG_HARM) & 7u;
	if (entry->name == NULL || entry->from == NULL || entry->to == NULL || !lrg_state_buffer_check (in, NULL) || (guint) entry->is.kind > LRG_WIRING_KIND_MOTOR ||
	    (entry->flags & ~FLAG_ALL) != 0 || !is_from (entry->is.where, 0.0, 1.0) || !is_from (entry->is.now.worn, 0.0, 1.0) ||
	    !is_from (entry->is.burnt, 0.0, 1.0) || !is_from (entry->is.now.level, 0.0, 1.0) ||
	    !is_from (entry->is.kelvin[0], LEAST_KELVIN, MOST_KELVIN) || !is_from (entry->is.kelvin[1], LEAST_KELVIN, MOST_KELVIN) ||
	    !isfinite (entry->volts) || !is_from (entry->ohms, 0.0, G_MAXDOUBLE) || !is_from (entry->watts, 0.0, G_MAXDOUBLE) ||
	    !is_possible (entry))
	{
		entry_free (entry);
		return NULL;
	}
	return entry;
}

/* What has happened to it here by this is left in its flags, as the news of it. */
static void
take_entry (LrgElectricNet *self,
            Entry          *entry,
            gboolean        whole)
{
	const guint   id = lrg_wiring_find (self->wiring, entry->name);
	LrgWiringPart part;
	LrgWiringKept before;

	if (id == 0 || !lrg_wiring_get (self->wiring, id, &part) || part.kind != entry->is.kind ||
	    !_lrg_wiring_keep (self->wiring, id, &before))
	{
		entry->news = 0;
		return;
	}
	entry->news = entry->is.harm & ~before.harm;
	/* a state does not know how it came to that: whatever is open now opened */
	if (whole && before.now.closed && !entry->is.now.closed &&
	    (part.kind == LRG_WIRING_KIND_FUSE || part.kind == LRG_WIRING_KIND_BREAKER || part.kind == LRG_WIRING_KIND_RESIDUAL || part.kind == LRG_WIRING_KIND_LAMP))
		entry->flags |= FLAG_OPENED;
	(void) lrg_wiring_join (self->wiring, id, *entry->from != '\0' ? entry->from : NULL, *entry->to != '\0' ? entry->to : NULL);
	/* its filament is as hot as what flowed here made it */
	entry->is.now.kelvin = before.now.kelvin;
	if (part.kind != LRG_WIRING_KIND_MOTOR)
	{
		if (part.volts != entry->volts)
			(void) lrg_wiring_set_volts (self->wiring, id, entry->volts);
		if (part.ohms != entry->ohms)
			(void) lrg_wiring_set_ohms (self->wiring, id, entry->ohms);
	}
	if (part.watts != entry->watts)
		(void) lrg_wiring_set_watts (self->wiring, id, entry->watts);
	_lrg_wiring_tell (self->wiring, id, &entry->is);
}

gboolean
lrg_electric_net_apply (LrgElectricNet  *self,
                        GBytes          *message,
                        GError         **error)
{
	g_autoptr(LrgStateBuffer) in = NULL;
	g_autoptr(GPtrArray)      entries = NULL;
	g_autoptr(GPtrArray)      blocks = NULL;
	guint                     version;
	guint                     kind;
	guint64                   number;
	guint32                   n;
	guint32                   i;

	g_return_val_if_fail (LRG_IS_ELECTRIC_NET (self), FALSE);
	g_return_val_if_fail (!self->host, FALSE);
	g_return_val_if_fail (message != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	in = lrg_state_buffer_new_from_bytes (message);
	if (lrg_state_buffer_read_uint32 (in) != MAGIC)
		goto damaged;
	version = lrg_state_buffer_read_uint8 (in);
	if (version != VERSION && lrg_state_buffer_check (in, NULL))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "The message has version %u, this is version %u", version, VERSION);
		return FALSE;
	}
	kind = lrg_state_buffer_read_uint8 (in);
	number = lrg_state_buffer_read_uint64 (in);
	n = lrg_state_buffer_read_uint32 (in);
	if (!lrg_state_buffer_check (in, NULL) || (kind != KIND_EVENTS && kind != KIND_STATE) || n > MOST_PARTS)
		goto damaged;
	entries = g_ptr_array_new_with_free_func (entry_free);
	for (i = 0; i < n; i++)
	{
		Entry *entry = read_entry (in);

		if (entry == NULL)
			goto damaged;
		g_ptr_array_add (entries, entry);
	}
	n = lrg_state_buffer_read_uint32 (in);
	if (!lrg_state_buffer_check (in, NULL) || n > MOST_PARTS)
		goto damaged;
	blocks = g_ptr_array_new_with_free_func (signal_free);
	for (i = 0; i < n; i++)
	{
		Signal *signal = g_new0 (Signal, 1);

		g_ptr_array_add (blocks, signal);
		signal->name = read_name (in);
		signal->value = lrg_state_buffer_read_double (in);
		if (signal->name == NULL || !lrg_state_buffer_check (in, NULL) || !isfinite (signal->value))
			goto damaged;
	}
	if (lrg_state_buffer_get_remaining (in) != 0)
		goto damaged;

	/* older than a state that has it in it already */
	if (number <= self->number)
		return TRUE;
	self->number = number;
	g_object_ref (self);
	_lrg_wiring_set_told (self->wiring, TRUE, TRUE);
	for (i = 0; i < entries->len; i++)
		take_entry (self, g_ptr_array_index (entries, i), kind == KIND_STATE);
	_lrg_wiring_set_told (self->wiring, TRUE, FALSE);
	/* all is as it is there now: last, whoever hears of it may do anything */
	for (i = 0; i < blocks->len && self->wiring != NULL; i++)
	{
		const Signal *signal = g_ptr_array_index (blocks, i);

		_lrg_control_net_tell (lrg_wiring_get_controls (self->wiring), signal->name, signal->value);
	}
	for (i = 0; i < entries->len && self->wiring != NULL; i++)
	{
		const Entry *entry = g_ptr_array_index (entries, i);

		_lrg_wiring_say (self->wiring, entry->name, (entry->flags & FLAG_OPENED) != 0, entry->news);
	}
	g_object_unref (self);
	return TRUE;

damaged:
	g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "This is no message about an installation, or a damaged one");
	return FALSE;
}

gboolean
lrg_electric_net_is_host (LrgElectricNet *self)
{
	g_return_val_if_fail (LRG_IS_ELECTRIC_NET (self), FALSE);

	return self->host;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_electric_net_dispose (GObject *object)
{
	LrgElectricNet *self = LRG_ELECTRIC_NET (object);

	if (self->wiring != NULL)
	{
		g_signal_handlers_disconnect_by_data (self->wiring, self);
		g_signal_handlers_disconnect_by_data (lrg_wiring_get_controls (self->wiring), self);
		if (!self->host)
			_lrg_wiring_set_told (self->wiring, FALSE, FALSE);
		g_object_set_data (G_OBJECT (self->wiring), NET_KEY, NULL);
	}
	g_clear_object (&self->wiring);
	G_OBJECT_CLASS (lrg_electric_net_parent_class)->dispose (object);
}

static void
lrg_electric_net_finalize (GObject *object)
{
	LrgElectricNet *self = LRG_ELECTRIC_NET (object);

	g_clear_pointer (&self->told, g_hash_table_unref);
	g_clear_pointer (&self->by_itself, g_hash_table_unref);
	g_clear_pointer (&self->changed, g_hash_table_unref);
	g_clear_pointer (&self->values, g_hash_table_unref);
	G_OBJECT_CLASS (lrg_electric_net_parent_class)->finalize (object);
}

static void
lrg_electric_net_class_init (LrgElectricNetClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_electric_net_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_electric_net_finalize;
}

static void
lrg_electric_net_init (LrgElectricNet *self)
{
	/* the key is the name inside the entry */
	self->told = g_hash_table_new_full (g_str_hash, g_str_equal, NULL, entry_free);
	self->by_itself = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	self->changed = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	self->values = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
}

LrgElectricNet *
lrg_electric_net_new (LrgWiring *wiring,
                      gboolean   host)
{
	LrgElectricNet *self;

	g_return_val_if_fail (LRG_IS_WIRING (wiring), NULL);
	g_return_val_if_fail (g_object_get_data (G_OBJECT (wiring), NET_KEY) == NULL, NULL);

	self = g_object_new (LRG_TYPE_ELECTRIC_NET, NULL);
	self->wiring = g_object_ref (wiring);
	self->host = host != FALSE;
	g_object_set_data (G_OBJECT (wiring), NET_KEY, self);
	if (self->host)
	{
		g_autofree guint *ids = NULL;
		g_auto(GStrv)     names = NULL;
		guint             n = 0;
		guint             i;

		g_signal_connect (wiring, "opened", G_CALLBACK (on_opened), self);
		g_signal_connect (lrg_wiring_get_controls (wiring), "changed", G_CALLBACK (on_changed), self);
		/* who joins gets a state: only what happens from here on is news */
		ids = lrg_wiring_list (wiring, &n);
		for (i = 0; i < n; i++)
		{
			Entry *now = look (wiring, ids[i]);

			if (now != NULL)
				g_hash_table_replace (self->told, now->name, now);
		}
		names = lrg_control_net_list (lrg_wiring_get_controls (wiring));
		for (i = 0; names != NULL && names[i] != NULL; i++)
			keep_value (self, names[i]);
	}
	else
		_lrg_wiring_set_told (wiring, TRUE, FALSE);
	return self;
}
