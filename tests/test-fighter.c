/* test-fighter.c - trails, and somebody with a gun
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#define DT (1.0f / 60.0f)

/* ==========================================================================
 * Steps and trails
 * ========================================================================== */

/* The short way says what the sound itself has, for each ground, fast and slow, careful or not. */
static void
test_loudness (void)
{
	static const gdouble speeds[] = { 0.6, 1.3, 2.5, 4.5 }, cares[] = { 0.0, 0.5, 1.0 };
	guint                g, i, k;
	gdouble              worst = 0.0;

	for (g = 0; g <= LRG_FOOTSTEP_GROUND_ICE; g++)
		for (i = 0; i < G_N_ELEMENTS (speeds); i++)
			for (k = 0; k < G_N_ELEMENTS (cares); k++)
			{
				LrgFootstep       step;
				g_autofree gfloat *samples = NULL;
				guint             n;
				gdouble           heard, said;

				lrg_footstep_init (&step, g);
				step.speed = speeds[i];
				step.care = cares[k];
				samples = lrg_footstep_synthesize (&step, 48000, &n);
				heard = lrg_footstep_get_level (samples, n, 48000);
				said = lrg_footstep_get_loudness (&step);
				worst = MAX (worst, fabs (heard - said));
				g_assert_cmpfloat (fabs (heard - said), <, 6.0);
			}
	g_test_message ("at most %.1f dB apart", worst);
	{
		LrgFootstep step;

		lrg_footstep_init (&step, LRG_FOOTSTEP_GROUND_STONE);
		step.water = 0.03;
		g_assert_cmpfloat (lrg_footstep_get_loudness (&step), >, 55.0);
	}
}

static LrgTrailPrint
make_print (guint32 who,
            guint32 sole,
            gdouble x,
            gdouble time)
{
	LrgTrailPrint one;

	{
		const gdouble at[3] = { x, 0.0, 0.0 };

		lrg_trail_print_init (&one, who, sole, at, time);
	}
	one.fades = 100.0;
	return one;
}

static gboolean
not_five (const LrgTrailPrint *print,
          gpointer             user_data)
{
	(void) user_data;
	return print->who != 5;
}

/* One can go from print to print; they fade; the ring forgets the oldest. */
static void
test_trail (void)
{
	g_autoptr(LrgTrail) trail = lrg_trail_new ();
	const gdouble       at[3] = { 0.0, 0.0, 0.0 };
	LrgTrailPrint       one, next;
	guint               i, steps = 0;

	g_assert_false (lrg_trail_find (trail, at, 6.0, 0.0, NULL, NULL, &one));
	one = make_print (0, 1, 0.0, 0.0);
	g_assert_cmpuint (lrg_trail_add (trail, &one), ==, 0);
	one = make_print (1, 1, NAN, 0.0);
	g_assert_cmpuint (lrg_trail_add (trail, &one), ==, 0);
	for (i = 0; i < 40; i++)
	{
		one = make_print (4, 77, 0.7 * i, 0.5 * i);
		g_assert_cmpuint (lrg_trail_add (trail, &one), ==, 2u * i + 1u);
		one = make_print (5, 33, -0.7 * i, 0.5 * i);
		g_assert_cmpuint (lrg_trail_add (trail, &one), ==, 2u * i + 2u);
	}
	g_assert_cmpuint (lrg_trail_get_count (trail), ==, 80);
	g_assert_true (lrg_trail_find (trail, at, 6.0, 20.0, not_five, NULL, &one));
	g_assert_cmpuint (one.who, ==, 4);
	while (lrg_trail_follow (trail, &one, 6.0, 20.0, NULL, NULL, &next))
	{
		g_assert_cmpuint (next.sole, ==, 77);
		g_assert_cmpfloat (next.at[0], >, one.at[0]);
		one = next;
		steps++;
	}
	g_test_message ("%u looks to the end at %.1f m", steps, one.at[0]);
	g_assert_cmpfloat_with_epsilon (one.at[0], 0.7 * 39.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_trail_get_clearness (&one, one.time + 100.0), 0.5, 1e-9);
	/* long after nobody sees them */
	g_assert_false (lrg_trail_find (trail, at, 6.0, 1000.0, NULL, NULL, &one));
	/* saved and loaded */
	{
		g_autoptr(LrgTrail)       other = lrg_trail_new ();
		g_autoptr(LrgStateBuffer) a = lrg_state_buffer_new (), b = lrg_state_buffer_new ();
		g_autoptr(GError)         error = NULL;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (trail), a);
		lrg_state_buffer_rewind (a);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), a, &error));
		one = make_print (4, 77, 1.0, 1.0);
		g_assert_cmpuint (lrg_trail_add (trail, &one), ==, lrg_trail_add (other, &one));
		lrg_state_buffer_reset (a);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (trail), a);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (other), b);
		g_assert_cmpuint (lrg_state_buffer_checksum (a), ==, lrg_state_buffer_checksum (b));
		lrg_state_buffer_reset (a);
		lrg_state_buffer_write_uint32 (a, 1);
		lrg_state_buffer_write_uint32 (a, 1000000);
		lrg_state_buffer_rewind (a);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), a, &error));
		g_assert_nonnull (error);
		g_assert_cmpuint (lrg_trail_get_count (other), ==, 81);
	}
	for (i = 0; i < 5000; i++)
	{
		one = make_print (4, 77, 0.0, 2.0);
		(void) lrg_trail_add (trail, &one);
	}
	g_assert_cmpuint (lrg_trail_get_count (trail), ==, LRG_TRAIL_MOST);
}

