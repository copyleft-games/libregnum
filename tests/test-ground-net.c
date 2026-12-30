/* test-ground-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroundNet: the ground of a host on other machines, over a bad network, late, damaged.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define CELL (0.1)

/* loam on clay, on a slope */
static void
cover (gdouble         x,
       gdouble         z,
       LrgGroundCover *out,
       gpointer        user_data)
{
	(void) z;
	(void) user_data;
	out->surface = 0.02 * x;
	out->n_layers = 2;
	out->soils[0] = LRG_GROUND_SOIL_CLAY;
	out->thickness[0] = 0.5;
	out->soils[1] = LRG_GROUND_SOIL_LOAM;
	out->thickness[1] = 0.4;
}

static LrgGround *
make_ground (void)
{
	LrgGround *ground = lrg_ground_new (CELL);
	guint      i;

	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		LrgGroundSoil soil;

		lrg_ground_soil_init (&soil, i);
		g_assert_true (lrg_ground_add_soil (ground, &soil, NULL, NULL));
	}
	lrg_ground_set_cover_func (ground, cover, NULL, NULL);
	return ground;
}

static GBytes *
state_of (LrgGround *ground)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (ground), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

/* --------------------------------------------------------------- a network ---- */

typedef struct
{
	GBytes *bytes;
	guint   at;                      /* the tick that it arrives in */
	guint   to;                      /* a guest, or G_MAXUINT: the host */
	guint   from;
} Mail;

typedef struct
{
	LrgGround    *ground;
	LrgGroundNet *net;
	gboolean      here;
	gsize         bytes;             /* that were sent to it */
	gsize         replied;
	gsize         largest;
	guint         blasts;
	gdouble       blast[4];
} Guest;

#define GUESTS (3u)

typedef struct
{
	LrgGround    *ground;
	LrgGroundNet *net;
	Guest         guests[GUESTS];
	GArray       *mail;
	GRand        *random;
	gdouble       loss;
	gdouble       twice;
	guint         late;              /* ticks at most; what is later overtakes */
	guint         budget;
	gdouble       radius;
	gdouble       at[2];
	guint         every;
	guint         tick;
} World;

static void
on_blast (LrgGroundNet *net,
          gdouble       x,
          gdouble       y,
          gdouble       z,
          gdouble       charge,
          Guest        *guest)
{
	(void) net;
	guest->blasts++;
	guest->blast[0] = x;
	guest->blast[1] = y;
	guest->blast[2] = z;
	guest->blast[3] = charge;
}

static void
join (World *world,
      guint  i)
{
	Guest *guest = &world->guests[i];

	guest->ground = make_ground ();
	guest->net = lrg_ground_net_new (guest->ground, FALSE);
	guest->here = TRUE;
	g_signal_connect (guest->net, "blast", G_CALLBACK (on_blast), guest);
}

static World *
make_world (guint32 seed)
{
	World *world = g_new0 (World, 1);

	world->ground = make_ground ();
	world->net = lrg_ground_net_new (world->ground, TRUE);
	world->mail = g_array_new (FALSE, FALSE, sizeof (Mail));
	world->random = g_rand_new_with_seed (seed);
	world->budget = 1400;
	world->radius = 1000.0;
	world->every = 3;                /* 20 Hz */
	return world;
}

static void
free_world (World *world)
{
	guint i;

	for (i = 0; i < world->mail->len; i++)
		g_bytes_unref (g_array_index (world->mail, Mail, i).bytes);
	for (i = 0; i < GUESTS; i++)
	{
		g_clear_object (&world->guests[i].net);
		g_clear_object (&world->guests[i].ground);
	}
	g_array_unref (world->mail);
	g_rand_free (world->random);
	g_object_unref (world->net);
	g_object_unref (world->ground);
	g_free (world);
}

