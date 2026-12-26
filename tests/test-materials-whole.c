/* test-materials-whole.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * fixtures/materials-whole.rlevel, a room with something for each part of the material
 * system: every switch with every other one, all of them for ten minutes and for ten
 * years, over a save, one level after another, and a level that goes while threads work.
 */

#include <glib/gstdio.h>
#include <libregnum.h>
#include <string.h>

#define STEP (1.0f / 60.0f)

static gchar *
level_text (const gchar *parts,
            const gchar *drop)
{
	g_autofree gchar   *text = NULL;
	g_autofree gchar   *file = g_test_build_filename (G_TEST_DIST, "fixtures", "materials-whole.rlevel", NULL);
	g_autoptr(GString)  out = g_string_new (NULL);
	g_auto(GStrv)       lines = NULL;
	g_autoptr(GError)   error = NULL;
	guint               i;

	g_assert_true (g_file_get_contents (file, &text, NULL, &error));
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		if (drop != NULL && strstr (lines[i], drop) != NULL)
			continue;
		if (g_str_has_prefix (lines[i], "materials:"))
		{
			if (parts != NULL)
				g_string_append_printf (out, "materials: {%s}\n", parts);
			continue;
		}
		g_string_append_printf (out, "%s\n", lines[i]);
	}
	return g_string_free (g_steal_pointer (&out), FALSE);
}

static LrgLevel *
read_level (const gchar *text)
{
	g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	LrgLevel                     *level = lrg_level_serializer_load_from_data (reader, text, -1, &error);

	g_assert_no_error (error);
	return level;
}

/* beside the original, so that what it names is found */
static void
fill (LrgWorld3D  *world,
      const gchar *parts,
      const gchar *drop)
{
	g_autofree gchar    *dir = g_test_build_filename (G_TEST_DIST, "fixtures", NULL);
	g_autofree gchar    *text = level_text (parts, drop);
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;

	level = read_level (text);
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, &error));
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
}

static LrgWorld3D *
open_whole (const gchar *parts,
            const gchar *drop)
{
	LrgWorld3D *world = lrg_world3d_new ();

	fill (world, parts, drop);
	return world;
}

static gpointer
part_of (LrgWorld3D  *world,
         const gchar *name,
         GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return lrg_entity3d_get_component (entity, type);
}

static void
run (LrgWorld3D *world,
     guint       steps)
{
	for (; steps > 0; steps--)
		lrg_world3d_step (world, STEP);
}

/* nothing is nowhere */
static void
look_round (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) bodies = lrg_world3d_get_components_of_type (world, LRG_TYPE_RIGID_BODY_COMPONENT);
	guint                i, k;

	for (i = 0; i < bodies->len; i++)
	{
		LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (bodies, i));
		gfloat       m[16];

		lrg_entity3d_get_world_matrix (entity, m);
		for (k = 0; k < 16; k++)
			if (!isfinite (m[k]) || fabsf (m[k]) > 20.0f)
				g_error ("\"%s\" is at %g %g %g", lrg_entity3d_get_name (entity), m[12], m[13], m[14]);
	}
}

/* where all bodies are, all the way */
static gchar *
sum_of (LrgWorld3D *world,
        guint       steps)
{
	g_autoptr(GChecksum) sum = g_checksum_new (G_CHECKSUM_SHA256);
	g_autoptr(GPtrArray) bodies = lrg_world3d_get_components_of_type (world, LRG_TYPE_RIGID_BODY_COMPONENT);
	guint                i, k;

	for (i = 0; i < steps; i++)
	{
		if (i == 10)
		{
			LrgAirGunComponent *gun = part_of (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT);

			(void) lrg_air_gun_component_fire (gun, 1, 0.0);
		}
		lrg_world3d_step (world, STEP);
		for (k = 0; k < bodies->len; k++)
		{
			gfloat m[16];

			lrg_entity3d_get_world_matrix (lrg_component_get_entity (g_ptr_array_index (bodies, k)), m);
			g_checksum_update (sum, (const guchar *) m, sizeof m);
		}
	}
	look_round (world);
	return g_strdup (g_checksum_get_string (sum));
}

/* ==========================================================================
 * Two by two
 * ========================================================================== */

/* Every part of the engine with every other one.  Two that both leave everything where it
 * is when they are alone do so together too, and nothing gets lost with any two. */
