/* test-vehicle-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A server with cars and players over a bad network: what a player sees of others, that the
 * own car is where the server has it, and that nobody can break or cheat it with bytes.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define CARS    (3u)
#define CLIENTS (3u)
#define TRACE   (4000u)

static const gchar car[] =
	"name: Test car\n"
	"mass: 1200\n"
	"center: [0.0, 0.5, 0]\n"
	"gearbox: {kind: automatic}\n"
	"axles:\n"
	"  - {along: 1.3, driven: true, steer: 0.6}\n"
	"  - {along: -1.3, driven: true, hand_brake: 900}\n";

#define CAR(name, x, z, turned) \
	"  - name: " name "\n" \
	"    transform: {location: [" x ", 0, " z "], rotation: [0, " turned ", 0]}\n" \
	"    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 77}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.9}}\n" \
	"      - {type: motor-vehicle3d}\n"

static const gchar level[] =
	"type: level\n"
	"name: yard\n"
	"nodes:\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 400, half-extent-y: 0.5, half-extent-z: 400}}\n"
	CAR ("Car 1", "0", "0", "0")
	CAR ("Car 2", "0", "12", "0")
	CAR ("Car 3", "0", "24", "0");

typedef struct
{
	LrgWorld3D               *world;
	LrgSimulation            *simulation;
	LrgDynamicsState         *bodies;
	LrgMotorVehicleComponent *cars[CARS];
	LrgEntity3D              *entities[CARS];
} Machine;

/* What is on its way: bytes and when they come */
typedef struct
{
	guint   at;
	guint   order;
	GBytes *bytes;
} Letter;

typedef struct
{
	Machine            machine;
	LrgVehicleReplica *replica;
	GArray            *down;          /* Letter */
	GArray            *up;
	gboolean           here;
	guint64            bytes;         /* that the server sent */
	guint64            messages;
	guint              n_appeared;
	guint              n_left;
	guint              last_id;
} Client;

typedef struct
{
	Machine        machine;
	LrgVehicleNet *net;
	Client         clients[CLIENTS];
	GRand         *random;
	guint          tick;
	guint          latency;
	guint          jitter;
	gdouble        loss;
	gdouble        doubles;
	gdouble        radius;
	guint          budget;
	guint          order;
	gfloat         trace[TRACE][CARS][3];    /* where the server had them */
	gfloat         spins[TRACE][CARS];
	gfloat         heights[TRACE][CARS];
} Game;

/* -------------------------------------------------------------- the machines ---- */

static void
tick_machine (LrgSimulation *simulation,
              guint64        tick,
              gdouble        step,
              gpointer       data)
{
	lrg_world3d_step (((Machine *) data)->world, (gfloat) step);
}

static void
machine_make (Machine          *self,
              LrgVehiclePreset  preset)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, level, -1, &error);
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	guint                         i;

	g_assert_no_error (error);
	self->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (self->world);
	g_assert_true (lrg_level_instantiate_3d (from, self->world, NULL, &error));
	g_assert_no_error (error);
	def = lrg_motor_vehicle_def_new_from_data (car, -1, NULL, &error);
	g_assert_no_error (error);
	for (i = 0; i < CARS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Car %u", i + 1u);

		self->entities[i] = lrg_world3d_find_by_name (self->world, name);
		self->cars[i] = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (self->entities[i], LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
		lrg_motor_vehicle_component_set_def (self->cars[i], def);
		g_object_set (self->cars[i], "systems", preset, NULL);
	}
	lrg_world3d_step (self->world, 1.0f / 60.0f);
	self->bodies = lrg_dynamics_state_new (lrg_world3d_get_physics (self->world));
	self->simulation = lrg_simulation_new (1);
	lrg_simulation_add_object (self->simulation, G_OBJECT (self->bodies));
	g_signal_connect (self->simulation, "tick", G_CALLBACK (tick_machine), self);
}

static void
machine_clear (Machine *self)
{
	g_clear_object (&self->simulation);
	g_clear_object (&self->bodies);
	g_clear_object (&self->world);
}

static void
get_place (Machine *self,
           guint    which,
           gfloat  *out)
{
	lrg_entity3d_get_world_position (self->entities[which], out);
}

static gdouble
get_gap (const gfloat *a,
         const gfloat *b)
{
	return sqrt ((gdouble) ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])));
}

/* --------------------------------------------------------------- the network ---- */

static void
letter_clear (gpointer data)
{
	g_clear_pointer (&((Letter *) data)->bytes, g_bytes_unref);
}

static void
post (Game   *self,
      GArray *box,
      GBytes *bytes)
{
	guint n = 1, i;

	if (g_rand_double (self->random) < self->loss)
		n = 0;
	else if (g_rand_double (self->random) < self->doubles)
		n = 2;
	for (i = 0; i < n; i++)
	{
		Letter letter;

		letter.at = self->tick + self->latency + (self->jitter > 0 ? (guint) g_rand_int_range (self->random, 0, (gint32) self->jitter + 1) : 0u);
		letter.order = self->order++;
		letter.bytes = g_bytes_ref (bytes);
		g_array_append_val (box, letter);
	}
	g_bytes_unref (bytes);
}

/* The next one that has come, or NULL. */
static GBytes *
fetch (Game   *self,
       GArray *box)
{
	guint i;

	for (i = 0; i < box->len; i++)
	{
		const Letter *letter = &g_array_index (box, Letter, i);

		if (letter->at <= self->tick)
		{
			GBytes *bytes = g_bytes_ref (letter->bytes);

			g_array_remove_index (box, i);
			return bytes;
		}
	}
	return NULL;
}

static gboolean noise = FALSE;

static void
on_appeared (LrgVehicleReplica *replica,
             guint              id,
             gpointer           data)
{
	Client *client = (Client *) data;

	client->n_appeared++;
	client->last_id = id;
	/* a damaged page speaks of vehicles that no game has */
	if (noise && (id < 1 || id > CARS))
		return;
	g_assert_cmpuint (id, >=, 1);
	g_assert_cmpuint (id, <=, CARS);
	g_assert_true (lrg_vehicle_replica_add (replica, id, client->machine.cars[id - 1u]));
}

