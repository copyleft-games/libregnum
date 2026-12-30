/* test-surface-drops.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Drops on things: how they lie, when they slide, hang and fall, how a film
 * runs down, dew; that no liquid is lost; and what nonsense does to them.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

/* A flat piece in the plane y = 0, its face up. */
static LrgMeshData *
new_plate (gfloat x,
           gfloat z)
{
	const gfloat  p[12] = { -0.5f * x, 0.0f, -0.5f * z, -0.5f * x, 0.0f, 0.5f * z, 0.5f * x, 0.0f, 0.5f * z, 0.5f * x, 0.0f, -0.5f * z };
	const guint32 t[6] = { 0, 1, 2, 0, 2, 3 };

	return lrg_mesh_data_new_from_triangles (p, 12, t, 6, NULL);
}

/* An upright finger: a tube closed by half a ball at its lower end. */
static LrgMeshData *
new_finger (gfloat radius,
            gfloat length,
            guint  round)
{
	g_autoptr(GArray) p = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) t = g_array_new (FALSE, FALSE, sizeof (guint32));
	const guint       rings = round / 4;
	const guint       up = (guint) (length / (2.0f * (gfloat) G_PI * radius / (gfloat) round)) + 1;
	guint             i;
	guint             j;

	for (i = 0; i <= rings + up; i++)
		for (j = 0; j < round; j++)
		{
			const gfloat a = 2.0f * (gfloat) G_PI * (gfloat) j / (gfloat) round;
			const gfloat s = i < rings ? 0.5f * (gfloat) G_PI * (gfloat) i / (gfloat) rings : 0.5f * (gfloat) G_PI;
			const gfloat q[3] = { radius * sinf (s) * cosf (a), i < rings ? -radius * cosf (s) : length * (gfloat) (i - rings) / (gfloat) up,
				                  radius * sinf (s) * sinf (a) };

			g_array_append_vals (p, q, 3);
		}
	for (i = 0; i < rings + up; i++)
		for (j = 0; j < round; j++)
		{
			const guint32 a = i * round + j;
			const guint32 b = i * round + (j + 1) % round;
			const guint32 q[6] = { a, a + round, b, b, a + round, b + round };

			g_array_append_vals (t, q, 6);
		}
	return lrg_mesh_data_new_from_triangles ((const gfloat *) (gpointer) p->data, p->len, (const guint32 *) (gpointer) t->data, t->len, NULL);
}

static void
tilted (gdouble  degrees,
        gfloat  *m)
{
	const gfloat c = (gfloat) cos (degrees * G_PI / 180.0);
	const gfloat s = (gfloat) sin (degrees * G_PI / 180.0);

	/* round z, so that +x goes down */
	memset (m, 0, 16 * sizeof *m);
	m[0] = c;
	m[1] = -s;
	m[4] = s;
	m[5] = c;
	m[10] = m[15] = 1.0f;
}

static LrgSurfaceDrops *
new_drops (LrgMeshData *mesh,
           gfloat       spacing,
           gdouble      advancing,
           gdouble      receding)
{
	g_autoptr(GError) error = NULL;
	LrgSurfaceDrops  *d = lrg_surface_drops_new (mesh, NULL, spacing, 8000, &error);

	g_assert_no_error (error);
	lrg_surface_drops_set_angles (d, advancing, receding);
	lrg_surface_drops_set_unevenness (d, 0.0);
	return d;
}

static void
check_sum (LrgSurfaceDrops *d)
{
	LrgSurfaceDropsTotals t;
	gdouble               sum;

	lrg_surface_drops_get_totals (d, &t);
	sum = t.drops + t.film + t.falling + t.drunk + t.dried + t.left;
	g_assert_true (isfinite (sum));
	g_assert_cmpfloat (fabs (sum - t.added), <=, 2e-6 * t.added + 1e-18);
	g_assert_cmpfloat (t.drops, >=, 0.0);
	g_assert_cmpfloat (t.film, >=, 0.0);
	g_assert_cmpfloat (t.drunk, >=, 0.0);
	g_assert_cmpfloat (t.dried, >=, 0.0);
}

static void
test_shape (void)
{
	const gdouble l = 0.002727;
	gdouble       r;
	gdouble       h;
	guint         i;

	/* a small one is a piece of a ball */
	lrg_sessile_get_shape (1e-12, 90.0, l, &r, &h);
	g_assert_cmpfloat_with_epsilon (r, cbrt (1.5e-12 / G_PI), 1e-6);
	g_assert_cmpfloat_with_epsilon (h, r, 2e-6);
	/* a puddle, and one seen from its edge: Laplace 1806 */
	lrg_sessile_get_shape (0.01, 60.0, l, &r, &h);
	physics_check ("drops", "Height of a wide puddle of water, 60 degrees", "2 l sin (theta / 2), de Gennes and others 2004", "mm", 2e3 * l * sin (G_PI / 6.0),
	               1e3 * h, 0.05);
	lrg_sessile_get_shape (0.01, 110.0, l, &r, &h);
	physics_check ("drops", "Height of a wide puddle of water, 110 degrees", "2 l sin (theta / 2), de Gennes and others 2004", "mm",
	               2e3 * l * sin (55.0 * G_PI / 180.0), 1e3 * h, 0.12);
	physics_check ("drops", "Most that hangs under a wetted plate", "Padday and Pitt 1973", "l3", 18.97, lrg_sessile_get_most_hanging (2.0, 1.0), 0.1);
	/* Harkins and Brown's table */
	physics_check ("drops", "Share of a drop that falls, rim of half the root of its volume", "Harkins and Brown 1919", "1", 0.6515,
	               lrg_sessile_get_falling_share (0.5, 1.0), 0.003);
	physics_check ("drops", "Share of a drop that falls, rim of 0.8 of the root of its volume", "Harkins and Brown 1919", "1", 0.6000,
	               lrg_sessile_get_falling_share (0.8, 1.0), 0.003);
	/* there and back */
	for (i = 0; i < 300; i++)
	{
		const gdouble v = pow (10.0, -12.0 + 7.0 * (i % 20) / 19.0);
		const gdouble a = 5.0 + 11.0 * (i / 20);

		lrg_sessile_get_shape (v, a, l, &r, NULL);
		/* how wide a puddle is says little of its edge */
		if (v < 1e-8)
			g_assert_cmpfloat_with_epsilon (lrg_sessile_get_angle (v, r, l), a, 0.3);
		else
		{
			gdouble again;

			lrg_sessile_get_shape (v, lrg_sessile_get_angle (v, r, l), l, &again, NULL);
			g_assert_cmpfloat_with_epsilon (again, r, 0.01 * r);
		}
	}
	{
		const gdouble odd[] = { 0.0, -1.0, NAN, INFINITY, 1e-300, 1e300, -INFINITY };
		guint         j;
		guint         k;

		for (i = 0; i < G_N_ELEMENTS (odd); i++)
			for (j = 0; j < G_N_ELEMENTS (odd); j++)
				for (k = 0; k < G_N_ELEMENTS (odd); k++)
				{
					lrg_sessile_get_shape (odd[i], odd[j], odd[k], &r, &h);
					g_assert_true (isfinite (r) && isfinite (h) && r >= 0.0 && h >= 0.0);
					g_assert_true (isfinite (lrg_sessile_get_angle (odd[i], odd[j], odd[k])));
					g_assert_true (isfinite (lrg_sessile_get_most_hanging (odd[i], odd[j])));
				}
	}
}

static void
test_angles (void)
{
	/* on Teflon, where water has 108 degrees; angles from Fox and Zisman 1950 */
	g_autoptr(LrgLiquid) glycerol = lrg_liquid_new_preset ("glycerol");
	g_autoptr(LrgLiquid) hexadecane = lrg_liquid_new_preset ("oil");
	g_autoptr(LrgLiquid) petrol = lrg_liquid_new_preset ("petrol");

	hexadecane->surface_tension = 0.0276f;
	physics_check ("drops", "Angle of glycerol where water has 108 degrees", "Fox and Zisman 1950", "degrees", 100.0, lrg_sessile_get_angle_of (glycerol, 108.0), 6.0);
	physics_check ("drops", "Angle of hexadecane where water has 108 degrees", "Fox and Zisman 1950", "degrees", 46.0,
	               lrg_sessile_get_angle_of (hexadecane, 108.0), 8.0);
	g_assert_cmpfloat (lrg_sessile_get_angle_of (petrol, 60.0), <, 1.0);
	g_assert_cmpfloat_with_epsilon (lrg_sessile_get_angle_of (NULL, 77.0), 77.0, 0.1);
}

