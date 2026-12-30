/* test-tire-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tires that are drawn flat where they stand: where each point goes, its normal beside
 * small steps, the copy of a mesh, and the tires of a car in a level.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>

#include "../src/automotive/lrg-tire-look-private.h"

#define STEP (1.0f / 60.0f)

#define SKIP_IF_NO_DISPLAY() \
	do { \
		if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL) \
		{ \
			g_test_skip ("No display available (headless environment)"); \
			return; \
		} \
	} while (0)

/* A tire of 35x12.5R17 that is @give m nearer to the ground than it is round. */
static LrgTireShape
make_shape (gfloat give)
{
	LrgTireShape shape = { 0.4445f, 0.2159f, 0.3175f, { 0.0f, -1.0f, 0.0f }, 0.0f, 0.0f };

	shape.stands = shape.radius - give;
	return shape;
}

static void
test_places (void)
{
	static const gfloat gives[] = { 0.017f, 0.048f, 0.090f };
	const gfloat        up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat              last = 0.0f;
	guint               i;

	for (i = 0; i < G_N_ELEMENTS (gives); i++)
	{
		const LrgTireShape shape = make_shape (gives[i]);
		const gfloat       rim[3] = { 0.0f, -0.2159f, 0.15f };
		const gfloat       top[3] = { 0.1f, 0.43f, 0.15f };
		const gfloat       wall[3] = { 0.0f, -0.33f, 0.155f };
		gfloat             lowest = 0.0f;
		gfloat             flat = 0.0f;
		gfloat             out[3];
		gfloat             n[3];
		gint               k;

		_lrg_tire_look_bend (&shape, rim, up, out, n);
		g_assert_cmpmem (out, sizeof out, rim, sizeof rim);
		_lrg_tire_look_bend (&shape, top, up, out, n);
		g_assert_cmpmem (out, sizeof out, top, sizeof top);
		g_assert_cmpmem (n, sizeof n, up, sizeof up);
		/* the tread is on the ground, not in it, and further round it is as it was */
		for (k = -400; k <= 400; k++)
		{
			const gfloat turn = 0.002f * (gfloat) k;
			const gfloat tread[3] = { 0.4445f * sinf (turn), -0.4445f * cosf (turn), 0.05f };

			_lrg_tire_look_bend (&shape, tread, NULL, out, NULL);
			lowest = MIN (lowest, out[1]);
			if (out[1] < -shape.stands + 0.004f)
				flat = MAX (flat, fabsf (out[0]));
			g_assert_cmpfloat_with_epsilon (out[2], tread[2], 1e-6f);
		}
		g_assert_cmpfloat (lowest, >, -shape.stands - 0.003f);
		g_assert_cmpfloat (lowest, <, -shape.stands + 0.0035f);
		/* the chord of the circle, with room for the round shoulders */
		g_assert_cmpfloat (flat, >, 0.7f * sqrtf (0.4445f * 0.4445f - shape.stands * shape.stands));
		/* a sidewall that has less room goes outward, on both sides alike */
		_lrg_tire_look_bend (&shape, wall, NULL, out, NULL);
		g_assert_cmpfloat (out[2] - wall[2], >, last + 0.5f * (gives[i] - (i > 0 ? gives[i - 1] : 0.0f)));
		last = out[2] - wall[2];
		{
			const gfloat other[3] = { wall[0], wall[1], -wall[2] };
			gfloat       there[3];

			_lrg_tire_look_bend (&shape, other, NULL, there, NULL);
			g_assert_cmpfloat (there[2], ==, -out[2]);
		}
	}
}

/* Twins are one mesh: each of them does by itself what one tire would. */
static void
test_twins (void)
{
	const LrgTireShape one = make_shape (0.05f);
	LrgTireShape       two = one;
	guint              i;

	two.twin = 0.34f;
	for (i = 0; i <= 40; i++)
	{
		const gfloat z = -0.155f + 0.31f * (gfloat) i / 40.0f;
		const gfloat single[3] = { 0.02f, -0.33f, z };
		gfloat       right[3], left[3], alone[3];

		_lrg_tire_look_bend (&one, single, NULL, alone, NULL);
		{
			const gfloat there[3] = { 0.02f, -0.33f, z + 0.17f }, here[3] = { 0.02f, -0.33f, z - 0.17f };

			_lrg_tire_look_bend (&two, there, NULL, right, NULL);
			_lrg_tire_look_bend (&two, here, NULL, left, NULL);
		}
		g_assert_cmpfloat (right[1], ==, alone[1]);
		g_assert_cmpfloat_with_epsilon (right[2] - 0.17f, alone[2], 1e-6f);
		g_assert_cmpfloat_with_epsilon (left[2] + 0.17f, alone[2], 1e-6f);
	}
}

