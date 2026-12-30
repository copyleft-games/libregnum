/* test-strike-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hammers that fall on nails, and things that fall on each other, by the ordinary
 * physics of a level; and that nothing of it is there while "striking" is off.
 */

#include <math.h>
#include "lrg-strike-scene.h"

/* What the library of f632c240 gives, built from the same scene with the same compiler.
 * The two with friction are newer: until 0.38 was finished, contacts that friction has
 * nothing to say about were weakened all the same.  And newer again since 0.47: things in
 * this scene touch meshes at more than 64 points, of which the last were lost before, and
 * how deep a long thing is in a small triangle is not measured beside it any more. */
static const struct
{
	const gchar *parts;
	const gchar *sum;
	guint        marks;
} before[] = {
	{ NULL, "44ab0293cd3e2b7aaa3019ab582b160e9a38b4465d9f73f12b62119ac3082791", 0 },
	{ "weight", "db846a751bf02713cceea8c3d6acad7616de1529af42b37629e6477f6a91368b", 0 },
	{ "weight, friction, breaking, joints", "98f0fef05d6daa0798e062e0a53ae67f6c4c4d0f002844069d21aa489ca086e4", 24 },
	/* switched off by name it is as if nobody had said anything */
	{ "weight, friction, breaking, joints, striking: off", "98f0fef05d6daa0798e062e0a53ae67f6c4c4d0f002844069d21aa489ca086e4", 24 }
};

static void
test_off (void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (before); i++)
	{
		guint             marks = 0;
		g_autofree gchar *sum = strike_scene_sum (before[i].parts, &marks);

		g_assert_cmpuint (marks, ==, before[i].marks);
#if defined (__x86_64__) && defined (__GLIBC__)
		g_assert_cmpstr (sum, ==, before[i].sum);
#else
		/* other processors and C libraries have other last digits in the oldest parts */
		(void) sum;
#endif
	}
}

/* on, it is another level, and the same one each time */
static void
test_on (void)
{
	const gchar      *parts = "weight, friction, breaking, joints, striking";
	guint             marks = 0;
	g_autofree gchar *one = strike_scene_sum (parts, &marks);
	g_autofree gchar *two = strike_scene_sum (parts, NULL);

	g_test_message ("%u marks", marks);
	g_assert_cmpstr (one, ==, two);
	g_assert_cmpstr (one, !=, before[2].sum);
	g_assert_cmpuint (marks, >, 3);
}

/* ==========================================================================
 * A bench with a nail
 * ========================================================================== */

typedef struct
{
	LrgWorld3D         *world;
	LrgEntity3D        *board;
	LrgEntity3D        *beam;
	LrgEntity3D        *place;
	LrgDrivenComponent *nail;
	LrgEntity3D        *hammer;
	guint               struck;
	guint               home;
	guint               out;
	gdouble             force;
} Bench;

static void
on_struck (LrgDrivenComponent *nail,
           LrgStrike          *strike,
           Bench              *bench)
{
	(void) nail;
	bench->struck++;
	bench->force = lrg_strike_get_force (strike);
}

static void
on_home (LrgDrivenComponent *nail,
         Bench              *bench)
{
	(void) nail;
	bench->home++;
}

static void
on_out (LrgDrivenComponent *nail,
        Bench              *bench)
{
	(void) nail;
	bench->out++;
}

/* a board of 2 cm on a beam, its top at 0, and a nail in the middle */
static void
bench_init (Bench       *bench,
            const gchar *parts,
            gfloat       depth,
            gboolean     moves)
{
	const gfloat at[3] = { 0, -0.01f, 0 };
	const gfloat size[3] = { 0.5f, 0.02f, 0.12f };
	const gfloat below[3] = { 0, -0.0701f, 0 };
	const gfloat beam[3] = { moves ? 0.1f : 0.5f, 0.1f, 0.12f };
	const gfloat top[3] = { 0, 0.01f, 0 };

	memset (bench, 0, sizeof *bench);
	bench->world = lrg_world3d_new ();
	(void) lrg_world3d_ensure_physics (bench->world);
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (bench->world)), parts, NULL));
	bench->beam = strike_scene_thing (bench->world, "beam", LRG_DYNAMICS_BODY_STATIC, below, beam, "pine", FALSE);
	bench->board = strike_scene_thing (bench->world, "board", moves ? LRG_DYNAMICS_BODY_DYNAMIC : LRG_DYNAMICS_BODY_STATIC, at, size, "pine", FALSE);
	bench->place = lrg_entity3d_new_with_name ("nail");
	bench->nail = lrg_driven_component_new (NULL);
	g_object_set (bench->nail, "depth", depth, "target-guid", lrg_entity3d_ensure_guid (bench->beam), NULL);
	lrg_entity3d_add_component (bench->place, LRG_COMPONENT (bench->nail));
	lrg_entity3d_set_position (bench->place, top);
	lrg_entity3d_add_child (bench->board, bench->place);
	g_signal_connect (bench->nail, "struck", G_CALLBACK (on_struck), bench);
	g_signal_connect (bench->nail, "home", G_CALLBACK (on_home), bench);
	g_signal_connect (bench->nail, "out", G_CALLBACK (on_out), bench);
}

