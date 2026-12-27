/* test-herd.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Creatures that go together: how herds form, part and meet, how they run, hunt, keep out
 * of each other's way, and how they go on after they were saved.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define DT      (1.0 / 30.0)
#define SPACING 3.0

static LrgLife *
make_life (gdouble group)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(LrgOutdoors)   outdoors = NULL;
	g_autoptr(LrgSpecies)    deer = lrg_species_new ("deer");
	g_autoptr(LrgSpecies)    wolf = lrg_species_new ("wolf");
	const gchar *const       grass[] = { "grass", NULL };
	const gchar *const       meat[] = { "deer", NULL };
	LrgLife                 *life;

	g_assert_true (lrg_world_clock_set_date (clock, 2026, 6, 15, 12.0));
	outdoors = lrg_outdoors_new (clock);
	life = lrg_life_new (outdoors);
	lrg_species_set_food (deer, grass);
	lrg_species_set_food (wolf, meat);
	g_assert_true (lrg_species_set_number (deer, "spacing", SPACING, NULL));
	g_assert_true (lrg_species_set_number (deer, "group", group, NULL));
	g_assert_true (lrg_species_set_number (wolf, "bite", 240.0, NULL));
	g_assert_true (lrg_species_set_number (wolf, "mass", 40.0, NULL));
	g_assert_true (lrg_species_set_number (wolf, "run", 16.0, NULL));
	g_assert_true (lrg_species_set_number (wolf, "endurance", 600.0, NULL));
	g_assert_true (lrg_life_add_species (life, deer, NULL));
	g_assert_true (lrg_life_add_species (life, wolf, NULL));
	return life;
}

static guint
add (LrgLife     *life,
     const gchar *species,
     gdouble      x,
     gdouble      z)
{
	const gdouble at[3] = { x, 0.0, z };
	GError       *error = NULL;
	const guint   id = lrg_life_add (life, species, NULL, at, &error);

	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	/* nothing on its mind but company */
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_FOOD, 0.0));
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_WATER, 0.0));
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_SLEEP, 0.0));
	return id;
}

static LrgLifeReading
look_at (LrgLife *life,
         guint    id)
{
	LrgLifeReading reading;

	g_assert_true (lrg_life_read (life, id, &reading));
	return reading;
}

static void
go_on (LrgLife *life,
       gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / DT + 0.5); i++)
		lrg_life_step (life, DT);
}

/* @n of them, @wide apart in rows, from @x on. */
static void
add_many (LrgLife *life,
          guint    n,
          gdouble  x,
          gdouble  wide)
{
	const guint row = (guint) ceil (sqrt ((gdouble) n));
	guint       i;

	for (i = 0; i < n; i++)
		(void) add (life, "deer", x + wide * (gdouble) (i % row), wide * (gdouble) (i / row));
}

static guint
count_herds (LrgLife *life)
{
	g_autoptr(GArray) all = lrg_life_list (life);
	guint             n = 0;
	guint             i;

	for (i = 0; i < all->len; i++)
	{
		const LrgLifeReading one = look_at (life, g_array_index (all, guint, i));

		n += one.alive && one.herd == g_array_index (all, guint, i) ? 1 : 0;
	}
	return n;
}

