/* test-control-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control logic: each kind of block, rings, 10,000 random nets against a slow model that
 * works from the whole past, states, files, and what it does in an installation.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define TICK 0.1

static void
add_full (LrgControlNet  *net,
          const gchar    *name,
          LrgControlKind  kind,
          const gchar    *inputs,
          gdouble         value,
          gdouble         band,
          gdouble         seconds,
          gdouble         seconds_off)
{
	g_autoptr(GError) error = NULL;
	LrgControlPart    part;

	lrg_control_part_init (&part, kind);
	part.inputs = inputs;
	part.value = value;
	part.band = band;
	part.seconds = seconds;
	part.seconds_off = seconds_off;
	(void) lrg_control_net_add (net, name, &part, &error);
	g_assert_no_error (error);
}

static void
add (LrgControlNet  *net,
     const gchar    *name,
     LrgControlKind  kind,
     const gchar    *inputs)
{
	add_full (net, name, kind, inputs, 0.0, 0.0, 0.0, 0.0);
}

static void
tick (LrgControlNet *net,
      guint          n)
{
	while (n-- > 0)
		lrg_control_net_step (net, TICK);
}

static gdouble
get (LrgControlNet *net,
     const gchar   *name)
{
	gdouble value = -1.0;

	g_assert_true (lrg_control_net_get (net, name, &value));
	return value;
}

/* ==========================================================================
 * Blocks
 * ========================================================================== */

static void
test_gates (void)
{
	g_autoptr(LrgControlNet) net = lrg_control_net_new ();
	guint                    i;

	add (net, "a", LRG_CONTROL_KIND_INPUT, NULL);
	add (net, "b", LRG_CONTROL_KIND_INPUT, NULL);
	add (net, "c", LRG_CONTROL_KIND_INPUT, NULL);
	add (net, "and", LRG_CONTROL_KIND_AND, "a, b,c");
	add (net, "or", LRG_CONTROL_KIND_OR, "a, b, c");
	add (net, "xor", LRG_CONTROL_KIND_XOR, "a, b, c");
	add (net, "nand", LRG_CONTROL_KIND_AND, "!and");
	add (net, "but", LRG_CONTROL_KIND_AND, "a, ! b");
	for (i = 0; i < 8; i++)
	{
		const gboolean a = (i & 1) != 0;
		const gboolean b = (i & 2) != 0;
		const gboolean c = (i & 4) != 0;

		g_assert_true (lrg_control_net_set (net, "a", a));
		g_assert_true (lrg_control_net_set (net, "b", b));
		g_assert_true (lrg_control_net_set (net, "c", c));
		tick (net, 1);
		g_assert_true (lrg_control_net_is_on (net, "and") == (a && b && c));
		g_assert_true (lrg_control_net_is_on (net, "or") == (a || b || c));
		g_assert_true (lrg_control_net_is_on (net, "xor") == (((a + b + c) & 1) != 0));
		g_assert_true (lrg_control_net_is_on (net, "nand") == !(a && b && c));
		g_assert_true (lrg_control_net_is_on (net, "!nand") == (a && b && c));
		g_assert_true (lrg_control_net_is_on (net, "but") == (a && !b));
	}
	/* from a half on */
	g_assert_true (lrg_control_net_set (net, "a", 0.49));
	tick (net, 1);
	g_assert_false (lrg_control_net_is_on (net, "a"));
	g_assert_true (lrg_control_net_set (net, "a", 0.5));
	tick (net, 1);
	g_assert_true (lrg_control_net_is_on (net, "but") == !lrg_control_net_is_on (net, "b"));
	/* what is no input, no name or no number is not set */
	g_assert_false (lrg_control_net_set (net, "and", 1.0));
	g_assert_false (lrg_control_net_set (net, "nobody", 1.0));
	g_assert_false (lrg_control_net_set (net, "a", NAN));
	g_assert_false (lrg_control_net_is_on (net, "nobody"));
	g_assert_false (lrg_control_net_get (net, "", NULL));
}

static void
test_memory (void)
{
	g_autoptr(LrgControlNet) net = lrg_control_net_new ();

	add (net, "set", LRG_CONTROL_KIND_INPUT, NULL);
	add (net, "off", LRG_CONTROL_KIND_INPUT, NULL);
	add (net, "latch", LRG_CONTROL_KIND_LATCH, "set, off");
	add (net, "toggle", LRG_CONTROL_KIND_TOGGLE, "set, off");
	add (net, "count", LRG_CONTROL_KIND_COUNTER, "set, off");
	tick (net, 1);
	(void) lrg_control_net_set (net, "set", 1.0);
	tick (net, 5);
	(void) lrg_control_net_set (net, "set", 0.0);
	tick (net, 5);
	g_assert_true (lrg_control_net_is_on (net, "latch"));
	g_assert_true (lrg_control_net_is_on (net, "toggle"));
	g_assert_cmpfloat (get (net, "count"), ==, 1.0);
	(void) lrg_control_net_set (net, "set", 1.0);
	tick (net, 5);
	g_assert_false (lrg_control_net_is_on (net, "toggle"));
	g_assert_cmpfloat (get (net, "count"), ==, 2.0);
	/* off wins, also over a button that is held */
	(void) lrg_control_net_set (net, "off", 1.0);
	tick (net, 1);
	g_assert_false (lrg_control_net_is_on (net, "latch"));
	g_assert_cmpfloat (get (net, "count"), ==, 0.0);
	(void) lrg_control_net_set (net, "off", 0.0);
	tick (net, 1);
	g_assert_true (lrg_control_net_is_on (net, "latch"));
	g_assert_false (lrg_control_net_is_on (net, "toggle"));
}