static void
on_left (LrgVehicleReplica *replica,
         guint              id,
         gpointer           data)
{
	Client *client = (Client *) data;

	client->n_left++;
	client->last_id = id;
	g_assert_true (lrg_vehicle_replica_remove (replica, id) || noise);
}

static LrgVehiclePreset preset = LRG_VEHICLE_PRESET_STANDARD;

static void
client_make (Client *self)
{
	machine_make (&self->machine, preset);
	self->replica = lrg_vehicle_replica_new (self->machine.simulation);
	g_signal_connect (self->replica, "appeared", G_CALLBACK (on_appeared), self);
	g_signal_connect (self->replica, "left", G_CALLBACK (on_left), self);
	self->down = g_array_new (FALSE, FALSE, sizeof (Letter));
	self->up = g_array_new (FALSE, FALSE, sizeof (Letter));
	g_array_set_clear_func (self->down, letter_clear);
	g_array_set_clear_func (self->up, letter_clear);
	self->here = TRUE;
}

static void
client_clear (Client *self)
{
	if (!self->here)
		return;
	g_clear_object (&self->replica);
	machine_clear (&self->machine);
	g_clear_pointer (&self->down, g_array_unref);
	g_clear_pointer (&self->up, g_array_unref);
	self->here = FALSE;
}

/* A game with @n players, of whom player i drives car i + 1 */
static Game *
game_make (guint32 seed,
           guint   n)
{
	Game *self = g_new0 (Game, 1);
	guint i;

	self->random = g_rand_new_with_seed (seed);
	self->latency = 4;
	self->radius = 300.0;
	self->budget = 1200;
	machine_make (&self->machine, preset);
	self->net = lrg_vehicle_net_new ();
	for (i = 0; i < CARS; i++)
		g_assert_true (lrg_vehicle_net_add (self->net, i + 1u, self->machine.cars[i]));
	for (i = 0; i < n; i++)
	{
		client_make (&self->clients[i]);
		g_assert_true (lrg_vehicle_net_set_driver (self->net, i, i + 1u));
	}
	return self;
}

static void
game_free (Game *self)
{
	guint i;

	for (i = 0; i < CLIENTS; i++)
		client_clear (&self->clients[i]);
	g_clear_object (&self->net);
	machine_clear (&self->machine);
	g_rand_free (self->random);
	g_free (self);
}

typedef void (*DriveFunc) (guint tick, guint player, LrgMotorInput *input);

/* On, round, and a stop; another for each */
static void
drive_about (guint          tick,
             guint          player,
             LrgMotorInput *input)
{
	const guint phase = (tick / 40u + player) % 6u;

	if (tick < 20)
		return;
	input->controls.throttle = phase < 4 ? 0.55 : 0.0;
	input->controls.brake = phase == 5 ? 0.5 : 0.0;
	input->controls.steer = phase == 1 ? 0.3 : phase == 3 ? -0.4 : 0.0;
	input->horn = phase == 2;
	input->lights = LRG_CAR_LIGHTS_LOW;
}

static void
drive_straight (guint          tick,
                guint          player,
                LrgMotorInput *input)
{
	input->controls.throttle = tick < 20 ? 0.0 : 0.5;
}

static void
stand (guint          tick,
       guint          player,
       LrgMotorInput *input)
{
	input->controls.hand_brake = 1.0;
}

static void
game_step (Game      *self,
           DriveFunc  drive)
{
	GBytes *bytes;
	guint   i, k;

	self->tick++;
	for (i = 0; i < CLIENTS; i++)
		while (self->clients[i].here && (bytes = fetch (self, self->clients[i].up)) != NULL)
		{
			g_autoptr(GError) error = NULL;

			g_assert_true (lrg_vehicle_net_take_report (self->net, i, bytes, &error));
			g_assert_no_error (error);
			g_bytes_unref (bytes);
		}
	lrg_vehicle_net_begin_step (self->net);
	lrg_world3d_step (self->machine.world, 1.0f / 60.0f);
	lrg_vehicle_net_end_step (self->net);
	g_assert_cmpuint (lrg_vehicle_net_get_tick (self->net), ==, self->tick);
	if (self->tick < TRACE)
		for (i = 0; i < CARS; i++)
		{
			LrgMotorWheel wheel;

			get_place (&self->machine, i, self->trace[self->tick][i]);
			g_assert_true (lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (self->machine.cars[i]), 0, 0, &wheel));
			self->spins[self->tick][i] = (gfloat) wheel.spin;
			self->heights[self->tick][i] = (gfloat) wheel.height;
		}
	for (i = 0; i < CLIENTS; i++)
	{
		Client        *client = &self->clients[i];
		LrgMotorInput  input;
		gboolean       more = TRUE;

		if (!client->here)
			continue;
		for (k = 0; k < 4 && more && self->tick % 3 == 0; k++)
		{
			gfloat at[3];

			get_place (&self->machine, i, at);
			bytes = lrg_vehicle_net_build_page (self->net, i, (gdouble) at[0], (gdouble) at[1], (gdouble) at[2], self->radius, self->budget, &more);
			g_assert_nonnull (bytes);
			g_assert_cmpuint (g_bytes_get_size (bytes), <=, self->budget);
			client->bytes += g_bytes_get_size (bytes);
			client->messages++;
			post (self, client->down, bytes);
		}
		while ((bytes = fetch (self, client->down)) != NULL)
		{
			g_autoptr(GError) error = NULL;

			if (!lrg_vehicle_replica_take (client->replica, bytes, &error))
			{
				g_autoptr(GString) hex = g_string_new (NULL);
				gsize              n = 0, j;
				const guint8      *data = (const guint8 *) g_bytes_get_data (bytes, &n);

				for (j = 0; j < n; j++)
					g_string_append_printf (hex, "%02x ", data[j]);
				g_error ("tick %u, %s: %s", self->tick, error->message, hex->str);
			}
			g_bytes_unref (bytes);
		}
		lrg_motor_input_init (&input);
		drive (self->tick, i, &input);
		lrg_vehicle_replica_step (client->replica, &input);
		if (self->tick % 2 == 0)
			post (self, client->up, lrg_vehicle_replica_make_report (client->replica));
	}
}

