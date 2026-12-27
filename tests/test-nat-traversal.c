/* test-nat-traversal.c - players behind routers find one another
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Nothing here opens a real socket or waits: the internet, its routers and
 * its clock are LrgVirtualInternet's.
 */

#include <libregnum.h>
#include <string.h>

#define RELAY_HOST  "203.0.113.1"
#define RELAY_PORT  (7790)
#define UNIX_TIME   (G_GINT64_CONSTANT (1800000000))
#define STEP        (0.01)
#define MAX_PLAYERS (4)

typedef enum
{
	KIND_OPEN,            /* no router at all */
	KIND_FULL_CONE,
	KIND_RESTRICTED,
	KIND_PORT_RESTRICTED,
	KIND_SYMMETRIC,
	N_KINDS
} Kind;

static const gchar *const kind_names[] = { "open", "full-cone", "restricted", "port-restricted", "symmetric" };

typedef struct
{
	LrgUdpTransport *transport;
	LrgNatTraversal *nat;
	guint            router;
	guint            changes;     /* of a path */
	LrgPeerPath      last;
	guint32          sent;
	guint32          got[MAX_PLAYERS];
	guint32          newest[MAX_PLAYERS];
} Player;

typedef struct
{
	LrgVirtualInternet *net;
	LrgDatagramSocket  *relay_socket;
	LrgRelayServer     *relay;
	GBytes             *secret;
	GBytes             *key;
	Player              players[MAX_PLAYERS];
	guint               n;
	gboolean            chatter;  /* everybody sends to everybody each step */
} World;

/* A socket that keeps the first hello that wants an answer: what somebody on
 * the way can record */
#define TYPE_LISTENER (listener_get_type ())
G_DECLARE_FINAL_TYPE (Listener, listener, TEST, LISTENER, GObject)

struct _Listener
{
	GObject            parent_instance;
	LrgDatagramSocket *inner;
	GBytes            *hello;
};

static void
listener_send (LrgDatagramSocket  *socket,
               GInetSocketAddress *to,
               gconstpointer       data,
               gsize               size)
{
	Listener *self = TEST_LISTENER (socket);

	if (self->hello == NULL && size == 90 && ((const guint8 *) data)[5] == 1)
		self->hello = g_bytes_new (data, size);
	lrg_datagram_socket_send (self->inner, to, data, size);
}

static GBytes *
listener_receive (LrgDatagramSocket   *socket,
                  GInetSocketAddress **from)
{
	return lrg_datagram_socket_receive (TEST_LISTENER (socket)->inner, from);
}

static GInetSocketAddress *
listener_get_local_address (LrgDatagramSocket *socket)
{
	return lrg_datagram_socket_get_local_address (TEST_LISTENER (socket)->inner);
}

static void
listener_iface_init (LrgDatagramSocketInterface *iface)
{
	iface->send = listener_send;
	iface->receive = listener_receive;
	iface->get_local_address = listener_get_local_address;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (Listener, listener, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DATAGRAM_SOCKET, listener_iface_init))

static void
listener_finalize (GObject *object)
{
	Listener *self = TEST_LISTENER (object);

	g_clear_object (&self->inner);
	g_clear_pointer (&self->hello, g_bytes_unref);
	G_OBJECT_CLASS (listener_parent_class)->finalize (object);
}

static void
listener_class_init (ListenerClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = listener_finalize;
}

static void
listener_init (Listener *self)
{
}

static gint64
world_clock (gpointer data)
{
	return (gint64) (lrg_virtual_internet_get_time (((World *) data)->net) * 1000000.0);
}

static void
start_relay (World *world)
{
	g_autoptr(GError) error = NULL;

	if (world->relay_socket == NULL)
		world->relay_socket = lrg_virtual_internet_open (world->net, 0, RELAY_HOST, RELAY_PORT, &error);
	g_assert_no_error (error);
	world->relay = lrg_relay_server_new (world->relay_socket, world->secret, &error);
	g_assert_no_error (error);
}

static void
world_init (World  *world,
            guint64 seed)
{
	memset (world, 0, sizeof *world);
	world->net = lrg_virtual_internet_new (seed);
	world->secret = g_bytes_new_static ("the secret of lobby and relay", 29);
	world->key = g_bytes_new_static ("the key of this very match......", 32);
	lrg_virtual_internet_set_latency (world->net, 0.02, 0.005);
	start_relay (world);
}

static void
world_clear (World *world)
{
	guint i;

	for (i = 0; i < world->n; i++)
	{
		g_clear_object (&world->players[i].nat);
		g_clear_object (&world->players[i].transport);
	}
	g_clear_object (&world->relay);
	g_clear_object (&world->relay_socket);
	g_clear_object (&world->net);
	g_clear_pointer (&world->secret, g_bytes_unref);
	g_clear_pointer (&world->key, g_bytes_unref);
}

static guint
add_router (World *world,
            guint  behind,
            Kind   kind,
            const gchar *address)
{
	guint router;

	if (kind == KIND_OPEN)
		return 0;
	router = lrg_virtual_internet_add_router (world->net, behind, address,
	                                          kind == KIND_SYMMETRIC ? LRG_ROUTER_RULE_PORT : LRG_ROUTER_RULE_ANY,
	                                          kind == KIND_FULL_CONE ? LRG_ROUTER_RULE_ANY :
	                                          kind == KIND_RESTRICTED ? LRG_ROUTER_RULE_ADDRESS : LRG_ROUTER_RULE_PORT);
	g_assert_cmpuint (router, !=, 0);
	return router;
}

