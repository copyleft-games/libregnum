/* test-voxel-weather-fx.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Rain and snow around the eye (0.30), without a window: the enum and
 * the settings (defaults, clamps), rain filling the air out in the open
 * and landing on the ground, nothing falling under a roof and the eye
 * there sheltered, the exposure out in the open and under the roof, snow
 * falling slowly and drifting with the wind, a shower that stops emptying
 * the air, rain on a pool leaving rings through the fluid effects, the
 * cap, bad input ignored, and the same seed giving the same weather.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* Fixture:
 * A world with stone and water: a stone floor at Y -1 over X/Z -24..24
 * (its surface at Y 0); a stone roof at Y 4 over X/Z -3..3 (surface 5);
 * a pool of full water at Y 0 over X/Z 10..13 (surface 1). */
typedef struct
{
	LrgVoxelWorld *world;
	guint16        stone;
	guint16        water;
} Fixture;

static void
fixture_set_up (Fixture       *f,
                gconstpointer  data)
{
	LrgVoxelBlockRegistry *reg;
	LrgVoxelFluidParams    p;
	gint x;
	gint z;

	(void) data;
	f->world = lrg_voxel_world_new ();
	reg = lrg_voxel_world_get_registry (f->world);
	f->stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	f->water = lrg_voxel_block_registry_add (reg, "water", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, f->water, LRG_VOXEL_RENDER_LIQUID);
	lrg_voxel_block_registry_set_collidable (reg, f->water, FALSE);
	lrg_voxel_fluid_params_init (&p);
	lrg_voxel_block_registry_set_fluid (reg, f->water, &p);
	for (z = -24; z <= 24; z++)
		for (x = -24; x <= 24; x++)
		{
			lrg_voxel_world_set_voxel (f->world, x, -1, z, f->stone);
			if (x >= -3 && x <= 3 && z >= -3 && z <= 3)
				lrg_voxel_world_set_voxel (f->world, x, 4, z, f->stone);
			if (x >= 10 && x <= 13 && z >= 10 && z <= 13)
				lrg_voxel_world_set_voxel_full (f->world, x, 0, z, f->water,
				                                lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL,
				                                                           LRG_VOXEL_FLUID_FLOW_NONE, FALSE));
		}
}

static void
fixture_tear_down (Fixture       *f,
                   gconstpointer  data)
{
	(void) data;
	g_clear_object (&f->world);
}

/* run:
 * Updates @fx for @seconds in 1/60 s steps with the eye at (@x, @y, @z). */
static void
run (LrgVoxelWeatherFx *fx,
     gfloat             seconds,
     gdouble            x,
     gdouble            y,
     gdouble            z)
{
	gint steps = (gint) (seconds * 60.0f + 0.5f);
	gint i;

	for (i = 0; i < steps; i++)
		lrg_voxel_weather_fx_update (fx, 1.0f / 60.0f, x, y, z);
}

/* test_settings:
 * The enum's type and nicks, the defaults and the clamps. */
