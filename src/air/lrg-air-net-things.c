/* lrg-air-net-things.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Feet, guns, fires and smoke of an LrgAirNet: messages of kind 3.
 *
 * All of them are LrgSimStateful already, so what is sent is always such a state, of one
 * component and with the time it is of.  What makes a noise, a print or a bullet is told by the
 * state just before it, and a guest lets the same come of it.
 *
 * After the head of lrg-air-net.c comes: number (u32), part and parts (u32, of a set for one guest;
 * 0 and 0 for what goes to all, which @number counts), then records until the end: what (u8,
 * Kind), how (u8, AirNetHow), GUID and name (u32 size, bytes), time (double), size of all of the
 * state, place of this piece and its size (u32), and the piece.  A state that does not fit into
 * a message goes on in the next one.  All little endian.
 *
 * Nothing in a message is believed.  It is read to its end, and each state is tried on its component,
 * which gets its own back, before anything is kept.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../explosive/lrg-blowout-component.h"
#include "../explosive/lrg-grenade-component.h"
#include "../explosive/lrg-smoke-component.h"
#include "../explosive/lrg-sprayer-component.h"
#include "../firearm/lrg-firearm-component-private.h"
#include "../flame/lrg-flame-component.h"
#include "../flame/lrg-open-air-private.h"
#include "../flame/lrg-smoke-veil-private.h"
#include "../foot/lrg-sole-marks-private.h"
#include "../foot/lrg-walker-component.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-air-names-private.h"
#include "lrg-air-net-private.h"

#define HEARD_KEY   "lrg-air-net-heard"
#define MOST_WAIT   4096u                  /* records that wait to be played */
#define MOST_BYTES  (8u << 20)             /* and the bytes in them */
#define MOST_STATE  (1u << 20)             /* of one component */
#define MOST_NAME   300u
#define MOST_NAMES  400u                   /* both of a component, so that a piece fits into the least message */
#define MOST_PARTS  65536u
#define MOST_AHEAD  60.0                   /* s that a record is later than its message */
#define BEGUN_ANEW  10.0                   /* s back: the host has another clock */
#define LONGEST     5.0                    /* s that something waits for whom it is of */
#define POSE        36u                    /* bytes: place, way and up of a muzzle */

typedef enum
{
	KIND_WALKER,
	KIND_FIREARM,
	KIND_FLAME,
	KIND_SMOKE,
	KIND_SPRAYER,
	KIND_GRENADE,
	KIND_BLOWOUT,
	N_COMPONENTS,
	KIND_VEIL = N_COMPONENTS,              /* of the level */
	KIND_AIR,
	N_KINDS
} Kind;

typedef struct
{
	Kind          kind;
	AirNetHow     how;
	gchar        *guid;
	gchar        *name;
	gdouble       time;                /* of the host */
	GBytes       *state;               /* with a pose before it, of a gun that DOES */
	LrgComponent *of;                  /* guest: weak */
} Record;

/* A state that is still coming in. */
typedef struct
{
	Record     *record;                /* or NULL */
	GByteArray *bytes;
	guint32     whole;
} Pieces;

/* What was sent of a component. */
typedef struct
{
	guint32 word;
	guint64 sum;
	guint   round;
	gboolean has_sum;
} Sent;

struct _AirNetThings
{
	LrgAirNet  *net;                   /* it owns this */

	/* the host */
	GPtrArray  *news;                  /* Record: to be sent */
	GHashTable *sent;                  /* LrgComponent -> Sent */
	guint       round;
	guint32     number;                /* of the last message to all */
	guint64     level_sums[2];         /* of smoke and air, as they were sent */

	/* a guest */
	GQueue      waiting;               /* Record */
	gsize       n_bytes;
	Pieces      pieces[2];             /* of messages to all, and of a set */
	gboolean    heard_any;
	gdouble     heard_time;
	guint32     heard;                 /* the last number */
	gboolean    lacks;                 /* what @missing says, or a first set */
	guint32     missing;               /* the last number that did not come */
	guint32     set_number;
	gdouble     set_time;
	guint32     set_parts;             /* 0: none is coming in */
	guint32     set_next;
	gdouble     level_heard[2];        /* host's time of the last smoke and air */
};

