/* test-destruction-material.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructionMaterial: documented defaults, every preset, properties
 * and setters, damage arithmetic, the .rdmat round trip (every preset,
 * odd names), every parse error, files, and truncation / bit-flip fuzz
 * of documents (never a crash; failures are LRG_DESTRUCTION_ERROR).
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

/* ==========================================================================
 * Defaults and presets
 * ========================================================================== */

static void
test_defaults (void)
{
	g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new ("stone-ish");
	gdouble axis[3];
	guint8  c[4];
	guint   t;

	/* the values the header documents */
	g_assert_cmpstr (lrg_destruction_material_get_name (m), ==, "stone-ish");
	g_assert_cmpfloat (lrg_destruction_material_get_density (m), ==, 2400.0);
	g_assert_cmpfloat (lrg_destruction_material_get_tensile_strength (m), ==, 2.0e6);
	g_assert_cmpfloat (lrg_destruction_material_get_compressive_strength (m), ==, 30.0e6);
	g_assert_cmpfloat (lrg_destruction_material_get_shear_strength (m), ==, 4.0e6);
	g_assert_cmpfloat (lrg_destruction_material_get_toughness (m), ==, 200.0e3);
	g_assert_cmpfloat (lrg_destruction_material_get_hardness (m), ==, 50.0);
	g_assert_cmpfloat (lrg_destruction_material_get_blast_resistance (m), ==, 1.0);
	g_assert_cmpint (lrg_destruction_material_get_pattern (m), ==, LRG_FRACTURE_PATTERN_VORONOI);
	g_assert_cmpfloat (lrg_destruction_material_get_chunk_size (m), ==, 0.25);
	g_assert_cmpuint (lrg_destruction_material_get_hierarchy_depth (m), ==, 0);
	g_assert_false (lrg_destruction_material_get_deformable (m));
	g_assert_cmpfloat (lrg_destruction_material_get_yield_strength (m), ==, 250.0e6);
	g_assert_cmpfloat (lrg_destruction_material_get_max_deformation (m), ==, 0.1);
	g_assert_cmpint (lrg_destruction_material_get_sound (m), ==, LRG_DESTRUCTION_SOUND_STONE);
	g_assert_cmpfloat (lrg_destruction_material_get_debris_lifetime (m), ==, 20.0);
	g_assert_cmpfloat (lrg_destruction_material_get_min_debris_volume (m), ==, 1.0e-4);
	g_assert_true (lrg_destruction_material_get_leaves_cracks (m));
	g_assert_cmpfloat (lrg_destruction_material_get_friction (m), ==, 0.7);
	g_assert_cmpfloat (lrg_destruction_material_get_restitution (m), ==, 0.1);
	for (t = 0; t < LRG_DAMAGE_TYPE_COUNT; t++)
		g_assert_cmpfloat (lrg_destruction_material_get_damage_multiplier (m, t), ==, 1.0);
	lrg_destruction_material_get_grain_axis (m, axis);
	g_assert_cmpfloat (axis[1], ==, 1.0);
	lrg_destruction_material_get_debris_color (m, c);
	g_assert_cmpuint (c[3], ==, 255);
	lrg_destruction_material_get_dust_color (m, c);
	g_assert_cmpuint (c[3], ==, 150);
}

