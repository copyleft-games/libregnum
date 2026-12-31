/* test-stride.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgStride: its laws beside measured ones, feet that stay where they are, stairs, slips on
 * ice and in mud, and its state.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define DT   (1.0 / 60.0)
#define LEG  (0.915)
#define MASS (80.0)
#define G    (9.80665)

typedef struct
{
	gdouble  slope;
	gdouble  tread;         /* of stairs, m; 0 for none */
	gdouble  riser;
	gdouble  friction;
	gboolean ice;
	gint     soil;          /* or -1 */
	gboolean hole;
	gdouble  thickness;     /* of the soil; 0: no end */
	gint     under;         /* the soil under it, 0: firm */
} Land;

static gboolean
find_land (gdouble          x,
           gdouble          y,
           gdouble          z,
           LrgStrideGround *ground,
           gpointer         user_data)
{
	const Land *land = user_data;

	(void) y;
	(void) z;
	if (land->hole)
		return FALSE;
	ground->height = land->tread > 0.0 ? floor (x / land->tread) * land->riser : land->slope * x;
	ground->normal[0] = land->tread > 0.0 ? 0.0 : -land->slope;
	ground->normal[1] = 1.0;
	if (land->friction > 0.0)
		ground->friction = ground->friction_wet = land->friction;
	ground->ice = land->ice;
	if (land->soil >= 0)
	{
		ground->soft = TRUE;
		lrg_ground_soil_init (&ground->soil, (LrgGroundSoilKind) land->soil);
		ground->thickness = land->thickness;
		ground->under_soft = land->under > 0;
		if (land->under > 0)
			lrg_ground_soil_init (&ground->under, (LrgGroundSoilKind) land->under);
	}
	return TRUE;
}

static LrgStride *
make (LrgFootwearKind kind,
      Land           *land)
{
	g_autoptr(LrgFootwear) shoe = NULL;
	LrgFootwearSpec        spec;
	LrgStride             *stride = lrg_stride_new (LEG, MASS);

	lrg_footwear_spec_init (&spec, kind);
	shoe = lrg_footwear_new (&spec, NULL);
	lrg_stride_set_footwear (stride, shoe);
	g_assert_true (lrg_stride_get_footwear (stride) == shoe);
	if (land != NULL)
		lrg_stride_set_ground (stride, find_land, land, NULL);
	lrg_stride_place (stride, 0.0, 0.0, 0.0, 0.0);
	return stride;
}

/* where the body is at @x */
static gdouble
height_at (const Land *land,
           gdouble     x)
{
	if (land == NULL)
		return 0.0;
	return land->tread > 0.0 ? (x / land->tread - 0.5) * land->riser : land->slope * x;
}

