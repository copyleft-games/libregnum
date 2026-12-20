/* test-voxel-blocks.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelBlockRegistry (defaults, render-mode implications, tiles,
 * light, materials, copies, the YAML document and its errors, the
 * writer round trip), LrgVoxelPalette (default colours, materials,
 * nearest-colour search, registry conversion) and LrgVoxelVolume (edits,
 * bounds, trim, crop, rotation, mirroring, paste, density and the byte
 * format).
 */

#include <string.h>
#include <libregnum.h>

/* ==========================================================================
 * Block registry
 * ========================================================================== */

static void
test_registry_defaults (void)
{
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(GError) error = NULL;
	guint8  rgba[4];
	guint16 stone;
	guint16 water;
	guint64 rev;

	g_assert_cmpuint (lrg_voxel_block_registry_get_count (reg), ==, 1);
	g_assert_cmpstr (lrg_voxel_block_registry_get_name (reg, 0), ==, "air");
	g_assert_cmpint (lrg_voxel_block_registry_get_render_mode (reg, 0), ==, LRG_VOXEL_RENDER_INVISIBLE);
	g_assert_false (lrg_voxel_block_registry_is_collidable (reg, 0));
	g_assert_cmpuint (lrg_voxel_block_registry_get_light_opacity (reg, 0), ==, 0);

	rev = lrg_voxel_block_registry_get_revision (reg);
	stone = lrg_voxel_block_registry_add (reg, "stone", &error);
	g_assert_no_error (error);
	g_assert_cmpuint (stone, ==, 1);
	g_assert_cmpuint (lrg_voxel_block_registry_get_revision (reg), >, rev);
	g_assert_cmpuint (lrg_voxel_block_registry_lookup (reg, "stone"), ==, 1);
	g_assert_cmpuint (lrg_voxel_block_registry_lookup (reg, "nope"), ==, 0);
	g_assert_true (lrg_voxel_block_registry_is_opaque (reg, stone));
	g_assert_true (lrg_voxel_block_registry_is_collidable (reg, stone));
	g_assert_cmpuint (lrg_voxel_block_registry_get_light_opacity (reg, stone), ==, 15);

	/* duplicate and empty names */
	g_assert_cmpuint (lrg_voxel_block_registry_add (reg, "stone", &error), ==, 0);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_cmpuint (lrg_voxel_block_registry_add (reg, "", &error), ==, 0);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);

	/* mode implications */
	water = lrg_voxel_block_registry_add (reg, "water", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, water, LRG_VOXEL_RENDER_LIQUID);
	g_assert_false (lrg_voxel_block_registry_is_collidable (reg, water));
	g_assert_cmpuint (lrg_voxel_block_registry_get_light_opacity (reg, water), ==, 2);
	g_assert_false (lrg_voxel_block_registry_is_opaque (reg, water));
	lrg_voxel_block_registry_set_collidable (reg, water, TRUE);
	g_assert_true (lrg_voxel_block_registry_is_collidable (reg, water));

	/* colours, tiles, emission, materials */
	lrg_voxel_block_registry_set_color (reg, stone, 10, 20, 30, 40);
	lrg_voxel_block_registry_get_color (reg, stone, rgba);
	g_assert_cmpuint (rgba[2], ==, 30);
	lrg_voxel_block_registry_get_color (reg, 999, rgba);
	g_assert_cmpuint (rgba[0], ==, 255);
	g_assert_cmpuint (rgba[1], ==, 0);
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, stone, LRG_VOXEL_FACE_POS_Y), ==,
	                  LRG_VOXEL_BLOCK_NO_TILE);
	lrg_voxel_block_registry_set_tile (reg, stone, LRG_VOXEL_FACE_NONE, 4);
	lrg_voxel_block_registry_set_tile (reg, stone, LRG_VOXEL_FACE_POS_Y, 7);
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, stone, LRG_VOXEL_FACE_POS_Y), ==, 7);
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, stone, LRG_VOXEL_FACE_NEG_Z), ==, 4);
	lrg_voxel_block_registry_set_emission (reg, stone, 40);
	g_assert_cmpuint (lrg_voxel_block_registry_get_emission (reg, stone), ==, 15);
	lrg_voxel_block_registry_set_material (reg, stone, 2.0f, -1.0f);
	{
		gfloat r;
		gfloat m;

		lrg_voxel_block_registry_get_material (reg, stone, &r, &m);
		g_assert_cmpfloat (r, ==, 1.0f);
		g_assert_cmpfloat (m, ==, 0.0f);
	}
	/* air cannot be made solid */
	lrg_voxel_block_registry_set_collidable (reg, 0, TRUE);
	lrg_voxel_block_registry_set_render_mode (reg, 0, LRG_VOXEL_RENDER_OPAQUE);
	g_assert_false (lrg_voxel_block_registry_is_collidable (reg, 0));
	g_assert_cmpint (lrg_voxel_block_registry_get_render_mode (reg, 0), ==, LRG_VOXEL_RENDER_INVISIBLE);
}

