/* lrg-soft-bench.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests of LrgSubstanceBench of the group "soft": cushion, hang, bed, shove, wet, swing.
 *
 * Each sets up what a level would have and lets the same code run it for a few seconds:
 * LrgSoftWorld for pillows, mattresses and rods, LrgLivingBody for somebody who is pushed,
 * LrgCoatWater for a coat, LrgGroomMotion for hair.  What is here is the case, the picture
 * and the words.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../animation/lrg-rig.h"
#include "../core/lrg-math3d.h"
#include "../groom/lrg-groom.h"
#include "../groom/lrg-groom-motion.h"
#include "../physics/lrg-living-body.h"
#include "../physics/lrg-ragdoll.h"
#include "../scene/lrg-mesh-data.h"
#include "../substance/lrg-coat-water.h"
#include "../substance/lrg-stuff.h"
#include "../substance/lrg-substance-bench-private.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-pair.h"
#include "../substance/lrg-substance-private.h"
#include "lrg-soft-body.h"
#include "lrg-soft-filling.h"
#include "lrg-soft-rods.h"
#include "lrg-soft-world.h"

#define G     (9.80665)
#define FRAME (1.0 / 60.0)
#define GROUP "soft"

/* ==========================================================================
 * What they share
 * ========================================================================== */

static gdouble
ask_option (LrgSubstanceBench *bench,
            LrgSubstanceTest  *test,
            const gchar       *option)
{
	if (strcmp (option, "temperature") == 0)
		return _lrg_substance_bench_get_warmth (bench, lrg_substance_test_get_kind (test), lrg_substance_test_get_substance (test), NULL);
	return lrg_substance_bench_get_number (bench, lrg_substance_test_get_kind (test), option);
}

static gboolean
is_word (LrgSubstanceBench *bench,
         LrgSubstanceTest  *test,
         const gchar       *option,
         const gchar       *word)
{
	g_autofree gchar *now = lrg_substance_bench_get_word (bench, lrg_substance_test_get_kind (test), option);

	return g_strcmp0 (now, word) == 0;
}

static LrgStuff *
find_stuff (LrgSubstance *s,
            gdouble       temperature,
            gdouble       wetness)
{
	LrgStuff *stuff = lrg_stuff_new_asking (lrg_substance_ask, g_object_ref (s), g_object_unref);

	lrg_stuff_set_state (stuff, temperature, wetness, 0.0);
	return stuff;
}

static void
say (LrgSubstanceTest *test,
     gboolean          held,
     const gchar      *format,
     ...) G_GNUC_PRINTF (3, 4);

static void
say (LrgSubstanceTest *test,
     gboolean          held,
     const gchar      *format,
     ...)
{
	va_list           args;
	g_autofree gchar *text = NULL;

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	lrg_substance_test_set_sentence (test, text, held);
}

static gboolean
is_no (LrgSubstance *s,
       GError      **error,
       const gchar  *why)
{
	g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s: %s", lrg_substance_get_title (s), why);
	return FALSE;
}

static void
draw_box (LrgSubstanceTest *test,
          LrgSubstanceRole  role,
          gdouble           x0,
          gdouble           y0,
          gdouble           x1,
          gdouble           y1)
{
	const LrgSubstancePoint p[4] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };

	lrg_substance_test_add_shape (test, role, LRG_SUBSTANCE_FORM_AREA, p, 4, 0.0, 1.0);
}

static void
draw_line (LrgSubstanceTest *test,
           LrgSubstanceRole  role,
           LrgSubstanceForm  form,
           gdouble           x0,
           gdouble           y0,
           gdouble           x1,
           gdouble           y1,
           gdouble           size)
{
	const LrgSubstancePoint p[2] = { { x0, y0 }, { x1, y1 } };

	lrg_substance_test_add_shape (test, role, form, p, 2, size, 1.0);
}

static void
draw_ball (LrgSubstanceTest *test,
           LrgSubstanceRole  role,
           gdouble           x,
           gdouble           y,
           gdouble           radius)
{
	const LrgSubstancePoint p = { x, y };

	lrg_substance_test_add_shape (test, role, LRG_SUBSTANCE_FORM_BALL, &p, 1, radius, 1.0);
}

static void
put_at (gdouble  x,
        gdouble  y,
        gdouble  z,
        gfloat  *out)
{
	lrg_math3d_identity (out);
	out[12] = (gfloat) x;
	out[13] = (gfloat) y;
	out[14] = (gfloat) z;
}

static LrgSoftWorld *
new_world (void)
{
	LrgSoftWorld *world = lrg_soft_world_new ();
	const gfloat  down[3] = { 0.0f, (gfloat) -G, 0.0f };

	lrg_soft_world_set_gravity (world, down);
	lrg_soft_world_set_quality (world, 4, 200);
	return world;
}

/* A soft body cut through its middle, along @axis: where the cut goes through its faces.
 * Areas may have no dents, so it is drawn in slices. */
static void
draw_body (LrgSubstanceTest *test,
           LrgSoftBody      *body,
           LrgSubstanceRole  role,
           guint             axis)
{
	enum { SLICES = 48 };
	const guint    other = 2 - axis;
	guint          n, i, k, e;
	const gfloat  *p = lrg_soft_thing_get_points (LRG_SOFT_THING (body), NULL);
	const guint32 *t = lrg_soft_body_get_triangles (body, &n);
	gfloat         low[3], high[3];
	gdouble        under[SLICES + 1], over[SLICES + 1], wide, cut;

	if (p == NULL || t == NULL || !lrg_soft_thing_get_bounds (LRG_SOFT_THING (body), low, high))
		return;
	wide = MAX (high[axis] - low[axis], 1e-6);
	/* beside the middle, where no row of corners lies */
	cut = low[other] + 0.503 * (high[other] - low[other]);
	for (k = 0; k <= SLICES; k++)
	{
		under[k] = G_MAXDOUBLE;
		over[k] = -G_MAXDOUBLE;
	}
	for (i = 0; i + 2 < n; i += 3)
	{
		gdouble along[2], up[2];
		guint   found = 0;

		for (e = 0; e < 3 && found < 2; e++)
		{
			const gfloat *a = p + 3 * t[i + e], *b = p + 3 * t[i + (e + 1) % 3];
			const gdouble u = a[other] - cut, v = b[other] - cut;

			if ((u < 0.0) == (v < 0.0))
				continue;
			along[found] = (a[axis] + (b[axis] - a[axis]) * u / (u - v) - low[axis]) / wide * SLICES;
			up[found++] = a[1] + (b[1] - a[1]) * u / (u - v);
		}
		if (found < 2)
			continue;
		if (along[0] > along[1])
		{
			const gdouble a = along[0], b = up[0];

			along[0] = along[1];
			up[0] = up[1];
			along[1] = a;
			up[1] = b;
		}
		for (k = (guint) ceil (MAX (along[0], 0.0)); k <= SLICES && (gdouble) k <= along[1]; k++)
		{
			const gdouble y = up[0] + (up[1] - up[0]) * (along[1] > along[0] ? (k - along[0]) / (along[1] - along[0]) : 0.0);

			under[k] = MIN (under[k], y);
			over[k] = MAX (over[k], y);
		}
	}
	for (k = 0; k < SLICES; k++)
	{
		const gdouble x0 = low[axis] + wide * k / SLICES, x1 = low[axis] + wide * (k + 1.0) / SLICES;

		if (over[k] >= under[k] && over[k + 1] >= under[k + 1])
		{
			const LrgSubstancePoint q[4] = { { x0, under[k] }, { x1, under[k + 1] }, { x1, over[k + 1] }, { x0, over[k] } };

			lrg_substance_test_add_shape (test, role, LRG_SUBSTANCE_FORM_AREA, q, 4, 0.0, 1.0);
		}
	}
}

static gboolean
fills (LrgSubstance  *s,
       GError       **error)
{
	if (isfinite (lrg_substance_ask (s, "loft", NAN, NAN, NAN)) || lrg_substance_ask (s, "porosity", NAN, NAN, NAN) > 0.85)
		return TRUE;
	return is_no (s, error, "nobody fills a cushion with that; there are down, feathers, polyester-filling, wool-filling, seat-foam, light-foam, memory-foam");
}

static gdouble
room_of (const LrgStuff *stuff)
{
	g_autoptr(LrgSoftFilling) kilo = lrg_soft_filling_new (stuff, 1.0);

	return kilo != NULL ? lrg_soft_filling_get_room (kilo) : NAN;
}

/* ==========================================================================
 * A cushion under a plate
 * ========================================================================== */

/* Pa by how much of its height is gone, of the filling alone between two plates */
static void
squash (LrgSubstanceTest *test,
        const LrgStuff   *stuff)
{
	g_autoptr(LrgSoftFilling) alone = lrg_soft_filling_new (stuff, 1.0);
	const guint               curve = lrg_substance_test_add_curve (test, "the filling alone", "pressed by", "%", "pressure", "Pa");
	gdouble                   room;
	guint                     i;

	if (alone == NULL)
		return;
	room = lrg_soft_filling_get_room (alone);
	for (i = 0; i <= 80; i++)
	{
		const gdouble gone = 0.8 * i / 80.0;

		lrg_substance_test_add_point (test, curve, 100.0 * gone, lrg_soft_filling_get_pressure (alone, (1.0 - gone) * room, NULL));
	}
}

