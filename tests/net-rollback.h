/* net-rollback.h - plays anything that is LrgSimStateful over a bad network
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Three players over a simulated network that delays, loses and doubles
 * packets, the third often coming later. All have to come to the same, and
 * to what a run comes to that never went back, with the same inputs.
 *
 * A test whose players also have pedals and the like defines ROLLBACK_FEEL
 * (held, input) before: it fills the LrgInputSnapshot from the buttons held,
 * which stay its first ones, so that it is never empty.
 */

#pragma once

#include <libregnum.h>

#define ROLLBACK_PLAYERS  (3u)
#define ROLLBACK_INTERVAL (5)
#define ROLLBACK_MOST     (2000)
#ifndef ROLLBACK_FEEL
#define ROLLBACK_FEEL(held, input) lrg_input_snapshot_set_down_mask ((input), (held))
#endif

typedef struct
{
	/* adds its objects to @simulation; what it returns goes to the others */
	gpointer (*make)  (LrgSimulation *simulation,
	                   guint64        seed);
	/* one step, by lrg_simulation_get_down_mask () of the players */
	void     (*tick)  (gpointer       game,
	                   LrgSimulation *simulation,
	                   gdouble        step);
	void     (*clear) (gpointer       game);
	guint      n_buttons;
} RollbackGame;

typedef struct
{
	const RollbackGame *rules;
	LrgSimulation      *simulation;
	gpointer            game;
	LrgRollbackSession *session;
	guint32             used[ROLLBACK_MOST][ROLLBACK_PLAYERS];   /* the last time each frame was played */
	guint64             sums[ROLLBACK_MOST / ROLLBACK_INTERVAL];
	gboolean            known[ROLLBACK_MOST / ROLLBACK_INTERVAL];
	guint               desyncs;
} RollbackPeer;

static const gchar *const rollback_actions[] = { "a", "b", "c", "d", "e", "f", "g", "h", NULL };

static gint64
rollback_clock (gpointer data)
{
	return (gint64) (lrg_loopback_network_get_time (data) * 1e6) + 5000000;
}

static void
rollback_on_desync (LrgRollbackSession *session,
                    gint64              frame,
                    guint               peer,
                    guint64             local,
                    guint64             remote,
                    RollbackPeer       *self)
{
	self->desyncs++;
}

static void
rollback_on_tick (LrgSimulation *simulation,
                  guint64        tick,
                  gdouble        step,
                  RollbackPeer  *self)
{
	guint p;

	if (tick < ROLLBACK_MOST)
		for (p = 0; p < ROLLBACK_PLAYERS; p++)
			self->used[tick][p] = (guint32) lrg_input_snapshot_get_down_mask (lrg_simulation_get_input (simulation, p));
	self->rules->tick (self->game, simulation, step);
}

static void
rollback_begin (RollbackPeer       *self,
                const RollbackGame *rules,
                guint64             seed)
{
	self->rules = rules;
	self->simulation = lrg_simulation_new (seed);
	lrg_simulation_set_n_players (self->simulation, ROLLBACK_PLAYERS);
	lrg_simulation_set_actions (self->simulation, rollback_actions);
	lrg_simulation_set_fixed_step (self->simulation, 1.0 / 60.0);
	self->game = rules->make (self->simulation, seed);
	g_signal_connect (self->simulation, "tick", G_CALLBACK (rollback_on_tick), self);
}

static void
rollback_end (RollbackPeer *self)
{
	g_clear_object (&self->session);
	if (self->simulation != NULL)
		g_signal_handlers_disconnect_by_data (self->simulation, self);
	if (self->game != NULL)
		self->rules->clear (self->game);
	g_clear_object (&self->simulation);
	g_free (self);
}

static void
rollback_connect (RollbackPeer       *self,
                  LrgLoopbackNetwork *network)
{
	lrg_rollback_session_set_time_func (self->session, rollback_clock, g_object_ref (network), g_object_unref);
	lrg_rollback_session_set_checksum_interval (self->session, ROLLBACK_INTERVAL);
	g_signal_connect (self->session, "desync", G_CALLBACK (rollback_on_desync), self);
}

