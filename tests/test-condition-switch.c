/* test-condition-switch.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * That things remember what they have been through only where the parts "soaking" and
 * "decay" are on, for a game, a level or one thing, and kind by kind; that the numbers
 * can be set; and
 * what the store does with things that move, saves in the middle of something, saves
 * that are broken, budgets that are too small and many things met at once.
 */

#include <glib/gstdio.h>

#include "lrg-condition-exact.h"

#define WATER 1
#define RUST  2
#define WEAR  3
#define FILM  8

static const gfloat somewhere[3] = { 0.4f, -0.4f, 0.0f };

/* What the game as a whole says of the parts. */
static void
say (const gchar *text)
{
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_get_default (), text, NULL));
}

static gdouble
total (const LrgCondition *thing,
       guint               channel)
{
	return lrg_condition_get (thing, channel) * lrg_condition_get_area (thing);
}

static LrgConditionThing
thing_of (LrgConditionSurface  *surface,
          const gchar          *stuff,
          gdouble               thickness,
          LrgConditionSettings *settings)
{
	LrgConditionThing thing = { 0 };

	thing.surface = surface;
	thing.area = 1.0;
	thing.settings = settings;
	g_assert_true (lrg_condition_traits_init (&thing.traits, NULL, (gpointer) stuff, thickness));
	return thing;
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

static void
test_settings (void)
{
	g_autoptr(LrgConditionSettings) settings = lrg_condition_settings_new ();
	g_autoptr(LrgConditionSettings) other = NULL;
	g_autoptr(GError)               error = NULL;
	g_autofree gchar               *kinds = NULL;
	g_autofree gchar               *text = NULL;
	gdouble                         speed = 0.0;
	static const gchar *const       wrong[] = {
		"rust-speed: fast", "rust-speed: -1", "rust-sped: 2", "[1, 2]", "enabled: true", "rust-speed: [1]", "drip-time: nan", NULL
	};
	guint                           n;
	guint                           i;
	g_autofree GParamSpec         **all = g_object_class_list_properties (G_OBJECT_GET_CLASS (settings), &n);

	/* all kinds, and each number as in life */
	g_object_get (settings, "kinds", &kinds, "rust-speed", &speed, NULL);
	g_assert_cmpstr (kinds, ==, "all");
	g_assert_cmpfloat (speed, ==, 1.0);
	g_assert_true (lrg_condition_settings_has_kind (settings, "water"));
	lrg_condition_settings_set_kind (settings, "water", FALSE);
	g_assert_false (lrg_condition_settings_has_kind (settings, "water"));
	g_assert_false (lrg_condition_settings_has_kind (settings, "film"));
	g_assert_true (lrg_condition_settings_has_kind (settings, "rust"));
	lrg_condition_settings_set_kind (settings, "water", TRUE);
	g_assert_true (lrg_condition_settings_has_kind (settings, "film"));
	g_object_set (settings, "kinds", "none", NULL);
	g_assert_false (lrg_condition_settings_has_kind (settings, "water"));

	/* files: what is named is set, the rest stays; nonsense changes nothing */
	g_assert_true (lrg_condition_settings_apply_data (settings, "kinds: [rust, mud]\nrust-speed: 10\nbudget-bytes: 1000", -1, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_condition_settings_apply_data (settings, "drip-time: 3", -1, &error));
	for (i = 0; wrong[i] != NULL; i++)
	{
		g_assert_false (lrg_condition_settings_apply_data (settings, wrong[i], -1, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
	}
	other = lrg_condition_settings_new ();
	text = lrg_condition_settings_to_data (settings);
	g_assert_true (lrg_condition_settings_apply_data (other, text, -1, &error));
	for (i = 0; i < n; i++)
	{
		g_auto(GValue) a = G_VALUE_INIT;
		g_auto(GValue) b = G_VALUE_INIT;

		g_value_init (&a, all[i]->value_type);
		g_value_init (&b, all[i]->value_type);
		g_object_get_property (G_OBJECT (settings), all[i]->name, &a);
		g_object_get_property (G_OBJECT (other), all[i]->name, &b);
		g_assert_cmpint (g_param_values_cmp (all[i], &a, &b), ==, 0);
	}
	g_object_get (other, "rust-speed", &speed, NULL);
	g_assert_cmpfloat (speed, ==, 10.0);
	g_assert_true (lrg_condition_settings_has_kind (other, "mud"));

	/* a project */
	{
		g_autofree gchar               *folder = g_dir_make_tmp ("lrg-condition-XXXXXX", NULL);
		g_autofree gchar               *path = g_build_filename (folder, "project.ryaml", NULL);
		g_autoptr(LrgConditionSettings) none = lrg_condition_settings_new_for_project (folder, &error);
		g_autoptr(LrgConditionSettings) some = NULL;

		g_assert_nonnull (none);
		g_assert_true (g_file_set_contents (path, "project: {name: x}\ncondition: {kinds: water, drying-speed: 5}\n", -1, NULL));
		some = lrg_condition_settings_new_for_project (folder, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_condition_settings_has_kind (some, "water"));
		g_assert_false (lrg_condition_settings_has_kind (some, "rust"));
		g_assert_true (g_file_set_contents (path, "project: {name: x}\ncondition: {drying-speed: much}\n", -1, NULL));
		g_assert_null (lrg_condition_settings_new_for_project (folder, &error));
		g_assert_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID);
		(void) g_unlink (path);
		(void) g_rmdir (folder);
	}
}

/* Off, a store takes nothing and keeps nothing; one thing can be on for itself, and
 * off where the rest is on; switched off later, nothing more happens and nothing is
 * saved. */
static void
test_off (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) shape = lrg_condition_surface_new_grid (32, 32, 0.8, 0.8);
	const gfloat                   eye[3] = { 0.0f, 0.0f, 1.0f };
	guint                          way;

	for (way = 0; way < 3; way++)
	{
		g_autoptr(LrgConditionStore) store = lrg_condition_store_new (kinds, 0.0);
		g_autoptr(GObject)           special = g_object_new (G_TYPE_OBJECT, NULL);
		LrgConditionStats            stats;
		guint64                      since = 0;
		guint                        i;

		say (way == 1 ? "soaking" : "weight");
		if (way > 0)
			lrg_substance_parts_set (lrg_substance_parts_ensure (special), "soaking", way == 1 ? LRG_SUBSTANCE_SWITCH_OFF : LRG_SUBSTANCE_SWITCH_ON);
		for (i = 0; i < 100; i++)
		{
			LrgConditionThing thing = thing_of (shape, "cotton", 4e-4, NULL);

			thing.owner = i == 7 ? special : NULL;
			lrg_condition_store_add (store, i, &thing);
		}
		for (i = 0; i < 100; i++)
		{
			(void) lrg_condition_store_happen (store, i, FILM, somewhere, 0.1, 0.02);
			lrg_condition_store_add_layer (store, i, 2, somewhere, 0.1, 0.002, 1.0);
		}
		for (i = 1; i <= 200; i++)
			lrg_condition_store_update (store, i / 60.0, eye, 3);
		lrg_condition_store_get_stats (store, &stats);
		g_assert_cmpuint (stats.things, ==, way == 0 ? 0 : way == 1 ? 99 : 1);
		g_assert_cmpuint (stats.remembered, ==, way == 0 ? 0 : way == 1 ? 99 : 1);
		if (way == 0)
		{
			g_assert_cmpuint (stats.thing_bytes + stats.awake_bytes + stats.memory_bytes, ==, 0);
			g_assert_null (lrg_condition_store_write_news (store, eye, 100.0, &since));
			g_assert_null (lrg_condition_store_look (store, 7));
			continue;
		}
		g_assert_true ((lrg_condition_store_look (store, 7) != NULL) == (way == 2));
		if (way == 1)
		{
			g_autoptr(LrgConditionStore) other = lrg_condition_store_new (kinds, 0.0);
			g_autoptr(GBytes)            save = NULL;

			say ("");
			lrg_condition_store_update (store, 5.0, eye, 3);
			g_assert_null (lrg_condition_store_look (store, 3));
			g_assert_cmpfloat (lrg_condition_store_happen (store, 3, FILM, somewhere, 0.1, 0.02), ==, 0.0);
			save = lrg_condition_store_save (store);
			g_assert_true (lrg_condition_store_load (other, save, NULL));
			lrg_condition_store_get_stats (other, &stats);
			g_assert_cmpuint (stats.remembered, ==, 0);
			/* and on again it knows what was */
			say ("soaking");
			lrg_condition_store_update (store, 5.1, eye, 3);
			g_assert_cmpuint (lrg_condition_get_n_layers (lrg_condition_store_look (store, 3)), ==, 1);
		}
	}
	say ("");
}

/* Each part has its kinds and no others; and each kind of them can be alone. */
static void
test_each_alone (void)
{
	g_autoptr(LrgConditionKinds)    kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface)  shape = lrg_condition_surface_new_grid (32, 32, 0.8, 0.8);
	const gint                      ethanol = lrg_condition_kinds_add_liquid (kinds, "ethanol", NULL);
	static const struct
	{
		const gchar *part;
		const gchar *kinds;
		const gchar *here;       /* channels and layers there may be then */
		guint        layers;
	} ways[] = {
		{ "soaking", "all", " film ", 6 }, { "decay", "all", " rust wear rot ", 2 }, { "heat", "all", " temperature char ", 0 },
		{ "breaking", "all", " dent crack ", 0 }, { "decay", "rust", " rust ", 0 }, { "decay", "wear", " wear ", 0 }, { "decay", "all, -rust", " wear rot ", 2 },
		{ "soaking", "mud", " ", 1 }, { "soaking", "water", " film ", 0 }, { "soaking, decay", "rust, blood", " rust ", 1 }
	};
	guint                           k;

	g_assert_cmpint (ethanol, ==, 9);
	for (k = 0; k < G_N_ELEMENTS (ways); k++)
	{
		g_autoptr(LrgConditionSettings) settings = lrg_condition_settings_new ();
		g_autoptr(LrgConditionStore)    store = lrg_condition_store_new (kinds, 0.0);
		LrgConditionWeather             weather;
		const LrgConditionThing         thing = thing_of (shape, "mild-steel", 2e-3, NULL);
		const LrgCondition             *seen;
		guint                           i;

		say (ways[k].part);
		g_object_set (settings, "kinds", ways[k].kinds, NULL);
		lrg_condition_store_set_settings (store, settings);
		lrg_condition_store_add (store, 1, &thing);
		lrg_condition_weather_init (&weather);
		weather.temperature = 280.0;
		weather.humidity = 0.95;
		lrg_condition_store_set_weather (store, 0, &weather);
		for (i = 0; i < 10; i++)
			(void) lrg_condition_store_happen (store, 1, i, somewhere, 0.1, i == 0 ? 50.0 : i >= 5 && i <= 7 ? 0.5 : 1e-2);
		for (i = 0; i < 7; i++)
			lrg_condition_store_add_layer (store, 1, i, somewhere, 0.1, 0.05, 0.0);
		lrg_condition_store_update (store, 100.0, NULL, 0);
		seen = lrg_condition_store_look (store, 1);
		for (i = 0; i < 10; i++)
		{
			const LrgConditionChannel *def = lrg_condition_kinds_get_channel (kinds, i);
			const gchar               *last = strstr (ways[k].here, def->name);

			/* steel takes no water in; spirit is gone soon or runs off */
			if ((gint) i == ethanol || i == WATER)
				continue;
			if (last != NULL)
				g_assert_cmpfloat (fabs (lrg_condition_get (seen, i) - def->initial), >, 0.0);
			else
				g_assert_cmpfloat (lrg_condition_get (seen, i), ==, def->initial);
		}
		g_assert_cmpuint (lrg_condition_get_n_layers (seen), ==, ways[k].layers);
	}
	say ("");
}

/* The speeds do what they say. */
static void
test_speeds (void)
{
	g_autoptr(LrgConditionKinds)    kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionHistory)  air = lrg_condition_history_new (0.0);
	g_autoptr(LrgConditionSettings) fast = lrg_condition_settings_new ();
	LrgConditionWeather             weather;
	LrgConditionTraits              steel;
	LrgConditionTraits              cotton;
	gdouble                         gone[2];
	gdouble                         left = 0.0;
	guint                           k;

	lrg_condition_weather_init (&weather);
	weather.humidity = 0.9;
	lrg_condition_history_set (air, 0.0, &weather);
	g_assert_true (lrg_condition_traits_init (&steel, NULL, (gpointer) "mild-steel", 5e-3));
	g_assert_true (lrg_condition_traits_init (&cotton, NULL, (gpointer) "cotton", 4e-4));
	g_object_set (fast, "rust-speed", 10.0, "drying-speed", 4.0, NULL);
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgCondition) beam = lrg_condition_new (kinds, 1.0, 0.0);
		g_autoptr(LrgCondition) shirt = lrg_condition_new (kinds, 1.0, 0.0);

		lrg_condition_set_settings (beam, k == 1 ? fast : NULL);
		lrg_condition_set_settings (shirt, k == 1 ? fast : NULL);
		/* ten times as fast is ten times the time */
		lrg_condition_advance (beam, &steel, air, 1.0, (k == 1 ? 1.0 : 10.0) * EXACT_YEAR, NULL);
		gone[k] = lrg_condition_get (beam, RUST);
		lrg_condition_set (shirt, WATER, 0.25);
		lrg_condition_advance (shirt, &cotton, air, 1.0, k == 1 ? 600.0 : 2400.0, NULL);
		g_assert_cmpfloat (lrg_condition_get (shirt, WATER), <, 0.25);
		/* and four times as fast a quarter of it */
		if (k == 1)
			g_assert_cmpfloat_with_epsilon (lrg_condition_get (shirt, WATER), left, 1e-6);
		else
			left = lrg_condition_get (shirt, WATER);
	}
	g_assert_cmpfloat_with_epsilon (gone[1], gone[0], 1e-9);

	/* the factor of a part is the same, and goes on top */
	{
		g_autoptr(LrgConditionStore)    store = lrg_condition_store_new (kinds, 0.0);
		g_autoptr(LrgConditionSettings) twice = lrg_condition_settings_new ();
		const LrgConditionThing         beam = thing_of (NULL, "mild-steel", 5e-3, NULL);

		say ("decay: 5");
		g_object_set (twice, "rust-speed", 2.0, NULL);
		lrg_condition_store_set_settings (store, twice);
		lrg_condition_store_set_weather (store, 0, &weather);
		lrg_condition_store_add (store, 1, &beam);
		lrg_condition_store_update (store, EXACT_YEAR, NULL, 0);
		g_assert_cmpfloat_with_epsilon (lrg_condition_get (lrg_condition_store_look (store, 1), RUST), gone[0], 1e-9);
		say ("");
	}
}