static void
bench_clear (Bench *bench)
{
	g_object_unref (bench->nail);
	g_object_unref (bench->place);
	g_object_unref (bench->world);
}

static void
run (LrgWorld3D *world,
     guint       steps)
{
	while (steps-- > 0)
		lrg_world3d_step (world, 1.0f / 60.0f);
}

/* a hammer head over the nail that comes down with @speed */
static void
drop_hammer (Bench       *bench,
             const gchar *made_of,
             gfloat       speed)
{
	gfloat                 free = 0.0f;
	gfloat                 depth;
	const gfloat           size[3] = { 0.04f, 0.1f, 0.04f };
	gfloat                 at[3] = { 0.004f, 0, 0.003f };
	const gfloat           v[3] = { 0, -speed, 0 };
	LrgRigidBodyComponent *body;

	g_object_get (bench->nail, "depth", &depth, NULL);
	free = 0.08f - depth;
	at[1] = free + 0.05f + 0.05f;
	bench->hammer = strike_scene_thing (bench->world, "hammer", LRG_DYNAMICS_BODY_DYNAMIC, at, size, made_of, FALSE);
	body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (bench->hammer, LRG_TYPE_RIGID_BODY_COMPONENT));
	g_object_set (body, "ccd", TRUE, NULL);
	run (bench->world, 1);
	lrg_rigid_body_component_set_linear_velocity (body, v);
}

static gfloat
depth_of (Bench *bench)
{
	gfloat depth;

	g_object_get (bench->nail, "depth", &depth, NULL);
	return depth;
}

static gboolean
is_gone (LrgEntity3D *thing)
{
	LrgComponent *panel = lrg_entity3d_get_component (thing, LRG_TYPE_FAILURE_COMPONENT);

	return panel != NULL && lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (panel)) != NULL && lrg_failure_sheet_is_gone (lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (panel)));
}

/* What the user asked for: an ice hammer breaks on a steel nail, an iron one drives it.
 * Nobody but gravity and the solver moves anything. */
static void
test_hammers (void)
{
	static const gchar *const made_of[] = { "ice", "cast-iron", "rubber" };
	gfloat went[3];
	guint  i;

	for (i = 0; i < 3; i++)
	{
		Bench bench;

		bench_init (&bench, "weight, breaking, striking", 0.02f, FALSE);
		drop_hammer (&bench, made_of[i], 5.0f);
		run (bench.world, 8);
		went[i] = depth_of (&bench) - 0.02f;
		g_test_message ("%s: the nail goes %.2f mm by %.0f N; %u blows; %s", made_of[i], 1e3 * went[i], bench.force, bench.struck, is_gone (bench.hammer) ? "the hammer is in pieces" : "the hammer is whole");
		g_assert_cmpuint (bench.struck, >=, 1);
		g_assert_cmpint (is_gone (bench.hammer), ==, i == 0);
		bench_clear (&bench);
	}
	g_assert_cmpfloat (went[0], <, 0.001f);
	g_assert_cmpfloat (went[1], >, 0.007f);
	g_assert_cmpfloat (went[1], <, 0.016f);
	g_assert_cmpfloat (went[2], <, 0.002f);
}

/* off, a nail is a picture: nothing hears anything */
static void
test_nail_off (void)
{
	Bench bench;

	bench_init (&bench, "weight, breaking", 0.02f, FALSE);
	drop_hammer (&bench, "cast-iron", 5.0f);
	run (bench.world, 20);
	g_assert_cmpfloat (depth_of (&bench), ==, 0.02f);
	g_assert_cmpuint (bench.struck, ==, 0);
	g_assert_nonnull (lrg_entity3d_get_component (bench.place, LRG_TYPE_MESH_RENDERER_COMPONENT));
	{
		LrgStriker   hammer;
		const gfloat down[3] = { 0, -1, 0 };

		lrg_striker_init (&hammer, LRG_STRIKER_LUMP, NULL, NULL, 0.04, 0.1, 1.0);
		lrg_striker_set_substance (&hammer, lrg_substance_library_get (lrg_substance_library_get_default (), "cast-iron", NULL));
		g_assert_null (lrg_driven_component_strike (bench.nail, &hammer, down, 5.0));
	}
	bench_clear (&bench);
}

