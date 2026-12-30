/* test-condition-look.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Wet, dirty, rusty and charred things look so when a level says that they shall, spot by
 * spot; and nothing is drawn, and nothing made, when it does not.
 */

#include <glib/gstdio.h>
#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <string.h>

#define STEP (1.0f / 60.0f)

#define near(a, b, room) g_assert_cmpfloat (fabs ((gdouble) (a) - (gdouble) (b)), <=, (room))

/* ==========================================================================
 * Levels
 * ========================================================================== */

static LrgWorld3D *
open_level (const gchar *head,
            const gchar *nodes)
{
	g_autofree gchar    *dir = g_dir_make_tmp ("made-of-XXXXXX", NULL);
	g_autofree gchar    *path = g_build_filename (dir, "place.rlevel", NULL);
	g_autofree gchar    *text = g_strconcat ("type: level\nname: place\n", head, "\nnodes:\n", nodes, NULL);
	g_autoptr(GError)    error = NULL;
	g_autoptr(LrgLevel)  level = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();

	g_assert_true (g_file_set_contents (path, text, -1, &error));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_unlink (path);
	g_rmdir (dir);
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, STEP);
}

static LrgEntity3D *
thing_of (LrgWorld3D  *world,
          const gchar *name)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return entity;
}

/* a box of the level: what is drawn, what is touched, and more components */
static gchar *
box (const gchar *name,
     gdouble      x,
     gdouble      y,
     gdouble      z,
     gdouble      w,
     gdouble      h,
     gdouble      d,
     const gchar *kind,
     const gchar *made_of,
     const gchar *more)
{
	g_autoptr(GString) s = g_string_new (NULL);
	gchar              n[9][G_ASCII_DTOSTR_BUF_SIZE];
	const gdouble      v[9] = { x, y, z, w, h, d, 0.5 * w, 0.5 * h, 0.5 * d };
	guint              i;

	for (i = 0; i < 9; i++)
		g_ascii_formatd (n[i], sizeof n[i], "%.6g", v[i]);
	g_string_append_printf (s, "  - name: %s\n    transform: {location: [%s, %s, %s]}\n"
	                        "    visual: {kind: primitive, primitive: cube, params: {size_x: %s, size_y: %s, size_z: %s}}\n    components:\n",
	                        name, n[0], n[1], n[2], n[3], n[4], n[5]);
	/* a sheet of paper is too thin for a collider */
	if (kind != NULL)
		g_string_append_printf (s, "      - {type: rigid-body3d, props: {body-kind: %s}}\n"
	                        "      - {type: collider3d, props: {kind: box, half-extent-x: %s, half-extent-y: %s, half-extent-z: %s}}\n",
	                        kind, n[6], n[7], n[8]);
	if (made_of != NULL)
		g_string_append_printf (s, "      - {type: weight3d, props: {made-of: \"%s\"}}\n", made_of);
	if (more != NULL)
		g_string_append_printf (s, "      - %s\n", more);
	return g_string_free (g_steal_pointer (&s), FALSE);
}

static LrgConditionComponent *
condition_of (LrgWorld3D  *world,
              const gchar *name)
{
	LrgComponent *it = lrg_entity3d_get_component (thing_of (world, name), LRG_TYPE_CONDITION_COMPONENT);

	g_assert_nonnull (it);
	return LRG_CONDITION_COMPONENT (it);
}

/* what is over the look of a thing at a place: its hiding share */
static gdouble
hides (LrgWorld3D       *world,
       const gchar      *name,
       gdouble           x,
       gdouble           y,
       gdouble           z,
       LrgConditionLook *look)
{
	const gfloat at[3] = { (gfloat) x, (gfloat) y, (gfloat) z };

	return lrg_condition_component_look_at (condition_of (world, name), at, look) ? look->color[3] : -1.0;
}

