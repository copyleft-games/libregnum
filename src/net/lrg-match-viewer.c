/* lrg-match-viewer.c - watches a match over a relay
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Records are opened as they come and read in their order. A record that
 * does not open counts as lost, so the relay sends it again.
 *
 * What was read waits in two queues: the inputs of whole frames, one after
 * the other without a gap, and states of the match. The first state is
 * loaded, and any after a gap. The others are only compared with what the
 * simulation has come to by itself.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_NET

#include "lrg-match-viewer.h"
#include "lrg-match-stream-private.h"
#include "lrg-relay-client-private.h"
#include "../replay/lrg-replay.h"
#include "../lrg-log.h"

#include <openssl/crypto.h>
#include <string.h>

#define HELD_INTERVAL   (50)        /* ms between two words to the relay */
#define HELD_AGAIN      (300)       /* while something is missing */
#define MOST_STEPS      (8u)        /* frames in one call */
#define MOST_WAITING    (36000u)    /* frames; beyond them it skips to a state */
#define MOST_UNOPENED   (64u)       /* records without one that opens: another key */

typedef struct
{
	LrgInputSnapshot *inputs[LRG_SIMULATION_MAX_PLAYERS];
	guint             n;
} Frame;

typedef struct
{
	gint64   frame;
	guint64  hash;
	guint32  size;
	guint32  have;                 /* bytes, from the first on */
	guint8  *data;
} State;

struct _LrgMatchViewer
{
	GObject              parent_instance;

	LrgSimulation       *simulation;
	LrgRelayClient      *relay;
	GBytes              *key;
	EVP_CIPHER_CTX      *cipher;
	guint                buffer;

	gint64               now;

	gboolean             has_stream;
	guint32              stream;
	LrgStreamWindow      in;
	GBytes              *records[LRG_RELAY_WINDOW];   /* opened, by sequence */
	guint32              read;         /* the sequence that is read next */
	gint64               held_at;
	gboolean             held_due;
	guint                unopened;

	State               *arriving;
	GQueue               states;       /* State, whole ones, the oldest first */
	GQueue               frames;       /* Frame */
	gint64               read_to;      /* the frame after the last in the queue; -1: none */
	gint64               frame;        /* the next to be shown; -1: none loaded */
	gboolean             flowing;      /* not filling its buffer */
	gint64               end;          /* -1: not known */
	GError              *failure;

	LrgRollbackTimeFunc  time_func;
	gpointer             time_data;
	GDestroyNotify       time_destroy;
};

enum
{
	PROP_0,
	PROP_BUFFER,
	N_PROPS
};

enum
{
	SIGNAL_DESYNC,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgMatchViewer, lrg_match_viewer, G_TYPE_OBJECT)

static void
frame_free (Frame *frame)
{
	guint i;

	for (i = 0; i < frame->n; i++)
		lrg_input_snapshot_free (frame->inputs[i]);
	g_free (frame);
}

static void
state_free (State *state)
{
	if (state == NULL)
		return;
	g_free (state->data);
	g_free (state);
}