/* The normals follow from the formula; two small steps on the surface have to say the same. */
static void
test_normals (void)
{
	g_autoptr(GRand) random = g_rand_new_with_seed (3);
	guint            tried = 0;
	guint            off = 0;

	while (tried < 50000)
	{
		LrgTireShape shape = make_shape ((gfloat) g_rand_double_range (random, 0.002, 0.10));
		const gfloat turn = (gfloat) g_rand_double_range (random, 3.9, 5.5);
		const gfloat far = (gfloat) g_rand_double_range (random, 0.22, 0.444);
		const gfloat at[3] = { far * cosf (turn), far * sinf (turn), (gfloat) g_rand_double_range (random, -0.155, 0.155) };
		const gfloat lean = (gfloat) g_rand_double_range (random, -0.15, 0.15);
		gfloat       n[3], a[3], b[3], there[3], m[3], beside[3];
		gfloat       size;
		guint        k;

		shape.down[1] = -cosf (lean);
		shape.down[2] = sinf (lean);
		for (k = 0; k < 3; k++)
			n[k] = (gfloat) g_rand_double_range (random, -1.0, 1.0);
		size = sqrtf (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		if (size < 0.2f || n[0] * n[0] + n[1] * n[1] < 0.01f)
			continue;
		for (k = 0; k < 3; k++)
			n[k] /= size;
		size = sqrtf (n[0] * n[0] + n[1] * n[1]);
		a[0] = n[1] / size;
		a[1] = -n[0] / size;
		a[2] = 0.0f;
		b[0] = n[1] * a[2] - n[2] * a[1];
		b[1] = n[2] * a[0] - n[0] * a[2];
		b[2] = n[0] * a[1] - n[1] * a[0];
		for (k = 0; k < 3; k++)
		{
			a[k] = at[k] + 0.001f * a[k];
			b[k] = at[k] + 0.001f * b[k];
		}
		_lrg_tire_look_bend (&shape, at, n, there, m);
		_lrg_tire_look_bend (&shape, a, NULL, a, NULL);
		_lrg_tire_look_bend (&shape, b, NULL, b, NULL);
		for (k = 0; k < 3; k++)
		{
			a[k] -= there[k];
			b[k] -= there[k];
		}
		beside[0] = a[1] * b[2] - a[2] * b[1];
		beside[1] = a[2] * b[0] - a[0] * b[2];
		beside[2] = a[0] * b[1] - a[1] * b[0];
		size = sqrtf (beside[0] * beside[0] + beside[1] * beside[1] + beside[2] * beside[2]);
		tried++;
		g_assert_cmpfloat_with_epsilon (sqrtf (m[0] * m[0] + m[1] * m[1] + m[2] * m[2]), 1.0f, 1e-4f);
		/* not where a step goes over an edge of the formula */
		if (fabsf (beside[0] * m[0] + beside[1] * m[1] + beside[2] * m[2]) < 0.985f * size)
			off++;
	}
	g_test_message ("%u of %u normals are more than 10 degrees off", off, tried);
	g_assert_cmpuint (off, <, tried / 50);
}

/* A drum around Z, as wide as a tire, with few and long edges. */
static LrgMeshData *
make_drum (gfloat radius)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	GArray      *places = g_array_new (FALSE, FALSE, sizeof (gfloat));
	GArray      *faces = g_array_new (FALSE, FALSE, sizeof (guint32));
	guint        i;

	for (i = 0; i < 48; i++)
	{
		const gfloat turn = (gfloat) i * 2.0f * (gfloat) G_PI / 24.0f;
		const gfloat place[3] = { radius * cosf (turn), radius * sinf (turn), i < 24 ? -0.1f : 0.1f };
		const guint  a = i % 24, b = (i + 1) % 24;

		g_array_append_vals (places, place, 3);
		if (i < 24)
		{
			const guint32 two[6] = { a, b, b + 24, a, b + 24, a + 24 };

			g_array_append_vals (faces, two, 6);
		}
	}
	g_assert_true (lrg_mesh_data_set_positions (mesh, (const gfloat *) places->data, 144));
	g_assert_true (lrg_mesh_data_set_indices (mesh, (const guint32 *) faces->data, faces->len));
	lrg_mesh_data_compute_normals (mesh, 60.0f);
	g_array_unref (places);
	g_array_unref (faces);
	return mesh;
}