static void
test_spots (void)
{
	g_autofree gchar     *shirt = box ("Shirt", 0, 1, 0, 0.6, 0.6, 0.01, "static", "cotton", NULL);
	g_autofree gchar     *plate = box ("Plate", 2, 1, 0, 0.6, 0.6, 0.01, "static", "mild-steel", NULL);
	g_autofree gchar     *board = box ("Board", 4, 1, 0, 0.6, 0.6, 0.02, "static", "pine", "{type: condition3d, props: {shows: true}}");
	g_autofree gchar     *nodes = g_strconcat (shirt, plate, board, NULL);
	g_autoptr(LrgWorld3D) world = open_level ("materials: {soaking: {on: on, shows: 1}, decay: {on: on, shows: 1}, heat: on}", nodes);
	const gfloat          at[3][3] = { { 0.15f, 1.15f, 0.005f }, { 2.0f, 1.0f, 0.005f }, { 4.0f, 1.0f, 0.01f } };
	LrgConditionLook      look, other;

	run (world, 0.1);
	/* dry, clean, bright: nothing */
	near (hides (world, "Shirt", 0.15, 1.15, 0.005, &look), 0.0, 1e-3);
	near (hides (world, "Plate", 2, 1, 0.005, &look), 0.0, 1e-2);

	/* 5 g of water at one place */
	g_assert_cmpfloat (lrg_condition_component_happen (condition_of (world, "Shirt"), LRG_CONDITION_WATER, at[0], 0.05, 0.005), >, 0.004);
	g_assert_cmpfloat (hides (world, "Shirt", 0.15, 1.15, 0.005, &look), >, 0.3);
	/* it is darker there, not of another colour */
	g_assert_cmpfloat (look.color[0] + look.color[1] + look.color[2], <, 0.01);
	near (hides (world, "Shirt", -0.2, 0.8, 0.005, &other), 0.0, 0.02);

	/* 20 um of rust: brown and dull */
	g_assert_cmpfloat (lrg_condition_component_happen (condition_of (world, "Plate"), LRG_CONDITION_RUST, at[1], 0.1, 20e-6 * G_PI * 0.01), >, 0.0);
	g_assert_cmpfloat (hides (world, "Plate", 2, 1, 0.005, &look), >, 0.8);
	g_assert_cmpfloat (look.color[0], >, 1.3 * look.color[2]);
	g_assert_cmpfloat (look.roughness, >, 0.8);

	/* char, for a thing that says it itself and not the level */
	g_assert_cmpfloat (lrg_condition_component_happen (condition_of (world, "Board"), LRG_CONDITION_CHAR, at[2], 0.1, 2e-3 * G_PI * 0.01), >, 0.0);
	g_assert_cmpfloat (hides (world, "Board", 4, 1, 0.01, &look), >, 0.8);
	g_assert_cmpfloat (look.color[0], <, 0.1);
	/* and mud */
	g_assert_cmpfloat (lrg_condition_component_happen (condition_of (world, "Shirt"), "mud", at[0], 0.05, 0.01), >, 0.0);
	(void) hides (world, "Shirt", 0.15, 1.15, 0.005, &other);
	g_assert_cmpfloat (other.color[0], >, 0.05);
	g_assert_cmpfloat (other.color[0], >, other.color[2]);
}

/* cloth that hangs: where water was thrown at it, a while later lower, and heavier */
static void
test_cloth (void)
{
	const gchar *towel = "  - name: Towel\n    transform: {location: [0, 2, 0]}\n    components:\n"
	                     "      - {type: cloth3d, props: {width: 0.7, height: 1.1, columns: 15, rows: 23, pin-edges: top}}\n"
	                     "      - {type: weight3d, props: {made-of: cotton 0.9 mm}}\n";
	g_autoptr(LrgWorld3D) world = open_level ("materials: {weight: on, soaking: {on: on, shows: 1}}", towel);
	LrgClothComponent    *cloth = LRG_CLOTH_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Towel"), LRG_TYPE_CLOTH_COMPONENT));
	const gfloat          at[3] = { 0.35f, 1.5f, 0.0f };
	LrgConditionLook      look;
	gdouble               dry;

	run (world, 0.2);
	dry = lrg_cloth_get_total_mass (lrg_cloth_component_get_cloth (cloth));
	/* 556 kg/m3 by 0.9 mm by 0.77 m2 */
	near (dry, 0.385, 0.03);
	g_assert_cmpfloat (lrg_condition_component_happen (condition_of (world, "Towel"), LRG_CONDITION_WATER, at, 0.15, 0.06), >, 0.05);
	run (world, 0.2);
	g_assert_cmpfloat (hides (world, "Towel", 0.35, 1.5, 0.0, &look), >, 0.3);
	near (hides (world, "Towel", 0.65, 1.95, 0.0, &look), 0.0, 0.02);
	near (lrg_cloth_get_total_mass (lrg_cloth_component_get_cloth (cloth)), dry + 0.06, 0.01);
}

