/* test-tire.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTire: by hand, against published measurements, on a hill, and against itself with
 * much finer steps.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#ifndef LRG_TYPE_TIRE
#include "automotive/lrg-tire.h"
#endif
#include "lrg-physics-check.h"

#define DT      (1.0 / 480.0)
#define GRAVITY 9.81

/* not further than @off, and for 0 the same */
#define near(a, b, off) g_assert_cmpfloat (fabs ((a) - (b)), <=, (off))

static LrgTire *
make (const gchar *size)
{
	g_autoptr(GError) error = NULL;
	LrgTireSpec       spec;
	LrgTire          *tire;

	g_assert_true (lrg_tire_spec_parse (size, &spec, &error));
	g_assert_no_error (error);
	tire = lrg_tire_new (&spec, &error);
	g_assert_no_error (error);
	g_assert_nonnull (tire);
	return tire;
}

/* What it does after it has rolled on like this for long. */
static LrgTireOutput
settle (LrgTire            *tire,
        const LrgTireInput *in)
{
	LrgTireOutput out;
	guint         i;

	lrg_tire_reset (tire);
	for (i = 0; i < 960; i++)
		g_assert_true (lrg_tire_step (tire, in, DT, &out));
	return out;
}

/* Rolling at @v with a slip along by the rolling speed and the tangent of an angle. */
static LrgTireOutput
slip (LrgTire *tire,
      gdouble  load,
      gdouble  v,
      gdouble  along,
      gdouble  across)
{
	LrgTireInput  in;
	LrgTireOutput out;

	lrg_tire_input_init (&in);
	in.load = load;
	g_assert_true (lrg_tire_step (tire, &in, 0.0, &out));
	in.spin = v / out.effective_radius;
	in.vx = v * (1.0 - along);
	in.vy = v * across;
	return settle (tire, &in);
}

/* ==========================================================================
 * Sizes and specs
 * ========================================================================== */

static void
test_sizes (void)
{
	static const struct
	{
		const gchar *size;
		gdouble      width;     /* mm */
		gdouble      across;    /* mm, by the size or the maker's data books */
		gdouble      off;
		gdouble      pressure;
	} good[] = {
		{ "205/55R16", 205.0, 631.9, 0.1, 220.0 },
		{ "P205/55ZR16 91V", 205.0, 631.9, 0.1, 220.0 },
		{ " 205/55r16", 205.0, 631.9, 0.1, 220.0 },
		{ "LT265/70R17", 265.0, 802.8, 0.1, 350.0 },
		{ "195/70R15C", 195.0, 654.0, 0.1, 350.0 },
		{ "315/80R22.5", 315.0, 1075.5, 0.1, 700.0 },
		{ "35x12.5R17", 317.5, 889.0, 0.1, 240.0 },
		{ "35X12.50R17LT", 317.5, 889.0, 0.1, 240.0 },
		{ "11R22.5", 279.4, 1050.0, 2.0, 700.0 },
		{ "205/55-16", 205.0, 631.9, 0.1, 220.0 }
	};
	static const gchar *const bad[] = {
		"", " ", "205", "205/", "205/55", "205/55R", "205/55 R16", "205/55X16", "/55R16", "205/55R16Q", "205//55R16", "-205/55R16",
		"205/55R-16", "0x20/55R16", "35x", "35x12.5", "35x12.5R", "12x35R17", "17x12.5R17", "205/55Z16", "205/55ZB16", "185R14", "nan/55R16",
		"infx12R17", "2055555555/55R16", "205/55R1666666666666", "205/0R16", "0/55R16", "205/55R0", "205./55R16", "205/900R16", "11RR22.5",
		"1e2/55R16", "11R", "LT", "P"
	};
	LrgTireSpec by_hand;
	LrgTireSpec spec;
	guint       i;

	for (i = 0; i < G_N_ELEMENTS (good); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_true (lrg_tire_spec_parse (good[i].size, &spec, &error));
		g_assert_no_error (error);
		near (spec.width * 1000.0, good[i].width, 0.05);
		near (2000.0 * (spec.rim_radius + spec.sidewall), good[i].across, good[i].off);
		near (spec.nominal_pressure, good[i].pressure, 0.0);
		g_assert_true (lrg_tire_spec_check (&spec, &error));
	}
	lrg_tire_spec_init (&by_hand);
	g_assert_true (lrg_tire_spec_parse ("205/55R16", &spec, NULL));
	g_assert_cmpmem (&spec, sizeof spec, &by_hand, sizeof by_hand);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) error = NULL;

		g_test_message ("bad size \"%s\"", bad[i]);
		g_assert_false (lrg_tire_spec_parse (bad[i], &spec, &error));
		g_assert_error (error, LRG_TIRE_ERROR, LRG_TIRE_ERROR_SIZE);
		/* it is left as it was */
		g_assert_cmpmem (&spec, sizeof spec, &by_hand, sizeof by_hand);
	}
}

static void
test_specs (void)
{
	const guint n = sizeof (LrgTireSpec) / sizeof (gdouble);
	LrgTireSpec good;
	LrgTireSpec back;
	guint       i;
	guint       k;

	lrg_tire_spec_init (&good);
	for (i = 0; i < n; i++)
	{
		static const gdouble no[] = { NAN, INFINITY, -INFINITY, -1e12, 1e12 };

		for (k = 0; k < G_N_ELEMENTS (no); k++)
		{
			g_autoptr(GError)  error = NULL;
			g_autoptr(LrgTire) tire = NULL;
			LrgTireSpec        bad = good;

			((gdouble *) &bad)[i] = no[k];
			g_assert_false (lrg_tire_spec_check (&bad, NULL));
			tire = lrg_tire_new (&bad, &error);
			g_assert_null (tire);
			g_assert_error (error, LRG_TIRE_ERROR, LRG_TIRE_ERROR_VALUE);
		}
	}
	back = good;
	back.tread_width = 0.21;
	g_assert_false (lrg_tire_spec_check (&back, NULL));
	back = good;
	back.cold = back.hot;
	g_assert_false (lrg_tire_spec_check (&back, NULL));
	{
		g_autoptr(LrgTire) tire = lrg_tire_new (NULL, NULL);

		lrg_tire_get_spec (tire, &back);
		g_assert_cmpmem (&back, sizeof back, &good, sizeof good);
		near (lrg_tire_get_radius (tire), good.rim_radius + good.sidewall, 1e-12);
		near (lrg_tire_get_pressure (tire), 220.0, 0.0);
		near (lrg_tire_get_tread_depth (tire), 0.008, 0.0);
		near (lrg_tire_get_temperature (tire), 20.0, 0.0);
		g_assert_false (lrg_tire_get_wears (tire));
		g_assert_false (lrg_tire_get_warms (tire));
		g_assert_false (lrg_tire_set_pressure (tire, -1.0));
		g_assert_false (lrg_tire_set_pressure (tire, NAN));
		g_assert_false (lrg_tire_set_pressure (tire, 1e5));
		g_assert_false (lrg_tire_set_tread_depth (tire, 0.009));
		g_assert_false (lrg_tire_set_tread_depth (tire, -0.001));
		g_assert_false (lrg_tire_set_tread_depth (tire, NAN));
		g_assert_false (lrg_tire_set_temperature (tire, NAN));
		g_assert_false (lrg_tire_set_temperature (tire, -300.0));
		near (lrg_tire_get_pressure (tire), 220.0, 0.0);
	}
}

/* ==========================================================================
 * Bearing load
 * ========================================================================== */