static void
test_registry_copy (void)
{
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) copy = NULL;
	guint16 id;

	id = lrg_voxel_block_registry_add (reg, "glass", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, id, LRG_VOXEL_RENDER_TRANSPARENT);
	lrg_voxel_block_registry_set_atlas (reg, "/tmp/a.png", 4, 2);
	copy = lrg_voxel_block_registry_copy (reg);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (copy), ==, lrg_voxel_block_registry_checksum (reg));
	g_assert_cmpuint (lrg_voxel_block_registry_lookup (copy, "glass"), ==, id);
	lrg_voxel_block_registry_set_color (copy, id, 1, 2, 3, 4);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (copy), !=, lrg_voxel_block_registry_checksum (reg));
	{
		guint tx;
		guint ty;

		g_assert_cmpstr (lrg_voxel_block_registry_get_atlas (copy, &tx, &ty), ==, "/tmp/a.png");
		g_assert_cmpuint (tx, ==, 4);
		g_assert_cmpuint (ty, ==, 2);
	}
}

static const gchar *registry_doc =
	"atlas:\n"
	"  path: blocks.png\n"
	"  tiles-x: 16\n"
	"  tiles-y: 8\n"
	"blocks:\n"
	"  - name: grass\n"
	"    color: \"#5d8a3a\"\n"
	"    tiles: { all: 2, top: 0, bottom: 1 }\n"
	"  - name: stone\n"
	"    color: [120, 120, 120]\n"
	"    tile: 3\n"
	"    roughness: 0.95\n"
	"  - name: glass\n"
	"    mode: transparent\n"
	"    color: \"#ccddff88\"\n"
	"    light-opacity: 0\n"
	"  - name: torch\n"
	"    mode: cutout\n"
	"    emission: 14\n"
	"    collidable: false\n"
	"  - name: logs\n"
	"    tiles: { side: 5, top: 6, neg-y: 6 }\n"
	"    metallic: 0.25\n";

static void
test_registry_yaml (void)
{
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) back = lrg_voxel_block_registry_new ();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *expected_atlas = g_build_filename ("/data/game", "blocks.png", NULL);
	guint8 rgba[4];
	guint  tx;
	guint16 grass;
	guint16 glass;
	guint16 logs;

	g_assert_true (lrg_voxel_block_registry_load_from_data (reg, registry_doc, -1, "/data/game", &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_get_count (reg), ==, 6);
	g_assert_cmpstr (lrg_voxel_block_registry_get_atlas (reg, &tx, NULL), ==, expected_atlas);
	g_assert_cmpuint (tx, ==, 16);

	grass = lrg_voxel_block_registry_lookup (reg, "grass");
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, grass, LRG_VOXEL_FACE_POS_Y), ==, 0);
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, grass, LRG_VOXEL_FACE_NEG_Y), ==, 1);
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, grass, LRG_VOXEL_FACE_POS_X), ==, 2);
	lrg_voxel_block_registry_get_color (reg, grass, rgba);
	g_assert_cmpuint (rgba[0], ==, 0x5d);
	g_assert_cmpuint (rgba[3], ==, 255);

	glass = lrg_voxel_block_registry_lookup (reg, "glass");
	g_assert_cmpint (lrg_voxel_block_registry_get_render_mode (reg, glass), ==, LRG_VOXEL_RENDER_TRANSPARENT);
	g_assert_cmpuint (lrg_voxel_block_registry_get_light_opacity (reg, glass), ==, 0);
	lrg_voxel_block_registry_get_color (reg, glass, rgba);
	g_assert_cmpuint (rgba[0], ==, 0xcc);
	g_assert_cmpuint (rgba[3], ==, 0x88);

	g_assert_cmpuint (lrg_voxel_block_registry_get_emission (reg, lrg_voxel_block_registry_lookup (reg, "torch")), ==, 14);
	g_assert_false (lrg_voxel_block_registry_is_collidable (reg, lrg_voxel_block_registry_lookup (reg, "torch")));
	logs = lrg_voxel_block_registry_lookup (reg, "logs");
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, logs, LRG_VOXEL_FACE_POS_Z), ==, 5);
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, logs, LRG_VOXEL_FACE_NEG_Y), ==, 6);

	/* the writer reads back to the same definitions */
	text = lrg_voxel_block_registry_to_data (reg);
	g_assert_true (lrg_voxel_block_registry_load_from_data (back, text, -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (back), ==, lrg_voxel_block_registry_checksum (reg));
}

/* test_registry_shape:
 * Shapes (0.23): the enum type, the default, the setter (air ignored,
 * the revision bumps only on a change), the YAML key, the writer round
 * trip, copies and the checksum. */