/* ==========================================================================
 * The mind
 * ========================================================================== */

typedef struct
{
	LrgFighterMind   mind;
	LrgFighterNature nature;
	LrgFighterView   view;
	LrgFighterOrder  order;
} One;

static void
begin (One *one)
{
	memset (one, 0, sizeof *one);
	lrg_fighter_mind_init (&one->mind, 3);
	lrg_fighter_nature_init (&one->nature);
	one->view.rounds = 30;
	one->view.steady = TRUE;
	one->view.foe[0] = one->view.heard[0] = 20.0;
}

static void
think (One     *one,
       gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
	{
		lrg_fighter_think (&one->mind, &one->nature, &one->view, 1.0 / 60.0, &one->order);
		/* the gun fires as long as the trigger is pulled, ten a second */
		if (one->order.fires && one->view.rounds > 0 && i % 6u == 0)
			one->view.rounds--;
		one->view.misses = one->view.hurt = 0.0;
	}
}

static void
test_mind (void)
{
	One one;

	/* nobody there: they stay, or go back to their post */
	begin (&one);
	think (&one, 1.0);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_WAIT);
	g_assert_false (one.order.goes);
	one.view.post[2] = 10.0;
	think (&one, 0.1);
	g_assert_true (one.order.goes);
	g_assert_cmpfloat (one.order.goal[2], ==, 10.0);

	/* not before they have grasped it; then in bursts, not without end */
	begin (&one);
	one.view.sees = TRUE;
	think (&one, 0.3);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_WATCH);
	g_assert_cmpuint (one.view.rounds, ==, 30);
	think (&one, 3.0);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_FIGHT);
	g_test_message ("%u rounds in 3 s", 30u - one.view.rounds);
	g_assert_cmpuint (one.view.rounds, <, 27);
	g_assert_cmpuint (one.view.rounds, >, 8);
	/* nor when the gun does not point there, or it is too far */
	begin (&one);
	one.view.sees = TRUE;
	one.view.steady = FALSE;
	think (&one, 2.0);
	g_assert_cmpuint (one.view.rounds, ==, 30);
	one.view.steady = TRUE;
	one.view.foe[0] = 900.0;
	think (&one, 2.0);
	g_assert_cmpuint (one.view.rounds, ==, 30);

	/* bullets by their head keep them down, the brave less; and they get up again */
	begin (&one);
	one.view.sees = TRUE;
	think (&one, 1.0);
	one.view.misses = 3.0;
	think (&one, 0.05);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_HIDE);
	g_assert_cmpint (one.order.stance, ==, LRG_AIM_STANCE_PRONE);
	one.view.has_cover = TRUE;
	one.view.cover[2] = 4.0;
	think (&one, 0.05);
	g_assert_true (one.order.goes);
	g_assert_cmpfloat (one.order.goal[2], ==, 4.0);
	one.view.covered = TRUE;
	think (&one, 0.05);
	g_assert_false (one.order.goes);
	think (&one, 8.0);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_FIGHT);
	g_assert_cmpint (one.order.stance, ==, LRG_AIM_STANCE_REST);
	begin (&one);
	one.nature.courage = 1.0;
	one.view.sees = TRUE;
	think (&one, 1.0);
	one.view.misses = 3.0;
	think (&one, 0.05);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_FIGHT);

	/* a gun that does not work comes first, a fire before that */
	begin (&one);
	one.view.sees = TRUE;
	think (&one, 1.0);
	one.view.jammed = TRUE;
	one.view.has_cover = TRUE;
	think (&one, 0.05);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_CLEAR);
	g_assert_true (one.order.hands && one.order.goes);
	one.view.jammed = FALSE;
	one.view.rounds = 0;
	think (&one, 0.05);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_RELOAD);
	one.view.danger = TRUE;
	one.view.danger_at[0] = -1.0;
	think (&one, 0.05);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_FLEE);
	g_assert_cmpfloat (one.order.goal[0], >, 5.0);

	/* what they hear they look at, then go there; when nobody is there they give up */
	begin (&one);
	one.nature.patience = 5.0;
	one.view.hears = TRUE;
	think (&one, 0.5);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_WATCH);
	one.view.hears = FALSE;
	think (&one, 2.0);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_SEARCH);
	g_assert_cmpfloat (one.order.goal[0], ==, 20.0);
	think (&one, 5.0);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_WAIT);

	/* and a trail they follow */
	one.view.has_print = TRUE;
	one.view.print[2] = 3.0;
	think (&one, 0.1);
	g_assert_cmpint (one.mind.does, ==, LRG_FIGHTER_DOES_TRACK);
	g_assert_cmpfloat (one.order.goal[2], ==, 3.0);
	/* no time, no change */
	lrg_fighter_think (&one.mind, &one.nature, &one.view, NAN, &one.order);
	g_assert_false (one.order.goes);
}