static GType
type_of (Kind kind)
{
	switch (kind)
	{
	case KIND_WALKER:  return LRG_TYPE_WALKER_COMPONENT;
	case KIND_FIREARM: return LRG_TYPE_FIREARM_COMPONENT;
	case KIND_FLAME:   return LRG_TYPE_FLAME_COMPONENT;
	case KIND_SMOKE:   return LRG_TYPE_SMOKE_COMPONENT;
	case KIND_SPRAYER: return LRG_TYPE_SPRAYER_COMPONENT;
	case KIND_GRENADE: return LRG_TYPE_GRENADE_COMPONENT;
	case KIND_BLOWOUT: return LRG_TYPE_BLOWOUT_COMPONENT;
	case KIND_VEIL:
	case KIND_AIR:
	case N_KINDS:
	default:           return G_TYPE_INVALID;
	}
}

static gint
kind_of (LrgComponent *component)
{
	guint k;

	for (k = 0; k < N_COMPONENTS; k++)
		if (G_TYPE_CHECK_INSTANCE_TYPE (component, type_of ((Kind) k)))
			return (gint) k;
	return -1;
}

static void
record_free (Record *record)
{
	g_free (record->guid);
	g_free (record->name);
	g_clear_pointer (&record->state, g_bytes_unref);
	g_clear_weak_pointer (&record->of);
	g_free (record);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Record, record_free)

static void
pieces_clear (Pieces *self)
{
	g_clear_pointer (&self->record, record_free);
	g_clear_pointer (&self->bytes, g_byte_array_unref);
	self->whole = 0;
}

/* ==========================================================================
 * States
 * ========================================================================== */

/* @all: with what a guest works out by itself as well, for one who has just come */
static GBytes *
save (gpointer stateful,
      gboolean all)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	if (!all && LRG_IS_FIREARM_COMPONENT (stateful))
		_lrg_firearm_component_save_short (LRG_FIREARM_COMPONENT (stateful), buffer);
	else
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (stateful), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

gboolean
_lrg_air_net_load (gpointer  stateful,
                   GBytes   *state)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (state);
	g_autoptr(GBytes)         before = NULL;
	g_autoptr(LrgStateBuffer) back = NULL;

	before = save (stateful, TRUE);
	if (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (stateful), buffer, NULL) && lrg_state_buffer_get_remaining (buffer) == 0)
		return TRUE;
	/* something comes after it */
	back = lrg_state_buffer_new_from_bytes (before);
	(void) lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (stateful), back, NULL);
	return FALSE;
}

/* What has to be told at once when it is another than it was. */
static guint32
word_of (Kind          kind,
         LrgComponent *component)
{
	gboolean        on = FALSE;
	LrgBlowoutState well;

	switch (kind)
	{
	case KIND_FIREARM:
		return _lrg_firearm_component_get_word (LRG_FIREARM_COMPONENT (component));
	case KIND_FLAME:
		return (guint32) lrg_flame_component_get_phase (LRG_FLAME_COMPONENT (component));
	case KIND_SMOKE:
		g_object_get (component, "smoking", &on, NULL);
		return on ? 1u : 0u;
	case KIND_SPRAYER:
		g_object_get (component, "on", &on, NULL);
		return on ? 1u : 0u;
	case KIND_GRENADE:
		g_object_get (component, "armed", &on, NULL);
		return (on ? 1u : 0u) | (lrg_grenade_component_has_gone_off (LRG_GRENADE_COMPONENT (component)) ? 2u : 0u);
	case KIND_BLOWOUT:
		lrg_blowout_component_get_state (LRG_BLOWOUT_COMPONENT (component), &well);
		return well.lit ? 1u : 0u;
	/* feet tell of each step themselves */
	case KIND_WALKER:
	case KIND_VEIL:
	case KIND_AIR:
	case N_KINDS:
	default:
		return 0;
	}
}

/* ==========================================================================
 * The host
 * ========================================================================== */

gboolean
_lrg_air_net_tells (LrgWorld3D *world)
{
	AirNetThings *self = _lrg_air_net_get_things (world);

	return self != NULL && lrg_air_net_is_host (self->net);
}