/* How far a car of a client is from where the server had it at the tick that is shown. */
static gdouble
shown_gap (Game  *self,
           guint  client,
           guint  which)
{
	/* the world draws what it stepped to, which is the tick of the step before it */
	const gdouble tick = lrg_vehicle_replica_get_shown_tick (self->clients[client].replica);
	const guint   low = (guint) floor (tick);
	const gfloat  share = (gfloat) (tick - floor (tick));
	gfloat        at[3], is[3];
	guint         k;

	get_place (&self->clients[client].machine, which, is);
	for (k = 0; k < 3; k++)
		at[k] = self->trace[low][which][k] + (self->trace[low + 1u][which][k] - self->trace[low][which][k]) * share;
	return get_gap (at, is);
}

/* ------------------------------------------------------------- small things ---- */

static void
test_basics (void)
{
	g_autoptr(LrgVehicleNet)     net = lrg_vehicle_net_new ();
	g_autoptr(LrgVehicleReplica) replica = NULL;
	g_autoptr(GBytes)            page = NULL;
	g_autoptr(GBytes)            report = NULL;
	g_autoptr(GError)            error = NULL;
	Machine                      machine;
	gboolean                     more = TRUE;
	guint64                      a, b, c;
	guint                        i;
	/* "Lv", version 1, a page; the first; tick 0; drives nothing; no vehicle */
	const guint8 empty_page[] = { 'L', 'v', 1, 'P', 1, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	/* a report; page 1 has come, none before; wants nothing; no inputs */
	const guint8 empty_report[] = { 'L', 'v', 1, 'R', 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

	machine_make (&machine, preset);
	replica = lrg_vehicle_replica_new (machine.simulation);
	page = lrg_vehicle_net_build_page (net, 7, 0, 0, 0, 100, 200, &more);
	g_assert_false (more);
	g_assert_cmpmem (g_bytes_get_data (page, NULL), g_bytes_get_size (page), empty_page, sizeof empty_page);
	g_assert_true (lrg_vehicle_replica_take (replica, page, &error));
	report = lrg_vehicle_replica_make_report (replica);
	g_assert_cmpmem (g_bytes_get_data (report, NULL), g_bytes_get_size (report), empty_report, sizeof empty_report);
	g_assert_true (lrg_vehicle_net_take_report (net, 7, report, &error));
	g_assert_no_error (error);
	/* one who was never seen has seen no page */
	g_assert_false (lrg_vehicle_net_take_report (net, 8, report, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_clear_error (&error);

	g_assert_true (lrg_vehicle_net_add (net, 3, machine.cars[0]));
	g_assert_false (lrg_vehicle_net_add (net, 3, machine.cars[1]));
	g_assert_true (lrg_vehicle_net_add (net, 1, machine.cars[1]));
	g_assert_false (lrg_vehicle_net_set_driver (net, 7, 9));
	g_assert_true (lrg_vehicle_net_set_driver (net, 7, 3));
	g_assert_cmpuint (lrg_vehicle_net_get_driven (net, 7), ==, 3);
	/* another one takes the wheel */
	g_assert_true (lrg_vehicle_net_set_driver (net, 8, 3));
	g_assert_cmpuint (lrg_vehicle_net_get_driven (net, 7), ==, 0);
	g_assert_cmpuint (lrg_vehicle_net_get_driven (net, 8), ==, 3);
	g_assert_true (lrg_vehicle_net_remove (net, 3));
	g_assert_false (lrg_vehicle_net_remove (net, 3));
	g_assert_cmpuint (lrg_vehicle_net_get_driven (net, 8), ==, 0);
	g_assert_cmpuint (lrg_vehicle_net_get_driven (net, 99), ==, 0);
	lrg_vehicle_net_forget (net, 8);
	lrg_vehicle_net_forget (net, 8);
	lrg_vehicle_net_get_counters (net, &a, &b, &c);
	g_assert_cmpuint (a, ==, 1);
	g_assert_cmpuint (b, ==, 0);
	g_assert_cmpuint (c, ==, 0);

	g_assert_cmpuint (lrg_vehicle_replica_get_delay (replica), ==, 6);
	lrg_vehicle_replica_set_delay (replica, 1000);
	g_assert_cmpuint (lrg_vehicle_replica_get_delay (replica), ==, 60);
	g_assert_cmpuint (lrg_vehicle_replica_get_own (replica), ==, 0);
	g_assert_cmpfloat (lrg_vehicle_replica_get_error (replica), ==, 0.0);
	g_assert_true (lrg_vehicle_replica_add (replica, 1, machine.cars[2]));
	g_assert_false (lrg_vehicle_replica_add (replica, 1, machine.cars[1]));
	g_assert_true (lrg_vehicle_replica_remove (replica, 1));
	g_assert_false (lrg_vehicle_replica_remove (replica, 1));
	g_assert_false (lrg_vehicle_replica_remove (replica, 12));
	for (i = 0; i < 5; i++)
		lrg_vehicle_replica_step (replica, NULL);
	g_clear_object (&replica);
	machine_clear (&machine);
}

/* ------------------------------------------------------------ the own vehicle ---- */

/* Nothing is lost: once the whole state has come, both sides are the same to the bit. */
static void
test_exact (void)
{
	Game   *game = game_make (1, 1);
	guint64 corrections, before, replayed, exact, was, states;
	guint   i;

	/* the first inputs come in bursts, and the server has to wait for some of them */
	for (i = 0; i < 300; i++)
		game_step (game, drive_about);
	lrg_vehicle_replica_get_counters (game->clients[0].replica, &before, NULL, &was);
	for (i = 0; i < 600; i++)
		game_step (game, drive_about);
	lrg_vehicle_replica_get_counters (game->clients[0].replica, &corrections, &replayed, &exact);
	lrg_vehicle_net_get_counters (game->net, NULL, NULL, &states);
	g_test_message ("%" G_GUINT64_FORMAT " corrections (%" G_GUINT64_FORMAT " at the start), %" G_GUINT64_FORMAT " ticks again, %" G_GUINT64_FORMAT " exact, %" G_GUINT64_FORMAT " whole states",
	                corrections, before, replayed, exact, states);
	g_assert_cmpuint (lrg_vehicle_replica_get_own (game->clients[0].replica), ==, 1);
	g_assert_cmpuint (corrections, ==, before);
	/* each of the pages in ten seconds */
	g_assert_cmpuint (exact - was, >=, 195);
	g_assert_cmpfloat (lrg_vehicle_replica_get_error (game->clients[0].replica), ==, 0.0);
	g_assert_cmpuint (states, <=, 2);
	{
		gfloat at[3];

		get_place (&game->machine, 0, at);
		g_assert_cmpfloat (fabs ((gdouble) at[0]) + fabs ((gdouble) at[2]), >, 10.0);
	}
	game_free (game);
}

/* Over a bad network three players drive; each own car is where the server has it, and others
 * are shown where they were. */
static void
test_network (void)
{
	guint seed;

	for (seed = 0; seed < 12; seed++)
	{
		Game   *game = game_make (100 + seed, CLIENTS);
		gdouble worst_own = 0.0, worst_other = 0.0, mean = 0.0;
		guint   i, k, m, n = 0;

		game->latency = 2 + seed % 6;
		game->jitter = seed % 5;
		game->loss = 0.02 * (seed % 8);
		game->doubles = 0.1;
		for (i = 0; i < 900; i++)
		{
			game_step (game, drive_about);
			if (i < 200)
				continue;
			for (k = 0; k < CLIENTS; k++)
				for (m = 0; m < CARS; m++)
				{
					gdouble gap;

					if (m == k)
					{
						worst_own = MAX (worst_own, lrg_vehicle_replica_get_error (game->clients[k].replica));
						continue;
					}
					gap = shown_gap (game, k, m);
					worst_other = MAX (worst_other, gap);
					mean += gap;
					n++;
				}
		}
		mean /= n;
		g_test_message ("seed %u: latency %u +%u, loss %.0f %%: own car %.3f m wrong at most, others %.3f m at most, %.4f on average",
		                seed, game->latency, game->jitter, game->loss * 100.0, worst_own, worst_other, mean);
		g_assert_cmpfloat (worst_own, <, 1.5);
		g_assert_cmpfloat (worst_other, <, 1.0);
		g_assert_cmpfloat (mean, <, 0.06);
		game_free (game);
	}
}

/* Something hits the car on the server only: it is put right here, and not seen to jump. */
static void
test_correction (void)
{
	Game            *game = game_make (3, 1);
	Client          *client = &game->clients[0];
	LrgDynamicsWorld *physics;
	const gfloat     kick[3] = { 0.0f, 0.0f, 4.0f };
	gfloat           was[3], is[3];
	guint64          before, after;
	gdouble          jump = 0.0, error = 0.0;
	guint            body, i;

	for (i = 0; i < 300; i++)
		game_step (game, drive_straight);
	lrg_vehicle_replica_get_counters (client->replica, &before, NULL, NULL);
	body = lrg_motor_vehicle_get_body (lrg_motor_vehicle_component_get_vehicle (game->machine.cars[0]), &physics);
	{
		gfloat speed[3];

		g_assert_true (lrg_dynamics_world_get_linear_velocity (physics, body, speed, NULL));
		for (i = 0; i < 3; i++)
			speed[i] += kick[i];
		g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, body, speed, NULL));
	}
	get_place (&client->machine, 0, was);
	for (i = 0; i < 180; i++)
	{
		gfloat along;

		game_step (game, drive_straight);
		get_place (&client->machine, 0, is);
		along = is[0] - was[0];
		/* sideways, where it does not drive by itself */
		jump = MAX (jump, fabs ((gdouble) (is[2] - was[2])));
		g_assert_cmpfloat (along, >, -0.05);
		memcpy (was, is, sizeof was);
		error = MAX (error, lrg_vehicle_replica_get_error (client->replica));
	}
	lrg_vehicle_replica_get_counters (client->replica, &after, NULL, NULL);
	g_test_message ("%.3f m wrong, seen as %.3f m in a tick at most; %" G_GUINT64_FORMAT " corrections; %.5f m wrong after", error, jump, after - before,
	                lrg_vehicle_replica_get_error (client->replica));
	g_assert_cmpuint (after, >, before);
	/* 4 m/s for the few ticks that the news took */
	g_assert_cmpfloat (error, >, 0.02);
	/* 4 m/s are 0.067 m in a tick; what was put right comes in over some ticks */
	g_assert_cmpfloat (jump, <, 0.2);
	/* and the whole state that was asked for made it right to the bit again */
	g_assert_cmpfloat (lrg_vehicle_replica_get_error (client->replica), ==, 0.0);
	game_free (game);
}

/* ----------------------------------------------------------------- the others ---- */

/* The wheels of a shown car turn, stand on the ground and steer as those of the server. */
static void
test_shown (void)
{
	Game         *game = game_make (5, 2);
	LrgMotorWheel there, here;
	gdouble       spin = 0.0, mean = 0.0, height = 0.0, sinks = 0.0, moved = 0.0, was = 0.0;
	LrgMotorReading reading;
	guint         i;

	for (i = 0; i < 700; i++)
	{
		guint tick;

		game_step (game, drive_about);
		if (i < 200)
			continue;
		tick = (guint) floor (lrg_vehicle_replica_get_shown_tick (game->clients[1].replica) + 0.5);
		g_assert_true (lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (game->clients[1].machine.cars[0]), 0, 0, &here));
		spin = MAX (spin, fabs (here.spin - (gdouble) game->spins[tick][0]));
		mean += fabs (here.spin - (gdouble) game->spins[tick][0]) / 500.0;
		height = MAX (height, fabs (here.height - (gdouble) game->heights[tick][0]));
		g_assert_true (here.on_ground);
		sinks = MAX (sinks, fabs ((gdouble) here.contact[1]));
		moved += fabs (remainder (here.turned - was, 2.0 * G_PI));
		was = here.turned;
	}
	g_assert_true (lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (game->machine.cars[0]), 0, 0, &there));
	lrg_motor_vehicle_read (lrg_motor_vehicle_component_get_vehicle (game->clients[1].machine.cars[0]), &reading);
	g_test_message ("spin %.3f rad/s off at most, %.3f on average, height %.4f m off at most; touches the ground at %.4f m; rolled %.1f rad; %.0f rpm in gear %d", spin, mean, height, sinks, moved, reading.rpm, reading.gear);
	/* most of all in the tick in which a gear goes in */
	g_assert_cmpfloat (spin, <, 8.0);
	g_assert_cmpfloat (mean, <, 0.3);
	g_assert_cmpfloat (height, <, 0.012);
	/* it is seen to stand on the floor at 0 */
	g_assert_cmpfloat (sinks, <, 0.03);
	g_assert_cmpfloat (moved, >, 50.0);
	g_assert_cmpfloat (reading.rpm, >, 500.0);
	g_assert_true (reading.running);
	{
		LrgCarSwitches switches;

		lrg_motor_vehicle_component_get_switches (game->clients[1].machine.cars[0], &switches);
		g_assert_cmpint (switches.lights, ==, LRG_CAR_LIGHTS_LOW);
	}
	game_free (game);
}

