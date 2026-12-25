/* test-ocean-raft.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Rafts from parts, water that stands in them, and somebody who climbs on.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G   9.80665
#define TAU (2.0 * G_PI)

typedef struct
{
	LrgWorld3D          *world;
	LrgOceanComponent   *ocean;
	LrgRaftComponent    *raft;
	LrgEntity3D         *hull;
	LrgSwimmerComponent *man;
	LrgEntity3D         *person;
} Stage;

static void
add_part (Stage       *stage,
          const gchar *kind,
          gfloat       x,
          gfloat       y,
          gfloat       z,
          gfloat       sx,
          gfloat       sy,
          gfloat       sz)
{
	g_autoptr(LrgEntity3D)          entity = lrg_entity3d_new ();
	g_autoptr(LrgRaftPartComponent) part = lrg_raft_part_component_new (kind, sx, sy, sz);

	lrg_entity3d_add_component (entity, LRG_COMPONENT (part));
	lrg_entity3d_set_position_xyz (entity, x, y, z);
	lrg_entity3d_add_child (stage->hull, entity);
}

/* Two floats of foam and a deck, on calm water. */
static void
stage_open (Stage *stage)
{
	g_autoptr(LrgEntity3D)       sea = lrg_entity3d_new ();
	g_autoptr(LrgOceanComponent) ocean = lrg_ocean_component_new ();
	g_autoptr(LrgRaftComponent)  raft = lrg_raft_component_new ();

	memset (stage, 0, sizeof *stage);
	stage->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (stage->world);
	stage->ocean = ocean;
	g_object_set (ocean, "wind-speed", 0.0, "swell-height", 0.0, "ground", FALSE, NULL);
	lrg_entity3d_add_component (sea, LRG_COMPONENT (ocean));
	lrg_world3d_add_entity (stage->world, sea);
	stage->hull = lrg_entity3d_new ();
	stage->raft = raft;
	lrg_entity3d_add_component (stage->hull, LRG_COMPONENT (raft));
	add_part (stage, "log", 0.0f, 0.0f, -1.2f, 4.0f, 0.5f, 0.5f);
	add_part (stage, "log", 0.0f, 0.0f, 1.2f, 4.0f, 0.5f, 0.5f);
	add_part (stage, "barrel", 0.0f, 0.0f, 0.0f, 3.0f, 0.5f, 0.5f);
	add_part (stage, "plank", 0.0f, 0.3f, 0.0f, 4.0f, 0.1f, 3.0f);
	lrg_world3d_add_entity (stage->world, stage->hull);
}

static void
stage_man (Stage  *stage,
           gfloat  x,
           gfloat  y,
           gfloat  z)
{
	g_autoptr(LrgSwimmerComponent) man = lrg_swimmer_component_new ();

	stage->person = lrg_entity3d_new ();
	stage->man = man;
	lrg_entity3d_add_component (stage->person, LRG_COMPONENT (man));
	lrg_entity3d_set_position_xyz (stage->person, x, y, z);
	lrg_world3d_add_entity (stage->world, stage->person);
}

static void
stage_close (Stage *stage)
{
	g_clear_object (&stage->hull);
	g_clear_object (&stage->person);
	g_clear_object (&stage->world);
}

static void
stage_run (Stage   *stage,
           gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0); i++)
		lrg_world3d_step (stage->world, 1.0f / 60.0f);
}

