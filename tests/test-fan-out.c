/* test-fan-out.c - one match, many viewers
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two players, a relay and any number of viewers in a simulated internet
 * with a clock of its own. The truth is a run of the same simulation with
 * the same inputs and no network at all. Linked with the static library:
 * some cases send what no broadcast would.
 */

#include "replay-scenario.h"

#include <string.h>

#include "../src/net/lrg-match-stream-private.h"
#include "../src/net/lrg-relay-client-private.h"

#define RELAY_HOST  "203.0.113.1"
#define RELAY_PORT  (7790)
#define HOST        "198.51.100.1"
#define UNIX_TIME   (G_GINT64_CONSTANT (1800000000))
#define SEED        (4711)
#define DELAY       (2)
#define N_PLAYERS   (2)

typedef struct
{
	LrgVirtualInternet *net;
	GBytes             *secret;
	GBytes             *key;
	LrgRelayServer     *relay;
	guint               max_viewers;
	guint               cache;

	LrgLoopbackNetwork *lan;            /* between the players */
	Scenario           *players[N_PLAYERS];
	LrgRollbackSession *sessions[N_PLAYERS];
	LrgMatchBroadcast  *broadcast;
	gboolean            stopped;        /* the match ... */
	gint64              end;            /* ... after so many frames */
	gboolean            others_left;    /* and nobody polls any more */

	GPtrArray          *viewers;        /* Viewer */
	GArray             *truth;          /* guint64: the checksum before each frame */
	Scenario           *alone;
} World;

typedef struct
{
	Scenario       *scenario;
	LrgMatchViewer *viewer;
	GError         *error;
	gint64          first;              /* frame it began with; -1: none yet */
	gint64          last;
	guint           jumps;
	guint           most_steps;
	guint           desyncs;
	gboolean        no_check;
} Viewer;

/* ==========================================================================
 * The world
 * ========================================================================== */

static gint64
clock_of (gpointer data)
{
	return (gint64) (lrg_virtual_internet_get_time (data) * 1e6 + 0.5) + 5000000;
}

static guint64
truth_at (World  *world,
          gint64  frame)
{
	while ((gint64) world->truth->len <= frame)
	{
		LrgInputSnapshot *inputs[N_PLAYERS];
		gint64            next = (gint64) world->truth->len - 1;
		guint64           sum;
		guint             p;

		if (next >= 0)
		{
			for (p = 0; p < N_PLAYERS; p++)
				inputs[p] = next < DELAY ? lrg_input_snapshot_new () : scripted_input (p, next - DELAY);
			lrg_simulation_step (world->alone->simulation, inputs, N_PLAYERS);
			for (p = 0; p < N_PLAYERS; p++)
				lrg_input_snapshot_free (inputs[p]);
		}
		sum = lrg_simulation_checksum (world->alone->simulation);
		g_array_append_val (world->truth, sum);
	}
	return g_array_index (world->truth, guint64, frame);
}

static void
start_relay (World *world)
{
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgDatagramSocket) socket = NULL;

	g_clear_object (&world->relay);
	socket = lrg_virtual_internet_open (world->net, 0, RELAY_HOST, RELAY_PORT, &error);
	g_assert_no_error (error);
	world->relay = lrg_relay_server_new (socket, world->secret, &error);
	g_assert_no_error (error);
	g_object_set (world->relay, "max-viewers", world->max_viewers, "stream-cache", world->cache, NULL);
}

static LrgRelayTicket *
make_ticket (World        *world,
             guint         number,
             LrgRelayRole  role,
             guint         rate)
{
	g_autoptr(GError) error = NULL;
	LrgRelayTicket   *ticket = lrg_relay_ticket_new (world->secret, "match", number, role, UNIX_TIME + 3600, rate, &error);

	g_assert_no_error (error);
	return ticket;
}

static LrgMatchBroadcast *
make_broadcast (World       *world,
                guint        player,
                const gchar *address,
                guint        number,
                gdouble      key_interval,
                gdouble      delay)
{
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgDatagramSocket) socket = lrg_virtual_internet_open (world->net, 0, address, 0, &error);
	g_autoptr(LrgRelayTicket)    ticket = make_ticket (world, number, LRG_RELAY_ROLE_BROADCAST, 0);
	LrgMatchBroadcast           *broadcast;

	g_assert_no_error (error);
	broadcast = lrg_match_broadcast_new_with_socket (world->sessions[player], socket, RELAY_HOST, RELAY_PORT,
	                                                 ticket, world->key, &error);
	g_assert_no_error (error);
	g_object_set (broadcast, "key-interval", key_interval, "delay", delay, NULL);
	lrg_match_broadcast_set_time_func (broadcast, clock_of, g_object_ref (world->net), g_object_unref);
	return broadcast;
}

