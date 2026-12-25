/* test-ageing-settings.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Nothing of time and heat goes on until somebody switches it on; each part does so by
 * itself; and it can be said for a project, a level and a single thing.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

static LrgSubstance *
get (const gchar *name)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstance      *s = lrg_substance_library_get (lrg_substance_library_get_default (), name, &error);

	g_assert_no_error (error);
	return s;
}

static LrgAgeing *
old (const gchar       *name,
     const gchar       *climate,
     LrgAgeingSettings *settings,
     gdouble            years)
{
	g_autoptr(LrgClimate) where = lrg_climate_new (climate);
	LrgAgeing            *thing = lrg_ageing_new_of (get (name), 0.01, 2);

	lrg_ageing_set_settings (thing, settings);
	lrg_ageing_set_climate (thing, where);
	lrg_ageing_look (thing, years * LRG_YEAR);
	return thing;
}

static LrgHeating *
burnt (const gchar       *name,
       LrgAgeingSettings *settings,
       gdouble            seconds)
{
	LrgHeating *thing = lrg_heating_new_of (get (name), LRG_HEAT_PLATE, 0.01, 0.0, 293.15);
	LrgHeatFace f;

	lrg_heating_set_settings (thing, settings);
	lrg_heat_face_init (&f, 1200.0, 35.0);
	f.flame = TRUE;
	f.fall = 0.3;
	lrg_heating_set_face (thing, 0, &f);
	lrg_heating_set_face (thing, 1, &f);
	lrg_heating_advance (thing, seconds);
	return thing;
}

/* By default nothing happens, to a thing or to what it is joined to. */
static void
test_off (void)
{
	static const gchar * const   stuffs[] = { "mild-steel", "oak", "marble", "polypropylene", "concrete", "copper", "aluminium", "paper" };
	static const gchar * const   asked[] = { "density", "tensile-strength", "strain-at-break", "red", "green", "blue", "thickness" };
	const gchar * const         *parts = lrg_ageing_settings_list_parts ();
	const gfloat                 min[3] = { -2.0f, -2.0f, -2.0f }, size[3] = { 8.0f, 8.0f, 8.0f }, middle[3] = { 1.5f, 1.5f, 1.5f };
	g_autoptr(LrgAirGrid)        grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirSnapshot)    snap = NULL;
	g_autoptr(LrgAirGas)         gas = NULL;
	g_autoptr(LrgDestructionWorld) world = lrg_destruction_world_new ();
	g_autoptr(LrgFireSystem)     fire = lrg_fire_system_new (world);
	g_autoptr(LrgLiquidParticles) pan = NULL;
	g_autoptr(LrgLiquid)         melt = NULL;
	g_autoptr(LrgConditionKinds) kinds = lrg_condition_kinds_new ();
	const gdouble                here[3] = { 0.0, 0.0, 0.0 };
	const gfloat                 low[3] = { 0.0f, 0.0f, 0.0f }, wide[3] = { 0.2f, 0.2f, 0.2f }, lip[3] = { 0.1f, 0.1f, 0.1f };
	gdouble                      had[LRG_AIR_N_SPECIES], has[LRG_AIR_N_SPECIES], before, after;
	guint                        i, k;

	for (i = 0; parts[i] != NULL; i++)
	{
		gdouble fallback = -1.0;

		g_assert_cmpfloat (lrg_ageing_settings_get (lrg_ageing_settings_get_default (), parts[i]), ==, 0.0);
		g_assert_nonnull (lrg_ageing_settings_describe (parts[i], NULL, &fallback));
		g_assert_cmpfloat (fallback, ==, 0.0);
	}
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	gas = lrg_air_gas_new (snap);
	lrg_air_gas_get_total (gas, had, &before);
	for (i = 0; i < G_N_ELEMENTS (stuffs); i++)
	{
		g_autoptr(LrgAgeing)    thing = old (stuffs[i], "sea", NULL, 80.0);
		g_autoptr(LrgAgeing)    fresh = old (stuffs[i], "sea", NULL, 0.0);
		g_autoptr(LrgAgeing)    coat = lrg_ageing_new_of (get ("paint"), 1e-4, 1);
		g_autoptr(LrgHeating)   hot = burnt (stuffs[i], NULL, 900.0);
		g_autoptr(LrgCondition) condition = lrg_condition_new (kinds, 1.0, 0.0);
		g_autoptr(GBytes)       was = lrg_condition_to_bytes (condition);
		g_autoptr(GBytes)       is = NULL;
		LrgHeatBooks            b;

		(void) lrg_ageing_add_coat (thing, coat);
		lrg_ageing_scratch (thing, 1.0, 0.01);
		g_assert_cmpfloat (lrg_ageing_rub (thing, 1e6, 1e3, NAN), ==, 0.0);
		lrg_ageing_look (thing, 90.0 * LRG_YEAR);
		for (k = 0; k < G_N_ELEMENTS (asked); k++)
		{
			const gdouble a = lrg_ageing_ask (thing, asked[k], 293.15, 0.0, 0.0), b_new = lrg_ageing_ask (fresh, asked[k], 293.15, 0.0, 0.0);

			g_assert_true (a == b_new || (isnan (a) && isnan (b_new)));
		}
		lrg_heating_get_books (hot, &b);
		g_assert_cmpfloat (b.heat_in, ==, 0.0);
		g_assert_cmpfloat (b.burnt + b.smoke + b.melt + b.steam, ==, 0.0);
		g_assert_cmpfloat (lrg_heating_get_temperature (hot, NAN), ==, 293.15);
		g_assert_false (lrg_heating_is_burning (hot, 0, NULL));
		/* joined to all there is */
		g_assert_cmpfloat (lrg_heating_join_air (hot, gas, lrg_air_snapshot_get_room_at (snap, middle), 10.0), ==, 1.0);
		(void) lrg_heating_join_fire (hot, 0, fire, here, 1.0);
		lrg_ageing_tell_condition (thing, condition, kinds, 100.0 * LRG_YEAR);
		lrg_heating_tell_condition (hot, condition, kinds);
		is = lrg_condition_to_bytes (condition);
		g_assert_true (g_bytes_equal (was, is));
		if (strcmp (stuffs[i], "aluminium") == 0)
		{
			melt = lrg_heating_create_melt (hot, FALSE);
			pan = lrg_liquid_particles_new (melt, low, wide, 0.02f, 2000, LRG_AIR_BACKEND_CPU, NULL, NULL);
			g_assert_cmpfloat (lrg_heating_pour (hot, pan, 0, 0, lip, 0.02f, 1.0), ==, 0.0);
			g_assert_cmpuint (lrg_liquid_particles_get_count (pan), ==, 0);
		}
	}
	lrg_air_gas_get_total (gas, has, &after);
	g_assert_cmpmem (had, sizeof had, has, sizeof has);
	g_assert_cmpfloat (before, ==, after);
	g_assert_cmpfloat (lrg_fire_system_sample_temperature (fire, here), ==, lrg_fire_system_get_ambient_temperature (fire));
}

