/* test-suspension.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSuspension: how often a body swings, how it is damped, how it leans, by hand and
 * against steps a hundred times as fine.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define DT      (1.0 / 480.0)
#define GRAVITY 9.80665

static LrgSuspension *
make (const LrgSuspensionSpec *spec)
{
	g_autoptr(GError) error = NULL;
	LrgSuspension    *it = lrg_suspension_new (spec, &error);

	g_assert_no_error (error);
	g_assert_nonnull (it);
	return it;
}

/* Half a vehicle: a body on one axle, which can heave and roll, on tires that are springs. */
typedef struct
{
	LrgSuspension *axle;
	gdouble        mass, inertia, track;   /* of the body; between the wheels */
	gdouble        height, speed;          /* of the body above its rest */
	gdouble        roll, rolls;            /* left side up */
	gdouble        tire;                   /* N/m */
	gdouble        road[2];
	gdouble        aside;                  /* N m that rolls the body */
	LrgSuspensionOutput out;
} Rig;

static void
start_rig (Rig                     *rig,
           const LrgSuspensionSpec *spec,
           gdouble                  tire)
{
	memset (rig, 0, sizeof *rig);
	rig->axle = make (spec);
	rig->mass = 2.0 * spec->load / GRAVITY;
	rig->track = spec->track;
	rig->inertia = rig->mass * 0.3;
	rig->tire = tire;
}

static void
step_rig (Rig    *rig,
          gdouble dt)
{
	const gdouble      arm = 0.5 * rig->track;
	LrgSuspensionSpec  spec;
	LrgSuspensionInput in;
	guint              i;

	lrg_suspension_get_spec (rig->axle, &spec);
	memset (&in, 0, sizeof in);
	in.gravity = GRAVITY;
	for (i = 0; i < 2; i++)
	{
		const gdouble side = i == 0 ? arm : -arm;
		const gdouble wheel = rig->height + side * rig->roll + rig->out.height[i];
		const gdouble load = spec.load + spec.wheel_mass * GRAVITY;

		in.body_speed[i] = rig->speed + side * rig->rolls;
		in.push[i] = MAX (load + rig->tire * (rig->road[i] - wheel), 0.0);
	}
	lrg_suspension_step (rig->axle, &in, dt, &rig->out);
	rig->speed += dt * ((rig->out.force[0] + rig->out.force[1]) / rig->mass - GRAVITY);
	rig->rolls += dt * (arm * (rig->out.force[0] - rig->out.force[1]) + rig->aside) / rig->inertia;
	rig->height += dt * rig->speed;
	rig->roll += dt * rig->rolls;
}

static void
end_rig (Rig *rig)
{
	g_clear_object (&rig->axle);
}

static GBytes *
save (LrgSuspension *it)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (it), buffer);
	return g_bytes_new (lrg_state_buffer_get_data (buffer, NULL), lrg_state_buffer_get_size (buffer));
}

static gboolean
load (LrgSuspension *it,
      GBytes        *bytes,
      GError       **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (it), buffer, error);
}

/* ------------------------------------------------------------------------- */

