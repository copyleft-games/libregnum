/* test-relay.c - what a relay lets in, carries and refuses
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Linked with the static library: some cases speak the relay's protocol by
 * hand, as somebody would who means harm.
 */

#include <libregnum.h>
#include <string.h>

#include "../src/net/lrg-relay-client-private.h"

#define RELAY_HOST  "203.0.113.1"
#define RELAY_PORT  (7790)
#define UNIX_TIME   (G_GINT64_CONSTANT (1800000000))

typedef struct
{
	LrgVirtualInternet *net;
	LrgRelayServer     *relay;
	GBytes             *secret;
	GInetSocketAddress *relay_address;
	gint64              unix_time;
} World;

/* One that comes over the client's code */
typedef struct
{
	LrgDatagramSocket *socket;
	LrgRelayClient    *client;
	GPtrArray         *got;       /* GBytes: what other players sent */
	guint              from;
	guint              lists;
} Guest;

static void
world_init (World *world)
{
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgDatagramSocket) socket = NULL;

	memset (world, 0, sizeof *world);
	world->unix_time = UNIX_TIME;
	world->net = lrg_virtual_internet_new (1);
	world->secret = g_bytes_new_static ("the secret of lobby and relay", 29);
	world->relay_address = _lrg_relay_parse_address (RELAY_HOST, RELAY_PORT, &error);
	socket = lrg_virtual_internet_open (world->net, 0, RELAY_HOST, RELAY_PORT, &error);
	world->relay = lrg_relay_server_new (socket, world->secret, &error);
	g_assert_no_error (error);
}

static void
world_clear (World *world)
{
	g_clear_object (&world->relay);
	g_clear_object (&world->relay_address);
	g_clear_object (&world->net);
	g_clear_pointer (&world->secret, g_bytes_unref);
}

static gint64
now_of (World *world)
{
	return (gint64) (lrg_virtual_internet_get_time (world->net) * 1000.0 + 0.5);
}

static void
serve (World *world)
{
	lrg_virtual_internet_advance (world->net, 0.01);
	lrg_relay_server_step (world->relay, now_of (world), world->unix_time + now_of (world) / 1000);
}

static void
on_data (guint         member,
         const guint8 *data,
         gsize         size,
         gpointer      user_data)
{
	Guest *guest = user_data;

	guest->from = member;
	g_ptr_array_add (guest->got, g_bytes_new (data, size));
}

static void
on_members (gpointer user_data)
{
	((Guest *) user_data)->lists++;
}

static LrgRelayTicket *
make_ticket (World        *world,
             const gchar  *room,
             guint         member,
             LrgRelayRole  role)
{
	g_autoptr(GError) error = NULL;
	LrgRelayTicket   *ticket = lrg_relay_ticket_new (world->secret, room, member, role, world->unix_time + 3600, 0, &error);

	g_assert_no_error (error);
	return ticket;
}

static void
guest_init (Guest                *guest,
            World                *world,
            const gchar          *address,
            const LrgRelayTicket *ticket)
{
	static const LrgRelayEvents events = { on_members, on_data, NULL, NULL, NULL };
	g_autoptr(GError)           error = NULL;

	memset (guest, 0, sizeof *guest);
	guest->socket = lrg_virtual_internet_open (world->net, 0, address, 0, &error);
	g_assert_no_error (error);
	guest->got = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	guest->client = _lrg_relay_client_new (guest->socket, world->relay_address, ticket, &events, guest);
}

static void
guest_clear (Guest *guest)
{
	g_clear_pointer (&guest->client, _lrg_relay_client_free);
	g_clear_pointer (&guest->got, g_ptr_array_unref);
	g_clear_object (&guest->socket);
}

static void
run (World   *world,
     Guest   *guests,
     guint    n,
     gdouble  seconds)
{
	guint steps = (guint) (seconds * 100.0 + 0.5);
	guint i;

	while (steps-- > 0)
	{
		serve (world);
		for (i = 0; i < n; i++)
		{
			if (guests[i].client == NULL)
				continue;
			_lrg_relay_client_step (guests[i].client, now_of (world));
			_lrg_relay_client_pump (guests[i].client);
		}
	}
}

/* ==========================================================================
 * Tickets
 * ========================================================================== */

