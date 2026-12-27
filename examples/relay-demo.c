/* relay-demo.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two players at home, each behind a router, a relay with a public address, and people
 * who watch. All of it is in this one program: the internet between them is simulated
 * (LrgVirtualInternet), everything else is what a game would use.
 *
 *   0 s   both knock at the relay; the match begins through it
 *         and goes on straight from house to house as soon as a way opens
 *   4 s   four viewers come, and see the match from its last key frame on
 *   8 s   Ada's router loses its line and comes back with another address
 *   16 s  the end; all six must have come to the same
 *
 * Keys: V one more viewer, R Ada's router starts again, S strict routers, that let
 * nothing through but by the relay, Space holds, Esc quits.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>

static const gchar *license_text =
	"relay-demo - libregnum relay example\n"
	"Copyright (C) 2026 Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published\n"
	"by the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define N_PLAYERS    (2u)
#define MOST_VIEWERS (12u)
#define STEP         (1.0 / 60.0)
#define SECOND       (60u)
#define RELAY_HOST   "203.0.113.1"
#define RELAY_PORT   (7790)
#define UNIX_TIME    (G_GINT64_CONSTANT (1800000000))
#define SEED         (20261227u)

static const gchar *const names[N_PLAYERS] = { "Ada", "Ben" };

/* ==========================================================================
 * The game: two dots that chase one another. What a tick changes is in one
 * LrgSimStateful, as the determinism contract asks.
 * ========================================================================== */

#define DEMO_TYPE_CHASE (demo_chase_get_type ())
G_DECLARE_FINAL_TYPE (DemoChase, demo_chase, DEMO, CHASE, GObject)

struct _DemoChase
{
	GObject parent_instance;
	gfloat  x[N_PLAYERS];
	gfloat  y[N_PLAYERS];
	guint32 touched;
};

static void
demo_chase_save (LrgSimStateful *stateful,
                 LrgStateBuffer *buffer)
{
	DemoChase *self = DEMO_CHASE (stateful);
	guint      p;

	for (p = 0; p < N_PLAYERS; p++)
	{
		lrg_state_buffer_write_float (buffer, self->x[p]);
		lrg_state_buffer_write_float (buffer, self->y[p]);
	}
	lrg_state_buffer_write_uint32 (buffer, self->touched);
}

static gboolean
demo_chase_load (LrgSimStateful  *stateful,
                 LrgStateBuffer  *buffer,
                 GError         **error)
{
	DemoChase *self = DEMO_CHASE (stateful);
	guint      p;

	for (p = 0; p < N_PLAYERS; p++)
	{
		self->x[p] = lrg_state_buffer_read_float (buffer);
		self->y[p] = lrg_state_buffer_read_float (buffer);
	}
	self->touched = lrg_state_buffer_read_uint32 (buffer);
	return lrg_state_buffer_check (buffer, error);
}

static void
demo_chase_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->save_state = demo_chase_save;
	iface->load_state = demo_chase_load;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (DemoChase, demo_chase, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, demo_chase_stateful_init))

static void
demo_chase_class_init (DemoChaseClass *klass)
{
	(void) klass;
}

static void
demo_chase_init (DemoChase *self)
{
	self->x[0] = -3.0f;
	self->x[1] = 3.0f;
}

static const gchar *const actions[] = { "x", "y", NULL };

static void
on_tick (LrgSimulation *simulation,
         guint64        tick,
         gdouble        step,
         DemoChase     *chase)
{
	gfloat x;
	gfloat y;
	guint  p;

	(void) tick;
	for (p = 0; p < N_PLAYERS; p++)
	{
		chase->x[p] = CLAMP (chase->x[p] + 6.0f * (gfloat) step * lrg_simulation_get_axis (simulation, p, "x"), -5.0f, 5.0f);
		chase->y[p] = CLAMP (chase->y[p] + 6.0f * (gfloat) step * lrg_simulation_get_axis (simulation, p, "y"), -3.0f, 3.0f);
	}
	x = chase->x[0] - chase->x[1];
	y = chase->y[0] - chase->y[1];
	if (x * x + y * y < 0.36f)
		chase->touched++;
}

