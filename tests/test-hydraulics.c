/* test-hydraulics.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHydraulics: by hand, by its books, against small steps, and against another way to
 * find the same pressures.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define DT  (1.0 / 60.0)
#define BAR 1e5
#define near(a, b, off) g_assert_cmpfloat_with_epsilon ((a), (b), (off))

/* ==========================================================================
 * Parts
 * ========================================================================== */

static guint
add_tank (LrgHydraulics *oil,
          gdouble        area,
          gdouble        volume)
{
	g_autoptr(GError) error = NULL;
	LrgHydraulicTank  tank;
	guint             id;

	memset (&tank, 0, sizeof tank);
	tank.area = area;
	tank.oil = volume;
	id = lrg_hydraulics_add_tank (oil, &tank, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static guint
add_line (LrgHydraulics *oil,
          gdouble        volume,
          gdouble        pressure)
{
	g_autoptr(GError) error = NULL;
	LrgHydraulicLine  line;
	guint             id;

	memset (&line, 0, sizeof line);
	line.volume = volume;
	line.pressure = pressure;
	id = lrg_hydraulics_add_line (oil, &line, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static guint
add_valve (LrgHydraulics         *oil,
           LrgHydraulicValveKind  kind,
           guint                  from,
           guint                  to,
           gdouble                area,
           gdouble                opens)
{
	g_autoptr(GError) error = NULL;
	LrgHydraulicValve valve;
	guint             id;

	memset (&valve, 0, sizeof valve);
	valve.kind = kind;
	valve.from = from;
	valve.to = to;
	valve.area = area;
	valve.opens = opens;
	id = lrg_hydraulics_add_valve (oil, &valve, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static guint
add_pump (LrgHydraulics *oil,
          guint          from,
          guint          to,
          gdouble        displacement,
          gdouble        speed)
{
	g_autoptr(GError)   error = NULL;
	LrgHydraulicMachine pump;
	guint               id;

	memset (&pump, 0, sizeof pump);
	pump.from = from;
	pump.to = to;
	pump.displacement = displacement;
	id = lrg_hydraulics_add_machine (oil, &pump, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	g_assert_true (lrg_hydraulics_set_speed (oil, id, speed));
	return id;
}

static guint
add_spool (LrgHydraulics *oil,
           guint          pump,
           guint          tank,
           guint          a,
           guint          b,
           gdouble        area,
           gboolean       check)
{
	g_autoptr(GError) error = NULL;
	LrgHydraulicSpool spool;
	guint             id;

	memset (&spool, 0, sizeof spool);
	spool.pump = pump;
	spool.tank = tank;
	spool.a = a;
	spool.b = b;
	spool.area = area;
	spool.check = check;
	id = lrg_hydraulics_add_spool (oil, &spool, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static guint
add_cylinder (LrgHydraulics *oil,
              guint          a,
              guint          b,
              gdouble        bore,
              gdouble        rod,
              gdouble        stroke,
              gdouble        length)
{
	g_autoptr(GError)    error = NULL;
	LrgHydraulicCylinder cylinder;
	guint                id;

	memset (&cylinder, 0, sizeof cylinder);
	cylinder.a = a;
	cylinder.b = b;
	cylinder.bore = bore;
	cylinder.rod = rod;
	cylinder.stroke = stroke;
	cylinder.length = length;
	id = lrg_hydraulics_add_cylinder (oil, &cylinder, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static LrgHydraulicReading
read_part (LrgHydraulics *oil,
           guint          id)
{
	LrgHydraulicReading now;

	g_assert_true (lrg_hydraulics_read (oil, id, &now));
	return now;
}

static void
check_books (LrgHydraulics *oil)
{
	gdouble missing;
	gdouble energy;

	if (!lrg_hydraulics_check (oil, &missing, &energy))
	{
		LrgHydraulicsLedger all;

		lrg_hydraulics_get_ledger (oil, &all);
		g_error ("missing %g m3 of %g and %g J (given %g used %g stored %g heat %g spilled %g)", missing, all.added, energy, all.given, all.used,
		         all.stored, all.heat, all.spilled);
	}
}

/* What hangs on a cylinder, as a body does on a joint. */
typedef struct
{
	guint   id;
	gdouble mass;
	gdouble load;             /* N from outside, that make it longer */
	gdouble length;
	gdouble speed;
} Load;

/* One step of a circuit and of all that hangs on it, as the documentation says it. */
static void
move_well (LrgHydraulics *oil,
           Load          *loads,
           guint          n,
           gdouble        seconds,
           guint          tries)
{
	gdouble speeds[4];
	guint   i;
	guint   k;

	g_assert_cmpuint (n, <=, G_N_ELEMENTS (speeds));
	for (i = 0; i < n; i++)
	{
		speeds[i] = loads[i].speed;
		g_assert_true (lrg_hydraulics_set_cylinder (oil, loads[i].id, loads[i].length, speeds[i]));
	}
	for (k = 0; k < tries; k++)
	{
		g_assert_true (lrg_hydraulics_try (oil, seconds));
		for (i = 0; i < n; i++)
		{
			const Load               *load = &loads[i];
			const LrgHydraulicReading now = read_part (oil, load->id);

			/* m (v - v0) / t = F + F' (v - v1) + what is on it */
			speeds[i] = (load->mass * load->speed + seconds * (now.force - now.by_speed * speeds[i] + load->load)) / (load->mass - seconds * now.by_speed);
			g_assert_true (lrg_hydraulics_set_cylinder (oil, load->id, load->length, speeds[i]));
		}
	}
	for (i = 0; i < n; i++)
	{
		loads[i].speed = speeds[i];
		loads[i].length += seconds * speeds[i];
	}
	g_assert_true (lrg_hydraulics_step (oil, seconds));
}

static void
move (LrgHydraulics *oil,
      Load          *loads,
      guint          n,
      gdouble        seconds)
{
	move_well (oil, loads, n, seconds, 1);
}

static void
run (LrgHydraulics *oil,
     gdouble        seconds,
     guint          steps)
{
	guint i;

	for (i = 0; i < steps; i++)
		g_assert_true (lrg_hydraulics_step (oil, seconds / steps));
}

/* ==========================================================================
 * By hand
 * ========================================================================== */

static void
test_oil (void)
{
	LrgHydraulicOil kind;

	g_assert_true (lrg_hydraulic_oil_init (&kind, LRG_HYDRAULIC_OIL_DOT_4));
	g_assert_cmpfloat (kind.density, >, 1000.0);
	g_assert_true (lrg_hydraulic_oil_init (&kind, LRG_HYDRAULIC_OIL_ISO_32));
	near (lrg_hydraulic_oil_get_viscosity (&kind, 100.0), kind.viscosity_100, 1e-12);
	g_assert_true (lrg_hydraulic_oil_init (&kind, LRG_HYDRAULIC_OIL_ISO_46));
	near (lrg_hydraulic_oil_get_viscosity (&kind, 40.0), 46e-6, 1e-15);
	near (lrg_hydraulic_oil_get_viscosity (&kind, 100.0), 6.8e-6, 1e-12);
	/* by the law of Walther with a pocket calculator: B = 3.592 for log10 */
	{
		const gdouble a = log10 (log10 (46.7));
		const gdouble b = (a - log10 (log10 (7.5))) / (log10 (373.15) - log10 (313.15));
		const gdouble v = pow (10.0, pow (10.0, a - b * (log10 (273.15) - log10 (313.15)))) - 0.7;

		physics_check ("hydraulics", "ISO VG 46 at 0 C", "ASTM D341", "mm2/s", v, 1e6 * lrg_hydraulic_oil_get_viscosity (&kind, 0.0), 1e-6 * v);
	}
	g_assert_cmpfloat (lrg_hydraulic_oil_get_viscosity (&kind, -100.0), ==, 0.0);
	g_assert_cmpfloat (lrg_hydraulic_oil_get_viscosity (&kind, NAN), ==, 0.0);
	g_assert_false (lrg_hydraulic_oil_init (&kind, (LrgHydraulicOilKind) 9));
	g_assert_cmpfloat (lrg_hydraulic_oil_get_viscosity (&kind, 40.0), ==, 0.0);
	g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_HYDRAULIC_OIL_KIND));
	g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_HYDRAULIC_VALVE_KIND));
	g_assert_nonnull (g_enum_get_value (g_type_class_ref (LRG_TYPE_HYDRAULIC_OIL_KIND), LRG_HYDRAULIC_OIL_DOT_4));
	g_assert_nonnull (g_enum_get_value (g_type_class_ref (LRG_TYPE_HYDRAULIC_VALVE_KIND), LRG_HYDRAULIC_VALVE_RELIEF));
}

static void
test_area (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              a = add_line (oil, 1e-3, 100.0 * BAR);
	const guint              b = add_line (oil, 1e-3, 20.0 * BAR);
	const guint              id = add_cylinder (oil, a, b, 0.1, 0.06, 1.0, 0.4);
	LrgHydraulicReading      now;

	g_assert_true (lrg_hydraulics_step (oil, DT));
	now = read_part (oil, id);
	/* 100 bar on 78.54 cm2 less 20 bar on 50.27 cm2 */
	physics_check ("hydraulics", "a cylinder of 100 mm with a rod of 60 mm at 100 and 20 bar", "pressure by area", "N", 68486.7, now.force, 1.0);
	near (now.pressure, 100.0 * BAR, 1.0);
	near (now.length, 0.4, 1e-12);
	g_assert_cmpfloat (now.watts, ==, 0.0);
	/* shorter by 1 mm: K A / V harder on both sides */
	g_assert_true (lrg_hydraulics_set_cylinder (oil, id, 0.399, 0.0));
	g_assert_true (lrg_hydraulics_step (oil, DT));
	now = read_part (oil, id);
	near (read_part (oil, a).pressure, 100.0 * BAR + 1.6e9 * log ((1e-3 + 7.85398e-3 * 0.42) / (1e-3 + 7.85398e-3 * 0.419)), 20.0);
	/* K A^2 / V of both */
	near (now.by_length, -1.6e9 * (6.1685e-5 / 4.2908e-3 + 2.5266e-5 / 4.1215e-3), 5e5);
	near (now.by_speed, now.by_length * DT, 1e-6 * fabs (now.by_speed));
	check_books (oil);
}

static void
test_speed (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              tank = add_tank (oil, 0.3, 0.2);
	const guint              p = add_line (oil, 2e-3, 0.0);
	const guint              a = add_line (oil, 1e-3, 0.0);
	const guint              b = add_line (oil, 1e-3, 0.0);
	/* 60 l/min */
	const guint              pump = add_pump (oil, tank, p, 1e-5, 100.0);
	const guint              lever = add_spool (oil, p, tank, a, b, 5e-5, TRUE);
	Load                     load;
	LrgHydraulicReading      now;
	guint                    i;

	(void) add_valve (oil, LRG_HYDRAULIC_VALVE_RELIEF, p, tank, 5e-5, 250.0 * BAR);
	memset (&load, 0, sizeof load);
	load.id = add_cylinder (oil, a, b, 0.1, 0.06, 1.5, 0.1);
	load.mass = 1000.0;
	load.load = -1000.0 * 9.81;
	load.length = 0.1;
	g_assert_true (lrg_hydraulics_set_opening (oil, lever, 1.0));
	for (i = 0; i < 300; i++)
		move (oil, &load, 1, DT);
	/* 1 l/s by 78.54 cm2; the oil is pressed together by a thousandth on the way */
	physics_check ("hydraulics", "speed of a cylinder of 100 mm at 60 l/min", "flow by area", "m/s", 0.12732, load.speed, 2e-4);
	now = read_part (oil, load.id);
	near (now.force, 9810.0, 1.0);
	near (now.watts, 9810.0 * load.speed, 2.0);
	near (read_part (oil, lever).flow, 1e-3, 1e-6);
	/* what the rod's side gives back goes through the lever and pushes against it:
	 * Q = Cd A sqrt (2 p / rho) */
	near (read_part (oil, b).pressure - read_part (oil, tank).pressure,
	      0.5 * 870.0 * pow (load.speed * 5.0265e-3 / (0.611 * 5e-5), 2.0), 2000.0);
	/* the pump takes its flow by its pressure */
	now = read_part (oil, pump);
	near (now.force, 1e-5 * read_part (oil, p).pressure, 1e-2 * now.force);
	near (now.watts, now.force * 100.0, 1e-9);
	/* the other way it is faster: there is less area */
	g_assert_true (lrg_hydraulics_set_opening (oil, lever, -1.0));
	load.load = 0.0;
	for (i = 0; i < 120; i++)
		move (oil, &load, 1, DT);
	near (load.speed, -1e-3 / 5.0265e-3, 1e-3);
	check_books (oil);
}

static void
test_relief (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              tank = add_tank (oil, 0.3, 0.2);
	const guint              p = add_line (oil, 2e-3, 0.0);
	const guint              pump = add_pump (oil, tank, p, 1e-5, 100.0);
	const guint              relief = add_valve (oil, LRG_HYDRAULIC_VALVE_RELIEF, p, tank, 5e-5, 250.0 * BAR);
	LrgHydraulicReading      now;

	g_assert_true (lrg_hydraulics_step (oil, 0.001));
	/* 1 ml more in 2 l: 1.6 GPa by 0.0005 */
	near (read_part (oil, p).pressure, 1.6e9 * log1p (0.0005), 100.0);
	g_assert_cmpfloat (read_part (oil, relief).flow, ==, 0.0);
	run (oil, 1.0, 60);
	now = read_part (oil, relief);
	near (now.flow, 1e-3, 1e-9);
	g_assert_cmpfloat (now.pressure, >, 250.0 * BAR);
	g_assert_cmpfloat (now.pressure, <, 275.0 * BAR);
	/* all of the pump's power is warmth now */
	near (now.heat, read_part (oil, pump).watts, 0.01 * now.heat);
	/* tight: Q = Cd A x^2 (3 - 2 x) sqrt (2 p / rho), x = (p - 250 bar) / 25 bar */
	{
		const gdouble way = (now.pressure - 250.0 * BAR) / (25.0 * BAR);

		near (0.611 * 5e-5 * way * way * (3.0 - 2.0 * way) * sqrt (2.0 * now.pressure / 870.0), 1e-3, 1e-8);
	}
	check_books (oil);
}

static void
test_pump (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              tank = add_tank (oil, 0.3, 0.2);
	const guint              p = add_line (oil, 2e-3, 0.0);
	LrgHydraulicMachine      machine;
	LrgHydraulicReading      now;
	guint                    pump;
	guint                    hole;

	memset (&machine, 0, sizeof machine);
	machine.from = tank;
	machine.to = p;
	machine.displacement = 2e-5;
	machine.efficiency = 0.9;
	machine.cut_off = 300.0 * BAR;
	machine.most = 400.0;
	machine.leak = 2e-13;
	pump = lrg_hydraulics_add_machine (oil, &machine, NULL);
	g_assert_cmpuint (pump, !=, 0);
	g_assert_true (lrg_hydraulics_set_speed (oil, pump, 150.0));
	hole = add_valve (oil, LRG_HYDRAULIC_VALVE_ORIFICE, p, tank, 0.0, 0.0);
	run (oil, 1.0, 60);
	/* nothing goes out: it gives what slips back through it, and has its pressure */
	now = read_part (oil, pump);
	near (now.flow, 0.0, 1e-12);
	g_assert_cmpfloat (-now.pressure, >, 285.0 * BAR);
	g_assert_cmpfloat (-now.pressure, <, 300.0 * BAR);
	g_assert_cmpfloat (now.force, <, 400.0);
	g_assert_cmpfloat (read_part (oil, hole).flow, ==, 0.0);

	/* through a hole it gives as much as its torque lets it */
	{
		g_autoptr(LrgHydraulics) other = lrg_hydraulics_new ();
		const guint              there = add_tank (other, 0.3, 0.2);
		const guint              line = add_line (other, 2e-3, 0.0);

		machine.from = there;
		machine.to = line;
		machine.leak = 0.0;
		pump = lrg_hydraulics_add_machine (other, &machine, NULL);
		g_assert_true (lrg_hydraulics_set_speed (other, pump, 150.0));
		(void) add_valve (other, LRG_HYDRAULIC_VALVE_ORIFICE, line, there, 2e-5, 0.0);
		run (other, 1.0, 60);
		now = read_part (other, pump);
		near (now.force, 400.0, 4.0);
		g_assert_cmpfloat (now.flow, <, 0.0029);
		/* 60 kW less a tenth are in the oil */
		near (-now.pressure * now.flow, 0.9 * 400.0 * 150.0, 600.0);
		near (now.heat, 0.1 * now.watts, 1.0);
		/* half of its displacement: half of its flow */
		g_assert_true (lrg_hydraulics_set_opening (other, pump, 0.2));
		run (other, 1.0, 60);
		near (read_part (other, pump).flow, 0.2 * 0.003, 1e-9);
		/* it stands */
		g_assert_true (lrg_hydraulics_set_speed (other, pump, 0.0));
		run (other, 5.0, 60);
		g_assert_cmpfloat (read_part (other, pump).flow, ==, 0.0);
		near (read_part (other, line).pressure, read_part (other, there).pressure, 50.0);
		check_books (other);
	}
	check_books (oil);
}

static void
test_empty (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              tank = add_tank (oil, 0.1, 0.002);
	const guint              other = add_tank (oil, 0.1, 0.0);
	const guint              p = add_line (oil, 1e-4, 0.0);
	const guint              pump = add_pump (oil, tank, p, 1e-5, 100.0);
	LrgHydraulicsLedger      all;

	(void) add_valve (oil, LRG_HYDRAULIC_VALVE_CHECK, p, other, 5e-5, 0.0);
	/* 1 l/s out of 2 l */
	run (oil, 5.0, 300);
	g_assert_cmpfloat (read_part (oil, pump).flow, >=, 0.0);
	g_assert_cmpfloat (read_part (oil, pump).flow, <, 1e-6);
	g_assert_cmpfloat (read_part (oil, tank).oil, >=, 0.0);
	g_assert_cmpfloat (read_part (oil, tank).oil, <, 1e-5);
	near (read_part (oil, other).oil, 0.002, 1e-5);
	lrg_hydraulics_get_ledger (oil, &all);
	near (all.oil, 0.0021, 1e-12);
	/* some more */
	near (lrg_hydraulics_add_oil (oil, tank, 0.001), 0.001, 1e-15);
	run (oil, 5.0, 300);
	near (read_part (oil, other).oil, 0.003, 1e-5);
	/* more than there is cannot be taken */
	g_assert_cmpfloat (lrg_hydraulics_add_oil (oil, other, -1.0), >, -0.0031);
	near (read_part (oil, other).oil, 0.0, 1e-15);
	run (oil, 1.0, 60);
	check_books (oil);
}

/* A load that hangs on a closed lever. */
static void
test_hold (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              tank = add_tank (oil, 0.3, 0.2);
	const guint              p = add_line (oil, 2e-3, 0.0);
	const guint              a = add_line (oil, 1e-3, 0.0);
	const guint              b = add_line (oil, 1e-3, 0.0);
	const guint              lever = add_spool (oil, p, tank, a, b, 5e-5, TRUE);
	Load                     load;
	gdouble                  before;
	guint                    i;

	memset (&load, 0, sizeof load);
	load.id = add_cylinder (oil, a, b, 0.12, 0.08, 1.2, 0.8);
	load.mass = 5000.0;
	load.load = -5000.0 * 9.81;
	load.length = 0.8;
	for (i = 0; i < 600; i++)
		move (oil, &load, 1, DT);
	before = load.length;
	/* it gave way by what its oil does, and that is all */
	g_assert_cmpfloat (before, <, 0.8);
	g_assert_cmpfloat (before, >, 0.795);
	near (load.speed, 0.0, 1e-6);
	for (i = 0; i < 3600; i++)
		move (oil, &load, 1, DT);
	near (load.length, before, 1e-9);
	near (read_part (oil, load.id).force, 49050.0, 0.1);

	/* worn: the oil of `a` at its pressure slips by, 5e-12 m3/s for each Pa */
	g_assert_true (lrg_hydraulics_set_wear (oil, lever, 5e-12));
	for (i = 0; i < 600; i++)
		move (oil, &load, 1, DT);
	{
		/* `b` is torn, as nothing fills it, and pulls with 98 % of an atmosphere on the
		 * area around the rod: the oil of `a` has that much less to bear */
		const gdouble pressure = (49050.0 - 0.98 * 101325.0 * G_PI / 4.0 * (0.0144 - 0.0064)) / (G_PI / 4.0 * 0.0144);
		const gdouble speed = 5e-12 * pressure / (G_PI / 4.0 * 0.0144);

		physics_check ("hydraulics", "5 t on a worn lever, 5e-12 m3/s Pa", "flow by pressure and area", "mm/s", -1000.0 * speed, 1000.0 * load.speed, 5.0 * speed);
	}
	/* a piston that is not tight does not let it sink: oil has no room on the smaller
	 * side.  It holds at more pressure, on the area of the rod */
	g_assert_true (lrg_hydraulics_set_wear (oil, lever, 0.0));
	g_assert_true (lrg_hydraulics_set_wear (oil, load.id, 1e-10));
	(void) lrg_hydraulics_add_oil (oil, b, 0.0005);
	for (i = 0; i < 3600; i++)
		move (oil, &load, 1, DT);
	before = load.length;
	for (i = 0; i < 600; i++)
		move (oil, &load, 1, DT);
	near (load.length, before, 1e-5);
	near (read_part (oil, a).pressure, 49050.0 / (G_PI / 4.0 * 0.0064), 1e5);
	check_books (oil);
}

/* Two loads on one pump: the light one goes first. */
static void
test_share (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              tank = add_tank (oil, 0.3, 0.2);
	const guint              p = add_line (oil, 2e-3, 0.0);
	Load                     loads[2];
	guint                    levers[2];
	guint                    i;

	(void) add_pump (oil, tank, p, 1e-5, 100.0);
	(void) add_valve (oil, LRG_HYDRAULIC_VALVE_RELIEF, p, tank, 5e-5, 250.0 * BAR);
	memset (loads, 0, sizeof loads);
	for (i = 0; i < 2; i++)
	{
		const guint a = add_line (oil, 1e-3, 0.0);
		const guint b = add_line (oil, 1e-3, 0.0);
		const guint lever = add_spool (oil, p, tank, a, b, 1e-4, TRUE);

		loads[i].id = add_cylinder (oil, a, b, 0.1, 0.06, 0.5, 0.05);
		loads[i].mass = i == 0 ? 4000.0 : 1000.0;
		loads[i].load = -9.81 * loads[i].mass;
		loads[i].length = 0.05;
		levers[i] = lever;
	}
	/* they hang, and then both levers are pulled */
	for (i = 0; i < 120; i++)
		move (oil, loads, 2, DT);
	for (i = 0; i < 2; i++)
		g_assert_true (lrg_hydraulics_set_opening (oil, levers[i], 1.0));
	for (i = 0; i < 90; i++)
		move (oil, loads, 2, DT);
	/* 1.5 s of 12.7 cm/s: all of it for the light one, the heavy one has not moved */
	g_assert_cmpfloat (loads[1].length, >, 0.20);
	g_assert_cmpfloat (fabs (loads[0].speed), <, 1e-3);
	near (loads[0].length, 0.05, 0.005);
	/* what they take is what the pump gives */
	near ((loads[0].speed + loads[1].speed) * G_PI / 4.0 * 0.01, 1e-3, 2e-5);
	/* and at its end the heavy one goes */
	for (i = 0; i < 400; i++)
		move (oil, loads, 2, DT);
	near (loads[1].length, 0.5, 0.005);
	g_assert_cmpfloat (loads[0].length, >, 0.3);
	check_books (oil);
}

/* A lever with a load check, and one without, on a pump that stands. */
static void
test_load_check (void)
{
	guint k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
		const guint              tank = add_tank (oil, 0.3, 0.2);
		const guint              p = add_line (oil, 2e-3, 0.0);
		const guint              a = add_line (oil, 1e-3, 0.0);
		const guint              lever = add_spool (oil, p, tank, a, 0, 5e-5, k == 0);
		Load                     load;
		guint                    i;

		(void) add_valve (oil, LRG_HYDRAULIC_VALVE_ORIFICE, p, tank, 5e-5, 0.0);
		memset (&load, 0, sizeof load);
		load.id = add_cylinder (oil, a, 0, 0.1, 0.0, 1.0, 0.8);
		load.mass = 1000.0;
		load.load = -9810.0;
		load.length = 0.8;
		g_assert_true (lrg_hydraulics_set_opening (oil, lever, 1.0));
		for (i = 0; i < 60; i++)
			move (oil, &load, 1, DT);
		if (k == 0)
			near (load.length, 0.8, 0.002);
		else
			g_assert_cmpfloat (load.length, <, 0.7);
		check_books (oil);
	}
}

static void
test_check (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              a = add_line (oil, 1e-3, 100.0 * BAR);
	const guint              b = add_line (oil, 1e-3, 0.0);
	const guint              c = add_line (oil, 1e-3, 0.0);
	const guint              valve = add_valve (oil, LRG_HYDRAULIC_VALVE_CHECK, b, a, 1e-5, 0.0);
	const guint              strong = add_valve (oil, LRG_HYDRAULIC_VALVE_CHECK, a, c, 1e-5, 30.0 * BAR);

	run (oil, 2.0, 120);
	/* nothing goes back through the first; the second ends 30 bar below */
	g_assert_cmpfloat (read_part (oil, valve).flow, ==, 0.0);
	near (read_part (oil, b).pressure, 0.0, 1.0);
	near (read_part (oil, a).pressure - read_part (oil, c).pressure, 30.0 * BAR, 0.1 * BAR);
	g_assert_cmpfloat (read_part (oil, strong).flow, >=, 0.0);
	/* closed by hand: it is a hole of nothing */
	g_assert_true (lrg_hydraulics_set_opening (oil, valve, 0.0));
	(void) lrg_hydraulics_add_oil (oil, b, 2e-5);
	run (oil, 1.0, 60);
	g_assert_cmpfloat (read_part (oil, b).pressure, >, 200.0 * BAR);
	g_assert_true (lrg_hydraulics_set_opening (oil, valve, 1.0));
	run (oil, 1.0, 60);
	g_assert_cmpfloat (read_part (oil, b).pressure, <, read_part (oil, a).pressure + 1.0 * BAR);
	check_books (oil);
}

static void
test_motor (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              tank = add_tank (oil, 0.3, 0.2);
	const guint              p = add_line (oil, 2e-3, 0.0);
	const guint              a = add_line (oil, 1e-3, 0.0);
	const guint              b = add_line (oil, 1e-3, 0.0);
	const guint              lever = add_spool (oil, p, tank, a, b, 1e-4, TRUE);
	LrgHydraulicMachine      machine;
	LrgHydraulicReading      now;
	guint                    motor;
	gdouble                  speed = 0.0;
	guint                    i;

	(void) add_pump (oil, tank, p, 1e-5, 100.0);
	(void) add_valve (oil, LRG_HYDRAULIC_VALVE_RELIEF, p, tank, 5e-5, 250.0 * BAR);
	/* a hole where a swing has its port reliefs */
	(void) add_valve (oil, LRG_HYDRAULIC_VALVE_RELIEF, a, b, 1e-4, 200.0 * BAR);
	(void) add_valve (oil, LRG_HYDRAULIC_VALVE_RELIEF, b, a, 1e-4, 200.0 * BAR);
	memset (&machine, 0, sizeof machine);
	machine.motor = TRUE;
	machine.from = a;
	machine.to = b;
	machine.displacement = 2e-5;
	machine.efficiency = 0.9;
	motor = lrg_hydraulics_add_machine (oil, &machine, NULL);
	g_assert_cmpuint (motor, !=, 0);
	g_assert_true (lrg_hydraulics_set_opening (oil, lever, 1.0));
	/* it turns 2 kg m2 against 100 N m */
	for (i = 0; i < 1200; i++)
	{
		g_assert_true (lrg_hydraulics_set_speed (oil, motor, speed));
		g_assert_true (lrg_hydraulics_try (oil, DT));
		now = read_part (oil, motor);
		speed += DT * (now.force - 100.0) / (2.0 - DT * now.by_speed);
		g_assert_true (lrg_hydraulics_set_speed (oil, motor, speed));
		g_assert_true (lrg_hydraulics_step (oil, DT));
	}
	/* 1 l/s by 20 cm3 for each rad */
	physics_check ("hydraulics", "speed of a motor of 20 cm3/rad at 60 l/min", "flow by displacement", "rad/s", 50.0, speed, 0.01);
	now = read_part (oil, motor);
	near (now.force, 100.0, 1e-3);
	physics_check ("hydraulics", "pressure for 100 N m of it at 90 %", "torque by displacement", "bar", 100.0 / (2e-5 * 0.9) / BAR, now.pressure / BAR, 0.5);
	near (now.watts, 5000.0, 2.0);
	/* the lever is let go: it stops at its reliefs, and then stands */
	g_assert_true (lrg_hydraulics_set_opening (oil, lever, 0.0));
	for (i = 0; i < 300; i++)
	{
		g_assert_true (lrg_hydraulics_set_speed (oil, motor, speed));
		g_assert_true (lrg_hydraulics_try (oil, DT));
		now = read_part (oil, motor);
		speed += DT * now.force / (2.0 - DT * now.by_speed);
		g_assert_true (lrg_hydraulics_set_speed (oil, motor, speed));
		g_assert_true (lrg_hydraulics_step (oil, DT));
		g_assert_cmpfloat (fabs (read_part (oil, motor).pressure), <, 260.0 * BAR);
	}
	near (speed, 0.0, 0.05);
	check_books (oil);
}

static void
test_accumulator (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	LrgHydraulicAccumulator  bladder;
	guint                    id;
	LrgHydraulicsLedger      all;

	memset (&bladder, 0, sizeof bladder);
	bladder.volume = 1e-4;
	bladder.gas = 0.01;
	bladder.precharge = 100.0 * BAR;
	id = lrg_hydraulics_add_accumulator (oil, &bladder, NULL);
	g_assert_cmpuint (id, !=, 0);
	/* 5 l of oil in 10 l of gas at 101 bar: 202 bar, and the oil itself gives way */
	near (lrg_hydraulics_add_oil (oil, id, 0.005), 0.005, 1e-15);
	{
		const gdouble p = read_part (oil, id).pressure;
		const gdouble left = 0.0101 - 0.0051 * exp (-p / 1.6e9);

		physics_check ("hydraulics", "10 l of gas at 100 bar with 5 l of oil in it", "Boyle", "bar", (100.0 * BAR + 101325.0) * 0.01 / left / BAR,
		               (p + 101325.0) / BAR, 1e-6);
	}
	/* a hole empties it down to its gas */
	g_assert_true (lrg_hydraulics_set_leak (oil, id, 1e-5));
	run (oil, 120.0, 2400);
	near (read_part (oil, id).oil, 0.0, 1.1e-4);
	lrg_hydraulics_get_ledger (oil, &all);
	near (all.leaked, 0.005, 1e-5);
	near (all.leaked_mass, all.leaked * 870.0, 1e-12);
	near (read_part (oil, id).leaked, all.leaked_mass, 1e-9);
	/* what a gas gives at one temperature: p V ln (V2 / V1), less what the air takes */
	near (all.spilled, -all.stored - all.heat, 1e-3);
	check_books (oil);
}

/* ==========================================================================
 * Faults
 * ========================================================================== */

static void
test_leak (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              tank = add_tank (oil, 0.1, 0.1);
	const guint              other = add_tank (oil, 0.3, 10.0);
	const guint              line = add_line (oil, 1e-3, 150.0 * BAR);
	const guint              pump = add_pump (oil, other, line, 1e-5, 200.0);
	const gdouble            hole = 1e-4;
	LrgHydraulicsLedger      all;

	g_assert_true (lrg_hydraulics_set_speed (oil, pump, 0.0));
	/* Torricelli with a sharp edge: the root of the level falls evenly, by
	 * Cd a / A sqrt (g / 2) for each second */
	g_assert_true (lrg_hydraulics_set_leak (oil, tank, hole));
	run (oil, 100.0, 6000);
	{
		const gdouble root = sqrt (1.0) - 0.611 * hole / 0.1 * sqrt (9.80665 / 2.0) * 100.0;

		physics_check ("hydraulics", "level of a tank after 100 s of leaking", "Torricelli", "m", root * root, read_part (oil, tank).oil / 0.1, 2e-4);
	}
	/* a burst hose at what the pump gives */
	g_assert_true (lrg_hydraulics_set_speed (oil, pump, 200.0));
	g_assert_true (lrg_hydraulics_set_leak (oil, line, 2e-5));
	(void) lrg_hydraulics_add_oil (oil, other, 10.0);
	run (oil, 1.0, 60);
	{
		const LrgHydraulicReading now = read_part (oil, line);

		near (now.flow, 2e-3, 1e-9);
		physics_check ("hydraulics", "pressure at a hole of 20 mm2 that 120 l/min leave by", "orifice", "bar",
		               0.5 * 870.0 * pow (2e-3 / (0.611 * 2e-5), 2.0) / BAR, now.pressure / BAR, 0.01);
		g_assert_cmpfloat (now.leaked, >, 1.7);
	}
	lrg_hydraulics_get_ledger (oil, &all);
	near (all.leaked_mass, read_part (oil, tank).leaked + read_part (oil, line).leaked, 1e-9);
	near (all.added, all.oil + all.leaked, 1e-10);
	g_assert_cmpfloat (all.spilled, >, 0.0);
	g_assert_true (lrg_hydraulics_set_speed (oil, pump, 0.0));
	g_assert_true (lrg_hydraulics_set_leak (oil, line, 0.0));
	check_books (oil);
}

/* A brake: a pedal, a line that gives way a little, with and without air. */
static guint
build_brake (LrgHydraulics *oil,
             guint         *line)
{
	LrgHydraulicOil    fluid;
	LrgHydraulicMaster pedal;
	LrgHydraulicLine   pipe;
	const guint        tank_first = 1;
	guint              id;

	g_assert_true (lrg_hydraulic_oil_init (&fluid, LRG_HYDRAULIC_OIL_DOT_4));
	g_assert_true (lrg_hydraulics_set_oil (oil, &fluid));
	g_assert_cmpuint (add_tank (oil, 2e-3, 2e-4), ==, tank_first);
	memset (&pipe, 0, sizeof pipe);
	pipe.volume = 5e-5;
	pipe.give = 2e-13;        /* 2 cm3 at 100 bar */
	*line = lrg_hydraulics_add_line (oil, &pipe, NULL);
	g_assert_cmpuint (*line, !=, 0);
	memset (&pedal, 0, sizeof pedal);
	pedal.line = *line;
	pedal.tank = tank_first;
	pedal.bore = 0.022;
	pedal.stroke = 0.035;
	pedal.spring = 2000.0;
	id = lrg_hydraulics_add_master (oil, &pedal, NULL);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static void
test_pedal (void)
{
	const gdouble area = G_PI / 4.0 * 0.022 * 0.022;
	gdouble       hard;
	guint         line;
	guint         id;

	{
		g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
		LrgHydraulicReading      now;

		id = build_brake (oil, &line);
		g_assert_true (lrg_hydraulics_set_force (oil, id, 3000.0));
		run (oil, 0.5, 30);
		now = read_part (oil, id);
		hard = now.length;
		/* what the spring does not take is on the oil */
		near (now.pressure, (3000.0 - 2000.0 * hard) / area, 1.0);
		near (read_part (oil, line).pressure, now.pressure, 1e-9);
		near (now.force, 3000.0, 1e-9);
		/* let go: the pressure is gone, and it is where it was */
		g_assert_true (lrg_hydraulics_set_force (oil, id, 0.0));
		run (oil, 5.0, 300);
		near (read_part (oil, id).length, 0.0, 1e-6);
		near (read_part (oil, line).pressure, 0.0, 2000.0);
		near (read_part (oil, 1).oil, 2e-4, 1e-8);
		check_books (oil);
	}
	{
		g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
		LrgHydraulicReading      now;
		gdouble                  room;

		id = build_brake (oil, &line);
		/* 3 cm3 of bubbles come in, and as much oil goes out */
		(void) lrg_hydraulics_add_oil (oil, line, -3e-6);
		g_assert_true (lrg_hydraulics_set_air (oil, line, 3e-6));
		near (read_part (oil, line).pressure, 0.0, 1.0);
		g_assert_true (lrg_hydraulics_set_force (oil, id, 3000.0));
		run (oil, 0.5, 30);
		now = read_part (oil, id);
		g_message ("a pedal goes %.1f mm without air and %.1f mm with 3 cm3 of it", 1000.0 * hard, 1000.0 * now.length);
		g_assert_cmpfloat (now.length, >, hard + 0.006);
		/* by hand: the bubbles are pressed by Boyle's law, the oil by its modulus, and
		 * the pipe gives way.  What went out by the port before it closed is little */
		room = 3e-6 * (1.0 - 101325.0 / (101325.0 + now.pressure)) + 2e-13 * now.pressure + (5e-5 + area * 0.035 - 3e-6) * now.pressure / 1.9e9;
		near (now.length, room / area, 8e-4);
		/* bled */
		g_assert_true (lrg_hydraulics_set_force (oil, id, 0.0));
		run (oil, 5.0, 300);
		(void) lrg_hydraulics_set_air (oil, line, 0.0);
		(void) lrg_hydraulics_add_oil (oil, line, 3e-6);
		g_assert_true (lrg_hydraulics_set_force (oil, id, 3000.0));
		run (oil, 0.5, 30);
		near (read_part (oil, id).length, hard, 2e-4);
		check_books (oil);
	}
}

/* Wood's law: how hard oil with bubbles is. */
static void
test_air (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              line = add_line (oil, 1e-3, 0.0);
	const guint              id = add_cylinder (oil, line, 0, 0.05, 0.0, 0.5, 0.25);
	gdouble                  room;
	gdouble                  first;
	gdouble                  expected;

	room = 1e-3 + G_PI / 4.0 * 0.0025 * 0.26;
	(void) lrg_hydraulics_add_oil (oil, line, -0.02 * room);
	g_assert_true (lrg_hydraulics_set_air (oil, line, 0.02 * room));
	near (read_part (oil, line).pressure, 0.0, 1.0);
	(void) lrg_hydraulics_add_oil (oil, line, 0.018 * room);
	first = read_part (oil, line).pressure;
	/* a tenth of its room by about ten atmospheres */
	g_assert_cmpfloat (first, >, 7.0 * BAR);
	g_assert_cmpfloat (first, <, 10.0 * BAR);
	g_assert_true (lrg_hydraulics_set_cylinder (oil, id, 0.25 - 1e-5, 0.0));
	g_assert_true (lrg_hydraulics_step (oil, DT));
	/* 1 / K = share of oil / K of oil + share of air / p of it, at the middle */
	{
		const gdouble p = 0.5 * (first + read_part (oil, line).pressure);
		const gdouble bubbles = 0.02 * 101325.0 / (101325.0 + p);

		expected = 1.0 / ((1.0 - bubbles) / 1.6e9 + bubbles / (101325.0 + p));
		physics_check ("hydraulics", "bulk modulus with 2 % of air at 9 bar", "Wood (1930)", "MPa", expected * 1e-6,
		               (read_part (oil, line).pressure - first) / (G_PI / 4.0 * 0.0025 * 1e-5 / room) * 1e-6, 5e-3 * expected * 1e-6);
	}
	check_books (oil);
}

/* A cylinder that is pulled faster than oil comes. */
static void
test_torn (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              line = add_line (oil, 1e-3, 0.0);
	const guint              id = add_cylinder (oil, line, 0, 0.1, 0.0, 1.0, 0.2);
	const gdouble            area = G_PI / 4.0 * 0.01;
	guint                    i;

	for (i = 0; i < 30; i++)
	{
		g_assert_true (lrg_hydraulics_set_cylinder (oil, id, 0.2 + i * 0.01, 0.6));
		g_assert_true (lrg_hydraulics_step (oil, DT));
	}
	near (read_part (oil, line).pressure, -0.98 * 101325.0, 100.0);
	near (read_part (oil, id).force, -0.98 * 101325.0 * area, 1.0);
	/* and back: it closes without a trace */
	for (i = 30; i > 0; i--)
	{
		g_assert_true (lrg_hydraulics_set_cylinder (oil, id, 0.2 + i * 0.01, -0.6));
		g_assert_true (lrg_hydraulics_step (oil, DT));
	}
	near (read_part (oil, line).pressure, 0.0, 1.0);
	check_books (oil);
}

static void
test_ends (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              a = add_line (oil, 1e-3, 200.0 * BAR);
	const guint              b = add_line (oil, 1e-3, 0.0);
	Load                     load;
	guint                    i;

	(void) add_valve (oil, LRG_HYDRAULIC_VALVE_RELIEF, b, a, 1e-4, 0.0);
	memset (&load, 0, sizeof load);
	load.id = add_cylinder (oil, a, b, 0.1, 0.06, 0.5, 0.499);
	load.mass = 500.0;
	load.length = 0.499;
	(void) lrg_hydraulics_add_oil (oil, a, 1e-4);
	for (i = 0; i < 300; i++)
		move_well (oil, &load, 1, DT, 3);
	/* some tenths of a millimetre, whatever the pressure */
	g_assert_cmpfloat (load.length, >, 0.4999);
	g_assert_cmpfloat (load.length, <, 0.502);
	near (read_part (oil, load.id).force, 0.0, 1.0);
	/* driven far beyond both ends it neither breaks nor makes energy */
	load.length = 0.5;
	for (i = 0; i < 40; i++)
	{
		const gdouble way = i < 20 ? 0.5 + 0.02 * i : 0.9 - 0.06 * (i - 20);

		g_assert_true (lrg_hydraulics_set_cylinder (oil, load.id, way, 0.0));
		g_assert_true (lrg_hydraulics_step (oil, DT));
	}
	g_assert_cmpfloat (read_part (oil, load.id).force, >, 0.0);
	check_books (oil);
}

static void
test_friction (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              line = add_line (oil, 1.0, 0.0);
	LrgHydraulicCylinder     cylinder;
	LrgHydraulicReading      now;
	guint                    id;

	memset (&cylinder, 0, sizeof cylinder);
	cylinder.a = line;
	cylinder.bore = 0.01;
	cylinder.stroke = 1.0;
	cylinder.length = 0.5;
	cylinder.friction = 700.0;
	id = lrg_hydraulics_add_cylinder (oil, &cylinder, NULL);
	g_assert_true (lrg_hydraulics_set_cylinder (oil, id, 0.5, 0.06));
	g_assert_true (lrg_hydraulics_step (oil, DT));
	now = read_part (oil, id);
	near (now.force, -700.0, 15.0);
	near (now.heat, 42.0, 1e-9);
	/* at 1 mm/s there is a fifth of it, and it grows by its speed */
	g_assert_true (lrg_hydraulics_set_cylinder (oil, id, 0.501, 0.001));
	g_assert_true (lrg_hydraulics_step (oil, DT));
	now = read_part (oil, id);
	near (now.force, -140.0, 15.0);
	near (now.by_speed, -140000.0, 200.0);
	check_books (oil);
}

static void
test_warm (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	const guint              tank = add_tank (oil, 0.3, 0.1);
	const guint              p = add_line (oil, 1e-3, 0.0);
	const guint              pump = add_pump (oil, tank, p, 1e-5, 100.0);
	LrgHydraulicHeating      heating;
	gdouble                  given;

	(void) add_valve (oil, LRG_HYDRAULIC_VALVE_RELIEF, p, tank, 5e-5, 200.0 * BAR);
	lrg_hydraulics_get_heating (oil, &heating);
	g_assert_false (heating.on);
	near (heating.celsius, 40.0, 1e-12);
	run (oil, 1.0, 60);
	lrg_hydraulics_get_heating (oil, &heating);
	near (heating.celsius, 40.0, 1e-12);
	heating.on = TRUE;
	heating.celsius = 40.0;
	heating.ambient = 20.0;
	heating.metal = 50000.0;
	g_assert_true (lrg_hydraulics_set_heating (oil, &heating));
	{
		LrgHydraulicsLedger before;
		LrgHydraulicsLedger after;

		lrg_hydraulics_get_ledger (oil, &before);
		run (oil, 60.0, 3600);
		lrg_hydraulics_get_ledger (oil, &after);
		given = after.given - before.given;
	}
	g_assert_cmpfloat (given, >, 1.2e6);
	lrg_hydraulics_get_heating (oil, &heating);
	/* 1.2 MJ into 88 kg of oil and the metal */
	physics_check ("hydraulics", "oil after a minute over the relief valve", "heat by mass", "C", 40.0 + given / (50000.0 + 0.101 * 870.0 * 1900.0), heating.celsius, 0.01);
	/* what leaks through a pump is as much more as the oil is thinner */
	{
		LrgHydraulicOil kind;
		gdouble         cold;

		lrg_hydraulics_get_oil (oil, &kind);
		g_assert_true (lrg_hydraulics_set_speed (oil, pump, 0.0));
		g_assert_true (lrg_hydraulics_set_wear (oil, pump, 1e-13));
		heating.celsius = 40.0;
		g_assert_true (lrg_hydraulics_set_heating (oil, &heating));
		g_assert_true (lrg_hydraulics_step (oil, 1e-6));
		cold = read_part (oil, pump).flow / read_part (oil, pump).pressure;
		heating.celsius = 80.0;
		g_assert_true (lrg_hydraulics_set_heating (oil, &heating));
		g_assert_true (lrg_hydraulics_step (oil, 1e-6));
		near (read_part (oil, pump).flow / read_part (oil, pump).pressure / cold, 46e-6 / lrg_hydraulic_oil_get_viscosity (&kind, 80.0), 1e-6);
	}
	/* a cooler brings it down */
	heating.celsius = 80.0;
	heating.cooler = 1e4;
	g_assert_true (lrg_hydraulics_set_heating (oil, &heating));
	run (oil, 300.0, 3000);
	lrg_hydraulics_get_heating (oil, &heating);
	near (heating.celsius, 20.0, 0.1);
	check_books (oil);
}

/* ==========================================================================
 * Drawn by lot
 * ========================================================================== */

/* An excavator: a tank, a pump, six levers, four cylinders, a swing and two tracks, with
 * the reliefs of their ports. */
typedef struct
{
	LrgHydraulics *oil;
	guint          tank;
	guint          pump;
	guint          line;
	guint          levers[7];
	guint          cylinders[4];
	guint          motors[3];
	guint          lines[14];
} Digger;

static void
build_digger (Digger  *digger,
              guint    n)
{
	static const gdouble bores[4][3] = {{0.12, 0.085, 1.2}, {0.135, 0.095, 1.45}, {0.115, 0.08, 1.0}, {0.12, 0.08, 0.5}};
	LrgHydraulicMachine  machine;
	guint                i;

	memset (digger, 0, sizeof *digger);
	digger->oil = lrg_hydraulics_new ();
	digger->tank = add_tank (digger->oil, 0.4, 0.2);
	digger->line = add_line (digger->oil, 3e-3, 0.0);
	memset (&machine, 0, sizeof machine);
	machine.from = digger->tank;
	machine.to = digger->line;
	machine.displacement = 2e-5;
	machine.efficiency = 0.92;
	machine.leak = 1e-12;
	machine.cut_off = 340.0 * BAR;
	machine.most = 500.0;
	digger->pump = lrg_hydraulics_add_machine (digger->oil, &machine, NULL);
	g_assert_cmpuint (digger->pump, !=, 0);
	g_assert_true (lrg_hydraulics_set_speed (digger->oil, digger->pump, 200.0));
	(void) add_valve (digger->oil, LRG_HYDRAULIC_VALVE_RELIEF, digger->line, digger->tank, 1e-4, 350.0 * BAR);
	for (i = 0; i < n; i++)
	{
		const guint a = digger->lines[2 * i] = add_line (digger->oil, 1.5e-3, 0.0);
		const guint b = digger->lines[2 * i + 1] = add_line (digger->oil, 1.5e-3, 0.0);

		digger->levers[i] = add_spool (digger->oil, digger->line, digger->tank, a, b, 6e-5, TRUE);
		(void) add_valve (digger->oil, LRG_HYDRAULIC_VALVE_RELIEF, a, digger->tank, 1e-4, 380.0 * BAR);
		(void) add_valve (digger->oil, LRG_HYDRAULIC_VALVE_RELIEF, b, digger->tank, 1e-4, 380.0 * BAR);
		(void) add_valve (digger->oil, LRG_HYDRAULIC_VALVE_CHECK, digger->tank, a, 2e-4, 0.0);
		(void) add_valve (digger->oil, LRG_HYDRAULIC_VALVE_CHECK, digger->tank, b, 2e-4, 0.0);
		if (i < 4)
		{
			digger->cylinders[i] = add_cylinder (digger->oil, a, b, bores[i][0], bores[i][1], bores[i][2], 0.5 * bores[i][2]);
			continue;
		}
		memset (&machine, 0, sizeof machine);
		machine.motor = TRUE;
		machine.from = a;
		machine.to = b;
		machine.displacement = 1.5e-5;
		machine.efficiency = 0.9;
		machine.leak = 1e-12;
		digger->motors[i - 4] = lrg_hydraulics_add_machine (digger->oil, &machine, NULL);
		g_assert_cmpuint (digger->motors[i - 4], !=, 0);
	}
}

static gdouble
draw (GRand   *rand,
      gdouble  least,
      gdouble  most)
{
	return g_rand_double_range (rand, least, most);
}

/* Anything that can be done to it, one at a time, and the books after each hundred. */
static void
test_ledger (void)
{
	g_autoptr(GRand)    rand = g_rand_new_with_seed (47);
	Digger              digger;
	gdouble             lengths[4] = {0.6, 0.725, 0.5, 0.25};
	static const gdouble strokes[4] = {1.2, 1.45, 1.0, 0.5};
	const guint         rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 2000 : 100000;
	guint               lost = 0;
	guint               i;
	guint               k;
	LrgHydraulicHeating heating;
	LrgHydraulicsLedger all;

	build_digger (&digger, 7);
	for (i = 0; i < rounds; i++)
	{
		const guint node = digger.lines[g_rand_int_range (rand, 0, 14)];

		switch (g_rand_int_range (rand, 0, 12))
		{
		case 0:
		case 1:
		case 2:
			g_assert_true (lrg_hydraulics_set_opening (digger.oil, digger.levers[g_rand_int_range (rand, 0, 7)], g_rand_boolean (rand) ? 0.0 : draw (rand, -1.0, 1.0)));
			break;
		case 3:
			g_assert_true (lrg_hydraulics_set_speed (digger.oil, digger.pump, draw (rand, -20.0, 250.0)));
			break;
		case 4:
			g_assert_true (lrg_hydraulics_set_speed (digger.oil, digger.motors[g_rand_int_range (rand, 0, 3)], draw (rand, -80.0, 80.0)));
			break;
		case 5:
			g_assert_true (lrg_hydraulics_set_leak (digger.oil, node, g_rand_boolean (rand) ? 0.0 : draw (rand, 0.0, 1e-6)));
			break;
		case 6:
			g_assert_true (lrg_hydraulics_set_air (digger.oil, node, g_rand_boolean (rand) ? 0.0 : draw (rand, 0.0, 1e-3)));
			break;
		case 7:
			(void) lrg_hydraulics_add_oil (digger.oil, node, draw (rand, -1e-3, 1e-4));
			break;
		case 8:
			(void) lrg_hydraulics_add_oil (digger.oil, digger.tank, draw (rand, 0.0, 1e-3));
			break;
		case 9:
			g_assert_true (lrg_hydraulics_set_wear (digger.oil, digger.levers[g_rand_int_range (rand, 0, 7)], draw (rand, 0.0, 1e-11)));
			break;
		case 10:
			lrg_hydraulics_get_heating (digger.oil, &heating);
			heating.on = g_rand_boolean (rand);
			heating.cooler = 500.0;
			g_assert_true (lrg_hydraulics_set_heating (digger.oil, &heating));
			break;
		default:
			g_assert_true (lrg_hydraulics_try (digger.oil, draw (rand, 1e-4, 0.05)));
			break;
		}
		for (k = 0; k < 4; k++)
		{
			const gdouble step = draw (rand, 1e-3, 0.02);
			const gdouble speed = draw (rand, -0.6, 0.6);

			/* also some that go beyond their ends, or have been somewhere else */
			lengths[k] = CLAMP (lengths[k] + step * speed, -0.003, strokes[k] + 0.003);
			g_assert_true (lrg_hydraulics_set_cylinder (digger.oil, digger.cylinders[k], lengths[k], speed));
		}
		if (!lrg_hydraulics_step (digger.oil, draw (rand, 1e-3, 0.02)))
			lost++;
		if (i % 100 == 0)
			check_books (digger.oil);
	}
	check_books (digger.oil);
	lrg_hydraulics_get_ledger (digger.oil, &all);
	{
		gdouble oil;
		gdouble energy;

		g_assert_true (lrg_hydraulics_check (digger.oil, &oil, &energy));
		g_message ("%u rounds: %.3g m3 of %.3g and %.3g J of %.3g are missing; %u steps not found", rounds, oil, all.added, energy, all.given, lost);
	}
	g_assert_cmpuint (lost, ==, 0);
	g_assert_true (lrg_hydraulics_check (digger.oil, NULL, NULL));
	g_object_unref (digger.oil);
}

/* Circuits that nobody would build: any parts, joined by lot, with sizes that are far
 * apart. */
static void
test_random (void)
{
	const guint rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 20 : 1000;
	guint       lost = 0;
	guint       seed;

	for (seed = 0; seed < rounds; seed++)
	{
		g_autoptr(GRand)         rand = g_rand_new_with_seed (1000 + seed);
		g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
		const gint               nodes = g_rand_int_range (rand, 2, 12);
		const gint               joints = g_rand_int_range (rand, 1, 25);
		guint                    ids[40];
		guint                    n = 0;
		gint                     i;
		guint                    k;

		(void) add_tank (oil, pow (10.0, draw (rand, -2.0, 0.0)), draw (rand, 0.0, 0.2));
		for (i = 1; i < nodes; i++)
		{
			LrgHydraulicAccumulator bladder;
			LrgHydraulicLine        line;

			memset (&line, 0, sizeof line);
			line.volume = pow (10.0, draw (rand, -6.0, -2.0));
			line.give = g_rand_boolean (rand) ? 0.0 : pow (10.0, draw (rand, -15.0, -11.0));
			line.pressure = g_rand_boolean (rand) ? 0.0 : draw (rand, 0.0, 400.0 * BAR);
			memset (&bladder, 0, sizeof bladder);
			bladder.volume = line.volume;
			bladder.gas = pow (10.0, draw (rand, -5.0, -2.0));
			bladder.precharge = draw (rand, 0.0, 200.0 * BAR);
			bladder.pressure = line.pressure;
			k = g_rand_int_range (rand, 0, 5) == 0 ? lrg_hydraulics_add_accumulator (oil, &bladder, NULL) : lrg_hydraulics_add_line (oil, &line, NULL);
			g_assert_cmpuint (k, ==, i + 1);
			if (g_rand_int_range (rand, 0, 4) == 0)
				g_assert_true (lrg_hydraulics_set_air (oil, k, draw (rand, 0.0, 0.3) * line.volume));
			if (g_rand_int_range (rand, 0, 4) == 0)
				g_assert_true (lrg_hydraulics_set_leak (oil, k, pow (10.0, draw (rand, -10.0, -4.0))));
		}
		for (i = 0; i < joints; i++)
		{
			const guint          a = (guint) g_rand_int_range (rand, 1, nodes + 1);
			const guint          b = (guint) g_rand_int_range (rand, 1, nodes + 1);
			const guint          c = (guint) g_rand_int_range (rand, 1, nodes + 1);
			const guint          d = (guint) g_rand_int_range (rand, 1, nodes + 1);
			LrgHydraulicValve    valve;
			LrgHydraulicSpool    spool;
			LrgHydraulicMachine  machine;
			LrgHydraulicCylinder cylinder;
			LrgHydraulicMaster   master;

			memset (&valve, 0, sizeof valve);
			memset (&spool, 0, sizeof spool);
			memset (&machine, 0, sizeof machine);
			memset (&cylinder, 0, sizeof cylinder);
			memset (&master, 0, sizeof master);
			/* not all of them can be: the ends may be the same */
			switch (g_rand_int_range (rand, 0, 6))
			{
			case 0:
			case 1:
				valve.kind = (LrgHydraulicValveKind) g_rand_int_range (rand, 0, 3);
				valve.from = a;
				valve.to = b;
				valve.area = pow (10.0, draw (rand, -9.0, -3.0));
				valve.opens = draw (rand, 0.0, 300.0 * BAR);
				ids[n] = lrg_hydraulics_add_valve (oil, &valve, NULL);
				break;
			case 2:
				spool.pump = a;
				spool.tank = b;
				spool.a = c;
				spool.b = d;
				spool.area = pow (10.0, draw (rand, -8.0, -3.0));
				spool.leak = 1e-12;
				spool.check = g_rand_boolean (rand);
				ids[n] = lrg_hydraulics_add_spool (oil, &spool, NULL);
				break;
			case 3:
				machine.motor = g_rand_boolean (rand);
				machine.from = a;
				machine.to = b;
				machine.displacement = pow (10.0, draw (rand, -7.0, -4.0));
				machine.efficiency = draw (rand, 0.5, 1.0);
				machine.cut_off = g_rand_boolean (rand) ? 0.0 : 300.0 * BAR;
				machine.most = g_rand_boolean (rand) ? 0.0 : draw (rand, 1.0, 500.0);
				machine.leak = 1e-12;
				ids[n] = lrg_hydraulics_add_machine (oil, &machine, NULL);
				break;
			case 4:
				cylinder.a = a;
				cylinder.b = g_rand_boolean (rand) ? 0 : b;
				cylinder.bore = draw (rand, 0.01, 0.2);
				cylinder.rod = cylinder.bore * draw (rand, 0.0, 0.9);
				cylinder.stroke = draw (rand, 0.05, 2.0);
				cylinder.length = cylinder.stroke * draw (rand, 0.0, 1.0);
				cylinder.friction = draw (rand, 0.0, 1000.0);
				cylinder.leak = 1e-13;
				ids[n] = lrg_hydraulics_add_cylinder (oil, &cylinder, NULL);
				break;
			default:
				master.line = a;
				master.tank = g_rand_boolean (rand) ? 0 : b;
				master.bore = draw (rand, 0.01, 0.05);
				master.stroke = draw (rand, 0.01, 0.1);
				master.spring = draw (rand, 100.0, 1e5);
				ids[n] = lrg_hydraulics_add_master (oil, &master, NULL);
				break;
			}
			if (ids[n] != 0)
				n++;
		}
		g_assert_true (lrg_hydraulics_check (oil, NULL, NULL));
		for (i = 0; i < 60; i++)
		{
			for (k = 0; k < n && i % 10 == 0; k++)
			{
				const LrgHydraulicReading now = read_part (oil, ids[k]);

				/* whatever of these it is */
				(void) lrg_hydraulics_set_opening (oil, ids[k], draw (rand, -1.0, 1.0));
				(void) lrg_hydraulics_set_speed (oil, ids[k], draw (rand, -300.0, 300.0));
				(void) lrg_hydraulics_set_cylinder (oil, ids[k], now.length, draw (rand, -0.2, 0.2));
				(void) lrg_hydraulics_set_force (oil, ids[k], draw (rand, 0.0, 5000.0));
			}
			if (!lrg_hydraulics_step (oil, DT))
				lost++;
		}
		check_books (oil);
	}
	g_message ("%u steps of %u not found", lost, rounds * 60);
	g_assert_cmpuint (lost, ==, 0);
}

/* The same circuit with the same levers in 60 steps a second and in 6000; all thousand
 * seeds with -m slow. */
static void
test_small_steps (void)
{
	const guint rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 5 : g_test_slow () ? 1000 : 200;
	gdouble     worst = 0.0;
	gdouble     worst_oil = 0.0;
	gdouble     sum = 0.0;
	guint       count = 0;
	guint       far = 0;
	guint       seed;

	for (seed = 0; seed < rounds; seed++)
	{
		gdouble pressures[2][5];
		gdouble tanks[2];
		gdouble gone[2];
		guint   way;
		guint   i;

		for (way = 0; way < 2; way++)
		{
			g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
			const guint      parts = way == 0 ? 1 : 100;
			LrgHydraulicsLedger all;
			Digger           digger;
			gdouble          lengths[2] = {0.6, 0.725};
			guint            phase;

			build_digger (&digger, 2);
			for (phase = 0; phase < 2; phase++)
			{
				gdouble speeds[2];
				guint   k;

				g_assert_true (lrg_hydraulics_set_speed (digger.oil, digger.pump, draw (rand, 50.0, 220.0)));
				for (k = 0; k < 2; k++)
				{
					const gdouble open = draw (rand, 0.05, 1.0);

					/* mostly it goes where its lever sends it, as a load would */
					speeds[k] = draw (rand, 0.0, 0.25) * (g_rand_int_range (rand, 0, 8) == 0 ? -1.0 : 1.0);
					if (g_rand_boolean (rand))
						speeds[k] = -speeds[k];
					g_assert_true (lrg_hydraulics_set_opening (digger.oil, digger.levers[k], speeds[k] < 0.0 ? -open : open));
				}
				g_assert_true (lrg_hydraulics_set_leak (digger.oil, digger.lines[g_rand_int_range (rand, 0, 4)], draw (rand, 0.0, 5e-6)));
				for (i = 0; i < 20 * parts; i++)
				{
					for (k = 0; k < 2; k++)
					{
						g_assert_true (lrg_hydraulics_set_cylinder (digger.oil, digger.cylinders[k], lengths[k], speeds[k]));
						lengths[k] += speeds[k] * DT / parts;
					}
					g_assert_true (lrg_hydraulics_step (digger.oil, DT / parts));
				}
			}
			pressures[way][0] = read_part (digger.oil, digger.line).pressure;
			for (i = 0; i < 4; i++)
				pressures[way][i + 1] = read_part (digger.oil, digger.lines[i]).pressure;
			tanks[way] = read_part (digger.oil, digger.tank).oil;
			lrg_hydraulics_get_ledger (digger.oil, &all);
			gone[way] = all.leaked;
			check_books (digger.oil);
			g_object_unref (digger.oil);
		}
		for (i = 0; i < 5; i++)
		{
			const gdouble off = fabs (pressures[0][i] - pressures[1][i]) / (fabs (pressures[1][i]) + 10.0 * BAR);

			worst = MAX (worst, off);
			sum += off;
			far += off > 0.05 ? 1 : 0;
			count++;
		}
		worst_oil = MAX (worst_oil, fabs (tanks[0] - tanks[1]));
		worst_oil = MAX (worst_oil, fabs (gone[0] - gone[1]));
	}
	g_message ("%u circuits, steps of 1/60 s beside 1/6000 s: pressures %.3g off in the mean, %.3g at worst, %u of %u by more than 0.05; oil %.3g l at worst",
	           rounds, sum / count, worst, far, count, 1000.0 * worst_oil);
	g_assert_cmpfloat (sum / count, <, 0.01);
	/* where a line is just torn or just full again, a moment makes much */
	g_assert_cmpuint (100 * far, <=, 2 * count);
	g_assert_cmpfloat (worst, <, 0.5);
	g_assert_cmpfloat (worst_oil, <, 5e-5);
}

/* The laws written down a second time, and taken in steps so small that nothing has to be
 * solved: a pump, a relief valve, a lever, a cylinder that moves, a hole. */
static void
test_other_way (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (11);
	const guint      rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 1 : 12;
	guint            round;

	for (round = 0; round < rounds; round++)
	{
		g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
		const guint              tank = add_tank (oil, 0.3, 0.2);
		const guint              p = add_line (oil, 2e-3, 0.0);
		const guint              a = add_line (oil, 1e-3, 0.0);
		const guint              b = add_line (oil, 1e-3, 0.0);
		const gdouble            pump = draw (rand, 50.0, 200.0);
		const gdouble            open = draw (rand, 0.1, 1.0);
		const gdouble            speed = draw (rand, 0.02, 0.2);
		const gdouble            hole = draw (rand, 0.0, 3e-6);
		const guint              lever = add_spool (oil, p, tank, a, b, 5e-5, TRUE);
		const guint              id = add_cylinder (oil, a, b, 0.1, 0.06, 1.0, 0.3);
		const gdouble            area_a = G_PI / 4.0 * 0.01;
		const gdouble            area_b = G_PI / 4.0 * 0.0064;
		const gdouble            root = sqrt (2.0 / 870.0);
		const gdouble            h = 1e-6;
		const guint              n = 300000;
		gdouble                  at_p = 0.0;
		gdouble                  at_a = 0.0;
		gdouble                  at_b = 0.0;
		gdouble                  oil_p = 2e-3;
		gdouble                  oil_a;
		gdouble                  oil_b;
		gdouble                  length = 0.3;
		guint                    i;

		(void) add_pump (oil, tank, p, 1e-5, pump);
		(void) add_valve (oil, LRG_HYDRAULIC_VALVE_RELIEF, p, tank, 5e-5, 200.0 * BAR);
		g_assert_true (lrg_hydraulics_set_opening (oil, lever, open));
		g_assert_true (lrg_hydraulics_set_leak (oil, a, hole));
		g_assert_true (lrg_hydraulics_set_cylinder (oil, id, 0.3, speed));
		for (i = 0; i < 3000; i++)
			g_assert_true (lrg_hydraulics_step (oil, 1e-4));

		/* 2 % of its stroke is behind the piston at each end */
		oil_a = 1e-3 + area_a * 0.31;
		oil_b = 1e-3 + area_b * 0.71;
		for (i = 0; i < n; i++)
		{
			const gdouble back = 0.2 / 0.3 * 870.0 * 9.80665;      /* the depth of the tank */
			gdouble       in = 1e-5 * pump;
			gdouble       over = 0.0;
			gdouble       feed = 0.0;
			gdouble       out;
			gdouble       lost = at_a > 0.0 ? 0.611 * hole * root * sqrt (at_a) : 0.0;

			if (at_p - back > 200.0 * BAR)
			{
				const gdouble way = MIN ((at_p - back - 200.0 * BAR) / (20.0 * BAR), 1.0);

				over = 0.611 * 5e-5 * way * way * (3.0 - 2.0 * way) * root * sqrt (at_p - back);
			}
			if (at_p > at_a)
			{
				const gdouble way = MIN ((at_p - at_a) / (0.5 * BAR), 1.0);

				feed = 0.611 * 5e-5 * open * way * way * (3.0 - 2.0 * way) * root * sqrt (at_p - at_a);
			}
			out = 0.611 * 5e-5 * open * root * sqrt (fabs (at_b - back)) * (at_b > back ? 1.0 : -1.0);
			length += h * speed;
			oil_p += h * (in - over - feed);
			oil_a += h * (feed - lost);
			oil_b -= h * out;
			at_p = 1.6e9 * log (oil_p / 2e-3);
			at_a = MAX (1.6e9 * log (oil_a / (1e-3 + area_a * (length + 0.01))), -0.98 * 101325.0);
			at_b = MAX (1.6e9 * log (oil_b / (1e-3 + area_b * (1.01 - length))), -0.98 * 101325.0);
		}
		near (read_part (oil, p).pressure, at_p, 0.005 * fabs (at_p) + 0.1 * BAR);
		near (read_part (oil, a).pressure, at_a, 0.005 * fabs (at_a) + 0.1 * BAR);
		near (read_part (oil, b).pressure, at_b, 0.005 * fabs (at_b) + 0.1 * BAR);
		near (read_part (oil, id).force, at_a * area_a - at_b * area_b, 0.005 * fabs (at_a * area_a) + 200.0);
	}
}

/* 5 t on a cylinder at 60 Hz, one try for each step: up, held, down, let go at once; and
 * with oil that is as hard as it gets. */
static void
test_stable (void)
{
	static const gdouble rooms[] = {1e-2, 1e-3, 1e-4, 1e-6};
	guint                k;

	for (k = 0; k < G_N_ELEMENTS (rooms); k++)
	{
		g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
		const guint              tank = add_tank (oil, 0.3, 0.2);
		const guint              p = add_line (oil, 2e-3, 0.0);
		const guint              a = add_line (oil, rooms[k], 0.0);
		const guint              b = add_line (oil, rooms[k], 0.0);
		const guint              lever = add_spool (oil, p, tank, a, b, 5e-5, TRUE);
		Load                     load;
		gdouble                  before;
		guint                    i;

		(void) add_pump (oil, tank, p, 1e-5, 200.0);
		(void) add_valve (oil, LRG_HYDRAULIC_VALVE_RELIEF, p, tank, 5e-5, 250.0 * BAR);
		(void) add_valve (oil, LRG_HYDRAULIC_VALVE_CHECK, tank, b, 2e-4, 0.0);
		memset (&load, 0, sizeof load);
		load.id = add_cylinder (oil, a, b, 0.12, 0.08, 1.2, 0.1);
		load.mass = 5000.0;
		load.load = -5000.0 * 9.81;
		load.length = 0.1;
		for (i = 0; i < 900; i++)
		{
			const gdouble was = load.speed;

			g_assert_true (lrg_hydraulics_set_opening (oil, lever, i < 60 ? 0.0 : i < 200 ? 1.0 : i < 500 ? 0.0 : i < 600 ? -0.3 : 0.0));
			move (oil, &load, 1, DT);
			/* no shaking: between the levers' moves its speed does not turn round and round */
			if ((i > 30 && i < 60) || (i > 260 && i < 500) || i > 700)
				g_assert_cmpfloat (fabs (load.speed), <, 5e-3);
			if (i > 100 && i < 200)
				near (load.speed, 2e-3 / (G_PI / 4.0 * 0.0144), 0.003);
			if (i > 100 && i < 200)
				near (load.speed, was, 1e-3);
			if (i > 540 && i < 600)
				g_assert_cmpfloat (load.speed, <, -0.02);
		}
		before = load.length;
		for (i = 0; i < 600; i++)
			move (oil, &load, 1, DT);
		near (load.length, before, 1e-4);
		check_books (oil);
	}
}

/* What a try says of force and slope is what another speed brings. */
static void
test_slopes (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (5);
	guint            round;

	for (round = 0; round < 200; round++)
	{
		Digger              digger;
		LrgHydraulicReading now;
		LrgHydraulicReading more;
		LrgHydraulicReading less;
		LrgHydraulicReading turned[3];
		const gdouble       speed = draw (rand, -0.3, 0.3);
		const gdouble       turns = draw (rand, 20.0, 60.0);
		guint               i;

		build_digger (&digger, 5);
		for (i = 0; i < 5; i++)
			g_assert_true (lrg_hydraulics_set_opening (digger.oil, digger.levers[i], draw (rand, 0.1, 1.0) * (i == 0 && speed < 0.0 ? -1.0 : 1.0)));
		g_assert_true (lrg_hydraulics_set_cylinder (digger.oil, digger.cylinders[0], 0.6, speed));
		g_assert_true (lrg_hydraulics_set_speed (digger.oil, digger.motors[0], turns));
		run (digger.oil, 0.2, 12);
		now = read_part (digger.oil, digger.cylinders[0]);
		g_assert_true (lrg_hydraulics_set_cylinder (digger.oil, digger.cylinders[0], now.length, speed + 1e-6));
		g_assert_true (lrg_hydraulics_try (digger.oil, DT));
		more = read_part (digger.oil, digger.cylinders[0]);
		g_assert_true (lrg_hydraulics_set_cylinder (digger.oil, digger.cylinders[0], now.length, speed - 1e-6));
		g_assert_true (lrg_hydraulics_try (digger.oil, DT));
		less = read_part (digger.oil, digger.cylinders[0]);
		g_assert_true (lrg_hydraulics_set_cylinder (digger.oil, digger.cylinders[0], now.length, speed));
		g_assert_true (lrg_hydraulics_try (digger.oil, DT));
		now = read_part (digger.oil, digger.cylinders[0]);
		near (now.by_speed, (more.force - less.force) / 2e-6, 0.02 * fabs (now.by_speed) + 10.0);
		g_assert_cmpfloat (now.by_speed, <=, 0.0);
		near (now.by_length * DT, now.by_speed, 1e-6 * fabs (now.by_speed));
		/* the motor, and nothing has moved meanwhile */
		for (i = 0; i < 3; i++)
		{
			g_assert_true (lrg_hydraulics_set_speed (digger.oil, digger.motors[0], turns + (i == 1 ? 1e-3 : i == 2 ? -1e-3 : 0.0)));
			g_assert_true (lrg_hydraulics_try (digger.oil, DT));
			turned[i] = read_part (digger.oil, digger.motors[0]);
		}
		near (turned[0].by_speed, (turned[1].force - turned[2].force) / 2e-3, 0.02 * fabs (turned[0].by_speed) + 1e-3);
		/* and the pump, whose torque its engine wants to know */
		for (i = 0; i < 3; i++)
		{
			g_assert_true (lrg_hydraulics_set_speed (digger.oil, digger.pump, 100.0 + (i == 1 ? 1e-3 : i == 2 ? -1e-3 : 0.0)));
			g_assert_true (lrg_hydraulics_try (digger.oil, DT));
			turned[i] = read_part (digger.oil, digger.pump);
		}
		near (turned[0].by_speed, (turned[1].force - turned[2].force) / 2e-3, 0.02 * fabs (turned[0].by_speed) + 1e-2);
		check_books (digger.oil);
		g_object_unref (digger.oil);
	}
}

/* ==========================================================================
 * State
 * ========================================================================== */

/* Everything there is, in the middle of its work. */
static void
build_all (Digger *digger,
           guint  *pedal,
           guint   seed)
{
	g_autoptr(GRand)        rand = g_rand_new_with_seed (seed);
	LrgHydraulicAccumulator bladder;
	LrgHydraulicHeating     heating;
	LrgHydraulicMaster      master;
	guint                   line;
	guint                   i;

	build_digger (digger, 7);
	memset (&bladder, 0, sizeof bladder);
	bladder.volume = 1e-4;
	bladder.gas = 1e-3;
	bladder.precharge = 30.0 * BAR;
	i = lrg_hydraulics_add_accumulator (digger->oil, &bladder, NULL);
	(void) add_valve (digger->oil, LRG_HYDRAULIC_VALVE_CHECK, digger->line, i, 1e-6, 0.0);
	line = add_line (digger->oil, 5e-5, 0.0);
	memset (&master, 0, sizeof master);
	master.line = line;
	master.tank = digger->tank;
	master.bore = 0.022;
	master.stroke = 0.035;
	master.spring = 2000.0;
	*pedal = lrg_hydraulics_add_master (digger->oil, &master, NULL);
	g_assert_cmpuint (*pedal, !=, 0);
	memset (&heating, 0, sizeof heating);
	heating.on = TRUE;
	heating.celsius = 55.0;
	heating.ambient = 10.0;
	heating.metal = 1e4;
	heating.cooler = 300.0;
	g_assert_true (lrg_hydraulics_set_heating (digger->oil, &heating));
	g_assert_true (lrg_hydraulics_set_force (digger->oil, *pedal, 500.0));
	g_assert_true (lrg_hydraulics_set_leak (digger->oil, digger->lines[3], 1e-6));
	g_assert_true (lrg_hydraulics_set_air (digger->oil, digger->lines[5], 1e-4));
	for (i = 0; i < 7; i++)
		g_assert_true (lrg_hydraulics_set_opening (digger->oil, digger->levers[i], draw (rand, -1.0, 1.0)));
	for (i = 0; i < 4; i++)
		g_assert_true (lrg_hydraulics_set_cylinder (digger->oil, digger->cylinders[i], 0.25, draw (rand, -0.1, 0.1)));
	for (i = 0; i < 3; i++)
		g_assert_true (lrg_hydraulics_set_speed (digger->oil, digger->motors[i], draw (rand, -30.0, 30.0)));
	run (digger->oil, 0.5, 30);
}

static void
go_on (LrgHydraulics *oil,
       guint          pedal,
       guint          n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_hydraulics_set_force (oil, pedal, 100.0 * (i % 13)));
		if (i % 3 == 0)
			g_assert_true (lrg_hydraulics_try (oil, DT));
		g_assert_true (lrg_hydraulics_step (oil, DT));
	}
}

static void
test_state (void)
{
	guint k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgHydraulics)  other = lrg_hydraulics_new ();
		g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();
		g_autoptr(GError)         error = NULL;
		Digger                    digger;
		LrgHydraulicReading       now;
		LrgHydraulicReading       then;
		guint                     pedal;
		guint                     i;

		build_all (&digger, &pedal, 3 + k);
		/* also between a try and its step */
		if (k == 1)
			g_assert_true (lrg_hydraulics_try (digger.oil, DT));
		g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (digger.oil)), ==, "hydraulics");
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (digger.oil), state);
		lrg_state_buffer_rewind (state);
		/* it is what it was, whatever was in it */
		(void) add_line (other, 1e-3, 0.0);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), state, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (other)), ==, lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (digger.oil)));
		for (i = 1; lrg_hydraulics_read (digger.oil, i, &now); i++)
		{
			g_assert_true (lrg_hydraulics_read (other, i, &then));
			g_assert_cmpmem (&now, sizeof now, &then, sizeof then);
		}
		check_books (other);
		go_on (digger.oil, pedal, 200);
		go_on (other, pedal, 200);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (other)), ==, lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (digger.oil)));
		check_books (other);
		g_object_unref (digger.oil);
	}
}

