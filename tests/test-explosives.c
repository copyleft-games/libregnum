/* test-explosives.c - casings, grenades, smoke and wells
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "lrg-physics-check.h"

#define DT (1.0f / 60.0f)

static LrgWorld3D *
load (const gchar *switches,
      const gchar *nodes)
{
	g_autofree gchar   *dir = g_dir_make_tmp ("boom-XXXXXX", NULL);
	g_autofree gchar   *path = g_build_filename (dir, "field.rlevel", NULL);
	g_autofree gchar   *text = g_strconcat ("type: level\nname: field\ndefault_view: 3d\n", switches, "nodes:\n"
	                                        "  - name: Air\n    components:\n      - {type: air-flow3d, props: {wind-speed: 0}}\n"
	                                        "  - name: Floor\n    transform: {location: [0, -0.25, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 60, size_y: 0.5, size_z: 60}}\n    physics: {body: static, shapes: [{kind: box, half_extents: [30, 0.25, 30]}]}\n",
	                                        nodes, NULL);
	g_autoptr(LrgLevel) level = NULL;
	g_autoptr(GError)   error = NULL;
	LrgWorld3D         *world = lrg_world3d_new ();

	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, DT);
}

static gpointer
part (LrgWorld3D  *world,
      const gchar *name,
      GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return lrg_entity3d_get_component (entity, type);
}

/* ==========================================================================
 * Casings
 * ========================================================================== */

static void
test_casing (void)
{
	LrgCasing    casing;
	LrgFragment  a[300], b[300];
	gdouble      mass = 0.0, way[3] = { 0.0, 0.0, 0.0 };
	guint        n, all, i, k;

	g_assert_false (lrg_casing_init (&casing, "a teapot"));
	g_assert_cmpfloat (casing.mass, ==, 0.0);
	g_assert_true (lrg_casing_init (&casing, NULL));
	g_assert_cmpfloat (lrg_casing_get_speed (&casing, "tnt", 1.0), ==, 0.0);
	g_assert_cmpuint (lrg_casing_break (&casing, "tnt", 1.0, 1, a, 300, &all), ==, 0);
	g_assert_cmpuint (all, ==, 0);

	/* Gurney, worked out by hand: a ball that weighs as much as what is in it */
	casing.mass = 1.0;
	physics_check ("explosives", "pieces of a ball that weighs as much as the TNT in it", "Gurney 1943 with 2440 m/s (Cooper 1996), by hand", "m/s", 2440.0 / sqrt (1.6), lrg_casing_get_speed (&casing, "tnt", 1.0), 1.0);
	casing.shape = LRG_CASING_SHAPE_TUBE;
	physics_check ("explosives", "of a tube twice as heavy as the composition B in it", "Gurney 1943 with 2770 m/s (Cooper 1996), by hand", "m/s", 2770.0 / sqrt (2.5), lrg_casing_get_speed (&casing, "comp-b", 0.5), 1.0);
	/* more to push is slower */
	casing.mass = 4.0;
	g_assert_cmpfloat (lrg_casing_get_speed (&casing, "tnt", 1.0), <, 2440.0 / sqrt (1.5));
	g_assert_cmpfloat (lrg_casing_get_speed (&casing, "tnt", NAN), ==, 0.0);

	g_assert_true (lrg_casing_init (&casing, "hand-grenade"));
	n = lrg_casing_break (&casing, "comp-b", 0.18, 5, a, 300, &all);
	g_assert_cmpuint (n, ==, 300);
	g_test_message ("%u pieces at %.0f m/s, the heaviest %.2f g", all, a[0].speed, 1e3 * a[0].mass);
	/* such grenades throw a thousand and more, and the fastest leave with 1500 to 2000 m/s */
	g_assert_cmpuint (all, >, 800);
	g_assert_cmpfloat (a[0].speed, >, 1400.0);
	g_assert_cmpfloat (a[0].speed, <, 2600.0);
	for (i = 0; i < n; i++)
	{
		g_assert_cmpfloat_with_epsilon (a[i].way[0] * a[i].way[0] + a[i].way[1] * a[i].way[1] + a[i].way[2] * a[i].way[2], 1.0, 1e-9);
		g_assert_cmpfloat (a[i].reach, >, 0.0);
		if (i > 0)
			g_assert_cmpfloat (a[i].mass, <=, a[i - 1u].mass);
		mass += a[i].mass;
		for (k = 0; k < 3; k++)
			way[k] += a[i].way[k] / n;
	}
	g_assert_cmpfloat (mass, <, casing.mass);
	/* the heavy third of them has most of the weight (Mott) */
	g_assert_cmpfloat (mass, >, 0.5 * casing.mass);
	for (k = 0; k < 3; k++)
		g_assert_cmpfloat (fabs (way[k]), <, 0.15);
	/* a gram goes further than a tenth of it */
	g_assert_cmpfloat (a[0].reach, >, a[n - 1u].reach);
	/* the same seed, the same pieces */
	g_assert_cmpuint (lrg_casing_break (&casing, "comp-b", 0.18, 5, b, 300, NULL), ==, n);
	g_assert_cmpint (memcmp (a, b, n * sizeof a[0]), ==, 0);
	(void) lrg_casing_break (&casing, "comp-b", 0.18, 6, b, 300, NULL);
	g_assert_cmpint (memcmp (a, b, n * sizeof a[0]), !=, 0);
	/* all alike, and all of them are the casing */
	casing.even = TRUE;
	casing.piece = 1.0;
	n = lrg_casing_break (&casing, "comp-b", 0.18, 5, a, 300, &all);
	g_assert_cmpuint (all, ==, 210);
	g_assert_cmpuint (n, ==, 210);
	g_assert_cmpfloat_with_epsilon (a[0].mass, a[n - 1u].mass, 1e-12);
	/* a tube throws them sideways */
	g_assert_true (lrg_casing_init (&casing, "shell-105"));
	n = lrg_casing_break (&casing, "tnt", 2.2, 5, a, 300, NULL);
	for (i = 0, k = 0; i < n; i++)
		k += fabs (a[i].way[1]) < 0.3 ? 1u : 0u;
	g_assert_cmpuint (k, >, 8u * n / 10u);
	g_assert_true (g_type_is_a (LRG_TYPE_CASING_SHAPE, G_TYPE_ENUM));
}