static LrgSimulation *
new_game (DemoChase **out)
{
	LrgSimulation        *simulation = lrg_simulation_new (SEED);
	g_autoptr(DemoChase)  chase = g_object_new (DEMO_TYPE_CHASE, NULL);

	lrg_simulation_set_n_players (simulation, N_PLAYERS);
	lrg_simulation_set_actions (simulation, actions);
	lrg_simulation_add_object (simulation, G_OBJECT (chase));
	g_signal_connect_object (simulation, "tick", G_CALLBACK (on_tick), chase, 0);
	*out = chase;
	return simulation;
}

/* What a player does with the stick */
static LrgInputSnapshot *
play (guint  player,
      gint64 frame)
{
	LrgInputSnapshot *input = lrg_input_snapshot_new ();
	const gdouble     t = (gdouble) frame * STEP * (player == 0 ? 1.3 : 1.7) + (gdouble) player;

	lrg_input_snapshot_set_axis (input, 0, (gfloat) sin (t));
	lrg_input_snapshot_set_axis (input, 1, (gfloat) cos (1.4 * t));
	return input;
}

/* ==========================================================================
 * The world
 * ========================================================================== */

typedef struct
{
	guint               router;
	LrgSimulation      *simulation;
	DemoChase          *chase;
	LrgUdpTransport    *transport;
	LrgNatTraversal    *traversal;
	LrgRollbackSession *session;
	gint64              frames;       /* played */
	guint               stalls;
} Player;

typedef struct
{
	LrgSimulation  *simulation;
	DemoChase      *chase;
	LrgMatchViewer *viewer;
} Watcher;

typedef struct
{
	LrgVirtualInternet *net;
	LrgRelayServer     *relay;
	GBytes             *secret;       /* of the lobby and the relay */
	GBytes             *match_key;    /* of the players */
	GBytes             *view_key;     /* of those who watch */
	Player              players[N_PLAYERS];
	LrgMatchBroadcast  *broadcast;
	Watcher             watchers[MOST_VIEWERS];
	guint               n_watchers;
	guint               addresses;    /* that Ada's router has had */
	guint               desyncs;
	gint64              last;         /* the match ends before this frame; -1: not yet */
	gchar              *says;
} World;

static gint64
clock_of (gpointer net)
{
	return (gint64) (lrg_virtual_internet_get_time (net) * 1e6 + 0.5) + 5000000;
}

static void
say (World       *world,
     const gchar *what)
{
	g_free (world->says);
	world->says = g_strdup (what);
}

static void
on_path (LrgNatTraversal *traversal,
         guint            peer,
         LrgPeerPath      path,
         World           *world)
{
	(void) traversal;
	if (peer != 1)
		return;
	say (world, path == LRG_PEER_PATH_DIRECT ? "A direct way is open: the relay carries nothing more of the match"
	                                         : path == LRG_PEER_PATH_RELAY ? "The match goes through the relay" : "No way to Ben");
}

static void
on_desync (LrgRollbackSession *session,
           gint64              frame,
           guint               peer,
           guint64             local,
           guint64             remote,
           World              *world)
{
	(void) session;
	(void) frame;
	(void) peer;
	(void) local;
	(void) remote;
	world->desyncs++;
}

/* The lobby's part: who may do what, for an hour */
static LrgRelayTicket *
make_ticket (World        *world,
             guint         member,
             LrgRelayRole  role)
{
	g_autoptr(GError) error = NULL;
	LrgRelayTicket   *ticket = lrg_relay_ticket_new (world->secret, "demo", member, role, UNIX_TIME + 3600, 0, &error);

	g_assert_no_error (error);
	return ticket;
}

