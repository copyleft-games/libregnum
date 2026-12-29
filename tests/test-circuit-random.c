/* test-circuit-random.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCircuit on networks nobody drew: against a plain dense solver, by Kirchhoff's
 * laws, by its energy, and against itself with the parts in another order.
 */

#include <float.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

typedef struct
{
	guint          n;
	guint          n_parts;
	LrgCircuitPart parts[160];
} Net;

static void
make_net (Net   *net,
          GRand *rand)
{
	const gboolean plain = g_rand_boolean (rand);
	guint          i;

	net->n = (guint) g_rand_int_range (rand, 1, 40);
	net->n_parts = (guint) g_rand_int_range (rand, 1, 160);
	for (i = 0; i < net->n_parts; i++)
	{
		LrgCircuitPart *p = &net->parts[i];
		const gint      what = g_rand_int_range (rand, 0, 12);

		memset (p, 0, sizeof *p);
		/* 1 is the first node here, 0 the earth; most are neighbours, as in life */
		p->a = (guint) g_rand_int_range (rand, 0, (gint) net->n + 1);
		do
			p->b = g_rand_boolean (rand) ? (guint) g_rand_int_range (rand, 0, (gint) net->n + 1) : MIN (p->a + 1, net->n);
		while (p->b == p->a && net->n > 0 && (p->b = (p->a + 1) % (net->n + 1)) == p->a);
		p->ohms = pow (10.0, g_rand_double_range (rand, -3.0, 5.0));
		if (what == 0)
		{
			p->kind = LRG_CIRCUIT_KIND_SOURCE;
			p->volts = g_rand_double_range (rand, -400.0, 400.0);
			p->hertz = 50.0;
		}
		else if (what == 1)
			p->open = TRUE;
		else if (what == 2 && net->n >= 3 && !plain)
		{
			p->kind = LRG_CIRCUIT_KIND_TRANSFORMER;
			p->c = (guint) g_rand_int_range (rand, 0, (gint) net->n + 1);
			p->d = (p->c + 1) % (net->n + 1);
			p->ratio = pow (10.0, g_rand_double_range (rand, -1.3, 1.3));
			p->volts = 230.0;
			p->watts = 5.0;
		}
	}
}

/* Gauss with pivots, the plainest there is, in long numbers. */
static void
solve_dense (const Net   *net,
             long double *v)
{
	const guint             n = net->n + 1;
	g_autofree long double *m = g_new0 (long double, n * (n + 1));
	guint                   i;
	guint                   j;
	guint                   k;

#define M(r, c) m[(r) * (n + 1) + (c)]
	for (i = 0; i < net->n_parts; i++)
	{
		const LrgCircuitPart *p = &net->parts[i];
		const long double     g = 1.0L / MAX (p->ohms, LRG_CIRCUIT_LEAST_OHMS);

		if (p->open)
			continue;
		M (p->a, p->a) += g;
		M (p->b, p->b) += g;
		M (p->a, p->b) -= g;
		M (p->b, p->a) -= g;
		if (p->kind == LRG_CIRCUIT_KIND_SOURCE)
		{
			M (p->a, n) += g * p->volts;
			M (p->b, n) -= g * p->volts;
		}
	}
	/* the earth is 0; so is whatever is left without a pivot */
	for (k = 0; k <= n; k++)
		M (0, k) = 0.0L;
	for (k = 0; k < n; k++)
		M (k, 0) = 0.0L;
	M (0, 0) = 1.0L;
	for (k = 0; k < n; k++)
	{
		guint best = k;

		for (i = k; i < n; i++)
			if (fabsl (M (i, k)) > fabsl (M (best, k)))
				best = i;
		for (j = 0; best != k && j <= n; j++)
		{
			const long double t = M (k, j);

			M (k, j) = M (best, j);
			M (best, j) = t;
		}
		if (fabsl (M (k, k)) < 1e-13L)
		{
			for (j = 0; j <= n; j++)
				M (k, j) = 0.0L;
			M (k, k) = 1.0L;
			continue;
		}
		for (i = 0; i < n; i++)
			if (i != k && M (i, k) != 0.0L)
			{
				const long double f = M (i, k) / M (k, k);

				for (j = k; j <= n; j++)
					M (i, j) -= f * M (k, j);
			}
	}
	for (k = 0; k < n; k++)
		v[k] = M (k, n) / M (k, k);
#undef M
}