static void
test_registry_shape (void)
{
	static const gchar *doc =
		"atlas:\n  path: blocks.png\n  tiles-x: 8\n  tiles-y: 16\n"
		"blocks:\n"
		"  - name: stone\n"
		"  - name: poppy\n    mode: cutout\n    shape: cross\n    tiles: { side: 100 }\n"
		"  - name: wheat\n    mode: cutout\n    shape: cross\n    tile: 101\n"
		"    variants: { 7: wheat_ripe }\n"
		"  - name: wheat_ripe\n    mode: cutout\n    shape: cross\n    tile: 102\n"
		"  - name: brick\n    shape: cube\n";
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) back = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) copy = NULL;
	g_autoptr(GEnumClass) klass = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	guint16 stone;
	guint16 poppy;
	guint16 wheat;
	guint64 rev;
	guint64 sum;

	klass = g_type_class_ref (LRG_TYPE_VOXEL_SHAPE);
	g_assert_cmpint (g_enum_get_value_by_nick (klass, "cube")->value, ==, LRG_VOXEL_SHAPE_CUBE);
	g_assert_cmpint (g_enum_get_value_by_nick (klass, "cross")->value, ==, LRG_VOXEL_SHAPE_CROSS);
	g_assert_cmpint (LRG_VOXEL_SHAPE_CUBE, ==, 0);

	g_assert_true (lrg_voxel_block_registry_load_from_data (reg, doc, -1, NULL, &error));
	g_assert_no_error (error);
	stone = lrg_voxel_block_registry_lookup (reg, "stone");
	poppy = lrg_voxel_block_registry_lookup (reg, "poppy");
	wheat = lrg_voxel_block_registry_lookup (reg, "wheat");
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, stone), ==, LRG_VOXEL_SHAPE_CUBE);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, poppy), ==, LRG_VOXEL_SHAPE_CROSS);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, wheat), ==, LRG_VOXEL_SHAPE_CROSS);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, lrg_voxel_block_registry_lookup (reg, "brick")), ==,
	                 LRG_VOXEL_SHAPE_CUBE);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, LRG_VOXEL_AIR), ==, LRG_VOXEL_SHAPE_CUBE);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, 999), ==, LRG_VOXEL_SHAPE_CUBE);
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, poppy, LRG_VOXEL_FACE_NEG_Z), ==, 100);
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant (reg, wheat, 7), ==,
	                  lrg_voxel_block_registry_lookup (reg, "wheat_ripe"));

	/* the writer: only crosses carry the key, and it reads back the same */
	text = lrg_voxel_block_registry_to_data (reg);
	g_assert_nonnull (strstr (text, "shape: cross"));
	g_assert_null (strstr (text, "shape: cube"));
	g_assert_true (lrg_voxel_block_registry_load_from_data (back, text, -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (back, lrg_voxel_block_registry_lookup (back, "poppy")), ==,
	                 LRG_VOXEL_SHAPE_CROSS);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (back), ==, lrg_voxel_block_registry_checksum (reg));

	/* copies keep it */
	copy = lrg_voxel_block_registry_copy (reg);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (copy, poppy), ==, LRG_VOXEL_SHAPE_CROSS);

	/* the setter: a change bumps the revision and the checksum */
	rev = lrg_voxel_block_registry_get_revision (reg);
	sum = lrg_voxel_block_registry_checksum (reg);
	lrg_voxel_block_registry_set_shape (reg, poppy, LRG_VOXEL_SHAPE_CROSS);
	g_assert_cmpuint (lrg_voxel_block_registry_get_revision (reg), ==, rev);
	lrg_voxel_block_registry_set_shape (reg, poppy, LRG_VOXEL_SHAPE_CUBE);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, poppy), ==, LRG_VOXEL_SHAPE_CUBE);
	g_assert_cmpuint (lrg_voxel_block_registry_get_revision (reg), >, rev);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), !=, sum);
	lrg_voxel_block_registry_set_shape (reg, stone, LRG_VOXEL_SHAPE_CROSS);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, stone), ==, LRG_VOXEL_SHAPE_CROSS);
	/* air never changes shape */
	lrg_voxel_block_registry_set_shape (reg, LRG_VOXEL_AIR, LRG_VOXEL_SHAPE_CROSS);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, LRG_VOXEL_AIR), ==, LRG_VOXEL_SHAPE_CUBE);
}

/* test_registry_emission_state:
 * Emission conditions (0.29): the setter (no-op without a change, guards),
 * the getter, emission_of(), the YAML key in hex and decimal (value
 * defaulting to the mask), the writer round trip, copies, the checksum
 * (unchanged for registries without conditions) and the parse errors. */