/* ==========================================================================
 * Grenades
 * ========================================================================== */

#define GRENADE "  - name: Grenade\n    transform: {location: [0, 1.5, 0]}\n    components:\n" \
                "      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 0.4}}\n      - {type: collider3d, props: {kind: sphere, radius: 0.035}}\n" \
                "      - {type: grenade3d, props: {kind: %s, fuse: 1.0%s}}\n"
#define BOARD   "  - name: Board\n    transform: {location: [4.5, 1, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 0.018, size_y: 2, size_z: 3}}\n" \
                "    physics: {body: static, shapes: [{kind: box, half_extents: [0.009, 1, 1.5]}]}\n    components:\n      - {type: failure-panel3d, props: {made-of: plywood}}\n"

static void
count_up (LrgGrenadeComponent *grenade,
          gpointer             user_data)
{
	(void) grenade;
	(*(guint *) user_data)++;
}

static void
on_struck (LrgFailureComponent  *board,
           const LrgFailureMark *mark,
           gpointer              at,
           gpointer              fly,
           gpointer              user_data)
{
	(void) board;
	(void) mark;
	(void) at;
	(void) fly;
	(*(guint *) user_data)++;
}

/* Its pieces hit a board; with the part off only its blast is there. */
static void
test_fragments (void)
{
	guint i;

	for (i = 0; i < 2u; i++)
	{
		g_autofree gchar     *nodes = g_strdup_printf (GRENADE "%s", "fragmentation", "", BOARD);
		g_autoptr(LrgWorld3D) world = load (i == 0 ? "materials: {breaking: on}\n" : "materials: {breaking: on, fragments: off}\n", nodes);
		LrgGrenadeComponent  *grenade = part (world, "Grenade", LRG_TYPE_GRENADE_COMPONENT);
		const gfloat          velocity[3] = { 1.5f, 2.0f, 0.0f };
		guint                 off = 0, hits = 0;
		gfloat                at[3];

		g_signal_connect (grenade, "goes-off", G_CALLBACK (count_up), &off);
		g_signal_connect (part (world, "Board", LRG_TYPE_FAILURE_COMPONENT), "struck", G_CALLBACK (on_struck), &hits);
		g_assert_true (lrg_grenade_component_throw (grenade, velocity));
		g_assert_false (lrg_grenade_component_arm (grenade));
		run (world, 0.9);
		g_assert_cmpuint (off, ==, 0);
		g_assert_false (lrg_grenade_component_has_gone_off (grenade));
		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "Grenade"), at);
		g_assert_cmpfloat (at[0], >, 1.0f);
		run (world, 0.3);
		g_assert_cmpuint (off, ==, 1);
		g_assert_true (lrg_grenade_component_has_gone_off (grenade));
		g_assert_false (lrg_grenade_component_arm (grenade));
		g_assert_false (lrg_grenade_component_throw (grenade, velocity));
		g_test_message ("%u pieces hit the board", hits);
		if (i == 0)
			g_assert_cmpuint (hits, >, 3);
		else
			/* the blast itself is one blow */
			g_assert_cmpuint (hits, <=, 1);
	}
}