static void
test_load (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	const gdouble      k = lrg_tire_get_stiffness (tire);
	gdouble            last = 0.0;
	guint              i;

	near (lrg_tire_get_load (tire, 0.01, 0.0), 0.01 * k, 1e-6);
	near (lrg_tire_get_load (tire, 0.0, 5.0), 0.0, 0.0);
	near (lrg_tire_get_load (tire, -0.1, 5.0), 0.0, 0.0);
	/* damped, and never pulling */
	g_assert_cmpfloat (lrg_tire_get_load (tire, 0.01, 1.0), >, 0.01 * k);
	near (lrg_tire_get_load (tire, 0.01, -1000.0), 0.0, 0.0);
	near (lrg_tire_get_load (tire, NAN, 0.0), 0.0, 0.0);
	near (lrg_tire_get_load (tire, 0.01, NAN), 0.01 * k, 1e-6);
	near (lrg_tire_get_deflection (tire, NAN), 0.0, 0.0);
	near (lrg_tire_get_deflection (tire, -5.0), 0.0, 0.0);
	/* the one is the other backwards, on the rim too, and it goes up all the way */
	for (i = 1; i <= 200; i++)
	{
		const gdouble d = 0.001 * i;
		const gdouble load = lrg_tire_get_load (tire, d, 0.0);

		g_assert_cmpfloat (load, >, last);
		near (lrg_tire_get_deflection (tire, load), d, 1e-12);
		last = load;
	}
	/* flat, it is on its rim under a car */
	g_assert_true (lrg_tire_set_pressure (tire, 0.0));
	g_assert_cmpfloat (lrg_tire_get_stiffness (tire), <, 0.2 * k);
	g_assert_cmpfloat (lrg_tire_get_deflection (tire, 4000.0), >, 0.08);
	g_assert_cmpfloat (lrg_tire_get_deflection (tire, 4000.0), <, 0.113);
}

static void
test_footprint (void)
{
	g_autoptr(LrgTire) tire = make ("LT265/70R17");
	gdouble            length;
	gdouble            width;
	gdouble            ground;
	gdouble            last_length = 0.0;
	gdouble            last_ground = 1e9;
	gint               p;

	for (p = 400; p >= 0; p -= 20)
	{
		g_assert_true (lrg_tire_set_pressure (tire, p));
		lrg_tire_get_footprint (tire, 9000.0, &length, &width, &ground);
		g_test_message ("%d kPa: %.0f x %.0f mm, %.0f kPa", p, length * 1000.0, width * 1000.0, ground / 1000.0);
		g_assert_cmpfloat (length, >, last_length);
		g_assert_cmpfloat (ground, <, last_ground);
		g_assert_cmpfloat (width, <=, 0.265);
		g_assert_cmpfloat (length, <, 2.0 * lrg_tire_get_radius (tire));
		near (ground * length * width, 9000.0, 1e-6);
		if (p >= 100)
		{
			/* what the carcass bears comes on top of the air */
			g_assert_cmpfloat (ground, >, 1000.0 * p);
			g_assert_cmpfloat (ground, <, 1000.0 * p + 60000.0);
		}
		last_length = length;
		last_ground = ground;
	}
	lrg_tire_get_footprint (tire, 0.0, &length, &width, &ground);
	near (length + width + ground, 0.0, 0.0);
	lrg_tire_get_footprint (tire, NAN, &length, NULL, NULL);
	near (length, 0.0, 0.0);
}

/* ==========================================================================
 * Forces
 * ========================================================================== */

static void
test_curve (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	const gdouble      load = 4000.0;
	gdouble            along;
	gdouble            across;
	gdouble            grip_x;
	gdouble            grip_y;
	gdouble            stiff_x;
	gdouble            stiff_y;
	LrgTireOutput      out;
	LrgTireInput       in;
	gdouble            last = 0.0;
	guint              i;

	lrg_tire_get_peak_slip (tire, load, &along, &across);
	lrg_tire_get_friction (tire, load, 0.0, &grip_x, &grip_y);
	lrg_tire_get_slip_stiffness (tire, load, &stiff_x, &stiff_y);
	/* what a road tire has: at 5 to 15 % and at 5 to 12 degrees */
	g_assert_cmpfloat (along, >, 0.05);
	g_assert_cmpfloat (along, <, 0.15);
	g_assert_cmpfloat (across, >, 0.087);
	g_assert_cmpfloat (across, <, 0.21);

	/* steep at first by its stiffness, and up all the way to the peak */
	out = slip (tire, load, 20.0, along * 0.002, 0.0);
	near (out.fx / (stiff_x * along * 0.002), 1.0, 0.01);
	near (out.fy, 0.0, 0.0);
	out = slip (tire, load, 20.0, 0.0, across * 0.002);
	near (-out.fy / (stiff_y * across * 0.002), 1.0, 0.01);
	near (out.fx, 0.0, 1e-6);
	for (i = 1; i <= 20; i++)
	{
		out = slip (tire, load, 20.0, along * i / 20.0, 0.0);
		g_assert_cmpfloat (out.fx, >, last);
		last = out.fx;
	}
	near (out.fx, grip_x * load, 1.0);
	near (out.slide_speed, 0.0, 1e-6);
	/* and down from there to sliding */
	for (i = 1; i <= 20; i++)
	{
		out = slip (tire, load, 20.0, along + 0.1 * i, 0.0);
		g_assert_cmpfloat (out.fx, <, last);
		g_assert_cmpfloat (out.slide_speed, >, 0.0);
		last = out.fx;
	}
	/* a locked wheel at speed: near to what the spec says of sliding */
	lrg_tire_input_init (&in);
	in.load = load;
	in.vx = 40.0;
	out = settle (tire, &in);
	near (-out.fx / (grip_x * load), 0.78, 0.02);
	near (out.slip_ratio, -1.0, 0.0);
	near (out.slide_speed, 40.0, 0.01);
	near (out.heat, -out.fx * 40.0, 1.0);
	/* what the ground says of sliding goes before the spec */
	in.slide_friction = 1.0;
	out = settle (tire, &in);
	near (-out.fx, grip_x * load, 1.0);

	/* the same backwards, and to the other side */
	out = slip (tire, load, -20.0, 0.05, 0.05);
	last = slip (tire, load, 20.0, 0.05, 0.05).fx;
	near (out.fx, -last, 1e-6);
	near (slip (tire, load, 20.0, 0.0, 0.05).fy, -slip (tire, load, 20.0, 0.0, -0.05).fy, 1e-9);
}

static void
test_aligning (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	LrgTireOutput      out;
	LrgTireInput       in;
	gdouble            most = 0.0;
	gdouble            at = 0.0;
	guint              i;

	for (i = 1; i <= 40; i++)
	{
		out = slip (tire, 4000.0, 20.0, 0.0, 0.01 * i);
		/* sliding to +y it is pushed to -y, and turned to where it goes: from +x to +y */
		g_assert_cmpfloat (out.fy, <, 0.0);
		g_assert_cmpfloat (out.mz, >=, 0.0);
		if (out.mz > most)
		{
			most = out.mz;
			at = 0.01 * i;
		}
	}
	/* greatest long before the force is, and gone when all slides */
	g_test_message ("aligning moment: %.0f N m at %.0f %%", most, at * 100.0);
	g_assert_cmpfloat (at, <, 0.08);
	g_assert_cmpfloat (most, >, 20.0);
	g_assert_cmpfloat (most, <, 100.0);
	near (out.mz, 0.0, 1e-9);

	/* leaning to +y pushes to +y */
	lrg_tire_input_init (&in);
	in.load = 4000.0;
	in.vx = 20.0;
	g_assert_true (lrg_tire_step (tire, &in, 0.0, &out));
	in.spin = in.vx / out.effective_radius;
	in.camber = 0.1;
	out = settle (tire, &in);
	g_assert_cmpfloat (out.fy, >, 200.0);
	g_assert_cmpfloat (out.fy, <, 800.0);
	/* and only while it rolls */
	in.vx = in.spin = 0.0;
	near (settle (tire, &in).fy, 0.0, 0.0);
}