static void
post (World  *world,
      GBytes *bytes,
      guint   to,
      guint   from)
{
	guint n = g_rand_double (world->random) < world->twice ? 2u : 1u;

	for (; n > 0; n--)
	{
		Mail mail;

		if (g_rand_double (world->random) < world->loss)
			continue;
		mail.bytes = g_bytes_ref (bytes);
		mail.at = world->tick + 1u + (world->late > 0 ? (guint) g_rand_int_range (world->random, 0, (gint) world->late) : 0u);
		mail.to = to;
		mail.from = from;
		g_array_append_val (world->mail, mail);
	}
	g_bytes_unref (bytes);
}

/* What the host's world did in this tick is done before */
static void
step (World *world)
{
	guint i;

	(void) lrg_ground_step (world->ground, 1.0 / 60.0);
	lrg_ground_net_update (world->net);
	world->tick++;
	for (i = 0; i < world->mail->len;)
	{
		const Mail        mail = g_array_index (world->mail, Mail, i);
		g_autoptr(GError) error = NULL;

		if (mail.at > world->tick)
		{
			i++;
			continue;
		}
		g_array_remove_index (world->mail, i);
		if (mail.to == G_MAXUINT && !world->guests[mail.from].here)
			/* the last word of one who is gone */
			(void) lrg_ground_net_take_reply (world->net, mail.from, mail.bytes, NULL);
		else if (mail.to == G_MAXUINT)
			g_assert_true (lrg_ground_net_take_reply (world->net, mail.from, mail.bytes, &error));
		else
			g_assert_true (lrg_ground_net_take_page (world->guests[mail.to].net, mail.bytes, &error));
		g_assert_no_error (error);
		g_bytes_unref (mail.bytes);
	}
	if (world->tick % world->every != 0)
		return;
	for (i = 0; i < GUESTS; i++)
	{
		Guest    *guest = &world->guests[i];
		GBytes   *bytes;
		gboolean  more = FALSE;

		if (!guest->here)
			continue;
		bytes = lrg_ground_net_build_page (world->net, i, world->at[0], world->at[1], world->radius, world->budget, &more);
		if (bytes != NULL)
		{
			g_assert_cmpuint (g_bytes_get_size (bytes), <=, world->budget);
			guest->largest = MAX (guest->largest, g_bytes_get_size (bytes));
			guest->bytes += g_bytes_get_size (bytes);
			post (world, bytes, i, G_MAXUINT);
		}
		else
			g_assert_false (more);
		bytes = lrg_ground_net_make_reply (guest->net);
		if (bytes != NULL)
		{
			guest->replied += g_bytes_get_size (bytes);
			post (world, bytes, G_MAXUINT, i);
		}
	}
}

static void
steps (World *world,
       guint  n)
{
	for (; n > 0; n--)
		step (world);
}

/* Two wheels of a car of 1.6 t at 10 m/s, in the tick of @t s; they press soil as tires do */
static void
drive (LrgGround *ground,
       gdouble    t)
{
	const gdouble x = -8.0 + 10.0 * t;

	(void) lrg_ground_press (ground, x, -0.75, 0.12, 0.1, 0.0, 4000.0);
	(void) lrg_ground_press (ground, x, 0.75, 0.12, 0.1, 0.0, 4000.0);
}

/* How far apart the heights are at most, over all tiles of @here; the books of both stay right */
static gdouble
compare (LrgGround *here,
         LrgGround *there)
{
	gdouble worst = 0.0;
	guint   i, k, m;

	for (i = 0; i < lrg_ground_get_n_tiles (here); i++)
	{
		gint tile_x = 0, tile_z = 0;

		g_assert_true (lrg_ground_get_tile (here, i, &tile_x, &tile_z, NULL));
		for (k = 0; k < LRG_GROUND_TILE; k++)
			for (m = 0; m < LRG_GROUND_TILE; m++)
			{
				const gdouble x = (tile_x + (gint) m) * CELL, z = (tile_z + (gint) k) * CELL;

				worst = MAX (worst, fabs (lrg_ground_get_height (here, x, z) - lrg_ground_get_height (there, x, z)));
			}
	}
	g_assert_true (lrg_ground_balances (here));
	g_assert_true (lrg_ground_balances (there));
	return worst;
}

/* 4 layers of half a millimetre */
#define ROUNDS (0.0021)

/* ----------------------------------------------------------------- the tests ---- */