static void
on_path (LrgNatTraversal *nat,
         guint            peer,
         LrgPeerPath      path,
         gpointer         data)
{
	Player *player = data;

	g_assert_cmpint (lrg_nat_traversal_get_peer_path (nat, peer), ==, path);
	player->changes++;
	player->last = path;
}

static LrgRelayTicket *
make_ticket (World        *world,
             guint         member,
             LrgRelayRole  role)
{
	g_autoptr(GError) error = NULL;
	LrgRelayTicket   *ticket = lrg_relay_ticket_new (world->secret, "room", member, role, UNIX_TIME + 3600, 0, &error);

	g_assert_no_error (error);
	return ticket;
}

/* A player at @address in the network of @router; @listener hears what it sends */
static Player *
add_player_heard (World       *world,
                  guint        router,
                  const gchar *address,
                  guint16      port,
                  Listener    *listener)
{
	Player                      *player = &world->players[world->n];
	guint                        number = world->n++;
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgRelayTicket)    ticket = make_ticket (world, number, LRG_RELAY_ROLE_PLAYER);
	g_autoptr(LrgDatagramSocket) socket = lrg_virtual_internet_open (world->net, router, address, port, &error);

	g_assert_no_error (error);
	player->router = router;
	if (listener != NULL)
		listener->inner = g_object_ref (socket);
	player->transport = lrg_udp_transport_new_with_socket (listener != NULL ? LRG_DATAGRAM_SOCKET (listener) : socket);
	lrg_udp_transport_set_key (player->transport, number, world->key, &error);
	g_assert_no_error (error);
	player->nat = lrg_nat_traversal_new (player->transport, RELAY_HOST, RELAY_PORT, ticket, &error);
	g_assert_no_error (error);
	lrg_nat_traversal_set_time_func (player->nat, world_clock, world, NULL);
	g_signal_connect (player->nat, "peer-path", G_CALLBACK (on_path), player);
	return player;
}

static Player *
add_player (World       *world,
            guint        router,
            const gchar *address,
            guint16      port)
{
	return add_player_heard (world, router, address, port, NULL);
}

static void
step (World *world)
{
	guint i;
	guint k;

	lrg_virtual_internet_advance (world->net, STEP);
	if (world->relay != NULL)
		lrg_relay_server_step (world->relay, world_clock (world) / 1000, UNIX_TIME + world_clock (world) / 1000000);
	for (i = 0; i < world->n; i++)
	{
		Player *player = &world->players[i];
		GBytes *packet;
		guint   from;

		if (player->nat == NULL)
			continue;
		lrg_nat_traversal_update (player->nat);
		while ((packet = lrg_rollback_transport_receive (LRG_ROLLBACK_TRANSPORT (player->transport), &from)) != NULL)
		{
			guint32 number;

			g_assert_cmpuint (from, <, world->n);
			g_assert_cmpuint (g_bytes_get_size (packet), ==, 4);
			memcpy (&number, g_bytes_get_data (packet, NULL), 4);
			player->got[from]++;
			player->newest[from] = MAX (player->newest[from], number);
			g_bytes_unref (packet);
		}
		if (!world->chatter)
			continue;
		player->sent++;
		for (k = 0; k < world->n; k++)
		{
			g_autoptr(GBytes) out = g_bytes_new (&player->sent, 4);

			if (k != i)
				lrg_rollback_transport_send (LRG_ROLLBACK_TRANSPORT (player->transport), k, out);
		}
	}
}

static void
run (World   *world,
     gdouble  seconds)
{
	guint n = (guint) (seconds / STEP + 0.5);
	guint i;

	for (i = 0; i < n; i++)
		step (world);
}

/* Until each of the two reaches the other by @path; how many seconds that took, or -1 */
static gdouble
run_until (World       *world,
           guint        a,
           guint        b,
           LrgPeerPath  path,
           gdouble      seconds)
{
	gdouble begin = lrg_virtual_internet_get_time (world->net);

	while (lrg_virtual_internet_get_time (world->net) - begin < seconds)
	{
		step (world);
		if (lrg_nat_traversal_get_peer_path (world->players[a].nat, b) == path &&
		    lrg_nat_traversal_get_peer_path (world->players[b].nat, a) == path &&
		    lrg_udp_transport_is_peer_ready (world->players[a].transport, b) &&
		    lrg_udp_transport_is_peer_ready (world->players[b].transport, a))
			return lrg_virtual_internet_get_time (world->net) - begin;
	}
	return -1.0;
}

/* Two players, each behind a router of its own */
static void
make_pair (World *world,
           Kind   a,
           Kind   b)
{
	guint first = add_router (world, 0, a, "198.51.100.1");
	guint second = add_router (world, 0, b, "198.51.100.2");

	add_player (world, first, first == 0 ? "198.51.100.1" : "192.168.0.10", 5000);
	add_player (world, second, second == 0 ? "198.51.100.2" : "192.168.0.10", 5000);
}

/* ==========================================================================
 * The internet itself
 * ========================================================================== */