static void
test_load_sensitivity (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	gdouble            last_grip = 10.0;
	gdouble            last_force = 0.0;
	guint              i;

	for (i = 1; i <= 16; i++)
	{
		const gdouble load = 500.0 * i;
		gdouble       across;
		LrgTireOutput out;

		lrg_tire_get_peak_slip (tire, load, NULL, &across);
		out = slip (tire, load, 20.0, 0.0, across);
		g_assert_cmpfloat (-out.fy, >, last_force);
		g_assert_cmpfloat (-out.fy / load, <, last_grip);
		last_force = -out.fy;
		last_grip = -out.fy / load;
	}
}

static void
test_pressure (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	gdouble            nominal;
	gdouble            grip;
	gdouble            low;
	gdouble            other;
	gint               p;

	lrg_tire_get_slip_stiffness (tire, 4000.0, NULL, &nominal);
	lrg_tire_get_friction (tire, 4000.0, 0.0, &grip, NULL);
	for (p = 0; p <= 600; p += 20)
	{
		g_assert_true (lrg_tire_set_pressure (tire, p));
		lrg_tire_get_slip_stiffness (tire, 4000.0, NULL, &other);
		g_test_message ("%d kPa: cornering stiffness %.2f of nominal", p, other / nominal);
		/* most of it near the nominal pressure */
		g_assert_cmpfloat (other, <, 1.06 * nominal);
		lrg_tire_get_friction (tire, 4000.0, 0.0, &other, NULL);
		g_assert_cmpfloat (other, <=, grip);
	}
	g_assert_true (lrg_tire_set_pressure (tire, 110.0));
	lrg_tire_get_slip_stiffness (tire, 4000.0, NULL, &low);
	g_assert_cmpfloat (low, <, 0.85 * nominal);
	/* and it is felt in a bend */
	other = -slip (tire, 4000.0, 20.0, 0.0, 0.02).fy;
	g_assert_true (lrg_tire_set_pressure (tire, 220.0));
	g_assert_cmpfloat (other, <, -0.9 * slip (tire, 4000.0, 20.0, 0.0, 0.02).fy);
	/* it rolls easier with more air */
	low = -slip (tire, 4000.0, 20.0, 0.0, 0.0).roll_torque;
	g_assert_true (lrg_tire_set_pressure (tire, 300.0));
	g_assert_cmpfloat (-slip (tire, 4000.0, 20.0, 0.0, 0.0).roll_torque, <, low);
}

/* Along and across together it never has more than its friction, whatever happens. */
static void
test_ellipse (void)
{
	g_autoptr(GRand)  rand = g_rand_new_with_seed (46);
	static const gchar *const sizes[] = { "205/55R16", "35x12.5R17", "315/80R22.5" };
	guint                     i;
	guint                     k;

	for (i = 0; i < 1000; i++)
	{
		g_autoptr(LrgTire) tire = make (sizes[i % 3]);
		LrgTireInput       in;
		LrgTireOutput      out;
		gdouble            x;
		gdouble            y;

		lrg_tire_input_init (&in);
		g_assert_true (lrg_tire_set_pressure (tire, g_rand_double_range (rand, 0.0, 800.0)));
		in.friction = g_rand_double_range (rand, 0.0, 1.5);
		in.wetness = g_rand_double (rand);
		in.camber = g_rand_double_range (rand, -0.3, 0.3);
		for (k = 0; k < 50; k++)
		{
			const gdouble scale = k % 7 == 0 ? 0.01 : 1.0;

			in.load = g_rand_double_range (rand, -500.0, 60000.0);
			in.vx = scale * g_rand_double_range (rand, -60.0, 60.0);
			in.vy = scale * g_rand_double_range (rand, -20.0, 20.0);
			in.spin = scale * g_rand_double_range (rand, -300.0, 300.0);
			g_assert_true (lrg_tire_step (tire, &in, g_rand_double_range (rand, 1e-4, 0.05), &out));
			lrg_tire_get_friction (tire, in.load, in.wetness, &x, &y);
			x *= in.load * in.friction;
			y *= in.load * in.friction;
			if (in.load <= 0.0)
				g_assert_true (out.fx == 0.0 && out.fy == 0.0);
			else
				g_assert_cmpfloat (sqrt ((out.fx / x) * (out.fx / x) + (out.fy / y) * (out.fy / y)), <=, 1.0 + 1e-9);
			g_assert_cmpfloat (out.spin_slope, >=, 0.0);
			g_assert_cmpfloat (out.dfx_dspin, >=, 0.0);
			g_assert_cmpfloat (out.heat, >=, 0.0);
			g_assert_cmpfloat (out.grip, >=, 0.0);
			g_assert_cmpfloat (out.grip, <=, 1.0);
			near (out.spin_torque, out.roll_torque - out.fx * out.effective_radius, 1e-6);
		}
	}
}

/* What slides on has its force against where it slides to. */
static void
test_sliding_direction (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	LrgTireInput       in;
	guint              i;

	for (i = 0; i < 24; i++)
	{
		const gdouble angle = 2.0 * G_PI * i / 24.0 + 0.05;
		LrgTireOutput out;

		lrg_tire_input_init (&in);
		in.load = 4000.0;
		in.vx = 10.0 * cos (angle);
		in.vy = 10.0 * sin (angle);
		out = settle (tire, &in);
		near ((out.fx * in.vy - out.fy * in.vx) / (10.0 * hypot (out.fx, out.fy)), 0.0, 1e-6);
		g_assert_cmpfloat (out.fx * in.vx + out.fy * in.vy, <, 0.0);
	}
}

/* ==========================================================================
 * With a mass and a wheel
 * ========================================================================== */

/* A quarter of a car on a slope that falls to -x, and its wheel. */
typedef struct
{
	LrgTire *tire;
	gdouble  mass;
	gdouble  inertia;
	gdouble  slope;       /* m/s2 along -x */
	gdouble  aside;       /* m/s2 along -y */
	gdouble  drive;       /* N m */
	gboolean locked;
	gdouble  load;
	gdouble  x;
	gdouble  y;
	gdouble  vx;
	gdouble  vy;
	gdouble  spin;
	LrgTireOutput out;
} Quarter;

static void
quarter_step (Quarter *q,
              gdouble  dt)
{
	LrgTireInput in;

	lrg_tire_input_init (&in);
	in.load = q->load;
	in.vx = q->vx;
	in.vy = q->vy;
	in.spin = q->spin;
	g_assert_true (lrg_tire_step (q->tire, &in, dt, &q->out));
	if (!q->locked)
	{
		const gdouble faster = dt * (q->drive + q->out.spin_torque) / (q->inertia + dt * q->out.spin_slope);

		/* what the wheel feels more of for that, the hub has to feel as well */
		q->spin += faster;
		q->out.fx += q->out.dfx_dspin * faster;
	}
	q->vx += dt * (q->out.fx / q->mass - q->slope);
	q->vy += dt * (q->out.fy / q->mass - q->aside);
	q->x += dt * q->vx;
	q->y += dt * q->vy;
}

static void
quarter_init (Quarter *q,
              LrgTire *tire,
              gdouble  load)
{
	LrgTireSpec spec;

	lrg_tire_get_spec (tire, &spec);
	memset (q, 0, sizeof *q);
	q->tire = tire;
	q->load = load;
	q->mass = load / GRAVITY;
	q->inertia = 1.3 * spec.inertia;
}

