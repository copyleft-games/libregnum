/* test-weight.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What things weigh, where they balance and why.
 */

#include "lrg-physics-check.h"
#include "lrg-test-substances.h"

#define near(a, b, room) g_assert_cmpfloat (fabs ((gdouble) (a) - (gdouble) (b)), <=, (room))

static void
box_corners (GArray  *out,
             gdouble  x,
             gdouble  y,
             gdouble  z,
             gboolean lid)
{
	static const gint8 faces[36][3] = {
		{ 1, -1, -1 }, { 1, 1, -1 }, { 1, 1, 1 }, { 1, -1, -1 }, { 1, 1, 1 }, { 1, -1, 1 },
		{ -1, -1, -1 }, { -1, 1, 1 }, { -1, 1, -1 }, { -1, -1, -1 }, { -1, -1, 1 }, { -1, 1, 1 },
		{ -1, -1, -1 }, { 1, -1, -1 }, { 1, -1, 1 }, { -1, -1, -1 }, { 1, -1, 1 }, { -1, -1, 1 },
		{ -1, -1, 1 }, { 1, -1, 1 }, { 1, 1, 1 }, { -1, -1, 1 }, { 1, 1, 1 }, { -1, 1, 1 },
		{ -1, -1, -1 }, { 1, 1, -1 }, { 1, -1, -1 }, { -1, -1, -1 }, { -1, 1, -1 }, { 1, 1, -1 },
		{ -1, 1, -1 }, { 1, 1, 1 }, { 1, 1, -1 }, { -1, 1, -1 }, { -1, 1, 1 }, { 1, 1, 1 }
	};
	guint i;

	for (i = 0; i < (lid ? 36u : 30u); i++)
	{
		const gfloat p[3] = { (gfloat) (faces[i][0] * x / 2), (gfloat) (faces[i][1] * y / 2), (gfloat) (faces[i][2] * z / 2) };

		g_array_append_vals (out, p, 3);
	}
}

/* against the formulas of any book of mechanics */
static void
test_shapes (void)
{
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.2f, 0.3f, 0.5f);
	g_autoptr(LrgPhysicsShape) ball = lrg_physics_shape_new_sphere (0.25f);
	g_autoptr(LrgPhysicsShape) rod = lrg_physics_shape_new_cylinder (0.1f, 0.6f);
	g_autoptr(LrgPhysicsShape) pill = lrg_physics_shape_new_capsule (0.1f, 0.3f);
	LrgMass                    m;
	gdouble                    want;

	g_assert_true (lrg_mass_init_shape (&m, box, 700.0, 0.0));
	physics_check ("weight", "Oak beam 0.4 x 0.6 x 1 m", "a b c times density", "kg", 168.0, m.mass, 1e-4);
	physics_check ("weight", "Its inertia about x", "m (b2 + c2) / 12", "kg m2", 168.0 * (0.36 + 1.0) / 12.0, m.inertia[0], 1e-4);
	near (m.inertia[3], 0.0, 1e-12);
	g_assert_true (lrg_mass_init_shape (&m, box, 700.0, 0.02));
	physics_check ("weight", "The same as a box of 2 cm boards", "outer less inner", "kg", 700.0 * (0.24 - 0.36 * 0.56 * 0.96), m.mass, 1e-4);
	want = 700.0 * (0.24 * (0.36 + 1.0) - 0.36 * 0.56 * 0.96 * (0.56 * 0.56 + 0.96 * 0.96)) / 12.0;
	physics_check ("weight", "Its inertia about x", "outer less inner", "kg m2", want, m.inertia[0], 1e-4);

	g_assert_true (lrg_mass_init_shape (&m, ball, 7850.0, 0.0));
	physics_check ("weight", "Steel ball 0.5 m across: inertia", "2/5 m r2", "kg m2", 0.4 * m.mass * 0.0625, m.inertia[1], 1e-6 * m.mass);
	near (m.mass, 7850.0 * 4.0 / 3.0 * G_PI * 0.015625, 1e-3);
	g_assert_true (lrg_mass_init_shape (&m, ball, 7850.0, 1e-5));
	physics_check ("weight", "A thin hollow ball: inertia by m r2", "2/3", "1", 2.0 / 3.0, m.inertia[2] / m.mass / 0.0625, 1e-4);

	g_assert_true (lrg_mass_init_shape (&m, rod, 1000.0, 0.0));
	physics_check ("weight", "Cylinder across its axis", "m (3 r2 + h2) / 12", "kg m2", m.mass * (0.03 + 1.44) / 12.0, m.inertia[0], 1e-5);
	physics_check ("weight", "Cylinder about its axis", "m r2 / 2", "kg m2", m.mass * 0.005, m.inertia[1], 1e-6);
	g_assert_true (lrg_mass_init_shape (&m, pill, 1000.0, 0.0));
	{
		gfloat mass, com[3], inertia[9];

		g_assert_true (lrg_physics_shape_get_mass_properties (pill, 1000.0f, &mass, com, inertia));
		near (m.mass, mass, 1e-3);
		near (m.inertia[0], inertia[0], 1e-4);
		near (m.inertia[1], inertia[4], 1e-4);
	}
	/* a wall as thick as the thing is the whole thing */
	g_assert_true (lrg_mass_init_shape (&m, ball, 1000.0, 5.0));
	near (m.mass, 1000.0 * 4.0 / 3.0 * G_PI * 0.015625, 1e-3);
}