static Record *
record_new (AirNetThings *self,
            AirNames     *names,
            LrgComponent *component,
            Kind          kind,
            AirNetHow     how,
            gdouble       time,
            GBytes       *state)
{
	Record      *record = g_new0 (Record, 1);
	LrgEntity3D *entity = component != NULL ? lrg_component_get_entity (component) : NULL;

	(void) self;
	record->kind = kind;
	record->how = how;
	record->time = time;
	record->state = g_bytes_ref (state);
	if (entity != NULL)
	{
		const gchar *name = _lrg_air_names_get (names, entity);

		record->guid = g_strdup (lrg_entity3d_ensure_guid (entity));
		/* one that is too long would not be read: the GUID has to do */
		if (name != NULL && strlen (name) <= MOST_NAME && strlen (name) + strlen (record->guid) <= MOST_NAMES)
			record->name = g_strdup (name);
	}
	return record;
}

void
_lrg_air_net_tell_thing (LrgComponent     *component,
                         gdouble           time,
                         const AirNetShot *shot)
{
	LrgWorld3D         *world = lrg_component_get_world3d (component);
	const gint          kind = kind_of (component);
	AirNetThings       *self;
	g_autoptr(AirNames) names = NULL;
	g_autoptr(GBytes)   state = NULL;

	if (kind < 0 || !_lrg_air_net_tells (world))
		return;
	self = _lrg_air_net_get_things (world);
	/* a gun that is nowhere makes no shot */
	if (shot != NULL && !isfinite (shot->at[0] + shot->at[1] + shot->at[2]))
		return;
	state = save (component, FALSE);
	if (shot != NULL)
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autoptr(GBytes)         pose = NULL;
		GByteArray               *all = g_byte_array_new ();
		guint                     k;

		for (k = 0; k < 9; k++)
			lrg_state_buffer_write_float (buffer, k < 3 ? shot->at[k] : k < 6 ? shot->ahead[k - 3u] : shot->up[k - 6u]);
		pose = lrg_state_buffer_to_bytes (buffer);
		g_byte_array_append (all, g_bytes_get_data (pose, NULL), (guint) g_bytes_get_size (pose));
		g_byte_array_append (all, g_bytes_get_data (state, NULL), (guint) g_bytes_get_size (state));
		g_bytes_unref (state);
		state = g_byte_array_free_to_bytes (all);
	}
	names = _lrg_air_names_new (world);
	g_ptr_array_add (self->news, record_new (self, names, component, (Kind) kind, AIR_NET_THING_DOES, time, state));
	/* nobody takes them */
	if (self->news->len > MOST_WAIT)
		g_ptr_array_remove_index (self->news, 0);
}

static gboolean
is_gone (gpointer key,
         gpointer value,
         gpointer user_data)
{
	(void) key;
	return ((const Sent *) value)->round != GPOINTER_TO_UINT (user_data);
}

/* Adds to @out what is to be said of all components now. */
static void
look (AirNetThings *self,
      LrgWorld3D   *world,
      gboolean      states,
      gboolean      all,
      GPtrArray    *out)
{
	const gdouble       now = lrg_world3d_get_fixed_time (world);
	g_autoptr(AirNames) names = NULL;
	guint               k, i;

	if (!all)
		self->round++;
	for (k = 0; k < N_COMPONENTS; k++)
	{
		g_autoptr(GPtrArray) list = lrg_world3d_get_components_of_type (world, type_of ((Kind) k));

		for (i = 0; i < list->len; i++)
		{
			LrgComponent     *one = g_ptr_array_index (list, i);
			g_autoptr(GBytes) state = NULL;
			gboolean          is_news = all;

			if (!all)
			{
				const guint32 word = word_of ((Kind) k, one);
				Sent         *sent = g_hash_table_lookup (self->sent, one);

				if (sent == NULL)
				{
					sent = g_new0 (Sent, 1);
					sent->word = word;
					g_hash_table_insert (self->sent, one, sent);
				}
				sent->round = self->round;
				is_news = word != sent->word;
				sent->word = word;
				if (states || is_news)
				{
					guint64 sum;

					state = save (one, FALSE);
					sum = lrg_state_hash_data (g_bytes_get_data (state, NULL), g_bytes_get_size (state), 0);
					is_news = is_news || !sent->has_sum || sum != sent->sum;
					sent->sum = sum;
					sent->has_sum = TRUE;
				}
			}
			else
				state = save (one, TRUE);
			if (!is_news)
				continue;
			if (names == NULL)
				names = _lrg_air_names_new (world);
			g_ptr_array_add (out, record_new (self, names, one, (Kind) k, AIR_NET_THING_IS, now, state));
			if (all && k == KIND_WALKER)
			{
				g_autoptr(GBytes) marks = _lrg_walker_component_pack_marks (LRG_WALKER_COMPONENT (one));

				if (marks != NULL)
					g_ptr_array_add (out, record_new (self, names, one, (Kind) k, AIR_NET_THING_MARKS, now, marks));
			}
		}
	}
	if (!all)
		(void) g_hash_table_foreach_remove (self->sent, is_gone, GUINT_TO_POINTER (self->round));
	if (!states)
		return;
	for (k = KIND_VEIL; k < N_KINDS; k++)
	{
		g_autoptr(GBytes) state = NULL;
		guint64           sum;

		if (!(k == KIND_VEIL ? _lrg_smoke_veil_is_used (world) : _lrg_open_air_is_used (world)))
			continue;
		state = save (k == KIND_VEIL ? (gpointer) lrg_smoke_veil_of (world) : (gpointer) lrg_open_air_of (world), TRUE);
		sum = lrg_state_hash_data (g_bytes_get_data (state, NULL), g_bytes_get_size (state), 0);
		/* clear air stays clear */
		if (!all && sum == self->level_sums[k - KIND_VEIL])
			continue;
		if (!all)
			self->level_sums[k - KIND_VEIL] = sum;
		g_ptr_array_add (out, record_new (self, NULL, NULL, (Kind) k, AIR_NET_THING_IS, now, state));
	}
}