/* The jet of a shaped charge goes through as much steel as was said, and not through more. */
static void
test_jet (void)
{
	LrgLoad jet;
	guint   i;

	g_assert_false (lrg_casing_init_jet (&jet, 0.0));
	g_assert_false (lrg_casing_init_jet (&jet, 5.0));
	g_assert_false (lrg_casing_init_jet (&jet, NAN));
	for (i = 0; i < 3u; i++)
	{
		static const gdouble deep[] = { 0.02, 0.1, 0.5 };
		static const gdouble share[] = { 0.95, 1.05 };
		guint                k;

		g_assert_true (lrg_casing_init_jet (&jet, deep[i]));
		g_test_message ("%.0f mm of steel: %.3f kg", 1e3 * deep[i], jet.mass);
		for (k = 0; k < 2u; k++)
		{
			g_autoptr(LrgFailurePanel) plate = lrg_failure_panel_new (2.0, 2.0, TRUE);
			g_autoptr(GArray)          marks = NULL;

			(void) lrg_failure_panel_add_layer (plate, (LrgSubstanceAskFunc) lrg_substance_ask, lrg_substance_library_get (lrg_substance_library_get_default (), "armour-steel", NULL), share[k] * deep[i], 0.0);
			marks = lrg_failure_panel_strike (plate, &jet);
			g_assert_cmpint (g_array_index (marks, LrgFailureMark, 0).through, ==, k == 0);
		}
	}
	/* in a level: a plate of 5 cm between the charge and a board; without the part, nothing */
	for (i = 0; i < 3u; i++)
	{
		g_autofree gchar     *nodes = g_strdup_printf ("  - name: Charge\n    transform: {location: [0, 1, 0], rotation: [0, -1.5708, 0]}\n    components:\n      - {type: air-charge3d, props: {mass: 0.05, fuse: 0.1, jet: %s}}\n"
		                                               "  - name: Plate\n    transform: {location: [1, 1, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 0.05, size_y: 2, size_z: 2}}\n"
		                                               "    physics: {body: static, shapes: [{kind: box, half_extents: [0.025, 1, 1]}]}\n    components:\n      - {type: failure-panel3d, props: {made-of: armour-steel}}\n%s", i == 1 ? "0.02" : "0.15", BOARD);
		g_autoptr(LrgWorld3D) world = load (i == 2 ? "materials: {breaking: on, fragments: off}\n" : "materials: {breaking: on}\n", nodes);
		LrgFailureSheet      *plate;
		guint                 scars, k, through = 0;

		run (world, 0.5);
		plate = lrg_failure_component_get_sheet (part (world, "Plate", LRG_TYPE_FAILURE_COMPONENT));
		g_assert_nonnull (plate);
		scars = lrg_failure_sheet_get_n_scars (plate);
		for (k = 0; k < scars; k++)
		{
			through += lrg_failure_sheet_get_scar (plate, k, NULL, NULL)->through ? 1u : 0u;
		}
		g_test_message ("jet %u: %u marks, %u through", i, scars, through);
		g_assert_cmpuint (through, ==, i == 0 ? 1 : 0);
	}
}

/* Thermite falls through a plate of 8 mm, and not through one of 40; where nothing breaks it
 * only gets hot. */