static void
test_meshes (void)
{
	g_autoptr(GArray)          closed = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)          open = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)          round = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.2f, 0.3f, 0.5f);
	const gfloat               sheet[] = { 0, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 0, 1, 0, 1, 0, 0, 1 };
	LrgMassMesh                kind;
	LrgMass                    m, n;
	guint                      i, j, k;

	box_corners (closed, 0.4, 0.6, 1.0, TRUE);
	box_corners (open, 0.4, 0.6, 1.0, FALSE);
	g_assert_true (lrg_mass_init_mesh (&m, (gfloat *) (gpointer) closed->data, closed->len, NULL, 0, 700.0, 0.0, &kind));
	g_assert_cmpint (kind, ==, LRG_MASS_MESH_CLOSED);
	physics_check ("weight", "The oak beam as twelve triangles", "divergence theorem", "kg", 168.0, m.mass, 1e-3);
	near (m.inertia[0], 168.0 * 1.36 / 12.0, 1e-3);
	/* its boards, to the second power of their thickness */
	g_assert_true (lrg_mass_init_mesh (&m, (gfloat *) (gpointer) closed->data, closed->len, NULL, 0, 700.0, 0.02, NULL));
	g_assert_true (lrg_mass_init_shape (&n, box, 700.0, 0.02));
	physics_check ("weight", "The box of boards as triangles", "outer less inner", "kg", n.mass, m.mass, 1e-3);
	physics_check ("weight", "Its inertia about z", "outer less inner", "kg m2", n.inertia[2], m.inertia[2], 1e-3);

	/* some faces the wrong way round, and all of them */
	for (k = 0; k < 3; k++)
	{
		const gfloat t = g_array_index (closed, gfloat, 45 + k);

		g_array_index (closed, gfloat, 45 + k) = g_array_index (closed, gfloat, 48 + k);
		g_array_index (closed, gfloat, 48 + k) = t;
	}
	g_assert_true (lrg_mass_init_mesh (&m, (gfloat *) (gpointer) closed->data, closed->len, NULL, 0, 700.0, 0.0, &kind));
	near (m.mass, 168.0, 1e-3);

	/* without its lid */
	g_assert_true (lrg_mass_init_mesh (&m, (gfloat *) (gpointer) open->data, open->len, NULL, 0, 700.0, 0.0, &kind));
	g_assert_cmpint (kind, ==, LRG_MASS_MESH_CAPPED);
	near (m.mass, 168.0, 1e-3);
	g_assert_true (lrg_mass_init_mesh (&m, (gfloat *) (gpointer) open->data, open->len, NULL, 0, 700.0, 0.001, NULL));
	near (m.mass, 700.0 * 0.001 * (2 * 0.24 + 2 * 0.6 + 0.4), 0.01);
	g_assert_cmpfloat (m.center[1], <, -0.05);

	/* a sheet has no volume, but a thickness gives it one */
	g_assert_false (lrg_mass_init_mesh (&m, sheet, 18, NULL, 0, 400.0, 0.0, &kind));
	g_assert_cmpint (kind, ==, LRG_MASS_MESH_FLAT);
	g_assert_cmpfloat (m.mass, ==, 0.0);
	g_assert_true (lrg_mass_init_mesh (&m, sheet, 18, NULL, 0, 400.0, 0.001, NULL));
	near (m.mass, 0.4, 1e-6);
	near (m.inertia[1], 0.4 * 2.0 / 12.0, 1e-6);
	near (m.center[0], 0.5, 1e-6);

	/* a ball of triangles: hollow, by the curvature of its edges */
	for (i = 0; i < 48; i++)
		for (j = 0; j < 96; j++)
			for (k = 0; k < 6; k++)
			{
				static const guint u[6] = { 0, 1, 1, 0, 1, 0 };
				static const guint v[6] = { 0, 1, 0, 0, 1, 1 };
				const gdouble      a = G_PI * (i + u[k]) / 48.0, b = 2.0 * G_PI * ((j + v[k]) % 96) / 96.0;
				const gfloat       p[3] = { (gfloat) (3.0 + 0.5 * sin (a) * cos (b)), (gfloat) (0.5 * cos (a)), (gfloat) (0.5 * sin (a) * sin (b)) };

				g_array_append_vals (round, p, 3);
			}
	g_assert_true (lrg_mass_init_mesh (&m, (gfloat *) (gpointer) round->data, round->len, NULL, 0, 1000.0, 0.1, &kind));
	physics_check ("weight", "A hollow ball of 9000 triangles, 0.1 of 0.5 m thick", "4/3 pi (R3 - r3)", "kg", 1000.0 * 4.0 / 3.0 * G_PI * (0.125 - 0.064), m.mass, 1.0);
	near (m.center[0], 3.0, 1e-3);
}