/* beads and films are the drops' to draw, what is in the material and dried mud are not */
static void
test_drops (void)
{
	g_autofree gchar     *board = box ("Board", 0, 1, 0, 0.6, 0.6, 0.02, "static", "pine", "{type: surface-drops3d}");
	g_autofree gchar     *plain = box ("Plain", 2, 1, 0, 0.6, 0.6, 0.02, "static", "pine", NULL);
	g_autofree gchar     *nodes = g_strconcat (board, plain, NULL);
	g_autoptr(LrgWorld3D) world = open_level ("materials: {drops: on, soaking: {on: on, shows: 1}}", nodes);
	static const gchar *const names[2] = { "Board", "Plain" };
	LrgConditionLook      look;
	guint                 i;

	run (world, 0.1);
	for (i = 0; i < 2; i++)
	{
		const gfloat x = 2.0f * i, at[3] = { x, 1.0f, 0.01f };

		(void) lrg_condition_component_happen (condition_of (world, names[i]), "mud", at, 0.05, 0.01);
		g_assert_cmpfloat (hides (world, names[i], x, 1, 0.01, &look), >, 0.5);
		(void) lrg_condition_component_happen (condition_of (world, names[i]), LRG_CONDITION_WATER, NULL, 0.0, 0.1);
		g_assert_cmpfloat (hides (world, names[i], x + 0.2, 1.2, 0.01, &look), >, 0.2);
		/* a film: where drops are, it is not here */
		(void) lrg_condition_component_happen (condition_of (world, names[i]), LRG_CONDITION_FILM, NULL, 0.0, 0.05);
		(void) hides (world, names[i], x + 0.2, 1.2, 0.01, &look);
		g_test_message ("%s: roughness %.2f under a film", names[i], look.roughness);
		if (i == 0)
			g_assert_cmpfloat (look.roughness, >, 0.5);
		else
			g_assert_cmpfloat (look.roughness, <, 0.5);
	}
}

static void
test_off (void)
{
	g_autofree gchar     *shirt = box ("Shirt", 0, 1, 0, 0.6, 0.6, 0.01, "static", "cotton", NULL);
	g_autoptr(LrgWorld3D) world = open_level ("materials: {soaking: on, decay: on, heat: on}", shirt);
	const gfloat          at[3] = { 0.15f, 1.15f, 0.005f };
	LrgConditionLook      look;

	run (world, 0.1);
	(void) lrg_condition_component_happen (condition_of (world, "Shirt"), LRG_CONDITION_WATER, at, 0.05, 0.005);
	run (world, 0.5);
	near (hides (world, "Shirt", 0.15, 1.15, 0.005, &look), -1.0, 0.0);
	g_assert_cmpuint (lrg_entity3d_get_n_children (thing_of (world, "Shirt")), ==, 0);
	/* the setting alone switches nothing on */
	lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (world)), "soaking: {on: off, shows: 1}, decay: off, heat: off", NULL);
	near (hides (world, "Shirt", 0.15, 1.15, 0.005, &look), -1.0, 0.0);
}

/* Blood on a thing is that of the wounds: their colour, another one when they say so, and
 * none at all at the level "none". */