static gdouble
find_far (const gdouble *a,
          const gdouble *b)
{
	return sqrt ((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static void
find_place (LrgLife *life,
            guint    id,
            gdouble *out)
{
	const LrgLifeReading one = look_at (life, id);

	memcpy (out, one.position, sizeof one.position);
}

static gdouble
find_apart (LrgLife *life,
            guint    a,
            guint    b)
{
	const LrgLifeReading one = look_at (life, a);
	const LrgLifeReading other = look_at (life, b);

	return find_far (one.position, other.position);
}

/* The largest distance to the middle, and the smallest between two. */
static gdouble
measure (LrgLife *life,
         guint    of,
         gdouble *nearest)
{
	g_autoptr(GArray) herd = lrg_life_list_herd (life, of);
	gdouble           middle[3] = { 0.0, 0.0, 0.0 };
	gdouble           wide = 0.0;
	guint             i;
	guint             k;

	*nearest = G_MAXDOUBLE;
	for (i = 0; i < herd->len; i++)
	{
		const LrgLifeReading one = look_at (life, g_array_index (herd, guint, i));

		middle[0] += one.position[0] / herd->len;
		middle[2] += one.position[2] / herd->len;
		for (k = 0; k < i; k++)
			*nearest = MIN (*nearest, find_apart (life, g_array_index (herd, guint, i), g_array_index (herd, guint, k)));
	}
	for (i = 0; i < herd->len; i++)
	{
		gdouble at[3];

		find_place (life, g_array_index (herd, guint, i), at);
		wide = MAX (wide, find_far (at, middle));
	}
	return wide;
}

/* Twenty become one herd, stay one for ten minutes, and nobody stands in another. */
static void
test_together (void)
{
	g_autoptr(LrgLife) life = make_life (30.0);
	g_autoptr(GArray)  herd = NULL;
	gdouble            wide = 0.0;
	gdouble            near = G_MAXDOUBLE;
	gdouble            went = 0.0;
	gdouble            first[3];
	guint              i;

	add_many (life, 20, 0.0, 6.0);
	go_on (life, 60.0);
	g_assert_cmpuint (count_herds (life), ==, 1);
	find_place (life, 1, first);
	for (i = 0; i < 540; i++)
	{
		gdouble nearest;
		gdouble at[3];

		go_on (life, 1.0);
		wide = MAX (wide, measure (life, 1, &nearest));
		near = MIN (near, nearest);
		find_place (life, 1, at);
		went = MAX (went, find_far (at, first));
	}
	g_test_message ("widest %.1f m, nearest %.2f m, went %.0f m", wide, near, went);
	herd = lrg_life_list_herd (life, 5);
	g_assert_cmpuint (herd->len, ==, 20);
	g_assert_cmpfloat (wide, <, 60.0);
	g_assert_cmpfloat (near, >, 0.5);
	g_assert_cmpfloat (went, >, 5.0);
}

/* Two in the very same spot part, and so do two of a kind that wants no company. */
static void
test_same_spot (void)
{
	g_autoptr(LrgLife)    life = make_life (30.0);
	g_autoptr(LrgSpecies) cat = lrg_species_new ("cat");
	guint                 a = add (life, "deer", 0.0, 0.0);
	guint                 b = add (life, "deer", 0.0, 0.0);
	guint                 c;
	guint                 d;

	g_assert_true (lrg_species_set_number (cat, "company", 0.0, NULL));
	g_assert_true (lrg_life_add_species (life, cat, NULL));
	c = add (life, "cat", 100.0, 0.0);
	d = add (life, "cat", 100.0, 0.0);
	go_on (life, 20.0);
	g_assert_cmpfloat (find_apart (life, a, b), >, 0.5);
	g_assert_cmpuint (look_at (life, a).herd, ==, look_at (life, b).herd);
	g_assert_cmpfloat (find_apart (life, c, d), >, 0.3);
	g_assert_cmpuint (look_at (life, c).herd, ==, c);
	g_assert_cmpuint (look_at (life, d).herd, ==, d);
}

/* No herd is larger than its kind wants; without room there are several. */
static void
test_size (void)
{
	g_autoptr(LrgLife) life = make_life (5.0);
	guint              i;

	add_many (life, 17, 0.0, 5.0);
	go_on (life, 120.0);
	for (i = 1; i <= 17; i++)
	{
		g_autoptr(GArray) herd = lrg_life_list_herd (life, i);

		g_assert_cmpuint (herd->len, >=, 1);
		g_assert_cmpuint (herd->len, <=, 5);
	}
	g_assert_cmpuint (count_herds (life), >=, 4);
	g_assert_cmpuint (count_herds (life), <=, 7);
}

/* Half of them are put far away: two herds.  Back again: one.  And when the leader dies or
 * is gone the others stay together. */
static void
test_part_and_meet (void)
{
	g_autoptr(LrgLife) life = make_life (30.0);
	const gdouble      still[3] = { 0.0, 0.0, 0.0 };
	const gdouble      ahead[3] = { 0.0, 0.0, -1.0 };
	g_autoptr(GArray)  none = NULL;
	guint              leader;
	guint              i;

	add_many (life, 12, 0.0, 5.0);
	go_on (life, 40.0);
	g_assert_cmpuint (count_herds (life), ==, 1);
	for (i = 7; i <= 12; i++)
	{
		gdouble to[3];

		find_place (life, i, to);
		to[0] += 1000.0;
		g_assert_true (lrg_life_put (life, i, to, still, ahead));
	}
	go_on (life, 60.0);
	g_assert_cmpuint (count_herds (life), ==, 2);
	g_assert_cmpuint (look_at (life, 7).herd, !=, look_at (life, 1).herd);
	for (i = 7; i <= 12; i++)
	{
		gdouble to[3];

		find_place (life, i, to);
		to[0] -= 960.0;
		g_assert_true (lrg_life_put (life, i, to, still, ahead));
	}
	go_on (life, 60.0);
	g_assert_cmpuint (count_herds (life), ==, 1);

	leader = look_at (life, 1).herd;
	g_assert_false (lrg_life_hurt (life, leader, 1.0, NULL, 0, NULL));
	go_on (life, 30.0);
	g_assert_false (look_at (life, leader).alive);
	g_assert_cmpuint (count_herds (life), ==, 1);
	none = lrg_life_list_herd (life, leader);
	g_assert_cmpuint (none->len, ==, 0);
	leader = look_at (life, leader == 1 ? 2 : 1).herd;
	g_assert_true (lrg_life_remove (life, leader));
	go_on (life, 30.0);
	g_assert_cmpuint (count_herds (life), ==, 1);
	g_clear_pointer (&none, g_array_unref);
	none = lrg_life_list_herd (life, 999);
	g_assert_cmpuint (none->len, ==, 0);
}

/* A wolf comes: they run from it, and the same way. */
static void
test_run (void)
{
	g_autoptr(LrgLife) life = make_life (30.0);
	gdouble            nearest;
	gdouble            at[3];
	gdouble            sum[2] = { 0.0, 0.0 };
	gdouble            speed = 0.0;
	guint              wolf;
	guint              n = 0;
	guint              i;

	add_many (life, 10, 0.0, 4.0);
	go_on (life, 30.0);
	find_place (life, 1, at);
	wolf = add (life, "wolf", at[0] + 35.0, at[2]);
	g_assert_true (lrg_life_set_need (life, wolf, LRG_LIFE_NEED_FOOD, 40.0));
	go_on (life, 5.0);
	for (i = 1; i <= 10; i++)
	{
		const LrgLifeReading one = look_at (life, i);

		if (one.action != LRG_LIFE_ACTION_FLEE)
			continue;
		n++;
		sum[0] += one.velocity[0];
		sum[1] += one.velocity[2];
		speed += sqrt (one.velocity[0] * one.velocity[0] + one.velocity[2] * one.velocity[2]);
	}
	g_test_message ("%u run, together %.2f", n, sqrt (sum[0] * sum[0] + sum[1] * sum[1]) / speed);
	g_assert_cmpuint (n, >=, 6);
	/* 1 is all in one direction */
	g_assert_cmpfloat (sqrt (sum[0] * sum[0] + sum[1] * sum[1]) / speed, >, 0.8);
	go_on (life, 15.0);
	g_assert_cmpfloat (measure (life, look_at (life, 2).herd, &nearest), <, 200.0);
}

/* A pack goes after one deer, not each after its own. */
static void
test_pack (void)
{
	g_autoptr(LrgLife) life = make_life (30.0);
	guint              wolves[4];
	guint              same = 0;
	guint              seen = 0;
	guint              i;
	guint              k;

	for (i = 0; i < 4; i++)
		wolves[i] = add (life, "wolf", 4.0 * (gdouble) i, 0.0);
	go_on (life, 20.0);
	g_assert_cmpuint (look_at (life, wolves[3]).herd, ==, look_at (life, wolves[0]).herd);
	/* one to each side of them */
	(void) add (life, "deer", 60.0, 10.0);
	(void) add (life, "deer", -50.0, 5.0);
	(void) add (life, "deer", 5.0, 60.0);
	for (i = 0; i < 4; i++)
		g_assert_true (lrg_life_set_need (life, wolves[i], LRG_LIFE_NEED_FOOD, 40.0));
	for (k = 0; k < 20; k++)
	{
		const LrgLifeReading first = look_at (life, look_at (life, wolves[0]).herd);

		go_on (life, 0.5);
		for (i = 0; i < 4 && first.action == LRG_LIFE_ACTION_HUNT; i++)
		{
			const LrgLifeReading one = look_at (life, wolves[i]);

			seen += one.action == LRG_LIFE_ACTION_HUNT ? 1 : 0;
			same += one.action == LRG_LIFE_ACTION_HUNT && one.target == first.target ? 1 : 0;
		}
	}
	g_test_message ("%u of %u after the same", same, seen);
	g_assert_cmpuint (seen, >, 20);
	g_assert_cmpfloat ((gdouble) same / seen, >, 0.8);
}

/* Saved at any time they go on as if they had not been. */
static void
test_saved (void)
{
	g_autoptr(LrgLife) life = make_life (8.0);
	g_autoptr(LrgLife) other = make_life (8.0);
	guint              i;

	add_many (life, 14, 0.0, 5.0);
	(void) add (life, "wolf", 60.0, 0.0);
	for (i = 0; i < 60; i++)
	{
		g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) one = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) two = lrg_state_buffer_new ();
		g_autoptr(GBytes)         a = NULL;
		g_autoptr(GBytes)         b = NULL;

		if (i == 30)
			g_assert_true (lrg_life_set_need (life, 15, LRG_LIFE_NEED_FOOD, 40.0));
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (life), state);
		lrg_state_buffer_rewind (state);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), state, NULL));
		g_assert_cmpuint (look_at (other, 3).herd, ==, look_at (life, 3).herd);
		go_on (life, 0.7);
		go_on (other, 0.7);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (life), one);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (other), two);
		a = lrg_state_buffer_to_bytes (one);
		b = lrg_state_buffer_to_bytes (two);
		g_assert_true (g_bytes_equal (a, b));
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/herd/together", test_together);
	g_test_add_func ("/herd/same-spot", test_same_spot);
	g_test_add_func ("/herd/size", test_size);
	g_test_add_func ("/herd/part-and-meet", test_part_and_meet);
	g_test_add_func ("/herd/run", test_run);
	g_test_add_func ("/herd/pack", test_pack);
	g_test_add_func ("/herd/saved", test_saved);
	return g_test_run ();
}