static void
test_damaged (void)
{
	g_autoptr(GRand)          rand = g_rand_new_with_seed (99);
	g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();
	const guint               rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 200 : 8000;
	const guint8             *data;
	Digger                    digger;
	Digger                    kept;
	gsize                     size;
	guint64                   sum;
	guint                     pedal;
	guint                     refused = 0;
	guint                     round;

	build_all (&digger, &pedal, 1);
	build_all (&kept, &pedal, 2);
	sum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (kept.oil));
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (digger.oil), state);
	data = lrg_state_buffer_get_data (state, &size);
	for (round = 0; round < rounds; round++)
	{
		g_autofree guint8        *copy = g_memdup2 (data, size);
		g_autoptr(LrgStateBuffer) damaged = NULL;
		g_autoptr(LrgHydraulics)  into = NULL;
		g_autoptr(GError)         error = NULL;
		static const gdouble      odd[] = {NAN, INFINITY, -INFINITY, -1.0, 0.0, 1e300, 1e-300, 1e59, -1e59, 1e9};
		gsize                     length = size;
		guint                     n = (guint) g_rand_int_range (rand, 1, 4);
		guint                     i;

		if (round % 4 == 0)
			length = (gsize) g_rand_int_range (rand, 0, (gint32) size);
		for (i = 0; i < n && round % 4 != 0; i++)
		{
			const gsize at = (gsize) g_rand_int_range (rand, 0, (gint32) size - 8);

			if (round % 4 == 1)
				copy[at] ^= (guint8) (1u << g_rand_int_range (rand, 0, 8));
			else if (round % 4 == 2)
				memcpy (copy + at, &odd[g_rand_int_range (rand, 0, G_N_ELEMENTS (odd))], 8);
			else
				copy[at] = (guint8) g_rand_int (rand);
		}
		damaged = lrg_state_buffer_new_from_data (copy, length);
		if (round % 2 == 0)
			into = g_object_ref (kept.oil);
		else
			into = lrg_hydraulics_new ();
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (into), damaged, &error))
		{
			g_assert_nonnull (error);
			refused++;
			/* all or nothing */
			if (into == kept.oil)
				g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (into)), ==, sum);
			continue;
		}
		g_assert_no_error (error);
		/* what it took it can go on with, whatever it is */
		for (i = 0; i < 3; i++)
			(void) lrg_hydraulics_step (into, DT);
		for (i = 1; i < 90; i++)
		{
			LrgHydraulicReading now;

			if (lrg_hydraulics_read (into, i, &now))
				g_assert_true (isfinite (now.pressure) && isfinite (now.force) && isfinite (now.heat));
		}
		if (into == kept.oil)
		{
			g_object_unref (kept.oil);
			build_all (&kept, &pedal, 2);
		}
	}
	g_message ("%u of %u damaged states refused", refused, rounds);
	g_assert_cmpuint (refused, >, rounds / 3);
	/* of another version */
	{
		g_autofree guint8        *copy = g_memdup2 (data, size);
		g_autoptr(LrgStateBuffer) damaged = NULL;
		g_autoptr(GError)         error = NULL;

		copy[0] ^= 0x40;
		damaged = lrg_state_buffer_new_from_data (copy, size);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (kept.oil), damaged, &error));
		g_assert_error (error, LRG_HYDRAULICS_ERROR, LRG_HYDRAULICS_ERROR_STATE);
	}
	g_object_unref (digger.oil);
	g_object_unref (kept.oil);
}

