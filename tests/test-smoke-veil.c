/* test-smoke-veil.c - smoke that hides
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

static const gfloat calm[3] = { 0.0f, 0.0f, 0.0f };

/* A puff of 1 m and 20 m2: its middle has 20 / (2 pi) = 3.18; checked against summing it up. */
static void
test_depth (void)
{
	g_autoptr(LrgSmokeVeil) veil = lrg_smoke_veil_new ();
	const gfloat            at[3] = { 0.0f, 1.0f, 0.0f };
	GRand                  *dice = g_rand_new_with_seed (5);
	guint                   i;

	g_assert_cmpuint (lrg_smoke_veil_get_count (veil), ==, 0);
	g_assert_cmpfloat (lrg_smoke_veil_get_depth (veil, calm, at), ==, 0.0);
	lrg_smoke_veil_add (veil, at, 1.0, 20.0, 0.0);
	g_assert_cmpuint (lrg_smoke_veil_get_count (veil), ==, 1);
	for (i = 0; i < 1000; i++)
	{
		gfloat  a[3], b[3];
		gdouble sum = 0.0, length = 0.0;
		guint   k, n = 400;

		for (k = 0; k < 3; k++)
		{
			a[k] = (gfloat) g_rand_double_range (dice, -5.0, 5.0);
			b[k] = (gfloat) g_rand_double_range (dice, -5.0, 5.0);
			length += (gdouble) ((b[k] - a[k]) * (b[k] - a[k]));
		}
		length = sqrt (length);
		for (k = 0; k < n; k++)
		{
			const gdouble t = ((gdouble) k + 0.5) / n;
			gdouble       square = 0.0;
			guint         j;

			for (j = 0; j < 3; j++)
				square += pow ((gdouble) a[j] + t * (gdouble) (b[j] - a[j]) - (gdouble) at[j], 2.0);
			sum += 20.0 / pow (2.0 * G_PI, 1.5) * exp (-0.5 * square) * length / n;
		}
		g_assert_cmpfloat_with_epsilon (lrg_smoke_veil_get_depth (veil, a, b), sum, 0.02);
		/* there and back is the same */
		g_assert_cmpfloat_with_epsilon (lrg_smoke_veil_get_depth (veil, a, b), lrg_smoke_veil_get_depth (veil, b, a), 1e-9);
	}
	g_rand_free (dice);
}

/* One sees into it, not through it; and past it. */
static void
test_reach (void)
{
	g_autoptr(LrgSmokeVeil) veil = lrg_smoke_veil_new ();
	const gfloat            from[3] = { -10.0f, 1.0f, 0.0f }, ahead[3] = { 1.0f, 0.0f, 0.0f }, at[3] = { 0.0f, 1.0f, 0.0f }, away[3] = { 0.0f, 0.0f, 1.0f };
	gdouble                 far;

	g_assert_cmpfloat (lrg_smoke_veil_get_reach (veil, from, ahead, 50.0), ==, 50.0);
	lrg_smoke_veil_add (veil, at, 1.0, 60.0, 0.0);
	far = lrg_smoke_veil_get_reach (veil, from, ahead, 50.0);
	g_assert_cmpfloat (far, >, 8.0);
	g_assert_cmpfloat (far, <, 11.0);
	g_assert_cmpfloat (lrg_smoke_veil_get_reach (veil, from, away, 50.0), ==, 50.0);
	/* nonsense gives nothing */
	{
		const gfloat bad[3] = { NAN, 0.0f, 0.0f };

		lrg_smoke_veil_add (veil, bad, 1.0, 20.0, 0.0);
		lrg_smoke_veil_add (veil, at, 1.0, NAN, 0.0);
		lrg_smoke_veil_add (veil, at, 1.0, -1.0, 0.0);
		lrg_smoke_veil_push (veil, bad, 1.0);
		lrg_smoke_veil_step (veil, bad, 0.1);
		g_assert_cmpuint (lrg_smoke_veil_get_count (veil), ==, 1);
	}
}