static void
test_blood (void)
{
	g_autoptr(LrgConditionKinds) kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgCondition)      condition = lrg_condition_new (kinds, 1.0, 0.0);
	g_autoptr(LrgWoundSettings)  rules = lrg_wound_settings_new ();
	LrgSubstance                *cotton = lrg_substance_library_get (lrg_substance_library_get_default (), "cotton", NULL);
	const guint                  blood = (guint) lrg_condition_kinds_find_layer (kinds, "blood");
	const gfloat                 at[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                       under[4];
	gfloat                       color[3];
	LrgConditionLook             look;
	guint                        i;

	/* a tenth of a millimetre and more: nothing below it is seen */
	(void) lrg_condition_add_layer (condition, blood, at, 0.0, 0.1, 1.0);
	(void) lrg_substance_get_color (cotton, lrg_substance_property_find ("color"), under);
	for (i = 0; i < 3; i++)
		under[i] = powf ((under[i] + 0.055f) / 1.055f, 2.4f);
	lrg_blood_get_color (NULL, 0.5, 1.0, 0.0, under, color);
	lrg_condition_look_init (&look, condition, cotton, 0, LRG_CONDITION_SHOWS_LAYERS);
	for (i = 0; i < 3; i++)
		near (look.color[i] <= 0.04045f ? look.color[i] / 12.92f : powf ((look.color[i] + 0.055f) / 1.055f, 2.4f), color[i], 1e-3);
	near (look.color[3], 1.0, 0.01);
	g_assert_cmpfloat (look.color[0], >, 2.0f * look.color[1]);
	/* green */
	g_object_set (rules, "color", "#20c040", NULL);
	lrg_condition_look_init_with_blood (&look, condition, cotton, 0, LRG_CONDITION_SHOWS_LAYERS, rules);
	g_assert_cmpfloat (look.color[1], >, 2.0f * look.color[0]);
	g_object_set (rules, "color", "dust", NULL);
	lrg_condition_look_init_with_blood (&look, condition, cotton, 0, LRG_CONDITION_SHOWS_LAYERS, rules);
	near (look.color[3], 0.0, 0.0);
	g_object_set (rules, "color", "real", "level", LRG_WOUND_LEVEL_NONE, NULL);
	lrg_condition_look_init_with_blood (&look, condition, cotton, 0, LRG_CONDITION_SHOWS_LAYERS, rules);
	near (look.color[3], 0.0, 0.0);
}

/* one record of a thing far away is as dark in the mean as its spots are */
static void
test_far (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) surface = lrg_condition_surface_new_grid (48, 48, 0.8, 0.8);
	g_autoptr(LrgCondition)        condition = lrg_condition_new_on (kinds, surface, 0.0);
	LrgSubstance                  *cotton = lrg_substance_library_get (lrg_substance_library_get_default (), "cotton", NULL);
	const guint                    water = (guint) lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_WATER);
	const gfloat                   at[3] = { 0.4f, -0.4f, 0.0f };
	const guint                    n = lrg_condition_surface_get_n_cells (surface);
	LrgConditionLook               look;
	gdouble                        near_by = 0.0;
	guint                          i;

	(void) lrg_condition_add (condition, water, at, 0.15, 0.02);
	for (i = 0; i < n; i++)
	{
		lrg_condition_look_init (&look, condition, cotton, i, LRG_CONDITION_SHOWS_ALL);
		g_assert_cmpfloat (look.color[3], >=, 0.0f);
		g_assert_cmpfloat (look.color[3], <=, 1.0f);
		near_by += look.color[3] / n;
	}
	lrg_condition_set_detail (condition, 1);
	lrg_condition_look_init (&look, condition, cotton, 0, LRG_CONDITION_SHOWS_ALL);
	g_test_message ("hides %.4f by spots, %.4f as one record", near_by, look.color[3]);
	/* 5 of 255 are not seen from where a thing is one record */
	near (look.color[3], near_by, 5.0 / 255.0);
	/* what is not asked for is not there */
	lrg_condition_look_init (&look, condition, cotton, 0, LRG_CONDITION_SHOWS_CHAR);
	near (look.color[3], 0.0, 0.0);
	{
		/* coats lie one over the other, the last on top */
		const gfloat red[3] = { 1.0f, 0.0f, 0.0f }, green[3] = { 0.0f, 1.0f, 0.0f };
		LrgConditionLook *copy;

		memset (&look, 0, sizeof look);
		lrg_condition_look_put (&look, red, 1.0, 0.2);
		lrg_condition_look_put (&look, green, 0.25, 0.6);
		copy = lrg_condition_look_copy (&look);
		near (copy->color[0], 0.75, 1e-6);
		near (copy->color[1], 0.25, 1e-6);
		near (copy->roughness, 0.3, 1e-6);
		near (copy->color[3], 1.0, 1e-6);
		lrg_condition_look_free (copy);
	}
}