/* the length of a step is no part of the answer: at a thousandth of a second the hammer
 * goes along with the nail for some steps */
static void
test_steps (void)
{
	gfloat went[2];
	guint  i;

	for (i = 0; i < 2; i++)
	{
		Bench  bench;
		guint  n;
		gfloat last = 0.02f;
		guint  moving = 0;

		bench_init (&bench, "weight, striking", 0.02f, FALSE);
		drop_hammer (&bench, "cast-iron", 5.0f);
		if (i == 1)
		{
			g_object_set (bench.world, "fixed-step", 0.0005f, NULL);
			lrg_dynamics_world_set_step_limits (lrg_world3d_ensure_physics (bench.world), 0.0005f, 1, NULL);
		}
		for (n = 0; n < (i == 0 ? 6u : 100u); n++)
		{
			LrgMeshRendererComponent *looks;
			gsize                     floats = 0;
			const gfloat             *p;
			gfloat                    top = 0.0f;
			gsize                     k;

			lrg_world3d_step (bench.world, i == 0 ? 1.0f / 60.0f : 0.0005f);
			looks = LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (bench.place, LRG_TYPE_MESH_RENDERER_COMPONENT));
			p = lrg_mesh_data_get_positions (lrg_mesh_renderer_component_get_mesh_data (looks), &floats);
			for (k = 1; k < floats; k += 3)
				top = MAX (top, p[k]);
			if (fabsf (top - last) > 1e-5f)
				moving++;
			last = top;
		}
		went[i] = depth_of (&bench) - 0.02f;
		g_test_message ("steps of %s: %.2f mm, %u of them moving", i == 0 ? "1/60 s" : "0.5 ms", 1e3 * went[i], moving);
		if (i == 1)
			g_assert_cmpuint (moving, >, 5);
		bench_clear (&bench);
	}
	g_assert_cmpfloat_with_epsilon (went[0], went[1], 0.1f * went[0]);
}

/* Wherever in a step it gets there, however long that is, and whether the solver lets it
 * touch, slows it before or sends it back at once (iron on steel springs well): it is the
 * same blow. */
static void
test_any_step (void)
{
	static const gfloat steps[] = { 1.0f / 60.0f, 1.0f / 120.0f, 1.0f / 480.0f, 0.0005f };
	gfloat least = 1.0f;
	gfloat most = 0.0f;
	guint  i;
	guint  k;

	for (i = 0; i < G_N_ELEMENTS (steps); i++)
		for (k = 0; k < 8; k++)
		{
			Bench        bench;
			gfloat       at[3];
			gfloat       went;
			gdouble      time = 0.0;
			const gfloat down[3] = { 0, -5, 0 };

			bench_init (&bench, k % 2 == 0 ? "weight, striking" : "weight, friction, striking", 0.02f, FALSE);
			drop_hammer (&bench, "cast-iron", 0.0f);
			lrg_world3d_set_fixed_step (bench.world, steps[i]);
			(void) lrg_dynamics_world_set_step_limits (lrg_world3d_ensure_physics (bench.world), steps[i], 1, NULL);
			lrg_entity3d_get_position (bench.hammer, at);
			at[1] = 0.22f + 0.011f * (gfloat) k;
			lrg_entity3d_set_position (bench.hammer, at);
			lrg_rigid_body_component_set_linear_velocity (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (bench.hammer, LRG_TYPE_RIGID_BODY_COMPONENT)), down);
			while (bench.struck == 0 && time < 0.1)
			{
				lrg_world3d_step (bench.world, steps[i]);
				time += steps[i];
			}
			went = depth_of (&bench) - 0.02f;
			g_test_message ("step %.5f, from %u: %.2f mm", steps[i], k, 1e3 * went);
			least = MIN (least, went);
			most = MAX (most, went);
			g_assert_cmpuint (bench.struck, ==, 1);
			bench_clear (&bench);
		}
	g_test_message ("between %.2f and %.2f mm", 1e3 * least, 1e3 * most);
	g_assert_cmpfloat (most, <, 1.12f * least);
}

