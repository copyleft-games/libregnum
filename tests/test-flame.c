/* test-flame.c - gas that burns: fuels, heat, plume, wind, closed corners, sound
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define DT (1.0f / 60.0f)

/* A box with a round pool of @watts in it, or NULL (skipped) where no card computes. */
static LrgFlame *
make_pool (gdouble       watts,
           gfloat        cell,
           const gfloat *wind)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgGpuCompute) compute = lrg_gpu_compute_new_windowless (&error);
	const gfloat             corner[3] = { -0.7f, 0.0f, -0.7f };
	const gfloat             size[3] = { 1.4f, 1.7f, 1.4f };
	LrgFlameFuel             fuel;
	LrgFlame                *self;
	guint                    i;

	if (compute == NULL)
	{
		g_test_skip (error->message);
		return NULL;
	}
	self = lrg_flame_new (corner, size, cell, compute, &error);
	g_assert_no_error (error);
	lrg_flame_fuel_init (&fuel, LRG_FLAME_KIND_WOOD);
	lrg_flame_set_fuel (self, &fuel);
	lrg_flame_set_offline (self, TRUE);
	if (wind != NULL)
		lrg_flame_set_wind (self, wind);
	for (i = 0; i < 9; i++)
	{
		const gfloat at[3] = { 0.13f * (gfloat) ((gint) (i % 3u) - 1), 1.5f * cell, 0.13f * (gfloat) ((gint) (i / 3u) - 1) };

		g_assert_true (lrg_flame_set_burner (self, i, at, 0.09f, NULL, watts / fuel.heat / 9.0));
	}
	return self;
}

static void
run (LrgFlame *self,
     gdouble   seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0); i++)
		lrg_flame_step (self, DT);
}

/* kg of soot in the box, its fastest cold cell in m/s, and where its warmth is along x, m */
static void
look (LrgFlame *self,
      gdouble  *out_soot,
      gdouble  *out_fastest,
      gdouble  *out_warm_x)
{
	guint             n[3];
	g_autofree gfloat *all = lrg_flame_read (self, n);
	gfloat            low[3], high[3], h;
	gdouble           soot = 0.0, fastest = 0.0, warm = 0.0, at = 0.0;
	gsize             i;

	g_assert_nonnull (all);
	lrg_flame_get_box (self, low, high, &h);
	for (i = 0; i < (gsize) n[0] * n[1] * n[2]; i++)
	{
		const gfloat *c = all + 7u * i;
		const gdouble dense = 1.2 * 293.15 / (293.15 + (gdouble) c[3]);
		guint         k;

		for (k = 0; k < 7; k++)
			g_assert_true (isfinite (c[k]));
		g_assert_cmpfloat (c[3], <=, 2200.0f);
		g_assert_cmpfloat (c[4], >=, 0.0f);
		g_assert_cmpfloat (c[6], >=, 0.0f);
		soot += (gdouble) c[6] * dense;
		if (c[3] < 20.0f)
			fastest = MAX (fastest, sqrt ((gdouble) (c[0] * c[0] + c[1] * c[1] + c[2] * c[2])));
		warm += (gdouble) c[3];
		at += (gdouble) c[3] * (gdouble) (low[0] + ((gfloat) (i % n[0]) + 0.5f) * h);
	}
	if (out_soot != NULL)
		*out_soot = soot * pow ((gdouble) h, 3.0);
	if (out_fastest != NULL)
		*out_fastest = fastest;
	if (out_warm_x != NULL)
		*out_warm_x = at / MAX (warm, 1e-9);
}

static LrgSubstance *
substance (const gchar *name)
{
	g_autoptr(GError) error = NULL;
	LrgSubstance     *out = lrg_substance_library_get (lrg_substance_library_get_default (), name, &error);

	g_assert_no_error (error);
	return out;
}