static void
test_registry_emission_state (void)
{
	static const gchar *doc =
		"blocks:\n"
		"  - name: torch\n    emission: 14\n"
		"  - name: lamp\n    emission: 15\n    emission-state: { mask: 0x1, value: 0x1 }\n"
		"  - name: dimmer\n    emission: 9\n    emission-state: { mask: 12 }\n"
		"  - name: unless_off\n    emission: 7\n    emission-state: { mask: 0X8000, value: 0 }\n";
	static const gchar *const bad[] = {
		"blocks:\n  - name: a\n    emission-state: { value: 1 }\n",
		"blocks:\n  - name: a\n    emission-state: { mask: 1, value: 2 }\n",
		"blocks:\n  - name: a\n    emission-state: { mask: 0x10000 }\n",
		"blocks:\n  - name: a\n    emission-state: { mask: lit }\n",
		"blocks:\n  - name: a\n    emission-state: { mask: 1, bit: 1 }\n",
		"blocks:\n  - name: a\n    emission-state: 1\n"
	};
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) back = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) plain = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) copy = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	guint16 torch;
	guint16 lamp;
	guint16 dimmer;
	guint16 unless_off;
	guint16 mask;
	guint16 value;
	guint64 rev;
	guint64 sum;
	guint   i;

	g_assert_true (lrg_voxel_block_registry_load_from_data (reg, doc, -1, NULL, &error));
	g_assert_no_error (error);
	torch = lrg_voxel_block_registry_lookup (reg, "torch");
	lamp = lrg_voxel_block_registry_lookup (reg, "lamp");
	dimmer = lrg_voxel_block_registry_lookup (reg, "dimmer");
	unless_off = lrg_voxel_block_registry_lookup (reg, "unless_off");

	/* the getter: torch has none, the others theirs */
	mask = value = 99;
	g_assert_false (lrg_voxel_block_registry_get_emission_state (reg, torch, &mask, &value));
	g_assert_cmpuint (mask, ==, 0);
	g_assert_cmpuint (value, ==, 0);
	g_assert_true (lrg_voxel_block_registry_get_emission_state (reg, lamp, &mask, &value));
	g_assert_cmpuint (mask, ==, 1);
	g_assert_cmpuint (value, ==, 1);
	g_assert_true (lrg_voxel_block_registry_get_emission_state (reg, dimmer, &mask, &value));
	g_assert_cmpuint (mask, ==, 12);
	g_assert_cmpuint (value, ==, 12);
	g_assert_true (lrg_voxel_block_registry_get_emission_state (reg, unless_off, &mask, &value));
	g_assert_cmpuint (mask, ==, 0x8000);
	g_assert_cmpuint (value, ==, 0);
	g_assert_false (lrg_voxel_block_registry_get_emission_state (reg, 999, NULL, NULL));

	/* emission_of: the condition decides, get_emission stays the level */
	g_assert_cmpuint (lrg_voxel_block_registry_get_emission (reg, lamp), ==, 15);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, torch, 0), ==, 14);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, torch, 0xffff), ==, 14);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, lamp, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, lamp, 1), ==, 15);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, lamp, 0x0f01), ==, 15);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, lamp, 2), ==, 0);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, dimmer, 4), ==, 0);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, dimmer, 13), ==, 9);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, unless_off, 0x7fff), ==, 7);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, unless_off, 0x8000), ==, 0);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, LRG_VOXEL_AIR, 1), ==, 0);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, 999, 1), ==, 0);

	/* the writer: hex, only for conditional blocks, reads back the same */
	text = lrg_voxel_block_registry_to_data (reg);
	g_assert_nonnull (strstr (text, "emission-state:\n      mask: 0x1\n      value: 0x1\n"));
	g_assert_nonnull (strstr (text, "mask: 0x8000\n      value: 0x0\n"));
	g_assert_true (lrg_voxel_block_registry_load_from_data (back, text, -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (back), ==, lrg_voxel_block_registry_checksum (reg));
	g_assert_true (lrg_voxel_block_registry_get_emission_state (back, lrg_voxel_block_registry_lookup (back, "dimmer"),
	                                                            &mask, &value));
	g_assert_cmpuint (mask, ==, 12);
	g_assert_cmpuint (value, ==, 12);
	g_assert_false (lrg_voxel_block_registry_get_emission_state (back, lrg_voxel_block_registry_lookup (back, "torch"),
	                                                             NULL, NULL));

	/* copies keep it */
	copy = lrg_voxel_block_registry_copy (reg);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (copy, lamp, 1), ==, 15);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (copy, lamp, 0), ==, 0);

	/* the setter: unchanged keeps the revision; a change bumps it and the
	 * checksum; mask 0 removes the condition and the checksum returns to
	 * that of the same registry built without any */
	rev = lrg_voxel_block_registry_get_revision (reg);
	sum = lrg_voxel_block_registry_checksum (reg);
	lrg_voxel_block_registry_set_emission_state (reg, lamp, 1, 1);
	g_assert_cmpuint (lrg_voxel_block_registry_get_revision (reg), ==, rev);
	lrg_voxel_block_registry_set_emission_state (reg, lamp, 3, 2);
	g_assert_cmpuint (lrg_voxel_block_registry_get_revision (reg), >, rev);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), !=, sum);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, lamp, 2), ==, 15);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, lamp, 3), ==, 0);
	lrg_voxel_block_registry_set_emission_state (reg, lamp, 0, 0);
	lrg_voxel_block_registry_set_emission_state (reg, dimmer, 0, 0);
	lrg_voxel_block_registry_set_emission_state (reg, unless_off, 0, 0);
	g_assert_cmpuint (lrg_voxel_block_registry_emission_of (reg, lamp, 0), ==, 15);
	g_assert_true (lrg_voxel_block_registry_load_from_data (plain,
	               "blocks:\n  - name: torch\n    emission: 14\n  - name: lamp\n    emission: 15\n"
	               "  - name: dimmer\n    emission: 9\n  - name: unless_off\n    emission: 7\n",
	               -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), ==, lrg_voxel_block_registry_checksum (plain));

	/* bad documents add nothing */
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgVoxelBlockRegistry) r = lrg_voxel_block_registry_new ();
		g_autoptr(GError) err = NULL;

		g_assert_false (lrg_voxel_block_registry_load_from_data (r, bad[i], -1, NULL, &err));
		g_assert_error (err, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
		g_assert_cmpuint (lrg_voxel_block_registry_get_count (r), ==, 1);
	}
}