#define REFUSED(call, code) \
	G_STMT_START { \
		g_autoptr(GError) refusal = NULL; \
		GError          **error = &refusal; \
		g_assert_cmpuint ((call), ==, 0); \
		g_assert_error (refusal, LRG_HYDRAULICS_ERROR, (code)); \
	} G_STMT_END

static void
test_refused (void)
{
	g_autoptr(LrgHydraulics) oil = lrg_hydraulics_new ();
	LrgHydraulicTank         tank;
	LrgHydraulicLine         line;
	LrgHydraulicAccumulator  bladder;
	LrgHydraulicValve        valve;
	LrgHydraulicSpool        spool;
	LrgHydraulicMachine      machine;
	LrgHydraulicCylinder     cylinder;
	LrgHydraulicMaster       master;
	LrgHydraulicOil          kind;
	LrgHydraulicHeating      heating;
	LrgHydraulicReading      now;
	guint                    ends[4];
	guint                    ids[5];
	guint64                  sum;
	guint                    i;

	memset (&tank, 0, sizeof tank);
	memset (&line, 0, sizeof line);
	memset (&bladder, 0, sizeof bladder);
	memset (&valve, 0, sizeof valve);
	memset (&spool, 0, sizeof spool);
	memset (&machine, 0, sizeof machine);
	memset (&cylinder, 0, sizeof cylinder);
	memset (&master, 0, sizeof master);
	g_assert_true (LRG_HYDRAULICS_ERROR == lrg_hydraulics_error_quark ());

	/* nothing in it: it steps all the same */
	g_assert_true (lrg_hydraulics_step (oil, DT));
	g_assert_true (lrg_hydraulics_check (oil, NULL, NULL));
	g_assert_false (lrg_hydraulics_step (oil, 0.0));
	g_assert_false (lrg_hydraulics_step (oil, -1.0));
	g_assert_false (lrg_hydraulics_step (oil, NAN));
	g_assert_false (lrg_hydraulics_try (oil, 11.0));
	g_assert_false (lrg_hydraulics_read (oil, 0, &now));
	g_assert_false (lrg_hydraulics_read (oil, 1, &now));

	lrg_hydraulics_get_oil (oil, &kind);
	near (kind.density, 870.0, 1e-12);
	kind.bulk_modulus = 0.0;
	g_assert_false (lrg_hydraulics_set_oil (oil, &kind));

	/* zeros are no parts */
	REFUSED (lrg_hydraulics_add_tank (oil, &tank, error), LRG_HYDRAULICS_ERROR_VALUE);
	REFUSED (lrg_hydraulics_add_line (oil, &line, error), LRG_HYDRAULICS_ERROR_VALUE);
	REFUSED (lrg_hydraulics_add_accumulator (oil, &bladder, error), LRG_HYDRAULICS_ERROR_VALUE);
	REFUSED (lrg_hydraulics_add_machine (oil, &machine, error), LRG_HYDRAULICS_ERROR_VALUE);
	REFUSED (lrg_hydraulics_add_cylinder (oil, &cylinder, error), LRG_HYDRAULICS_ERROR_VALUE);
	REFUSED (lrg_hydraulics_add_master (oil, &master, error), LRG_HYDRAULICS_ERROR_VALUE);
	valve.area = NAN;
	REFUSED (lrg_hydraulics_add_valve (oil, &valve, error), LRG_HYDRAULICS_ERROR_VALUE);
	spool.lap = 1.0;
	REFUSED (lrg_hydraulics_add_spool (oil, &spool, error), LRG_HYDRAULICS_ERROR_VALUE);
	valve.area = spool.area = 1e-5;
	spool.lap = 0.1;
	machine.displacement = 1e-5;
	cylinder.bore = 0.1;
	cylinder.stroke = 1.0;
	master.bore = 0.02;
	master.stroke = 0.03;
	master.spring = 1000.0;
	cylinder.length = 1.5;
	REFUSED (lrg_hydraulics_add_cylinder (oil, &cylinder, error), LRG_HYDRAULICS_ERROR_VALUE);
	cylinder.length = 0.5;

	/* nothing to be joined with */
	REFUSED (lrg_hydraulics_add_valve (oil, &valve, error), LRG_HYDRAULICS_ERROR_END);
	REFUSED (lrg_hydraulics_add_spool (oil, &spool, error), LRG_HYDRAULICS_ERROR_END);
	REFUSED (lrg_hydraulics_add_machine (oil, &machine, error), LRG_HYDRAULICS_ERROR_END);
	REFUSED (lrg_hydraulics_add_cylinder (oil, &cylinder, error), LRG_HYDRAULICS_ERROR_END);
	REFUSED (lrg_hydraulics_add_master (oil, &master, error), LRG_HYDRAULICS_ERROR_END);
	ends[0] = add_tank (oil, 0.1, 0.1);
	for (i = 1; i < 4; i++)
		ends[i] = add_line (oil, 1e-3, 0.0);
	valve.from = valve.to = ends[1];
	REFUSED (lrg_hydraulics_add_valve (oil, &valve, error), LRG_HYDRAULICS_ERROR_END);
	cylinder.a = ends[0];
	REFUSED (lrg_hydraulics_add_cylinder (oil, &cylinder, error), LRG_HYDRAULICS_ERROR_END);
	valve.to = ends[0];
	ids[0] = lrg_hydraulics_add_valve (oil, &valve, NULL);
	valve.from = ids[0];
	REFUSED (lrg_hydraulics_add_valve (oil, &valve, error), LRG_HYDRAULICS_ERROR_END);
	spool.pump = ends[1];
	spool.tank = ends[0];
	spool.a = spool.b = ends[2];
	REFUSED (lrg_hydraulics_add_spool (oil, &spool, error), LRG_HYDRAULICS_ERROR_END);
	spool.b = ends[3];
	ids[1] = lrg_hydraulics_add_spool (oil, &spool, NULL);
	machine.from = ends[0];
	machine.to = ends[1];
	ids[2] = lrg_hydraulics_add_machine (oil, &machine, NULL);
	cylinder.a = ends[2];
	ids[3] = lrg_hydraulics_add_cylinder (oil, &cylinder, NULL);
	master.line = ends[3];
	ids[4] = lrg_hydraulics_add_master (oil, &master, NULL);
	REFUSED (lrg_hydraulics_add_master (oil, &master, error), LRG_HYDRAULICS_ERROR_END);

	(void) lrg_hydraulic_oil_init (&kind, LRG_HYDRAULIC_OIL_ISO_32);
	g_assert_false (lrg_hydraulics_set_oil (oil, &kind));
	sum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (oil));
	g_assert_false (lrg_hydraulics_set_opening (oil, ids[0], -0.5));
	g_assert_false (lrg_hydraulics_set_opening (oil, ids[1], -1.5));
	g_assert_false (lrg_hydraulics_set_opening (oil, ids[3], 0.5));
	g_assert_false (lrg_hydraulics_set_speed (oil, ids[2], INFINITY));
	g_assert_false (lrg_hydraulics_set_speed (oil, ids[1], 1.0));
	g_assert_false (lrg_hydraulics_set_cylinder (oil, ids[3], NAN, 0.0));
	g_assert_false (lrg_hydraulics_set_cylinder (oil, ids[2], 0.1, 0.0));
	g_assert_false (lrg_hydraulics_set_force (oil, ids[4], -1.0));
	g_assert_false (lrg_hydraulics_set_force (oil, ids[3], 1.0));
	g_assert_false (lrg_hydraulics_set_wear (oil, ids[1], -1e-12));
	g_assert_false (lrg_hydraulics_set_wear (oil, ids[0], 1e-12));
	g_assert_false (lrg_hydraulics_set_leak (oil, ids[0], 1e-6));
	g_assert_false (lrg_hydraulics_set_leak (oil, ends[1], 1.0));
	g_assert_false (lrg_hydraulics_set_air (oil, ends[0], 1e-4));
	g_assert_false (lrg_hydraulics_set_air (oil, ends[1], -1e-4));
	near (lrg_hydraulics_add_oil (oil, ids[0], 1.0), 0.0, 1e-300);
	near (lrg_hydraulics_add_oil (oil, ends[0], NAN), 0.0, 1e-300);
	lrg_hydraulics_get_heating (oil, &heating);
	heating.celsius = -300.0;
	g_assert_false (lrg_hydraulics_set_heating (oil, &heating));
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (oil)), ==, sum);

	/* full of nodes, and then of parts; as large as it can be it still works */
	line.volume = 1e-3;
	for (i = 4; i < LRG_HYDRAULICS_MOST_NODES; i++)
	{
		const guint next = add_line (oil, 1e-3, 1e5 * (i % 7));

		(void) add_valve (oil, LRG_HYDRAULIC_VALVE_ORIFICE, next, next - 2 > ends[3] + 5 ? next - 2 : ends[1], 1e-6, 0.0);
	}
	REFUSED (lrg_hydraulics_add_line (oil, &line, error), LRG_HYDRAULICS_ERROR_FULL);
	tank.area = 1.0;
	REFUSED (lrg_hydraulics_add_tank (oil, &tank, error), LRG_HYDRAULICS_ERROR_FULL);
	valve.from = ends[1];
	while (lrg_hydraulics_add_valve (oil, &valve, NULL) != 0)
		;
	REFUSED (lrg_hydraulics_add_valve (oil, &valve, error), LRG_HYDRAULICS_ERROR_FULL);
	g_assert_true (lrg_hydraulics_read (oil, LRG_HYDRAULICS_MOST, &now));
	g_assert_false (lrg_hydraulics_read (oil, LRG_HYDRAULICS_MOST + 1, &now));
	run (oil, 1.0, 60);
	check_books (oil);
}

