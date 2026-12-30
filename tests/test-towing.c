/* test-towing.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ropes, winches, couplings, anchors and trailers, without a level.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)
#define G 9.80665

static const gfloat unturned[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

/* ==== worlds ==== */

typedef struct
{
	LrgDynamicsWorld *world;
	guint             ground;
} Field;

/* flat, or rising ahead by @slope */
static void
make_field (Field   *field,
            gdouble  slope)
{
	const gdouble angle = atan (slope);
	const gfloat  gravity[3] = { (gfloat) (-G * sin (angle)), (gfloat) (-G * cos (angle)), 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f };

	field->world = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_set_gravity (field->world, gravity, NULL));
	g_assert_true (lrg_dynamics_world_add_plane (field->world, up, 0.0f, &field->ground, NULL));
}

/* a box that slides without rubbing, unless @friction says so */
static guint
add_box (Field   *field,
         gdouble  mass,
         gdouble  x,
         gdouble  half,
         gdouble  friction)
{
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box ((gfloat) half, (gfloat) half, (gfloat) half);
	const gfloat               at[3] = { (gfloat) x, (gfloat) half, 0.0f };
	g_autoptr(GError)          error = NULL;
	guint                      body = 0;

	g_assert_true (lrg_dynamics_world_add_body (field->world, box, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) mass, at, NULL, &body, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_dynamics_world_set_body_material (field->world, body, (gfloat) friction, 0.0f, NULL));
	g_assert_true (lrg_dynamics_world_set_damping (field->world, body, 0.0f, 0.0f, NULL));
	return body;
}

static void
step (Field *field)
{
	g_assert_true (lrg_dynamics_world_step (field->world, STEP, NULL, NULL));
}

static gdouble
get_x (Field *field,
       guint  body)
{
	gfloat at[3];

	g_assert_true (lrg_dynamics_world_get_position (field->world, body, at, NULL));
	return (gdouble) at[0];
}

static gdouble
get_vx (Field *field,
        guint  body)
{
	gfloat v[3];

	g_assert_true (lrg_dynamics_world_get_linear_velocity (field->world, body, v, NULL));
	return (gdouble) v[0];
}

static void
set_vx (Field   *field,
        guint    body,
        gdouble  vx)
{
	const gfloat v[3] = { (gfloat) vx, 0.0f, 0.0f };

	g_assert_true (lrg_dynamics_world_set_linear_velocity (field->world, body, v, NULL));
}

static LrgTowLine *
tie (Field                *field,
     const LrgTowLineSpec *spec,
     guint                 body,
     gfloat                x,
     guint                 other,
     gfloat                other_x,
     gfloat                other_y)
{
	const gfloat      at[3] = { x, 0.0f, 0.0f }, there[3] = { other_x, other_y, 0.0f };
	g_autoptr(GError) error = NULL;
	LrgTowLine       *line = lrg_tow_line_new (spec, body, at, other, there, &error);

	g_assert_no_error (error);
	g_assert_true (lrg_dynamics_world_add_constraint (field->world, LRG_PHYSICS_CONSTRAINT (line), NULL, &error));
	g_assert_no_error (error);
	return line;
}

/* ==== ropes ==== */

typedef struct
{
	guint   times;
	gdouble tension, energy;
} Snap;

static void
on_snapped (LrgTowLine *line,
            gdouble     tension,
            gdouble     energy,
            Snap       *snap)
{
	(void) line;
	snap->times++;
	snap->tension = tension;
	snap->energy = energy;
}

/* it is pulled harder and harder, and breaks at its load */
static void
test_line_breaks (void)
{
	guint kind;

	for (kind = LRG_TOW_LINE_KIND_KINETIC; kind <= LRG_TOW_LINE_KIND_BAR; kind++)
	{
		Field                 field;
		LrgTowLineSpec        spec;
		g_autoptr(LrgTowLine) line = NULL;
		Snap                  snap = { 0, 0.0, 0.0 };
		gdouble               pull = 0.0, last = 0.0;
		guint                 box, i;

		make_field (&field, 0.0);
		box = add_box (&field, 1500.0, 5.5, 0.5, 0.0);
		lrg_tow_line_spec_init (&spec, (LrgTowLineKind) kind, 5.0);
		line = tie (&field, &spec, box, -0.5f, LRG_DYNAMICS_WORLD_BODY, 0.0f, 0.5f);
		g_signal_connect (line, "snapped", G_CALLBACK (on_snapped), &snap);
		for (i = 0; i < 60 * 40 && snap.times == 0; i++)
		{
			gfloat force[3] = { 0.0f, 0.0f, 0.0f };

			pull = spec.strength * i / (60.0 * 30.0);
			force[0] = (gfloat) pull;
			g_assert_true (lrg_dynamics_world_apply_force (field.world, box, force, NULL));
			step (&field);
			if (snap.times == 0)
				last = lrg_tow_line_get_tension (line);
			if (i == 60 * 15)
			{
				/* halfway: it bears the pull, and is as long as that makes it */
				g_assert_cmpfloat_with_epsilon (last, pull, 0.02 * spec.strength);
				g_assert_cmpfloat_with_epsilon (get_x (&field, box) - 0.5 - 5.0, 5.0 * spec.stretch * 0.5, 0.02 * 5.0 * spec.stretch + 1e-3);
				g_assert_cmpfloat_with_epsilon (lrg_tow_line_get_energy (line), 0.5 * last * last * 5.0 * spec.stretch / spec.strength, 0.02 * spec.strength * spec.stretch);
			}
		}
		g_assert_cmpuint (snap.times, ==, 1);
		g_assert_true (lrg_tow_line_is_snapped (line));
		g_assert_true (lrg_tow_line_is_loose (line));
		g_assert_cmpfloat_with_epsilon (snap.tension, spec.strength, 1e-3 * spec.strength);
		g_assert_cmpfloat_with_epsilon (pull, spec.strength, 0.02 * spec.strength);
		g_assert_cmpfloat_with_epsilon (snap.energy, 0.5 * spec.strength * spec.stretch * 5.0, 0.01 * spec.strength * spec.stretch * 5.0);
		g_assert_cmpfloat (lrg_tow_line_get_tension (line), ==, 0.0);
		/* and is gone */
		for (i = 0; i < 30; i++)
			step (&field);
		g_assert_cmpfloat (lrg_tow_line_get_tension (line), ==, 0.0);
		lrg_tow_line_mend (line);
		g_assert_false (lrg_tow_line_is_loose (line));
		g_object_unref (field.world);
	}
}

/* A car runs into a kinetic rope that is fast to another: what the one loses the other gets,
 * and a rope gives no energy that it did not have. */
static void
test_line_energy (void)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		static const LrgTowLineKind kinds[3] = { LRG_TOW_LINE_KIND_KINETIC, LRG_TOW_LINE_KIND_STEEL, LRG_TOW_LINE_KIND_CHAIN };
		Field                       field;
		LrgTowLineSpec              spec;
		g_autoptr(LrgTowLine)       line = NULL;
		gdouble                     most = 0.0, begins, ends, whole;
		guint                       puller, stuck, i;

		make_field (&field, 0.0);
		puller = add_box (&field, 2000.0, 0.0, 0.5, 0.0);
		stuck = add_box (&field, 1500.0, -4.0, 0.5, 0.0);
		lrg_tow_line_spec_init (&spec, kinds[k], 9.0);
		spec.strength = 400e3;
		line = tie (&field, &spec, puller, -0.5f, stuck, 0.5f, 0.0f);
		set_vx (&field, puller, 4.0);
		begins = 0.5 * 2000.0 * 16.0;
		whole = begins;
		for (i = 0; i < 60 * 6; i++)
		{
			const gdouble v = get_vx (&field, puller), w = get_vx (&field, stuck);
			const gdouble has = 0.5 * 2000.0 * v * v + 0.5 * 1500.0 * w * w + lrg_tow_line_get_energy (line);

			g_assert_cmpfloat (has, <=, whole + 1.0);
			whole = MIN (whole, has);
			most = MAX (most, lrg_tow_line_get_tension (line));
			step (&field);
		}
		ends = 2000.0 * get_vx (&field, puller) + 1500.0 * get_vx (&field, stuck);
		g_assert_cmpfloat_with_epsilon (ends, 2000.0 * 4.0, 20.0);
		g_assert_cmpfloat (get_vx (&field, stuck), >, 2.2);
		if (kinds[k] == LRG_TOW_LINE_KIND_KINETIC)
		{
			/* v sqrt (k m) with the mass that two have to each other */
			const gdouble stiff = spec.strength / (spec.stretch * spec.length), m = 2000.0 * 1500.0 / 3500.0;

			g_assert_cmpfloat (most, <, 4.0 * sqrt (stiff * m) * 1.05);
			g_assert_cmpfloat (most, >, 4.0 * sqrt (stiff * m) * 0.75);
		}
		g_assert_false (lrg_tow_line_is_snapped (line));
		g_object_unref (field.world);
	}
}

/* a pulley: half the way, twice the force; and a rope that is too short hangs loose */
static void
test_line_falls (void)
{
	Field                 field;
	LrgTowLineSpec        spec, is;
	g_autoptr(LrgTowLine) line = NULL;
	gfloat                a[3], b[3];
	guint                 box, i;

	make_field (&field, 0.0);
	box = add_box (&field, 1000.0, 5.5, 0.5, 0.0);
	lrg_tow_line_spec_init (&spec, LRG_TOW_LINE_KIND_SYNTHETIC, 10.0);
	spec.falls = 2;
	line = tie (&field, &spec, box, -0.5f, LRG_DYNAMICS_WORLD_BODY, 0.0f, 0.5f);
	for (i = 0; i < 600; i++)
	{
		const gfloat force[3] = { 20000.0f, 0.0f, 0.0f };

		g_assert_true (lrg_dynamics_world_apply_force (field.world, box, force, NULL));
		step (&field);
	}
	g_assert_cmpfloat_with_epsilon (lrg_tow_line_get_tension (line), 10000.0, 100.0);
	lrg_tow_line_get_ends (line, a, b);
	g_assert_cmpfloat_with_epsilon (a[0], 5.0, 0.1);
	g_assert_cmpfloat_with_epsilon (b[1], 0.5, 1e-6);
	lrg_tow_line_get_spec (line, &is);
	g_assert_cmpuint (is.falls, ==, 2);
	lrg_tow_line_set_length (line, 14.0);
	g_assert_cmpfloat (lrg_tow_line_get_length (line), ==, 14.0);
	step (&field);
	g_assert_cmpfloat (lrg_tow_line_get_tension (line), ==, 0.0);
	g_object_unref (field.world);
}