static void
test_ticket (void)
{
	g_autoptr(GBytes)          secret = g_bytes_new_static ("0123456789abcdef", 16);
	g_autoptr(GBytes)          brief = g_bytes_new_static ("0123456789abcde", 15);
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgRelayTicket)  ticket = NULL;
	g_autoptr(LrgRelayTicket)  again = NULL;
	g_autoptr(LrgRelayTicket)  copy = NULL;
	g_autoptr(LrgRelayTicket)  other = NULL;
	g_autofree gchar          *text = NULL;
	g_autofree gchar          *text2 = NULL;
	guint                      i;

	ticket = lrg_relay_ticket_new (secret, "match 7", 3, LRG_RELAY_ROLE_PLAYER | LRG_RELAY_ROLE_BROADCAST,
	                               UNIX_TIME, 12345, &error);
	g_assert_no_error (error);
	text = lrg_relay_ticket_to_string (ticket);
	again = lrg_relay_ticket_new_from_string (text, &error);
	g_assert_no_error (error);
	copy = lrg_relay_ticket_copy (again);
	g_assert_cmpuint (lrg_relay_ticket_get_member (copy), ==, 3);
	g_assert_cmpint (lrg_relay_ticket_get_role (copy), ==, LRG_RELAY_ROLE_PLAYER | LRG_RELAY_ROLE_BROADCAST);
	g_assert_cmpint (lrg_relay_ticket_get_valid_until (copy), ==, UNIX_TIME);
	g_assert_cmpuint (lrg_relay_ticket_get_bytes_per_second (copy), ==, 12345);
	g_assert_cmpmem (copy->key, sizeof copy->key, ticket->key, sizeof ticket->key);
	lrg_relay_ticket_free (g_steal_pointer (&copy));
	lrg_relay_ticket_free (NULL);

	/* two of the same are not the same */
	other = lrg_relay_ticket_new (secret, "match 7", 3, LRG_RELAY_ROLE_PLAYER, UNIX_TIME, 12345, &error);
	g_assert_cmpint (memcmp (other->bytes, ticket->bytes, sizeof other->bytes), !=, 0);

	g_assert_null (lrg_relay_ticket_new (brief, "x", 0, LRG_RELAY_ROLE_PLAYER, UNIX_TIME, 0, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET);
	g_clear_error (&error);
	g_assert_null (lrg_relay_ticket_new (secret, "x", 0, 0, UNIX_TIME, 0, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET);
	g_clear_error (&error);

	/* every shortened text, and text that is none */
	for (i = 0; i < strlen (text); i++)
	{
		g_autofree gchar *part = g_strndup (text, i);

		g_assert_null (lrg_relay_ticket_new_from_string (part, &error));
		g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET);
		g_clear_error (&error);
	}
	text2 = g_strnfill (strlen (text), '!');
	g_assert_null (lrg_relay_ticket_new_from_string (text2, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET);
}

/* Whether the relay lets @ticket in; and if not, why */
static void
try_ticket (World                *world,
            const LrgRelayTicket *ticket,
            gint                  expected)
{
	Guest guest;

	guest_init (&guest, world, "198.51.100.50", ticket);
	run (world, &guest, 1, 1.5);
	if (expected < 0)
	{
		g_assert_no_error (guest.client->error);
		g_assert_cmpint (guest.client->state, ==, LRG_RELAY_STATE_IN);
	}
	else
	{
		g_assert_error (guest.client->error, LRG_RELAY_ERROR, expected);
		g_assert_cmpint (guest.client->state, !=, LRG_RELAY_STATE_IN);
	}
	guest_clear (&guest);
	run (world, NULL, 0, 0.1);
	g_assert_cmpuint (lrg_relay_server_get_n_members (world->relay), ==, 0);
	g_assert_cmpuint (lrg_relay_server_get_n_rooms (world->relay), ==, 0);
}

static void
test_ticket_refused (void)
{
	World                     world;
	guint                     i;
	guint64                   refused = 0;
	g_autoptr(GError)         error = NULL;
	g_autoptr(GBytes)         other_secret = g_bytes_new_static ("the secret of another lobby", 27);
	g_autoptr(LrgRelayTicket) good = NULL;
	g_autoptr(LrgRelayTicket) over = NULL;
	g_autoptr(LrgRelayTicket) endless = NULL;
	g_autoptr(LrgRelayTicket) foreign = NULL;
	g_autoptr(LrgRelayTicket) stolen = NULL;

	world_init (&world);
	good = make_ticket (&world, "a", 1, LRG_RELAY_ROLE_PLAYER);
	try_ticket (&world, good, -1);
	over = lrg_relay_ticket_new (world.secret, "a", 1, LRG_RELAY_ROLE_PLAYER, UNIX_TIME, 0, &error);
	try_ticket (&world, over, LRG_RELAY_ERROR_EXPIRED);
	endless = lrg_relay_ticket_new (world.secret, "a", 1, LRG_RELAY_ROLE_PLAYER, G_MAXINT64, 0, &error);
	try_ticket (&world, endless, LRG_RELAY_ERROR_TICKET);
	foreign = lrg_relay_ticket_new (other_secret, "a", 1, LRG_RELAY_ROLE_PLAYER, UNIX_TIME + 100, 0, &error);
	try_ticket (&world, foreign, LRG_RELAY_ERROR_TICKET);
	lrg_relay_server_get_counters (world.relay, NULL, NULL, NULL, &refused, NULL);
	g_assert_cmpuint (refused, >=, 3);
	/* the secret of a second lobby */
	g_assert_true (lrg_relay_server_add_secret (world.relay, other_secret, &error));
	try_ticket (&world, foreign, -1);

	/* no byte of it can be changed: not the room, the role nor the time */
	for (i = 0; i < LRG_RELAY_TICKET_SIZE; i++)
	{
		g_autoptr(LrgRelayTicket) forged = lrg_relay_ticket_copy (good);

		forged->bytes[i] ^= 1;
		try_ticket (&world, forged, LRG_RELAY_ERROR_TICKET);
	}

	/* the half that travels is of no use without the other */
	stolen = lrg_relay_ticket_copy (good);
	stolen->key[0] ^= 1;
	{
		Guest thief;

		guest_init (&thief, &world, "198.51.100.51", stolen);
		run (&world, &thief, 1, 6.0);
		g_assert_error (thief.client->error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_UNREACHABLE);
		g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, 0);
		guest_clear (&thief);
	}
	world_clear (&world);
}