static gboolean
test_cushion (LrgSubstanceBench  *bench,
              LrgSubstance       *s,
              LrgSubstanceTest   *test,
              gpointer            user_data,
              GError            **error)
{
	const gdouble              x = ask_option (bench, test, "size-x"), z = ask_option (bench, test, "size-z"), high = ask_option (bench, test, "height");
	const gdouble              radius = 0.5 * ask_option (bench, test, "plate"), most = ask_option (bench, test, "push"), speed = ask_option (bench, test, "speed");
	const gdouble              temperature = ask_option (bench, test, "temperature"), wetness = ask_option (bench, test, "wetness");
	const gboolean             fibres = isfinite (lrg_substance_ask (s, "loft", NAN, NAN, NAN));
	const gboolean             pillow = is_word (bench, test, "shape", "pillow") || (fibres && !is_word (bench, test, "shape", "box"));
	g_autofree gchar          *cover_name = lrg_substance_bench_get_word (bench, "cushion", "cover");
	LrgSubstance              *cover_of = lrg_substance_library_get (lrg_substance_library_get_default (), cover_name, error);
	g_autoptr(LrgStuff)        stuff = find_stuff (s, temperature, wetness);
	g_autoptr(LrgStuff)        cover = NULL;
	g_autoptr(LrgSoftFilling)  filling = NULL;
	g_autoptr(LrgSoftWorld)    world = NULL;
	g_autoptr(LrgSoftBody)     body = NULL;
	g_autoptr(LrgPhysicsShape) floor = NULL, plate = NULL;
	/* sewn shut, a bag is narrower than flat by what it is high */
	const gfloat               half[3] = { (gfloat) ((pillow ? 0.45 : 0.5) * x), (gfloat) (0.5 * high), (gfloat) ((pillow ? 0.45 : 0.5) * z) };
	gdouble                    cell = ask_option (bench, test, "cell"), mass = ask_option (bench, test, "mass");
	gdouble                    at, stands, seen = 0.0, firm = 0.0, before = 0.0, warm, down, went = 0.0;
	gfloat                     m[16], low[3], top[3];
	guint                      number, i, curve;
	gboolean                   bottom = FALSE;

	(void) user_data;
	if (cover_of == NULL || !fills (s, error))
		return FALSE;
	cover = find_stuff (cover_of, temperature, wetness);
	if (cell <= 0.0)
		cell = CLAMP (0.5 * high, MAX (x, z) / 9.0, MAX (x, z) / 4.0);
	if (mass <= 0.0)
		mass = (pillow ? 0.55 : 1.0) * x * z * high / room_of (stuff);
	filling = isfinite (mass) && mass > 0.0 ? lrg_soft_filling_new (stuff, mass) : NULL;
	body = pillow ? lrg_soft_body_new_pillow (cover, half, cell) : lrg_soft_body_new_box (cover, half, cell);
	if (filling == NULL || body == NULL || !lrg_soft_body_add_filling (body, filling, 0.0) ||
	    !lrg_soft_body_set_cover (body, cover, ask_option (bench, test, "cover-thickness"), 0.0))
		return is_no (s, error, "no cushion of that size can be made of it");
	world = new_world ();
	floor = lrg_physics_shape_new_box (3.0f, 0.5f, 3.0f);
	plate = lrg_physics_shape_new_cylinder ((gfloat) radius, 0.03f);
	put_at (0.0, -0.5, 0.0, m);
	(void) lrg_soft_world_add_collider (world, floor, m);
	put_at (0.0, 0.5 * high + 1e-4, 0.0, m);
	lrg_soft_body_place (body, m);
	lrg_soft_world_add (world, LRG_SOFT_THING (body));
	at = high + 0.08;
	put_at (0.0, at + 0.03, 0.0, m);
	number = lrg_soft_world_add_collider (world, plate, m);
	for (i = 0; i < 45; i++)
		lrg_soft_world_step (world, FRAME);
	(void) lrg_soft_thing_get_bounds (LRG_SOFT_THING (body), low, top);
	stands = top[1];
	warm = lrg_soft_body_get_warmth (body);
	at = stands + 0.002;
	/* how hard it is at first, by its filling alone */
	firm = lrg_soft_filling_get_pressure (filling, 0.98 * lrg_soft_filling_get_room (filling), NULL) * G_PI * radius * radius / (0.02 * high);
	curve = lrg_substance_test_add_curve (test, "the push by the height that is left", "height", "m", "push", "N");
	for (i = 0; i < 1800 && seen < most && !bottom; i++)
	{
		gfloat push[3] = { 0.0f, 0.0f, 0.0f };

		if (lrg_substance_bench_is_cancelled (bench))
			return FALSE;
		/* what is hard is pressed more slowly: in fifty steps at least, and no slower than a
		 * thirtieth */
		down = CLAMP (most / 50.0 / MAX (firm, 1e-6), speed * FRAME / 30.0, speed * FRAME);
		at -= down;
		went += down;
		put_at (0.0, at + 0.03, 0.0, m);
		(void) lrg_soft_world_move_collider (world, number, m);
		/* a plate this slow would not wake it */
		lrg_soft_thing_wake (LRG_SOFT_THING (body));
		lrg_soft_world_step (world, FRAME);
		(void) lrg_soft_world_get_collider_push (world, number, push);
		/* a force cell shows no single frame but what comes over a tenth of a second */
		seen += (push[1] - seen) / 6.0;
		bottom = at < 0.06 * high;
		if (i % 3 == 0)
			lrg_substance_test_add_point (test, curve, at, MAX (seen, 0.0));
		if (i % 3 == 0)
		{
			/* before it touches nothing is known yet */
			if (seen > 0.02 * most)
				firm = MAX (seen - before, 0.0) / went;
			before = seen;
			went = 0.0;
			lrg_substance_test_begin_frame (test, at);
			draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, -0.7 * x, -0.12 * high, 0.7 * x, 0.0);
			draw_body (test, body, LRG_SUBSTANCE_ROLE_PIECE, 0);
			draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, -radius, at, radius, at + 0.12 * high);
			draw_line (test, LRG_SUBSTANCE_ROLE_FORCE, LRG_SUBSTANCE_FORM_ARROW, 0.0, at + (0.2 + 0.9 * MIN (seen / most, 1.0)) * high, 0.0, at + 0.14 * high, 0.05 * high);
		}
	}
	squash (test, stuff);
	lrg_substance_test_add_mark (test, curve, at, seen, bottom ? "it is flat" : "this push");
	lrg_substance_test_add_number (test, "stands", stands, "m", "how high it is by itself");
	lrg_substance_test_add_number (test, "left", at, "m", "how high it still is under the plate");
	lrg_substance_test_add_number (test, "push", seen, "N", "what the plate presses with then");
	lrg_substance_test_add_number (test, "firm", firm, "N/m", "how much more it takes for each metre more");
	lrg_substance_test_add_number (test, "mass", mass, "kg", "of the filling");
	lrg_substance_test_add_number (test, "warmth", warm, NULL, "K m2/W, as it lies there");
	lrg_substance_test_add_number (test, "flat", lrg_soft_filling_get_flat (lrg_soft_body_get_filling (body, 0)), NULL, "share of its loft that is gone until it is shaken");
	{
		g_autofree gchar *t_mass = _lrg_substance_say (mass, "kg"), *t_stands = _lrg_substance_say (stands, "m"), *t_left = _lrg_substance_say (at, "m"), *t_push = _lrg_substance_say (seen, "N");

		if (bottom)
			say (test, FALSE, "%s in a cover of %s stand %s high, and are pressed flat by %s already.", t_mass, cover_name, t_stands, t_push);
		else
			say (test, TRUE, "%s in a cover of %s stand %s high; under a plate that presses with %s %s are left.", t_mass, cover_name, t_stands, t_push, t_left);
	}
	return TRUE;
}

/* ==========================================================================
 * A rod with a weight on its end
 * ========================================================================== */

#define NODES (25u)

static gdouble
tip_of (LrgSoftRods *rods)
{
	guint         n;
	const gfloat *p = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), &n);

	return p != NULL && n >= 3 * NODES ? p[3 * (NODES - 1) + 1] : NAN;
}

static void
draw_rod (LrgSubstanceTest *test,
          LrgSoftRods      *rods,
          gdouble           length,
          gdouble           thick,
          gdouble           load)
{
	guint             n, s, i;
	const gfloat     *p = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), &n);
	LrgSubstancePoint line[NODES + 1];

	draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, -0.12 * length, -0.18 * length, 0.0, 0.18 * length);
	draw_line (test, LRG_SUBSTANCE_ROLE_BEFORE, LRG_SUBSTANCE_FORM_LINE, 0.0, 0.0, length, 0.0, 0.006 * length);
	for (s = 0; s < lrg_soft_rods_get_n_strands (rods); s++)
	{
		guint first, many;

		if (!lrg_soft_rods_get_strand (rods, s, &first, &many) || many < 2)
			continue;
		many = MIN (many, NODES + 1);
		for (i = 0; i < many; i++)
		{
			line[i].x = p[3 * (first + i)];
			line[i].y = p[3 * (first + i) + 1];
		}
		lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_PIECE, LRG_SUBSTANCE_FORM_LINE, line, many, MAX (thick, 0.012 * length), 1.0);
		if (s == 0 && load > 0.0)
			draw_ball (test, LRG_SUBSTANCE_ROLE_OTHER, line[many - 1].x, line[many - 1].y - 0.05 * length, 0.05 * length);
	}
}

/* until nothing moves any more: how low its end is then */
static gdouble
settle (LrgSoftWorld *world,
        LrgSoftRods  *rods,
        gdouble       calm)
{
	gdouble before = NAN;
	guint   i;

	lrg_soft_world_set_laws (world, calm, 1.0, 1.0);
	for (i = 0; i < 3000 && lrg_soft_rods_get_n_strands (rods) == 1; i++)
	{
		const gdouble now = tip_of (rods);

		if (i % 20 == 0)
		{
			if (fabs (now - before) < 1e-6 + 1e-4 * fabs (now))
				break;
			before = now;
		}
		lrg_soft_world_step (world, FRAME);
	}
	lrg_soft_world_set_laws (world, 1.0, 1.0, 1.0);
	return -tip_of (rods);
}

