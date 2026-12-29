/* lrg-match-broadcast.c - a match for many to watch
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Records are kept until the relay has them, and longer: back to the last
 * whole key it can have sent. So when the relay is started anew the stream
 * begins again there, under a new number, and nobody misses a frame.
 *
 * The state is large and the inputs are few, so the pieces of a key are
 * spread over as much time as the rate asks for, and the inputs go between.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_NET

#include "lrg-match-broadcast.h"
#include "lrg-match-stream-private.h"
#include "lrg-relay-client-private.h"
#include "../replay/lrg-replay.h"
#include "../replay/lrg-rollback-session-private.h"
#include "../lrg-log.h"

#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/rand.h>
#include <string.h>

#define BATCH_TIME     (100)       /* ms of inputs in one record */
#define MOST_FRAMES    (32u)       /* in one record */
#define STREAM_STEP    (32u)       /* between the numbers of two streams */
#define END_PATIENCE   (7000)      /* ms without a new final frame until the end is taken where it is */
#define GIVE_UP        (20000)     /* ms the relay may take none of the last records */
#define BURST          (0.25)      /* seconds of the rate that may go at once */

typedef struct
{
	GBytes *content;
	guint8  flags;
	gint64  due;                   /* ms: not before */
} Record;

struct _LrgMatchBroadcast
{
	GObject              parent_instance;

	LrgRollbackSession  *session;
	LrgRelayClient      *relay;
	GBytes              *key;
	EVP_CIPHER_CTX      *cipher;

	guint                bytes_per_second;
	gdouble              key_interval;
	gdouble              delay;

	gint64               now;
	gdouble              budget;
	gint64               budget_at;

	guint                member;       /* of the ticket */
	guint32              stream;
	guint8               salt[LRG_MATCH_SALT];
	guint8               stream_key[LRG_LINK_SECRET_SIZE];
	guint64              joined;       /* the relay's session the stream was last heard in */
	GPtrArray           *records;      /* Record */
	guint32              first;        /* the number of the first of them */
	LrgStreamWindow      out;

	gboolean             began;
	gint64               frame;        /* the next that goes into the stream */
	LrgStateBuffer      *inputs;       /* a record that is being filled */
	gint64               inputs_from;
	guint                n_frames;
	gint64               filled_at;

	GBytes              *state;        /* a key on its way */
	guint64              state_hash;
	gint64               state_frame;
	gsize                state_sent;
	gint64               key_at;

	gboolean             finishing;
	gint64               last;         /* frames the match has, once it is finished */
	gint64               waits_from;   /* when a frame became final last */
	gboolean             ended;        /* the end is in the stream */
	guint32              taken;        /* what the relay had when it took something last ... */
	gint64               taken_at;     /* ... and when, once the match is finished */
	gboolean             gave_up;

	LrgRollbackTimeFunc  time_func;
	gpointer             time_data;
	GDestroyNotify       time_destroy;
};