static void
forget_records (LrgMatchViewer *self)
{
	guint i;

	for (i = 0; i < LRG_RELAY_WINDOW; i++)
		g_clear_pointer (&self->records[i], g_bytes_unref);
	g_clear_pointer (&self->arriving, state_free);
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

/* Takes the inputs of frames that are not there yet */
static gboolean
read_inputs (LrgMatchViewer *self,
             LrgStateBuffer *buffer)
{
	gint64 frame = lrg_state_buffer_read_int64 (buffer);
	guint  n_players = lrg_state_buffer_read_uint8 (buffer);
	guint  n = lrg_state_buffer_read_uint8 (buffer);
	guint  i;

	if (!lrg_state_buffer_check (buffer, NULL) || frame < 0 || n_players == 0 || n_players > LRG_SIMULATION_MAX_PLAYERS)
		return FALSE;
	if (n_players != lrg_simulation_get_n_players (self->simulation))
	{
		if (self->failure == NULL)
			g_set_error (&self->failure, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_INCOMPATIBLE,
			             "The match has %u players, the simulation %u", n_players,
			             lrg_simulation_get_n_players (self->simulation));
		return TRUE;
	}
	/* frames are missing: what is there is played, then a state is needed */
	if (self->read_to >= 0 && frame > self->read_to)
	{
		g_queue_clear_full (&self->frames, (GDestroyNotify) frame_free);
		self->read_to = -1;
		self->frame = -1;
	}
	for (i = 0; i < n; i++, frame++)
	{
		Frame *one = g_new0 (Frame, 1);
		guint  p;

		for (p = 0; p < n_players; p++)
		{
			one->inputs[p] = lrg_input_snapshot_new ();
			one->n++;
			if (!lrg_input_snapshot_read (one->inputs[p], buffer))
			{
				frame_free (one);
				return FALSE;
			}
		}
		if (self->read_to >= 0 && frame < self->read_to)
		{
			frame_free (one);
			continue;
		}
		/* before the first state there is a queue too: it begins with the
		 * frame of the state that is arriving */
		if (self->read_to < 0 && (self->arriving == NULL || frame != self->arriving->frame))
		{
			frame_free (one);
			continue;
		}
		g_queue_push_tail (&self->frames, one);
		self->read_to = frame + 1;
	}
	return TRUE;
}

static gboolean
read_state (LrgMatchViewer *self,
            const guint8   *data,
            gsize           size)
{
	gint64  frame;
	guint32 total;
	guint32 offset;

	if (size <= LRG_MATCH_KEY_HEAD)
		return FALSE;
	frame = (gint64) _lrg_link_get_le (data + 1, 8);
	total = (guint32) _lrg_link_get_le (data + 10, 4);
	offset = (guint32) _lrg_link_get_le (data + 14, 4);
	data += LRG_MATCH_KEY_HEAD;
	size -= LRG_MATCH_KEY_HEAD;
	if (frame < 0 || total == 0 || total > LRG_ROLLBACK_MAX_STATE_SIZE || size > total || offset > total - size)
		return FALSE;
	if (offset == 0)
	{
		g_clear_pointer (&self->arriving, state_free);
		self->arriving = g_new0 (State, 1);
		self->arriving->frame = frame;
		self->arriving->size = total;
		self->arriving->hash = _lrg_link_get_le (data - 8, 8);
		self->arriving->data = g_malloc (total);
		/* the inputs on hand end before it: the ones between never come */
		if (self->read_to >= 0 && frame > self->read_to)
		{
			g_queue_clear_full (&self->frames, (GDestroyNotify) frame_free);
			self->read_to = -1;
			self->frame = -1;
		}
	}
	/* the end of one whose beginning was not seen */
	if (self->arriving == NULL || self->arriving->frame != frame || self->arriving->size != total ||
	    self->arriving->have != offset)
		return TRUE;
	memcpy (self->arriving->data + offset, data, size);
	self->arriving->have += (guint32) size;
	if (self->arriving->have < total)
		return TRUE;
	if (lrg_state_hash_data (self->arriving->data, total, 0) != self->arriving->hash)
	{
		g_clear_pointer (&self->arriving, state_free);
		return FALSE;
	}
	if (self->read_to < 0)
		self->read_to = frame;
	g_queue_push_tail (&self->states, g_steal_pointer (&self->arriving));
	return TRUE;
}

static void
read_record (LrgMatchViewer *self,
             GBytes         *record)
{
	gsize         size;
	const guint8 *data = g_bytes_get_data (record, &size);
	gboolean      is_good = FALSE;

	if (size > 0 && data[0] == LRG_MATCH_KEY)
		is_good = read_state (self, data, size);
	else if (size > 0 && data[0] == LRG_MATCH_INPUTS)
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (record);

		(void) lrg_state_buffer_read_uint8 (buffer);
		is_good = read_inputs (self, buffer);
	}
	else if (size == 9 && data[0] == LRG_MATCH_END)
	{
		self->end = (gint64) _lrg_link_get_le (data + 1, 8);
		is_good = TRUE;
	}
	if (!is_good)
		lrg_log_debug ("A record of the match cannot be read");
}

/* ==========================================================================
 * What comes from the relay
 * ========================================================================== */

static void
on_start (guint32  stream,
          guint32  sequence,
          gpointer user_data)
{
	LrgMatchViewer *self = user_data;

	self->held_due = TRUE;
	self->held_at = 0;
	/* told again, or let in again: it goes on where it is */
	if (self->has_stream && stream == self->stream && (gint32) (sequence - self->in.base) <= 0)
		return;
	forget_records (self);
	self->has_stream = TRUE;
	self->stream = stream;
	_lrg_stream_window_begin (&self->in, sequence);
	self->read = sequence;
}