static void
world_init (World   *world,
            gdouble  key_interval,
            gdouble  delay)
{
	guint p;

	memset (world, 0, sizeof *world);
	world->net = lrg_virtual_internet_new (SEED);
	lrg_virtual_internet_set_latency (world->net, 0.03, 0.01);
	world->secret = g_bytes_new_static ("the secret of lobby and relay", 29);
	world->key = g_bytes_new_static ("the key of those who watch", 26);
	world->max_viewers = 200;
	world->cache = 16u << 20;
	start_relay (world);
	world->lan = lrg_loopback_network_new (SEED);
	/* longer than the input delay hides: the newest frames are guesses */
	lrg_loopback_network_set_latency (world->lan, 0.08, 0.0);
	for (p = 0; p < N_PLAYERS; p++)
	{
		g_autoptr(LrgLoopbackTransport) end = lrg_loopback_network_create_endpoint (world->lan, p);

		world->players[p] = scenario_new (SEED, N_PLAYERS);
		world->sessions[p] = lrg_rollback_session_new (world->players[p]->simulation, LRG_ROLLBACK_TRANSPORT (end), p);
		lrg_rollback_session_set_input_delay (world->sessions[p], DELAY);
		lrg_rollback_session_set_time_func (world->sessions[p], clock_of, g_object_ref (world->net), g_object_unref);
	}
	world->viewers = g_ptr_array_new ();
	world->truth = g_array_new (FALSE, FALSE, sizeof (guint64));
	world->alone = scenario_new (SEED, N_PLAYERS);
	world->broadcast = make_broadcast (world, 0, HOST, 0, key_interval, delay);
}

static void
viewer_free (Viewer *viewer)
{
	g_clear_object (&viewer->viewer);
	g_clear_error (&viewer->error);
	scenario_free (viewer->scenario);
	g_free (viewer);
}

static void
world_clear (World *world)
{
	guint i;

	for (i = 0; i < world->viewers->len; i++)
		viewer_free (g_ptr_array_index (world->viewers, i));
	g_clear_pointer (&world->viewers, g_ptr_array_unref);
	g_clear_object (&world->broadcast);
	for (i = 0; i < N_PLAYERS; i++)
	{
		g_clear_object (&world->sessions[i]);
		scenario_free (world->players[i]);
	}
	scenario_free (world->alone);
	g_clear_pointer (&world->truth, g_array_unref);
	g_clear_object (&world->lan);
	g_clear_object (&world->relay);
	g_clear_object (&world->net);
	g_clear_pointer (&world->secret, g_bytes_unref);
	g_clear_pointer (&world->key, g_bytes_unref);
}

static void
on_desync (LrgMatchViewer *viewer,
           gint64          frame,
           Viewer         *self)
{
	self->desyncs++;
}

static Viewer *
add_viewer_with (World   *world,
                 GBytes  *key,
                 guint    rate,
                 guint    n_players)
{
	g_autoptr(GError)            error = NULL;
	guint                        number = world->viewers->len;
	g_autofree gchar            *address = g_strdup_printf ("192.0.2.%u", number + 1);
	g_autoptr(LrgDatagramSocket) socket = lrg_virtual_internet_open (world->net, 0, address, 0, &error);
	g_autoptr(LrgRelayTicket)    ticket = make_ticket (world, number, LRG_RELAY_ROLE_VIEWER, rate);
	Viewer                      *self = g_new0 (Viewer, 1);

	g_assert_no_error (error);
	/* another seed: all it knows of the match comes over the relay */
	self->scenario = scenario_new (99, n_players);
	self->first = -1;
	self->last = -1;
	self->viewer = lrg_match_viewer_new_with_socket (self->scenario->simulation, socket, RELAY_HOST, RELAY_PORT, ticket, key, &error);
	g_assert_no_error (error);
	lrg_match_viewer_set_time_func (self->viewer, clock_of, g_object_ref (world->net), g_object_unref);
	g_signal_connect (self->viewer, "desync", G_CALLBACK (on_desync), self);
	g_ptr_array_add (world->viewers, self);
	return self;
}

static Viewer *
add_viewer (World *world)
{
	return add_viewer_with (world, world->key, 0, N_PLAYERS);
}

/* Shows a frame, and compares what it sees with the truth */
static void
watch (World  *world,
       Viewer *self)
{
	gint64 before = lrg_match_viewer_get_frame (self->viewer);
	gint64 after;

	g_clear_error (&self->error);
	lrg_match_viewer_advance (self->viewer, &self->error);
	after = lrg_match_viewer_get_frame (self->viewer);
	if (after < 0)
		return;
	if (self->first < 0)
		self->first = after;
	else if (before >= 0)
	{
		if (after - before > 8 || after < before)
			self->jumps++;
		else
			self->most_steps = MAX (self->most_steps, (guint) (after - before));
	}
	else if (after != self->last)
		self->jumps++;
	self->last = after;
	if (!self->no_check)
		g_assert_cmpuint (lrg_simulation_checksum (self->scenario->simulation), ==, truth_at (world, after));
}

static void
run (World   *world,
     gdouble  seconds)
{
	guint steps = (guint) (seconds * 60.0 + 0.5);
	guint i;

	while (steps-- > 0)
	{
		for (i = 0; i < N_PLAYERS; i++)
		{
			g_autoptr(LrgInputSnapshot) input =
				scripted_input (i, lrg_rollback_session_get_current_frame (world->sessions[i]));
			g_autoptr(GError)           error = NULL;

			if (world->others_left)
				continue;
			/* all play to the same frame, and then listen on */
			if (world->stopped && lrg_rollback_session_get_current_frame (world->sessions[i]) >= world->end)
				lrg_rollback_session_poll (world->sessions[i], &error);
			else
				lrg_rollback_session_advance_frame (world->sessions[i], input, &error);
			g_assert_no_error (error);
		}
		if (world->broadcast != NULL)
			lrg_match_broadcast_update (world->broadcast);
		for (i = 0; i < world->viewers->len; i++)
			watch (world, g_ptr_array_index (world->viewers, i));
		lrg_virtual_internet_advance (world->net, SCENARIO_STEP);
		lrg_loopback_network_advance (world->lan, SCENARIO_STEP);
		if (world->relay != NULL)
		{
			gdouble now = lrg_virtual_internet_get_time (world->net);

			lrg_relay_server_step (world->relay, (gint64) (now * 1000.0 + 0.5), UNIX_TIME + (gint64) now);
		}
	}
}