/* Tilts a plate until a drop runs. */
static gdouble
tilt_until (gdouble volume,
            gdouble advancing,
            gdouble receding)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.4f, 0.1f);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.05f, advancing, receding);
	const gfloat               at[3] = { -0.1f, 0.0f, 0.0f };
	gdouble                    angle;

	g_assert_true (lrg_surface_drops_add (d, at, 0.01f, volume, NULL, 0.0f));
	for (angle = 0.0; angle < 90.0; angle += 1.0 / 60.0)
	{
		gfloat                m[16];
		guint                 n;
		const LrgSurfaceDrop *o;

		tilted (angle, m);
		lrg_surface_drops_set_matrix (d, m);
		lrg_surface_drops_advance (d, 1.0 / 60.0);
		o = lrg_surface_drops_get_drops (d, &n);
		g_assert_cmpuint (n, >=, 1);
		if (sqrt (o->position[0] * o->position[0] + o->position[1] * o->position[1]) < 0.095)
			break;
	}
	return angle;
}

static void
test_tilt (void)
{
	static const gdouble volumes[] = { 60e-9, 100e-9, 160e-9 };
	guint                i;

	/* White and Schmucker: sin a = 1.323 / (A Bo), A = 4.14, V = 0.42 w2 h */
	for (i = 0; i < G_N_ELEMENTS (volumes); i++)
	{
		const gdouble h = cbrt (volumes[i] / (0.42 * 4.14 * 4.14));
		const gdouble want = asin (1.323 / (4.14 * 998.0 * 9.81 * h * h / 0.0724)) * 180.0 / G_PI;

		physics_check ("drops", physics_words ("A plate on which a drop of %.0f ul runs", volumes[i] * 1e9), "White and Schmucker 2020, measured", "degrees", want,
		               tilt_until (volumes[i], 63.5, 8.2), 0.12 * want);
	}
	/* Furmidge: 20 ul on wax */
	{
		gdouble r;
		gdouble want;

		lrg_sessile_get_shape (20e-9, 105.0, 0.002727, &r, NULL);
		want = asin (0.0728 * 2.0 * r * (cos (90.0 * G_PI / 180.0) - cos (105.0 * G_PI / 180.0)) / (998.2 * 9.81 * 20e-9)) * 180.0 / G_PI;
		physics_check ("drops", "A plate of wax on which a drop of 20 ul runs", "Furmidge 1962", "degrees", want, tilt_until (20e-9, 105.0, 90.0), 0.08 * want);
	}
}

static void
blow (const gfloat *point,
      gfloat       *out,
      gpointer      data)
{
	const gfloat *way = data;

	out[0] = way[0] * way[1];
	out[1] = way[0] * way[2];
	out[2] = 0.0f;
}

static gdouble
blow_until (gdouble volume,
            gdouble tilt)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.4f, 0.1f);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.05f, 63.5, 8.2);
	const gfloat               at[3] = { -0.1f * (gfloat) cos (tilt * G_PI / 180.0), 0.1f * (gfloat) sin (tilt * G_PI / 180.0), 0.0f };
	gfloat                     wind[3] = { 0.0f, (gfloat) cos (tilt * G_PI / 180.0), -(gfloat) sin (tilt * G_PI / 180.0) };
	gfloat                     m[16];

	tilted (tilt, m);
	lrg_surface_drops_set_matrix (d, m);
	lrg_surface_drops_jump (d);
	g_assert_true (lrg_surface_drops_add (d, at, 0.01f, volume, NULL, 0.0f));
	lrg_surface_drops_set_wind (d, blow, wind, NULL);
	for (wind[0] = 0.0f; wind[0] < 40.0f; wind[0] += 0.01f)
	{
		guint                 n;
		const LrgSurfaceDrop *o;

		lrg_surface_drops_advance (d, 1.0 / 60.0);
		o = lrg_surface_drops_get_drops (d, &n);
		g_assert_cmpuint (n, >=, 1);
		if (hypot (o->position[0], o->position[1]) < 0.095)
			break;
	}
	return wind[0];
}

/* How fast they run: the friction of 30 ul on two steep slopes, per width, viscosity
 * and speed, against what was filmed. */
static void
test_run (void)
{
	/* Li and others, Nature Communications 14, 4571 (2023), table 1: mass, tension,
	 * viscosity, advancing and receding angle, and beta with its spread */
	static const struct
	{
		const gchar *name;
		gdouble      mass;
		gdouble      tension;
		gdouble      viscosity;
		gdouble      angles[2];
		gdouble      beta;
		gdouble      spread;
	} known[] = {
		{ "water on ITO glass", 30, 72, 0.92, { 111, 83 }, 82, 9 },
		{ "water on polystyrene", 30, 72, 0.92, { 95, 78 }, 104, 7 },
		{ "water on Teflon", 30, 72, 0.92, { 122, 110 }, 63, 1 },
		{ "glycerol 50 % on Teflon", 30, 68, 6.9, { 109, 100 }, 29, 1 },
		{ "glycerol 80 % on Teflon", 30, 66, 75.9, { 112, 102 }, 17, 7 },
		{ "glycerol 99 % on Teflon", 30, 64, 943, { 111, 98 }, 22, 1 },
		{ "ethylene glycol on Teflon", 21, 48, 16, { 98, 88 }, 38, 1 },
		{ "formamide on Teflon", 32, 58, 4.6, { 105, 94 }, 40, 10 },
		{ "silicone oil 10 cSt on Teflon", 11, 21, 10, { 56, 49 }, 84, 1 },
		{ "silicone oil 50 cSt on Teflon", 12, 21, 50, { 58, 47 }, 71, 2 }
	};
	/* long, for water takes half a metre */
	g_autoptr(LrgMeshData) mesh = new_plate (40.0f, 0.4f);
	guint                  i;

	for (i = 0; i < G_N_ELEMENTS (known); i++)
	{
		g_autoptr(LrgLiquid) liquid = lrg_liquid_new_preset ("water");
		gdouble              pull[2];
		gdouble              speed[2];
		gdouble              wide = 0.0;
		gdouble              beta;
		guint                k;

		liquid->surface_tension = (gfloat) (known[i].tension * 1e-3);
		liquid->viscosity = (gfloat) (known[i].viscosity * 1e-3);
		for (k = 0; k < 2; k++)
		{
			g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, liquid, 0.0f, 100, NULL);
			/* oil that ran faster would leave a trail and shrink */
			const gdouble              tilt = known[i].tension < 30.0 ? (k == 0 ? 10.0 : 18.0) : k == 0 ? 40.0 : 60.0;
			const gfloat               at[3] = { -19.0f * (gfloat) cos (tilt * G_PI / 180.0), 19.0f * (gfloat) sin (tilt * G_PI / 180.0), 0.0f };
			const LrgSurfaceDrop      *o;
			gfloat                     m[16];
			gfloat                     was[3];
			guint                      n;
			guint                      j;

			lrg_surface_drops_set_angles (d, known[i].angles[0], known[i].angles[1]);
			lrg_surface_drops_set_unevenness (d, 0.0);
			tilted (tilt, m);
			lrg_surface_drops_set_matrix (d, m);
			lrg_surface_drops_jump (d);
			g_assert_true (lrg_surface_drops_add (d, at, 0.1f, known[i].mass * 1e-6 / 998.2, NULL, 0.0f));
			for (j = 0; j < 240; j++)
				lrg_surface_drops_advance (d, 1.0 / 60.0);
			o = lrg_surface_drops_get_drops (d, &n);
			g_assert_cmpuint (n, >=, 1);
			memcpy (was, o->position, sizeof was);
			for (j = 0; j < 60; j++)
				lrg_surface_drops_advance (d, 1.0 / 60.0);
			o = lrg_surface_drops_get_drops (d, &n);
			speed[k] = hypot (o->position[0] - was[0], o->position[1] - was[1]);
			pull[k] = known[i].mass * 1e-6 * 9.81 * sin (tilt * G_PI / 180.0);
			wide += o->radius;
		}
		beta = (pull[1] - pull[0]) / (wide * known[i].viscosity * 1e-3 * (speed[1] - speed[0]));
		g_test_message ("%s: %.3f and %.3f m/s on the two slopes", known[i].name, speed[0], speed[1]);
		physics_check ("drops", physics_words ("Friction of a running drop, %s", known[i].name), "Li and others 2023, measured", "1", known[i].beta, beta,
		               0.35 * known[i].beta + known[i].spread);
	}
}