static void
test_melting (void)
{
	guint i;

	for (i = 0; i < 3u; i++)
	{
		const gdouble         thick = i == 1 ? 0.04 : 0.008;
		g_autofree gchar     *plate = g_strdup_printf ("  - name: Plate\n    transform: {location: [0, 0.8, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: %g, size_z: 1}}\n"
		                                               "    physics: {body: static, shapes: [{kind: box, half_extents: [0.5, %g, 0.5]}]}\n    components:\n      - {type: failure-panel3d, props: {made-of: mild-steel}}\n", thick, 0.5 * thick);
		g_autofree gchar     *grenade = g_strdup_printf (GRENADE, "thermite", "");
		g_autofree gchar     *nodes = g_strconcat (grenade, plate, NULL);
		g_autoptr(LrgWorld3D) world = load (i == 2 ? "materials: {breaking: off}\n" : "materials: {breaking: on}\n", nodes);
		LrgFailureSheet      *sheet;
		gfloat                at[3];
		guint                 through = 0, k;

		run (world, 0.5);
		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "Grenade"), at);
		g_assert_cmpfloat (at[1], >, 0.75f);
		g_assert_true (lrg_grenade_component_arm (part (world, "Grenade", LRG_TYPE_GRENADE_COMPONENT)));
		run (world, 40.0);
		sheet = lrg_failure_component_get_sheet (part (world, "Plate", LRG_TYPE_FAILURE_COMPONENT));
		for (k = 0; sheet != NULL && k < lrg_failure_sheet_get_n_scars (sheet); k++)
		{
			const LrgFailureMark *mark = lrg_failure_sheet_get_scar (sheet, k, NULL, NULL);

			g_test_message ("%.0f mm: a hole of %.0f mm", 1e3 * thick, 2e3 * mark->radius);
			through += mark->through ? 1u : 0u;
		}
		g_assert_cmpuint (through, ==, i == 0 ? 1 : 0);
	}
}

static void
test_kinds (void)
{
	gdouble blind[3], deaf[3];

	/* thermite melts some millimetres, and lights what it lies on */
	{
		g_autofree gchar     *nodes = g_strdup_printf (GRENADE, "thermite", "");
		g_autoptr(LrgWorld3D) world = load ("", nodes);
		LrgGrenadeComponent  *grenade = part (world, "Grenade", LRG_TYPE_GRENADE_COMPONENT);

		g_assert_true (lrg_grenade_component_arm (grenade));
		run (world, 11.0);
		g_assert_cmpfloat (lrg_grenade_component_get_melted (grenade), >, 2e-3);
		g_assert_cmpint (lrg_flame_component_get_phase (part (world, "Grenade", LRG_TYPE_FLAME_COMPONENT)), ==, LRG_BURN_PHASE_BURNING);
		run (world, 30.0);
		/* what is said of them: a plate of 12 mm */
		g_test_message ("%.1f mm of steel", 1e3 * lrg_grenade_component_get_melted (grenade));
		g_assert_cmpfloat (lrg_grenade_component_get_melted (grenade), >, 10e-3);
		g_assert_cmpfloat (lrg_grenade_component_get_melted (grenade), <, 20e-3);
		g_assert_cmpint (lrg_flame_component_get_phase (part (world, "Grenade", LRG_TYPE_FLAME_COMPONENT)), !=, LRG_BURN_PHASE_BURNING);
	}
	/* a bottle breaks where it hits, long before its fuse is burnt */
	{
		g_autofree gchar     *nodes = g_strdup_printf (GRENADE, "incendiary", ", impact: true");
		g_autoptr(LrgWorld3D) world = load ("", nodes);
		LrgGrenadeComponent  *grenade = part (world, "Grenade", LRG_TYPE_GRENADE_COMPONENT);
		g_autoptr(GPtrArray)  fires = NULL;
		const gfloat          down[3] = { 0.0f, -4.0f, 0.0f };

		g_object_set (grenade, "fuse", 5.0, NULL);
		g_assert_true (lrg_grenade_component_throw (grenade, down));
		run (world, 0.8);
		g_assert_true (lrg_grenade_component_has_gone_off (grenade));
		fires = lrg_world3d_get_components_of_type (world, LRG_TYPE_FLAME_COMPONENT);
		g_assert_cmpuint (fires->len, ==, 7);
	}
	/* one that smokes ends by itself */
	{
		g_autofree gchar     *nodes = g_strdup_printf (GRENADE, "smoke", ", color: \"#c83030\"");
		g_autoptr(LrgWorld3D) world = load ("", nodes);
		LrgGrenadeComponent  *grenade = part (world, "Grenade", LRG_TYPE_GRENADE_COMPONENT);
		LrgSmokeComponent    *smoke;

		g_object_set (grenade, "armed", TRUE, NULL);
		run (world, 0.5);
		smoke = part (world, "Grenade", LRG_TYPE_SMOKE_COMPONENT);
		g_assert_nonnull (smoke);
		g_assert_cmpfloat (lrg_smoke_component_get_rate (smoke), ==, 0.0);
		run (world, 4.0);
		g_assert_cmpfloat_with_epsilon (lrg_smoke_component_get_rate (smoke), 5.0, 0.01);
		run (world, 60.0);
		g_assert_cmpfloat (lrg_smoke_component_get_rate (smoke), ==, 0.0);
	}
	lrg_grenade_get_flash (2.0, 0.0, &blind[0], &deaf[0]);
	lrg_grenade_get_flash (2.0, G_PI, &blind[1], &deaf[1]);
	lrg_grenade_get_flash (60.0, 0.0, &blind[2], &deaf[2]);
	g_test_message ("2 m: blind for %.1f s, deaf for %.1f; turned away %.1f", blind[0], deaf[0], blind[1]);
	g_assert_cmpfloat (blind[0], >, 3.0);
	g_assert_cmpfloat (blind[0], <=, 8.0);
	g_assert_cmpfloat (blind[1], <, blind[0]);
	/* ears have no lids */
	g_assert_cmpfloat (deaf[1], ==, deaf[0]);
	g_assert_cmpfloat (blind[2], ==, 0.0);
	g_assert_cmpfloat (deaf[2], <, deaf[0]);
	lrg_grenade_get_flash (NAN, NAN, NULL, NULL);
	g_assert_true (g_type_is_a (LRG_TYPE_GRENADE_KIND, G_TYPE_ENUM));
	{
		g_autoptr(LrgGrenadeComponent) alone = lrg_grenade_component_new (LRG_GRENADE_KIND_FLASH);
		const gfloat                   up[3] = { 0.0f, 1.0f, 0.0f };

		g_assert_true (lrg_grenade_component_throw (alone, up));
		g_assert_cmpfloat (lrg_grenade_component_get_melted (alone), ==, 0.0);
	}
}