static gboolean
passes (LrgVirtualInternet *net,
        LrgDatagramSocket  *from,
        LrgDatagramSocket  *to,
        const gchar        *address,
        guint16             port,
        guint16            *seen_port)
{
	g_autoptr(GSocketAddress)     target = g_inet_socket_address_new_from_string (address, port);
	g_autoptr(GInetSocketAddress) source = NULL;
	g_autoptr(GBytes)             data = NULL;

	lrg_datagram_socket_send (from, G_INET_SOCKET_ADDRESS (target), "x", 1);
	lrg_virtual_internet_advance (net, 1.0);
	data = lrg_datagram_socket_receive (to, &source);
	if (data != NULL && seen_port != NULL)
		*seen_port = g_inet_socket_address_get_port (source);
	return data != NULL;
}

/* A router of every kind does what RFC 4787 says it does */
static void
test_routers (void)
{
	static const struct
	{
		Kind     kind;
		gboolean same_port;       /* towards two destinations */
		gboolean stranger;        /* an address never sent to is let in */
		gboolean other_port;      /* another port of one sent to is */
	} cases[] = {
		{ KIND_FULL_CONE,       TRUE,  TRUE,  TRUE },
		{ KIND_RESTRICTED,      TRUE,  FALSE, TRUE },
		{ KIND_PORT_RESTRICTED, TRUE,  FALSE, FALSE },
		{ KIND_SYMMETRIC,       FALSE, FALSE, FALSE },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		World world;
		guint router;
		guint16 port = 0;
		guint16 second = 0;
		g_autoptr(LrgDatagramSocket) in = NULL;
		g_autoptr(LrgDatagramSocket) a = NULL;
		g_autoptr(LrgDatagramSocket) a2 = NULL;
		g_autoptr(LrgDatagramSocket) b = NULL;
		g_autoptr(LrgDatagramSocket) c = NULL;

		world_init (&world, i);
		router = add_router (&world, 0, cases[i].kind, "198.51.100.1");
		lrg_virtual_internet_set_router_timeout (world.net, router, 60.0);
		in = lrg_virtual_internet_open (world.net, router, "10.0.0.2", 1000, NULL);
		a = lrg_virtual_internet_open (world.net, 0, "203.0.113.10", 2000, NULL);
		a2 = lrg_virtual_internet_open (world.net, 0, "203.0.113.10", 2001, NULL);
		b = lrg_virtual_internet_open (world.net, 0, "203.0.113.11", 2000, NULL);
		c = lrg_virtual_internet_open (world.net, 0, "203.0.113.12", 2000, NULL);

		/* nobody gets in before something went out */
		g_assert_false (passes (world.net, a, in, "198.51.100.1", 40000, NULL));
		g_assert_true (passes (world.net, in, a, "203.0.113.10", 2000, &port));
		g_assert_true (passes (world.net, in, b, "203.0.113.11", 2000, &second));
		g_assert_true ((port == second) == cases[i].same_port);
		g_assert_true (passes (world.net, a, in, "198.51.100.1", port, NULL));
		g_assert_true (passes (world.net, c, in, "198.51.100.1", port, NULL) == cases[i].stranger);
		g_assert_true (passes (world.net, a2, in, "198.51.100.1", port, NULL) == cases[i].other_port);
		/* it forgets */
		lrg_virtual_internet_advance (world.net, 61.0);
		g_assert_false (passes (world.net, a, in, "198.51.100.1", port, NULL));
		world_clear (&world);
	}
}

static void
test_hairpin (void)
{
	World   world;
	guint   router;
	guint16 port = 0;
	g_autoptr(LrgDatagramSocket) a = NULL;
	g_autoptr(LrgDatagramSocket) b = NULL;
	g_autoptr(LrgDatagramSocket) out = NULL;

	world_init (&world, 1);
	router = add_router (&world, 0, KIND_FULL_CONE, "198.51.100.1");
	a = lrg_virtual_internet_open (world.net, router, "10.0.0.2", 1000, NULL);
	b = lrg_virtual_internet_open (world.net, router, "10.0.0.3", 1000, NULL);
	out = lrg_virtual_internet_open (world.net, 0, "203.0.113.10", 2000, NULL);
	g_assert_true (passes (world.net, a, out, "203.0.113.10", 2000, &port));
	g_assert_true (passes (world.net, b, a, "10.0.0.2", 1000, NULL));
	g_assert_false (passes (world.net, b, a, "198.51.100.1", port, NULL));
	lrg_virtual_internet_set_router_hairpin (world.net, router, TRUE);
	g_assert_true (passes (world.net, b, a, "198.51.100.1", port, NULL));
	world_clear (&world);
}