static void
test_pairs (void)
{
	g_auto(GStrv)     names = lrg_substance_part_list ();
	const guint       n = g_strv_length (names);
	g_autofree gchar *off = NULL;
	g_autoptr(GPtrArray) alone = g_ptr_array_new_with_free_func (g_free);
	guint             i, k;

	g_assert_cmpuint (n, >=, 16);
	{
		g_autoptr(LrgWorld3D) world = open_whole (NULL, "air3d");
		g_autoptr(LrgWorld3D) said = open_whole ("all: off", "air3d");
		g_autofree gchar     *other = NULL;

		off = sum_of (world, 45);
		other = sum_of (said, 45);
		g_assert_cmpstr (off, ==, other);
	}
	for (i = 0; i < n; i++)
	{
		g_autofree gchar     *line = g_strdup_printf ("%s: on", names[i]);
		g_autoptr(LrgWorld3D) world = open_whole (line, "air3d");

		g_ptr_array_add (alone, sum_of (world, 45));
		g_test_message ("%s: %s", names[i], g_str_equal (g_ptr_array_index (alone, i), off) ? "all is where it was" : "things go elsewhere");
	}
	for (i = 0; i < n; i++)
		for (k = i + 1; k < n; k++)
		{
			g_autofree gchar     *line = g_strdup_printf ("%s: on, %s: on", names[i], names[k]);
			g_autoptr(LrgWorld3D) world = open_whole (line, "air3d");
			g_autofree gchar     *both = sum_of (world, 45);

			if (g_str_equal (g_ptr_array_index (alone, i), off) && g_str_equal (g_ptr_array_index (alone, k), off) && !g_str_equal (both, off))
				g_error ("%s and %s: each of them leaves all where it is, both do not", names[i], names[k]);
		}
}

/* The components of each thing the other way round in the file: all goes the same way. */
static void
test_order (void)
{
	g_autofree gchar     *dir = g_test_build_filename (G_TEST_DIST, "fixtures", NULL);
	g_autofree gchar     *text = level_text ("all: on", "air3d");
	g_auto(GStrv)         lines = g_strsplit (text, "\n", -1);
	g_autofree gchar     *turned = NULL;
	gchar                *sums[2];
	guint                 i, k, end;

	for (i = 0; lines[i] != NULL; i = MAX (end, i + 1))
	{
		for (end = i; lines[end] != NULL && g_str_has_prefix (lines[end], "      - {type:"); end++)
			;
		for (k = 0; k < (end - i) / 2; k++)
		{
			gchar *line = lines[i + k];

			lines[i + k] = lines[end - 1 - k];
			lines[end - 1 - k] = line;
		}
	}
	turned = g_strjoinv ("\n", lines);
	g_assert_cmpstr (turned, !=, text);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgLevel)   level = read_level (i == 0 ? text : turned);
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(GError)     error = NULL;

		g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, &error));
		lrg_world3d_ensure_physics (world);
		sums[i] = sum_of (world, 120);
	}
	g_assert_cmpstr (sums[0], ==, sums[1]);
	g_free (sums[0]);
	g_free (sums[1]);
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

/* Those that say they can be saved, held: what is loaded into one may take others away. */
static GPtrArray *
saveables_of (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_COMPONENT);
	GPtrArray           *out = g_ptr_array_new_with_free_func (g_object_unref);
	guint                i;

	for (i = 0; i < all->len; i++)
		if (LRG_IS_SAVEABLE (g_ptr_array_index (all, i)))
			g_ptr_array_add (out, g_object_ref (g_ptr_array_index (all, i)));
	return out;
}

/* All that says it can be saved. */
static gchar *
save (LrgWorld3D *world)
{
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(GPtrArray)      all = saveables_of (world);
	g_autoptr(GError)         error = NULL;
	gchar                    *text;
	guint                     i;

	for (i = 0; i < all->len; i++)
	{
		LrgSaveable *it = g_ptr_array_index (all, i);

		lrg_save_context_begin_section (context, lrg_saveable_get_save_id (it));
		g_assert_true (lrg_saveable_save (it, context, &error));
		g_assert_no_error (error);
		lrg_save_context_end_section (context);
	}
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	return text;
}