/* A board that hangs in the air is held by the nail that was driven through it. */
static void
test_home (void)
{
	Bench        bench;
	LrgStriker   hammer;
	const gfloat down[3] = { 0, -1, 0 };
	gfloat       at[3];
	guint        i;

	bench_init (&bench, "weight, striking, joints", 0.03f, TRUE);
	run (bench.world, 2);
	lrg_striker_init (&hammer, LRG_STRIKER_LUMP, NULL, NULL, 0.04, 0.1, 1.15);
	lrg_striker_set_substance (&hammer, lrg_substance_library_get (lrg_substance_library_get_default (), "cast-iron", NULL));
	for (i = 0; i < 20 && bench.home == 0; i++)
	{
		g_autoptr(LrgStrike) strike = lrg_driven_component_strike (bench.nail, &hammer, down, 6.0);

		g_assert_nonnull (strike);
		run (bench.world, 1);
	}
	g_test_message ("home after %u blows", i);
	g_assert_cmpuint (bench.home, ==, 1);
	{
		gboolean home;
		gfloat   hold;
		gfloat   bend;

		g_object_get (bench.nail, "home", &home, "hold", &hold, "bend", &bend, NULL);
		g_assert_true (home);
		g_assert_cmpfloat (hold, >, 1000.0f);
		g_assert_cmpfloat (bend, ==, 0.0f);
	}
	run (bench.world, 2);
	{
		LrgComponent *joint = lrg_entity3d_get_component (bench.board, LRG_TYPE_FASTENING_COMPONENT);

		g_assert_nonnull (joint);
		g_assert_nonnull (lrg_fastening_component_get_fastened (LRG_FASTENING_COMPONENT (joint)));
	}
	/* turned over: gravity goes up, and the board stays where it is */
	{
		const gfloat up[3] = { 0, 9.81f, 0 };

		(void) lrg_dynamics_world_set_gravity (lrg_world3d_ensure_physics (bench.world), up, NULL);
		run (bench.world, 120);
		lrg_entity3d_get_world_position (bench.board, at);
		g_assert_cmpfloat_with_epsilon (at[1], -0.01f, 0.005f);
	}
	/* without the nail it goes */
	g_object_set (bench.nail, "holds", FALSE, NULL);
	run (bench.world, 60);
	lrg_entity3d_get_world_position (bench.board, at);
	g_assert_cmpfloat (at[1], >, 0.5f);
	bench_clear (&bench);
}

static void
test_out (void)
{
	Bench        bench;
	gfloat       hold;
	gfloat       at[3];

	bench_init (&bench, "weight, striking", 0.03f, FALSE);
	run (bench.world, 3);
	g_object_get (bench.nail, "hold", &hold, NULL);
	g_assert_cmpfloat (hold, >, 100.0f);
	g_assert_false (lrg_driven_component_pull (bench.nail, 0.5 * hold));
	g_assert_true (lrg_driven_component_pull (bench.nail, 1.2 * hold));
	g_assert_cmpuint (bench.out, ==, 1);
	g_assert_false (lrg_driven_component_pull (bench.nail, 1.2 * hold));
	run (bench.world, 90);
	/* it lies somewhere */
	lrg_entity3d_get_world_position (bench.place, at);
	g_assert_true (isfinite (at[0] + at[1] + at[2]));
	g_assert_cmpfloat (at[1], <, 0.05f);
	bench_clear (&bench);
}