/* What is refused, and that lines are counted and cut */
static void
test_internet_edges (void)
{
	World             world;
	guint64           n_out = 0;
	guint64           bytes_out = 0;
	guint64           n_in = 0;
	guint64           bytes_in = 0;
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgDatagramSocket) a = NULL;
	g_autoptr(LrgDatagramSocket) b = NULL;
	g_autoptr(LrgDatagramSocket) none = NULL;

	world_init (&world, 1);
	a = lrg_virtual_internet_open (world.net, 0, "203.0.113.10", 0, &error);
	b = lrg_virtual_internet_open (world.net, 0, "203.0.113.11", 0, &error);
	g_assert_no_error (error);
	none = lrg_virtual_internet_open (world.net, 0, RELAY_HOST, RELAY_PORT, &error);
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_ADDRESS_IN_USE);
	g_clear_error (&error);
	none = lrg_virtual_internet_open (world.net, 7, "10.0.0.1", 1, &error);
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	none = lrg_virtual_internet_open (world.net, 0, "nowhere", 1, &error);
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_assert_null (none);
	g_assert_cmpuint (lrg_virtual_internet_add_router (world.net, 0, "nowhere", LRG_ROUTER_RULE_ANY, LRG_ROUTER_RULE_ANY), ==, 0);
	g_assert_cmpuint (lrg_virtual_internet_add_router (world.net, 0, RELAY_HOST, LRG_ROUTER_RULE_ANY, LRG_ROUTER_RULE_ANY), ==, 0);
	g_assert_cmpuint (lrg_virtual_internet_add_router (world.net, 5, "10.0.0.1", LRG_ROUTER_RULE_ANY, LRG_ROUTER_RULE_ANY), ==, 0);
	g_assert_false (lrg_virtual_internet_restart_router (world.net, 3, NULL));

	g_assert_true (passes (world.net, a, b, "203.0.113.11",
	                       g_inet_socket_address_get_port (lrg_datagram_socket_get_local_address (b)), NULL));
	lrg_virtual_internet_get_traffic (world.net, "203.0.113.10", &n_out, &bytes_out, &n_in, &bytes_in);
	g_assert_cmpuint (n_out, ==, 1);
	g_assert_cmpuint (bytes_out, ==, 1);
	g_assert_cmpuint (n_in, ==, 0);
	lrg_virtual_internet_get_traffic (world.net, "203.0.113.11", NULL, NULL, &n_in, &bytes_in);
	g_assert_cmpuint (n_in, ==, 1);
	g_assert_cmpuint (bytes_in, ==, 1);
	lrg_virtual_internet_set_reachable (world.net, "203.0.113.11", FALSE);
	g_assert_false (passes (world.net, a, b, "203.0.113.11",
	                        g_inet_socket_address_get_port (lrg_datagram_socket_get_local_address (b)), NULL));
	lrg_virtual_internet_set_reachable (world.net, "203.0.113.11", TRUE);
	lrg_virtual_internet_set_loss (world.net, 1.0);
	g_assert_false (passes (world.net, a, b, "203.0.113.11",
	                        g_inet_socket_address_get_port (lrg_datagram_socket_get_local_address (b)), NULL));
	world_clear (&world);
}

/* ==========================================================================
 * Two players
 * ========================================================================== */

/* Every kind of router with every other: they always meet, and directly
 * unless one gives each destination a port of its own and the other is
 * particular about ports. Those two cannot, and the relay carries them. */
static void
test_pairs (void)
{
	guint a;
	guint b;

	for (a = 0; a < N_KINDS; a++)
	{
		for (b = 0; b < N_KINDS; b++)
		{
			World    world;
			gboolean cannot = (a == KIND_SYMMETRIC && b >= KIND_PORT_RESTRICTED) ||
			                  (b == KIND_SYMMETRIC && a >= KIND_PORT_RESTRICTED);
			gdouble  took;

			world_init (&world, a * N_KINDS + b);
			world.chatter = TRUE;
			make_pair (&world, a, b);
			took = run_until (&world, 0, 1, cannot ? LRG_PEER_PATH_RELAY : LRG_PEER_PATH_DIRECT, 5.0);
			g_test_message ("%s and %s: %s after %.2f s", kind_names[a], kind_names[b],
			                cannot ? "relay" : "direct", took);
			g_assert_cmpfloat (took, >=, 0.0);
			g_assert_cmpfloat (took, <, 1.0);
			run (&world, 3.0);
			g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[0].nat, 1), ==,
			                 cannot ? LRG_PEER_PATH_RELAY : LRG_PEER_PATH_DIRECT);
			g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[1].nat, 0), ==,
			                 cannot ? LRG_PEER_PATH_RELAY : LRG_PEER_PATH_DIRECT);
			/* and what they send arrives */
			g_assert_cmpuint (world.players[0].got[1], >, 280);
			g_assert_cmpuint (world.players[1].got[0], >, 280);
			g_assert_cmpuint (world.players[0].newest[1] + 10, >, world.players[1].sent);
			world_clear (&world);
		}
	}
}

/* Once they reach one another directly, the relay has nothing to carry */
static void
test_relay_rests (void)
{
	World   world;
	guint64 before = 0;
	guint64 after = 0;

	world_init (&world, 3);
	world.chatter = TRUE;
	make_pair (&world, KIND_PORT_RESTRICTED, KIND_PORT_RESTRICTED);
	g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_DIRECT, 5.0), >=, 0.0);
	run (&world, 1.0);
	lrg_relay_server_get_counters (world.relay, &before, NULL, NULL, NULL, NULL);
	run (&world, 20.0);
	lrg_relay_server_get_counters (world.relay, &after, NULL, NULL, NULL, NULL);
	/* 4000 packets went; here only each one's probe of the spare way passes,
	 * once a second, and its answer */
	g_assert_cmpuint (after - before, <=, 4 * 21);
	world_clear (&world);
}

/* In one house the shorter way is taken, whether or not the router turns
 * around what is meant for its own address */