static void
on_record (guint32       stream,
           guint32       sequence,
           const guint8 *data,
           gsize         size,
           gpointer      user_data)
{
	LrgMatchViewer *self = user_data;
	guint8          key[LRG_LINK_SECRET_SIZE];
	guint8          header[5];
	guint8          plain[LRG_RELAY_MAX_RECORD];
	guint           slot = sequence % LRG_RELAY_WINDOW;

	if (!self->has_stream || stream != self->stream || size <= LRG_MATCH_OVERHEAD || size > sizeof plain)
		return;
	self->held_due = TRUE;
	/* there already, or not yet wanted. A slot that is still to be read is
	 * not free: the relay sends this one again */
	if (sequence - self->in.base >= LRG_RELAY_WINDOW || self->records[slot] != NULL)
		return;
	_lrg_match_stream_make_key (self->key, data, stream, key);
	_lrg_link_put_le (header, stream, 4);
	/* the flags, the last byte of the header before the data */
	header[4] = data[-1];
	if (!_lrg_link_decrypt (self->cipher, key, sequence, header, sizeof header, data + LRG_MATCH_SALT,
	                        size - LRG_MATCH_SALT, plain))
	{
		if (self->unopened < MOST_UNOPENED)
			self->unopened++;
		OPENSSL_cleanse (key, sizeof key);
		return;
	}
	OPENSSL_cleanse (key, sizeof key);
	self->unopened = 0;
	if (!_lrg_stream_window_receive (&self->in, sequence))
		return;
	self->records[slot] = g_bytes_new (plain, size - LRG_MATCH_OVERHEAD);
}

/* Reads the records before the window's base */
static void
read_records (LrgMatchViewer *self)
{
	/* what lies further on waits for what is missing before it */
	for (; self->has_stream && self->read != self->in.base; self->read++)
	{
		g_autoptr(GBytes) record = g_steal_pointer (&self->records[self->read % LRG_RELAY_WINDOW]);

		if (record != NULL)
			read_record (self, record);
	}
}

/* ==========================================================================
 * Showing
 * ========================================================================== */

static gboolean
load_state (LrgMatchViewer  *self,
            const State     *state,
            GError         **error)
{
	g_autoptr(GBytes) bytes = g_bytes_new (state->data, state->size);

	if (!lrg_simulation_load_bytes (self->simulation, bytes, error))
		return FALSE;
	self->frame = state->frame;
	return TRUE;
}

/*
 * catch_state:
 *
 * Deals with the states up to the frame that comes next. The first one is
 * loaded; so is the newest when there is too much to show; the others are
 * compared.
 */
static gboolean
catch_state (LrgMatchViewer  *self,
             GError         **error)
{
	gboolean behind = g_queue_get_length (&self->frames) > MOST_WAITING;
	State   *newest = g_queue_peek_tail (&self->states);

	if (newest != NULL && (self->frame < 0 || (behind && newest->frame > self->frame)))
	{
		/* the queue of frames begins with the frame that was next, or with
		 * the first state that arrived whole */
		gint64 first = self->read_to - (gint64) g_queue_get_length (&self->frames);

		if (newest->frame < first || newest->frame > self->read_to)
			return TRUE;
		if (!load_state (self, newest, error))
			return FALSE;
		for (; first < newest->frame; first++)
			frame_free (g_queue_pop_head (&self->frames));
		g_queue_clear_full (&self->states, (GDestroyNotify) state_free);
		self->flowing = FALSE;
		return TRUE;
	}
	while (self->frame >= 0 && !g_queue_is_empty (&self->states) &&
	       ((State *) g_queue_peek_head (&self->states))->frame <= self->frame)
	{
		State   *state = g_queue_pop_head (&self->states);
		gboolean is_same = state->frame < self->frame || lrg_simulation_checksum (self->simulation) == state->hash;
		gboolean is_loaded = is_same || load_state (self, state, error);

		state_free (state);
		if (!is_loaded)
			return FALSE;
		if (!is_same)
			g_signal_emit (self, signals[SIGNAL_DESYNC], 0, self->frame);
	}
	return TRUE;
}

/* How many frames to show now */
static guint
count_steps (LrgMatchViewer *self)
{
	guint waiting = g_queue_get_length (&self->frames);

	if (self->frame < 0 || waiting == 0)
	{
		self->flowing = FALSE;
		return 0;
	}
	/* nothing more will come */
	if (self->end >= 0 && self->read_to >= self->end)
		self->flowing = TRUE;
	if (!self->flowing && waiting < self->buffer)
		return 0;
	self->flowing = TRUE;
	if (self->end >= 0 || waiting <= 2 * self->buffer + 12)
		return 1;
	/* a little faster at first, so that it can hardly be seen */
	return MIN (2 + waiting / 120, MOST_STEPS);
}