/* taking apart and putting together keeps every sum */
static void
test_sums (void)
{
	g_autoptr(GRand)           rand = g_rand_new_with_seed (7);
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.5f, 0.25f, 0.5f);
	g_autoptr(LrgPhysicsShape) half = lrg_physics_shape_new_box (0.25f, 0.25f, 0.5f);
	const gdouble              left[3] = { -0.25, 0, 0 }, right[3] = { 0.25, 0, 0 };
	LrgMass                    whole, a, b;
	guint                      i, k;

	lrg_mass_init_shape (&whole, box, 2400.0, 0.0);
	lrg_mass_init_shape (&a, half, 2400.0, 0.0);
	b = a;
	lrg_mass_transform (&a, left, NULL);
	lrg_mass_transform (&b, right, NULL);
	lrg_mass_add (&a, &b);
	physics_check ("weight", "Two halves of a block about the balance point", "Huygens and Steiner", "kg m2", whole.inertia[1], a.inertia[1], 1e-9);
	g_assert_true (lrg_mass_subtract (&whole, &b));
	near (whole.center[0], -0.25, 1e-12);
	near (whole.inertia[0], b.inertia[0], 1e-9);
	g_assert_false (lrg_mass_subtract (&b, &a));

	for (i = 0; i < 200; i++)
	{
		gdouble p[3], q[4], back[4], away[3], axis[3], o[3] = { 0, 0, 0 };
		LrgMass c;
		gdouble before;

		for (k = 0; k < 4; k++)
			q[k] = g_rand_double_range (rand, -1, 1);
		for (k = 0; k < 3; k++)
		{
			p[k] = g_rand_double_range (rand, -5, 5);
			axis[k] = g_rand_double_range (rand, -1, 1);
			back[k] = -q[k];
			away[k] = -p[k];
		}
		back[3] = q[3];
		lrg_mass_init_shape (&c, box, 10.0, 0.05);
		before = lrg_mass_get_inertia_about (&c, o, axis);
		lrg_mass_transform (&c, p, q);
		g_assert_true (lrg_mass_is_real (&c));
		lrg_mass_transform (&c, away, NULL);
		lrg_mass_transform (&c, NULL, back);
		near (lrg_mass_get_inertia_about (&c, o, axis), before, 1e-9);
	}
}