static void
test_values (void)
{
	LrgSuspensionSpec good, spec;
	GEnumClass       *names;
	guint             i;
	const struct { gsize at; gdouble bad; } wrong[] = {
		{ G_STRUCT_OFFSET (LrgSuspensionSpec, track), 0.0 }, { G_STRUCT_OFFSET (LrgSuspensionSpec, spring_base), -1.0 },
		{ G_STRUCT_OFFSET (LrgSuspensionSpec, rate), 0.0 }, { G_STRUCT_OFFSET (LrgSuspensionSpec, progression), -1.0 },
		{ G_STRUCT_OFFSET (LrgSuspensionSpec, load), -1.0 }, { G_STRUCT_OFFSET (LrgSuspensionSpec, friction), NAN },
		{ G_STRUCT_OFFSET (LrgSuspensionSpec, bump), -1.0 }, { G_STRUCT_OFFSET (LrgSuspensionSpec, rebound), INFINITY },
		{ G_STRUCT_OFFSET (LrgSuspensionSpec, knee), -1.0 }, { G_STRUCT_OFFSET (LrgSuspensionSpec, above), 1.5 },
		{ G_STRUCT_OFFSET (LrgSuspensionSpec, travel_up), 0.0 }, { G_STRUCT_OFFSET (LrgSuspensionSpec, travel_down), 0.0 },
		{ G_STRUCT_OFFSET (LrgSuspensionSpec, stop_rate), -1.0 }, { G_STRUCT_OFFSET (LrgSuspensionSpec, anti_roll), -1.0 },
		{ G_STRUCT_OFFSET (LrgSuspensionSpec, wheel_mass), 0.0 }, { G_STRUCT_OFFSET (LrgSuspensionSpec, roll_inertia), -1.0 },
		{ G_STRUCT_OFFSET (LrgSuspensionSpec, camber), 2.0 }, { G_STRUCT_OFFSET (LrgSuspensionSpec, camber_gain), 11.0 },
		{ G_STRUCT_OFFSET (LrgSuspensionSpec, toe), NAN }, { G_STRUCT_OFFSET (LrgSuspensionSpec, toe_gain), -11.0 }
	};

	g_assert_true (lrg_suspension_spec_init (&good, LRG_SUSPENSION_KIND_INDEPENDENT, 3500.0, 1.3));
	g_assert_true (lrg_suspension_spec_check (&good, NULL));
	g_assert_false (lrg_suspension_spec_init (&spec, LRG_SUSPENSION_KIND_SOLID, 0.0, 1.3));
	g_assert_false (lrg_suspension_spec_init (&spec, LRG_SUSPENSION_KIND_SOLID, 100.0, NAN));
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError)        error = NULL;
		g_autoptr(LrgSuspension) it = NULL;

		spec = good;
		G_STRUCT_MEMBER (gdouble, &spec, wrong[i].at) = wrong[i].bad;
		it = lrg_suspension_new (&spec, &error);
		g_assert_null (it);
		g_assert_error (error, LRG_SUSPENSION_ERROR, LRG_SUSPENSION_ERROR_VALUE);
	}
	spec = good;
	spec.kind = (LrgSuspensionKind) 7;
	g_assert_false (lrg_suspension_spec_check (&spec, NULL));
	spec = good;
	spec.spring = (LrgSuspensionSpring) 7;
	g_assert_false (lrg_suspension_spec_check (&spec, NULL));

	/* one that cannot be changes nothing */
	{
		g_autoptr(LrgSuspension) it = make (&good);

		g_assert_false (lrg_suspension_set_spec (it, &spec, NULL));
		lrg_suspension_get_spec (it, &spec);
		g_assert_cmpmem (&spec, sizeof spec, &good, sizeof good);
	}
	names = g_type_class_ref (LRG_TYPE_SUSPENSION_KIND);
	g_assert_cmpstr (g_enum_get_value (names, LRG_SUSPENSION_KIND_SOLID)->value_nick, ==, "solid");
	g_type_class_unref (names);
	names = g_type_class_ref (LRG_TYPE_SUSPENSION_SPRING);
	g_assert_cmpstr (g_enum_get_value (names, LRG_SUSPENSION_SPRING_AIR)->value_nick, ==, "air");
	g_type_class_unref (names);
}