/* Whether a transformer works depends on what feeds it, which the dense solver does
 * not know: nets with one are held to Kirchhoff and their energy only. */
static gboolean
is_plain (const Net *net)
{
	guint i;

	for (i = 0; i < net->n_parts; i++)
		if (net->parts[i].kind == LRG_CIRCUIT_KIND_TRANSFORMER)
			return FALSE;
	return TRUE;
}

static LrgCircuit *
build (const Net   *net,
       const guint *order,
       guint       *nodes,
       guint       *ids)
{
	LrgCircuit *c = lrg_circuit_new ();
	guint       i;

	nodes[0] = 0;
	for (i = 1; i <= net->n; i++)
		nodes[i] = lrg_circuit_add_node (c);
	for (i = 0; i < net->n_parts; i++)
	{
		const guint       k = order != NULL ? order[i] : i;
		LrgCircuitPart    p = net->parts[k];
		g_autoptr(GError) error = NULL;

		p.a = nodes[p.a];
		p.b = nodes[p.b];
		p.c = nodes[p.c];
		p.d = nodes[p.d];
		ids[k] = lrg_circuit_add (c, &p, &error);
		g_assert_no_error (error);
	}
	return c;
}

static void
test_nets (void)
{
	const guint32 seed = (guint32) g_test_rand_int ();
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	guint         round;
	guint         compared = 0;
	gdouble       worst[3] = { 0.0, 0.0, 0.0 };

	g_test_message ("seed %u", seed);
	for (round = 0; round < 2000; round++)
	{
		Net                    net;
		guint                  nodes[2][41];
		guint                  ids[2][160];
		guint                  order[160];
		gdouble                left[41] = { 0.0 };
		gdouble                could[41] = { 0.0 };
		gdouble                carried = 1.0;
		gdouble                power = 0.0;
		gdouble                moved = 100.0;
		long double            v[41];
		g_autoptr(LrgCircuit)  c = NULL;
		g_autoptr(LrgCircuit)  d = NULL;
		guint                  i;

		make_net (&net, rand);
		c = build (&net, NULL, nodes[0], ids[0]);
		g_assert_true (lrg_circuit_solve (c));
		for (i = 0; i < net.n_parts; i++)
		{
			const LrgCircuitPart *p = &net.parts[i];
			LrgCircuitReading     r;

			g_assert_true (lrg_circuit_read (c, ids[0][i], &r));
			g_assert_true (isfinite (r.amps) && isfinite (r.volts));
			if (r.closed)
			{
				/* what each end could carry at the voltages there are */
				const guint   e[4] = { p->a, p->b, p->c, p->d };
				const gdouble w[4] = { MAX (p->ratio, 1.0), MAX (p->ratio, 1.0), 1.0, 1.0 };
				gdouble       all = fabs (p->volts);
				guint         k;
				guint         n_ends = p->kind == LRG_CIRCUIT_KIND_TRANSFORMER ? 4 : 2;

				for (k = 0; k < n_ends; k++)
					all += w[k] * fabs (lrg_circuit_get_volts (c, nodes[0][e[k]], lrg_circuit_are_joined (c, nodes[0][e[k]], 0) ? 0 : nodes[0][1]));
				for (k = 0; k < n_ends; k++)
					could[e[k]] += w[k] * all / p->ohms;
			}
			left[p->a] += r.amps;
			left[p->b] -= r.amps;
			left[p->c] += r.second_amps;
			left[p->d] -= r.second_amps;
			carried = MAX (carried, fabs (r.amps));
			power += r.watts;
			moved += fabs (r.watts);
		}
		/* Kirchhoff's first law, and that what is given is taken: his second follows
		 * from there being voltages at nodes.  What is left is measured by what the parts
		 * there could carry: 400 V at 1e5 S are right to 1e-8 A, whatever flows. */
		for (i = 1; i <= net.n; i++)
			worst[0] = MAX (worst[0], fabs (left[i]) / (could[i] + 1.0));
		worst[1] = MAX (worst[1], fabs (power) / moved);
		if (is_plain (&net))
		{
			gdouble most = 1.0;

			solve_dense (&net, v);
			for (i = 1; i <= net.n; i++)
				most = MAX (most, (gdouble) fabsl (v[i]));
			for (i = 1; i <= net.n; i++)
				if (lrg_circuit_are_joined (c, nodes[0][i], 0))
				{
					const gdouble off = fabs (lrg_circuit_get_volts (c, nodes[0][i], 0) - (gdouble) v[i]) / most;

					if (off > 1e-6)
						g_error ("seed %u, round %u, node %u of %u: %g instead of %Lg", seed, round, i, net.n, lrg_circuit_get_volts (c, nodes[0][i], 0), v[i]);
					worst[2] = MAX (worst[2], off);
					compared++;
				}
		}
		/* in another order */
		for (i = 0; i < net.n_parts; i++)
			order[i] = i;
		for (i = net.n_parts; i > 1; i--)
		{
			const guint k = (guint) g_rand_int_range (rand, 0, (gint) i);
			const guint t = order[k];

			order[k] = order[i - 1];
			order[i - 1] = t;
		}
		d = build (&net, order, nodes[1], ids[1]);
		for (i = 0; i < net.n_parts; i++)
		{
			LrgCircuitReading r;
			LrgCircuitReading s;

			(void) lrg_circuit_read (c, ids[0][i], &r);
			(void) lrg_circuit_read (d, ids[1][i], &s);
			/* 1e-16 of 400 V at 1000 S is 4e-11 A, whatever flows */
			g_assert_cmpfloat (fabs (r.amps - s.amps), <=, 1e-7 * carried + 1e-8);
		}
	}
	g_test_message ("left at a node %.2g, power %.2g, against the dense one %.2g (%u nodes)", worst[0], worst[1], worst[2], compared);
	g_assert_cmpuint (compared, >, 1000);
	g_assert_cmpfloat (worst[0], <, 1e-9);
	g_assert_cmpfloat (worst[1], <, 1e-8);
}