static void
test_wind (void)
{
	/* their lines: We = (2.338 - A Bo sin a) / 0.2955 above 4 */
	const gdouble v = 100e-9;
	const gdouble h = cbrt (v / (0.42 * 4.14 * 4.14));
	const gdouble bo = 4.14 * 998.0 * 9.81 * h * h / 0.0724;
	guint         i;

	for (i = 0; i < 2; i++)
	{
		const gdouble tilt = 10.0 * i;
		const gdouble we = (2.338 - bo * sin (tilt * G_PI / 180.0)) / 0.2955;
		const gdouble want = sqrt (we * 0.0724 / (1.2 * h));

		physics_check ("drops", physics_words ("Wind that blows 100 ul off a plate at %.0f degrees", tilt), "White and Schmucker 2020, measured", "m/s", want,
		               blow_until (v, tilt), 0.12 * want);
	}
}

/* A film that runs down a wall it wets: h = root (nu z / g t), Jeffreys 1930. */
static void
test_drain (void)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.2f, 0.02f);
	g_autoptr(LrgLiquid)       oil = lrg_liquid_new_preset ("glycerol");
	g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, oil, 0.002f, 100, NULL);
	const gfloat               low[3] = { 0.05f, 0.0f, 0.0f };
	const gfloat               high[3] = { -0.05f, 0.0f, 0.0f };
	gfloat                     m[16];
	guint                      i;

	lrg_surface_drops_set_angles (d, 0.0, 0.0);
	tilted (90.0, m);
	lrg_surface_drops_set_matrix (d, m);
	lrg_surface_drops_add_film (d, NULL, 0.0f, 0.002, 0.0f);
	for (i = 0; i < 60 * 40; i++)
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	physics_check ("drops", "A film of glycerol 5 cm down a wall, 40 s", "Jeffreys 1930", "um", 1e6 * sqrt (oil->viscosity * 0.05 / (oil->density * 9.81 * 40.0)),
	               1e6 * lrg_surface_drops_get_film_at (d, high, NULL), 20.0);
	physics_check ("drops", "15 cm down", "Jeffreys 1930", "um", 1e6 * sqrt (oil->viscosity * 0.15 / (oil->density * 9.81 * 40.0)),
	               1e6 * lrg_surface_drops_get_film_at (d, low, NULL), 35.0);
	check_sum (d);
}

/* Dew that grows and joins covers a share that only depends on the angle. */
static void
test_dew (void)
{
	static const gdouble angles[2] = { 90.0, 60.0 };
	guint                i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgMeshData)     mesh = new_plate (0.045f, 0.045f);
		g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.0012f, angles[i], angles[i] - 5.0);
		const LrgSurfaceDrop      *o;
		gdouble                    cover = 0.0;
		gdouble                    size[2] = { 0.0, 0.0 };
		gdouble                    share = 0.0;
		guint                      n;
		guint                      k;
		guint                      round;

		lrg_surface_drops_set_air (d, -0.04, 0.02);
		for (round = 0; round < 12; round++)
		{
			gdouble sum[2];

			for (k = 0; k < 100; k++)
				lrg_surface_drops_advance (d, 0.5);
			o = lrg_surface_drops_get_drops (d, &n);
			for (cover = sum[0] = sum[1] = 0.0, k = 0; k < n; k++)
			{
				cover += G_PI * o[k].radius * o[k].radius / (0.045 * 0.045);
				sum[0] += pow (o[k].radius, 4.0);
				sum[1] += pow (o[k].radius, 3.0);
			}
			/* the radius of those that hold most of the water */
			if (round == 3 || round == 11)
				size[round == 11] = sum[0] / sum[1];
			if (round >= 5)
				share += cover / 7.0;
			g_test_message ("%.0f degrees, %u s: %u drops cover %.3f", angles[i], (round + 1) * 50, n, cover);
		}
		physics_check ("drops", physics_words ("Share that dew covers, %.0f degrees", angles[i]), "1 - theta / 200, Zhao and Beysens 1995", "1",
		               1.0 - angles[i] / 200.0, share, 0.08);
		/* once drops join as fast as they grow, 200 to 600 s */
		physics_check ("drops", physics_words ("Exponent by which the drops of dew grow, %.0f degrees", angles[i]),
		               "Stricker and others 2022, measured; Beysens and Knobler 1986", "1", 1.0, log (size[1] / size[0]) / log (3.0), 0.25);
		check_sum (d);
	}
}

/* Water runs down a finger, gathers at its tip and falls from there. */
static gboolean
land (const gfloat *from,
      const gfloat *to,
      gdouble       volume,
      const gfloat *velocity,
      gpointer      data)
{
	gdouble *sum = data;

	if (to[1] > -0.3f)
		return FALSE;
	sum[0] += volume;
	sum[1] = MAX (sum[1], hypot (to[0], to[2]));
	sum[2] += 1.0;
	return TRUE;
}

/* Dew on an upright pane of acrylic: how large a drop is that begins to run. */
static void
test_pane (void)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.06f, 0.06f);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.0015f, 78.0, 48.0);
	gfloat                     m[16];
	gfloat                     sum = 0.0f;
	guint                      ran = 0;
	guint                      round;

	tilted (90.0, m);
	lrg_surface_drops_set_matrix (d, m);
	lrg_surface_drops_jump (d);
	lrg_surface_drops_set_unevenness (d, 0.25);
	lrg_surface_drops_set_air (d, -0.04, 0.03);
	for (round = 0; round < 60 * 400 && ran < 12; round++)
	{
		const LrgSurfaceDrop *o;
		guint                 n;
		guint                 k;

		lrg_surface_drops_advance (d, 1.0 / 30.0);
		o = lrg_surface_drops_get_drops (d, &n);
		for (k = 0; k < n && ran < 12; k++)
			if (o[k].velocity[1] < -0.02f && o[k].velocity[1] > -0.08f && o[k].radius > 5e-4f)
			{
				/* just begun: the slowest that is seen of it */
				sum += o[k].radius;
				ran++;
				(void) lrg_surface_drops_wipe (d, o[k].position, 0.004f);
				break;
			}
	}
	g_assert_cmpuint (ran, ==, 12);
	/* Furmidge has 2.5 mm for a drop that is put there; on real panes 1.0 to 1.8 were
	 * seen (arXiv 2509.12736): this one is told, not held, for it does not agree */
	g_test_message ("drops of %.2f mm begin to run", sum / 12.0 * 1e3);
	g_assert_cmpfloat (sum / 12.0, >, 1e-3);
	g_assert_cmpfloat (sum / 12.0, <, 3.5e-3);
	check_sum (d);
}