/* ==========================================================================
 * In a level
 * ========================================================================== */

/* Nothing on: no store, whatever components there are.  On for the level or for the
 * thing: with or without the component that has the weather. */
static void
test_level (void)
{
	guint way;

	for (way = 0; way < 6; way++)
	{
		g_autoptr(LrgWorld3D)                 world = lrg_world3d_new ();
		g_autoptr(LrgEntity3D)                sky = lrg_entity3d_new ();
		g_autoptr(LrgEntity3D)                entity = lrg_entity3d_new ();
		g_autoptr(LrgConditionWorldComponent) level = lrg_condition_world_component_new ();
		g_autoptr(LrgConditionComponent)      thing = lrg_condition_component_new ("cotton", 4e-4);
		LrgSubstanceParts                    *parts;
		guint                                 i;

		lrg_entity3d_set_name (entity, "shirt");
		g_object_set (level, "speed", 60.0, "settings", way == 3 ? "drying-speed: 0" : NULL, NULL);
		g_object_set (thing, "kinds", way == 4 ? "mud" : NULL, NULL);
		if (way != 5)
			lrg_entity3d_add_component (sky, LRG_COMPONENT (level));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (thing));
		lrg_world3d_add_entity (world, sky);
		lrg_world3d_add_entity (world, entity);
		parts = lrg_substance_parts_ensure (way == 2 ? G_OBJECT (entity) : G_OBJECT (world));
		if (way > 0)
			lrg_substance_parts_set (parts, "soaking", LRG_SUBSTANCE_SWITCH_ON);
		lrg_world3d_step (world, 1.0f / 60.0f);
		if (way == 0)
		{
			g_assert_null (lrg_condition_world_component_get_store (level));
			g_assert_null (lrg_condition_component_get_condition (thing));
			g_assert_cmpfloat (lrg_condition_component_happen (thing, "film", NULL, 0.0, 0.1), ==, 0.0);
			continue;
		}
		if (way != 5)
			g_assert_nonnull (lrg_condition_world_component_get_store (level));
		g_assert_cmpuint (lrg_condition_component_get_id (thing), !=, 0);
		g_assert_cmpfloat (lrg_condition_component_happen (thing, "wear", NULL, 0.0, 0.1), ==, 0.0);
		if (way == 4)
		{
			g_assert_cmpfloat (lrg_condition_component_happen (thing, "film", NULL, 0.0, 0.1), ==, 0.0);
			g_assert_cmpfloat (lrg_condition_component_happen (thing, "mud", NULL, 0.0, 0.1), >, 0.0);
			continue;
		}
		g_assert_cmpfloat_with_epsilon (lrg_condition_component_happen (thing, "film", NULL, 0.0, 0.1), 0.1, 1e-6);
		for (i = 0; i < 60; i++)
		{
			/* somebody says something of something else, all the time */
			lrg_substance_parts_set_factor (lrg_substance_parts_get_default (), "weight", 1.0 + i);
			lrg_world3d_step (world, 1.0f / 60.0f);
		}
		{
			const LrgCondition *seen = lrg_condition_component_get_condition (thing);
			const gdouble       left = total (seen, WATER) + total (seen, FILM);

			/* a minute of the world in each second, or a second */
			if (way == 3)
				g_assert_cmpfloat_with_epsilon (left, 0.1, 1e-4);
			else
				g_assert_cmpfloat (left, <, way == 5 ? 0.09999 : 0.0999);
			g_assert_cmpfloat (left, >, 0.09);
		}
		/* off: nothing is there, and nothing more happens; on again it is still wet */
		lrg_substance_parts_set (parts, "soaking", LRG_SUBSTANCE_SWITCH_UNSAID);
		lrg_world3d_step (world, 1.0f / 60.0f);
		g_assert_null (lrg_condition_component_get_condition (thing));
		g_assert_cmpfloat (lrg_condition_component_happen (thing, "film", NULL, 0.0, 0.1), ==, 0.0);
		lrg_substance_parts_set (parts, "soaking", LRG_SUBSTANCE_SWITCH_ON);
		lrg_world3d_step (world, 1.0f / 60.0f);
		g_assert_cmpfloat (total (lrg_condition_component_get_condition (thing), WATER), >, 0.05);
	}
	say ("");
}