/* Up to five changes at a time, of switches, ohms and volts: the same as one built like that from the start. */
static void
test_switching (void)
{
	const guint32    seed = (guint32) g_test_rand_int ();
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	guint            round;
	guint            step;

	g_test_message ("seed %u", seed);
	for (round = 0; round < 40; round++)
	{
		Net                   net;
		guint                 nodes[2][41];
		guint                 ids[2][160];
		g_autoptr(LrgCircuit) c = NULL;

		make_net (&net, rand);
		c = build (&net, NULL, nodes[0], ids[0]);
		for (step = 0; step < 25; step++)
		{
			g_autoptr(LrgCircuit) d = NULL;
			gint                  changes = g_rand_int_range (rand, 1, 6);
			guint                 i;

			while (changes-- > 0)
			{
				const guint     k = (guint) g_rand_int_range (rand, 0, (gint) net.n_parts);
				LrgCircuitPart *p = &net.parts[k];
				const gint      what = g_rand_int_range (rand, 0, 3);

				if (what == 0 && p->kind != LRG_CIRCUIT_KIND_TRANSFORMER)
				{
					p->ohms = pow (10.0, g_rand_double_range (rand, -3.0, 5.0));
					g_assert_true (lrg_circuit_set_ohms (c, ids[0][k], p->ohms));
				}
				else if (what == 1 && p->kind == LRG_CIRCUIT_KIND_SOURCE)
				{
					p->volts = g_rand_double_range (rand, -400.0, 400.0);
					g_assert_true (lrg_circuit_set_volts (c, ids[0][k], p->volts));
				}
				else
				{
					p->open = !p->open;
					g_assert_true (lrg_circuit_set_closed (c, ids[0][k], !p->open));
				}
			}
			d = build (&net, NULL, nodes[1], ids[1]);
			for (i = 0; i < net.n_parts; i++)
			{
				LrgCircuitReading r;
				LrgCircuitReading s;

				(void) lrg_circuit_read (c, ids[0][i], &r);
				(void) lrg_circuit_read (d, ids[1][i], &s);
				/* the same equations in the same order: the same bits */
				if (r.amps != s.amps || r.volts != s.volts)
					g_error ("seed %u, round %u, step %u, part %u: %.17g and %.17g A", seed, round, step, i, r.amps, s.amps);
			}
		}
	}
}