static void
test_line_refuses (void)
{
	const gfloat          at[3] = { 0.0f, 0.0f, 0.0f };
	Field                 field;
	LrgTowLineSpec        spec;
	g_autoptr(LrgTowLine) line = NULL, between = NULL;
	g_autoptr(GError)     error = NULL;
	guint                 box, other;

	make_field (&field, 0.0);
	box = add_box (&field, 100.0, 5.5, 0.5, 0.0);
	other = add_box (&field, 100.0, 8.5, 0.5, 0.0);
	lrg_tow_line_spec_init (&spec, LRG_TOW_LINE_KIND_STRAP, 5.0);
	g_assert_true (lrg_tow_line_spec_check (&spec, NULL));
	g_assert_null (lrg_tow_line_new (&spec, box, at, box, at, &error));
	g_assert_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_BODY);
	g_clear_error (&error);
	spec.stretch = 0.0;
	g_assert_false (lrg_tow_line_spec_check (&spec, &error));
	g_assert_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE);
	g_clear_error (&error);
	g_assert_null (lrg_tow_line_new (&spec, box, at, other, at, NULL));
	spec.stretch = 0.1;
	spec.length = NAN;
	g_assert_false (lrg_tow_line_spec_check (&spec, NULL));
	spec.length = 5.0;
	line = lrg_tow_line_new (&spec, box, at, LRG_DYNAMICS_WORLD_BODY, at, NULL);
	g_assert_false (lrg_tow_line_tighten (line, field.world, 2.0 * spec.strength, &error));
	g_assert_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE);
	g_clear_error (&error);
	between = lrg_tow_line_new (&spec, box, at, 999, at, NULL);
	g_assert_false (lrg_tow_line_tighten (between, field.world, 0.0, &error));
	g_assert_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_BODY);
	g_assert_false (lrg_tow_line_set_anchor (between, NULL));
	g_object_unref (field.world);
}

/* A load on a bed that brakes hard: loose it slides, lashed it stays. */
static void
test_line_lashes (void)
{
	gdouble slid[2];
	guint   lashed;

	for (lashed = 0; lashed < 2; lashed++)
	{
		g_autoptr(LrgPhysicsShape) deck = lrg_physics_shape_new_box (3.0f, 0.5f, 1.2f);
		const gfloat               at[3] = { 0.0f, 0.5f, 0.0f }, on[3] = { 0.0f, 1.5f, 0.0f };
		Field                      field;
		LrgTowLineSpec             spec;
		LrgTowLine                *lines[4] = { NULL };
		guint                      bed, box, i;

		make_field (&field, 0.0);
		g_assert_true (lrg_dynamics_world_add_body (field.world, deck, LRG_DYNAMICS_BODY_DYNAMIC, 8000.0f, at, NULL, &bed, NULL));
		g_assert_true (lrg_dynamics_world_set_body_material (field.world, bed, 0.3f, 0.0f, NULL));
		box = add_box (&field, 1000.0, 0.0, 0.5, 0.3);
		g_assert_true (lrg_dynamics_world_set_pose (field.world, box, on, unturned, NULL));
		lrg_tow_line_spec_init (&spec, LRG_TOW_LINE_KIND_LASHING, 1.5);
		for (i = 0; i < 4 * lashed; i++)
		{
			const gfloat      x = (i & 1) != 0 ? 1.0f : -1.0f, z = (i & 2) != 0 ? 1.0f : -1.0f;
			const gfloat      down[3] = { 1.6f * x, 0.5f, 1.1f * z }, up[3] = { 0.5f * x, 0.5f, 0.5f * z };
			g_autoptr(GError) error = NULL;

			lines[i] = lrg_tow_line_new (&spec, bed, down, box, up, &error);
			g_assert_no_error (error);
			g_assert_true (lrg_tow_line_tighten (lines[i], field.world, 3000.0, &error));
			g_assert_no_error (error);
			g_assert_true (lrg_dynamics_world_add_constraint (field.world, LRG_PHYSICS_CONSTRAINT (lines[i]), NULL, NULL));
			step (&field);
			g_assert_cmpfloat_with_epsilon (lrg_tow_line_get_tension (lines[i]), 3000.0, 900.0);
		}
		{
			const gfloat v[3] = { 15.0f, 0.0f, 0.0f };

			g_assert_true (lrg_dynamics_world_set_linear_velocity (field.world, bed, v, NULL));
			g_assert_true (lrg_dynamics_world_set_linear_velocity (field.world, box, v, NULL));
		}
		/* 0.8 g, as on a dry road */
		for (i = 0; i < 90; i++)
		{
			const gfloat brake[3] = { (gfloat) (-0.8 * 9000.0 * G + 0.3 * 9000.0 * G), 0.0f, 0.0f };

			g_assert_true (lrg_dynamics_world_apply_force (field.world, bed, brake, NULL));
			step (&field);
		}
		slid[lashed] = get_x (&field, box) - get_x (&field, bed);
		for (i = 0; i < 4; i++)
			g_clear_object (&lines[i]);
		g_object_unref (field.world);
	}
	g_test_message ("loose %.2f m, lashed %.3f m", slid[0], slid[1]);
	g_assert_cmpfloat (slid[0], >, 2.0);
	g_assert_cmpfloat (fabs (slid[1]), <, 0.1);
}

/* ==== anchors ==== */

/* the numbers of FM 5-125, and how soils stand to each other */
static void
test_anchor_table (void)
{
	LrgTowAnchorSpec spec;
	guint            i;

	/* one row of pickets in loam, three feet deep */
	lrg_tow_anchor_spec_init (&spec, LRG_TOW_ANCHOR_KIND_PICKETS, LRG_GROUND_SOIL_LOAM);
	spec.pickets = 1;
	g_assert_cmpfloat_with_epsilon (lrg_tow_anchor_spec_get_strength (&spec, 0.0) / 4.4482216, 700.0, 1.0);
	spec.pickets = 6;
	g_assert_cmpfloat_with_epsilon (lrg_tow_anchor_spec_get_strength (&spec, 0.0) / 4.4482216, 4000.0, 1.0);
	/* a log 5 feet deep pulled at 1:2, 1 square foot */
	lrg_tow_anchor_spec_init (&spec, LRG_TOW_ANCHOR_KIND_DEADMAN, LRG_GROUND_SOIL_LOAM);
	spec.depth = 5.0 * 0.3048;
	spec.width = spec.thickness = 0.3048;
	g_assert_cmpfloat_with_epsilon (lrg_tow_anchor_spec_get_strength (&spec, 26.5 * G_PI / 180.0) / 4.4482216, 3600.0, 5.0);
	g_assert_cmpfloat (lrg_tow_anchor_spec_get_travel (&spec), >, 0.1);
	/* mud holds little, whatever it is; up it holds less than along */
	for (i = LRG_TOW_ANCHOR_KIND_TREE; i <= LRG_TOW_ANCHOR_KIND_DEADMAN; i++)
	{
		LrgTowAnchorSpec mud;

		if (i == LRG_TOW_ANCHOR_KIND_ROCK)
			continue;
		lrg_tow_anchor_spec_init (&spec, (LrgTowAnchorKind) i, LRG_GROUND_SOIL_LOAM);
		lrg_tow_anchor_spec_init (&mud, (LrgTowAnchorKind) i, LRG_GROUND_SOIL_MUD);
		g_assert_cmpfloat (lrg_tow_anchor_spec_get_strength (&mud, 0.0), <, 0.7 * lrg_tow_anchor_spec_get_strength (&spec, 0.0));
		g_assert_cmpfloat (lrg_tow_anchor_spec_get_strength (&spec, 1.2), <=, lrg_tow_anchor_spec_get_strength (&spec, 0.0));
	}
	lrg_tow_anchor_spec_init (&spec, LRG_TOW_ANCHOR_KIND_ROCK, LRG_GROUND_SOIL_LOAM);
	g_assert_cmpfloat_with_epsilon (lrg_tow_anchor_spec_get_strength (&spec, 0.0), 0.6 * 2000.0 * G, 1.0);
	g_assert_cmpfloat (lrg_tow_anchor_spec_get_travel (&spec), ==, G_MAXDOUBLE);
	spec.mass = -1.0;
	g_assert_false (lrg_tow_anchor_spec_check (&spec, NULL));
	g_assert_null (lrg_tow_anchor_new (&spec, NULL));
}

/* a rope pulls harder and harder: the pickets give at their load and come out; what never
 * gives breaks the rope */