static void
put_text (LrgStateBuffer *out,
          const gchar    *text)
{
	lrg_state_buffer_write_string (out, text != NULL ? text : "");
}

/* What a piece of @record has before its bytes */
static gsize
front_of (const Record *record)
{
	return 2u + 4u + (record->guid != NULL ? strlen (record->guid) : 0u) + 4u + (record->name != NULL ? strlen (record->name) : 0u) + 8u + 4u * 3u;
}

static LrgStateBuffer *
begin_message (GBytes *head)
{
	LrgStateBuffer *out = lrg_state_buffer_new ();
	gsize           size;
	const guint8   *data = g_bytes_get_data (head, &size);
	gsize           i;

	for (i = 0; i < size; i++)
		lrg_state_buffer_write_uint8 (out, data[i]);
	return out;
}

/* The numbers come last: how many parts there are is known then. */
static GBytes *
end_message (GBytes     *head,
             GByteArray *body,
             guint32     number,
             guint32     part,
             guint32     parts)
{
	g_autoptr(LrgStateBuffer) front = begin_message (head);
	g_autoptr(GBytes)         first = NULL;
	GByteArray               *all = g_byte_array_new ();

	lrg_state_buffer_write_uint32 (front, number);
	lrg_state_buffer_write_uint32 (front, part);
	lrg_state_buffer_write_uint32 (front, parts);
	first = lrg_state_buffer_to_bytes (front);
	g_byte_array_append (all, g_bytes_get_data (first, NULL), (guint) g_bytes_get_size (first));
	g_byte_array_append (all, body->data, body->len);
	return g_byte_array_free_to_bytes (all);
}