static LrgConditionComponent *
shirt_in (LrgWorld3D *world)
{
	g_autoptr(LrgEntity3D)           entity = lrg_entity3d_new ();
	g_autoptr(LrgConditionComponent) thing = lrg_condition_component_new ("cotton", 4e-4);

	lrg_entity3d_set_name (entity, "shirt");
	lrg_entity3d_add_component (entity, LRG_COMPONENT (thing));
	lrg_world3d_add_entity (world, entity);
	return thing;
}

static LrgConditionWorldComponent *
sky_in (LrgWorld3D  *world,
        gdouble      time,
        const gchar *settings)
{
	g_autoptr(LrgEntity3D)                entity = lrg_entity3d_new ();
	g_autoptr(LrgConditionWorldComponent) level = lrg_condition_world_component_new ();

	g_object_set (level, "time", time, "settings", settings, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (level));
	lrg_world3d_add_entity (world, entity);
	return level;
}

static gdouble
water_of (LrgConditionComponent *thing)
{
	const LrgCondition *seen = lrg_condition_component_get_condition (thing);

	return total (seen, WATER) + total (seen, FILM);
}

/* Two things of the same name next to each other are two: one gets wet and the other does
 * not, and when the first one goes the other keeps its number, and the first gets its own
 * back. */
static void
test_same_name (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	LrgConditionComponent *a = shirt_in (world);
	LrgConditionComponent *b = shirt_in (world);
	g_autoptr(LrgEntity3D) first = g_object_ref (lrg_component_get_entity (LRG_COMPONENT (a)));
	guint32                ids[2];

	say ("soaking: on");
	lrg_world3d_step (world, 1.0f / 60.0f);
	ids[0] = lrg_condition_component_get_id (a);
	ids[1] = lrg_condition_component_get_id (b);
	g_assert_cmpuint (ids[0], !=, ids[1]);
	g_assert_cmpfloat (lrg_condition_component_happen (a, "film", NULL, 0.0, 0.1), >, 0.0);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat (water_of (a), >, water_of (b) + 0.05);
	lrg_world3d_remove_entity (world, first);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat (lrg_condition_component_happen (b, "film", NULL, 0.0, 0.05), >, 0.0);
	g_assert_cmpuint (lrg_condition_component_get_id (b), ==, ids[1]);
	lrg_world3d_add_entity (world, first);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpuint (lrg_condition_component_get_id (a), ==, ids[0]);
	g_assert_cmpfloat (water_of (a), >, 0.09);
	say ("");
}

