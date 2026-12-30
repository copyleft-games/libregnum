/* test-ground-drawing.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What ground3d shows of its ground in a level: how much of it, what a car prints and
 * throws, that it changes nothing of the simulation, and that a terrain is cut where the
 * ground is drawn, in the colours, in the depth and in the shadows.
 */

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define STEP   (1.0f / 60.0f)
#define WIDTH  320
#define HEIGHT 180

static gboolean have_window;

static const gchar car[] =
	"name: Test car\n"
	"mass: 1200\n"
	"center: [0.0, 0.5, 0]\n"
	"gearbox: {kind: automatic}\n"
	"axles:\n"
	"  - {along: 1.3, driven: true}\n"
	"  - {along: -1.3, driven: true}\n";

static const gchar level[] =
	"type: level\n"
	"name: field\n"
	"nodes:\n"
	"  - name: Field\n"
	"    transform: {location: [5, 0, 0]}\n"
	"    components:\n"
	"      - {type: ground3d, props: {size-x: 30, size-z: 16, soil: loam, depth: 0.4}}\n"
	"  - name: Car\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 77}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.9}}\n"
	"      - {type: motor-vehicle3d, props: {throttle: 1.0}}\n";

static LrgWorld3D *
open_field (LrgGroundComponent **out_field)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, level, -1, &error);
	g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (car, -1, NULL, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();
	LrgComponent                 *is;

	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (from, world, NULL, &error));
	is = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Car"), LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	lrg_motor_vehicle_component_set_def (LRG_MOTOR_VEHICLE_COMPONENT (is), def);
	*out_field = LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Field"), LRG_TYPE_GROUND_COMPONENT));
	return world;
}

/* how many places of a grid round the car have a print */
static guint
count_prints (LrgGroundRenderer *renderer)
{
	guint n = 0;
	gint  x, z;

	for (z = -20; z < 20; z++)
		for (x = -30; x < 150; x++)
			if (lrg_ground_renderer_get_print (renderer, 0.1 * x + 0.05, 0.1 * z + 0.05, NULL, NULL, NULL) > 0.0f)
				n++;
	return n;
}

/* A car leaves prints and throws soil, unless that is switched off. */
static void
test_follows (void)
{
	guint way;

	for (way = 0; way < 2u; way++)
	{
		LrgGroundComponent    *field;
		g_autoptr(LrgWorld3D)  world = open_field (&field);
		LrgGroundRenderer     *renderer;
		guint                  flying, lying, most = 0, i;

		g_object_set (field, "prints", way == 0, "spray", way == 0 ? 1.0f : 0.0f, NULL);
		renderer = lrg_ground_component_get_renderer (field);
		g_assert_nonnull (renderer);
		g_assert_true (lrg_ground_renderer_get_ground (renderer) == lrg_ground_component_get_ground (field));
		for (i = 0; i < 180u; i++)
		{
			const gdouble eye[3] = { 0.0, 2.0, 0.0 };

			lrg_world3d_step (world, STEP);
			lrg_world3d_update (world, STEP);
			(void) lrg_ground_renderer_update (renderer, NULL, eye);
			lrg_ground_spray_count (lrg_ground_component_get_spray (field), &flying, &lying, NULL);
			most = MAX (most, flying + lying);
		}
		g_test_message ("%u prints, %u lumps", count_prints (renderer), most);
		if (way == 0)
		{
			g_assert_cmpuint (count_prints (renderer), >, 50);
			g_assert_cmpuint (most, >, 5);
			/* taken away when it is switched off later */
			g_object_set (field, "prints", FALSE, "spray", 0.0f, NULL);
			lrg_ground_spray_count (lrg_ground_component_get_spray (field), &flying, &lying, NULL);
			g_assert_cmpuint (flying + lying, ==, 0);
		}
		else
			g_assert_cmpuint (most, ==, 0);
		g_assert_cmpuint (count_prints (renderer), ==, 0);
	}
}

