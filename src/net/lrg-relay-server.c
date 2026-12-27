/* lrg-relay-server.c - where players meet, and what carries them if need be
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * How somebody gets in:
 *
 *   knock    a ticket. Answered with a cookie, which is a hash of the
 *            address, and nothing is remembered. So nobody can have the
 *            relay send to an address that is not theirs.
 *   join     the ticket again with the cookie, and a tag by the ticket's
 *            key: that it came from who the lobby gave the ticket to.
 *   welcome  a session number, picked at random. Data carries it; without
 *            having seen it nobody can speak for another.
 *
 * A session belongs to one address. From another one it is told to join
 * again, for only the cookie proves an address.
 *
 * Nothing the relay sends to an address that has not proved itself is
 * larger than what came from there.
 *
 * The stream of a match: the host numbers its records and sends them once.
 * The relay keeps those that a new viewer needs, copies them to every
 * viewer and sends again what one of them lacks. What the host's half of
 * the way loses it asks for in the same manner. See LrgStreamWindow.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_NET

#include "lrg-relay-server.h"
#include "lrg-relay-private.h"
#include "../lrg-log.h"

#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/rand.h>
#include <string.h>

/* All times in milliseconds */
#define COOKIE_TIME       (30000)
#define SILENCE           (15000)     /* until a member counts as gone */
#define TAKEOVER          (5000)      /* a ticket that long unused may be used from elsewhere */
#define CARE_INTERVAL     (10)        /* between looks at all streams */
#define HELD_INTERVAL     (50)        /* of what the relay tells the host */
#define HELD_AGAIN        (300)
#define START_AGAIN       (300)
#define MEMBERS_AGAIN     (300)       /* until it says that it has the list */
#define MEMBERS_NEXT      (100)       /* between two lists that differ */
#define JOINS_AT_ONCE     (8.0)       /* a seat may join so often in a row ... */
#define JOINS_A_SECOND    (1.0)       /* ... and then no more than this */
#define SEAT_KEPT         (2 * COOKIE_TIME)   /* as long as a cookie is good */
#define SEAT_TICKETS      (4u)
#define FORGIVEN_AFTER    (60000)     /* a viewer that kept up so long starts from nought */
#define RECORD_COST       (128u)      /* bytes of memory a record takes beside its own */
#define MOST_DATAGRAMS    (8192u)     /* read in one step */
#define MOST_SOURCES      (4u)        /* who may send the stream of a match, one after the other */
#define MOST_SKIPS        (3u)        /* a viewer may fall behind so often */
#define ENTRY_SIZE        (4u + 1u + LRG_RELAY_PLACE_SIZE + 1u + LRG_RELAY_MAX_PLACES * LRG_RELAY_PLACE_SIZE)
#define PART_SIZE         (LRG_RELAY_MAX_DATAGRAM - LRG_RELAY_CONTROL_HEADER - LRG_LINK_TAG_SIZE)

typedef struct _Room Room;

typedef struct
{
	Room               *room;
	LrgRelayClaim       claim;
	GInetSocketAddress *place;
	GPtrArray          *homes;        /* GInetSocketAddress */
	gboolean            hidden;
	LrgRelaySeal        seal;
	guint64             joined_with;  /* the counter of its join */
	gint64              heard;
	gdouble             budget;       /* bytes it may still send, or be sent as a viewer */
	gint64              budget_at;
	guint32             knows;        /* the version of the list it has */
	guint32             told;         /* the one it was sent last */
	gint64              told_at;

	/* a viewer */
	LrgStreamWindow    *window;
	gboolean            started;
	gboolean            confirmed;    /* it said something about this stream */
	gint64              start_at;     /* when it was last told where it begins */
	guint               skips;
	gint64              skipped_at;
} Member;

/* What is remembered of a seat, also for a while after it was left: so a
 * recorded join is worth nothing, and nobody makes work by coming and going */
typedef struct
{
	struct
	{
		guint8  serial[8];
		guint64 counter;
	}       used[SEAT_TICKETS];     /* by the last tickets it was taken with */
	guint   next;
	gdouble joins;
	gint64  joins_at;
	gint64  heard;
} Seat;

typedef struct
{
	GBytes *data;      /* as it goes out, but for the session */
	guint8  flags;
} Record;

struct _Room
{
	guint8           id[16];
	GPtrArray       *members;     /* Member, owned */
	guint            n_viewers;
	guint32          version;     /* of the list of players */
	GHashTable      *seats;       /* number and role -> Seat */

	gboolean         has_stream;
	guint32          stream;
	Member          *source;
	LrgStreamWindow  in;
	GHashTable      *records;     /* sequence -> Record */
	gsize            bytes;
	guint32          first;       /* the oldest record kept */
	guint32          head;        /* one after the newest */
	GArray          *keys;        /* guint32: where whole key frames begin, the oldest first */
	guint32          looked;      /* the first record not looked at for key frames */
	gboolean         in_key;      /* the ones looked at ended within a key frame ... */
	guint32          key_first;   /* ... that begins here */
	gint64           held_at;
	gboolean         held_due;
};

struct _LrgRelayServer
{
	GObject            parent_instance;

	LrgDatagramSocket *socket;
	GPtrArray         *secrets;      /* GBytes */
	guint8             cookie_secret[LRG_LINK_SECRET_SIZE];
	GHashTable        *rooms;        /* id -> Room */
	GHashTable        *sessions;     /* guint64 -> Member, not owned */
	gint64             now;
	gint64             unix_time;
	gint64             cared_at;
	gint64             forgot_at;    /* seats that were left long ago */

	guint              max_rooms;
	guint              max_players;
	guint              max_viewers;
	guint              bytes_per_second;
	guint              viewer_bytes_per_second;
	guint              stream_cache;
	guint              max_ticket_time;

	guint64            n_carried;
	guint64            n_copied;
	guint64            n_repaired;
	guint64            n_refused;
	guint64            n_dropped;
};