/* Plays @n_ticks; every third seed the third player comes later */
static void
rollback_check (const RollbackGame *rules,
                guint64             seed,
                guint               n_ticks)
{
	g_autoptr(LrgLoopbackNetwork) network = lrg_loopback_network_new (seed);
	g_autoptr(GRand)              random = g_rand_new_with_seed ((guint32) seed);
	const guint                   joins = seed % 3 == 0 ? 90 : 0;
	guint32                       held[ROLLBACK_PLAYERS] = { 0 };
	RollbackPeer                 *peers[ROLLBACK_PLAYERS] = { NULL };
	RollbackPeer                 *alone;
	guint                         compared = 0;
	guint                         rolled = 0;
	gint64                        until;
	gint64                        f;
	guint                         t;
	guint                         p;

	g_assert_cmpuint (n_ticks, <=, ROLLBACK_MOST - 100);
	lrg_loopback_network_set_latency (network, 0.03 + 0.01 * (gdouble) (seed % 4), 0.02);
	lrg_loopback_network_set_loss (network, 0.02 * (gdouble) (seed % 8), 0.02);
	for (t = 0; t < n_ticks; t++)
	{
		for (p = 0; p < ROLLBACK_PLAYERS; p++)
		{
			g_autoptr(LrgInputSnapshot) input = lrg_input_snapshot_new ();
			g_autoptr(GError)           error = NULL;
			RollbackPeer               *self = peers[p];

			if (self == NULL && (p < 2 || t >= joins))
			{
				g_autoptr(LrgLoopbackTransport) end = lrg_loopback_network_create_endpoint (network, p);

				self = peers[p] = g_new0 (RollbackPeer, 1);
				rollback_begin (self, rules, seed);
				if (t == 0)
				{
					self->session = lrg_rollback_session_new (self->simulation, LRG_ROLLBACK_TRANSPORT (end), p);
					lrg_rollback_session_set_input_delay (self->session, 2);
					if (joins > 0)
						lrg_rollback_session_set_player_vacant (self->session, 2, TRUE);
				}
				else
					self->session = lrg_rollback_session_new_joiner (self->simulation, LRG_ROLLBACK_TRANSPORT (end), p, 0);
				rollback_connect (self, network);
			}
			if (g_rand_int_range (random, 0, 12) == 0)
				held[p] ^= 1u << g_rand_int_range (random, 0, (gint) rules->n_buttons);
			if (self == NULL)
				continue;
			ROLLBACK_FEEL (held[p], input);
			lrg_rollback_session_advance_frame (self->session, input, &error);
			g_assert_no_error (error);
			until = lrg_rollback_session_get_confirmed_frame (self->session) + 1;
			for (f = until - until % ROLLBACK_INTERVAL; f > 0 && f > until - 60; f -= ROLLBACK_INTERVAL)
				if (!self->known[f / ROLLBACK_INTERVAL] &&
				    lrg_rollback_session_lookup_checksum (self->session, f, &self->sums[f / ROLLBACK_INTERVAL]))
					self->known[f / ROLLBACK_INTERVAL] = TRUE;
		}
		lrg_loopback_network_advance (network, 1.0 / 60.0);
	}

	/* once more, without a network, by what the first one played last */
	alone = g_new0 (RollbackPeer, 1);
	rollback_begin (alone, rules, seed);
	until = lrg_rollback_session_get_confirmed_frame (peers[0]->session) + 1;
	g_assert_cmpint (until, >, (gint64) n_ticks / 2);
	for (f = 0; f < until; f++)
	{
		LrgInputSnapshot *inputs[ROLLBACK_PLAYERS];
		guint64           sum;

		if (f > 0 && f % ROLLBACK_INTERVAL == 0)
		{
			sum = lrg_simulation_checksum (alone->simulation);
			for (p = 0; p < ROLLBACK_PLAYERS; p++)
				if (peers[p]->known[f / ROLLBACK_INTERVAL])
				{
					if (peers[p]->sums[f / ROLLBACK_INTERVAL] != sum)
						g_error ("seed %" G_GUINT64_FORMAT ": player %u has something else before frame %" G_GINT64_FORMAT, seed, p, f);
					compared++;
				}
		}
		for (p = 0; p < ROLLBACK_PLAYERS; p++)
		{
			inputs[p] = lrg_input_snapshot_new ();
			/* one who was not there yet held nothing at all */
			if (peers[0]->used[f][p] != 0)
				ROLLBACK_FEEL (peers[0]->used[f][p], inputs[p]);
		}
		lrg_simulation_step (alone->simulation, inputs, ROLLBACK_PLAYERS);
		for (p = 0; p < ROLLBACK_PLAYERS; p++)
			lrg_input_snapshot_free (inputs[p]);
	}
	for (p = 0; p < ROLLBACK_PLAYERS; p++)
	{
		g_assert_cmpuint (peers[p]->desyncs, ==, 0);
		rolled += lrg_rollback_session_get_rollback_count (peers[p]->session);
		rollback_end (peers[p]);
	}
	rollback_end (alone);
	/* it was put to the test */
	g_assert_cmpuint (compared, >, n_ticks / ROLLBACK_INTERVAL);
	g_assert_cmpuint (rolled, >, 0);
}