static void
paint_blue (LrgConditionComponent *component,
            const LrgCondition    *condition,
            guint                  cell,
            LrgConditionLook      *look,
            gpointer               user_data)
{
	const gfloat blue[3] = { 0.0f, 0.0f, 1.0f };

	g_assert_true (LRG_IS_CONDITION_COMPONENT (component) && condition != NULL);
	(void) cell;
	(*(guint *) user_data)++;
	lrg_condition_look_put (look, blue, 1.0, 0.5);
}

/* a painter that lays hands on what it paints */
static void
paint_and_change (LrgConditionComponent *component,
                  const LrgCondition    *condition,
                  guint                  cell,
                  LrgConditionLook      *look,
                  gpointer               user_data)
{
	const gdouble area = lrg_condition_get_area (condition);

	(void) look;
	(void) cell;
	g_assert_cmpfloat (lrg_condition_component_happen (component, "film", NULL, 0.0, 0.1), ==, 0.0);
	g_object_set (component, "thickness", 1e-3 * (1.0 + *(guint *) user_data), "spots", 100u + *(guint *) user_data, NULL);
	(*(guint *) user_data)++;
	/* it is still there */
	g_assert_cmpfloat (lrg_condition_get_area (condition), ==, area);
}

static void
gone (gpointer data)
{
	*(guint *) data = 1000000;
}

static void
test_painter (void)
{
	guint count = 0;

	{
		g_autofree gchar     *shirt = box ("Shirt", 0, 1, 0, 0.6, 0.6, 0.01, "static", "cotton", NULL);
		g_autoptr(LrgWorld3D) world = open_level ("materials: {soaking: {on: on, shows: 0.5}}", shirt);
		LrgConditionLook      look;

		run (world, 0.1);
		lrg_condition_component_set_painter (condition_of (world, "Shirt"), paint_blue, &count, gone);
		near (hides (world, "Shirt", 0.0, 1.0, 0.005, &look), 1.0, 1e-6);
		near (look.color[2], 1.0, 1e-6);
		g_assert_cmpuint (count, ==, 1);
	}
	g_assert_cmpuint (count, ==, 1000000);
	/* what it changes counts when it is done */
	count = 0;
	{
		g_autofree gchar      *shirt = box ("Shirt", 0, 1, 0, 0.6, 0.6, 0.01, "static", "cotton", NULL);
		g_autoptr(LrgWorld3D)  world = open_level ("materials: {soaking: {on: on, shows: 0.5}}", shirt);
		LrgConditionComponent *thing = NULL;
		LrgConditionLook       look;
		guint                  round;

		run (world, 0.1);
		thing = condition_of (world, "Shirt");
		lrg_condition_component_set_painter (thing, paint_and_change, &count, NULL);
		for (round = 0; round < 3; round++)
		{
			(void) hides (world, "Shirt", 0.0, 1.0, 0.005, &look);
			run (world, 0.1);
		}
		g_assert_cmpuint (count, >=, 3);
		lrg_condition_component_set_painter (thing, NULL, NULL, NULL);
		g_assert_cmpfloat (lrg_condition_component_happen (thing, "film", NULL, 0.0, 0.1), >, 0.0);
	}
}