static void
player_init (World         *world,
             guint          number,
             LrgRouterRule  rule)
{
	Player                      *self = &world->players[number];
	g_autofree gchar            *line = g_strdup_printf ("198.51.100.%u", number + 1);
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgDatagramSocket) socket = NULL;
	g_autoptr(LrgRelayTicket)    ticket = make_ticket (world, number, LRG_RELAY_ROLE_PLAYER | (number == 0 ? LRG_RELAY_ROLE_BROADCAST : 0));

	self->router = lrg_virtual_internet_add_router (world->net, 0, line, rule, LRG_ROUTER_RULE_PORT);
	socket = lrg_virtual_internet_open (world->net, self->router, "192.168.1.20", 0, &error);
	g_assert_no_error (error);
	self->transport = lrg_udp_transport_new_with_socket (socket);
	lrg_udp_transport_set_key (self->transport, number, world->match_key, &error);
	g_assert_no_error (error);
	self->traversal = lrg_nat_traversal_new (self->transport, RELAY_HOST, RELAY_PORT, ticket, &error);
	g_assert_no_error (error);
	lrg_nat_traversal_set_time_func (self->traversal, clock_of, g_object_ref (world->net), g_object_unref);
	if (number == 0)
		g_signal_connect (self->traversal, "peer-path", G_CALLBACK (on_path), world);

	self->simulation = new_game (&self->chase);
	self->session = lrg_rollback_session_new (self->simulation, LRG_ROLLBACK_TRANSPORT (self->transport), number);
	lrg_rollback_session_set_input_delay (self->session, 2);
	lrg_rollback_session_set_time_func (self->session, clock_of, g_object_ref (world->net), g_object_unref);
	g_signal_connect (self->session, "desync", G_CALLBACK (on_desync), world);
}

static void
world_init (World    *world,
            gboolean  strict)
{
	const LrgRouterRule          rule = strict ? LRG_ROUTER_RULE_PORT : LRG_ROUTER_RULE_ANY;
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgDatagramSocket) line = NULL;
	g_autoptr(LrgDatagramSocket) socket = NULL;
	g_autoptr(LrgRelayTicket)    ticket = NULL;
	guint                        i;

	memset (world, 0, sizeof *world);
	world->last = -1;
	world->net = lrg_virtual_internet_new (SEED);
	lrg_virtual_internet_set_latency (world->net, 0.02, 0.01);
	lrg_virtual_internet_set_loss (world->net, 0.03);
	world->secret = lrg_udp_transport_generate_key ();
	world->match_key = lrg_udp_transport_generate_key ();
	world->view_key = lrg_udp_transport_generate_key ();
	line = lrg_virtual_internet_open (world->net, 0, RELAY_HOST, RELAY_PORT, &error);
	g_assert_no_error (error);
	world->relay = lrg_relay_server_new (line, world->secret, &error);
	g_assert_no_error (error);
	say (world, "Both knock at the relay");
	for (i = 0; i < N_PLAYERS; i++)
		player_init (world, i, rule);

	/* Ada sends the match once, however many watch */
	socket = lrg_virtual_internet_open (world->net, world->players[0].router, "192.168.1.20", 0, &error);
	g_assert_no_error (error);
	ticket = make_ticket (world, 0, LRG_RELAY_ROLE_BROADCAST);
	world->broadcast = lrg_match_broadcast_new_with_socket (world->players[0].session, socket, RELAY_HOST, RELAY_PORT, ticket, world->view_key, &error);
	g_assert_no_error (error);
	g_object_set (world->broadcast, "key-interval", 2.0, NULL);
	lrg_match_broadcast_set_time_func (world->broadcast, clock_of, g_object_ref (world->net), g_object_unref);
}

static void
world_clear (World *world)
{
	guint i;

	for (i = 0; i < world->n_watchers; i++)
	{
		g_clear_object (&world->watchers[i].viewer);
		g_clear_object (&world->watchers[i].simulation);
	}
	g_clear_object (&world->broadcast);
	for (i = 0; i < N_PLAYERS; i++)
	{
		g_clear_object (&world->players[i].session);
		g_clear_object (&world->players[i].traversal);
		g_clear_object (&world->players[i].transport);
		g_clear_object (&world->players[i].simulation);
	}
	g_clear_object (&world->relay);
	g_clear_object (&world->net);
	g_clear_pointer (&world->secret, g_bytes_unref);
	g_clear_pointer (&world->match_key, g_bytes_unref);
	g_clear_pointer (&world->view_key, g_bytes_unref);
	g_clear_pointer (&world->says, g_free);
}