enum
{
	PROP_0,
	PROP_MAX_ROOMS,
	PROP_MAX_PLAYERS,
	PROP_MAX_VIEWERS,
	PROP_BYTES_PER_SECOND,
	PROP_VIEWER_BYTES_PER_SECOND,
	PROP_STREAM_CACHE,
	PROP_MAX_TICKET_TIME,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE (LrgRelayServer, lrg_relay_server, G_TYPE_OBJECT)

/* ==========================================================================
 * Rooms and members
 * ========================================================================== */

static guint
hash_id (gconstpointer id)
{
	return (guint) _lrg_link_get_le (id, 4);
}

static gboolean
equal_id (gconstpointer a,
          gconstpointer b)
{
	return memcmp (a, b, 16) == 0;
}

static void
record_free (Record *record)
{
	g_bytes_unref (record->data);
	g_free (record);
}

static void
member_free (Member *member)
{
	g_clear_object (&member->place);
	g_clear_pointer (&member->homes, g_ptr_array_unref);
	g_clear_pointer (&member->window, g_free);
	_lrg_relay_seal_clear (&member->seal);
	g_free (member);
}

static void
room_free (Room *room)
{
	g_clear_pointer (&room->members, g_ptr_array_unref);
	g_clear_pointer (&room->records, g_hash_table_unref);
	g_clear_pointer (&room->keys, g_array_unref);
	g_clear_pointer (&room->seats, g_hash_table_unref);
	g_free (room);
}

static gboolean
is_player (const Member *member)
{
	return (member->claim.role & LRG_RELAY_ROLE_PLAYER) != 0;
}

static gboolean
is_viewer (const Member *member)
{
	return (member->claim.role & LRG_RELAY_ROLE_VIEWER) != 0;
}

/* Who shares a number with whom: a player and the one who sends the match's
 * stream (often the same program) and a viewer may each have a 0 */
static LrgRelayRole
seat_of (LrgRelayRole role)
{
	if ((role & LRG_RELAY_ROLE_VIEWER) != 0)
		return LRG_RELAY_ROLE_VIEWER;
	return (role & LRG_RELAY_ROLE_PLAYER) != 0 ? LRG_RELAY_ROLE_PLAYER : LRG_RELAY_ROLE_BROADCAST;
}

static guint
count_seats (Room         *room,
             LrgRelayRole  seat)
{
	guint n = 0;
	guint i;

	for (i = 0; i < room->members->len; i++)
		if (seat_of (((Member *) g_ptr_array_index (room->members, i))->claim.role) == seat)
			n++;
	return n;
}

static void
send_to (LrgRelayServer     *self,
         GInetSocketAddress *to,
         const guint8       *data,
         gsize               size)
{
	lrg_datagram_socket_send (self->socket, to, data, size);
}

static void
send_sealed (LrgRelayServer *self,
             Member         *member,
             LrgRelayKind    kind,
             gconstpointer   data,
             gsize           size)
{
	guint8 out[LRG_RELAY_MAX_DATAGRAM];
	gsize  length;

	g_return_if_fail (size <= PART_SIZE);

	length = _lrg_relay_seal_make (&member->seal, kind, data, size, out);
	if (length > 0)
		send_to (self, member->place, out, length);
}

/* Tells one player who else is there; as many datagrams as it takes */
static void
send_members (LrgRelayServer *self,
              Member         *member)
{
	guint8   data[PART_SIZE];
	LrgWire  wire;
	guint    per_part = (guint) ((PART_SIZE - 7u) / ENTRY_SIZE);
	guint    n = count_seats (member->room, LRG_RELAY_ROLE_PLAYER);
	guint    parts = MAX ((n + per_part - 1) / per_part, 1u);
	guint    part = 0;
	guint    in_part = 0;
	guint    left = n;
	guint    i;
	guint    k;

	member->told_at = self->now;
	member->told = member->room->version;
	_lrg_wire_init (&wire, data, sizeof data);
	for (i = 0; i <= member->room->members->len; i++)
	{
		const Member *other = i < member->room->members->len ? g_ptr_array_index (member->room->members, i) : NULL;

		if (wire.at == 0)
		{
			_lrg_wire_put (&wire, member->room->version, 4);
			_lrg_wire_put (&wire, part, 1);
			_lrg_wire_put (&wire, parts, 1);
			_lrg_wire_put (&wire, MIN (left, per_part), 1);
		}
		if (other != NULL && is_player (other))
		{
			_lrg_wire_put (&wire, other->claim.member, 4);
			_lrg_wire_put (&wire, other->hidden ? LRG_RELAY_FLAG_HIDDEN : 0u, 1);
			_lrg_wire_put_place (&wire, other->hidden ? NULL : other->place);
			_lrg_wire_put (&wire, other->hidden ? 0 : other->homes->len, 1);
			for (k = 0; k < other->homes->len && !other->hidden; k++)
				_lrg_wire_put_place (&wire, g_ptr_array_index (other->homes, k));
			in_part++;
			left--;
		}
		if (in_part == per_part || (other == NULL && (in_part > 0 || part == 0)))
		{
			send_sealed (self, member, LRG_RELAY_KIND_MEMBERS, data, wire.at);
			_lrg_wire_init (&wire, data, sizeof data);
			in_part = 0;
			part++;
		}
	}
}

/* The list is another one. look_after_all() sends it, so that many changes
 * at once make one list and nobody can have the others flooded. */
static void
tell_all (Room *room)
{
	room->version++;
}

/* Whether a player has to be sent the list now */
static gboolean
is_untold (LrgRelayServer *self,
           const Member   *member)
{
	const guint32 version = member->room->version;

	return is_player (member) && member->knows != version &&
	       self->now - member->told_at >= (member->told != version ? MEMBERS_NEXT : MEMBERS_AGAIN);
}

static void
remove_member (LrgRelayServer *self,
               Member         *member,
               gboolean        tell)
{
	Room     *room = member->room;
	gboolean  was_player = is_player (member);

	if (is_viewer (member))
		room->n_viewers--;
	if (room->source == member)
		room->source = NULL;
	g_hash_table_remove (self->sessions, &member->seal.session);
	g_ptr_array_remove_fast (room->members, member);
	if (room->members->len == 0)
		g_hash_table_remove (self->rooms, room->id);
	else if (was_player && tell)
		tell_all (room);
}

/* Bytes that may go at @rate a second, saved up for one second at most */
static gboolean
spend (LrgRelayServer *self,
       Member         *member,
       guint           rate,
       gsize           size)
{
	gdouble most = MAX ((gdouble) rate, 4.0 * LRG_RELAY_MAX_DATAGRAM);

	member->budget = MIN (member->budget + (gdouble) (self->now - member->budget_at) * rate / 1000.0, most);
	member->budget_at = self->now;
	if (member->budget < (gdouble) size)
		return FALSE;
	member->budget -= (gdouble) size;
	return TRUE;
}

/* ==========================================================================
 * Getting in
 * ========================================================================== */

/* Which cookie an address gets in a stretch of time */
static void
make_cookie (LrgRelayServer     *self,
             GInetSocketAddress *place,
             gint64              stretch,
             guint8             *out)
{
	guint8  data[LRG_RELAY_PLACE_SIZE + 8];
	guint8  digest[LRG_LINK_SECRET_SIZE];
	LrgWire wire;

	_lrg_wire_init (&wire, data, sizeof data);
	_lrg_wire_put_place (&wire, place);
	_lrg_wire_put (&wire, (guint64) stretch, 8);
	_lrg_link_hmac (self->cookie_secret, sizeof self->cookie_secret, data, sizeof data, NULL, 0, digest);
	memcpy (out, digest, LRG_RELAY_COOKIE_SIZE);
}

static gboolean
check_cookie (LrgRelayServer     *self,
              GInetSocketAddress *place,
              const guint8       *cookie)
{
	guint8 expected[LRG_RELAY_COOKIE_SIZE];
	gint64 stretch = self->now / COOKIE_TIME;

	make_cookie (self, place, stretch, expected);
	if (CRYPTO_memcmp (expected, cookie, sizeof expected) == 0)
		return TRUE;
	make_cookie (self, place, stretch - 1, expected);
	return CRYPTO_memcmp (expected, cookie, sizeof expected) == 0;
}

/* A tag over all that is in @wire so far */
static void
put_tag (LrgWire      *wire,
         const guint8 *key)
{
	guint8 digest[LRG_LINK_SECRET_SIZE] = { 0 };

	if (key != NULL)
		_lrg_link_hmac (key, LRG_LINK_SECRET_SIZE, wire->data, wire->at, NULL, 0, digest);
	_lrg_wire_put_data (wire, digest, LRG_LINK_TAG_SIZE);
}

/* @key is NULL when the ticket was not genuine: then nothing can be proved */
static void
refuse (LrgRelayServer     *self,
        GInetSocketAddress *to,
        const guint8       *key,
        guint64             counter,
        LrgRelayError       why)
{
	guint8  data[64];
	LrgWire wire;

	self->n_refused++;
	_lrg_relay_begin (&wire, data, sizeof data, LRG_RELAY_KIND_REFUSED);
	_lrg_wire_put (&wire, (guint64) why, 1);
	_lrg_wire_put (&wire, counter, 8);
	put_tag (&wire, key);
	send_to (self, to, data, wire.at);
}

static void
handle_knock (LrgRelayServer     *self,
              GInetSocketAddress *from)
{
	guint8  data[64];
	guint8  cookie[LRG_RELAY_COOKIE_SIZE];
	LrgWire wire;

	make_cookie (self, from, self->now / COOKIE_TIME, cookie);
	_lrg_relay_begin (&wire, data, sizeof data, LRG_RELAY_KIND_COOKIE);
	_lrg_wire_put_data (&wire, cookie, sizeof cookie);
	send_to (self, from, data, wire.at);
}

static Room *
find_room (LrgRelayServer *self,
           const guint8   *id)
{
	Room *room = g_hash_table_lookup (self->rooms, id);

	if (room != NULL || g_hash_table_size (self->rooms) >= self->max_rooms)
		return room;
	room = g_new0 (Room, 1);
	memcpy (room->id, id, sizeof room->id);
	room->members = g_ptr_array_new_with_free_func ((GDestroyNotify) member_free);
	room->records = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, (GDestroyNotify) record_free);
	room->keys = g_array_new (FALSE, FALSE, sizeof (guint32));
	room->seats = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_free);
	g_hash_table_insert (self->rooms, room->id, room);
	return room;
}