/* What it is worked out to do is what it does. */
static void
test_parts (void)
{
	Stage         stage;
	gfloat        draft, board, stiff;
	gfloat        p[3];
	const gdouble mass = 2.0 * 650.0 * G_PI * 0.0625 * 4.0 + 95.0 * G_PI * 0.0625 * 3.0 + 480.0 * 1.2;
	gdouble       lo = 0.0, hi = 0.5;
	guint         i;

	stage_open (&stage);
	physics_check ("ocean", "Mass of a raft of two logs, a barrel and planks", "volume and density", "kg", mass, lrg_raft_component_get_mass (stage.raft), 2.0);
	g_assert_true (lrg_raft_component_measure (stage.raft, 0.0f, 1024.8f, &draft, &board, &stiff));
	/* three cylinders lying side by side: segments of circles */
	for (i = 0; i < 40; i++)
	{
		const gdouble h = 0.5 * (lo + hi);
		const gdouble a = 2.0 * acos (1.0 - h / 0.25);

		if (11.0 * 0.5 * 0.0625 * (a - sin (a)) > mass / 1024.8)
			hi = h;
		else
			lo = h;
	}
	physics_check ("ocean", "Its draft", "Archimedes, segments of circles", "cm", 100.0 * lo, 100.0 * draft, 0.5);
	stage_run (&stage, 40.0);
	lrg_entity3d_get_world_position (stage.hull, p);
	physics_check ("ocean", "Its draft when it floats", "the same", "cm", 100.0 * lo, 100.0 * (0.25 - p[1]), 0.8);
	g_test_message ("freeboard %.2f m, metacentre %.2f m", (gdouble) board, (gdouble) stiff);
	/* 200 kg more in the middle, and too much */
	g_assert_cmpfloat (stiff, >, 0.5f);
	g_assert_true (lrg_raft_component_measure (stage.raft, 200.0f, 1024.8f, &board, NULL, NULL));
	g_assert_cmpfloat (board, >, draft + 0.01f);
	g_assert_false (lrg_raft_component_measure (stage.raft, 5000.0f, 1024.8f, NULL, NULL, NULL));

	/* one barrel more on one side, while it floats: it lies askew */
	add_part (&stage, "barrel", 0.0f, 0.0f, 1.8f, 4.0f, 0.5f, 0.5f);
	stage_run (&stage, 20.0);
	{
		gfloat q[4];

		lrg_entity3d_get_world_rotation (stage.hull, q);
		g_test_message ("leans by %.1f degrees", 2.0 * asin (q[0]) * 180.0 / G_PI);
		g_assert_cmpfloat (fabsf (q[0]), >, 0.01f);
	}
	stage_close (&stage);
}

/* A raft with ballast rolls as its inertia, that of the water, and its stiffness
 * say. */
static void
test_roll (void)
{
	Stage             stage;
	LrgDynamicsWorld *physics;
	gfloat            j[9], q[4], stiff;
	const gfloat      kick[3] = { 260.0f, 0.0f, 0.0f };
	gdouble           last = 0.0, first = -1.0, latest = 0.0, still, period;
	guint             ups = 0;
	guint             i;
	guint             id;

	stage_open (&stage);
	/* no near water: it would take the swing in a period */
	g_object_set (stage.ocean, "near-cells", 0u, NULL);
	stage_run (&stage, 30.0);
	physics = lrg_world3d_get_physics (stage.world);
	id = lrg_raft_component_get_body_id (stage.raft);
	lrg_raft_component_measure (stage.raft, 0.0f, 1024.8f, NULL, NULL, &stiff);
	lrg_dynamics_world_get_inertia (physics, id, j, NULL);
	still = TAU * sqrt (j[0] / (lrg_raft_component_get_mass (stage.raft) * G * stiff));
	lrg_dynamics_world_apply_angular_impulse (physics, id, kick, NULL);
	for (i = 0; i < 60 * 8; i++)
	{
		gdouble roll;

		stage_run (&stage, 1.0 / 60.0 + 1e-6);
		lrg_dynamics_world_get_orientation (physics, id, q, NULL);
		roll = q[0] * (q[3] < 0.0f ? -1.0 : 1.0);
		if (i > 2 && last <= 0.0 && roll > 0.0)
		{
			if (first < 0.0)
				first = i / 60.0;
			latest = i / 60.0;
			ups++;
		}
		last = roll;
	}
	g_assert_cmpuint (ups, >=, 2);
	period = (latest - first) / (ups - 1);
	g_test_message ("%u rolls of %.2f s; without water that goes along %.2f s", ups, period, still);
	/* the water that turns with it adds a quarter to all of its own inertia for
	 * ships (Bhattacharyya 1978), and more for something flat and wide */
	g_assert_cmpfloat (period, >, 0.98 * still);
	g_assert_cmpfloat (period, <, 2.6 * still);
	stage_close (&stage);
}

static gfloat
pool (const gfloat *point,
      gfloat       *out_velocity,
      gpointer      user_data)
{
	return *(const gfloat *) user_data;
}