/* ==========================================================================
 * In a level
 * ========================================================================== */

static LrgWorld3D *
load (const gchar *switches,
      const gchar *nodes)
{
	g_autofree gchar   *dir = g_dir_make_tmp ("fight-XXXXXX", NULL);
	g_autofree gchar   *path = g_build_filename (dir, "field.rlevel", NULL);
	g_autofree gchar   *text = g_strconcat ("type: level\nname: field\ndefault_view: 3d\n", switches, "nodes:\n"
	                                        "  - name: Air\n    components:\n      - {type: air-flow3d, props: {wind-speed: 0}}\n"
	                                        "  - name: Life\n    components:\n      - {type: life3d}\n"
	                                        "  - name: Sun\n    transform: {rotation: [-0.9, 0.6, 0]}\n    visual: {kind: light, params: {light_type: directional, intensity: 2.0}}\n"
	                                        "  - name: Floor\n    transform: {location: [0, -0.25, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [80, 0.25, 80]}]}\n",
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
		lrg_world3d_step (world, DT);
}

static gpointer
part (LrgWorld3D  *world,
      const gchar *name,
      GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return lrg_entity3d_get_component (entity, type);
}

#define SOLDIER(name, x, z, team) \
	"  - name: " name "\n    transform: {location: [" x ", 0, " z "]}\n    components:\n" \
	"      - {type: creature3d, props: {species: soldier}}\n      - {type: fighter3d, props: {team: " team "}}\n"

static LrgFighterDoes
does (LrgWorld3D  *world,
      const gchar *name)
{
	LrgFighterDoes now;

	g_object_get (part (world, name, LRG_TYPE_FIGHTER_COMPONENT), "does", &now, NULL);
	return now;
}

/* Brick stops a rifle, a board does not; the ground does; and nothing is there where nothing is. */
static void
test_cover (void)
{
	g_autoptr(LrgWorld3D) world = load ("", SOLDIER ("A", "0", "0", "red")
	                                    "  - name: Brick\n    transform: {location: [5, 1, 0]}\n    components:\n      - {type: weight3d, props: {made-of: brick}}\n    physics: {body: static, shapes: [{kind: box, half_extents: [0.12, 1, 2]}]}\n"
	                                    "  - name: Board\n    transform: {location: [-5, 1, 0]}\n    components:\n      - {type: weight3d, props: {made-of: plywood}}\n    physics: {body: static, shapes: [{kind: box, half_extents: [0.01, 1, 2]}]}\n");
	LrgFighterComponent  *a = part (world, "A", LRG_TYPE_FIGHTER_COMPONENT);
	const gfloat          here[3] = { 0.0f, 1.0f, 0.0f }, brick[3] = { 9.0f, 1.0f, 0.0f }, board[3] = { -9.0f, 1.0f, 0.0f }, open[3] = { 0.0f, 1.0f, 9.0f }, down[3] = { 0.0f, -3.0f, 6.0f };

	run (world, 0.2);
	g_assert_true (lrg_fighter_component_stops (a, brick, here));
	g_assert_false (lrg_fighter_component_stops (a, board, here));
	g_assert_false (lrg_fighter_component_stops (a, open, here));
	g_assert_true (lrg_fighter_component_stops (a, down, here));
}

/* They see each other and fight; friends do not; and behind smoke nobody does. */
static void
test_teams (void)
{
	guint i;

	for (i = 0; i < 3u; i++)
	{
		g_autoptr(LrgWorld3D) world = load ("materials: {smoke-hides: on}\n", i == 1 ? SOLDIER ("A", "0", "0", "red") SOLDIER ("B", "18", "0", "red")
		                                    : i == 0 ? SOLDIER ("A", "0", "0", "red") SOLDIER ("B", "18", "0", "blue")
		                                             : SOLDIER ("A", "0", "0", "red") SOLDIER ("B", "18", "0", "blue") "  - name: S\n    transform: {location: [9, 0.8, 0]}\n    components:\n      - {type: smoke3d, props: {rate: 80, radius: 1.5}}\n");
		LrgFighterView        view;

		if (i == 2)
		{
			/* the smoke first */
			lrg_component_set_enabled (part (world, "A", LRG_TYPE_FIGHTER_COMPONENT), FALSE);
			lrg_component_set_enabled (part (world, "B", LRG_TYPE_FIGHTER_COMPONENT), FALSE);
			run (world, 8.0);
			lrg_component_set_enabled (part (world, "A", LRG_TYPE_FIGHTER_COMPONENT), TRUE);
			lrg_component_set_enabled (part (world, "B", LRG_TYPE_FIGHTER_COMPONENT), TRUE);
		}
		/* towards each other */
		{
			const gdouble to_b[3] = { 18.0, 0.0, 0.0 }, to_a[3] = { 0.0, 0.0, 0.0 };

			lrg_fighter_component_tell (part (world, "A", LRG_TYPE_FIGHTER_COMPONENT), to_b);
			lrg_fighter_component_tell (part (world, "B", LRG_TYPE_FIGHTER_COMPONENT), to_a);
		}
		run (world, 1.5);
		lrg_fighter_component_get_view (part (world, "A", LRG_TYPE_FIGHTER_COMPONENT), &view);
		g_test_message ("%u: A does %d, sees %d", i, does (world, "A"), view.sees);
		if (i == 0)
		{
			g_assert_true (view.sees);
			g_assert_cmpint (does (world, "A"), ==, LRG_FIGHTER_DOES_FIGHT);
			g_assert_cmpint (does (world, "B"), ==, LRG_FIGHTER_DOES_FIGHT);
		}
		else
			g_assert_false (view.sees);
	}
}

/* A wall between them and their post: they go round it, not through it. */
static void
test_round (void)
{
	g_autoptr(LrgWorld3D) world = load ("", SOLDIER ("A", "0", "0", "red")
	                                    "  - name: Wall\n    transform: {location: [5, 1, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [0.15, 1, 2]}]}\n");
	const gdouble         post[3] = { 10.0, 0.0, 0.3 };
	gfloat                at[3] = { 0.0f, 0.0f, 0.0f };
	gdouble               widest = 0.0;
	guint                 i;

	run (world, 0.1);
	lrg_fighter_component_set_post (part (world, "A", LRG_TYPE_FIGHTER_COMPONENT), post);
	for (i = 0; i < 1200; i++)
	{
		lrg_world3d_step (world, DT);
		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "A"), at);
		g_assert_false (fabsf (at[0] - 5.0f) < 0.15f && fabsf (at[2]) < 2.0f);
		widest = MAX (widest, (gdouble) fabsf (at[2]));
	}
	g_test_message ("%.1f m aside, ends at %.1f %.1f", widest, (gdouble) at[0], (gdouble) at[2]);
	g_assert_cmpfloat (widest, >, 2.0);
	g_assert_cmpfloat (hypotf (at[0] - 10.0f, at[2] - 0.3f), <, 1.6f);
}