static Member *
find_member (Room         *room,
             guint         number,
             LrgRelayRole  seat)
{
	guint i;

	for (i = 0; i < room->members->len; i++)
	{
		Member *member = g_ptr_array_index (room->members, i);

		if (member->claim.member == number && seat_of (member->claim.role) == seat)
			return member;
	}
	return NULL;
}

static Seat *
find_seat (Room                *room,
           const LrgRelayClaim *claim)
{
	gint64  key = ((gint64) seat_of (claim->role) << 32) | (gint64) claim->member;
	Seat   *seat = g_hash_table_lookup (room->seats, &key);

	if (seat != NULL)
		return seat;
	seat = g_new0 (Seat, 1);
	seat->joins = JOINS_AT_ONCE;
	g_hash_table_insert (room->seats, g_memdup2 (&key, sizeof key), seat);
	return seat;
}

/* Which of the tickets a seat was taken with this one is; SEAT_TICKETS if it is new */
static guint
find_ticket (const Seat          *seat,
             const LrgRelayClaim *claim)
{
	guint i;

	for (i = 0; i < SEAT_TICKETS; i++)
		if (seat->used[i].counter > 0 && memcmp (seat->used[i].serial, claim->serial, sizeof claim->serial) == 0)
			break;
	return i;
}

/* Seats that were left longer ago than any recording of a join is good for */
static void
forget_seats (LrgRelayServer *self,
              Room           *room)
{
	GHashTableIter  iter;
	gpointer        seat;

	g_hash_table_iter_init (&iter, room->seats);
	while (g_hash_table_iter_next (&iter, NULL, &seat))
		if (self->now - ((const Seat *) seat)->heard > SEAT_KEPT + SILENCE)
			g_hash_table_iter_remove (&iter);
}

static gboolean
same_places (GPtrArray *a,
             GPtrArray *b)
{
	guint i;

	if (a == NULL || a->len != b->len)
		return FALSE;
	for (i = 0; i < a->len; i++)
		if (!_lrg_wire_same_place (g_ptr_array_index (a, i), g_ptr_array_index (b, i)))
			return FALSE;
	return TRUE;
}

static void
welcome (LrgRelayServer *self,
         Member         *member,
         const guint8   *key)
{
	guint8  data[96];
	LrgWire wire;

	_lrg_relay_begin (&wire, data, sizeof data, LRG_RELAY_KIND_WELCOME);
	_lrg_wire_put (&wire, member->joined_with, 8);
	_lrg_wire_put (&wire, member->seal.session, 8);
	_lrg_wire_put_place (&wire, member->place);
	_lrg_wire_put (&wire, (guint64) CLAMP (member->claim.valid_until - self->unix_time, 0, G_MAXUINT32), 4);
	put_tag (&wire, key);
	send_to (self, member->place, data, wire.at);
}