static void
test_deck_water (void)
{
	const gfloat            lo[3] = { -1.0f, 0.0f, -0.5f };
	const gfloat            hi[3] = { 1.0f, 0.4f, 0.5f };
	const gfloat            none[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgDeckWater) water = lrg_deck_water_new (lo, hi);
	gfloat                  m[16];
	gfloat                  c[3];
	gfloat                  level = 0.5f;
	gdouble                 over, off, through;
	guint                   i;

	lrg_math3d_identity (m);
	/* 10 cm over a rim of 6 m, for a tenth of a second */
	for (i = 0; i < 10; i++)
		lrg_deck_water_advance (water, m, none, none, (gfloat) G, pool, &level, 0.01f);
	physics_check ("ocean", "Water over the sides of a boat, 10 cm deep, 6 m wide, 0.1 s", "broad weir, 1.705 b h^3/2", "l",
	               1705.0 * 6.0 * pow (0.1, 1.5) * 0.1, 1e3 * lrg_deck_water_get_volume (water), 1.0);
	/* full, it takes no more */
	for (i = 0; i < 1000; i++)
		lrg_deck_water_advance (water, m, none, none, (gfloat) G, pool, &level, 0.02f);
	g_assert_cmpfloat_with_epsilon (lrg_deck_water_get_volume (water), 0.8, 0.02);

	/* half full and leaned: the middle of a wedge */
	lrg_deck_water_add (water, 0.2 - lrg_deck_water_get_volume (water));
	{
		const gdouble a = 0.05;

		m[0] = (gfloat) cos (a);
		m[1] = (gfloat) sin (a);
		m[4] = (gfloat) -sin (a);
		m[5] = (gfloat) cos (a);
		for (i = 0; i < 6000; i++)
			lrg_deck_water_advance (water, m, none, none, (gfloat) G, NULL, NULL, 0.01f);
		lrg_deck_water_get_center (water, c);
		/* depth h + s x over 2 m: the middle is off by s L2 / (12 h) */
		physics_check ("ocean", "Where water goes in a boat that leans by 2.9 degrees", "a wedge, s L2 / 12 h", "cm", -100.0 * tan (a) * 4.0 / 1.2, 100.0 * c[0], 0.6);
	}
	/* a hole lets it out, and what came is what went */
	lrg_deck_water_set_openings (water, 0.002f, 0.0f);
	lrg_math3d_identity (m);
	for (i = 0; i < 26000; i++)
		lrg_deck_water_advance (water, m, none, none, (gfloat) G, NULL, NULL, 0.01f);
	g_assert_cmpfloat (lrg_deck_water_get_volume (water), <, 1e-3);
	lrg_deck_water_get_passed (water, &over, &through, &off);
	g_test_message ("%.4f over, %.4f through, %.4f off", over, through, off);
	g_assert_cmpfloat (through, ==, 0.0);

	/* a boat with a hole fills to the level outside: the law of Torricelli */
	{
		g_autoptr(LrgDeckWater) boat = lrg_deck_water_new (lo, hi);
		gdouble                 t = 0.0;

		level = 0.2f;
		lrg_deck_water_set_openings (boat, 0.01f, 0.0f);
		while (lrg_deck_water_get_volume (boat) < 0.2 && t < 1000.0)
		{
			lrg_deck_water_advance (boat, m, none, none, (gfloat) G, pool, &level, 0.02f);
			t += 0.02;
		}
		/* A / (C a) (2 / g)^1/2 (h1^1/2 - h2^1/2) */
		physics_check ("ocean", "Time until a boat with a hole of 100 cm2 is half as full as outside", "Torricelli", "s",
		               2.0 / (0.62 * 0.01) * sqrt (2.0 / G) * (sqrt (0.2) - sqrt (0.1)), t, 0.5);
	}
}

/* Water in it weighs: it lies deeper, and all of it is accounted for. */
static void
test_swamped (void)
{
	Stage         stage;
	LrgDeckWater *water;
	gfloat        p[3];
	gfloat        dry;

	stage_open (&stage);
	g_object_set (stage.raft, "well-length", 3.6, "well-width", 2.6, "well-height", 0.4, "well-floor", 0.35, NULL);
	stage_run (&stage, 20.0);
	lrg_entity3d_get_world_position (stage.hull, p);
	dry = p[1];
	water = lrg_raft_component_get_water (stage.raft);
	g_assert_nonnull (water);
	g_assert_cmpfloat (lrg_deck_water_get_volume (water), <, 1e-6);
	lrg_deck_water_add (water, 0.25);
	stage_run (&stage, 20.0);
	lrg_entity3d_get_world_position (stage.hull, p);
	{
		gfloat a, b;

		lrg_raft_component_measure (stage.raft, 0.0f, 1024.8f, &a, NULL, NULL);
		lrg_raft_component_measure (stage.raft, 256.25f, 1024.8f, &b, NULL, NULL);
		physics_check ("ocean", "How much deeper it lies with 250 l in it", "Archimedes", "cm", 100.0 * (b - a), 100.0 * (dry - p[1]), 0.8);
	}
	stage_close (&stage);
}