/* What one step of an excavator costs, with its try. */
static void
test_cost (void)
{
	Digger       digger;
	Load         loads[4];
	gdouble      times[7];
	gdouble      load = 0.0;
	const guint  n = 2000;
	guint        i;
	guint        k;
	FILE        *file = fopen ("/proc/loadavg", "r");

	if (file != NULL)
	{
		if (fscanf (file, "%lf", &load) != 1)
			load = 0.0;
		fclose (file);
	}
	build_digger (&digger, 7);
	memset (loads, 0, sizeof loads);
	for (i = 0; i < 4; i++)
	{
		static const gdouble lengths[4] = {0.6, 0.725, 0.5, 0.25};

		loads[i].id = digger.cylinders[i];
		loads[i].mass = 3000.0;
		loads[i].load = -30000.0;
		loads[i].length = lengths[i];
	}
	for (k = 0; k < G_N_ELEMENTS (times); k++)
	{
		const gint64 start = g_get_monotonic_time ();

		for (i = 0; i < n; i++)
		{
			guint lever;

			if (i % 40 == 0)
				for (lever = 0; lever < 7; lever++)
					g_assert_true (lrg_hydraulics_set_opening (digger.oil, digger.levers[lever], (i / 40 + lever) % 2 == 0 ? 0.6 : -0.6));
			move (digger.oil, loads, 4, DT);
		}
		times[k] = (gdouble) (g_get_monotonic_time () - start) / n;
	}
	for (k = 1; k < G_N_ELEMENTS (times); k++)
		times[0] = MIN (times[0], times[k]);
	g_message ("an excavator: 16 nodes, %u parts, try and step in %.1f us at best of 7 (load of the machine %.0f on %u cores)", 48u, times[0], load, g_get_num_processors ());
	g_assert_cmpfloat (times[0], <, 5000.0);
	check_books (digger.oil);
	g_object_unref (digger.oil);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/hydraulics/oil", test_oil);
	g_test_add_func ("/hydraulics/area", test_area);
	g_test_add_func ("/hydraulics/speed", test_speed);
	g_test_add_func ("/hydraulics/relief", test_relief);
	g_test_add_func ("/hydraulics/pump", test_pump);
	g_test_add_func ("/hydraulics/empty", test_empty);
	g_test_add_func ("/hydraulics/hold", test_hold);
	g_test_add_func ("/hydraulics/share", test_share);
	g_test_add_func ("/hydraulics/load-check", test_load_check);
	g_test_add_func ("/hydraulics/check", test_check);
	g_test_add_func ("/hydraulics/motor", test_motor);
	g_test_add_func ("/hydraulics/accumulator", test_accumulator);
	g_test_add_func ("/hydraulics/leak", test_leak);
	g_test_add_func ("/hydraulics/pedal", test_pedal);
	g_test_add_func ("/hydraulics/air", test_air);
	g_test_add_func ("/hydraulics/torn", test_torn);
	g_test_add_func ("/hydraulics/ends", test_ends);
	g_test_add_func ("/hydraulics/friction", test_friction);
	g_test_add_func ("/hydraulics/warm", test_warm);
	g_test_add_func ("/hydraulics/ledger", test_ledger);
	g_test_add_func ("/hydraulics/random", test_random);
	g_test_add_func ("/hydraulics/small-steps", test_small_steps);
	g_test_add_func ("/hydraulics/other-way", test_other_way);
	g_test_add_func ("/hydraulics/stable", test_stable);
	g_test_add_func ("/hydraulics/slopes", test_slopes);
	g_test_add_func ("/hydraulics/state", test_state);
	g_test_add_func ("/hydraulics/damaged", test_damaged);
	g_test_add_func ("/hydraulics/refused", test_refused);
	g_test_add_func ("/hydraulics/cost", test_cost);
	return g_test_run ();
}