/* Each law alone does its own and nothing else. */
static void
test_laws_alone (void)
{
	static const struct { const gchar *law, *stuff, *climate; } of[] = {
		{ "corrosion", "mild-steel", "sea" }, { "pitting", "aluminium", "sea" }, { "rot", "pine", "jungle" }, { "sun", "polypropylene", "desert" },
		{ "warmth", "rubber", "indoors" }, { "fading", "oak", "country" }, { "chalking", "paint", "country" }, { "rain", "marble", "town" },
		{ "frost", "concrete", "country" }, { "carbonation", "concrete", "town" }, { "salting", "concrete", "sea" }
	};
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (of); i++)
	{
		g_autoptr(LrgAgeingSettings) only = lrg_ageing_settings_new (NULL);
		g_autoptr(LrgAgeing)         thing = NULL;
		g_autoptr(LrgAgeing)         slow = NULL;

		lrg_ageing_settings_set (only, of[i].law, 1.0);
		thing = old (of[i].stuff, of[i].climate, only, 20.0);
		for (k = 0; k < G_N_ELEMENTS (of); k++)
			if (k == i)
				g_assert_cmpfloat (lrg_ageing_get_amount (thing, of[k].law, NULL), >, 0.0);
			else
				g_assert_cmpfloat (lrg_ageing_get_amount (thing, of[k].law, NULL), ==, 0.0);
		/* ten times as fast is ten times the years, but for the order of the seasons */
		lrg_ageing_settings_set (only, of[i].law, 10.0);
		slow = old (of[i].stuff, of[i].climate, only, 2.0);
		g_assert_cmpfloat_with_epsilon (lrg_ageing_get_amount (slow, of[i].law, NULL) / lrg_ageing_get_amount (thing, of[i].law, NULL), 1.0, 1e-3);
		/* switched off again: what has happened stays, and no more comes */
		lrg_ageing_settings_set (only, of[i].law, 0.0);
		{
			const gdouble had = lrg_ageing_get_amount (thing, of[i].law, NULL);

			lrg_ageing_look (thing, 60.0 * LRG_YEAR);
			g_assert_cmpfloat (lrg_ageing_get_amount (thing, of[i].law, NULL), ==, had);
		}
	}
}