/* It goes with the wind, widens, and is gone in the end; never more than there may be. */
static void
test_drift (void)
{
	g_autoptr(LrgSmokeVeil) veil = lrg_smoke_veil_new ();
	const gfloat            at[3] = { 0.0f, 1.0f, 0.0f }, wind[3] = { 2.0f, 0.0f, 0.0f };
	const gfloat            a[3] = { 20.0f, 1.0f, -9.0f }, b[3] = { 20.0f, 1.0f, 9.0f };
	guint                   i;

	lrg_smoke_veil_add (veil, at, 0.5, 40.0, 0.0);
	g_assert_cmpfloat (lrg_smoke_veil_get_depth (veil, a, b), <, 1e-6);
	for (i = 0; i < 100; i++)
		lrg_smoke_veil_step (veil, wind, 0.1);
	g_assert_cmpfloat (lrg_smoke_veil_get_depth (veil, a, b), >, 0.5);
	for (i = 0; i < 3000 && lrg_smoke_veil_get_count (veil) > 0; i++)
		lrg_smoke_veil_step (veil, wind, 0.1);
	g_assert_cmpuint (lrg_smoke_veil_get_count (veil), ==, 0);
	for (i = 0; i < 1000; i++)
	{
		const gfloat there[3] = { 3.0f * (gfloat) i, 0.0f, 0.0f };

		lrg_smoke_veil_add (veil, there, 0.5, 10.0, 0.0);
	}
	g_assert_cmpuint (lrg_smoke_veil_get_count (veil), ==, LRG_SMOKE_VEIL_MOST);
}

/* A charge makes a gap in a wall of smoke. */
static void
test_push (void)
{
	g_autoptr(LrgSmokeVeil) veil = lrg_smoke_veil_new ();
	const gfloat            from[3] = { 0.0f, 1.0f, -8.0f }, to[3] = { 0.0f, 1.0f, 8.0f }, at[3] = { 0.0f, 1.0f, 0.0f };
	gdouble                 before;
	gint                    i;

	for (i = -6; i <= 6; i++)
	{
		const gfloat there[3] = { (gfloat) i, 1.0f, 0.0f };

		lrg_smoke_veil_add (veil, there, 0.7, 12.0, 0.0);
	}
	before = lrg_smoke_veil_get_depth (veil, from, to);
	g_assert_cmpfloat (before, >, 3.0);
	lrg_smoke_veil_push (veil, at, 0.18);
	g_test_message ("%.1f before, %.1f after", before, lrg_smoke_veil_get_depth (veil, from, to));
	g_assert_cmpfloat (lrg_smoke_veil_get_depth (veil, from, to), <, 0.5 * before);
}

/* Saved, loaded and gone on is as never having stopped; what is damaged changes nothing. */
static void
test_state (void)
{
	g_autoptr(LrgSmokeVeil)   a = lrg_smoke_veil_new (), b = lrg_smoke_veil_new ();
	g_autoptr(LrgStateBuffer) kept = lrg_state_buffer_new (), one = lrg_state_buffer_new (), two = lrg_state_buffer_new ();
	const gfloat              wind[3] = { 1.0f, 0.0f, 0.3f };
	g_autoptr(GError)         error = NULL;
	guint                     i;

	for (i = 0; i < 40; i++)
	{
		const gfloat at[3] = { 0.1f * (gfloat) i, 0.5f, 0.0f };

		lrg_smoke_veil_add (a, at, 0.3, 5.0, 0.4);
		lrg_smoke_veil_step (a, wind, 0.1);
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), kept);
	lrg_state_buffer_rewind (kept);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), kept, &error));
	g_assert_no_error (error);
	for (i = 0; i < 50; i++)
	{
		lrg_smoke_veil_step (a, wind, 0.1);
		lrg_smoke_veil_step (b, wind, 0.1);
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), one);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (b), two);
	g_assert_cmpuint (lrg_state_buffer_checksum (one), ==, lrg_state_buffer_checksum (two));
	lrg_state_buffer_reset (kept);
	lrg_state_buffer_write_uint32 (kept, 99);
	lrg_state_buffer_rewind (kept);
	g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), kept, &error));
	g_assert_nonnull (error);
	g_assert_cmpuint (lrg_smoke_veil_get_count (b), ==, lrg_smoke_veil_get_count (a));
}

static LrgWorld3D *
load (const gchar *switches,
      const gchar *nodes)
{
	g_autofree gchar   *dir = g_dir_make_tmp ("veil-XXXXXX", NULL);
	g_autofree gchar   *path = g_build_filename (dir, "field.rlevel", NULL);
	g_autofree gchar   *text = g_strconcat ("type: level\nname: field\ndefault_view: 3d\n", switches, "nodes:\n"
	                                        "  - name: Air\n    components:\n      - {type: air-flow3d, props: {wind-speed: 0}}\n"
	                                        "  - name: Life\n    components:\n      - {type: life3d}\n"
	                                        "  - name: Sun\n    transform: {rotation: [-0.9, 0.6, 0]}\n    visual: {kind: light, params: {light_type: directional, intensity: 2.0}}\n"
	                                        "  - name: Floor\n    transform: {location: [0, -0.25, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [60, 0.25, 60]}]}\n",
	                                        nodes, NULL);
	g_autoptr(LrgLevel) level = NULL;
	g_autoptr(GError)   error = NULL;
	LrgWorld3D         *world = lrg_world3d_new ();

	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
}