/* ==========================================================================
 * Smoke
 * ========================================================================== */

static void
on_ended (LrgSmokeComponent *smoke,
          gpointer           user_data)
{
	(void) smoke;
	(*(guint *) user_data)++;
}

static void
test_smoke (void)
{
	g_autoptr(LrgWorld3D)        world = load ("", "  - name: Tin\n    components:\n      - {type: smoke3d, props: {rate: 6, lasts: 3, color: \"#40a050\"}}\n");
	LrgSmokeComponent           *smoke = part (world, "Tin", LRG_TYPE_SMOKE_COMPONENT);
	g_autoptr(LrgSmokeComponent) other = lrg_smoke_component_new (NAN, 5.0);
	guint                        ended = 0;
	g_autofree gchar            *color = NULL;

	g_assert_cmpfloat (lrg_smoke_component_get_rate (other), ==, 0.0);
	g_object_get (smoke, "color", &color, NULL);
	g_assert_cmpstr (color, ==, "#40a050");
	g_test_expect_message ("Libregnum-Explosive", G_LOG_LEVEL_WARNING, "*no colour*");
	g_object_set (smoke, "color", "mauve", NULL);
	g_test_assert_expected_messages ();
	g_signal_connect (smoke, "ended", G_CALLBACK (on_ended), &ended);
	/* it takes a moment to come */
	g_assert_cmpfloat (lrg_smoke_component_get_rate (smoke), <, 2.0);
	run (world, 2.0);
	g_assert_cmpfloat_with_epsilon (lrg_smoke_component_get_rate (smoke), 6.0, 1e-6);
	run (world, 1.1);
	g_assert_cmpuint (ended, ==, 1);
	g_assert_cmpfloat (lrg_smoke_component_get_rate (smoke), ==, 0.0);
	lrg_smoke_component_start (smoke);
	g_assert_cmpfloat (lrg_smoke_component_get_rate (smoke), >, 0.0);
	lrg_smoke_component_stop (smoke);
	lrg_smoke_component_stop (smoke);
	g_assert_cmpfloat (lrg_smoke_component_get_rate (smoke), ==, 0.0);
}

/* ==========================================================================
 * Wells
 * ========================================================================== */