static gboolean
test_hang (LrgSubstanceBench  *bench,
           LrgSubstance       *s,
           LrgSubstanceTest   *test,
           gpointer            user_data,
           GError            **error)
{
	const gdouble           length = ask_option (bench, test, "length"), thick = ask_option (bench, test, "thickness"), load = ask_option (bench, test, "load");
	const gdouble           wide = MAX (ask_option (bench, test, "width"), 0.0), dt = 1.0 / 240.0;
	g_autoptr(LrgStuff)     stuff = find_stuff (s, ask_option (bench, test, "temperature"), ask_option (bench, test, "wetness"));
	const gdouble           stiffness = lrg_stuff_ask (stuff, "stiffness"), density = lrg_stuff_ask (stuff, "density");
	const gboolean          flat = wide > thick;
	g_autoptr(LrgSoftWorld) world = NULL;
	g_autoptr(LrgSoftRods)  rods = NULL;
	gfloat                  points[3 * NODES], extra[NODES], r = (gfloat) (0.5 * thick), side[3] = { 0.0f, 0.0f, 1.0f };
	const gdouble           inertia = flat ? wide * pow (thick, 3.0) / 12.0 : G_PI * pow (0.5 * thick, 4.0) / 4.0;
	const gdouble           by_metre = density * (flat ? wide * thick : G_PI * 0.25 * thick * thick);
	const gdouble           says = (load * G * pow (length, 3.0) / 3.0 + by_metre * G * pow (length, 4.0) / 8.0) / (stiffness * inertia);
	/* what would be slow to come to rest is held back as by honey */
	const gdouble           calm = 1.5 / MAX (lrg_stuff_ask_or (stuff, "damping", 0.01), 1e-4);
	gdouble                 sag, rest, stays = 0.0, stress, swings = NAN, tips[480];
	guint                   i, curve;
	gboolean                snapped, bent;

	(void) user_data;
	if (!(stiffness > 0.0) || !(density > 0.0))
		return is_no (s, error, "nobody knows how stiff or how heavy it is as warm and wet as this");
	world = new_world ();
	rods = lrg_soft_rods_new (stuff);
	for (i = 0; i < NODES; i++)
	{
		points[3 * i] = (gfloat) (length * i / (NODES - 1.0));
		points[3 * i + 1] = points[3 * i + 2] = 0.0f;
		extra[i] = 0.0f;
	}
	(void) lrg_soft_rods_add (rods, points, NODES, &r, 1);
	if (flat)
		(void) lrg_soft_rods_set_flat (rods, 0, wide / thick, side, TRUE);
	(void) lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	(void) lrg_soft_rods_set_extra_mass (rods, 0, extra, NODES);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	curve = lrg_substance_test_add_curve (test, "how low its end is", "time", "s", "below", "m");
	rest = settle (world, rods, calm);
	/* the weight comes on within a second */
	for (i = 0; i < 480; i++)
	{
		if (lrg_substance_bench_is_cancelled (bench))
			return FALSE;
		if (i % 8 == 0 && i <= 240)
		{
			/* kg by metre, and the last node has half a piece */
			extra[NODES - 1] = (gfloat) (load * i / 240.0 * 2.0 * (NODES - 1.0) / length);
			(void) lrg_soft_rods_set_extra_mass (rods, 0, extra, NODES);
		}
		lrg_soft_world_step (world, dt);
		if (i % 4 == 0)
			lrg_substance_test_add_point (test, curve, dt * i, -tip_of (rods));
		if (i % 16 == 0)
		{
			lrg_substance_test_begin_frame (test, dt * i);
			draw_rod (test, rods, length, thick, load);
		}
	}
	sag = settle (world, rods, calm);
	snapped = lrg_soft_rods_get_n_strands (rods) > 1;
	if (snapped)
		sag = NAN;
	stress = snapped ? NAN : lrg_soft_rods_get_load (rods, 0, 0.0, NULL, NULL);
	if (!snapped)
	{
		guint crossed = 0;
		gdouble first_cross = NAN, last_cross = NAN;

		lrg_substance_test_add_mark (test, curve, dt * 479.0, sag, "with the weight");
		memset (extra, 0, sizeof extra);
		(void) lrg_soft_rods_set_extra_mass (rods, 0, extra, NODES);
		for (i = 0; i < 480; i++)
		{
			lrg_soft_world_step (world, dt);
			tips[i] = -tip_of (rods);
			if (i % 2 == 0)
				lrg_substance_test_add_point (test, curve, dt * (480 + i), tips[i]);
			if (i % 8 == 0)
			{
				lrg_substance_test_begin_frame (test, dt * (480 + i));
				draw_rod (test, rods, length, thick, 0.0);
			}
		}
		/* where it comes to rest is known now, and so how often it went through there */
		stays = settle (world, rods, calm);
		for (i = 1; i < 480; i++)
			if ((tips[i - 1] - stays) * (tips[i] - stays) < 0.0)
			{
				last_cross = dt * i;
				if (crossed++ == 0)
					first_cross = last_cross;
			}
		if (crossed > 1)
			swings = 0.5 * (crossed - 1.0) / (last_cross - first_cross);
	}
	bent = !snapped && stays - rest > 0.02 * MAX (sag - rest, 1e-9) && stays - rest > 1e-5;
	lrg_substance_test_add_number (test, "sags", sag, "m", "how low its end hangs with the weight");
	lrg_substance_test_add_number (test, "textbook", says, "m", "what the formula for a beam that hardly bends has");
	lrg_substance_test_add_number (test, "after", snapped ? NAN : stays, "m", "how low it hangs without the weight again");
	/* what has yielded is under less stress than it bore on the way */
	lrg_substance_test_add_number (test, "load", bent ? MAX (stress, 1.0) : stress, NULL, "the stress where it is held by what it yields at; 1: it stays bent");
	lrg_substance_test_add_number (test, "stays", snapped ? NAN : MAX (stays - rest, 0.0), "m", "how much lower its end hangs for good");
	lrg_substance_test_add_number (test, "swings", swings, "Hz", "how fast it swings without the weight");
	{
		g_autofree gchar *t_load = _lrg_substance_say (load, "kg"), *t_sag = _lrg_substance_say (sag, "m"), *t_stays = _lrg_substance_say (stays, "m");

		if (snapped)
			say (test, FALSE, "It snaps when %s hang on its end.", t_load);
		else if (bent)
			say (test, FALSE, "Its end sinks by %s under %s and stays bent: without the weight it still hangs %s low.", t_sag, t_load, t_stays);
		else
			say (test, TRUE, "Its end sinks by %s under %s and springs back; by itself it hangs %s low.", t_sag, t_load, t_stays);
	}
	return TRUE;
}

/* ==========================================================================
 * Onto a mattress
 * ========================================================================== */

/* somebody who lies on the back, stiff: head, trunk, legs; along z */
static const struct { gfloat r, h, x, z, up; } lying[] = {
	{ 0.10f, 0.0f, 0.0f, -0.78f, 0.0f }, { 0.13f, 0.25f, -0.08f, -0.25f, 0.0f }, { 0.13f, 0.25f, 0.08f, -0.25f, 0.0f },
	{ 0.075f, 0.36f, -0.1f, 0.42f, -0.03f }, { 0.075f, 0.36f, 0.1f, 0.42f, -0.03f }
};