static void
test_times (void)
{
	g_autoptr(LrgControlNet) net = lrg_control_net_new ();
	guint                    i;
	guint                    on = 0;

	add (net, "in", LRG_CONTROL_KIND_INPUT, NULL);
	add_full (net, "delay", LRG_CONTROL_KIND_DELAY, "in", 0, 0, 0.5, 0.3);
	add_full (net, "pulse", LRG_CONTROL_KIND_PULSE, "in", 0, 0, 0.4, 0);
	add_full (net, "none", LRG_CONTROL_KIND_DELAY, "in", 0, 0, 0, 0);
	tick (net, 3);
	(void) lrg_control_net_set (net, "in", 1.0);
	for (i = 1; i <= 8; i++)
	{
		tick (net, 1);
		g_assert_true (lrg_control_net_is_on (net, "delay") == (i >= 5));
		g_assert_true (lrg_control_net_is_on (net, "pulse") == (i <= 4));
		g_assert_true (lrg_control_net_is_on (net, "none"));
	}
	(void) lrg_control_net_set (net, "in", 0.0);
	for (i = 1; i <= 4; i++)
	{
		tick (net, 1);
		g_assert_true (lrg_control_net_is_on (net, "delay") == (i < 3));
	}
	/* too short to come through */
	(void) lrg_control_net_set (net, "in", 1.0);
	tick (net, 4);
	(void) lrg_control_net_set (net, "in", 0.0);
	tick (net, 1);
	(void) lrg_control_net_set (net, "in", 1.0);
	tick (net, 4);
	g_assert_false (lrg_control_net_is_on (net, "delay"));

	/* it does not drift: 100 000 steps of a sixtieth */
	add_full (net, "blink", LRG_CONTROL_KIND_BLINK, NULL, 0, 0, 0.5, 1.5);
	add_full (net, "gated", LRG_CONTROL_KIND_BLINK, "in", 0, 0, 0.5, 1.5);
	for (i = 0; i < 120000; i++)
	{
		lrg_control_net_step (net, 1.0 / 60.0);
		g_assert_true (lrg_control_net_is_on (net, "blink") == (i % 120 < 30));
		on += lrg_control_net_is_on (net, "blink") ? 1 : 0;
	}
	g_assert_cmpuint (on, ==, 30000);
	(void) lrg_control_net_set (net, "in", 0.0);
	tick (net, 1);
	g_assert_false (lrg_control_net_is_on (net, "gated"));
	(void) lrg_control_net_set (net, "in", 1.0);
	tick (net, 1);
	g_assert_true (lrg_control_net_is_on (net, "gated"));
}

static void
test_compare (void)
{
	g_autoptr(LrgControlNet) net = lrg_control_net_new ();
	static const gdouble     way[] = { 0.0, 9.9, 10.0, 12.0, 8.0, 7.99, 9.0, 10.0 };
	static const gboolean    above[] = { FALSE, FALSE, TRUE, TRUE, TRUE, FALSE, FALSE, TRUE };
	static const gdouble     down[] = { 20.0, 10.1, 10.0, 5.0, 12.0, 12.01, 11.0, 9.0 };
	guint                    i;

	add (net, "x", LRG_CONTROL_KIND_INPUT, NULL);
	add (net, "with", LRG_CONTROL_KIND_INPUT, NULL);
	add_full (net, "above", LRG_CONTROL_KIND_ABOVE, "x", 10.0, 2.0, 0, 0);
	add_full (net, "below", LRG_CONTROL_KIND_BELOW, "x", 10.0, 2.0, 0, 0);
	add (net, "more", LRG_CONTROL_KIND_ABOVE, "x, with");
	for (i = 0; i < G_N_ELEMENTS (way); i++)
	{
		(void) lrg_control_net_set (net, "x", way[i]);
		(void) lrg_control_net_set (net, "with", way[i] + 0.001);
		tick (net, 1);
		g_assert_true (lrg_control_net_is_on (net, "above") == above[i]);
		g_assert_false (lrg_control_net_is_on (net, "more"));
		(void) lrg_control_net_set (net, "with", way[i]);
		tick (net, 1);
		g_assert_true (lrg_control_net_is_on (net, "more"));
	}
	(void) lrg_control_net_set (net, "x", 20.0);
	tick (net, 1);
	for (i = 0; i < G_N_ELEMENTS (down); i++)
	{
		(void) lrg_control_net_set (net, "x", down[i]);
		tick (net, 1);
		g_assert_true (lrg_control_net_is_on (net, "below") == above[i]);
	}
}

static void
test_needs (void)
{
	g_autoptr(LrgControlNet) net = lrg_control_net_new ();
	g_autoptr(GError)        error = NULL;
	LrgControlPart           part;

	add (net, "mains", LRG_CONTROL_KIND_INPUT, NULL);
	add (net, "in", LRG_CONTROL_KIND_INPUT, NULL);
	lrg_control_part_init (&part, LRG_CONTROL_KIND_LATCH);
	part.inputs = "in";
	part.needs = "mains";
	part.least = 180.0;
	g_assert_true (lrg_control_net_add (net, "relay", &part, &error));
	part.kind = LRG_CONTROL_KIND_COUNTER;
	g_assert_true (lrg_control_net_add (net, "count", &part, &error));
	(void) lrg_control_net_set (net, "mains", 230.0);
	tick (net, 1);
	(void) lrg_control_net_set (net, "in", 1.0);
	tick (net, 1);
	(void) lrg_control_net_set (net, "in", 0.0);
	tick (net, 1);
	g_assert_true (lrg_control_net_is_on (net, "relay"));
	(void) lrg_control_net_set (net, "mains", 179.0);
	tick (net, 1);
	g_assert_false (lrg_control_net_is_on (net, "relay"));
	/* it has forgotten; and that its input is on when the power comes back is no edge */
	(void) lrg_control_net_set (net, "in", 1.0);
	tick (net, 1);
	(void) lrg_control_net_set (net, "mains", 230.0);
	tick (net, 2);
	g_assert_cmpfloat (get (net, "count"), ==, 0.0);
	g_assert_true (lrg_control_net_get_part (net, "relay", &part));
	g_assert_cmpstr (part.needs, ==, "mains");
	g_assert_cmpfloat (part.least, ==, 180.0);
}