/* Over an open field they see each other from farther than others of one kind look at each other. */
static void
test_far (void)
{
	g_autoptr(LrgWorld3D) world = load ("", SOLDIER ("A", "0", "0", "red") SOLDIER ("B", "70", "0", "blue"));
	const gdouble         there[3] = { 70.0, 0.0, 0.0 };
	LrgFighterView        view;
	guint                 i, saw = 0;

	run (world, 1.0);
	for (i = 0; i < 180; i++)
	{
		lrg_fighter_component_tell (part (world, "A", LRG_TYPE_FIGHTER_COMPONENT), there);
		lrg_world3d_step (world, DT);
		lrg_fighter_component_get_view (part (world, "A", LRG_TYPE_FIGHTER_COMPONENT), &view);
		saw += view.sees ? 1u : 0u;
	}
	g_test_message ("seen in %u of 180 steps, %.0f m off", saw, view.foe[0] - view.at[0]);
	g_assert_cmpuint (saw, >, 60);
}

/* An armed grenade beside them: they run. */
static void
test_grenade (void)
{
	g_autoptr(LrgWorld3D) world = load ("", SOLDIER ("A", "0", "0", "red")
	                                    "  - name: Grenade\n    transform: {location: [1.5, 0.1, 0]}\n    components:\n      - {type: grenade3d, props: {kind: fragmentation, fuse: 4.0}}\n");
	gfloat                at[3];

	run (world, 0.5);
	g_assert_true (lrg_grenade_component_arm (part (world, "Grenade", LRG_TYPE_GRENADE_COMPONENT)));
	run (world, 2.2);
	g_assert_cmpint (does (world, "A"), ==, LRG_FIGHTER_DOES_FLEE);
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "A"), at);
	g_test_message ("%.1f m away after two seconds", (gdouble) hypotf (at[0] - 1.5f, at[2]));
	g_assert_cmpfloat (hypotf (at[0] - 1.5f, at[2]), >, 5.0f);
}