static void
test_anchor_tears_out (void)
{
	Field                   field;
	LrgTowLineSpec          rope;
	LrgTowAnchorSpec        spec, is;
	g_autoptr(LrgTowAnchor) anchor = NULL;
	g_autoptr(LrgTowLine)   line = NULL;
	Snap                    snap = { 0, 0.0, 0.0 }, out = { 0, 0.0, 0.0 };
	gdouble                 bears, most = 0.0;
	guint                   box, i;

	make_field (&field, 0.0);
	box = add_box (&field, 1500.0, 10.5, 0.5, 0.0);
	lrg_tow_line_spec_init (&rope, LRG_TOW_LINE_KIND_STEEL, 10.0);
	lrg_tow_anchor_spec_init (&spec, LRG_TOW_ANCHOR_KIND_PICKETS, LRG_GROUND_SOIL_LOAM);
	anchor = lrg_tow_anchor_new (&spec, NULL);
	bears = lrg_tow_anchor_get_strength (anchor, 0.0);
	line = tie (&field, &rope, box, -0.5f, LRG_DYNAMICS_WORLD_BODY, 0.0f, 0.5f);
	g_assert_true (lrg_tow_line_set_anchor (line, anchor));
	g_assert_true (lrg_tow_line_get_anchor (line) == anchor);
	g_signal_connect (line, "snapped", G_CALLBACK (on_snapped), &snap);
	g_signal_connect (line, "torn-out", G_CALLBACK (on_snapped), &out);
	for (i = 0; i < 60 * 30 && out.times == 0; i++)
	{
		gfloat force[3] = { 0.0f, 0.0f, 0.0f };

		force[0] = (gfloat) (2.0 * bears * i / (60.0 * 20.0));
		g_assert_true (lrg_dynamics_world_apply_force (field.world, box, force, NULL));
		step (&field);
		most = MAX (most, lrg_tow_line_get_tension (line));
		if ((gdouble) force[0] < 0.95 * bears)
			g_assert_cmpfloat (lrg_tow_anchor_get_dragged (anchor), <, 0.01);
	}
	g_assert_cmpuint (out.times, ==, 1);
	g_assert_cmpuint (snap.times, ==, 0);
	g_assert_true (lrg_tow_anchor_is_out (anchor));
	g_assert_true (lrg_tow_line_is_loose (line));
	g_assert_false (lrg_tow_line_is_snapped (line));
	g_assert_cmpfloat_with_epsilon (most, bears, 0.02 * bears);
	g_assert_cmpfloat (lrg_tow_anchor_get_strength (anchor, 0.0), ==, 0.0);
	g_assert_false (lrg_tow_anchor_drag (anchor, 1.0));
	lrg_tow_anchor_reset (anchor);
	g_assert_false (lrg_tow_anchor_is_out (anchor));
	g_assert_true (lrg_tow_anchor_drag (anchor, 1.0));
	lrg_tow_anchor_get_spec (anchor, &is);
	g_assert_cmpuint (is.pickets, ==, 2);
	g_object_unref (field.world);
}

/* a rock of 2 t is towed: it does not come loose, and slows by what it rubs */
static void
test_anchor_rock (void)
{
	Field                   field;
	LrgTowLineSpec          rope;
	LrgTowAnchorSpec        spec;
	g_autoptr(LrgTowAnchor) anchor = NULL;
	g_autoptr(LrgTowLine)   line = NULL;
	gfloat                  end[3], other[3];
	guint                   box, i;

	make_field (&field, 0.0);
	box = add_box (&field, 3000.0, 5.5, 0.5, 0.0);
	lrg_tow_line_spec_init (&rope, LRG_TOW_LINE_KIND_CHAIN, 5.0);
	lrg_tow_anchor_spec_init (&spec, LRG_TOW_ANCHOR_KIND_ROCK, LRG_GROUND_SOIL_CLAY);
	anchor = lrg_tow_anchor_new (&spec, NULL);
	line = tie (&field, &rope, box, -0.5f, LRG_DYNAMICS_WORLD_BODY, 0.0f, 0.5f);
	g_assert_true (lrg_tow_line_set_anchor (line, anchor));
	for (i = 0; i < 180; i++)
	{
		const gfloat force[3] = { 15000.0f, 0.0f, 0.0f };

		g_assert_true (lrg_dynamics_world_apply_force (field.world, box, force, NULL));
		step (&field);
	}
	/* 15 kN less 11.8 kN of rubbing, on 3 t: the rock itself has no inertia here */
	g_assert_cmpfloat_with_epsilon (get_vx (&field, box), 3.0 * (15000.0 - 0.6 * 2000.0 * G) / 3000.0, 0.35);
	lrg_tow_line_get_ends (line, end, other);
	g_assert_cmpfloat (other[0], >, 3.0f);
	g_assert_cmpfloat_with_epsilon (lrg_tow_anchor_get_dragged (anchor), (gdouble) other[0], 0.05);
	g_object_unref (field.world);
}

/* ==== winches ==== */

/* what Warn gives out for its M8000 */
static void
test_winch_table (void)
{
	static const gdouble table[5][3] = { { 0.0, 30.2, 80.0 }, { 2000.0, 14.2, 200.0 }, { 4000.0, 9.9, 285.0 }, { 6000.0, 7.3, 350.0 }, { 8000.0, 4.8, 435.0 } };
	static const gdouble layers[4] = { 8000.0, 7280.0, 6670.0, 6230.0 };
	LrgWinchSpec         spec, strong;
	gdouble              amps, was;
	guint                i;

	lrg_winch_spec_init (&spec);
	g_assert_true (lrg_winch_spec_check (&spec, NULL));
	for (i = 0; i < 5; i++)
	{
		const gdouble speed = lrg_winch_spec_get_speed (&spec, 1, table[i][0] * 4.4482216, 12.0, &amps);

		g_assert_cmpfloat_with_epsilon (speed * 60.0 / 0.3048, table[i][1], 0.02);
		g_assert_cmpfloat_with_epsilon (amps, table[i][2], 0.1);
	}
	for (i = 0; i < 4; i++)
		g_assert_cmpfloat_with_epsilon (lrg_winch_spec_get_pull (&spec, i + 1) / 4.4482216, layers[i], 0.008 * layers[i]);
	/* all of its rope on the drum, and all of it off */
	g_assert_cmpuint (lrg_winch_spec_get_layer (&spec, 0.0), >=, 4);
	g_assert_cmpuint (lrg_winch_spec_get_layer (&spec, 28.0), ==, 1);
	/* a tired battery: slower, and it stalls sooner */
	was = lrg_winch_spec_get_speed (&spec, 1, 30000.0, 12.0, NULL);
	g_assert_cmpfloat (lrg_winch_spec_get_speed (&spec, 1, 30000.0, 9.0, NULL), <, 0.65 * was);
	g_assert_cmpfloat (lrg_winch_spec_get_speed (&spec, 1, 52000.0, 12.0, NULL), >, 0.0);
	g_assert_cmpfloat (lrg_winch_spec_get_speed (&spec, 1, 54000.0, 12.0, &amps), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (amps, 600.0, 1e-9);
	g_assert_cmpfloat (lrg_winch_spec_get_speed (&spec, 1, 0.0, 0.0, NULL), ==, 0.0);
	/* by oil: the same speed until its valve opens */
	spec.volts = 0.0;
	g_assert_true (lrg_winch_spec_check (&spec, NULL));
	g_assert_cmpfloat (lrg_winch_spec_get_speed (&spec, 1, spec.pull, 1.0, NULL), ==, spec.speed);
	g_assert_cmpfloat (lrg_winch_spec_get_speed (&spec, 1, 1.11 * spec.pull, 1.0, NULL), ==, 0.0);
	lrg_winch_spec_init (&strong);
	lrg_winch_spec_scale (&strong, 90000.0);
	g_assert_true (lrg_winch_spec_check (&strong, NULL));
	g_assert_cmpfloat_with_epsilon (lrg_winch_spec_get_pull (&strong, 1), 90000.0, 1e-6);
	g_assert_cmpuint (lrg_winch_spec_get_layer (&strong, 0.0), >=, 2);
	strong.rope.kind = LRG_TOW_LINE_KIND_BAR;
	g_assert_false (lrg_winch_spec_check (&strong, NULL));
	g_assert_null (lrg_winch_new (&strong, NULL));
}

/* @share of what it can: a weight that is drawn over smooth ground against a force */
static LrgWinch *
hook (Field        *field,
      LrgWinchSpec *spec,
      guint         box,
      gfloat        x)
{
	const gfloat      at[3] = { -0.5f, 0.0f, 0.0f }, there[3] = { x, 0.5f, 0.0f };
	g_autoptr(GError) error = NULL;
	LrgWinch         *winch = lrg_winch_new (spec, &error);

	g_assert_no_error (error);
	g_assert_true (lrg_winch_hook (winch, field->world, box, at, LRG_DYNAMICS_WORLD_BODY, there, &error));
	g_assert_no_error (error);
	return winch;
}

static void
drag (Field    *field,
      LrgWinch *winch,
      guint     box,
      gdouble   against,
      gdouble   volts,
      guint     steps)
{
	guint i;

	for (i = 0; i < steps; i++)
	{
		const gfloat force[3] = { (gfloat) against, 0.0f, 0.0f };

		if (against != 0.0)
			g_assert_true (lrg_dynamics_world_apply_force (field->world, box, force, NULL));
		lrg_winch_step (winch, volts, (gdouble) STEP);
		step (field);
	}
}

/* it winds in as fast as its table says, stalls where that ends, and its brake holds */
static void
test_winch_pulls (void)
{
	Field               field;
	LrgWinchSpec        spec, is;
	g_autoptr(LrgWinch) winch = NULL;
	gdouble             x, back, amps, out;
	guint               box, layer;

	make_field (&field, 0.0);
	box = add_box (&field, 2000.0, 20.5, 0.5, 0.0);
	lrg_winch_spec_init (&spec);
	/* that which comes with it breaks before the motor stalls */
	spec.rope.strength = 90e3;
	winch = hook (&field, &spec, box, 0.0f);
	lrg_winch_get_spec (winch, &is);
	g_assert_cmpfloat (is.pull, ==, spec.pull);
	g_assert_nonnull (lrg_winch_get_line (winch));
	/* off: its brake holds */
	drag (&field, winch, box, 20000.0, 12.0, 1500);
	x = get_x (&field, box);
	drag (&field, winch, box, 20000.0, 12.0, 120);
	g_assert_cmpfloat_with_epsilon (get_x (&field, box), x, 1e-3);
	g_assert_cmpfloat (lrg_winch_get_amps (winch, NULL), ==, 0.0);
	/* on */
	lrg_winch_set_drive (winch, 1.0);
	g_assert_cmpfloat (lrg_winch_get_drive (winch), ==, 1.0);
	drag (&field, winch, box, 20000.0, 12.0, 120);
	layer = lrg_winch_spec_get_layer (&spec, lrg_winch_get_out (winch));
	x = get_x (&field, box);
	drag (&field, winch, box, 20000.0, 12.0, 120);
	g_assert_cmpfloat_with_epsilon ((x - get_x (&field, box)) / 2.0, lrg_winch_spec_get_speed (&spec, layer, 20000.0, 12.0, &amps), 0.002);
	g_assert_cmpfloat_with_epsilon (lrg_winch_get_speed (winch), (x - get_x (&field, box)) / 2.0, 0.003);
	g_assert_cmpfloat_with_epsilon (lrg_winch_get_amps (winch, &back), amps, 2.0);
	/* what it takes less what warms it is what it does */
	g_assert_cmpfloat_with_epsilon (back, 12.0 - amps * 0.020, 0.1);
	g_assert_cmpfloat (back * amps, >, 20000.0 * lrg_winch_get_speed (winch));
	g_assert_false (lrg_winch_is_stalled (winch));
	/* too much: it stands, and takes all that its resistance lets through */
	drag (&field, winch, box, 50000.0, 12.0, 240);
	g_assert_true (lrg_winch_is_stalled (winch));
	g_assert_cmpfloat_with_epsilon (lrg_winch_get_amps (winch, &back), 600.0, 1e-6);
	x = get_x (&field, box);
	drag (&field, winch, box, 50000.0, 12.0, 120);
	g_assert_cmpfloat_with_epsilon (get_x (&field, box), x, 2e-3);
	/* out under a load, and then by hand */
	lrg_winch_set_drive (winch, -1.0);
	out = lrg_winch_get_out (winch);
	drag (&field, winch, box, 5000.0, 12.0, 60);
	g_assert_cmpfloat (lrg_winch_get_out (winch), >, out + 0.1);
	g_assert_cmpfloat (lrg_winch_get_speed (winch), <, 0.0);
	lrg_winch_set_drive (winch, 0.0);
	lrg_winch_set_free (winch, TRUE);
	g_assert_true (lrg_winch_get_free (winch));
	out = lrg_winch_get_out (winch);
	drag (&field, winch, box, 1000.0, 12.0, 120);
	g_assert_cmpfloat (lrg_winch_get_out (winch), >, out + 0.5);
	lrg_winch_unhook (winch);
	g_assert_null (lrg_winch_get_line (winch));
	g_assert_cmpfloat (lrg_winch_get_out (winch), ==, 0.0);
	g_assert_cmpuint (lrg_dynamics_world_get_constraint_count (field.world), ==, 0);
	g_object_unref (field.world);
}

/* its brake slips before the rope breaks, when that is weaker */
static void
test_winch_slips (void)
{
	Field               field;
	LrgWinchSpec        spec;
	g_autoptr(LrgWinch) winch = NULL;
	guint               box;

	make_field (&field, 0.0);
	box = add_box (&field, 2000.0, 20.5, 0.5, 0.0);
	lrg_winch_spec_init (&spec);
	spec.holds = 20000.0;
	winch = hook (&field, &spec, box, 0.0f);
	drag (&field, winch, box, 30000.0, 12.0, 60);
	g_assert_cmpfloat (get_x (&field, box), >, 21.0);
	g_assert_cmpfloat (lrg_tow_line_get_tension (lrg_winch_get_line (winch)), <, 20001.0);
	g_object_unref (field.world);
}

/* too far, and too hot */
static void
test_winch_limits (void)
{
	const gfloat        at[3] = { 0.0f, 0.0f, 0.0f }, far_off[3] = { -80.0f, 0.5f, 0.0f };
	Field               field;
	LrgWinchSpec        spec;
	g_autoptr(LrgWinch) winch = NULL, hot = NULL;
	g_autoptr(GError)   error = NULL;
	guint               box, i;

	make_field (&field, 0.0);
	box = add_box (&field, 2000.0, 20.5, 0.5, 0.0);
	lrg_winch_spec_init (&spec);
	winch = lrg_winch_new (&spec, NULL);
	g_assert_false (lrg_winch_hook (winch, field.world, box, at, LRG_DYNAMICS_WORLD_BODY, far_off, &error));
	g_assert_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_REACH);
	/* never gets hot, unless it is told how much warmth it holds */
	lrg_winch_set_drive (winch, 1.0);
	for (i = 0; i < 6000; i++)
		lrg_winch_step (winch, 12.0, 0.1);
	g_assert_cmpfloat (lrg_winch_get_temperature (winch), ==, 0.0);
	spec.heat = 2250.0;
	spec.rope.strength = 90e3;
	hot = hook (&field, &spec, box, 0.0f);
	lrg_winch_set_drive (hot, 1.0);
	for (i = 0; i < 60 * 300 && !lrg_winch_is_cut_out (hot); i++)
		drag (&field, hot, box, 30000.0, 12.0, 1);
	/* some minutes at most of its load */
	g_test_message ("%.0f s, %.0f K, %.0f A, %.2f m", i / 60.0, lrg_winch_get_temperature (hot), lrg_winch_get_amps (hot, NULL), lrg_winch_get_out (hot));
	g_assert_cmpfloat (i / 60.0, >, 45.0);
	g_assert_cmpfloat (i / 60.0, <, 240.0);
	drag (&field, hot, box, 30000.0, 12.0, 2);
	g_assert_cmpfloat (lrg_winch_get_amps (hot, NULL), ==, 0.0);
	lrg_winch_set_drive (hot, 0.0);
	for (i = 0; i < 1200; i++)
		lrg_winch_step (hot, 12.0, 1.0);
	g_assert_false (lrg_winch_is_cut_out (hot));
	g_object_unref (field.world);
}