/* ==========================================================================
 * Rings and order
 * ========================================================================== */

static void
test_rings (void)
{
	g_autoptr(LrgControlNet) net = lrg_control_net_new ();
	g_autoptr(LrgControlNet) chain = lrg_control_net_new ();
	const guint              n = 50000;
	guint                    i;

	/* one that turns itself over changes in each step */
	add (net, "self", LRG_CONTROL_KIND_AND, "!self");
	/* three in a ring have a delay of one step in all, not of three */
	add (net, "a", LRG_CONTROL_KIND_AND, "!c");
	add (net, "b", LRG_CONTROL_KIND_AND, "a");
	add (net, "c", LRG_CONTROL_KIND_AND, "b");
	/* a relay that holds itself */
	add (net, "start", LRG_CONTROL_KIND_INPUT, NULL);
	add (net, "stop", LRG_CONTROL_KIND_INPUT, NULL);
	add (net, "either", LRG_CONTROL_KIND_OR, "start, hold");
	add (net, "hold", LRG_CONTROL_KIND_AND, "either, !stop");
	for (i = 1; i <= 10; i++)
	{
		const gboolean before = i > 1 && lrg_control_net_is_on (net, "a");

		tick (net, 1);
		g_assert_true (lrg_control_net_is_on (net, "self") == (i % 2 == 1));
		/* the first of them is seen as it was, and all else is of now */
		g_assert_true (lrg_control_net_is_on (net, "b") == before);
		g_assert_true (lrg_control_net_is_on (net, "c") == before);
		g_assert_true (lrg_control_net_is_on (net, "a") == !before);
	}
	(void) lrg_control_net_set (net, "start", 1.0);
	tick (net, 1);
	(void) lrg_control_net_set (net, "start", 0.0);
	tick (net, 10);
	g_assert_true (lrg_control_net_is_on (net, "hold"));
	(void) lrg_control_net_set (net, "stop", 1.0);
	tick (net, 2);
	(void) lrg_control_net_set (net, "stop", 0.0);
	tick (net, 10);
	g_assert_false (lrg_control_net_is_on (net, "hold"));

	/* a chain goes through in one step however it was added, and however long it is */
	for (i = 0; i < n; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("n%u", i);
		g_autofree gchar *next = g_strdup_printf ("n%u", i + 1);

		add (chain, name, LRG_CONTROL_KIND_AND, next);
	}
	{
		g_autofree gchar *last = g_strdup_printf ("n%u", n);

		add_full (chain, last, LRG_CONTROL_KIND_INPUT, NULL, 1.0, 0, 0, 0);
	}
	tick (chain, 1);
	g_assert_true (lrg_control_net_is_on (chain, "n0"));
}

/* What a net is to do, from all that ever was: slow, and without a state of its own. */
#define MOST_BLOCKS 12
#define TICKS       40

typedef struct
{
	LrgControlKind kind;
	guint          n;
	guint          ask[3];
	gboolean       not[3];
	gint           needs;             /* -1: nothing */
	guint          on;                /* ticks */
	guint          off;
	gdouble        out[TICKS + 1];    /* [0] is before the first */
	gboolean       in[2][TICKS + 1];
	gboolean       there[TICKS + 1];
	gboolean       done;
	gboolean       on_way;
} Model;

/* since when it has had what it needs */
static guint
since (const Model *m,
       guint        t)
{
	while (t > 1 && m->there[t - 1])
		t--;
	return t;
}

static gboolean
came (const Model *m,
      guint        t)
{
	return t > since (m, t) && m->in[0][t] && !m->in[0][t - 1];
}

static void
model_reckon (Model       *all,
              guint        me,
              guint        t,
              const guint8 inputs[][TICKS + 1])
{
	Model   *m = &all[me];
	gboolean is[3] = { FALSE, FALSE, FALSE };
	guint    count = 0;
	guint    k;
	guint    s;

	if (m->done || m->on_way)
		return;
	m->on_way = TRUE;
	for (k = 0; k < m->n; k++)
	{
		model_reckon (all, m->ask[k], t, inputs);
		is[k] = (all[m->ask[k]].out[all[m->ask[k]].done ? t : t - 1] >= 0.5) != m->not[k];
		count += is[k] ? 1 : 0;
	}
	m->there[t] = TRUE;
	if (m->needs >= 0)
	{
		model_reckon (all, (guint) m->needs, t, inputs);
		m->there[t] = all[m->needs].out[all[m->needs].done ? t : t - 1] >= 0.5;
	}
	m->in[0][t] = is[0];
	m->in[1][t] = is[1];
	m->out[t] = 0.0;
	s = since (m, t);
	if (m->there[t])
		switch (m->kind)
		{
		case LRG_CONTROL_KIND_AND: m->out[t] = count == m->n; break;
		case LRG_CONTROL_KIND_OR: m->out[t] = count != 0; break;
		case LRG_CONTROL_KIND_XOR: m->out[t] = count & 1; break;
		case LRG_CONTROL_KIND_LATCH:
			for (k = t; k >= s && !m->in[0][k] && !m->in[1][k]; k--)
				;
			m->out[t] = k >= s && !m->in[1][k];
			break;
		case LRG_CONTROL_KIND_TOGGLE:
		case LRG_CONTROL_KIND_COUNTER:
			for (k = t, count = 0; k >= s && !m->in[1][k]; k--)
				count += came (m, k) ? 1 : 0;
			m->out[t] = m->kind == LRG_CONTROL_KIND_COUNTER ? count : count & 1;
			break;
		case LRG_CONTROL_KIND_DELAY:
			{
				/* it turns when its input has differed from it for as long as that takes */
				const gboolean was = t > s && m->out[t - 1] >= 0.5;
				const guint    wait = MAX (is[0] ? m->on : m->off, 1);

				for (k = t; k >= s && m->in[0][k] == is[0] && (k == s ? FALSE : m->out[k - 1] >= 0.5) != is[0]; k--)
					;
				m->out[t] = is[0] != was && t - k >= wait ? is[0] : was;
				break;
			}
		case LRG_CONTROL_KIND_PULSE:
			/* begins at an edge when the last one is over, be it only just; 0: none */
			for (k = s, count = 0; k <= t; k++)
				if (came (m, k) && (count == 0 || k - count >= MAX (m->on, 1)))
					count = k;
			m->out[t] = count != 0 && t - count < MAX (m->on, 1);
			break;
		case LRG_CONTROL_KIND_BLINK:
			for (k = t; k >= s && (m->n == 0 || m->in[0][k]); k--)
				;
			m->out[t] = (m->n == 0 || is[0]) && (t - k - 1) % (m->on + m->off) < m->on;
			break;
		case LRG_CONTROL_KIND_INPUT:
		default: m->out[t] = inputs[me][t]; break;
		}
	m->on_way = FALSE;
	m->done = TRUE;
}