/* Milliohms beside megohms: the hand on a cable that carries a thousand amperes. */
static void
test_scales (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const guint           q = lrg_circuit_add_node (c);
	guint                 hand;
	guint                 leak;
	LrgCircuitReading     r;

	(void) lrg_circuit_add_source (c, p, 0, 230.0, 0.1, 50.0);
	(void) lrg_circuit_add_resistor (c, p, q, 1e-5);
	(void) lrg_circuit_add_resistor (c, q, 0, 0.1);
	hand = lrg_circuit_add_resistor (c, q, 0, 2000.0);
	leak = lrg_circuit_add_resistor (c, q, 0, 5e7);
	(void) lrg_circuit_read (c, hand, &r);
	g_assert_cmpfloat (fabs (r.amps * 2000.0 / 114.99 - 1.0), <, 1e-3);
	(void) lrg_circuit_read (c, leak, &r);
	g_assert_cmpfloat (fabs (r.amps * 5e7 / 114.99 - 1.0), <, 1e-3);
	g_assert_cmpuint (lrg_circuit_add_resistor (c, p, q, INFINITY), !=, 0);
	g_assert_true (lrg_circuit_solve (c));
}

/* What a house of 500 parts takes; printed, not asserted. */
static void
test_pace (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	guint                 last[25];
	guint                 lights[200];
	guint                 feed = lrg_circuit_add_node (c);
	guint                 back = lrg_circuit_add_node (c);
	guint                 i;
	guint                 n = 0;
	gint64                began;

	(void) lrg_circuit_add_source (c, feed, 0, 230.0, 0.1, 50.0);
	(void) lrg_circuit_add_resistor (c, back, 0, 0.05);
	for (i = 0; i < 25; i++)
		last[i] = feed;
	for (i = 0; i < 160; i++)
	{
		const guint node = lrg_circuit_add_node (c);
		const guint other = lrg_circuit_add_node (c);

		(void) lrg_circuit_add_resistor (c, last[i % 25], node, 0.05);
		(void) lrg_circuit_add_resistor (c, back, other, 0.05);
		lights[n++] = lrg_circuit_add_resistor (c, node, other, 500.0 + i);
		last[i % 25] = node;
	}
	(void) lrg_circuit_solve (c);
	began = g_get_monotonic_time ();
	for (i = 0; i < 2000; i++)
	{
		(void) lrg_circuit_set_closed (c, lights[i % n], i / n % 2 == 1);
		lrg_circuit_step (c, 0.016);
	}
	g_test_message ("switching: %.1f us a step", (gdouble) (g_get_monotonic_time () - began) / 2000.0);
	began = g_get_monotonic_time ();
	for (i = 0; i < 2000; i++)
		lrg_circuit_step (c, 0.016);
	g_test_message ("at rest: %.2f us a step", (gdouble) (g_get_monotonic_time () - began) / 2000.0);
}

/* What a source is told of the rest: what comes of it when its volts change, and what
 * there is when it is taken out. */
/* The highest voltage across any part or winding: rounding goes by it, and transformers make
 * more than the sources have. */
static gdouble
find_highest (LrgCircuit  *c,
              const Net   *net,
              const guint *ids)
{
	LrgCircuitReading now;
	gdouble           most = 0.0;
	guint             i;

	for (i = 0; i < net->n_parts; i++)
	{
		g_assert_true (lrg_circuit_read (c, ids[i], &now));
		most = MAX (most, fabs (now.volts) * (net->parts[i].kind == LRG_CIRCUIT_KIND_TRANSFORMER ? MAX (net->parts[i].ratio, 1.0) : 1.0));
	}
	return most;
}

/* What lets through most, as it stands in the equations, where a transformer has its ohms
 * by the square of its ratio.  Beside it a double keeps no less than its last bit of it:
 * that share of what many ohms let through is rounding. */