static void
heat_only (LrgAgeingSettings *settings,
           const gchar       *part)
{
	lrg_ageing_settings_set_all (settings, 0.0);
	lrg_ageing_settings_set (settings, "heat", 1.0);
	if (part != NULL)
		lrg_ageing_settings_set (settings, part, 1.0);
}

static void
test_heat_alone (void)
{
	g_autoptr(LrgAgeingSettings) only = lrg_ageing_settings_new (NULL);
	LrgHeatBooks                 b;

	/* heat and nothing that comes of it */
	heat_only (only, NULL);
	{
		g_autoptr(LrgHeating) oak = burnt ("oak", only, 600.0);
		g_autoptr(LrgHeating) alu = burnt ("aluminium", only, 1200.0);
		g_autoptr(LrgHeating) steel = burnt ("mild-steel", only, 1200.0);
		g_autoptr(LrgHeating) glass = burnt ("window-glass", only, 30.0);

		g_assert_cmpfloat (lrg_heating_get_temperature (oak, NAN), >, 700.0);
		g_assert_cmpfloat (lrg_heating_get_char_depth (oak, 0), ==, 0.0);
		g_assert_cmpfloat (lrg_heating_get_temperature (alu, NAN), >, 1000.0);
		lrg_heating_get_books (alu, &b);
		g_assert_cmpfloat (b.melt, ==, 0.0);
		g_assert_cmpfloat (lrg_heating_get_tint (steel, 0, NULL), ==, 0.0);
		g_assert_false (lrg_heating_is_cracked (glass));
	}
	heat_only (only, "melting");
	{
		g_autoptr(LrgHeating) alu = burnt ("aluminium", only, 1200.0);
		g_autoptr(LrgHeating) oak = burnt ("oak", only, 600.0);

		lrg_heating_get_books (alu, &b);
		g_assert_cmpfloat (b.melt, >, 1.0);
		g_assert_cmpfloat (lrg_heating_get_char_depth (oak, 0), ==, 0.0);
	}
	heat_only (only, "charring");
	{
		g_autoptr(LrgHeating) oak = burnt ("oak", only, 600.0);

		/* it chars and smokes, and neither flames nor glows */
		lrg_heating_get_books (oak, &b);
		g_assert_cmpfloat (b.smoke, >, 1.0);
		g_assert_cmpfloat (b.char_left, >, 0.2);
		g_assert_cmpfloat (b.burnt + b.char_burnt, ==, 0.0);
	}
	heat_only (only, "burning");
	{
		g_autoptr(LrgHeating) oak = burnt ("oak", only, 600.0);

		/* without gas there is nothing to burn */
		g_assert_false (lrg_heating_is_burning (oak, 0, NULL));
	}
	heat_only (only, "scale");
	{
		g_autoptr(LrgHeating) steel = burnt ("mild-steel", only, 1200.0);

		g_assert_cmpfloat (lrg_heating_get_tint (steel, 0, NULL), >, 1e-6);
	}
	heat_only (only, "heat-cracks");
	{
		g_autoptr(LrgHeating) glass = burnt ("window-glass", only, 30.0);
		LrgHeatFace           f;

		lrg_heat_face_init (&f, 293.15, 3000.0);
		lrg_heating_set_face (glass, 0, &f);
		lrg_heating_advance (glass, 5.0);
		g_assert_true (lrg_heating_is_cracked (glass));
	}
	/* twice as fast is twice the time */
	heat_only (only, NULL);
	{
		g_autoptr(LrgHeating) slow = burnt ("mild-steel", only, 200.0);
		g_autoptr(LrgHeating) fast = NULL;

		lrg_ageing_settings_set (only, "heat", 2.0);
		fast = burnt ("mild-steel", only, 100.0);
		g_assert_cmpfloat_with_epsilon (lrg_heating_get_temperature (fast, NAN), lrg_heating_get_temperature (slow, NAN), 1e-6);
	}
}