static void
test_same_house (void)
{
	guint hairpin;

	for (hairpin = 0; hairpin < 2; hairpin++)
	{
		World             world;
		guint             router;
		g_autofree gchar *address = NULL;

		world_init (&world, 5);
		router = add_router (&world, 0, KIND_PORT_RESTRICTED, "198.51.100.1");
		lrg_virtual_internet_set_router_hairpin (world.net, router, hairpin == 1);
		add_player (&world, router, "192.168.0.10", 5000);
		add_player (&world, router, "192.168.0.11", 5000);
		g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_DIRECT, 5.0), >=, 0.0);
		run (&world, 5.0);
		address = lrg_nat_traversal_get_peer_address (world.players[0].nat, 1);
		g_assert_cmpstr (address, ==, "192.168.0.11:5000");
		g_assert_cmpfloat (lrg_nat_traversal_get_peer_ping (world.players[0].nat, 1), <, 0.025);
		world_clear (&world);
	}
}

/* Two flats of one provider, whose router is before their own. Only through
 * the provider's address can they meet, and only if it turns that around. */
static void
test_provider_router (void)
{
	guint hairpin;

	for (hairpin = 0; hairpin < 2; hairpin++)
	{
		World world;
		guint provider;
		guint a;
		guint b;

		world_init (&world, 6);
		world.chatter = TRUE;
		provider = add_router (&world, 0, KIND_RESTRICTED, "198.51.100.1");
		lrg_virtual_internet_set_router_hairpin (world.net, provider, hairpin == 1);
		a = add_router (&world, provider, KIND_RESTRICTED, "100.64.0.1");
		b = add_router (&world, provider, KIND_RESTRICTED, "100.64.0.2");
		add_player (&world, a, "192.168.0.10", 5000);
		add_player (&world, b, "192.168.0.10", 5000);
		g_assert_cmpfloat (run_until (&world, 0, 1, hairpin == 1 ? LRG_PEER_PATH_DIRECT : LRG_PEER_PATH_RELAY, 5.0), >=, 0.0);
		run (&world, 8.0);
		g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[0].nat, 1), ==,
		                 hairpin == 1 ? LRG_PEER_PATH_DIRECT : LRG_PEER_PATH_RELAY);
		g_assert_cmpuint (world.players[0].newest[1] + 15, >, world.players[1].sent);
		world_clear (&world);
	}
}

/* ==========================================================================
 * Things change
 * ========================================================================== */

/* A router loses its line in the middle of a match and gets another address */
static void
test_address_changes (void)
{
	World   world;
	guint32 before;

	world_init (&world, 7);
	world.chatter = TRUE;
	make_pair (&world, KIND_PORT_RESTRICTED, KIND_RESTRICTED);
	g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_DIRECT, 5.0), >=, 0.0);
	run (&world, 2.0);
	g_assert_true (lrg_virtual_internet_restart_router (world.net, world.players[0].router, "198.51.100.77"));
	before = world.players[1].got[0];
	run (&world, 4.0);
	/* a second and a half until it is noticed, then all goes on */
	g_assert_cmpuint (world.players[1].got[0] - before, >, 200);
	g_assert_cmpuint (world.players[0].newest[1] + 10, >, world.players[1].sent);
	g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_DIRECT, 10.0), >=, 0.0);
	{
		g_autofree gchar *address = lrg_nat_traversal_get_peer_address (world.players[1].nat, 0);
		g_autofree gchar *own = lrg_nat_traversal_get_public_address (world.players[0].nat);

		g_assert_true (g_str_has_prefix (address, "198.51.100.77:"));
		g_assert_true (g_str_has_prefix (own, "198.51.100.77:"));
	}
	world_clear (&world);
}

/* A recorded hello, sent again in the name of many addresses, does not have
 * a player flood them; and the match goes on */
static void
test_recorded_hello (void)
{
	World               world;
	g_autoptr(Listener) listener = g_object_new (TYPE_LISTENER, NULL);
	guint64             got = 0;
	guint32             before;
	guint               i;

	world_init (&world, 21);
	world.chatter = TRUE;
	add_player (&world, 0, "198.51.100.1", 5000);
	add_player_heard (&world, 0, "198.51.100.2", 5000, listener);
	g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_DIRECT, 5.0), >=, 0.0);
	run (&world, 6.0);
	g_assert_nonnull (listener->hello);
	before = world.players[0].got[1];
	for (i = 0; i < 300; i++)
	{
		g_autoptr(GSocketAddress)    to = g_inet_socket_address_new_from_string ("198.51.100.1", 5000);
		g_autoptr(LrgDatagramSocket) victim = lrg_virtual_internet_open (world.net, 0, "192.0.2.9", (guint16) (1000 + i), NULL);
		gsize                        size;
		gconstpointer                data = g_bytes_get_data (listener->hello, &size);

		lrg_datagram_socket_send (victim, G_INET_SOCKET_ADDRESS (to), data, size);
		run (&world, STEP);
	}
	run (&world, 3.0);
	lrg_virtual_internet_get_traffic (world.net, "192.0.2.9", NULL, NULL, &got, NULL);
	g_test_message ("%d datagrams for 300", (int) got);
	g_assert_cmpuint (got, >, 0);
	g_assert_cmpuint (got, <, 150);
	g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[0].nat, 1), ==, LRG_PEER_PATH_DIRECT);
	g_assert_cmpuint (world.players[0].got[1] - before, >, 550);
	world_clear (&world);
}