static void
test_layers (void)
{
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgLayers)       l = lrg_layers_new_from_text ("oak 0.6 mm, honeycomb", &error);
	g_autoptr(LrgLayers)       bad = NULL;
	g_autoptr(LrgLayers)       coat = lrg_layers_new_from_text ("cotton 0.4 mm, foam 1 cm 40 %, cotton 300um", NULL);
	g_autoptr(LrgPhysicsShape) door = lrg_physics_shape_new_box (0.43f, 0.99f, 0.02f);
	g_autoptr(LrgWeight)       w = NULL;
	g_autofree gchar          *text = NULL;
	LrgMass                    m;
	gdouble                    want;
	guint                      i;
	const gchar               *wrong[] = { "", "3 mm", "oak 3", "oak 3 inch", "oak -1 mm", "oak 120 %", "oak,,pine", "oak nan mm", "oak 0 mm" };

	g_assert_no_error (error);
	g_assert_cmpuint (lrg_layers_get_n (l), ==, 2);
	g_assert_true (isinf (lrg_layers_get_wall (l)));
	text = lrg_layers_to_text (coat);
	g_assert_cmpstr (text, ==, "cotton 0.4 mm, foam 10 mm 40 %, cotton 0.3 mm");
	near (lrg_layers_get_area_mass (coat), 400 * 0.0007 + 30 * 0.01 * 0.4, 1e-9);
	near (lrg_layers_get_wall (coat), 0.0107, 1e-12);
	near (lrg_layers_get_share (coat, 1), 0.4, 1e-12);
	g_assert_cmpstr (lrg_layers_get_name (coat, 3), ==, NULL);
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		bad = lrg_layers_new_from_text (wrong[i], &error);
		g_assert_null (bad);
		g_assert_error (error, LRG_LAYERS_ERROR, LRG_LAYERS_ERROR_PARSE);
		g_clear_error (&error);
	}
	/* an inner door of 0.86 x 1.98 x 0.04 m */
	w = lrg_weight_new_simple (door, "oak 0.6 mm, honeycomb", &error);
	g_assert_no_error (error);
	g_assert_true (lrg_weight_get_mass (w, &m));
	want = 0.86 * 1.98 * 0.04 - (0.86 - 0.0012) * (1.98 - 0.0012) * (0.04 - 0.0012);
	want = 700.0 * want + 30.0 * (0.86 - 0.0012) * (1.98 - 0.0012) * (0.04 - 0.0012);
	physics_check ("weight", "A door of oak veneer over paper honeycomb", "layer by layer", "kg", want, m.mass, 1e-4);
	g_assert_null (lrg_weight_new_simple (door, "oak 1 parsec", NULL));
}

/* what happens to a thing shows in its weight */
static void
test_condition (void)
{
	g_autoptr(LrgPhysicsShape) beam = lrg_physics_shape_new_box (0.05f, 0.05f, 1.0f);
	g_autoptr(LrgPhysicsShape) plate = lrg_physics_shape_new_box (0.5f, 0.005f, 0.5f);
	g_autoptr(LrgWeight)       w = lrg_weight_new_simple (beam, "pine", NULL);
	g_autoptr(LrgWeight)       p = lrg_weight_new_simple (plate, "steel", NULL);
	LrgMass                    m, piece;
	const gdouble              dry = 450.0 * 0.02;
	guint                      version;

	lrg_weight_set_wetness (w, 0, 0.5);
	near (lrg_weight_get_water (w, 0), 0.5 * dry, 1e-6);
	lrg_weight_get_mass (w, &m);
	physics_check ("weight", "Pine beam with half its weight in water", "sum", "kg", 1.5 * dry, m.mass, 1e-5);
	near (m.inertia[2], 1.5 * dry * 0.02 / 12.0, 1e-6);
	near (lrg_weight_get_water_capacity (w, 0), 1.2 * dry, 1e-5);
	/* what it cannot drink stands on it */
	lrg_weight_set_water (w, 0, 2.0 * dry);
	lrg_weight_get_mass (w, &m);
	near (m.mass, 3.0 * dry, 1e-5);
	lrg_weight_set_water (w, 0, 0.0);

	/* 2 cm of it are char, 1 cm is gone */
	lrg_weight_set_loss (w, 0, 0.01, 0.02);
	lrg_weight_get_mass (w, &m);
	physics_check ("weight", "The beam, 1 cm burnt away and 2 cm turned to char", "char keeps a fifth", "kg",
	               450.0 * (0.04 * 0.04 * 1.94 + 0.2 * (0.08 * 0.08 * 1.98 - 0.04 * 0.04 * 1.94)), m.mass, 1e-4);
	lrg_weight_set_loss (w, 0, 0.2, 0.0);
	g_assert_false (lrg_weight_get_mass (w, &m));
	lrg_weight_set_loss (w, 0, 0.0, 0.0);
	lrg_weight_set_load (w, 0, 3.0);
	lrg_weight_get_mass (w, &m);
	near (m.mass, dry + 3.0, 1e-5);
	lrg_weight_set_load (w, 0, NAN);

	/* rust: a tenth of a millimetre from all sides of a plate of 10 mm */
	lrg_weight_set_loss (p, 0, 0.0001, 0.0);
	lrg_weight_get_mass (p, &m);
	physics_check ("weight", "Steel plate after 0.1 mm of rust from each face", "what is left", "kg", 7850.0 * 0.9998 * 0.9998 * 0.0098, m.mass, 1e-4);

	/* a piece takes its share */
	version = lrg_weight_get_version (w);
	lrg_mass_init_shape (&piece, plate, 100.0, 0.0);
	g_assert_true (lrg_weight_take_away (w, &piece));
	g_assert_cmpuint (lrg_weight_get_version (w), !=, version);
	lrg_weight_get_mass (w, &m);
	near (m.mass, dry - 1.0, 1e-5);
	piece.mass = 100.0;
	g_assert_false (lrg_weight_take_away (w, &piece));
}