static gboolean
handle_join (LrgRelayServer     *self,
             GInetSocketAddress *from,
             LrgWire            *wire)
{
	g_autoptr(GPtrArray)  homes = g_ptr_array_new_with_free_func (g_object_unref);
	const guint8         *ticket = _lrg_wire_get_data (wire, LRG_RELAY_TICKET_SIZE);
	const guint8         *cookie = _lrg_wire_get_data (wire, LRG_RELAY_COOKIE_SIZE);
	guint64               counter = _lrg_wire_get (wire, 8);
	guint64               before = _lrg_wire_get (wire, 8);
	guint                 flags = (guint) _lrg_wire_get (wire, 1);
	guint                 n = (guint) _lrg_wire_get (wire, 1);
	const guint8         *tag;
	LrgRelayClaim         claim;
	guint8                key[LRG_LINK_SECRET_SIZE];
	guint8                digest[LRG_LINK_SECRET_SIZE];
	gsize                 signed_size;
	Member               *member;
	Room                 *room;
	Seat                 *seat = NULL;
	gboolean              hidden = (flags & LRG_RELAY_FLAG_HIDDEN) != 0;
	gboolean              changed;
	guint                 used;
	guint64               session = 0;
	guint                 i;

	for (i = 0; i < MIN (n, LRG_RELAY_MAX_PLACES); i++)
	{
		GInetSocketAddress *home = _lrg_wire_get_place (wire);

		if (home != NULL)
			g_ptr_array_add (homes, home);
	}
	signed_size = wire->at;
	tag = _lrg_wire_get_data (wire, LRG_LINK_TAG_SIZE);
	if (wire->bad || wire->at != wire->size || n > LRG_RELAY_MAX_PLACES || !check_cookie (self, from, cookie))
		return FALSE;

	/* 1. The ticket is the lobby's, and this is who got it */
	for (i = 0; i < self->secrets->len; i++)
		if (_lrg_relay_ticket_check (g_ptr_array_index (self->secrets, i), ticket, key))
			break;
	if (i == self->secrets->len)
	{
		refuse (self, from, NULL, counter, LRG_RELAY_ERROR_TICKET);
		return TRUE;
	}
	_lrg_link_hmac (key, sizeof key, wire->data, signed_size, NULL, 0, digest);
	if (CRYPTO_memcmp (digest, tag, LRG_LINK_TAG_SIZE) != 0)
		return FALSE;
	_lrg_relay_ticket_read (ticket, &claim);
	if (claim.valid_until <= self->unix_time || claim.valid_until - self->unix_time > (gint64) self->max_ticket_time)
	{
		refuse (self, from, key, counter,
		        claim.valid_until <= self->unix_time ? LRG_RELAY_ERROR_EXPIRED : LRG_RELAY_ERROR_TICKET);
		return TRUE;
	}
	/* a viewer is a viewer and nothing else */
	if ((claim.role & LRG_RELAY_ROLE_VIEWER) != 0)
		claim.role = LRG_RELAY_ROLE_VIEWER;

	/* 2. There is room, and nobody sits there, or it is the same one again */
	room = find_room (self, claim.room);
	member = room != NULL ? find_member (room, claim.member, seat_of (claim.role)) : NULL;
	if (room != NULL && room->members->len > 0)
	{
		seat = find_seat (room, &claim);
		seat->joins = MIN (seat->joins + (gdouble) (self->now - seat->joins_at) * JOINS_A_SECOND / 1000.0, JOINS_AT_ONCE);
		seat->joins_at = self->now;
		seat->heard = self->now;
		/* a recording, or more often than anybody needs */
		used = find_ticket (seat, &claim);
		if ((used < SEAT_TICKETS && counter <= seat->used[used].counter) || seat->joins < 1.0)
			return FALSE;
		seat->joins -= 1.0;
	}
	if (member != NULL)
	{
		if (before != member->seal.session && self->now - member->heard < TAKEOVER &&
		    !_lrg_wire_same_place (from, member->place))
		{
			refuse (self, from, key, counter, LRG_RELAY_ERROR_IN_USE);
			return TRUE;
		}
	}
	else if (room == NULL ||
	         count_seats (room, seat_of (claim.role)) >=
	         (seat_of (claim.role) == LRG_RELAY_ROLE_VIEWER ? self->max_viewers :
	          seat_of (claim.role) == LRG_RELAY_ROLE_PLAYER ? self->max_players : MOST_SOURCES))
	{
		refuse (self, from, key, counter, LRG_RELAY_ERROR_FULL);
		if (room != NULL && room->members->len == 0)
			g_hash_table_remove (self->rooms, room->id);
		return TRUE;
	}
	if (RAND_bytes ((guchar *) &session, sizeof session) != 1)
	{
		ERR_clear_error ();
		return FALSE;
	}

	/* 3. In */
	if (member == NULL)
	{
		member = g_new0 (Member, 1);
		member->room = room;
		g_ptr_array_add (room->members, member);
		if (claim.role == LRG_RELAY_ROLE_VIEWER)
		{
			room->n_viewers++;
			member->window = g_new0 (LrgStreamWindow, 1);
		}
	}
	else
	{
		g_hash_table_remove (self->sessions, &member->seal.session);
		if (room->source == member)
			room->source = NULL;
	}
	if (seat == NULL)
	{
		seat = find_seat (room, &claim);
		seat->joins_at = self->now;
	}
	used = find_ticket (seat, &claim);
	if (used == SEAT_TICKETS)
		used = seat->next++ % SEAT_TICKETS;
	seat->used[used].counter = counter;
	memcpy (seat->used[used].serial, claim.serial, sizeof claim.serial);
	seat->heard = self->now;
	changed = member->place == NULL || member->hidden != hidden ||
	          (!hidden && (!_lrg_wire_same_place (member->place, from) || !same_places (member->homes, homes)));
	member->claim = claim;
	g_set_object (&member->place, from);
	g_clear_pointer (&member->homes, g_ptr_array_unref);
	member->homes = g_steal_pointer (&homes);
	member->hidden = hidden;
	member->joined_with = counter;
	member->heard = self->now;
	member->budget_at = self->now;
	member->started = FALSE;
	member->knows = 0;
	member->told = 0;
	member->told_at = self->now - MEMBERS_NEXT;
	_lrg_relay_seal_init (&member->seal, key, session, TRUE);
	g_hash_table_insert (self->sessions, &member->seal.session, member);
	welcome (self, member, key);
	OPENSSL_cleanse (key, sizeof key);
	if (is_player (member) && changed)
		tell_all (room);
	return TRUE;
}

/* ==========================================================================
 * Streams
 * ========================================================================== */