static void
test_secrets (void)
{
	World             world;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) brief = g_bytes_new_static ("short", 5);
	g_autoptr(LrgDatagramSocket) socket = NULL;

	world_init (&world);
	socket = lrg_virtual_internet_open (world.net, 0, "203.0.113.2", 1, NULL);
	g_assert_null (lrg_relay_server_new (socket, brief, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_KEY);
	g_clear_error (&error);
	g_assert_false (lrg_relay_server_add_secret (world.relay, brief, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_KEY);
	world_clear (&world);
}

/* ==========================================================================
 * Being there
 * ========================================================================== */

/* Three in one room and one in another: who sees and reaches whom */
static void
test_rooms (void)
{
	World                     world;
	Guest                     guests[4];
	guint                     i;

	world_init (&world);
	for (i = 0; i < 4; i++)
	{
		g_autofree gchar         *address = g_strdup_printf ("198.51.100.%u", i + 1);
		g_autoptr(LrgRelayTicket) ticket = NULL;

		ticket = make_ticket (&world, i < 3 ? "a" : "b", i % 3, LRG_RELAY_ROLE_PLAYER);
		guest_init (&guests[i], &world, address, ticket);
	}
	run (&world, guests, 4, 1.0);
	g_assert_cmpuint (lrg_relay_server_get_n_rooms (world.relay), ==, 2);
	g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, 4);
	g_assert_cmpuint (guests[0].client->members->len, ==, 3);
	g_assert_cmpuint (guests[3].client->members->len, ==, 1);
	g_assert_cmpfloat (guests[0].client->rtt, >, 0.03);
	g_assert_cmpfloat (guests[0].client->rtt, <, 0.08);

	g_assert_true (_lrg_relay_client_send_data (guests[0].client, 2, "hello", 5));
	g_assert_true (_lrg_relay_client_send_data (guests[0].client, 0, "me", 2));
	g_assert_true (_lrg_relay_client_send_data (guests[0].client, 9, "nobody", 6));
	run (&world, guests, 4, 0.2);
	g_assert_cmpuint (guests[2].got->len, ==, 1);
	g_assert_cmpuint (guests[2].from, ==, 0);
	g_assert_cmpmem (g_bytes_get_data (g_ptr_array_index (guests[2].got, 0), NULL),
	                 g_bytes_get_size (g_ptr_array_index (guests[2].got, 0)), "hello", 5);
	g_assert_cmpuint (guests[0].got->len + guests[1].got->len + guests[3].got->len, ==, 0);

	/* one says good-bye, one falls silent */
	g_clear_pointer (&guests[1].client, _lrg_relay_client_free);
	run (&world, guests, 4, 0.2);
	g_assert_cmpuint (guests[0].client->members->len, ==, 2);
	{
		LrgRelayClient *silent = g_steal_pointer (&guests[2].client);

		run (&world, guests, 4, 20.0);
		g_assert_cmpuint (guests[0].client->members->len, ==, 1);
		_lrg_relay_client_free (silent);
	}
	g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, 2);
	for (i = 0; i < 4; i++)
		guest_clear (&guests[i]);
	run (&world, NULL, 0, 0.2);
	g_assert_cmpuint (lrg_relay_server_get_n_rooms (world.relay), ==, 0);
	world_clear (&world);
}

/* So many that the list does not fit into one datagram */
static void
test_long_list (void)
{
	World world;
	Guest guests[32];
	guint i;

	world_init (&world);
	lrg_virtual_internet_set_latency (world.net, 0.02, 0.02);
	lrg_virtual_internet_set_loss (world.net, 0.1);
	for (i = 0; i < 32; i++)
	{
		g_autofree gchar         *address = g_strdup_printf ("198.51.100.%u", i + 1);
		g_autoptr(LrgRelayTicket) ticket = make_ticket (&world, "a", i, LRG_RELAY_ROLE_PLAYER);
		guint                     k;

		guest_init (&guests[i], &world, address, ticket);
		for (k = 1; k <= 4; k++)
		{
			g_autofree gchar             *home = g_strdup_printf ("10.0.%u.%u", k, i + 1);
			g_autoptr(GInetSocketAddress) place = _lrg_relay_parse_address (home, 5000, NULL);

			_lrg_relay_client_add_home (guests[i].client, place);
			_lrg_relay_client_add_home (guests[i].client, place);
		}
	}
	run (&world, guests, 32, 8.0);
	for (i = 0; i < 32; i++)
	{
		const LrgRelayMember *last;

		g_assert_cmpuint (guests[i].client->members->len, ==, 32);
		last = g_ptr_array_index (guests[i].client->members, 31);
		g_assert_cmpuint (last->homes->len, ==, 4);
		g_assert_nonnull (last->place);
	}
	for (i = 0; i < 32; i++)
		guest_clear (&guests[i]);
	world_clear (&world);
}

/* The same ticket at two machines: the second waits until the first is gone */
static void
test_in_use (void)
{
	World                     world;
	Guest                     guests[2];
	g_autoptr(LrgRelayTicket) ticket = NULL;

	world_init (&world);
	ticket = make_ticket (&world, "a", 0, LRG_RELAY_ROLE_PLAYER);
	guest_init (&guests[0], &world, "198.51.100.1", ticket);
	run (&world, guests, 1, 1.0);
	guest_init (&guests[1], &world, "198.51.100.2", ticket);
	run (&world, guests, 2, 10.0);
	g_assert_cmpint (guests[0].client->state, ==, LRG_RELAY_STATE_IN);
	g_assert_error (guests[1].client->error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_IN_USE);
	/* the first one's machine dies */
	g_clear_object (&guests[0].socket);
	guests[0].client->state = LRG_RELAY_STATE_OUT;
	run (&world, guests, 2, 10.0);
	g_assert_cmpint (guests[1].client->state, ==, LRG_RELAY_STATE_IN);
	g_assert_no_error (guests[1].client->error);
	g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, 1);
	guest_clear (&guests[0]);
	guest_clear (&guests[1]);
	world_clear (&world);
}

/* The limits that whoever runs it sets */
static void
test_limits (void)
{
	World   world;
	Guest   guests[4];
	guint   i;
	guint64 carried = 0;
	guint64 dropped = 0;
	guint   value = 0;

	world_init (&world);
	g_object_set (world.relay, "max-rooms", 1u, "max-players", 2u, "max-viewers", 1u,
	              "bytes-per-second", 10000u, "viewer-bytes-per-second", 20000u, "stream-cache", 2100000u,
	              "max-ticket-time", 7200u, NULL);
	g_object_get (world.relay, "bytes-per-second", &value, NULL);
	g_assert_cmpuint (value, ==, 10000);
	g_object_get (world.relay, "viewer-bytes-per-second", &value, NULL);
	g_assert_cmpuint (value, ==, 20000);
	g_object_get (world.relay, "max-ticket-time", &value, NULL);
	g_assert_cmpuint (value, ==, 7200);
	for (i = 0; i < 4; i++)
	{
		g_autofree gchar         *address = g_strdup_printf ("198.51.100.%u", i + 1);
		g_autoptr(LrgRelayTicket) ticket = make_ticket (&world, i == 3 ? "b" : "a", i, LRG_RELAY_ROLE_PLAYER);

		guest_init (&guests[i], &world, address, ticket);
		run (&world, guests, i + 1, 1.0);
	}
	g_assert_cmpint (guests[1].client->state, ==, LRG_RELAY_STATE_IN);
	g_assert_error (guests[2].client->error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_FULL);
	g_assert_error (guests[3].client->error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_FULL);

	/* ten times as much as is allowed: one tenth gets through, and what
	 * the other sends is not touched */
	for (i = 0; i < 1000; i++)
	{
		static const guint8 packet[984];

		_lrg_relay_client_send_data (guests[0].client, 1, packet, sizeof packet);
		if (i % 10 == 0)
			_lrg_relay_client_send_data (guests[1].client, 0, "x", 1);
		run (&world, guests, 2, 0.01);
	}
	run (&world, guests, 2, 0.1);
	g_assert_cmpuint (guests[1].got->len, >=, 95);
	g_assert_cmpuint (guests[1].got->len, <=, 115);
	g_assert_cmpuint (guests[0].got->len, ==, 100);
	lrg_relay_server_get_counters (world.relay, &carried, NULL, NULL, NULL, &dropped);
	g_assert_cmpuint (carried, ==, guests[0].got->len + guests[1].got->len);
	g_assert_cmpuint (dropped, >=, 1000 - guests[1].got->len);
	for (i = 0; i < 4; i++)
		guest_clear (&guests[i]);
	world_clear (&world);
}