/* One comes late, one goes away and comes back, a car is taken away. */
static void
test_join (void)
{
	Game   *game = game_make (9, 1);
	Client *late = &game->clients[1];
	guint64 n;
	guint   i;

	game->loss = 0.1;
	game->jitter = 3;
	for (i = 0; i < 300; i++)
		game_step (game, drive_about);
	client_make (late);
	g_assert_true (lrg_vehicle_net_set_driver (game->net, 1, 2));
	for (i = 0; i < 240; i++)
		game_step (game, drive_about);
	/* also the own one is made when it is spoken of */
	g_assert_cmpuint (lrg_vehicle_replica_get_own (late->replica), ==, 2);
	g_assert_cmpuint (late->n_appeared, ==, 3);
	for (i = 0; i < 240; i++)
		game_step (game, drive_about);
	g_assert_cmpfloat (shown_gap (game, 1, 0), <, 0.5);
	g_assert_cmpfloat (lrg_vehicle_replica_get_error (late->replica), <, 0.5);

	/* car 3 goes; nothing that was on its way brings it back */
	g_assert_true (lrg_vehicle_net_remove (game->net, 3));
	for (i = 0; i < 90; i++)
		game_step (game, drive_about);
	g_assert_cmpuint (late->n_left, ==, 1);
	g_assert_cmpuint (late->last_id, ==, 3);
	g_assert_cmpuint (late->n_appeared, ==, 3);

	/* the same player begins anew */
	client_clear (late);
	memset (late, 0, sizeof *late);
	lrg_vehicle_net_forget (game->net, 1);
	client_make (late);
	g_assert_true (lrg_vehicle_replica_add (late->replica, 2, late->machine.cars[1]));
	g_assert_true (lrg_vehicle_net_set_driver (game->net, 1, 2));
	for (i = 0; i < 240; i++)
		game_step (game, drive_about);
	g_assert_cmpuint (late->n_appeared, ==, 1);
	g_assert_cmpfloat (shown_gap (game, 1, 0), <, 0.5);
	lrg_vehicle_replica_get_counters (late->replica, NULL, NULL, &n);
	g_assert_cmpuint (n, >, 0);

	/* and gets out of the car: it is one of the others then */
	g_assert_true (lrg_vehicle_net_set_driver (game->net, 1, 0));
	for (i = 0; i < 120; i++)
		game_step (game, drive_about);
	g_assert_cmpuint (lrg_vehicle_replica_get_own (late->replica), ==, 0);
	g_assert_cmpfloat (shown_gap (game, 1, 1), <, 0.1);
	game_free (game);
}