GPtrArray *
_lrg_air_net_things_pack (AirNetThings *self,
                          LrgWorld3D   *world,
                          GBytes       *head,
                          gboolean      states,
                          gboolean      all,
                          guint         most)
{
	const gsize          room = most - g_bytes_get_size (head) - 12u;
	g_autoptr(GPtrArray) records = g_ptr_array_new_with_free_func ((GDestroyNotify) record_free);
	g_autoptr(GPtrArray) bodies = g_ptr_array_new_with_free_func ((GDestroyNotify) g_byte_array_unref);
	GPtrArray           *out;
	GByteArray          *body = NULL;
	guint                i;

	if (!all)
	{
		/* what has happened comes before how it is after it */
		for (i = 0; i < self->news->len; i++)
			g_ptr_array_add (records, g_ptr_array_index (self->news, i));
		g_ptr_array_set_free_func (self->news, NULL);
		g_ptr_array_set_size (self->news, 0);
		g_ptr_array_set_free_func (self->news, (GDestroyNotify) record_free);
	}
	look (self, world, states, all, records);
	for (i = 0; i < records->len; i++)
	{
		const Record *record = g_ptr_array_index (records, i);
		const gsize   front = front_of (record);
		gsize         whole, done = 0;
		const guint8 *data = g_bytes_get_data (record->state, &whole);

		if (whole == 0 || whole > MOST_STATE || (record->guid != NULL && strlen (record->guid) > MOST_NAME))
			continue;
		do
		{
			g_autoptr(LrgStateBuffer) piece = lrg_state_buffer_new ();
			g_autoptr(GBytes)         bytes = NULL;
			gsize                     n;

			/* a new message rather than a crumb in the old one */
			if (body == NULL || body->len + front + MIN (whole - done, 64u) > room)
			{
				body = g_byte_array_new ();
				g_ptr_array_add (bodies, body);
			}
			n = MIN (whole - done, room - body->len - front);
			lrg_state_buffer_write_uint8 (piece, (guint8) record->kind);
			lrg_state_buffer_write_uint8 (piece, (guint8) record->how);
			put_text (piece, record->guid);
			put_text (piece, record->name);
			lrg_state_buffer_write_double (piece, record->time);
			lrg_state_buffer_write_uint32 (piece, (guint32) whole);
			lrg_state_buffer_write_uint32 (piece, (guint32) done);
			lrg_state_buffer_write_data (piece, data + done, n);
			bytes = lrg_state_buffer_to_bytes (piece);
			g_byte_array_append (body, g_bytes_get_data (bytes, NULL), (guint) g_bytes_get_size (bytes));
			done += n;
		}
		while (done < whole);
	}
	/* a set without anything in it still says that a guest has all */
	if (all && bodies->len == 0)
		g_ptr_array_add (bodies, g_byte_array_new ());
	if (bodies->len == 0)
		return NULL;
	out = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	for (i = 0; i < bodies->len; i++)
	{
		if (!all)
			self->number++;
		g_ptr_array_add (out, end_message (head, g_ptr_array_index (bodies, i), self->number, i, all ? bodies->len : 0u));
	}
	return out;
}

/* ==========================================================================
 * A guest
 * ========================================================================== */

gboolean
_lrg_air_net_is_told (LrgComponent *component)
{
	AirNetThings *self = _lrg_air_net_get_things (lrg_component_get_world3d (component));

	return self != NULL && !lrg_air_net_is_host (self->net);
}

void
_lrg_air_net_told_clear (AirNetTold *told)
{
	g_clear_pointer (&told->state, g_bytes_unref);
}

static void
drop (AirNetThings *self,
      GList        *link)
{
	Record *record = link->data;

	self->n_bytes -= g_bytes_get_size (record->state);
	record_free (record);
	g_queue_delete_link (&self->waiting, link);
}

static void
read_pose (GBytes     *state,
           AirNetShot *out)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (state);
	guint                     k;

	for (k = 0; k < 9; k++)
		*(k < 3 ? &out->at[k] : k < 6 ? &out->ahead[k - 3u] : &out->up[k - 6u]) = lrg_state_buffer_read_float (buffer);
}

static gboolean
has_pose (const Record *record)
{
	return record->kind == KIND_FIREARM && record->how == AIR_NET_THING_DOES;
}

/* The state that is in it, for its component */
static GBytes *
state_in (const Record *record)
{
	return has_pose (record) ? g_bytes_new_from_bytes (record->state, POSE, g_bytes_get_size (record->state) - POSE) : g_bytes_ref (record->state);
}

/* Smoke and air of the level go on by themselves from here: they are as old as they were there.  They are
 * put in before anything gives to them in this step, by whoever asks first. */
static void
apply_level (AirNetThings *self,
             LrgWorld3D   *world,
             const Record *record)
{
	const gdouble apart = _lrg_air_net_time_apart (self->net, record->time);
	gdouble      *last = &self->level_heard[record->kind - KIND_VEIL];

	if (record->time < *last && record->time > *last - BEGUN_ANEW)
		return;
	*last = record->time;
	/* asked for once: asking lets it go on, by a clock that it is not of yet */
	if (record->kind == KIND_VEIL)
	{
		LrgSmokeVeil *veil = lrg_smoke_veil_of (world);

		if (_lrg_air_net_load (veil, record->state))
			_lrg_smoke_veil_move_time (veil, apart);
	}
	else
	{
		LrgOpenAir *air = lrg_open_air_of (world);

		if (_lrg_air_net_load (air, record->state))
			_lrg_open_air_move_time (air, apart);
	}
}