static void
test_basics (void)
{
	World            *world = make_world (1);
	Guest            *guest = &world->guests[0];
	LrgGroundLayer    one[4], two[4];
	gdouble           masses[LRG_GROUND_SOILS];
	guint64           pages = 0, rows = 0, repairs = 0;
	guint             i, n;

	g_assert_true (lrg_ground_net_is_host (world->net));
	join (world, 0);
	g_assert_false (lrg_ground_net_is_host (guest->net));
	/* nothing happened, nothing is said */
	steps (world, 60);
	g_assert_cmpuint (guest->bytes, ==, 0);
	g_assert_null (lrg_ground_net_make_reply (guest->net));

	/* a rut, a hole, a heap of another soil */
	for (i = 0; i < 90; i++)
	{
		drive (world->ground, i / 60.0);
		step (world);
	}
	g_assert_cmpfloat (lrg_ground_dig (world->ground, 1.0, 4.0, 0.7, -0.2, masses), >, 100.0);
	g_assert_cmpfloat (lrg_ground_pour (world->ground, 4.0, 4.0, 0.4, LRG_GROUND_SOIL_SAND, 300.0), >, 299.0);
	g_assert_cmpfloat (compare (world->ground, guest->ground), >, 0.3);
	steps (world, 1200);
	g_assert_cmpfloat (compare (world->ground, guest->ground), <, ROUNDS);
	g_assert_cmpfloat (compare (guest->ground, world->ground), <, ROUNDS);
	n = lrg_ground_get_layers (world->ground, 4.0, 4.0, one);
	g_assert_cmpuint (lrg_ground_get_layers (guest->ground, 4.0, 4.0, two), ==, n);
	for (i = 0; i < n; i++)
	{
		g_assert_cmpuint (one[i].soil, ==, two[i].soil);
		g_assert_cmpfloat_with_epsilon (one[i].thickness, two[i].thickness, 0.0006);
		g_assert_cmpfloat_with_epsilon (one[i].density / two[i].density, 1.0, 0.01);
	}
	/* what was rounded once stays as it is: the comparisons found nothing wrong */
	lrg_ground_net_get_counters (guest->net, &pages, &rows, &repairs);
	g_assert_cmpuint (pages, >, 5);
	g_assert_cmpuint (rows, >, 30);
	g_assert_cmpuint (repairs, ==, 0);
	lrg_ground_net_get_counters (world->net, NULL, NULL, &repairs);
	g_assert_cmpuint (repairs, ==, 0);

	/* and back to nature */
	lrg_ground_clear (world->ground);
	steps (world, 300);
	g_assert_cmpfloat (compare (guest->ground, world->ground), <, 1e-9);
	free_world (world);
}

/* Loss, copies and messages that overtake each other, a guest that comes late, one that goes */
static void
test_network (void)
{
	const guint seeds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 1 : 12;
	guint       seed;

	for (seed = 0; seed < seeds; seed++)
	{
		World  *world = make_world (seed);
		GRand  *random = g_rand_new_with_seed (1000u + seed);
		guint64 repairs = 1;
		guint   i;

		world->loss = 0.05 * (seed % 5u);
		world->twice = 0.1 * (seed % 3u);
		world->late = 1u + seed;
		join (world, 0);
		join (world, 1);
		for (i = 0; i < 600; i++)
		{
			if (i == 400)
				join (world, 2);
			if (i == 200)
			{
				world->guests[1].here = FALSE;
				lrg_ground_net_forget (world->net, 1);
			}
			if (i < 180)
				drive (world->ground, i / 60.0);
			if (g_rand_int_range (random, 0, 60) == 0)
				(void) lrg_ground_dig (world->ground, g_rand_double_range (random, -8.0, 8.0), g_rand_double_range (random, -5.0, 5.0), 0.5, 0.0, NULL);
			if (g_rand_int_range (random, 0, 60) == 0)
				(void) lrg_ground_pour (world->ground, g_rand_double_range (random, -8.0, 8.0), g_rand_double_range (random, -5.0, 5.0), 0.3, LRG_GROUND_SOIL_GRAVEL, 80.0);
			/* no message comes for one who is gone */
			step (world);
		}
		steps (world, 1500);
		g_assert_cmpfloat (compare (world->ground, world->guests[0].ground), <, ROUNDS);
		g_assert_cmpfloat (compare (world->ground, world->guests[2].ground), <, ROUNDS);
		lrg_ground_net_get_counters (world->net, NULL, NULL, &repairs);
		g_assert_cmpuint (repairs, ==, 0);
		g_rand_free (random);
		free_world (world);
	}
}