/* An open boat of thin boards: the boards are heavier than what they displace
 * together, and it floats as deep as all of it weighs. */
static void
test_open_boat (void)
{
	Stage         stage;
	gfloat        p[3];
	const gdouble mass = 900.0 * (3.0 * 1.5 * 0.04 + 2.0 * 3.0 * 0.6 * 0.03 + 2.0 * 1.44 * 0.6 * 0.03);

	memset (&stage, 0, sizeof stage);
	stage_open (&stage);
	lrg_world3d_remove_entity (stage.world, stage.hull);
	g_clear_object (&stage.hull);
	stage.hull = lrg_entity3d_new ();
	{
		g_autoptr(LrgRaftComponent) boat = lrg_raft_component_new ();

		stage.raft = boat;
		g_object_set (boat, "well-length", 2.94, "well-width", 1.44, "well-height", 0.6, "well-floor", 0.02, NULL);
		lrg_entity3d_add_component (stage.hull, LRG_COMPONENT (boat));
	}
	add_part (&stage, "plank", 0.0f, 0.0f, 0.0f, 3.0f, 0.04f, 1.5f);
	add_part (&stage, "plank", 0.0f, 0.32f, 0.735f, 3.0f, 0.6f, 0.03f);
	add_part (&stage, "plank", 0.0f, 0.32f, -0.735f, 3.0f, 0.6f, 0.03f);
	add_part (&stage, "plank", 1.485f, 0.32f, 0.0f, 0.03f, 0.6f, 1.44f);
	add_part (&stage, "plank", -1.485f, 0.32f, 0.0f, 0.03f, 0.6f, 1.44f);
	{
		g_autoptr(GPtrArray) parts = lrg_entity3d_get_children (stage.hull);
		guint                i;

		for (i = 0; i < parts->len; i++)
			g_object_set (lrg_entity3d_get_component (g_ptr_array_index (parts, i), LRG_TYPE_RAFT_PART_COMPONENT), "density", 900.0, NULL);
	}
	lrg_world3d_add_entity (stage.world, stage.hull);
	stage_run (&stage, 30.0);
	lrg_entity3d_get_world_position (stage.hull, p);
	physics_check ("ocean", "Draft of an open boat of boards, 3 m by 1.5 m", "Archimedes, all that is inside", "cm", 100.0 * mass / 1024.8 / 4.5, 100.0 * (0.02 - p[1]),
	               0.6);
	g_assert_cmpfloat (lrg_deck_water_get_volume (lrg_raft_component_get_water (stage.raft)), <, 1e-6);
	/* full to the brim it is as heavy as its boards, which float */
	lrg_deck_water_add (lrg_raft_component_get_water (stage.raft), 5.0);
	stage_run (&stage, 40.0);
	{
		/* upright or, as such boats like to, bottom up: wood lies at the surface,
		 * some of it just over it and most of it below */
		gfloat q[4];
		gfloat highest = -10.0f;
		guint  i;

		lrg_entity3d_get_world_position (stage.hull, p);
		lrg_entity3d_get_world_rotation (stage.hull, q);
		for (i = 0; i < 8; i++)
		{
			const gfloat corner[3] = { i & 1 ? 1.5f : -1.5f, i & 2 ? 0.62f : -0.02f, i & 4 ? 0.75f : -0.75f };
			gfloat       at[3];

			lrg_math3d_quat_rotate_vector (q, corner, at);
			highest = MAX (highest, p[1] + at[1]);
		}
		g_test_message ("swamped: its highest corner is at %.2f m, up is %.2f", (gdouble) highest, 1.0 - 2.0 * (gdouble) (q[0] * q[0] + q[2] * q[2]));
		g_assert_cmpfloat (highest, >, -0.02f);
		g_assert_cmpfloat (highest, <, 0.35f);
	}
	stage_close (&stage);
}