gboolean
_lrg_air_net_next_thing (LrgComponent *component,
                         gfloat        step,
                         AirNetTold   *out)
{
	LrgWorld3D   *world = lrg_component_get_world3d (component);
	AirNetThings *self = _lrg_air_net_get_things (world);
	gdouble       now;
	GList        *l, *next;

	if (self == NULL || g_queue_is_empty (&self->waiting) || lrg_air_net_is_host (self->net))
		return FALSE;
	now = lrg_world3d_get_fixed_time (world);
	for (l = self->waiting.head; l != NULL; l = next)
	{
		Record       *record = l->data;
		const gdouble here = _lrg_air_net_time_here (self->net, record->time);
		gdouble      *last;

		next = l->next;
		if (record->kind >= N_COMPONENTS)
		{
			if (here < now + (gdouble) step)
			{
				apply_level (self, world, record);
				drop (self, l);
			}
			continue;
		}
		/* its component is gone, or does not run */
		if (record->of == NULL || here < now - LONGEST)
		{
			drop (self, l);
			continue;
		}
		if (record->of != component || here >= now + (gdouble) step)
			continue;
		last = g_object_get_data (G_OBJECT (component), HEARD_KEY);
		/* a set that was overtaken by what happened since */
		if (last != NULL && record->time < *last && record->time > *last - BEGUN_ANEW)
		{
			if (record->how != AIR_NET_THING_MARKS)
			{
				drop (self, l);
				continue;
			}
		}
		else
		{
			if (last == NULL)
			{
				last = g_new (gdouble, 1);
				g_object_set_data_full (G_OBJECT (component), HEARD_KEY, last, g_free);
			}
			*last = record->time;
		}
		memset (out, 0, sizeof *out);
		out->how = record->how;
		out->host_time = record->time;
		/* never in the past: that has been seen */
		out->time = MAX (here, now);
		out->state = state_in (record);
		if (has_pose (record))
		{
			read_pose (record->state, &out->shot);
			out->shot.time = out->time;
		}
		drop (self, l);
		return TRUE;
	}
	return FALSE;
}

/* A record and the piece of its state, FALSE for something that cannot be */
static gboolean
read_piece (LrgStateBuffer *in,
            gdouble         time,
            Record        **out,
            guint32        *whole,
            guint32        *offset,
            GBytes        **piece)
{
	g_autoptr(Record) record = g_new0 (Record, 1);
	const guint8      kind = lrg_state_buffer_read_uint8 (in);
	const guint8      how = lrg_state_buffer_read_uint8 (in);
	g_autoptr(GBytes) bytes = NULL;

	record->guid = lrg_state_buffer_read_string (in);
	record->name = lrg_state_buffer_read_string (in);
	record->time = lrg_state_buffer_read_double (in);
	*whole = lrg_state_buffer_read_uint32 (in);
	*offset = lrg_state_buffer_read_uint32 (in);
	bytes = lrg_state_buffer_read_data (in);
	if (!lrg_state_buffer_check (in, NULL) || record->guid == NULL || record->name == NULL || bytes == NULL)
		return FALSE;
	if (kind >= N_KINDS || how > AIR_NET_THING_MARKS || strlen (record->guid) > MOST_NAME || strlen (record->name) > MOST_NAME)
		return FALSE;
	/* only guns, feet and grenades do something; only feet leave marks */
	if ((how == AIR_NET_THING_DOES && kind != KIND_FIREARM && kind != KIND_WALKER && kind != KIND_GRENADE) || (how == AIR_NET_THING_MARKS && kind != KIND_WALKER))
		return FALSE;
	if (!(fabs (record->time) <= 1e9) || record->time > time + MOST_AHEAD)
		return FALSE;
	if (*whole == 0 || *whole > MOST_STATE || *offset >= *whole || g_bytes_get_size (bytes) == 0 || g_bytes_get_size (bytes) > *whole - *offset)
		return FALSE;
	record->kind = (Kind) kind;
	record->how = (AirNetHow) how;
	*out = g_steal_pointer (&record);
	*piece = g_steal_pointer (&bytes);
	return TRUE;
}