static void
test_springs (void)
{
	g_autoptr(LrgSuspension) it = NULL;
	LrgSuspensionSpec        spec;

	lrg_suspension_spec_init (&spec, LRG_SUSPENSION_KIND_INDEPENDENT, 3000.0, 1.3);
	spec.rate = 30000.0;
	spec.travel_up = spec.travel_down = 0.2;
	it = make (&spec);
	g_assert_cmpfloat_with_epsilon (lrg_suspension_get_force (it, 0.0), 3000.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_suspension_get_force (it, 0.05), 4500.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_suspension_get_force (it, -0.15), 0.0, 1e-9);
	/* the stop, ten times as stiff */
	g_assert_cmpfloat_with_epsilon (lrg_suspension_get_force (it, 0.21), 3000.0 + 6300.0 + 3000.0, 1e-6);
	g_assert_cmpfloat (lrg_suspension_get_force (it, NAN), ==, 0.0);
	spec.progression = 4.0;
	g_assert_true (lrg_suspension_set_spec (it, &spec, NULL));
	g_assert_cmpfloat_with_epsilon (lrg_suspension_get_force (it, 0.1), 6000.0 + 0.5 * 30000.0 * 4.0 * 0.01, 1e-9);
	spec.spring = LRG_SUSPENSION_SPRING_TORSION;
	g_assert_true (lrg_suspension_set_spec (it, &spec, NULL));
	g_assert_cmpfloat_with_epsilon (lrg_suspension_get_force (it, -0.15), -1500.0, 1e-9);

	/* air: its rate at rest is that of its data, and it is the stiffer the more it carries */
	spec.spring = LRG_SUSPENSION_SPRING_AIR;
	spec.progression = 0.0;
	g_assert_true (lrg_suspension_set_spec (it, &spec, NULL));
	g_assert_cmpfloat_with_epsilon ((lrg_suspension_get_force (it, 1e-5) - lrg_suspension_get_force (it, -1e-5)) / 2e-5, 30000.0, 1.0);
	g_assert_cmpfloat (lrg_suspension_get_force (it, 0.1), >, 3000.0 + 0.1 * 30000.0 * 1.5);
	g_assert_true (isfinite (lrg_suspension_get_force (it, 100.0)));
}

/* The body swings as often as was asked for, and less with each swing by the damping. */
static void
test_swing (void)
{
	const gdouble hertz = 1.4;
	guint         kind;

	for (kind = 0; kind < 2; kind++)
	{
		LrgSuspensionSpec spec;
		gdouble           last = 0.0, first = 0.0, second = 0.0, peak = 0.0;
		guint             i, ups = 0;
		Rig               rig;

		lrg_suspension_spec_init (&spec, (LrgSuspensionKind) kind, 3500.0, hertz);
		spec.bump = spec.rebound = 0.05 * 2.0 * (3500.0 / GRAVITY) * 2.0 * G_PI * hertz;
		spec.knee = 0.0;
		/* a road under tires that hardly give */
		start_rig (&rig, &spec, 3e6);
		rig.height = 0.04;
		rig.out.height[0] = rig.out.height[1] = -0.04;
		lrg_suspension_place (rig.axle, -0.04, -0.04, 0.0);
		for (i = 0; i < 4 * 480; i++)
		{
			const gdouble was = rig.height;

			step_rig (&rig, DT);
			peak = MAX (peak, rig.height);
			if (was < 0.0 && rig.height >= 0.0)
			{
				ups++;
				if (ups == 1)
					last = i * DT;
				if (ups == 2)
					first = peak;
				if (ups == 3)
					second = peak;
				if (ups == 4)
					g_assert_cmpfloat_with_epsilon (3.0 / (i * DT - last), hertz, 0.02);
				peak = 0.0;
			}
		}
		g_assert_cmpuint (ups, >=, 4);
		/* e to the -2 pi z of a swing with a share of damping z = 0.05; steps add 0.009 to it */
		g_assert_cmpfloat_with_epsilon (second / first, exp (-2.0 * G_PI * 0.05), 0.06);
		end_rig (&rig);
	}
}