static void
test_blowout (void)
{
	LrgBlowoutSpec  spec;
	LrgBlowoutState state;
	LrgBlowoutJet   jet, more;
	guint           i;

	lrg_blowout_spec_init (&spec);
	lrg_blowout_state_init (&state);
	lrg_blowout_get_jet (&spec, &state, &jet);
	g_test_message ("%.1f kg/s at %.0f m/s, %.0f m high; %.0f MW, %.0f m of flames", jet.oil + jet.gas, jet.speed, jet.height, 1e-6 * jet.watts, jet.flame);
	/* 5000 barrels a day; oil and gas that go together through 254 cm2 */
	g_assert_cmpfloat_with_epsilon (jet.oil, 7.9, 0.1);
	g_assert_cmpfloat_with_epsilon (jet.speed, 0.0092 * 101.0 / (0.25 * G_PI * 0.18 * 0.18), 0.5);
	g_assert_false (jet.choked);
	physics_check ("explosives", "flames of a well of 5000 barrels a day", "Heskestad 1983 for a narrow source, by hand", "m", 0.235 * pow (1e-3 * jet.watts, 0.4), jet.flame, 2.0);
	/* and what is told of such wells: flames of 30 to 60 m */
	g_assert_cmpfloat (jet.flame, >, 25.0);
	g_assert_cmpfloat (jet.flame, <, 60.0);
	g_assert_cmpfloat (jet.lift, <, jet.flame);
	g_assert_cmpfloat (jet.mist, >, 0.0);
	g_assert_cmpfloat (jet.mist, <, 1.0);
	/* more gas is faster, finer and higher; far more is as fast as sound in it */
	spec.gas = 300.0;
	lrg_blowout_get_jet (&spec, &state, &more);
	g_assert_cmpfloat (more.speed, >, jet.speed);
	g_assert_cmpfloat (more.drop, <, jet.drop);
	g_assert_cmpfloat (more.height, >, jet.height);
	spec.rate = 0.1;
	lrg_blowout_get_jet (&spec, &state, &more);
	g_assert_true (more.choked);
	g_assert_cmpfloat (more.speed, <, 420.0);
	/* a store gives out */
	lrg_blowout_spec_init (&spec);
	spec.store = 1.0;
	state.lit = TRUE;
	for (i = 0; i < 1200; i++)
		(void) lrg_blowout_step (&state, &spec, 1.0);
	lrg_blowout_get_jet (&spec, &state, &more);
	g_assert_cmpfloat (state.out, >, 0.95);
	g_assert_cmpfloat (state.out, <=, 1.0);
	g_assert_cmpfloat (more.oil, <, 0.05 * jet.oil);

	/* steel gets hot in minutes, lights what was blown out, and does not once water cooled it */
	lrg_blowout_spec_init (&spec);
	lrg_blowout_state_init (&state);
	state.lit = TRUE;
	for (i = 0; i < 600; i++)
		g_assert_false (lrg_blowout_step (&state, &spec, 1.0));
	g_assert_cmpfloat (state.kelvin, >, 1000.0);
	g_assert_cmpfloat (state.kelvin, <, 1400.0);
	state.lit = FALSE;
	state.dead = 0.0;
	for (i = 0; i < 10 && !lrg_blowout_step (&state, &spec, 1.0); i++)
		;
	g_assert_cmpuint (i, <, 10);
	g_assert_true (state.lit);
	state.water = 15.0;
	for (i = 0; i < 120; i++)
		(void) lrg_blowout_step (&state, &spec, 1.0);
	g_assert_cmpfloat (state.kelvin, <, 500.0);
	state.lit = FALSE;
	state.dead = 0.0;
	for (i = 0; i < 300; i++)
		g_assert_false (lrg_blowout_step (&state, &spec, 1.0));
	g_assert_false (lrg_blowout_step (&state, &spec, NAN));
	/* a well without oil */
	spec.rate = 0.0;
	lrg_blowout_get_jet (&spec, &state, &more);
	g_assert_cmpfloat (more.watts, ==, 0.0);
}

#define WELL "  - name: Well\n    transform: {location: [0, 1, 0]}\n    components:\n      - {type: blowout3d, props: {barrels: 5000%s}}\n" \
             "  - name: Charge\n    transform: {location: [3, 0.3, 0]}\n    components:\n      - {type: air-charge3d, props: {mass: %s, fuse: 1.0, on-ground: true, walls: 0}}\n"

static void
on_caught (LrgBlowoutComponent *well,
           gboolean             again,
           gpointer             user_data)
{
	(void) well;
	((guint *) user_data)[again ? 1 : 0]++;
}

static void
on_well_out (LrgBlowoutComponent *well,
             gpointer             user_data)
{
	(void) well;
	(*(guint *) user_data)++;
}