static gboolean
test_bed (LrgSubstanceBench  *bench,
          LrgSubstance       *s,
          LrgSubstanceTest   *test,
          gpointer            user_data,
          GError            **error)
{
	const gdouble               x = ask_option (bench, test, "size-x"), z = ask_option (bench, test, "size-z"), high = ask_option (bench, test, "height");
	const gdouble               mass = ask_option (bench, test, "mass"), drop = ask_option (bench, test, "drop"), lasts = ask_option (bench, test, "time");
	const gdouble               temperature = ask_option (bench, test, "temperature"), wetness = ask_option (bench, test, "wetness");
	const gboolean              springs = is_word (bench, test, "springs", "yes"), person = is_word (bench, test, "what", "person"), ball = is_word (bench, test, "what", "ball");
	/* a crate and a ball as large as they are heavy: a density of 400 kg/m3 */
	const gdouble               edge = 0.5 * cbrt (mass / 400.0), radius = cbrt (mass / 400.0 / (4.0 / 3.0 * G_PI));
	const gdouble               under = person ? 0.13 : ball ? radius : edge;
	g_autoptr(LrgStuff)         stuff = find_stuff (s, temperature, wetness);
	g_autoptr(LrgStuff)         cotton = lrg_stuff_find ("cotton"), steel = lrg_stuff_find ("hard-steel");
	g_autoptr(LrgSoftFilling)   coils = NULL, filling = NULL;
	g_autoptr(LrgSoftWorld)     world = NULL;
	g_autoptr(LrgDynamicsWorld) physics = NULL;
	g_autoptr(LrgPhysicsShape)  floor = NULL, shape = NULL;
	g_autoptr(LrgSoftBody)      bed = NULL;
	const gfloat                half[3] = { (gfloat) (0.5 * x), (gfloat) (0.5 * high), (gfloat) (0.5 * z) }, down[3] = { 0.0f, (gfloat) -G, 0.0f }, ground[3] = { 0.0f, -0.5f, 0.0f };
	const gdouble               below = springs ? 0.75 * high : 0.0;
	gfloat                      at[3], m[16], before[3] = { 0.0f, 0.0f, 0.0f };
	gdouble                     most = 0.0, lowest = G_MAXDOUBLE, rest = 0.0, back = 0.0, felt = 0.0;
	guint                       body, i, k, way, push, steps = (guint) (lasts / FRAME);
	gboolean                    landed = FALSE;

	(void) user_data;
	if (!fills (s, error))
		return FALSE;
	bed = lrg_soft_body_new_box (cotton, half, ask_option (bench, test, "cell"));
	if (bed == NULL || cotton == NULL || steel == NULL)
		return is_no (s, error, "no mattress of that size can be made of it");
	if (springs)
	{
		coils = lrg_soft_filling_new_springs (steel, 0.0019, 0.055, 5.0, below, (guint) (250.0 * x * z + 0.5));
		if (coils == NULL || !lrg_soft_body_add_filling (bed, coils, below))
			return is_no (s, error, "there is no room for springs below it");
	}
	filling = lrg_soft_filling_new (stuff, x * z * (high - below) / room_of (stuff));
	if (filling == NULL || !lrg_soft_body_add_filling (bed, filling, high - below) || !lrg_soft_body_set_cover (bed, cotton, 4e-4, 0.0))
		return is_no (s, error, "no mattress of that size can be made of it");
	world = new_world ();
	physics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (physics, down, NULL);
	lrg_soft_world_set_physics (world, physics, G_MAXUINT32);
	floor = lrg_physics_shape_new_box (5.0f, 0.5f, 5.0f);
	(void) lrg_dynamics_world_add_body (physics, floor, LRG_DYNAMICS_BODY_STATIC, 0.0f, ground, NULL, &body, NULL);
	put_at (0.0, 0.5 * high + 1e-4, 0.0, m);
	lrg_soft_body_place (bed, m);
	lrg_soft_world_add (world, LRG_SOFT_THING (bed));
	if (person)
	{
		const gfloat turned[4] = { 0.70710678f, 0.0f, 0.0f, 0.70710678f };

		shape = lrg_physics_shape_new_compound ();
		for (k = 0; k < G_N_ELEMENTS (lying); k++)
		{
			g_autoptr(LrgPhysicsShape) part = lrg_physics_shape_new_capsule (lying[k].r, lying[k].h);
			const gfloat               where[3] = { lying[k].x, lying[k].up, lying[k].z };

			(void) lrg_physics_shape_compound_add_child (shape, part, where, turned);
		}
	}
	else
		shape = ball ? lrg_physics_shape_new_sphere ((gfloat) radius) : lrg_physics_shape_new_box ((gfloat) edge, (gfloat) edge, (gfloat) edge);
	at[0] = at[2] = 0.0f;
	at[1] = (gfloat) (high + under + drop);
	if (!lrg_dynamics_world_add_body (physics, shape, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) mass, at, NULL, &body, error))
		return FALSE;
	way = lrg_substance_test_add_curve (test, "how high its lowest point is", "time", "s", "height", "m");
	push = lrg_substance_test_add_curve (test, "the push of the bed", "time", "s", "push", "N");
	for (i = 0; i < steps; i++)
	{
		gfloat  v[3];
		gdouble now;

		if (lrg_substance_bench_is_cancelled (bench))
			return FALSE;
		lrg_dynamics_world_step (physics, (gfloat) FRAME, NULL, NULL);
		(void) lrg_dynamics_world_get_position (physics, body, at, NULL);
		(void) lrg_dynamics_world_get_linear_velocity (physics, body, v, NULL);
		now = mass * ((v[1] - before[1]) / FRAME + G);
		before[1] = v[1];
		landed = landed || now > 0.05 * mass * G;
		felt = landed ? MAX (now, 0.0) : 0.0;
		most = MAX (most, felt);
		if (at[1] - under < lowest)
		{
			lowest = at[1] - under;
			back = lowest;
		}
		back = MAX (back, at[1] - under);
		lrg_substance_test_add_point (test, way, FRAME * i, at[1] - under);
		lrg_substance_test_add_point (test, push, FRAME * i, felt);
		if (i % 3 != 0)
			continue;
		lrg_substance_test_begin_frame (test, FRAME * i);
		draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, -0.6 * z, -0.05, 0.6 * z, 0.0);
		draw_body (test, bed, LRG_SUBSTANCE_ROLE_PIECE, 2);
		if (person)
			for (k = 0; k < G_N_ELEMENTS (lying); k++)
			{
				gfloat q[4], a[3] = { lying[k].x, lying[k].up, lying[k].z - lying[k].h }, b[3] = { lying[k].x, lying[k].up, lying[k].z + lying[k].h };

				(void) lrg_dynamics_world_get_orientation (physics, body, q, NULL);
				lrg_math3d_quat_rotate_vector (q, a, a);
				lrg_math3d_quat_rotate_vector (q, b, b);
				if (lying[k].h > 0.0f)
					draw_line (test, LRG_SUBSTANCE_ROLE_OTHER, LRG_SUBSTANCE_FORM_LINE, at[2] + a[2], at[1] + a[1], at[2] + b[2], at[1] + b[1], 2.0 * lying[k].r);
				draw_ball (test, LRG_SUBSTANCE_ROLE_OTHER, at[2] + a[2], at[1] + a[1], lying[k].r);
				draw_ball (test, LRG_SUBSTANCE_ROLE_OTHER, at[2] + b[2], at[1] + b[1], lying[k].r);
			}
		else if (ball)
			draw_ball (test, LRG_SUBSTANCE_ROLE_OTHER, at[2], at[1], radius);
		else
			draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, at[2] - edge, at[1] - edge, at[2] + edge, at[1] + edge);
	}
	rest = at[1] - under;
	lrg_substance_test_add_number (test, "sinks", high - rest, "m", "how deep it lies in the end");
	lrg_substance_test_add_number (test, "deepest", high - lowest, "m", "how deep it got at first");
	lrg_substance_test_add_number (test, "push", most, "N", "the most the bed pushed with");
	lrg_substance_test_add_number (test, "brakes", most / (mass * G), NULL, "that by its weight");
	lrg_substance_test_add_number (test, "back", back - lowest, "m", "how far it came up again");
	{
		const gboolean    through = lowest < 0.05 * high;
		g_autofree gchar *t_mass = _lrg_substance_say (mass, "kg"), *t_drop = _lrg_substance_say (drop, "m"), *t_deep = _lrg_substance_say (high - lowest, "m");
		g_autofree gchar *t_rest = _lrg_substance_say (high - rest, "m"), *t_most = _lrg_substance_say (most, "N");

		say (test, !through, "%s from %s sink in by %s, are pushed back with up to %s, and lie %s deep%s.", t_mass, t_drop, t_deep, t_most, t_rest, through ? "; they went down to the ground" : "");
	}
	return TRUE;
}

/* ==========================================================================
 * Somebody who is pushed
 * ========================================================================== */

/* the bones of examples/data/photoreal-game/people/person.rig.yaml that physics needs */
static const gchar rig_text[] =
	"version: 1\n"
	"name: person\n"
	"mirror: true\n"
	"bones:\n"
	"  - {name: hips, at: [-0.010, 0.960, 0], to: [-0.010, 1.060, 0], radius: 0.120}\n"
	"  - {name: spine, parent: hips, at: [-0.012, 1.070, 0], to: [-0.015, 1.200, 0], radius: 0.115}\n"
	"  - {name: chest, parent: spine, at: [-0.015, 1.210, 0], to: [-0.022, 1.400, 0], radius: 0.130}\n"
	"  - {name: neck, parent: chest, at: [-0.034, 1.455, 0], to: [-0.018, 1.540, 0], radius: 0.055}\n"
	"  - {name: head, parent: neck, at: [-0.018, 1.555, 0], to: [-0.005, 1.680, 0], radius: 0.085}\n"
	"  - {name: clavicle.L, parent: chest, at: [-0.015, 1.410, -0.030], to: [-0.022, 1.420, -0.150], radius: 0.060}\n"
	"  - {name: upper_arm.L, parent: clavicle.L, at: [-0.022, 1.405, -0.180], to: [-0.022, 1.179, -0.338], radius: 0.052}\n"
	"  - {name: lower_arm.L, parent: upper_arm.L, at: [-0.022, 1.175, -0.341], to: [-0.008, 1.082, -0.406], radius: 0.043}\n"
	"  - {name: hand.L, parent: lower_arm.L, at: [0.006, 0.985, -0.474], to: [0.012, 0.920, -0.519], radius: 0.035}\n"
	"  - {name: upper_leg.L, parent: hips, at: [-0.005, 0.915, -0.092], to: [0.002, 0.520, -0.100], radius: 0.078}\n"
	"  - {name: lower_leg.L, parent: upper_leg.L, at: [0.002, 0.500, -0.100], to: [-0.022, 0.140, -0.103], radius: 0.052}\n"
	"  - {name: foot.L, parent: lower_leg.L, at: [-0.028, 0.085, -0.104], to: [0.065, 0.035, -0.110], radius: 0.036}\n"
	"  - {name: toes.L, parent: foot.L, at: [0.098, 0.028, -0.112], to: [0.160, 0.024, -0.115], radius: 0.030}\n"
	"limbs:\n"
	"  - {name: hand.L, bones: [upper_arm.L, lower_arm.L, hand.L], pole: [-1, -0.25, -0.35]}\n"
	"  - {name: foot.L, bones: [upper_leg.L, lower_leg.L, foot.L], pole: [1, 0, -0.08], heel: [-0.070, 0, -0.104], ball: [0.100, 0, -0.112], toes: toes.L}\n";