static gfloat
get_lowest (LrgMeshRendererComponent *renderer,
            guint                    *n)
{
	const LrgMeshData *mesh = lrg_mesh_renderer_component_get_mesh_data (renderer);
	const gfloat      *at;
	gsize              n_floats = 0;
	gfloat             low = 0.0f;
	guint              i;

	g_assert_nonnull (mesh);
	at = lrg_mesh_data_get_positions (mesh, &n_floats);
	*n = (guint) n_floats / 3;
	for (i = 0; i < *n; i++)
		low = MIN (low, at[i * 3 + 1]);
	return low;
}

/* The renderer draws the bent copy, and gets its own mesh back. */
static void
test_mesh (void)
{
	g_autoptr(LrgMeshRendererComponent) renderer = NULL;
	g_autoptr(LrgMeshData)              drum = make_drum (0.32f);
	g_autoptr(GrlModel)                 model = NULL;
	g_autoptr(GrlWindow)                window = NULL;
	g_autoptr(GError)                   error = NULL;
	LrgTireLook                        *look;
	LrgTireShape                        shape = { 0.32f, 0.2f, 0.2f, { 0.0f, -1.0f, 0.0f }, 0.32f, 0.0f };
	guint                               n = 0;

	SKIP_IF_NO_DISPLAY ();
	window = grl_window_new (64, 64, "tire");
	model = lrg_mesh_data_to_model (drum, &error);
	g_assert_no_error (error);
	renderer = lrg_mesh_renderer_component_new ();
	lrg_mesh_renderer_component_set_model (renderer, model);
	look = _lrg_tire_look_new (renderer);
	/* round: nothing is copied */
	_lrg_tire_look_set (look, &shape);
	g_assert_null (lrg_mesh_renderer_component_get_mesh_data (renderer));
	shape.stands = 0.28f;
	_lrg_tire_look_set (look, &shape);
	g_assert_cmpfloat_with_epsilon (get_lowest (renderer, &n), -0.28f, 0.004f);
	/* edges of 0.2 m had to be halved */
	g_assert_cmpuint (n, >, 500);
	/* it rolls on by a quarter: what was flat is round again */
	shape.down[0] = -1.0f;
	shape.down[1] = 0.0f;
	_lrg_tire_look_set (look, &shape);
	g_assert_cmpfloat_with_epsilon (get_lowest (renderer, &n), -0.32f, 0.002f);
	/* it takes off */
	shape.stands = 0.4f;
	_lrg_tire_look_set (look, &shape);
	g_assert_cmpfloat_with_epsilon (get_lowest (renderer, &n), -0.32f, 0.002f);
	_lrg_tire_look_free (look);
	g_assert_null (lrg_mesh_renderer_component_get_mesh_data (renderer));
	g_assert_true (lrg_mesh_renderer_component_get_model (renderer) == model);
	/* a renderer that goes first */
	look = _lrg_tire_look_new (renderer);
	shape.stands = 0.3f;
	_lrg_tire_look_set (look, &shape);
	g_clear_object (&renderer);
	_lrg_tire_look_set (look, &shape);
	_lrg_tire_look_free (look);
}

static const gchar vehicle[] =
	"name: Test car\n"
	"mass: 1900\n"
	"center: [0.0, 0.7, 0]\n"
	"axles:\n"
	"  - {along: 1.4, driven: true, tire: 35x12.5R17}\n"
	"  - {along: -1.4, driven: true, tire: 35x12.5R17}\n";