/* A ticket may allow less than the relay does, but not more */
static void
test_ticket_rate (void)
{
	guint allowed;

	for (allowed = 0; allowed < 2; allowed++)
	{
		World             world;
		Guest             guests[2];
		guint             i;
		g_autoptr(GError) error = NULL;

		world_init (&world);
		g_object_set (world.relay, "bytes-per-second", 20000u, NULL);
		for (i = 0; i < 2; i++)
		{
			g_autofree gchar         *address = g_strdup_printf ("198.51.100.%u", i + 1);
			g_autoptr(LrgRelayTicket) ticket = NULL;

			ticket = lrg_relay_ticket_new (world.secret, "a", i, LRG_RELAY_ROLE_PLAYER, UNIX_TIME + 600,
			                               allowed == 0 ? 5000u : 1000000u, &error);
			g_assert_no_error (error);
			guest_init (&guests[i], &world, address, ticket);
		}
		run (&world, guests, 2, 1.0);
		for (i = 0; i < 1000; i++)
		{
			static const guint8 packet[984];

			_lrg_relay_client_send_data (guests[0].client, 1, packet, sizeof packet);
			run (&world, guests, 2, 0.01);
		}
		run (&world, guests, 2, 0.1);
		g_assert_cmpuint (guests[1].got->len, >=, allowed == 0 ? 45 : 190);
		g_assert_cmpuint (guests[1].got->len, <=, allowed == 0 ? 60 : 225);
		guest_clear (&guests[0]);
		guest_clear (&guests[1]);
		world_clear (&world);
	}
}

/* ==========================================================================
 * Those who mean harm
 * ========================================================================== */

static void
send_from (World             *world,
           LrgDatagramSocket *socket,
           gconstpointer      data,
           gsize              size)
{
	lrg_datagram_socket_send (socket, world->relay_address, data, size);
}

/* Whoever has not proved to be at an address never makes the relay send more
 * there than came from there, whatever it sends; and it is remembered
 * nowhere */
static void
test_no_amplification (void)
{
	World                        world;
	g_autoptr(LrgDatagramSocket) attacker = NULL;
	g_autoptr(LrgRelayTicket)    ticket = NULL;
	g_autoptr(LrgRandomStream)   random = lrg_random_stream_new (5, 0);
	guint                        kind;
	guint                        round;

	world_init (&world);
	ticket = make_ticket (&world, "a", 0, LRG_RELAY_ROLE_PLAYER);
	/* it uses the victim's address: the answers go there */
	attacker = lrg_virtual_internet_open (world.net, 0, "198.51.100.66", 4444, NULL);
	for (kind = 0; kind < 16; kind++)
	{
		for (round = 0; round < 200; round++)
		{
			guint8  data[LRG_RELAY_MAX_DATAGRAM];
			gsize   size = 1 + (gsize) lrg_random_stream_bounded (random, sizeof data - 1);
			guint64 out = 0;
			guint64 in = 0;
			guint64 out2 = 0;
			guint64 in2 = 0;
			LrgWire wire;
			gsize   i;

			for (i = 0; i < size; i++)
				data[i] = (guint8) lrg_random_stream_next_uint (random);
			_lrg_relay_begin (&wire, data, size, (LrgRelayKind) kind);
			if (round % 4 == 1)
				_lrg_wire_put_data (&wire, ticket->bytes, sizeof ticket->bytes);
			if (round % 16 == 2 && size > 6)
				data[4] = 9;
			if (kind == 14 && size > 4)
				_lrg_link_put_le (data, LRG_RELAY_DATA_MAGIC, 4);
			if (kind == 15 && size > 4)
				_lrg_link_put_le (data, LRG_RELAY_STREAM_MAGIC, 4);
			lrg_virtual_internet_get_traffic (world.net, RELAY_HOST, NULL, &out, NULL, &in);
			send_from (&world, attacker, data, size);
			lrg_virtual_internet_advance (world.net, 0.1);
			lrg_relay_server_step (world.relay, now_of (&world), UNIX_TIME);
			lrg_virtual_internet_get_traffic (world.net, RELAY_HOST, NULL, &out2, NULL, &in2);
			g_assert_cmpuint (in2 - in, ==, size);
			g_assert_cmpuint (out2 - out, <=, size);
		}
	}
	g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, 0);
	g_assert_cmpuint (lrg_relay_server_get_n_rooms (world.relay), ==, 0);
	world_clear (&world);
}

/* What was seen on the way cannot be used again: a join, a session from
 * elsewhere, a control datagram twice */