/* coats, zinc and rubbing without the rest, and the constants */
static void
test_numbers (void)
{
	const gchar * const         *names = lrg_ageing_settings_list_numbers ();
	g_autoptr(LrgAgeingSettings) set = lrg_ageing_settings_new (NULL);
	g_autoptr(LrgAgeing)         plate = NULL;
	guint                        i;

	lrg_ageing_settings_set (set, "corrosion", 1.0);
	for (i = 0; i < 2; i++)
	{
		/* paint keeps rust off only when coats count */
		g_autoptr(LrgAgeing) painted = lrg_ageing_new_of (get ("mild-steel"), 0.01, 1);
		g_autoptr(LrgAgeing) paint = lrg_ageing_new_of (get ("paint"), 2e-4, 1);

		lrg_ageing_settings_set (set, "coats", i);
		lrg_ageing_set_settings (painted, set);
		lrg_ageing_set_settings (paint, set);
		g_assert_true (lrg_ageing_add_coat (painted, paint));
		lrg_ageing_look (painted, 5.0 * LRG_YEAR);
		if (i == 0)
			g_assert_cmpfloat (lrg_ageing_get_amount (painted, "corrosion", NULL), >, 2e-5);
		else
			g_assert_cmpfloat (lrg_ageing_get_amount (painted, "corrosion", NULL), <, 1e-6);
	}
	lrg_ageing_settings_set (set, "rubbing", 1.0);
	plate = old ("mild-steel", "indoors", set, 0.0);
	{
		const gdouble once = lrg_ageing_rub (plate, 1e6, 100.0, 1e-3);

		g_assert_cmpfloat (once, >, 0.0);
		lrg_ageing_settings_set (set, "rubbing", 3.0);
		g_assert_cmpfloat_with_epsilon (lrg_ageing_rub (plate, 1e6, 100.0, 1e-3) / once, 3.0, 1e-9);
	}
	/* a constant that is changed changes what goes by it */
	{
		g_autoptr(LrgAgeing) wet = NULL;
		g_autoptr(LrgAgeing) dry = NULL;

		wet = old ("mild-steel", "splash", set, 10.0);
		lrg_ageing_settings_set (set, "water-splash", 0.0);
		dry = old ("mild-steel", "splash", set, 10.0);
		g_assert_cmpfloat (lrg_ageing_get_amount (dry, "corrosion", NULL), <, 0.9 * lrg_ageing_get_amount (wet, "corrosion", NULL));
	}
	for (i = 0; names[i] != NULL; i++)
	{
		const gchar *unit = NULL;
		gdouble      fallback = 0.0;

		g_assert_nonnull (lrg_ageing_settings_describe (names[i], &unit, &fallback));
		g_assert_nonnull (unit);
		g_assert_cmpfloat (fallback, >, 0.0);
		g_assert_cmpfloat (lrg_ageing_settings_get (lrg_ageing_settings_get_default (), names[i]), ==, fallback);
	}
	g_assert_null (lrg_ageing_settings_describe ("nonsense", NULL, NULL));
}

static void
test_files (void)
{
	g_autoptr(LrgAgeingSettings) project = lrg_ageing_settings_new (NULL);
	g_autoptr(LrgAgeingSettings) level = lrg_ageing_settings_new (project);
	g_autoptr(LrgAgeingSettings) again = lrg_ageing_settings_new (NULL);
	g_autoptr(GError)            error = NULL;
	g_autofree gchar            *text = NULL;
	static const gchar * const   broken[] = { "ageing: 3", "ageing: { rot: much }", "ageing: { rot: -1 }", "ageing: { rot: [1] }", "- a", "ageing: { rot: nan }", "a: [" };
	guint                        i;

	g_assert_true (lrg_ageing_settings_load_data (project, "project: {name: x}\nageing:\n  corrosion: 10\n  rot: on\n  sun: off\n  fire-point: 0.004\n", &error));
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_ageing_settings_get (level, "corrosion"), ==, 10.0);
	g_assert_cmpfloat (lrg_ageing_settings_get (level, "rot"), ==, 1.0);
	g_assert_cmpfloat (lrg_ageing_settings_get (level, "fire-point"), ==, 0.004);
	g_assert_cmpfloat (lrg_ageing_settings_get (level, "heat"), ==, 0.0);
	g_assert_false (lrg_ageing_settings_is_set (level, "rot"));
	/* the level knows better, and forgets it again */
	lrg_ageing_settings_set (level, "rot", 0.0);
	g_assert_cmpfloat (lrg_ageing_settings_get (level, "rot"), ==, 0.0);
	g_assert_cmpfloat (lrg_ageing_settings_get (project, "rot"), ==, 1.0);
	lrg_ageing_settings_unset (level, "rot");
	g_assert_cmpfloat (lrg_ageing_settings_get (level, "rot"), ==, 1.0);
	lrg_ageing_settings_set (level, "rot", NAN);
	g_assert_false (lrg_ageing_settings_is_set (level, "rot"));
	text = lrg_ageing_settings_to_data (project);
	g_assert_cmpstr (text, ==, "ageing:\n  corrosion: 10\n  fire-point: 0.0040000000000000001\n  rot: 1\n  sun: 0\n");
	g_assert_true (lrg_ageing_settings_load_data (again, text, NULL));
	g_assert_cmpfloat (lrg_ageing_settings_get (again, "corrosion"), ==, 10.0);
	/* a project that says nothing, and what is broken */
	g_assert_true (lrg_ageing_settings_load_data (again, "project: {name: x}\nphysics: {gravity: 3}\n", NULL));
	g_assert_false (lrg_ageing_settings_is_set (again, "physics"));
	for (i = 0; i < G_N_ELEMENTS (broken); i++)
	{
		g_autoptr(GError) why = NULL;

		if (lrg_ageing_settings_load_data (again, broken[i], &why))
			g_error ("taken: %s", broken[i]);
		g_assert_nonnull (why);
	}
	g_assert_cmpfloat (lrg_ageing_settings_get (again, "rot"), ==, 1.0);
}