static void
test_presets (void)
{
	const gchar *const *names = lrg_destruction_material_list_presets ();
	guint n = 0;

	g_assert_nonnull (names);
	for (; names[n] != NULL; n++)
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new_preset (names[n], &error);

		g_assert_no_error (error);
		g_assert_nonnull (m);
		g_assert_cmpstr (lrg_destruction_material_get_name (m), ==, names[n]);
		/* every preset is physically sane */
		g_assert_cmpfloat (lrg_destruction_material_get_density (m), >, 100.0);
		g_assert_cmpfloat (lrg_destruction_material_get_tensile_strength (m), >, 0.0);
		g_assert_cmpfloat (lrg_destruction_material_get_compressive_strength (m), >=,
		                   lrg_destruction_material_get_tensile_strength (m) * 0.5);
		g_assert_cmpfloat (lrg_destruction_material_get_toughness (m), >, 0.0);
		g_assert_cmpfloat (lrg_destruction_material_get_chunk_size (m), >, 0.0);
		g_assert_cmpfloat (lrg_destruction_material_get_restitution (m), <=, 1.0);
	}
	g_assert_cmpuint (n, ==, 9);

	/* the families that matter for gameplay */
	{
		g_autoptr(LrgDestructionMaterial) glass = lrg_destruction_material_new_preset ("glass", NULL);
		g_autoptr(LrgDestructionMaterial) metal = lrg_destruction_material_new_preset ("metal", NULL);
		g_autoptr(LrgDestructionMaterial) wood = lrg_destruction_material_new_preset ("wood", NULL);
		g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);

		g_assert_cmpint (lrg_destruction_material_get_pattern (glass), ==, LRG_FRACTURE_PATTERN_RADIAL);
		g_assert_cmpint (lrg_destruction_material_get_sound (glass), ==, LRG_DESTRUCTION_SOUND_GLASS);
		g_assert_cmpfloat (lrg_destruction_material_get_toughness (glass), <,
		                   lrg_destruction_material_get_toughness (brick));
		g_assert_true (lrg_destruction_material_get_deformable (metal));
		g_assert_cmpfloat (lrg_destruction_material_get_max_deformation (metal), >, 0.0);
		g_assert_cmpint (lrg_destruction_material_get_pattern (wood), ==, LRG_FRACTURE_PATTERN_SPLINTER);
		g_assert_cmpfloat (lrg_destruction_material_get_damage_multiplier (wood, LRG_DAMAGE_TYPE_THERMAL), >, 1.0);
		g_assert_cmpint (lrg_destruction_material_get_pattern (brick), ==, LRG_FRACTURE_PATTERN_BRICK);
	}
}

static void
test_unknown_preset (void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new_preset ("unobtainium", &error);

	g_assert_null (m);
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
}

/* ==========================================================================
 * Properties, setters, arithmetic
 * ========================================================================== */

static void
count_notify (GObject    *object,
              GParamSpec *pspec,
              gpointer    user_data)
{
	(*(guint *) user_data)++;
}

static void
test_properties (void)
{
	g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new ("p");
	g_autofree gchar *name = NULL;
	gdouble density = 0.0;
	guint   depth = 0;
	gint    pattern = 0;
	guint   notified = 0;

	g_signal_connect (m, "notify::density", G_CALLBACK (count_notify), &notified);
	g_object_set (m, "density", 500.0, "tensile-strength", 1.0, "compressive-strength", 2.0,
	              "shear-strength", 3.0, "toughness", 4.0, "hardness", 5.0, "blast-resistance", 6.0,
	              "pattern", LRG_FRACTURE_PATTERN_SLICE, "chunk-size", 0.5, "hierarchy-depth", 3u,
	              "deformable", TRUE, "yield-strength", 7.0, "max-deformation", 0.3,
	              "sound", LRG_DESTRUCTION_SOUND_METAL, "debris-lifetime", 9.0, "min-debris-volume", 0.01,
	              "leaves-cracks", FALSE, "friction", 0.2, "restitution", 0.9, "name", "renamed", NULL);
	g_object_get (m, "density", &density, "hierarchy-depth", &depth, "pattern", &pattern, "name", &name, NULL);
	g_assert_cmpfloat (density, ==, 500.0);
	g_assert_cmpuint (depth, ==, 3);
	g_assert_cmpint (pattern, ==, LRG_FRACTURE_PATTERN_SLICE);
	g_assert_cmpstr (name, ==, "renamed");
	g_assert_cmpfloat (lrg_destruction_material_get_tensile_strength (m), ==, 1.0);
	g_assert_cmpfloat (lrg_destruction_material_get_compressive_strength (m), ==, 2.0);
	g_assert_cmpfloat (lrg_destruction_material_get_shear_strength (m), ==, 3.0);
	g_assert_cmpfloat (lrg_destruction_material_get_toughness (m), ==, 4.0);
	g_assert_cmpfloat (lrg_destruction_material_get_hardness (m), ==, 5.0);
	g_assert_cmpfloat (lrg_destruction_material_get_blast_resistance (m), ==, 6.0);
	g_assert_cmpfloat (lrg_destruction_material_get_chunk_size (m), ==, 0.5);
	g_assert_true (lrg_destruction_material_get_deformable (m));
	g_assert_cmpfloat (lrg_destruction_material_get_yield_strength (m), ==, 7.0);
	g_assert_cmpfloat (lrg_destruction_material_get_max_deformation (m), ==, 0.3);
	g_assert_cmpint (lrg_destruction_material_get_sound (m), ==, LRG_DESTRUCTION_SOUND_METAL);
	g_assert_cmpfloat (lrg_destruction_material_get_debris_lifetime (m), ==, 9.0);
	g_assert_cmpfloat (lrg_destruction_material_get_min_debris_volume (m), ==, 0.01);
	g_assert_false (lrg_destruction_material_get_leaves_cracks (m));
	g_assert_cmpfloat (lrg_destruction_material_get_friction (m), ==, 0.2);
	g_assert_cmpfloat (lrg_destruction_material_get_restitution (m), ==, 0.9);

	/* setting a property notifies */
	g_assert_cmpuint (notified, ==, 1);

	/* an empty name is ignored */
	g_object_set (m, "name", "", NULL);
	g_assert_cmpstr (lrg_destruction_material_get_name (m), ==, "renamed");
}