static void
add_viewer (World *world)
{
	g_autofree gchar            *address = g_strdup_printf ("192.0.2.%u", world->n_watchers + 1);
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgDatagramSocket) socket = NULL;
	g_autoptr(LrgRelayTicket)    ticket = NULL;
	Watcher                     *self;

	if (world->n_watchers == MOST_VIEWERS)
		return;
	self = &world->watchers[world->n_watchers];
	socket = lrg_virtual_internet_open (world->net, 0, address, 0, &error);
	g_assert_no_error (error);
	ticket = make_ticket (world, world->n_watchers, LRG_RELAY_ROLE_VIEWER);
	self->simulation = new_game (&self->chase);
	self->viewer = lrg_match_viewer_new_with_socket (self->simulation, socket, RELAY_HOST, RELAY_PORT, ticket, world->view_key, &error);
	g_assert_no_error (error);
	lrg_match_viewer_set_time_func (self->viewer, clock_of, g_object_ref (world->net), g_object_unref);
	world->n_watchers++;
}

static void
restart_router (World *world)
{
	g_autofree gchar *address = g_strdup_printf ("198.51.100.%u", 100 + world->addresses++ % 100);

	(void) lrg_virtual_internet_restart_router (world->net, world->players[0].router, address);
	say (world, "Ada's router lost its line and has another address");
}

static void
world_step (World *world)
{
	gdouble now;
	guint   i;

	for (i = 0; i < N_PLAYERS; i++)
	{
		Player *self = &world->players[i];

		lrg_nat_traversal_update (self->traversal);
		if (world->last >= 0 && self->frames >= world->last)
			(void) lrg_rollback_session_poll (self->session, NULL);
		else
		{
			g_autoptr(LrgInputSnapshot) input = play (i, lrg_rollback_session_get_current_frame (self->session));
			g_autoptr(GError)           error = NULL;
			const gint64                before = lrg_rollback_session_get_current_frame (self->session);

			(void) lrg_rollback_session_advance_frame (self->session, input, &error);
			if (error != NULL)
				g_error ("relay-demo: %s", error->message);
			self->frames = lrg_rollback_session_get_current_frame (self->session);
			if (self->frames == before && before > 0)
				self->stalls++;
		}
	}
	lrg_match_broadcast_update (world->broadcast);
	for (i = 0; i < world->n_watchers; i++)
		(void) lrg_match_viewer_advance (world->watchers[i].viewer, NULL);
	lrg_virtual_internet_advance (world->net, STEP);
	now = lrg_virtual_internet_get_time (world->net);
	lrg_relay_server_step (world->relay, (gint64) (now * 1000.0 + 0.5), UNIX_TIME + (gint64) now);
}

/* What happens by itself */
static void
follow_script (World *world,
               guint  frame)
{
	guint i;

	if (frame == 4 * SECOND)
	{
		for (i = 0; i < 4; i++)
			add_viewer (world);
		say (world, "Four viewers came: Ada sends no more than for one");
	}
	if (frame == 8 * SECOND)
		restart_router (world);
}

/* ==========================================================================
 * Without a window
 * ========================================================================== */

static gboolean
check (gboolean     ok,
       const gchar *what)
{
	g_print ("%-7s %s\n", ok ? "ok" : "NOT OK", what);
	return ok;
}