static void
test_recorded (void)
{
	World                        world;
	Guest                        guest;
	g_autoptr(LrgRelayTicket)    ticket = NULL;
	g_autoptr(LrgDatagramSocket) attacker = NULL;
	guint8                       data[128];
	guint8                       sealed[128];
	gsize                        size;
	guint64                      session;
	guint64                      carried = 0;

	world_init (&world);
	ticket = make_ticket (&world, "a", 0, LRG_RELAY_ROLE_PLAYER);
	guest_init (&guest, &world, "198.51.100.1", ticket);
	run (&world, &guest, 1, 1.0);
	session = guest.client->seal.session;
	attacker = lrg_virtual_internet_open (world.net, 0, "198.51.100.66", 4444, NULL);

	/* data in the name of the session, from elsewhere */
	_lrg_link_put_le (data, LRG_RELAY_DATA_MAGIC, 4);
	_lrg_link_put_le (data + 4, session, 8);
	_lrg_link_put_le (data + 12, 0, 4);
	send_from (&world, attacker, data, 40);
	/* a good-bye sealed for this very session, sent from elsewhere, then
	 * from the right address but altered */
	size = _lrg_relay_seal_make (&guest.client->seal, LRG_RELAY_KIND_BYE, NULL, 0, sealed);
	send_from (&world, attacker, sealed, size);
	sealed[size - 1] ^= 1;
	send_from (&world, guest.socket, sealed, size);
	run (&world, &guest, 1, 0.5);
	g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, 1);
	g_assert_cmpint (guest.client->state, ==, LRG_RELAY_STATE_IN);
	g_assert_cmpuint (guest.client->seal.session, ==, session);
	lrg_relay_server_get_counters (world.relay, &carried, NULL, NULL, NULL, NULL);
	g_assert_cmpuint (carried, ==, 0);

	/* the same control datagram twice */
	{
		LrgRelaySeal *seal = &guest.client->seal;
		LrgRelaySeal  other;
		guint8        plain[128];
		guint64       i;

		memset (&other, 0, sizeof other);
		_lrg_relay_seal_init (&other, ticket->key, session, TRUE);
		size = _lrg_relay_seal_make (seal, LRG_RELAY_KIND_KEEP, "12345678", 8, sealed);
		g_assert_cmpint (_lrg_relay_seal_open (&other, sealed, size, plain), ==, 8);
		g_assert_cmpint (_lrg_relay_seal_open (&other, sealed, size, plain), ==, -1);
		/* one that was overtaken by a few counts, by many it does not */
		size = _lrg_relay_seal_make (seal, LRG_RELAY_KIND_KEEP, "12345678", 8, sealed);
		for (i = 0; i < 63; i++)
		{
			gsize other_size = _lrg_relay_seal_make (seal, LRG_RELAY_KIND_KEEP, "12345678", 8, data);

			g_assert_cmpint (_lrg_relay_seal_open (&other, data, other_size, plain), ==, 8);
		}
		g_assert_cmpint (_lrg_relay_seal_open (&other, sealed, size, plain), ==, 8);
		g_assert_cmpint (_lrg_relay_seal_open (&other, sealed, size, plain), ==, -1);
		size = _lrg_relay_seal_make (seal, LRG_RELAY_KIND_KEEP, "12345678", 8, sealed);
		for (i = 0; i < 64; i++)
		{
			gsize other_size = _lrg_relay_seal_make (seal, LRG_RELAY_KIND_KEEP, "12345678", 8, data);

			g_assert_cmpint (_lrg_relay_seal_open (&other, data, other_size, plain), ==, 8);
		}
		g_assert_cmpint (_lrg_relay_seal_open (&other, sealed, size, plain), ==, -1);
		_lrg_relay_seal_clear (&other);
	}
	guest_clear (&guest);
	world_clear (&world);
}

/* Knocks from @socket, and writes the join that a client would send then */
static gsize
make_join (World                *world,
           LrgDatagramSocket    *socket,
           const LrgRelayTicket *ticket,
           guint64               counter,
           guint8               *data)
{
	g_autoptr(GInetSocketAddress) from = NULL;
	g_autoptr(GBytes)             answer = NULL;
	guint8                        digest[32];
	const guint8                 *bytes;
	LrgWire                       wire;

	while ((answer = lrg_datagram_socket_receive (socket, NULL)) != NULL)
		g_clear_pointer (&answer, g_bytes_unref);
	_lrg_relay_begin (&wire, data, 256, LRG_RELAY_KIND_KNOCK);
	_lrg_wire_put_data (&wire, ticket->bytes, sizeof ticket->bytes);
	send_from (world, socket, data, wire.at);
	run (world, NULL, 0, 0.1);
	answer = lrg_datagram_socket_receive (socket, &from);
	bytes = g_bytes_get_data (answer, NULL);
	g_assert_cmpuint (bytes[5], ==, LRG_RELAY_KIND_COOKIE);

	_lrg_relay_begin (&wire, data, 256, LRG_RELAY_KIND_JOIN);
	_lrg_wire_put_data (&wire, ticket->bytes, sizeof ticket->bytes);
	_lrg_wire_put_data (&wire, bytes + 6, LRG_RELAY_COOKIE_SIZE);
	_lrg_wire_put (&wire, counter, 8);
	_lrg_wire_put (&wire, 0, 8);
	_lrg_wire_put (&wire, 0, 2);
	_lrg_link_hmac (ticket->key, sizeof ticket->key, data, wire.at, NULL, 0, digest);
	_lrg_wire_put_data (&wire, digest, LRG_LINK_TAG_SIZE);
	return wire.at;
}

/* A join recorded on the way, sent again from the same address */
static void
test_recorded_join (void)
{
	World                        world;
	g_autoptr(LrgRelayTicket)    ticket = NULL;
	g_autoptr(LrgDatagramSocket) socket = NULL;
	guint8                       data[256];
	gsize                        size;
	guint                        round;

	world_init (&world);
	ticket = make_ticket (&world, "a", 0, LRG_RELAY_ROLE_PLAYER);
	socket = lrg_virtual_internet_open (world.net, 0, "198.51.100.1", 4444, NULL);
	size = make_join (&world, socket, ticket, 77, data);
	for (round = 0; round < 3; round++)
	{
		guint64 out = 0;
		guint64 out2 = 0;

		lrg_virtual_internet_get_traffic (world.net, RELAY_HOST, &out, NULL, NULL, NULL);
		/* the third time the cookie is too old */
		if (round == 2)
		{
			run (&world, NULL, 0, 61.0);
			g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, 0);
			lrg_virtual_internet_get_traffic (world.net, RELAY_HOST, &out, NULL, NULL, NULL);
		}
		send_from (&world, socket, data, size);
		run (&world, NULL, 0, 0.05);
		lrg_virtual_internet_get_traffic (world.net, RELAY_HOST, &out2, NULL, NULL, NULL);
		if (round == 0)
			g_assert_cmpuint (out2 - out, >=, 1);
		else
			g_assert_cmpuint (out2 - out, ==, 0);
		g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, round < 2 ? 1 : 0);
	}
	world_clear (&world);
}

