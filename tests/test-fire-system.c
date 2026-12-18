/* test-fire-system.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFireProfile and LrgFireSystem: the material profiles (presets,
 * validation, the rfire text form), ignition of wood and not of
 * concrete, spread along a beam and its stop at a stone gap, the wind,
 * extinguishing, fuel running out, the thermal damage reaching real
 * LrgDestructibleMesh structures, heat from the world's own events,
 * the step budget, determinism, rollback state (a loaded run continues
 * like one that never loaded; truncated and foreign states are refused
 * without change) and the headless side of the drawing API.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP    (1.0 / 20.0)
#define WOOD_IGNITION (573.0)

/* ==========================================================================
 * Fixtures
 * ========================================================================== */

/* beam_at:
 * A 0.4 x 0.4 m beam of a material preset from x0 to x1 with its axis
 * at height y (and z = 0.25, inside one row of 0.5 m cells), fractured
 * into a grid of chunks. */
static LrgDestructibleMesh *
beam_at (const gchar *id,
         const gchar *preset,
         gfloat       x0,
         gfloat       x1,
         gfloat       y,
         guint        chunks)
{
	g_autoptr(LrgDestructionMaterial) material = lrg_destruction_material_new_preset (preset, NULL);
	g_autoptr(LrgFracture)            f = lrg_fracture_new ();
	LrgDestructibleMesh              *mesh = lrg_destructible_mesh_new (id);
	gfloat                            half[3];
	gfloat                            m[16];

	half[0] = (x1 - x0) * 0.5f;
	half[1] = 0.2f;
	half[2] = 0.2f;
	g_assert_true (lrg_fracture_set_box (f, half, NULL));
	g_object_set (f, "chunk-count", chunks, "seed", 5u, "seed-mode", LRG_FRACTURE_SEED_GRID,
	              "grid-jitter", 0.2f, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	lrg_math3d_identity (m);
	m[12] = (x0 + x1) * 0.5f;
	m[13] = y;
	m[14] = 0.25f;
	g_assert_cmpuint (lrg_destructible_mesh_add_part (mesh, f, material, m, NULL), ==, 0);
	return mesh;
}

/* beam:
 * A beam lying on the ground: the cell row y = 0 .. 0.5. */
static LrgDestructibleMesh *
beam (const gchar *id,
      const gchar *preset,
      gfloat       x0,
      gfloat       x1,
      guint        chunks)
{
	return beam_at (id, preset, x0, x1, 0.25f, chunks);
}

/* add:
 * Registers a mesh and drops our reference; the world keeps it. */
static LrgDestructibleMesh *
add (LrgDestructionWorld *world,
     LrgDestructibleMesh *mesh)
{
	g_autoptr(GError) error = NULL;

	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (mesh), &error));
	g_assert_no_error (error);
	g_object_unref (mesh);
	return mesh;
}

/* one scene: a world, its fire and what the signals reported */
typedef struct
{
	LrgDestructionWorld *world;
	LrgFireSystem       *fire;
	guint                ignited;
	guint                burned_out;
	GString             *ids;       /* the ids of ignited cells, in order */
} Scene;

static void
on_ignited (LrgFireSystem *fire,
            gdouble        x,
            gdouble        y,
            gdouble        z,
            const gchar   *id,
            gpointer       user_data)
{
	Scene *s = user_data;

	g_assert_true (isfinite (x) && isfinite (y) && isfinite (z));
	s->ignited++;
	g_string_append_printf (s->ids, "%s;", id != NULL ? id : "-");
}

static void
on_burned_out (LrgFireSystem *fire,
               gdouble        x,
               gdouble        y,
               gdouble        z,
               const gchar   *id,
               gpointer       user_data)
{
	Scene *s = user_data;

	s->burned_out++;
}

static void
scene_init (Scene *s)
{
	memset (s, 0, sizeof (*s));
	s->world = lrg_destruction_world_new ();
	s->fire = lrg_fire_system_new (s->world);
	s->ids = g_string_new (NULL);
	g_signal_connect (s->fire, "ignited", G_CALLBACK (on_ignited), s);
	g_signal_connect (s->fire, "burned-out", G_CALLBACK (on_burned_out), s);
}

static void
scene_clear (Scene *s)
{
	g_clear_object (&s->fire);
	g_clear_object (&s->world);
	g_string_free (s->ids, TRUE);
}

/* scene_step:
 * One fixed step in the documented order: the fire queues its damage,
 * the world applies it in the same tick. */
static void
scene_step (Scene *s)
{
	lrg_fire_system_step (s->fire, STEP);
	lrg_destruction_world_step (s->world, STEP);
}

static void
scene_run (Scene   *s,
           gdouble  seconds)
{
	guint n = (guint) (seconds / STEP + 0.5);
	guint i;

	for (i = 0; i < n; i++)
		scene_step (s);
}

/* torch:
 * Holds a 1200 K torch at (x, 0.25, 0.25) for one call. */
static guint
torch (Scene   *s,
       gdouble  x)
{
	const gdouble p[3] = { x, 0.25, 0.25 };

	return lrg_fire_system_ignite (s->fire, p, 0.3, 1200.0);
}

static gdouble
temperature_at (Scene   *s,
                gdouble  x)
{
	const gdouble p[3] = { x, 0.25, 0.25 };

	return lrg_fire_system_sample_temperature (s->fire, p);
}

/* ==========================================================================
 * Profiles
 * ========================================================================== */

static void
test_profile_presets (void)
{
	const gchar *const *names = lrg_destruction_material_list_presets ();
	g_autoptr(LrgFireProfile) wood = lrg_fire_profile_new_preset ("wood");
	g_autoptr(LrgFireProfile) metal = lrg_fire_profile_new_preset ("metal");
	g_autoptr(LrgFireProfile) stone = lrg_fire_profile_new_preset ("stone");
	g_autoptr(LrgFireProfile) unknown = lrg_fire_profile_new_preset ("unobtainium");
	g_autoptr(LrgFireProfile) none = lrg_fire_profile_new_preset (NULL);
	g_autoptr(LrgFireProfile) plain = lrg_fire_profile_new ();
	g_autoptr(LrgFireProfile) copy = NULL;
	guint i;
	guint burning = 0;

	/* every material preset has a valid profile; only wood burns */
	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(LrgFireProfile) p = lrg_fire_profile_new_preset (names[i]);
		g_autoptr(GError)         error = NULL;

		g_assert_true (lrg_fire_profile_validate (p, &error));
		g_assert_no_error (error);
		g_assert_cmpfloat (p->conductivity, >, 0.0);
		if (lrg_fire_profile_burns (p))
		{
			burning++;
			g_assert_cmpstr (names[i], ==, "wood");
		}
	}
	g_assert_cmpuint (i, ==, 9);
	g_assert_cmpuint (burning, ==, 1);

	g_assert_true (lrg_fire_profile_burns (wood));
	g_assert_cmpfloat (wood->ignition_temperature, ==, WOOD_IGNITION);
	g_assert_false (lrg_fire_profile_burns (stone));
	/* metal carries heat, stone blocks it */
	g_assert_cmpfloat (metal->conductivity, >, wood->conductivity);
	g_assert_cmpfloat (stone->conductivity, <, wood->conductivity);

	/* unknown names do not burn and equal the plain profile */
	g_assert_false (lrg_fire_profile_burns (unknown));
	g_assert_true (lrg_fire_profile_equal (unknown, plain));
	g_assert_true (lrg_fire_profile_equal (none, plain));
	g_assert_false (lrg_fire_profile_equal (wood, plain));

	copy = lrg_fire_profile_copy (wood);
	g_assert_true (copy != wood);
	g_assert_true (lrg_fire_profile_equal (copy, wood));
	copy->smoke_color[2] ^= 1;
	g_assert_false (lrg_fire_profile_equal (copy, wood));
	lrg_fire_profile_free (NULL);
	g_assert_true (g_type_is_a (LRG_TYPE_FIRE_PROFILE, G_TYPE_BOXED));
}