static void
test_hill (void)
{
	static const struct
	{
		const gchar *size;
		gdouble      load;
	} cars[] = { { "205/55R16", 500.0 }, { "205/55R16", 4000.0 }, { "LT265/70R17", 9000.0 }, { "315/80R22.5", 35000.0 }, { "315/80R22.5", 60000.0 } };
	const gdouble slope = GRAVITY * 0.2 / sqrt (1.04);
	guint         i;
	guint         way;
	guint         k;

	for (i = 0; i < G_N_ELEMENTS (cars); i++)
		for (way = 0; way < 2; way++)
		{
			g_autoptr(LrgTire) tire = make (cars[i].size);
			Quarter            q;
			gdouble            x;
			gdouble            y;
			gdouble            least = 1e9;
			gdouble            most = -1e9;

			quarter_init (&q, tire, cars[i].load);
			q.locked = TRUE;
			q.slope = way == 0 ? slope : 0.0;
			q.aside = way == 0 ? 0.0 : slope;
			for (k = 0; k < 480 * 8; k++)
				quarter_step (&q, DT);
			/* it has given way as far as it bends, has swung out, and stays there for a minute */
			g_assert_cmpfloat (hypot (q.x, q.y), <, 0.08 * lrg_tire_get_radius (tire));
			x = q.x;
			y = q.y;
			for (k = 0; k < 60 * 480; k++)
			{
				quarter_step (&q, DT);
				g_assert_cmpfloat (hypot (q.x - x, q.y - y), <, 0.001);
				if (k > 50 * 480)
				{
					const gdouble force = way == 0 ? q.out.fx : q.out.fy;

					least = MIN (least, force);
					most = MAX (most, force);
				}
			}
			/* nothing trembles */
			near (least, q.mass * slope, 0.01 * q.mass * slope);
			g_assert_cmpfloat (most - least, <, 1e-6 * q.load);
			g_assert_cmpfloat (hypot (q.vx, q.vy), <, 1e-9);
		}
	/* on ice it goes */
	{
		g_autoptr(LrgTire) tire = make ("205/55R16");
		LrgTireInput       in;
		LrgTireOutput      out;
		gdouble            v = 0.0;

		lrg_tire_input_init (&in);
		in.load = 4000.0;
		in.friction = 0.1;
		for (k = 0; k < 480; k++)
		{
			in.vx = v;
			g_assert_true (lrg_tire_step (tire, &in, DT, &out));
			v += DT * (out.fx / 400.0 - slope);
		}
		g_assert_cmpfloat (v, <, -0.8);
	}
}

/* A wheel that turns freely and rests on level ground: no torque, no force comes out of
 * nothing; and one that rolls comes to rest and stays. */
static void
test_rest (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	Quarter            q;
	gdouble            x;
	guint              k;

	quarter_init (&q, tire, 4000.0);
	for (k = 0; k < 480; k++)
		quarter_step (&q, DT);
	g_assert_true (q.vx == 0.0 && q.vy == 0.0 && q.spin == 0.0 && q.out.fx == 0.0 && q.out.fy == 0.0);
	q.vx = 1.0;
	q.spin = 1.0 / q.out.effective_radius;
	for (k = 0; k < 480 * 20; k++)
		quarter_step (&q, DT);
	x = q.x;
	/* 1 m/s against rolling resistance of 1 %: about 5 m */
	g_assert_cmpfloat (x, >, 4.0);
	g_assert_cmpfloat (x, <, 7.0);
	for (k = 0; k < 480 * 20; k++)
		quarter_step (&q, DT);
	near (q.x, x, 1e-3);
	g_assert_cmpfloat (fabs (q.vx), <, 1e-6);
	/* on a slope less steep than that it is held without a brake, on a steeper one not */
	q.slope = 0.004 * GRAVITY;
	for (k = 0; k < 480 * 60; k++)
		quarter_step (&q, DT);
	near (q.x, x, 0.05);
	q.slope = 0.03 * GRAVITY;
	for (k = 0; k < 480 * 5; k++)
		quarter_step (&q, DT);
	g_assert_cmpfloat (q.x, <, x - 1.0);
}

/* Full torque, brake, sideways push, and back: with 1/480 s as with 1/64 of that. */
static void
test_fine (void)
{
	static const struct
	{
		const gchar *size;
		gdouble      load;
		gdouble      drive;
	} cars[] = { { "205/55R16", 500.0, 60.0 }, { "205/55R16", 4000.0, 800.0 }, { "315/80R22.5", 60000.0, 15000.0 } };
	guint i;
	guint k;
	guint pass;

	for (i = 0; i < G_N_ELEMENTS (cars); i++)
	{
		Quarter ends[2][4];

		for (pass = 0; pass < 2; pass++)
		{
			g_autoptr(LrgTire) tire = make (cars[i].size);
			const guint        n = pass == 0 ? 1 : 64;
			Quarter            q;

			quarter_init (&q, tire, cars[i].load);
			q.vx = 10.0;
			q.spin = 10.0 / lrg_tire_get_radius (tire);
			for (k = 0; k < 480 * 4 * n; k++)
			{
				const guint part = k / (480 * n);

				/* drives, coasts under a push from the side, brakes, drives backwards */
				q.drive = part == 0 ? cars[i].drive : part == 1 ? 0.0 : part == 2 ? -0.8 * cars[i].drive : -0.5 * cars[i].drive;
				q.aside = part == 1 ? 3.0 : 0.0;
				quarter_step (&q, DT / n);
				if ((k + 1) % (480 * n) == 0)
					ends[pass][part] = q;
			}
		}
		for (k = 0; k < 4; k++)
		{
			const Quarter *a = &ends[0][k];
			const Quarter *b = &ends[1][k];

			g_test_message ("%s %.0f N, %u s: x %.4f %.4f m, vx %.4f %.4f, vy %.4f %.4f, spin %.3f %.3f", cars[i].size, cars[i].load, k + 1,
			                a->x, b->x, a->vx, b->vx, a->vy, b->vy, a->spin, b->spin);
			near (a->x, b->x, 0.05);
			near (a->y, b->y, 0.05);
			near (a->vx, b->vx, 0.04);
			near (a->vy, b->vy, 0.04);
		}
	}
}

/* From forward to backward through a standstill: the wheel is never lost, and the force
 * does not jump by more than its spring gives. */
static void
test_reversal (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	Quarter            q;
	gdouble            last = 0.0;
	guint              k;

	quarter_init (&q, tire, 4000.0);
	q.vx = 3.0;
	q.spin = 3.0 / 0.31;
	for (k = 0; k < 480 * 5; k++)
	{
		q.drive = -400.0 * MIN (1.0, k / 240.0);
		quarter_step (&q, DT);
		g_assert_cmpfloat (fabs (q.out.fx - last), <, 200.0);
		g_assert_cmpfloat (fabs (q.spin * q.out.effective_radius - q.vx), <, 0.05 + 0.08 * fabs (q.vx));
		last = q.out.fx;
	}
	g_assert_cmpfloat (q.vx, <, -5.0);
	/* all that is left of the torque is what speeds the car up */
	near (q.out.fx, -400.0 / q.out.effective_radius, 150.0);
}

/* A wheel by itself, let go from a spin on ground that moves: it takes the speed of the
 * ground and does not swing on, light or heavy. */
static void
test_wheel_alone (void)
{
	static const gdouble loads[] = { 500.0, 4000.0, 12000.0, 60000.0 };
	guint                i;
	guint                way;
	guint                k;

	for (i = 0; i < G_N_ELEMENTS (loads); i++)
		for (way = 0; way < 4; way++)
		{
			g_autoptr(LrgTire) tire = make (loads[i] > 10000.0 ? "315/80R22.5" : "205/55R16");
			const gdouble      v = way == 0 ? 0.0 : way == 1 ? 0.5 : way == 2 ? 30.0 : -10.0;
			Quarter            q;

			quarter_init (&q, tire, loads[i]);
			q.mass = 1e12;
			q.vx = v;
			q.spin = 60.0;
			for (k = 0; k < 480 * 6; k++)
				quarter_step (&q, DT);
			near (q.spin * q.out.effective_radius, v, 0.01 + 0.002 * fabs (v));
			near (q.out.fx, 0.0, 0.02 * loads[i]);
		}
}