static void
test_dented (void)
{
	g_autoptr(GArray)    c = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(LrgLayers) tin = lrg_layers_new_from_text ("steel 0.7 mm", NULL);
	g_autoptr(LrgWeight) w = lrg_weight_new ();
	LrgMass              a, b;
	guint                i;

	box_corners (c, 1.0, 0.3, 2.0, TRUE);
	lrg_weight_add_mesh (w, "hood", (gfloat *) (gpointer) c->data, c->len, NULL, 0, tin);
	lrg_weight_get_mass (w, &a);
	/* one end is pushed in by half a metre */
	for (i = 2; i < c->len; i += 3)
		if (g_array_index (c, gfloat, i) > 0.5f)
			g_array_index (c, gfloat, i) -= 0.5f;
	lrg_weight_set_dented (w, 0, (gfloat *) (gpointer) c->data, c->len, NULL, 0);
	lrg_weight_get_mass (w, &b);
	near (a.mass, b.mass, 1e-9);
	near (b.center[2], -0.25, 1e-6);
	g_assert_cmpfloat (b.inertia[1], <, a.inertia[1]);
}

/* water in a box, held any way */
static void
test_fillings (void)
{
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	g_autoptr(LrgPhysicsShape) ball = lrg_physics_shape_new_sphere (0.5f);
	g_autoptr(LrgPhysicsShape) drum = lrg_physics_shape_new_cylinder (0.3f, 0.45f);
	g_autoptr(LrgLayers)       thin = lrg_layers_new_from_text ("steel 0.001 mm", NULL);
	g_autoptr(LrgLayers)       wall = lrg_layers_new_from_text ("steel 1 mm", NULL);
	g_autoptr(LrgWeight)       w = lrg_weight_new ();
	g_autoptr(LrgWeight)       d = lrg_weight_new ();
	const gdouble              tilt = 10.0 * G_PI / 180.0;
	const gdouble              down[3] = { sin (tilt), -cos (tilt), 0.0 };
	LrgMass                    m;

	lrg_weight_add_part (w, "tank", box, thin, NULL, NULL);
	lrg_weight_set_filling (w, 0, "water", 0.5, LRG_WEIGHT_FILLING_LIQUID);
	near (lrg_weight_get_room (w, 0), 1.0, 1e-4);
	g_assert_true (lrg_weight_get_filling (w, 0, &m));
	physics_check ("weight", "Half a cubic metre of water", "998.2 kg/m3", "kg", 499.1, m.mass, 0.01);
	near (m.center[1], -0.25, 1e-5);
	near (m.inertia[1], 499.1 * 2.0 / 12.0, 0.01);
	g_assert_true (lrg_weight_set_down (w, down));
	lrg_weight_get_filling (w, 0, &m);
	/* a trapezium: exact for any tilt that keeps the ends wet */
	physics_check ("weight", "Its balance point when the tank leans 10 degrees", "trapezium: b2 tan a / (12 h)", "mm",
	               1000.0 * tan (tilt) / (12.0 * 0.5), 1000.0 * m.center[0], 0.01);
	physics_check ("weight", "How much it rises", "b2 tan2 a / (24 h)", "mm", 1000.0 * tan (tilt) * tan (tilt) / (24.0 * 0.5), 1000.0 * (m.center[1] + 0.25), 0.01);
	near (m.mass, 499.1, 0.01);

	/* half a ball: 3/8 of its radius */
	lrg_weight_remove_part (w, 0);
	lrg_weight_add_part (w, "bowl", ball, thin, NULL, NULL);
	lrg_weight_set_filling (w, 1, "water", 0.5, LRG_WEIGHT_FILLING_LIQUID);
	lrg_weight_get_filling (w, 1, &m);
	physics_check ("weight", "Balance point of half a ball of water", "3/8 r", "mm", 187.5, 1000.0 * hypot (m.center[0], m.center[1]), 1.5);

	/* 200 l drum: pours out, no more than there is */
	lrg_weight_add_part (d, "drum", drum, wall, NULL, NULL);
	near (lrg_weight_get_room (d, 0), G_PI * 0.299 * 0.299 * 0.898, 1e-4);
	lrg_weight_set_filling (d, 0, "water", 1.0, LRG_WEIGHT_FILLING_LIQUID);
	lrg_weight_get_mass (d, &m);
	near (m.center[1], 0.0, 1e-9);
	near (lrg_weight_pour (d, 0, -100.0), -100.0, 1e-9);
	near (lrg_weight_pour (d, 0, 1000.0), 100.0, 1e-6);
	near (lrg_weight_pour (d, 0, -1e9), -G_PI * 0.299 * 0.299 * 0.898 * 998.2, 0.5);
	g_assert_cmpfloat (lrg_weight_get_level (d, 0), ==, 0.0);

	/* sand stays until it is too steep */
	lrg_weight_set_filling (d, 0, "sand", 0.5, LRG_WEIGHT_FILLING_LOOSE);
	g_assert_false (lrg_weight_set_down (d, down));
	{
		const gdouble steep[3] = { 1.0, -1.0, 0.0 };

		g_assert_true (lrg_weight_set_down (d, steep));
		lrg_weight_get_filling (d, 0, &m);
		g_assert_cmpfloat (m.center[0], >, 0.005);
	}
}