static void
test_profile_validate (void)
{
	static const struct { goffset offset; gdouble bad; const gchar *field; } cases[] = {
		{ G_STRUCT_OFFSET (LrgFireProfile, flammability), 1.5, "flammability" },
		{ G_STRUCT_OFFSET (LrgFireProfile, flammability), -0.1, "flammability" },
		{ G_STRUCT_OFFSET (LrgFireProfile, ignition_temperature), -1.0, "ignition_temperature" },
		{ G_STRUCT_OFFSET (LrgFireProfile, fuel_density), -5.0, "fuel_density" },
		{ G_STRUCT_OFFSET (LrgFireProfile, burn_rate), 1.0e9, "burn_rate" },
		{ G_STRUCT_OFFSET (LrgFireProfile, heat_release), 2.0, "heat_release" },
		{ G_STRUCT_OFFSET (LrgFireProfile, conductivity), -1.0, "conductivity" },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgFireProfile) p = lrg_fire_profile_new_preset ("wood");
		g_autoptr(GError)         error = NULL;

		G_STRUCT_MEMBER (gdouble, p, cases[i].offset) = cases[i].bad;
		g_assert_false (lrg_fire_profile_validate (p, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
		g_assert_nonnull (strstr (error->message, cases[i].field));
		g_clear_error (&error);

		/* not finite is never valid */
		G_STRUCT_MEMBER (gdouble, p, cases[i].offset) = NAN;
		g_assert_false (lrg_fire_profile_validate (p, NULL));
	}
}

static void
test_profile_round_trip (void)
{
	g_autoptr(LrgFireProfile) p = lrg_fire_profile_new_preset ("wood");
	g_autoptr(LrgFireProfile) back = NULL;
	g_autoptr(LrgFireProfile) seeded = NULL;
	g_autoptr(LrgFireProfile) wood = lrg_fire_profile_new_preset ("wood");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	g_autofree gchar         *again = NULL;
	static const gchar *const bad[] = {
		"format: rdmat\nversion: 1\n",                               /* another format */
		"version: 1\n",                                              /* no format */
		"format: rfire\n",                                           /* no version */
		"format: rfire\nversion: 1\nflamability: 0.5\n",             /* unknown key */
		"format: rfire\nversion: 1\nflammability: 3\n",              /* out of range */
		"format: rfire\nversion: 1\nburn_rate: fast\n",              /* not a number */
		"format: rfire\nversion: 1\nburn_rate: 0.1x\n",              /* trailing junk */
		"format: rfire\nversion: 1\nflame_color: orange\n",          /* not a colour */
		"format: rfire\nversion: 1\nflame_color: \"#12345\"\n",      /* wrong length */
		"format: rfire\nversion: 1\nsmoke_color: \"#gg0000\"\n",     /* not hex */
		"format: rfire\nversion: 1\npreset: [wood]\n",               /* preset not a name */
		"- a\n- b\n",                                                /* not a mapping */
		"format: [rfire\n",                                          /* not YAML */
	};
	guint i;

	/* values that need all 17 digits */
	p->flammability = 1.0 / 3.0;
	p->ignition_temperature = 451.0 + 1.0e-9;
	p->fuel_density = 1.23456789012345e8;
	p->flame_color[1] = 7;
	p->smoke_color[3] = 99;
	text = lrg_fire_profile_to_data (p);
	back = lrg_fire_profile_new_from_data (text, -1, &error);
	g_assert_no_error (error);
	g_assert_nonnull (back);
	g_assert_true (lrg_fire_profile_equal (p, back));
	again = lrg_fire_profile_to_data (back);
	g_assert_cmpstr (text, ==, again);

	/* a length instead of a terminator */
	g_clear_pointer (&back, lrg_fire_profile_free);
	back = lrg_fire_profile_new_from_data (text, (gssize) strlen (text), &error);
	g_assert_no_error (error);
	g_assert_true (lrg_fire_profile_equal (p, back));

	/* a preset seeds the fields the document leaves out */
	seeded = lrg_fire_profile_new_from_data ("format: rfire\nversion: 1\npreset: wood\nburn_rate: 0.5\n"
	                                         "smoke_color: \"#102030\"\n", -1, &error);
	g_assert_no_error (error);
	g_assert_nonnull (seeded);
	g_assert_cmpfloat (seeded->burn_rate, ==, 0.5);
	g_assert_cmpfloat (seeded->ignition_temperature, ==, wood->ignition_temperature);
	g_assert_cmpuint (seeded->smoke_color[0], ==, 0x10);
	g_assert_cmpuint (seeded->smoke_color[3], ==, 255);

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) e = NULL;

		g_assert_null (lrg_fire_profile_new_from_data (bad[i], -1, &e));
		g_assert_error (e, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_PARSE);
	}
	g_assert_null (lrg_fire_profile_new_from_data ("format: rfire\nversion: 99\n", -1, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_VERSION);
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

static void
test_settings (void)
{
	Scene s;
	g_autoptr(LrgFireProfile) wet = lrg_fire_profile_new_preset ("wood");
	g_autoptr(LrgFireProfile) bad = lrg_fire_profile_new_preset ("wood");
	g_autoptr(LrgDestructionWorld) world = NULL;
	g_autoptr(GError) error = NULL;
	LrgFireProfile    got;
	const gdouble     wind[3] = { 3.0, 0.0, -1.0 };
	gdouble           w[3];
	gdouble           cell = 0.0;
	gdouble           interval = 0.0;
	guint64           instigator = 0;
	gboolean          thermal = FALSE;

	scene_init (&s);
	g_assert_true (lrg_fire_system_get_world (s.fire) == s.world);
	g_object_get (s.fire, "world", &world, "cell-size", &cell, "damage-interval", &interval, NULL);
	g_assert_true (world == s.world);
	g_assert_cmpfloat (cell, ==, 0.5);
	g_assert_cmpfloat (interval, ==, 0.5);
	g_assert_cmpfloat (lrg_fire_system_get_ambient_temperature (s.fire), ==, 293.15);
	g_assert_cmpuint (lrg_fire_system_get_budget (s.fire), ==, 0);
	g_assert_cmpuint (lrg_fire_system_get_cell_count (s.fire), ==, 0);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), ==, 0);
	g_assert_cmpuint (lrg_fire_system_get_burnt_count (s.fire), ==, 0);

	lrg_fire_system_set_ambient_temperature (s.fire, 280.0);
	g_assert_cmpfloat (lrg_fire_system_get_ambient_temperature (s.fire), ==, 280.0);
	lrg_fire_system_set_budget (s.fire, 12);
	g_assert_cmpuint (lrg_fire_system_get_budget (s.fire), ==, 12);
	lrg_fire_system_set_wind (s.fire, wind);
	lrg_fire_system_get_wind (s.fire, w);
	g_assert_cmpmem (w, sizeof (w), wind, sizeof (wind));
	lrg_fire_system_set_wind (s.fire, NULL);
	lrg_fire_system_get_wind (s.fire, w);
	g_assert_cmpfloat (w[0], ==, 0.0);
	g_assert_cmpfloat (w[2], ==, 0.0);

	g_object_set (s.fire, "instigator", G_GUINT64_CONSTANT (77), "heat-from-thermal", FALSE,
	              "updraft", 0.2, "wind-gain", 0.1, "air-conductivity", 0.25, "cooling-rate", 0.2,
	              "air-cooling-rate", 0.6, "heat-capacity", 1000.0, "solid-inertia", 2.0,
	              "max-temperature", 1500.0, "spread-threshold", 30.0, "damage-fraction", 2.0e-3,
	              "thermal-heat", 0.25, "explosion-heat", 0.02, "heat-from-explosions", FALSE,
	              "max-cells", 1000u, NULL);
	g_object_get (s.fire, "instigator", &instigator, "heat-from-thermal", &thermal, NULL);
	g_assert_cmpuint (instigator, ==, 77);
	g_assert_false (thermal);

	/* profiles: the preset until overridden, the preset again after NULL */
	g_assert_false (lrg_fire_system_get_profile (s.fire, "wood", &got));
	g_assert_true (lrg_fire_profile_burns (&got));
	g_assert_false (lrg_fire_system_get_profile (s.fire, NULL, &got));
	g_assert_false (lrg_fire_profile_burns (&got));
	wet->flammability = 0.0;
	g_assert_true (lrg_fire_system_set_profile (s.fire, "wood", wet, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_fire_system_get_profile (s.fire, "wood", &got));
	g_assert_true (lrg_fire_profile_equal (&got, wet));
	g_assert_true (lrg_fire_system_set_profile (s.fire, "wood", NULL, &error));
	g_assert_false (lrg_fire_system_get_profile (s.fire, "wood", &got));
	g_assert_true (lrg_fire_profile_burns (&got));

	bad->heat_release = 7.0;
	g_assert_false (lrg_fire_system_set_profile (s.fire, "wood", bad, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_false (lrg_fire_system_set_profile (s.fire, "", wet, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_false (lrg_fire_system_set_profile (s.fire, NULL, wet, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);

	scene_clear (&s);
}

/* ==========================================================================
 * Ignition
 * ========================================================================== */

/* A torch on a wooden beam sets it alight; the same torch on a concrete
 * beam heats it and nothing more, and the heat is gone a while later. */
static void
test_ignite_wood_not_concrete (void)
{
	Scene wood;
	Scene concrete;
	const gdouble nowhere[3] = { NAN, 0.0, 0.0 };
	const gdouble far[3] = { 1.0e12, 0.0, 0.0 };

	scene_init (&wood);
	add (wood.world, beam ("beam", "wood", 0.0f, 4.0f, 8));
	g_assert_cmpuint (torch (&wood, 0.25), >=, 1);
	g_assert_cmpfloat (temperature_at (&wood, 0.25), ==, 1200.0);
	/* nothing burns before a step */
	g_assert_cmpuint (lrg_fire_system_get_burning_count (wood.fire), ==, 0);
	scene_step (&wood);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (wood.fire), >=, 1);
	g_assert_cmpuint (wood.ignited, >=, 1);
	g_assert_true (g_str_has_prefix (wood.ids->str, "beam;"));
	/* it keeps burning on its own */
	scene_run (&wood, 3.0);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (wood.fire), >=, 1);
	g_assert_cmpfloat (temperature_at (&wood, 0.25), >, WOOD_IGNITION);

	/* positions outside the grid and bad arguments heat nothing */
	g_assert_cmpuint (lrg_fire_system_ignite (wood.fire, nowhere, 0.3, 1200.0), ==, 0);
	g_assert_cmpuint (lrg_fire_system_ignite (wood.fire, far, 0.3, 1200.0), ==, 0);
	g_assert_cmpuint (lrg_fire_system_ignite (wood.fire, far, -1.0, 1200.0), ==, 0);
	g_assert_cmpfloat (lrg_fire_system_sample_temperature (wood.fire, far), ==, 293.15);
	/* a "heat source" colder than ambient does nothing */
	{
		const gdouble p[3] = { 3.75, 0.25, 0.25 };

		g_assert_cmpuint (lrg_fire_system_ignite (wood.fire, p, 0.3, 100.0), ==, 0);
	}
	scene_clear (&wood);

	scene_init (&concrete);
	add (concrete.world, beam ("beam", "concrete", 0.0f, 4.0f, 8));
	torch (&concrete, 0.25);
	scene_run (&concrete, 5.0);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (concrete.fire), ==, 0);
	g_assert_cmpuint (concrete.ignited, ==, 0);
	/* cold again: every cell dropped, nothing remembered as burnt */
	scene_run (&concrete, 120.0);
	g_assert_cmpuint (lrg_fire_system_get_cell_count (concrete.fire), ==, 0);
	g_assert_cmpuint (lrg_fire_system_get_burnt_count (concrete.fire), ==, 0);
	g_assert_cmpint (lrg_destructible_get_state (lrg_destruction_world_lookup (concrete.world, "beam")), ==,
	                 LRG_DESTRUCTIBLE_STATE_INTACT);
	scene_clear (&concrete);
}

/* ==========================================================================
 * Spread
 * ========================================================================== */

/* The fire walks from one end of a wooden beam to the other, cell by
 * cell, and what it left behind is burnt out. */
static void
test_spread_along_beam (void)
{
	Scene   s;
	gdouble t;
	gdouble reached_middle = -1.0;
	gdouble reached_end = -1.0;

	scene_init (&s);
	add (s.world, beam ("beam", "wood", 0.0f, 6.0f, 12));
	torch (&s, 0.25);
	for (t = 0.0; t < 200.0 && reached_end < 0.0; t += STEP)
	{
		scene_step (&s);
		if (reached_middle < 0.0 && temperature_at (&s, 3.25) >= WOOD_IGNITION)
			reached_middle = t;
		if (temperature_at (&s, 5.75) >= WOOD_IGNITION)
			reached_end = t;
	}
	g_test_message ("fire front: middle after %.1f s, far end after %.1f s", reached_middle, reached_end);
	g_assert_cmpfloat (reached_middle, >, 0.0);
	g_assert_cmpfloat (reached_end, >, reached_middle);
	/* a front, not a flash: several seconds to cross 5.5 m */
	g_assert_cmpfloat (reached_end, >, 5.0);
	/* every cell of the beam (12 along x) caught fire, all from "beam" */
	g_assert_cmpuint (s.ignited, >=, 12);
	scene_clear (&s);
}

/* A stone block between two wooden beams stops the fire: the first beam
 * burns out, the second never ignites. */
static void
test_stone_gap_stops_fire (void)
{
	Scene   s;
	gdouble hottest_beyond = 0.0;
	gdouble hottest_stone = 0.0;
	gdouble t;

	scene_init (&s);
	add (s.world, beam ("near", "wood", 0.0f, 3.0f, 6));
	add (s.world, beam ("gap", "stone", 3.0f, 4.5f, 3));
	add (s.world, beam ("far", "wood", 4.5f, 7.5f, 6));
	torch (&s, 0.25);
	for (t = 0.0; t < 240.0; t += STEP)
	{
		scene_step (&s);
		hottest_beyond = MAX (hottest_beyond, temperature_at (&s, 4.75));
		hottest_stone = MAX (hottest_stone, temperature_at (&s, 3.25));
	}
	g_test_message ("hottest stone cell %.0f K, hottest first cell beyond the stone %.0f K",
	                hottest_stone, hottest_beyond);
	/* the stone next to the fire got warm (slowly: it must not be
	 * dropped and made again while it warms) but passed too little on */
	g_assert_cmpfloat (hottest_stone, >, 293.15 + 30.0);
	g_assert_cmpfloat (hottest_stone, <, WOOD_IGNITION);
	g_assert_cmpfloat (hottest_beyond, <, WOOD_IGNITION);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), ==, 0);
	/* only the near beam ever burnt; the far one is untouched */
	g_assert_null (strstr (s.ids->str, "far;"));
	g_assert_null (strstr (s.ids->str, "gap;"));
	g_assert_nonnull (strstr (s.ids->str, "near;"));
	g_assert_cmpint (lrg_destructible_get_state (lrg_destruction_world_lookup (s.world, "far")), ==,
	                 LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpint (lrg_destructible_get_state (lrg_destruction_world_lookup (s.world, "gap")), ==,
	                 LRG_DESTRUCTIBLE_STATE_INTACT);
	scene_clear (&s);
}

/* what test_voxel_fuel_follows_matter() collects about the grid */
typedef struct
{
	guint   fuelled;        /* cells that hold fuel (or held it) */
	guint   outside;        /* of those, cells not inside a voxel of the beam */
	guint   in_hole;        /* of those, cells inside the hole */
	gdouble hottest_far;    /* the hottest cell beyond the hole */
} VoxelCells;

static void
voxel_cells (const gdouble *position,
             gdouble        temperature,
             gdouble        fuel_fraction,
             gboolean       burning,
             gpointer       user_data)
{
	VoxelCells *v = user_data;
	gboolean    in_beam = position[0] > 0.0 && position[0] < 10.0 &&
	                      position[1] > 0.0 && position[1] < 1.0 &&
	                      position[2] > 0.0 && position[2] < 1.0;
	gboolean    in_hole = in_beam && position[0] > 4.0 && position[0] < 6.0;

	if (position[0] > 6.0)
		v->hottest_far = MAX (v->hottest_far, temperature);
	if (!(fuel_fraction > 0.0) && !burning)
		return;
	v->fuelled++;
	if (!in_beam)
		v->outside++;
	if (in_hole)
		v->in_hole++;
}

/* Fuel is where the matter is (0.17: the occupancy query). A voxel world
 * reports bounds of "everywhere"; a row of wooden voxels in it with a
 * two-voxel hole must give fuel in the voxels only, not in the hole and
 * not in the air round the row, and a fire lit at one end burns up to
 * the hole and does not cross it. (When every destructible but a mesh
 * was its bounds box, the whole of space was this world's wood: the
 * torch lit a ball of air, and the hole burnt like the rest.) */
static void
test_voxel_fuel_follows_matter (void)
{
	g_autoptr(LrgVoxelWorld)          voxels = lrg_voxel_world_new ();
	g_autoptr(LrgDestructionMaterial) wood = lrg_destruction_material_new_preset ("wood", NULL);
	g_autoptr(LrgVoxelDestructible)   vd = NULL;
	LrgVoxelBlockRegistry            *reg = lrg_voxel_world_get_registry (voxels);
	guint16                           planks = lrg_voxel_block_registry_add (reg, "planks", NULL);
	const gdouble                     in_hole[3] = { 5.0, 0.25, 0.25 };
	const gdouble                     in_air[3] = { 0.25, 2.25, 0.25 };
	Scene                             s;
	VoxelCells                        cells;
	gdouble                           hottest_near = 0.0;
	gdouble                           t;
	gint                              x;

	/* 1 m voxels along x = 0 .. 10 at y, z = 0 .. 1, none at x = 4, 5 */
	for (x = 0; x < 10; x++)
	{
		if (x != 4 && x != 5)
			lrg_voxel_world_set_voxel (voxels, x, 0, 0, planks);
	}
	scene_init (&s);
	vd = lrg_voxel_destructible_new ("voxels", voxels, wood);
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (vd), NULL));

	/* a torch in the hole and one in the air above the row light nothing:
	 * there is no fuel there */
	lrg_fire_system_ignite (s.fire, in_hole, 0.3, 1200.0);
	lrg_fire_system_ignite (s.fire, in_air, 0.3, 1200.0);
	scene_run (&s, 1.0);
	g_assert_cmpuint (s.ignited, ==, 0);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), ==, 0);
	/* one at the near end lights the wood */
	torch (&s, 0.25);
	scene_run (&s, 1.0);
	g_assert_cmpuint (s.ignited, >, 0);

	memset (&cells, 0, sizeof (cells));
	for (t = 0.0; t < 240.0; t += STEP)
	{
		scene_step (&s);
		hottest_near = MAX (hottest_near, temperature_at (&s, 3.25));
		lrg_fire_system_foreach_cell (s.fire, voxel_cells, &cells);
	}
	g_test_message ("voxel row: hottest before the hole %.0f K, beyond it %.0f K, %u fuelled cell visits",
	                hottest_near, cells.hottest_far, cells.fuelled);
	/* the fire walked the near part up to the hole ... */
	g_assert_cmpfloat (hottest_near, >=, WOOD_IGNITION);
	g_assert_cmpuint (cells.fuelled, >, 0);
	/* ... every cell that ever held fuel was inside a voxel of the row ... */
	g_assert_cmpuint (cells.outside, ==, 0);
	g_assert_cmpuint (cells.in_hole, ==, 0);
	/* ... and nothing beyond the hole caught fire */
	g_assert_cmpfloat (cells.hottest_far, <, WOOD_IGNITION);
	g_assert_null (strstr (s.ids->str, "-;"));
	scene_clear (&s);
}