/* the mean of a patch of a picture, 0 .. 255 */
static gdouble
bright (GrlImage *image,
        gint      x,
        gint      y)
{
	gsize         size = 0;
	const guint8 *data = grl_image_get_pixels (image, &size);
	const gint    wide = grl_image_get_width (image);
	gdouble       sum = 0.0;
	gint          u, v;

	g_assert_cmpuint (size, ==, 4 * (gsize) wide * (gsize) grl_image_get_height (image));
	for (v = -4; v <= 4; v++)
		for (u = -4; u <= 4; u++)
		{
			const guint8 *c = data + 4 * ((y + v) * wide + x + u);

			sum += (c[0] + c[1] + c[2]) / 3.0 / 81.0;
		}
	return sum;
}

static void
test_drawn (void)
{
	g_autofree gchar             *shirt = box ("Shirt", 0, 1, 0, 0.8, 0.8, 0.02, "static", "cotton", NULL);
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GrlRenderTexture)   canvas = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	gdouble                       seen[3][2];
	guint                         round;

	if (g_getenv ("DISPLAY") == NULL)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	window = grl_window_new (200, 200, "look");
	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	renderer = lrg_world3d_renderer_new ();
	canvas = grl_render_texture_new (200, 200);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_position_xyz (camera, 0.0f, 1.0f, 1.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 1.0f, 0.0f);
	/* never wet, wet and shown, wet and not shown */
	for (round = 0; round < 3; round++)
	{
		g_autoptr(LrgWorld3D) world = open_level (round == 2 ? "materials: {soaking: on}" : "materials: {soaking: {on: on, shows: 1}}", shirt);
		const gfloat          at[3] = { 0.2f, 1.0f, 0.01f };
		guint                 i;

		run (world, 0.1);
		if (round > 0)
			(void) lrg_condition_component_happen (condition_of (world, "Shirt"), LRG_CONDITION_WATER, at, 0.12, 0.05);
		for (i = 0; i < 8; i++)
		{
			run (world, STEP);
			grl_window_begin_drawing (window);
			g_assert_true (lrg_world3d_renderer_render (renderer, world, camera, canvas, 0, 0));
			grl_window_end_drawing (window);
		}
		{
			g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (canvas);
			g_autoptr(GrlImage)   image = grl_texture_to_image (texture);

			seen[round][0] = bright (image, 100 + 35, 100);
			seen[round][1] = bright (image, 100 - 35, 100);
		}
		g_assert_cmpuint (lrg_entity3d_get_n_children (thing_of (world, "Shirt")), ==, round == 1 ? 1 : 0);
	}
	g_test_message ("dry %.0f %.0f, wet %.0f %.0f, not shown %.0f %.0f", seen[0][0], seen[0][1], seen[1][0], seen[1][1], seen[2][0], seen[2][1]);
	/* dark where it is wet, as ever beside it, and bit for bit as ever when it is not shown */
	g_assert_cmpfloat (seen[1][0], <, 0.85 * seen[0][0]);
	near (seen[1][1], seen[0][1], 2.0);
	near (seen[2][0], seen[0][0], 0.0);
	near (seen[2][1], seen[0][1], 0.0);
	{
		/* the window is closed and another one opened while the level goes on */
		g_autoptr(LrgWorld3D) world = open_level ("materials: {soaking: {on: on, shows: 1}}", shirt);
		const gfloat          at[3] = { 0.2f, 1.0f, 0.01f };
		gdouble               again[2];
		guint                 i;

		run (world, 0.1);
		(void) lrg_condition_component_happen (condition_of (world, "Shirt"), LRG_CONDITION_WATER, at, 0.12, 0.05);
		for (round = 0; round < 2; round++)
		{
			for (i = 0; i < 4; i++)
			{
				run (world, 0.25);
				grl_window_begin_drawing (window);
				g_assert_true (lrg_world3d_renderer_render (renderer, world, camera, canvas, 0, 0));
				grl_window_end_drawing (window);
			}
			{
				g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (canvas);
				g_autoptr(GrlImage)   image = grl_texture_to_image (texture);

				again[round] = bright (image, 100 + 35, 100);
			}
			if (round == 1)
				break;
			lrg_world3d_renderer_release (renderer);
			g_clear_object (&renderer);
			g_clear_object (&canvas);
			g_clear_object (&window);
			run (world, 0.25);
			window = grl_window_new (200, 200, "look");
			renderer = lrg_world3d_renderer_new ();
			canvas = grl_render_texture_new (200, 200);
		}
		g_test_message ("wet %.0f, in another window %.0f", again[0], again[1]);
		near (again[1], again[0], 3.0);
	}
	lrg_world3d_renderer_release (renderer);
}