/* Lets the match end, and everybody see it */
static void
finish (World   *world,
        gdouble  seconds)
{
	world->stopped = TRUE;
	world->end = MAX (lrg_rollback_session_get_current_frame (world->sessions[0]),
	                  lrg_rollback_session_get_current_frame (world->sessions[1]));
	while (lrg_rollback_session_get_current_frame (world->sessions[0]) < world->end ||
	       lrg_rollback_session_get_current_frame (world->sessions[1]) < world->end)
		run (world, SCENARIO_STEP);
	lrg_match_broadcast_finish (world->broadcast);
	run (world, seconds);
	g_assert_true (lrg_match_broadcast_is_done (world->broadcast));
	/* to the very last frame, not only to what was final when it stopped */
	g_assert_cmpint (lrg_match_broadcast_get_frame (world->broadcast), ==, world->end);
}

static gint64
frame_of (World *world)
{
	return lrg_rollback_session_get_current_frame (world->sessions[0]);
}

static void
assert_saw_all (World  *world,
                Viewer *viewer)
{
	g_assert_no_error (viewer->error);
	if (lrg_match_viewer_get_state (viewer->viewer) != LRG_MATCH_VIEWER_ENDED || viewer->jumps > 0)
		g_test_message ("began with %d, is at %d of %d, %u waiting, %u jumps", (int) viewer->first, (int) viewer->last,
		                (int) lrg_match_broadcast_get_frame (world->broadcast),
		                lrg_match_viewer_get_frames_behind (viewer->viewer), viewer->jumps);
	g_assert_cmpint (lrg_match_viewer_get_state (viewer->viewer), ==, LRG_MATCH_VIEWER_ENDED);
	g_assert_cmpint (viewer->last, ==, lrg_match_broadcast_get_frame (world->broadcast));
	g_assert_cmpuint (viewer->jumps, ==, 0);
	g_assert_cmpuint (viewer->desyncs, ==, 0);
}

/* ==========================================================================
 * Cases
 * ========================================================================== */

/* The host sends the same, whether one watches or a hundred */
static void
test_hundred (void)
{
	guint64 sent[2];
	guint64 bytes[2];
	guint64 copied;
	guint   round;

	for (round = 0; round < 2; round++)
	{
		World world;
		guint n = round == 0 ? 1 : 100;
		guint i;

		world_init (&world, 5.0, 0.0);
		for (i = 0; i < n; i++)
			add_viewer (&world);
		run (&world, 12.0);
		g_assert_true (lrg_match_broadcast_is_connected (world.broadcast));
		for (i = 0; i < n; i++)
		{
			Viewer *viewer = g_ptr_array_index (world.viewers, i);

			g_assert_cmpint (lrg_match_viewer_get_state (viewer->viewer), ==, LRG_MATCH_VIEWER_PLAYING);
			/* less than a second behind */
			g_assert_cmpint (frame_of (&world) - viewer->last, <, 60);
		}
		finish (&world, 2.0);
		for (i = 0; i < n; i++)
			assert_saw_all (&world, g_ptr_array_index (world.viewers, i));
		lrg_virtual_internet_get_traffic (world.net, HOST, &sent[round], &bytes[round], NULL, NULL);
		lrg_relay_server_get_counters (world.relay, NULL, &copied, NULL, NULL, NULL);
		if (round == 1)
			g_test_message ("the host sent %" G_GUINT64_FORMAT " datagrams for one viewer, %" G_GUINT64_FORMAT
			                " for a hundred; the relay %" G_GUINT64_FORMAT, sent[0], sent[1], copied);
		g_assert_cmpuint (lrg_relay_server_get_n_members (world.relay), ==, n + 1);
		world_clear (&world);
	}
	g_assert_cmpuint (sent[1], <=, sent[0] + sent[0] / 10);
	g_assert_cmpuint (copied, >, 80 * sent[1] / 2);
}

/* A fifth of all datagrams is lost, on both halves of the way */
static void
test_loss (void)
{
	World   world;
	guint64 repaired;
	guint   i;

	world_init (&world, 5.0, 0.0);
	lrg_virtual_internet_set_loss (world.net, 0.2);
	for (i = 0; i < 5; i++)
		g_object_set (add_viewer (&world)->viewer, "buffer", 90u, NULL);
	run (&world, 30.0);
	/* the end has to get through, and then what waits is shown */
	finish (&world, 10.0);
	for (i = 0; i < 5; i++)
		assert_saw_all (&world, g_ptr_array_index (world.viewers, i));
	lrg_relay_server_get_counters (world.relay, NULL, NULL, &repaired, NULL, NULL);
	g_assert_cmpuint (repaired, >, 50);
	world_clear (&world);
}