/* A direct way that opens later is taken, and one that breaks is left */
static void
test_changes_over (void)
{
	World world;

	world_init (&world, 8);
	world.chatter = TRUE;
	make_pair (&world, KIND_FULL_CONE, KIND_FULL_CONE);
	/* the two lines do not reach one another at first; the relay reaches both */
	g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_DIRECT, 5.0), >=, 0.0);
	run (&world, 1.0);
	g_assert_cmpuint (world.players[0].changes, ==, 2);
	g_assert_cmpint (world.players[0].last, ==, LRG_PEER_PATH_DIRECT);
	/* without the relay the match goes on */
	lrg_virtual_internet_set_reachable (world.net, RELAY_HOST, FALSE);
	run (&world, 20.0);
	g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[0].nat, 1), ==, LRG_PEER_PATH_DIRECT);
	g_assert_false (lrg_nat_traversal_is_connected (world.players[0].nat));
	g_assert_cmpuint (world.players[0].newest[1] + 10, >, world.players[1].sent);
	/* neither: there is no way left */
	lrg_virtual_internet_set_reachable (world.net, "198.51.100.1", FALSE);
	run (&world, 4.0);
	g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[0].nat, 1), ==, LRG_PEER_PATH_NONE);
	/* all is well again: first the relay, then directly */
	lrg_virtual_internet_set_reachable (world.net, RELAY_HOST, TRUE);
	lrg_virtual_internet_set_reachable (world.net, "198.51.100.1", TRUE);
	g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_DIRECT, 15.0), >=, 0.0);
	world_clear (&world);
}

/* The relay is started anew in a match that needs it */
static void
test_relay_restarts (void)
{
	World   world;
	guint32 before;

	world_init (&world, 9);
	world.chatter = TRUE;
	make_pair (&world, KIND_SYMMETRIC, KIND_SYMMETRIC);
	g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_RELAY, 5.0), >=, 0.0);
	run (&world, 1.0);
	g_clear_object (&world.relay);
	run (&world, 0.5);
	start_relay (&world);
	before = world.players[0].got[1];
	run (&world, 2.0);
	g_assert_cmpuint (world.players[0].got[1] - before, >, 150);
	g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, 2);
	world_clear (&world);
}

/* A fifth of everything is lost */
static void
test_loss (void)
{
	guint64 seed;

	for (seed = 0; seed < 20; seed++)
	{
		World world;

		world_init (&world, seed);
		world.chatter = TRUE;
		lrg_virtual_internet_set_loss (world.net, 0.2);
		make_pair (&world, KIND_PORT_RESTRICTED, KIND_RESTRICTED);
		g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_DIRECT, 6.0), >=, 0.0);
		run (&world, 20.0);
		g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[0].nat, 1), ==, LRG_PEER_PATH_DIRECT);
		/* it does not flutter */
		g_assert_cmpuint (world.players[0].changes, <=, 4);
		world_clear (&world);
	}
}

/* ==========================================================================
 * Choices
 * ========================================================================== */

/* Who does not want its address known stays behind the relay, and nobody is
 * told it: not one datagram goes between the two */
static void
test_hidden (void)
{
	World   world;
	guint64 to_relay = 0;
	guint64 out = 0;

	world_init (&world, 10);
	world.chatter = TRUE;
	make_pair (&world, KIND_FULL_CONE, KIND_FULL_CONE);
	g_assert_true (lrg_nat_traversal_get_direct (world.players[0].nat));
	lrg_nat_traversal_set_direct (world.players[0].nat, FALSE);
	g_assert_false (lrg_nat_traversal_get_direct (world.players[0].nat));
	g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_RELAY, 5.0), >=, 0.0);
	run (&world, 15.0);
	g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[0].nat, 1), ==, LRG_PEER_PATH_RELAY);
	g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[1].nat, 0), ==, LRG_PEER_PATH_RELAY);
	g_assert_null (lrg_nat_traversal_get_peer_address (world.players[1].nat, 0));
	lrg_virtual_internet_get_traffic (world.net, "198.51.100.1", NULL, NULL, &to_relay, NULL);
	lrg_virtual_internet_get_traffic (world.net, RELAY_HOST, &out, NULL, NULL, NULL);
	g_assert_cmpuint (to_relay, >, 1000);
	{
		guint64 other = 0;

		/* all that ever arrived at the two came from the relay */
		lrg_virtual_internet_get_traffic (world.net, "198.51.100.2", NULL, NULL, &other, NULL);
		g_assert_cmpuint (to_relay + other, <=, out);
	}
	world_clear (&world);
}

/* A port opened by hand in the router of one gets through where nothing else does */
static void
test_own_address (void)
{
	World             world;
	g_autoptr(GError) error = NULL;

	world_init (&world, 11);
	make_pair (&world, KIND_OPEN, KIND_SYMMETRIC);
	g_assert_true (lrg_nat_traversal_add_local_address (world.players[0].nat, "198.51.100.1", 0, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_nat_traversal_add_local_address (world.players[0].nat, "my-house", 0, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_DIRECT, 5.0), >=, 0.0);
	world_clear (&world);
}

/* Four behind four kinds of router: each pair by the way it can */
static void
test_four (void)
{
	static const Kind kinds[] = { KIND_FULL_CONE, KIND_RESTRICTED, KIND_PORT_RESTRICTED, KIND_SYMMETRIC };
	World world;
	guint i;
	guint k;

	world_init (&world, 12);
	world.chatter = TRUE;
	for (i = 0; i < 4; i++)
	{
		g_autofree gchar *address = g_strdup_printf ("198.51.100.%u", i + 1);

		add_player (&world, add_router (&world, 0, kinds[i], address), "192.168.0.10", 5000);
	}
	run (&world, 4.0);
	for (i = 0; i < 4; i++)
	{
		for (k = 0; k < 4; k++)
		{
			gboolean cannot = (i == 2 && k == 3) || (i == 3 && k == 2);

			if (i == k)
				continue;
			g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[i].nat, k), ==,
			                 cannot ? LRG_PEER_PATH_RELAY : LRG_PEER_PATH_DIRECT);
			g_assert_cmpuint (world.players[i].newest[k] + 10, >, world.players[k].sent);
		}
	}
	world_clear (&world);
}