/* Pushed over, a body leans by the moment over what springs and bar hold with. */
static void
test_lean (void)
{
	guint kind, bar;

	for (kind = 0; kind < 2; kind++)
		for (bar = 0; bar < 2; bar++)
		{
			LrgSuspensionSpec spec;
			gdouble           arm, stiff;
			guint             i;
			Rig               rig;

			lrg_suspension_spec_init (&spec, (LrgSuspensionKind) kind, 3500.0, 1.4);
			spec.anti_roll = bar != 0 ? 15000.0 : 0.0;
			spec.spring_base = kind != 0 ? 1.1 : 0.0;
			start_rig (&rig, &spec, 1e7);
			rig.aside = 500.0;
			for (i = 0; i < 480 * 8; i++)
				step_rig (&rig, DT);
			arm = 0.5 * (kind != 0 ? 1.1 : spec.track);
			stiff = 2.0 * spec.rate * arm * arm + spec.anti_roll * spec.track * spec.track;
			g_assert_cmpfloat_with_epsilon (rig.roll, 500.0 / stiff, 500.0 / stiff * 0.01);
			g_assert_cmpfloat_with_epsilon (rig.rolls, 0.0, 1e-6);
			/* the axle stands on the road; wheels by themselves lean with what they travel */
			if (kind != 0)
				g_assert_cmpfloat_with_epsilon (rig.out.camber[0] - rig.out.camber[1], 2.0 * rig.roll, 1e-3);
			else
				g_assert_cmpfloat_with_epsilon (rig.out.camber[0], -0.25 * rig.out.height[0], 1e-12);
			end_rig (&rig);
		}
}

/* One wheel on a kerb: a beam leans both, wheels by themselves do not know of each other. */
static void
test_kerb (void)
{
	guint kind;

	for (kind = 0; kind < 2; kind++)
	{
		LrgSuspensionSpec spec;
		guint             i;
		Rig               rig;

		lrg_suspension_spec_init (&spec, (LrgSuspensionKind) kind, 3500.0, 1.4);
		spec.anti_roll = 0.0;
		start_rig (&rig, &spec, 2.2e5);
		rig.inertia = 1e9;      /* a body that does not roll */
		rig.mass = 2.0 * spec.load / GRAVITY;
		rig.road[0] = 0.05;
		step_rig (&rig, DT);
		step_rig (&rig, DT);
		if (kind == 0)
			g_assert_cmpfloat (fabs (rig.out.height[1]), <, 0.01 * rig.out.height[0]);   /* the body heaves a little */
		for (i = 0; i < 480 * 8; i++)
			step_rig (&rig, DT);
		g_assert_cmpfloat (rig.out.height[0] - rig.out.height[1], >, 0.035);
		if (kind != 0)
			g_assert_cmpfloat (rig.out.camber[1], >, 0.01);
		end_rig (&rig);
	}

	/* a shaft that turns presses the left wheel down */
	{
		LrgSuspensionSpec        spec;
		LrgSuspensionInput       in;
		LrgSuspensionOutput      out;
		g_autoptr(LrgSuspension) it = NULL;

		lrg_suspension_spec_init (&spec, LRG_SUSPENSION_KIND_SOLID, 3500.0, 1.4);
		spec.roll_inertia = 30.0;
		spec.rebound = spec.bump;
		it = make (&spec);
		memset (&in, 0, sizeof in);
		in.gravity = GRAVITY;
		in.push[0] = in.push[1] = spec.load + spec.wheel_mass * GRAVITY;
		in.twist = 800.0;
		lrg_suspension_step (it, &in, DT, &out);
		g_assert_cmpfloat (out.speed[0], <, 0.0);
		g_assert_cmpfloat_with_epsilon (out.speed[0], -out.speed[1], 1e-9);
		{
			/* I w / dt + C w + K w dt = T, about the middle, with dampers and springs at their seats */
			const gdouble arm = 0.35 * spec.track;
			const gdouble damps = 2.0 * spec.bump * arm * arm;
			const gdouble holds = 2.0 * spec.rate * arm * arm + spec.anti_roll * spec.track * spec.track;

			g_assert_cmpfloat_with_epsilon (out.speed[0], -0.5 * spec.track * 800.0 / (30.0 / DT + damps + holds * DT), 1e-9);
		}
	}
}