/* half in and bent, it is so again after a save; and a guest sees what the host says */
static void
test_saved (void)
{
	Bench                      bench;
	Bench                      other;
	g_autoptr(LrgSaveContext)  writes = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext)  reads = NULL;
	g_autoptr(GError)          error = NULL;
	g_autofree gchar          *text = NULL;
	LrgStriker                 hammer;
	const gfloat               aslant[3] = { 1.8f, -1, 0 };
	gfloat                     numbers[4];

	bench_init (&bench, "weight, striking", 0.02f, FALSE);
	bench_init (&other, "weight, striking", 0.0f, FALSE);
	/* soft enough to stop half-way */
	g_object_set (bench.nail, "made-of", "mild-steel", NULL);
	g_object_set (other.nail, "made-of", "mild-steel", NULL);
	run (bench.world, 2);
	lrg_striker_init (&hammer, LRG_STRIKER_LUMP, NULL, NULL, 0.04, 0.1, 1.15);
	lrg_striker_set_substance (&hammer, lrg_substance_library_get (lrg_substance_library_get_default (), "cast-iron", NULL));
	lrg_strike_free (lrg_driven_component_strike (bench.nail, &hammer, aslant, 1.6));
	run (bench.world, 2);
	g_object_get (bench.nail, "depth", &numbers[0], "bend", &numbers[1], NULL);
	g_test_message ("%.1f mm in, bent by %.0f degrees", 1e3 * numbers[0], numbers[1]);
	g_assert_cmpfloat (numbers[1], >, 1.0f);

	lrg_save_context_begin_section (writes, "nail");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (bench.nail), writes, &error));
	lrg_save_context_end_section (writes);
	text = lrg_save_context_to_string (writes, &error);
	g_assert_no_error (error);
	reads = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (reads, "nail"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (other.nail), reads, &error));
	run (other.world, 2);
	g_object_get (other.nail, "depth", &numbers[2], "bend", &numbers[3], NULL);
	g_assert_cmpfloat (numbers[2], ==, numbers[0]);
	g_assert_cmpfloat (numbers[3], ==, numbers[1]);

	/* the same, as a host sends it */
	{
		g_autoptr(LrgFailureNet)  net = lrg_failure_net_new (other.world, FALSE);
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) got = NULL;
		const guint8             *data;
		gsize                     size;

		g_assert_null (lrg_driven_component_strike (other.nail, &hammer, aslant, 5.0));
		g_assert_false (lrg_driven_component_pull (other.nail, 1e6));
		lrg_strike_free (lrg_driven_component_strike (bench.nail, &hammer, aslant, 1.6));
		lrg_driven_save_state (lrg_driven_component_get_driven (bench.nail), buffer);
		data = lrg_state_buffer_get_data (buffer, &size);
		got = lrg_state_buffer_new_from_data (data, size);
		g_assert_true (lrg_driven_load_state (lrg_driven_component_get_driven (other.nail), got, &error));
		run (other.world, 1);
		g_object_get (bench.nail, "bend", &numbers[0], NULL);
		g_object_get (other.nail, "bend", &numbers[1], NULL);
		g_assert_cmpfloat (numbers[0], ==, numbers[1]);
		g_assert_cmpfloat (numbers[0], >, numbers[3]);
	}
	bench_clear (&bench);
	bench_clear (&other);
}

/* ==========================================================================
 * Any two
 * ========================================================================== */

/* two things, the one falls on the other; @turned: they come into the level the other way
 * round */
static void
two_things (const gchar *under,
            const gchar *over,
            gfloat       speed,
            gfloat       thick,
            gboolean     turned,
            guint       *marks,
            gfloat      *at)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	const gfloat           low[3] = { 0, 0, 0 };
	const gfloat           high[3] = { 0.01f, 0.25f, 0.02f };
	const gfloat           flat[3] = { 0.4f, thick, 0.4f };
	const gfloat           lump[3] = { 0.12f, 0.1f, 0.12f };
	const gfloat           v[3] = { 0, -speed, 0 };
	LrgEntity3D           *a = NULL;
	LrgEntity3D           *b;
	guint                  i;

	(void) lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (world)), "weight, breaking, striking", NULL));
	if (!turned)
		a = strike_scene_thing (world, "under", LRG_DYNAMICS_BODY_STATIC, low, flat, under, TRUE);
	b = strike_scene_thing (world, "over", LRG_DYNAMICS_BODY_DYNAMIC, high, lump, over, TRUE);
	if (turned)
		a = strike_scene_thing (world, "under", LRG_DYNAMICS_BODY_STATIC, low, flat, under, TRUE);
	run (world, 1);
	lrg_rigid_body_component_set_linear_velocity (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (b, LRG_TYPE_RIGID_BODY_COMPONENT)), v);
	run (world, 8);
	for (i = 0; i < 2; i++)
	{
		LrgFailureSheet *sheet = lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (lrg_entity3d_get_component (i == 0 ? a : b, LRG_TYPE_FAILURE_COMPONENT)));

		marks[i] = lrg_failure_sheet_get_n_scars (sheet) + (lrg_failure_sheet_is_gone (sheet) ? 100u : 0u);
	}
	lrg_entity3d_get_world_position (b, at);
}

static void
test_two (void)
{
	static const struct
	{
		const gchar *under;
		const gchar *over;
		gfloat       speed;
		gfloat       thick;
		gboolean     breaks[2];
	} tests[] = {
		{ "tile", "cast-iron", 6.0f, 0.02f, { TRUE, FALSE } },
		{ "cast-iron", "ice", 7.0f, 0.03f, { FALSE, TRUE } },
		{ "window-glass", "oak", 6.0f, 0.005f, { TRUE, FALSE } },
		{ "mild-steel", "brick", 1.0f, 0.03f, { FALSE, FALSE } }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (tests); i++)
	{
		guint  marks[2][2];
		gfloat at[2][3];

		two_things (tests[i].under, tests[i].over, tests[i].speed, tests[i].thick, FALSE, marks[0], at[0]);
		two_things (tests[i].under, tests[i].over, tests[i].speed, tests[i].thick, TRUE, marks[1], at[1]);
		g_test_message ("%s on %s: %u and %u marks", tests[i].over, tests[i].under, marks[0][0], marks[0][1]);
		g_assert_cmpuint (marks[0][0], ==, marks[1][0]);
		g_assert_cmpuint (marks[0][1], ==, marks[1][1]);
		/* the solver takes bodies, and shards, in the order they came */
		g_assert_cmpfloat_with_epsilon (at[0][1], at[1][1], 1e-2f);
		g_assert_cmpint (marks[0][0] >= 100u, ==, tests[i].breaks[0]);
		g_assert_cmpint (marks[0][1] >= 100u, ==, tests[i].breaks[1]);
	}
}