/* The strides that our people walk and run with, made by eye long before, are those of the law. */
static void
test_laws (void)
{
	static const struct { gdouble speed; gdouble stride; const gchar *name; } clips[] = { { 0.68, 0.816, "stroll" }, { 1.30, 1.326, "walk" }, { 2.70, 1.944, "run" } };
	const gdouble duties[] = { 0.3, 0.45, 0.58, 0.63 };
	guint         i, k, care;

	for (i = 0; i < G_N_ELEMENTS (clips); i++)
		physics_check ("walking", physics_words ("Stride of a %s, %.2f m/s", clips[i].name, clips[i].speed), "our animation, made by eye", "m", clips[i].stride,
		               lrg_stride_get_length (LEG, clips[i].speed), 0.06 * clips[i].stride);
	g_assert_cmpfloat (lrg_stride_get_length (LEG, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_stride_get_length (LEG, NAN), ==, 0.0);
	/* both feet together bear the weight over a stride */
	for (i = 0; i < G_N_ELEMENTS (duties); i++)
		for (care = 0; care < 2; care++)
		{
			gdouble sum = 0.0;

			for (k = 0; k < 10000; k++)
				sum += 2.0 * duties[i] * lrg_stride_get_force (duties[i], (k + 0.5) / 10000.0, care) / 10000.0;
			g_assert_cmpfloat_with_epsilon (sum, 1.0, 1e-6);
		}
	g_assert_cmpfloat (lrg_stride_get_force (0.6, 0.0, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_stride_get_force (0.6, 1.0, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_stride_get_force (0.0, 0.5, 0.0), ==, 0.0);
	/* the saddle of a walk, and one hump of a run */
	g_assert_cmpfloat (lrg_stride_get_force (0.62, 0.5, 0.0), <, 0.85 * lrg_stride_get_force (0.62, 0.25, 0.0));
	g_assert_cmpfloat (lrg_stride_get_force (0.35, 0.5, 0.0), >, lrg_stride_get_force (0.35, 0.25, 0.0));
	/* care shifts the weight without a hump */
	g_assert_cmpfloat (lrg_stride_get_force (0.62, 0.15, 1.0), <, lrg_stride_get_force (0.62, 0.15, 0.0));
}

/* On a flat floor: who bears what, and feet that are down stay where they are. */
static void
test_flat (void)
{
	const gdouble speeds[] = { 0.4, 0.7, 1.3, 2.0, 2.7, 4.0 };
	guint         i, k, t;

	for (i = 0; i < G_N_ELEMENTS (speeds); i++)
	{
		g_autoptr(LrgStride) stride = make (LRG_FOOTWEAR_KIND_BOOT, NULL);
		LrgStrideReading     now;
		LrgStrideFoot        feet[2], was[2];
		gdouble              x = 0.0, peak = 0.0, sum = 0.0, along = 0.0;
		guint                n = 0, steps = 0, air = 0;

		memset (was, 0, sizeof was);
		for (t = 0; t < 1500; t++)
		{
			x += speeds[i] * DT;
			lrg_stride_step (stride, x, 0.0, 0.0, 0.0, DT);
			for (k = 0; k < 2; k++)
			{
				g_assert_true (lrg_stride_get_foot (stride, k, &feet[k]));
				if (feet[k].down && was[k].down)
				{
					g_assert_cmpfloat (feet[k].at[0], ==, was[k].at[0]);
					g_assert_cmpfloat (feet[k].at[2], ==, was[k].at[2]);
					g_assert_cmpfloat (feet[k].at[1], ==, 0.0);
				}
				else if (!feet[k].down)
					g_assert_cmpfloat (feet[k].at[1], >=, 0.0);
				/* left is on the left */
				g_assert_cmpfloat (k == 0 ? feet[k].at[2] : -feet[k].at[2], <, -0.05);
				if (t > 300)
				{
					steps += feet[k].down && !was[k].down;
					peak = MAX (peak, feet[k].load);
					sum += feet[k].load;
					if (feet[k].load > 0.25 * MASS * G)
						along = MAX (along, hypot (feet[k].push[0], feet[k].push[1]) / feet[k].load);
				}
			}
			air += t > 300 && !feet[0].down && !feet[1].down;
			n += t > 300;
			memcpy (was, feet, sizeof was);
		}
		lrg_stride_read (stride, &now);
		g_test_message ("%.1f m/s: stride %.2f m, peak %.2f, mean %.3f of the weight, %.2f along, %u steps", speeds[i], now.stride, peak / (MASS * G), sum / n / (MASS * G), along, steps);
		g_assert_cmpfloat_with_epsilon (now.speed, speeds[i], 1e-3);
		g_assert_cmpfloat_with_epsilon (sum / n / (MASS * G), 1.0, 0.02);
		g_assert_cmpfloat (fabs (steps - 1199 * DT * speeds[i] / now.stride * 2.0), <=, 1.5);
		g_assert_true (now.runs == (speeds[i] > 2.2));
		g_assert_true ((air > 0) == now.runs);
		g_assert_cmpuint (now.slips, ==, 0);
		g_assert_false (now.falls);
		g_assert_cmpfloat (now.gives, ==, 1.0);
		if (speeds[i] == 1.3)
		{
			physics_check ("walking", "Peak of the force on a foot, 1.3 m/s", "force plates, 1.1 to 1.2", "of the weight", 1.13, peak / (MASS * G), 0.08);
			physics_check ("walking", "What a walk needs of friction, 1.3 m/s", "Redfern et al. 2001", "", 0.20, along, 0.03);
		}
		if (speeds[i] == 2.7)
			physics_check ("walking", "Peak of the force on a foot, 2.7 m/s", "Alexander, pi / (4 duty)", "of the weight", G_PI / (4.0 * 0.35), peak / (MASS * G), 0.1);
	}
}

/* Each foot is all on one tread, and goes over the edge between. */
static void
test_stairs (void)
{
	Land                 land = { 0.0, 0.30, 0.17, 0.0, FALSE, -1, FALSE, 0.0, 0 };
	g_autoptr(LrgStride) stride = make (LRG_FOOTWEAR_KIND_BOOT, &land);
	LrgStrideFoot        foot;
	gdouble              x = 0.15, y;
	guint                t, k;
	guint                on = 0;

	for (t = 0; t < 1500; t++)
	{
		x += (t < 900 ? 0.45 : -0.0) * DT;
		y = height_at (&land, x);
		lrg_stride_step (stride, x, y, 0.0, 0.0, DT);
		for (k = 0; k < 2 && t > 60; k++)
		{
			gdouble tread;

			lrg_stride_get_foot (stride, k, &foot);
			tread = floor (foot.at[0] / 0.30) * 0.17;
			if (foot.down)
			{
				g_assert_cmpfloat_with_epsilon (foot.at[1], tread, 1e-9);
				/* the ball of it at least */
				g_assert_cmpfloat (fabs (fmod (foot.at[0], 0.30) - 0.15), <, 0.13);
				on++;
			}
			else
				g_assert_cmpfloat (foot.at[1], >=, tread - 1e-9);
		}
	}
	g_assert_cmpuint (on, >, 1000);
}

/* Who stands and turns puts the feet round, one at a time. */
static void
test_stand (void)
{
	g_autoptr(LrgStride) stride = make (LRG_FOOTWEAR_KIND_TENNIS, NULL);
	LrgStrideFoot        feet[2];
	LrgStrideReading     now;
	guint                t, moved = 0;

	for (t = 0; t < 600; t++)
	{
		lrg_stride_step (stride, 0.0, 0.0, 0.0, MIN (t * DT, 1.5), DT);
		lrg_stride_get_foot (stride, 0, &feet[0]);
		lrg_stride_get_foot (stride, 1, &feet[1]);
		g_assert_true (feet[0].down || feet[1].down);
		moved += !feet[0].down || !feet[1].down;
	}
	lrg_stride_read (stride, &now);
	g_assert_cmpfloat (now.stride, ==, 0.0);
	g_assert_false (now.runs);
	g_assert_cmpuint (moved, >, 40);
	g_assert_true (feet[0].down && feet[1].down);
	g_assert_cmpfloat (fabs (feet[0].turn - 1.5), <, 0.6);
	g_assert_cmpfloat_with_epsilon (feet[0].load + feet[1].load, MASS * G, 1e-6);
	/* and stands still then */
	{
		LrgStrideFoot after;

		for (t = 0; t < 100; t++)
			lrg_stride_step (stride, 0.0, 0.0, 0.0, 1.5, DT);
		lrg_stride_get_foot (stride, 0, &after);
		g_assert_cmpmem (after.at, sizeof after.at, feet[0].at, sizeof feet[0].at);
	}
}

static void
walk_over (LrgFootwearKind   kind,
           Land             *land,
           gdouble           speed,
           gdouble           care,
           LrgStrideReading *out)
{
	g_autoptr(LrgStride) stride = make (kind, land);
	gdouble              x = 0.0;
	guint                t;

	lrg_stride_set_care (stride, care);
	for (t = 0; t < 1200; t++)
	{
		/* sets out within a second */
		x += speed * MIN (t * DT, 1.0) * DT;
		lrg_stride_step (stride, x, height_at (land, x), 0.0, 0.0, DT);
	}
	lrg_stride_read (stride, out);
}

/* What holds and what does not. */
static void
test_slips (void)
{
	Land             ice = { 0.0, 0.0, 0.0, 0.10, TRUE, -1, FALSE, 0.0, 0 };
	Land             mud = { 0.0, 0.0, 0.0, 0.0, FALSE, LRG_GROUND_SOIL_MUD, FALSE, 0.0, 0 };
	Land             snow = { 0.0, 0.0, 0.0, 0.0, FALSE, LRG_GROUND_SOIL_SNOW, FALSE, 0.0, 0 };
	Land             roof = { 0.45, 0.0, 0.0, 0.40, FALSE, -1, FALSE, 0.0, 0 };
	Land             hill = { 0.25, 0.0, 0.0, 0.0, FALSE, -1, FALSE, 0.0, 0 };
	LrgStrideReading a, b;

	/* small steps on ice */
	walk_over (LRG_FOOTWEAR_KIND_BOOT, &ice, 1.4, 0.0, &a);
	walk_over (LRG_FOOTWEAR_KIND_BOOT, &ice, 0.35, 0.5, &b);
	g_test_message ("ice: %u slips in a hurry, %u with care", a.slips, b.slips);
	g_assert_cmpuint (a.slips, >, 10);
	g_assert_cmpuint (b.slips, ==, 0);
	walk_over (LRG_FOOTWEAR_KIND_CRAMPON, &ice, 1.4, 0.0, &b);
	g_assert_cmpuint (b.slips, ==, 0);
	/* fine treads fill up */
	walk_over (LRG_FOOTWEAR_KIND_TENNIS, &mud, 1.3, 0.0, &a);
	walk_over (LRG_FOOTWEAR_KIND_BOOT, &mud, 1.3, 0.0, &b);
	g_test_message ("mud: %u slips in tennis shoes, %u in boots", a.slips, b.slips);
	g_assert_cmpuint (a.slips, >, 3 * b.slips + 5);
	/* deep snow takes the speed, and snowshoes give it back */
	walk_over (LRG_FOOTWEAR_KIND_BOOT, &snow, 1.0, 0.0, &a);
	walk_over (LRG_FOOTWEAR_KIND_SNOWSHOE, &snow, 1.0, 0.0, &b);
	g_test_message ("snow gives %.2f to boots, %.2f to snowshoes", a.gives, b.gives);
	g_assert_cmpfloat (b.gives, >, a.gives + 0.2);
	/* a hill is no trouble, a wet roof is */
	walk_over (LRG_FOOTWEAR_KIND_BOOT, &hill, 1.0, 0.0, &a);
	g_assert_cmpuint (a.slips, ==, 0);
	walk_over (LRG_FOOTWEAR_KIND_DRESS, &roof, 1.0, 0.0, &a);
	g_assert_cmpuint (a.slips, >, 5);
	g_assert_true (a.falls);
}

/* Nobody goes deeper than there is snow, and what lies under it holds. */
static void
test_layers (void)
{
	Land                 deep = { 0.0, 0.0, 0.0, 0.0, FALSE, LRG_GROUND_SOIL_SNOW, FALSE, 0.0, 0 };
	Land                 floor = deep, field = deep;
	const Land          *lands[3];
	gdouble              sunk[3], holds[3];
	guint                i, t;

	floor.thickness = field.thickness = 0.10;
	field.under = LRG_GROUND_SOIL_LOAM;
	lands[0] = &deep;
	lands[1] = &floor;
	lands[2] = &field;
	for (i = 0; i < 3; i++)
	{
		Land                 land = *lands[i];
		g_autoptr(LrgStride) stride = make (LRG_FOOTWEAR_KIND_BOOT, &land);
		LrgStrideFoot        foot;

		sunk[i] = holds[i] = 0.0;
		for (t = 0; t < 240; t++)
		{
			lrg_stride_step (stride, 1.0 * t * DT, 0.0, 0.0, 0.0, DT);
			g_assert_true (lrg_stride_get_foot (stride, 0, &foot));
			sunk[i] = MAX (sunk[i], foot.sunk);
			if (foot.load > 0.9 * MASS * 9.80665)
				holds[i] = MAX (holds[i], foot.holds / foot.load);
		}
		g_test_message ("snow %u: %.3f m deep, holds %.2f", i, sunk[i], holds[i]);
	}
	g_assert_cmpfloat (sunk[0], >, 0.2);
	g_assert_cmpfloat_with_epsilon (sunk[1], 0.10, 1e-9);
	g_assert_cmpfloat (sunk[2], >, 0.10);
	g_assert_cmpfloat (sunk[2], <, 0.12);
	g_assert_cmpfloat (holds[2], >, 1.5 * holds[1]);
}

/* A road is slick under who comes out of the mud, until it has fallen off. */
static void
test_muddy (void)
{
	Land                 road = { 0.0, 0.0, 0.0, 0.0, FALSE, -1, FALSE, 0.0, 0 };
	const LrgSoleState   full = { 0.0, 1.0, 1.0, 0.0 }, half = { 0.0, 0.4, 1.0, 0.0 };
	g_autoptr(LrgStride) clogged = make (LRG_FOOTWEAR_KIND_BOOT, &road);
	g_autoptr(LrgStride) open = make (LRG_FOOTWEAR_KIND_BOOT, &road);
	LrgStrideFoot        a, b;

	lrg_stride_set_sole (clogged, 0, &full);
	lrg_stride_set_sole (open, 0, &half);
	lrg_stride_step (clogged, 0.0, 0.0, 0.0, 0.0, DT);
	lrg_stride_step (open, 0.0, 0.0, 0.0, 0.0, DT);
	g_assert_true (lrg_stride_get_foot (clogged, 0, &a) && lrg_stride_get_foot (open, 0, &b));
	g_test_message ("a road holds %.2f with a full tread, %.2f with one that is half full", a.holds / a.load, b.holds / b.load);
	g_assert_cmpfloat (a.holds / a.load, <, 0.25);
	g_assert_cmpfloat (b.holds / b.load, >, 0.6);
}

/* Mud stays between the lugs and falls out on a road; a tread wears where it slides. */
static void
test_soles (void)
{
	Land                 land = { 0.0, 0.0, 0.0, 0.0, FALSE, LRG_GROUND_SOIL_CLAY, FALSE, 0.0, 0 };
	g_autoptr(LrgStride) stride = make (LRG_FOOTWEAR_KIND_BOOT, &land);
	const LrgSoleState   wild = { NAN, 7.0, -1.0, NAN };
	LrgSoleState         sole;
	gdouble              x = 0.0, full;
	guint                t;

	g_assert_true (lrg_stride_get_sole (stride, 0, &sole));
	g_assert_cmpfloat (sole.packed, ==, 0.0);
	for (t = 0; t < 600; t++)
		lrg_stride_step (stride, x += 1.2 * DT, 0.0, 0.0, 0.0, DT);
	lrg_stride_get_sole (stride, 0, &sole);
	full = sole.packed;
	g_assert_cmpfloat (full, >, 0.5);
	land.soil = -1;
	for (t = 0; t < 2400; t++)
		lrg_stride_step (stride, x += 1.2 * DT, 0.0, 0.0, 0.0, DT);
	lrg_stride_get_sole (stride, 0, &sole);
	g_assert_cmpfloat (sole.packed, <, 0.3 * full);
	g_assert_cmpfloat (sole.packed, >, 0.0);
	lrg_stride_set_sole (stride, 1, &wild);
	lrg_stride_get_sole (stride, 1, &sole);
	g_assert_cmpfloat (sole.worn, ==, 0.0);
	g_assert_cmpfloat (sole.packed, ==, 1.0);
	lrg_stride_set_sole (stride, 1, NULL);
	lrg_stride_get_sole (stride, 1, &sole);
	g_assert_cmpfloat (sole.packed, ==, 0.0);
	g_assert_false (lrg_stride_get_sole (stride, 2, &sole));
	/* sliding on a hard floor */
	land.friction = 0.05;
	for (t = 0; t < 600; t++)
		lrg_stride_step (stride, x += 1.4 * DT, 0.0, 0.0, 0.0, DT);
	lrg_stride_get_sole (stride, 0, &sole);
	g_assert_cmpfloat (sole.worn, >, 0.0);
	g_assert_cmpfloat (sole.worn, <, 1e-4);
}

/* The floor under somebody who stands there is ice all at once, and then goes up. */
static gboolean
find_lift (gdouble          x,
           gdouble          y,
           gdouble          z,
           LrgStrideGround *ground,
           gpointer         user_data)
{
	const gdouble *lift = user_data;

	(void) x;
	(void) y;
	(void) z;
	ground->height = lift[0];
	ground->friction = lift[1];
	return TRUE;
}

static void
test_lift (void)
{
	g_autoptr(LrgStride) stride = make (LRG_FOOTWEAR_KIND_TENNIS, NULL);
	gdouble              lift[2] = { 0.0, 0.8 };
	LrgStrideFoot        foot;
	guint                t;

	lrg_stride_set_ground (stride, find_lift, lift, NULL);
	for (t = 0; t < 10; t++)
		lrg_stride_step (stride, 0.0, 0.0, 0.0, 0.0, DT);
	lrg_stride_get_foot (stride, 0, &foot);
	g_assert_cmpfloat_with_epsilon (foot.holds / foot.load, 0.8, 1e-9);
	lift[1] = 0.1;
	for (t = 0; t < 120; t++)
	{
		lift[0] += 0.01;
		lrg_stride_step (stride, 0.0, lift[0], 0.0, 0.0, DT);
		lrg_stride_get_foot (stride, 0, &foot);
		g_assert_true (foot.down);
		g_assert_cmpfloat_with_epsilon (foot.at[1], lift[0], 1e-9);
	}
	g_assert_cmpfloat_with_epsilon (foot.holds / foot.load, 0.1, 1e-9);
}

/* Backwards and sideways the feet go before the body too; crouched the steps are short and
 * the hips low. */
static void
test_ways (void)
{
	static const struct { gdouble x; gdouble z; } ways[] = { { 1.0, 0.0 }, { -1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, -1.0 } };
	LrgStrideReading now, low;
	guint            i, k, t;

	for (i = 0; i < G_N_ELEMENTS (ways); i++)
	{
		g_autoptr(LrgStride) stride = make (LRG_FOOTWEAR_KIND_TENNIS, NULL);
		LrgStrideFoot        foot;
		gdouble              first = 0.0, last = 0.0;
		guint                n = 0;

		for (t = 0; t < 600; t++)
		{
			const gdouble far = 0.8 * t * DT;

			lrg_stride_step (stride, ways[i].x * far, 0.0, ways[i].z * far, 0.0, DT);
			for (k = 0; k < 2 && t > 200; k++)
			{
				gdouble before;

				(void) lrg_stride_get_foot (stride, k, &foot);
				if (!foot.down)
					continue;
				before = (foot.at[0] - ways[i].x * far) * ways[i].x + (foot.at[2] - ways[i].z * far) * ways[i].z;
				if (foot.part < 0.1)
				{
					first += before;
					/* the heel, and backwards the toe */
					g_assert_true (ways[i].x < 0.0 ? foot.roll > 0.0 : foot.roll < 0.0);
					n++;
				}
				if (foot.part > 0.9)
					last += before;
			}
		}
		g_test_message ("way %u: put down %.2f m ahead", i, first / n);
		g_assert_cmpfloat (first / n, >, 0.15);
		g_assert_cmpfloat (last, <, 0.0);
	}
	{
		g_autoptr(LrgStride) stride = make (LRG_FOOTWEAR_KIND_TENNIS, NULL);

		for (t = 0; t < 600; t++)
		{
			if (t == 300)
			{
				lrg_stride_read (stride, &now);
				lrg_stride_set_crouch (stride, 1.0);
			}
			lrg_stride_step (stride, 1.0 * t * DT, 0.0, 0.0, 0.0, DT);
		}
		lrg_stride_read (stride, &low);
		g_assert_cmpfloat (low.drop, >, now.drop + 0.25);
		g_assert_cmpfloat_with_epsilon (low.stride, 0.7 * now.stride, 1e-6);
	}
}

static void
count_free (gpointer data)
{
	(*(guint *) data)++;
}

/* Nothing under it, wild numbers, being put elsewhere. */
static void
test_wild (void)
{
	Land                 hole = { 0.0, 0.0, 0.0, 0.0, FALSE, -1, TRUE, 0.0, 0 };
	g_autoptr(LrgStride) stride = make (LRG_FOOTWEAR_KIND_BOOT, &hole);
	LrgStrideFoot        foot, was;
	guint                freed = 0;

	lrg_stride_step (stride, 0.1, 0.0, 0.0, 0.0, DT);
	lrg_stride_get_foot (stride, 0, &was);
	lrg_stride_step (stride, NAN, 0.0, 0.0, 0.0, DT);
	lrg_stride_step (stride, 0.1, 0.0, 0.0, INFINITY, DT);
	lrg_stride_step (stride, 0.1, 0.0, 0.0, 0.0, 0.0);
	lrg_stride_place (stride, NAN, 0.0, 0.0, 0.0);
	lrg_stride_get_foot (stride, 0, &foot);
	g_assert_cmpmem (&foot, sizeof foot, &was, sizeof was);
	g_assert_false (lrg_stride_get_foot (stride, 2, &foot));
	/* far away at once: it stands there */
	lrg_stride_step (stride, 100.0, 5.0, 3.0, 0.5, DT);
	lrg_stride_get_foot (stride, 0, &foot);
	g_assert_true (foot.down);
	g_assert_cmpfloat (fabs (foot.at[0] - 100.0), <, 0.2);
	g_assert_cmpfloat (foot.at[1], ==, 5.0);
	lrg_stride_set_ground (stride, find_land, &freed, count_free);
	lrg_stride_set_ground (stride, NULL, NULL, NULL);
	g_assert_cmpuint (freed, ==, 1);
	lrg_stride_set_mass (stride, 100.0);
	lrg_stride_step (stride, 100.0, 5.0, 3.0, 0.5, DT);
	lrg_stride_get_foot (stride, 0, &foot);
	g_assert_cmpfloat_with_epsilon (foot.load, 50.0 * G, 1e-6);
	lrg_stride_set_footwear (stride, NULL);
	{
		LrgFootwearSpec spec;

		lrg_footwear_get_spec (lrg_stride_get_footwear (stride), &spec);
		g_assert_cmpint (spec.tread, ==, LRG_FOOTWEAR_TREAD_TOES);
	}
}

/* A thousand steps of somebody who wanders about, saved in the middle. */
static void
test_state (void)
{
	Land                      land = { 0.05, 0.0, 0.0, 0.0, FALSE, LRG_GROUND_SOIL_MUD, FALSE, 0.002, LRG_GROUND_SOIL_LOAM };
	g_autoptr(LrgStride)      one = make (LRG_FOOTWEAR_KIND_TENNIS, &land);
	g_autoptr(LrgStride)      two = make (LRG_FOOTWEAR_KIND_TENNIS, &land);
	g_autoptr(GRand)          rand = g_rand_new_with_seed (7);
	g_autoptr(LrgStateBuffer) first = lrg_state_buffer_new ();
	g_autoptr(GBytes)         bytes = NULL;
	gdouble                   x = 0.0, z = 0.0, turn = 0.0, speed = 1.0;
	guint                     t, i;

	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (one)), ==, "stride");
	for (t = 0; t < 1000; t++)
	{
		if (t % 50 == 0)
			speed = g_rand_double_range (rand, 0.0, 3.0);
		turn += g_rand_double_range (rand, -0.05, 0.05);
		x += speed * cos (turn) * DT;
		z -= speed * sin (turn) * DT;
		lrg_stride_step (one, x, 0.05 * x, z, turn, DT);
		if (t == 500)
		{
			g_autoptr(LrgStateBuffer) from = NULL;
			g_autoptr(GError)         error = NULL;

			lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (one), first);
			bytes = lrg_state_buffer_to_bytes (first);
			from = lrg_state_buffer_new_from_bytes (bytes);
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (two), from, &error));
			g_assert_no_error (error);
		}
		else if (t > 500)
			lrg_stride_step (two, x, 0.05 * x, z, turn, DT);
	}
	{
		g_autoptr(LrgStateBuffer) a = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();
		g_autoptr(GBytes)         as = NULL;
		g_autoptr(GBytes)         bs = NULL;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (one), a);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (two), b);
		as = lrg_state_buffer_to_bytes (a);
		bs = lrg_state_buffer_to_bytes (b);
		g_assert_true (g_bytes_equal (as, bs));
		/* cut off anywhere it is refused, and changes nothing */
		for (i = 0; i < g_bytes_get_size (bytes); i += 7)
		{
			g_autoptr(GBytes)         part = g_bytes_new_from_bytes (bytes, 0, i);
			g_autoptr(LrgStateBuffer) from = lrg_state_buffer_new_from_bytes (part);
			g_autoptr(GError)         error = NULL;

			g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (two), from, &error));
			g_assert_nonnull (error);
		}
		{
			g_autofree guint8        *wrong = g_memdup2 (g_bytes_get_data (bytes, NULL), g_bytes_get_size (bytes));
			g_autoptr(GBytes)         other = NULL;
			g_autoptr(LrgStateBuffer) from = NULL;
			g_autoptr(GError)         error = NULL;

			wrong[0] ^= 0x40;
			other = g_bytes_new (wrong, g_bytes_get_size (bytes));
			from = lrg_state_buffer_new_from_bytes (other);
			g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (two), from, &error));
			g_assert_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_FILE);
		}
		lrg_state_buffer_reset (b);
		g_clear_pointer (&bs, g_bytes_unref);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (two), b);
		bs = lrg_state_buffer_to_bytes (b);
		g_assert_true (g_bytes_equal (as, bs));
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/stride/laws", test_laws);
	g_test_add_func ("/stride/flat", test_flat);
	g_test_add_func ("/stride/stairs", test_stairs);
	g_test_add_func ("/stride/stand", test_stand);
	g_test_add_func ("/stride/slips", test_slips);
	g_test_add_func ("/stride/layers", test_layers);
	g_test_add_func ("/stride/muddy", test_muddy);
	g_test_add_func ("/stride/soles", test_soles);
	g_test_add_func ("/stride/lift", test_lift);
	g_test_add_func ("/stride/ways", test_ways);
	g_test_add_func ("/stride/wild", test_wild);
	g_test_add_func ("/stride/state", test_state);
	return g_test_run ();
}