/* counts burning cells on each side of x = 0 */
typedef struct
{
	guint   plus;
	guint   minus;
	guint   cells;
	gdouble last_x;
	gdouble last_y;
	gdouble last_z;
	gboolean sorted;
} Sides;

static void
count_sides (const gdouble *position,
             gdouble        temperature,
             gdouble        fuel_fraction,
             gboolean       burning,
             gpointer       user_data)
{
	Sides *sides = user_data;

	g_assert_cmpfloat (fuel_fraction, >=, 0.0);
	g_assert_cmpfloat (fuel_fraction, <=, 1.0);
	g_assert_cmpfloat (temperature, >=, 0.0);
	/* sorted by x, then y, then z */
	if (sides->cells > 0 &&
	    (position[0] < sides->last_x ||
	     (position[0] == sides->last_x &&
	      (position[1] < sides->last_y || (position[1] == sides->last_y && position[2] <= sides->last_z)))))
		sides->sorted = FALSE;
	sides->last_x = position[0];
	sides->last_y = position[1];
	sides->last_z = position[2];
	sides->cells++;
	if (burning && position[0] > 0.5)
		sides->plus++;
	if (burning && position[0] < -0.5)
		sides->minus++;
}

/* With the wind along +x a fire lit in the middle of a beam runs
 * downwind and creeps upwind. */