/* A raft that has turned over still floats, on what its logs and barrels
 * displace: its well is no longer a room that could be full or empty. */
static void
test_turned_over (void)
{
	Stage                stage;
	const gfloat         over[4] = { 0.99f, 0.0f, 0.0f, 0.1411f };
	gfloat               p[3], q[4], v[3];
	gdouble              mean = 0.0;
	gdouble              squares = 0.0;
	guint                i;
	const guint          n = 600;

	stage_open (&stage);
	g_object_set (stage.raft, "well-length", 3.8, "well-width", 2.8, "well-height", 0.3, "well-floor", 0.35, "scuppers", 0.05, NULL);
	/* cargo that is made fast at one side: it hangs askew when it has turned */
	add_part (&stage, "box", 1.2f, 0.75f, 0.9f, 0.9f, 0.8f, 0.9f);
	lrg_entity3d_set_world_rotation (stage.hull, over);
	stage_run (&stage, 25.0);
	for (i = 0; i < n; i++)
	{
		stage_run (&stage, 1.01 / 60.0);
		lrg_entity3d_get_world_position (stage.hull, p);
		mean += p[1] / n;
		squares += (gdouble) p[1] * p[1] / n;
	}
	lrg_entity3d_get_world_rotation (stage.hull, q);
	lrg_dynamics_world_get_linear_velocity (lrg_world3d_get_physics (stage.world), lrg_raft_component_get_body_id (stage.raft), v, NULL);
	g_test_message ("lies at %.2f m, up %.2f, water in it %.3f m3", mean, 1.0 - 2.0 * (gdouble) (q[0] * q[0] + q[2] * q[2]),
	                lrg_deck_water_get_volume (lrg_raft_component_get_water (stage.raft)));
	/* 2 t on 3 m3 of wood and barrels: some of it is over the water, however
	 * it lies, and the whole of it is no more than 3 m across */
	g_assert_cmpfloat (mean, >, -0.75);
	g_assert_cmpfloat (mean, <, 1.5);
	/* and in still water it comes to rest */
	g_assert_cmpfloat (sqrt (MAX (squares - mean * mean, 0.0)), <, 0.03);
	stage_close (&stage);
}

/* Somebody swims to the raft, climbs on, stands there, walks and falls in. */
static void
test_aboard (void)
{
	Stage        stage;
	const gfloat to[3] = { -1.0f, 0.0f, 0.0f };
	const gfloat stay[3] = { 0.0f, 0.0f, 0.0f };
	gfloat       p[3];
	gdouble      t = 0.0;

	stage_open (&stage);
	stage_man (&stage, 6.0f, -1.0f, 0.3f);
	lrg_swimmer_component_steer (stage.man, to, 0.7f);
	while (t < 30.0 && !lrg_swimmer_component_climb (stage.man))
	{
		stage_run (&stage, 0.1);
		t += 0.1;
	}
	lrg_entity3d_get_world_position (stage.person, p);
	g_test_message ("at the raft after %.1f s, x %.2f", t, (gdouble) p[0]);
	g_assert_true (lrg_swimmer_component_is_climbing (stage.man));
	lrg_swimmer_component_steer (stage.man, stay, 0.0f);
	stage_run (&stage, 5.0);
	lrg_entity3d_get_world_position (stage.person, p);
	g_test_message ("then at %.2f %.2f %.2f, standing %d", (gdouble) p[0], (gdouble) p[1], (gdouble) p[2], lrg_swimmer_component_is_standing (stage.man));
	g_assert_true (lrg_swimmer_component_is_standing (stage.man));
	g_assert_cmpfloat (p[1], >, 0.0f);
	lrg_swimmer_component_steer (stage.man, to, 0.5f);
	stage_run (&stage, 6.0);
	lrg_entity3d_get_world_position (stage.person, p);
	g_test_message ("walked to %.2f %.2f", (gdouble) p[0], (gdouble) p[1]);
	g_assert_cmpfloat (p[1], <, -0.2f);
	{
		LrgSwimmerState s;

		lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (stage.man), &s);
		g_assert_cmpuint (s.stroke, ==, LRG_SWIMMER_STROKE_CRAWL);
		g_assert_true (s.conscious);
	}
	stage_close (&stage);
}

/* Who comes up below a raft does not come up through its deck, however much he
 * wants to; beside it he does get aboard, over its side. */