/* Steps are heard, and prints in snow lead to who made them. */
static void
test_tracking (void)
{
	g_autoptr(LrgWorld3D) world = load ("materials: {tracking: on}\n", SOLDIER ("A", "0", "0", "red"));
	LrgTrail             *trail = lrg_trail_of (world);
	LrgFighterMind        mind;
	gfloat                at[3];
	guint                 i;

	/* so that he has a number */
	run (world, 0.1);

	for (i = 0; i < 40; i++)
	{
		LrgTrailPrint one = make_print (0x80000001u, 9, 1.0 + 0.5 * i, 0.0);

		one.at[2] = 0.15 * i;
		one.fades = 1e5;
		g_assert_cmpuint (lrg_trail_add (trail, &one), >, 0);
		/* his own, of the same boots and later, do not lead him anywhere */
		if (i < 6)
		{
			one.who = lrg_creature_component_get_id (part (world, "A", LRG_TYPE_CREATURE_COMPONENT));
			one.at[0] = 0.0;
			(void) lrg_trail_add (trail, &one);
		}
	}
	run (world, 12.0);
	lrg_fighter_component_get_mind (part (world, "A", LRG_TYPE_FIGHTER_COMPONENT), &mind);
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "A"), at);
	g_test_message ("does %d at %.1f %.1f", mind.does, (gdouble) at[0], (gdouble) at[2]);
	g_assert_cmpfloat (at[0], >, 12.0f);
	g_assert_cmpfloat (at[2], >, 3.0f);
}