/* Who comes later begins with the last state, and catches up unseen */
static void
test_late (void)
{
	World   world;
	Viewer *late;

	world_init (&world, 4.0, 0.0);
	add_viewer (&world);
	run (&world, 21.0);
	late = add_viewer (&world);
	run (&world, 1.0);
	g_assert_cmpint (late->first, >, 900);
	run (&world, 8.0);
	g_assert_cmpint (frame_of (&world) - late->last, <, 90);
	/* it never raced */
	g_assert_cmpuint (late->most_steps, <=, 5);
	finish (&world, 3.0);
	assert_saw_all (&world, late);
	assert_saw_all (&world, g_ptr_array_index (world.viewers, 0));
	world_clear (&world);
}

/* The others are gone before the last frames were final: it ends all the same */
static void
test_others_gone (void)
{
	World   world;
	Viewer *viewer;

	world_init (&world, 5.0, 0.0);
	viewer = add_viewer (&world);
	run (&world, 6.0);
	world.others_left = TRUE;
	lrg_match_broadcast_finish (world.broadcast);
	run (&world, 5.0);
	g_assert_false (lrg_match_broadcast_is_done (world.broadcast));
	run (&world, 4.0);
	g_assert_true (lrg_match_broadcast_is_done (world.broadcast));
	g_assert_cmpint (lrg_match_broadcast_get_frame (world.broadcast), <, frame_of (&world));
	g_assert_cmpint (lrg_match_broadcast_get_frame (world.broadcast), >, frame_of (&world) - 30);
	assert_saw_all (&world, viewer);
	world_clear (&world);
}

/* One whose line is too thin is put out; the others notice nothing */
static void
test_slow (void)
{
	World   world;
	Viewer *good;
	Viewer *slow;

	world_init (&world, 1.0, 0.0);
	good = add_viewer (&world);
	slow = add_viewer_with (&world, world.key, 800, N_PLAYERS);
	run (&world, 60.0);
	g_assert_error (slow->error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TOO_SLOW);
	g_assert_cmpint (lrg_match_viewer_get_state (slow->viewer), ==, LRG_MATCH_VIEWER_FAILED);
	/* what it did see was right (watch() compares it) */
	g_assert_cmpint (lrg_match_viewer_get_state (good->viewer), ==, LRG_MATCH_VIEWER_PLAYING);
	g_assert_cmpint (frame_of (&world) - good->last, <, 60);
	finish (&world, 2.0);
	assert_saw_all (&world, good);
	world_clear (&world);
}

/* A viewer has no say, with its own ticket or with another's number */
static void
test_cannot_write (void)
{
	static const LrgRelayEvents   events = { NULL, NULL, NULL, NULL, NULL };
	World                         world;
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgDatagramSocket)  socket = NULL;
	g_autoptr(LrgRelayTicket)     ticket = NULL;
	g_autoptr(GInetSocketAddress) relay = NULL;
	LrgMatchBroadcast            *none;
	LrgRelayClient               *writer;
	Viewer                       *good;
	guint64                       dropped;
	guint8                        noise[200];
	guint                         i;

	world_init (&world, 2.0, 0.0);
	good = add_viewer (&world);
	ticket = make_ticket (&world, 7, LRG_RELAY_ROLE_VIEWER, 0);
	socket = lrg_virtual_internet_open (world.net, 0, "192.0.2.77", 0, &error);
	none = lrg_match_broadcast_new_with_socket (world.sessions[0], socket, RELAY_HOST, RELAY_PORT, ticket, world.key, &error);
	g_assert_null (none);
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET);
	g_clear_error (&error);

	relay = _lrg_relay_parse_address (RELAY_HOST, RELAY_PORT, &error);
	writer = _lrg_relay_client_new (socket, relay, ticket, &events, NULL);
	memset (noise, 7, sizeof noise);
	for (i = 0; i < 300; i++)
	{
		_lrg_relay_client_step (writer, clock_of (world.net) / 1000);
		_lrg_relay_client_pump (writer);
		/* a stream of its own, and into the one that is there */
		_lrg_relay_client_send_record (writer, G_MAXUINT32 / 4, i, 3, noise, sizeof noise);
		_lrg_relay_client_send_record (writer, (guint32) (g_get_real_time () / 1000), 40 + i, 0, noise, sizeof noise);
		_lrg_relay_client_send_data (writer, 0, noise, sizeof noise);
		run (&world, 1.0 / 60.0);
	}
	g_assert_cmpint (writer->state, ==, LRG_RELAY_STATE_IN);
	lrg_relay_server_get_counters (world.relay, NULL, NULL, NULL, NULL, &dropped);
	g_assert_cmpuint (dropped, >=, 800);
	run (&world, 2.0);
	finish (&world, 2.0);
	assert_saw_all (&world, good);
	_lrg_relay_client_free (writer);
	world_clear (&world);
}

/* With a delay nothing of a frame leaves the host before its time */
static void
test_delay (void)
{
	World   world;
	Viewer *viewer;
	guint64 bytes;
	guint   i;

	world_init (&world, 2.0, 3.0);
	viewer = add_viewer (&world);
	run (&world, 2.9);
	lrg_virtual_internet_get_traffic (world.net, HOST, NULL, &bytes, NULL, NULL);
	g_assert_cmpuint (bytes, <, 1500);
	g_assert_cmpint (viewer->first, ==, -1);
	for (i = 0; i < 600; i++)
	{
		run (&world, 1.0 / 60.0);
		if (viewer->last >= 0)
			g_assert_cmpint (frame_of (&world) - viewer->last, >=, 180);
	}
	g_assert_cmpint (frame_of (&world) - viewer->last, <, 180 + 60);
	finish (&world, 5.0);
	assert_saw_all (&world, viewer);
	world_clear (&world);
}