static void
draw_part (LrgSubstanceTest *test,
           LrgDynamicsWorld *physics,
           guint             body,
           guint             axis,
           gdouble           sign)
{
	LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (physics, body);
	gfloat           at[3], q[4], a[3] = { 0.0f, 0.0f, 0.0f }, b[3], low[3], high[3];
	gdouble          thick;
	guint            k, longest = 1;

	if (shape == NULL)
		return;
	(void) lrg_dynamics_world_get_position (physics, body, at, NULL);
	(void) lrg_dynamics_world_get_orientation (physics, body, q, NULL);
	lrg_physics_shape_get_local_bounds (shape, low, high);
	for (k = 0; k < 3; k++)
		if (high[k] - low[k] > high[longest] - low[longest])
			longest = k;
	thick = MIN (high[(longest + 1) % 3] - low[(longest + 1) % 3], high[(longest + 2) % 3] - low[(longest + 2) % 3]);
	for (k = 0; k < 3; k++)
		a[k] = b[k] = 0.5f * (low[k] + high[k]);
	a[longest] = low[longest] + 0.5f * (gfloat) thick;
	b[longest] = high[longest] - 0.5f * (gfloat) thick;
	lrg_math3d_quat_rotate_vector (q, a, a);
	lrg_math3d_quat_rotate_vector (q, b, b);
	draw_line (test, LRG_SUBSTANCE_ROLE_OTHER, LRG_SUBSTANCE_FORM_LINE, sign * (at[axis] + a[axis]), at[1] + a[1], sign * (at[axis] + b[axis]), at[1] + b[1], thick);
	draw_ball (test, LRG_SUBSTANCE_ROLE_OTHER, sign * (at[axis] + a[axis]), at[1] + a[1], 0.5 * thick);
	draw_ball (test, LRG_SUBSTANCE_ROLE_OTHER, sign * (at[axis] + b[axis]), at[1] + b[1], 0.5 * thick);
}

static gboolean
test_shove (LrgSubstanceBench  *bench,
            LrgSubstance       *s,
            LrgSubstanceTest   *test,
            gpointer            user_data,
            GError            **error)
{
	const gdouble                push = ask_option (bench, test, "push"), mass = ask_option (bench, test, "body-mass"), female = ask_option (bench, test, "female"), lasts = ask_option (bench, test, "time");
	g_autofree gchar            *toward = lrg_substance_bench_get_word (bench, "shove", "toward"), *bone = lrg_substance_bench_get_word (bench, "shove", "at");
	LrgSubstance                *sole = lrg_substance_library_get (lrg_substance_library_get_default (), "rubber", error);
	g_autoptr(LrgSubstancePair)  pair = NULL;
	g_autoptr(LrgRig)            rig = NULL;
	g_autoptr(LrgPhysicsAsset)   asset = NULL;
	g_autoptr(LrgSkeleton)       skeleton = NULL;
	g_autoptr(LrgDynamicsWorld)  physics = NULL;
	g_autoptr(LrgRagdoll)        doll = NULL;
	g_autoptr(LrgLivingBody)     body = NULL;
	g_autoptr(LrgPhysicsShape)   floor = lrg_physics_shape_new_box (60.0f, 0.5f, 60.0f);
	const gfloat                 down[3] = { 0.0f, (gfloat) -G, 0.0f }, ground[3] = { 0.0f, -0.5f, 0.0f };
	const gboolean               aside = g_strcmp0 (toward, "left") == 0 || g_strcmp0 (toward, "right") == 0;
	const guint                  axis = aside ? 2 : 0;
	const gdouble                sign = g_strcmp0 (toward, "forward") == 0 || g_strcmp0 (toward, "right") == 0 ? 1.0 : -1.0;
	const guint                  shoved = 30, steps = (guint) (lasts / FRAME);
	gfloat                       center[3] = { 0.0f, 0.0f, 0.0f }, start[3] = { 0.0f, 0.0f, 0.0f }, velocity[3], capture[3], impulse[3] = { 0.0f, 0.0f, 0.0f };
	gdouble                      friction, most = 0.0, far = 0.0, quiet_at = NAN, out, felt;
	guint                        i, k, floor_body, force, lean, taken = 0, counted = 0;
	gboolean                     fell = FALSE, caught = FALSE;
	LrgLivingState               state = LRG_LIVING_STANDS;

	(void) user_data;
	if (sole == NULL)
		return FALSE;
	pair = lrg_substance_library_get_pair (lrg_substance_library_get_default (), sole, s);
	friction = ask_option (bench, test, "friction");
	if (friction <= 0.0)
		friction = pair != NULL ? lrg_substance_pair_get_friction (pair, 0.0, ask_option (bench, test, "temperature")) : NAN;
	if (!isfinite (friction))
		return is_no (s, error, "nobody knows how soles slide on it; say friction=0.6");
	rig = lrg_rig_new_from_data (rig_text, -1, error);
	asset = rig != NULL ? lrg_physics_asset_new_for_person (rig, mass, female, error) : NULL;
	skeleton = rig != NULL ? lrg_rig_create_skeleton (rig) : NULL;
	doll = asset != NULL ? lrg_ragdoll_new (asset, skeleton, error) : NULL;
	physics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (physics, down, NULL);
	(void) lrg_dynamics_world_add_body (physics, floor, LRG_DYNAMICS_BODY_STATIC, 0.0f, ground, NULL, &floor_body, NULL);
	(void) lrg_dynamics_world_set_body_material (physics, floor_body, (gfloat) friction, 0.0f, NULL);
	if (doll == NULL || !lrg_ragdoll_add_to_world (doll, physics, error))
		return FALSE;
	for (i = 0; i < lrg_ragdoll_get_part_count (doll); i++)
		(void) lrg_dynamics_world_set_body_material (physics, lrg_ragdoll_get_body (doll, i), (gfloat) friction, 0.0f, NULL);
	body = lrg_living_body_new (doll, error);
	if (body == NULL)
		return FALSE;
	g_object_set (body, "female", (gfloat) female, "rises", is_word (bench, test, "rises", "yes"), NULL);
	for (k = LRG_LIVING_REGION_TRUNK; k < LRG_LIVING_N_REGIONS; k++)
	{
		lrg_living_body_set_region_strength (body, (LrgLivingRegion) k, (gfloat) ask_option (bench, test, "strength"));
		lrg_living_body_set_tiredness (body, (LrgLivingRegion) k, (gfloat) ask_option (bench, test, "tired"));
	}
	impulse[axis] = (gfloat) (sign * push / 6.0);
	force = lrg_substance_test_add_curve (test, "the ground under both feet", "time", "s", "push", "N");
	lean = lrg_substance_test_add_curve (test, "how far the weight went", "time", "s", "way", "m");
	for (i = 0; i < steps; i++)
	{
		const gdouble now = FRAME * ((gdouble) i - shoved);

		if (lrg_substance_bench_is_cancelled (bench))
			return FALSE;
		/* a tenth of a second long, as of two hands */
		if (i >= shoved && i < shoved + 6)
			(void) lrg_living_body_push (body, bone, impulse, NULL);
		lrg_dynamics_world_step (physics, (gfloat) FRAME, NULL, NULL);
		out = lrg_living_body_get_balance (body, center, velocity, capture);
		(void) out;
		if (i + 1 == shoved)
			memcpy (start, center, sizeof start);
		state = lrg_living_body_get_state (body);
		felt = lrg_living_body_get_foot_force (body, 0) + lrg_living_body_get_foot_force (body, 1);
		fell = fell || state == LRG_LIVING_FALLS || state == LRG_LIVING_LIES;
		taken = lrg_living_body_get_n_steps (body);
		if (i >= shoved)
		{
			const gdouble way = sign * (center[axis] - start[axis]);

			far = MAX (far, way);
			most = MAX (most, felt);
			lrg_substance_test_add_point (test, force, now, felt);
			lrg_substance_test_add_point (test, lean, now, way);
			if (taken > counted)
			{
				g_autofree gchar *word = g_strdup_printf ("step %u", taken);

				counted = taken;
				if (counted <= 6)
					lrg_substance_test_add_mark (test, lean, now, way, word);
			}
			if (isfinite (quiet_at) && now > quiet_at + 0.5)
				caught = TRUE;
			if (caught)
				;
			else if ((state != LRG_LIVING_STANDS && state != LRG_LIVING_STEPS) || sqrt (velocity[0] * velocity[0] + velocity[2] * velocity[2]) > 0.2)
				quiet_at = NAN;
			else if (isnan (quiet_at))
				quiet_at = now;
		}
		if (i % 3 != 0 || i + 9 < shoved)
			continue;
		lrg_substance_test_begin_frame (test, now);
		draw_box (test, LRG_SUBSTANCE_ROLE_PIECE, -0.8, -0.12, MAX (0.8, 2.4), 0.0);
		for (k = 0; k < lrg_ragdoll_get_part_count (doll); k++)
			draw_part (test, physics, lrg_ragdoll_get_body (doll, k), axis, sign);
		if (i >= shoved && i < shoved + 12)
			draw_line (test, LRG_SUBSTANCE_ROLE_FORCE, LRG_SUBSTANCE_FORM_ARROW, -0.75, 1.3, -0.25, 1.3, 0.05);
	}
	lrg_substance_test_add_number (test, "steps", taken, NULL, "how many they took");
	lrg_substance_test_add_number (test, "way", far, "m", "how far their weight went");
	lrg_substance_test_add_number (test, "fell", fell ? 1.0 : 0.0, NULL, "1: they did");
	lrg_substance_test_add_number (test, "ground", most, "N", "the most the ground pushed with, across it");
	lrg_substance_test_add_number (test, "ground-by-weight", most / (mass * G), NULL, "that by their weight");
	lrg_substance_test_add_number (test, "quiet", quiet_at, "s", "from when on they are on their feet and slower than 0.2 m/s, for half a second at least");
	lrg_substance_test_add_number (test, "friction", friction, NULL, "of soles of rubber on it, while they slide");
	{
		g_autofree gchar *t_push = _lrg_substance_say (push / mass, "m/s"), *t_friction = _lrg_substance_say (friction, NULL);
		g_autofree gchar *t_steps = taken == 0 ? g_strdup ("no step") : taken == 1 ? g_strdup ("one step") : g_strdup_printf ("%u steps", taken);

		if (fell)
			say (test, FALSE, "A push of %.0f N s, which makes them faster by %s, is too much: they take %s and fall. Friction %s.", push, t_push, t_steps, t_friction);
		else
			say (test, TRUE, "A push of %.0f N s makes them faster by %s: they take %s and stay on their feet. Friction %s.", push, t_push, t_steps, t_friction);
	}
	return TRUE;
}