/* ==== vehicles ==== */

static const gchar *const car_text =
	"version: 1\nmass: 1500\ncenter: [0.2, 0.55, 0]\nengine: {displacement: 2.0, peak_torque: [300, 2000], peak_power: [110, 5000]}\n"
	"tows: {hitch: [-2.2, 0.42, 0]}\n"
	"axles:\n  - {along: 1.35, tire: 205/55R16, driven: true}\n  - {along: -1.35, tire: 205/55R16}\n";
static const gchar *const tractor_text =
	"version: 1\nmass: 10000\ncenter: [1.4, 1.0, 0]\ntransverse: false\n"
	"engine: {kind: diesel, displacement: 11, peak_torque: [1900, 1200], peak_power: [290, 1800]}\n"
	"tows: {hitch: [-0.4, 1.2, 0], kind: fifth-wheel}\n"
	"axles:\n  - {along: 3.2, tire: 315/80R22.5, brake: 12000, suspension: {kind: solid, track: 2.05}}\n"
	"  - {along: 0, tire: 315/80R22.5, driven: true, twin: 0.33, brake: 12000, hand_brake: 12000, paired: true, suspension: {kind: solid, track: 1.85}}\n"
	"  - {along: -1.35, tire: 315/80R22.5, driven: true, twin: 0.33, brake: 12000, hand_brake: 12000, suspension: {kind: solid, track: 1.85}}\n";
static const gchar *const semi_text =
	"version: 1\nmass: 25000\ncenter: [-4.6, 1.8, 0]\n"
	"towed: {hitch: [0, 1.2, 0], kind: fifth-wheel}\n"
	"axles:\n  - {along: -6.4, tire: 385/65R22.5, brake: 14000, suspension: {kind: solid, track: 2.0}}\n"
	"  - {along: -7.7, tire: 385/65R22.5, brake: 14000, suspension: {kind: solid, track: 2.0}}\n"
	"  - {along: -9.0, tire: 385/65R22.5, brake: 14000, suspension: {kind: solid, track: 2.0}}\n";

/* a trailer of a car, 4 m of box; @ahead: where its balance point is before its axle */
static gchar *
write_trailer (gdouble      mass,
               gdouble      ahead,
               gdouble      turns,
               const gchar *brake)
{
	return g_strdup_printf ("version: 1\nmass: %g\ncenter: [%g, 0.75, 0]\ninertia: [%g, %g, %g]\ntowed: {hitch: [3.2, 0.42, 0]%s%s}\n"
	                        "axles:\n  - {along: 0, tire: 185/80R14, brake: 1800, hand_brake: 1800, suspension: {kind: solid, track: 1.7}}\n",
	                        mass, ahead, 0.7 * turns, turns, 0.9 * turns, brake != NULL ? ", brake: " : "", brake != NULL ? brake : "");
}

typedef struct
{
	LrgMotorVehicleDef *def;
	LrgMotorVehicle    *vehicle;
	guint               body;
} Rig;

static void
put (Field       *field,
     Rig         *rig,
     const gchar *text,
     gdouble      x,
     gdouble      half_length,
     gdouble      speed)
{
	const gfloat               at[3] = { (gfloat) x, 0.0f, 0.0f }, v[3] = { (gfloat) speed, 0.0f, 0.0f };
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgPhysicsShape) hull = NULL;
	LrgMotorVehicleSpec        spec;
	gfloat                     corners[24], centre[3];
	guint                      i;

	rig->def = lrg_motor_vehicle_def_new_from_data (text, -1, "rig", &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_def_get_spec (rig->def, &spec);
	(void) lrg_motor_vehicle_def_get_mass (rig->def, centre, NULL);
	for (i = 0; i < 8; i++)
	{
		corners[3 * i] = centre[0] + (gfloat) ((i & 1) != 0 ? half_length : -half_length);
		corners[3 * i + 1] = (i & 2) != 0 ? 1.8f : 0.6f;
		corners[3 * i + 2] = (i & 4) != 0 ? 0.8f : -0.8f;
	}
	hull = lrg_physics_shape_new_convex_hull (corners, 24, 0, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_dynamics_world_add_body (field->world, hull, LRG_DYNAMICS_BODY_DYNAMIC, 1000.0f, at, NULL, &rig->body, &error));
	g_assert_true (lrg_motor_vehicle_def_prepare_body (rig->def, field->world, rig->body, &error));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (field->world, rig->body, v, NULL));
	rig->vehicle = lrg_motor_vehicle_new (&spec, &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_set_feels_others (rig->vehicle, TRUE);
	g_assert_true (lrg_motor_vehicle_attach (rig->vehicle, field->world, rig->body, &error));
	g_assert_no_error (error);
}

static void
drop (Rig *rig)
{
	lrg_motor_vehicle_detach (rig->vehicle);
	g_clear_object (&rig->vehicle);
	g_clear_object (&rig->def);
}

static LrgCoupling *
couple (Field *field,
        Rig   *ahead,
        Rig   *trailer)
{
	g_autoptr(GError) error = NULL;
	LrgCoupling      *coupling;
	LrgCouplingSpec   spec;
	LrgCouplingKind   kind;
	gfloat            at[3], there[3];

	g_assert_true (lrg_motor_vehicle_def_get_tows (ahead->def, at, &kind));
	g_assert_true (lrg_motor_vehicle_def_get_towed (trailer->def, there, &spec));
	g_assert_cmpint (kind, ==, spec.kind);
	coupling = lrg_coupling_new (&spec, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_coupling_lock (coupling, field->world, ahead->body, at, trailer->body, there, &error));
	g_assert_no_error (error);
	return coupling;
}