/* Leaves hold a small push still, and take up what a coil gives back. */
static void
test_leaves (void)
{
	LrgSuspensionSpec spec;
	gdouble           left[2] = { 0.0, 0.0 };
	guint             i, k;

	for (k = 0; k < 2; k++)
	{
		Rig rig;

		lrg_suspension_spec_init (&spec, LRG_SUSPENSION_KIND_SOLID, 3500.0, 1.6);
		spec.spring = LRG_SUSPENSION_SPRING_LEAF;
		spec.bump = spec.rebound = 0.0;
		spec.friction = k != 0 ? 400.0 : 0.0;
		start_rig (&rig, &spec, 1e6);
		rig.speed = 0.4;
		for (i = 0; i < 480 * 3; i++)
			step_rig (&rig, DT);
		for (i = 0; i < 480; i++)
		{
			step_rig (&rig, DT);
			left[k] = MAX (left[k], fabs (rig.height));
			g_assert_cmpfloat (rig.out.heat, >=, 0.0);
		}
		end_rig (&rig);
	}
	g_assert_cmpfloat (left[0], >, 0.02);
	/* it stays where friction lets it, within friction over rate */
	g_assert_cmpfloat (left[1], <, 400.0 / spec.rate * 1.05);
}

/* What dampers take is what the swinging loses. */
static void
test_energy (void)
{
	LrgSuspensionSpec spec;
	gdouble           heat = 0.0, had;
	guint             i;
	Rig               rig;

	lrg_suspension_spec_init (&spec, LRG_SUSPENSION_KIND_INDEPENDENT, 3500.0, 1.4);
	start_rig (&rig, &spec, 3e6);
	rig.speed = 0.5;
	had = 0.5 * rig.mass * 0.25;
	for (i = 0; i < 480 * 64 * 4; i++)
	{
		step_rig (&rig, DT / 64.0);
		heat += rig.out.heat * DT / 64.0;
	}
	g_assert_cmpfloat_with_epsilon (heat, had, had * 0.01);
	end_rig (&rig);
}

/* Steps of 1/480 s say what steps a hundred times as fine say, for cars and trucks. */
static void
test_reference (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (7);
	guint            round;

	for (round = 0; round < 60; round++)
	{
		const gboolean    solid = g_rand_boolean (rand);
		const gdouble     load = exp (g_rand_double_range (rand, log (2000.0), log (60000.0)));
		LrgSuspensionSpec spec;
		gdouble           off = 0.0, most = 0.0;
		guint             i, k;
		Rig               a, b;

		lrg_suspension_spec_init (&spec, solid ? LRG_SUSPENSION_KIND_SOLID : LRG_SUSPENSION_KIND_INDEPENDENT, load, g_rand_double_range (rand, 1.0, 2.2));
		spec.spring = (LrgSuspensionSpring) g_rand_int_range (rand, 0, 4);
		spec.friction = spec.spring == LRG_SUSPENSION_SPRING_LEAF ? 0.05 * load : 0.0;
		if (solid && g_rand_boolean (rand))
			spec.roll_inertia = spec.wheel_mass * spec.track * spec.track * 0.4;
		start_rig (&a, &spec, load * 60.0);
		start_rig (&b, &spec, load * 60.0);
		for (i = 0; i < 480 * 2; i++)
		{
			if (i % 120 == 0)
				for (k = 0; k < 2; k++)
					a.road[k] = b.road[k] = g_rand_double_range (rand, 0.0, 0.05);
			step_rig (&a, DT);
			for (k = 0; k < 100; k++)
				step_rig (&b, DT / 100.0);
			off = MAX (off, fabs (a.height - b.height));
			most = MAX (most, fabs (b.height));
		}
		if (g_test_verbose ())
			g_test_message ("%s %.0f N, spring %d: off by %.2f mm of %.1f", solid ? "solid" : "independent", load, spec.spring, off * 1e3, most * 1e3);
		g_assert_cmpfloat (off, <, 0.004);
		end_rig (&a);
		end_rig (&b);
	}
}