static void
forget_stream (Room *room)
{
	guint i;

	g_hash_table_remove_all (room->records);
	g_array_set_size (room->keys, 0);
	room->looked = 0;
	room->in_key = FALSE;
	room->bytes = 0;
	room->first = 0;
	room->head = 0;
	for (i = 0; i < room->members->len; i++)
		((Member *) g_ptr_array_index (room->members, i))->started = FALSE;
}

/* Lets go of what no viewer needs any more, and of more if it is too much */
static void
trim (LrgRelayServer *self,
      Room           *room)
{
	guint32 keep = room->first;

	/* the last two whole key frames: a new viewer gets the newer, one a little behind goes on */
	if (room->keys->len > 2)
	{
		g_array_remove_range (room->keys, 0, room->keys->len - 2);
		keep = g_array_index (room->keys, guint32, 0);
	}
	while (room->first != room->head && ((gint32) (keep - room->first) > 0 || room->bytes > self->stream_cache))
	{
		const Record *record = g_hash_table_lookup (room->records, GUINT_TO_POINTER (room->first));

		if (record != NULL)
		{
			room->bytes -= g_bytes_get_size (record->data) + RECORD_COST;
			g_hash_table_remove (room->records, GUINT_TO_POINTER (room->first));
		}
		if (room->keys->len > 0 && g_array_index (room->keys, guint32, 0) == room->first)
			g_array_remove_index (room->keys, 0);
		room->first++;
	}
}

/*
 * look_for_keys:
 *
 * A key frame is whole when nothing up to its last record is missing. Each
 * record is looked at once, in the order of their numbers, as soon as there
 * is no gap before it: so the list is in order whatever order they came in.
 */
static void
look_for_keys (Room *room)
{
	for (; room->looked != room->in.base; room->looked++)
	{
		const Record *record = g_hash_table_lookup (room->records, GUINT_TO_POINTER (room->looked));

		if (record == NULL)
		{
			room->in_key = FALSE;       /* let go of already */
			continue;
		}
		if ((record->flags & LRG_RELAY_RECORD_KEY_FIRST) != 0)
		{
			room->in_key = TRUE;
			room->key_first = room->looked;
		}
		if ((record->flags & LRG_RELAY_RECORD_KEY_LAST) == 0)
			continue;
		if (room->in_key && (gint32) (room->key_first - room->first) >= 0)
			g_array_append_val (room->keys, room->key_first);
		room->in_key = FALSE;
	}
}

static void
send_record (LrgRelayServer *self,
             Member         *viewer,
             const Record   *record,
             guint32         sequence)
{
	guint8  out[LRG_RELAY_MAX_DATAGRAM];
	guint   slot = sequence % LRG_RELAY_WINDOW;
	gsize   size;
	const guint8 *data = g_bytes_get_data (record->data, &size);

	memcpy (out, data, size);
	_lrg_link_put_le (out + 4, viewer->seal.session, 8);
	send_to (self, viewer->place, out, size);
	self->n_copied++;
	if ((viewer->window->again[slot / 8] & (1u << (slot % 8))) != 0)
		self->n_repaired++;
}

static guint
viewer_rate (LrgRelayServer *self,
             const Member   *viewer)
{
	guint asked = viewer->claim.bytes_per_second;

	return asked == 0 ? self->viewer_bytes_per_second : MIN (asked, self->viewer_bytes_per_second);
}

static void
offer_record (LrgRelayServer *self,
              Member         *viewer,
              guint32         sequence)
{
	const Record *record = g_hash_table_lookup (viewer->room->records, GUINT_TO_POINTER (sequence));
	gsize         size;

	if (record == NULL)
		return;
	size = g_bytes_get_size (record->data);
	/* what cannot be paid now is not marked as sent, and comes later */
	if (viewer->budget < (gdouble) size && !spend (self, viewer, viewer_rate (self, viewer), 0))
		return;
	if (viewer->budget >= (gdouble) size && _lrg_stream_window_take (viewer->window, sequence, self->now))
	{
		spend (self, viewer, viewer_rate (self, viewer), size);
		send_record (self, viewer, record, sequence);
	}
}

/* Has a viewer begin at the newest whole key frame, if there is one */
static void
start_viewer (LrgRelayServer *self,
              Member         *viewer)
{
	Room   *room = viewer->room;
	guint8  data[8];

	if (!room->has_stream || room->keys->len == 0)
		return;
	if (!viewer->started)
	{
		_lrg_stream_window_begin (viewer->window, g_array_index (room->keys, guint32, room->keys->len - 1));
		viewer->started = TRUE;
		viewer->confirmed = FALSE;
	}
	viewer->start_at = self->now;
	_lrg_link_put_le (data, room->stream, 4);
	_lrg_link_put_le (data + 4, viewer->window->base, 4);
	send_sealed (self, viewer, LRG_RELAY_KIND_START, data, sizeof data);
}

/* FALSE if the viewer was put out */
static gboolean
care_for_viewer (LrgRelayServer *self,
                 Member         *viewer)
{
	Room    *room = viewer->room;
	guint32  i;

	if (viewer->started && (gint32) (room->first - viewer->window->base) > 0)
	{
		/* what it needs next is gone: it goes on further ahead, but not for ever */
		if (self->now - viewer->skipped_at >= FORGIVEN_AFTER)
			viewer->skips = 0;
		viewer->skipped_at = self->now;
		if (++viewer->skips > MOST_SKIPS)
		{
			guint8 why = (guint8) LRG_RELAY_ERROR_TOO_SLOW;

			send_sealed (self, viewer, LRG_RELAY_KIND_BYE, &why, 1);
			remove_member (self, viewer, FALSE);
			return FALSE;
		}
		viewer->started = FALSE;
	}
	if (!viewer->started || (!viewer->confirmed && self->now - viewer->start_at >= START_AGAIN))
		start_viewer (self, viewer);
	if (!viewer->started)
		return TRUE;
	spend (self, viewer, viewer_rate (self, viewer), 0);
	for (i = viewer->window->base; (gint32) (room->head - i) > 0 && i - viewer->window->base < LRG_RELAY_WINDOW; i++)
	{
		if (viewer->budget < LRG_RELAY_MAX_DATAGRAM)
			break;
		offer_record (self, viewer, i);
	}
	return TRUE;
}