/* The relay is started anew: nobody misses a frame */
static void
test_relay_restarts (void)
{
	World   world;
	Viewer *viewer;
	Viewer *late;

	world_init (&world, 3.0, 0.0);
	viewer = add_viewer (&world);
	run (&world, 10.0);
	start_relay (&world);
	run (&world, 12.0);
	g_assert_cmpint (lrg_match_viewer_get_state (viewer->viewer), ==, LRG_MATCH_VIEWER_PLAYING);
	late = add_viewer (&world);
	run (&world, 4.0);
	finish (&world, 3.0);
	assert_saw_all (&world, viewer);
	assert_saw_all (&world, late);
	world_clear (&world);
}

/* The host leaves, and the other player sends the match on */
static void
test_other_host (void)
{
	World              world;
	Viewer            *viewer;

	world_init (&world, 3.0, 0.0);
	viewer = add_viewer (&world);
	run (&world, 8.0);
	g_clear_object (&world.broadcast);
	run (&world, 1.0);
	world.broadcast = make_broadcast (&world, 1, "198.51.100.2", 1, 3.0, 0.0);
	run (&world, 8.0);
	g_assert_cmpint (lrg_match_viewer_get_state (viewer->viewer), ==, LRG_MATCH_VIEWER_PLAYING);
	g_assert_cmpint (frame_of (&world) - viewer->last, <, 90);
	/* the second between the two is not seen */
	g_assert_cmpuint (viewer->jumps, ==, 1);
	finish (&world, 2.0);
	g_assert_cmpint (lrg_match_viewer_get_state (viewer->viewer), ==, LRG_MATCH_VIEWER_ENDED);
	g_assert_cmpuint (viewer->desyncs, ==, 0);
	world_clear (&world);
}