static void
test_well (void)
{
	guint i;

	/* too little; enough; enough, but the steel is hot */
	for (i = 0; i < 3u; i++)
	{
		g_autofree gchar     *nodes = g_strdup_printf (WELL, "", i == 0 ? "5" : "120");
		g_autoptr(LrgWorld3D) world = load ("", nodes);
		LrgBlowoutComponent  *well = part (world, "Well", LRG_TYPE_BLOWOUT_COMPONENT);
		LrgBlowoutState       state;
		LrgBlowoutSpec        spec;
		guint                 caught[2] = { 0, 0 }, out = 0;

		g_signal_connect (well, "caught", G_CALLBACK (on_caught), caught);
		g_signal_connect (well, "went-out", G_CALLBACK (on_well_out), &out);
		lrg_blowout_component_get_spec (well, &spec);
		g_assert_cmpfloat_with_epsilon (spec.rate, 5000.0 * 0.158987 / 86400.0, 1e-9);
		g_assert_false (lrg_blowout_component_put_out (well));
		g_assert_true (lrg_blowout_component_light (well));
		g_assert_false (lrg_blowout_component_light (well));
		lrg_blowout_component_get_state (well, &state);
		if (i == 2)
			state.kelvin = 1100.0;
		lrg_blowout_component_set_state (well, &state);
		run (world, 1.5);
		lrg_blowout_component_get_state (well, &state);
		g_assert_true (state.lit == (i == 0));
		g_assert_cmpuint (out, ==, i == 0 ? 0u : 1u);
		run (world, 4.0);
		lrg_blowout_component_get_state (well, &state);
		g_assert_true (state.lit == (i != 1));
		g_assert_cmpuint (caught[0], ==, 1);
		g_assert_cmpuint (caught[1], ==, i == 2 ? 1u : 0u);
		g_assert_cmpfloat (state.out, >, 0.04);
		/* water, and nonsense */
		lrg_blowout_component_cool (well, 20.0);
		run (world, 0.1);
		lrg_blowout_component_get_state (well, &state);
		g_assert_cmpfloat (state.water, ==, 20.0);
		state.kelvin = NAN;
		lrg_blowout_component_set_state (well, &state);
		lrg_blowout_component_get_state (well, &state);
		g_assert_false (isnan (state.kelvin));
	}
	{
		g_autoptr(LrgBlowoutComponent) dry = lrg_blowout_component_new (-3.0);

		g_assert_false (lrg_blowout_component_light (dry));
	}
}

/* The water of a hose cools its steel; beside it, it does not. */
static void
test_hose (void)
{
	guint i;

	for (i = 0; i < 2u; i++)
	{
		g_autofree gchar     *nodes = g_strdup_printf ("  - name: Well\n    transform: {location: [0, 1.4, 0]}\n    components:\n      - {type: blowout3d, props: {lit: true}}\n"
		                                               "  - name: Hose\n    transform: {location: [%s, 1, 8]}\n    components:\n      - {type: sprayer3d, props: {preset: hose, rate: 15, left: -1, speed: 40, spread: 1, on: true}}\n", i == 0 ? "0" : "5");
		g_autoptr(LrgWorld3D) world = load ("", nodes);
		LrgBlowoutComponent  *well = part (world, "Well", LRG_TYPE_BLOWOUT_COMPONENT);
		LrgBlowoutState       state;

		lrg_blowout_component_get_state (well, &state);
		state.kelvin = 1000.0;
		lrg_blowout_component_set_state (well, &state);
		run (world, 15.0);
		lrg_blowout_component_get_state (well, &state);
		g_test_message ("%s: %.0f K after 15 s", i == 0 ? "on it" : "beside it", state.kelvin);
		/* water does not put it out */
		g_assert_true (state.lit);
		g_assert_cmpfloat (state.water, ==, 0.0);
		if (i == 0)
			g_assert_cmpfloat (state.kelvin, <, 600.0);
		else
			g_assert_cmpfloat (state.kelvin, >, 950.0);
	}
}

/* Its oil runs into the flood of the level: as much as falls. */
static void
test_oil_falls (void)
{
	g_autofree gchar     *nodes = g_strconcat ("  - name: Oil\n    transform: {location: [0, -0.5, 0]}\n    components:\n"
	                                          "      - {type: liquid3d, props: {liquid: crude-oil, size-x: 40, size-y: 3, size-z: 40, cell: 0.5}}\n"
	                                          "  - name: Well\n    transform: {location: [0, 1, 0]}\n    components:\n      - {type: blowout3d, props: {barrels: 5000, gas: 40}}\n", NULL);
	g_autoptr(LrgWorld3D) world = load ("", nodes);
	LrgBlowoutSpec        spec;
	LrgBlowoutState       state;
	LrgBlowoutJet         jet;
	LrgBlowoutComponent  *well = part (world, "Well", LRG_TYPE_BLOWOUT_COMPONENT);
	LrgLiquidFlow        *flow;
	gdouble               falls;

	run (world, 5.0);
	flow = lrg_liquid_component_get_flow (part (world, "Oil", LRG_TYPE_LIQUID_COMPONENT));
	g_assert_nonnull (flow);
	lrg_blowout_component_get_spec (well, &spec);
	lrg_blowout_component_get_state (well, &state);
	lrg_blowout_get_jet (&spec, &state, &jet);
	falls = (1.0 - jet.mist) * jet.oil / spec.density * 5.0;
	g_test_message ("%.1f l of %.1f l that fell are there", 1e3 * lrg_liquid_flow_get_volume (flow), 1e3 * falls);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (flow), >, 0.85 * falls);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (flow), <, 1.02 * falls);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