/* Whether the state of @record fits, and finds whom it is of.  Everything is as it was then. */
static gboolean
try_on (LrgWorld3D *world,
        AirNames   *names,
        Record     *record)
{
	g_autoptr(GBytes) state = NULL;
	LrgEntity3D      *entity;
	LrgComponent     *of;

	if (record->kind == KIND_VEIL || record->kind == KIND_AIR)
	{
		g_autoptr(GObject) other = record->kind == KIND_VEIL ? G_OBJECT (lrg_smoke_veil_new ()) : G_OBJECT (lrg_open_air_new ());

		return _lrg_air_net_load (other, record->state);
	}
	if (record->how == AIR_NET_THING_MARKS)
	{
		LrgSoleMarks  *marks = _lrg_sole_marks_new (1);
		const gboolean good = _lrg_sole_marks_unpack (marks, record->state);

		_lrg_sole_marks_free (marks);
		if (!good)
			return FALSE;
	}
	if (has_pose (record))
	{
		AirNetShot shot;
		guint      k;

		if (g_bytes_get_size (record->state) <= POSE)
			return FALSE;
		read_pose (record->state, &shot);
		for (k = 0; k < 3; k++)
			if (!(fabsf (shot.at[k]) <= 1e7f) || !(fabsf (shot.ahead[k]) <= 1e6f) || !(fabsf (shot.up[k]) <= 1e6f))
				return FALSE;
	}
	entity = _lrg_air_names_find (names, world, record->guid, record->name);
	of = entity != NULL ? lrg_entity3d_get_component (entity, type_of (record->kind)) : NULL;
	/* nobody here is called that: no reason to refuse the others */
	if (of == NULL)
		return TRUE;
	if (record->how != AIR_NET_THING_MARKS)
	{
		g_autoptr(GBytes)         before = save (of, TRUE);
		g_autoptr(LrgStateBuffer) back = lrg_state_buffer_new_from_bytes (before);

		state = state_in (record);
		if (!_lrg_air_net_load (of, state))
			return FALSE;
		(void) lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (of), back, NULL);
	}
	g_set_weak_pointer (&record->of, of);
	return TRUE;
}

/* A message to all; FALSE: it is an old one. */
static gboolean
note_number (AirNetThings *self,
             guint32       number)
{
	if (self->heard_any && (gint32) (number - self->heard) <= 0)
		return FALSE;
	if (self->heard_any && number != self->heard + 1u)
	{
		self->lacks = TRUE;
		self->missing = number - 1u;
		/* the rest of a state that was coming in is lost */
		pieces_clear (&self->pieces[0]);
	}
	/* the first one: all before it have been missed */
	if (!self->heard_any)
		self->missing = number - 1u;
	self->heard = number;
	self->heard_any = TRUE;
	return TRUE;
}

/* A part of a set for this guest; FALSE: one before it did not come. */
static gboolean
note_part (AirNetThings *self,
           guint32       number,
           guint32       part,
           guint32       parts,
           gdouble       time)
{
	if (part == 0)
	{
		self->set_number = number;
		self->set_time = time;
		self->set_parts = parts;
		self->set_next = 0;
		pieces_clear (&self->pieces[1]);
	}
	else if (self->set_parts != parts || self->set_number != number || self->set_time != time || self->set_next != part)
	{
		self->set_parts = 0;
		return FALSE;
	}
	self->set_next = part + 1u;
	return TRUE;
}