static void
test_setters (void)
{
	g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new ("s");
	const gdouble zero[3] = { 0.0, 0.0, 0.0 };
	const gdouble nan3[3] = { NAN, 1.0, 0.0 };
	const gdouble x2[3] = { 2.0, 0.0, 0.0 };
	const guint8  rgba[4] = { 1, 2, 3, 4 };
	gdouble axis[3];
	guint8  c[4];

	/* grain axis is normalised; zero and NaN are ignored */
	lrg_destruction_material_set_grain_axis (m, x2);
	lrg_destruction_material_get_grain_axis (m, axis);
	g_assert_cmpfloat (axis[0], ==, 1.0);
	lrg_destruction_material_set_grain_axis (m, zero);
	lrg_destruction_material_set_grain_axis (m, nan3);
	lrg_destruction_material_get_grain_axis (m, axis);
	g_assert_cmpfloat (axis[0], ==, 1.0);

	/* multipliers: negatives, NaN and unknown types are ignored */
	lrg_destruction_material_set_damage_multiplier (m, LRG_DAMAGE_TYPE_CUT, 3.0);
	lrg_destruction_material_set_damage_multiplier (m, LRG_DAMAGE_TYPE_CUT, -1.0);
	lrg_destruction_material_set_damage_multiplier (m, LRG_DAMAGE_TYPE_CUT, NAN);
	lrg_destruction_material_set_damage_multiplier (m, (LrgDamageType) 99, 5.0);
	g_assert_cmpfloat (lrg_destruction_material_get_damage_multiplier (m, LRG_DAMAGE_TYPE_CUT), ==, 3.0);
	g_assert_cmpfloat (lrg_destruction_material_get_damage_multiplier (m, (LrgDamageType) 99), ==, 0.0);

	lrg_destruction_material_set_debris_color (m, rgba);
	lrg_destruction_material_get_debris_color (m, c);
	g_assert_cmpmem (c, 4, rgba, 4);
	lrg_destruction_material_set_dust_color (m, rgba);
	lrg_destruction_material_get_dust_color (m, c);
	g_assert_cmpmem (c, 4, rgba, 4);
}