/* All the speed of a car that brakes goes into heat, whether its wheels slide or roll. */
static void
test_heat (void)
{
	guint way;
	guint k;

	for (way = 0; way < 2; way++)
	{
		g_autoptr(LrgTire) tire = make ("205/55R16");
		Quarter            q;
		gdouble            heat = 0.0;
		gdouble            brake = 0.0;
		gdouble            before;

		quarter_init (&q, tire, 4000.0);
		q.vx = 20.0;
		q.vy = 1.0;
		q.locked = way == 0;
		q.spin = way == 0 ? 0.0 : 20.0 / 0.31;
		before = 0.5 * q.mass * (20.0 * 20.0 + 1.0) + 0.5 * q.inertia * q.spin * q.spin;
		for (k = 0; k < 480 * 6; k++)
		{
			const gdouble last = q.spin;

			q.drive = way == 1 && q.spin > 1.0 ? -500.0 : 0.0;
			quarter_step (&q, DT);
			heat += DT * q.out.heat;
			brake -= DT * q.drive * 0.5 * (last + q.spin);
		}
		before -= 0.5 * q.mass * (q.vx * q.vx + q.vy * q.vy) + 0.5 * q.inertia * q.spin * q.spin;
		g_test_message ("%s: %.0f J of %.0f, %.0f of them in the brake", way == 0 ? "slides" : "rolls", heat + brake, before, brake);
		near ((heat + brake) / before, 1.0, 0.01);
	}
}

/* ==========================================================================
 * Wear and warmth
 * ========================================================================== */

static void
test_wears (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	g_autoptr(LrgTire) plain = make ("205/55R16");
	LrgTireOutput      out;
	LrgTireOutput      other;
	LrgTireInput       in;
	LrgTireSpec        spec;
	gdouble            work = 0.0;
	gdouble            dry;
	gdouble            wet;
	gdouble            grip;
	guint              k;

	lrg_tire_get_spec (tire, &spec);
	lrg_tire_set_wears (tire, TRUE);
	g_assert_true (lrg_tire_get_wears (tire));
	lrg_tire_input_init (&in);
	in.load = 4000.0;
	in.spin = 100.0;
	/* a burnout on the spot */
	for (k = 0; k < 480 * 60; k++)
	{
		g_assert_true (lrg_tire_step (tire, &in, DT, &out));
		work += DT * (out.heat + out.roll_torque * in.spin);
	}
	near (spec.tread_depth - lrg_tire_get_tread_depth (tire), work * spec.wear_rate / (2.0 * G_PI * lrg_tire_get_radius (tire) * spec.tread_width * 0.7), 1e-6);
	g_assert_cmpfloat (lrg_tire_get_tread_depth (tire), <, 0.0079);
	/* down to nothing, and then no further */
	for (k = 0; k < 480 * 3000 && lrg_tire_get_tread_depth (tire) > 0.0; k++)
		g_assert_true (lrg_tire_step (tire, &in, 0.05, &out));
	near (lrg_tire_get_tread_depth (tire), 0.0, 0.0);
	g_assert_true (lrg_tire_step (tire, &in, DT, &out));
	/* bald: a little more in the dry, much less in the wet */
	lrg_tire_get_friction (plain, 4000.0, 0.0, &grip, NULL);
	lrg_tire_get_friction (tire, 4000.0, 0.0, &dry, NULL);
	lrg_tire_get_friction (tire, 4000.0, 1.0, &wet, NULL);
	g_assert_cmpfloat (dry, >, grip);
	g_assert_cmpfloat (dry, <, 1.2 * grip);
	g_assert_cmpfloat (wet, <, 0.7 * grip);
	/* a new one does not mind */
	lrg_tire_get_friction (plain, 4000.0, 1.0, &wet, NULL);
	near (wet, grip, 1e-12);
	/* off: the same burnout takes nothing */
	for (k = 0; k < 4800; k++)
		g_assert_true (lrg_tire_step (plain, &in, DT, &other));
	near (lrg_tire_get_tread_depth (plain), 0.008, 0.0);
	near (lrg_tire_get_temperature (plain), 20.0, 0.0);
}

static void
test_warms (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	LrgTireInput       in;
	LrgTireOutput      out;
	gdouble            cold;
	gdouble            grip;
	gdouble            cruise;
	guint              k;

	lrg_tire_get_friction (tire, 4000.0, 0.0, &grip, NULL);
	/* off: its temperature says nothing */
	g_assert_true (lrg_tire_set_temperature (tire, -40.0));
	lrg_tire_get_friction (tire, 4000.0, 0.0, &cold, NULL);
	near (cold, grip, 0.0);
	lrg_tire_set_warms (tire, TRUE);
	g_assert_true (lrg_tire_get_warms (tire));
	lrg_tire_get_friction (tire, 4000.0, 0.0, &cold, NULL);
	g_assert_cmpfloat (cold, <, 0.8 * grip);
	g_assert_true (lrg_tire_set_temperature (tire, 180.0));
	lrg_tire_get_friction (tire, 4000.0, 0.0, &cold, NULL);
	near (cold, 0.5 * grip, 1e-9);
	g_assert_true (lrg_tire_set_temperature (tire, 60.0));
	lrg_tire_get_friction (tire, 4000.0, 0.0, &cold, NULL);
	near (cold, grip, 0.0);

	/* on the motorway some tens of degrees above the air, as tires are */
	g_assert_true (lrg_tire_set_temperature (tire, 20.0));
	lrg_tire_input_init (&in);
	in.load = 4000.0;
	in.vx = 30.0;
	g_assert_true (lrg_tire_step (tire, &in, 0.0, &out));
	in.spin = 30.0 / out.effective_radius;
	for (k = 0; k < 200 * 1800; k++)
		g_assert_true (lrg_tire_step (tire, &in, 0.005, &out));
	cruise = lrg_tire_get_temperature (tire);
	g_test_message ("at 108 km/h: %.1f C, %.0f W", cruise, out.heat);
	g_assert_cmpfloat (cruise, >, 22.0);
	g_assert_cmpfloat (cruise, <, 50.0);
	/* a burnout is another matter */
	in.vx = 0.0;
	in.spin = 100.0;
	for (k = 0; k < 480 * 20; k++)
		g_assert_true (lrg_tire_step (tire, &in, DT, &out));
	g_assert_cmpfloat (lrg_tire_get_temperature (tire), >, 120.0);
	/* and it cools down to the air again, in the air too */
	in.spin = 0.0;
	in.load = 0.0;
	in.air_temperature = 5.0;
	for (k = 0; k < 20000; k++)
		g_assert_true (lrg_tire_step (tire, &in, 1.0, &out));
	near (lrg_tire_get_temperature (tire), 5.0, 1.0);
}

/* Off is exactly without: a tire that never heard of warmth and wear, and one where they
 * were on and are off again, give the same bits; so does one whose ground says numbers
 * that only they read. */