/* ==========================================================================
 * What goes wrong
 * ========================================================================== */

static void
test_nobody (void)
{
	World             world;
	g_autoptr(GError) error = NULL;

	/* no other player */
	world_init (&world, 13);
	add_player (&world, 0, "198.51.100.1", 5000);
	g_assert_cmpint (lrg_nat_traversal_get_ticket_time (world.players[0].nat), ==, -1);
	run (&world, 2.0);
	g_assert_true (lrg_nat_traversal_is_connected (world.players[0].nat));
	g_assert_true (lrg_nat_traversal_check (world.players[0].nat, &error));
	g_assert_no_error (error);
	g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[0].nat, 1), ==, LRG_PEER_PATH_NONE);
	g_assert_null (lrg_nat_traversal_get_peer_address (world.players[0].nat, 1));
	g_assert_cmpfloat (lrg_nat_traversal_get_peer_ping (world.players[0].nat, 1), ==, -1.0);
	g_assert_cmpint (lrg_nat_traversal_get_ticket_time (world.players[0].nat), >, 3590);
	/* one comes and goes again: nobody waits for it on the relay for ever */
	add_player (&world, 0, "198.51.100.2", 5000);
	g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_DIRECT, 5.0), >=, 0.0);
	g_clear_object (&world.players[1].nat);
	run (&world, 3.0);
	g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[0].nat, 1), ==, LRG_PEER_PATH_NONE);
	world_clear (&world);

	/* no relay */
	world_init (&world, 13);
	g_clear_object (&world.relay);
	add_player (&world, 0, "198.51.100.1", 5000);
	run (&world, 4.0);
	g_assert_true (lrg_nat_traversal_check (world.players[0].nat, NULL));
	run (&world, 2.0);
	g_assert_false (lrg_nat_traversal_check (world.players[0].nat, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_UNREACHABLE);
	g_clear_error (&error);
	/* it goes on asking */
	start_relay (&world);
	run (&world, 5.0);
	g_assert_true (lrg_nat_traversal_is_connected (world.players[0].nat));
	g_assert_true (lrg_nat_traversal_check (world.players[0].nat, NULL));
	world_clear (&world);
}