/* When the weather that counts goes, that of the next one does. */
static void
test_second_weather (void)
{
	g_autoptr(LrgWorld3D)       world = lrg_world3d_new ();
	LrgConditionWorldComponent *first = sky_in (world, 0.0, NULL);
	LrgConditionWorldComponent *second = sky_in (world, 0.0, "drying-speed: 0");
	LrgConditionComponent      *shirt = shirt_in (world);
	gdouble                     was;
	guint                       i;

	g_object_set (first, "speed", 60.0, NULL);
	g_object_set (second, "speed", 60.0, NULL);
	say ("soaking: on");
	lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_world3d_remove_entity (world, lrg_component_get_entity (LRG_COMPONENT (first)));
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_nonnull (lrg_condition_world_component_get_store (second));
	(void) lrg_condition_component_happen (shirt, "film", NULL, 0.0, 0.1);
	was = water_of (shirt);
	for (i = 0; i < 120; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat_with_epsilon (water_of (shirt), was, 1e-5);
	/* and a level that says another number says it to what is there already */
	g_object_set (second, "settings", "drying-speed: 100", NULL);
	for (i = 0; i < 120; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat (water_of (shirt), <, 0.8 * was);
	say ("");
}

/* A save from before anything was remembered: loaded into a world in which something was,
 * it is as dry again as it was then, and it is that time again. */
static void
test_save_of_nothing (void)
{
	g_autoptr(LrgWorld3D)       world = lrg_world3d_new ();
	LrgConditionWorldComponent *level = sky_in (world, 0.0, NULL);
	LrgConditionComponent      *shirt = shirt_in (world);
	g_autoptr(LrgSaveContext)   context = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext)   back = NULL;
	g_autoptr(GError)           error = NULL;
	g_autofree gchar           *text = NULL;

	say ("");
	lrg_save_context_begin_section (context, "sky");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (level), context, &error));
	lrg_save_context_end_section (context);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);

	say ("soaking: on");
	lrg_world3d_step (world, 1.0f / 60.0f);
	(void) lrg_condition_component_happen (shirt, "film", NULL, 0.0, 0.1);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat (water_of (shirt), >, 0.05);

	back = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	/* nothing was written, so there may be no section */
	(void) lrg_save_context_enter_section (back, "sky");
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (level), back, &error));
	g_assert_no_error (error);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat (water_of (shirt), <, 0.05);
	say ("");
}