static void
test_random (void)
{
	static const LrgControlKind kinds[] = { LRG_CONTROL_KIND_INPUT, LRG_CONTROL_KIND_INPUT, LRG_CONTROL_KIND_AND, LRG_CONTROL_KIND_OR, LRG_CONTROL_KIND_XOR,
		LRG_CONTROL_KIND_LATCH, LRG_CONTROL_KIND_TOGGLE, LRG_CONTROL_KIND_DELAY, LRG_CONTROL_KIND_PULSE, LRG_CONTROL_KIND_BLINK, LRG_CONTROL_KIND_COUNTER };
	const guint                 rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 200 : 10000;
	guint                       round;

	for (round = 0; round < rounds; round++)
	{
		g_autoptr(GRand)         dice = g_rand_new_with_seed (7100 + round);
		g_autoptr(LrgControlNet) net = lrg_control_net_new ();
		g_autoptr(LrgControlNet) twin = lrg_control_net_new ();
		Model                    all[MOST_BLOCKS];
		guint8                   inputs[MOST_BLOCKS][TICKS + 1];
		const guint              n = (guint) g_rand_int_range (dice, 1, MOST_BLOCKS + 1);
		guint                    i;
		guint                    k;
		guint                    t;

		memset (all, 0, sizeof all);
		for (i = 0; i < n; i++)
		{
			Model            *m = &all[i];
			g_autofree gchar *name = g_strdup_printf ("b%u", i);
			g_autofree gchar *needs = NULL;
			g_autoptr(GString) texts = g_string_new (NULL);
			LrgControlPart    part;

			m->kind = kinds[g_rand_int_range (dice, 0, G_N_ELEMENTS (kinds))];
			m->n = m->kind == LRG_CONTROL_KIND_INPUT ? 0 : m->kind == LRG_CONTROL_KIND_BLINK ? (guint) g_rand_int_range (dice, 0, 2) :
			       m->kind == LRG_CONTROL_KIND_DELAY || m->kind == LRG_CONTROL_KIND_PULSE ? 1 :
			       (guint) g_rand_int_range (dice, 1, m->kind == LRG_CONTROL_KIND_AND || m->kind == LRG_CONTROL_KIND_OR || m->kind == LRG_CONTROL_KIND_XOR ? 4 : 3);
			m->needs = m->kind != LRG_CONTROL_KIND_INPUT && g_rand_int_range (dice, 0, 4) == 0 ? g_rand_int_range (dice, 0, (gint) n) : -1;
			m->on = (guint) g_rand_int_range (dice, 0, 6);
			m->off = (guint) g_rand_int_range (dice, m->on == 0 ? 1 : 0, 6);
			for (k = 0; k < m->n; k++)
			{
				m->ask[k] = (guint) g_rand_int_range (dice, 0, (gint) n);
				m->not[k] = g_rand_boolean (dice);
				g_string_append_printf (texts, "%s%sb%u", k > 0 ? "," : "", m->not[k] ? "!" : "", m->ask[k]);
			}
			lrg_control_part_init (&part, m->kind);
			part.inputs = texts->str;
			part.seconds = TICK * m->on;
			part.seconds_off = TICK * m->off;
			if (m->needs >= 0)
				part.needs = needs = g_strdup_printf ("b%d", m->needs);
			g_assert_true (lrg_control_net_add (net, name, &part, NULL));
			g_assert_true (lrg_control_net_add (twin, name, &part, NULL));
			for (t = 0; t <= TICKS; t++)
				inputs[i][t] = g_rand_int_range (dice, 0, 3) == 0;
		}
		for (t = 1; t <= TICKS; t++)
		{
			for (i = 0; i < n; i++)
			{
				g_autofree gchar *name = g_strdup_printf ("b%u", i);

				all[i].done = FALSE;
				(void) lrg_control_net_set (net, name, inputs[i][t]);
				(void) lrg_control_net_set (twin, name, inputs[i][t]);
			}
			for (i = 0; i < n; i++)
				model_reckon (all, i, t, (const guint8 (*)[TICKS + 1]) inputs);
			tick (net, 1);
			/* taken back at each step it goes on as if it never had been */
			{
				g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
				g_autoptr(LrgStateBuffer) in = NULL;
				g_autoptr(GBytes)         bytes = NULL;

				lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (twin), out);
				bytes = lrg_state_buffer_to_bytes (out);
				in = lrg_state_buffer_new_from_bytes (bytes);
				tick (twin, 1);
				g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (twin), in, NULL));
				tick (twin, 1);
			}
			for (i = 0; i < n; i++)
			{
				g_autofree gchar *name = g_strdup_printf ("b%u", i);

				if (get (net, name) != all[i].out[t] || get (twin, name) != all[i].out[t])
					g_error ("seed %u, tick %u, block %u of %u, kind %d: %g, taken back %g, by the model %g", 7100 + round, t, i, n, (gint) all[i].kind,
					         get (net, name), get (twin, name), all[i].out[t]);
			}
		}
	}
}