static void
test_finger (void)
{
	g_autoptr(LrgMeshData)     mesh = new_finger (0.008f, 0.08f, 32);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.0f, 70.0, 40.0);
	gdouble                    sum[3] = { 0.0, 0.0, 0.0 };
	LrgSurfaceDropsTotals      t;
	guint                      i;

	lrg_surface_drops_set_land (d, land, sum, NULL);
	for (i = 0; i < 60 * 20; i++)
	{
		if (i % 6 == 0 && i < 60 * 15)
		{
			const gfloat at[3] = { 0.008f * cosf (0.7f * (gfloat) i), 0.06f, 0.008f * sinf (0.7f * (gfloat) i) };

			g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 8e-9, NULL, 0.0f));
		}
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	}
	lrg_surface_drops_get_totals (d, &t);
	g_test_message ("%.0f of %.0f ul fell in %.0f drops of %.0f ul, no further than %.1f mm from the tip", sum[0] * 1e9, t.added * 1e9, sum[2],
	                sum[0] / sum[2] * 1e9, sum[1] * 1e3);
	g_assert_cmpfloat (sum[0], >, 0.5 * t.added);
	/* below the tip, and as large as what drips from a finger */
	g_assert_cmpfloat (sum[1], <, 0.02);
	g_assert_cmpfloat (sum[0] / sum[2], >, 20e-9);
	g_assert_cmpfloat (sum[0] / sum[2], <, 120e-9);
	check_sum (d);
}

/* Drops ride along; a jerk throws them off, and more so the larger they are. */
static void
test_shake (void)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.1f, 0.1f);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.02f, 90.0, 60.0);
	const gfloat               small[3] = { -0.02f, 0.0f, 0.0f };
	const gfloat               large[3] = { 0.02f, 0.0f, 0.0f };
	gfloat                     m[16];
	guint                      n;
	guint                      i;
	const LrgSurfaceDrop      *o;

	g_assert_true (lrg_surface_drops_add (d, small, 0.01f, 0.2e-9, NULL, 0.0f));
	g_assert_true (lrg_surface_drops_add (d, large, 0.01f, 40e-9, NULL, 0.0f));
	/* carried along gently, there and round */
	for (i = 0; i < 120; i++)
	{
		tilted (0.0, m);
		m[12] = 0.2f * (1.0f - cosf ((gfloat) i / 60.0f));
		m[13] = 0.3f * sinf (0.5f * (gfloat) i / 60.0f);
		lrg_surface_drops_set_matrix (d, m);
		if (i == 0)
			lrg_surface_drops_jump (d);
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	}
	o = lrg_surface_drops_get_drops (d, &n);
	g_assert_cmpuint (n, ==, 2);
	g_assert_cmpfloat_with_epsilon (o[0].position[0] - m[12], -0.02f, 1e-4f);
	g_assert_cmpfloat_with_epsilon (o[1].position[0] - m[12], 0.02f, 1e-4f);
	/* a jump is no jerk */
	m[13] += 50.0f;
	lrg_surface_drops_set_matrix (d, m);
	lrg_surface_drops_jump (d);
	lrg_surface_drops_advance (d, 1.0 / 60.0);
	(void) lrg_surface_drops_get_drops (d, &n);
	g_assert_cmpuint (n, ==, 2);
	/* down with 60 m/s2: the large one stays behind, the small one holds on */
	for (i = 1; i <= 6; i++)
	{
		m[13] -= 60.0f * (gfloat) i / 3600.0f;
		lrg_surface_drops_set_matrix (d, m);
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	}
	(void) lrg_surface_drops_get_falling (d, &n);
	g_assert_cmpuint (n, >=, 1);
	o = lrg_surface_drops_get_drops (d, &n);
	g_assert_cmpuint (n, >=, 1);
	for (i = 0; i < n; i++)
		if (fabs (o[i].position[0] - m[12] + 0.02) < 0.001)
			break;
	g_assert_cmpuint (i, <, n);
	check_sum (d);
}

/* What runs down a window takes others along and leaves beads where little
 * holds the edge behind it; on wax it leaves nothing. */
static void
test_trail (void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgMeshData)     mesh = new_plate (0.5f, 0.1f);
		g_autoptr(LrgSurfaceDrops) d = i == 0 ? new_drops (mesh, 0.01f, 50.0, 12.0) : new_drops (mesh, 0.01f, 105.0, 90.0);
		const gfloat               at[3] = { 0.0f, 0.2f, 0.0f };
		const gfloat               low[3] = { 0.0f, 0.1f, 0.0f };
		LrgSurfaceDropsTotals      t;
		gfloat                     m[16];
		guint                      n;
		guint                      k;

		tilted (90.0, m);
		lrg_surface_drops_set_matrix (d, m);
		lrg_surface_drops_jump (d);
		g_assert_true (lrg_surface_drops_add (d, low, 0.01f, 2e-9, NULL, 0.0f));
		g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 60e-9, NULL, 0.0f));
		for (k = 0; k < 90; k++)
			lrg_surface_drops_advance (d, 1.0 / 60.0);
		{
			const LrgSurfaceDrop *o = lrg_surface_drops_get_drops (d, &n);
			gfloat                least = 1.0f;

			for (k = 0; k < n; k++)
				least = MIN (least, o[k].position[1]);
			lrg_surface_drops_get_totals (d, &t);
			g_test_message ("%s: %u drops, the first at %.3f m, %.1f ul in the film", i == 0 ? "glass" : "wax", n, least, t.film * 1e9);
		}
		if (i == 0)
			g_assert_cmpuint (n, >=, 5);
		else
			g_assert_cmpuint (n, <=, 1);
		check_sum (d);
	}
}

static void
test_drink (void)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.1f, 0.1f);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.01f, 90.0, 60.0);
	const gfloat               at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               beside[3] = { -0.003f, 0.0f, -0.003f };
	LrgSurfaceDropsTotals      t;
	LrgSubstance              *cotton = lrg_substance_library_get (lrg_substance_library_get_default (), "cotton", NULL);
	gdouble                    holds;
	gdouble                    soaked;
	guint                      i;

	/* 1.1 kg/(m2 s^1/2), from how water climbed in scoured cotton, and what it holds */
	lrg_surface_drops_set_substance (d, lrg_substance_ask, cotton, 0.0005);
	holds = lrg_substance_ask (cotton, "water-capacity", NAN, 0.0, 0.0) * lrg_substance_ask (cotton, "density", NAN, 0.0, 0.0) * 0.0005;
	g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 30e-9, NULL, 0.0f));
	for (i = 0; i < 600; i++)
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	lrg_surface_drops_get_totals (d, &t);
	(void) lrg_surface_drops_get_film_at (d, beside, &soaked);
	g_test_message ("%.1f of 30 ul drunk, %.3f kg/m2 there", t.drunk * 1e9, soaked);
	/* it is full under the drop, and the rest stands on it */
	g_assert_cmpfloat (t.drunk, >, 10e-9);
	g_assert_cmpfloat (soaked, >, 0.9 * holds);
	g_assert_cmpfloat (soaked, <=, 1.0001 * holds);
	check_sum (d);
	/* a litre is too much for it */
	lrg_surface_drops_add_film (d, NULL, 0.0f, 0.002, 0.0f);
	for (i = 0; i < 1200; i++)
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	lrg_surface_drops_get_totals (d, &t);
	g_assert_cmpfloat (t.drunk, <=, 1.0001 * holds * 0.01 / 998.0);
	g_assert_cmpfloat (t.drunk, >=, 0.85 * holds * 0.01 / 998.0);
	check_sum (d);
}

/* With no room for another drop two small ones become one: a surface that water does
 * not wet has no film on it, however hard it rains. */
static void
test_crowd (void)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.1f, 0.1f);
	g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, NULL, 0.008f, 300, NULL);
	const gfloat               down[3] = { 0.0f, -6.0f, 0.0f };
	LrgSurfaceDropsTotals      t;
	guint                      n;
	guint                      i;

	lrg_surface_drops_set_angles (d, 120.0, 90.0);
	for (i = 0; i < 60 * 8; i++)
	{
		(void) lrg_surface_drops_add_rain (d, down, 50.0 / 3600.0, 1.0 / 60.0);
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	}
	lrg_surface_drops_get_totals (d, &t);
	(void) lrg_surface_drops_get_drops (d, &n);
	g_test_message ("%u drops with %.3f ml, %.3f ml of film", n, t.drops * 1e6, t.film * 1e6);
	g_assert_cmpuint (n, >, 250);
	g_assert_cmpfloat (t.film, <, 0.02 * t.drops);
	check_sum (d);
}