static const gchar level_text[] =
	"type: level\n"
	"name: old\n"
	"nodes:\n"
	"%s"
	"  - name: Plate\n"
	"    guid: a7000000-0000-4000-8000-000000000001\n"
	"    visual: {kind: primitive, primitive: cube, material: {color: [0.6, 0.6, 0.6, 1]}}\n"
	"    components: [{type: ageing3d, props: {material: mild-steel, thickness: 0.004, climate: sea, years: 20, years-per-second: 10, tints: true}}]\n"
	"  - name: Spared\n"
	"    guid: a7000000-0000-4000-8000-000000000002\n"
	"    components: [{type: ageing3d, props: {material: mild-steel, thickness: 0.004, climate: sea, years: 20, corrosion: 0}}]\n";

static LrgAgeingComponent *
component_of (LrgWorld3D  *world,
              const gchar *name)
{
	return LRG_AGEING_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, name), LRG_TYPE_AGEING_COMPONENT));
}

/* A folder with a project and a level: off, switched on by the level, and by the project. */
static void
test_level (void)
{
	static const gchar * const in_level[3] = { "", "  - name: Time\n    guid: a7000000-0000-4000-8000-000000000003\n    components: [{type: ageing-settings3d, props: {corrosion: 1}}]\n", "" };
	static const gchar * const in_project[3] = { "project: {name: x}\n", "project: {name: x}\n", "project: {name: x}\nageing: {corrosion: on, heat: on}\n" };
	g_autofree gchar          *folder = g_dir_make_tmp ("lrg-ageing-XXXXXX", NULL);
	g_autofree gchar          *level_path = g_build_filename (folder, "old.rlevel", NULL);
	g_autofree gchar          *project_path = g_build_filename (folder, "project.ryaml", NULL);
	guint                      i, k;

	for (i = 0; i < 3; i++)
	{
		g_autofree gchar     *text = g_strdup_printf (level_text, in_level[i]);
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgLevel)   level = NULL;
		LrgAgeingComponent   *plate, *spared;
		GObject              *drawn, *looked;
		gdouble               left;

		g_assert_true (g_file_set_contents (level_path, text, -1, NULL));
		g_assert_true (g_file_set_contents (project_path, in_project[i], -1, NULL));
		level = lrg_level_load_world3d (level_path, world, &error);
		g_assert_no_error (error);
		plate = component_of (world, "Plate");
		spared = component_of (world, "Spared");
		drawn = G_OBJECT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Plate"), LRG_TYPE_MESH_RENDERER_COMPONENT));
		looked = lrg_mesh_renderer_component_get_material (LRG_MESH_RENDERER_COMPONENT (drawn));
		for (k = 0; k < 60; k++)
			lrg_world3d_step (world, 1.0f / 60.0f);
		if (i == 0)
		{
			/* nothing is made, nothing is drawn otherwise */
			g_assert_null (lrg_ageing_component_get_ageing (plate));
			g_assert_null (lrg_ageing_component_get_heating (plate));
			g_assert_true (lrg_mesh_renderer_component_get_material (LRG_MESH_RENDERER_COMPONENT (drawn)) == looked);
			continue;
		}
		g_assert_nonnull (lrg_ageing_component_get_ageing (plate));
		left = lrg_ageing_get_thickness (lrg_ageing_component_get_ageing (plate));
		g_assert_cmpfloat (left, <, 0.0031);
		g_assert_cmpfloat_with_epsilon (lrg_ageing_get_time (lrg_ageing_component_get_ageing (plate)) / LRG_YEAR, 30.0, 0.5);
		g_assert_null (lrg_ageing_component_get_ageing (spared));
		if (LRG_IS_MATERIAL (looked))
		{
			gfloat color[4];

			lrg_material_get_base_color (LRG_MATERIAL (lrg_mesh_renderer_component_get_material (LRG_MESH_RENDERER_COMPONENT (drawn))), color);
			g_assert_cmpfloat (color[0], >, 1.4f * color[2]);
			g_test_message ("a rusty plate has the colour %.2f %.2f %.2f", (gdouble) color[0], (gdouble) color[1], (gdouble) color[2]);
		}
		if (i == 2)
			g_assert_nonnull (lrg_ageing_component_get_heating (plate));
		else
			g_assert_null (lrg_ageing_component_get_heating (plate));
		/* and off again: the look is as it was */
		g_object_set (plate, "corrosion", 0.0, "heat", 0.0, NULL);
		lrg_world3d_step (world, 1.0f / 60.0f);
		g_assert_null (lrg_ageing_component_get_ageing (plate));
		g_assert_true (lrg_mesh_renderer_component_get_material (LRG_MESH_RENDERER_COMPONENT (drawn)) == looked);
	}
	(void) g_remove (level_path);
	(void) g_remove (project_path);
	(void) g_rmdir (folder);
}