static gboolean
handle_record (LrgRelayServer *self,
               Member         *source,
               GBytes         *datagram,
               LrgWire        *wire)
{
	Room    *room = source->room;
	guint32  stream = (guint32) _lrg_wire_get (wire, 4);
	guint32  sequence = (guint32) _lrg_wire_get (wire, 4);
	guint8   flags = (guint8) _lrg_wire_get (wire, 1);
	Record  *record;
	guint    i;

	if (wire->bad || wire->at == wire->size || wire->size > LRG_RELAY_MAX_DATAGRAM ||
	    (source->claim.role & LRG_RELAY_ROLE_BROADCAST) == 0)
		return FALSE;
	if (!room->has_stream || room->stream != stream)
	{
		/* an older one: another host sends by now, or this one's clock is
		 * behind the last one's. It is told which one is there. */
		if (room->has_stream && (gint32) (stream - room->stream) < 0)
		{
			room->source = source;
			room->held_due = TRUE;
			return FALSE;
		}
		forget_stream (room);
		room->has_stream = TRUE;
		room->stream = stream;
		_lrg_stream_window_begin (&room->in, 0);
	}
	room->source = source;
	room->held_due = TRUE;
	if (!_lrg_stream_window_receive (&room->in, sequence))
		return TRUE;
	/* the cache was too small to wait for it */
	if ((gint32) (sequence - room->first) < 0)
	{
		look_for_keys (room);
		return TRUE;
	}

	record = g_new0 (Record, 1);
	record->data = g_bytes_ref (datagram);
	record->flags = flags;
	g_hash_table_insert (room->records, GUINT_TO_POINTER (sequence), record);
	room->bytes += wire->size + RECORD_COST;
	if ((gint32) (sequence + 1 - room->head) > 0)
		room->head = sequence + 1;

	look_for_keys (room);
	trim (self, room);
	for (i = 0; i < room->members->len; i++)
	{
		Member *viewer = g_ptr_array_index (room->members, i);

		if (viewer->started)
			offer_record (self, viewer, sequence);
	}
	return TRUE;
}

/* What the relay has of the stream; for its host */
static void
send_held (LrgRelayServer *self,
           Room           *room)
{
	guint8 data[4 + LRG_RELAY_HELD_SIZE];

	_lrg_link_put_le (data, room->stream, 4);
	_lrg_link_put_le (data + 4, room->in.base, 4);
	_lrg_link_put_le (data + 8, 0, 4);
	_lrg_stream_window_describe (&room->in, data + 12);
	send_sealed (self, room->source, LRG_RELAY_KIND_HELD, data, sizeof data);
	room->held_at = self->now;
	room->held_due = FALSE;
}

static gboolean
handle_held (LrgRelayServer *self,
             Member         *viewer,
             const guint8   *data,
             gsize           size)
{
	if (size != 4 + LRG_RELAY_HELD_SIZE || viewer->window == NULL)
		return FALSE;
	if (!viewer->started || _lrg_link_get_le (data, 4) != viewer->room->stream)
		return TRUE;
	if (_lrg_stream_window_heard (viewer->window, self->now, (guint32) _lrg_link_get_le (data + 4, 4), data + 12))
		viewer->confirmed = TRUE;
	return TRUE;
}

/* ==========================================================================
 * Datagrams
 * ========================================================================== */

/* It does not know the session, or not from there */
static void
send_rejoin (LrgRelayServer     *self,
             GInetSocketAddress *to,
             guint64             session)
{
	guint8  data[16];
	LrgWire wire;

	_lrg_relay_begin (&wire, data, sizeof data, LRG_RELAY_KIND_REJOIN);
	_lrg_wire_put (&wire, session, 8);
	send_to (self, to, data, wire.at);
}

static Member *
find_session (LrgRelayServer     *self,
              GInetSocketAddress *from,
              guint64             session)
{
	Member *member = g_hash_table_lookup (self->sessions, &session);

	if (member != NULL && _lrg_wire_same_place (member->place, from))
		return member;
	send_rejoin (self, from, session);
	return NULL;
}

static gboolean
handle_sealed (LrgRelayServer     *self,
               GInetSocketAddress *from,
               const guint8       *data,
               gsize               size)
{
	guint8   plain[LRG_UDP_SOCKET_MAX_SIZE];
	guint8   out[8 + LRG_RELAY_PLACE_SIZE];
	Member  *member;
	gssize   length;
	LrgWire  wire;

	if (size < LRG_RELAY_CONTROL_HEADER + LRG_LINK_TAG_SIZE || size > sizeof plain)
		return FALSE;
	member = find_session (self, from, _lrg_link_get_le (data + 6, 8));
	if (member == NULL)
		return FALSE;
	length = _lrg_relay_seal_open (&member->seal, data, size, plain);
	if (length < 0)
		return FALSE;
	member->heard = self->now;
	switch ((LrgRelayKind) data[5])
	{
	case LRG_RELAY_KIND_KEEP:
		if (length != 8)
			return FALSE;
		_lrg_wire_init (&wire, out, sizeof out);
		_lrg_wire_put_data (&wire, plain + 4, 4);
		_lrg_wire_put (&wire, (guint64) CLAMP (member->claim.valid_until - self->unix_time, 0, G_MAXUINT32), 4);
		_lrg_wire_put_place (&wire, member->place);
		send_sealed (self, member, LRG_RELAY_KIND_PONG, out, wire.at);
		member->knows = (guint32) _lrg_link_get_le (plain, 4);
		return TRUE;
	case LRG_RELAY_KIND_BYE:
		remove_member (self, member, TRUE);
		return TRUE;
	case LRG_RELAY_KIND_HELD:
		return handle_held (self, member, plain, (gsize) length);
	default:
		return FALSE;
	}
}

static gboolean
handle_data (LrgRelayServer     *self,
             GInetSocketAddress *from,
             const guint8       *data,
             gsize               size)
{
	guint8  out[LRG_RELAY_MAX_DATAGRAM];
	Member *sender;
	Member *target;

	if (size < LRG_RELAY_DATA_HEADER || size > sizeof out)
		return FALSE;
	sender = find_session (self, from, _lrg_link_get_le (data + 4, 8));
	if (sender == NULL || !is_player (sender))
		return FALSE;
	sender->heard = self->now;
	target = find_member (sender->room, (guint) _lrg_link_get_le (data + 12, 4), LRG_RELAY_ROLE_PLAYER);
	if (target == NULL || target == sender ||
	    !spend (self, sender,
	            sender->claim.bytes_per_second == 0 ? self->bytes_per_second :
	            MIN (sender->claim.bytes_per_second, self->bytes_per_second), size))
		return FALSE;
	memcpy (out, data, size);
	_lrg_link_put_le (out + 4, target->seal.session, 8);
	_lrg_link_put_le (out + 12, sender->claim.member, 4);
	send_to (self, target->place, out, size);
	self->n_carried++;
	return TRUE;
}