static void
test_refusals (void)
{
	World                       world;
	g_autoptr(GError)           error = NULL;
	g_autoptr(LrgUdpTransport)  transport = NULL;
	g_autoptr(LrgDatagramSocket) socket = NULL;
	g_autoptr(LrgRelayTicket)   ticket = NULL;
	g_autoptr(LrgRelayTicket)   other = NULL;
	g_autoptr(LrgRelayTicket)   viewer = NULL;
	LrgNatTraversal            *nat;

	world_init (&world, 14);
	socket = lrg_virtual_internet_open (world.net, 0, "198.51.100.1", 5000, NULL);
	transport = lrg_udp_transport_new_with_socket (socket);
	ticket = make_ticket (&world, 0, LRG_RELAY_ROLE_PLAYER);
	other = make_ticket (&world, 1, LRG_RELAY_ROLE_PLAYER);
	viewer = make_ticket (&world, 0, LRG_RELAY_ROLE_VIEWER);
	/* no key */
	nat = lrg_nat_traversal_new (transport, RELAY_HOST, RELAY_PORT, ticket, &error);
	g_assert_null (nat);
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_KEY);
	g_clear_error (&error);
	lrg_udp_transport_set_key (transport, 0, world.key, &error);
	g_assert_no_error (error);
	/* somebody else's ticket, and one that is for watching */
	g_assert_null (lrg_nat_traversal_new (transport, RELAY_HOST, RELAY_PORT, other, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET);
	g_clear_error (&error);
	g_assert_null (lrg_nat_traversal_new (transport, RELAY_HOST, RELAY_PORT, viewer, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET);
	g_clear_error (&error);
	/* no address */
	g_assert_null (lrg_nat_traversal_new (transport, "relay.example", RELAY_PORT, ticket, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	nat = lrg_nat_traversal_new (transport, RELAY_HOST, RELAY_PORT, ticket, &error);
	g_assert_no_error (error);
	g_assert_false (lrg_nat_traversal_set_ticket (nat, other, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET);
	g_object_unref (nat);
	world_clear (&world);
}

/* The time of a ticket ends in the match: the relay lets go, the direct way
 * stays, and a new ticket brings both back */
static void
test_ticket_ends (void)
{
	World                     world;
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgRelayTicket) brief = NULL;
	g_autoptr(LrgRelayTicket) next = NULL;

	world_init (&world, 15);
	world.chatter = TRUE;
	make_pair (&world, KIND_FULL_CONE, KIND_FULL_CONE);
	brief = lrg_relay_ticket_new (world.secret, "room", 0, LRG_RELAY_ROLE_PLAYER, UNIX_TIME + 6, 0, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_nat_traversal_set_ticket (world.players[0].nat, brief, &error));
	g_assert_cmpfloat (run_until (&world, 0, 1, LRG_PEER_PATH_DIRECT, 5.0), >=, 0.0);
	run (&world, 8.0);
	g_assert_false (lrg_nat_traversal_check (world.players[0].nat, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_EXPIRED);
	g_clear_error (&error);
	g_assert_cmpint (lrg_nat_traversal_get_peer_path (world.players[0].nat, 1), ==, LRG_PEER_PATH_DIRECT);
	next = make_ticket (&world, 0, LRG_RELAY_ROLE_PLAYER);
	g_assert_true (lrg_nat_traversal_set_ticket (world.players[0].nat, next, &error));
	run (&world, 1.0);
	g_assert_true (lrg_nat_traversal_is_connected (world.players[0].nat));
	g_assert_true (lrg_nat_traversal_check (world.players[0].nat, NULL));
	world_clear (&world);
}

/* Over sockets of this machine, with the system's clock */
static void
test_real_sockets (void)
{
	g_autoptr(GError)          error = NULL;
	g_autoptr(GBytes)          secret = g_bytes_new_static ("0123456789abcdef", 16);
	g_autoptr(GBytes)          key = lrg_udp_transport_generate_key ();
	g_autoptr(LrgUdpSocket)    socket = lrg_udp_socket_new ("127.0.0.1", 0, &error);
	g_autoptr(LrgRelayServer)  relay = NULL;
	LrgUdpTransport           *transports[2] = { NULL, NULL };
	LrgNatTraversal           *nats[2] = { NULL, NULL };
	guint16                    port;
	gint64                     end;
	guint                      i;

	if (socket == NULL)
	{
		g_test_skip ("No sockets here");
		return;
	}
	relay = lrg_relay_server_new (LRG_DATAGRAM_SOCKET (socket), secret, &error);
	g_assert_no_error (error);
	port = g_inet_socket_address_get_port (lrg_datagram_socket_get_local_address (LRG_DATAGRAM_SOCKET (socket)));
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgRelayTicket) ticket = NULL;

		ticket = lrg_relay_ticket_new (secret, "a", i, LRG_RELAY_ROLE_PLAYER, g_get_real_time () / 1000000 + 600, 0, &error);
		/* any address: the one towards the relay has to be found */
		transports[i] = lrg_udp_transport_new ("0.0.0.0", 0, &error);
		g_assert_no_error (error);
		lrg_udp_transport_set_key (transports[i], i, key, &error);
		nats[i] = lrg_nat_traversal_new (transports[i], "127.0.0.1", port, ticket, &error);
		g_assert_no_error (error);
	}
	end = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;
	while (g_get_monotonic_time () < end &&
	       (lrg_nat_traversal_get_peer_path (nats[0], 1) != LRG_PEER_PATH_DIRECT ||
	        lrg_nat_traversal_get_peer_path (nats[1], 0) != LRG_PEER_PATH_DIRECT))
	{
		lrg_relay_server_step (relay, g_get_monotonic_time () / 1000, g_get_real_time () / 1000000);
		lrg_nat_traversal_update (nats[0]);
		lrg_nat_traversal_update (nats[1]);
		g_usleep (1000);
	}
	g_assert_cmpint (lrg_nat_traversal_get_peer_path (nats[0], 1), ==, LRG_PEER_PATH_DIRECT);
	g_assert_cmpint (lrg_nat_traversal_get_peer_path (nats[1], 0), ==, LRG_PEER_PATH_DIRECT);
	for (i = 0; i < 2; i++)
	{
		g_object_unref (nats[i]);
		g_object_unref (transports[i]);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/nat-traversal/internet/routers", test_routers);
	g_test_add_func ("/nat-traversal/internet/hairpin", test_hairpin);
	g_test_add_func ("/nat-traversal/internet/edges", test_internet_edges);
	g_test_add_func ("/nat-traversal/pairs", test_pairs);
	g_test_add_func ("/nat-traversal/relay-rests", test_relay_rests);
	g_test_add_func ("/nat-traversal/same-house", test_same_house);
	g_test_add_func ("/nat-traversal/provider-router", test_provider_router);
	g_test_add_func ("/nat-traversal/address-changes", test_address_changes);
	g_test_add_func ("/nat-traversal/recorded-hello", test_recorded_hello);
	g_test_add_func ("/nat-traversal/changes-over", test_changes_over);
	g_test_add_func ("/nat-traversal/relay-restarts", test_relay_restarts);
	g_test_add_func ("/nat-traversal/loss", test_loss);
	g_test_add_func ("/nat-traversal/hidden", test_hidden);
	g_test_add_func ("/nat-traversal/own-address", test_own_address);
	g_test_add_func ("/nat-traversal/four", test_four);
	g_test_add_func ("/nat-traversal/nobody", test_nobody);
	g_test_add_func ("/nat-traversal/refusals", test_refusals);
	g_test_add_func ("/nat-traversal/ticket-ends", test_ticket_ends);
	g_test_add_func ("/nat-traversal/real-sockets", test_real_sockets);

	return g_test_run ();
}