static void
test_registry_yaml_errors (void)
{
	static const gchar *const bad[] = {
		"blocks:\n  - name: a\n    shiny: true\n",
		"blocks:\n  - name: a\n    mode: wobbly\n",
		"blocks:\n  - name: a\n    emission: 16\n",
		"blocks:\n  - color: \"#fff\"\n",
		"blocks:\n  - name: a\n  - name: a\n",
		"blocks:\n  - name: a\n    color: \"#12345\"\n",
		"blocks:\n  - name: a\n    tiles: { up: 1 }\n",
		"blocks:\n  - name: a\n    roughness: 2\n",
		"atlas:\n  path: x.png\n  tiles-x: 0\n  tiles-y: 1\n",
		"weather: sunny\n",
		"blocks: notalist\n",
		"- just\n- a list\n",
		"blocks:\n  - name: ok\n  - name: broken\n    collidable: maybe\n",
		"blocks:\n  - name: a\n    shape: sphere\n"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
		g_autoptr(GError) error = NULL;
		guint64 checksum = lrg_voxel_block_registry_checksum (reg);

		g_assert_false (lrg_voxel_block_registry_load_from_data (reg, bad[i], -1, NULL, &error));
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
		/* nothing was added */
		g_assert_cmpuint (lrg_voxel_block_registry_get_count (reg), ==, 1);
		g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), ==, checksum);
	}
	/* a name that clashes with an existing block */
	{
		g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
		g_autoptr(GError) error = NULL;

		lrg_voxel_block_registry_add (reg, "stone", NULL);
		g_assert_false (lrg_voxel_block_registry_load_from_data (reg, "blocks:\n  - name: stone\n",
		                                                         -1, NULL, &error));
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
		g_assert_cmpuint (lrg_voxel_block_registry_get_count (reg), ==, 2);
	}
	/* a missing file */
	{
		g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_voxel_block_registry_load_from_file (reg, "/nonexistent/blocks.yaml", &error));
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO);
	}
}

/* ==========================================================================
 * Palette
 * ========================================================================== */

static void
test_palette (void)
{
	g_autoptr(LrgVoxelPalette) pal = lrg_voxel_palette_new ();
	g_autoptr(LrgVoxelPalette) copy = NULL;
	g_autoptr(LrgVoxelBlockRegistry) reg = NULL;
	guint8 rgba[4];
	LrgVoxelMaterialKind kind;
	gfloat emission;

	/* default layout: colour cube, greys, tones */
	lrg_voxel_palette_get_color (pal, 0, rgba);
	g_assert_cmpuint (rgba[3], ==, 0);
	lrg_voxel_palette_get_color (pal, 216, rgba);
	g_assert_cmpuint (rgba[0], ==, 255);
	g_assert_cmpuint (rgba[1], ==, 255);
	g_assert_cmpuint (rgba[2], ==, 255);
	lrg_voxel_palette_get_color (pal, 2, rgba);
	g_assert_cmpuint (rgba[0], ==, 51);
	lrg_voxel_palette_get_color (pal, 240, rgba);
	g_assert_cmpuint (rgba[0], ==, 255);

	/* entry 0 is read-only */
	lrg_voxel_palette_set_color (pal, 0, 9, 9, 9, 9);
	lrg_voxel_palette_get_color (pal, 0, rgba);
	g_assert_cmpuint (rgba[0], ==, 0);

	/* nearest colour: an exact match wins, ties go to the lower index */
	lrg_voxel_palette_set_color (pal, 100, 1, 2, 3, 255);
	g_assert_cmpuint (lrg_voxel_palette_find_nearest (pal, 1, 2, 3, 255), ==, 100);
	lrg_voxel_palette_set_color (pal, 200, 1, 2, 3, 255);
	g_assert_cmpuint (lrg_voxel_palette_find_nearest (pal, 1, 2, 3, 255), ==, 100);

	lrg_voxel_palette_set_material (pal, 5, LRG_VOXEL_MATERIAL_GLASS, 0.1f, 0.0f, 0.0f);
	lrg_voxel_palette_set_material (pal, 6, LRG_VOXEL_MATERIAL_EMIT, 0.5f, 0.0f, 1.0f);
	lrg_voxel_palette_set_material (pal, 7, LRG_VOXEL_MATERIAL_METAL, 0.3f, 0.9f, 0.0f);
	lrg_voxel_palette_get_material (pal, 6, &kind, NULL, NULL, &emission);
	g_assert_cmpint (kind, ==, LRG_VOXEL_MATERIAL_EMIT);
	g_assert_cmpfloat (emission, ==, 1.0f);

	reg = lrg_voxel_palette_to_registry (pal);
	g_assert_cmpuint (lrg_voxel_block_registry_get_count (reg), ==, 256);
	g_assert_cmpstr (lrg_voxel_block_registry_get_name (reg, 6), ==, "color-6");
	g_assert_cmpint (lrg_voxel_block_registry_get_render_mode (reg, 5), ==, LRG_VOXEL_RENDER_TRANSPARENT);
	g_assert_cmpuint (lrg_voxel_block_registry_get_emission (reg, 6), ==, 15);
	{
		gfloat m;

		lrg_voxel_block_registry_get_material (reg, 7, NULL, &m);
		g_assert_cmpfloat_with_epsilon (m, 0.9f, 1e-6);
	}
	lrg_voxel_block_registry_get_color (reg, 100, rgba);
	g_assert_cmpuint (rgba[2], ==, 3);

	copy = lrg_voxel_palette_copy (pal);
	g_assert_cmpuint (lrg_voxel_palette_checksum (copy), ==, lrg_voxel_palette_checksum (pal));
	lrg_voxel_palette_set_color (copy, 9, 0, 0, 0, 255);
	g_assert_cmpuint (lrg_voxel_palette_checksum (copy), !=, lrg_voxel_palette_checksum (pal));
}