/* Cloth that is full is wetted: what lies on it is a film and not a drop as wide as a
 * plate; and where it hangs that gathers and drips. */
static void
test_full (void)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.05f, 0.05f);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.006f, 36.0, 0.0);
	const gfloat               at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               up[3] = { 0.5f, 9.8f, 0.0f };
	const LrgSurfaceDrop      *o;
	LrgSurfaceDropsTotals      t;
	guint                      n;
	guint                      i;
	guint                      k;

	lrg_surface_drops_set_soaking (d, 1.1, 0.3);
	lrg_surface_drops_add_film (d, NULL, 0.0f, 0.0004, 0.0f);
	for (i = 0; i < 180; i++)
	{
		g_assert_true (i % 4 != 0 || lrg_surface_drops_add (d, at, 0.01f, 60e-9, NULL, 0.0f));
		lrg_surface_drops_advance (d, 1.0 / 60.0);
		o = lrg_surface_drops_get_drops (d, &n);
		for (k = 0; k < n; k++)
			g_assert_cmpfloat (o[k].radius, <, 0.02f);
	}
	lrg_surface_drops_get_totals (d, &t);
	g_assert_cmpfloat (t.film, >, 0.9 * (t.film + t.drops));
	/* turned over: a film a fifth of a millimetre thick does not all stay */
	lrg_surface_drops_add_film (d, NULL, 0.0f, 0.0006, 0.0f);
	lrg_surface_drops_set_gravity (d, up);
	for (i = 0; i < 60 * 20; i++)
	{
		lrg_surface_drops_advance (d, 1.0 / 60.0);
		o = lrg_surface_drops_get_falling (d, &n);
		/* from an edge as Tate has it, 0.6 of 2 pi a^3; none larger than the largest
		 * that hangs under a wetted ceiling at all, 19 a^3 (Padday and Pitt 1973) */
		for (k = 0; k < n; k++)
		{
			const gdouble a3 = pow (0.0728 / (998.2 * 9.81), 1.5);

			g_assert_cmpfloat (o[k].volume, >, 0.99 * 0.6 * 2.0 * G_PI * a3 * 0.99);
			g_assert_cmpfloat (o[k].volume, <, 19.0 * a3);
		}
	}
	lrg_surface_drops_get_totals (d, &t);
	g_test_message ("%.2f ml dripped, %.2f ml are left on it", (t.left + t.falling) * 1e6, (t.film + t.drops) * 1e6);
	g_assert_cmpfloat (t.left + t.falling, >, 1e-6);
	check_sum (d);
}

static void
test_dry (void)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.05f, 0.05f);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.01f, 90.0, 85.0);
	const gfloat               at[3] = { 0.0f, 0.0f, 0.0f };
	const gdouble              difference = lrg_surface_drops_get_vapour_difference (293.15, 293.15, 0.5);
	const gdouble              r = cbrt (1.5e-9 / G_PI);
	guint                      n = 1;
	guint                      i;

	/* saturated air of 20 degrees has 17.3 g/m3 */
	physics_check ("drops", "Vapour that air of 20 degrees lacks at half of what it can hold", "CRC handbook", "g/m3", 8.65, difference * 1e3, 0.1);
	lrg_surface_drops_set_air (d, difference, 0.0001);
	g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 1e-9, NULL, 0.0f));
	for (i = 0; i < 20000 && n > 0; i++)
	{
		lrg_surface_drops_advance (d, 0.25);
		(void) lrg_surface_drops_get_drops (d, &n);
	}
	/* half a ball in still air: dm/dt = 2 pi r D dc, so r2 goes evenly */
	physics_check ("drops", "Time a drop of 1 ul needs to dry, half a ball", "Maxwell 1877: rho r2 / 2 D dc", "s", 998.2 * r * r / (2.0 * 2.5e-5 * difference), i * 0.25,
	               0.08 * 998.2 * r * r / (2.0 * 2.5e-5 * difference));
	check_sum (d);
}

static gdouble
magnet (LrgSurfaceDrops      *d,
        const LrgSurfaceDrop *drop,
        const gfloat         *rest,
        gdouble               dt,
        gfloat               *force,
        gfloat               *grip,
        gfloat               *drag,
        gpointer              data)
{
	force[2] += 5e-3f;
	++*(guint *) data;
	return 0.0;
}

static void
count_down (gpointer data)
{
	*(guint *) data = 0;
}

static void
test_rules (void)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.1f, 0.1f);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.01f, 90.0, 60.0);
	const gfloat               at[3] = { 0.0f, 0.0f, 0.0f };
	const LrgSurfaceDrop      *o;
	guint                      calls = 0;
	guint                      n;
	guint                      i;

	g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 10e-9, NULL, 0.0f));
	lrg_surface_drops_add_rule (d, "magnet", magnet, &calls, count_down);
	for (i = 0; i < 6; i++)
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	o = lrg_surface_drops_get_drops (d, &n);
	g_assert_cmpuint (calls, >, 0);
	g_assert_cmpfloat (o->position[2], >, 0.001);
	lrg_surface_drops_add_rule (d, "magnet", NULL, NULL, NULL);
	g_assert_cmpuint (calls, ==, 0);
	/* along a hair drops run at a slope at which they stay across it */
	{
		static const gfloat across[16] = { 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1 };
		static const gfloat along[16] = { 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1 };
		gfloat              moved[2];

		for (i = 0; i < 2; i++)
		{
			g_autoptr(LrgSurfaceDrops) e = new_drops (mesh, 0.01f, 90.0, 70.0);
			gfloat                     m[16];
			guint                      k;

			g_assert_true (lrg_surface_drops_set_guides (e, i == 0 ? across : along, 4));
			g_assert_false (lrg_surface_drops_set_guides (e, along, 5));
			tilted (60.0, m);
			lrg_surface_drops_set_matrix (e, m);
			lrg_surface_drops_jump (e);
			g_assert_true (lrg_surface_drops_add (e, at, 0.01f, 20e-9, NULL, 0.0f));
			for (k = 0; k < 6; k++)
				lrg_surface_drops_advance (e, 1.0 / 60.0);
			o = lrg_surface_drops_get_drops (e, &n);
			moved[i] = -o->position[1];
		}
		g_assert_cmpfloat (moved[0], <, 1e-4f);
		g_assert_cmpfloat (moved[1], >, 1e-3f);
	}
}

/* On a tube that is bent by two bones they go where the skin goes; a tube bent
 * by its corners gives the same. */