static void
test_settings (Fixture       *f,
               gconstpointer  data)
{
	g_autoptr(LrgVoxelWeatherFx) fx = lrg_voxel_weather_fx_new (f->world);
	g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_VOXEL_PRECIPITATION);
	gfloat intensity = -1.0f;

	(void) data;
	g_assert_cmpstr (g_enum_get_value (klass, LRG_VOXEL_PRECIPITATION_SNOW)->value_nick, ==, "snow");
	g_assert_true (lrg_voxel_weather_fx_get_world (fx) == f->world);
	g_assert_cmpfloat (lrg_voxel_weather_fx_get_range (fx), ==, 16.0);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_max_particles (fx), ==, 4096);
	g_assert_cmpint (lrg_voxel_weather_fx_get_precipitation (fx, &intensity), ==, LRG_VOXEL_PRECIPITATION_NONE);
	g_assert_cmpfloat (intensity, ==, 0.0f);
	g_assert_cmpfloat (lrg_voxel_weather_fx_get_exposure (fx), ==, 1.0f);
	g_assert_false (lrg_voxel_weather_fx_is_sheltered (fx));

	/* intensity is clamped; nothing falling has no intensity; bad kinds are nothing */
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_RAIN, 3.0f);
	g_assert_cmpint (lrg_voxel_weather_fx_get_precipitation (fx, &intensity), ==, LRG_VOXEL_PRECIPITATION_RAIN);
	g_assert_cmpfloat (intensity, ==, 1.0f);
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_NONE, 0.7f);
	g_assert_cmpint (lrg_voxel_weather_fx_get_precipitation (fx, &intensity), ==, LRG_VOXEL_PRECIPITATION_NONE);
	g_assert_cmpfloat (intensity, ==, 0.0f);
	lrg_voxel_weather_fx_set_precipitation (fx, (LrgVoxelPrecipitation) 99, 1.0f);
	g_assert_cmpint (lrg_voxel_weather_fx_get_precipitation (fx, NULL), ==, LRG_VOXEL_PRECIPITATION_NONE);
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_SNOW, NAN);
	g_assert_cmpint (lrg_voxel_weather_fx_get_precipitation (fx, &intensity), ==, LRG_VOXEL_PRECIPITATION_SNOW);
	g_assert_cmpfloat (intensity, ==, 0.0f);

	lrg_voxel_weather_fx_set_range (fx, 1000.0);
	g_assert_cmpfloat (lrg_voxel_weather_fx_get_range (fx), ==, 64.0);
	lrg_voxel_weather_fx_set_range (fx, 1.0);
	g_assert_cmpfloat (lrg_voxel_weather_fx_get_range (fx), ==, 4.0);
	lrg_voxel_weather_fx_set_range (fx, NAN);
	g_assert_cmpfloat (lrg_voxel_weather_fx_get_range (fx), ==, 16.0);
	lrg_voxel_weather_fx_set_max_particles (fx, 10);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_max_particles (fx), ==, 10);
	/* wind and daylight take any input */
	lrg_voxel_weather_fx_set_wind (fx, INFINITY, -1000.0f);
	lrg_voxel_weather_fx_set_daylight (fx, NAN);
}

/* test_rain_open:
 * Out in the open the air fills with rain up to max x intensity; every
 * streak is inside the cylinder and above the ground; streaks land. */
static void
test_rain_open (Fixture       *f,
                gconstpointer  data)
{
	g_autoptr(LrgVoxelWeatherFx) fx = lrg_voxel_weather_fx_new (f->world);
	guint n;
	guint i;

	(void) data;
	lrg_voxel_weather_fx_set_range (fx, 8.0);
	lrg_voxel_weather_fx_set_max_particles (fx, 1000);
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_RAIN, 0.5f);
	run (fx, 3.0f, 15.5, 1.6, -15.5);
	n = lrg_voxel_weather_fx_get_particle_count (fx);
	g_assert_cmpuint (n, >=, 250);
	g_assert_cmpuint (n, <=, 500);
	for (i = 0; i < n; i++)
	{
		gdouble x;
		gdouble y;
		gdouble z;

		g_assert_true (lrg_voxel_weather_fx_get_particle (fx, i, &x, &y, &z));
		g_assert_cmpfloat (y, >, 0.0);
		g_assert_cmpfloat (hypot (x - 15.5, z + 15.5), <=, 8.0 * 1.15 + 1e-6);
	}
	g_assert_false (lrg_voxel_weather_fx_get_particle (fx, n, NULL, NULL, NULL));
	g_assert_cmpuint (lrg_voxel_weather_fx_get_landings (fx), >, 100);
	g_assert_cmpfloat (lrg_voxel_weather_fx_get_exposure (fx), ==, 1.0f);
	g_assert_false (lrg_voxel_weather_fx_is_sheltered (fx));
}

/* test_roof:
 * Under the roof the eye is sheltered and less exposed; nothing falls
 * below the roof's surface over its columns. */
static void
test_roof (Fixture       *f,
           gconstpointer  data)
{
	g_autoptr(LrgVoxelWeatherFx) fx = lrg_voxel_weather_fx_new (f->world);
	guint n;
	guint i;
	guint over = 0;

	(void) data;
	lrg_voxel_weather_fx_set_range (fx, 8.0);
	lrg_voxel_weather_fx_set_max_particles (fx, 2000);
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_RAIN, 1.0f);
	run (fx, 3.0f, 0.5, 1.6, 0.5);
	g_assert_true (lrg_voxel_weather_fx_is_sheltered (fx));
	/* the 7 x 7 roof covers 3 x 3 of the 5 x 5 columns measured (three apart) */
	g_assert_cmpfloat (fabsf (lrg_voxel_weather_fx_get_exposure (fx) - 16.0f / 25.0f), <, 1e-6f);
	n = lrg_voxel_weather_fx_get_particle_count (fx);
	g_assert_cmpuint (n, >, 100);
	for (i = 0; i < n; i++)
	{
		gdouble x;
		gdouble y;
		gdouble z;

		lrg_voxel_weather_fx_get_particle (fx, i, &x, &y, &z);
		if (floor (x) >= -3 && floor (x) <= 3 && floor (z) >= -3 && floor (z) <= 3)
		{
			over++;
			g_assert_cmpfloat (y, >, 5.0);
		}
	}
	/* rain does fall on the roof */
	g_assert_cmpuint (over, >, 0);
}