/* ==========================================================================
 * Volume
 * ========================================================================== */

static void
test_volume_basics (void)
{
	g_autoptr(LrgVoxelVolume) vol = lrg_voxel_volume_new (4, 5, 6);
	gint lo[3];
	gint hi[3];
	guint sx;
	gsize n;

	g_assert_null (lrg_voxel_volume_new (0, 1, 1));
	g_assert_null (lrg_voxel_volume_new (LRG_VOXEL_VOLUME_MAX_EDGE + 1, 1, 1));
	g_assert_null (lrg_voxel_volume_new (2048, 2048, 2048));

	lrg_voxel_volume_get_size (vol, &sx, NULL, NULL);
	g_assert_cmpuint (sx, ==, 4);
	g_assert_false (lrg_voxel_volume_get_content_bounds (vol, lo, hi));
	g_assert_cmpuint (lrg_voxel_volume_set (vol, 1, 2, 3, 9), ==, 0);
	g_assert_cmpuint (lrg_voxel_volume_set (vol, -1, 2, 3, 9), ==, 0);
	g_assert_cmpuint (lrg_voxel_volume_get (vol, 1, 2, 3), ==, 9);
	g_assert_cmpuint (lrg_voxel_volume_get (vol, 4, 0, 0), ==, 0);
	g_assert_true (lrg_voxel_volume_contains (vol, 3, 4, 5));
	g_assert_false (lrg_voxel_volume_contains (vol, 3, 5, 5));

	/* fill_box clips and orders its corners */
	lrg_voxel_volume_fill_box (vol, 10, 10, 10, 2, 3, 4, 2);
	g_assert_cmpuint (lrg_voxel_volume_count_non_air (vol), ==, 2 * 2 * 2 + 1);
	g_assert_true (lrg_voxel_volume_get_content_bounds (vol, lo, hi));
	g_assert_cmpint (lo[0], ==, 1);
	g_assert_cmpint (hi[0], ==, 4);
	g_assert_cmpint (lo[2], ==, 3);
	g_assert_cmpint (hi[2], ==, 6);
	g_assert_nonnull (lrg_voxel_volume_get_data (vol, &n));
	g_assert_cmpuint (n, ==, 4 * 5 * 6);
}

static void
test_volume_trim_crop (void)
{
	g_autoptr(LrgVoxelVolume) vol = lrg_voxel_volume_new (10, 10, 10);
	g_autoptr(LrgVoxelVolume) trimmed = NULL;
	g_autoptr(LrgVoxelVolume) crop = NULL;
	gint off[3];
	guint s[3];

	lrg_voxel_volume_set_name (vol, "rock");
	lrg_voxel_volume_set (vol, 2, 3, 4, 1);
	lrg_voxel_volume_set (vol, 5, 3, 6, 2);
	trimmed = lrg_voxel_volume_trim (vol, off);
	lrg_voxel_volume_get_size (trimmed, &s[0], &s[1], &s[2]);
	g_assert_cmpuint (s[0], ==, 4);
	g_assert_cmpuint (s[1], ==, 1);
	g_assert_cmpuint (s[2], ==, 3);
	g_assert_cmpint (off[0], ==, 2);
	g_assert_cmpuint (lrg_voxel_volume_get (trimmed, 3, 0, 2), ==, 2);
	g_assert_cmpstr (lrg_voxel_volume_get_name (trimmed), ==, "rock");

	/* a crop past the edge reads air there */
	crop = lrg_voxel_volume_crop (vol, 4, 2, 5, 8, 3, 3);
	g_assert_cmpuint (lrg_voxel_volume_get (crop, 1, 1, 1), ==, 2);
	g_assert_cmpuint (lrg_voxel_volume_count_non_air (crop), ==, 1);
	{
		g_autoptr(LrgVoxelVolume) empty = lrg_voxel_volume_new (2, 2, 2);

		g_assert_null (lrg_voxel_volume_trim (empty, NULL));
	}
}