static void
test_skin (void)
{
	g_autoptr(LrgMeshData)     mesh = new_finger (0.02f, 0.3f, 24);
	const guint                n = lrg_mesh_data_get_n_vertices (mesh);
	const gfloat              *p = lrg_mesh_data_get_positions (mesh, NULL);
	g_autofree guint16        *joints = g_new0 (guint16, n * 4);
	g_autofree gfloat         *weights = g_new0 (gfloat, n * 4);
	g_autofree gfloat         *posed = g_new0 (gfloat, n * 3);
	g_autoptr(LrgSurfaceDrops) by_bones = NULL;
	g_autoptr(LrgSurfaceDrops) by_corners = NULL;
	const gfloat               at[3] = { 0.02f, 0.28f, 0.0f };
	const gfloat               z[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat               one[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat               none[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                     bones[32];
	const LrgSurfaceDrop      *a;
	const LrgSurfaceDrop      *b;
	guint                      i;
	guint                      k;
	guint                      m;

	for (i = 0; i < n; i++)
	{
		const gfloat t = CLAMP ((p[i * 3 + 1] - 0.12f) / 0.04f, 0.0f, 1.0f);

		joints[i * 4 + 1] = 1;
		weights[i * 4] = 1.0f - t;
		weights[i * 4 + 1] = t;
	}
	g_assert_true (lrg_mesh_data_set_joints (mesh, joints, n * 4));
	g_assert_true (lrg_mesh_data_set_weights (mesh, weights, n * 4));
	by_bones = new_drops (mesh, 0.0f, 90.0, 40.0);
	by_corners = new_drops (mesh, 0.0f, 90.0, 40.0);
	g_assert_cmpfloat_with_epsilon (lrg_surface_drops_get_area (by_bones), 2.0 * G_PI * 0.02 * 0.3 + 2.0 * G_PI * 0.02 * 0.02, 0.001);
	g_assert_cmpfloat (lrg_surface_drops_get_liquid (by_bones)->density, >, 990.0f);
	g_assert_true (lrg_surface_drops_add (by_bones, at, 0.01f, 3e-9, NULL, 0.0f));
	g_assert_true (lrg_surface_drops_add (by_corners, at, 0.01f, 3e-9, NULL, 0.0f));
	lrg_math3d_identity (bones);
	for (i = 0; i <= 60; i++)
	{
		gfloat q[4];

		/* the upper half leans over, a right angle in a second */
		lrg_math3d_quat_from_axis_angle (z, -0.5f * (gfloat) G_PI * (gfloat) i / 60.0f, q);
		lrg_math3d_compose_quat (none, q, one, &bones[16]);
		for (k = 0; k < 3; k++)
			bones[28 + k] = (k == 1 ? 0.14f : 0.0f) - 0.14f * bones[20 + k];
		for (m = 0; m < n; m++)
			for (k = 0; k < 3; k++)
				posed[m * 3 + k] = weights[m * 4] * p[m * 3 + k] +
				                   weights[m * 4 + 1] * (bones[16 + k] * p[m * 3] + bones[20 + k] * p[m * 3 + 1] + bones[24 + k] * p[m * 3 + 2] + bones[28 + k]);
		lrg_surface_drops_set_skin (by_bones, bones, 2);
		g_assert_true (lrg_surface_drops_set_positions (by_corners, posed, n));
		lrg_surface_drops_advance (by_bones, 1.0 / 60.0);
		lrg_surface_drops_advance (by_corners, 1.0 / 60.0);
	}
	a = lrg_surface_drops_get_drops (by_bones, &k);
	b = lrg_surface_drops_get_drops (by_corners, &m);
	g_assert_cmpuint (k, ==, 1);
	g_assert_cmpuint (m, ==, 1);
	g_test_message ("it went to %.3f %.3f %.3f", a->position[0], a->position[1], a->position[2]);
	/* 0.14 m out along +x, under the tube */
	g_assert_cmpfloat_with_epsilon (a->position[0], 0.14f, 0.01f);
	g_assert_cmpfloat_with_epsilon (a->position[1], 0.12f, 0.005f);
	for (i = 0; i < 3; i++)
		g_assert_cmpfloat_with_epsilon (a->position[i], b->position[i], 1e-3f);
	g_assert_false (lrg_surface_drops_set_positions (by_corners, posed, n - 1));
	lrg_surface_drops_set_skin (by_bones, NULL, 0);
	g_assert_true (lrg_surface_drops_set_positions (by_corners, NULL, 0));
}

/* Oil on a part of it: there a drop runs that sits beside it. */
static gdouble
drink (const gfloat *rest,
       gdouble       radius,
       gdouble       amount,
       gpointer      data)
{
	g_assert_cmpfloat (radius, >, 0.0);
	/* it is nearly full, and says more than it was asked */
	if (*(gdouble *) data > 2e-6)
		return 0.0;
	*(gdouble *) data += amount;
	return amount;
}

static void
test_places (void)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.2f, 0.2f);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.01f, 80.0, 30.0);
	const gfloat               oiled[3] = { 0.0f, 0.0f, 0.05f };
	gfloat                     m[16];
	guint                      n;
	guint                      i;
	gdouble                    had = 0.0;
	const LrgSurfaceDrop      *o;

	tilted (40.0, m);
	lrg_surface_drops_set_matrix (d, m);
	lrg_surface_drops_jump (d);
	lrg_surface_drops_set_angles_at (d, oiled, 0.03, 100.0, 95.0);
	for (i = 0; i < 2; i++)
	{
		const gfloat at[3] = { 0.0f, 0.0f, i == 0 ? 0.05f : -0.05f };

		g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 10e-9, NULL, 0.0f));
	}
	for (i = 0; i < 30; i++)
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	o = lrg_surface_drops_get_drops (d, &n);
	g_assert_cmpuint (n, >=, 2);
	{
		gfloat low[2] = { 0.0f, 0.0f };

		for (i = 0; i < n; i++)
			low[o[i].position[2] > 0.0f] = MIN (low[o[i].position[2] > 0.0f], o[i].position[1]);
		g_test_message ("%.1f mm on oil, %.1f beside it", low[1] * 1e3, low[0] * 1e3);
		g_assert_cmpfloat (low[1], <, -0.005f);
		g_assert_cmpfloat (low[0], >, -0.001f);
	}
	/* somebody else keeps what is drunk, and has room for two milligrams */
	lrg_surface_drops_set_soaking (d, 0.05, 1.0);
	lrg_surface_drops_set_drink (d, drink, &had, NULL);
	for (i = 0; i < 300; i++)
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	{
		LrgSurfaceDropsTotals t;

		lrg_surface_drops_get_totals (d, &t);
		g_assert_cmpfloat (had, >, 2e-6);
		g_assert_cmpfloat_with_epsilon (t.drunk * 998.2, had, 1e-9);
	}
	check_sum (d);
	/* 2.7 mm; and half a ball loses 2 pi r D dc */
	g_assert_cmpfloat_with_epsilon (lrg_sessile_get_capillary_length (lrg_surface_drops_get_liquid (d), 9.81), 0.002727, 2e-6);
	g_assert_cmpfloat_with_epsilon (lrg_sessile_get_drying (0.001, 90.0, 0.01) / (2.0 * G_PI * 0.001 * 2.5e-5 * 0.01), 1.0, 0.03);
}

/* A blade that goes over a pane pushes what is there to its far end, and nothing else. */
static void
test_wipe_along (void)
{
	guint k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgMeshData)     mesh = new_plate (0.3f, 0.3f);
		g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.0f, 70.0, 30.0);
		LrgSurfaceDropsTotals      was, is;
		const LrgSurfaceDrop      *o;
		gdouble                    pushed = 0.0, beside = 0.0, end = 0.0;
		guint                      i, j, n;

		for (i = 0; i < 12; i++)
			for (j = 0; j < 12; j++)
			{
				const gfloat at[3] = { -0.11f + 0.02f * (gfloat) i, 0.0f, -0.11f + 0.02f * (gfloat) j };

				g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 4e-9, NULL, 1.0f));
			}
		lrg_surface_drops_get_totals (d, &was);
		/* along x, from z = -0.055 to 0.075, in ten steps */
		for (i = 0; i < 10; i++)
		{
			const gfloat x[2] = { -0.12f + 0.024f * (gfloat) i, -0.12f + 0.024f * (gfloat) (i + 1) };
			const gfloat a[3] = { x[0], 0.001f, -0.055f }, b[3] = { x[0], 0.001f, 0.075f };
			const gfloat c[3] = { x[1], 0.001f, -0.055f }, e[3] = { x[1], 0.001f, 0.075f };

			pushed += lrg_surface_drops_wipe_along (d, a, b, c, e, 0.005f, k == 0 ? 0.0 : 0.5);
		}
		o = lrg_surface_drops_get_drops (d, &n);
		for (i = 0; i < n; i++)
		{
			if (fabsf (o[i].position[2] - 0.075f) < 0.012f)
				end += 1.0;
			else if (o[i].position[2] > -0.055f && o[i].position[2] < 0.07f)
				beside += 1.0;
		}
		lrg_surface_drops_get_totals (d, &is);
		g_test_message ("%u drops are left, %.0f of them where it wiped, %.0f at its end", n, beside, end);
		g_assert_cmpfloat (pushed, >, 0.0);
		g_assert_cmpfloat (end, >=, 1.0);
		g_assert_cmpfloat_with_epsilon (is.drops + is.film, was.drops + was.film, 1e-6 * was.added);
		if (k == 0)
		{
			g_assert_cmpfloat (beside, ==, 0.0);
			/* six rows of twelve are beside the strip */
			g_assert_cmpfloat (n - end, >=, 48);
		}
		else
			g_assert_cmpfloat (beside, >, 10.0);
		check_sum (d);
		/* where there is no surface it leaves */
		{
			const gfloat a[3] = { -0.2f, 0.0f, -0.2f }, b[3] = { -0.2f, 0.0f, 9.0f };
			const gfloat c[3] = { 0.2f, 0.0f, -0.2f }, e[3] = { 0.2f, 0.0f, 9.0f }, wrong[3] = { NAN, 0.0f, 0.0f };

			g_assert_cmpfloat (lrg_surface_drops_wipe_along (d, wrong, b, c, e, 0.01f, 0.0), ==, 0.0);
			g_assert_cmpfloat (lrg_surface_drops_wipe_along (d, a, b, c, e, 0.01f, 0.0), >, 0.0);
			lrg_surface_drops_get_totals (d, &is);
			g_assert_cmpfloat (is.drops, ==, 0.0);
			g_assert_cmpfloat (is.left, >, 0.0);
			check_sum (d);
		}
	}
}