gboolean
_lrg_air_net_things_take (AirNetThings *self,
                          LrgWorld3D   *world,
                          const guint8 *data,
                          gsize         size,
                          gdouble       time)
{
	g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_data (data, size);
	const guint32             number = lrg_state_buffer_read_uint32 (in);
	const guint32             part = lrg_state_buffer_read_uint32 (in);
	const guint32             parts = lrg_state_buffer_read_uint32 (in);
	const guint               way = parts > 0 ? 1u : 0u;
	g_autoptr(GPtrArray)      whole = g_ptr_array_new_with_free_func ((GDestroyNotify) record_free);
	g_autoptr(AirNames)       names = NULL;
	Pieces                    now = { NULL, NULL, 0 };
	gboolean                  good = TRUE, follows;
	guint                     i;

	if (!lrg_state_buffer_check (in, NULL) || parts > MOST_PARTS || (parts > 0 ? part >= parts : part != 0 && part > MOST_PARTS))
		return FALSE;
	/* a host whose clock or whose match began anew counts from 1 again */
	if (self->heard_any && time < self->heard_time - BEGUN_ANEW)
	{
		self->heard_any = FALSE;
		self->lacks = TRUE;
		self->missing = number;
		self->set_parts = 0;
	}
	/* does it go on with what is there?  Only then are its first pieces the rest of that */
	follows = way == 0 ? self->heard_any && number == self->heard + 1u
	                   : part > 0 && self->set_parts == parts && self->set_number == number && self->set_time == time && self->set_next == part;
	if (follows && self->pieces[way].record != NULL)
	{
		const Record *from = self->pieces[way].record;

		now.record = g_new0 (Record, 1);
		now.record->kind = from->kind;
		now.record->how = from->how;
		now.record->guid = g_strdup (from->guid);
		now.record->name = g_strdup (from->name);
		now.record->time = from->time;
		now.whole = self->pieces[way].whole;
		now.bytes = g_byte_array_new ();
		g_byte_array_append (now.bytes, self->pieces[way].bytes->data, self->pieces[way].bytes->len);
	}
	while (good && lrg_state_buffer_get_remaining (in) > 0)
	{
		g_autoptr(Record) record = NULL;
		g_autoptr(GBytes) piece = NULL;
		guint32           all, offset;

		good = read_piece (in, time, &record, &all, &offset, &piece);
		if (!good)
			break;
		if (offset == 0)
		{
			pieces_clear (&now);
			now.record = g_steal_pointer (&record);
			now.bytes = g_byte_array_new ();
			now.whole = all;
		}
		else if (now.record == NULL || now.whole != all || now.bytes->len != offset || now.record->kind != record->kind || now.record->how != record->how ||
		         now.record->time != record->time || strcmp (now.record->guid, record->guid) != 0 || strcmp (now.record->name, record->name) != 0)
		{
			/* the rest of something whose beginning was lost; what follows it is whole */
			pieces_clear (&now);
			continue;
		}
		g_byte_array_append (now.bytes, g_bytes_get_data (piece, NULL), (guint) g_bytes_get_size (piece));
		if (now.bytes->len < now.whole)
			continue;
		now.record->state = g_byte_array_free_to_bytes (g_steal_pointer (&now.bytes));
		g_ptr_array_add (whole, g_steal_pointer (&now.record));
		now.whole = 0;
	}
	if (good && whole->len > 0)
		names = _lrg_air_names_new (world);
	for (i = 0; good && i < whole->len; i++)
		good = try_on (world, names, g_ptr_array_index (whole, i));
	if (!good)
	{
		pieces_clear (&now);
		return FALSE;
	}

	/* from here nothing can go wrong */
	self->heard_time = time;
	if (way == 0 ? !note_number (self, number) : !note_part (self, number, part, parts, time))
	{
		pieces_clear (&now);
		return TRUE;
	}
	pieces_clear (&self->pieces[way]);
	self->pieces[way] = now;
	for (i = 0; i < whole->len; i++)
	{
		Record *record = g_ptr_array_index (whole, i);

		if (record->of == NULL && record->kind < N_COMPONENTS)
			continue;
		g_ptr_array_index (whole, i) = NULL;
		g_queue_push_tail (&self->waiting, record);
		self->n_bytes += g_bytes_get_size (record->state);
	}
	g_ptr_array_set_free_func (whole, NULL);
	for (i = 0; i < whole->len; i++)
		if (g_ptr_array_index (whole, i) != NULL)
			record_free (g_ptr_array_index (whole, i));
	while (g_queue_get_length (&self->waiting) > MOST_WAIT || self->n_bytes > MOST_BYTES)
		drop (self, self->waiting.head);
	if (way == 1 && self->set_next == self->set_parts)
	{
		/* all of it: only what was lost since is still missing */
		if (!self->heard_any || (gint32) (number - self->heard) > 0)
		{
			self->heard = number;
			self->heard_any = TRUE;
			pieces_clear (&self->pieces[0]);
		}
		if ((gint32) (self->missing - number) <= 0)
			self->lacks = FALSE;
		self->set_parts = 0;
	}
	return TRUE;
}

gboolean
_lrg_air_net_things_need (AirNetThings *self)
{
	return self->lacks;
}

/* ==========================================================================
 * Both
 * ========================================================================== */

AirNetThings *
_lrg_air_net_things_new (LrgAirNet *net)
{
	AirNetThings *self = g_new0 (AirNetThings, 1);

	self->net = net;
	self->news = g_ptr_array_new_with_free_func ((GDestroyNotify) record_free);
	self->sent = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
	g_queue_init (&self->waiting);
	self->lacks = TRUE;
	return self;
}

void
_lrg_air_net_things_free (AirNetThings *self)
{
	g_ptr_array_unref (self->news);
	g_hash_table_unref (self->sent);
	g_queue_clear_full (&self->waiting, (GDestroyNotify) record_free);
	pieces_clear (&self->pieces[0]);
	pieces_clear (&self->pieces[1]);
	g_free (self);
}