static gboolean
handle_datagram (LrgRelayServer     *self,
                 GInetSocketAddress *from,
                 GBytes             *datagram)
{
	gsize         size;
	const guint8 *data = g_bytes_get_data (datagram, &size);
	guint32       magic = size >= 6 ? (guint32) _lrg_link_get_le (data, 4) : 0;
	LrgWire       wire;
	Member       *source;

	_lrg_wire_init (&wire, (guint8 *) data, size);
	if (magic == LRG_RELAY_DATA_MAGIC)
		return handle_data (self, from, data, size);
	if (magic == LRG_RELAY_STREAM_MAGIC)
	{
		if (size < LRG_RELAY_STREAM_HEADER)
			return FALSE;
		wire.at = 12;
		source = find_session (self, from, _lrg_link_get_le (data + 4, 8));
		if (source == NULL)
			return FALSE;
		source->heard = self->now;
		if (!spend (self, source,
		            source->claim.bytes_per_second == 0 ? self->bytes_per_second :
		            MIN (source->claim.bytes_per_second, self->bytes_per_second), size))
			return FALSE;
		return handle_record (self, source, datagram, &wire);
	}
	if (magic != LRG_RELAY_CONTROL_MAGIC)
		return FALSE;
	if (data[4] != LRG_RELAY_VERSION)
	{
		/* never more than was asked for */
		if (size >= LRG_RELAY_KNOCK_SIZE)
			refuse (self, from, NULL, 0, LRG_RELAY_ERROR_VERSION);
		return FALSE;
	}
	wire.at = 6;
	switch ((LrgRelayKind) data[5])
	{
	case LRG_RELAY_KIND_KNOCK:
		if (size < LRG_RELAY_KNOCK_SIZE)
			return FALSE;
		handle_knock (self, from);
		return TRUE;
	case LRG_RELAY_KIND_JOIN:
		return handle_join (self, from, &wire);
	default:
		return handle_sealed (self, from, data, size);
	}
}

/* Those who are silent or whose time is over go; streams go on */
static void
look_after_all (LrgRelayServer *self)
{
	g_autoptr(GPtrArray) rooms = g_hash_table_get_values_as_ptr_array (self->rooms);
	guint                i;
	guint                k;
	gboolean             forget = self->now - self->forgot_at >= SILENCE;

	if (forget)
		self->forgot_at = self->now;
	/* one that is removed takes nobody else with it */
	for (i = 0; i < rooms->len; i++)
	{
		Room     *room = g_ptr_array_index (rooms, i);
		gboolean  changed = FALSE;
		gboolean  gone = FALSE;

		for (k = room->members->len; k > 0; k--)
		{
			Member   *member = g_ptr_array_index (room->members, k - 1);
			gboolean  expired = member->claim.valid_until <= self->unix_time;

			if (!expired && self->now - member->heard < SILENCE)
			{
				if (is_untold (self, member))
					send_members (self, member);
				continue;
			}
			if (expired)
			{
				guint8 why = (guint8) LRG_RELAY_ERROR_EXPIRED;

				send_sealed (self, member, LRG_RELAY_KIND_BYE, &why, 1);
			}
			changed = changed || is_player (member);
			gone = room->members->len == 1;
			remove_member (self, member, FALSE);
		}
		if (gone)
			continue;
		if (changed)
			tell_all (room);
		if (forget)
			forget_seats (self, room);
		if (!room->has_stream)
			continue;
		if (room->source != NULL &&
		    ((room->held_due && self->now - room->held_at >= HELD_INTERVAL) ||
		     (_lrg_stream_window_has_gap (&room->in) && self->now - room->held_at >= HELD_AGAIN)))
			send_held (self, room);
		for (k = room->members->len; k > 0; k--)
		{
			Member *member = g_ptr_array_index (room->members, k - 1);

			if (is_viewer (member) && room->members->len > 1)
				care_for_viewer (self, member);
			else if (is_viewer (member) && !care_for_viewer (self, member))
				break;
		}
	}
}