static void
test_volume_rotate_mirror (void)
{
	g_autoptr(LrgVoxelVolume) vol = lrg_voxel_volume_new (3, 4, 5);
	g_autoptr(LrgVoxelVolume) ry = NULL;
	g_autoptr(LrgVoxelVolume) rx = NULL;
	g_autoptr(LrgVoxelVolume) rz = NULL;
	g_autoptr(LrgVoxelVolume) full = NULL;
	g_autoptr(LrgVoxelVolume) back = NULL;
	guint s[3];
	guint axis;

	lrg_voxel_volume_set (vol, 0, 0, 0, 1);
	lrg_voxel_volume_set (vol, 2, 1, 3, 2);
	lrg_voxel_volume_set_density (vol, 2, 1, 3, 77);

	/* about Y: size (z, y, x); (x, z) -> (z, sx-1-x) */
	ry = lrg_voxel_volume_rotate (vol, 1, 1);
	lrg_voxel_volume_get_size (ry, &s[0], &s[1], &s[2]);
	g_assert_cmpuint (s[0], ==, 5);
	g_assert_cmpuint (s[1], ==, 4);
	g_assert_cmpuint (s[2], ==, 3);
	g_assert_cmpuint (lrg_voxel_volume_get (ry, 3, 1, 0), ==, 2);
	g_assert_cmpuint (lrg_voxel_volume_get (ry, 0, 0, 2), ==, 1);
	g_assert_cmpuint (lrg_voxel_volume_get_density (ry, 3, 1, 0), ==, 77);

	/* about X: (y, z) -> (sz-1-z, y) */
	rx = lrg_voxel_volume_rotate (vol, 0, 1);
	g_assert_cmpuint (lrg_voxel_volume_get (rx, 2, 5 - 1 - 3, 1), ==, 2);
	/* about Z: (x, y) -> (sy-1-y, x) */
	rz = lrg_voxel_volume_rotate (vol, 2, 1);
	g_assert_cmpuint (lrg_voxel_volume_get (rz, 4 - 1 - 1, 2, 3), ==, 2);

	/* four quarter turns and -1 + 1 are identities on every axis */
	for (axis = 0; axis < 3; axis++)
	{
		g_autoptr(LrgVoxelVolume) a = lrg_voxel_volume_rotate (vol, axis, 4);
		g_autoptr(LrgVoxelVolume) b = lrg_voxel_volume_rotate (vol, axis, -1);
		g_autoptr(LrgVoxelVolume) c = lrg_voxel_volume_rotate (b, axis, 1);

		g_assert_true (lrg_voxel_volume_equal (a, vol));
		g_assert_true (lrg_voxel_volume_equal (c, vol));
	}
	g_assert_null (lrg_voxel_volume_rotate (vol, 3, 1));

	/* mirroring twice is the identity; once moves the voxel */
	full = lrg_voxel_volume_copy (vol);
	lrg_voxel_volume_mirror (full, 0);
	g_assert_cmpuint (lrg_voxel_volume_get (full, 0, 1, 3), ==, 2);
	g_assert_cmpuint (lrg_voxel_volume_get (full, 2, 0, 0), ==, 1);
	lrg_voxel_volume_mirror (full, 0);
	g_assert_true (lrg_voxel_volume_equal (full, vol));
	back = lrg_voxel_volume_copy (vol);
	lrg_voxel_volume_mirror (back, 2);
	g_assert_cmpuint (lrg_voxel_volume_get (back, 2, 1, 1), ==, 2);
}

static void
test_volume_paste (void)
{
	g_autoptr(LrgVoxelVolume) dst = lrg_voxel_volume_new (6, 6, 6);
	g_autoptr(LrgVoxelVolume) src = lrg_voxel_volume_new (2, 2, 2);

	lrg_voxel_volume_fill (dst, 5);
	lrg_voxel_volume_set (src, 0, 0, 0, 1);
	lrg_voxel_volume_paste (dst, src, 4, 4, 4, TRUE);
	g_assert_cmpuint (lrg_voxel_volume_get (dst, 4, 4, 4), ==, 1);
	g_assert_cmpuint (lrg_voxel_volume_get (dst, 5, 5, 5), ==, 5);
	lrg_voxel_volume_paste (dst, src, 4, 4, 4, FALSE);
	g_assert_cmpuint (lrg_voxel_volume_get (dst, 5, 5, 5), ==, 0);
	/* clipped at the far edge */
	lrg_voxel_volume_paste (dst, src, 5, 5, 5, FALSE);
	g_assert_cmpuint (lrg_voxel_volume_get (dst, 5, 5, 5), ==, 1);
}