static void
test_fuels (void)
{
	LrgFlameFuel wood, alcohol, oil, out;
	LrgFlameKind kind = LRG_FLAME_KIND_GAS;
	gint         i;

	for (i = LRG_FLAME_KIND_WOOD; i <= LRG_FLAME_KIND_PLASTIC; i++)
	{
		lrg_flame_fuel_init (&out, (LrgFlameKind) i);
		g_assert_cmpfloat (out.heat, >, 5e6);
		g_assert_cmpfloat (out.smoke, >, 0.0);
	}
	lrg_flame_fuel_init (&wood, LRG_FLAME_KIND_WOOD);
	lrg_flame_fuel_init (&alcohol, LRG_FLAME_KIND_ALCOHOL);
	lrg_flame_fuel_init (&oil, LRG_FLAME_KIND_OIL);
	g_assert_cmpfloat (alcohol.glow, <, 0.1 * wood.glow);
	g_assert_cmpfloat (oil.smoke, >, 3.0 * wood.smoke);

	/* dry pine is like the kind wood is; wet it gives white smoke, more of it and less heat */
	g_assert_true (lrg_flame_fuel_init_from_substance (&wood, substance ("pine"), 0.0, &kind));
	g_assert_cmpint (kind, ==, LRG_FLAME_KIND_WOOD);
	g_assert_cmpfloat_with_epsilon (wood.heat, 12.3e6, 1e5);
	g_assert_cmpfloat_with_epsilon (wood.smoke, 0.015, 1e-3);
	g_assert_cmpfloat_with_epsilon (wood.glow, 1.0, 0.05);
	g_assert_true (lrg_flame_fuel_init_from_substance (&out, substance ("pine"), 0.6, &kind));
	g_assert_cmpint (kind, ==, LRG_FLAME_KIND_DAMP_WOOD);
	g_assert_cmpfloat (out.heat, <, wood.heat);
	g_assert_cmpfloat (out.smoke, >, 3.0 * wood.smoke);
	g_assert_cmpfloat (out.smoke_color[0], >, 0.6f);

	/* rubber and polystyrene are black, as their soot is */
	g_assert_true (lrg_flame_fuel_init_from_substance (&out, substance ("rubber"), 0.0, &kind));
	g_assert_cmpint (kind, ==, LRG_FLAME_KIND_RUBBER);
	g_assert_cmpfloat (out.smoke_color[0], <, 0.06f);
	g_assert_true (lrg_flame_fuel_init_from_substance (&out, substance ("polystyrene"), 0.0, &kind));
	g_assert_cmpint (kind, ==, LRG_FLAME_KIND_PLASTIC);
	g_assert_cmpfloat_with_epsilon (out.smoke, 0.164, 1e-6);

	/* what does not burn says so and leaves wood; nonsense about water is none */
	g_assert_false (lrg_flame_fuel_init_from_substance (&out, substance ("granite"), 0.0, NULL));
	g_assert_cmpfloat (out.heat, >, 5e6);
	g_assert_true (lrg_flame_fuel_init_from_substance (&out, substance ("pine"), NAN, NULL));
	g_assert_cmpfloat (out.heat, ==, wood.heat);
	g_assert_true (lrg_flame_fuel_init_from_substance (&out, substance ("pine"), 1e9, NULL));
	g_assert_cmpfloat (out.heat, >, 0.0);
}

/* All of the gas burns, and its plume is about as warm and fast as McCaffrey measured. */
static void
test_pool (void)
{
	g_autoptr(LrgFlame) self = make_pool (60e3, 0.05f, NULL);
	LrgFlameState       state;
	gdouble             watts = 0.0, soot;
	guint               i;

	if (self == NULL)
		return;
	run (self, 3.0);
	for (i = 0; i < 180; i++)
	{
		lrg_flame_step (self, DT);
		lrg_flame_get_state (self, &state);
		watts += state.watts / 180.0;
	}
	g_test_message ("%.1f of 60 kW, %.2f m", 1e-3 * watts, state.height);
	g_assert_cmpfloat (watts, >, 48e3);
	g_assert_cmpfloat (watts, <, 66e3);
	g_assert_cmpfloat (state.height, >, 0.4);
	/* in the open nearly all goes out at the top */
	g_assert_cmpfloat (state.out_top, >, 0.7);
	g_assert_cmpfloat (state.out_height, >, 1.0);
	look (self, &soot, NULL, NULL);
	g_assert_cmpfloat (soot, >, 1e-6);
	g_assert_cmpfloat (soot, <, 2e-3);
}