/* A guest with nothing: no page is larger than it may be, the nearest comes first */
static void
test_join (void)
{
	World    *world = make_world (3);
	gboolean  more = FALSE;
	GBytes   *bytes;
	guint     i, k;

	for (k = 0; k < 6; k++)
		for (i = 0; i < 180; i++)
		{
			(void) lrg_ground_press (world->ground, -15.0 + i / 6.0, 3.0 * k, 0.12, 0.1, 0.0, 4000.0);
			step (world);
		}
	steps (world, 60);
	world->budget = LRG_GROUND_NET_LEAST;
	world->at[0] = 14.0;
	world->at[1] = 15.0;
	join (world, 0);
	bytes = lrg_ground_net_build_page (world->net, 9, 14.0, 15.0, 1000.0, LRG_GROUND_NET_LEAST, &more);
	g_assert_nonnull (bytes);
	g_assert_true (more);
	g_bytes_unref (bytes);
	lrg_ground_net_forget (world->net, 9);

	for (i = 0; i < 5000 && compare (world->ground, world->guests[0].ground) > ROUNDS; i++)
	{
		step (world);
		if (i == 12)
		{
			g_assert_cmpfloat (fabs (lrg_ground_get_height (world->ground, 14.0, 15.0) - lrg_ground_get_height (world->guests[0].ground, 14.0, 15.0)), <, ROUNDS);
			g_assert_cmpfloat (fabs (lrg_ground_get_height (world->ground, -14.0, 0.0) - lrg_ground_get_height (world->guests[0].ground, -14.0, 0.0)), >, 0.005);
		}
	}
	g_assert_cmpuint (i, <, 5000);
	g_test_message ("somebody late: %u tiles in %.1f kB, %.1f s at 20 pages/s of %u bytes", lrg_ground_get_n_tiles (world->ground),
	                world->guests[0].bytes / 1e3, i / 60.0, world->budget);
	free_world (world);

	/* and nothing of what is far away */
	world = make_world (3);
	world->radius = 5.0;
	join (world, 0);
	(void) lrg_ground_dig (world->ground, 1.0, 1.0, 0.5, -0.2, NULL);
	(void) lrg_ground_dig (world->ground, 40.0, 1.0, 0.5, 0.6, NULL);
	steps (world, 300);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (world->guests[0].ground, 1.0, 1.0), lrg_ground_get_height (world->ground, 1.0, 1.0), ROUNDS);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (world->guests[0].ground, 40.0, 1.0), 0.8, 1e-6);
	world->at[0] = 40.0;
	steps (world, 300);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (world->guests[0].ground, 40.0, 1.0), lrg_ground_get_height (world->ground, 40.0, 1.0), ROUNDS);
	free_world (world);
}

/* Somebody dug on the guest's side only: found by the sums, and put right */
static void
test_repair (void)
{
	World  *world = make_world (4);
	guint64 found = 0, repaired = 0;
	guint   i;

	world->loss = 0.1;
	join (world, 0);
	for (i = 0; i < 90; i++)
	{
		drive (world->ground, i / 60.0);
		step (world);
	}
	steps (world, 600);
	g_assert_cmpfloat (compare (world->ground, world->guests[0].ground), <, ROUNDS);
	(void) lrg_ground_dig (world->guests[0].ground, 0.0, 0.75, 0.6, -0.3, NULL);
	g_assert_cmpfloat (compare (world->ground, world->guests[0].ground), >, 0.1);
	steps (world, 900);
	g_assert_cmpfloat (compare (world->ground, world->guests[0].ground), <, ROUNDS);
	lrg_ground_net_get_counters (world->guests[0].net, NULL, NULL, &found);
	lrg_ground_net_get_counters (world->net, NULL, NULL, &repaired);
	g_assert_cmpuint (found, >, 0);
	g_assert_cmpuint (repaired, >, 0);
	free_world (world);
}