/* Thirty tonnes on three axles' worth of springs, on stops, over holes: it never flies apart. */
static void
test_heavy (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (3);
	guint            round;

	for (round = 0; round < 200; round++)
	{
		LrgSuspensionSpec spec;
		guint             i;
		Rig               rig;

		lrg_suspension_spec_init (&spec, (LrgSuspensionKind) g_rand_int_range (rand, 0, 2), g_rand_double_range (rand, 1500.0, 60000.0),
		                          g_rand_double_range (rand, 0.8, 4.0));
		spec.spring = (LrgSuspensionSpring) g_rand_int_range (rand, 0, 4);
		spec.travel_up = spec.travel_down = g_rand_double_range (rand, 0.01, 0.2);
		start_rig (&rig, &spec, spec.load * 50.0);
		for (i = 0; i < 480 * 3; i++)
		{
			if (i % 60 == 0 && i < 480 * 2)
			{
				rig.road[0] = g_rand_double_range (rand, -0.15, 0.15);
				rig.road[1] = g_rand_double_range (rand, -0.15, 0.15);
			}
			step_rig (&rig, DT);
			g_assert_cmpfloat (fabs (rig.height), <, 3.0);
			g_assert_cmpfloat (fabs (rig.speed), <, 12.0);
		}
		end_rig (&rig);
	}
}

/* Two axles on a walking beam: what one is lifted by, both carry. */
static void
test_beam (void)
{
	LrgSuspensionSpec        spec;
	LrgSuspensionInput       in;
	LrgSuspensionOutput      out[2];
	g_autoptr(LrgSuspension) front = NULL;
	g_autoptr(LrgSuspension) rear = NULL;

	lrg_suspension_spec_init (&spec, LRG_SUSPENSION_KIND_SOLID, 40000.0, 1.8);
	spec.bump = spec.rebound = 0.0;
	spec.travel_up = 0.3;
	front = make (&spec);
	rear = make (&spec);
	memset (&in, 0, sizeof in);
	in.paired = TRUE;
	lrg_suspension_place (front, 0.1, 0.1, 0.0);
	in.mate[0] = in.mate[1] = 0.0;
	lrg_suspension_step (front, &in, 0.0, &out[0]);
	lrg_suspension_place (rear, 0.0, 0.0, 0.0);
	in.mate[0] = in.mate[1] = 0.1;
	lrg_suspension_step (rear, &in, 0.0, &out[1]);
	g_assert_cmpfloat_with_epsilon (out[0].force[0], out[1].force[0], 1e-6);
	g_assert_cmpfloat_with_epsilon (out[0].force[0], spec.load + spec.rate * 0.05, 1e-6);
}