/* one step of both; @hands are those of the driver */
static void
drive (Field                  *field,
       Rig                    *ahead,
       Rig                    *trailer,
       LrgCoupling            *coupling,
       const LrgMotorControls *hands)
{
	LrgMotorControls led;

	memset (&led, 0, sizeof led);
	lrg_coupling_step (coupling, hands->brake, hands->hand_brake, (gdouble) STEP);
	led.brake = lrg_coupling_get_brake (coupling);
	lrg_motor_vehicle_set_controls (ahead->vehicle, hands);
	lrg_motor_vehicle_set_controls (trailer->vehicle, &led);
	step (field);
}

/* the heaviest pairs at 60 steps a second: they stand still on a slope, run straight and
 * stop, and the hitch bears what the sums say */
static void
test_rig_stands (void)
{
	guint k;

	for (k = 0; k < 2; k++)
	{
		g_autofree gchar      *light = write_trailer (750.0, 0.25, 900.0, NULL);
		const gchar           *names[2] = { "car", "truck" };
		const gdouble          nose[2] = { 750.0 * G * 0.25 / 3.2, 25000.0 * G * (7.7 - 4.6) / 7.7 };
		Field                  field;
		Rig                    ahead, trailer;
		g_autoptr(LrgCoupling) coupling = NULL;
		LrgMotorControls       hands;
		gdouble                force[3], x, went;
		guint                  i;

		make_field (&field, 0.0);
		put (&field, &ahead, k == 0 ? car_text : tractor_text, 0.0, k == 0 ? 2.1 : 2.8, 0.0);
		put (&field, &trailer, k == 0 ? light : semi_text, k == 0 ? -5.4 : -0.4, k == 0 ? 1.8 : 5.0, 0.0);
		coupling = couple (&field, &ahead, &trailer);
		memset (&hands, 0, sizeof hands);
		for (i = 0; i < 600; i++)
			drive (&field, &ahead, &trailer, coupling, &hands);
		lrg_coupling_get_force (coupling, force);
		g_test_message ("%s: %.0f N on the hitch, %.0f by the sums", names[k], -force[1], nose[k]);
		g_assert_cmpfloat_with_epsilon (-force[1], nose[k], 0.15 * nose[k] + 60.0);
		g_object_unref (field.world);
		drop (&ahead);
		drop (&trailer);
		g_clear_object (&coupling);

		/* 15 in a hundred, brakes on */
		make_field (&field, 0.15);
		put (&field, &ahead, k == 0 ? car_text : tractor_text, 0.0, k == 0 ? 2.1 : 2.8, 0.0);
		put (&field, &trailer, k == 0 ? light : semi_text, k == 0 ? -5.4 : -0.4, k == 0 ? 1.8 : 5.0, 0.0);
		coupling = couple (&field, &ahead, &trailer);
		hands.brake = 1.0;
		for (i = 0; i < 180; i++)
			drive (&field, &ahead, &trailer, coupling, &hands);
		x = get_x (&field, ahead.body);
		for (i = 0; i < 1200; i++)
			drive (&field, &ahead, &trailer, coupling, &hands);
		went = get_x (&field, ahead.body) - x;
		g_test_message ("%s: creeps %.4f m in 20 s on the slope", names[k], went);
		g_assert_cmpfloat (fabs (went), <, 0.01);
		drop (&ahead);
		drop (&trailer);
		g_object_unref (field.world);
	}
}

/* how far a rig needs from 20 m/s, with the brakes of the trailer as they are named */
static gdouble
stop_rig (gdouble      mass,
          const gchar *brake,
          gdouble     *pushed)
{
	g_autofree gchar      *text = write_trailer (mass, 0.2, mass * 1.6, brake);
	Field                  field;
	Rig                    ahead, trailer;
	g_autoptr(LrgCoupling) coupling = NULL;
	LrgMotorControls       hands;
	gdouble                x, force[3];
	guint                  i;

	make_field (&field, 0.0);
	put (&field, &ahead, car_text, 0.0, 2.1, 20.0);
	put (&field, &trailer, text, -5.4, 1.8, 20.0);
	coupling = couple (&field, &ahead, &trailer);
	memset (&hands, 0, sizeof hands);
	for (i = 0; i < 120; i++)
		drive (&field, &ahead, &trailer, coupling, &hands);
	hands.brake = 0.5;
	hands.clutch = 1.0;
	x = get_x (&field, ahead.body);
	*pushed = 0.0;
	for (i = 0; i < 1200 && get_vx (&field, ahead.body) > 0.05; i++)
	{
		drive (&field, &ahead, &trailer, coupling, &hands);
		lrg_coupling_get_force (coupling, force);
		if (i > 60 && get_vx (&field, ahead.body) > 3.0)
			*pushed = MAX (*pushed, force[0]);
	}
	x = get_x (&field, ahead.body) - x;
	drop (&ahead);
	drop (&trailer);
	g_object_unref (field.world);
	return x;
}

/* a trailer that brakes pushes less, and the rig stops sooner */
static void
test_rig_brakes (void)
{
	static const gchar *const kinds[4] = { "none", "overrun", "electric", "air" };
	gdouble                   way[4], pushed[4];
	guint                     i;

	for (i = 0; i < 4; i++)
	{
		way[i] = stop_rig (1300.0, kinds[i], &pushed[i]);
		g_test_message ("%s: %.1f m, pushed with %.0f N", kinds[i], way[i], pushed[i]);
	}
	for (i = 1; i < 4; i++)
	{
		g_assert_cmpfloat (way[i], <, 0.85 * way[0]);
		g_assert_cmpfloat (pushed[i], <, 0.5 * pushed[0]);
	}
	/* an overrun brake has to be pushed at to work */
	g_assert_cmpfloat (pushed[1], >, 0.03 * 1300.0 * G);
	/* air comes later than a magnet does */
	g_assert_cmpfloat (way[3], >, way[2]);
}

/* rad that it swings by in the end of 12 s after a push at the wheel, by what it did at
 * first: more than 1, it grows */
static gdouble
sway (gdouble speed,
      gdouble ahead_of_axle,
      gdouble turns)
{
	g_autofree gchar      *text = write_trailer (1300.0, ahead_of_axle, turns, "none");
	Field                  field;
	Rig                    ahead, trailer;
	g_autoptr(LrgCoupling) coupling = NULL;
	LrgMotorControls       hands;
	gdouble                first = 0.0, last = 0.0;
	guint                  i;

	make_field (&field, 0.0);
	put (&field, &ahead, car_text, 0.0, 2.1, speed);
	put (&field, &trailer, text, -5.4, 1.8, speed);
	coupling = couple (&field, &ahead, &trailer);
	memset (&hands, 0, sizeof hands);
	hands.clutch = 1.0;
	for (i = 0; i < 60 * 9 && lrg_coupling_is_locked (coupling); i++)
	{
		gfloat  at[3], turn[4], v[3];
		gdouble yaw = 0.0, heading;

		/* a jerk at the wheel; before and after it a driver who holds the way and little else */
		g_assert_true (lrg_dynamics_world_get_position (field.world, ahead.body, at, NULL));
		g_assert_true (lrg_dynamics_world_get_orientation (field.world, ahead.body, turn, NULL));
		g_assert_true (lrg_dynamics_world_get_linear_velocity (field.world, ahead.body, v, NULL));
		heading = 2.0 * atan2 ((gdouble) turn[1], (gdouble) turn[3]);
		hands.steer = i >= 60 && i < 75 ? 0.10 : i >= 75 && i < 90 ? -0.10 : CLAMP (0.15 * heading - 0.003 * (gdouble) at[2], -0.05, 0.05);
		{
			/* kept at its speed */
			const gfloat push[3] = { (gfloat) (2800.0 * CLAMP (2.0 * (speed - (gdouble) v[0]), 0.0, 3.0)), 0.0f, 0.0f };

			g_assert_true (lrg_dynamics_world_apply_force (field.world, ahead.body, push, NULL));
		}
		drive (&field, &ahead, &trailer, coupling, &hands);
		lrg_coupling_get_angles (coupling, &yaw, NULL, NULL);
		if (i > 90 && i < 60 * 3 + 30)
			first = MAX (first, fabs (yaw));
		if (i >= 60 * 6)
			last = MAX (last, fabs (yaw));
	}
	if (!lrg_coupling_is_locked (coupling))
		last = 10.0;
	drop (&ahead);
	drop (&trailer);
	g_object_unref (field.world);
	return last / first;
}

/* Nobody wrote it down anywhere: a trailer that is loaded badly swings itself up above
 * some speed, one that is loaded well does so later. */
static void
test_rig_sways (void)
{
	const gdouble speeds[4] = { 15.0, 25.0, 35.0, 45.0 };
	gdouble       good[4], bad[4];
	guint         i;

	for (i = 0; i < 4; i++)
	{
		/* its load low over the axle and a little ahead of it; and at both ends, behind it */
		good[i] = sway (speeds[i], 0.30, 1800.0);
		bad[i] = sway (speeds[i], -0.15, 3600.0);
		g_test_message ("%.0f km/h: well loaded %.3f, badly %.3f", 3.6 * speeds[i], good[i], bad[i]);
	}
	g_assert_cmpfloat (bad[0], <, 0.5);
	g_assert_cmpfloat (bad[3], >, 1.0);
	g_assert_cmpfloat (good[1], <, 0.5);
	for (i = 0; i < 4; i++)
		g_assert_cmpfloat (good[i], <=, bad[i] + 0.02);
}