guint
lrg_relay_server_step (LrgRelayServer *self,
                       gint64          now,
                       gint64          unix_time)
{
	guint n;

	g_return_val_if_fail (LRG_IS_RELAY_SERVER (self), 0);

	self->now = MAX (self->now, now);
	self->unix_time = unix_time;
	for (n = 0; n < MOST_DATAGRAMS; n++)
	{
		g_autoptr(GInetSocketAddress) from = NULL;
		g_autoptr(GBytes)             datagram = lrg_datagram_socket_receive (self->socket, &from);

		if (datagram == NULL)
			break;
		if (!handle_datagram (self, from, datagram))
			self->n_dropped++;
	}
	if (self->now - self->cared_at >= CARE_INTERVAL)
	{
		self->cared_at = self->now;
		look_after_all (self);
	}
	return n;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_relay_server_get_property (GObject    *object,
                               guint       prop_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
	LrgRelayServer *self = LRG_RELAY_SERVER (object);

	switch (prop_id)
	{
	case PROP_MAX_ROOMS:
		g_value_set_uint (value, self->max_rooms);
		break;
	case PROP_MAX_PLAYERS:
		g_value_set_uint (value, self->max_players);
		break;
	case PROP_MAX_VIEWERS:
		g_value_set_uint (value, self->max_viewers);
		break;
	case PROP_BYTES_PER_SECOND:
		g_value_set_uint (value, self->bytes_per_second);
		break;
	case PROP_VIEWER_BYTES_PER_SECOND:
		g_value_set_uint (value, self->viewer_bytes_per_second);
		break;
	case PROP_STREAM_CACHE:
		g_value_set_uint (value, self->stream_cache);
		break;
	case PROP_MAX_TICKET_TIME:
		g_value_set_uint (value, self->max_ticket_time);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_relay_server_set_property (GObject      *object,
                               guint         prop_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
	LrgRelayServer *self = LRG_RELAY_SERVER (object);

	switch (prop_id)
	{
	case PROP_MAX_ROOMS:
		self->max_rooms = g_value_get_uint (value);
		break;
	case PROP_MAX_PLAYERS:
		self->max_players = g_value_get_uint (value);
		break;
	case PROP_MAX_VIEWERS:
		self->max_viewers = g_value_get_uint (value);
		break;
	case PROP_BYTES_PER_SECOND:
		self->bytes_per_second = g_value_get_uint (value);
		break;
	case PROP_VIEWER_BYTES_PER_SECOND:
		self->viewer_bytes_per_second = g_value_get_uint (value);
		break;
	case PROP_STREAM_CACHE:
		self->stream_cache = g_value_get_uint (value);
		break;
	case PROP_MAX_TICKET_TIME:
		self->max_ticket_time = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_relay_server_finalize (GObject *object)
{
	LrgRelayServer *self = LRG_RELAY_SERVER (object);

	g_clear_pointer (&self->sessions, g_hash_table_unref);
	g_clear_pointer (&self->rooms, g_hash_table_unref);
	g_clear_pointer (&self->secrets, g_ptr_array_unref);
	g_clear_object (&self->socket);
	OPENSSL_cleanse (self->cookie_secret, sizeof self->cookie_secret);

	G_OBJECT_CLASS (lrg_relay_server_parent_class)->finalize (object);
}

static void
lrg_relay_server_class_init (LrgRelayServerClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_relay_server_get_property;
	object_class->set_property = lrg_relay_server_set_property;
	object_class->finalize = lrg_relay_server_finalize;

	/**
	 * LrgRelayServer:max-rooms:
	 *
	 * Matches at one time.
	 *
	 * Since: 0.44
	 */
	properties[PROP_MAX_ROOMS] =
		g_param_spec_uint ("max-rooms", "Max rooms", "Matches at one time", 1, 1000000, 1000, flags);
	/**
	 * LrgRelayServer:max-players:
	 *
	 * Players in one match.
	 *
	 * Since: 0.44
	 */
	properties[PROP_MAX_PLAYERS] =
		g_param_spec_uint ("max-players", "Max players", "Players in one match", 1, 255, 32, flags);
	/**
	 * LrgRelayServer:max-viewers:
	 *
	 * Viewers of one match.
	 *
	 * Since: 0.44
	 */
	properties[PROP_MAX_VIEWERS] =
		g_param_spec_uint ("max-viewers", "Max viewers", "Viewers of one match", 0, 100000, 200, flags);
	/**
	 * LrgRelayServer:bytes-per-second:
	 *
	 * What one player may send through the relay, whatever the ticket says.
	 *
	 * Since: 0.44
	 */
	properties[PROP_BYTES_PER_SECOND] =
		g_param_spec_uint ("bytes-per-second", "Bytes per second", "What one player may send through the relay",
		                   1, G_MAXUINT, 256u * 1024u, flags);
	/**
	 * LrgRelayServer:viewer-bytes-per-second:
	 *
	 * What one viewer is sent at most, whatever the ticket says.
	 *
	 * Since: 0.44
	 */
	properties[PROP_VIEWER_BYTES_PER_SECOND] =
		g_param_spec_uint ("viewer-bytes-per-second", "Viewer bytes per second", "What one viewer is sent at most",
		                   1, G_MAXUINT, 1024u * 1024u, flags);
	/**
	 * LrgRelayServer:stream-cache:
	 *
	 * How many bytes of a match's stream are kept for viewers that come later
	 * or lack something. It has to hold two key frames and what lies between.
	 *
	 * Since: 0.44
	 */
	properties[PROP_STREAM_CACHE] =
		g_param_spec_uint ("stream-cache", "Stream cache", "Bytes kept of a match's stream",
		                   2u * 1024u * 1024u, G_MAXUINT, 16u * 1024u * 1024u, flags);
	/**
	 * LrgRelayServer:max-ticket-time:
	 *
	 * Tickets that are valid for more seconds than this from now on are
	 * refused, so that a careless lobby hands out nothing for ever.
	 *
	 * Since: 0.44
	 */
	properties[PROP_MAX_TICKET_TIME] =
		g_param_spec_uint ("max-ticket-time", "Max ticket time", "Seconds a ticket may be valid",
		                   60, G_MAXUINT, 86400, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_relay_server_init (LrgRelayServer *self)
{
	self->secrets = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	self->rooms = g_hash_table_new_full (hash_id, equal_id, NULL, (GDestroyNotify) room_free);
	self->sessions = g_hash_table_new (g_int64_hash, g_int64_equal);
	self->cared_at = G_MININT64 / 2;
	self->forgot_at = G_MININT64 / 2;
}

LrgRelayServer *
lrg_relay_server_new (LrgDatagramSocket  *socket,
                      GBytes             *secret,
                      GError            **error)
{
	g_autoptr(LrgRelayServer) self = NULL;

	g_return_val_if_fail (LRG_IS_DATAGRAM_SOCKET (socket), NULL);
	g_return_val_if_fail (secret != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	self = g_object_new (LRG_TYPE_RELAY_SERVER, NULL);
	self->socket = g_object_ref (socket);
	if (!lrg_relay_server_add_secret (self, secret, error))
		return NULL;
	if (RAND_bytes (self->cookie_secret, sizeof self->cookie_secret) != 1)
	{
		ERR_clear_error ();
		g_set_error_literal (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_KEY, "No random numbers for a relay");
		return NULL;
	}
	return g_steal_pointer (&self);
}

gboolean
lrg_relay_server_add_secret (LrgRelayServer  *self,
                             GBytes          *secret,
                             GError         **error)
{
	g_return_val_if_fail (LRG_IS_RELAY_SERVER (self), FALSE);
	g_return_val_if_fail (secret != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (g_bytes_get_size (secret) < LRG_LINK_MIN_KEY_SIZE)
	{
		g_set_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_KEY,
		             "The secret of a relay has %u bytes or more", LRG_LINK_MIN_KEY_SIZE);
		return FALSE;
	}
	g_ptr_array_add (self->secrets, g_bytes_ref (secret));
	return TRUE;
}

guint
lrg_relay_server_get_n_rooms (LrgRelayServer *self)
{
	g_return_val_if_fail (LRG_IS_RELAY_SERVER (self), 0);

	return g_hash_table_size (self->rooms);
}

guint
lrg_relay_server_get_n_members (LrgRelayServer *self)
{
	g_return_val_if_fail (LRG_IS_RELAY_SERVER (self), 0);

	return g_hash_table_size (self->sessions);
}

void
lrg_relay_server_get_counters (LrgRelayServer *self,
                               guint64        *carried,
                               guint64        *copied,
                               guint64        *repaired,
                               guint64        *refused,
                               guint64        *dropped)
{
	g_return_if_fail (LRG_IS_RELAY_SERVER (self));

	if (carried != NULL)
		*carried = self->n_carried;
	if (copied != NULL)
		*copied = self->n_copied;
	if (repaired != NULL)
		*repaired = self->n_repaired;
	if (refused != NULL)
		*refused = self->n_refused;
	if (dropped != NULL)
		*dropped = self->n_dropped;
}