/* Saved in the middle of it, loaded and gone on is as never having stopped. */
static void
test_state (void)
{
	g_autoptr(LrgWorld3D)     world = load ("", SOLDIER ("A", "0", "0", "red") SOLDIER ("B", "18", "0", "blue"));
	LrgFighterComponent      *a = part (world, "A", LRG_TYPE_FIGHTER_COMPONENT);
	g_autoptr(LrgStateBuffer) one = lrg_state_buffer_new (), two = lrg_state_buffer_new ();
	g_autoptr(GError)         error = NULL;
	LrgFighterMind            was, now;

	{
		const gdouble place[3] = { 0.0, 0.0, 3.0 }, bad[3] = { NAN, 0.0, 0.0 };
		LrgFighterView view;

		lrg_fighter_component_set_post (a, place);
		lrg_fighter_component_set_post (a, bad);
		run (world, 0.1);
		lrg_fighter_component_get_view (a, &view);
		g_assert_cmpfloat (view.post[2], ==, 3.0);
	}
	run (world, 2.0);
	lrg_fighter_component_get_mind (a, &was);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), one);
	run (world, 1.0);
	lrg_state_buffer_rewind (one);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (a), one, &error));
	g_assert_no_error (error);
	lrg_fighter_component_get_mind (a, &now);
	g_assert_cmpint (now.does, ==, was.does);
	g_assert_cmpfloat (now.seen, ==, was.seen);
	g_assert_cmpuint (now.luck, ==, was.luck);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), two);
	g_assert_cmpuint (lrg_state_buffer_checksum (one), ==, lrg_state_buffer_checksum (two));
	lrg_state_buffer_reset (two);
	lrg_state_buffer_write_uint32 (two, 1);
	lrg_state_buffer_write_uint8 (two, 200);
	lrg_state_buffer_rewind (two);
	g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (a), two, &error));
	g_assert_nonnull (error);
	{
		g_autoptr(LrgFighterComponent) other = lrg_fighter_component_new ("green");
		g_autofree gchar              *team = NULL, *foes = NULL;
		gdouble                        numbers[4];

		g_object_set (other, "foes", "wolf, player", "reaction", 0.2, "courage", 0.9, "patience", 60.0, "range", 80.0, NULL);
		g_object_get (other, "team", &team, "foes", &foes, "reaction", &numbers[0], "courage", &numbers[1], "patience", &numbers[2], "range", &numbers[3], NULL);
		g_assert_cmpstr (team, ==, "green");
		g_assert_cmpstr (foes, ==, "wolf, player");
		g_assert_cmpfloat (lrg_fighter_component_get_nature (other)->courage, ==, 0.9);
		g_assert_cmpfloat (numbers[0] + numbers[2] + numbers[3], ==, 140.2);
	}
}

#define GUN(name) "    children:\n      - name: " name "\n        transform: {location: [0, 1.4, -0.4]}\n        components:\n          - {type: firearm3d, props: {firearm: rifle-556}}\n        children:\n          - name: " name "Muzzle\n            transform: {location: [0, 0.03, -0.6]}\n            components:\n              - {type: air-gun3d, props: {profile: rifle-556}}\n"

/* With guns: who sees the other first hits, bullets that go by frighten, and an empty gun is loaded. */
static void
test_fight (void)
{
	const gchar              *nodes = SOLDIER ("A", "0", "0", "red") GUN ("GunA") SOLDIER ("B", "0", "-25", "blue") GUN ("GunB");
	g_autoptr(LrgWorld3D)     world = load ("materials: {trajectory: on, tracking: on}\n", nodes);
	LrgFirearmComponent      *mine = part (world, "GunA", LRG_TYPE_FIREARM_COMPONENT);
	LrgActionReading          now;
	guint                     i, left = 31, loads = 0, dry = 0;
	gfloat                    at[3];
	gdouble                   fear = 0.0;

	for (i = 0; i < 1500; i++)
	{
		LrgFighterMind mind;

		lrg_world3d_step (world, DT);
		lrg_fighter_component_get_mind (part (world, "B", LRG_TYPE_FIGHTER_COMPONENT), &mind);
		fear = MAX (fear, mind.fear);
		lrg_action_read (lrg_firearm_component_get_action (mine), &now);
		if (now.left > left)
			loads++;
		left = now.left;
		/* between two shots of a gun that loads itself nobody reloads */
		if (does (world, "A") == LRG_FIGHTER_DOES_RELOAD && now.left > 0 && now.hand == LRG_ACTION_HAND_NONE)
			dry++;
	}
	g_assert_cmpuint (dry, <, 60);
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "A"), at);
	g_assert_cmpfloat (hypotf (at[0], at[2]), <, 14.0f);
	g_test_message ("fear of up to %.2f, %u left, loaded %u times", fear, left, loads);
	g_assert_cmpfloat (fear, >, 0.1);
	g_assert_true (loads > 0 || left < 29);
}

/* What a shooter3d holds is no part of them: their own bullets do not frighten them; they aim at the
 * body, and between two shots the gun is not empty. */