static gboolean
warned (LrgWeight   *w,
        const gchar *words)
{
	g_autoptr(GPtrArray) lines = lrg_weight_explain (w);
	guint                i;

	for (i = 0; i < lines->len; i++)
	{
		const LrgWeightLine *line = g_ptr_array_index (lines, i);

		if (line->kind == LRG_WEIGHT_LINE_WARNING && strstr (line->text, words) != NULL)
			return TRUE;
	}
	return FALSE;
}

/* the list adds up, and says what cannot be */
static void
test_why (void)
{
	g_autoptr(LrgPhysicsShape) crate = lrg_physics_shape_new_box (0.9f, 0.9f, 0.9f);
	g_autoptr(LrgLayers)       boards = lrg_layers_new_from_text ("pine 20 mm", NULL);
	g_autoptr(LrgLayers)       solid = lrg_layers_new_from_text ("oak", NULL);
	g_autoptr(LrgLayers)       strange = lrg_layers_new_from_text ("unobtainium 1 mm", NULL);
	g_autoptr(LrgLayers)       thick = lrg_layers_new_from_text ("oak 2 m", NULL);
	g_autoptr(LrgWeight)       w = lrg_weight_new ();
	g_autoptr(GPtrArray)       lines = NULL;
	g_autofree gchar          *text = NULL;
	const gfloat               sheet[] = { 0, 0, 0, 1, 0, 0, 1, 0, 1 };
	LrgMass                    tools, m;
	gdouble                    parts = 0.0, rest = 0.0;
	guint                      i;

	lrg_weight_add_part (w, "crate", crate, boards, NULL, NULL);
	lrg_weight_set_wetness (w, 0, 0.1);
	lrg_weight_set_filling (w, 0, "sand", 0.25, LRG_WEIGHT_FILLING_LOOSE);
	lrg_mass_init_point (&tools, 12.0, NULL);
	lrg_weight_add_item (w, "tools", &tools);
	lines = lrg_weight_explain (w);
	for (i = 0; i < lines->len; i++)
	{
		const LrgWeightLine *line = g_ptr_array_index (lines, i);

		g_assert_cmpint (line->kind, !=, LRG_WEIGHT_LINE_WARNING);
		if (line->kind == LRG_WEIGHT_LINE_PART)
			parts += line->mass;
		else
			rest += line->mass;
	}
	lrg_weight_get_mass (w, &m);
	near (parts, m.mass, 1e-6);
	near (rest + 12.0, m.mass, 1e-6);
	text = lrg_weight_to_text (w);
	g_test_message ("%s", text);
	g_assert_nonnull (strstr (text, "tools"));

	lrg_weight_set_layers (w, 0, solid);
	g_assert_true (warned (w, "solid through and through"));
	g_assert_true (warned (w, "no room in it"));
	lrg_weight_set_layers (w, 0, strange);
	g_assert_true (warned (w, "nobody knows"));
	lrg_weight_set_layers (w, 0, thick);
	g_assert_true (warned (w, "as thick as itself"));
	lrg_weight_add_mesh (w, "flag", sheet, 9, NULL, 0, solid);
	g_assert_true (warned (w, "a shell without a thickness"));
	lrg_weight_set_layers (w, 0, boards);
	lrg_weight_set_wetness (w, 0, 9.0);
	g_assert_true (warned (w, "will run off"));
}