/* The small things: what is asked of a thing, a law, a climate, and copies. */
static void
test_small (void)
{
	g_autoptr(LrgAgeingSettings) all = lrg_ageing_settings_new (NULL);
	g_autoptr(LrgAgeing)         plate = NULL;
	g_autoptr(LrgAgeing)         found = lrg_ageing_new_of (get ("mild-steel"), 0.004, 1);
	g_autoptr(LrgAgeing)         paint = lrg_ageing_new_of (get ("paint"), 1e-4, 1);
	LrgAgeingLaw                *law = lrg_ageing_law_find ("corrosion");
	LrgAgeingRate                rate = { 100e-6, 0.5, 0.0 };
	LrgAgeingRate               *rate_copy;
	LrgHeatFace                  face, *face_copy;
	LrgHeatBooks                 books, *books_copy;
	LrgSurroundings              january, july, *copy;

	lrg_ageing_settings_set_all (all, 1.0);
	/* square root of time: four years are twice one, in one step or in two */
	g_assert_cmpfloat_with_epsilon (lrg_ageing_rate_after (&rate, 0.0, 4.0), 200e-6, 1e-12);
	g_assert_cmpfloat_with_epsilon (lrg_ageing_rate_after (&rate, lrg_ageing_rate_after (&rate, 0.0, 1.5), 2.5), 200e-6, 1e-12);
	rate_copy = lrg_ageing_rate_copy (&rate);
	g_assert_cmpmem (rate_copy, sizeof rate, &rate, sizeof rate);
	lrg_ageing_rate_free (rate_copy);
	g_assert_cmpstr (lrg_ageing_law_get_name (law), ==, "corrosion");
	g_assert_cmpstr (lrg_ageing_law_get_unit (law), ==, "m");
	g_assert_cmpstr (lrg_ageing_law_get_properties (law)[0], ==, "corrosion-rate");

	plate = old ("mild-steel", "sea", all, 0.0);
	g_assert_cmpfloat (lrg_ageing_get_new_thickness (plate), ==, 0.01);
	/* one that was made in the year 30 is ten years old in the year 40 */
	lrg_ageing_set_settings (found, all);
	lrg_ageing_set_climate (found, lrg_ageing_get_climate (plate));
	lrg_ageing_start (found, 30.0 * LRG_YEAR);
	lrg_ageing_look (found, 40.0 * LRG_YEAR);
	lrg_ageing_look (plate, 10.0 * LRG_YEAR);
	g_assert_cmpfloat_with_epsilon (lrg_ageing_get_amount (found, "corrosion", NULL) / lrg_ageing_get_amount (plate, "corrosion", NULL), 1.0, 1e-3);
	/* new again, and of another colour; then under paint, and stripped */
	lrg_ageing_set_amount (plate, "corrosion", 0.0);
	lrg_ageing_set_color (plate, 0.1, 0.2, 0.9);
	g_assert_cmpfloat_with_epsilon (lrg_ageing_ask (plate, "blue", 293.15, 0.0, 0.0), 0.9, 1e-6);
	lrg_ageing_set_settings (paint, all);
	g_assert_true (lrg_ageing_add_coat (plate, paint));
	g_assert_cmpfloat (lrg_ageing_get_bare_share (plate), <, 0.01);
	lrg_ageing_remove_coats (plate);
	g_assert_cmpfloat (lrg_ageing_get_bare_share (plate), ==, 1.0);

	lrg_climate_sample (lrg_ageing_get_climate (plate), 0.04 * LRG_YEAR, &january);
	lrg_climate_sample (lrg_ageing_get_climate (plate), 0.54 * LRG_YEAR, &july);
	g_assert_cmpfloat (july.temperature, >, january.temperature + 3.0);
	copy = lrg_surroundings_copy (&july);
	g_assert_cmpfloat (copy->salt, ==, july.salt);
	lrg_surroundings_free (copy);

	lrg_heat_face_init (&face, 400.0, 7.0);
	face_copy = lrg_heat_face_copy (&face);
	g_assert_cmpfloat (face_copy->transfer, ==, 7.0);
	lrg_heat_face_free (face_copy);
	memset (&books, 0, sizeof books);
	books.ash = 3.0;
	books_copy = lrg_heat_books_copy (&books);
	g_assert_cmpfloat (books_copy->ash, ==, 3.0);
	lrg_heat_books_free (books_copy);
	g_assert_null (lrg_heat_books_copy (NULL));
}