/* The same to the bit, looked at or not. */
static void
test_only_looks (void)
{
	g_autoptr(GBytes) first = NULL;
	guint             way;

	for (way = 0; way < 3u; way++)
	{
		LrgGroundComponent       *field;
		g_autoptr(LrgWorld3D)     world = open_field (&field);
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autoptr(GBytes)         bytes = NULL;
		guint                     i;

		g_object_set (field, "drawn", way, NULL);
		g_assert_true ((lrg_ground_component_get_renderer (field) != NULL) == (way != LRG_GROUND_DRAWING_NONE));
		g_assert_true ((lrg_ground_component_get_spray (field) != NULL) == (way != LRG_GROUND_DRAWING_NONE));
		for (i = 0; i < 120u; i++)
		{
			lrg_world3d_step (world, STEP);
			lrg_world3d_update (world, STEP);
		}
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (field), buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
		if (first == NULL)
			first = g_steal_pointer (&bytes);
		else
			g_assert_true (g_bytes_equal (first, bytes));
	}
}

/* How much is drawn: all of the area, or only what was touched. */
static void
test_how_much (void)
{
	LrgGroundComponent   *field;
	g_autoptr(LrgWorld3D) world = open_field (&field);
	const gdouble         eye[3] = { 15.0, 2.0, 5.0 };
	LrgGroundRenderer    *renderer = lrg_ground_component_get_renderer (field);
	gint                  column, row;
	gboolean              whole;
	guint                 n, all = 0;

	(void) lrg_ground_renderer_update (renderer, NULL, eye);
	/* those at the rim reach over it, and are drawn up to it */
	for (n = 0; lrg_ground_renderer_get_tile (renderer, n, &column, &row, &whole); n++)
		all += whole ? 1 : 0;
	g_assert_cmpuint (all, >=, 24);
	g_assert_cmpuint (all, <, n);
	/* 300 by 160 columns are 10 by 5 tiles of 32, and one more where they do not begin with one */
	g_assert_cmpuint (n, >=, 50);
	g_assert_cmpuint (n, <=, 66);
	g_object_set (field, "drawn", LRG_GROUND_DRAWING_TOUCHED, NULL);
	renderer = lrg_ground_component_get_renderer (field);
	(void) lrg_ground_renderer_update (renderer, NULL, eye);
	g_assert_false (lrg_ground_renderer_get_tile (renderer, 0, &column, &row, &whole));
	(void) lrg_ground_dig (lrg_ground_component_get_ground (field), 15.0, 5.0, 0.5, -0.2, NULL);
	(void) lrg_ground_renderer_update (renderer, NULL, eye);
	g_assert_true (lrg_ground_renderer_get_tile (renderer, 0, &column, &row, &whole));
	g_assert_false (whole);
	g_object_set (field, "drawn", LRG_GROUND_DRAWING_NONE, NULL);
	g_assert_null (lrg_ground_component_get_renderer (field));
}

static void
test_type (void)
{
	g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_GROUND_DRAWING);

	g_assert_cmpuint (klass->n_values, ==, 3);
	g_assert_cmpint (g_enum_get_value_by_nick (klass, "touched")->value, ==, LRG_GROUND_DRAWING_TOUCHED);
}

/* ==========================================================================
 * In a picture
 * ========================================================================== */

typedef struct
{
	LrgWorld3D          *world;
	LrgGroundComponent  *field;
	LrgTerrainComponent *terrain;
} Hills;