/* a player with a hammer that is moved by hand */
static void
test_between (void)
{
	Bench                bench;
	const gfloat         point[3] = { 0, 0.06f, 0 };
	const gfloat         on_board[3] = { 0.1f, 0, 0 };
	const gfloat         down[3] = { 0, -1, 0 };
	const gfloat         nowhere[3] = { 0, 0, 0 };
	const gfloat         hand[3] = { 0, 2, 0 };
	const gfloat         size[3] = { 0.04f, 0.1f, 0.04f };
	LrgEntity3D         *hammer;
	LrgStriker           striker;

	bench_init (&bench, "weight, breaking, striking", 0.02f, FALSE);
	hammer = strike_scene_thing (bench.world, "hammer", LRG_DYNAMICS_BODY_KINEMATIC, hand, size, "cast-iron", FALSE);
	run (bench.world, 2);
	{
		g_autoptr(LrgStrike) strike = lrg_strike_between (hammer, bench.place, point, down, 5.0, 1.2);

		g_assert_nonnull (strike);
		g_assert_cmpfloat (depth_of (&bench), >, 0.028f);
		g_assert_cmpfloat (lrg_strike_get_energy (strike, NULL, NULL, NULL, NULL, NULL), >, 14.0);
	}
	{
		g_autoptr(LrgStrike) strike = lrg_strike_between (hammer, bench.board, on_board, down, 5.0, 1.2);
		LrgComponent        *panel = lrg_entity3d_get_component (bench.board, LRG_TYPE_FAILURE_COMPONENT);

		g_assert_nonnull (strike);
		g_assert_nonnull (panel);
		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (panel))), ==, 1);
	}
	g_assert_null (lrg_strike_between (hammer, bench.board, on_board, nowhere, 5.0, 1.2));
	g_assert_null (lrg_strike_between (hammer, hammer, on_board, down, 5.0, 1.2));
	g_assert_true (lrg_strike_is_on (hammer, bench.board));
	g_assert_true (lrg_strike_fill_from_entity (hammer, hand, down, &striker));
	g_assert_cmpfloat_with_epsilon (striker.width, 0.04, 1e-6);
	g_assert_cmpfloat_with_epsilon (striker.thickness, 0.1, 1e-6);
	/* kept out by name */
	{
		g_autoptr(LrgSubstancePartsComponent) parts = lrg_substance_parts_component_new ("striking: off");

		lrg_entity3d_add_component (hammer, LRG_COMPONENT (parts));
		g_assert_false (lrg_strike_is_on (hammer, bench.board));
		g_assert_null (lrg_strike_between (hammer, bench.place, point, down, 5.0, 1.2));
	}
	bench_clear (&bench);
}

/* all of its properties are kept, and a level can say them */
static void
test_properties (void)
{
	g_autoptr(LrgDrivenComponent) nail = g_object_new (LRG_TYPE_DRIVEN_COMPONENT, "made-of", "hard-steel", "near-guid", "a", "target-guid", "b", "near-material", "oak", "far-material", "pine",
	                                                   "diameter", 0.004f, "length", 0.1f, "head", 0.009f, "point", 0.006f, "hole", 0.003f, "depth", 0.01f, "near-thickness", 0.03f, "far-thickness", 0.2f,
	                                                   "edge-distance", 0.02f, "end-distance", 0.04f, "into-end", TRUE, "holds", FALSE, "sounds", FALSE, NULL);
	guint        n = 0;
	GParamSpec **specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (nail), &n);
	guint        i;

	for (i = 0; i < n; i++)
	{
		g_auto(GValue) value = G_VALUE_INIT;

		if (specs[i]->owner_type != LRG_TYPE_DRIVEN_COMPONENT || !(specs[i]->flags & G_PARAM_WRITABLE))
			continue;
		g_value_init (&value, specs[i]->value_type);
		g_object_get_property (G_OBJECT (nail), specs[i]->name, &value);
		g_assert_false (g_param_value_defaults (specs[i], &value));
	}
	g_free (specs);
	g_assert_null (lrg_driven_component_get_driven (nail));
	{
		g_autoptr(LrgRegistry) registry = lrg_registry_new ();

		lrg_registry_register_builtin (registry);
		g_assert_true (lrg_registry_lookup (registry, "driven3d") == LRG_TYPE_DRIVEN_COMPONENT);
	}
}