static void
load (LrgWorld3D  *world,
      const gchar *text)
{
	g_autoptr(GPtrArray)      all = saveables_of (world);
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_load (text, &error);
	guint                     i;

	g_assert_no_error (error);
	for (i = 0; i < all->len; i++)
	{
		LrgSaveable *it = g_ptr_array_index (all, i);

		if (!lrg_save_context_enter_section (context, lrg_saveable_get_save_id (it)))
			continue;
		g_assert_true (lrg_saveable_load (it, context, &error));
		g_assert_no_error (error);
		lrg_save_context_leave_section (context);
	}
}

/* ==========================================================================
 * All of them
 * ========================================================================== */

#define ALL "all: on"

static void
test_ten_minutes (void)
{
	const guint           minutes = g_test_slow () ? 10 : 1;
	g_autoptr(LrgWorld3D) world = open_whole (ALL, NULL);
	g_autoptr(GTimer)     timer = g_timer_new ();
	LrgWeightComponent   *crate = part_of (world, "Crate", LRG_TYPE_WEIGHT_COMPONENT);
	gdouble               mass;
	guint                 i;

	lrg_air_component_set_offline (lrg_air_component_find (world), TRUE);
	(void) lrg_air_component_prepare (lrg_air_component_find (world));
	run (world, 60);
	mass = lrg_weight_component_get_mass (crate);
	for (i = 0; i < minutes; i++)
	{
		LrgAirGunComponent *gun = part_of (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT);

		lrg_air_gun_component_reload (gun);
		(void) lrg_air_gun_component_fire (gun, 1, 0.0);
		g_object_set (part_of (world, "Truck", LRG_TYPE_VEHICLE_COMPONENT), "throttle", i % 2 == 0 ? 0.3f : 0.0f, "steering", 1.0f, NULL);
		run (world, 3600);
		look_round (world);
		g_test_message ("minute %u: %.1f s, crate %.2f kg", i + 1, g_timer_elapsed (timer, NULL), lrg_weight_component_get_mass (crate));
	}
	/* a crate of water stands there and weighs what it did, but for what the wood drinks */
	g_assert_cmpfloat (fabs (lrg_weight_component_get_mass (crate) - mass), <, 0.05 * mass);
}

/* what ten years make of the room, over @saves saves */
static void
ten_years (guint    saves,
           gdouble *out)
{
	LrgWorld3D *world = open_whole (ALL ", heat: off, change: off", "air3d");
	const guint years = 10;
	guint       i;

	for (i = 0; i < years; i++)
	{
		g_object_set (part_of (world, "Weather", LRG_TYPE_CONDITION_WORLD_COMPONENT), "speed", (gdouble) LRG_YEAR, NULL);
		g_object_set (part_of (world, "Shelf", LRG_TYPE_AGEING_COMPONENT), "years-per-second", 1.0, NULL);
		g_object_set (part_of (world, "Gate", LRG_TYPE_AGEING_COMPONENT), "years-per-second", 1.0, NULL);
		run (world, 60);
		look_round (world);
		if (i == 4)
			g_assert_cmpfloat (lrg_condition_component_happen (part_of (world, "Gate", LRG_TYPE_CONDITION_COMPONENT), LRG_CONDITION_RUST, NULL, 0.0, 1e-3), >, 0.0);
		if (saves > 0 && i % MAX (years / (saves + 1), 1u) == years / (saves + 1) - 1u && i + 1 < years)
		{
			g_autofree gchar *text = save (world);
			LrgWorld3D       *next = open_whole (ALL ", heat: off, change: off", "air3d");

			/* it has to be there before it can be told */
			run (next, 1);
			load (next, text);
			g_object_unref (world);
			world = next;
		}
	}
	out[0] = lrg_ageing_get_thickness (lrg_ageing_component_get_ageing (part_of (world, "Shelf", LRG_TYPE_AGEING_COMPONENT)));
	out[1] = lrg_ageing_get_thickness (lrg_ageing_component_get_ageing (part_of (world, "Gate", LRG_TYPE_AGEING_COMPONENT)));
	out[2] = lrg_weight_component_get_mass (part_of (world, "Gate", LRG_TYPE_WEIGHT_COMPONENT));
	out[3] = lrg_weight_component_get_mass (part_of (world, "Crate", LRG_TYPE_WEIGHT_COMPONENT));
	{
		LrgConditionStore  *store = lrg_condition_world_component_get_store (part_of (world, "Weather", LRG_TYPE_CONDITION_WORLD_COMPONENT));
		const LrgCondition *gate = lrg_condition_component_get_condition (part_of (world, "Gate", LRG_TYPE_CONDITION_COMPONENT));

		out[4] = lrg_condition_get (gate, (guint) lrg_condition_kinds_find_channel (lrg_condition_store_get_kinds (store), LRG_CONDITION_RUST));
	}
	g_object_unref (world);
}