/* A car that goes out of sight is told to be gone, and comes back. */
static void
test_radius (void)
{
	Game   *game = game_make (11, 1);
	Client *client = &game->clients[0];
	guint   i;

	/* cars 2 and 3 stand at 12 and 24 m */
	game->radius = 18.0;
	game->loss = 0.1;
	for (i = 0; i < 60; i++)
		game_step (game, stand);
	g_assert_cmpuint (client->n_appeared, ==, 2);
	g_assert_cmpuint (client->last_id, ==, 2);
	game->radius = 5.0;
	for (i = 0; i < 60; i++)
		game_step (game, stand);
	g_assert_cmpuint (client->n_left, ==, 1);
	game->radius = 30.0;
	for (i = 0; i < 60; i++)
		game_step (game, stand);
	/* car 2 once more, and car 3 */
	g_assert_cmpuint (client->n_appeared, ==, 4);
	g_assert_cmpfloat (shown_gap (game, 0, 1), <, 0.05);
	game_free (game);
}

/* What changes seldom goes along: fuel, air, a bent wheel, faults, dents. */
/* Its frame runs into a wall, 10 m/s for 0.1 s */
static void
wreck (LrgCrumple *frame)
{
	const guint                 n = lrg_crumple_get_n_nodes (frame);
	g_autofree LrgCrumpleTouch *touches = g_new0 (LrgCrumpleTouch, n);
	LrgCrumpleBody              cell, wall;
	gdouble                     at[3], front = 0.0;
	guint                       i;

	memset (&cell, 0, sizeof cell);
	memset (&wall, 0, sizeof wall);
	cell.axes[0] = cell.axes[4] = cell.axes[8] = 1.0;
	wall.axes[0] = wall.axes[4] = wall.axes[8] = 1.0;
	cell.inv_mass = 1.0 / 1500.0;
	cell.inv_inertia[0] = cell.inv_inertia[4] = cell.inv_inertia[8] = 1.0 / 2000.0;
	cell.velocity[0] = 10.0;
	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_crumple_get_node (frame, i, at, NULL, NULL));
		front = MAX (front, at[0]);
	}
	for (i = 0; i < n; i++)
	{
		touches[i].point[0] = front + 0.1;
		touches[i].normal[0] = -1.0;
		touches[i].friction = 0.3;
	}
	for (i = 0; i < 6; i++)
		lrg_crumple_step (frame, &cell, touches, &wall, 1, 1.0 / 60.0);
}