/* Backward with the wheel straight: the smallest angle grows until the trailer stands across. */
static void
test_rig_jack_knifes (void)
{
	g_autofree gchar      *text = write_trailer (1000.0, 0.2, 1500.0, NULL);
	Field                  field;
	Rig                    ahead, trailer;
	g_autoptr(LrgCoupling) coupling = NULL;
	LrgMotorControls       hands;
	gdouble                yaw = 0.0, early = 0.0;
	guint                  i;

	make_field (&field, 0.0);
	put (&field, &ahead, car_text, 0.0, 2.1, 0.0);
	put (&field, &trailer, text, -5.4, 1.8, 0.0);
	coupling = couple (&field, &ahead, &trailer);
	memset (&hands, 0, sizeof hands);
	hands.clutch = 1.0;
	for (i = 0; i < 60 * 20 && fabs (yaw) < 1.2; i++)
	{
		gfloat turn[4], push[3] = { 0.0f, 0.0f, 0.0f };
		gfloat v[3];

		g_assert_true (lrg_dynamics_world_get_orientation (field.world, ahead.body, turn, NULL));
		g_assert_true (lrg_dynamics_world_get_linear_velocity (field.world, ahead.body, v, NULL));
		{
			const gdouble heading = 2.0 * atan2 ((gdouble) turn[1], (gdouble) turn[3]);
			const gdouble goes = (gdouble) v[0] * cos (heading) - (gdouble) v[2] * sin (heading);
			const gdouble by = CLAMP (3000.0 * (-1.5 - goes), -9000.0, 9000.0);

			push[0] = (gfloat) (by * cos (heading));
			push[2] = (gfloat) (-by * sin (heading));
		}
		g_assert_true (lrg_dynamics_world_apply_force (field.world, ahead.body, push, NULL));
		hands.steer = i > 60 && i < 120 ? 0.05 : 0.0;
		drive (&field, &ahead, &trailer, coupling, &hands);
		lrg_coupling_get_angles (coupling, &yaw, NULL, NULL);
		if (i == 200)
			early = fabs (yaw);
	}
	g_test_message ("%.3f rad after 3 s, %.2f after %.1f s", early, yaw, i / 60.0);
	g_assert_cmpfloat (early, <, 0.4);
	g_assert_cmpfloat (fabs (yaw), >=, 1.2);
	/* on to the end of its angle, where it stops and nothing jumps */
	for (i = 0; i < 300 && lrg_coupling_is_locked (coupling); i++)
	{
		gfloat v[3];

		drive (&field, &ahead, &trailer, coupling, &hands);
		lrg_coupling_get_angles (coupling, &yaw, NULL, NULL);
		g_assert_true (lrg_dynamics_world_get_linear_velocity (field.world, trailer.body, v, NULL));
		g_assert_cmpfloat (sqrt ((gdouble) (v[0] * v[0] + v[1] * v[1] + v[2] * v[2])), <, 4.0);
		g_assert_cmpfloat (fabs (yaw), <, 0.5 * G_PI + 0.05);
	}
	drop (&ahead);
	drop (&trailer);
	g_object_unref (field.world);
}

/* ==== couplings ==== */

static void
on_broken (LrgCoupling *coupling,
           guint       *times)
{
	(void) coupling;
	(*times)++;
}

/* pulled apart by two hands: it breaks where it says, its trailer brakes, and it wants to be
 * mended before it closes again */
static void
test_coupling_breaks (void)
{
	const gfloat           at[3] = { -1.0f, 0.0f, 0.0f }, there[3] = { 1.0f, 0.0f, 0.0f };
	Field                  field;
	LrgCouplingSpec        spec, is;
	g_autoptr(LrgCoupling) coupling = NULL;
	g_autoptr(GError)      error = NULL;
	gdouble                pull = 0.0, force[3] = { 0.0, 0.0, 0.0 };
	guint                  a, b, i, times = 0;

	make_field (&field, 0.0);
	a = add_box (&field, 2000.0, 0.0, 0.5, 0.0);
	b = add_box (&field, 1500.0, -2.05, 0.5, 0.0);
	lrg_coupling_spec_init (&spec, LRG_COUPLING_KIND_DRAWBAR, 2000.0, 1500.0);
	g_assert_cmpint (spec.brake, ==, LRG_COUPLING_BRAKE_OVERRUN);
	coupling = lrg_coupling_new (&spec, &error);
	g_assert_no_error (error);
	lrg_coupling_get_spec (coupling, &is);
	g_assert_cmpfloat (is.strength, ==, spec.strength);
	g_signal_connect (coupling, "broken", G_CALLBACK (on_broken), &times);
	lrg_coupling_step (coupling, 0.0, 0.0, (gdouble) STEP);
	g_assert_cmpfloat (lrg_coupling_get_brake (coupling), ==, 0.0);
	g_assert_true (lrg_coupling_lock (coupling, field.world, a, at, b, there, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_coupling_is_locked (coupling));
	/* it is 5 cm off, and closes that gently */
	for (i = 0; i < 90; i++)
	{
		lrg_coupling_step (coupling, 0.0, 0.0, (gdouble) STEP);
		step (&field);
		g_assert_cmpfloat (fabs (get_vx (&field, b)), <, 0.3);
	}
	g_assert_cmpfloat_with_epsilon (get_x (&field, a) - get_x (&field, b), 2.0, 0.005);
	/* a blow of one step, of three times what it bears: the frames take it */
	for (i = 0; i < 30; i++)
	{
		gfloat push[3] = { i == 10 ? (gfloat) (3.0 * spec.strength) : 0.0f, 0.0f, 0.0f };

		g_assert_true (lrg_dynamics_world_apply_force (field.world, a, push, NULL));
		push[0] = -push[0];
		g_assert_true (lrg_dynamics_world_apply_force (field.world, b, push, NULL));
		lrg_coupling_step (coupling, 0.0, 0.0, (gdouble) STEP);
		if (i == 11)
		{
			lrg_coupling_get_force (coupling, force);
			g_assert_cmpfloat (fabs (force[0]), >, 2.5 * spec.strength);
		}
		step (&field);
	}
	g_assert_cmpuint (times, ==, 0);
	g_assert_true (lrg_coupling_is_locked (coupling));
	for (i = 0; i < 60 * 40 && times == 0; i++)
	{
		gfloat push[3] = { 0.0f, 0.0f, 0.0f };

		pull = 1.5 * spec.strength * i / (60.0 * 30.0);
		push[0] = (gfloat) pull;
		g_assert_true (lrg_dynamics_world_apply_force (field.world, a, push, NULL));
		push[0] = -push[0];
		g_assert_true (lrg_dynamics_world_apply_force (field.world, b, push, NULL));
		lrg_coupling_step (coupling, 0.0, 0.0, (gdouble) STEP);
		if (i == 600)
			lrg_coupling_get_force (coupling, force);
		step (&field);
	}
	g_assert_cmpfloat_with_epsilon (-force[0], 1.5 * spec.strength / 3.0, 0.02 * spec.strength);
	g_assert_cmpuint (times, ==, 1);
	g_assert_cmpfloat_with_epsilon (pull, spec.strength, 0.02 * spec.strength);
	g_assert_true (lrg_coupling_is_broken (coupling));
	g_assert_false (lrg_coupling_is_locked (coupling));
	g_assert_cmpfloat (lrg_coupling_get_brake (coupling), ==, 1.0);
	g_assert_false (lrg_coupling_lock (coupling, field.world, a, at, b, there, NULL));
	lrg_coupling_mend (coupling);
	set_vx (&field, a, 1.0);
	for (i = 0; i < 60; i++)
		step (&field);
	g_assert_false (lrg_coupling_lock (coupling, field.world, a, at, b, there, &error));
	g_assert_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_REACH);
	g_object_unref (field.world);
}

/* let go at speed: the trailer stays behind and stops by itself, and the two touch each
 * other again */
static void
test_coupling_opens (void)
{
	g_autofree gchar      *text = write_trailer (1000.0, 0.2, 1500.0, "electric");
	Field                  field;
	Rig                    ahead, trailer;
	g_autoptr(LrgCoupling) coupling = NULL;
	g_autoptr(GError)      error = NULL;
	LrgMotorControls       hands;
	LrgCouplingSpec        spec;
	gfloat                 at[3], there[3];
	guint                  i;

	make_field (&field, 0.0);
	put (&field, &ahead, car_text, 0.0, 2.1, 15.0);
	put (&field, &trailer, text, -5.4, 1.8, 15.0);
	coupling = couple (&field, &ahead, &trailer);
	memset (&hands, 0, sizeof hands);
	hands.clutch = 1.0;
	for (i = 0; i < 60; i++)
		drive (&field, &ahead, &trailer, coupling, &hands);
	lrg_coupling_unlock (coupling);
	g_assert_false (lrg_coupling_is_locked (coupling));
	for (i = 0; i < 60 * 6; i++)
		drive (&field, &ahead, &trailer, coupling, &hands);
	g_assert_cmpfloat (get_vx (&field, trailer.body), <, 0.1);
	g_assert_cmpfloat (get_vx (&field, ahead.body), >, 11.0);
	/* a trailer hangs on one thing at a time, and on nothing that is turned over */
	(void) lrg_motor_vehicle_def_get_tows (ahead.def, at, NULL);
	(void) lrg_motor_vehicle_def_get_towed (trailer.def, there, &spec);
	g_assert_false (lrg_coupling_lock (coupling, field.world, ahead.body, at, ahead.body, there, &error));
	g_assert_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_BODY);
	drop (&ahead);
	drop (&trailer);
	g_object_unref (field.world);
}

/* The three angles, each to its end: soft at it, and torn beyond what it bears.  A plate
 * nods also when the trailer stands across. */