/* All that smokes gives to it, but only with its part on. */
static void
test_level (void)
{
	static const gchar *const nodes[] = {
		"  - name: S\n    components:\n      - {type: smoke3d, props: {rate: 8}}\n",
		"  - name: S\n    components:\n      - {type: flame3d, props: {kind: petrol, watts: 800000, radius: 0.5}}\n",
		"  - name: S\n    components:\n      - {type: blowout3d, props: {lit: true}}\n"
	};
	guint i;

	for (i = 0; i < 2u * G_N_ELEMENTS (nodes); i++)
	{
		g_autoptr(LrgWorld3D) world = load (i % 2u == 0 ? "materials: {smoke-hides: on}\n" : "", nodes[i / 2u]);
		LrgSmokeVeil         *veil;

		run (world, 10.0);
		veil = lrg_smoke_veil_of (world);
		g_test_message ("%u: %u puffs", i, lrg_smoke_veil_get_count (veil));
		if (i % 2u == 0)
			g_assert_cmpuint (lrg_smoke_veil_get_count (veil), >, 0);
		else
			g_assert_cmpuint (lrg_smoke_veil_get_count (veil), ==, 0);
	}
}

/* The same for who asks in each step and who asks once at the end. */
static void
test_asking (void)
{
	guint64 sums[2];
	guint   i, k;

	for (i = 0; i < 2u; i++)
	{
		g_autoptr(LrgWorld3D)     world = load ("materials: {smoke-hides: on}\n", "  - name: S\n    components:\n      - {type: smoke3d, props: {rate: 8, lasts: 3}}\n");
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		for (k = 0; k < 600; k++)
		{
			lrg_world3d_step (world, 1.0f / 60.0f);
			if (i == 0)
				(void) lrg_smoke_veil_of (world);
		}
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_smoke_veil_of (world)), buffer);
		sums[i] = lrg_state_buffer_checksum (buffer);
	}
	g_assert_cmpuint (sums[0], ==, sums[1]);
}

/* A deer sees somebody over open ground, and not when smoke lies between them. */
static void
test_hides (void)
{
	gdouble sure[3];
	guint   i;

	for (i = 0; i < 3u; i++)
	{
		g_autofree gchar     *nodes = g_strconcat ("  - name: Deer\n    transform: {location: [0, 0, 0]}\n    components:\n      - {type: creature3d, props: {species: deer, guided: true}}\n",
		                                           i > 0 ? "  - name: S\n    transform: {location: [0, 0.8, -9]}\n    components:\n      - {type: smoke3d, props: {rate: 60, radius: 1.5}}\n" : "", NULL);
		g_autoptr(LrgWorld3D) world = load (i == 2 ? "" : "materials: {smoke-hides: on}\n", nodes);
		LrgCreatureComponent *deer = LRG_CREATURE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Deer"), LRG_TYPE_CREATURE_COMPONENT));
		const gdouble         there[3] = { 0.0, 0.0, -25.0 }, here[3] = { 0.0, 0.0, 0.0 }, ahead[3] = { 0.0, 0.0, -1.0 };
		LrgLife              *life;
		LrgLifePercept        seen[16];
		guint                 n, k;

		run (world, 6.0);
		life = lrg_creature_component_get_life (deer);
		g_assert_nonnull (life);
		(void) lrg_life_put (life, lrg_creature_component_get_id (deer), here, NULL, ahead);
		g_assert_cmpuint (lrg_life_set_thing (life, 0, "wolf", there, 1.0, 0.0, 0.0), >, 0);
		run (world, 1.0);
		n = MIN (lrg_life_get_percepts (life, lrg_creature_component_get_id (deer), seen, 16), 16);
		sure[i] = 0.0;
		for (k = 0; k < n; k++)
			if (g_strcmp0 (seen[k].kind, "wolf") == 0)
				sure[i] = MAX (sure[i], seen[k].certainty);
		g_test_message ("%u: sure of it to %.2f", i, sure[i]);
	}
	g_assert_cmpfloat (sure[0], >, 0.1);
	g_assert_cmpfloat (sure[1], <, 0.2 * sure[0]);
	/* without the part as ever */
	g_assert_cmpfloat (sure[2], >, 0.1);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/smoke-veil/depth", test_depth);
	g_test_add_func ("/smoke-veil/reach", test_reach);
	g_test_add_func ("/smoke-veil/drift", test_drift);
	g_test_add_func ("/smoke-veil/push", test_push);
	g_test_add_func ("/smoke-veil/state", test_state);
	g_test_add_func ("/smoke-veil/level", test_level);
	g_test_add_func ("/smoke-veil/asking", test_asking);
	g_test_add_func ("/smoke-veil/hides", test_hides);
	return g_test_run ();
}