/* Anybody can write to a client in the relay's name if the address can be
 * forged: that must not get it out, nor in */
static void
test_false_relay (void)
{
	static const LrgRelayEvents events = { on_members, on_data, NULL, NULL, NULL };
	World                       world;
	Guest                       guest;
	g_autoptr(LrgRelayTicket)   ticket = NULL;
	g_autoptr(LrgRandomStream)  random = lrg_random_stream_new (6, 0);
	LrgRelayClient             *lonely;
	guint                       i;

	world_init (&world);
	ticket = make_ticket (&world, "a", 0, LRG_RELAY_ROLE_PLAYER);
	guest_init (&guest, &world, "198.51.100.1", ticket);
	run (&world, &guest, 1, 1.0);
	for (i = 0; i < 20000; i++)
	{
		guint8            data[200];
		gsize             size = (gsize) lrg_random_stream_bounded (random, sizeof data);
		g_autoptr(GBytes) bytes = NULL;
		LrgWire           wire;
		gsize             k;

		for (k = 0; k < size; k++)
			data[k] = (guint8) lrg_random_stream_next_uint (random);
		if (size > 6)
			_lrg_relay_begin (&wire, data, size, (LrgRelayKind) (i % 14));
		bytes = g_bytes_new (data, size);
		g_assert_true (_lrg_relay_client_receive (guest.client, world.relay_address, bytes));
	}
	g_assert_cmpint (guest.client->state, ==, LRG_RELAY_STATE_IN);
	g_assert_no_error (guest.client->error);
	g_assert_cmpuint (guest.got->len, ==, 0);

	/* a refusal without proof is told, and it goes on asking */
	lonely = _lrg_relay_client_new (guest.socket, world.relay_address, ticket, &events, &guest);
	_lrg_relay_client_step (lonely, 1);
	{
		guint8            data[31] = { 0 };
		g_autoptr(GBytes) bytes = NULL;
		LrgWire           wire;

		_lrg_relay_begin (&wire, data, sizeof data, LRG_RELAY_KIND_REFUSED);
		_lrg_wire_put (&wire, LRG_RELAY_ERROR_EXPIRED, 1);
		bytes = g_bytes_new (data, sizeof data);
		_lrg_relay_client_receive (lonely, world.relay_address, bytes);
		g_assert_no_error (lonely->error);
		data[6] = LRG_RELAY_ERROR_VERSION;
		g_clear_pointer (&bytes, g_bytes_unref);
		bytes = g_bytes_new (data, sizeof data);
		_lrg_relay_client_receive (lonely, world.relay_address, bytes);
		g_assert_error (lonely->error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_VERSION);
		g_assert_cmpint (lonely->state, ==, LRG_RELAY_STATE_KNOCKING);
	}
	_lrg_relay_client_free (lonely);
	guest_clear (&guest);
	world_clear (&world);
}

/* Datagrams of two real players, damaged in every way: nobody falls out and
 * nothing goes astray */
static void
test_damaged (void)
{
	World                       world;
	Guest                       guests[2];
	g_autoptr(LrgRandomStream)  random = lrg_random_stream_new (7, 0);
	guint                       i;

	world_init (&world);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgRelayTicket) ticket = NULL;

		ticket = make_ticket (&world, "a", i, i == 0 ? LRG_RELAY_ROLE_PLAYER | LRG_RELAY_ROLE_BROADCAST : LRG_RELAY_ROLE_PLAYER);
		guest_init (&guests[i], &world, i == 0 ? "198.51.100.1" : "198.51.100.2", ticket);
	}
	run (&world, guests, 2, 1.0);
	for (i = 0; i < 30000; i++)
	{
		guint8 data[256];
		gsize  size;
		guint  kind = i % 3;
		guint  flips;

		if (kind == 0)
		{
			guint8 body[200] = { 0 };

			size = _lrg_relay_seal_make (&guests[0].client->seal, (LrgRelayKind) (i % 13), body,
			                             (gsize) lrg_random_stream_bounded (random, sizeof body), data);
		}
		else
		{
			size = 16 + (gsize) lrg_random_stream_bounded (random, sizeof data - 16);
			memset (data, 0, sizeof data);
			_lrg_link_put_le (data, kind == 1 ? LRG_RELAY_DATA_MAGIC : LRG_RELAY_STREAM_MAGIC, 4);
			_lrg_link_put_le (data + 4, guests[0].client->seal.session, 8);
			_lrg_link_put_le (data + 12, lrg_random_stream_next_uint (random) % 3, 4);
			_lrg_link_put_le (data + 16, lrg_random_stream_next_uint (random) % 2000, 4);
			data[20] = (guint8) (lrg_random_stream_next_uint (random) % 4);
		}
		for (flips = i % 4; flips > 0 && size > 0; flips--)
			data[lrg_random_stream_next_uint (random) % size] ^= (guint8) (1u << (lrg_random_stream_next_uint (random) % 8));
		if (i % 5 == 0)
			size = (gsize) lrg_random_stream_bounded (random, (guint32) size + 1);
		send_from (&world, guests[0].socket, data, size);
		if (i % 20 == 0)
			run (&world, guests, 2, 0.01);
	}
	run (&world, guests, 2, 2.0);
	g_assert_cmpint (guests[1].client->state, ==, LRG_RELAY_STATE_IN);
	g_assert_cmpint (guests[0].client->state, ==, LRG_RELAY_STATE_IN);
	world_clear (&world);
	guest_clear (&guests[0]);
	guest_clear (&guests[1]);
}