/* what @from is in a save, into @to */
static void
hand_over (LrgDrivenComponent *from,
           LrgDrivenComponent *to)
{
	g_autoptr(LrgSaveContext) writes = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) reads = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;

	lrg_save_context_begin_section (writes, "nail");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (from), writes, &error));
	lrg_save_context_end_section (writes);
	text = lrg_save_context_to_string (writes, &error);
	g_assert_no_error (error);
	reads = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (reads, "nail"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (to), reads, &error));
	g_assert_no_error (error);
}

/* A nail that was pulled out is in again after a load of when it was in, and one that
 * was saved when it was out lies where it lay. */
static void
test_out_saved (void)
{
	Bench  in;
	Bench  out;
	gfloat first[3];
	gfloat lies[3];
	gfloat at[3];

	bench_init (&in, "weight, striking", 0.03f, FALSE);
	bench_init (&out, "weight, striking", 0.03f, FALSE);
	run (in.world, 3);
	run (out.world, 3);
	lrg_entity3d_get_world_position (out.place, first);
	g_assert_true (lrg_driven_component_pull (out.nail, 1e6));
	run (out.world, 60);
	lrg_entity3d_get_world_position (out.place, lies);
	g_assert_cmpfloat (fabsf (lies[0] - first[0]) + fabsf (lies[1] - first[1]) + fabsf (lies[2] - first[2]), >, 1e-3f);

	/* out, into a level where it is in */
	hand_over (out.nail, in.nail);
	lrg_entity3d_get_world_position (in.place, at);
	g_assert_cmpfloat_with_epsilon (at[0], lies[0], 1e-5f);
	g_assert_cmpfloat_with_epsilon (at[1], lies[1], 1e-5f);
	g_assert_cmpfloat_with_epsilon (at[2], lies[2], 1e-5f);
	run (in.world, 2);
	g_assert_false (lrg_driven_component_pull (in.nail, 1e6));
	/* it is a body, and goes with what throws it */
	{
		LrgDynamicsWorld *physics = lrg_world3d_get_physics (in.world);
		const gfloat      up[3] = { 0, 3, 0 };
		const gfloat      low[3] = { at[0] - 0.2f, at[1] - 0.2f, at[2] - 0.2f };
		const gfloat      high[3] = { at[0] + 0.2f, at[1] + 0.2f, at[2] + 0.2f };
		g_autoptr(GArray) near = lrg_dynamics_world_overlap_aabb (physics, low, high, G_MAXUINT32);
		guint             i;

		for (i = 0; i < near->len && lrg_world3d_find_body_entity (in.world, g_array_index (near, guint, i)) != in.place; i++)
			;
		g_assert_cmpuint (i, <, near->len);
		g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, g_array_index (near, guint, i), up, NULL));
		run (in.world, 6);
		lrg_entity3d_get_world_position (in.place, at);
		g_assert_cmpfloat (at[1], >, lies[1] + 0.1f);
	}
	bench_clear (&in);

	/* in, into the level where it is out */
	bench_init (&in, "weight, striking", 0.02f, FALSE);
	run (in.world, 3);
	hand_over (in.nail, out.nail);
	run (out.world, 3);
	lrg_entity3d_get_world_position (out.place, at);
	g_assert_cmpfloat_with_epsilon (at[0], first[0], 1e-5f);
	g_assert_cmpfloat_with_epsilon (at[1], first[1], 1e-5f);
	g_assert_cmpfloat_with_epsilon (at[2], first[2], 1e-5f);
	g_assert_cmpfloat_with_epsilon (depth_of (&out), 0.02f, 1e-6f);
	g_assert_true (lrg_driven_component_pull (out.nail, 1e6));
	g_assert_cmpuint (out.out, ==, 2);
	bench_clear (&in);
	bench_clear (&out);
}

/* saved before it was struck, it is as it was at first when that is loaded */
static void
test_unstruck (void)
{
	Bench      fresh;
	Bench      bench;
	LrgDriven *driven;

	bench_init (&fresh, "weight, striking", 0.01f, FALSE);
	bench_init (&bench, "weight, striking", 0.01f, FALSE);
	run (bench.world, 2);
	driven = lrg_driven_component_get_driven (bench.nail);
	lrg_driven_set_depth (driven, 0.04);
	hand_over (fresh.nail, bench.nail);
	g_assert_true (lrg_driven_component_get_driven (bench.nail) == driven);
	g_assert_cmpfloat_with_epsilon (depth_of (&bench), 0.01f, 1e-6f);
	bench_clear (&fresh);
	bench_clear (&bench);
}