/* Another key opens nothing, and is told as such */
static void
test_keys (void)
{
	World              world;
	g_autoptr(GBytes)  other = g_bytes_new_static ("the key of another match", 24);
	g_autoptr(GBytes)  brief = g_bytes_new_static ("short", 5);
	g_autoptr(GError)  error = NULL;
	Viewer            *wrong;
	g_autoptr(LrgRelayTicket) viewer = NULL;
	g_autoptr(LrgRelayTicket) host = NULL;

	world_init (&world, 2.0, 0.0);
	wrong = add_viewer_with (&world, other, 0, N_PLAYERS);
	run (&world, 20.0);
	g_assert_error (wrong->error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_KEY);
	g_assert_cmpint (lrg_match_viewer_get_state (wrong->viewer), ==, LRG_MATCH_VIEWER_FAILED);
	g_assert_cmpint (wrong->first, ==, -1);

	viewer = make_ticket (&world, 1, LRG_RELAY_ROLE_VIEWER, 0);
	host = make_ticket (&world, 1, LRG_RELAY_ROLE_BROADCAST, 0);
	g_assert_null (lrg_match_viewer_new (wrong->scenario->simulation, "127.0.0.1", 1, viewer, brief, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_KEY);
	g_clear_error (&error);
	g_assert_null (lrg_match_viewer_new (wrong->scenario->simulation, "127.0.0.1", 1, host, other, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET);
	g_clear_error (&error);
	g_assert_null (lrg_match_broadcast_new (world.sessions[0], "127.0.0.1", 1, host, brief, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_KEY);
	world_clear (&world);
}

static void
test_other_game (void)
{
	World   world;
	Viewer *three;

	world_init (&world, 2.0, 0.0);
	three = add_viewer_with (&world, world.key, 0, 3);
	three->no_check = TRUE;
	run (&world, 3.0);
	g_assert_error (three->error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_INCOMPATIBLE);
	world_clear (&world);
}

/* A simulation that errs is found out by the next state, and put right */
static void
test_desync (void)
{
	World   world;
	Viewer *viewer;

	world_init (&world, 2.0, 0.0);
	viewer = add_viewer (&world);
	viewer->no_check = TRUE;
	viewer->scenario->arena->bug_at_tick = 200;
	run (&world, 8.0);
	g_assert_cmpuint (viewer->desyncs, ==, 1);
	viewer->no_check = FALSE;
	run (&world, 2.0);
	g_assert_cmpuint (viewer->desyncs, ==, 1);
	g_assert_cmpint (lrg_match_viewer_get_frames_behind (viewer->viewer), <, 60);
	g_assert_true (lrg_match_viewer_get_simulation (viewer->viewer) == viewer->scenario->simulation);
	world_clear (&world);
}

/* A host that means harm: right key, records of nonsense */
static void
test_nonsense (void)
{
	static const LrgRelayEvents events = { NULL, NULL, NULL, NULL, NULL };
	const guint                 rounds = 20;
	guint                       round;

	for (round = 0; round < rounds; round++)
	{
		World                         world;
		g_autoptr(GError)             error = NULL;
		g_autoptr(GRand)              random = g_rand_new_with_seed (round);
		g_autoptr(LrgDatagramSocket)  socket = NULL;
		g_autoptr(LrgRelayTicket)     ticket = NULL;
		g_autoptr(GInetSocketAddress) relay = NULL;
		EVP_CIPHER_CTX               *cipher = EVP_CIPHER_CTX_new ();
		LrgRelayClient               *host;
		guint8                        key[LRG_LINK_SECRET_SIZE];
		guint8                        salt[LRG_MATCH_SALT] = { 0 };
		guint                         i;

		world_init (&world, 2.0, 0.0);
		g_clear_object (&world.broadcast);
		add_viewer (&world)->no_check = TRUE;
		socket = lrg_virtual_internet_open (world.net, 0, "198.51.100.9", 0, &error);
		ticket = make_ticket (&world, 0, LRG_RELAY_ROLE_BROADCAST, 0);
		relay = _lrg_relay_parse_address (RELAY_HOST, RELAY_PORT, &error);
		host = _lrg_relay_client_new (socket, relay, ticket, &events, NULL);
		_lrg_match_stream_make_key (world.key, salt, 1, key);
		for (i = 0; i < 200; i++)
		{
			guint8  content[LRG_MATCH_MAX];
			guint8  sealed[LRG_RELAY_MAX_RECORD];
			guint8  header[5];
			gsize   size = (gsize) g_rand_int_range (random, 0, i % 3 == 0 ? 40 : (gint) sizeof content);
			LrgWire wire;
			gsize   b;

			_lrg_relay_client_step (host, clock_of (world.net) / 1000);
			_lrg_relay_client_pump (host);
			run (&world, 1.0 / 60.0);
			if (host->state != LRG_RELAY_STATE_IN)
			{
				i--;
				continue;
			}
			for (b = 0; b < sizeof content; b++)
				content[b] = (guint8) g_rand_int_range (random, 0, g_rand_boolean (random) ? 4 : 256);
			/* a head that is nearly right */
			_lrg_wire_init (&wire, content, sizeof content);
			_lrg_wire_put (&wire, (guint64) g_rand_int_range (random, 0, 5), 1);
			_lrg_wire_put (&wire, (guint64) g_rand_int_range (random, -1, 30), 8);
			_lrg_wire_put (&wire, (guint64) g_rand_int_range (random, 0, 4), 1);
			if (content[0] == LRG_MATCH_KEY)
			{
				_lrg_wire_put (&wire, (guint64) g_rand_int_range (random, 0, 3000), 4);
				_lrg_wire_put (&wire, g_rand_boolean (random) ? 0u : (guint64) g_rand_int_range (random, 0, 3000), 4);
				if (size > LRG_MATCH_KEY_HEAD && g_rand_boolean (random))
				{
					/* a whole one with the right hash */
					guint32 total = (guint32) (size - LRG_MATCH_KEY_HEAD);

					_lrg_link_put_le (content + 10, total, 4);
					_lrg_link_put_le (content + 14, 0, 4);
					_lrg_link_put_le (content + 18, lrg_state_hash_data (content + LRG_MATCH_KEY_HEAD, total, 0), 8);
				}
			}
			memcpy (sealed, salt, sizeof salt);
			_lrg_link_put_le (header, 1, 4);
			header[4] = i == 0 ? 3 : 0;
			_lrg_link_encrypt (cipher, key, i, header, sizeof header, content, size, sealed + LRG_MATCH_SALT);
			_lrg_relay_client_send_record (host, 1, i, header[4], sealed, size + LRG_MATCH_OVERHEAD);
		}
		_lrg_relay_client_free (host);
		EVP_CIPHER_CTX_free (cipher);
		world_clear (&world);
	}
}

static LrgRelayTicket *
make_brief_ticket (World        *world,
                   guint         number,
                   LrgRelayRole  role,
                   gint64        seconds)
{
	g_autoptr(GError) error = NULL;
	LrgRelayTicket   *ticket = lrg_relay_ticket_new (world->secret, "match", number, role, UNIX_TIME + seconds, 0, &error);

	g_assert_no_error (error);
	return ticket;
}

/* A match longer than the tickets for it */
static void
test_new_tickets (void)
{
	World                     world;
	Viewer                   *viewers[2];
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgRelayTicket) ticket = NULL;
	guint                     i;

	world_init (&world, 1.0, 0.0);
	ticket = make_brief_ticket (&world, 0, LRG_RELAY_ROLE_BROADCAST, 5);
	g_assert_true (lrg_match_broadcast_set_ticket (world.broadcast, ticket, &error));
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgRelayTicket) brief = make_brief_ticket (&world, i, LRG_RELAY_ROLE_VIEWER, 5);

		viewers[i] = add_viewer (&world);
		g_assert_true (lrg_match_viewer_set_ticket (viewers[i]->viewer, brief, &error));
		/* what is for something else is refused, and changes nothing */
		g_assert_false (lrg_match_viewer_set_ticket (viewers[i]->viewer, ticket, &error));
		g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET);
		g_clear_error (&error);
		g_assert_false (lrg_match_broadcast_set_ticket (world.broadcast, brief, &error));
		g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET);
		g_clear_error (&error);
	}
	run (&world, 3.0);
	/* in time: nobody notices */
	{
		g_autoptr(LrgRelayTicket) longer = make_brief_ticket (&world, 0, LRG_RELAY_ROLE_VIEWER, 3600);

		g_assert_true (lrg_match_viewer_set_ticket (viewers[0]->viewer, longer, &error));
	}
	run (&world, 5.0);
	/* too late: the relay had put them out */
	g_assert_false (lrg_match_broadcast_check (world.broadcast, &error));
	g_assert_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_EXPIRED);
	g_clear_error (&error);
	g_assert_cmpint (lrg_match_viewer_get_state (viewers[1]->viewer), ==, LRG_MATCH_VIEWER_FAILED);
	{
		g_autoptr(LrgRelayTicket) longer = make_brief_ticket (&world, 0, LRG_RELAY_ROLE_BROADCAST, 3600);
		g_autoptr(LrgRelayTicket) viewers_longer = make_brief_ticket (&world, 1, LRG_RELAY_ROLE_VIEWER, 3600);

		g_assert_true (lrg_match_broadcast_set_ticket (world.broadcast, longer, &error));
		g_assert_true (lrg_match_viewer_set_ticket (viewers[1]->viewer, viewers_longer, &error));
	}
	run (&world, 4.0);
	g_assert_true (lrg_match_broadcast_check (world.broadcast, &error));
	finish (&world, 3.0);
	for (i = 0; i < 2; i++)
	{
		g_assert_no_error (viewers[i]->error);
		g_assert_cmpint (lrg_match_viewer_get_state (viewers[i]->viewer), ==, LRG_MATCH_VIEWER_ENDED);
		g_assert_cmpint (viewers[i]->last, ==, world.end);
		g_assert_cmpuint (viewers[i]->desyncs, ==, 0);
	}
	world_clear (&world);
}