/* A wind that rises: once, air came in through the lee side faster and faster. */
static void
test_wind (void)
{
	g_autoptr(LrgFlame) self = make_pool (60e3, 0.05f, NULL);
	gdouble             fastest, still, blown, soot;
	guint               i;

	if (self == NULL)
		return;
	run (self, 3.0);
	look (self, NULL, NULL, &still);
	for (i = 0; i < 60 * 9; i++)
	{
		const gfloat wind[3] = { MIN (2.2f, 0.02f * (gfloat) i), 0.0f, 0.0f };

		lrg_flame_set_wind (self, wind);
		lrg_flame_step (self, DT);
		if (i % 60u == 59u)
		{
			look (self, &soot, &fastest, NULL);
			g_test_message ("%.1f s: cold air up to %.2f m/s, %.2f g of soot", (gdouble) (i + 1u) / 60.0, fastest, 1e3 * soot);
			/* beside a puff cold air may be fast for a moment; it must not go on so */
			if (i > 120u)
				g_assert_cmpfloat (fastest, <, 5.0);
			/* once, soot and density were limited each by itself, and a corner had kilograms */
			g_assert_cmpfloat (soot, <, 2e-3);
		}
	}
	look (self, NULL, NULL, &blown);
	g_test_message ("warmth at %.2f m, in the wind at %.2f", still, blown);
	g_assert_cmpfloat (fabs (still), <, 0.12);
	g_assert_cmpfloat (blown, >, still + 0.10);
}

/* What only smokes gives as much smoke as it is told, and hardly any heat. */
/* g of smoke within @radius of a place, and in all of the box */
static void
weigh_smoke (LrgFlame     *self,
             const gfloat *at,
             gfloat        radius,
             gdouble      *out_near,
             gdouble      *out_all)
{
	g_autofree gfloat *cells = NULL;
	gfloat             low[3], high[3], cell;
	guint              n[3], x, y, z;

	lrg_flame_get_box (self, low, high, &cell);
	cells = lrg_flame_read (self, n);
	*out_near = *out_all = 0.0;
	for (z = 0; z < n[2]; z++)
		for (y = 0; y < n[1]; y++)
			for (x = 0; x < n[0]; x++)
			{
				const gfloat *one = &cells[7u * (x + n[0] * (y + n[1] * z))];
				const gfloat  d[3] = { low[0] + ((gfloat) x + 0.5f) * cell - at[0], low[1] + ((gfloat) y + 0.5f) * cell - at[1], low[2] + ((gfloat) z + 0.5f) * cell - at[2] };
				const gdouble much = 1e3 * 1.2 * 293.15 / (293.15 + (gdouble) MAX (one[3], 0.0f)) * (gdouble) (one[6] * cell * cell * cell);

				*out_all += much;
				if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < radius * radius)
					*out_near += much;
			}
}