/* ==========================================================================
 * Whoever asks and hears
 * ========================================================================== */

static gboolean
meter (const gchar *name,
       gdouble     *value,
       gpointer     data)
{
	if (strcmp (name, "sky") != 0 && strcmp (name, "nan") != 0)
		return FALSE;
	*value = strcmp (name, "nan") == 0 ? NAN : *(gdouble *) data;
	return TRUE;
}

static void
count_free (gpointer data)
{
	*(gdouble *) data = -1.0;
}

static void
test_meters (void)
{
	g_autoptr(LrgControlNet) net = lrg_control_net_new ();
	g_auto(GStrv)            loose = NULL;
	g_auto(GStrv)            names = NULL;
	gdouble                  sky = 5.0;

	lrg_control_net_set_meter_func (net, meter, &sky, count_free);
	add_full (net, "bright", LRG_CONTROL_KIND_ABOVE, "sky", 3.0, 0, 0, 0);
	add (net, "odd", LRG_CONTROL_KIND_OR, "nan");
	add (net, "lost", LRG_CONTROL_KIND_AND, "!nobody, bright");
	tick (net, 1);
	g_assert_true (lrg_control_net_is_on (net, "bright"));
	g_assert_false (lrg_control_net_is_on (net, "odd"));
	g_assert_true (lrg_control_net_is_on (net, "lost"));
	g_assert_cmpfloat (get (net, "sky"), ==, 5.0);
	g_assert_true (lrg_control_net_is_on (net, "sky"));
	loose = lrg_control_net_get_loose (net);
	g_assert_cmpuint (g_strv_length (loose), ==, 1);
	g_assert_cmpstr (loose[0], ==, "lost: nobody");
	names = lrg_control_net_list (net);
	g_assert_cmpuint (g_strv_length (names), ==, 3);
	g_assert_cmpstr (names[2], ==, "lost");
	/* a block of that name comes before the meter, and leaves it when it goes */
	add (net, "sky", LRG_CONTROL_KIND_INPUT, NULL);
	tick (net, 1);
	g_assert_false (lrg_control_net_is_on (net, "bright"));
	g_assert_true (lrg_control_net_remove (net, "sky"));
	g_assert_false (lrg_control_net_remove (net, "sky"));
	tick (net, 1);
	g_assert_true (lrg_control_net_is_on (net, "bright"));
	lrg_control_net_set_meter_func (net, NULL, NULL, NULL);
	g_assert_cmpfloat (sky, ==, -1.0);
	tick (net, 1);
	g_assert_false (lrg_control_net_is_on (net, "bright"));
}

typedef struct
{
	GString  *heard;
	gboolean  wild;
} Heard;

static void
on_changed (LrgControlNet *net,
            const gchar   *name,
            gdouble        value,
            gpointer       data)
{
	Heard *heard = data;

	g_string_append_printf (heard->heard, "%s=%g ", name, value);
	/* anything may be done here */
	if (heard->wild)
	{
		(void) lrg_control_net_remove (net, name);
		add (net, "new", LRG_CONTROL_KIND_INPUT, NULL);
		g_object_unref (net);
		heard->wild = FALSE;
	}
}

static void
test_signal (void)
{
	LrgControlNet *net = lrg_control_net_new ();
	Heard          heard = { NULL, FALSE };

	heard.heard = g_string_new (NULL);
	g_signal_connect (net, "changed", G_CALLBACK (on_changed), &heard);
	add (net, "in", LRG_CONTROL_KIND_INPUT, NULL);
	add (net, "count", LRG_CONTROL_KIND_COUNTER, "in");
	add (net, "not", LRG_CONTROL_KIND_AND, "!in");
	tick (net, 3);
	(void) lrg_control_net_set (net, "in", 1.0);
	tick (net, 3);
	(void) lrg_control_net_set (net, "in", 0.4);
	tick (net, 1);
	(void) lrg_control_net_set (net, "in", 0.3);
	tick (net, 1);
	(void) lrg_control_net_set (net, "in", 1.0);
	tick (net, 1);
	g_assert_cmpstr (heard.heard->str, ==, "not=1 in=1 count=1 not=0 in=0.4 not=1 in=1 count=2 not=0 ");
	/* the last reference is given up in the handler */
	heard.wild = TRUE;
	(void) lrg_control_net_set (net, "in", 0.0);
	tick (net, 1);
	g_assert_false (heard.wild);
	g_string_free (heard.heard, TRUE);
}

/* ==========================================================================
 * What cannot be
 * ========================================================================== */

static void
refuse (LrgControlNet  *net,
        const gchar    *name,
        LrgControlPart  part,
        gint            code)
{
	g_autoptr(GError) error = NULL;
	g_auto(GStrv)     before = lrg_control_net_list (net);
	g_auto(GStrv)     after = NULL;

	g_assert_false (lrg_control_net_add (net, name, &part, &error));
	g_assert_error (error, LRG_CONTROL_ERROR, code);
	after = lrg_control_net_list (net);
	g_assert_cmpstrv (before, after);
}