/* a flat terrain with a square of ground of 12 m in the middle, at 32, 32 */
static void
open_hills (Hills            *h,
            LrgGroundDrawing  drawn)
{
	g_autoptr(LrgTerrainAsset) asset = lrg_terrain_asset_new (4, 4, 16.0f, 16);
	LrgEntity3D               *hills = lrg_entity3d_new_with_name ("Hills");
	LrgEntity3D               *place = lrg_entity3d_new_with_name ("Place");
	const gfloat               at[3] = { 32.0f, 0.0f, 32.0f };

	h->world = lrg_world3d_new ();
	h->field = lrg_ground_component_new (12.0f, 12.0f);
	h->terrain = lrg_terrain_component_new_with_asset (asset);
	lrg_world3d_ensure_physics (h->world);
	lrg_entity3d_add_component (hills, LRG_COMPONENT (h->terrain));
	lrg_entity3d_set_position (place, at);
	lrg_entity3d_add_component (place, LRG_COMPONENT (h->field));
	g_object_set (h->field, "terrain", "Hills", "soil", LRG_GROUND_SOIL_CLAY, "depth", 2.0f, "drawn", drawn, NULL);
	lrg_world3d_add_entity (h->world, hills);
	lrg_world3d_add_entity (h->world, place);
	lrg_world3d_step (h->world, STEP);
	g_assert_nonnull (lrg_ground_component_get_ground (h->field));
}

static void
take_picture (LrgWorld3DRenderer *renderer,
              LrgWorld3D         *world,
              const gchar        *name,
              Image              *out)
{
	g_autoptr(GrlRenderTexture) picture = grl_render_texture_new (WIDTH, HEIGHT);
	g_autoptr(LrgCamera3D)      camera = lrg_camera3d_new ();
	guint                       i;

	lrg_camera3d_set_position_xyz (camera, 32.0f, 5.0f, 26.0f);
	lrg_camera3d_set_target_xyz (camera, 32.0f, 0.0f, 32.0f);
	lrg_camera3d_set_fovy (camera, 45.0f);
	for (i = 0; i < 4u; i++)
		lrg_world3d_renderer_render (renderer, world, camera, picture, WIDTH, HEIGHT);
	grl_render_texture_begin (picture);
	memset (out, 0, sizeof *out);
	out->data = rlReadScreenPixels (WIDTH, HEIGHT);
	grl_render_texture_end (picture);
	out->width = WIDTH;
	out->height = HEIGHT;
	out->mipmaps = 1;
	out->format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	if (g_getenv ("LRG_TEST_SHOTS") != NULL)
	{
		g_autofree gchar *path = g_strdup_printf ("%s/ground-%s.png", g_getenv ("LRG_TEST_SHOTS"), name);

		ExportImage (*out, path);
	}
}

static gdouble
mean_of (const Image *image,
         guint        x0,
         guint        y0,
         guint        x1,
         guint        y1)
{
	const guint8 *p = image->data;
	gdouble       sum = 0.0;
	guint         x, y, k;

	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
			for (k = 0; k < 3u; k++)
				sum += p[(y * WIDTH + x) * 4u + k];
	return sum / (3.0 * (x1 - x0) * (y1 - y0));
}

static gdouble
differs (const Image *a,
         const Image *b,
         guint        x0,
         guint        y0,
         guint        x1,
         guint        y1)
{
	const guint8 *p = a->data;
	const guint8 *q = b->data;
	gdouble       sum = 0.0;
	guint         x, y, k;

	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
			for (k = 0; k < 3u; k++)
				sum += ABS ((gint) p[(y * WIDTH + x) * 4u + k] - (gint) q[(y * WIDTH + x) * 4u + k]);
	return sum / (3.0 * (x1 - x0) * (y1 - y0));
}

/* A hole is seen through the terrain, with and without the passes that write depth first,
 * and around the ground nothing is another colour. */