/* A blast opens a hole in the smoke, and none of it is lost; nonsense does nothing. */
static void
test_clear (void)
{
	g_autoptr(LrgFlame) self = make_pool (0.0, 0.05f, NULL);
	const gfloat        grey[3] = { 0.7f, 0.7f, 0.7f }, at[3] = { 0.0f, 0.2f, 0.0f };
	LrgFlameFuel        fuel;
	gdouble             near[2], all[2];
	guint               i;

	if (self == NULL)
		return;
	lrg_flame_fuel_init_smoke (&fuel, grey, 0.2);
	for (i = 0; i < 9; i++)
		(void) lrg_flame_set_burner (self, i, at, 0.0f, NULL, 0.0);
	lrg_flame_set_fuel (self, &fuel);
	g_assert_true (lrg_flame_set_burner (self, 20, at, 0.15f, NULL, 0.030));
	run (self, 0.7);
	(void) lrg_flame_set_burner (self, 20, at, 0.0f, NULL, 0.0);
	run (self, 0.1);
	weigh_smoke (self, at, 0.25f, &near[0], &all[0]);
	lrg_flame_clear (self, at, NAN, 0.1f, 1.0f);
	lrg_flame_clear (self, at, 0.4f, NAN, 1.0f);
	lrg_flame_clear (self, at, 0.4f, 0.1f, NAN);
	lrg_flame_clear (self, at, -1.0f, 0.1f, 1.0f);
	lrg_flame_step (self, DT);
	weigh_smoke (self, at, 0.25f, &near[1], &all[1]);
	g_assert_cmpfloat (near[1], >, 0.6 * near[0]);
	/* a hole in a larger cloud: it is three cells wide, so its rim is not exact */
	weigh_smoke (self, at, 0.09f, &near[0], &all[0]);
	lrg_flame_clear (self, at, 0.15f, 0.05f, 1.0f);
	run (self, 0.06);
	weigh_smoke (self, at, 0.09f, &near[1], &all[1]);
	g_test_message ("%.2f g of %.2f within 9 cm before, %.2f of %.2f after", near[0], all[0], near[1], all[1]);
	g_assert_cmpfloat (near[0], >, 0.1);
	g_assert_cmpfloat (near[1], <, 0.25 * near[0]);
	g_assert_cmpfloat (fabs (all[1] - all[0]), <, 0.15 * all[0]);
	/* and one that is larger than it: the shell is thinner than a cell, and some gets lost */
	lrg_flame_clear (self, at, 0.4f, 0.05f, 1.0f);
	run (self, 0.1);
	weigh_smoke (self, at, 0.25f, &near[1], &all[1]);
	g_test_message ("%.2f of %.2f within 25 cm after a larger one", near[1], all[1]);
	g_assert_cmpfloat (near[1], <, 0.05 * all[0]);
	g_assert_cmpfloat (all[1], >, 0.6 * all[0]);
	g_assert_cmpfloat (all[1], <, 1.1 * all[0]);
	/* and a blast that tears it apart */
	all[0] = all[1];
	lrg_flame_clear (self, at, 0.55f, 0.05f, 0.1f);
	run (self, 0.1);
	weigh_smoke (self, at, 0.25f, &near[1], &all[1]);
	g_test_message ("%.2f of %.2f g are left of what was torn apart", all[1], all[0]);
	g_assert_cmpfloat (all[1], <, 0.5 * all[0]);
	g_assert_cmpfloat (all[1], >, 0.02 * all[0]);
}

static void
test_smoke (void)
{
	g_autoptr(LrgFlame) self = make_pool (0.0, 0.05f, NULL);
	const gfloat        grey[3] = { 0.7f, 0.7f, 0.7f }, at[3] = { 0.0f, 0.1f, 0.0f }, from[3] = { -5.0f, 0.4f, 0.0f }, to[3] = { 5.0f, 0.4f, 0.0f };
	LrgFlameFuel        fuel;
	LrgFlameState       state;
	gdouble             soot, before, after;
	guint               i;

	lrg_flame_fuel_init_smoke (&fuel, grey, 7.0);
	g_assert_cmpfloat (fuel.smoke, ==, 0.5);
	lrg_flame_fuel_init_smoke (&fuel, grey, 0.2);
	g_assert_cmpfloat (fuel.heat, ==, 0.0);
	if (self == NULL)
		return;
	for (i = 0; i < 9; i++)
		(void) lrg_flame_set_burner (self, i, at, 0.0f, NULL, 0.0);
	lrg_flame_set_fuel (self, &fuel);
	g_assert_true (lrg_flame_set_burner (self, 20, at, 0.1f, NULL, 0.010));
	run (self, 0.5);
	look (self, &soot, &before, NULL);
	g_test_message ("%.2f g of smoke after half a second, 1.00 came out", 1e3 * soot);
	g_assert_cmpfloat (soot, >, 0.75e-3);
	g_assert_cmpfloat (soot, <, 1.15e-3);
	lrg_flame_get_state (self, &state);
	g_assert_cmpfloat (state.watts, <, 100.0);
	/* a bullet drags the air along */
	lrg_flame_wake (self, from, to, 0.006f);
	lrg_flame_wake (self, from, to, NAN);
	lrg_flame_step (self, DT);
	look (self, NULL, &after, NULL);
	g_assert_cmpfloat (after, >, before + 0.3);
	run (self, 2.0);
}