/* The joint of a nail that is home holds as much however often something was switched. */
static void
test_switched (void)
{
	Bench                  bench;
	LrgFasteningComponent *joint;
	gdouble                first;
	guint                  i;

	bench_init (&bench, "weight, striking, joints: 2", 0.08f, FALSE);
	run (bench.world, 5);
	joint = LRG_FASTENING_COMPONENT (lrg_entity3d_get_component (bench.board, LRG_TYPE_FASTENING_COMPONENT));
	g_assert_nonnull (joint);
	first = lrg_fastened_get_strength (lrg_fastening_component_get_fastened (joint), FALSE);
	g_assert_cmpfloat (first, >, 0.0);
	for (i = 0; i < 4; i++)
	{
		g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (bench.world)), i % 2 == 0 ? "weight, striking, joints: 2, friction" : "weight, striking, joints: 2", NULL));
		run (bench.world, 3);
		g_assert_cmpfloat_with_epsilon (lrg_fastened_get_strength (lrg_fastening_component_get_fastened (joint), FALSE), first, 1e-6 * first);
	}
	bench_clear (&bench);
}

static void
take_away (LrgDrivenComponent *nail,
           LrgStrike          *strike,
           LrgEntity3D        *hammer)
{
	(void) nail;
	(void) strike;
	lrg_world3d_remove_entity (lrg_entity3d_get_world (hammer), hammer);
}

static void
take_physics (LrgDrivenComponent *nail,
              LrgStrike          *strike,
              LrgWorld3D         *world)
{
	(void) nail;
	(void) strike;
	lrg_world3d_set_physics (world, NULL);
}

/* nor is there anything to go by when all of the physics is taken away then */
static void
test_no_physics (void)
{
	Bench bench;

	bench_init (&bench, "weight, striking", 0.02f, FALSE);
	drop_hammer (&bench, "cast-iron", 5.0f);
	g_signal_connect (bench.nail, "struck", G_CALLBACK (take_physics), bench.world);
	run (bench.world, 8);
	g_assert_cmpuint (bench.struck, ==, 1);
	g_assert_cmpfloat (depth_of (&bench), >, 0.02f);
	bench_clear (&bench);
}

/* whoever hears of a blow may take the hammer out of the level, which had it alone */
static void
test_taken_away (void)
{
	Bench                bench;
	const gfloat         point[3] = { 0, 0.06f, 0 };
	const gfloat         down[3] = { 0, -1, 0 };
	const gfloat         hand[3] = { 0, 2, 0 };
	const gfloat         size[3] = { 0.04f, 0.1f, 0.04f };
	LrgEntity3D         *hammer;
	g_autoptr(LrgStrike) strike = NULL;

	bench_init (&bench, "weight, breaking, striking", 0.02f, FALSE);
	hammer = strike_scene_thing (bench.world, "hammer", LRG_DYNAMICS_BODY_KINEMATIC, hand, size, "cast-iron", FALSE);
	run (bench.world, 2);
	g_object_add_weak_pointer (G_OBJECT (hammer), (gpointer *) &hammer);
	g_signal_connect (bench.nail, "struck", G_CALLBACK (take_away), hammer);
	strike = lrg_strike_between (hammer, bench.place, point, down, 5.0, 1.2);
	g_assert_nonnull (strike);
	g_assert_null (hammer);
	bench_clear (&bench);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/strike-level/off", test_off);
	g_test_add_func ("/strike-level/on", test_on);
	g_test_add_func ("/strike-level/hammers", test_hammers);
	g_test_add_func ("/strike-level/nail-off", test_nail_off);
	g_test_add_func ("/strike-level/steps", test_steps);
	g_test_add_func ("/strike-level/any-step", test_any_step);
	g_test_add_func ("/strike-level/home", test_home);
	g_test_add_func ("/strike-level/out", test_out);
	g_test_add_func ("/strike-level/saved", test_saved);
	g_test_add_func ("/strike-level/out-saved", test_out_saved);
	g_test_add_func ("/strike-level/unstruck", test_unstruck);
	g_test_add_func ("/strike-level/switched", test_switched);
	g_test_add_func ("/strike-level/taken-away", test_taken_away);
	g_test_add_func ("/strike-level/no-physics", test_no_physics);
	g_test_add_func ("/strike-level/two", test_two);
	g_test_add_func ("/strike-level/between", test_between);
	g_test_add_func ("/strike-level/properties", test_properties);
	return g_test_run ();
}