/* Saved in the middle, it goes on as it would have. */
static void
wild (LrgSurfaceDrops *d,
      guint            i)
{
	static const gdouble dts[] = { 1.0 / 60.0, 0.001, 0.05, 0.5, 1.0 / 144.0, 0.2 };
	const gfloat         rain[3] = { 1.0f, -8.0f, 0.5f };
	const gdouble        dt = dts[i / 20 % G_N_ELEMENTS (dts)];
	gfloat               m[16];

	tilted (70.0 * sin (0.05 * i), m);
	m[12] = 0.05f * sinf (0.3f * (gfloat) i);
	m[13] = 0.03f * cosf (0.41f * (gfloat) i);
	lrg_surface_drops_set_matrix (d, m);
	lrg_surface_drops_add_rain (d, rain, 0.02, dt);
	lrg_surface_drops_add_sweat (d, 0.001, 1e5, dt);
	if (i % 97 == 0)
		lrg_surface_drops_add_film (d, NULL, 0.0f, 1e-4, 5.0f);
	if (i % 211 == 0)
		lrg_surface_drops_set_air (d, i % 2 == 0 ? 0.005 : -0.004, 0.01);
	if (i % 301 == 300)
		(void) lrg_surface_drops_wipe (d, m + 12, 0.02f);
	lrg_surface_drops_set_bath (d, i % 400 > 350 ? -0.02f : -G_MAXFLOAT);
	lrg_surface_drops_advance (d, dt);
}

static void
test_save (void)
{
	g_autoptr(LrgMeshData)     mesh = new_finger (0.02f, 0.1f, 32);
	g_autoptr(LrgSurfaceDrops) a = new_drops (mesh, 0.0f, 70.0, 30.0);
	g_autoptr(LrgSurfaceDrops) b = new_drops (mesh, 0.0f, 100.0, 90.0);
	g_autoptr(LrgStateBuffer)  buffer = lrg_state_buffer_new ();
	g_autoptr(GError)          error = NULL;
	LrgSurfaceDropsTotals      t[2];
	guint                      i;

	for (i = 0; i < 300; i++)
		wild (a, i);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), buffer);
	lrg_state_buffer_rewind (buffer);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), buffer, &error));
	g_assert_no_error (error);
	for (; i < 500; i++)
	{
		wild (a, i);
		wild (b, i);
	}
	lrg_surface_drops_get_totals (a, &t[0]);
	lrg_surface_drops_get_totals (b, &t[1]);
	g_assert_cmpfloat (t[0].added, >, 1e-6);
	g_assert_cmpfloat (fabs (t[0].added - t[1].added), <, 1e-9 * t[0].added);
	g_assert_cmpfloat (fabs (t[0].left - t[1].left), <, 0.02 * t[0].left);
	/* one that is cut short, or of another thing, is refused */
	{
		g_autoptr(LrgMeshData)     other = new_plate (0.1f, 0.1f);
		g_autoptr(LrgSurfaceDrops) c = new_drops (other, 0.0f, 70.0, 30.0);
		gsize                      size;
		const guint8              *data = lrg_state_buffer_get_data (buffer, &size);
		g_autofree guint8         *copy = g_memdup2 (data, size);
		guint                      k;

		lrg_state_buffer_rewind (buffer);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (c), buffer, &error));
		g_clear_error (&error);
		for (k = 0; k < 40; k++)
		{
			g_autoptr(LrgStateBuffer) bad = NULL;

			copy[(k * 7919u + 16) % size] ^= 0xff;
			bad = lrg_state_buffer_new_from_data (copy, k % 2 ? size : size * k / 40);
			(void) lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), bad, NULL);
			lrg_surface_drops_advance (b, 1.0 / 60.0);
			(void) lrg_surface_drops_get_drops (b, &i);
		}
	}
}

/* What a file says of the state of @d, with the @n bytes at @was of it changed to @is. */
static gboolean
load_changed (LrgSurfaceDrops *d,
              gconstpointer    was,
              gconstpointer    is,
              gsize            n)
{
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) in = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree guint8        *copy = NULL;
	const guint8             *data;
	gsize                     size;
	gsize                     i;
	gboolean                  ok;

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (d), out);
	data = lrg_state_buffer_get_data (out, &size);
	copy = g_memdup2 (data, size);
	for (i = 0; i + n <= size && memcmp (copy + i, was, n) != 0; i++)
		;
	g_assert_cmpuint (i + n, <=, size);
	memcpy (copy + i, is, n);
	in = lrg_state_buffer_new_from_data (copy, size);
	ok = lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (d), in, &error);
	g_assert_true (ok == (error == NULL));
	return ok;
}

/* A file that names a point twice, or has numbers that are none, is refused, and the
 * surface can be used after that. */
static void
test_forged (void)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.1f, 0.1f);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.01f, 70.0, 30.0);
	const gfloat               pull[3] = { 0.123f, -9.7f, 0.456f };
	const gfloat               bad[3] = { 0.123f, NAN, 0.456f };
	const guint32              each[6] = { 0, 1, 2, 3, 4, 5 };
	const guint32              twice[6] = { 0, 0, 0, 0, 0, 0 };
	LrgSurfaceDropsTotals      t;
	guint                      i;

	/* on every point, in their order */
	g_assert_cmpfloat (lrg_surface_drops_add_film (d, NULL, 0.0f, 1e-5, 0.0f), >, 0.0);
	g_assert_true (load_changed (d, each, each, sizeof each));
	g_assert_false (load_changed (d, each, twice, sizeof each));
	lrg_surface_drops_get_totals (d, &t);
	g_assert_cmpfloat (t.film, ==, 0.0);

	lrg_surface_drops_set_gravity (d, pull);
	g_assert_cmpfloat (lrg_surface_drops_add_film (d, NULL, 0.0f, 1e-4, 0.0f), >, 0.0);
	g_assert_false (load_changed (d, pull, bad, sizeof pull));
	g_assert_cmpfloat (lrg_surface_drops_add_film (d, NULL, 0.0f, 1e-4, 0.0f), >, 0.0);
	for (i = 0; i < 60; i++)
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	check_sum (d);
	/* it pulls as it did before the file */
	g_assert_true (load_changed (d, pull, pull, sizeof pull));
}

/* A triangle without area leaves its tip to no triangle: dew stays there, and does not
 * become a drop of another place. */
static void
test_tip (void)
{
	/* the tip is before the others, so that it is not the last of the points */
	const gfloat               p[15] = { 0.0f, 0.0f, 0.0f, 0.3f, 0.3f, 0.3f, 0.1f, 0.0f, 0.0f, 0.1f, 0.0f, -0.1f, 0.0f, 0.0f, -0.1f };
	const guint32              t[9] = { 0, 0, 1, 0, 2, 3, 0, 3, 4 };
	g_autoptr(LrgMeshData)     mesh = lrg_mesh_data_new_from_triangles (p, 15, t, 9, NULL);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.0f, 90.0, 60.0);
	gdouble                    before = 0.0;
	guint                      i;

	lrg_surface_drops_add_film (d, NULL, 0.0f, 3e-6, 0.0f);
	lrg_surface_drops_set_air (d, -0.02, 0.02);
	for (i = 0; i < 60 * 120; i++)
	{
		lrg_surface_drops_advance (d, 1.0 / 60.0);
		if (i % 60 == 59)
		{
			const gdouble now = lrg_surface_drops_get_film_at (d, p + 3, NULL);

			g_assert_cmpfloat (now, >=, before);
			before = now;
		}
	}
	/* 4e-7 m of water a second */
	g_assert_cmpfloat_with_epsilon (before, 3e-6 + 120.0 * 4e-7, 1e-6);
}