static void
test_below_deck (void)
{
	Stage        stage;
	const gfloat stay[3] = { 0.0f, 0.0f, 0.0f };
	gfloat       p[3], q[3];
	guint        i;
	gboolean     inside = TRUE;
	gdouble      outside = 0.0;

	stage_open (&stage);
	stage_man (&stage, 0.4f, -2.6f, 0.6f);
	g_object_set (stage.man, "hold-breath", TRUE, NULL);
	for (i = 0; i < 20 * 60; i++)
	{
		gfloat way[3];
		guint  k;

		lrg_entity3d_get_world_position (stage.person, p);
		lrg_entity3d_get_world_position (stage.hull, q);
		for (k = 0; k < 3; k++)
			way[k] = q[k] - p[k];
		/* after a while he swims out from below it */
		if (i > 5 * 60 && outside == 0.0)
		{
			way[1] = p[1] > q[1] - 2.6f ? -3.0f : 0.0f;
			way[2] = 3.0f;
		}
		/* up first, then towards it */
		if (outside > 0.0)
		{
			LrgSwimmerState state;

			lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (stage.man), &state);
			way[0] = state.depth > 0.2f ? 0.0f : way[0];
			way[1] = state.depth > 0.2f ? 1.0f : 0.0f;
			way[2] = state.depth > 0.2f ? 0.3f : way[2];
			g_object_set (stage.man, "hold-breath", FALSE, NULL);
		}
		lrg_swimmer_component_steer (stage.man, lrg_swimmer_component_is_climbing (stage.man) ? stay : way, 0.7f);
		if (i > 8 * 60 || i < 5 * 60)
			(void) lrg_swimmer_component_climb (stage.man);
		stage_run (&stage, 1.01 / 60.0);
		lrg_entity3d_get_world_position (stage.person, p);
		if (p[2] - q[2] > 1.7f && outside == 0.0)
			outside = i / 60.0;
		inside = p[2] - q[2] < 1.45f;
		/* the deck is at 0.3, and the middle of a body that is over it came from
		 * outside */
		if (outside == 0.0 && inside)
		{
			gfloat middle[3];

			g_assert_true (lrg_dynamics_world_get_position (lrg_world3d_get_physics (stage.world), lrg_swimmer_component_get_body_id (stage.man),
			                                                middle, NULL));
			g_assert_cmpfloat (middle[1], <, q[1]);
		}
		if (lrg_swimmer_component_is_standing (stage.man))
			break;
	}
	g_test_message ("out from below after %.1f s, aboard after %.1f s", outside, i / 60.0);
	g_assert_cmpfloat (outside, >, 5.0);
	g_assert_true (lrg_swimmer_component_is_standing (stage.man));
	stage_close (&stage);
}

/* Somebody who jumps in leaves foam where he did, and rings that run away; and a
 * bottle does not fill itself because the water gets colder. */
static void
test_falls_in (void)
{
	Stage           stage;
	LrgOcean       *ocean;
	LrgSwimmerState state;
	gfloat          highest = 0.0f;
	gfloat          left;
	const gfloat   *heights;
	gsize           n;
	gsize           i;

	stage_open (&stage);
	stage_man (&stage, 8.0f, 1.5f, 0.0f);
	g_object_set (stage.man, "bottle", 0.012, "bottle-pressure", 2e7, NULL);
	stage_run (&stage, 1.2);
	ocean = lrg_ocean_component_get_ocean (stage.ocean);
	g_test_message ("foam %.2f", (gdouble) lrg_ocean_get_foam (ocean, 8.0f, 0.0f));
	g_assert_cmpfloat (lrg_ocean_get_foam (ocean, 8.0f, 0.0f), >, 0.5f);
	g_assert_cmpfloat (lrg_ocean_get_foam (ocean, 14.0f, 0.0f), <, 0.05f);
	heights = lrg_sea_patch_get_heights (lrg_ocean_get_patch (ocean), &n);
	for (i = 0; i < n; i++)
		highest = MAX (highest, heights[i]);
	g_test_message ("rings of %.1f cm", 100.0 * (gdouble) highest);
	/* 75 kg at 5 m/s put some hundred joules into the water: more than a ripple,
	 * less than what a raft makes */
	g_assert_cmpfloat (highest, >, 0.02f);
	g_assert_cmpfloat (highest, <, 0.5f);

	stage_run (&stage, 20.0);
	lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (stage.man), &state);
	left = state.bottle;
	g_assert_cmpfloat (left, <, 2e7f);
	g_object_set (stage.man, "water-temperature", 285.0, NULL);
	stage_run (&stage, 0.1);
	lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (stage.man), &state);
	g_assert_cmpfloat (state.bottle, <=, left);
	stage_close (&stage);
}