/* test_snow:
 * Snow falls slowly and drifts with the wind. */
static void
test_snow (Fixture       *f,
           gconstpointer  data)
{
	g_autoptr(LrgVoxelWeatherFx) fx = lrg_voxel_weather_fx_new (f->world);
	gdouble x0;
	gdouble y0;
	gdouble z0;
	gdouble x1;
	gdouble y1;
	gdouble z1;
	guint i;

	(void) data;
	lrg_voxel_weather_fx_set_range (fx, 8.0);
	lrg_voxel_weather_fx_set_max_particles (fx, 400);
	lrg_voxel_weather_fx_set_wind (fx, 5.0f, 0.0f);
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_SNOW, 1.0f);
	run (fx, 1.0f, -15.5, 1.6, -15.5);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (fx), >, 100);
	/* a flake high up, followed through one 0.1 s step */
	for (i = 0; lrg_voxel_weather_fx_get_particle (fx, i, &x0, &y0, &z0); i++)
		if (y0 > 4.0 && hypot (x0 + 15.5, z0 + 15.5) < 6.0)
			break;
	g_assert_true (lrg_voxel_weather_fx_get_particle (fx, i, &x0, &y0, &z0));
	lrg_voxel_weather_fx_update (fx, 0.1f, -15.5, 1.6, -15.5);
	g_assert_true (lrg_voxel_weather_fx_get_particle (fx, i, &x1, &y1, &z1));
	g_assert_cmpfloat (y1 - y0, <, -0.09);
	g_assert_cmpfloat (y1 - y0, >, -0.19);
	g_assert_cmpfloat (x1 - x0, >, 0.4 - 0.05);
	g_assert_cmpfloat (x1 - x0, <, 0.4 + 0.05);
	g_assert_cmpfloat (fabs (z1 - z0), <, 0.05);
}

/* test_stops:
 * A shower that stops: nothing new starts and the air empties. */
static void
test_stops (Fixture       *f,
            gconstpointer  data)
{
	g_autoptr(LrgVoxelWeatherFx) fx = lrg_voxel_weather_fx_new (f->world);

	(void) data;
	lrg_voxel_weather_fx_set_range (fx, 8.0);
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_RAIN, 1.0f);
	run (fx, 1.0f, 15.5, 1.6, 15.5);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (fx), >, 0);
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_NONE, 0.0f);
	run (fx, 3.0f, 15.5, 1.6, 15.5);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (fx), ==, 0);

	/* clear empties at once */
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_SNOW, 1.0f);
	run (fx, 0.5f, 15.5, 1.6, 15.5);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (fx), >, 0);
	lrg_voxel_weather_fx_clear (fx);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (fx), ==, 0);
}

/* test_ripples:
 * Rain on the pool leaves rings through the fluid effects. */
static void
test_ripples (Fixture       *f,
              gconstpointer  data)
{
	g_autoptr(LrgVoxelWeatherFx) fx = lrg_voxel_weather_fx_new (f->world);
	g_autoptr(LrgVoxelFluidFx) fluid = lrg_voxel_fluid_fx_new (f->world);
	guint most = 0;
	gint i;

	(void) data;
	lrg_voxel_fluid_fx_set_ambient (fluid, FALSE);
	lrg_voxel_weather_fx_set_fluid_fx (fx, fluid);
	lrg_voxel_weather_fx_set_range (fx, 4.0);
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_RAIN, 1.0f);
	for (i = 0; i < 180; i++)
	{
		lrg_voxel_weather_fx_update (fx, 1.0f / 60.0f, 12.0, 1.6, 12.0);
		lrg_voxel_fluid_fx_update (fluid, 1.0f / 60.0f, NULL, 12.0, 1.6, 12.0);
		most = MAX (most, lrg_voxel_fluid_fx_get_ripple_count (fluid));
	}
	g_assert_cmpuint (most, >, 0);
	/* and without the fluid effects linked, rain just lands */
	lrg_voxel_weather_fx_set_fluid_fx (fx, NULL);
	run (fx, 0.5f, 12.0, 1.6, 12.0);
}

/* test_cap:
 * The cap holds, and lowering it drops the extra at once. */