static void
test_slow (void)
{
	Game                     *game;
	LrgMotorVehicleComponent *there, *here;
	LrgMotorVehicle          *a, *b;
	LrgMotorReading           reading;
	const gdouble             place[3] = { -0.05, 0.02, 0.01 };
	gdouble                   got[3], camber, toe;
	g_auto(GStrv)             faults = NULL;
	LrgCrumple               *frame;
	gdouble                   node[3], first[3], same[3], most = 0.0;
	g_autoptr(GError)         error = NULL;
	guint                     i, k;

	preset = LRG_VEHICLE_PRESET_FULL;
	game = game_make (13, 1);
	there = game->machine.cars[1];
	here = game->clients[0].machine.cars[1];
	game->loss = 0.2;
	for (i = 0; i < 60; i++)
		game_step (game, stand);
	a = lrg_motor_vehicle_component_get_vehicle (there);
	b = lrg_motor_vehicle_component_get_vehicle (here);
	lrg_motor_vehicle_set_fuel (a, 10.0);
	g_assert_true (lrg_tire_set_pressure (lrg_motor_vehicle_get_tire (a, 1, 0), 80.0));
	lrg_motor_vehicle_bend_wheel (a, 0, 1, place, 0.1, -0.05);
	faults = lrg_motor_vehicle_component_list_faults (there);
	g_assert_cmpuint (g_strv_length (faults), >, 0);
	g_assert_true (lrg_motor_vehicle_component_set_fault (there, faults[0], 0.6, &error));
	g_assert_no_error (error);
	frame = lrg_motor_vehicle_component_get_crumple (there);
	wreck (frame);
	for (i = 0; i < 90; i++)
		game_step (game, stand);
	for (i = 0; i < lrg_crumple_get_n_nodes (frame); i++)
	{
		g_assert_true (lrg_crumple_get_node (frame, i, node, first, NULL));
		g_assert_true (lrg_crumple_get_node (lrg_motor_vehicle_component_get_crumple (here), i, same, NULL, NULL));
		for (k = 0; k < 3; k++)
		{
			most = MAX (most, fabs (node[k] - first[k]));
			g_assert_cmpfloat_with_epsilon (node[k], same[k], 0.011);
		}
	}
	g_assert_cmpfloat (most, >, 0.05);
	lrg_motor_vehicle_read (b, &reading);
	g_assert_cmpfloat_with_epsilon (reading.fuel, 10.0, 0.4);
	g_assert_cmpfloat_with_epsilon (lrg_tire_get_pressure (lrg_motor_vehicle_get_tire (b, 1, 0)), lrg_tire_get_pressure (lrg_motor_vehicle_get_tire (a, 1, 0)), 4.1);
	lrg_motor_vehicle_get_bent (b, 0, 1, got, &camber, &toe);
	for (i = 0; i < 3; i++)
		g_assert_cmpfloat_with_epsilon (got[i], place[i], 0.001);
	g_assert_cmpfloat_with_epsilon (camber, 0.1, 0.001);
	g_assert_cmpfloat_with_epsilon (toe, -0.05, 0.001);
	g_assert_cmpfloat_with_epsilon (lrg_motor_vehicle_component_get_fault (here, faults[0]), 0.6, 0.01);
	game_free (game);
	preset = LRG_VEHICLE_PRESET_STANDARD;
}

/* ------------------------------------------------------------------ bad ones ---- */

static void
put_number (GByteArray *out,
            guint32     value)
{
	const guint8 bytes[4] = { (guint8) value, (guint8) (value >> 8), (guint8) (value >> 16), (guint8) (value >> 24) };

	g_byte_array_append (out, bytes, 4);
}

/* A report made by hand: @n ticks from @first with one input. */
static GBytes *
forge (guint32              page,
       guint32              first,
       guint8               n,
       const LrgMotorInput *input)
{
	const guint8 head[] = { 'L', 'v', 1, 'R' };
	const guint8 none = 0, one = 1;
	GByteArray  *out = g_byte_array_new ();
	guint8       data[LRG_MOTOR_INPUT_SIZE];

	g_byte_array_append (out, head, sizeof head);
	put_number (out, page);
	put_number (out, 0);
	g_byte_array_append (out, &none, 1);
	put_number (out, first);
	g_byte_array_append (out, &one, 1);
	g_byte_array_append (out, &n, 1);
	lrg_motor_input_pack (input, data);
	g_byte_array_append (out, data, sizeof data);
	return g_byte_array_free_to_bytes (out);
}

/* Who sends more ticks than there were does not drive faster; what was not seen cannot be
 * said to have been. */
static void
test_liar (void)
{
	Game         *honest = game_make (21, 0), *liar = game_make (21, 0);
	LrgMotorInput input;
	guint32       first = 1, k;
	gfloat        a[3], b[3], stood[3];
	g_autoptr(GError) error = NULL;
	guint         i;

	lrg_motor_input_init (&input);
	input.controls.throttle = 0.5;
	g_assert_true (lrg_vehicle_net_set_driver (honest->net, 0, 1));
	g_assert_true (lrg_vehicle_net_set_driver (liar->net, 0, 1));
	for (i = 0; i < 400; i++)
	{
		g_autoptr(GBytes) one = forge (0, i + 1u, 1, &input);

		g_assert_true (lrg_vehicle_net_take_report (honest->net, 0, one, &error));
		for (k = 0; k < 3; k++)
		{
			g_autoptr(GBytes) many = forge (0, first, 32, &input);

			g_assert_true (lrg_vehicle_net_take_report (liar->net, 0, many, &error));
			first += 32;
		}
		game_step (honest, stand);
		game_step (liar, stand);
	}
	get_place (&honest->machine, 0, a);
	get_place (&liar->machine, 0, b);
	g_test_message ("honest %.3f m, liar %.3f m", (gdouble) a[0], (gdouble) b[0]);
	g_assert_cmpfloat (a[0], >, 20.0);
	g_assert_cmpfloat (b[0], <=, a[0]);
	/* the other cars stand: whoever sends, drives only what the server gave them */
	get_place (&liar->machine, 1, b);
	get_place (&honest->machine, 1, stood);
	g_assert_cmpfloat (fabs ((gdouble) (b[0] - stood[0])), <, 0.05);

	{
		g_autoptr(GBytes) unseen = forge (12345, 1, 1, &input);
		g_autoptr(GBytes) nothing = forge (0, 0, 1, &input);
		g_autoptr(GBytes) last = forge (0, G_MAXUINT32, 1, &input);
		g_autoptr(GBytes) none = forge (0, 1, 0, &input);
		g_autoptr(GBytes) too_many = forge (0, 1, 33, &input);
		GBytes           *bad[] = { unseen, nothing, last, none, too_many };

		for (i = 0; i < G_N_ELEMENTS (bad); i++)
		{
			g_assert_false (lrg_vehicle_net_take_report (liar->net, 0, bad[i], &error));
			g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
			g_clear_error (&error);
		}
	}
	/* a gap that nothing bridges is jumped, and the pedals are let go when nothing more comes */
	{
		g_autoptr(GBytes) later = forge (0, 1000000, 1, &input);
		LrgMotorInput     is;

		g_assert_true (lrg_vehicle_net_take_report (honest->net, 0, later, &error));
		game_step (honest, stand);
		lrg_motor_input_take (&is, honest->machine.cars[0]);
		g_assert_cmpfloat (is.controls.throttle, >, 0.4);
		for (i = 0; i < 40; i++)
			game_step (honest, stand);
		lrg_motor_input_take (&is, honest->machine.cars[0]);
		g_assert_cmpfloat (is.controls.throttle, ==, 0.0);
	}
	game_free (honest);
	game_free (liar);
}