static void
test_off (void)
{
	g_autoptr(GRand)   rand = g_rand_new_with_seed (7);
	g_autoptr(LrgTire) one = make ("205/55R16");
	g_autoptr(LrgTire) two = make ("205/55R16");
	guint              k;

	lrg_tire_set_wears (two, TRUE);
	lrg_tire_set_warms (two, TRUE);
	lrg_tire_set_wears (two, FALSE);
	lrg_tire_set_warms (two, FALSE);
	g_assert_true (lrg_tire_set_temperature (two, 300.0));
	for (k = 0; k < 20000; k++)
	{
		LrgTireInput  in;
		LrgTireOutput a;
		LrgTireOutput b;

		lrg_tire_input_init (&in);
		in.load = g_rand_double_range (rand, 0.0, 8000.0);
		in.vx = g_rand_double_range (rand, -5.0, 30.0);
		in.vy = g_rand_double_range (rand, -3.0, 3.0);
		in.spin = g_rand_double_range (rand, -5.0, 100.0);
		g_assert_true (lrg_tire_step (one, &in, DT, &a));
		in.air_temperature = -30.0;
		in.ground_temperature = 70.0;
		in.ground_length = 1.0;
		g_assert_true (lrg_tire_step (two, &in, DT, &b));
		g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
	}
	near (lrg_tire_get_temperature (two), 300.0, 0.0);
	near (lrg_tire_get_tread_depth (two), 0.008, 0.0);
}

/* Pull by slip in soil beside Janosi and Hanamoto, 1 - K / (s L) (1 - exp (-s L / K)) */
static void
test_soil (void)
{
	static const gdouble slips[] = { 0.05, 0.1, 0.2, 0.4, 0.8 };
	g_autoptr(LrgTire)   tire = make ("205/55R16");
	LrgTireInput         in;
	LrgTireOutput        out;
	gdouble              worst = 0.0;
	guint                i, k;

	lrg_tire_input_init (&in);
	in.load = 4000.0;
	in.vx = 5.0;
	in.friction = 0.6;
	in.ground_give = 0.025;
	in.ground_length = 0.3;
	for (i = 0; i < G_N_ELEMENTS (slips); i++)
	{
		const gdouble by = slips[i] * in.ground_length / in.ground_give;
		const gdouble hand = 0.6 * in.load * (1.0 - (1.0 - exp (-by)) / by);

		lrg_tire_reset (tire);
		in.spin = in.vx / (1.0 - slips[i]);
		for (k = 0; k < 3; k++)
		{
			/* the radius that it rolls on is only known afterwards */
			guint n;

			for (n = 0; n < 480; n++)
				g_assert_true (lrg_tire_step (tire, &in, DT, &out));
			in.spin = in.vx / (1.0 - slips[i]) / out.effective_radius;
		}
		g_test_message ("slip %.2f: %.0f N, by hand %.0f", slips[i], out.fx, hand);
		worst = MAX (worst, fabs (out.fx - hand) / (0.6 * in.load));
	}
	g_assert_cmpfloat (worst, <, 0.1);
	/* the rubber has no say in it: a worn tire pulls as much */
	{
		const gdouble before = out.fx;

		g_assert_true (lrg_tire_set_tread_depth (tire, 0.0));
		for (k = 0; k < 480; k++)
			g_assert_true (lrg_tire_step (tire, &in, DT, &out));
		near (out.fx, before, 0.02 * before);
	}
	in.ground_give = NAN;
	g_assert_false (lrg_tire_step (tire, &in, DT, &out));
}

/* ==========================================================================
 * Against measurements
 * ========================================================================== */

#define SINGH "Singh, arXiv 2305.18422"
#define TRUCK "DOT report 68266, 11R22.5, after Fancher 1986"

/* 1 lb/in and 1 lb/deg */
#define LB   4.4482216
#define INCH 0.0254

static gdouble
cornering (LrgTire *tire,
           gdouble  load)
{
	gdouble across;

	lrg_tire_get_slip_stiffness (tire, load, NULL, &across);
	return across;
}

static void
test_published (void)
{
	g_autoptr(LrgTire) car = make ("205/55R16");
	g_autoptr(LrgTire) truck = make ("11R22.5");
	LrgTireSpec        spec;
	const gdouble      load = 4000.0;
	const gdouble      dual = 18900.0;     /* N: a legal tandem of 34000 lb on 8 tires */
	const gdouble      degree = G_PI / 180.0;
	gdouble            nominal;
	gdouble            a;
	gdouble            b;
	LrgTireOutput      out;

	/* a truck, whose numbers nothing here was fitted to */
	g_assert_true (lrg_tire_set_pressure (truck, 690.0));
	physics_check ("tire", "vertical stiffness of a truck tire", TRUCK, "N/mm", 4520.0 * LB / INCH / 1000.0, lrg_tire_get_stiffness (truck) / 1000.0, 100.0);
	physics_check ("tire", "cornering stiffness of a truck tire", TRUCK, "N/deg", 695.0 * LB, cornering (truck, dual) * degree, 400.0);
	out = slip (truck, dual, 20.0, 0.0, 0.1 * degree);
	physics_check ("tire", "aligning stiffness of a truck tire", TRUCK, "N m/deg", 1200.0 * LB * INCH, 10.0 * out.mz, 25.0);

	/* grip by load, of a tire with the sensitivity that the source has */
	lrg_tire_get_spec (car, &spec);
	near (spec.load_sensitivity, 0.14, 0.0);
	lrg_tire_get_friction (car, load, 0.0, NULL, &nominal);
	lrg_tire_get_friction (car, load / 3.0, 0.0, NULL, &a);
	lrg_tire_get_friction (car, load * 5.0 / 3.0, 0.0, NULL, &b);
	physics_check ("tire", "grip at 1/3 of the load by that at all of it", SINGH " fig. 15", "", 1.27 / 1.162, a / nominal, 0.02);
	physics_check ("tire", "grip at 5/3 of the load by that at all of it", SINGH " fig. 15", "", 1.052 / 1.162, b / nominal, 0.02);

	/* cornering stiffness by load, pressure and tread */
	nominal = cornering (car, load);
	physics_check ("tire", "cornering stiffness at 1/2 of the load", SINGH " fig. 13, 33 psi", "", 0.78, cornering (car, 0.5 * load) / nominal, 0.05);
	physics_check ("tire", "cornering stiffness at 3/2 of the load", SINGH " fig. 13, 33 psi", "", 1.08, cornering (car, 1.5 * load) / nominal, 0.05);
	physics_check ("tire", "cornering stiffness at twice the load", SINGH " fig. 13, 33 psi", "", 1.08, cornering (car, 2.0 * load) / nominal, 0.06);
	g_assert_true (lrg_tire_set_pressure (car, 220.0 * 45.0 / 33.0));
	a = cornering (car, load);
	physics_off ("tire", "cornering stiffness at 3/2 of the load, 45 psi", SINGH " fig. 12", "", 1.26, cornering (car, 1.5 * load) / a, 0.05, 0.15);
	g_assert_true (lrg_tire_set_tread_depth (car, 0.3 * 0.008));
	physics_check ("tire", "cornering stiffness with 30 % of the tread, 45 psi", SINGH " fig. 12", "", 1.41, cornering (car, load) / a, 0.05);
	g_assert_true (lrg_tire_set_pressure (car, 1.2 * 220.0));
	g_assert_true (lrg_tire_set_tread_depth (car, 0.008));
	physics_off ("tire", "cornering stiffness with 20 % more pressure", SINGH " table 3", "", 1.10, cornering (car, load) / nominal, 0.03, 0.10);
	g_assert_true (lrg_tire_set_pressure (car, 220.0));
	g_assert_true (lrg_tire_set_tread_depth (car, 0.4 * 0.008));
	lrg_tire_get_friction (car, load, 0.0, &b, NULL);
	g_assert_true (lrg_tire_set_tread_depth (car, 0.008));
	lrg_tire_get_friction (car, load, 0.0, &a, NULL);
	physics_check ("tire", "dry grip with 40 % of the tread", SINGH " table 3", "", 1.10, b / a, 0.01);
}