/* Gas that is not lit does not burn, not even beside what is hot; lit, the flame runs through it. */
static void
test_lit (void)
{
	g_autoptr(LrgFlame) self = make_pool (60e3, 0.05f, NULL);
	LrgFlameState       state;

	if (self == NULL)
		return;
	lrg_flame_set_lit (self, FALSE);
	run (self, 1.5);
	lrg_flame_get_state (self, &state);
	g_assert_cmpfloat (state.watts, ==, 0.0);
	lrg_flame_set_lit (self, TRUE);
	run (self, 2.0);
	lrg_flame_get_state (self, &state);
	g_test_message ("%.1f kW of 60", 1e-3 * state.watts);
	g_assert_cmpfloat (state.watts, >, 35e3);
	lrg_flame_set_lit (self, FALSE);
	run (self, 0.3);
	lrg_flame_get_state (self, &state);
	g_assert_cmpfloat (state.watts, ==, 0.0);
}

/* The box goes on, the gas stays where it is in the world. */
static void
test_move (void)
{
	g_autoptr(LrgFlame) self = make_pool (60e3, 0.05f, NULL);
	const gint          cells[3] = { 4, 0, -2 }, none[3] = { 0, 0, 0 }, away[3] = { 500, 0, 0 };
	gfloat              low[3], high[3], low2[3], high2[3], cell;
	g_autofree gfloat  *before = NULL, *after = NULL;
	gdouble             worst = 0.0, hottest = 0.0;
	LrgFlameState       state;
	gint                n[3], x, y, z;
	guint               size[3];
	guint               k;

	if (self == NULL)
		return;
	run (self, 2.0);
	lrg_flame_get_box (self, low, high, &cell);
	for (k = 0; k < 3; k++)
		n[k] = (gint) ((high[k] - low[k]) / cell + 0.5f);
	before = lrg_flame_read (self, size);
	lrg_flame_move (self, none);
	lrg_flame_move (self, cells);
	lrg_flame_get_box (self, low2, high2, NULL);
	for (k = 0; k < 3; k++)
	{
		g_assert_cmpfloat_with_epsilon (low2[k] - low[k], (gfloat) cells[k] * cell, 1e-4f);
		g_assert_cmpfloat_with_epsilon (high2[k] - high[k], (gfloat) cells[k] * cell, 1e-4f);
	}
	after = lrg_flame_read (self, size);
	for (z = 3; z < n[2] - 1; z++)
		for (y = 1; y < n[1] - 1; y++)
			for (x = 1; x < n[0] - 6; x++)
			{
				const gfloat *a = after + 7 * (x + n[0] * (y + n[1] * z)) + 3, *b = before + 7 * (x + cells[0] + n[0] * (y + n[1] * (z + cells[2]))) + 3;

				worst = MAX (worst, (gdouble) fabsf (*a - *b));
				hottest = MAX (hottest, (gdouble) *a);
			}
	g_assert_cmpfloat (worst, ==, 0.0);
	g_assert_cmpfloat (hottest, >, 300.0);
	/* it burns on, at the same place */
	run (self, 1.0);
	lrg_flame_get_state (self, &state);
	g_assert_cmpfloat (state.watts, >, 35e3);
	g_assert_cmpfloat (fabs (state.middle[0]), <, 0.15);
	/* and all is left behind when it goes far */
	lrg_flame_move (self, away);
	g_clear_pointer (&after, g_free);
	after = lrg_flame_read (self, size);
	for (x = 0, hottest = 0.0; x < n[0] * n[1] * n[2]; x++)
		hottest = MAX (hottest, (gdouble) after[7 * x + 3]);
	g_assert_cmpfloat (hottest, <, 1.0);
}