static void
test_ten_years (void)
{
	gdouble straight[5], saved[5];
	guint   i;

	ten_years (0, straight);
	ten_years (3, saved);
	for (i = 0; i < 5; i++)
	{
		g_test_message ("%g, over saves %g", straight[i], saved[i]);
		g_assert_true (isfinite (straight[i]) && straight[i] > 0.0);
		g_assert_cmpfloat (fabs (saved[i] - straight[i]), <=, 0.01 * straight[i]);
	}
	/* the shelf is of oak and not of the steel an ageing3d is of when nobody says a word */
	g_assert_cmpfloat (straight[0], <, 0.03);
	g_assert_cmpfloat (straight[0], >, 0.02);
}

/* ==========================================================================
 * Two levels
 * ========================================================================== */

static void
test_one_after_another (void)
{
	g_autoptr(LrgWorld3D) fresh = open_whole (NULL, "air3d");
	g_autofree gchar     *first = sum_of (fresh, 45);
	g_autoptr(LrgWorld3D) world = NULL;
	guint                 i;

	/* a world of its own, after one in which all was on */
	{
		g_autoptr(LrgWorld3D) before = open_whole (ALL, "air3d");

		run (before, 60);
	}
	{
		g_autoptr(LrgWorld3D) after = open_whole (NULL, "air3d");
		g_autofree gchar     *sum = sum_of (after, 45);

		g_assert_cmpstr (sum, ==, first);
	}
	/* the same world, emptied: what the first said and went through is over */
	world = open_whole (ALL, "air3d");
	for (i = 0; i < 60; i++)
	{
		LrgConditionComponent *wet = part_of (world, "Crate", LRG_TYPE_CONDITION_COMPONENT);

		if (i == 30)
			g_assert_cmpfloat (lrg_condition_component_happen (wet, LRG_CONDITION_WATER, NULL, 0.0, 2.0), >, 0.0);
		lrg_world3d_step (world, STEP);
	}
	lrg_world3d_clear (world);
	fill (world, NULL, "air3d");
	g_assert_false (lrg_substance_part_is_on (G_OBJECT (world), "weight"));
	run (world, 10);
	g_assert_null (lrg_condition_world_component_get_store (part_of (world, "Weather", LRG_TYPE_CONDITION_WORLD_COMPONENT)));
	look_round (world);
	lrg_world3d_clear (world);
	fill (world, "soaking: on, weight: on", "air3d");
	run (world, 10);
	{
		LrgConditionStore  *store = lrg_condition_world_component_get_store (part_of (world, "Weather", LRG_TYPE_CONDITION_WORLD_COMPONENT));
		const LrgCondition *crate = lrg_condition_component_get_condition (part_of (world, "Crate", LRG_TYPE_CONDITION_COMPONENT));

		g_assert_nonnull (store);
		g_assert_cmpfloat (crate != NULL ? lrg_condition_get (crate, (guint) lrg_condition_kinds_find_channel (lrg_condition_store_get_kinds (store), LRG_CONDITION_WATER)) : 0.0, <, 1e-3);
	}
}

/* What a project says beside "materials:" holds for its own levels, wherever the engine
 * takes its files from, and for no level of another project. */