static void
test_cut (void)
{
	static const LrgRenderQualityLevel levels[] = { LRG_RENDER_QUALITY_LEVEL_LOW, LRG_RENDER_QUALITY_LEVEL_HIGH };
	guint                              i;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	for (i = 0; i < G_N_ELEMENTS (levels); i++)
	{
		g_autoptr(LrgWorld3DRenderer) renderer = lrg_world3d_renderer_new ();
		g_autoptr(LrgRenderQuality)   quality = lrg_render_quality_new (levels[i]);
		g_autofree gchar             *name = g_strdup_printf ("hole-%u", i);
		g_autofree gchar             *plain_name = g_strdup_printf ("plain-%u", i);
		Hills                         h;
		Image                         plain, hole, again;

		lrg_world3d_renderer_set_quality (renderer, quality);
		open_hills (&h, LRG_GROUND_DRAWING_TOUCHED);
		take_picture (renderer, h.world, plain_name, &plain);
		(void) lrg_ground_dig (lrg_ground_component_get_ground (h.field), 32.0, 32.0, 0.9, -0.8, NULL);
		take_picture (renderer, h.world, name, &hole);
		g_test_message ("level %u: %.1f in the hole, %.1f before; beside it another by %.2f", (guint) levels[i],
		                mean_of (&hole, 145, 80, 175, 100), mean_of (&plain, 145, 80, 175, 100), differs (&plain, &hole, 0, 0, 60, HEIGHT));
		/* the terrain does not lie over it */
		g_assert_cmpfloat (differs (&plain, &hole, 145, 80, 175, 100), >, 12.0);
		g_assert_cmpfloat (differs (&plain, &hole, 0, 0, 60, HEIGHT), <, 1.5);
		/* and lies there again when the ground is not drawn any more */
		g_object_set (h.field, "drawn", LRG_GROUND_DRAWING_NONE, NULL);
		take_picture (renderer, h.world, "none", &again);
		g_assert_cmpfloat (differs (&plain, &again, 0, 0, WIDTH, HEIGHT), <, 1.0);
		UnloadImage (plain);
		UnloadImage (hole);
		UnloadImage (again);
		g_object_unref (h.world);
		lrg_world3d_renderer_release (renderer);
	}
}

/* With all of it drawn one sees the soil and not the terrain, up to the edge. */
static void
test_all (void)
{
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	Hills                         none, all;
	Image                         a, b;
	guint                         i;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	renderer = lrg_world3d_renderer_new ();
	open_hills (&none, LRG_GROUND_DRAWING_NONE);
	open_hills (&all, LRG_GROUND_DRAWING_ALL);
	take_picture (renderer, none.world, "without", &a);
	take_picture (renderer, all.world, "all", &b);
	g_assert_cmpfloat (differs (&a, &b, 120, 70, 200, 110), >, 8.0);
	/* no sky between the two: that alone is blue here */
	{
		const guint8 *p = b.data;
		guint         sky = 0;

		for (i = 0; i < WIDTH * HEIGHT; i++)
			sky += p[i * 4u + 2u] > p[i * 4u] + 6u;
		g_test_message ("%u pixels of sky", sky);
		g_assert_cmpuint (sky, ==, 0);
	}
	UnloadImage (a);
	UnloadImage (b);
	g_object_unref (none.world);
	g_object_unref (all.world);
	lrg_world3d_renderer_release (renderer);
}

int
main (int    argc,
      char **argv)
{
	g_autoptr(GrlWindow) window = NULL;
	g_autoptr(GError)    error = NULL;
	int                  result;

	g_test_init (&argc, &argv, NULL);
	if (g_getenv ("DISPLAY") != NULL || grl_window_set_offscreen (TRUE))
	{
		SetTraceLogLevel (LOG_WARNING);
		if (!grl_window_set_offscreen (TRUE))
			SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (WIDTH, HEIGHT, "test-ground-drawing");
		have_window = grl_window_is_ready (window);
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
		g_error ("%s", error->message);
	g_test_add_func ("/ground/drawing/type", test_type);
	g_test_add_func ("/ground/drawing/follows", test_follows);
	g_test_add_func ("/ground/drawing/only-looks", test_only_looks);
	g_test_add_func ("/ground/drawing/how-much", test_how_much);
	g_test_add_func ("/ground/drawing/cut", test_cut);
	g_test_add_func ("/ground/drawing/all", test_all);
	result = g_test_run ();
	return result;
}