static void
test_coupling_angles (void)
{
	guint axis;

	for (axis = 0; axis < 3; axis++)
	{
		const gfloat           none[3] = { 0.0f, 0.0f, 0.0f }, place[3] = { 0.0f, 3.0f, 0.0f };
		Field                  field;
		LrgCouplingSpec        spec;
		g_autoptr(LrgCoupling) coupling = NULL;
		g_autoptr(GError)      error = NULL;
		gdouble                is[3], most[3];
		gfloat                 turn[3] = { 0.0f, 0.0f, 0.0f };
		guint                  a, b, i;

		make_field (&field, 0.0);
		g_assert_true (lrg_dynamics_world_set_gravity (field.world, none, NULL));
		a = add_box (&field, 5000.0, 0.0, 0.5, 0.0);
		b = add_box (&field, 2000.0, 0.0, 0.5, 0.0);
		g_assert_true (lrg_dynamics_world_set_pose (field.world, a, place, unturned, NULL));
		g_assert_true (lrg_dynamics_world_set_pose (field.world, b, place, unturned, NULL));
		lrg_coupling_spec_init (&spec, LRG_COUPLING_KIND_FIFTH_WHEEL, 5000.0, 2000.0);
		most[0] = spec.yaw;
		most[1] = spec.pitch;
		most[2] = spec.roll;
		coupling = lrg_coupling_new (&spec, NULL);
		g_assert_true (lrg_coupling_lock (coupling, field.world, a, none, b, none, &error));
		g_assert_no_error (error);
		/* yaw about up, pitch about right, roll about ahead: half of what it bears, for long */
		g_assert_true (lrg_dynamics_world_set_damping (field.world, a, 0.0f, 8.0f, NULL));
		g_assert_true (lrg_dynamics_world_set_damping (field.world, b, 0.0f, 8.0f, NULL));
		for (i = 0; i < 1800; i++)
		{
			gfloat back[3];

			turn[axis == 0 ? 1 : axis == 1 ? 2 : 0] = (gfloat) (0.5 * spec.moment * MIN (i / 1500.0, 1.0));
			back[0] = -turn[0];
			back[1] = -turn[1];
			back[2] = -turn[2];
			g_assert_true (lrg_dynamics_world_apply_torque (field.world, b, turn, NULL));
			g_assert_true (lrg_dynamics_world_apply_torque (field.world, a, back, NULL));
			lrg_coupling_step (coupling, 0.0, 0.0, (gdouble) STEP);
			step (&field);
		}
		g_assert_true (lrg_coupling_is_locked (coupling));
		{
			lrg_coupling_get_angles (coupling, &is[0], &is[1], &is[2]);
			g_test_message ("axis %u stops at %.3f of %.3f rad", axis, is[axis], most[axis]);
			g_assert_cmpfloat_with_epsilon (is[axis], most[axis] + 0.015, 0.008);
			for (i = 0; i < 60; i++)
			{
				gfloat more[3] = { 3.0f * turn[0], 3.0f * turn[1], 3.0f * turn[2] }, back[3];

				back[0] = -more[0];
				back[1] = -more[1];
				back[2] = -more[2];
				g_assert_true (lrg_dynamics_world_apply_torque (field.world, b, more, NULL));
				g_assert_true (lrg_dynamics_world_apply_torque (field.world, a, back, NULL));
				step (&field);
				lrg_coupling_step (coupling, 0.0, 0.0, (gdouble) STEP);
			}
			g_assert_true (lrg_coupling_is_broken (coupling));
		}
		g_object_unref (field.world);
	}
}

static void
test_coupling_refuses (void)
{
	LrgCouplingSpec spec;

	lrg_coupling_spec_init (&spec, LRG_COUPLING_KIND_BALL, 1500.0, 600.0);
	g_assert_cmpint (spec.brake, ==, LRG_COUPLING_BRAKE_NONE);
	g_assert_true (lrg_coupling_spec_check (&spec, NULL));
	spec.yaw = 0.0;
	g_assert_false (lrg_coupling_spec_check (&spec, NULL));
	g_assert_null (lrg_coupling_new (&spec, NULL));
	lrg_coupling_spec_init (&spec, LRG_COUPLING_KIND_BALL, 1500.0, 1000.0);
	spec.push_full = spec.push_least;
	g_assert_false (lrg_coupling_spec_check (&spec, NULL));
	lrg_coupling_spec_init (&spec, LRG_COUPLING_KIND_FIFTH_WHEEL, 10000.0, 25000.0);
	g_assert_cmpint (spec.brake, ==, LRG_COUPLING_BRAKE_AIR);
	/* another way to brake has another delay, and changes nothing else */
	{
		const gdouble strength = spec.strength, delay = spec.delay;

		lrg_coupling_spec_set_brake (&spec, LRG_COUPLING_BRAKE_ELECTRIC);
		g_assert_cmpint (spec.brake, ==, LRG_COUPLING_BRAKE_ELECTRIC);
		g_assert_cmpfloat (spec.delay, <, delay);
		g_assert_cmpfloat (spec.strength, ==, strength);
	}
}