/* Without a relay a match goes on, takes no more and more memory, and its
 * end does not wait for ever */
static void
test_relay_gone (void)
{
	guint round;

	for (round = 0; round < 3; round++)
	{
		World             world;
		g_autoptr(GError) error = NULL;
		guint             most = 0;
		guint             i;

		world_init (&world, 1.0, round == 1 ? 2.0 : 0.0);
		run (&world, 5.0);
		if (round == 2)
		{
			/* it is there, and puts the broadcast out */
			g_autoptr(LrgRelayTicket) brief = make_brief_ticket (&world, 0, LRG_RELAY_ROLE_BROADCAST, 8);

			g_assert_true (lrg_match_broadcast_set_ticket (world.broadcast, brief, &error));
		}
		else
			g_clear_object (&world.relay);
		for (i = 0; i < 180; i++)
		{
			run (&world, 1.0);
			most = MAX (most, _lrg_match_broadcast_count_records (world.broadcast));
		}
		g_test_message ("%u records at most", most);
		g_assert_cmpuint (most, <, 1100);
		g_assert_false (lrg_match_broadcast_is_done (world.broadcast));
		lrg_match_broadcast_finish (world.broadcast);
		world.stopped = TRUE;
		world.end = 0;
		run (&world, 1.0);
		g_assert_cmpint (lrg_match_broadcast_is_done (world.broadcast), ==, round == 2);
		run (&world, 40.0);
		g_assert_true (lrg_match_broadcast_is_done (world.broadcast));
		g_assert_false (lrg_match_broadcast_check (world.broadcast, &error));
		g_assert_error (error, LRG_RELAY_ERROR, (round == 2 ? LRG_RELAY_ERROR_EXPIRED : LRG_RELAY_ERROR_UNREACHABLE));
		world_clear (&world);
	}
}

static void
on_start_at (guint32  stream,
             guint32  sequence,
             gpointer user_data)
{
	*(guint32 *) user_data = sequence;
}

/* What a host can do to the relay with the numbers and flags of its records */
static void
test_odd_streams (void)
{
	static const LrgRelayEvents events = { NULL, NULL, on_start_at, NULL, NULL };
	static const guint8         flags[] = {
		LRG_RELAY_RECORD_KEY_FIRST, LRG_RELAY_RECORD_KEY_LAST, LRG_RELAY_RECORD_KEY_FIRST,
		LRG_RELAY_RECORD_KEY_LAST, LRG_RELAY_RECORD_KEY_FIRST, LRG_RELAY_RECORD_KEY_LAST
	};
	static const guint            order[] = { 0, 1, 2, 4, 5, 3 };
	World                         world;
	g_autoptr(GError)             error = NULL;
	g_autoptr(GInetSocketAddress) relay = _lrg_relay_parse_address (RELAY_HOST, RELAY_PORT, &error);
	LrgDatagramSocket            *sockets[2];
	LrgRelayClient               *clients[2];
	guint32                       starts[2] = { G_MAXUINT32, G_MAXUINT32 };
	guint32                       next = 0;
	guint32                       stream = 1;
	guint                         i;
	guint                         k;

	world_init (&world, 1.0, 0.0);
	g_clear_object (&world.broadcast);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgRelayTicket) ticket = make_ticket (&world, 9, i == 0 ? LRG_RELAY_ROLE_BROADCAST : LRG_RELAY_ROLE_VIEWER, 0);

		sockets[i] = lrg_virtual_internet_open (world.net, 0, i == 0 ? "192.0.2.77" : "192.0.2.78", 0, &error);
		clients[i] = _lrg_relay_client_new (sockets[i], relay, ticket, &events, &starts[i]);
	}
	for (i = 0; i < 60; i++)
	{
		_lrg_relay_client_step (clients[0], clock_of (world.net) / 1000);
		_lrg_relay_client_pump (clients[0]);
		run (&world, 1.0 / 60.0);
	}
	g_assert_cmpint (clients[0]->state, ==, LRG_RELAY_STATE_IN);

	/* 1. A key that is whole only after the one that follows it: a viewer
	 * begins with the newest, and stays */
	for (i = 0; i < G_N_ELEMENTS (order); i++)
	{
		_lrg_relay_client_send_record (clients[0], stream, order[i], flags[order[i]], "record", 6);
		run (&world, 0.1);
	}
	for (i = 0; i < 120; i++)
	{
		for (k = 0; k < 2; k++)
		{
			_lrg_relay_client_step (clients[k], clock_of (world.net) / 1000);
			_lrg_relay_client_pump (clients[k]);
		}
		run (&world, 1.0 / 60.0);
	}
	g_assert_cmpuint (starts[1], ==, 4);
	g_assert_cmpint (clients[1]->state, ==, LRG_RELAY_STATE_IN);

	/* 2. Ends of keys that never began, without end and nearly empty: each is
	 * looked at once. Looked at anew each time, this takes minutes. */
	stream++;
	for (i = 0; i < 3000; i++)
	{
		for (k = 0; k < 50; k++)
			_lrg_relay_client_send_record (clients[0], stream, next++, LRG_RELAY_RECORD_KEY_LAST, "x", 1);
		_lrg_relay_client_step (clients[0], clock_of (world.net) / 1000);
		_lrg_relay_client_pump (clients[0]);
		lrg_virtual_internet_advance (world.net, 0.01);
		lrg_relay_server_step (world.relay, (gint64) (lrg_virtual_internet_get_time (world.net) * 1000.0), UNIX_TIME);
	}
	for (i = 0; i < 2; i++)
	{
		_lrg_relay_client_free (clients[i]);
		g_object_unref (sockets[i]);
	}
	world_clear (&world);
}