/* A burner within a closed thing gives nothing, and nothing blows up. */
static void
test_closed (void)
{
	g_autoptr(LrgFlame) self = make_pool (0.0, 0.05f, NULL);
	const gfloat        half[3] = { 0.05f, 0.3f, 0.3f };
	const gfloat        lid[3] = { 0.35f, 0.05f, 0.35f };
	const gfloat        at[3] = { 0.0f, 0.2f, 0.0f };
	gfloat              m[16];
	gdouble             fastest;
	LrgFlameState       state;
	guint               i;

	if (self == NULL)
		return;
	/* four walls and a lid */
	for (i = 0; i < 5; i++)
	{
		memset (m, 0, sizeof m);
		m[0] = m[5] = m[10] = m[15] = 1.0f;
		if (i == 2 || i == 3)
		{
			/* a quarter round the upright */
			m[0] = m[10] = 0.0f;
			m[2] = -1.0f;
			m[8] = 1.0f;
		}
		m[13] = i == 4 ? 0.55f : 0.25f;
		m[12] = i == 0 ? 0.3f : i == 1 ? -0.3f : 0.0f;
		m[14] = i == 2 ? 0.3f : i == 3 ? -0.3f : 0.0f;
		g_assert_true (lrg_flame_set_solid (self, i, m, i == 4 ? lid : half, 0));
	}
	g_assert_true (lrg_flame_set_burner (self, 0, at, 0.1f, NULL, 5e-3));
	run (self, 2.0);
	lrg_flame_get_state (self, &state);
	g_assert_cmpfloat (state.watts, <, 100.0);
	look (self, NULL, &fastest, NULL);
	g_assert_cmpfloat (fastest, <, 3.0);
}

/* A push throws the gas away from where it is. */
static void
test_push (void)
{
	g_autoptr(LrgFlame) self = make_pool (0.0, 0.05f, NULL);
	const gfloat        at[3] = { 0.0f, 0.8f, 0.0f };
	gdouble             before, after;

	if (self == NULL)
		return;
	run (self, 0.5);
	look (self, NULL, &before, NULL);
	lrg_flame_push (self, at, 0.2f, 20.0f, 0.0f);
	run (self, 0.05);
	look (self, NULL, &after, NULL);
	{
		/* there is no window to draw into */
		static const gfloat one[16] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
		const gfloat        around[3] = { 0.1f, 0.1f, 0.1f };
		g_autoptr(GError)   error = NULL;

		g_assert_false (lrg_flame_render (self, 0, 64, 64, one, one, NULL, around, &error));
		g_assert_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_GPU);
	}
	g_assert_cmpfloat (after, >, before + 2.0);
	run (self, 2.0);
	look (self, NULL, &after, NULL);
	g_assert_cmpfloat (after, <, 6.0);
}

static void
test_sound (void)
{
	guint             n = 0, m = 0, i;
	g_autofree gfloat *small = lrg_flame_sound_make_roar (5e3, 0.2, 7, &n);
	g_autofree gfloat *again = lrg_flame_sound_make_roar (5e3, 0.2, 7, &m);
	g_autofree gfloat *large = NULL;
	g_autofree gfloat *crack = NULL;
	gdouble            a = 0.0, b = 0.0, peak = 0.0;

	g_assert_cmpuint (n, >, 1000);
	g_assert_cmpuint (n, ==, m);
	g_assert_cmpmem (small, n * sizeof *small, again, m * sizeof *again);
	large = lrg_flame_sound_make_roar (5e5, 1.5, 7, &m);
	for (i = 0; i < n; i++)
		a += (gdouble) (small[i] * small[i]) / n;
	for (i = 0; i < m; i++)
		b += (gdouble) (large[i] * large[i]) / m;
	g_assert_cmpfloat (b, >, 4.0 * a);
	crack = lrg_flame_sound_make_crack (1.0, 3, &n);
	for (i = 0; i < n; i++)
		peak = MAX (peak, fabs ((gdouble) crack[i]));
	g_assert_cmpfloat (peak, >, 0.0);
	g_assert_cmpfloat (lrg_flame_sound_get_cracks (LRG_FLAME_KIND_WOOD, 5e4), >, 0.0);
	g_assert_cmpfloat (lrg_flame_sound_get_cracks (LRG_FLAME_KIND_GAS, 5e4), ==, 0.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/flame/fuels", test_fuels);
	g_test_add_func ("/flame/sound", test_sound);
	g_test_add_func ("/flame/pool", test_pool);
	g_test_add_func ("/flame/wind", test_wind);
	g_test_add_func ("/flame/move", test_move);
	g_test_add_func ("/flame/smoke", test_smoke);
	g_test_add_func ("/flame/clear", test_clear);
	g_test_add_func ("/flame/lit", test_lit);
	g_test_add_func ("/flame/closed", test_closed);
	g_test_add_func ("/flame/push", test_push);
	return g_test_run ();
}