static void
test_damage_arithmetic (void)
{
	g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new ("d");

	/* energy x multiplier - hardness, clamped at 0 */
	lrg_destruction_material_set_damage_multiplier (m, LRG_DAMAGE_TYPE_BLAST, 2.0);
	g_assert_cmpfloat (lrg_destruction_material_effective_damage (m, LRG_DAMAGE_TYPE_BLAST, 100.0), ==, 150.0);
	g_assert_cmpfloat (lrg_destruction_material_effective_damage (m, LRG_DAMAGE_TYPE_BLUNT, 100.0), ==, 50.0);
	g_assert_cmpfloat (lrg_destruction_material_effective_damage (m, LRG_DAMAGE_TYPE_BLUNT, 40.0), ==, 0.0);
	g_assert_cmpfloat (lrg_destruction_material_effective_damage (m, LRG_DAMAGE_TYPE_BLUNT, -5.0), ==, 0.0);
	g_assert_cmpfloat (lrg_destruction_material_effective_damage (m, LRG_DAMAGE_TYPE_BLUNT, INFINITY), ==, 0.0);
	g_assert_cmpfloat (lrg_destruction_material_effective_damage (m, (LrgDamageType) 77, 1e9), ==, 0.0);

	/* health is toughness x volume */
	g_assert_cmpfloat (lrg_destruction_material_health_for_volume (m, 0.5), ==, 100.0e3);
	g_assert_cmpfloat (lrg_destruction_material_health_for_volume (m, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_destruction_material_health_for_volume (m, NAN), ==, 0.0);
}

static void
test_copy_equal (void)
{
	g_autoptr(LrgDestructionMaterial) a = lrg_destruction_material_new_preset ("wood", NULL);
	g_autoptr(LrgDestructionMaterial) b = lrg_destruction_material_copy (a);
	const guint8 red[4] = { 255, 0, 0, 255 };

	g_assert_true (lrg_destruction_material_equal (a, b));
	g_assert_true (a != b);
	lrg_destruction_material_set_debris_color (b, red);
	g_assert_false (lrg_destruction_material_equal (a, b));
	g_object_unref (b);
	b = lrg_destruction_material_copy (a);
	g_object_set (b, "hardness", 1.0, NULL);
	g_assert_false (lrg_destruction_material_equal (a, b));
	g_object_unref (b);
	b = lrg_destruction_material_copy (a);
	lrg_destruction_material_set_damage_multiplier (b, LRG_DAMAGE_TYPE_CRUSH, 0.0);
	g_assert_false (lrg_destruction_material_equal (a, b));
}

/* ==========================================================================
 * .rdmat
 * ========================================================================== */

/* round_trip:
 * Saves and loads @m and checks the copy is equal. */
static void
round_trip (LrgDestructionMaterial *m)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = lrg_destruction_material_to_data (m);
	g_autoptr(LrgDestructionMaterial) back = lrg_destruction_material_new_from_data (text, -1, &error);

	g_assert_no_error (error);
	g_assert_nonnull (back);
	if (!lrg_destruction_material_equal (m, back))
		g_error ("round trip changed the material:\n%s", text);
}

static void
test_round_trip_presets (void)
{
	const gchar *const *names = lrg_destruction_material_list_presets ();
	guint i;

	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new_preset (names[i], NULL);

		round_trip (m);
	}
}

/* The seventh kind of damage is in a file only where it says something, so that a file
 * from before 0.42 is written back as it was. */
static void
test_electric (void)
{
	g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new_preset ("brick", NULL);
	g_autoptr(LrgDestructionMaterial) back = NULL;
	g_autoptr(GError)                 error = NULL;
	g_autofree gchar                 *plain = lrg_destruction_material_to_data (m);
	g_autofree gchar                 *text = NULL;

	g_assert_null (strstr (plain, "electric"));
	lrg_destruction_material_set_damage_multiplier (m, LRG_DAMAGE_TYPE_ELECTRIC, 0.25);
	round_trip (m);
	text = lrg_destruction_material_to_data (m);
	g_assert_nonnull (strstr (text, "electric"));
	back = lrg_destruction_material_new_from_data (text, -1, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_destruction_material_get_damage_multiplier (back, LRG_DAMAGE_TYPE_ELECTRIC), ==, 0.25);
	g_assert_cmpfloat (lrg_destruction_material_get_damage_multiplier (back, LRG_DAMAGE_TYPE_CRUSH), ==,
	                   lrg_destruction_material_get_damage_multiplier (m, LRG_DAMAGE_TYPE_CRUSH));
}