static void
test_held (void)
{
	g_autoptr(LrgWorld3D) world = load ("materials: {trajectory: on}\n",
	                                    "  - name: A\n    components:\n      - {type: creature3d, props: {species: soldier}}\n      - {type: fighter3d, props: {team: red}}\n"
	                                    "      - {type: shooter3d, props: {gun: Rifle}}\n" SOLDIER ("B", "0", "-25", "blue")
	                                    "  - name: Rifle\n    transform: {location: [0, 1.4, -0.4]}\n    components:\n      - {type: firearm3d, props: {firearm: rifle-556}}\n"
	                                    "    children:\n      - name: Muzzle\n        transform: {location: [0, 0.03, -0.6]}\n        components:\n          - {type: air-gun3d, props: {profile: rifle-556}}\n");
	LrgFirearmComponent  *gun = part (world, "Rifle", LRG_TYPE_FIREARM_COMPONENT);
	LrgFighterMind        mind;
	LrgFighterView        view;
	LrgActionReading      now;
	guint                 i;

	lrg_action_read (lrg_firearm_component_get_action (gun), &now);
	for (i = 0; i < 180; i++)
	{
		lrg_world3d_step (world, DT);
		lrg_fighter_component_get_mind (part (world, "A", LRG_TYPE_FIGHTER_COMPONENT), &mind);
		lrg_fighter_component_get_view (part (world, "A", LRG_TYPE_FIGHTER_COMPONENT), &view);
		g_assert_cmpfloat (mind.fear, ==, 0.0);
		g_assert_cmpint (mind.does, !=, LRG_FIGHTER_DOES_RELOAD);
		if (view.sees)
			g_assert_cmpfloat (fabs (view.foe[1] - 1.1), <, 0.4);
	}
	i = now.left;
	lrg_action_read (lrg_firearm_component_get_action (gun), &now);
	g_test_message ("%u rounds in 3 s", i - now.left);
	g_assert_cmpuint (i - now.left, >, 1);
}

/* A friend beside them shoots with what a shooter3d holds: that is known, and nobody to look for. */
static void
test_friend (void)
{
	g_autoptr(LrgWorld3D) world = load ("materials: {trajectory: on, tracking: on}\n",
	                                    SOLDIER ("A", "0", "0", "red") SOLDIER ("C", "4", "0", "red") "      - {type: shooter3d, props: {gun: Rifle}}\n"
	                                    "  - name: Rifle\n    transform: {location: [4, 1.4, -0.4]}\n    components:\n      - {type: firearm3d, props: {firearm: rifle-556}}\n"
	                                    "    children:\n      - name: Muzzle\n        transform: {location: [0, 0.03, -0.6]}\n        components:\n          - {type: air-gun3d, props: {profile: rifle-556}}\n");
	LrgFirearmComponent  *gun = part (world, "Rifle", LRG_TYPE_FIREARM_COMPONENT);
	LrgActionReading      before, after;
	LrgFighterMind        mind;
	guint                 i;

	/* C does not think, so that the trigger stays pulled */
	lrg_component_set_enabled (part (world, "C", LRG_TYPE_FIGHTER_COMPONENT), FALSE);
	run (world, 0.5);
	lrg_action_read (lrg_firearm_component_get_action (gun), &before);
	lrg_firearm_component_set_trigger (gun, TRUE);
	for (i = 0; i < 60; i++)
	{
		lrg_world3d_step (world, DT);
		lrg_fighter_component_get_mind (part (world, "A", LRG_TYPE_FIGHTER_COMPONENT), &mind);
		g_assert_false (mind.knows);
	}
	lrg_action_read (lrg_firearm_component_get_action (gun), &after);
	g_assert_cmpuint (after.left, <, before.left);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/fighter/loudness", test_loudness);
	g_test_add_func ("/fighter/trail", test_trail);
	g_test_add_func ("/fighter/mind", test_mind);
	g_test_add_func ("/fighter/cover", test_cover);
	g_test_add_func ("/fighter/teams", test_teams);
	g_test_add_func ("/fighter/round", test_round);
	g_test_add_func ("/fighter/far", test_far);
	g_test_add_func ("/fighter/grenade", test_grenade);
	g_test_add_func ("/fighter/tracking", test_tracking);
	g_test_add_func ("/fighter/state", test_state);
	g_test_add_func ("/fighter/held", test_held);
	g_test_add_func ("/fighter/friend", test_friend);
	g_test_add_func ("/fighter/fight", test_fight);
	return g_test_run ();
}