static void
test_cap (Fixture       *f,
          gconstpointer  data)
{
	g_autoptr(LrgVoxelWeatherFx) fx = lrg_voxel_weather_fx_new (f->world);

	(void) data;
	lrg_voxel_weather_fx_set_max_particles (fx, 300);
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_RAIN, 1.0f);
	run (fx, 2.0f, 15.5, 1.6, 15.5);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (fx), <=, 300);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (fx), >, 100);
	lrg_voxel_weather_fx_set_max_particles (fx, 50);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (fx), <=, 50);
	lrg_voxel_weather_fx_set_max_particles (fx, 0);
	run (fx, 1.0f, 15.5, 1.6, 15.5);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (fx), ==, 0);
}

/* test_bad_input:
 * A zero, negative or NaN step, or an eye that is not a number or is
 * absurdly far, changes nothing. */
static void
test_bad_input (Fixture       *f,
                gconstpointer  data)
{
	g_autoptr(LrgVoxelWeatherFx) fx = lrg_voxel_weather_fx_new (f->world);

	(void) data;
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_RAIN, 1.0f);
	lrg_voxel_weather_fx_update (fx, 0.0f, 0.0, 0.0, 0.0);
	lrg_voxel_weather_fx_update (fx, -1.0f, 0.0, 0.0, 0.0);
	lrg_voxel_weather_fx_update (fx, NAN, 0.0, 0.0, 0.0);
	lrg_voxel_weather_fx_update (fx, 0.1f, NAN, 0.0, 0.0);
	lrg_voxel_weather_fx_update (fx, 0.1f, 0.0, 1e30, 0.0);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (fx), ==, 0);
}

/* test_deterministic:
 * The same seed and calls make the same weather. */
static void
test_deterministic (Fixture       *f,
                    gconstpointer  data)
{
	g_autoptr(LrgVoxelWeatherFx) a = lrg_voxel_weather_fx_new (f->world);
	g_autoptr(LrgVoxelWeatherFx) b = lrg_voxel_weather_fx_new (f->world);
	guint i;

	(void) data;
	lrg_voxel_weather_fx_set_seed (a, 77);
	lrg_voxel_weather_fx_set_seed (b, 77);
	lrg_voxel_weather_fx_set_precipitation (a, LRG_VOXEL_PRECIPITATION_SNOW, 0.6f);
	lrg_voxel_weather_fx_set_precipitation (b, LRG_VOXEL_PRECIPITATION_SNOW, 0.6f);
	run (a, 1.0f, 15.5, 1.6, 15.5);
	run (b, 1.0f, 15.5, 1.6, 15.5);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (a), ==, lrg_voxel_weather_fx_get_particle_count (b));
	for (i = 0; i < lrg_voxel_weather_fx_get_particle_count (a); i++)
	{
		gdouble pa[3];
		gdouble pb[3];

		lrg_voxel_weather_fx_get_particle (a, i, &pa[0], &pa[1], &pa[2]);
		lrg_voxel_weather_fx_get_particle (b, i, &pb[0], &pb[1], &pb[2]);
		g_assert_cmpfloat (pa[0], ==, pb[0]);
		g_assert_cmpfloat (pa[1], ==, pb[1]);
		g_assert_cmpfloat (pa[2], ==, pb[2]);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add ("/voxel/weather-fx/settings", Fixture, NULL, fixture_set_up, test_settings, fixture_tear_down);
	g_test_add ("/voxel/weather-fx/rain-open", Fixture, NULL, fixture_set_up, test_rain_open, fixture_tear_down);
	g_test_add ("/voxel/weather-fx/roof", Fixture, NULL, fixture_set_up, test_roof, fixture_tear_down);
	g_test_add ("/voxel/weather-fx/snow", Fixture, NULL, fixture_set_up, test_snow, fixture_tear_down);
	g_test_add ("/voxel/weather-fx/stops", Fixture, NULL, fixture_set_up, test_stops, fixture_tear_down);
	g_test_add ("/voxel/weather-fx/ripples", Fixture, NULL, fixture_set_up, test_ripples, fixture_tear_down);
	g_test_add ("/voxel/weather-fx/cap", Fixture, NULL, fixture_set_up, test_cap, fixture_tear_down);
	g_test_add ("/voxel/weather-fx/bad-input", Fixture, NULL, fixture_set_up, test_bad_input, fixture_tear_down);
	g_test_add ("/voxel/weather-fx/deterministic", Fixture, NULL, fixture_set_up, test_deterministic,
	            fixture_tear_down);

	return g_test_run ();
}