/* Made in code: a level, its settings, a thing in it, and what it asks. */
static void
test_components (void)
{
	g_autoptr(LrgWorld3D)                 world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)                keeper = lrg_entity3d_new_with_name ("keeper");
	g_autoptr(LrgEntity3D)                entity = lrg_entity3d_new_with_name ("thing");
	g_autoptr(LrgAgeingSettingsComponent) time = lrg_ageing_settings_component_new ();
	g_autoptr(LrgAgeingComponent)         thing = lrg_ageing_component_new ();
	g_autofree gchar                     *folder = g_dir_make_tmp ("lrg-ageing-XXXXXX", NULL);
	g_autofree gchar                     *path = g_build_filename (folder, "time.yaml", NULL);
	g_autoptr(GError)                     error = NULL;
	gdouble                               value;

	g_assert_true (lrg_ageing_settings_get_for_world (NULL) == lrg_ageing_settings_get_default ());
	g_assert_true (lrg_ageing_settings_get_for_world (world) == lrg_ageing_settings_get_default ());
	lrg_entity3d_add_component (keeper, LRG_COMPONENT (time));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (thing));
	lrg_world3d_add_entity (world, entity);
	/* what a single thing says is not for the level */
	g_object_set (thing, "rot", 1.0, NULL);
	g_assert_null (lrg_ageing_settings_component_find (world));
	lrg_world3d_add_entity (world, keeper);
	g_assert_true (lrg_ageing_settings_component_find (world) == time);
	g_assert_true (lrg_ageing_settings_get_for_world (world) == lrg_ageing_settings_component_get_settings (time));
	g_assert_true (g_file_set_contents (path, "ageing: {corrosion: 3, coats: on}\n", -1, NULL));
	g_assert_true (lrg_ageing_settings_load_file (lrg_ageing_settings_component_get_settings (time), path, &error));
	g_assert_no_error (error);
	g_object_get (time, "corrosion", &value, NULL);
	g_assert_cmpfloat (value, ==, 3.0);
	g_object_get (time, "rot", &value, NULL);
	g_assert_cmpfloat (value, ==, -1.0);
	/* the thing has that of the level, and its own */
	g_assert_cmpfloat (lrg_ageing_settings_get (lrg_ageing_settings_component_get_settings (LRG_AGEING_SETTINGS_COMPONENT (thing)), "corrosion"), ==, 3.0);
	g_assert_cmpfloat (lrg_ageing_settings_get (lrg_ageing_settings_component_get_settings (LRG_AGEING_SETTINGS_COMPONENT (thing)), "rot"), ==, 1.0);
	g_assert_nonnull (lrg_ageing_component_get_ageing (thing));
	/* a material that does not exist makes nothing, and breaks nothing */
	g_object_set (thing, "material", "unobtainium", NULL);
	g_assert_null (lrg_ageing_component_get_ageing (thing));
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_false (lrg_ageing_settings_load_file (lrg_ageing_settings_component_get_settings (time), "/nowhere/at.all", &error));
	g_assert_nonnull (error);
	(void) g_remove (path);
	(void) g_rmdir (folder);
}