static void
test_projects (void)
{
	g_autofree gchar     *root = g_dir_make_tmp ("whole-XXXXXX", NULL);
	g_autofree gchar     *file = g_build_filename (root, "project.ryaml", NULL);
	g_autofree gchar     *text = level_text ("soaking: on, breaking: on", "air3d");
	g_autoptr(LrgLevel)   level = NULL;
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(LrgWorld3D) other = NULL;
	g_autoptr(GError)     error = NULL;
	LrgConditionStore    *store;
	gdouble               value;

	/* what code has set stays while projects have no block of it */
	g_object_set (lrg_weight_settings_get_project (), "push-scale", 3.0, NULL);
	g_assert_true (g_file_set_contents (file, "project:\n  name: p\nmaterials:\n  weight: on\n", -1, &error));
	level = read_level (text);
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, root, &error));
	g_assert_true (lrg_substance_part_is_on (G_OBJECT (world), "weight"));
	g_object_get (lrg_weight_settings_get_project (), "push-scale", &value, NULL);
	g_assert_cmpfloat (value, ==, 3.0);

	g_assert_true (g_file_set_contents (file, "project:\n  name: p\nmaterials:\n  weight: on\nweight:\n  weight-scale: 2\ncondition:\n  drip-time: 7\nfailure:\n  constants:\n    crack-most: 5\nwounds:\n  color: \"#40c040\"\n", -1, &error));
	lrg_world3d_clear (world);
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, root, &error));
	lrg_world3d_ensure_physics (world);
	run (world, 3);
	g_object_get (lrg_weight_settings_get_project (), "weight-scale", &value, NULL);
	g_assert_cmpfloat (value, ==, 2.0);
	store = lrg_condition_world_component_get_store (part_of (world, "Weather", LRG_TYPE_CONDITION_WORLD_COMPONENT));
	g_assert_nonnull (store);
	g_object_get (lrg_condition_store_get_settings (store), "drip-time", &value, NULL);
	g_assert_cmpfloat (value, ==, 7.0);
	g_assert_nonnull (lrg_failure_settings_get_project (world));
	g_assert_cmpfloat (lrg_failure_settings_get_constant (lrg_failure_settings_get_project (world), "crack-most"), ==, 5.0);

	/* the blood of this project is green; emptied, the world is of no project */
	{
		g_autofree gchar *color = NULL;

		g_assert_nonnull (lrg_wound_settings_get_project_of (world));
		g_object_get (lrg_wound_settings_get_project_of (world), "color", &color, NULL);
		g_assert_cmpstr (color, ==, "#40c040");
		lrg_world3d_clear (world);
		g_assert_null (lrg_wound_settings_get_project_of (world));
	}

	/* a level that belongs to nobody */
	other = open_whole ("weight: on", "air3d");
	g_assert_null (lrg_failure_settings_get_project (other));
	g_assert_null (lrg_wound_settings_get_project_of (other));
	g_object_get (lrg_weight_settings_get_project (), "weight-scale", &value, NULL);
	g_assert_cmpfloat (value, ==, 1.0);
	(void) g_unlink (file);
	(void) g_rmdir (root);
}

/* A level that goes while the air is worked out on other threads and a save is written. */
static void
on_saved (GObject      *source,
          GAsyncResult *result,
          gpointer      user_data)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) bytes = lrg_condition_store_save_finish (LRG_CONDITION_STORE (source), result, &error);

	g_assert_no_error (error);
	g_assert_cmpuint (g_bytes_get_size (bytes), >, 0);
	(*(guint *) user_data)++;
}

static void
test_closed_at_work (void)
{
	guint saved = 0;
	guint asked = 0;
	guint i;

	for (i = 0; i < 6; i++)
	{
		LrgWorld3D        *world = open_whole (ALL, NULL);
		LrgConditionStore *store;

		g_object_set (lrg_air_component_find (world), "background", TRUE, NULL);
		run (world, 5 + 7 * i);
		(void) lrg_air_gun_component_fire (part_of (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), 3, 0.0);
		run (world, 2);
		store = lrg_condition_world_component_get_store (part_of (world, "Weather", LRG_TYPE_CONDITION_WORLD_COMPONENT));
		g_assert_nonnull (store);
		lrg_condition_store_save_async (store, NULL, on_saved, &saved);
		asked++;
		if (i % 2 == 0)
			lrg_world3d_clear (world);
		g_object_unref (world);
	}
	while (saved < asked)
		(void) g_main_context_iteration (NULL, TRUE);
}

/* Things that are struck again, switched, told otherwise and taken away in the frames in
 * which their marks are made on other threads and a save of what they went through is
 * written; and a file of a material that changes meanwhile. */