/* ==========================================================================
 * A coat that gets wet
 * ========================================================================== */

#define ROUND_BACK (16u)

/* the back of an animal, half a barrel of 0.6 by 0.3 m; and all of it, of a square metre */
static LrgConditionSurface *
new_back (gdouble  *out_area,
          GError  **error)
{
	gfloat  positions[3 * (ROUND_BACK + 1) * 7];
	guint32 indices[6 * ROUND_BACK * 6];
	guint   r, s, n = 0;

	for (r = 0; r <= 6; r++)
		for (s = 0; s <= ROUND_BACK; s++)
		{
			const gdouble a = G_PI * s / ROUND_BACK;
			gfloat       *p = positions + 3 * (r * (ROUND_BACK + 1) + s);

			p[0] = 0.1f * (gfloat) r - 0.3f;
			p[1] = (gfloat) (0.15 * sin (a));
			p[2] = (gfloat) (-0.15 * cos (a));
		}
	for (r = 0; r < 6; r++)
		for (s = 0; s < ROUND_BACK; s++)
		{
			const guint32 a = r * (ROUND_BACK + 1) + s, b = a + ROUND_BACK + 1;
			const guint32 two[6] = { a, a + 1, b + 1, a, b + 1, b };

			memcpy (indices + n, two, sizeof two);
			n += 6;
		}
	*out_area = G_PI * 0.15 * 0.6;
	return lrg_condition_surface_new_mesh (positions, G_N_ELEMENTS (positions), NULL, indices, n, 96, error);
}

static gboolean
test_wet (LrgSubstanceBench  *bench,
          LrgSubstance       *s,
          LrgSubstanceTest   *test,
          gpointer            user_data,
          GError            **error)
{
	const gdouble                  pour = ask_option (bench, test, "water"), speed = ask_option (bench, test, "speed"), lasts = ask_option (bench, test, "time");
	const gdouble                  soap = ask_option (bench, test, "soap");
	const gboolean                 shakes = is_word (bench, test, "shakes", "yes");
	const gfloat                   top[3] = { 0.0f, 0.15f, 0.0f };
	g_autoptr(LrgConditionSurface) back = NULL;
	g_autoptr(LrgCoatWater)        water = NULL;
	LrgCoatTraits                  traits;
	LrgConditionWeather            weather;
	LrgCoatTotals                  t;
	LrgCoatLook                    look;
	gfloat                         m[16];
	gdouble                        area, now = 0.0, dt, got, shaken = 0.0, soaked = 0.0, dry_at = NAN, bare;
	guint                          all, fibre, k, frames;

	(void) user_data;
	if (!lrg_coat_traits_init (&traits, lrg_substance_ask, s))
		return is_no (s, error, "that is no coat; there are human-hair, dog-coat, otter-fur, sheep-fleece, duck-feathers");
	back = new_back (&area, error);
	if (back == NULL)
		return FALSE;
	water = lrg_coat_water_new (back, &traits);
	put_at (0.0, 0.0, 0.0, m);
	lrg_coat_water_set_pose (water, m, NULL);
	lrg_condition_weather_init (&weather);
	weather.temperature = ask_option (bench, test, "temperature");
	weather.humidity = ask_option (bench, test, "humidity") / 100.0;
	weather.wind = ask_option (bench, test, "wind");
	weather.rain = ask_option (bench, test, "rain") / 3600.0;
	lrg_coat_water_set_weather (water, &weather);
	if (soap > 0.0)
		lrg_coat_water_wash (water, top, 1.0, soap);
	lrg_coat_water_get_totals (water, &t);
	bare = t.insulation;
	got = pour > 0.0 ? lrg_coat_water_splash (water, top, 0.6, pour, speed) : 0.0;
	all = lrg_substance_test_add_curve (test, "water in the coat", "time", "s", "water", "kg/m2");
	fibre = lrg_substance_test_add_curve (test, "of it in the hairs themselves", "time", "s", "water", "kg/m2");
	for (frames = 0; now < lasts && frames < 400; frames++)
	{
		const gdouble by = now;

		if (lrg_substance_bench_is_cancelled (bench))
			return FALSE;
		lrg_coat_water_get_totals (water, &t);
		lrg_coat_water_get_look (water, 40, &look);
		soaked = MAX (soaked, t.mass / area);
		lrg_substance_test_add_point (test, all, now, t.mass / area);
		lrg_substance_test_add_point (test, fibre, now, t.fibre / area);
		if (isnan (dry_at) && now > 1.0 && t.between < 0.02 * MAX (soaked * area, 1e-9))
			dry_at = now;
		if (frames % 4 == 0)
		{
			/* hairs on a skin, that fall together as far as they do */
			const gdouble high = traits.depth, tall = MAX (high * (1.0 - 0.6 * look.flat), 0.15 * high), w = 4.0 * high;
			const gdouble full = CLAMP (t.between / area / MAX (0.6 * 998.0 * high, 1e-9), 0.0, 1.0);

			lrg_substance_test_begin_frame (test, now);
			draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, -w, -0.5 * high, w, 0.0);
			if (full > 0.0)
				draw_box (test, LRG_SUBSTANCE_ROLE_WATER, -w, 0.0, w, full * tall);
			for (k = 0; k < 48; k++)
			{
				const gdouble root = w * (2.0 * (k + 0.5) / 48.0 - 1.0), lock = w * (2.0 * (k / 6 + 0.5) / 8.0 - 1.0);
				const gdouble tip = root + (lock - root) * 0.95 * look.clump;

				draw_line (test, LRG_SUBSTANCE_ROLE_PIECE, LRG_SUBSTANCE_FORM_LINE, root, 0.0, tip, tall, 0.035 * high);
			}
		}
		/* in steps that grow: a coat drips in seconds and dries in hours */
		dt = CLAMP (0.04 * now, 0.1, lasts / 60.0);
		now += dt;
		lrg_coat_water_advance (water, dt);
		if (shakes && by < 8.0 && now >= 8.0)
		{
			gdouble acceleration;

			(void) lrg_coat_law_get_shake (ask_option (bench, test, "body-mass"), &acceleration);
			lrg_substance_test_add_mark (test, all, by, t.mass / area, "it shakes itself");
			shaken = lrg_coat_water_shake (water, acceleration) / area;
		}
	}
	lrg_coat_water_get_totals (water, &t);
	lrg_coat_water_get_look (water, 40, &look);
	lrg_substance_test_add_number (test, "took", soaked, "kg/m2", "the most it held");
	lrg_substance_test_add_number (test, "let-in", got / area, "kg/m2", "what of the water that was poured got in at once");
	lrg_substance_test_add_number (test, "shaken", shaken, "kg/m2", "what shaking threw off");
	lrg_substance_test_add_number (test, "left", t.mass / area, "kg/m2", "what is in it in the end");
	lrg_substance_test_add_number (test, "in-hairs", t.fibre / area, "kg/m2", "of that in the hairs themselves");
	lrg_substance_test_add_number (test, "drained", dry_at, "s", "until nothing hangs between the hairs any more");
	lrg_substance_test_add_number (test, "clumped", look.clump, NULL, "how far hairs fell together, 0 to 1");
	lrg_substance_test_add_number (test, "warmth", t.insulation, NULL, "K m2/W in the end");
	lrg_substance_test_add_number (test, "warmth-dry", bare, NULL, "K m2/W before");
	{
		g_autofree gchar *t_took = _lrg_substance_say (soaked, "kg/m2"), *t_left = _lrg_substance_say (t.mass / area, "kg/m2"), *t_time = _lrg_substance_say (now, "s");
		g_autofree gchar *t_shaken = _lrg_substance_say (shaken, "kg/m2");
		const gboolean    dry = soaked < 0.05 * MAX (pour, 0.02);

		if (dry)
			say (test, TRUE, "Water runs off it: it never holds more than %s.", t_took);
		else if (shaken > 0.0)
			say (test, FALSE, "It holds up to %s; shaking throws off %s, and after %s %s are left.", t_took, t_shaken, t_time, t_left);
		else
			say (test, FALSE, "It holds up to %s; after %s %s are left.", t_took, t_time, t_left);
	}
	return TRUE;
}

/* ==========================================================================
 * Hair on a head that turns
 * ========================================================================== */

#define HEAD (0.09)

static LrgMeshData *
new_head (void)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        r, s;

	for (r = 0; r <= 16; r++)
		for (s = 0; s < 28; s++)
		{
			const gdouble a = G_PI * r / 16.0, b = 2.0 * G_PI * s / 28.0;

			(void) lrg_mesh_data_add_vertex (mesh, (gfloat) (HEAD * sin (a) * sin (b)), (gfloat) (HEAD * cos (a)), (gfloat) (HEAD * sin (a) * cos (b)));
		}
	for (r = 0; r < 16; r++)
		for (s = 0; s < 28; s++)
		{
			const guint a = r * 28 + s, b = r * 28 + (s + 1) % 28;

			if (r > 0)
				lrg_mesh_data_add_triangle (mesh, a, b + 28, b);
			if (r + 1 < 16)
				lrg_mesh_data_add_triangle (mesh, a, a + 28, b + 28);
		}
	lrg_mesh_data_weld (mesh, 1e-6f, 1e-4f);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