static void
test_round_trip_odd_values (void)
{
	g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new ("Ölwerk \"№7\" \\ tab\tnewline\n");
	const gdouble axis[3] = { 0.3, -0.2, 0.93 };
	const guint8  c[4] = { 0, 127, 255, 1 };

	/* values that need every digit to come back exactly */
	g_object_set (m, "density", 1234.5678901234567, "toughness", 1.0 / 3.0, "hardness", 1.0e-300,
	              "chunk-size", 0.1, "hierarchy-depth", 4u, "deformable", TRUE,
	              "pattern", LRG_FRACTURE_PATTERN_RADIAL, "sound", LRG_DESTRUCTION_SOUND_DIRT, NULL);
	lrg_destruction_material_set_grain_axis (m, axis);
	lrg_destruction_material_set_debris_color (m, c);
	lrg_destruction_material_set_damage_multiplier (m, LRG_DAMAGE_TYPE_THERMAL, 0.0);
	round_trip (m);
}

static void
test_preset_key (void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgDestructionMaterial) m = NULL;
	g_autoptr(LrgDestructionMaterial) glass = lrg_destruction_material_new_preset ("glass", NULL);
	const gchar *doc =
		"format: rdmat\n"
		"version: 1\n"
		"name: tinted glass\n"
		"preset: glass\n"
		"hardness: 9\n"
		"effects:\n"
		"  dust_color: \"#102030\"\n";

	/* the preset fills everything; the document's keys win */
	m = lrg_destruction_material_new_from_data (doc, -1, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_destruction_material_get_name (m), ==, "tinted glass");
	g_assert_cmpfloat (lrg_destruction_material_get_hardness (m), ==, 9.0);
	g_assert_cmpint (lrg_destruction_material_get_pattern (m), ==, LRG_FRACTURE_PATTERN_RADIAL);
	g_assert_cmpfloat (lrg_destruction_material_get_toughness (m), ==,
	                   lrg_destruction_material_get_toughness (glass));
	{
		guint8 c[4];

		lrg_destruction_material_get_dust_color (m, c);
		g_assert_cmpuint (c[0], ==, 0x10);
		g_assert_cmpuint (c[1], ==, 0x20);
		g_assert_cmpuint (c[2], ==, 0x30);
	}
}

/* expect_error:
 * @doc fails to parse with @code. */
static void
expect_error (const gchar *doc,
              gint         code)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new_from_data (doc, -1, &error);

	if (m != NULL || !g_error_matches (error, LRG_DESTRUCTION_ERROR, code))
		g_error ("expected error %d for:\n%s\ngot: %s", code, doc, error != NULL ? error->message : "success");
}