static void
test_wind_bias (void)
{
	Scene         s;
	Sides         sides;
	const gdouble wind[3] = { 4.0, 0.0, 0.0 };
	gdouble       upwind_time = -1.0;
	gdouble       downwind_time = -1.0;
	gdouble       t;

	scene_init (&s);
	add (s.world, beam ("beam", "wood", -5.0f, 5.0f, 20));
	lrg_fire_system_set_wind (s.fire, wind);
	torch (&s, 0.25);
	for (t = 0.0; t < 120.0 && (upwind_time < 0.0 || downwind_time < 0.0); t += STEP)
	{
		scene_step (&s);
		if (downwind_time < 0.0 && temperature_at (&s, 2.25) >= WOOD_IGNITION)
			downwind_time = t;
		if (upwind_time < 0.0 && temperature_at (&s, -1.75) >= WOOD_IGNITION)
			upwind_time = t;
		if (downwind_time >= 0.0 && upwind_time < 0.0 && t < downwind_time + STEP)
		{
			/* the moment the fire is 2 m downwind: more of it burns there */
			memset (&sides, 0, sizeof (sides));
			sides.sorted = TRUE;
			lrg_fire_system_foreach_cell (s.fire, count_sides, &sides);
			g_assert_true (sides.sorted);
			g_assert_cmpuint (sides.cells, ==, lrg_fire_system_get_cell_count (s.fire));
			g_assert_cmpuint (sides.plus, >, sides.minus);
		}
	}
	g_test_message ("2 m downwind after %.1f s, 2 m upwind after %.1f s", downwind_time, upwind_time);
	g_assert_cmpfloat (downwind_time, >, 0.0);
	/* upwind it is slower, or never gets there */
	g_assert_true (upwind_time < 0.0 || upwind_time > downwind_time * 1.3);
	scene_clear (&s);
}