gboolean
lrg_match_viewer_advance (LrgMatchViewer  *self,
                          GError         **error)
{
	guint steps;

	g_return_val_if_fail (LRG_IS_MATCH_VIEWER (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (self->failure == NULL)
	{
		self->now = (self->time_func != NULL ? self->time_func (self->time_data) : g_get_monotonic_time ()) / 1000;
		_lrg_relay_client_step (self->relay, self->now);
		_lrg_relay_client_pump (self->relay);
		read_records (self);
		if (self->has_stream &&
		    ((self->held_due && self->now - self->held_at >= HELD_INTERVAL) ||
		     (_lrg_stream_window_has_gap (&self->in) && self->now - self->held_at >= HELD_AGAIN)))
		{
			_lrg_relay_client_send_held (self->relay, self->stream, &self->in);
			self->held_at = self->now;
			self->held_due = FALSE;
		}
		if (self->unopened >= MOST_UNOPENED && self->failure == NULL)
			g_set_error_literal (&self->failure, LRG_RELAY_ERROR, LRG_RELAY_ERROR_KEY, "The match was sealed with another key");
	}
	if (self->failure == NULL && catch_state (self, &self->failure))
	{
		for (steps = count_steps (self); steps > 0 && !g_queue_is_empty (&self->frames); steps--)
		{
			Frame *frame = g_queue_pop_head (&self->frames);

			lrg_simulation_step (self->simulation, frame->inputs, frame->n);
			self->frame++;
			frame_free (frame);
			if (!catch_state (self, &self->failure))
				break;
		}
	}
	if (self->failure != NULL)
	{
		if (error != NULL)
			*error = g_error_copy (self->failure);
		return FALSE;
	}
	/* what the relay says matters only when there is nothing left to show */
	if (self->relay->error != NULL && self->end < 0 && g_queue_is_empty (&self->frames))
	{
		if (error != NULL)
			*error = g_error_copy (self->relay->error);
		return FALSE;
	}
	return TRUE;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_match_viewer_get_property (GObject    *object,
                               guint       prop_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
	switch (prop_id)
	{
	case PROP_BUFFER:
		g_value_set_uint (value, LRG_MATCH_VIEWER (object)->buffer);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_match_viewer_set_property (GObject      *object,
                               guint         prop_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
	switch (prop_id)
	{
	case PROP_BUFFER:
		LRG_MATCH_VIEWER (object)->buffer = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_match_viewer_finalize (GObject *object)
{
	LrgMatchViewer *self = LRG_MATCH_VIEWER (object);

	g_clear_pointer (&self->relay, _lrg_relay_client_free);
	forget_records (self);
	g_queue_clear_full (&self->states, (GDestroyNotify) state_free);
	g_queue_clear_full (&self->frames, (GDestroyNotify) frame_free);
	g_clear_error (&self->failure);
	g_clear_pointer (&self->key, g_bytes_unref);
	g_clear_pointer (&self->cipher, EVP_CIPHER_CTX_free);
	g_clear_object (&self->simulation);
	if (self->time_destroy != NULL)
		self->time_destroy (self->time_data);

	G_OBJECT_CLASS (lrg_match_viewer_parent_class)->finalize (object);
}

static void
lrg_match_viewer_class_init (LrgMatchViewerClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_match_viewer_get_property;
	object_class->set_property = lrg_match_viewer_set_property;
	object_class->finalize = lrg_match_viewer_finalize;

	/**
	 * LrgMatchViewer:buffer:
	 *
	 * Frames that wait before the first is shown. They bridge a connection
	 * that falters; more of them show the match later.
	 *
	 * Since: 0.44
	 */
	properties[PROP_BUFFER] =
		g_param_spec_uint ("buffer", "Buffer", "Frames that wait before the first is shown",
		                   1, 3600, 18, G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgMatchViewer::desync:
	 * @self: the viewer
	 * @frame: the frame at which it was found
	 *
	 * The simulation had come to another state than the match, and was given
	 * the right one. The simulations of the two are not the same, or not
	 * deterministic.
	 *
	 * Since: 0.44
	 */
	signals[SIGNAL_DESYNC] =
		g_signal_new ("desync", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, G_TYPE_INT64);
}

static void
lrg_match_viewer_init (LrgMatchViewer *self)
{
	g_queue_init (&self->states);
	g_queue_init (&self->frames);
	self->cipher = EVP_CIPHER_CTX_new ();
	self->read_to = -1;
	self->frame = -1;
	self->end = -1;
}

LrgMatchViewer *
lrg_match_viewer_new_with_socket (LrgSimulation         *simulation,
                                  LrgDatagramSocket     *socket,
                                  const gchar           *relay_host,
                                  guint16                relay_port,
                                  const LrgRelayTicket  *ticket,
                                  GBytes                *key,
                                  GError               **error)
{
	static const LrgRelayEvents   events = { NULL, NULL, on_start, on_record, NULL };
	g_autoptr(GInetSocketAddress) relay = NULL;
	LrgMatchViewer               *self;

	g_return_val_if_fail (LRG_IS_SIMULATION (simulation), NULL);
	g_return_val_if_fail (LRG_IS_DATAGRAM_SOCKET (socket), NULL);
	g_return_val_if_fail (relay_host != NULL, NULL);
	g_return_val_if_fail (ticket != NULL, NULL);
	g_return_val_if_fail (key != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if ((lrg_relay_ticket_get_role (ticket) & LRG_RELAY_ROLE_VIEWER) == 0)
	{
		g_set_error_literal (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET, "The ticket is not a viewer's");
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
	self = g_object_new (LRG_TYPE_MATCH_VIEWER, NULL);
	self->simulation = g_object_ref (simulation);
	self->key = g_bytes_ref (key);
	self->relay = _lrg_relay_client_new (socket, relay, ticket, &events, self);
	self->relay->hidden = TRUE;
	return self;
}

LrgMatchViewer *
lrg_match_viewer_new (LrgSimulation         *simulation,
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
	       lrg_match_viewer_new_with_socket (simulation, LRG_DATAGRAM_SOCKET (socket), relay_host, relay_port, ticket, key, error);
}

void
lrg_match_viewer_set_time_func (LrgMatchViewer      *self,
                                LrgRollbackTimeFunc  func,
                                gpointer             user_data,
                                GDestroyNotify       destroy)
{
	g_return_if_fail (LRG_IS_MATCH_VIEWER (self));

	if (self->time_destroy != NULL)
		self->time_destroy (self->time_data);
	self->time_func = func;
	self->time_data = user_data;
	self->time_destroy = destroy;
}

gboolean
lrg_match_viewer_set_ticket (LrgMatchViewer        *self,
                             const LrgRelayTicket  *ticket,
                             GError               **error)
{
	g_return_val_if_fail (LRG_IS_MATCH_VIEWER (self), FALSE);
	g_return_val_if_fail (ticket != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if ((lrg_relay_ticket_get_role (ticket) & LRG_RELAY_ROLE_VIEWER) == 0)
	{
		g_set_error_literal (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET, "The ticket is not a viewer's");
		return FALSE;
	}
	_lrg_relay_client_set_ticket (self->relay, ticket);
	return TRUE;
}

LrgMatchViewerState
lrg_match_viewer_get_state (LrgMatchViewer *self)
{
	g_return_val_if_fail (LRG_IS_MATCH_VIEWER (self), LRG_MATCH_VIEWER_FAILED);

	if (self->failure != NULL)
		return LRG_MATCH_VIEWER_FAILED;
	if (self->end >= 0 && (self->frame >= self->end || (self->frame < 0 && self->read_to < 0)))
		return LRG_MATCH_VIEWER_ENDED;
	if (self->flowing)
		return LRG_MATCH_VIEWER_PLAYING;
	if (self->relay->state == LRG_RELAY_STATE_OUT)
		return LRG_MATCH_VIEWER_FAILED;
	return self->relay->state == LRG_RELAY_STATE_IN ? LRG_MATCH_VIEWER_WAITING : LRG_MATCH_VIEWER_CONNECTING;
}

gint64
lrg_match_viewer_get_frame (LrgMatchViewer *self)
{
	g_return_val_if_fail (LRG_IS_MATCH_VIEWER (self), -1);

	return self->frame;
}

guint
lrg_match_viewer_get_frames_behind (LrgMatchViewer *self)
{
	g_return_val_if_fail (LRG_IS_MATCH_VIEWER (self), 0);

	return g_queue_get_length (&self->frames);
}

LrgSimulation *
lrg_match_viewer_get_simulation (LrgMatchViewer *self)
{
	g_return_val_if_fail (LRG_IS_MATCH_VIEWER (self), NULL);

	return self->simulation;
}