static guint64
sum_machine (Machine *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)         bytes = NULL;
	gconstpointer             data;
	gsize                     size = 0;
	guint                     i;

	for (i = 0; i < CARS; i++)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->cars[i]), buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->bodies), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	data = g_bytes_get_data (bytes, &size);
	return lrg_state_hash_data ((const guint8 *) data, size, 0);
}

static GBytes *
damage (GRand  *random,
        GBytes *from)
{
	gsize              size = 0;
	gconstpointer      data = g_bytes_get_data (from, &size);
	g_autofree guint8 *copy = (guint8 *) g_malloc (size + 16u);
	guint              i, n = (guint) g_rand_int_range (random, 1, 5);

	memcpy (copy, data, size);
	switch (g_rand_int_range (random, 0, 4))
	{
	case 0:
		size = (gsize) g_rand_int_range (random, 0, (gint32) size);
		break;
	case 1:
		for (i = 0; i < 16; i++)
			copy[size++] = (guint8) g_rand_int (random);
		break;
	default:
		/* the head stays, or nothing behind it is ever tried */
		for (i = 0; i < n && size > 4; i++)
			copy[g_rand_int_range (random, 4, (gint32) size)] = (guint8) g_rand_int (random);
		break;
	}
	return g_bytes_new (copy, size);
}

/* Damaged bytes: refused without any change, or taken as what they say; never a crash, and no
 * number that is none. */