static const gchar level[] =
	"type: level\n"
	"name: flat\n"
	"nodes:\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [50, 0.5, 50]}]}\n"
	"  - name: Car\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 77}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 2, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 1.1}}\n"
	"      - {type: motor-vehicle3d}\n"
	"    children:\n"
	"      - name: wheel-front-left\n"
	"        children:\n"
	"          - name: tire-front-left\n";

/* A car with much air and with little of it. */
static void
test_car (void)
{
	g_autoptr(LrgLevelSerializer)       serializer = NULL;
	g_autoptr(LrgLevel)                 from = NULL;
	g_autoptr(LrgWorld3D)               world = NULL;
	g_autoptr(GrlWindow)                window = NULL;
	g_autoptr(LrgMotorVehicleDef)       def = NULL;
	g_autoptr(LrgMeshData)              drum = make_drum (0.4445f);
	g_autoptr(GrlModel)                 model = NULL;
	g_autoptr(LrgMeshRendererComponent) tire = NULL;
	g_autoptr(GError)                   error = NULL;
	LrgMotorVehicleComponent           *is;
	LrgEntity3D                        *car;
	gfloat                              low[2];
	guint                               n = 0;
	guint                               i, k, w;

	SKIP_IF_NO_DISPLAY ();
	window = grl_window_new (64, 64, "car");
	model = lrg_mesh_data_to_model (drum, &error);
	g_assert_no_error (error);
	serializer = lrg_level_serializer_new ();
	from = lrg_level_serializer_load_from_data (serializer, level, -1, &error);
	g_assert_no_error (error);
	world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (from, world, NULL, &error));
	g_assert_no_error (error);
	car = lrg_world3d_find_by_name (world, "Car");
	is = LRG_MOTOR_VEHICLE_COMPONENT (lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_VEHICLE_COMPONENT));
	def = lrg_motor_vehicle_def_new_from_data (vehicle, -1, NULL, &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_component_set_def (is, def);
	tire = lrg_mesh_renderer_component_new ();
	lrg_mesh_renderer_component_set_model (tire, model);
	(void) lrg_entity3d_add_component (lrg_entity3d_find_child (car, "tire-front-left", TRUE), LRG_COMPONENT (tire));
	for (i = 0; i < 2; i++)
	{
		for (k = 0; k < 150; k++)
		{
			lrg_world3d_step (world, STEP);
			for (w = 0; w < 4; w++)
				(void) lrg_tire_set_pressure (lrg_motor_vehicle_get_tire (lrg_motor_vehicle_component_get_vehicle (is), w / 2, w % 2), i == 0 ? 220.0 : 60.0);
		}
		lrg_world3d_update (world, STEP);
		low[i] = -get_lowest (tire, &n);
	}
	g_test_message ("%.4f m from the hub to the ground at 220 kPa, %.4f m at 60", low[0], low[1]);
	/* the sums by hand: 17 and 48 mm for 5.2 kN */
	g_assert_cmpfloat (low[0], <, 0.435f);
	g_assert_cmpfloat (low[1], <, low[0] - 0.02f);
	/* without it is the shared mesh again, and stays so */
	g_object_set (is, "tires-give", FALSE, NULL);
	g_assert_null (lrg_mesh_renderer_component_get_mesh_data (tire));
	lrg_world3d_step (world, STEP);
	lrg_world3d_update (world, STEP);
	g_assert_null (lrg_mesh_renderer_component_get_mesh_data (tire));
	/* what is switched on again goes on; the level may end first */
	g_object_set (is, "tires-give", TRUE, NULL);
	lrg_world3d_step (world, STEP);
	lrg_world3d_update (world, STEP);
	g_assert_nonnull (lrg_mesh_renderer_component_get_mesh_data (tire));
	g_clear_object (&world);
	g_assert_null (lrg_mesh_renderer_component_get_mesh_data (tire));
}

int
main (int   argc,
      char *argv[])
{
	gint failed;

	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	g_test_add_func ("/tire-look/places", test_places);
	g_test_add_func ("/tire-look/twins", test_twins);
	g_test_add_func ("/tire-look/normals", test_normals);
	g_test_add_func ("/tire-look/mesh", test_mesh);
	g_test_add_func ("/tire-look/car", test_car);
	failed = g_test_run ();
	lrg_engine_shutdown (lrg_engine_get_default ());
	return failed;
}