static gboolean
test_swing (LrgSubstanceBench  *bench,
            LrgSubstance       *s,
            LrgSubstanceTest   *test,
            gpointer            user_data,
            GError            **error)
{
	const gdouble             length = ask_option (bench, test, "length"), turn = ask_option (bench, test, "turn") * G_PI / 180.0, within = ask_option (bench, test, "within");
	const gdouble             wind = ask_option (bench, test, "wind"), lasts = ask_option (bench, test, "time"), wet = ask_option (bench, test, "water");
	const guint               guides = (guint) (ask_option (bench, test, "guides") + 0.5);
	g_autoptr(LrgMeshData)    head = NULL;
	g_autoptr(LrgGroom)       groom = lrg_groom_new ("head");
	g_autoptr(LrgGroomLayer)  layer = lrg_groom_layer_new ("hair", LRG_GROOM_KIND_HAIR);
	g_autoptr(LrgGroomShape)  crown = lrg_groom_shape_new_sphere (0.0f, (gfloat) HEAD, 0.0f, (gfloat) HEAD);
	g_autoptr(LrgGroomCoat)   coat = NULL;
	g_autoptr(LrgGroomMotion) motion = NULL;
	g_autoptr(LrgCoatWater)   water = NULL;
	LrgCoatTraits             traits;
	LrgGroomMotionReport      report;
	gfloat                    m[16];
	gdouble                   most = 0.0, at_end = 0.0, stretch = 0.0, still = NAN;
	guint                     i, g, n, nodes, curve, steps = (guint) (lasts / FRAME);

	(void) user_data;
	if (!lrg_coat_traits_init (&traits, lrg_substance_ask, s))
		return is_no (s, error, "that is no hair; there are human-hair, damaged-hair, dog-coat, sheep-fleece");
	head = new_head ();
	g_object_set (layer, "count", guides, "length", (gfloat) length, "length-random", 0.08f, "width", 0.0004f, "segments", 14, "lift", 45.0f, "comb", 0.8f, "gravity", 1.6f,
	              "clump", 0.2f, "clump-size", 0.02f, "skin-offset", 0.002f, "root-depth", 0.001f, NULL);
	lrg_groom_layer_add_area (layer, crown);
	lrg_groom_add_layer (groom, layer);
	coat = lrg_groom_grow (groom, head, error);
	motion = coat != NULL ? lrg_groom_motion_new (coat, 0, guides, lrg_substance_get_name (s), error) : NULL;
	if (motion == NULL)
		return FALSE;
	lrg_groom_motion_set_skin (motion, head);
	if (wet > 0.0)
	{
		gsize                          n_floats, n_indices;
		const gfloat                  *positions = lrg_mesh_data_get_positions (head, &n_floats);
		const guint32                 *indices = lrg_mesh_data_get_indices (head, &n_indices);
		g_autoptr(LrgConditionSurface) scalp = lrg_condition_surface_new_mesh (positions, n_floats, NULL, indices, n_indices, 64, error);
		const gfloat                   top[3] = { 0.0f, (gfloat) HEAD, 0.0f };

		if (scalp == NULL)
			return FALSE;
		water = lrg_coat_water_new (scalp, &traits);
		(void) lrg_coat_water_splash (water, top, 0.4, wet, 1.0);
		for (i = 0; i < 10; i++)
			lrg_coat_water_advance (water, 0.1);
		lrg_groom_motion_set_water (motion, water);
	}
	lrg_groom_motion_set_wind (motion, (gfloat) wind, 0.0f, 0.0f);
	curve = lrg_substance_test_add_curve (test, "how far the tips are from where they rest", "time", "s", "way", "m");
	for (i = 0; i < steps; i++)
	{
		const gdouble now = FRAME * i, share = CLAMP ((now - 0.2) / MAX (within, FRAME), 0.0, 1.0);
		const gfloat  a = (gfloat) (turn * share * share * (3.0 - 2.0 * share));
		const gfloat *p;

		if (lrg_substance_bench_is_cancelled (bench))
			return FALSE;
		lrg_math3d_identity (m);
		m[0] = m[10] = cosf (a);
		m[2] = -sinf (a);
		m[8] = sinf (a);
		lrg_groom_motion_step (motion, m, FRAME);
		lrg_groom_motion_get_report (motion, &report);
		most = MAX (most, report.lag);
		stretch = MAX (stretch, report.stretch);
		at_end = report.lag;
		if (share >= 1.0 && at_end < 0.02)
			still = isnan (still) ? MAX (now - 0.2 - within, 0.0) : still;
		else
			still = NAN;
		lrg_substance_test_add_point (test, curve, now, report.lag);
		if (i % 3 != 0)
			continue;
		lrg_substance_test_begin_frame (test, now);
		draw_ball (test, LRG_SUBSTANCE_ROLE_OTHER, 0.0, 0.0, HEAD);
		/* where the face looks */
		draw_ball (test, LRG_SUBSTANCE_ROLE_OTHER, HEAD * sin (a), -0.1 * HEAD, 0.2 * HEAD);
		p = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_groom_motion_get_rods (motion)), NULL);
		(void) lrg_groom_motion_get_shifts (motion, &n, &nodes);
		for (g = 0; g < n; g++)
		{
			LrgSubstancePoint line[64];
			guint             first, many, k;

			if (!lrg_soft_rods_get_strand (lrg_groom_motion_get_rods (motion), g, &first, &many))
				continue;
			many = MIN (many, G_N_ELEMENTS (line));
			for (k = 0; k < many; k++)
			{
				line[k].x = p[3 * (first + k)];
				line[k].y = p[3 * (first + k) + 1];
			}
			lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_PIECE, LRG_SUBSTANCE_FORM_LINE, line, many, 0.02 * HEAD, 1.0);
		}
	}
	lrg_substance_test_add_number (test, "swings-out", most, "m", "the most the tips were from where they rest");
	lrg_substance_test_add_number (test, "at-end", at_end, "m", "how far they are in the end; in wind they stay out");
	lrg_substance_test_add_number (test, "still", still, "s", "until they are within 2 cm, after the head stands");
	lrg_substance_test_add_number (test, "longer", stretch, NULL, "share by which a strand was stretched at the most");
	{
		g_autofree gchar *t_most = _lrg_substance_say (most, "m"), *t_still = _lrg_substance_say (still, "s"), *t_end = _lrg_substance_say (at_end, "m"), *t_length = _lrg_substance_say (length, "m");

		if (still < 0.05)
			say (test, TRUE, "%s of hair swing out by %s and stop with the head.", t_length, t_most);
		else if (isfinite (still))
			say (test, TRUE, "%s of hair swing out by %s and hang still %s after the head does.", t_length, t_most, t_still);
		else
			say (test, TRUE, "%s of hair are blown and swung out by up to %s; in the end they are %s off.", t_length, t_most, t_end);
	}
	return TRUE;
}

/* ==========================================================================
 * Which there are
 * ========================================================================== */

static void
warm_and_wet (const gchar *kind)
{
	lrg_substance_test_register_option (kind, "temperature", "K", 293.15, 20.0, 3000.0, "how warm it is");
	lrg_substance_test_register_option (kind, "wetness", "1", 0.0, 0.0, 10.0, "kg of water in it by kg of dry material");
}