/* A level that is dropped and loaded again, saved and read, with frames of all
 * lengths, while the sea is high. */
static void
test_life (void)
{
	guint round;

	for (round = 0; round < 3; round++)
	{
		Stage                     stage;
		guint                     i;

		stage_open (&stage);
		g_object_set (stage.ocean, "wind-speed", 14.0, "swell-height", 2.0, NULL);
		g_object_set (stage.raft, "well-length", 3.6, "well-width", 2.6, "well-height", 0.4, "well-floor", 0.35, NULL);
		stage_man (&stage, 0.0f, 0.5f, 0.0f);
		for (i = 0; i < 300; i++)
		{
			lrg_world3d_step (stage.world, i % 7 == 0 ? 0.5f : i % 3 == 0 ? 0.001f : 0.016f);
			if (i == 100)
				lrg_component_set_enabled (LRG_COMPONENT (stage.raft), FALSE);
			if (i == 130)
				lrg_component_set_enabled (LRG_COMPONENT (stage.raft), TRUE);
			if (i == 160)
				lrg_component_set_enabled (LRG_COMPONENT (stage.ocean), FALSE);
			if (i == 180)
				lrg_component_set_enabled (LRG_COMPONENT (stage.ocean), TRUE);
			if (i == 200)
				g_object_set (stage.ocean, "near-cells", 64u, "surf-cells", 0u, "seed", 5u, NULL);
			if (i == 220)
				g_object_set (stage.man, "neoprene", 0.005, "height", 1.6, NULL);
		}
		{
			gfloat a[3], b[3];

			lrg_entity3d_get_world_position (stage.hull, a);
			lrg_entity3d_get_world_position (stage.person, b);
			g_assert_true (isfinite (a[0]) && isfinite (a[1]) && isfinite (b[0]) && isfinite (b[1]));
			g_assert_cmpfloat (fabsf (a[1]), <, 12.0f);
		}
		stage_close (&stage);
	}
}

/* It is built anew when somebody builds on it, not because it moves: a part that
 * lies between two numbers of any grid, and one that is turned half round. */
static void
test_built_once (void)
{
	Stage            stage;
	LrgEntity3D     *part;
	LrgPhysicsShape *was;
	gfloat           half[4] = { 0.0f, 1.0f, 0.0f, 0.0f };
	guint            i;

	stage_open (&stage);
	g_object_set (stage.ocean, "wind-speed", 7.0, NULL);
	add_part (&stage, "plank", 0.3f, 0.2875f, 0.2f, 1.0f, 0.05f, 1.0f);
	{
		g_autoptr(GPtrArray) children = lrg_entity3d_get_children (stage.hull);

		part = g_ptr_array_index (children, children->len - 1);
	}
	lrg_entity3d_set_rotation (part, half);
	lrg_entity3d_set_position_xyz (stage.hull, 2000.0f, 0.0f, 0.0f);
	stage_run (&stage, 0.5);
	was = lrg_dynamics_world_get_shape (lrg_world3d_get_physics (stage.world), lrg_raft_component_get_body_id (stage.raft));
	g_assert_nonnull (was);
	for (i = 0; i < 600; i++)
	{
		lrg_world3d_step (stage.world, 1.0f / 60.0f);
		g_assert_true (lrg_dynamics_world_get_shape (lrg_world3d_get_physics (stage.world), lrg_raft_component_get_body_id (stage.raft)) == was);
	}
	lrg_entity3d_set_position_xyz (part, 0.3f, 0.31f, 0.2f);
	stage_run (&stage, 0.5);
	g_assert_true (lrg_dynamics_world_get_shape (lrg_world3d_get_physics (stage.world), lrg_raft_component_get_body_id (stage.raft)) != was);
	stage_close (&stage);
}