/* Mud in clods: a thin coat is spots of all and of nothing where it was one even veil, a thick
 * one hides all, and what is remembered is the same. */
static void
test_grain (void)
{
	g_autofree gchar             *plate = box ("Plate", 0, 1, 0, 0.8, 0.8, 0.02, NULL, NULL, "{type: condition3d, props: {material: mild-steel}}");
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GrlRenderTexture)   canvas = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	gdouble                       spread[4];
	gdouble                       holds[4];
	guint                         round;

	if (g_getenv ("DISPLAY") == NULL)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	window = grl_window_new (200, 200, "grain");
	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	renderer = lrg_world3d_renderer_new ();
	canvas = grl_render_texture_new (200, 200);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_position_xyz (camera, 0.0f, 1.0f, 1.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 1.0f, 0.0f);
	/* bit 0: with a grain; bit 1: thick */
	for (round = 0; round < 4; round++)
	{
		g_autoptr(LrgWorld3D)  world = open_level ("materials: {soaking: {on: on, shows: 1}}", plate);
		LrgConditionComponent *is = condition_of (world, "Plate");
		const gfloat           at[3] = { 0.0f, 1.0f, 0.01f };
		gfloat                 grain = -1.0f;
		gdouble                sum = 0.0;
		gdouble                squares = 0.0;
		guint                  n = 0;
		guint                  i;

		g_object_get (is, "grain", &grain, NULL);
		g_assert_cmpfloat (grain, ==, 0.0f);
		g_object_set (is, "grain", (round & 1u) != 0 ? 0.03f : 0.0f, NULL);
		run (world, 0.1);
		holds[round] = lrg_condition_component_happen (is, "mud", at, 0.6, (round & 2u) != 0 ? 3.0 : 0.06);
		for (i = 0; i < 8; i++)
		{
			run (world, STEP);
			grl_window_begin_drawing (window);
			g_assert_true (lrg_world3d_renderer_render (renderer, world, camera, canvas, 0, 0));
			grl_window_end_drawing (window);
		}
		{
			g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (canvas);
			g_autoptr(GrlImage)   image = grl_texture_to_image (texture);
			gsize                 size = 0;
			const guint8         *data = grl_image_get_pixels (image, &size);
			gint                  x, y;

			for (y = 80; y < 120; y++)
				for (x = 80; x < 120; x++, n++)
				{
					const gdouble v = data[4 * (y * 200 + x)];

					sum += v;
					squares += v * v;
				}
		}
		spread[round] = sqrt (MAX (squares / n - sum / n * (sum / n), 0.0));
	}
	g_test_message ("spread: thin %.1f, in clods %.1f; thick %.1f, in clods %.1f", spread[0], spread[1], spread[2], spread[3]);
	g_assert_cmpfloat (spread[1], >, 2.0 * spread[0] + 3.0);
	g_assert_cmpfloat (spread[3], <, spread[1]);
	g_assert_cmpfloat (holds[0], ==, holds[1]);
	g_assert_cmpfloat (holds[2], ==, holds[3]);
	lrg_world3d_renderer_release (renderer);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/condition-look/spots", test_spots);
	g_test_add_func ("/condition-look/cloth", test_cloth);
	g_test_add_func ("/condition-look/drops", test_drops);
	g_test_add_func ("/condition-look/off", test_off);
	g_test_add_func ("/condition-look/far", test_far);
	g_test_add_func ("/condition-look/blood", test_blood);
	g_test_add_func ("/condition-look/painter", test_painter);
	g_test_add_func ("/condition-look/drawn", test_drawn);
	g_test_add_func ("/condition-look/grain", test_grain);
	return g_test_run ();
}