void
_lrg_soft_bench_register (void)
{
	lrg_substance_test_register ("cushion", "Press a cushion", "A round plate is pressed into a pillow or a block of foam, slowly, as hard as one says.", test_cushion, NULL, NULL);
	lrg_substance_test_set_group ("cushion", GROUP);
	lrg_substance_test_register_option ("cushion", "push", "N", 100.0, 0.1, 1e4, "how hard the plate presses in the end");
	lrg_substance_test_register_option ("cushion", "mass", "kg", 0.0, 0.0, 100.0, "of the filling; 0: as much as fills it");
	lrg_substance_test_register_word ("cushion", "shape", "usual", "usual pillow box", "two sheets sewn round their rim, or a block; usual: fibres in a pillow, foam as a block");
	lrg_substance_test_register_option ("cushion", "size-x", "m", 0.6, 0.05, 3.0, "how wide it is");
	lrg_substance_test_register_option ("cushion", "size-z", "m", 0.6, 0.05, 3.0, "how deep it is");
	lrg_substance_test_register_option ("cushion", "height", "m", 0.2, 0.01, 1.0, "how high it is made");
	lrg_substance_test_register_option ("cushion", "plate", "m", 0.202, 0.01, 2.0, "how wide the plate is");
	lrg_substance_test_register_option ("cushion", "speed", "m/s", 0.05, 0.005, 1.0, "how fast the plate comes down");
	lrg_substance_test_register_word ("cushion", "cover", "cotton", NULL, "what it is sewn of");
	lrg_substance_test_register_option ("cushion", "cover-thickness", "m", 2.5e-4, 1e-5, 0.01, "of that cloth");
	lrg_substance_test_register_option ("cushion", "cell", "m", 0.07, 0.0, 1.0, "edge of the cubes it is worked out in; 0: by its size");
	warm_and_wet ("cushion");
	lrg_substance_test_register_preset ("cushion", "Pillow of down, 600 g", "down", "mass=600 g; height=208 mm");
	lrg_substance_test_register_preset ("cushion", "Pillow of feathers, 600 g", "feathers", "mass=600 g; height=174 mm");
	lrg_substance_test_register_preset ("cushion", "Pillow of polyester, 600 g", "polyester-filling", "mass=600 g; height=196 mm");
	lrg_substance_test_register_preset ("cushion", "Flat pillow of a hotel", "polyester-filling", "mass=350 g; size-x=70 cm; size-z=45 cm; height=14 cm");
	lrg_substance_test_register_preset ("cushion", "Seat of foam, somebody sits", "seat-foam", "shape=box; size-x=50 cm; size-z=50 cm; height=10 cm; plate=35 cm; push=600 N; cell=5 cm");
	lrg_substance_test_register_preset ("cushion", "Memory foam under a head", "memory-foam", "shape=box; size-x=60 cm; size-z=40 cm; height=11 cm; plate=16 cm; push=50 N; cell=5 cm");
	lrg_substance_test_register_preset ("cushion", "The same in the cold, 5 C", "memory-foam", "shape=box; size-x=60 cm; size-z=40 cm; height=11 cm; plate=16 cm; push=50 N; cell=5 cm; temperature=5 C");

	lrg_substance_test_register ("hang", "Hang a rod", "A rod sticks out of a wall; a weight hangs on its end, and falls off after two seconds.", test_hang, NULL, NULL);
	lrg_substance_test_set_group ("hang", GROUP);
	lrg_substance_test_register_option ("hang", "load", "kg", 0.2, 0.0, 1e5, "the weight");
	lrg_substance_test_register_option ("hang", "length", "m", 1.0, 0.01, 50.0, "how far it sticks out");
	lrg_substance_test_register_option ("hang", "thickness", "m", 0.01, 1e-5, 1.0, "how thick it is");
	lrg_substance_test_register_option ("hang", "width", "m", 0.0, 0.0, 5.0, "how wide a slat is; 0: a round rod");
	warm_and_wet ("hang");
	lrg_substance_test_register_preset ("hang", "Fishing rod with a fish", "glass-fibre", "length=2.4 m; thickness=7 mm; load=300 g");
	lrg_substance_test_register_preset ("hang", "Slat of a bed", "beech", "length=40 cm; thickness=8 mm; width=5 cm; load=8 kg");
	lrg_substance_test_register_preset ("hang", "Wire of 2 mm that stays bent", "mild-steel", "length=50 cm; thickness=2 mm; load=400 g");
	lrg_substance_test_register_preset ("hang", "Rubber hose", "rubber", "length=30 cm; thickness=2 cm; load=20 g");
	lrg_substance_test_register_preset ("hang", "Bamboo cane", "bamboo", "length=1.5 m; thickness=12 mm; load=500 g");

	lrg_substance_test_register ("bed", "Drop on a mattress", "Somebody stiff, a ball or a crate falls on a mattress that is filled with it.", test_bed, NULL, NULL);
	lrg_substance_test_set_group ("bed", GROUP);
	lrg_substance_test_register_option ("bed", "drop", "m", 0.3, 0.0, 10.0, "how far it falls");
	lrg_substance_test_register_word ("bed", "what", "person", "person ball crate", "what falls: somebody stiff who lies, a ball, a crate");
	lrg_substance_test_register_option ("bed", "mass", "kg", 75.0, 0.1, 500.0, "how heavy that is");
	lrg_substance_test_register_word ("bed", "springs", "yes", "yes no", "whether springs of steel are three quarters of its height, below");
	lrg_substance_test_register_option ("bed", "height", "m", 0.2, 0.04, 1.0, "how high the mattress is");
	lrg_substance_test_register_option ("bed", "size-x", "m", 0.9, 0.3, 3.0, "how wide it is");
	lrg_substance_test_register_option ("bed", "size-z", "m", 1.9, 0.3, 3.0, "how long it is");
	lrg_substance_test_register_option ("bed", "time", "s", 2.0, 0.2, 20.0, "how long one looks");
	lrg_substance_test_register_option ("bed", "cell", "m", 0.1, 0.03, 0.5, "edge of the cubes it is worked out in");
	warm_and_wet ("bed");
	lrg_substance_test_register_preset ("bed", "Springs and foam, somebody lets themselves fall", "seat-foam", "springs=yes; drop=30 cm");
	lrg_substance_test_register_preset ("bed", "Foam alone, 20 cm", "seat-foam", "springs=no; drop=30 cm");
	lrg_substance_test_register_preset ("bed", "Memory foam, laid down gently", "memory-foam", "springs=no; drop=2 cm; time=4 s");
	lrg_substance_test_register_preset ("bed", "Futon of cotton, 10 cm", "cotton-filling", "springs=no; height=10 cm; drop=20 cm");
	lrg_substance_test_register_preset ("bed", "A ball of 5 kg from 1 m", "seat-foam", "what=ball; mass=5 kg; drop=1 m");

	lrg_substance_test_register ("shove", "Push somebody", "Somebody in rubber soles stands on a floor of it and is pushed for a tenth of a second.", test_shove, NULL, NULL);
	lrg_substance_test_set_group ("shove", GROUP);
	lrg_substance_test_register_option ("shove", "push", "N s", 40.0, 0.0, 1000.0, "the push; 40 N s are a rough shove");
	lrg_substance_test_register_word ("shove", "toward", "forward", "forward back left right", "where they are pushed to");
	lrg_substance_test_register_word ("shove", "at", "chest", "chest head hips", "where they are touched");
	lrg_substance_test_register_option ("shove", "body-mass", "kg", 75.0, 20.0, 300.0, "how heavy they are");
	lrg_substance_test_register_option ("shove", "strength", "1", 1.0, 0.0, 5.0, "of their muscles, 1: healthy");
	lrg_substance_test_register_option ("shove", "tired", "1", 0.0, 0.0, 1.0, "how tired they are");
	lrg_substance_test_register_option ("shove", "female", "1", 0.0, 0.0, 1.0, "0 for a man's body, 1 for a woman's");
	lrg_substance_test_register_word ("shove", "rises", "no", "yes no", "whether they try to get up again");
	lrg_substance_test_register_option ("shove", "friction", "1", 0.0, 0.0, 5.0, "of the floor; 0: by its material and rubber");
	lrg_substance_test_register_option ("shove", "time", "s", 4.0, 1.0, 30.0, "how long one looks");
	lrg_substance_test_register_option ("shove", "temperature", "K", 293.15, 20.0, 3000.0, "how warm the floor is");
	lrg_substance_test_register_preset ("shove", "A nudge", "oak", "push=15 N s");
	lrg_substance_test_register_preset ("shove", "A rough shove from behind", "oak", "push=45 N s");
	lrg_substance_test_register_preset ("shove", "Knocked over", "concrete", "push=160 N s");
	lrg_substance_test_register_preset ("shove", "Aside, on ice", "ice", "push=30 N s; toward=left; temperature=-5 C");
	lrg_substance_test_register_preset ("shove", "Somebody very tired", "oak", "push=45 N s; tired=0.8; strength=0.6");
	lrg_substance_test_register_preset ("shove", "Falls and gets up", "oak", "push=160 N s; rises=yes; time=14 s");

	lrg_substance_test_register ("wet", "Wet a coat", "Water is poured on the back of an animal; it runs off, soaks in, is shaken off and dries.", test_wet, NULL, NULL);
	lrg_substance_test_set_group ("wet", GROUP);
	lrg_substance_test_register_option ("wet", "water", "kg", 0.5, 0.0, 100.0, "how much is poured on it");
	lrg_substance_test_register_option ("wet", "speed", "m/s", 2.0, 0.0, 30.0, "how fast it comes");
	lrg_substance_test_register_option ("wet", "rain", "1", 0.0, 0.0, 1000.0, "mm an hour, all the time");
	lrg_substance_test_register_word ("wet", "shakes", "yes", "yes no", "whether it shakes itself after 8 s");
	lrg_substance_test_register_option ("wet", "body-mass", "kg", 20.0, 0.01, 1e4, "of the animal: how fast it shakes");
	lrg_substance_test_register_option ("wet", "soap", "1", 0.0, 0.0, 1.0, "how much of its grease was washed out before");
	lrg_substance_test_register_option ("wet", "time", "s", 60.0, 1.0, 1e6, "how long one looks");
	lrg_substance_test_register_option ("wet", "temperature", "K", 293.15, 230.0, 340.0, "of the air");
	lrg_substance_test_register_option ("wet", "humidity", "%", 50.0, 0.0, 100.0, "of the air");
	lrg_substance_test_register_option ("wet", "wind", "m/s", 0.2, 0.0, 60.0, "of the air");
	lrg_substance_test_register_preset ("wet", "A dog and a bucket", "dog-coat", "water=1 kg; speed=4 m/s");
	lrg_substance_test_register_preset ("wet", "A duck in the rain", "duck-feathers", "water=0; rain=20; shakes=no; body-mass=1 kg; time=10 min");
	lrg_substance_test_register_preset ("wet", "The duck after soap", "duck-feathers", "water=0; rain=20; soap=1; shakes=no; body-mass=1 kg; time=10 min");
	lrg_substance_test_register_preset ("wet", "Hair after a shower", "human-hair", "water=1 kg; speed=2 m/s; shakes=no; time=2 h; temperature=24 C");
	lrg_substance_test_register_preset ("wet", "A sheep, all night", "sheep-fleece", "water=0; rain=5; shakes=no; body-mass=60 kg; time=8 h");

	lrg_substance_test_register ("swing", "Swing hair", "Hair on a round head that is turned to the side, in still air or in the wind.", test_swing, NULL, NULL);
	lrg_substance_test_set_group ("swing", GROUP);
	lrg_substance_test_register_option ("swing", "length", "m", 0.3, 0.04, 1.5, "how long the hair is");
	lrg_substance_test_register_option ("swing", "turn", "1", 70.0, -180.0, 180.0, "degrees the head turns by");
	lrg_substance_test_register_option ("swing", "within", "s", 0.25, 0.02, 10.0, "how fast it does");
	lrg_substance_test_register_option ("swing", "wind", "m/s", 0.0, -40.0, 40.0, "from the side");
	lrg_substance_test_register_option ("swing", "water", "kg", 0.0, 0.0, 5.0, "poured over it before");
	lrg_substance_test_register_option ("swing", "time", "s", 2.5, 0.2, 30.0, "how long one looks");
	lrg_substance_test_register_option ("swing", "guides", "1", 40.0, 4.0, 250.0, "how many hairs are worked out");
	lrg_substance_test_register_preset ("swing", "A quick look aside", "human-hair", "length=30 cm");
	lrg_substance_test_register_preset ("swing", "The same hair, wet", "human-hair", "length=30 cm; water=300 g");
	lrg_substance_test_register_preset ("swing", "In a stiff breeze", "human-hair", "length=30 cm; turn=0; wind=10 m/s; time=3 s");
	lrg_substance_test_register_preset ("swing", "Down to the hips", "human-hair", "length=80 cm; time=4 s");
	lrg_substance_test_register_preset ("swing", "Mane, a slow turn", "dog-coat", "length=12 cm; within=0.6 s");
}