static void
test_fuzz (void)
{
	/* one game says as much to valgrind as six, in a sixth of the hour */
	const guint games = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 1 : 6;
	guint       seed, refused = 0, taken = 0;

	preset = LRG_VEHICLE_PRESET_FULL;
	noise = TRUE;
	for (seed = 0; seed < games; seed++)
	{
		Game             *game = game_make (1000 + seed, 2);
		g_autoptr(GRand)  random = g_rand_new_with_seed (seed);
		Client           *client = &game->clients[0];
		guint             i, k;

		for (i = 0; i < 60; i++)
			game_step (game, drive_about);
		for (i = 0; i < 400; i++)
		{
			gboolean          more;
			g_autoptr(GBytes) page = lrg_vehicle_net_build_page (game->net, 0, 0, 0, 0, 300, 700, &more);
			g_autoptr(GBytes) report = lrg_vehicle_replica_make_report (client->replica);

			for (k = 0; k < 8; k++)
			{
				g_autoptr(GBytes) bad = damage (random, k < 5 ? page : report);
				g_autoptr(GError) error = NULL;
				gboolean          ok;

				if (k < 5)
				{
					const guint64     before = sum_machine (&client->machine);
					g_autoptr(GBytes) said = lrg_vehicle_replica_make_report (client->replica);

					ok = lrg_vehicle_replica_take (client->replica, bad, &error);
					if (!ok)
					{
						g_autoptr(GBytes) says = lrg_vehicle_replica_make_report (client->replica);

						g_assert_cmpuint (sum_machine (&client->machine), ==, before);
						g_assert_true (g_bytes_equal (said, says));
					}
				}
				else
				{
					const guint64 before = sum_machine (&game->machine);

					ok = lrg_vehicle_net_take_report (game->net, 0, bad, &error);
					g_assert_cmpuint (sum_machine (&game->machine), ==, before);
				}
				if (ok)
				{
					g_assert_no_error (error);
					taken++;
				}
				else
				{
					g_assert_true (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA) || g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED));
					refused++;
				}
			}
			lrg_vehicle_net_begin_step (game->net);
			lrg_world3d_step (game->machine.world, 1.0f / 60.0f);
			lrg_vehicle_net_end_step (game->net);
			lrg_vehicle_replica_step (client->replica, NULL);
			for (k = 0; k < CARS; k++)
			{
				gfloat at[3];

				get_place (&client->machine, k, at);
				g_assert_true (isfinite (at[0]) && isfinite (at[1]) && isfinite (at[2]));
			}
		}
		game_free (game);
	}
	g_test_message ("%u refused, %u taken", refused, taken);
	g_assert_cmpuint (refused, >, 1000);
	noise = FALSE;
	preset = LRG_VEHICLE_PRESET_STANDARD;
	{
		const guint8                 other[] = { 'L', 'v', 2, 'P', 1 };
		g_autoptr(GBytes)            bytes = g_bytes_new_static (other, sizeof other);
		g_autoptr(LrgVehicleNet)     net = lrg_vehicle_net_new ();
		g_autoptr(LrgSimulation)     simulation = lrg_simulation_new (1);
		g_autoptr(LrgVehicleReplica) replica = lrg_vehicle_replica_new (simulation);
		g_autoptr(GError)            error = NULL;

		g_assert_false (lrg_vehicle_replica_take (replica, bytes, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
		g_clear_error (&error);
		g_assert_false (lrg_vehicle_net_take_report (net, 0, bytes, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
	}
}

/* The same network and the same inputs give the same, on all machines, to the bit. */
static void
test_same (void)
{
	guint64 sums[2][3];
	guint   round, i;

	for (round = 0; round < 2; round++)
	{
		Game *game = game_make (77, 2);

		game->loss = 0.1;
		game->jitter = 4;
		game->doubles = 0.1;
		for (i = 0; i < 500; i++)
			game_step (game, drive_about);
		sums[round][0] = sum_machine (&game->machine);
		sums[round][1] = sum_machine (&game->clients[0].machine);
		sums[round][2] = sum_machine (&game->clients[1].machine);
		game_free (game);
	}
	g_assert_cmpmem (sums[0], sizeof sums[0], sums[1], sizeof sums[1]);
}

/* A server without viewers and inputs does what it does without a net. */
static void
test_off (void)
{
	Machine                  plain, served;
	g_autoptr(LrgVehicleNet) net = lrg_vehicle_net_new ();
	LrgMotorInput            input;
	guint                    i, k;

	machine_make (&plain, preset);
	machine_make (&served, preset);
	for (k = 0; k < CARS; k++)
		g_assert_true (lrg_vehicle_net_add (net, k + 1u, served.cars[k]));
	for (i = 0; i < 200; i++)
	{
		gboolean          more;
		g_autoptr(GBytes) page = NULL;

		lrg_motor_input_init (&input);
		drive_about (i, 0, &input);
		lrg_motor_input_apply (&input, plain.cars[0]);
		lrg_motor_input_apply (&input, served.cars[0]);
		lrg_world3d_step (plain.world, 1.0f / 60.0f);
		lrg_vehicle_net_begin_step (net);
		lrg_world3d_step (served.world, 1.0f / 60.0f);
		lrg_vehicle_net_end_step (net);
		page = lrg_vehicle_net_build_page (net, 0, 0, 0, 0, 100, 1000, &more);
	}
	g_assert_cmpuint (sum_machine (&plain), ==, sum_machine (&served));
	machine_clear (&plain);
	machine_clear (&served);
}

/* Bytes a second, for the page of the documentation */
static void
park (guint          tick,
      guint          player,
      LrgMotorInput *input)
{
	input->controls.ignition = FALSE;
	input->controls.hand_brake = 1.0;
}

static gdouble
rate_of (guint     drivers,
         gdouble   radius,
         DriveFunc drive,
         guint    *messages)
{
	Game   *game = game_make (31, drivers);
	guint64 before, sent;
	gdouble rate;
	guint   i;

	game->radius = radius;
	/* the last one only looks: from where its own car would be */
	g_assert_true (lrg_vehicle_net_set_driver (game->net, drivers - 1u, 0));
	for (i = 0; i < 180; i++)
		game_step (game, drive);
	before = game->clients[drivers - 1u].bytes;
	sent = game->clients[drivers - 1u].messages;
	for (i = 0; i < 600; i++)
		game_step (game, drive);
	rate = (gdouble) (game->clients[drivers - 1u].bytes - before) / 10.0;
	*messages = (guint) (game->clients[drivers - 1u].messages - sent) / 10u;
	game_free (game);
	return rate;
}

static void
test_cost (void)
{
	guint   messages;
	gdouble rate = rate_of (1, 1.0, drive_about, &messages);

	/* only car 1 is within a metre of where this one looks from; nobody drives it */
	g_test_message ("one car in sight: %.0f B/s in %u messages", rate, messages);
	g_assert_cmpfloat (rate, >, 1000.0);
	g_assert_cmpfloat (rate, <, 2000.0);
	g_assert_cmpuint (messages, ==, 20);
	rate = rate_of (3, 300.0, drive_about, &messages);
	g_test_message ("three cars in sight, two of them drive: %.0f B/s in %u messages", rate, messages);
	g_assert_cmpfloat (rate, <, 3 * 2000.0);
	/* car 3 has no driver, and nobody turned its key */
	rate = rate_of (3, 300.0, park, &messages);
	g_test_message ("three cars in sight, two of them are parked: %.0f B/s in %u messages", rate, messages);
	g_assert_cmpfloat (rate, <, 2000.0);
	g_assert_cmpuint (messages, ==, 20);
	{
		Game  *game = game_make (31, 1);
		gint64 begun;
		guint  i;

		game->radius = 5.0;
		for (i = 0; i < 180; i++)
			game_step (game, drive_about);
		game->clients[0].bytes = 0;
		for (i = 0; i < 600; i++)
			game_step (game, drive_about);
		g_test_message ("the own car alone: %.0f B/s", (gdouble) game->clients[0].bytes / 10.0);
		{
			g_autoptr(GBytes) report = lrg_vehicle_replica_make_report (game->clients[0].replica);

			g_test_message ("a report: %" G_GSIZE_FORMAT " B", g_bytes_get_size (report));
		}
		begun = g_get_monotonic_time ();
		for (i = 0; i < 300; i++)
			lrg_vehicle_net_end_step (game->net);
		g_test_message ("%.1f us a tick for the server to look at a car", (gdouble) (g_get_monotonic_time () - begun) / 300.0 / CARS);
		game_free (game);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/vehicle-net/basics", test_basics);
	g_test_add_func ("/vehicle-net/exact", test_exact);
	g_test_add_func ("/vehicle-net/network", test_network);
	g_test_add_func ("/vehicle-net/correction", test_correction);
	g_test_add_func ("/vehicle-net/shown", test_shown);
	g_test_add_func ("/vehicle-net/join", test_join);
	g_test_add_func ("/vehicle-net/radius", test_radius);
	g_test_add_func ("/vehicle-net/slow", test_slow);
	g_test_add_func ("/vehicle-net/liar", test_liar);
	g_test_add_func ("/vehicle-net/fuzz", test_fuzz);
	g_test_add_func ("/vehicle-net/same", test_same);
	g_test_add_func ("/vehicle-net/off", test_off);
	g_test_add_func ("/vehicle-net/cost", test_cost);
	return g_test_run ();
}