/* nothing to be had from nonsense but nothing */
static void
test_nonsense (void)
{
	const gdouble              bad[] = { NAN, INFINITY, -INFINITY, -1.0, 0.0, 1e300, 1e-300 };
	const gfloat               wild[] = { 0, 0, 0, NAN, 0, 0, 1, 0, 1 };
	const guint                far[] = { 0, 1, 99 };
	g_autoptr(LrgPhysicsShape) tiny = lrg_physics_shape_new_box (1e-6f, 1e-6f, 1e-6f);
	g_autoptr(LrgPhysicsShape) huge = lrg_physics_shape_new_box (1e5f, 1e5f, 1e5f);
	g_autoptr(LrgPhysicsShape) plane = NULL;
	g_autoptr(LrgLayers)       tin = lrg_layers_new_from_text ("steel 0.1 mm", NULL);
	g_autoptr(LrgLayers)       oak = lrg_layers_new_from_text ("oak", NULL);
	const gfloat               up[3] = { 0, 1, 0 };
	LrgMass                    m;
	guint                      i, j;

	plane = lrg_physics_shape_new_plane (up, 0.0f);
	g_assert_false (lrg_mass_init_shape (&m, plane, 1000.0, 0.0));
	g_assert_false (lrg_mass_init_mesh (&m, wild, 9, NULL, 0, 1000.0, 0.1, NULL));
	g_assert_false (lrg_mass_init_mesh (&m, wild, 9, far, 3, 1000.0, 0.1, NULL));
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgWeight) w = lrg_weight_new ();
		const gdouble        d[3] = { bad[i], bad[(i + 1) % 7], 0.0 };

		lrg_mass_init_shape (&m, tiny, bad[i], bad[i]);
		g_assert_true (isfinite (m.mass) || bad[i] == 1e300);
		for (j = 0; j < 3; j++)
			lrg_weight_add_part (w, NULL, j == 0 ? tiny : j == 1 ? huge : plane, j == 0 ? oak : tin, d, NULL);
		for (j = 0; j < 5; j++)
		{
			lrg_weight_set_water (w, j, bad[i] < 1e200 ? bad[i] : NAN);
			lrg_weight_set_loss (w, j, bad[i], bad[(i + 2) % 7]);
			lrg_weight_set_load (w, j, bad[i] < 1e200 ? bad[i] : NAN);
			lrg_weight_set_filling (w, j, "water", bad[i], LRG_WEIGHT_FILLING_LIQUID);
			lrg_weight_pour (w, j, bad[i]);
		}
		lrg_weight_set_down (w, d);
		lrg_weight_get_mass (w, &m);
		g_assert_true (isfinite (m.mass) && m.mass >= 0.0);
		g_ptr_array_unref (lrg_weight_explain (w));
		m.mass = bad[i];
		lrg_weight_take_away (w, &m);
		lrg_weight_get_mass (w, &m);
		g_assert_true (isfinite (m.mass) && m.mass >= 0.0);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	test_substances_use ();
	g_test_add_func ("/weight/shapes", test_shapes);
	g_test_add_func ("/weight/meshes", test_meshes);
	g_test_add_func ("/weight/sums", test_sums);
	g_test_add_func ("/weight/layers", test_layers);
	g_test_add_func ("/weight/condition", test_condition);
	g_test_add_func ("/weight/dented", test_dented);
	g_test_add_func ("/weight/fillings", test_fillings);
	g_test_add_func ("/weight/why", test_why);
	g_test_add_func ("/weight/nonsense", test_nonsense);
	return g_test_run ();
}