static void
test_errors (void)
{
	g_autoptr(LrgControlNet) net = lrg_control_net_new ();
	g_autoptr(GString)       many = g_string_new ("x");
	g_autoptr(GError)        error = NULL;
	LrgControlPart           good;
	LrgControlPart           part;
	guint                    i;

	lrg_control_part_init (&good, LRG_CONTROL_KIND_AND);
	good.inputs = "x";
	g_assert_true (lrg_control_net_add (net, "there", &good, NULL));
	refuse (net, NULL, good, LRG_CONTROL_ERROR_NAME);
	refuse (net, "", good, LRG_CONTROL_ERROR_NAME);
	refuse (net, "!a", good, LRG_CONTROL_ERROR_NAME);
	refuse (net, "a,b", good, LRG_CONTROL_ERROR_NAME);
	refuse (net, " a", good, LRG_CONTROL_ERROR_NAME);
	refuse (net, "a ", good, LRG_CONTROL_ERROR_NAME);
	refuse (net, "\xff", good, LRG_CONTROL_ERROR_NAME);
	refuse (net, "there", good, LRG_CONTROL_ERROR_NAME);
	part = good; part.kind = (LrgControlKind) 99; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.inputs = NULL; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.inputs = "x,,y"; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.inputs = "!!x"; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.inputs = "\xff"; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.needs = "x, y"; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.needs = "!"; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.value = NAN; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.least = INFINITY; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.band = -1.0; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.seconds = -1.0; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.seconds_off = NAN; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.kind = LRG_CONTROL_KIND_BLINK; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.kind = LRG_CONTROL_KIND_INPUT; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	part = good; part.kind = LRG_CONTROL_KIND_LATCH; part.inputs = "x, y, z"; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	for (i = 0; i < 64; i++)
		g_string_append (many, ",x");
	part = good; part.inputs = many->str; refuse (net, "a", part, LRG_CONTROL_ERROR_VALUE);
	lrg_control_part_init (&part, LRG_CONTROL_KIND_INPUT);
	for (i = 1; i < 65535; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("i%u", i);

		g_assert_true (lrg_control_net_add (net, name, &part, NULL));
	}
	refuse (net, "a", part, LRG_CONTROL_ERROR_FULL);
	g_assert_false (lrg_control_net_load (net, "nonsense", &error));
	g_assert_error (error, LRG_CONTROL_ERROR, LRG_CONTROL_ERROR_STATE);
	{
		g_autoptr(GEnumClass) kinds = g_type_class_ref (LRG_TYPE_CONTROL_KIND);

		g_assert_cmpuint (kinds->n_values, ==, 12);
		g_assert_nonnull (g_enum_get_value_by_nick (kinds, "blink"));
	}
}

/* ==========================================================================
 * State
 * ========================================================================== */

static LrgControlNet *
make_some (void)
{
	LrgControlNet *net = lrg_control_net_new ();
	LrgControlPart part;

	add_full (net, "in", LRG_CONTROL_KIND_INPUT, NULL, 1.0, 0, 0, 0);
	add_full (net, "blink", LRG_CONTROL_KIND_BLINK, "in", 0, 0, 0.3, 0.2);
	add (net, "count", LRG_CONTROL_KIND_COUNTER, "blink");
	add_full (net, "wait", LRG_CONTROL_KIND_DELAY, "in", 0, 0, 5.0, 1.0);
	lrg_control_part_init (&part, LRG_CONTROL_KIND_TOGGLE);
	part.inputs = "blink, !in";
	part.needs = "in";
	g_assert_true (lrg_control_net_add (net, "toggle", &part, NULL));
	return net;
}

static GBytes *
state_of (LrgControlNet *net)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (net), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
give_state (LrgControlNet  *net,
            GBytes         *bytes,
            GError        **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (net), buffer, error);
}

static void
test_state (void)
{
	g_autoptr(LrgControlNet) net = make_some ();
	g_autoptr(LrgControlNet) empty = lrg_control_net_new ();
	g_autoptr(GBytes)        whole = NULL;
	g_autoptr(GRand)         dice = g_rand_new_with_seed (77);
	const guint8            *data;
	gsize                    size;
	gsize                    n;
	guint                    i;

	tick (net, 17);
	whole = state_of (net);
	data = g_bytes_get_data (whole, &size);
	/* also into one that has none of them */
	g_assert_true (give_state (empty, whole, NULL));
	tick (net, 9);
	tick (empty, 9);
	{
		g_autoptr(GBytes) a = state_of (net);
		g_autoptr(GBytes) b = state_of (empty);

		g_assert_true (g_bytes_equal (a, b));
	}
	for (n = 0; n < size; n++)
	{
		g_autoptr(GBytes) piece = g_bytes_new_from_bytes (whole, 0, n);
		g_autoptr(GBytes) before = state_of (net);
		g_autoptr(GBytes) after = NULL;
		g_autoptr(GError) error = NULL;

		g_assert_false (give_state (net, piece, &error));
		g_assert_nonnull (error);
		after = state_of (net);
		g_assert_true (g_bytes_equal (before, after));
	}
	for (i = 0; i < 20000; i++)
	{
		g_autofree guint8 *copy = g_memdup2 (data, size);
		g_autoptr(GBytes)  bad = NULL;
		g_autoptr(GError)  error = NULL;

		copy[g_rand_int_range (dice, 0, (gint) size)] ^= (guint8) (1u << g_rand_int_range (dice, 0, 8));
		bad = g_bytes_new (copy, size);
		g_assert_true (give_state (net, bad, &error) == (error == NULL));
		tick (net, 2);
	}
}