static gboolean
try_match (gboolean strict)
{
	World             world;
	g_autofree gchar *line = NULL;
	guint64           carried[3] = { 0, 0, 0 };
	guint64           sum;
	gboolean          ok = TRUE;
	gboolean          same = TRUE;
	gboolean          seen = TRUE;
	LrgPeerPath       paths[2] = { LRG_PEER_PATH_NONE, LRG_PEER_PATH_NONE };
	guint             frame;
	guint             i;

	world_init (&world, strict);
	for (frame = 0; frame < 16 * SECOND; frame++)
	{
		follow_script (&world, frame);
		if (frame == 4 * SECOND || frame == 7 * SECOND)
			lrg_relay_server_get_counters (world.relay, &carried[frame == 4 * SECOND ? 0 : 1], NULL, NULL, NULL, NULL);
		if (frame == 7 * SECOND)
			paths[0] = lrg_nat_traversal_get_peer_path (world.players[0].traversal, 1);
		world_step (&world);
	}
	paths[1] = lrg_nat_traversal_get_peer_path (world.players[0].traversal, 1);
	/* both play to the same frame, and all see the end */
	world.last = MAX (world.players[0].frames, world.players[1].frames);
	for (frame = 0; frame < 4 * SECOND; frame++)
	{
		world_step (&world);
		if (world.players[0].frames >= world.last)
			lrg_match_broadcast_finish (world.broadcast);
	}
	sum = lrg_simulation_checksum (world.players[0].simulation);
	same = lrg_simulation_checksum (world.players[1].simulation) == sum && world.desyncs == 0;
	for (i = 0; i < world.n_watchers; i++)
		seen = seen && lrg_match_viewer_get_state (world.watchers[i].viewer) == LRG_MATCH_VIEWER_ENDED &&
		       lrg_simulation_checksum (world.watchers[i].simulation) == sum;
	g_print ("%s routers:\n", strict ? "strict" : "ordinary");
	if (strict)
	{
		ok = check (paths[0] == LRG_PEER_PATH_RELAY && paths[1] == LRG_PEER_PATH_RELAY, "the relay carries the match") && ok;
		ok = check (carried[1] > carried[0] + 200, "all of it") && ok;
	}
	else
	{
		ok = check (paths[0] == LRG_PEER_PATH_DIRECT, "a direct way is open") && ok;
		ok = check (paths[1] == LRG_PEER_PATH_DIRECT, "and again after the router had another address") && ok;
		ok = check (carried[1] - carried[0] < 20, "the relay carries nothing more") && ok;
	}
	line = g_strdup_printf ("%" G_GINT64_FORMAT " frames, the same for both players", world.last);
	ok = check (same, line) && ok;
	ok = check (seen && world.n_watchers == 4, "and for all who watched, to the end") && ok;
	world_clear (&world);
	return ok;
}

static gint
self_test (void)
{
	const gboolean ordinary = try_match (FALSE);
	const gboolean strict = try_match (TRUE);

	return ordinary && strict ? 0 : 1;
}

/* ==========================================================================
 * With one
 * ========================================================================== */

#define GROUND ((Color) { 17, 20, 28, 255 })
#define PANEL  ((Color) { 27, 32, 44, 255 })
#define INK    ((Color) { 232, 236, 244, 255 })
#define FAINT  ((Color) { 138, 148, 168, 255 })
#define ADA    ((Color) { 255, 159, 90, 255 })
#define BEN    ((Color) { 98, 180, 255, 255 })
#define OPEN   ((Color) { 116, 214, 142, 255 })
#define DETOUR ((Color) { 240, 200, 90, 255 })

static void
draw_board (Font         font,
            Rectangle    box,
            const gchar *title,
            const gchar *below,
            DemoChase   *chase,
            gboolean     lit)
{
	const gfloat unit = box.width / 11.0f;
	guint        p;

	DrawRectangleRounded (box, 0.06f, 8, PANEL);
	DrawRectangleRoundedLinesEx (box, 0.06f, 8, 2.0f, lit ? FAINT : (Color) { 60, 68, 86, 255 });
	DrawTextEx (font, title, (Vector2) { box.x + 4.0f, box.y - 38.0f }, 30, 1, INK);
	DrawTextEx (font, below, (Vector2) { box.x + 4.0f, box.y + box.height + 10.0f }, 20, 1, FAINT);
	if (!lit)
		return;
	for (p = 0; p < N_PLAYERS; p++)
		DrawCircleV ((Vector2) { box.x + 0.5f * box.width + unit * chase->x[p], box.y + 0.5f * box.height + unit * chase->y[p] },
		             0.3f * unit, p == 0 ? ADA : BEN);
}