/* A game that loads the store of a level itself, as one that gets the world of a host: the
 * level goes on from the time of that, and not from its own. */
static void
test_store_goes_back (void)
{
	g_autoptr(LrgWorld3D)       world = lrg_world3d_new ();
	LrgConditionWorldComponent *level = sky_in (world, 0.0, NULL);
	LrgConditionComponent      *shirt = shirt_in (world);
	g_autoptr(GBytes)           wet = NULL;
	gdouble                     was;
	guint                       i;

	say ("soaking: on");
	lrg_world3d_step (world, 1.0f / 60.0f);
	(void) lrg_condition_component_happen (shirt, "film", NULL, 0.0, 0.1);
	was = water_of (shirt);
	wet = lrg_condition_store_save (lrg_condition_world_component_get_store (level));
	/* ten days */
	g_object_set (level, "speed", 86400.0, NULL);
	for (i = 0; i < 600; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat (water_of (shirt), <, 0.1 * was);
	g_object_set (level, "speed", 1.0, NULL);
	g_assert_true (lrg_condition_store_load (lrg_condition_world_component_get_store (level), wet, NULL));
	for (i = 0; i < 10; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat_with_epsilon (water_of (shirt), was, 0.01 * was);
	say ("");
}

/* ==========================================================================
 * The store
 * ========================================================================== */

/* A beam that stood outdoors for ten years keeps its rust when it is carried in. */
static void
test_moved (void)
{
	g_autoptr(LrgConditionKinds) kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionStore) store = lrg_condition_store_new (kinds, 0.0);
	const guint                  indoors = lrg_condition_store_add_place (store);
	LrgConditionThing            beam = thing_of (NULL, "mild-steel", 5e-3, NULL);
	LrgConditionWeather          weather;
	gdouble                      before;
	guint                        i;

	lrg_condition_weather_init (&weather);
	weather.humidity = 0.9;
	lrg_condition_store_set_weather (store, 0, &weather);
	lrg_condition_store_add (store, 1, &beam);
	lrg_condition_store_update (store, 10.0 * EXACT_YEAR, NULL, 0);
	before = lrg_condition_get (lrg_condition_store_look (store, 1), RUST);
	g_assert_cmpfloat (before, >, 1e-4);
	beam.place = indoors;
	lrg_condition_store_add (store, 1, &beam);
	g_assert_cmpfloat_with_epsilon (lrg_condition_get (lrg_condition_store_look (store, 1), RUST), before, 2e-6);
	for (i = 1; i < 100; i++)
		lrg_condition_store_update (store, 10.0 * EXACT_YEAR + i * 3600.0, NULL, 0);
	g_assert_cmpfloat_with_epsilon (lrg_condition_get (lrg_condition_store_look (store, 1), RUST), before, 2e-6);
}

/* Two blows, the second when somebody has come near and more is awake than an update
 * gets through: both count. */
static void
test_blows (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) shape = lrg_condition_surface_new_grid (64, 64, 0.8, 0.8);
	g_autoptr(LrgConditionStore)   store = lrg_condition_store_new (kinds, 0.0);
	const gfloat                   eye[3] = { 0.0f, 0.0f, 1.0f };
	guint                          i;

	for (i = 0; i < 400; i++)
	{
		LrgConditionThing thing = thing_of (shape, "mild-steel", 5e-3, NULL);

		lrg_condition_store_add (store, i, &thing);
		g_assert_cmpfloat (lrg_condition_store_happen (store, i, WEAR, somewhere, 0.1, 1e-5), >, 0.0);
	}
	for (i = 1; i < 300; i++)
		lrg_condition_store_update (store, i * 0.1, NULL, 0);
	for (i = 0; i < 400; i++)
		(void) lrg_condition_store_happen (store, i, WEAR, somewhere, 0.1, 2e-5);
	lrg_condition_store_update (store, 30.01, eye, 3);
	for (i = 0; i < 400; i++)
		(void) lrg_condition_store_happen (store, i, WEAR, somewhere, 0.1, 3e-5);
	for (i = 0; i < 400; i++)
		g_assert_cmpfloat_with_epsilon (total (lrg_condition_store_look (store, i), WEAR), 6e-5, 0.05e-5);
}