/* ==========================================================================
 * State and nonsense
 * ========================================================================== */

static GBytes *
save (LrgTire *tire)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (tire), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load_from (LrgTire  *tire,
           GBytes   *bytes,
           GError  **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (tire), buffer, error);
}

static void
lot (GRand        *rand,
     LrgTireInput *in)
{
	lrg_tire_input_init (in);
	in->load = g_rand_double_range (rand, -500.0, 9000.0);
	in->vx = g_rand_double_range (rand, 18.0, 22.0);
	in->vy = g_rand_double_range (rand, -2.0, 2.0);
	in->spin = g_rand_double_range (rand, 50.0, 80.0);
	in->camber = g_rand_double_range (rand, -0.1, 0.1);
	in->wetness = g_rand_double (rand);
}

static void
test_state (void)
{
	g_autoptr(GRand)   rand = g_rand_new_with_seed (99);
	g_autoptr(LrgTire) one = make ("LT265/70R17");
	g_autoptr(LrgTire) two = lrg_tire_new (NULL, NULL);
	g_autoptr(GBytes)  bytes = NULL;
	g_autoptr(GBytes)  a = NULL;
	g_autoptr(GBytes)  b = NULL;
	g_autoptr(GError)  error = NULL;
	LrgTireInput       in;
	LrgTireOutput      x;
	LrgTireOutput      y;
	guint              k;

	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (one)), ==, "tire");
	lrg_tire_set_wears (one, TRUE);
	lrg_tire_set_warms (one, TRUE);
	g_assert_true (lrg_tire_set_pressure (one, 123.0));
	for (k = 0; k < 1000; k++)
	{
		lot (rand, &in);
		g_assert_true (lrg_tire_step (one, &in, DT, &x));
	}
	bytes = save (one);
	g_assert_true (load_from (two, bytes, &error));
	g_assert_no_error (error);
	for (k = 0; k < 2000; k++)
	{
		lot (rand, &in);
		g_assert_true (lrg_tire_step (one, &in, DT, &x));
		g_assert_true (lrg_tire_step (two, &in, DT, &y));
		g_assert_cmpmem (&x, sizeof x, &y, sizeof y);
	}
	a = save (one);
	b = save (two);
	g_assert_true (g_bytes_equal (a, b));
}

static void
test_damaged (void)
{
	g_autoptr(GRand)   rand = g_rand_new_with_seed (3);
	g_autoptr(LrgTire) one = make ("205/55R16");
	g_autoptr(LrgTire) two = make ("35x12.5R17");
	g_autoptr(GBytes)  bytes = NULL;
	g_autoptr(GBytes)  before = save (two);
	LrgTireInput       in;
	LrgTireOutput      out;
	gsize              size;
	gsize              i;
	guint              refused = 0;

	lot (rand, &in);
	in.load = 4000.0;
	g_assert_true (lrg_tire_step (one, &in, DT, &out));
	bytes = save (one);
	size = g_bytes_get_size (bytes);
	for (i = 0; i < size; i++)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (bytes, 0, i);
		g_autoptr(GBytes) after = NULL;
		g_autoptr(GError) error = NULL;

		g_assert_false (load_from (two, part, &error));
		g_assert_nonnull (error);
		after = save (two);
		g_assert_true (g_bytes_equal (before, after));
	}
	for (i = 0; i < 8 * size; i++)
	{
		g_autofree guint8 *copy = g_memdup2 (g_bytes_get_data (bytes, NULL), size);
		g_autoptr(GBytes)  bad = NULL;
		g_autoptr(GBytes)  after = NULL;
		g_autoptr(GError)  error = NULL;
		g_autoptr(LrgTire) three = make ("35x12.5R17");

		copy[i / 8] ^= (guint8) (1u << (i % 8));
		bad = g_bytes_new_take (g_steal_pointer (&copy), size);
		if (!load_from (three, bad, &error))
		{
			g_assert_error (error, LRG_TIRE_ERROR, LRG_TIRE_ERROR_STATE);
			after = save (three);
			g_assert_true (g_bytes_equal (before, after));
			refused++;
			continue;
		}
		/* what was let in is a tire */
		g_assert_true (lrg_tire_step (three, &in, DT, &out));
		g_assert_true (isfinite (out.fx) && isfinite (out.fy) && isfinite (out.spin_torque) && isfinite (out.heat));
		after = save (three);
		g_assert_true (load_from (two, after, &error));
		g_assert_no_error (error);
		g_assert_true (load_from (two, before, &error));
	}
	g_assert_cmpuint (refused, >, 100);
}

static void
test_nonsense (void)
{
	static const gdouble no[] = { NAN, INFINITY, -INFINITY, 1e300, -1e300 };
	const guint          n = sizeof (LrgTireInput) / sizeof (gdouble);
	guint                i;
	guint                k;
	guint                s;

	for (i = 0; i <= n; i++)
		for (k = 0; k < G_N_ELEMENTS (no); k++)
		{
			g_autoptr(LrgTire) tire = make ("205/55R16");
			LrgTireInput       in;
			LrgTireOutput      out;
			gdouble            dt = DT;

			lrg_tire_set_wears (tire, TRUE);
			lrg_tire_set_warms (tire, TRUE);
			lrg_tire_input_init (&in);
			in.load = 4000.0;
			in.vx = 20.0;
			in.vy = 1.0;
			in.spin = 60.0;
			if (i < n)
				((gdouble *) &in)[i] = no[k];
			else
				dt = no[k];
			for (s = 0; s < 100; s++)
			{
				const gdouble *all = (const gdouble *) &out;
				guint          j;

				/* those it does not read, it does not mind; nor what is only too much */
				if (lrg_tire_step (tire, &in, dt, &out))
					g_assert_true (isfinite (no[k]) || (i >= 8 && i < n));
				for (j = 0; j < sizeof out / sizeof (gdouble); j++)
					g_assert_true (isfinite (all[j]));
			}
			/* and it goes on as if nothing had been */
			lrg_tire_input_init (&in);
			in.load = 4000.0;
			in.vx = 20.0;
			in.spin = 20.0 / 0.31;
			for (s = 0; s < 480; s++)
				g_assert_true (lrg_tire_step (tire, &in, DT, &out));
			g_assert_true (isfinite (out.fx) && fabs (out.fx) < 4000.0);
			g_assert_cmpfloat (lrg_tire_get_tread_depth (tire), >=, 0.0);
		}
	/* no time: nothing in it changes, and it says what it holds */
	{
		g_autoptr(LrgTire) tire = make ("205/55R16");
		g_autoptr(GBytes)  a = NULL;
		g_autoptr(GBytes)  b = NULL;
		LrgTireInput       in;
		LrgTireOutput      out;
		LrgTireOutput      again;

		lrg_tire_input_init (&in);
		in.load = 4000.0;
		in.vx = -0.001;
		for (s = 0; s < 100; s++)
			g_assert_true (lrg_tire_step (tire, &in, DT, &out));
		a = save (tire);
		g_assert_true (lrg_tire_step (tire, &in, 0.0, &again));
		b = save (tire);
		g_assert_true (g_bytes_equal (a, b));
		near (again.fx, out.fx, 0.1 * out.fx);
		lrg_tire_reset (tire);
		g_assert_true (lrg_tire_step (tire, &in, 0.0, &again));
		near (again.fx, 0.0, 0.0);
	}
}