static void
test_blast (void)
{
	const gdouble at[3] = { 3.0, 0.1, -2.0 }, wild[3] = { 3.0, NAN, -2.0 };
	World        *world = make_world (5);
	guint         i;

	world->loss = 0.3;
	world->twice = 0.3;
	world->late = 12;
	join (world, 0);
	g_assert_false (lrg_ground_net_tell_blast (world->net, wild, 1.0));
	g_assert_false (lrg_ground_net_tell_blast (world->net, at, 0.0));
	g_assert_false (lrg_ground_net_tell_blast (world->net, at, NAN));
	for (i = 0; i < 12; i++)
		g_assert_true (lrg_ground_net_tell_blast (world->net, at, 1.0 + i));
	steps (world, 110);
	/* each of them once, whatever got lost or came twice */
	g_assert_cmpuint (world->guests[0].blasts, ==, 12);
	g_assert_cmpfloat (world->guests[0].blast[0], ==, 3.0);
	g_assert_cmpfloat (world->guests[0].blast[1], ==, 0.1);
	g_assert_cmpfloat (world->guests[0].blast[2], ==, -2.0);
	g_assert_cmpfloat (world->guests[0].blast[3], ==, 12.0);
	/* who comes later does not hear it */
	steps (world, 60);
	join (world, 1);
	steps (world, 60);
	g_assert_cmpuint (world->guests[1].blasts, ==, 0);
	free_world (world);
}