/* Who saves in the middle of a splash still tells the others how it came out; and who
 * comes in the middle of it has it too. */
static void
test_save_in_the_middle (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) shape = lrg_condition_surface_new_grid (64, 64, 0.8, 0.8);
	const gfloat                   eye[3] = { 0.0f, 0.0f, 1.0f };
	guint                          saves;

	for (saves = 0; saves < 2; saves++)
	{
		g_autoptr(LrgConditionStore) host = lrg_condition_store_new (kinds, 0.0);
		g_autoptr(LrgConditionStore) late = lrg_condition_store_new (kinds, 0.0);
		const LrgConditionThing      thing = thing_of (shape, "cotton", 4e-4, NULL);
		g_autoptr(GBytes)            joined = NULL;
		guint64                      since = 0;
		guint                        settled = 0;
		guint                        i;

		lrg_condition_store_add (host, 1, &thing);
		lrg_condition_store_add (late, 1, &thing);
		(void) lrg_condition_store_happen (host, 1, FILM, somewhere, 0.1, 0.05);
		for (i = 1; i <= 10; i++)
			lrg_condition_store_update (host, i * 0.05, eye, 3);
		if (saves == 1)
		{
			g_autoptr(GBytes) save = lrg_condition_store_save (host);

			g_assert_nonnull (save);
		}
		joined = lrg_condition_store_write_around (host, eye, 100.0, &since);
		lrg_condition_store_update (late, 0.5, eye, 3);
		g_assert_true (lrg_condition_store_apply (late, joined, NULL));
		for (i = 11; i <= 200; i++)
		{
			g_autoptr(GBytes) news = NULL;

			lrg_condition_store_update (host, i * 0.05, eye, 3);
			lrg_condition_store_update (late, i * 0.05, eye, 3);
			news = lrg_condition_store_write_news (host, eye, 100.0, &since);
			if (news != NULL)
			{
				settled += *(const gchar *) g_bytes_get_data (news, NULL) == 'C' ? 1 : 0;
				g_assert_true (lrg_condition_store_apply (late, news, NULL));
			}
		}
		g_assert_cmpuint (settled, ==, 1);
		{
			const LrgCondition *a = lrg_condition_store_look (host, 1);
			const LrgCondition *b = lrg_condition_store_look (late, 1);

			g_test_message ("water: %.2f and %.2f g", 1e3 * (total (a, WATER) + total (a, FILM)), 1e3 * (total (b, WATER) + total (b, FILM)));
			g_assert_cmpfloat_with_epsilon (total (a, WATER) + total (a, FILM), total (b, WATER) + total (b, FILM), 0.05 * 0.05);
		}
	}
}