/* Over real sockets, with real time */
static void
test_sockets (void)
{
	World                        world;
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgUdpSocket)      socket = lrg_udp_socket_new ("127.0.0.1", 0, &error);
	g_autoptr(LrgRelayServer)    relay = NULL;
	g_autoptr(LrgMatchBroadcast) broadcast = NULL;
	g_autoptr(LrgMatchViewer)    viewer = NULL;
	g_autoptr(LrgRelayTicket)    tickets_host = NULL;
	g_autoptr(LrgRelayTicket)    tickets_viewer = NULL;
	Scenario                    *scenario = scenario_new (99, N_PLAYERS);
	guint16                      port;
	gint64                       end;

	g_assert_no_error (error);
	port = g_inet_socket_address_get_port (lrg_datagram_socket_get_local_address (LRG_DATAGRAM_SOCKET (socket)));
	world_init (&world, 2.0, 0.0);
	g_clear_object (&world.broadcast);
	relay = lrg_relay_server_new (LRG_DATAGRAM_SOCKET (socket), world.secret, &error);
	tickets_host = make_ticket (&world, 0, LRG_RELAY_ROLE_BROADCAST, 0);
	tickets_viewer = make_ticket (&world, 0, LRG_RELAY_ROLE_VIEWER, 0);
	broadcast = lrg_match_broadcast_new (world.sessions[0], "127.0.0.1", port, tickets_host, world.key, &error);
	g_assert_no_error (error);
	viewer = lrg_match_viewer_new (scenario->simulation, "127.0.0.1", port, tickets_viewer, world.key, &error);
	g_assert_no_error (error);
	run (&world, 1.0);
	end = g_get_monotonic_time () + 20 * G_USEC_PER_SEC;
	while (lrg_match_viewer_get_state (viewer) != LRG_MATCH_VIEWER_ENDED && g_get_monotonic_time () < end)
	{
		run (&world, 1.0 / 60.0);
		if (frame_of (&world) == 120)
		{
			world.stopped = TRUE;
			lrg_match_broadcast_finish (broadcast);
		}
		lrg_match_broadcast_update (broadcast);
		g_assert_true (lrg_match_broadcast_check (broadcast, &error));
		lrg_relay_server_step (relay, g_get_monotonic_time () / 1000, UNIX_TIME);
		lrg_match_viewer_advance (viewer, &error);
		g_assert_no_error (error);
		g_usleep (2000);
	}
	g_assert_cmpint (lrg_match_viewer_get_state (viewer), ==, LRG_MATCH_VIEWER_ENDED);
	g_assert_cmpuint (lrg_simulation_checksum (scenario->simulation), ==,
	                  truth_at (&world, lrg_match_viewer_get_frame (viewer)));
	g_clear_object (&viewer);
	scenario_free (scenario);
	world_clear (&world);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/fan-out/hundred", test_hundred);
	g_test_add_func ("/fan-out/loss", test_loss);
	g_test_add_func ("/fan-out/late", test_late);
	g_test_add_func ("/fan-out/others-gone", test_others_gone);
	g_test_add_func ("/fan-out/slow", test_slow);
	g_test_add_func ("/fan-out/cannot-write", test_cannot_write);
	g_test_add_func ("/fan-out/delay", test_delay);
	g_test_add_func ("/fan-out/relay-restarts", test_relay_restarts);
	g_test_add_func ("/fan-out/relay-gone", test_relay_gone);
	g_test_add_func ("/fan-out/new-tickets", test_new_tickets);
	g_test_add_func ("/fan-out/odd-streams", test_odd_streams);
	g_test_add_func ("/fan-out/other-host", test_other_host);
	g_test_add_func ("/fan-out/keys", test_keys);
	g_test_add_func ("/fan-out/other-game", test_other_game);
	g_test_add_func ("/fan-out/desync", test_desync);
	g_test_add_func ("/fan-out/nonsense", test_nonsense);
	g_test_add_func ("/fan-out/sockets", test_sockets);

	return g_test_run ();
}