/* A guest's say changes nothing but what it is sent itself */
static void
test_liar (void)
{
	World            *world = make_world (6);
	g_autoptr(GBytes) before = NULL, after = NULL, honest = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GRand)  random = g_rand_new_with_seed (77);
	guint64           rows = 0, now = 0;
	guint             i, k;

	join (world, 0);
	for (i = 0; i < 90; i++)
	{
		drive (world->ground, i / 60.0);
		step (world);
	}
	steps (world, 400);
	before = state_of (world->ground);
	/* a page that was never made */
	{
		const guint8 says[13] = { 'L', 'g', 1, 'A', 0xff, 0xff, 0, 0, 0, 0, 0, 0, 0 };

		honest = g_bytes_new (says, sizeof says);
		g_assert_false (lrg_ground_net_take_reply (world->net, 0, honest, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
		g_clear_error (&error);
		g_assert_false (lrg_ground_net_take_reply (world->net, 12345, honest, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
		g_clear_error (&error);
	}
	/* that all is wrong, again and again: a repair now and then is all it gets */
	lrg_ground_net_get_counters (world->net, NULL, &rows, NULL);
	for (i = 0; i < 600; i++)
	{
		guint8 says[13 + 64];

		memset (says, 0, sizeof says);
		memcpy (says, "Lg\1A", 4);
		says[4] = 1;
		says[12] = 8;
		for (k = 0; k < 8; k++)
		{
			const gint32 x = (gint32) k / 2 - 3, z = (gint32) (k % 2) - 1;

			memcpy (says + 13 + 8 * k, &x, 4);
			memcpy (says + 17 + 8 * k, &z, 4);
		}
		g_clear_pointer (&honest, g_bytes_unref);
		honest = g_bytes_new (says, sizeof says);
		g_assert_true (lrg_ground_net_take_reply (world->net, 0, honest, &error));
		step (world);
	}
	lrg_ground_net_get_counters (world->net, NULL, &now, NULL);
	g_assert_cmpuint (now - rows, <, 3 * 32 * lrg_ground_get_n_tiles (world->ground));
	/* noise */
	for (i = 0; i < 5000; i++)
	{
		guint8 noise[40];
		guint  size = (guint) g_rand_int_range (random, 0, 41);

		for (k = 0; k < size; k++)
			noise[k] = (guint8) g_rand_int_range (random, 0, 256);
		if (i % 2 == 0 && size > 4)
			memcpy (noise, "Lg\1A", 4);
		g_clear_pointer (&honest, g_bytes_unref);
		honest = g_bytes_new (noise, size);
		(void) lrg_ground_net_take_reply (world->net, i % 3, honest, NULL);
	}
	after = state_of (world->ground);
	g_assert_true (g_bytes_equal (before, after));
	free_world (world);
}

/* Damaged pages: refused without a change, or, where a number is only another one, laid down
 * with books that are right */
static void
test_fuzz (void)
{
	const guint          rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 200 : 6000;
	const gdouble        at[3] = { 1.0, 2.0, 3.0 };
	World               *world = make_world (7);
	g_autoptr(GPtrArray) pages = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	g_autoptr(GRand)     random = g_rand_new_with_seed (8);
	g_autoptr(GError)    error = NULL;
	guint                i, refused = 0, taken = 0;

	for (i = 0; i < 400; i++)
	{
		if (i < 90)
			drive (world->ground, i / 60.0);
		if (i == 100)
			g_assert_true (lrg_ground_net_tell_blast (world->net, at, 1.0));
		step (world);
		if (i % 3 == 0)
		{
			GBytes *page = lrg_ground_net_build_page (world->net, 0, 0.0, 0.0, 100.0, 1400, NULL);

			if (page != NULL)
				g_ptr_array_add (pages, page);
		}
	}
	g_assert_cmpuint (pages->len, >, 8);
	for (i = 0; i < rounds; i++)
	{
		GBytes                  *page = (GBytes *) g_ptr_array_index (pages, i % pages->len);
		g_autoptr(LrgGround)     ground = make_ground ();
		g_autoptr(LrgGroundNet)  net = lrg_ground_net_new (ground, FALSE);
		gsize                    size = 0;
		gconstpointer            data = g_bytes_get_data (page, &size);
		g_autofree guint8       *bad = (guint8 *) g_memdup2 (data, size);
		g_autoptr(GBytes)        bytes = NULL;
		guint                    n = (guint) g_rand_int_range (random, 1, 4);

		if (i % 5 == 0)
			size = (gsize) g_rand_int_range (random, 0, (gint) size);
		for (; n > 0 && size > 0 && i % 5 != 0; n--)
			bad[g_rand_int_range (random, 0, i % 2 == 0 ? MIN ((gint) size, 60) : (gint) size)] = (guint8) g_rand_int_range (random, 0, 256);
		bytes = g_bytes_new (bad, size);
		if (lrg_ground_net_take_page (net, bytes, i % 2 == 0 ? &error : NULL))
		{
			g_assert_no_error (error);
			taken++;
		}
		else
		{
			if (i % 2 == 0)
				g_assert_nonnull (error);
			g_clear_error (&error);
			g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
			g_assert_null (lrg_ground_net_make_reply (net));
			refused++;
		}
		g_assert_true (lrg_ground_balances (ground));
	}
	g_test_message ("%u refused, %u taken", refused, taken);
	g_assert_cmpuint (refused, >, rounds / 2);

	/* another version is said to be one */
	{
		const guint8            other[14] = { 'L', 'g', 2, 'P', 1 }, reply[13] = { 'L', 'g', 2, 'A' };
		g_autoptr(GBytes)       bytes = g_bytes_new (other, sizeof other), back = g_bytes_new (reply, sizeof reply);
		g_autoptr(LrgGround)    ground = make_ground ();
		g_autoptr(LrgGroundNet) net = lrg_ground_net_new (ground, FALSE);

		g_assert_false (lrg_ground_net_take_page (net, bytes, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
		g_clear_error (&error);
		g_assert_false (lrg_ground_net_take_reply (world->net, 0, back, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
		g_clear_error (&error);
		/* and no message of the other direction is taken */
		g_assert_false (lrg_ground_net_take_reply (world->net, 0, (GBytes *) g_ptr_array_index (pages, 0), &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	}
	free_world (world);
}

/* The host's ground is the same to the bit with and without; two runs send the same */
static void
test_same (void)
{
	g_autoptr(LrgGround) alone = make_ground ();
	GBytes              *ends[2] = { NULL, NULL };
	g_autoptr(GBytes)    bare = NULL, host = NULL;
	gsize                sent[2] = { 0, 0 };
	guint                run, i;

	for (run = 0; run < 2; run++)
	{
		World *world = make_world (9);

		world->loss = 0.1;
		world->late = 9;
		join (world, 0);
		for (i = 0; i < 300; i++)
		{
			if (i < 90)
				drive (world->ground, i / 60.0);
			step (world);
			if (run == 0)
			{
				if (i < 90)
					drive (alone, i / 60.0);
				(void) lrg_ground_step (alone, 1.0 / 60.0);
			}
		}
		if (run == 0)
		{
			bare = state_of (alone);
			host = state_of (world->ground);
			g_assert_true (g_bytes_equal (bare, host));
		}
		ends[run] = state_of (world->guests[0].ground);
		sent[run] = world->guests[0].bytes;
		free_world (world);
	}
	g_assert_true (g_bytes_equal (ends[0], ends[1]));
	g_assert_cmpuint (sent[0], ==, sent[1]);
	g_clear_pointer (&ends[0], g_bytes_unref);
	g_clear_pointer (&ends[1], g_bytes_unref);
}

/* What it costs; only the bound of bytes is asserted. */
static void
test_cost (void)
{
	World            *world = make_world (10);
	g_autoptr(GTimer) timer = g_timer_new ();
	gdouble           update, page;
	guint             i, k;

	join (world, 0);
	for (i = 0; i < 600; i++)
	{
		/* four wheels that dance on their springs, and a driver who weaves: no two columns
		 * of a rut are alike */
		for (k = 0; k < 4; k++)
		{
			const gdouble x = -8.0 + i / 6.0 + (k < 2 ? 2.6 : 0.0);

			(void) lrg_ground_press (world->ground, x, (k % 2 == 0 ? -0.75 : 0.75) + 0.5 * sin (0.2 * x), 0.12, 0.1, 0.0,
			                         g_rand_double_range (world->random, 2500.0, 5500.0));
		}
		step (world);
	}
	g_test_message ("ruts of a car at 10 m/s on a grid of %.0f cm: %.0f B/s down, %.0f B/s up, largest page %u",
	                100.0 * CELL, world->guests[0].bytes / 10.0, world->guests[0].replied / 10.0, (guint) world->guests[0].largest);
	g_assert_cmpfloat (world->guests[0].bytes / 10.0, <, 12000.0);
	steps (world, 600);
	world->guests[0].bytes = 0;
	steps (world, 600);
	g_test_message ("at rest: %.0f B/s", world->guests[0].bytes / 10.0);
	g_assert_cmpfloat (world->guests[0].bytes / 10.0, <, 300.0);

	g_timer_start (timer);
	for (i = 0; i < 200; i++)
		lrg_ground_net_update (world->net);
	update = g_timer_elapsed (timer, NULL) / 200.0;
	g_timer_start (timer);
	for (i = 0; i < 20; i++)
		g_bytes_unref (lrg_ground_net_build_page (world->net, 100u + i, 0.0, 0.0, 1000.0, 1400, NULL));
	page = g_timer_elapsed (timer, NULL) / 20.0;
	g_test_message ("%u tiles: an update at rest %.4f ms, the first page of a guest %.3f ms", lrg_ground_get_n_tiles (world->ground), 1e3 * update, 1e3 * page);
	free_world (world);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/ground-net/basics", test_basics);
	g_test_add_func ("/ground-net/network", test_network);
	g_test_add_func ("/ground-net/join", test_join);
	g_test_add_func ("/ground-net/repair", test_repair);
	g_test_add_func ("/ground-net/blast", test_blast);
	g_test_add_func ("/ground-net/liar", test_liar);
	g_test_add_func ("/ground-net/fuzz", test_fuzz);
	g_test_add_func ("/ground-net/same", test_same);
	g_test_add_func ("/ground-net/cost", test_cost);

	return g_test_run ();
}