/* A line that runs in the direction of what is sent */
static void
draw_flow (Vector2 from,
           Vector2 to,
           Color   colour,
           guint   frame,
           gfloat  thick)
{
	const gfloat x = to.x - from.x;
	const gfloat y = to.y - from.y;
	const gfloat length = sqrtf (x * x + y * y);
	gfloat       at;

	DrawLineEx (from, to, thick, Fade (colour, 0.3f));
	for (at = fmodf ((gfloat) frame * 3.0f, 44.0f); at < length; at += 44.0f)
		DrawCircleV ((Vector2) { from.x + x * at / length, from.y + y * at / length }, thick + 1.5f, colour);
}

static void
draw_text_mid (Font         font,
               const gchar *text,
               gfloat       x,
               gfloat       y,
               gfloat       size,
               Color        colour)
{
	const Vector2 wide = MeasureTextEx (font, text, size, 1);

	DrawTextEx (font, text, (Vector2) { x - 0.5f * wide.x, y }, size, 1, colour);
}

static void
draw_world (Font   font,
            World *world,
            guint  frame)
{
	const Vector2     relay = { 960, 300 };
	const Vector2     homes[2] = { { 590, 420 }, { 1330, 420 } };
	const LrgPeerPath path = lrg_nat_traversal_get_peer_path (world->players[0].traversal, 1);
	const gdouble     ping = lrg_nat_traversal_get_peer_ping (world->players[0].traversal, 1);
	guint64           carried = 0;
	guint64           copied = 0;
	guint64           repaired = 0;
	guint             i;

	ClearBackground (GROUND);
	DrawTextEx (font, "Two players at home, and a relay", (Vector2) { 60, 36 }, 50, 2, INK);
	DrawTextEx (font, TextFormat ("%.1f s     %s", lrg_virtual_internet_get_time (world->net), world->says), (Vector2) { 60, 100 }, 28, 1, DETOUR);

	/* the ways */
	if (path == LRG_PEER_PATH_DIRECT)
	{
		draw_flow (homes[0], homes[1], OPEN, frame, 4.0f);
		draw_flow ((Vector2) { homes[1].x, homes[1].y + 14.0f }, (Vector2) { homes[0].x, homes[0].y + 14.0f }, OPEN, frame, 4.0f);
		draw_text_mid (font, ping >= 0.0 ? TextFormat ("straight, %.0f ms there and back", 1000.0 * ping) : "straight", 1130, 380, 26, OPEN);
	}
	else if (path == LRG_PEER_PATH_RELAY)
		for (i = 0; i < 2; i++)
			draw_flow (homes[i], relay, DETOUR, frame, 4.0f);
	else
		draw_text_mid (font, "looking for a way", 960, 450, 26, FAINT);
	if (world->n_watchers > 0)
		draw_flow ((Vector2) { homes[0].x, homes[0].y - 24.0f }, (Vector2) { relay.x - 40.0f, relay.y - 14.0f }, ADA, frame, 2.0f);
	for (i = 0; i < world->n_watchers; i++)
	{
		const Vector2 at = { 210.0f + 136.0f * (gfloat) i, 760 };
		const gboolean plays = lrg_match_viewer_get_state (world->watchers[i].viewer) == LRG_MATCH_VIEWER_PLAYING;

		draw_flow (relay, at, plays ? ADA : FAINT, frame, 1.5f);
	}
	DrawCircleV (relay, 58, PANEL);
	DrawCircleLinesV (relay, 58, INK);
	draw_text_mid (font, "relay", relay.x, relay.y - 14.0f, 28, INK);
	lrg_relay_server_get_counters (world->relay, &carried, &copied, &repaired, NULL, NULL);
	draw_text_mid (font, TextFormat ("carried %u for the players     copied %u to viewers, %u of them again",
	                                 (guint) carried, (guint) copied, (guint) repaired), relay.x, 180, 24, FAINT);

	for (i = 0; i < N_PLAYERS; i++)
	{
		const Player     *player = &world->players[i];
		g_autofree gchar *address = lrg_nat_traversal_get_public_address (player->traversal);

		DrawRectangleRounded ((Rectangle) { homes[i].x - 26, homes[i].y - 34, 52, 74 }, 0.3f, 6, i == 0 ? ADA : BEN);
		draw_text_mid (font, "router", homes[i].x, homes[i].y + 48.0f, 22, FAINT);
		draw_board (font, (Rectangle) { i == 0 ? 60.0f : 1420.0f, 270, 440, 300 }, names[i],
		            TextFormat ("%s     frame %d", address != NULL ? address : "not seen yet", (gint) player->frames), player->chase, player->frames > 0);
	}
	for (i = 0; i < world->n_watchers; i++)
	{
		const Watcher *self = &world->watchers[i];
		const gint64   at = lrg_match_viewer_get_frame (self->viewer);

		draw_board (font, (Rectangle) { 150.0f + 136.0f * (gfloat) i, 800, 122, 84 }, "",
		            at >= 0 ? TextFormat ("%d", (gint) at) : "waits", self->chase, at >= 0);
	}
	if (world->n_watchers > 0)
		DrawTextEx (font, "They watch, some hundred milliseconds later, and cannot say anything", (Vector2) { 150, 930 }, 26, 1, INK);
	DrawTextEx (font, "V one more viewer    R Ada's router starts again    S ordinary or strict routers    Space hold    Esc quit",
	            (Vector2) { 60, 1030 }, 24, 1, FAINT);
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(GrlWindow)      window = NULL;
	g_autofree gchar         *opt_screenshot = NULL;
	gint                      opt_frames = 420;
	gboolean                  opt_strict = FALSE;
	gboolean                  opt_self_test = FALSE;
	gboolean                  opt_license = FALSE;
	RenderTexture2D           canvas;
	Font                      font;
	World                     world;
	gboolean                  held = FALSE;
	guint                     frame = 0;
	guint                     drawn = 0;
	GOptionEntry entries[] = {
		{ "strict", 0, 0, G_OPTION_ARG_NONE, &opt_strict, "Routers that let nothing through but by the relay", NULL },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot, "Save a PNG after --frames frames and exit", "FILE" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 420)", "N" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Play it without a window and check that all saw the same", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- players behind routers, a relay and viewers");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  relay-demo\n"
		"  relay-demo --strict\n"
		"  relay-demo --frames 420 --screenshot relay.png\n"
		"  relay-demo --self-test\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("%s\n", error->message);
		return 1;
	}
	if (opt_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (opt_self_test)
		return self_test ();

	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (1920, 1080, "libregnum - two players and a relay");
	grl_window_set_target_fps (window, 60);
	canvas = LoadRenderTexture (1920, 1080);
	font = GetFontDefault ();
	world_init (&world, opt_strict);
	while (!grl_window_should_close (window))
	{
		if (IsKeyPressed (KEY_V))
			add_viewer (&world);
		if (IsKeyPressed (KEY_R))
			restart_router (&world);
		if (IsKeyPressed (KEY_SPACE))
			held = !held;
		if (IsKeyPressed (KEY_S))
		{
			opt_strict = !opt_strict;
			world_clear (&world);
			world_init (&world, opt_strict);
			frame = 0;
		}
		if (!held)
		{
			follow_script (&world, frame++);
			world_step (&world);
		}
		grl_window_begin_drawing (window);
		BeginTextureMode (canvas);
		draw_world (font, &world, frame);
		EndTextureMode ();
		DrawTexturePro (canvas.texture, (Rectangle) { 0, 0, 1920, -1080 },
		                (Rectangle) { 0, 0, (gfloat) GetScreenWidth (), (gfloat) GetScreenHeight () }, (Vector2) { 0, 0 }, 0.0f, WHITE);
		grl_window_end_drawing (window);
		if (opt_screenshot != NULL && (gint) ++drawn >= opt_frames)
		{
			Image image = LoadImageFromTexture (canvas.texture);

			ImageFlipVertical (&image);
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("relay-demo: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			break;
		}
	}
	world_clear (&world);
	UnloadRenderTexture (canvas);
	return 0;
}