/* ==========================================================================
 * Extinguishing and running out of fuel
 * ========================================================================== */

static void
test_extinguish (void)
{
	Scene         s;
	const gdouble mid[3] = { 2.0, 0.25, 0.25 };
	guint         burning;
	guint         out;

	scene_init (&s);
	/* no damage: the beam must be there to burn again afterwards */
	g_object_set (s.fire, "damage-fraction", 0.0, NULL);
	add (s.world, beam ("beam", "wood", 0.0f, 4.0f, 8));
	torch (&s, 0.25);
	scene_run (&s, 6.0);
	burning = lrg_fire_system_get_burning_count (s.fire);
	g_assert_cmpuint (burning, >=, 2);

	/* a splash that is too weak cools but puts nothing out */
	g_assert_cmpuint (lrg_fire_system_extinguish (s.fire, mid, 10.0, 5.0), ==, 0);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), ==, burning);
	/* bad arguments do nothing */
	g_assert_cmpuint (lrg_fire_system_extinguish (s.fire, mid, -1.0, 5000.0), ==, 0);
	g_assert_cmpuint (lrg_fire_system_extinguish (s.fire, mid, 10.0, NAN), ==, 0);

	/* a proper dousing puts all of it out and cools it to ambient */
	out = lrg_fire_system_extinguish (s.fire, mid, 10.0, 5000.0);
	g_assert_cmpuint (out, ==, burning);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), ==, 0);
	g_assert_cmpfloat (temperature_at (&s, 0.25), ==, 293.15);
	/* it stays out, and the partly burnt cells are kept (their fuel
	 * must not come back) */
	scene_run (&s, 10.0);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), ==, 0);
	g_assert_cmpuint (lrg_fire_system_get_cell_count (s.fire), >=, 1);
	g_assert_cmpuint (s.burned_out, ==, 0);

	/* what is left burns again when lit */
	torch (&s, 0.25);
	scene_step (&s);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), >=, 1);
	scene_clear (&s);
}

/* A fire that is left alone uses its fuel up and ends: no burning
 * cells, then no cells at all; what burnt does not burn twice. */
static void
test_fuel_exhaustion (void)
{
	Scene   s;
	gdouble t;

	scene_init (&s);
	g_object_set (s.fire, "damage-fraction", 0.0, NULL);
	add (s.world, beam ("beam", "wood", 0.0f, 3.0f, 6));
	torch (&s, 0.25);
	scene_step (&s);
	for (t = 0.0; t < 600.0 && lrg_fire_system_get_cell_count (s.fire) > 0; t += STEP)
		scene_step (&s);
	g_test_message ("burnt out and cold after %.0f s", t);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), ==, 0);
	g_assert_cmpuint (lrg_fire_system_get_cell_count (s.fire), ==, 0);
	/* all six cells of the beam burnt out, each reported once */
	g_assert_cmpuint (lrg_fire_system_get_burnt_count (s.fire), ==, 6);
	g_assert_cmpuint (s.burned_out, ==, 6);
	g_assert_cmpuint (s.ignited, ==, 6);

	/* the charred beam does not catch again */
	torch (&s, 0.25);
	scene_run (&s, 3.0);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), ==, 0);
	g_assert_cmpuint (s.ignited, ==, 6);

	/* clear() forgets the ash: a level restart */
	lrg_fire_system_clear (s.fire);
	g_assert_cmpuint (lrg_fire_system_get_burnt_count (s.fire), ==, 0);
	g_assert_cmpuint (lrg_fire_system_get_cell_count (s.fire), ==, 0);
	torch (&s, 0.25);
	scene_step (&s);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), >=, 1);
	scene_clear (&s);
}

/* ==========================================================================
 * Damage
 * ========================================================================== */

static guint thermal_events;
static guint other_events;

static void
count_events (LrgDestructionWorld  *world,
              const LrgDamageEvent *event,
              guint                 changed,
              gpointer              user_data)
{
	if (event->type == LRG_DAMAGE_TYPE_THERMAL)
	{
		thermal_events++;
		g_assert_cmpint (event->kind, ==, LRG_DAMAGE_KIND_EXPLOSION);
		g_assert_cmpfloat (event->impulse, ==, 0.0);
		g_assert_cmpfloat (event->energy, >, 0.0);
		g_assert_cmpuint (event->instigator, ==, 42);
	}
	else
		other_events++;
}

/* The fire's queued thermal events reach the destructibles through the
 * world: the wooden beam loses chunks and ends up broken or destroyed,
 * the concrete block next to it takes the same heat and stays whole. */
static void
test_damage_reaches_destructibles (void)
{
	Scene                s;
	LrgDestructibleMesh *wood;
	LrgDestructibleMesh *concrete;
	gdouble              health;
	gdouble              max_health;
	gdouble              t;

	scene_init (&s);
	g_object_set (s.fire, "instigator", G_GUINT64_CONSTANT (42), NULL);
	wood = add (s.world, beam ("wood", "wood", 0.0f, 4.0f, 8));
	concrete = add (s.world, beam ("concrete", "concrete", 4.0f, 6.0f, 4));
	thermal_events = 0;
	other_events = 0;
	g_signal_connect (s.world, "event-applied", G_CALLBACK (count_events), NULL);

	torch (&s, 0.25);
	/* the first damage tick comes after one interval (0.5 s) */
	scene_run (&s, 0.4);
	g_assert_cmpuint (thermal_events, ==, 0);
	scene_run (&s, 0.2);
	g_assert_cmpuint (thermal_events, >=, 1);
	health = lrg_destructible_mesh_get_chunk_health (wood, 0, &max_health);
	g_test_message ("chunk 0 after the first tick: %.0f of %.0f J", health, max_health);

	for (t = 0.0; t < 300.0 && lrg_fire_system_get_cell_count (s.fire) > 0; t += STEP)
		scene_step (&s);
	g_test_message ("%u thermal events; wood: %u chunks gone of %u", thermal_events,
	                lrg_destructible_mesh_count_chunks (wood, LRG_DESTRUCTION_CHUNK_GONE),
	                lrg_destructible_mesh_get_chunk_count (wood));
	g_assert_cmpuint (other_events, ==, 0);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (wood, LRG_DESTRUCTION_CHUNK_GONE), >=, 1);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (wood)), >=, LRG_DESTRUCTIBLE_STATE_BROKEN);
	/* concrete: thermal multiplier 0.1 and hardness 200 J swallow it */
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (concrete)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (concrete, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_destructible_mesh_get_chunk_count (concrete));
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), ==, 0);
	scene_clear (&s);
}

/* A cell whose matter is destroyed under it stops burning at the next
 * damage tick. */