/* A raised arm in a store: the water runs to the shoulder; and a thing that moves is
 * seen from where it is. */
static void
test_held (void)
{
	g_autoptr(LrgConditionKinds)    kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface)  arm = lrg_condition_surface_new_grid (16, 96, 0.1, 0.6);
	g_autoptr(LrgConditionStore)    store = lrg_condition_store_new (kinds, 0.0);
	g_autoptr(LrgConditionSettings) settings = lrg_condition_settings_new ();
	g_autoptr(LrgConditionSettings) same = NULL;
	const gfloat                    raised[16] = { 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1 };
	const gfloat                    at[3] = { 0.05f, -0.3f, 0.0f };
	const gfloat                    eye[3] = { 0.0f, 0.0f, 0.5f };
	const gfloat                    away[3] = { 0.0f, 0.0f, 1e4f };
	guint                           id;
	guint                           i;

	g_object_set (settings, "kinds", "water", NULL);
	same = lrg_condition_settings_copy (settings);
	lrg_condition_store_set_settings (store, same);
	g_assert_true (lrg_condition_store_get_settings (store) == same);
	g_assert_true (lrg_condition_store_get_kinds (store) == kinds);
	g_assert_true (lrg_condition_settings_has_kind (same, "water"));
	for (id = 0; id < 2; id++)
	{
		const LrgConditionThing thing = thing_of (arm, "skin", 5e-3, NULL);

		lrg_condition_store_add (store, id, &thing);
	}
	lrg_condition_store_set_pose (store, 1, raised, 1, NULL);
	lrg_condition_store_update (store, 0.01, eye, 3);
	for (id = 0; id < 2; id++)
		(void) lrg_condition_store_happen (store, id, FILM, at, 0.03, 0.002);
	for (i = 1; i <= 100; i++)
		lrg_condition_store_update (store, 0.01 + i * 0.05, eye, 3);
	for (id = 0; id < 2; id++)
	{
		const LrgCondition *seen = lrg_condition_store_look (store, id);
		gdouble             upper = 0.0;
		gdouble             lower = 0.0;

		for (i = 0; i < lrg_condition_surface_get_n_cells (arm); i++)
		{
			gfloat p[3];

			(void) lrg_condition_surface_get_cell (arm, i, p, NULL);
			if (p[1] > -0.25f)
				upper += lrg_condition_get_at (seen, FILM, i);
			else if (p[1] < -0.35f)
				lower += lrg_condition_get_at (seen, FILM, i);
		}
		if (id == 0)
			g_assert_cmpfloat (lower, >, 10.0 * upper + 0.1);
		else
			g_assert_cmpfloat (upper, >, 10.0 * lower + 0.1);
	}
	lrg_condition_store_move (store, 1, away);
	for (i = 1; i <= 600; i++)
		lrg_condition_store_update (store, 6.0 + i * 0.05, eye, 3);
	{
		LrgConditionStats stats;

		lrg_condition_store_get_stats (store, &stats);
		g_assert_cmpuint (stats.awake, ==, 1);
	}
}

static void
on_saved (GObject      *source,
          GAsyncResult *result,
          gpointer      user_data)
{
	*(GBytes **) user_data = lrg_condition_store_save_finish (LRG_CONDITION_STORE (source), result, NULL);
}

/* A save on another thread is the world of the moment it was asked for.  Any one bit
 * that is another is noticed, and so is an end that is missing. */
static void
test_saves (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) shape = lrg_condition_surface_new_grid (32, 32, 0.8, 0.8);
	g_autoptr(LrgConditionStore)   store = lrg_condition_store_new (kinds, 0.0);
	g_autoptr(LrgConditionStore)   other = lrg_condition_store_new (kinds, 0.0);
	g_autoptr(GBytes)              now = NULL;
	g_autoptr(GBytes)              later = NULL;
	const guint8                  *data;
	gsize                          size;
	gsize                          i;
	guint                          bit;

	for (i = 0; i < 12; i++)
	{
		const LrgConditionThing thing = thing_of (i % 2 == 0 ? shape : NULL, i % 3 == 0 ? "oak" : "cotton", 4e-3, NULL);

		lrg_condition_store_add (store, (guint32) i, &thing);
		(void) lrg_condition_store_happen (store, (guint32) i, FILM, somewhere, 0.1, 0.05);
		lrg_condition_store_add_layer (store, (guint32) i, i % 7, somewhere, 0.1, 0.01, 1.0);
	}
	lrg_condition_store_update (store, 30.0, NULL, 0);
	now = lrg_condition_store_save (store);
	lrg_condition_store_save_async (store, NULL, on_saved, &later);
	/* the world goes on */
	for (i = 0; i < 12; i++)
		(void) lrg_condition_store_happen (store, (guint32) i, WEAR, somewhere, 0.1, 1e-5);
	while (later == NULL)
		(void) g_main_context_iteration (NULL, TRUE);
	g_assert_true (g_bytes_equal (now, later));
	g_assert_true (lrg_condition_store_load (other, later, NULL));

	data = g_bytes_get_data (now, &size);
	for (i = 0; i < size; i++)
	{
		g_autoptr(GBytes) cut = g_bytes_new (data, i);

		g_assert_false (lrg_condition_store_load (other, cut, NULL));
		for (bit = 0; bit < 8; bit++)
		{
			guint8           *copy = g_memdup2 (data, size);
			g_autoptr(GBytes) wrong = g_bytes_new_take (copy, size);

			copy[i] ^= (guint8) (1u << bit);
			g_assert_false (lrg_condition_store_load (other, wrong, NULL));
		}
	}
}