/* Saved in the middle and gone on with, it goes the same way to the bit. */
static void
test_state (void)
{
	g_autoptr(GRand)  rand = g_rand_new_with_seed (11);
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) one = NULL;
	g_autoptr(GBytes) two = NULL;
	LrgSuspensionSpec spec;
	guint             i;
	gsize             size;
	Rig               a, b;

	lrg_suspension_spec_init (&spec, LRG_SUSPENSION_KIND_SOLID, 9000.0, 1.7);
	spec.spring = LRG_SUSPENSION_SPRING_LEAF;
	spec.friction = 300.0;
	start_rig (&a, &spec, 5e5);
	a.road[0] = 0.04;
	for (i = 0; i < 200; i++)
		step_rig (&a, DT);
	bytes = save (a.axle);
	b = a;
	lrg_suspension_spec_init (&spec, LRG_SUSPENSION_KIND_INDEPENDENT, 100.0, 1.0);
	b.axle = make (&spec);
	g_assert_true (load (b.axle, bytes, NULL));
	for (i = 0; i < 500; i++)
	{
		step_rig (&a, DT);
		step_rig (&b, DT);
	}
	g_assert_cmpmem (&a.out, sizeof a.out, &b.out, sizeof b.out);
	one = save (a.axle);
	two = save (b.axle);
	g_assert_true (g_bytes_equal (one, two));

	/* damaged: refused whole, or something that can go on */
	size = g_bytes_get_size (bytes);
	for (i = 0; i < size; i++)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (bytes, 0, i);
		g_autoptr(GBytes) after = NULL;

		g_assert_false (load (b.axle, part, NULL));
		after = save (b.axle);
		g_assert_true (g_bytes_equal (after, two));
	}
	for (i = 0; i < 20000; i++)
	{
		g_autofree guint8 *copy = g_memdup2 (g_bytes_get_data (bytes, NULL), size);
		g_autoptr(GBytes)  bad = NULL;
		g_autoptr(GError)  error = NULL;

		copy[g_rand_int_range (rand, 0, (gint) size)] ^= (guint8) (1 << g_rand_int_range (rand, 0, 8));
		bad = g_bytes_new_take (g_steal_pointer (&copy), size);
		if (load (b.axle, bad, &error))
		{
			g_autoptr(GBytes) again = NULL;

			step_rig (&b, DT);
			again = save (b.axle);
			g_assert_true (load (b.axle, again, NULL));
		}
		else
			g_assert_error (error, LRG_SUSPENSION_ERROR, LRG_SUSPENSION_ERROR_STATE);
	}
	end_rig (&a);
	end_rig (&b);
}

/* Numbers that are none do no harm. */
static void
test_nonsense (void)
{
	const gdouble            bad[] = { NAN, INFINITY, -INFINITY, 1e300, -1e300, 0.0 };
	g_autoptr(GRand)         rand = g_rand_new_with_seed (5);
	g_autoptr(LrgSuspension) it = NULL;
	LrgSuspensionSpec        spec;
	guint                    i, k;

	lrg_suspension_spec_init (&spec, LRG_SUSPENSION_KIND_SOLID, 3500.0, 1.4);
	it = make (&spec);
	for (i = 0; i < 20000; i++)
	{
		LrgSuspensionInput  in;
		LrgSuspensionOutput out;

		memset (&in, 0, sizeof in);
		for (k = 0; k < 2; k++)
		{
			in.push[k] = bad[g_rand_int_range (rand, 0, 6)];
			in.body_speed[k] = bad[g_rand_int_range (rand, 0, 6)];
			in.mate[k] = bad[g_rand_int_range (rand, 0, 6)];
		}
		in.gravity = bad[g_rand_int_range (rand, 0, 6)];
		in.twist = bad[g_rand_int_range (rand, 0, 6)];
		in.paired = g_rand_boolean (rand);
		lrg_suspension_step (it, &in, i % 3 == 0 ? bad[g_rand_int_range (rand, 0, 6)] : DT, &out);
		for (k = 0; k < 2; k++)
			g_assert_true (isfinite (out.force[k]) && isfinite (out.height[k]) && isfinite (out.speed[k]) && isfinite (out.camber[k]));
	}
	lrg_suspension_place (it, NAN, INFINITY, NAN);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/suspension/values", test_values);
	g_test_add_func ("/suspension/springs", test_springs);
	g_test_add_func ("/suspension/swing", test_swing);
	g_test_add_func ("/suspension/lean", test_lean);
	g_test_add_func ("/suspension/kerb", test_kerb);
	g_test_add_func ("/suspension/leaves", test_leaves);
	g_test_add_func ("/suspension/energy", test_energy);
	g_test_add_func ("/suspension/reference", test_reference);
	g_test_add_func ("/suspension/heavy", test_heavy);
	g_test_add_func ("/suspension/beam", test_beam);
	g_test_add_func ("/suspension/state", test_state);
	g_test_add_func ("/suspension/nonsense", test_nonsense);

	return g_test_run ();
}