/* A match through the relay: the bytes it carries hold none of what is said */
static void
test_sees_nothing (void)
{
	static const gchar           text[] = "the ambush is behind the mill";
	World                        world;
	g_autoptr(GBytes)            key = lrg_udp_transport_generate_key ();
	g_autoptr(GBytes)            packet = g_bytes_new_static (text, sizeof text);
	g_autoptr(GError)            error = NULL;
	LrgUdpTransport             *transport;
	LrgNatTraversal             *nat;
	Guest                        guest;
	g_autoptr(LrgRelayTicket)    mine = NULL;
	g_autoptr(LrgRelayTicket)    theirs = NULL;
	g_autoptr(LrgDatagramSocket) socket = NULL;
	LrgSecureLink               *link;
	guint                        i;
	guint                        opened = 0;

	world_init (&world);
	mine = make_ticket (&world, "a", 0, LRG_RELAY_ROLE_PLAYER);
	theirs = make_ticket (&world, "a", 1, LRG_RELAY_ROLE_PLAYER);
	socket = lrg_virtual_internet_open (world.net, 0, "198.51.100.1", 5000, NULL);
	transport = lrg_udp_transport_new_with_socket (socket);
	lrg_udp_transport_set_key (transport, 0, key, &error);
	nat = lrg_nat_traversal_new (transport, RELAY_HOST, RELAY_PORT, mine, &error);
	g_assert_no_error (error);
	lrg_nat_traversal_set_direct (nat, FALSE);
	/* the other end is a bare client, which gets what the relay sends */
	guest_init (&guest, &world, "198.51.100.2", theirs);
	link = _lrg_secure_link_new (1, 0, key, &error);
	for (i = 0; i < 400; i++)
	{
		guint k;

		lrg_nat_traversal_update (nat);
		lrg_rollback_transport_send (LRG_ROLLBACK_TRANSPORT (transport), 1, packet);
		run (&world, &guest, 1, 0.01);
		g_usleep (500);
		for (k = 0; k < guest.got->len; k++)
		{
			gsize             size;
			const guint8     *data = g_bytes_get_data (g_ptr_array_index (guest.got, k), &size);
			g_autoptr(GBytes) plain = NULL;

			g_assert_null (g_strstr_len ((const gchar *) data, (gssize) size, "ambush"));
			if (_lrg_link_get_le (data, 4) == LRG_LINK_HELLO_MAGIC)
			{
				guint8 hello[LRG_LINK_HELLO_SIZE];

				_lrg_secure_link_receive_hello (link, data, size);
				_lrg_secure_link_make_hello (link, hello);
				_lrg_relay_client_send_data (guest.client, 0, hello, sizeof hello);
				continue;
			}
			plain = _lrg_secure_link_open (link, data, size);
			if (plain != NULL && g_bytes_equal (plain, packet))
				opened++;
		}
		g_ptr_array_set_size (guest.got, 0);
	}
	/* who has the key reads it */
	g_assert_cmpuint (opened, >, 100);
	_lrg_secure_link_free (link);
	guest_clear (&guest);
	g_object_unref (nat);
	g_object_unref (transport);
	world_clear (&world);
}

/* What is sent again, and what is not */
static void
test_window (void)
{
	LrgStreamWindow *out = g_new0 (LrgStreamWindow, 1);
	LrgStreamWindow *in = g_new0 (LrgStreamWindow, 1);
	guint8           held[LRG_RELAY_WINDOW / 8];
	guint32          begin = G_MAXUINT32 - 10;     /* past the end of the numbers */
	guint32          i;

	_lrg_stream_window_begin (out, begin);
	_lrg_stream_window_begin (in, begin);
	for (i = 0; i < 100; i++)
	{
		g_assert_true (_lrg_stream_window_take (out, begin + i, 1000));
		g_assert_false (_lrg_stream_window_take (out, begin + i, 1000 + 100));
		if (i % 7 != 3)
			g_assert_true (_lrg_stream_window_receive (in, begin + i));
	}
	g_assert_false (_lrg_stream_window_receive (in, begin + 1));
	g_assert_cmpuint (in->base, ==, begin + 3);
	g_assert_true (_lrg_stream_window_has_gap (in));
	_lrg_stream_window_describe (in, held);
	/* nonsense first */
	g_assert_false (_lrg_stream_window_heard (out, 1100, begin + 101, held));
	g_assert_true (_lrg_stream_window_heard (out, 1100, in->base, held));
	g_assert_false (_lrg_stream_window_heard (out, 1100, begin, held));
	for (i = 0; i < 100; i++)
	{
		gboolean lost = i % 7 == 3;

		g_assert_true (_lrg_stream_window_take (out, begin + i, 2500) == lost);
		if (lost)
			g_assert_true (_lrg_stream_window_receive (in, begin + i));
	}
	g_assert_cmpuint (in->base, ==, begin + 100);
	g_assert_false (_lrg_stream_window_has_gap (in));
	/* no more than a window ahead */
	g_assert_false (_lrg_stream_window_receive (in, begin + 100 + LRG_RELAY_WINDOW));
	g_assert_false (_lrg_stream_window_take (out, out->base + LRG_RELAY_WINDOW, 3000));
	g_free (out);
	g_free (in);
}