static void
test_changed_at_work (void)
{
	static const gchar *const walls[] = { "North wall", "West wall", "East wall", "Drum", "Gate", "Slope" };
	g_autoptr(LrgWorld3D)     world = open_whole (ALL, "air3d");
	LrgConditionStore        *store;
	guint                     saved = 0, asked = 0;
	guint                     i;

	run (world, 3);
	store = g_object_ref (lrg_condition_world_component_get_store (part_of (world, "Weather", LRG_TYPE_CONDITION_WORLD_COMPONENT)));
	for (i = 0; i < 60; i++)
	{
		const gchar  *name = walls[i % G_N_ELEMENTS (walls)];
		LrgEntity3D  *entity = lrg_world3d_find_by_name (world, name);
		LrgComponent *panel = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_FAILURE_COMPONENT) : NULL;
		LrgComponent *wet = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_CONDITION_COMPONENT) : NULL;

		if (panel != NULL)
		{
			const gfloat   turn = 0.05f * (gfloat) (i % 7);
			gfloat         at[3], way[3] = { turn, 0.0f, -1.0f };
			LrgLoad        load;
			LrgFailureMark mark;

			lrg_entity3d_get_world_position (entity, at);
			at[1] += turn;
			if (i % G_N_ELEMENTS (walls) == 1 || i % G_N_ELEMENTS (walls) == 2)
			{
				way[0] = i % 6 == 1 ? -1.0f : 1.0f;
				way[2] = turn;
			}
			lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.008, 0.009, 380.0, 0.0);
			load.seed = i;
			(void) lrg_failure_component_strike (LRG_FAILURE_COMPONENT (panel), &load, at, way, &mark);
		}
		if (wet != NULL)
			(void) lrg_condition_component_happen (LRG_CONDITION_COMPONENT (wet), LRG_CONDITION_WATER, NULL, 0.0, 0.05);
		if (i % 5 == 0)
		{
			lrg_condition_store_save_async (store, NULL, on_saved, &saved);
			asked++;
		}
		if (i % 11 == 3)
			lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (world)), "breaking", 1.0 + 0.1 * i);
		if (i % 13 == 4)
			(void) lrg_substance_library_refresh (lrg_substance_library_get_default ());
		if (i == 30)
			(void) lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "West wall"));
		if (i == 41)
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "breaking", LRG_SUBSTANCE_SWITCH_OFF);
		if (i == 47)
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "breaking", LRG_SUBSTANCE_SWITCH_ON);
		lrg_world3d_step (world, STEP);
	}
	look_round (world);
	g_clear_object (&world);
	while (saved < asked)
		(void) g_main_context_iteration (NULL, TRUE);
	g_object_unref (store);
}

/* Levels and saves in which numbers and words are something else: they are told of or
 * ignored; nothing crashes, runs away or goes on for ever. */
static void
say_nothing (const gchar    *domain,
             GLogLevelFlags  level,
             const gchar    *message,
             gpointer        user_data)
{
	guint *slips = user_data;

	/* what is wrong in a file is no slip of the engine; GObject calls it one */
	if (strstr (message, "is invalid or out of range") == NULL && (level & (G_LOG_LEVEL_CRITICAL | G_LOG_LEVEL_ERROR)) != 0)
	{
		g_printerr ("%s: %s\n", domain != NULL ? domain : "", message);
		(*slips)++;
	}
}

static gchar *
spoil (const gchar *text,
       GRand       *rand,
       guint        slips)
{
	static const gchar *const odd[] = { "nan", "inf", "-inf", "1e308", "-1e308", "-1", "0", "1e-320", "4294967296", "\"\"", "[]", "{}", "oak", "\"a, b;c 5 mm,,\"", "~" };
	GString                  *out = g_string_new (text);
	guint                     i;

	for (i = 0; i < slips; i++)
	{
		gsize at = (gsize) g_rand_int_range (rand, 0, (gint32) out->len), end;

		/* the next value */
		while (at < out->len && !(out->str[at] == ':' && out->str[at + 1] == ' '))
			at++;
		if (at + 2 >= out->len)
			continue;
		at += 2;
		end = at + strcspn (out->str + at, ",}]\n");
		g_string_erase (out, (gssize) at, (gssize) (end - at));
		g_string_insert (out, (gssize) at, odd[g_rand_int_range (rand, 0, G_N_ELEMENTS (odd))]);
	}
	return g_string_free (out, FALSE);
}