/* The springs of a trailer carry what does not lie on the hitch: the lever says how much */
static void
test_rig_fits (void)
{
	g_autofree gchar             *text = write_trailer (1000.0, 0.2, 1500.0, NULL);
	g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (text, -1, "trailer", NULL);
	g_autoptr(GError)             error = NULL;
	LrgMotorVehicleSpec           over, ahead, same;

	g_assert_nonnull (def);
	lrg_motor_vehicle_def_get_spec (def, &over);
	ahead = over;
	/* its balance point over the axle, then a tenth of the way to the hitch */
	g_assert_true (lrg_motor_vehicle_spec_fit_towed (&over, 1000.0, 0.0, 3.2, 1.4, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_motor_vehicle_spec_fit_towed (&ahead, 1000.0, 0.32, 3.2, 1.4, &error));
	g_assert_no_error (error);
	/* a tenth less in all; the springs do not carry the wheels, which stay as heavy */
	{
		const gdouble wheels = 2.0 * over.axles[0].suspension.wheel_mass;

		g_assert_cmpfloat (wheels, >, 0.0);
		g_assert_cmpfloat_with_epsilon (ahead.axles[0].suspension.rate / over.axles[0].suspension.rate, (900.0 - wheels) / (1000.0 - wheels), 0.001);
	}
	/* beyond its hitch it would not stand, and nothing is changed */
	same = ahead;
	g_assert_false (lrg_motor_vehicle_spec_fit_towed (&ahead, 1000.0, 5.0, 3.2, 1.4, &error));
	g_assert_nonnull (error);
	g_assert_cmpmem (&ahead, sizeof ahead, &same, sizeof same);
}

/* ==== the underside ==== */

/* A bump under the middle of the rear axle: with a housing the car lies on it, and has to be
 * dragged; without one nothing is there.  @load: N on the housing at most. */
static gdouble
ride_over (gdouble  housing,
           gdouble  speed,
           gdouble *load)
{
	g_autofree gchar *text = g_strdup_printf (
		"version: 1\nmass: 1800\ncenter: [0.0, 0.7, 0]\ntransverse: false\naxles:\n"
		"  - {along: 1.35, tire: 235/75R15, housing: %g, suspension: {kind: solid, track: 1.5}}\n"
		"  - {along: -1.35, tire: 235/75R15, housing: %g, suspension: {kind: solid, track: 1.5}}\n", housing, housing);
	g_autoptr(LrgPhysicsShape) bump = lrg_physics_shape_new_box (0.6f, 0.15f, 0.3f);
	const gfloat               at[3] = { 5.0f, 0.15f, 0.0f };
	Field                      field;
	Rig                        car;
	LrgMotorControls           hands;
	gdouble                    v;
	guint                      rock, i;

	make_field (&field, 0.0);
	g_assert_true (lrg_dynamics_world_add_body (field.world, bump, LRG_DYNAMICS_BODY_STATIC, 0.0f, at, NULL, &rock, NULL));
	put (&field, &car, text, 0.0, 2.0, speed);
	memset (&hands, 0, sizeof hands);
	hands.clutch = 1.0;
	lrg_motor_vehicle_set_controls (car.vehicle, &hands);
	*load = 0.0;
	for (i = 0; i < 60 * 4; i++)
	{
		step (&field);
		*load = MAX (*load, MAX (lrg_motor_vehicle_get_housing_load (car.vehicle, 0), lrg_motor_vehicle_get_housing_load (car.vehicle, 1)));
	}
	v = get_vx (&field, car.body);
	drop (&car);
	g_object_unref (field.world);
	return v;
}

static void
test_underside (void)
{
	gdouble free_load, load, slow_load;
	gdouble over = ride_over (0.0, 5.0, &free_load);
	gdouble rubs = ride_over (0.14, 5.0, &load);
	gdouble hangs = ride_over (0.14, 1.5, &slow_load);

	g_test_message ("free %.2f m/s; it rubs: %.2f m/s, %.0f N; slowly: %.3f m/s, %.0f N", over, rubs, load, hangs, slow_load);
	g_assert_cmpfloat (free_load, ==, 0.0);
	g_assert_cmpfloat (over, >, 4.4);
	g_assert_cmpfloat (load, >, 2000.0);
	g_assert_cmpfloat (rubs, <, over - 0.3);
	/* it hangs there, and does not creep off */
	g_assert_cmpfloat (fabs (hangs), <, 0.01);
}

/* ==== state ==== */

/* the state of all in one buffer */
static void
write_all (LrgStateBuffer *buffer,
           LrgSimStateful **parts,
           guint            n)
{
	guint i;

	for (i = 0; i < n; i++)
		lrg_sim_stateful_save_state (parts[i], buffer);
}

typedef struct
{
	Field        field;
	Rig          ahead, trailer;
	LrgCoupling *coupling;
	LrgWinch    *winch;
} Scene;

/* a car with a trailer that winches itself along by a row of pickets */
static void
make_scene (Scene *scene)
{
	g_autofree gchar       *text = write_trailer (1000.0, 0.2, 1500.0, "overrun");
	const gfloat            at[3] = { 2.2f, 0.5f, 0.0f }, there[3] = { 22.0f, 0.3f, 2.0f };
	g_autoptr(LrgTowAnchor) anchor = NULL;
	g_autoptr(GError)       error = NULL;
	LrgTowAnchorSpec        holds;
	LrgWinchSpec            spec;

	make_field (&scene->field, 0.05);
	put (&scene->field, &scene->ahead, car_text, 0.0, 2.1, 2.0);
	put (&scene->field, &scene->trailer, text, -5.4, 1.8, 2.0);
	scene->coupling = couple (&scene->field, &scene->ahead, &scene->trailer);
	lrg_winch_spec_init (&spec);
	spec.heat = 2250.0;
	scene->winch = lrg_winch_new (&spec, NULL);
	g_assert_true (lrg_winch_hook (scene->winch, scene->field.world, scene->ahead.body, at, LRG_DYNAMICS_WORLD_BODY, there, &error));
	g_assert_no_error (error);
	lrg_tow_anchor_spec_init (&holds, LRG_TOW_ANCHOR_KIND_PICKETS, LRG_GROUND_SOIL_LOAM);
	holds.pickets = 1;
	anchor = lrg_tow_anchor_new (&holds, NULL);
	g_assert_true (lrg_tow_line_set_anchor (lrg_winch_get_line (scene->winch), anchor));
	lrg_winch_set_drive (scene->winch, 1.0);
}

static void
free_scene (Scene *scene)
{
	drop (&scene->ahead);
	drop (&scene->trailer);
	g_clear_object (&scene->coupling);
	g_clear_object (&scene->winch);
	g_clear_object (&scene->field.world);
}

static void
run_scene (Scene *scene,
           guint  from,
           guint  to)
{
	guint i;

	for (i = from; i < to; i++)
	{
		LrgMotorControls hands;

		memset (&hands, 0, sizeof hands);
		hands.clutch = 1.0;
		hands.brake = i % 200 > 150 ? 0.4 : 0.0;
		hands.steer = i % 170 > 100 ? 0.2 : 0.0;
		lrg_winch_step (scene->winch, 12.4, (gdouble) STEP);
		drive (&scene->field, &scene->ahead, &scene->trailer, scene->coupling, &hands);
	}
}

static void
list_scene (Scene           *scene,
            LrgSimStateful **parts)
{
	parts[0] = LRG_SIM_STATEFUL (scene->ahead.vehicle);
	parts[1] = LRG_SIM_STATEFUL (scene->trailer.vehicle);
	parts[2] = LRG_SIM_STATEFUL (scene->coupling);
	parts[3] = LRG_SIM_STATEFUL (scene->winch);
}

/* Saved in the middle, and taken over by others that hang on the same bodies: they go on
 * to the bit. */
static void
test_state_goes_on (void)
{
	guint when;

	for (when = 40; when <= 400; when += 90)
	{
		g_autoptr(LrgStateBuffer) one = lrg_state_buffer_new (), other = lrg_state_buffer_new (), saved = lrg_state_buffer_new ();
		LrgSimStateful           *parts[4];
		Scene                     a, b;
		gfloat                    p[3], q[3];
		guint                     i;

		make_scene (&a);
		run_scene (&a, 0, 600);
		list_scene (&a, parts);
		write_all (one, parts, 4);

		make_scene (&b);
		run_scene (&b, 0, when);
		list_scene (&b, parts);
		write_all (saved, parts, 4);
		{
			/* new objects in the place of the old ones; the world and its bodies stay */
			g_autoptr(LrgTowAnchor) anchor = NULL;
			g_autoptr(GError)       error = NULL;
			LrgMotorVehicleSpec     spec;
			LrgWinchSpec            winch;
			LrgTowAnchorSpec        holds;
			LrgCouplingSpec         closes;
			LrgCoupling            *coupling;
			gfloat                  at[3], there[3];
			const gfloat            leaves[3] = { 2.2f, 0.5f, 0.0f }, hooks[3] = { 22.0f, 0.3f, 2.0f };
			Rig                    *rigs[2];

			rigs[0] = &b.ahead;
			rigs[1] = &b.trailer;
			lrg_coupling_get_spec (b.coupling, &closes);
			g_clear_object (&b.coupling);
			g_clear_object (&b.winch);
			for (i = 0; i < 2; i++)
			{
				lrg_motor_vehicle_def_get_spec (rigs[i]->def, &spec);
				lrg_motor_vehicle_detach (rigs[i]->vehicle);
				g_object_unref (rigs[i]->vehicle);
				rigs[i]->vehicle = lrg_motor_vehicle_new (&spec, NULL);
				g_assert_true (lrg_motor_vehicle_attach (rigs[i]->vehicle, b.field.world, rigs[i]->body, NULL));
			}
			(void) lrg_motor_vehicle_def_get_tows (b.ahead.def, at, NULL);
			(void) lrg_motor_vehicle_def_get_towed (b.trailer.def, there, NULL);
			coupling = lrg_coupling_new (&closes, NULL);
			g_assert_true (lrg_coupling_lock (coupling, b.field.world, b.ahead.body, at, b.trailer.body, there, &error));
			g_assert_no_error (error);
			b.coupling = coupling;
			lrg_winch_spec_init (&winch);
			winch.heat = 2250.0;
			b.winch = lrg_winch_new (&winch, NULL);
			g_assert_true (lrg_winch_hook (b.winch, b.field.world, b.ahead.body, leaves, LRG_DYNAMICS_WORLD_BODY, hooks, &error));
			g_assert_no_error (error);
			lrg_tow_anchor_spec_init (&holds, LRG_TOW_ANCHOR_KIND_PICKETS, LRG_GROUND_SOIL_LOAM);
			holds.pickets = 1;
			anchor = lrg_tow_anchor_new (&holds, NULL);
			g_assert_true (lrg_tow_line_set_anchor (lrg_winch_get_line (b.winch), anchor));
			list_scene (&b, parts);
			lrg_state_buffer_rewind (saved);
			for (i = 0; i < 4; i++)
			{
				g_assert_true (lrg_sim_stateful_load_state (parts[i], saved, &error));
				g_assert_no_error (error);
			}
			g_assert_cmpuint (lrg_state_buffer_get_remaining (saved), ==, 0);
		}
		run_scene (&b, when, 600);
		list_scene (&b, parts);
		write_all (other, parts, 4);
		g_assert_true (lrg_dynamics_world_get_position (a.field.world, a.trailer.body, p, NULL));
		g_assert_true (lrg_dynamics_world_get_position (b.field.world, b.trailer.body, q, NULL));
		g_assert_cmpfloat (p[0], ==, q[0]);
		g_assert_cmpfloat (p[2], ==, q[2]);
		g_assert_cmpuint (lrg_state_buffer_checksum (one), ==, lrg_state_buffer_checksum (other));
		free_scene (&a);
		free_scene (&b);
	}
}

/* Bytes that were damaged: refused, or they are numbers that can be; never a crash, and what
 * was refused has changed nothing. */
static void
test_state_hostile (void)
{
	Scene                     scene;
	LrgSimStateful           *parts[4];
	g_autoptr(GRand)          rand = g_rand_new_with_seed (49);
	guint                     p, round, refused = 0;

	make_scene (&scene);
	run_scene (&scene, 0, 200);
	list_scene (&scene, parts);
	for (p = 2; p < 4; p++)
	{
		g_autoptr(LrgStateBuffer) good = lrg_state_buffer_new ();
		const guint8             *data;
		gsize                     size;

		lrg_sim_stateful_save_state (parts[p], good);
		data = lrg_state_buffer_get_data (good, &size);
		for (round = 0; round < 1500; round++)
		{
			g_autofree guint8        *bytes = g_memdup2 (data, size);
			gsize                     keeps = round % 3 == 0 ? (gsize) g_rand_int_range (rand, 0, (gint32) size) : size;
			g_autoptr(GBytes)         as = NULL;
			g_autoptr(LrgStateBuffer) bad = NULL;
			g_autoptr(LrgStateBuffer) before = lrg_state_buffer_new (), after = lrg_state_buffer_new ();
			g_autoptr(GError)         error = NULL;
			guint                     i;

			for (i = 0; i < 1 + round % 4 && size > 0; i++)
				bytes[g_rand_int_range (rand, 0, (gint32) size)] = (guint8) (round % 2 == 0 ? 0xff : g_rand_int_range (rand, 0, 256));
			as = g_bytes_new (bytes, keeps);
			bad = lrg_state_buffer_new_from_bytes (as);
			lrg_sim_stateful_save_state (parts[p], before);
			if (lrg_sim_stateful_load_state (parts[p], bad, &error))
			{
				/* back to what is known */
				lrg_state_buffer_rewind (good);
				if (p == 2 && !lrg_coupling_is_locked (scene.coupling))
				{
					/* it said that there was no trailer */
					lrg_coupling_mend (scene.coupling);
					free_scene (&scene);
					make_scene (&scene);
					run_scene (&scene, 0, 200);
					list_scene (&scene, parts);
				}
				g_assert_true (lrg_sim_stateful_load_state (parts[p], good, NULL));
				continue;
			}
			refused++;
			g_assert_nonnull (error);
			lrg_sim_stateful_save_state (parts[p], after);
			if (p == 2)
				g_assert_cmpuint (lrg_state_buffer_checksum (before), ==, lrg_state_buffer_checksum (after));
		}
	}
	g_assert_cmpuint (refused, >, 1000);
	run_scene (&scene, 200, 260);
	free_scene (&scene);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/towing/line/breaks", test_line_breaks);
	g_test_add_func ("/towing/line/energy", test_line_energy);
	g_test_add_func ("/towing/line/falls", test_line_falls);
	g_test_add_func ("/towing/line/refuses", test_line_refuses);
	g_test_add_func ("/towing/line/lashes", test_line_lashes);
	g_test_add_func ("/towing/anchor/table", test_anchor_table);
	g_test_add_func ("/towing/anchor/tears-out", test_anchor_tears_out);
	g_test_add_func ("/towing/anchor/rock", test_anchor_rock);
	g_test_add_func ("/towing/winch/table", test_winch_table);
	g_test_add_func ("/towing/winch/pulls", test_winch_pulls);
	g_test_add_func ("/towing/winch/slips", test_winch_slips);
	g_test_add_func ("/towing/winch/limits", test_winch_limits);
	g_test_add_func ("/towing/rig/fits", test_rig_fits);
	g_test_add_func ("/towing/rig/stands", test_rig_stands);
	g_test_add_func ("/towing/rig/brakes", test_rig_brakes);
	g_test_add_func ("/towing/rig/sways", test_rig_sways);
	g_test_add_func ("/towing/rig/jack-knifes", test_rig_jack_knifes);
	g_test_add_func ("/towing/coupling/breaks", test_coupling_breaks);
	g_test_add_func ("/towing/coupling/opens", test_coupling_opens);
	g_test_add_func ("/towing/coupling/angles", test_coupling_angles);
	g_test_add_func ("/towing/coupling/refuses", test_coupling_refuses);
	g_test_add_func ("/towing/underside", test_underside);
	g_test_add_func ("/towing/state/goes-on", test_state_goes_on);
	g_test_add_func ("/towing/state/hostile", test_state_hostile);
	return g_test_run ();
}