static void
test_matter_gone_ends_burning (void)
{
	Scene                     s;
	LrgDestructibleMesh      *wood;
	g_autoptr(LrgDamageEvent) blast = NULL;
	const gdouble             centre[3] = { 1.0, 0.25, 0.25 };

	scene_init (&s);
	g_object_set (s.fire, "damage-fraction", 0.0, "heat-from-explosions", FALSE, NULL);
	wood = add (s.world, beam ("wood", "wood", 0.0f, 2.0f, 4));
	torch (&s, 0.25);
	scene_run (&s, 2.0);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), >=, 1);

	/* blow the whole beam to dust */
	blast = lrg_damage_event_new_explosion (centre, 6.0, 1.0e9);
	lrg_destruction_world_apply_damage (s.world, blast, NULL);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (wood, LRG_DESTRUCTION_CHUNK_ATTACHED), ==, 0);
	scene_run (&s, 0.6);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), ==, 0);
	g_assert_cmpuint (s.burned_out, >=, 1);
	scene_clear (&s);
}

/* ==========================================================================
 * Heat from the world's events
 * ========================================================================== */

static void
test_explosion_ignites_wood (void)
{
	Scene                     on;
	Scene                     off;
	g_autoptr(LrgDamageEvent) blast = NULL;
	g_autoptr(LrgDamageEvent) flame = NULL;
	/* 2 m off the beam's end: the blast damages the first chunk without
	 * destroying it (4.9 kJ of its 6.4 kJ) */
	const gdouble             beside[3] = { -2.0, 0.25, 0.25 };
	const gdouble             on_beam[3] = { 3.75, 0.25, 0.25 };

	blast = lrg_damage_event_new_explosion (beside, 3.0, 4.0e4);
	g_assert_nonnull (blast);

	scene_init (&on);
	g_object_set (on.fire, "explosion-heat", 0.05, NULL);
	add (on.world, beam ("beam", "wood", 0.0f, 4.0f, 8));
	lrg_destruction_world_queue_damage (on.world, blast, NULL);
	scene_step (&on);
	/* the event was applied in the world's step: the grid is hot now */
	g_assert_cmpfloat (temperature_at (&on, 0.25), >, WOOD_IGNITION);
	scene_step (&on);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (on.fire), >=, 1);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (
	                      LRG_DESTRUCTIBLE_MESH (lrg_destruction_world_lookup (on.world, "beam")),
	                      LRG_DESTRUCTION_CHUNK_ATTACHED), ==, 8);

	/* a foreign thermal event (a flamethrower tick) lights the far end */
	flame = lrg_damage_event_new (LRG_DAMAGE_KIND_EXPLOSION, LRG_DAMAGE_TYPE_THERMAL);
	memcpy (flame->position, on_beam, sizeof (on_beam));
	memset (flame->direction, 0, sizeof (flame->direction));
	flame->radius = 0.6;
	flame->energy = 1500.0;
	g_assert_cmpfloat (temperature_at (&on, 3.75), <, WOOD_IGNITION);
	g_assert_cmpuint (lrg_destruction_world_apply_damage (on.world, flame, NULL), >=, 1);
	g_assert_cmpfloat (temperature_at (&on, 3.75), >, WOOD_IGNITION);
	scene_clear (&on);

	/* both sources switched off: the same events heat nothing */
	scene_init (&off);
	g_object_set (off.fire, "explosion-heat", 0.05, "heat-from-explosions", FALSE,
	              "heat-from-thermal", FALSE, NULL);
	add (off.world, beam ("beam", "wood", 0.0f, 4.0f, 8));
	lrg_destruction_world_queue_damage (off.world, blast, NULL);
	scene_step (&off);
	lrg_destruction_world_apply_damage (off.world, flame, NULL);
	scene_run (&off, 1.0);
	g_assert_cmpuint (lrg_fire_system_get_cell_count (off.fire), ==, 0);
	g_assert_cmpuint (off.ignited, ==, 0);
	scene_clear (&off);
}

/* ==========================================================================
 * A game's own fuel
 * ========================================================================== */

static guint fuel_calls;

/* a strip of virtual "hay" along x on the ground: cells 0 <= x < 3,
 * y and z in the first cell */
static gboolean
hay_strip (LrgFireSystem  *fire,
           const gdouble  *min,
           const gdouble  *max,
           const gchar   **material,
           gdouble        *fraction,
           const gchar   **owner_id,
           gpointer        user_data)
{
	fuel_calls++;
	g_assert_cmpfloat (max[0] - min[0], ==, 0.5);
	*material = NULL;
	*fraction = 0.0;
	*owner_id = NULL;
	if (min[0] >= 0.0 && max[0] <= 3.0 && min[1] == 0.0 && min[2] == 0.0)
	{
		*material = "hay";
		*fraction = 0.5;
		*owner_id = "haystack";
	}
	return TRUE;
}

static guint destroyed_data;

static void
count_destroy (gpointer data)
{
	destroyed_data++;
}

/* The fuel function answers for matter that is no destructible; the
 * fire's own damage events come back from the world as thermal events
 * and must not heat the grid (or every fire would feed itself). */
static void
test_fuel_func_and_own_events (void)
{
	Scene                     fed;
	Scene                     plain;
	g_autoptr(LrgFireProfile) hay = lrg_fire_profile_new_preset ("wood");
	gdouble                   t;

	hay->burn_rate = 0.2;
	destroyed_data = 0;
	fuel_calls = 0;

	scene_init (&fed);
	scene_init (&plain);
	/* identical but for listening to thermal events */
	g_object_set (plain.fire, "heat-from-thermal", FALSE, NULL);
	g_assert_true (lrg_fire_system_set_profile (fed.fire, "hay", hay, NULL));
	g_assert_true (lrg_fire_system_set_profile (plain.fire, "hay", hay, NULL));
	lrg_fire_system_set_fuel_func (fed.fire, hay_strip, &fed, count_destroy);
	lrg_fire_system_set_fuel_func (plain.fire, hay_strip, &plain, count_destroy);

	torch (&fed, 0.25);
	torch (&plain, 0.25);
	g_assert_cmpuint (fuel_calls, >=, 2);
	for (t = 0.0; t < 20.0; t += STEP)
	{
		scene_step (&fed);
		scene_step (&plain);
		/* bit for bit the same temperatures in both */
		g_assert_cmpfloat (temperature_at (&fed, 0.25), ==, temperature_at (&plain, 0.25));
		g_assert_cmpfloat (temperature_at (&fed, 1.75), ==, temperature_at (&plain, 1.75));
	}
	g_assert_cmpuint (fed.ignited, >=, 6);
	g_assert_cmpuint (fed.ignited, ==, plain.ignited);
	g_assert_nonnull (strstr (fed.ids->str, "haystack;"));
	/* events were queued and applied although nothing is registered */
	g_assert_cmpuint (lrg_destruction_world_get_tick (fed.world), >, 0);

	/* replacing the function frees the old data; so does the last unref */
	lrg_fire_system_set_fuel_func (fed.fire, NULL, NULL, NULL);
	g_assert_cmpuint (destroyed_data, ==, 1);
	scene_clear (&fed);
	scene_clear (&plain);
	g_assert_cmpuint (destroyed_data, ==, 2);
}

/* ==========================================================================
 * Budget
 * ========================================================================== */

/* With a budget of a few cells a step the fire still reaches the end
 * of the beam, burns everything and ends: every cell gets its turn and
 * is advanced by the time it waited. */