enum
{
	PROP_0,
	PROP_BYTES_PER_SECOND,
	PROP_KEY_INTERVAL,
	PROP_DELAY,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE (LrgMatchBroadcast, lrg_match_broadcast, G_TYPE_OBJECT)

void
_lrg_match_stream_make_key (GBytes       *key,
                            const guint8 *salt,
                            guint32       stream,
                            guint8       *out)
{
	static const gchar info[] = "lrg-relay stream";
	guint8             all[LRG_MATCH_SALT + 4];
	gsize              size;
	gconstpointer      data = g_bytes_get_data (key, &size);

	memcpy (all, salt, LRG_MATCH_SALT);
	_lrg_link_put_le (all + LRG_MATCH_SALT, stream, 4);
	_lrg_link_hkdf (data, size, all, sizeof all, info, sizeof info, out);
}

static void
record_free (Record *record)
{
	g_bytes_unref (record->content);
	g_free (record);
}

/* ==========================================================================
 * The stream
 * ========================================================================== */

/*
 * after:
 *
 * The number of a stream that comes after @stream. The low five bits are the
 * sender's own, so two players who send one after the other, or by mistake
 * at the same time, never use the same number.
 */
static guint32
after (LrgMatchBroadcast *self,
       guint32            stream)
{
	return ((stream | (STREAM_STEP - 1u)) + 1u) | (self->member % STREAM_STEP);
}

/* A new number, a new salt: from here on nothing is known of the relay */
static void
name_stream (LrgMatchBroadcast *self,
             guint32            stream)
{
	self->stream = stream;
	if (RAND_bytes (self->salt, sizeof self->salt) != 1)
		ERR_clear_error ();
	_lrg_match_stream_make_key (self->key, self->salt, stream, self->stream_key);
	self->first = 0;
	_lrg_stream_window_begin (&self->out, 0);
}

static void
add_record (LrgMatchBroadcast *self,
            GBytes            *content,
            guint8             flags)
{
	Record *record = g_new0 (Record, 1);

	record->content = content;
	record->flags = flags;
	record->due = self->now + (gint64) (self->delay * 1000.0);
	g_ptr_array_add (self->records, record);
}

/* Which record of those kept is the first of the newest key that is whole
 * and may be seen by now; G_MAXUINT for none */
static guint
find_last_key (LrgMatchBroadcast *self)
{
	gboolean whole = FALSE;
	guint    i;

	for (i = self->records->len; i > 0; i--)
	{
		const Record *record = g_ptr_array_index (self->records, i - 1);

		if ((record->flags & LRG_RELAY_RECORD_KEY_LAST) != 0 && record->due <= self->now)
			whole = TRUE;
		if (whole && (record->flags & LRG_RELAY_RECORD_KEY_FIRST) != 0)
			return i - 1;
	}
	return G_MAXUINT;
}

/* The relay knows nothing of the stream, or of a newer one */
static void
begin_again (LrgMatchBroadcast *self,
             guint32            stream)
{
	guint key = find_last_key (self);

	if (key != G_MAXUINT && key > 0)
		g_ptr_array_remove_range (self->records, 0, key);
	name_stream (self, stream);
}

/* What the relay has and nobody will ask for again */
static void
trim (LrgMatchBroadcast *self)
{
	guint key = find_last_key (self);
	guint has = self->out.base - self->first;

	key = key == G_MAXUINT ? 0 : MIN (key, has);
	if (key == 0)
		return;
	g_ptr_array_remove_range (self->records, 0, key);
	self->first += key;
}

static void
on_held (guint32       stream,
         guint32       base,
         const guint8 *held,
         gpointer      user_data)
{
	LrgMatchBroadcast *self = user_data;
	gboolean           is_new = self->joined != self->relay->seal.session;

	if (stream != self->stream)
	{
		if ((gint32) (stream - self->stream) > 0)
			begin_again (self, after (self, stream));
		return;
	}
	self->joined = self->relay->seal.session;
	/* a relay that was started anew lacks what it had */
	if (is_new && (gint32) (base - self->out.base) < 0)
	{
		begin_again (self, after (self, stream));
		return;
	}
	if (_lrg_stream_window_heard (&self->out, self->now, base, held))
		trim (self);
}

/* ==========================================================================
 * What goes into it
 * ========================================================================== */

static void
flush_inputs (LrgMatchBroadcast *self)
{
	g_autoptr(GBytes) content = NULL;
	guint8           *data;
	gsize             size;

	if (self->n_frames == 0)
		return;
	content = lrg_state_buffer_to_bytes (self->inputs);
	data = g_bytes_unref_to_data (g_steal_pointer (&content), &size);
	data[10] = (guint8) self->n_frames;
	add_record (self, g_bytes_new_take (data, size), 0);
	self->n_frames = 0;
}

static void
begin_inputs (LrgMatchBroadcast *self,
              guint              n_players)
{
	lrg_state_buffer_reset (self->inputs);
	lrg_state_buffer_write_uint8 (self->inputs, LRG_MATCH_INPUTS);
	lrg_state_buffer_write_int64 (self->inputs, self->frame);
	lrg_state_buffer_write_uint8 (self->inputs, (guint8) n_players);
	lrg_state_buffer_write_uint8 (self->inputs, 0);
	self->inputs_from = self->frame;
	self->filled_at = self->now;
}

/* The next frame's inputs; FALSE if the session no longer has them */
static gboolean
add_frame (LrgMatchBroadcast *self,
           guint              n_players)
{
	g_autoptr(LrgStateBuffer) one = lrg_state_buffer_new ();
	const guint8             *data;
	gsize                     size;
	guint                     p;

	for (p = 0; p < n_players; p++)
		if (!_lrg_rollback_session_write_input (self->session, self->frame, p, one))
			return FALSE;
	data = lrg_state_buffer_get_data (one, &size);
	if (self->n_frames > 0 && lrg_state_buffer_get_size (self->inputs) + size > LRG_MATCH_MAX)
		flush_inputs (self);
	if (self->n_frames == 0)
		begin_inputs (self, n_players);
	for (p = 0; p < size; p++)
		lrg_state_buffer_write_uint8 (self->inputs, data[p]);
	self->n_frames++;
	self->frame++;
	if (self->n_frames >= MOST_FRAMES)
		flush_inputs (self);
	return TRUE;
}

/* Begins a key with the state before the next frame */
static void
begin_key (LrgMatchBroadcast *self,
           gint64             frame)
{
	GBytes       *state = _lrg_rollback_session_get_state_at (self->session, frame);
	const guint8 *data;
	gsize         size;

	if (state == NULL)
		return;
	data = g_bytes_get_data (state, &size);
	if (size == 0 || size > LRG_ROLLBACK_MAX_STATE_SIZE)
	{
		lrg_log_debug ("A state of %" G_GSIZE_FORMAT " bytes cannot be shown to viewers", size);
		g_bytes_unref (state);
		return;
	}
	flush_inputs (self);
	self->state = state;
	self->state_hash = lrg_state_hash_data (data, size, 0);
	self->state_frame = frame;
	self->state_sent = 0;
	self->key_at = self->now;
	self->frame = frame;
}

/* One more piece of the key; returns how large its datagram is */
static gsize
add_piece (LrgMatchBroadcast *self)
{
	gsize         total;
	const guint8 *data = g_bytes_get_data (self->state, &total);
	gsize         size = MIN (total - self->state_sent, LRG_MATCH_MAX - LRG_MATCH_KEY_HEAD);
	guint8       *content = g_malloc (LRG_MATCH_KEY_HEAD + size);
	guint8        flags = self->state_sent == 0 ? LRG_RELAY_RECORD_KEY_FIRST : 0;
	LrgWire       wire;

	_lrg_wire_init (&wire, content, LRG_MATCH_KEY_HEAD + size);
	_lrg_wire_put (&wire, LRG_MATCH_KEY, 1);
	_lrg_wire_put (&wire, (guint64) self->state_frame, 8);
	_lrg_wire_put (&wire, lrg_simulation_get_n_players (lrg_rollback_session_get_simulation (self->session)), 1);
	_lrg_wire_put (&wire, total, 4);
	_lrg_wire_put (&wire, self->state_sent, 4);
	_lrg_wire_put (&wire, self->state_hash, 8);
	_lrg_wire_put_data (&wire, data + self->state_sent, size);
	self->state_sent += size;
	if (self->state_sent == total)
	{
		flags |= LRG_RELAY_RECORD_KEY_LAST;
		g_clear_pointer (&self->state, g_bytes_unref);
	}
	add_record (self, g_bytes_new_take (content, wire.size), flags);
	return wire.size + LRG_MATCH_OVERHEAD + LRG_RELAY_STREAM_HEADER;
}

/* ==========================================================================
 * Sending
 * ========================================================================== */

static gboolean
send_record (LrgMatchBroadcast *self,
             const Record      *record,
             guint32            sequence)
{
	guint8        sealed[LRG_RELAY_MAX_RECORD];
	guint8        header[5];
	gsize         size;
	gconstpointer data = g_bytes_get_data (record->content, &size);

	memcpy (sealed, self->salt, LRG_MATCH_SALT);
	_lrg_link_put_le (header, self->stream, 4);
	header[4] = record->flags;
	/* the same record sealed again is the same bytes */
	return _lrg_link_encrypt (self->cipher, self->stream_key, sequence, header, sizeof header, data, size,
	                          sealed + LRG_MATCH_SALT) &&
	       _lrg_relay_client_send_record (self->relay, self->stream, sequence, record->flags, sealed,
	                                      size + LRG_MATCH_OVERHEAD);
}

static void
send_due (LrgMatchBroadcast *self)
{
	guint32 i;

	if (self->relay->state != LRG_RELAY_STATE_IN)
		return;
	for (i = self->out.base; i - self->first < self->records->len && i - self->out.base < LRG_RELAY_WINDOW; i++)
	{
		const Record *record = g_ptr_array_index (self->records, i - self->first);
		gsize         size = g_bytes_get_size (record->content) + LRG_MATCH_OVERHEAD + LRG_RELAY_STREAM_HEADER;

		if (record->due > self->now || self->budget < (gdouble) size)
			break;
		if (!_lrg_stream_window_take (&self->out, i, self->now))
			continue;
		self->budget -= (gdouble) size;
		send_record (self, record, i);
	}
}

/* Without a relay a match goes on, and so does the memory it takes: what no
 * viewer will begin with goes. The numbers go on from there in a new stream. */
static void
drop_old (LrgMatchBroadcast *self)
{
	guint key;
	guint has = self->out.base - self->first;

	if (self->relay->state == LRG_RELAY_STATE_IN || self->records->len - has < LRG_RELAY_WINDOW / 2)
		return;
	key = find_last_key (self);
	if (key != G_MAXUINT && key > has)
		begin_again (self, after (self, self->stream));
}

/* A finished match waits for the relay, but not for ever */
static void
look_whether_taken (LrgMatchBroadcast *self)
{
	const Record *last = self->records->len > 0 ? g_ptr_array_index (self->records, self->records->len - 1) : NULL;

	if (!self->finishing)
		return;
	if (self->taken_at == 0 || !self->ended || self->taken != self->out.base || (last != NULL && last->due > self->now))
	{
		self->taken = self->out.base;
		self->taken_at = MAX (self->now, 1);
	}
	self->gave_up = self->now - self->taken_at >= GIVE_UP;
}

void
lrg_match_broadcast_update (LrgMatchBroadcast *self)
{
	guint   n_players;
	gint64  final;
	gdouble most;

	g_return_if_fail (LRG_IS_MATCH_BROADCAST (self));

	self->now = (self->time_func != NULL ? self->time_func (self->time_data) : g_get_monotonic_time ()) / 1000;
	_lrg_relay_client_step (self->relay, self->now);
	_lrg_relay_client_pump (self->relay);

	n_players = lrg_simulation_get_n_players (lrg_rollback_session_get_simulation (self->session));
	most = MAX (self->bytes_per_second * BURST, 2.0 * LRG_RELAY_MAX_DATAGRAM);
	if (self->budget_at != 0)
		self->budget = MIN (self->budget + (gdouble) (self->now - self->budget_at) * self->bytes_per_second / 1000.0, most);
	self->budget_at = self->now;

	/* 1. The frames that became final */
	final = _lrg_rollback_session_get_final_frames (self->session);
	if (self->finishing)
		final = MIN (final, self->last);
	if (!self->began && final > 0)
	{
		begin_key (self, final);
		self->began = self->state != NULL;
	}
	while (self->began && !self->ended && self->frame < final)
	{
		self->waits_from = self->now;
		if (add_frame (self, n_players))
			continue;
		/* it was not called for seconds: those frames are gone, and the
		 * stream goes on with a new state. Half a key is no key. */
		self->n_frames = 0;
		g_clear_pointer (&self->state, g_bytes_unref);
		begin_key (self, final);
		if (self->state == NULL)
			break;
	}
	if (self->n_frames > 0 && (self->now - self->filled_at >= BATCH_TIME || self->finishing))
		flush_inputs (self);
	/* The last frames of a match are not final when it stops: what the others
	 * did in them is on its way. If it never comes, the end is where we are. */
	if (self->finishing && self->waits_from == 0)
		self->waits_from = self->now;
	if (self->began && self->finishing && !self->ended && self->state == NULL &&
	    (self->frame >= self->last || self->now - self->waits_from >= END_PATIENCE))
	{
		guint8 *end = g_malloc (9);

		end[0] = LRG_MATCH_END;
		_lrg_link_put_le (end + 1, (guint64) self->frame, 8);
		add_record (self, g_bytes_new_take (end, 9), 0);
		self->ended = TRUE;
	}

	/* 2. A key now and then: its pieces take what the rate leaves */
	if (self->began && !self->ended && self->state == NULL && !self->finishing &&
	    self->now - self->key_at >= (gint64) (self->key_interval * 1000.0))
		begin_key (self, self->frame);
	send_due (self);
	if (self->state != NULL)
	{
		gdouble left = self->budget;

		/* not further ahead than the relay has room for */
		while (self->state != NULL && left > 0.0 &&
		       (self->delay > 0.0 || self->records->len - (self->out.base - self->first) < LRG_RELAY_WINDOW / 2))
			left -= (gdouble) add_piece (self);
		if (self->delay > 0.0)
			self->budget = MAX (left, 0.0);
		send_due (self);
	}
	drop_old (self);
	look_whether_taken (self);
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_match_broadcast_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgMatchBroadcast *self = LRG_MATCH_BROADCAST (object);

	switch (prop_id)
	{
	case PROP_BYTES_PER_SECOND:
		g_value_set_uint (value, self->bytes_per_second);
		break;
	case PROP_KEY_INTERVAL:
		g_value_set_double (value, self->key_interval);
		break;
	case PROP_DELAY:
		g_value_set_double (value, self->delay);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_match_broadcast_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgMatchBroadcast *self = LRG_MATCH_BROADCAST (object);

	switch (prop_id)
	{
	case PROP_BYTES_PER_SECOND:
		self->bytes_per_second = g_value_get_uint (value);
		break;
	case PROP_KEY_INTERVAL:
		self->key_interval = g_value_get_double (value);
		break;
	case PROP_DELAY:
		self->delay = g_value_get_double (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_match_broadcast_finalize (GObject *object)
{
	LrgMatchBroadcast *self = LRG_MATCH_BROADCAST (object);

	g_clear_pointer (&self->relay, _lrg_relay_client_free);
	g_clear_pointer (&self->records, g_ptr_array_unref);
	g_clear_pointer (&self->state, g_bytes_unref);
	g_clear_pointer (&self->key, g_bytes_unref);
	g_clear_pointer (&self->cipher, EVP_CIPHER_CTX_free);
	g_clear_object (&self->inputs);
	g_clear_object (&self->session);
	OPENSSL_cleanse (self->stream_key, sizeof self->stream_key);
	if (self->time_destroy != NULL)
		self->time_destroy (self->time_data);

	G_OBJECT_CLASS (lrg_match_broadcast_parent_class)->finalize (object);
}

static void
lrg_match_broadcast_class_init (LrgMatchBroadcastClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_match_broadcast_get_property;
	object_class->set_property = lrg_match_broadcast_set_property;
	object_class->finalize = lrg_match_broadcast_finalize;

	/**
	 * LrgMatchBroadcast:bytes-per-second:
	 *
	 * How much is sent to the relay at most, repairs included. The ticket and
	 * the relay may allow less.
	 *
	 * Since: 0.44
	 */
	properties[PROP_BYTES_PER_SECOND] =
		g_param_spec_uint ("bytes-per-second", "Bytes per second", "How much is sent to the relay",
		                   4096, G_MAXUINT, 128u * 1024u, flags);
	/**
	 * LrgMatchBroadcast:key-interval:
	 *
	 * Seconds between two states of the simulation. Who comes to watch begins
	 * with the last one.
	 *
	 * Since: 0.44
	 */
	properties[PROP_KEY_INTERVAL] =
		g_param_spec_double ("key-interval", "Key interval", "Seconds between two states",
		                     0.5, 600.0, 10.0, flags);
	/**
	 * LrgMatchBroadcast:delay:
	 *
	 * Seconds that viewers see the match later. Nothing leaves this machine
	 * before, so no viewer can help a player. Set it before the match begins.
	 *
	 * Since: 0.44
	 */
	properties[PROP_DELAY] =
		g_param_spec_double ("delay", "Delay", "Seconds that viewers see the match later",
		                     0.0, 600.0, 0.0, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_match_broadcast_init (LrgMatchBroadcast *self)
{
	self->records = g_ptr_array_new_with_free_func ((GDestroyNotify) record_free);
	self->inputs = lrg_state_buffer_new ();
	self->cipher = EVP_CIPHER_CTX_new ();
}

LrgMatchBroadcast *
lrg_match_broadcast_new_with_socket (LrgRollbackSession    *session,
                                     LrgDatagramSocket     *socket,
                                     const gchar           *relay_host,
                                     guint16                relay_port,
                                     const LrgRelayTicket  *ticket,
                                     GBytes                *key,
                                     GError               **error)
{
	static const LrgRelayEvents   events = { NULL, NULL, NULL, NULL, on_held };
	g_autoptr(GInetSocketAddress) relay = NULL;
	LrgMatchBroadcast            *self;

	g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (session), NULL);
	g_return_val_if_fail (LRG_IS_DATAGRAM_SOCKET (socket), NULL);
	g_return_val_if_fail (relay_host != NULL, NULL);
	g_return_val_if_fail (ticket != NULL, NULL);
	g_return_val_if_fail (key != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if ((lrg_relay_ticket_get_role (ticket) & LRG_RELAY_ROLE_BROADCAST) == 0)
	{
		g_set_error_literal (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET, "The ticket does not allow a broadcast");
		return NULL;
	}
	if (g_bytes_get_size (key) < LRG_LINK_MIN_KEY_SIZE)
	{
		g_set_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_KEY, "The viewers' key has %u bytes or more", LRG_LINK_MIN_KEY_SIZE);
		return NULL;
	}
	relay = _lrg_relay_parse_address (relay_host, relay_port, error);
	if (relay == NULL)
		return NULL;
	self = g_object_new (LRG_TYPE_MATCH_BROADCAST, NULL);
	self->session = g_object_ref (session);
	self->key = g_bytes_ref (key);
	self->relay = _lrg_relay_client_new (socket, relay, ticket, &events, self);
	self->relay->hidden = TRUE;
	self->member = lrg_relay_ticket_get_member (ticket);
	/* milliseconds: it grows from one broadcast of a room to the next. If the
	 * clocks of two hosts disagree the relay tells which number is there. */
	name_stream (self, after (self, (guint32) (g_get_real_time () / 1000)));
	return self;
}

LrgMatchBroadcast *
lrg_match_broadcast_new (LrgRollbackSession    *session,
                         const gchar           *relay_host,
                         guint16                relay_port,
                         const LrgRelayTicket  *ticket,
                         GBytes                *key,
                         GError               **error)
{
	g_autoptr(LrgUdpSocket) socket = NULL;

	g_return_val_if_fail (relay_host != NULL, NULL);

	socket = lrg_udp_socket_new (strchr (relay_host, ':') != NULL ? "::" : "0.0.0.0", 0, error);
	return socket == NULL ? NULL :
	       lrg_match_broadcast_new_with_socket (session, LRG_DATAGRAM_SOCKET (socket), relay_host, relay_port, ticket, key, error);
}

void
lrg_match_broadcast_set_time_func (LrgMatchBroadcast   *self,
                                   LrgRollbackTimeFunc  func,
                                   gpointer             user_data,
                                   GDestroyNotify       destroy)
{
	g_return_if_fail (LRG_IS_MATCH_BROADCAST (self));

	if (self->time_destroy != NULL)
		self->time_destroy (self->time_data);
	self->time_func = func;
	self->time_data = user_data;
	self->time_destroy = destroy;
}

void
lrg_match_broadcast_finish (LrgMatchBroadcast *self)
{
	g_return_if_fail (LRG_IS_MATCH_BROADCAST (self));

	if (self->finishing)
		return;
	self->finishing = TRUE;
	self->last = lrg_rollback_session_get_current_frame (self->session);
	self->waits_from = 0;
}

gboolean
lrg_match_broadcast_is_done (LrgMatchBroadcast *self)
{
	g_return_val_if_fail (LRG_IS_MATCH_BROADCAST (self), FALSE);

	if (!self->finishing)
		return FALSE;
	return !self->began || self->gave_up || self->relay->state == LRG_RELAY_STATE_OUT ||
	       (self->ended && self->out.base - self->first >= self->records->len);
}

gboolean
lrg_match_broadcast_is_connected (LrgMatchBroadcast *self)
{
	g_return_val_if_fail (LRG_IS_MATCH_BROADCAST (self), FALSE);

	return self->relay->state == LRG_RELAY_STATE_IN;
}

gboolean
lrg_match_broadcast_set_ticket (LrgMatchBroadcast     *self,
                                const LrgRelayTicket  *ticket,
                                GError               **error)
{
	g_return_val_if_fail (LRG_IS_MATCH_BROADCAST (self), FALSE);
	g_return_val_if_fail (ticket != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if ((lrg_relay_ticket_get_role (ticket) & LRG_RELAY_ROLE_BROADCAST) == 0 || lrg_relay_ticket_get_member (ticket) != self->member)
	{
		g_set_error_literal (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET, "The ticket is not one for this broadcast");
		return FALSE;
	}
	_lrg_relay_client_set_ticket (self->relay, ticket);
	return TRUE;
}

gboolean
lrg_match_broadcast_check (LrgMatchBroadcast  *self,
                           GError            **error)
{
	g_return_val_if_fail (LRG_IS_MATCH_BROADCAST (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (self->relay->error == NULL)
		return TRUE;
	if (error != NULL)
		*error = g_error_copy (self->relay->error);
	return FALSE;
}

guint
_lrg_match_broadcast_count_records (LrgMatchBroadcast *self)
{
	return self->records->len;
}

gint64
lrg_match_broadcast_get_frame (LrgMatchBroadcast *self)
{
	g_return_val_if_fail (LRG_IS_MATCH_BROADCAST (self), 0);

	return self->frame;
}