/* The join of a ticket that was replaced, and one of somebody who left */
static void
test_recorded_join_later (void)
{
	World                        world;
	Guest                        other;
	g_autoptr(LrgRelayTicket)    others = NULL;
	g_autoptr(LrgRelayTicket)    first = NULL;
	g_autoptr(LrgRelayTicket)    second = NULL;
	g_autoptr(LrgDatagramSocket) socket = NULL;
	guint8                       recorded[256];
	guint8                       data[256];
	gsize                        size;
	gsize                        n;
	guint                        i;

	world_init (&world);
	others = make_ticket (&world, "a", 1, LRG_RELAY_ROLE_PLAYER);
	guest_init (&other, &world, "198.51.100.2", others);
	first = make_ticket (&world, "a", 0, LRG_RELAY_ROLE_PLAYER);
	second = make_ticket (&world, "a", 0, LRG_RELAY_ROLE_PLAYER);
	socket = lrg_virtual_internet_open (world.net, 0, "198.51.100.1", 4444, NULL);
	run (&world, &other, 1, 0.5);
	size = make_join (&world, socket, first, 77, recorded);
	send_from (&world, socket, recorded, size);
	run (&world, &other, 1, 0.5);
	g_assert_cmpuint (other.client->members->len, ==, 2);
	n = make_join (&world, socket, second, 78, data);
	send_from (&world, socket, data, n);
	run (&world, &other, 1, 0.5);
	for (i = 0; i < 2; i++)
	{
		guint64 before = 0;
		guint64 after = 0;

		/* the second time the player has gone, silently */
		if (i == 1)
		{
			run (&world, &other, 1, 16.0);
			g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, 1);
		}
		lrg_virtual_internet_get_traffic (world.net, "198.51.100.1", NULL, NULL, &before, NULL);
		send_from (&world, socket, recorded, size);
		run (&world, NULL, 0, 0.1);
		lrg_virtual_internet_get_traffic (world.net, "198.51.100.1", NULL, NULL, &after, NULL);
		g_assert_cmpuint (after, ==, before);
		g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, i == 0 ? 2 : 1);
	}
	guest_clear (&other);
	world_clear (&world);
}

/* One who joins without end does not have the others flooded with lists */
static void
test_many_joins (void)
{
	World   world;
	Guest   guests[8];
	guint64 before = 0;
	guint64 after = 0;
	guint   i;

	world_init (&world);
	for (i = 0; i < 8; i++)
	{
		g_autofree gchar         *address = g_strdup_printf ("198.51.100.%u", i + 1);
		g_autoptr(LrgRelayTicket) ticket = make_ticket (&world, "a", i, LRG_RELAY_ROLE_PLAYER);

		guest_init (&guests[i], &world, address, ticket);
	}
	run (&world, guests, 8, 2.0);
	for (i = 0; i < 8; i++)
		g_assert_cmpuint (guests[i].client->members->len, ==, 8);
	run (&world, guests, 8, 9.0);
	lrg_virtual_internet_get_traffic (world.net, "198.51.100.2", NULL, NULL, &before, NULL);
	for (i = 0; i < 1000; i++)
	{
		g_autoptr(LrgRelayTicket) same = lrg_relay_ticket_copy (guests[0].client->ticket);

		/* every time another list: hidden, and not hidden */
		if (guests[0].client->state == LRG_RELAY_STATE_IN)
		{
			guests[0].client->hidden = !guests[0].client->hidden;
			_lrg_relay_client_set_ticket (guests[0].client, same);
		}
		run (&world, guests, 8, 0.01);
	}
	lrg_virtual_internet_get_traffic (world.net, "198.51.100.2", NULL, NULL, &after, NULL);
	g_test_message ("%d datagrams in ten seconds", (int) (after - before));
	/* eight at once, one a second, and the answers to its own keeping */
	g_assert_cmpuint (after - before, <=, 45);
	guests[0].client->hidden = FALSE;
	run (&world, guests, 8, 12.0);
	for (i = 0; i < 8; i++)
	{
		g_assert_cmpint (guests[i].client->state, ==, LRG_RELAY_STATE_IN);
		g_assert_cmpuint (guests[i].client->members->len, ==, 8);
		guest_clear (&guests[i]);
	}
	world_clear (&world);
}

/* A relay of another version refuses in its own words */
static void
test_other_version (void)
{
	World                     world;
	Guest                     guest;
	g_autoptr(LrgRelayTicket) ticket = NULL;
	guint8                    data[31] = { 0 };
	g_autoptr(GBytes)         bytes = NULL;
	LrgWire                   wire;

	world_init (&world);
	ticket = make_ticket (&world, "a", 0, LRG_RELAY_ROLE_PLAYER);
	guest_init (&guest, &world, "198.51.100.1", ticket);
	_lrg_relay_client_step (guest.client, 1);
	_lrg_relay_begin (&wire, data, sizeof data, LRG_RELAY_KIND_REFUSED);
	_lrg_wire_put (&wire, LRG_RELAY_ERROR_VERSION, 1);
	data[4] = LRG_RELAY_VERSION + 1;
	bytes = g_bytes_new (data, sizeof data);
	_lrg_relay_client_receive (guest.client, world.relay_address, bytes);
	g_assert_error (guest.client->error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_VERSION);
	/* nothing else is taken from it */
	g_clear_error (&guest.client->error);
	g_clear_pointer (&bytes, g_bytes_unref);
	data[6] = LRG_RELAY_ERROR_TICKET;
	bytes = g_bytes_new (data, sizeof data);
	_lrg_relay_client_receive (guest.client, world.relay_address, bytes);
	g_assert_no_error (guest.client->error);
	guest_clear (&guest);
	world_clear (&world);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/relay/ticket", test_ticket);
	g_test_add_func ("/relay/ticket-refused", test_ticket_refused);
	g_test_add_func ("/relay/secrets", test_secrets);
	g_test_add_func ("/relay/rooms", test_rooms);
	g_test_add_func ("/relay/long-list", test_long_list);
	g_test_add_func ("/relay/in-use", test_in_use);
	g_test_add_func ("/relay/limits", test_limits);
	g_test_add_func ("/relay/ticket-rate", test_ticket_rate);
	g_test_add_func ("/relay/no-amplification", test_no_amplification);
	g_test_add_func ("/relay/recorded", test_recorded);
	g_test_add_func ("/relay/recorded-join", test_recorded_join);
	g_test_add_func ("/relay/recorded-join-later", test_recorded_join_later);
	g_test_add_func ("/relay/many-joins", test_many_joins);
	g_test_add_func ("/relay/other-version", test_other_version);
	g_test_add_func ("/relay/false-relay", test_false_relay);
	g_test_add_func ("/relay/damaged", test_damaged);
	g_test_add_func ("/relay/sees-nothing", test_sees_nothing);
	g_test_add_func ("/relay/window", test_window);

	return g_test_run ();
}