static void
test_budget_fairness (void)
{
	Scene   free_run;
	Scene   tight;
	gdouble t_free = 0.0;
	gdouble t_tight = 0.0;
	guint   most = 0;

	scene_init (&free_run);
	scene_init (&tight);
	g_object_set (free_run.fire, "damage-fraction", 0.0, NULL);
	g_object_set (tight.fire, "damage-fraction", 0.0, NULL);
	add (free_run.world, beam ("beam", "wood", 0.0f, 4.0f, 8));
	add (tight.world, beam ("beam", "wood", 0.0f, 4.0f, 8));
	lrg_fire_system_set_budget (tight.fire, 7);

	torch (&free_run, 0.25);
	torch (&tight, 0.25);
	scene_step (&free_run);
	scene_step (&tight);
	for (; t_free < 900.0 && lrg_fire_system_get_cell_count (free_run.fire) > 0; t_free += STEP)
		scene_step (&free_run);
	for (; t_tight < 900.0 && lrg_fire_system_get_cell_count (tight.fire) > 0; t_tight += STEP)
	{
		scene_step (&tight);
		most = MAX (most, lrg_fire_system_get_cell_count (tight.fire));
	}
	g_test_message ("burnt out after %.0f s without a budget, %.0f s with 7 of up to %u cells a step",
	                t_free, t_tight, most);
	/* the budget really was a fraction of the cells */
	g_assert_cmpuint (most, >, 3 * 7);
	g_assert_cmpuint (lrg_fire_system_get_cell_count (tight.fire), ==, 0);
	g_assert_cmpuint (lrg_fire_system_get_burnt_count (tight.fire), ==, 8);
	g_assert_cmpuint (lrg_fire_system_get_burnt_count (free_run.fire), ==, 8);
	g_assert_cmpuint (tight.burned_out, ==, 8);
	/* coarser steps, the same fire: within half of the unbudgeted time */
	g_assert_cmpfloat (t_tight, >, 0.5 * t_free);
	g_assert_cmpfloat (t_tight, <, 2.0 * t_free);
	scene_clear (&free_run);
	scene_clear (&tight);
}

/* ==========================================================================
 * Determinism and state
 * ========================================================================== */

/* house:
 * The scene of the state tests: a wooden beam, a stone block and a
 * second beam above the first (so the fire climbs), wind and a budget. */
static void
house_scene (Scene *s)
{
	const gdouble wind[3] = { 1.5, 0.0, 0.5 };
	g_autoptr(LrgFireProfile) fast = lrg_fire_profile_new_preset ("wood");
	LrgDestructibleMesh *upper;

	scene_init (s);
	add (s->world, beam ("lower", "wood", 0.0f, 4.0f, 8));
	add (s->world, beam ("stone", "stone", 4.0f, 5.0f, 2));
	upper = beam_at ("upper", "wood", 0.0f, 4.0f, 0.75f, 8);
	/* the upper beam lies on the lower one, in the cell row above;
	 * anchored everywhere so it stays when the lower one burns away */
	{
		const gdouble lo[3] = { -1.0, -1.0, -1.0 };
		const gdouble hi[3] = { 9.0, 9.0, 9.0 };

		lrg_destructible_mesh_add_anchor_box (upper, lo, hi);
	}
	add (s->world, upper);
	fast->burn_rate = 0.1;
	lrg_fire_system_set_profile (s->fire, "wood", fast, NULL);
	lrg_fire_system_set_wind (s->fire, wind);
	lrg_fire_system_set_budget (s->fire, 40);
	g_object_set (s->fire, "instigator", G_GUINT64_CONSTANT (9), NULL);
}

static guint64
scene_checksum (Scene *s)
{
	return lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (s->fire)) ^
	       (lrg_destruction_world_checksum (s->world) * G_GUINT64_CONSTANT (31));
}

static void
test_determinism (void)
{
	Scene a;
	Scene b;
	guint i;

	house_scene (&a);
	house_scene (&b);
	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (a.fire)), ==, "fire-system");
	g_assert_cmpuint (scene_checksum (&a), ==, scene_checksum (&b));
	for (i = 0; i < 600; i++)
	{
		if (i == 0)
		{
			torch (&a, 0.25);
			torch (&b, 0.25);
		}
		if (i == 200)
		{
			const gdouble p[3] = { 1.0, 0.25, 0.25 };

			g_assert_cmpuint (lrg_fire_system_extinguish (a.fire, p, 0.6, 400.0), ==,
			                  lrg_fire_system_extinguish (b.fire, p, 0.6, 400.0));
		}
		scene_step (&a);
		scene_step (&b);
		g_assert_cmpuint (scene_checksum (&a), ==, scene_checksum (&b));
	}
	/* something did happen: the fire also climbed into the beam above */
	g_assert_cmpuint (a.ignited, >=, 4);
	g_assert_nonnull (strstr (a.ids->str, "lower;"));
	g_assert_nonnull (strstr (a.ids->str, "upper;"));
	g_assert_cmpuint (a.ignited, ==, b.ignited);
	g_assert_cmpstr (a.ids->str, ==, b.ids->str);
	scene_clear (&a);
	scene_clear (&b);
}

/* A run that saves mid-fire, runs on, and is rolled back to the save
 * continues exactly like a run that never loaded; and a fresh fire
 * system that loads the state equals the one that saved it. */
static void
test_state_round_trip (void)
{
	Scene                     reference;
	Scene                     rolled;
	Scene                     fresh;
	g_autoptr(LrgStateBuffer) fire_state = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) world_state = lrg_state_buffer_new ();
	g_autoptr(GArray)         sums = g_array_new (FALSE, FALSE, sizeof (guint64));
	g_autoptr(GError)         error = NULL;
	guint64                   at_save;
	guint                     i;

	house_scene (&reference);
	house_scene (&rolled);
	torch (&reference, 0.25);
	torch (&rolled, 0.25);

	/* the reference: 160 steps, then 240 more, remembering each checksum */
	for (i = 0; i < 400; i++)
	{
		guint64 sum;

		scene_step (&reference);
		sum = scene_checksum (&reference);
		g_array_append_val (sums, sum);
	}

	/* the other run: save at step 160 (mid-fire: burning cells, a
	 * running damage timer, a budget cursor) */
	for (i = 0; i < 160; i++)
		scene_step (&rolled);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (rolled.fire), >=, 1);
	at_save = scene_checksum (&rolled);
	g_assert_cmpuint (at_save, ==, g_array_index (sums, guint64, 159));
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (rolled.fire), fire_state);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (rolled.world), world_state);

	/* run on, then change everything the state holds */
	for (i = 0; i < 90; i++)
		scene_step (&rolled);
	{
		const gdouble p[3] = { 2.0, 0.25, 0.25 };
		const gdouble gale[3] = { -9.0, 0.0, 0.0 };

		lrg_fire_system_extinguish (rolled.fire, p, 20.0, 5000.0);
		lrg_fire_system_set_wind (rolled.fire, gale);
		lrg_fire_system_set_budget (rolled.fire, 3);
		lrg_fire_system_set_ambient_temperature (rolled.fire, 250.0);
		lrg_fire_system_set_profile (rolled.fire, "wood", NULL, NULL);
		{
			g_autoptr(LrgFireProfile) odd = lrg_fire_profile_new_preset ("wood");

			lrg_fire_system_set_profile (rolled.fire, "stone", odd, NULL);
		}
	}
	g_assert_cmpuint (scene_checksum (&rolled), !=, at_save);

	/* roll back: the world first, then the fire */
	lrg_state_buffer_rewind (world_state);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (rolled.world), world_state, &error));
	g_assert_no_error (error);
	lrg_state_buffer_rewind (fire_state);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (rolled.fire), fire_state, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_state_buffer_get_remaining (fire_state), ==, 0);
	g_assert_cmpuint (scene_checksum (&rolled), ==, at_save);

	/* and it continues like the run that never loaded */
	for (i = 160; i < 400; i++)
	{
		scene_step (&rolled);
		g_assert_cmpuint (scene_checksum (&rolled), ==, g_array_index (sums, guint64, i));
	}
	g_assert_cmpstr (lrg_destructible_get_destructible_id (lrg_destruction_world_get_nth (rolled.world, 0)),
	                 ==, "lower");

	/* a fresh system (defaults, no profiles) takes the whole state */
	scene_init (&fresh);
	lrg_state_buffer_rewind (fire_state);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (fresh.fire), fire_state, &error));
	g_assert_no_error (error);
	{
		g_autoptr(LrgStateBuffer) again = lrg_state_buffer_new ();
		gsize                     size_a;
		gsize                     size_b;
		const guint8             *a;
		const guint8             *b;
		LrgFireProfile            got;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (fresh.fire), again);
		a = lrg_state_buffer_get_data (fire_state, &size_a);
		b = lrg_state_buffer_get_data (again, &size_b);
		g_assert_cmpmem (a, size_a, b, size_b);
		g_assert_cmpuint (lrg_fire_system_get_budget (fresh.fire), ==, 40);
		g_assert_true (lrg_fire_system_get_profile (fresh.fire, "wood", &got));
		g_assert_cmpfloat (got.burn_rate, ==, 0.1);
	}

	scene_clear (&reference);
	scene_clear (&rolled);
	scene_clear (&fresh);
}