static void
test_save (void)
{
	g_autoptr(LrgControlNet) net = make_some ();
	g_autoptr(LrgControlNet) other = make_some ();
	g_autofree gchar        *text = NULL;
	guint                    i;

	tick (net, 17);
	text = lrg_control_net_save (net);
	g_assert_true (lrg_control_net_load (other, text, NULL));
	for (i = 0; i < 60; i++)
	{
		g_autoptr(GBytes) a = state_of (net);
		g_autoptr(GBytes) b = state_of (other);

		g_assert_true (g_bytes_equal (a, b));
		tick (net, 1);
		tick (other, 1);
	}
	/* what is another kind now, or gone, is left as it is */
	g_assert_true (lrg_control_net_remove (other, "count"));
	g_assert_true (lrg_control_net_remove (other, "wait"));
	add (other, "count", LRG_CONTROL_KIND_INPUT, NULL);
	(void) lrg_control_net_set (other, "count", 7.0);
	tick (other, 1);
	g_assert_true (lrg_control_net_load (other, text, NULL));
	g_assert_cmpfloat (get (other, "count"), ==, 7.0);
	{
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_control_net_load (other, "{'in': (0, inf, 0.0, 0.0, false, false)}", &error));
		g_assert_error (error, LRG_CONTROL_ERROR, LRG_CONTROL_ERROR_STATE);
	}
}

/* ==========================================================================
 * In an installation
 * ========================================================================== */

/* A battery that is charged when it is low, by a relay that hangs on its own meter. */
static const gchar room[] =
	"type: circuit\n"
	"parts:\n"
	"  Mains: {kind: source}\n"
	"  Coil: {kind: load, from: Mains, watts: 5, control: Button}\n"
	"  Contact: {kind: switch, from: Mains, open: true, control: Relay}\n"
	"  Lamp: {kind: lamp, from: Contact}\n"
	"  Night: {kind: lamp, from: Mains, control: \"!Contact.closed\"}\n"
	"controls:\n"
	"  Button: {kind: input}\n"
	"  Relay: {kind: above, inputs: Coil.amps, value: 0.01}\n"
	"  Lit: {kind: delay, inputs: [Contact.closed], seconds: 0.5}\n";

static LrgWiringReading
look (LrgWiring   *wiring,
      const gchar *name)
{
	LrgWiringReading now;

	g_assert_true (lrg_wiring_read (wiring, lrg_wiring_find (wiring, name), &now));
	return now;
}

static void
test_relay (void)
{
	g_autoptr(LrgWiring) wiring = lrg_wiring_new ();
	g_autoptr(GError)    error = NULL;
	g_auto(GStrv)        text = NULL;
	g_autofree gchar    *bad = NULL;
	LrgControlNet       *net = lrg_wiring_get_controls (wiring);
	guint                i;

	/* one contact, one signal; and with one part refused there is none of the file */
	text = g_strsplit (room, "closed\"", 2);
	bad = g_strjoinv ("closed, Button\"", text);
	g_assert_false (lrg_wiring_load_data (wiring, bad, NULL, NULL, &error));
	g_assert_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_VALUE);
	g_clear_error (&error);
	{
		guint             n;
		g_autofree guint *ids = lrg_wiring_list (wiring, &n);
		g_auto(GStrv)     blocks = lrg_control_net_list (net);

		g_assert_cmpuint (n, ==, 0);
		g_assert_cmpuint (g_strv_length (blocks), ==, 0);
	}
	/* twice, of which one has a name before all of its own */
	(void) lrg_wiring_load_data (wiring, room, "hall", NULL, &error);
	g_assert_no_error (error);
	(void) lrg_wiring_load_data (wiring, room, NULL, NULL, &error);
	g_assert_no_error (error);
	for (i = 0; i < 5; i++)
		lrg_wiring_step (wiring, 0.1);
	g_assert_false (look (wiring, "hall/Contact").closed);
	g_assert_cmpfloat (look (wiring, "hall/Lamp").watts, <, 1e-9);
	g_assert_true (lrg_control_net_set (net, "hall/Button", 1.0));
	/* the coil in this step, the contact in the next */
	lrg_wiring_step (wiring, 0.1);
	g_assert_true (look (wiring, "hall/Coil").closed);
	g_assert_false (look (wiring, "hall/Contact").closed);
	lrg_wiring_step (wiring, 0.1);
	g_assert_true (look (wiring, "hall/Contact").closed);
	g_assert_false (lrg_control_net_is_on (net, "hall/Lit"));
	for (i = 0; i < 10; i++)
		lrg_wiring_step (wiring, 0.1);
	g_assert_true (lrg_control_net_is_on (net, "hall/Lit"));
	g_assert_cmpfloat (look (wiring, "hall/Lamp").watts, >, 50.0);
	g_assert_false (look (wiring, "hall/Night").closed);
	g_assert_true (look (wiring, "Night").closed);
	/* by hand it is only until the next step */
	g_assert_true (lrg_wiring_set_closed (wiring, lrg_wiring_find (wiring, "hall/Contact"), FALSE));
	lrg_wiring_step (wiring, 0.1);
	g_assert_true (look (wiring, "hall/Contact").closed);
	/* the other one hears nothing of it */
	g_assert_false (look (wiring, "Contact").closed);
	/* all there is to ask */
	{
		static const gchar *const meters[] = { "volts", "amps", "watts", "share", "hertz", "astray", "casing", "kelvin", "worn", "level", "closed", "broken", "harm" };

		for (i = 0; i < G_N_ELEMENTS (meters); i++)
		{
			g_autofree gchar *name = g_strconcat ("hall/Lamp.", meters[i], NULL);

			g_assert_true (lrg_control_net_get (net, name, NULL));
		}
		g_assert_cmpfloat (get (net, "hall/Lamp.watts"), ==, look (wiring, "hall/Lamp").watts);
		g_assert_false (lrg_control_net_get (net, "hall/Lamp.colour", NULL));
		g_assert_false (lrg_control_net_get (net, "Lump.volts", NULL));
	}
}