/* Settings without sense: nothing breaks, and the books are kept. */
static void
test_random (void)
{
	static const gdouble         odd[] = { 0.0, 1e-9, 0.1, 1.0, 3.0, 50.0, 1e6, 1e12 };
	const gchar * const         *lists[2] = { lrg_ageing_settings_list_parts (), lrg_ageing_settings_list_numbers () };
	static const gchar * const   stuffs[] = { "mild-steel", "oak", "polypropylene", "aluminium", "window-glass", "concrete", "paper" };
	g_autoptr(GRand)             rand = g_rand_new_with_seed (26);
	guint                        round, i, k;

	for (round = 0; round < 150; round++)
	{
		g_autoptr(LrgAgeingSettings) set = lrg_ageing_settings_new (NULL);
		const gchar                 *stuff = stuffs[round % G_N_ELEMENTS (stuffs)];
		g_autoptr(LrgAgeing)         thing = NULL;
		g_autoptr(LrgAgeing)         coat = lrg_ageing_new_of (get ("paint"), 1e-4, 1);
		g_autoptr(LrgHeating)        hot = NULL;
		LrgHeatBooks                 b, was;
		gdouble                      there, whole;

		lrg_ageing_settings_set_all (set, 1.0);
		for (k = 0; k < 2; k++)
			for (i = 0; lists[k][i] != NULL; i++)
				if (g_rand_int_range (rand, 0, 4) == 0)
					lrg_ageing_settings_set (set, lists[k][i], odd[g_rand_int_range (rand, 0, G_N_ELEMENTS (odd))]);
		thing = old (stuff, "splash", set, 0.0);
		lrg_ageing_set_settings (coat, set);
		(void) lrg_ageing_add_coat (thing, coat);
		lrg_ageing_scratch (thing, 1.0, 1e-3);
		lrg_ageing_look (thing, 3.0 * LRG_YEAR);
		g_assert_true (lrg_ageing_get_thickness (thing) >= 0.0 && lrg_ageing_get_thickness (thing) <= 0.01);
		there = lrg_ageing_ask (thing, "red", 293.15, 0.0, 0.0);
		g_assert_true (there >= 0.0 && there <= 1.0);
		hot = burnt (stuff, set, 0.0);
		lrg_heating_get_books (hot, &was);
		whole = was.solid + was.water;
		for (i = 0; i < 20; i++)
			lrg_heating_advance (hot, 5.0);
		lrg_heating_get_books (hot, &b);
		there = b.solid + b.char_left + b.ash + b.water + b.melt + b.slag + b.steam + b.smoke + b.burnt + b.char_burnt;
		if (!(fabs (there / whole - 1.0) < 1e-6))
		{
			g_autofree gchar *text = lrg_ageing_settings_to_data (set);

			g_error ("%s: %g kg of %g with\n%s", stuff, there, whole, text);
		}
		g_assert_true (isfinite (lrg_heating_get_temperature (hot, NAN)));
	}
}

/* What a level full of things costs while all is off. */
static void
test_cost (void)
{
	g_autoptr(GPtrArray) things = g_ptr_array_new_with_free_func (g_object_unref);
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	gint64               start;
	guint                i;

	for (i = 0; i < 1000; i++)
		g_ptr_array_add (things, old ("mild-steel", "sea", NULL, 0.0));
	start = g_get_monotonic_time ();
	for (i = 0; i < 1000; i++)
		lrg_ageing_look (g_ptr_array_index (things, i), 10.0 * LRG_YEAR);
	g_test_message ("ten years of a thing while all is off: %.2f us", (g_get_monotonic_time () - start) / 1000.0);
	for (i = 0; i < 1000; i++)
	{
		g_autoptr(LrgEntity3D)        entity = lrg_entity3d_new ();
		g_autoptr(LrgAgeingComponent) thing = lrg_ageing_component_new ();

		lrg_entity3d_add_component (entity, LRG_COMPONENT (thing));
		lrg_world3d_add_entity (world, entity);
	}
	lrg_world3d_step (world, 1.0f / 60.0f);
	start = g_get_monotonic_time ();
	for (i = 0; i < 20; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_test_message ("a frame of 1000 ageing3d while all is off: %.0f us", (g_get_monotonic_time () - start) / 20.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/ageing-settings/off", test_off);
	g_test_add_func ("/ageing-settings/laws-alone", test_laws_alone);
	g_test_add_func ("/ageing-settings/heat-alone", test_heat_alone);
	g_test_add_func ("/ageing-settings/numbers", test_numbers);
	g_test_add_func ("/ageing-settings/files", test_files);
	g_test_add_func ("/ageing-settings/level", test_level);
	g_test_add_func ("/ageing-settings/small", test_small);
	g_test_add_func ("/ageing-settings/components", test_components);
	g_test_add_func ("/ageing-settings/random", test_random);
	g_test_add_func ("/ageing-settings/cost", test_cost);
	return g_test_run ();
}