static void
test_hostile (void)
{
	const guint            n = g_test_slow () ? 400 : 60;
	g_autofree gchar      *dir = g_test_build_filename (G_TEST_DIST, "fixtures", NULL);
	g_autofree gchar      *text = level_text (ALL, "air3d");
	g_autoptr(GRand)       rand = g_rand_new_with_seed (36);
	const GLogLevelFlags   fatal = g_log_set_always_fatal (G_LOG_FATAL_MASK);
	guint                  played = 0;
	guint                  slips = 0;
	guint                  i;

	g_log_set_default_handler (say_nothing, &slips);
	for (i = 0; i < n; i++)
	{
		g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
		g_autofree gchar             *other = spoil (text, rand, 1 + i % 12);
		g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (reader, other, -1, NULL);
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();

		if (level == NULL || !lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, NULL))
			continue;
		lrg_world3d_ensure_physics (world);
		run (world, 12);
		played++;
	}
	/* saves: one that is right goes on, whatever became of the numbers of another */
	{
		g_autoptr(LrgWorld3D) world = open_whole (ALL, "air3d");
		g_autofree gchar     *saved = NULL;

		run (world, 20);
		saved = save (world);
		for (i = 0; i < n; i++)
		{
			g_autofree gchar         *other = spoil (saved, rand, 1 + i % 5);
			g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_load (other, NULL);
			g_autoptr(GPtrArray)      all = saveables_of (world);
			guint                     k;

			for (k = 0; context != NULL && k < all->len; k++)
			{
				LrgSaveable *it = g_ptr_array_index (all, k);

				if (!lrg_save_context_enter_section (context, lrg_saveable_get_save_id (it)))
					continue;
				(void) lrg_saveable_load (it, context, NULL);
				lrg_save_context_leave_section (context);
			}
			run (world, 3);
		}
		load (world, saved);
		run (world, 60);
	}
	g_test_message ("%u of %u levels could be played", played, n);
	g_assert_cmpuint (played, >, n / 8);
	g_assert_cmpuint (slips, ==, 0);
	g_log_set_default_handler (g_log_default_handler, NULL);
	(void) g_log_set_always_fatal (fatal);
}

/* ==========================================================================
 * The pages
 * ========================================================================== */

typedef struct
{
	guint   n;
	gdouble loudest;
	guint   rings;         /* samples of the longest */
} Heard;

static void
on_heard (LrgAirSoundBus *bus,
          LrgAirPulse    *pulse,
          Heard          *heard)
{
	guint         n;
	const gfloat *samples = lrg_air_pulse_get_samples (pulse, &n);
	guint         i;

	(void) bus;
	heard->n++;
	heard->rings = MAX (heard->rings, n);
	for (i = 0; i < n; i++)
		heard->loudest = MAX (heard->loudest, fabs (samples[i]));
}

/* The level of docs/modules/substance/start.org has to be what the page shows, and to do
 * what it says: the bar has the weight of its steel although it is written with a
 * "physics:" block, and is heard; the log burns; without the line "materials:" nothing of
 * that is so. */
static void
test_first_level (void)
{
	const gchar      *path = "../examples/data/materials/first.rlevel";
	g_autofree gchar *file = NULL;
	g_autofree gchar *page = NULL;
	const gchar      *text;
	g_autoptr(GError) error = NULL;
	guint             on;

	g_assert_true (g_file_get_contents (path, &file, NULL, &error));
	g_assert_true (g_file_get_contents ("../docs/modules/substance/start.org", &page, NULL, &error));
	text = strstr (file, "type: level");
	g_assert_nonnull (text);
	g_assert_nonnull (strstr (page, text));
	for (on = 0; on < 2; on++)
	{
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(LrgLevel)   level = lrg_level_load_world3d (path, world, &error);
		LrgWeightComponent   *log = part_of (world, "Log", LRG_TYPE_WEIGHT_COMPONENT);
		LrgDynamicsWorld     *physics;
		Heard                 heard = { 0, 0.0, 0 };
		gdouble               fresh, charred;
		guint                 bar;

		g_assert_no_error (error);
		if (!on)
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), LRG_SUBSTANCE_PARTS_ALL, LRG_SUBSTANCE_SWITCH_OFF);
		physics = lrg_world3d_ensure_physics (world);
		g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_heard), &heard);
		run (world, 60);
		bar = lrg_rigid_body_component_get_body_id (part_of (world, "Bar", LRG_TYPE_RIGID_BODY_COMPONENT));
		fresh = lrg_weight_component_get_mass (log);
		g_assert_cmpfloat_with_epsilon (lrg_dynamics_world_get_mass (physics, bar), on ? 0.6 * 0.02 * 0.04 * 7850.0 : 1.0, 0.01);
		run (world, 60 * 40);
		g_object_get (log, "charred", &charred, NULL);
		g_test_message ("%s: %u sounds, the loudest %.1f Pa, the longest %.2f s; the log %.2f kg, then %.2f, %.1f mm charred", on ? "on" : "off", heard.n, heard.loudest,
		                heard.rings / 48000.0, fresh, lrg_weight_component_get_mass (log), 1e3 * charred);
		if (on)
		{
			g_assert_cmpfloat (heard.rings / 48000.0, >, 0.5);
			g_assert_cmpfloat (charred, >, 0.001);
			g_assert_cmpfloat (lrg_weight_component_get_mass (log), <, 0.98 * fresh);
		}
		else
			g_assert_cmpfloat (charred, ==, 0.0);
		g_signal_handlers_disconnect_by_func (lrg_air_sound_bus_get (world), on_heard, &heard);
	}
}