/* Truncated, foreign and tampered states are refused and change
 * nothing. */
static void
test_state_refused (void)
{
	Scene                     s;
	g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) world_state = lrg_state_buffer_new ();
	const guint8             *data;
	gsize                     size;
	guint64                   before;
	gsize                     cut;
	guint                     i;

	house_scene (&s);
	torch (&s, 0.25);
	for (i = 0; i < 120; i++)
		scene_step (&s);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (s.fire), state);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (s.world), world_state);
	data = lrg_state_buffer_get_data (state, &size);
	g_assert_cmpuint (size, >, 500);
	/* move on so that a load that wrongly succeeded would show */
	for (i = 0; i < 30; i++)
		scene_step (&s);
	before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (s.fire));

	/* every truncation (each of the first 300 lengths, then steps) */
	for (cut = 0; cut < size; cut += cut < 300 ? 1 : 13)
	{
		g_autoptr(LrgStateBuffer) part = lrg_state_buffer_new_from_data (data, cut);
		g_autoptr(GError)         error = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s.fire), part, &error));
		g_assert_nonnull (error);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (s.fire)), ==, before);
	}

	/* another object's state */
	{
		g_autoptr(GError) error = NULL;

		lrg_state_buffer_rewind (world_state);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s.fire), world_state, &error));
		g_assert_nonnull (error);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (s.fire)), ==, before);
	}

	/* tampering: each byte in turn set to 0xff either still loads into
	 * a consistent state or is refused without change; never a crash */
	{
		g_autofree guint8 *copy = g_memdup2 (data, size);
		guint              refused = 0;
		gsize              at;

		for (at = 0; at < size; at += 7)
		{
			g_autoptr(LrgStateBuffer) bad = NULL;
			g_autoptr(GError)         error = NULL;
			guint8                    keep = copy[at];

			copy[at] = 0xff;
			bad = lrg_state_buffer_new_from_data (copy, size);
			copy[at] = keep;
			if (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s.fire), bad, &error))
			{
				/* accepted: put the real state back for the next round */
				g_autoptr(LrgStateBuffer) good = lrg_state_buffer_new_from_data (data, size);

				g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s.fire), good, NULL));
				before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (s.fire));
				continue;
			}
			refused++;
			g_assert_nonnull (error);
			g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (s.fire)), ==, before);
		}
		g_test_message ("%u of %u tampered states refused", refused, (guint) (size / 7 + 1));
		g_assert_cmpuint (refused, >, 10);
	}
	/* still a working system */
	scene_run (&s, 1.0);
	scene_clear (&s);
}

/* ==========================================================================
 * Drawing API without a window, lights
 * ========================================================================== */

static void
test_hottest_and_headless_draw (void)
{
	Scene            s;
	gdouble          positions[3 * 4];
	gdouble          temperatures[4];
	const GrlVector3 camera = { 0.0f, 2.0f, 8.0f };
	guint            n;
	guint            i;

	scene_init (&s);
	g_object_set (s.fire, "damage-fraction", 0.0, NULL);
	add (s.world, beam ("beam", "wood", 0.0f, 4.0f, 8));
	g_assert_cmpuint (lrg_fire_system_get_hottest (s.fire, 4, positions, temperatures), ==, 0);
	torch (&s, 0.25);
	scene_run (&s, 12.0);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (s.fire), >=, 3);

	n = lrg_fire_system_get_hottest (s.fire, 4, positions, temperatures);
	g_assert_cmpuint (n, >=, 3);
	g_assert_cmpuint (n, <=, 4);
	for (i = 0; i < n; i++)
	{
		g_assert_cmpfloat (temperatures[i], >=, WOOD_IGNITION * 0.5);
		if (i > 0)
			g_assert_cmpfloat (temperatures[i], <=, temperatures[i - 1]);
		/* the reported position is that cell */
		g_assert_cmpfloat (lrg_fire_system_sample_temperature (s.fire, positions + 3 * i), ==, temperatures[i]);
	}
	/* fewer wanted, the same leaders; nothing wanted, nothing written */
	{
		gdouble one;

		g_assert_cmpuint (lrg_fire_system_get_hottest (s.fire, 1, NULL, &one), ==, 1);
		g_assert_cmpfloat (one, ==, temperatures[0]);
		g_assert_cmpuint (lrg_fire_system_get_hottest (s.fire, 0, NULL, NULL), ==, 0);
	}

	/* without a window drawing is a no-op and never touches the state */
	{
		guint64 before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (s.fire));

		lrg_fire_system_set_time (s.fire, 12.5);
		lrg_fire_system_draw (s.fire, &camera);
		lrg_fire_system_draw (s.fire, NULL);
		lrg_fire_system_release_gpu (s.fire);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (s.fire)), ==, before);
	}

	/* a new cell size is a new grid */
	g_object_set (s.fire, "cell-size", 0.25, NULL);
	g_assert_cmpuint (lrg_fire_system_get_cell_count (s.fire), ==, 0);
	scene_clear (&s);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/fire/profile/presets", test_profile_presets);
	g_test_add_func ("/fire/profile/validate", test_profile_validate);
	g_test_add_func ("/fire/profile/round-trip", test_profile_round_trip);
	g_test_add_func ("/fire/system/settings", test_settings);
	g_test_add_func ("/fire/system/ignite-wood-not-concrete", test_ignite_wood_not_concrete);
	g_test_add_func ("/fire/system/spread-along-beam", test_spread_along_beam);
	g_test_add_func ("/fire/system/stone-gap", test_stone_gap_stops_fire);
	g_test_add_func ("/fire/system/voxel-fuel", test_voxel_fuel_follows_matter);
	g_test_add_func ("/fire/system/wind", test_wind_bias);
	g_test_add_func ("/fire/system/extinguish", test_extinguish);
	g_test_add_func ("/fire/system/fuel-exhaustion", test_fuel_exhaustion);
	g_test_add_func ("/fire/system/damage", test_damage_reaches_destructibles);
	g_test_add_func ("/fire/system/matter-gone", test_matter_gone_ends_burning);
	g_test_add_func ("/fire/system/explosion-ignites", test_explosion_ignites_wood);
	g_test_add_func ("/fire/system/fuel-func", test_fuel_func_and_own_events);
	g_test_add_func ("/fire/system/budget", test_budget_fairness);
	g_test_add_func ("/fire/system/determinism", test_determinism);
	g_test_add_func ("/fire/system/state-round-trip", test_state_round_trip);
	g_test_add_func ("/fire/system/state-refused", test_state_refused);
	g_test_add_func ("/fire/system/hottest-headless-draw", test_hottest_and_headless_draw);

	return g_test_run ();
}