static void
test_volume_bytes (void)
{
	g_autoptr(LrgVoxelVolume) vol = lrg_voxel_volume_new (7, 3, 9);
	g_autoptr(LrgVoxelVolume) back = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *data;
	gsize len;
	gsize cut;
	guint i;

	lrg_voxel_volume_set_name (vol, "héllo");
	for (i = 0; i < 40; i++)
		lrg_voxel_volume_set (vol, (gint) (i % 7), (gint) (i % 3), (gint) (i % 9), (guint16) (i + 1));
	lrg_voxel_volume_set_density (vol, 1, 1, 1, 9);
	bytes = lrg_voxel_volume_to_bytes (vol);
	back = lrg_voxel_volume_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_voxel_volume_equal (vol, back));
	g_assert_cmpuint (lrg_voxel_volume_checksum (vol), ==, lrg_voxel_volume_checksum (back));
	g_assert_cmpstr (lrg_voxel_volume_get_name (back), ==, "héllo");

	data = g_bytes_get_data (bytes, &len);
	for (cut = 0; cut < len; cut++)
	{
		g_autoptr(GBytes) part = g_bytes_new (data, cut);
		g_autoptr(LrgVoxelVolume) bad = NULL;
		g_autoptr(GError) err = NULL;

		bad = lrg_voxel_volume_new_from_bytes (part, &err);
		g_assert_null (bad);
		g_assert_error (err, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
	}
	/* a run longer than the volume */
	{
		g_autofree guint8 *copy = g_memdup2 (data, len);
		g_autoptr(GBytes) mutated = NULL;
		g_autoptr(LrgVoxelVolume) bad = NULL;
		g_autoptr(GError) err = NULL;
		gsize runs = 4 + 4 + 12 + 4 + strlen ("héllo") + 4;

		copy[runs + 2] = 0xff;
		copy[runs + 3] = 0xff;
		mutated = g_bytes_new (copy, len);
		bad = lrg_voxel_volume_new_from_bytes (mutated, &err);
		g_assert_null (bad);
		g_assert_error (err, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
	}
}

/* ==========================================================================
 * Mods: LrgVoxelBlockProvider
 * ========================================================================== */

/* A provider adding two blocks from YAML, or a broken document. */
#define TEST_TYPE_BLOCK_MOD (test_block_mod_get_type ())
G_DECLARE_FINAL_TYPE (TestBlockMod, test_block_mod, TEST, BLOCK_MOD, GObject)

struct _TestBlockMod
{
	GObject  parent_instance;
	gboolean broken;
};

static gboolean
test_block_mod_add_blocks (LrgVoxelBlockProvider  *provider,
                           LrgVoxelBlockRegistry  *registry,
                           GError                **error)
{
	TestBlockMod *self = TEST_BLOCK_MOD (provider);
	const gchar  *doc = self->broken ? "blocks:\n  - color: \"#ff0000\"\n"
	                                 : "blocks:\n  - name: marble\n    color: \"#f0f0f0\"\n"
	                                   "  - name: lava\n    color: \"#ff6020\"\n    emission: 15\n";

	return lrg_voxel_block_registry_load_from_data (registry, doc, -1, NULL, error);
}

static void
test_block_mod_provider_init (LrgVoxelBlockProviderInterface *iface)
{
	iface->add_blocks = test_block_mod_add_blocks;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (TestBlockMod, test_block_mod, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_VOXEL_BLOCK_PROVIDER, test_block_mod_provider_init))

static void
test_block_mod_class_init (TestBlockModClass *klass)
{
}

static void
test_block_mod_init (TestBlockMod *self)
{
}

/* A provider appends after the game's blocks, in order; a broken one
 * fails without adding anything; a mod manager with no mods succeeds and
 * changes nothing. */
static void
test_block_provider (void)
{
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(TestBlockMod)          mod = g_object_new (TEST_TYPE_BLOCK_MOD, NULL);
	g_autoptr(TestBlockMod)          bad = g_object_new (TEST_TYPE_BLOCK_MOD, NULL);
	g_autoptr(LrgModManager)         manager = lrg_mod_manager_new ();
	g_autoptr(GError)                error = NULL;
	guint                            before;

	g_assert_cmpuint (lrg_voxel_block_registry_add (reg, "stone", NULL), ==, 1);
	g_assert_true (lrg_voxel_block_provider_add_blocks (LRG_VOXEL_BLOCK_PROVIDER (mod), reg, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_lookup (reg, "marble"), ==, 2);
	g_assert_cmpuint (lrg_voxel_block_registry_lookup (reg, "lava"), ==, 3);

	before = lrg_voxel_block_registry_get_count (reg);
	bad->broken = TRUE;
	g_assert_false (lrg_voxel_block_provider_add_blocks (LRG_VOXEL_BLOCK_PROVIDER (bad), reg, &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
	g_clear_error (&error);
	g_assert_cmpuint (lrg_voxel_block_registry_get_count (reg), ==, before);

	g_assert_true (lrg_mod_manager_add_voxel_blocks (manager, reg, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_get_count (reg), ==, before);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/registry/defaults", test_registry_defaults);
	g_test_add_func ("/voxel/registry/copy", test_registry_copy);
	g_test_add_func ("/voxel/registry/yaml", test_registry_yaml);
	g_test_add_func ("/voxel/registry/yaml-errors", test_registry_yaml_errors);
	g_test_add_func ("/voxel/registry/shape", test_registry_shape);
	g_test_add_func ("/voxel/registry/emission-state", test_registry_emission_state);
	g_test_add_func ("/voxel/palette/basics", test_palette);
	g_test_add_func ("/voxel/volume/basics", test_volume_basics);
	g_test_add_func ("/voxel/volume/trim-crop", test_volume_trim_crop);
	g_test_add_func ("/voxel/volume/rotate-mirror", test_volume_rotate_mirror);
	g_test_add_func ("/voxel/volume/paste", test_volume_paste);
	g_test_add_func ("/voxel/volume/bytes", test_volume_bytes);
	g_test_add_func ("/voxel/registry/mod-provider", test_block_provider);

	return g_test_run ();
}