/* What was typed beside "physics:" wins, what the editor wrote there because it has to
 * write something does not. */
static void
test_typed (void)
{
	static const struct { const gchar *mass; gdouble weighs; } blocks[] = { { "", 0.0 }, { "mass: 1.0, friction: 0.5, restitution: 0.0, ", 0.0 }, { "mass: 12, ", 12.0 } };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (blocks); i++)
	{
		g_autofree gchar *text = g_strdup_printf ("type: level\nname: t\nmaterials: {weight: on}\nnodes:\n  - name: Thing\n"
		                                          "    physics: {body: dynamic, %sshapes: [{kind: box, half_extents: [0.25, 0.25, 0.25]}]}\n"
		                                          "    components: [{type: weight3d, props: {made-of: oak}}]\n", blocks[i].mass);
		g_autoptr(LrgLevel)   level = read_level (text);
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(GError)     error = NULL;
		gdouble               mass;

		g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
		lrg_world3d_ensure_physics (world);
		run (world, 2);
		mass = lrg_dynamics_world_get_mass (lrg_world3d_get_physics (world), lrg_rigid_body_component_get_body_id (part_of (world, "Thing", LRG_TYPE_RIGID_BODY_COMPONENT)));
		g_assert_cmpfloat_with_epsilon (mass, i < 2 ? lrg_substance_get (lrg_substance_library_get (lrg_substance_library_get_default (), "oak", NULL), lrg_substance_property_find ("density")) / 8.0 : blocks[i].weighs, 0.1);
	}
}

/* the table of docs/modules/substance/index.org says what the engine says */
static void
test_costs (void)
{
	g_auto(GStrv)     names = lrg_substance_part_list ();
	g_autofree gchar *page = NULL;
	guint             i;

	g_assert_true (g_file_get_contents ("../docs/modules/substance/index.org", &page, NULL, NULL));
	for (i = 0; names[i] != NULL; i++)
	{
		g_autofree gchar *cost = lrg_substance_part_describe_cost (names[i]);
		g_autofree gchar *row = g_strdup_printf ("| =%s= | %s |", names[i], cost);

		g_assert_nonnull (cost);
		if (strstr (page, row) == NULL)
			g_error ("the page does not have: %s", row);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/materials-whole/pairs", test_pairs);
	g_test_add_func ("/materials-whole/order", test_order);
	g_test_add_func ("/materials-whole/ten-minutes", test_ten_minutes);
	g_test_add_func ("/materials-whole/ten-years", test_ten_years);
	g_test_add_func ("/materials-whole/one-after-another", test_one_after_another);
	g_test_add_func ("/materials-whole/projects", test_projects);
	g_test_add_func ("/materials-whole/closed-at-work", test_closed_at_work);
	g_test_add_func ("/materials-whole/changed-at-work", test_changed_at_work);
	g_test_add_func ("/materials-whole/hostile", test_hostile);
	g_test_add_func ("/materials-whole/first-level", test_first_level);
	g_test_add_func ("/materials-whole/typed", test_typed);
	g_test_add_func ("/materials-whole/costs", test_costs);
	return g_test_run ();
}