/* Not a test of anything but a crawl. */
static void
test_cost (void)
{
	static const gchar *const names[] = { "rolls", "slides", "slides, wears and warms" };
	const guint               n = 300000;
	guint                     way;
	guint                     i;

	for (way = 0; way < G_N_ELEMENTS (names); way++)
	{
		g_autoptr(LrgTire) tire = make ("205/55R16");
		g_autoptr(GTimer)  timer = NULL;
		LrgTireInput       in;
		LrgTireOutput      out;

		lrg_tire_set_wears (tire, way == 2);
		lrg_tire_set_warms (tire, way == 2);
		lrg_tire_input_init (&in);
		in.load = 4000.0;
		in.vx = 20.0;
		in.vy = way == 0 ? 0.5 : 5.0;
		timer = g_timer_new ();
		for (i = 0; i < n; i++)
		{
			in.spin = 64.0 + 0.1 * (i & 15);
			(void) lrg_tire_step (tire, &in, DT, &out);
		}
		g_test_message ("%.0f ns for a step that %s", g_timer_elapsed (timer, NULL) * 1e9 / n, names[way]);
		g_assert_cmpfloat (g_timer_elapsed (timer, NULL), <, 60.0);
	}
}

/* part of its load that water bears, and the most that it holds sideways by its load */
static gdouble
wade (LrgTire *tire,
      gdouble  water,
      gdouble  speed,
      gdouble *holds,
      gdouble *drags)
{
	LrgTireInput  in;
	LrgTireOutput out;

	lrg_tire_input_init (&in);
	in.load = 4000.0;
	in.water = water;
	g_assert_true (lrg_tire_step (tire, &in, 0.0, &out));
	in.vx = speed;
	in.spin = speed / out.effective_radius;
	in.vy = -0.12 * speed;
	out = settle (tire, &in);
	if (holds != NULL)
		*holds = fabs (out.fy) / in.load;
	if (drags != NULL)
		*drags = -out.fx;
	return out.floats;
}

/* It floats from the speed of Horne on where water is deep, later with more air in it, and
 * sooner when it is bald.  A puddle that its grooves swallow is none. */
static void
test_water (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	const gdouble      floats_at = 6.35 / 3.6 * sqrt (lrg_tire_get_pressure (tire));
	gdouble            dry, wet, gone, drags, dragged, last = 0.0;
	guint              i;

	g_test_message ("floats at %.0f km/h", 3.6 * floats_at);
	near (3.6 * floats_at, 94.0, 1.0);
	g_assert_cmpfloat (wade (tire, 0.0, 30.0, &dry, NULL), ==, 0.0);
	g_assert_cmpfloat (wade (tire, 0.0015, 30.0, &wet, NULL), ==, 0.0);
	g_assert_cmpfloat (wet, ==, dry);
	near (wade (tire, 0.02, 0.5 * floats_at, &wet, NULL), 0.25, 1e-9);
	g_assert_cmpfloat (wet, <, 0.85 * dry);
	g_assert_cmpfloat (wade (tire, 0.02, 1.01 * floats_at, &gone, NULL), ==, 1.0);
	g_assert_cmpfloat (gone, <, 1e-6);
	for (i = 1; i < 12; i++)
	{
		const gdouble now = wade (tire, 0.001 * i, 24.0, NULL, NULL);

		g_assert_cmpfloat (now, >=, last);
		last = now;
	}
	/* 1/2 rho 0.7 A v2 for 1 cm: the tread is some 0.17 m wide */
	(void) wade (tire, 0.0, 20.0, NULL, &dragged);
	(void) wade (tire, 0.01, 20.0, NULL, &drags);
	g_test_message ("1 cm of water drags with %.0f N at 72 km/h", drags - dragged);
	g_assert_cmpfloat (drags - dragged, >, 100.0);
	g_assert_cmpfloat (drags - dragged, <, 300.0);

	last = wade (tire, 0.004, 24.0, NULL, NULL);
	g_assert_true (lrg_tire_set_tread_depth (tire, 0.0));
	g_assert_cmpfloat (wade (tire, 0.004, 24.0, NULL, NULL), >, 1.2 * last);
	g_assert_true (lrg_tire_set_pressure (tire, 400.0));
	g_assert_cmpfloat (wade (tire, 0.02, floats_at, NULL, NULL), <, 0.6);
}

static gdouble
hold_on (LrgTire *tire,
         gdouble  friction)
{
	LrgTireInput  in;
	LrgTireOutput out;

	lrg_tire_input_init (&in);
	in.load = 4000.0;
	in.friction = friction;
	in.vx = 8.0;
	/* a locked wheel */
	out = settle (tire, &in);
	return -out.fx / in.load;
}

/* Twice as much on ice, more on snow, less on asphalt; never less for more friction; and the
 * state has them without a byte more. */
static void
test_chains (void)
{
	g_autoptr(LrgTire) tire = make ("205/55R16");
	g_autoptr(LrgTire) other = make ("205/55R16");
	g_autoptr(GBytes)  bare = save (tire);
	g_autoptr(GBytes)  chained = NULL;
	g_autoptr(LrgStateBuffer) from = NULL;
	g_autoptr(GError)  error = NULL;
	const gdouble      ice = hold_on (tire, 0.09), snow = hold_on (tire, 0.22), road = hold_on (tire, 1.0);
	gdouble            last = 0.0;
	guint              i;

	g_assert_false (lrg_tire_get_chains (tire));
	lrg_tire_set_chains (tire, TRUE);
	g_assert_true (lrg_tire_get_chains (tire));
	near (hold_on (tire, 0.09) / ice, 2.0, 0.1);
	near (hold_on (tire, 0.22) / snow, 1.6, 0.1);
	near (hold_on (tire, 1.0) / road, 0.8, 0.05);
	for (i = 0; i <= 60; i++)
	{
		const gdouble now = hold_on (tire, 0.02 * i);

		g_assert_cmpfloat (now, >=, last - 1e-6);
		last = now;
	}
	lrg_tire_reset (tire);
	chained = save (tire);
	g_assert_cmpuint (g_bytes_get_size (chained), ==, g_bytes_get_size (bare));
	from = lrg_state_buffer_new_from_bytes (chained);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), from, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_tire_get_chains (other));
	lrg_tire_set_chains (other, FALSE);
	g_assert_false (lrg_tire_get_chains (other));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/tire/sizes", test_sizes);
	g_test_add_func ("/tire/specs", test_specs);
	g_test_add_func ("/tire/load", test_load);
	g_test_add_func ("/tire/footprint", test_footprint);
	g_test_add_func ("/tire/curve", test_curve);
	g_test_add_func ("/tire/aligning", test_aligning);
	g_test_add_func ("/tire/load-sensitivity", test_load_sensitivity);
	g_test_add_func ("/tire/pressure", test_pressure);
	g_test_add_func ("/tire/ellipse", test_ellipse);
	g_test_add_func ("/tire/sliding-direction", test_sliding_direction);
	g_test_add_func ("/tire/hill", test_hill);
	g_test_add_func ("/tire/rest", test_rest);
	g_test_add_func ("/tire/fine", test_fine);
	g_test_add_func ("/tire/reversal", test_reversal);
	g_test_add_func ("/tire/wheel-alone", test_wheel_alone);
	g_test_add_func ("/tire/heat", test_heat);
	g_test_add_func ("/tire/wears", test_wears);
	g_test_add_func ("/tire/warms", test_warms);
	g_test_add_func ("/tire/off", test_off);
	g_test_add_func ("/tire/published", test_published);
	g_test_add_func ("/tire/state", test_state);
	g_test_add_func ("/tire/damaged", test_damaged);
	g_test_add_func ("/tire/nonsense", test_nonsense);
	g_test_add_func ("/tire/cost", test_cost);
	g_test_add_func ("/tire/soil", test_soil);
	g_test_add_func ("/tire/water", test_water);
	g_test_add_func ("/tire/chains", test_chains);
	return g_test_run ();
}