static gdouble
find_best_way (const Net *net)
{
	gdouble most = 0.0;
	guint   i;

	for (i = 0; i < net->n_parts; i++)
	{
		const LrgCircuitPart *p = &net->parts[i];
		const gdouble         square = p->kind == LRG_CIRCUIT_KIND_TRANSFORMER ? MAX (p->ratio * p->ratio, 1.0) : 1.0;

		if (!p->open)
			most = MAX (most, square / MAX (p->ohms, LRG_CIRCUIT_LEAST_OHMS));
	}
	return most;
}

static void
check_supply (guint32 seed)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	guint            round;
	guint            asked = 0;

	g_test_message ("seed %u", seed);
	for (round = 0; round < 1000; round++)
	{
		Net                   net;
		guint                 nodes[41];
		guint                 ids[160];
		g_autoptr(LrgCircuit) c = NULL;
		guint                 i;
		gdouble               best;

		make_net (&net, rand);
		best = find_best_way (&net);
		c = build (&net, NULL, nodes, ids);
		for (i = 0; i < net.n_parts; i++)
		{
			const LrgCircuitPart *p = &net.parts[i];
			LrgCircuitReading     now;
			gdouble               volts = 1.0;
			gdouble               ohms = 1.0;
			gdouble               again;
			gdouble               most;

			if (p->kind != LRG_CIRCUIT_KIND_SOURCE)
			{
				g_assert_false (lrg_circuit_get_supply (c, ids[i], &volts, &ohms));
				continue;
			}
			asked++;
			g_assert_true (lrg_circuit_get_supply (c, ids[i], &volts, &ohms));
			g_assert_cmpfloat (ohms, >, 0.0);
			most = 1000.0 + MAX (fabs (volts), find_highest (c, &net, ids));
			if (isfinite (ohms))
			{
				const gdouble all = ohms + MAX (p->ohms, LRG_CIRCUIT_LEAST_OHMS);

				g_assert_true (lrg_circuit_set_volts (c, ids[i], p->volts + 100.0));
				g_assert_true (lrg_circuit_read (c, ids[i], &now));
				if (fabs (now.amps * all - (volts - p->volts - 100.0)) > (1e-6 + DBL_EPSILON * best * all) * most)
					g_error ("seed %u round %u part %u: %g A and not %g", seed, round, i, now.amps, (volts - p->volts - 100.0) / all);
				/* the rest is as it was to it */
				g_assert_true (lrg_circuit_get_supply (c, ids[i], &volts, &again));
				g_assert_cmpfloat_with_epsilon (again, ohms, (1e-6 + DBL_EPSILON * best * all) * ohms);
				g_assert_true (lrg_circuit_set_volts (c, ids[i], p->volts));
			}
			else
			{
				g_assert_true (lrg_circuit_read (c, ids[i], &now));
				g_assert_cmpfloat (fabs (now.amps) * p->ohms, <=, 1e-6 * most);
			}
			if (is_plain (&net) && isfinite (ohms) && ohms < 1e7)
			{
				g_assert_true (lrg_circuit_set_closed (c, ids[i], FALSE));
				if (fabs (lrg_circuit_get_volts (c, nodes[p->a], nodes[p->b]) - volts) > 1e-5 * most)
					g_error ("seed %u round %u part %u: %g V are left and not %g", seed, round, i, lrg_circuit_get_volts (c, nodes[p->a], nodes[p->b]), volts);
				g_assert_true (lrg_circuit_get_supply (c, ids[i], &volts, &again));
				g_assert_true (isinf (again));
				g_assert_true (lrg_circuit_set_closed (c, ids[i], TRUE));
			}
		}
	}
	g_assert_cmpuint (asked, >, 1000);
}

static void
test_supply (void)
{
	/* a source with nothing behind it was told of 1.3e11 ohms, which were rounding */
	check_supply (3218601098u);
	/* nets in which a winding has more volts than any source */
	check_supply (269257u);
	check_supply (3769455u);
	check_supply ((guint32) g_test_rand_int ());
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/circuit-random/nets", test_nets);
	g_test_add_func ("/circuit-random/switching", test_switching);
	g_test_add_func ("/circuit-random/scales", test_scales);
	g_test_add_func ("/circuit-random/pace", test_pace);
	g_test_add_func ("/circuit-random/supply", test_supply);
	return g_test_run ();
}