/* Long, with steps of every length, and nothing gets lost. */
static void
test_wild (void)
{
	g_autoptr(LrgMeshData)     mesh = new_finger (0.02f, 0.1f, 32);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.0f, 70.0, 30.0);
	guint                      i;

	lrg_surface_drops_set_soaking (d, 0.01, 0.05);
	lrg_surface_drops_set_unevenness (d, 0.3);
	for (i = 0; i < 1000; i++)
	{
		wild (d, i);
		if (i % 50 == 0)
			check_sum (d);
	}
	{
		const LrgSurfaceDrop *o;
		guint                 n;
		guint                 k;

		o = lrg_surface_drops_get_drops (d, &n);
		for (i = 0; i < n; i++)
		{
			for (k = 0; k < 3; k++)
				g_assert_true (isfinite (o[i].position[k]) && isfinite (o[i].velocity[k]) && isfinite (o[i].direction[k]));
			g_assert_cmpfloat (fabs (o[i].position[0]), <, 0.2);
			g_assert_true (o[i].radius > 0.0f && o[i].radius < 0.05f && o[i].height >= 0.0f);
		}
	}
}

/* From petrol to honey and lava: nothing blows up, nothing is lost. */
static void
test_liquids (void)
{
	const gchar *const        *names = lrg_liquid_list_presets ();
	g_autoptr(LrgMeshData)     mesh = new_finger (0.02f, 0.1f, 24);
	guint                      k;

	for (k = 0; names[k] != NULL; k++)
	{
		g_autoptr(LrgLiquid)       liquid = lrg_liquid_new_preset (names[k]);
		g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, liquid, 0.0f, 3000, NULL);
		const gdouble              angle = lrg_sessile_get_angle_of (liquid, 80.0);
		const LrgSurfaceDrop      *o;
		guint                      n;
		guint                      i;

		lrg_surface_drops_set_angles (d, 1.15 * angle, 0.7 * angle);
		for (i = 0; i < 100; i++)
			wild (d, i);
		check_sum (d);
		o = lrg_surface_drops_get_drops (d, &n);
		for (i = 0; i < n; i++)
			g_assert_true (isfinite (o[i].position[0]) && isfinite (o[i].velocity[1]) && o[i].radius < 0.1f && fabsf (o[i].position[0]) < 0.3f);
	}
}

static void
test_nonsense (void)
{
	g_autoptr(LrgMeshData)     mesh = new_plate (0.1f, 0.1f);
	g_autoptr(LrgMeshData)     empty = lrg_mesh_data_new ();
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.01f, 90.0, 60.0);
	g_autoptr(GError)          error = NULL;
	const gfloat               at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               bad[3] = { NAN, INFINITY, 0.0f };
	gfloat                     m[16];
	const gdouble              odd[] = { 0.0, -1.0, NAN, INFINITY, 1e-300, 1e300 };
	guint                      i;

	g_assert_null (lrg_surface_drops_new (empty, NULL, 0.0f, 10, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	memset (m, 0xff, sizeof m);
	for (i = 0; i < G_N_ELEMENTS (odd); i++)
	{
		(void) lrg_surface_drops_add (d, at, (gfloat) odd[i], odd[i], bad, (gfloat) odd[i]);
		(void) lrg_surface_drops_add (d, at, 0.1f, odd[i], NULL, (gfloat) odd[i]);
		(void) lrg_surface_drops_add (d, bad, 0.1f, 1e-9, NULL, 0.0f);
		(void) lrg_surface_drops_add_shot (d, bad, at, 1e-9, at, 0.0f);
		(void) lrg_surface_drops_add_rain (d, bad, odd[i], odd[i]);
		(void) lrg_surface_drops_add_rain (d, at, odd[i], odd[i]);
		(void) lrg_surface_drops_add_sweat (d, odd[i], odd[i], odd[i]);
		(void) lrg_surface_drops_add_film (d, i % 2 ? bad : NULL, (gfloat) odd[i], odd[i], (gfloat) odd[i]);
		lrg_surface_drops_set_angles (d, odd[i], odd[(i + 1) % 6]);
		lrg_surface_drops_set_air (d, odd[i], odd[(i + 1) % 6]);
		lrg_surface_drops_set_soaking (d, odd[i], odd[(i + 1) % 6]);
		lrg_surface_drops_set_matrix (d, m);
		lrg_surface_drops_set_gravity (d, bad);
		lrg_surface_drops_set_bath (d, (gfloat) odd[i]);
		lrg_surface_drops_advance (d, odd[i]);
		lrg_surface_drops_advance (d, 1.0 / 60.0);
		check_sum (d);
	}
}

/* Not a check, as machines differ: a few thousand drops on an arm in the rain. */
static void
test_speed (void)
{
	g_autoptr(LrgMeshData)     mesh = new_finger (0.045f, 0.6f, 64);
	g_autoptr(LrgSurfaceDrops) d = new_drops (mesh, 0.0f, 80.0, 50.0);
	gint64                     start;
	guint                      n;
	guint                      i;

	for (i = 0; i < 5000; i++)
	{
		const gfloat a = 2.399963f * (gfloat) i;
		const gfloat at[3] = { 0.045f * cosf (a), 0.6f * (gfloat) i / 5000.0f, 0.045f * sinf (a) };

		(void) lrg_surface_drops_add (d, at, 0.01f, 1e-10 * (1 + i % 9), NULL, 0.0f);
	}
	lrg_surface_drops_advance (d, 1.0 / 60.0);
	start = g_get_monotonic_time ();
	for (i = 0; i < 120; i++)
	{
		gfloat m[16];

		tilted (20.0 * sin (0.05 * i), m);
		lrg_surface_drops_set_matrix (d, m);
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	}
	(void) lrg_surface_drops_get_drops (d, &n);
	g_test_message ("%u drops: %.2f ms a frame", n, (gdouble) (g_get_monotonic_time () - start) / 120e3);
	check_sum (d);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/surface-drops/shape", test_shape);
	g_test_add_func ("/surface-drops/angles", test_angles);
	g_test_add_func ("/surface-drops/tilt", test_tilt);
	g_test_add_func ("/surface-drops/run", test_run);
	g_test_add_func ("/surface-drops/wind", test_wind);
	g_test_add_func ("/surface-drops/drain", test_drain);
	g_test_add_func ("/surface-drops/dew", test_dew);
	g_test_add_func ("/surface-drops/pane", test_pane);
	g_test_add_func ("/surface-drops/finger", test_finger);
	g_test_add_func ("/surface-drops/shake", test_shake);
	g_test_add_func ("/surface-drops/trail", test_trail);
	g_test_add_func ("/surface-drops/drink", test_drink);
	g_test_add_func ("/surface-drops/crowd", test_crowd);
	g_test_add_func ("/surface-drops/full", test_full);
	g_test_add_func ("/surface-drops/dry", test_dry);
	g_test_add_func ("/surface-drops/rules", test_rules);
	g_test_add_func ("/surface-drops/skin", test_skin);
	g_test_add_func ("/surface-drops/places", test_places);
	g_test_add_func ("/surface-drops/save", test_save);
	g_test_add_func ("/surface-drops/forged", test_forged);
	g_test_add_func ("/surface-drops/tip", test_tip);
	g_test_add_func ("/surface-drops/wipe-along", test_wipe_along);
	g_test_add_func ("/surface-drops/wild", test_wild);
	g_test_add_func ("/surface-drops/liquids", test_liquids);
	g_test_add_func ("/surface-drops/nonsense", test_nonsense);
	g_test_add_func ("/surface-drops/speed", test_speed);
	return g_test_run ();
}