static void
test_parse_errors (void)
{
	expect_error ("", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("[1, 2]", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\n", LRG_DESTRUCTION_ERROR_PARSE);               /* no name */
	expect_error ("format: rdmat\nversion: 2\nname: x\n", LRG_DESTRUCTION_ERROR_VERSION);
	expect_error ("format: other\nversion: 1\nname: x\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("version: 1\nname: x\n", LRG_DESTRUCTION_ERROR_PARSE);                     /* no format */
	expect_error ("format: rdmat\nname: x\n", LRG_DESTRUCTION_ERROR_PARSE);                  /* no version */
	expect_error ("format: rdmat\nversion: 1\nname: x\nbogus: 1\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\npreset: nope\n", LRG_DESTRUCTION_ERROR_NOT_FOUND);
	expect_error ("format: rdmat\nversion: 1\nname: x\ndensity: 0\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\ndensity: abc\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\nstrength: 5\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\nstrength:\n  bend: 1\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\nstrength:\n  tensile: -1\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\nfracture:\n  pattern: wobbly\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\nfracture:\n  hierarchy_depth: 5\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\nfracture:\n  grain_axis: [0, 0, 0]\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\nfracture:\n  grain_axis: [1, 0]\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\nfracture:\n  grain_axis: 3\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\ndeformation:\n  deformable: maybe\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\ndamage_multipliers:\n  laser: 1\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\ndebris:\n  color: \"#zz\"\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\ndebris:\n  restitution: 2\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: x\neffects:\n  sound: kazoo\n", LRG_DESTRUCTION_ERROR_PARSE);
	expect_error ("format: rdmat\nversion: 1\nname: \"\"\n", LRG_DESTRUCTION_ERROR_PARSE);
}

static void
test_files (void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-rdmat-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename (dir, "brick.rdmat", NULL);
	g_autofree gchar *missing = g_build_filename (dir, "missing.rdmat", NULL);
	g_autofree gchar *bad_dir = g_build_filename (dir, "no", "such", "dir.rdmat", NULL);
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	g_autoptr(LrgDestructionMaterial) back = NULL;

	g_assert_true (lrg_destruction_material_save_to_file (brick, path, &error));
	g_assert_no_error (error);
	back = lrg_destruction_material_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_destruction_material_equal (brick, back));

	g_assert_null (lrg_destruction_material_new_from_file (missing, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_IO);
	g_clear_error (&error);
	g_assert_false (lrg_destruction_material_save_to_file (brick, bad_dir, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_IO);

	g_unlink (path);
	g_rmdir (dir);
}

/* ==========================================================================
 * Fuzz: truncations and bit flips of a full document never crash, and
 * every failure is a destruction error
 * ========================================================================== */

static void
check_fuzz_result (LrgDestructionMaterial *m,
                   GError                 *error)
{
	if (m == NULL)
	{
		g_assert_nonnull (error);
		g_assert_true (error->domain == LRG_DESTRUCTION_ERROR);
	}
	else
	{
		g_assert_null (error);
	}
}

static void
test_fuzz (void)
{
	g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new_preset ("metal", NULL);
	g_autofree gchar *text = lrg_destruction_material_to_data (m);
	gsize   len = strlen (text);
	GRand  *rng = g_rand_new_with_seed (1234);
	gsize   cut;
	guint   i;

	/* every prefix */
	for (cut = 0; cut < len; cut++)
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LrgDestructionMaterial) r = lrg_destruction_material_new_from_data (text, (gssize) cut, &error);

		check_fuzz_result (r, error);
	}
	/* random bit flips */
	for (i = 0; i < 2000; i++)
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *copy = g_strdup (text);
		g_autoptr(LrgDestructionMaterial) r = NULL;
		gsize at = (gsize) g_rand_int_range (rng, 0, (gint32) len);

		copy[at] ^= (gchar) (1 << g_rand_int_range (rng, 0, 7));
		if (copy[at] == '\0')
			copy[at] = '?';
		r = lrg_destruction_material_new_from_data (copy, (gssize) len, &error);
		check_fuzz_result (r, error);
	}
	g_rand_free (rng);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/destruction/material/defaults", test_defaults);
	g_test_add_func ("/destruction/material/presets", test_presets);
	g_test_add_func ("/destruction/material/unknown-preset", test_unknown_preset);
	g_test_add_func ("/destruction/material/properties", test_properties);
	g_test_add_func ("/destruction/material/setters", test_setters);
	g_test_add_func ("/destruction/material/damage-arithmetic", test_damage_arithmetic);
	g_test_add_func ("/destruction/material/copy-equal", test_copy_equal);
	g_test_add_func ("/destruction/material/round-trip-presets", test_round_trip_presets);
	g_test_add_func ("/destruction/material/round-trip-odd-values", test_round_trip_odd_values);
	g_test_add_func ("/destruction/material/electric", test_electric);
	g_test_add_func ("/destruction/material/preset-key", test_preset_key);
	g_test_add_func ("/destruction/material/parse-errors", test_parse_errors);
	g_test_add_func ("/destruction/material/files", test_files);
	g_test_add_func ("/destruction/material/fuzz", test_fuzz);

	return g_test_run ();
}