/* Written out and read again it is the same, and a state goes on. */
static void
test_files (void)
{
	static const gchar text[] =
		"type: circuit\n"
		"parts:\n"
		"  Cell: {kind: battery, volts: 12, watt-hours: 0.2, level: 0.6}\n"
		"  Load: {kind: load, from: Cell, volts: 12, watts: 100, control: On}\n"
		"  Charger: {kind: switch, from: feed, to: Cell, open: true, control: \"!On\"}\n"
		"controls:\n"
		"  Low: {kind: below, inputs: Cell.level, value: 0.3}\n"
		"  Full: {kind: above, inputs: Cell.level, value: 0.8}\n"
		"  Rest: {kind: latch, inputs: [Low, Full], needs: feed.volts, least: 10}\n"
		"  On: {kind: and, inputs: \"!Rest\"}\n";
	static const gchar *const bad[] = {
		"type: circuit\ncontrols: 3\n",
		"type: circuit\ncontrols: {A: 3}\n",
		"type: circuit\ncontrols: {A: {inputs: B}}\n",
		"type: circuit\ncontrols: {A: {kind: magic}}\n",
		"type: circuit\ncontrols: {A: {kind: and}}\n",
		"type: circuit\ncontrols: {A: {kind: and, inputs: [{b: c}]}}\n",
		"type: circuit\ncontrols: {A: {kind: and, inputs: B, colour: red}}\n",
		"type: circuit\ncontrols: {A: {kind: and, inputs: B, band: soon}}\n",
		"type: circuit\ncontrols: {A: {kind: and, inputs: B, band: -1}}\n",
		"type: circuit\nparts: {S: {kind: switch}, F: {kind: fuse, control: S.closed}}\n",
		"type: circuit\nparts: {S: {kind: switch}}\ncontrols: {A: {kind: input}, B: {kind: and}}\n",
		"type: circuit\n"
	};
	g_autoptr(LrgWiring) wiring = lrg_wiring_new ();
	g_autoptr(LrgWiring) other = lrg_wiring_new ();
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *out = NULL;
	g_autofree gchar    *again = NULL;
	LrgWiringPart        part;
	gdouble              least = 1.0;
	gdouble              most = 0.0;
	guint                turns = 0;
	gboolean             was = TRUE;
	guint                i;

	lrg_wiring_part_init (&part, LRG_WIRING_KIND_SOURCE);
	part.volts = 14.0;
	part.hertz = 0.0;
	g_assert_cmpuint (lrg_wiring_add (wiring, "Sun", &part, NULL), !=, 0);
	(void) lrg_wiring_load_data (wiring, text, "van", "Sun", &error);
	g_assert_no_error (error);
	for (i = 0; i < 6000; i++)
	{
		const LrgWiringReading cell = look (wiring, "van/Cell");

		least = MIN (least, cell.level);
		most = i > 600 ? MAX (most, cell.level) : most;
		turns += look (wiring, "van/Load").closed != was ? 1 : 0;
		was = look (wiring, "van/Load").closed;
		lrg_wiring_step (wiring, 0.1);
	}
	g_test_message ("level from %.3f to %.3f, switched %u times", least, most, turns);
	g_assert_cmpfloat_with_epsilon (least, 0.3, 0.02);
	g_assert_cmpfloat_with_epsilon (most, 0.8, 0.02);
	g_assert_cmpuint (turns, >=, 4);

	out = lrg_wiring_to_data (wiring);
	g_assert_true (lrg_wiring_load_data (other, out, NULL, NULL, &error));
	g_assert_no_error (error);
	again = lrg_wiring_to_data (other);
	g_assert_cmpstr (out, ==, again);
	{
		g_auto(GStrv) loose = lrg_wiring_get_loose (other);

		g_assert_cmpuint (g_strv_length (loose), ==, 0);
	}
	/* the state of the one in the other */
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) read = NULL;
		g_autoptr(GBytes)         bytes = NULL;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (wiring), buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
		read = lrg_state_buffer_new_from_bytes (bytes);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), read, &error));
		for (i = 0; i < 600; i++)
		{
			lrg_wiring_step (wiring, 0.1);
			lrg_wiring_step (other, 0.1);
			g_assert_cmpfloat (look (wiring, "van/Cell").level, ==, look (other, "van/Cell").level);
		}
	}
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) why = NULL;
		g_autofree gchar *after = NULL;

		if (lrg_wiring_load_data (other, bad[i], "x", NULL, &why))
			g_error ("taken: %s", bad[i]);
		g_assert_error (why, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE);
		after = lrg_wiring_to_data (other);
		g_assert_nonnull (strstr (after, "van/Cell"));
		g_assert_null (strstr (after, "\"x/"));
	}
	/* what is not there leaves a contact alone, and is told */
	lrg_wiring_part_init (&part, LRG_WIRING_KIND_SWITCH);
	part.control = "Ghost";
	g_assert_cmpuint (lrg_wiring_add (other, "Alone", &part, NULL), !=, 0);
	lrg_wiring_step (other, 0.1);
	g_assert_true (look (other, "Alone").closed);
	{
		g_auto(GStrv) loose = lrg_wiring_get_loose (other);

		g_assert_true (g_strv_contains ((const gchar *const *) loose, "Alone: Ghost"));
	}
	/* the net outlives the installation */
	{
		g_autoptr(LrgControlNet) net = g_object_ref (lrg_wiring_get_controls (other));

		g_clear_object (&other);
		lrg_control_net_step (net, 0.1);
		g_assert_false (lrg_control_net_get (net, "van/Cell.level", NULL));
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/control/gates", test_gates);
	g_test_add_func ("/control/memory", test_memory);
	g_test_add_func ("/control/times", test_times);
	g_test_add_func ("/control/compare", test_compare);
	g_test_add_func ("/control/needs", test_needs);
	g_test_add_func ("/control/rings", test_rings);
	g_test_add_func ("/control/random", test_random);
	g_test_add_func ("/control/meters", test_meters);
	g_test_add_func ("/control/signal", test_signal);
	g_test_add_func ("/control/errors", test_errors);
	g_test_add_func ("/control/state", test_state);
	g_test_add_func ("/control/save", test_save);
	g_test_add_func ("/control/relay", test_relay);
	g_test_add_func ("/control/files", test_files);
	return g_test_run ();
}