/* A budget of nearly nothing: it is kept, and the world goes on.  Many things met at
 * once get their detail one after the other. */
static void
test_budgets (void)
{
	g_autoptr(LrgConditionKinds)    kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface)  shape = lrg_condition_surface_new_grid (64, 64, 0.8, 0.8);
	g_autoptr(LrgConditionStore)    store = lrg_condition_store_new (kinds, 0.0);
	g_autoptr(LrgConditionSettings) settings = lrg_condition_settings_new ();
	const guint                     blood = (guint) lrg_condition_kinds_find_layer (kinds, "blood");
	const gfloat                    near_by[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat                    far_off[3] = { 0.0f, 0.0f, 1e5f };
	LrgConditionStats               stats;
	guint                           most = 0;
	guint                           fine = 0;
	guint                           i;

	g_object_set (settings, "budget-waking", 4096.0, NULL);
	lrg_condition_store_set_settings (store, settings);
	for (i = 0; i < 60; i++)
	{
		const LrgConditionThing thing = thing_of (shape, "cotton", 4e-4, NULL);

		lrg_condition_store_add (store, i, &thing);
	}
	lrg_condition_store_update (store, 0.1, near_by, 3);
	for (i = 0; i < 60; i++)
		lrg_condition_store_add_layer (store, i, blood, somewhere, 0.1, 0.002, 0.0);
	for (i = 1; i < 100; i++)
		lrg_condition_store_update (store, 0.1 + i * 0.1, near_by, 3);
	for (i = 1; i < 100; i++)
		lrg_condition_store_update (store, 10.0 + i, far_off, 3);
	lrg_condition_store_get_stats (store, &stats);
	g_assert_cmpuint (stats.awake, ==, 0);
	/* all sixty within a second and a half, two in a frame at most */
	for (i = 1; i <= 90; i++)
	{
		guint before = stats.awake;

		lrg_condition_store_update (store, 110.0 + i / 60.0, near_by, 3);
		lrg_condition_store_get_stats (store, &stats);
		most = MAX (most, stats.awake - before);
	}
	for (i = 0; i < 60; i++)
		fine += lrg_condition_get_detail (lrg_condition_store_look (store, i)) == 4096 ? 1 : 0;
	g_test_message ("%u woken in a frame at most, %u of 60 fine after 90 frames", most, fine);
	g_assert_cmpuint (most, <=, 2);
	g_assert_cmpuint (fine, ==, 60);

	/* now next to no memory */
	g_object_set (settings, "budget-bytes", 500.0, NULL);
	lrg_condition_store_set_settings (store, settings);
	for (i = 1; i < 200; i++)
		lrg_condition_store_update (store, 120.0 + i, far_off, 3);
	lrg_condition_store_get_stats (store, &stats);
	g_assert_cmpuint (stats.memory_bytes, <=, 500 + 20 * stats.remembered);
	for (i = 0; i < 60; i++)
		g_assert_true (isfinite (lrg_condition_get_layer (lrg_condition_store_look (store, i), 0, -1, NULL, NULL)));
}

/* The store itself, with all that it can have. */
static void
with_all (gconstpointer data)
{
	say ("soaking, decay, heat, breaking");
	((void (*) (void)) (gpointer) data) ();
	say ("");
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/condition-switch/settings", test_settings);
	g_test_add_func ("/condition-switch/off", test_off);
	g_test_add_func ("/condition-switch/each-alone", test_each_alone);
	g_test_add_func ("/condition-switch/speeds", test_speeds);
	g_test_add_func ("/condition-switch/level", test_level);
	g_test_add_func ("/condition-switch/same-name", test_same_name);
	g_test_add_func ("/condition-switch/second-weather", test_second_weather);
	g_test_add_func ("/condition-switch/save-of-nothing", test_save_of_nothing);
	g_test_add_func ("/condition-switch/store-goes-back", test_store_goes_back);
	g_test_add_data_func ("/condition-switch/moved", (gconstpointer) test_moved, with_all);
	g_test_add_data_func ("/condition-switch/blows", (gconstpointer) test_blows, with_all);
	g_test_add_data_func ("/condition-switch/save-in-the-middle", (gconstpointer) test_save_in_the_middle, with_all);
	g_test_add_data_func ("/condition-switch/held", (gconstpointer) test_held, with_all);
	g_test_add_data_func ("/condition-switch/saves", (gconstpointer) test_saves, with_all);
	g_test_add_data_func ("/condition-switch/budgets", (gconstpointer) test_budgets, with_all);
	return g_test_run ();
}