/* Properties count while it floats, and it goes on as it did when it is read. */
static void
test_changed (void)
{
	Stage                     stage;
	LrgDynamicsWorld         *physics;
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autofree gchar         *saved = NULL;
	const gfloat              speed[3] = { 1.0f, 0.0f, 0.5f };
	const gfloat              spin[3] = { 0.0f, 0.3f, 0.0f };
	gfloat                    friction, bounce, v[3], w[3];
	guint                     id;

	stage_open (&stage);
	g_object_set (stage.raft, "well-length", 3.0, "well-width", 2.0, "well-height", 0.4, "well-floor", 0.35, NULL);
	stage_run (&stage, 0.1);
	lrg_deck_water_add (lrg_raft_component_get_water (stage.raft), 0.2);
	stage_run (&stage, 0.1);
	physics = lrg_world3d_get_physics (stage.world);
	id = lrg_raft_component_get_body_id (stage.raft);
	g_assert_cmpfloat (lrg_dynamics_world_get_mass (physics, id), >, lrg_raft_component_get_mass (stage.raft) + 100.0f);
	g_object_set (stage.raft, "well-length", 0.0, "friction", 0.2, NULL);
	g_assert_true (lrg_dynamics_world_get_body_material (physics, id, &friction, &bounce, NULL));
	g_assert_cmpfloat_with_epsilon (friction, 0.2f, 1e-6f);
	stage_run (&stage, 0.1);
	g_assert_cmpfloat_with_epsilon (lrg_dynamics_world_get_mass (physics, id), lrg_raft_component_get_mass (stage.raft), 0.5f);

	lrg_dynamics_world_set_linear_velocity (physics, id, speed, NULL);
	lrg_dynamics_world_set_angular_velocity (physics, id, spin, NULL);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (stage.raft), out, NULL));
	saved = lrg_save_context_to_string (out, NULL);
	in = lrg_save_context_new_for_load (saved, NULL);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (stage.raft), in, NULL));
	lrg_world3d_step (stage.world, 1.0f / 60.0f);
	id = lrg_raft_component_get_body_id (stage.raft);
	g_assert_true (lrg_dynamics_world_get_linear_velocity (physics, id, v, NULL));
	g_assert_true (lrg_dynamics_world_get_angular_velocity (physics, id, w, NULL));
	g_assert_cmpfloat_with_epsilon (v[0], 1.0f, 0.15f);
	g_assert_cmpfloat_with_epsilon (v[2], 0.5f, 0.15f);
	g_assert_cmpfloat_with_epsilon (w[1], 0.3f, 0.1f);
	stage_close (&stage);
}

/* Somebody takes the bodies out of the physics: there are new ones, and nothing
 * of the old ones stays (which memory checks see). */
static void
test_taken_away (void)
{
	Stage             stage;
	LrgDynamicsWorld *physics;
	guint             i;

	stage_open (&stage);
	stage_man (&stage, 8.0f, -1.0f, 0.0f);
	physics = lrg_world3d_get_physics (stage.world);
	for (i = 0; i < 4; i++)
	{
		const guint bodies = lrg_dynamics_world_get_body_count (physics);

		stage_run (&stage, 0.1);
		if (i > 0)
			g_assert_cmpuint (lrg_dynamics_world_get_body_count (physics), ==, bodies + 2);
		g_assert_true (lrg_dynamics_world_remove_body (physics, lrg_raft_component_get_body_id (stage.raft), NULL));
		g_assert_true (lrg_dynamics_world_remove_body (physics, lrg_swimmer_component_get_body_id (stage.man), NULL));
	}
	stage_close (&stage);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ocean/raft/parts", test_parts);
	g_test_add_func ("/ocean/raft/roll", test_roll);
	g_test_add_func ("/ocean/raft/deck-water", test_deck_water);
	g_test_add_func ("/ocean/raft/swamped", test_swamped);
	g_test_add_func ("/ocean/raft/open-boat", test_open_boat);
	g_test_add_func ("/ocean/raft/turned-over", test_turned_over);
	g_test_add_func ("/ocean/raft/aboard", test_aboard);
	g_test_add_func ("/ocean/raft/below-deck", test_below_deck);
	g_test_add_func ("/ocean/raft/falls-in", test_falls_in);
	g_test_add_func ("/ocean/raft/life", test_life);
	g_test_add_func ("/ocean/raft/built-once", test_built_once);
	g_test_add_func ("/ocean/raft/changed", test_changed);
	g_test_add_func ("/ocean/raft/taken-away", test_taken_away);
	return g_test_run ();
}