/* Going on from a state is the same as never having stopped, for what each of them decides; and
 * bytes that are none are refused without harm. */
static void
test_state (void)
{
	static const struct { const gchar *name; GType (*type) (void); } parts[] = {
		{ "Tin", lrg_smoke_component_get_type }, { "Grenade", lrg_grenade_component_get_type }, { "Well", lrg_blowout_component_get_type }
	};
	g_autofree gchar     *nodes = g_strdup_printf ("  - name: Tin\n    components:\n      - {type: smoke3d, props: {rate: 6, lasts: 4}}\n" GRENADE WELL, "thermite", ", armed: true", ", lit: true", "0.1");
	g_autoptr(LrgWorld3D) a = load ("", nodes);
	g_autoptr(LrgWorld3D) b = load ("", nodes);
	guint                 i;

	run (a, 2.0);
	run (b, 0.1);
	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new (), bad = lrg_state_buffer_new ();
		g_autoptr(GBytes)         bytes = NULL;
		g_autoptr(LrgStateBuffer) read = NULL;
		g_autoptr(GError)         error = NULL;
		LrgSimStateful           *from = part (a, parts[i].name, parts[i].type ()), *to = part (b, parts[i].name, parts[i].type ());

		g_assert_cmpstr (lrg_sim_stateful_get_state_id (from), ==, lrg_sim_stateful_get_state_id (to));
		lrg_sim_stateful_save_state (from, buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
		read = lrg_state_buffer_new_from_bytes (bytes);
		g_assert_true (lrg_sim_stateful_load_state (to, read, &error));
		g_assert_no_error (error);
		lrg_state_buffer_write_uint32 (bad, 77);
		{
			g_autoptr(GBytes)         few = lrg_state_buffer_to_bytes (bad);
			g_autoptr(LrgStateBuffer) again = lrg_state_buffer_new_from_bytes (few);

			g_assert_false (lrg_sim_stateful_load_state (to, again, &error));
			g_assert_nonnull (error);
		}
		g_assert_nonnull (lrg_saveable_get_save_id (LRG_SAVEABLE (from)));
	}
	run (a, 3.0);
	run (b, 3.0);
	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		g_autoptr(LrgStateBuffer) x = lrg_state_buffer_new (), y = lrg_state_buffer_new ();

		/* where a grenade flies is the body's to save */
		if (i == 1)
			continue;
		lrg_sim_stateful_save_state (part (a, parts[i].name, parts[i].type ()), x);
		lrg_sim_stateful_save_state (part (b, parts[i].name, parts[i].type ()), y);
		g_assert_cmpuint (lrg_state_buffer_checksum (x), ==, lrg_state_buffer_checksum (y));
	}
	g_assert_cmpfloat (lrg_grenade_component_get_melted (part (a, "Grenade", LRG_TYPE_GRENADE_COMPONENT)), ==, lrg_grenade_component_get_melted (part (b, "Grenade", LRG_TYPE_GRENADE_COMPONENT)));
	/* and through a saved game */
	{
		g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
		g_autoptr(GError)         error = NULL;

		for (i = 0; i < G_N_ELEMENTS (parts); i++)
			g_assert_true (lrg_saveable_save (LRG_SAVEABLE (part (a, parts[i].name, parts[i].type ())), context, &error));
		g_assert_no_error (error);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/explosives/casing", test_casing);
	g_test_add_func ("/explosives/fragments", test_fragments);
	g_test_add_func ("/explosives/jet", test_jet);
	g_test_add_func ("/explosives/melting", test_melting);
	g_test_add_func ("/explosives/kinds", test_kinds);
	g_test_add_func ("/explosives/smoke", test_smoke);
	g_test_add_func ("/explosives/blowout", test_blowout);
	g_test_add_func ("/explosives/well", test_well);
	g_test_add_func ("/explosives/hose", test_hose);
	g_test_add_func ("/explosives/oil-falls", test_oil_falls);
	g_test_add_func ("/explosives/state", test_state);
	return g_test_run ();
}
