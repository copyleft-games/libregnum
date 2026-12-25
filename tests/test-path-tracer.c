/* test-path-tracer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests for LrgPathTracer and LrgPathTracerWater, all without a display.
 *
 * Energy: furnace tests - in an even white sky every surface that absorbs
 * nothing must be exactly as bright as the sky, so it cannot be seen.
 * Exact answers: matt surfaces under each kind of light, a disk light's
 * form factor, a glass slab's reflections and absorption, coverage of
 * blended and moving shapes, water against LrgWaterSurface.  Agreement: a
 * sun and the same disc painted on the sky, instances and merged meshes.
 * Repeatability: the same bytes with 1, 3 and 8 threads.
 *
 * GPU (only on the isolated X display, build-aux/xrun.sh): textures and
 * models that exist nowhere else are read back.
 *
 * LRG_TEST_PATH_TRACER_SHOT=DIR writes pictures of some scenes to DIR.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <raylib.h>
#include <math.h>
#include <string.h>

#include "lrg-test-glb.h"

#define PI_F (3.14159265358979323846f)

static gboolean gpu_ready = FALSE;

/* ==========================================================================
 * Helpers
 * ========================================================================== */

/* A rectangle in the XZ plane facing +Y with uv 0..1. */
static LrgMeshData *
new_plane (gfloat sx,
           gfloat sz)
{
	LrgMeshData *m = lrg_mesh_data_new ();
	const gfloat n[3] = { 0.0f, 1.0f, 0.0f };
	guint        i;

	for (i = 0; i < 4; i++)
	{
		gfloat u = (i == 1 || i == 2) ? 1.0f : 0.0f;
		gfloat v = i >= 2 ? 1.0f : 0.0f;
		gfloat uv[2];

		uv[0] = u;
		uv[1] = v;
		lrg_mesh_data_add_vertex (m, (u - 0.5f) * sx, 0.0f, (v - 0.5f) * sz);
		lrg_mesh_data_set_vertex (m, LRG_MESH_ATTRIBUTE_NORMAL, i, n);
		lrg_mesh_data_set_vertex (m, LRG_MESH_ATTRIBUTE_UV, i, uv);
	}
	lrg_mesh_data_add_quad (m, 0, 3, 2, 1);
	return m;
}

static LrgMeshData *
new_sphere (gfloat radius,
            guint  rings,
            guint  sides)
{
	LrgMeshData *m = lrg_mesh_data_new ();
	guint        i;
	guint        j;

	for (j = 0; j <= rings; j++)
	{
		for (i = 0; i < sides; i++)
		{
			gfloat a = 2.0f * PI_F * (gfloat)i / (gfloat)sides;
			gfloat t = PI_F * (gfloat)j / (gfloat)rings;
			gfloat n[3];
			guint  v;

			n[0] = sinf (t) * cosf (a);
			n[1] = cosf (t);
			n[2] = sinf (t) * sinf (a);
			v = lrg_mesh_data_add_vertex (m, n[0] * radius, n[1] * radius, n[2] * radius);
			lrg_mesh_data_set_vertex (m, LRG_MESH_ATTRIBUTE_NORMAL, v, n);
		}
	}
	for (j = 0; j < rings; j++)
	{
		for (i = 0; i < sides; i++)
		{
			guint a = j * sides + i;
			guint b = j * sides + (i + 1) % sides;

			if (j > 0)
				lrg_mesh_data_add_triangle (m, a, b, a + sides);
			if (j + 1 < rings)
				lrg_mesh_data_add_triangle (m, b, b + sides, a + sides);
		}
	}
	return m;
}

/* A closed box from -1 to 1 on every axis, flat shaded, facing outward. */
static LrgMeshData *
new_box (void)
{
	static const guint32 idx[36] = {
		0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4,
		2, 6, 7, 2, 7, 3, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5
	};
	gfloat       pos[24];
	LrgMeshData *m;
	guint        i;

	for (i = 0; i < 8; i++)
	{
		pos[i * 3] = (i & 1) ? 1.0f : -1.0f;
		pos[i * 3 + 1] = (i & 2) ? 1.0f : -1.0f;
		pos[i * 3 + 2] = (i & 4) ? 1.0f : -1.0f;
	}
	m = lrg_mesh_data_new_from_triangles (pos, 24, idx, 36, NULL);
	lrg_mesh_data_set_smooth (m, FALSE);
	g_assert_cmpfloat (lrg_mesh_data_get_volume (m), >, 7.9);
	return m;
}

static void
translation (gfloat *m,
             gfloat  x,
             gfloat  y,
             gfloat  z)
{
	lrg_math3d_identity (m);
	m[12] = x;
	m[13] = y;
	m[14] = z;
}

/* An orthographic view of @height units from @px.. towards the origin. */
static void
set_ortho (LrgPathTracer *pt,
           gfloat         px,
           gfloat         py,
           gfloat         pz,
           gfloat         height)
{
	LrgWorld3DView v;

	lrg_world3d_view_init (&v, 16.0f, 16.0f);
	v.position[0] = px;
	v.position[1] = py;
	v.position[2] = pz;
	v.target[0] = v.target[1] = v.target[2] = 0.0f;
	v.up[0] = 0.0f;
	v.up[1] = (px == 0.0f && pz == 0.0f) ? 0.0f : 1.0f;
	v.up[2] = (px == 0.0f && pz == 0.0f) ? -1.0f : 0.0f;
	v.orthographic = TRUE;
	v.ortho_height = height;
	lrg_path_tracer_set_view (pt, &v, NULL);
}

/* A tracer without anything that trades exactness for looks. */
static LrgPathTracer *
new_exact (guint size,
           guint samples)
{
	LrgPathTracer         *pt = lrg_path_tracer_new ();
	LrgPathTracerSettings *s = lrg_path_tracer_get_settings (pt);

	lrg_path_tracer_settings_set_size (s, size, size);
	g_object_set (s, "samples", samples, "denoise", FALSE, "clamp-indirect", 0.0f, "max-bounces", 64u,
	              "max-specular-bounces", 256u, "threads", 4u, "tile-size", 8u, NULL);
	return pt;
}

static void
render (LrgPathTracer *pt)
{
	g_autoptr(GError) error = NULL;

	g_assert_true (lrg_path_tracer_render (pt, NULL, &error));
	g_assert_no_error (error);
}

/* Under valgrind (LRG_TEST_MEMCHECK, 50 times slower) the statistical tests
 * run their code with a few samples and stop before the numbers. */
static gboolean
memory_only (LrgPathTracer *pt)
{
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		return FALSE;
	g_object_set (lrg_path_tracer_get_settings (pt), "samples", 2u, NULL);
	render (pt);
	return TRUE;
}

/* The mean of a canvas. */
static void
mean_of (LrgPathTracer       *pt,
         LrgPathTracerOutput  output,
         gdouble             *out)
{
	LrgHdrCanvas *c = lrg_path_tracer_get_canvas (pt, output);
	gsize         n = 0;
	const gfloat *d;
	gsize         i;

	g_assert_nonnull (c);
	d = lrg_hdr_canvas_get_data (c, &n);
	out[0] = out[1] = out[2] = out[3] = 0.0;
	for (i = 0; i < n; i++)
	{
		g_assert_true (isfinite (d[i]));
		out[i % 4u] += (gdouble)d[i] / (gdouble)(n / 4u);
	}
}

static void
save_shot (LrgPathTracer *pt,
           const gchar   *name)
{
	const gchar         *dir = g_getenv ("LRG_TEST_PATH_TRACER_SHOT");
	g_autofree gchar    *path = NULL;
	g_autoptr(GrlImage)  image = NULL;

	if (dir == NULL)
		return;
	path = g_strdup_printf ("%s/%s.png", dir, name);
	image = lrg_path_tracer_to_image (pt, LRG_TONEMAP_OPERATOR_NONE, 0.0f);
	g_assert_true (grl_image_export (image, path));
}

#define assert_near(a, b, eps) g_assert_cmpfloat_with_epsilon ((gdouble)(a), (gdouble)(b), (gdouble)(eps))

/* The linear value of a display colour, as the engine converts it. */
static gfloat
lin (gfloat c)
{
	return powf (c, 2.2f);
}

/* ==========================================================================
 * Settings and errors
 * ========================================================================== */

static void
test_settings (void)
{
	g_autoptr(LrgPathTracer)         pt = lrg_path_tracer_new ();
	g_autoptr(LrgPathTracerSettings) s = lrg_path_tracer_settings_new ();
	g_autoptr(LrgPathTracerSettings) copy = NULL;
	guint    w = 0;
	guint    h = 0;
	guint    samples = 0;
	gboolean denoise = FALSE;

	g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_PATH_TRACER_OUTPUT));
	g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_PATH_TRACER_AREA_SHAPE));
	g_assert_true (G_TYPE_IS_FLAGS (LRG_TYPE_PATH_TRACER_VISIBILITY));

	g_object_get (s, "width", &w, "height", &h, "samples", &samples, "denoise", &denoise, NULL);
	g_assert_cmpuint (w, ==, 640);
	g_assert_cmpuint (h, ==, 360);
	g_assert_cmpuint (samples, ==, 64);
	g_assert_true (denoise);

	lrg_path_tracer_settings_set_size (s, 100000, 0);
	g_object_set (s, "samples", 7u, "denoise", FALSE, NULL);
	copy = lrg_path_tracer_settings_copy (s);
	g_object_get (copy, "width", &w, "height", &h, "samples", &samples, "denoise", &denoise, NULL);
	g_assert_cmpuint (w, ==, LRG_HDR_CANVAS_MAX_SIZE);
	g_assert_cmpuint (h, ==, 1);
	g_assert_cmpuint (samples, ==, 7);
	g_assert_false (denoise);

	lrg_path_tracer_set_settings (pt, s);
	g_assert_true (lrg_path_tracer_get_settings (pt) == s);
	lrg_path_tracer_set_settings (pt, NULL);
	g_assert_true (lrg_path_tracer_get_settings (pt) != s);
}

static void
test_bad_input (void)
{
	g_autoptr(LrgPathTracer) pt = lrg_path_tracer_new ();
	g_autoptr(LrgMeshData)   empty = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)   plane = new_plane (1.0f, 1.0f);
	g_autoptr(LrgMeshData)   broken = new_plane (1.0f, 1.0f);
	g_autoptr(GError)        error = NULL;
	gfloat                   flat[16];
	gfloat                   tiny[16];
	const gfloat             white[3] = { 1.0f, 1.0f, 1.0f };
	guint                    mesh;

	/* no camera */
	g_assert_false (lrg_path_tracer_render (pt, NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_assert_null (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR));
	g_assert_null (lrg_path_tracer_to_image (pt, LRG_TONEMAP_OPERATOR_ACES, 0.0f));

	g_assert_cmpuint (lrg_path_tracer_add_mesh (pt, empty), ==, LRG_PATH_TRACER_INVALID_ID);
	lrg_mesh_data_edit_positions (broken)[4] = NAN;
	g_assert_cmpuint (lrg_path_tracer_add_mesh (pt, broken), ==, LRG_PATH_TRACER_INVALID_ID);
	mesh = lrg_path_tracer_add_mesh (pt, plane);
	g_assert_cmpuint (mesh, ==, 0);

	/* flat transforms are refused, small ones are not */
	lrg_math3d_identity (flat);
	flat[5] = 0.0f;
	lrg_math3d_identity (tiny);
	tiny[0] = tiny[5] = tiny[10] = 1e-6f;
	g_assert_cmpuint (lrg_path_tracer_add_instance (pt, mesh, NULL, flat, NULL), ==, LRG_PATH_TRACER_INVALID_ID);
	g_assert_cmpuint (lrg_path_tracer_add_instance (pt, 9, NULL, NULL, NULL), ==, LRG_PATH_TRACER_INVALID_ID);
	g_assert_cmpuint (lrg_path_tracer_add_instance (pt, mesh, NULL, tiny, NULL), ==, 0);
	g_assert_false (lrg_path_tracer_set_instance_matrix (pt, 0, flat, NULL));
	g_assert_false (lrg_path_tracer_set_instance_matrix (pt, 5, tiny, NULL));
	g_assert_true (lrg_path_tracer_set_instance_matrix (pt, 0, tiny, NULL));
	g_assert_cmpuint (lrg_path_tracer_add_area_light (pt, LRG_PATH_TRACER_AREA_DISK, NULL, 0.0f, 1.0f, white),
	                  ==, LRG_PATH_TRACER_INVALID_ID);

	g_assert_cmpuint (lrg_path_tracer_get_n_meshes (pt), ==, 1);
	g_assert_cmpuint (lrg_path_tracer_get_n_instances (pt), ==, 1);
	g_assert_cmpuint (lrg_path_tracer_get_n_triangles (pt), ==, 2);
	lrg_path_tracer_clear (pt);
	g_assert_cmpuint (lrg_path_tracer_get_n_instances (pt), ==, 0);

	/* an empty scene shows the sky */
	{
		LrgPathTracerSettings *s = lrg_path_tracer_get_settings (pt);
		gdouble                m[4];

		lrg_path_tracer_settings_set_size (s, 8, 8);
		g_object_set (s, "samples", 1u, NULL);
		set_ortho (pt, 0.0f, 5.0f, 0.0f, 1.0f);
		lrg_path_tracer_set_sky_color (pt, 0.25f, 0.5f, 2.0f);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_COLOR, m);
		assert_near (m[0], 0.25, 1e-4);
		assert_near (m[2], 2.0, 1e-3);
		assert_near (m[3], 1.0, 1e-6);
	}
}

/* ==========================================================================
 * Energy
 * ========================================================================== */

typedef struct
{
	const gchar *name;
	gfloat       metallic;
	gfloat       roughness;
	gfloat       clearcoat;
	gfloat       sheen;
	gfloat       translucency;
	gfloat       transmission;
	gboolean     thin;
	gdouble      low;
	gfloat       anisotropy;
	gfloat       subsurface;
} Furnace;

static const Furnace furnaces[] = {
	{ "matt", 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.99, 0.0f, 0.0f },
	{ "plastic", 0.0f, 0.3f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.99, 0.0f, 0.0f },
	{ "polished", 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.99, 0.0f, 0.0f },
	{ "metal-smooth", 1.0f, 0.05f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.99, 0.0f, 0.0f },
	{ "metal-half", 1.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.985, 0.0f, 0.0f },
	{ "metal-rough", 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.975, 0.0f, 0.0f },
	{ "half-metal", 0.5f, 0.6f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.985, 0.0f, 0.0f },
	{ "coated", 0.0f, 0.6f, 1.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.99, 0.0f, 0.0f },
	{ "coated-metal", 1.0f, 0.4f, 1.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.985, 0.0f, 0.0f },
	{ "velvet", 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, FALSE, 0.985, 0.0f, 0.0f },
	{ "leaf", 0.0f, 0.5f, 0.0f, 0.0f, 0.5f, 0.0f, FALSE, 0.985, 0.0f, 0.0f },
	{ "glass", 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, FALSE, 0.99, 0.0f, 0.0f },
	{ "glass-mixed", 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, FALSE, 0.985, 0.0f, 0.0f },
	{ "bubble", 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, TRUE, 0.99, 0.0f, 0.0f },
	{ "frosted", 0.0f, 0.4f, 0.0f, 0.0f, 0.0f, 1.0f, FALSE, 0.97, 0.0f, 0.0f },
	{ "frosted-rough", 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, FALSE, 0.95, 0.0f, 0.0f },
	{ "hardly-brushed", 1.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.985, 0.0005f, 0.0f },
	{ "brushed", 1.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.975, 0.8f, 0.0f },
	{ "brushed-across", 1.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.975, -0.8f, 0.0f },
	{ "skin", 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.96, 0.0f, 1.0f },
	{ "half-skin", 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, FALSE, 0.97, 0.0f, 0.5f }
};

static void
test_furnace (gconstpointer data)
{
	const Furnace            *f = data;
	g_autoptr(LrgPathTracer)  pt = new_exact (24, 256);
	g_autoptr(LrgMeshData)    sphere = new_sphere (1.0f, 64, 128);
	g_autoptr(LrgMaterial)    mat = lrg_material_new ();
	gdouble                   m[4];

	lrg_material_set_metallic (mat, f->metallic);
	lrg_material_set_roughness (mat, f->roughness);
	lrg_material_set_clearcoat (mat, f->clearcoat);
	lrg_material_set_clearcoat_roughness (mat, 0.1f);
	lrg_material_set_sheen (mat, f->sheen);
	lrg_material_set_translucency (mat, f->translucency);
	lrg_material_set_transmission (mat, f->transmission);
	lrg_material_set_thin_walled (mat, f->thin);
	lrg_material_set_anisotropy (mat, f->anisotropy);
	lrg_material_set_subsurface (mat, f->subsurface);
	lrg_material_set_subsurface_color (mat, 1.0f, 1.0f, 1.0f);

	g_object_set (lrg_path_tracer_get_settings (pt), "caustics", TRUE, "max-bounces", 1000u, NULL);
	lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, sphere), G_OBJECT (mat), NULL, NULL);
	lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
	/* only the sphere is in the picture */
	set_ortho (pt, 0.0f, 0.0f, 5.0f, 1.38f);
	if (memory_only (pt))
		return;
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	g_test_message ("%s: %.4f", f->name, m[0]);
	g_assert_cmpfloat (m[0], >, f->low);
	g_assert_cmpfloat (m[0], <, 1.01);
	assert_near (m[0], m[1], 1e-3);
}

/* One reflection from a sheet that absorbs nothing gives back exactly what
 * comes in, from every side; the closed balls above would hide or multiply
 * what is wrong. */
static void
test_furnace_sheet (void)
{
	static const struct { gfloat metallic, roughness, translucency, coat, sheen, anisotropy; } mats[] = {
		{ 1.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f },  { 0.5f, 1.0f, 0.5f, 0.0f, 0.0f, 0.0f },
		{ 0.5f, 0.5f, 0.5f, 1.0f, 1.0f, 0.0f },  { 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f },
		{ 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, -0.5f }, { 1.0f, 0.5f, 0.0f, 0.0f, 0.0f, 1.0f },
		{ 1.0f, 0.3f, 0.0f, 0.0f, 0.0f, 0.95f }
	};
	static const gfloat cosines[3] = { 0.95f, 0.5f, 0.15f };
	guint               i;
	guint               a;
	guint               c;

	for (i = 0; i < G_N_ELEMENTS (mats); i++)
	{
		g_autoptr(LrgPathTracer) pt = new_exact (16, 256);
		g_autoptr(LrgMeshData)   sheet = new_plane (100.0f, 100.0f);
		g_autoptr(LrgMaterial)   mat = lrg_material_new ();
		gdouble                  low = 2.0;
		gdouble                  high = 0.0;

		lrg_material_set_metallic (mat, mats[i].metallic);
		lrg_material_set_roughness (mat, mats[i].roughness);
		lrg_material_set_translucency (mat, mats[i].translucency);
		lrg_material_set_clearcoat (mat, mats[i].coat);
		lrg_material_set_clearcoat_roughness (mat, 0.5f);
		lrg_material_set_sheen (mat, mats[i].sheen);
		lrg_material_set_anisotropy (mat, mats[i].anisotropy);
		lrg_material_set_double_sided (mat, TRUE);
		lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, sheet), G_OBJECT (mat), NULL, NULL);
		lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
		set_ortho (pt, 0.0f, 5.0f, 0.1f, 0.1f);
		if (memory_only (pt))
			return;
		for (c = 0; c < G_N_ELEMENTS (cosines); c++)
		{
			for (a = 0; a < 3; a++)
			{
				gfloat  s = 5.0f * sqrtf (1.0f - cosines[c] * cosines[c]);
				gfloat  turn = (gfloat)a * PI_F / 4.0f;
				gdouble m[4];

				set_ortho (pt, s * cosf (turn), 5.0f * cosines[c], s * sinf (turn), 0.1f);
				render (pt);
				mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
				low = MIN (low, m[0]);
				high = MAX (high, m[0]);
			}
		}
		g_test_message ("sheet %u: %.4f to %.4f", i, low, high);
		g_assert_cmpfloat (low, >, 0.975);
		g_assert_cmpfloat (high, <, 1.01);
	}
}

/* What is absorbed is right as well: a grey ball and closed grey room. */
static void
test_grey (void)
{
	g_autoptr(LrgPathTracer) pt = new_exact (24, 256);
	g_autoptr(LrgMeshData)   room = new_box ();
	g_autoptr(LrgMaterial)   mat = lrg_material_new ();
	gdouble                  m[4];
	gfloat                   grey = powf (0.5f, 1.0f / 2.2f);
	gfloat                   le = lin (0.5f);

	/* the walls of a closed room glow with Le and reflect half of what
	 * they receive: L = Le / (1 - 0.5) everywhere */
	lrg_material_set_base_color (mat, grey, grey, grey, 1.0f);
	lrg_material_set_roughness (mat, 1.0f);
	lrg_material_set_ior (mat, 1.0f);
	lrg_material_set_emission_color (mat, 0.5f, 0.5f, 0.5f);
	lrg_material_set_emission_strength (mat, 1.0f);
	lrg_material_set_double_sided (mat, TRUE);
	lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, room), G_OBJECT (mat), NULL, NULL);
	set_ortho (pt, 0.0f, 0.0f, 0.5f, 0.5f);
	if (memory_only (pt))
		return;
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	g_test_message ("room: %.4f, exact %.4f", m[0], (gdouble)(2.0f * le));
	/* with ior 1 a little is still reflected at grazing angles (F90) */
	g_assert_cmpfloat (m[0], >, 1.99 * le);
	g_assert_cmpfloat (m[0], <, 2.12 * le);
}

/* ==========================================================================
 * Lights
 * ========================================================================== */

/* A matt floor without a specular part, seen from above. */
static LrgPathTracer *
new_floor (guint  samples,
           gfloat view)
{
	LrgPathTracer         *pt = new_exact (8, samples);
	g_autoptr(LrgMeshData) plane = new_plane (100.0f, 100.0f);
	g_autoptr(LrgMaterial) mat = lrg_material_new ();
	gfloat                 grey = powf (0.5f, 1.0f / 2.2f);

	lrg_material_set_base_color (mat, grey, grey, grey, 1.0f);
	lrg_material_set_roughness (mat, 1.0f);
	lrg_material_set_ior (mat, 1.0f);
	g_object_set (lrg_path_tracer_get_settings (pt), "max-bounces", 1u, "filter-radius", 0.0f, NULL);
	lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, plane), G_OBJECT (mat), NULL, NULL);
	set_ortho (pt, 0.0f, 9.0f, 0.0f, view);
	return pt;
}

static void
test_lights (void)
{
	LrgLight3DDesc d;
	gdouble        m[4];
	guint          i;

	/* the sun, hard and wide, at 60 degrees from above */
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_floor (64, 1.0f);

		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_DIRECTIONAL;
		d.color[0] = 0.8f;
		d.color[1] = 0.4f;
		d.color[2] = 0.0f;
		d.intensity = 1.0f;
		d.direction[0] = sinf (PI_F / 3.0f);
		d.direction[1] = -cosf (PI_F / 3.0f);
		d.direction[2] = 0.0f;
		g_assert_true (lrg_path_tracer_add_light (pt, &d, i == 0 ? 0.0f : 3.0f));
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		/* a white surface facing the light shows its colour */
		assert_near (m[0], 0.5 * 0.5 * lin (0.8f), 0.004);
		assert_near (m[1], 0.5 * 0.5 * lin (0.4f), 0.002);
		assert_near (m[2], 0.0, 1e-6);
	}

	/* a point light with the engine's falloff, then the physical one */
	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_floor (64, 0.01f);
		gdouble                  expect;

		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_POINT;
		d.color[0] = d.color[1] = d.color[2] = 1.0f;
		d.intensity = 2.0f;
		d.range = 8.0f;
		d.position[1] = 2.0f;
		g_object_set (lrg_path_tracer_get_settings (pt), "inverse-square", i >= 2, NULL);
		g_assert_true (lrg_path_tracer_add_light (pt, &d, (i & 1) ? 0.3f : 0.0f));
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		expect = i >= 2 ? 0.5 * lin (2.0f) / 4.0 : 0.5 * lin (2.0f * 0.75f * 0.75f);
		g_test_message ("point light %u: %.4f, exact %.4f", i, m[0], expect);
		assert_near (m[0], expect, expect * 0.01);
	}

	/* a spot: full inside the inner cone, nothing outside the outer one */
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_floor (16, 0.01f);

		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_SPOT;
		d.color[0] = d.color[1] = d.color[2] = 1.0f;
		d.intensity = 1.0f;
		d.range = 8.0f;
		d.position[0] = i == 0 ? 0.0f : 3.0f;
		d.position[1] = 2.0f;
		d.direction[1] = -1.0f;
		d.direction[0] = d.direction[2] = 0.0f;
		d.inner_angle = 0.3f;
		d.outer_angle = 0.5f;
		lrg_path_tracer_add_light (pt, &d, 0.0f);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		assert_near (m[0], i == 0 ? 0.5 * lin (0.75f * 0.75f) : 0.0, 0.003);
	}

	/* black and disabled lights are not lights */
	{
		g_autoptr(LrgPathTracer) pt = lrg_path_tracer_new ();

		lrg_light3d_desc_init (&d);
		d.enabled = FALSE;
		g_assert_false (lrg_path_tracer_add_light (pt, &d, 0.0f));
		lrg_light3d_desc_init (&d);
		d.intensity = 0.0f;
		g_assert_false (lrg_path_tracer_add_light (pt, &d, 0.0f));
		g_assert_cmpuint (lrg_path_tracer_get_n_lights (pt), ==, 0);
	}
}

/* Radiance L from a disk of radius r at height h: a matt surface below
 * shows albedo L r^2 / (r^2 + h^2). */
static void
test_area_light (void)
{
	const gfloat L[3] = { 4.0f, 2.0f, 1.0f };
	gdouble      m[4];
	guint        i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_floor (256, 0.01f);
		gfloat                   at[16];
		gdouble                  expect;
		guint                    id;

		translation (at, 0.0f, 2.0f, 0.0f);
		id = lrg_path_tracer_add_area_light (pt, i == 2 ? LRG_PATH_TRACER_AREA_SPHERE : LRG_PATH_TRACER_AREA_DISK,
		                                     at, 2.0f, 2.0f, L);
		g_assert_cmpuint (id, ==, 1);
		/* the camera looks through it */
		lrg_path_tracer_set_instance_visibility (pt, id, LRG_PATH_TRACER_VISIBLE_INDIRECT
		                                         | LRG_PATH_TRACER_VISIBLE_SHADOW);
		/* a sphere: sin^2 of its half angle */
		expect = 0.5 * 4.0 * (i == 2 ? 1.0 / 4.0 : 1.0 / 5.0);
		if (i == 1)
		{
			/* the same by bounced rays alone: aim at nothing */
			lrg_path_tracer_set_instance_visibility (pt, id, LRG_PATH_TRACER_VISIBLE_INDIRECT);
		}
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		g_test_message ("area light %u: %.4f, exact %.4f", i, m[0], expect);
		assert_near (m[0], expect, expect * 0.02);
		assert_near (m[1], expect * 0.5, expect * 0.01);
	}
}

/* A wide sun and the same disc painted on the sky light a glossy floor the
 * same: the two are sampled by different code. */
static void
test_sun_and_sky_agree (void)
{
	gdouble a[4];
	gdouble b[4];
	gfloat  rough;
	guint   pass;

	for (pass = 0; pass < 3; pass++)
	{
		g_autoptr(LrgPathTracer)  sun = new_exact (16, 1024);
		g_autoptr(LrgPathTracer)  sky = new_exact (16, 1024);
		g_autoptr(LrgMeshData)    plane = new_plane (50.0f, 50.0f);
		g_autoptr(LrgMaterial)    mat = lrg_material_new ();
		g_autoptr(LrgEnvironment) env = lrg_environment_new ();
		g_autoptr(LrgHdrImage)    disc = lrg_hdr_image_new (2048, 1024);
		LrgLight3DDesc            d;
		gfloat                    radius = 8.0f * PI_F / 180.0f;
		gfloat                    dir[3] = { 0.5f, 0.8f, 0.3f };
		gfloat                    len = sqrtf (0.25f + 0.64f + 0.09f);
		guint                     x;
		guint                     y;

		rough = pass == 0 ? 0.1f : pass == 1 ? 0.35f : 0.9f;
		for (x = 0; x < 3; x++)
			dir[x] /= len;
		for (y = 0; y < 1024; y++)
		{
			for (x = 0; x < 2048; x++)
			{
				gfloat u = ((gfloat)x + 0.5f) / 2048.0f;
				gfloat v = ((gfloat)y + 0.5f) / 1024.0f;
				gfloat c[3] = { 0.0f, 0.0f, 0.0f };
				gfloat q[3];
				gfloat t = v * PI_F;
				gfloat p = (u - 0.5f) * 2.0f * PI_F;

				/* the middle of a panorama looks along -Z */
				q[0] = sinf (t) * sinf (p);
				q[1] = cosf (t);
				q[2] = -sinf (t) * cosf (p);
				if (q[0] * dir[0] + q[1] * dir[1] + q[2] * dir[2] > cosf (radius))
					c[0] = c[1] = c[2] = lin (0.9f) / (sinf (radius) * sinf (radius));
				lrg_hdr_image_set_pixel (disc, x, y, c);
			}
		}
		lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_EQUIRECT);
		lrg_environment_set_equirect (env, disc);

		lrg_material_set_metallic (mat, 0.7f);
		lrg_material_set_roughness (mat, rough);
		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_DIRECTIONAL;
		d.color[0] = d.color[1] = d.color[2] = 0.9f;
		d.intensity = 1.0f;
		for (x = 0; x < 3; x++)
			d.direction[x] = -dir[x];
		lrg_path_tracer_add_light (sun, &d, 8.0f);
		lrg_path_tracer_set_environment (sky, env);

		lrg_path_tracer_add_instance (sun, lrg_path_tracer_add_mesh (sun, plane), G_OBJECT (mat), NULL, NULL);
		lrg_path_tracer_add_instance (sky, lrg_path_tracer_add_mesh (sky, plane), G_OBJECT (mat), NULL, NULL);
		set_ortho (sun, -5.0f, 8.0f, -3.0f, 1.0f);
		set_ortho (sky, -5.0f, 8.0f, -3.0f, 1.0f);
		if (memory_only (sun) && memory_only (sky))
			return;
		render (sun);
		render (sky);
		mean_of (sun, LRG_PATH_TRACER_OUTPUT_RAW, a);
		mean_of (sky, LRG_PATH_TRACER_OUTPUT_RAW, b);
		g_test_message ("roughness %.2f: sun %.4f, sky %.4f", (gdouble)rough, a[0], b[0]);
		g_assert_cmpfloat (a[0], >, 0.05);
		assert_near (a[0], b[0], a[0] * 0.03);
	}
}

/* The edge of a large sheet cuts a wide sun in half. */
static void
test_soft_shadow (void)
{
	g_autoptr(LrgPathTracer) pt = new_floor (256, 1.0f);
	g_autoptr(LrgMeshData)   sheet = new_plane (20.0f, 20.0f);
	LrgHdrCanvas            *c;
	LrgLight3DDesc           d;
	gfloat                   at[16];
	gfloat                   px[4];
	gfloat                   lit = 0.5f;
	guint                    id;

	translation (at, 10.0f, 2.0f, 0.0f);
	id = lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, sheet), NULL, at, NULL);
	lrg_path_tracer_set_instance_visibility (pt, id, LRG_PATH_TRACER_VISIBLE_SHADOW);
	lrg_light3d_desc_init (&d);
	d.kind = LRG_LIGHT3D_DIRECTIONAL;
	d.color[0] = d.color[1] = d.color[2] = 1.0f;
	d.intensity = 1.0f;
	d.direction[0] = d.direction[2] = 0.0f;
	d.direction[1] = -1.0f;
	/* the half shadow is 2 x 2 tan 5 degrees = 0.35 wide */
	lrg_path_tracer_add_light (pt, &d, 5.0f);
	lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (pt), 81, 81);
	if (memory_only (pt))
		return;
	render (pt);
	c = lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW);
	lrg_hdr_canvas_get_pixel (c, 4, 40, px);
	assert_near (px[0], lit, 0.01);
	lrg_hdr_canvas_get_pixel (c, 40, 40, px);
	assert_near (px[0], lit * 0.5f, 0.03);
	lrg_hdr_canvas_get_pixel (c, 76, 40, px);
	assert_near (px[0], 0.0, 0.001);
}

/* ==========================================================================
 * Surfaces
 * ========================================================================== */

/* The picture of a lamp of radius 0.5 a way of 2 under the camera, with a
 * black wall @wall under the camera. */
static void
lamp_through (LrgPathTracer *pt,
              gfloat         wall,
              gdouble       *out)
{
	g_autoptr(LrgMeshData) plane = new_plane (50.0f, 50.0f);
	g_autoptr(LrgMaterial) black = lrg_material_new ();
	LrgLight3DDesc         d;
	LrgWorld3DView         v;
	gfloat                 at[16];

	lrg_material_set_base_color (black, 0.0f, 0.0f, 0.0f, 1.0f);
	lrg_material_set_shading_model (black, LRG_SHADING_MODEL_UNLIT);
	translation (at, 0.0f, -wall, 0.0f);
	lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, plane), G_OBJECT (black), at, NULL);
	lrg_light3d_desc_init (&d);
	d.kind = LRG_LIGHT3D_POINT;
	d.position[0] = d.position[2] = 0.0f;
	d.position[1] = -2.0f;
	d.range = 1000.0f;
	d.intensity = 0.1f;
	lrg_path_tracer_add_light (pt, &d, 0.5f);
	g_object_set (lrg_path_tracer_get_settings (pt), "visible-lights", TRUE, NULL);
	lrg_world3d_view_init (&v, 16.0f, 16.0f);
	v.position[0] = v.position[1] = v.position[2] = 0.0f;
	v.target[0] = v.target[2] = 0.0f;
	v.target[1] = -1.0f;
	v.up[0] = v.up[1] = 0.0f;
	v.up[2] = -1.0f;
	v.orthographic = TRUE;
	v.ortho_height = 0.1f;
	lrg_path_tracer_set_view (pt, &v, NULL);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_COLOR, out);
}

/* Water and fog dim a lamp by the way to it, wherever the wall behind is. */
static void
test_lamp_dimmed (void)
{
	const gfloat  walls[3] = { 3.0f, 10.0f, 40.0f };
	const gfloat  half[3] = { 0.5f, 0.5f, 0.5f };
	const gfloat  none[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gdouble       bare[4];
	guint         i;

	{
		g_autoptr(LrgPathTracer) pt = new_exact (4, 4);

		lamp_through (pt, 3.0f, bare);
		g_assert_cmpfloat (bare[0], >, 0.05);
	}
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgPathTracer)      sea = new_exact (4, 4);
		g_autoptr(LrgPathTracer)      fog = new_exact (4, 4);
		g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (0.5f);
		g_autoptr(LrgEnvironment)     env = lrg_environment_new ();
		gdouble                       m[4];

		/* this display colour is left of white light after a way of 1 */
		lrg_path_tracer_water_set_color (water, half, 1.0f, NULL);
		lrg_path_tracer_set_water (sea, water);
		lamp_through (sea, walls[i], m);
		g_test_message ("wall at %.0f: %.5f of the lamp through water", (gdouble)walls[i], m[0] / bare[0]);
		assert_near (m[0] / bare[0], lin (0.5f) * lin (0.5f), 0.001);

		/* the fog keeps exp (-0.2 * 2) of the display colour */
		lrg_environment_set_fog (env, TRUE, LRG_FOG_TYPE_EXPONENTIAL, none, 0.2f, 0.0f, 100.0f);
		lrg_path_tracer_set_atmosphere (fog, env);
		lamp_through (fog, walls[i], m);
		g_test_message ("wall at %.0f: %.5f of the lamp through fog", (gdouble)walls[i], m[0] / bare[0]);
		assert_near (m[0] / bare[0], exp (-0.4 * 2.2), 0.005);
	}
}

/* A floor close under a lamp, closer than the lamp's radius too, shows about
 * the strength of the lamp there. */
static void
test_lamp_close (void)
{
	const gfloat heights[6] = { 0.001f, 0.01f, 0.03f, 0.049f, 0.051f, 0.1f };
	guint        i;

	for (i = 0; i < G_N_ELEMENTS (heights); i++)
	{
		g_autoptr(LrgPathTracer) pt = new_exact (4, 256);
		g_autoptr(LrgMeshData)   plane = new_plane (50.0f, 50.0f);
		g_autoptr(LrgMaterial)   matt = lrg_material_new ();
		LrgLight3DDesc           d;
		gdouble                  m[4];

		lrg_material_set_roughness (matt, 1.0f);
		lrg_material_set_ior (matt, 1.0f);
		lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, plane), G_OBJECT (matt), NULL, NULL);
		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_POINT;
		d.position[0] = d.position[2] = 0.0f;
		d.position[1] = heights[i];
		d.range = 100.0f;
		lrg_path_tracer_add_light (pt, &d, 0.05f);
		set_ortho (pt, 0.0f, 9.0f, 0.0f, 0.0005f);
		if (memory_only (pt))
			return;
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		g_test_message ("floor %.3f under a lamp of radius 0.05: %.4f", (gdouble)heights[i], m[0]);
		assert_near (m[0], 1.0, 0.03);
	}
}

/* Frosted glass that has the index of what is around it bends nothing and
 * takes nothing: in an even sky it cannot be seen, in air, in water and in
 * other glass, and it casts no shadow. */
static void
test_index_matched (void)
{
	static const struct
	{
		gfloat ior;
		gfloat around;      /* 1 = air, else water or glass */
		gint   what;        /* 0 = air, 1 = water, 2 = glass */
	} cases[] = {
		{ 1.0f, 1.0f, 0 }, { 1.0001f, 1.0f, 0 }, { 1.333f, 1.333f, 1 }, { 1.34f, 1.333f, 1 }, { 1.5f, 1.5f, 2 }
	};
	g_autoptr(LrgMeshData) ball = new_sphere (1.0f, 64, 128);
	guint                  i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgPathTracer) pt = new_exact (16, 64);
		g_autoptr(LrgMaterial)   ice = lrg_material_new ();
		g_autoptr(LrgMaterial)   glass = lrg_material_new ();
		gdouble                  m[4];

		lrg_material_set_transmission (ice, 1.0f);
		lrg_material_set_roughness (ice, 0.4f);
		lrg_material_set_ior (ice, cases[i].ior);
		lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, ball), G_OBJECT (ice), NULL, NULL);
		if (cases[i].what == 1)
		{
			g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (100.0f);
			const gfloat                  white[3] = { 1.0f, 1.0f, 1.0f };

			lrg_path_tracer_water_set_color (water, white, 0.0f, NULL);
			lrg_path_tracer_set_water (pt, water);
		}
		else if (cases[i].what == 2)
		{
			g_autoptr(LrgMeshData) box = new_box ();
			gfloat                 m4[16];

			lrg_math3d_identity (m4);
			m4[0] = m4[5] = m4[10] = 3.0f;
			lrg_material_set_transmission (glass, 1.0f);
			lrg_material_set_roughness (glass, 0.0f);
			lrg_material_set_ior (glass, cases[i].around);
			lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, box), G_OBJECT (glass), m4, NULL);
		}
		lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
		g_object_set (lrg_path_tracer_get_settings (pt), "caustics", TRUE, NULL);
		set_ortho (pt, 0.0f, 0.0f, 5.0f, 1.38f);
		if (memory_only (pt))
			continue;
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		g_test_message ("ior %.4f in %.3f: %.4f", (gdouble)cases[i].ior, (gdouble)cases[i].around, m[0]);
		assert_near (m[0], 1.0, 0.02);
	}
	/* a lamp above the ball lights the floor under it as without the ball */
	{
		gdouble light[3];

		for (i = 0; i < 3; i++)
		{
			g_autoptr(LrgPathTracer) pt = new_exact (8, 1024);
			g_autoptr(LrgMeshData)   plane = new_plane (20.0f, 20.0f);
			g_autoptr(LrgMaterial)   ice = lrg_material_new ();
			LrgLight3DDesc           d;
			gfloat                   at[16];
			gdouble                  m[4];

			lrg_material_set_transmission (ice, 1.0f);
			lrg_material_set_roughness (ice, 0.4f);
			lrg_material_set_ior (ice, 1.0f);
			lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, plane), NULL, NULL, NULL);
			translation (at, 0.0f, 2.0f, 0.0f);
			if (i > 0)
				lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, ball), G_OBJECT (ice), at, NULL);
			lrg_light3d_desc_init (&d);
			d.kind = LRG_LIGHT3D_POINT;
			d.position[0] = d.position[2] = 0.0f;
			d.position[1] = 5.0f;
			d.range = 20.0f;
			lrg_path_tracer_add_light (pt, &d, 0.3f);
			g_object_set (lrg_path_tracer_get_settings (pt), "caustics", i == 2, "inverse-square", TRUE, NULL);
			/* the camera is under the ball */
			set_ortho (pt, 0.0f, 0.9f, 0.0f, 0.5f);
			if (memory_only (pt))
				return;
			render (pt);
			mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
			light[i] = m[0];
		}
		g_test_message ("floor: %.4f, under the ball %.4f, with caustics %.4f", light[0], light[1], light[2]);
		g_assert_cmpfloat (light[0], >, 0.02);
		assert_near (light[1] / light[0], 1.0, 0.02);
		assert_near (light[2] / light[0], 1.0, 0.15);
	}
}

/* A glass slab across the view: the series of inner reflections, with
 * absorption on each crossing. */
static void
test_glass_slab (void)
{
	g_autoptr(LrgPathTracer) pt = new_exact (8, 4096);
	g_autoptr(LrgMeshData)   box = new_box ();
	g_autoptr(LrgMaterial)   mat = lrg_material_new ();
	gfloat                   m16[16];
	gdouble                  m[4];
	gdouble                  f = 0.04;
	gdouble                  a;
	gdouble                  expect;

	/* 2 units thick, half the light left after 1 */
	lrg_material_set_transmission (mat, 1.0f);
	lrg_material_set_roughness (mat, 0.0f);
	lrg_material_set_attenuation_distance (mat, 1.0f);
	lrg_material_set_attenuation_color (mat, powf (0.5f, 1.0f / 2.2f), 1.0f, 1.0f);
	lrg_math3d_identity (m16);
	m16[0] = m16[10] = 50.0f;
	lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, box), G_OBJECT (mat), m16, NULL);
	lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
	set_ortho (pt, 0.0f, 5.0f, 0.0f, 1.0f);
	if (memory_only (pt))
		return;
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	a = 0.25;
	expect = f + (1.0 - f) * (1.0 - f) * f * a * a / (1.0 - f * f * a * a)
	         + (1.0 - f) * (1.0 - f) * a / (1.0 - f * f * a * a);
	g_test_message ("slab: %.4f, exact %.4f", m[0], expect);
	assert_near (m[0], expect, 0.004);
	assert_near (m[1], 1.0, 0.002);
}

/* Without caustics a pane over a floor dims the light by its Fresnel loss
 * and tint, and the floor shines through it. */
static void
test_clear_shadow (void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_floor (64, 0.5f);
		g_autoptr(LrgMeshData)   pane = new_plane (20.0f, 20.0f);
		g_autoptr(LrgMeshData)   box = new_box ();
		g_autoptr(LrgMaterial)   mat = lrg_material_new ();
		LrgLight3DDesc           d;
		gfloat                   at[16];
		gdouble                  m[4];
		gdouble                  t;
		guint                    id;

		lrg_material_set_transmission (mat, 1.0f);
		lrg_material_set_roughness (mat, 0.0f);
		lrg_material_set_thin_walled (mat, i == 0);
		if (i == 0)
			lrg_material_set_base_color (mat, powf (0.5f, 1.0f / 2.2f), 1.0f, 1.0f, 1.0f);
		else
		{
			lrg_material_set_attenuation_distance (mat, 2.0f);
			lrg_material_set_attenuation_color (mat, powf (0.5f, 1.0f / 2.2f), 1.0f, 1.0f);
		}
		translation (at, 0.0f, 2.0f, 0.0f);
		id = lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, i == 0 ? pane : box), G_OBJECT (mat),
		                                   at, NULL);
		lrg_path_tracer_set_instance_visibility (pt, id, LRG_PATH_TRACER_VISIBLE_SHADOW);
		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_DIRECTIONAL;
		d.color[0] = d.color[1] = d.color[2] = 1.0f;
		d.intensity = 1.0f;
		d.direction[0] = d.direction[2] = 0.0f;
		d.direction[1] = -1.0f;
		lrg_path_tracer_add_light (pt, &d, 0.0f);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		t = i == 0 ? 1.0 - 0.08 / 1.04 : 0.96 * 0.96;
		assert_near (m[1], 0.5 * t, 0.002);
		assert_near (m[0], 0.5 * t * 0.5, 0.002);
	}
}

/* Light through a leaf: lit from behind it shows its transmitted part. */
static void
test_translucency (void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_exact (8, 64);
		g_autoptr(LrgMeshData)   leaf = new_plane (20.0f, 20.0f);
		g_autoptr(LrgMaterial)   mat = lrg_material_new ();
		LrgLight3DDesc           d;
		gdouble                  m[4];

		lrg_material_set_ior (mat, 1.0f);
		lrg_material_set_roughness (mat, 1.0f);
		lrg_material_set_translucency (mat, 0.3f);
		lrg_material_set_translucency_color (mat, 1.0f, powf (0.5f, 1.0f / 2.2f), 0.0f);
		lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, leaf), G_OBJECT (mat), NULL, NULL);
		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_DIRECTIONAL;
		d.color[0] = d.color[1] = d.color[2] = 1.0f;
		d.intensity = 1.0f;
		d.direction[0] = d.direction[2] = 0.0f;
		d.direction[1] = i == 0 ? 1.0f : -1.0f;
		lrg_path_tracer_add_light (pt, &d, 0.0f);
		set_ortho (pt, 0.0f, 5.0f, 0.0f, 1.0f);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		assert_near (m[0], i == 0 ? 0.3 : 0.7, 0.01);
		assert_near (m[1], i == 0 ? 0.15 : 0.7, 0.01);
		assert_near (m[2], i == 0 ? 0.0 : 0.7, 0.01);
	}
}

/* Skin: the whole body has its base colour, light shines through what is
 * thin in the colour that gets furthest, and a sheet has no inside. */
static void
test_subsurface (void)
{
	g_autoptr(LrgMeshData) sphere = new_sphere (1.0f, 48, 96);
	g_autoptr(LrgMeshData) box = new_box ();
	g_autoptr(LrgMeshData) sheet = new_plane (20.0f, 20.0f);
	gdouble                m[4];
	guint                  i;

	/* 1. in an even sky a ball much larger than the scattering */
	{
		g_autoptr(LrgPathTracer) pt = new_exact (24, 256);
		g_autoptr(LrgMaterial)   mat = lrg_material_new ();

		lrg_material_set_ior (mat, 1.0f);
		lrg_material_set_roughness (mat, 1.0f);
		lrg_material_set_base_color (mat, powf (0.8f, 1.0f / 2.2f), powf (0.5f, 1.0f / 2.2f), powf (0.2f, 1.0f / 2.2f), 1.0f);
		lrg_material_set_subsurface (mat, 1.0f);
		lrg_material_set_subsurface_color (mat, 1.0f, 1.0f, 1.0f);
		lrg_material_set_subsurface_radius (mat, 0.02f);
		lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, sphere), G_OBJECT (mat), NULL, NULL);
		lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
		set_ortho (pt, 0.0f, 0.0f, 5.0f, 1.38f);
		if (memory_only (pt))
			return;
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		g_test_message ("body colour: %.3f %.3f %.3f", m[0], m[1], m[2]);
		assert_near (m[0], 0.8, 0.05);
		assert_near (m[1], 0.5, 0.05);
		assert_near (m[2], 0.2, 0.03);
	}
	/* 2. a slab lit from behind: thin and thick */
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_exact (8, 1024);
		g_autoptr(LrgMaterial)   wax = lrg_material_new ();
		LrgLight3DDesc           d;
		gfloat                   shape[16];

		lrg_material_set_base_color (wax, 0.9f, 0.9f, 0.9f, 1.0f);
		lrg_material_set_subsurface (wax, 1.0f);
		lrg_material_set_subsurface_radius (wax, 0.2f);
		lrg_math3d_identity (shape);
		shape[0] = shape[10] = 4.0f;
		shape[5] = i == 0 ? 0.05f : 3.0f;   /* half a radius, and thirty */
		lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, box), G_OBJECT (wax), shape, NULL);
		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_DIRECTIONAL;
		d.color[0] = d.color[1] = d.color[2] = 1.0f;
		d.intensity = 1.0f;
		d.direction[0] = d.direction[2] = 0.0f;
		d.direction[1] = 1.0f;
		lrg_path_tracer_add_light (pt, &d, 0.0f);
		set_ortho (pt, 0.0f, 5.0f, 0.0f, 1.0f);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		g_test_message ("%s slab from behind: %.4f %.4f %.4f", i == 0 ? "thin" : "thick", m[0], m[1], m[2]);
		if (i == 0)
		{
			g_assert_cmpfloat (m[0], >, 0.2);
			g_assert_cmpfloat (m[0], >, m[2] * 1.5);
		}
		else
			g_assert_cmpfloat (m[0], <, 0.02);
	}
	/* 3. a sheet: as without */
	{
		g_autoptr(LrgPathTracer) pt = new_exact (8, 256);
		g_autoptr(LrgMaterial)   mat = lrg_material_new ();

		lrg_material_set_ior (mat, 1.0f);
		lrg_material_set_roughness (mat, 1.0f);
		lrg_material_set_base_color (mat, powf (0.5f, 1.0f / 2.2f), 0.0f, 0.0f, 1.0f);
		lrg_material_set_subsurface (mat, 1.0f);
		lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, sheet), G_OBJECT (mat), NULL, NULL);
		lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
		set_ortho (pt, 0.0f, 5.0f, 0.0f, 1.0f);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		assert_near (m[0], 0.5, 0.02);
	}
}

/* Suns above white are cut off like in a renderer without HDR light. */
static void
test_hdr_switch (void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_exact (4, 16);
		g_autoptr(LrgMeshData)   floor = new_plane (20.0f, 20.0f);
		g_autoptr(LrgMaterial)   mat = lrg_material_new ();
		LrgLight3DDesc           d;
		gdouble                  m[4];

		lrg_material_set_ior (mat, 1.0f);
		lrg_material_set_roughness (mat, 1.0f);
		lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, floor), G_OBJECT (mat), NULL, NULL);
		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_DIRECTIONAL;
		d.color[0] = d.color[1] = 1.0f;
		d.color[2] = 0.5f;
		d.intensity = 1.5f;
		d.direction[0] = d.direction[2] = 0.0f;
		d.direction[1] = -1.0f;
		lrg_path_tracer_add_light (pt, &d, 0.0f);
		set_ortho (pt, 0.0f, 5.0f, 0.0f, 1.0f);
		g_object_set (lrg_path_tracer_get_settings (pt), "hdr-lighting", i == 0, NULL);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		assert_near (m[0], i == 0 ? lin (1.5f) : 1.0, 0.01);
		assert_near (m[2], lin (0.75f), 0.01);
	}
}

/* Alpha: a blended sheet shows as much of what is behind it as it says, a
 * cutout is there or not, and their shadows agree. */
static void
test_alpha (void)
{
	guint i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_exact (16, 256);
		g_autoptr(LrgMeshData)   sheet = new_plane (20.0f, 20.0f);
		g_autoptr(LrgMaterial)   mat = lrg_material_new ();
		gdouble                  m[4];

		lrg_material_set_shading_model (mat, LRG_SHADING_MODEL_UNLIT);
		lrg_material_set_base_color (mat, 1.0f, 0.0f, 0.0f, 0.25f);
		if (i == 0)
			lrg_material_set_blend_mode (mat, LRG_MATERIAL_BLEND_ALPHA);
		else
		{
			lrg_material_set_blend_mode (mat, LRG_MATERIAL_BLEND_CUTOUT);
			lrg_material_set_alpha_cutoff (mat, i == 1 ? 0.2f : 0.3f);
		}
		lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, sheet), G_OBJECT (mat), NULL, NULL);
		lrg_path_tracer_set_sky_color (pt, 0.0f, 1.0f, 0.0f);
		g_object_set (lrg_path_tracer_get_settings (pt), "transparent-background", TRUE, NULL);
		set_ortho (pt, 0.0f, 5.0f, 0.0f, 1.0f);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		assert_near (m[0], i == 0 ? 0.25 : i == 1 ? 1.0 : 0.0, 0.01);
		assert_near (m[1], 0.0, 1e-6);
		assert_near (m[3], i == 0 ? 0.25 : i == 1 ? 1.0 : 0.0, 0.01);
	}
	{
		g_autoptr(LrgPathTracer) pt = new_floor (16, 0.5f);
		g_autoptr(LrgMeshData)   sheet = new_plane (20.0f, 20.0f);
		g_autoptr(LrgMaterial)   mat = lrg_material_new ();
		LrgLight3DDesc           d;
		gfloat                   at[16];
		gdouble                  m[4];
		guint                    id;

		lrg_material_set_base_color (mat, 1.0f, 1.0f, 1.0f, 0.25f);
		lrg_material_set_blend_mode (mat, LRG_MATERIAL_BLEND_ALPHA);
		translation (at, 0.0f, 1.0f, 0.0f);
		id = lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, sheet), G_OBJECT (mat), at, NULL);
		lrg_path_tracer_set_instance_visibility (pt, id, LRG_PATH_TRACER_VISIBLE_SHADOW);
		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_DIRECTIONAL;
		d.color[0] = d.color[1] = d.color[2] = 1.0f;
		d.intensity = 1.0f;
		d.direction[0] = d.direction[2] = 0.0f;
		d.direction[1] = -1.0f;
		lrg_path_tracer_add_light (pt, &d, 0.0f);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		assert_near (m[0], 0.5 * 0.75, 0.002);
	}
}

/* Vertex colours, instance colours, albedo and normal maps through the
 * auxiliary outputs. */
static void
test_maps (void)
{
	g_autoptr(LrgPathTracer) pt = new_exact (32, 4);
	g_autoptr(LrgMeshData)   plane = new_plane (2.0f, 2.0f);
	g_autoptr(LrgMaterial)   mat = lrg_material_new ();
	g_autoptr(LrgMaterial)   child = NULL;
	g_autoptr(GrlImage)      albedo = NULL;
	g_autoptr(GrlImage)      normal = NULL;
	guint8                   a[16] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 128, 128, 128, 255 };
	guint8                   b[4] = { 204, 128, 230, 255 };
	gfloat                   px[4];
	gfloat                  *col;
	guint                    i;
	LrgHdrCanvas            *c;

	albedo = grl_image_new_from_pixels (2, 2, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, a);
	normal = grl_image_new_from_pixels (1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, b);
	col = lrg_mesh_data_edit_colors (plane);
	for (i = 0; i < 4; i++)
	{
		col[i * 4] = col[i * 4 + 1] = col[i * 4 + 2] = 0.5f;
		col[i * 4 + 3] = 1.0f;
	}
	lrg_material_set_ior (mat, 1.0f);
	lrg_material_set_roughness (mat, 1.0f);
	/* an instance of the material inherits the images */
	child = lrg_material_new_instance (mat);
	lrg_path_tracer_set_material_image (pt, mat, LRG_MATERIAL_SLOT_ALBEDO, albedo);
	lrg_path_tracer_set_material_image (pt, mat, LRG_MATERIAL_SLOT_NORMAL, normal);
	i = lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, plane), G_OBJECT (child), NULL, NULL);
	lrg_path_tracer_set_instance_color (pt, i, 1.0f, 0.5f, 1.0f);
	set_ortho (pt, 0.0f, 5.0f, 0.0f, 2.0f);
	render (pt);

	/* the picture's left is -X (u = 0), its top -Z (v = 0);
	 * pixels lie a little off the texel centres */
	c = lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO);
	lrg_hdr_canvas_get_pixel (c, 8, 8, px);
	assert_near (px[0], 0.5, 0.05);
	assert_near (px[1], 0.0, 0.05);
	lrg_hdr_canvas_get_pixel (c, 23, 8, px);
	assert_near (px[0], 0.0, 0.05);
	assert_near (px[1], 0.25, 0.05);
	lrg_hdr_canvas_get_pixel (c, 8, 23, px);
	assert_near (px[2], 0.5, 0.05);

	/* red = towards growing u: the normal leans to +X */
	c = lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_NORMAL);
	lrg_hdr_canvas_get_pixel (c, 16, 16, px);
	assert_near (px[0], 0.6, 0.01);
	assert_near (px[1], 0.8, 0.01);
	assert_near (px[2], 0.0, 0.01);

	c = lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_DEPTH);
	lrg_hdr_canvas_get_pixel (c, 16, 16, px);
	assert_near (px[0], 5.0, 1e-3);
}

/* Textures load from files without a window. */
static void
test_texture_file (void)
{
	g_autoptr(LrgPathTracer) pt = new_exact (8, 1);
	g_autoptr(LrgMeshData)   plane = new_plane (2.0f, 2.0f);
	g_autoptr(LrgMaterial)   mat = lrg_material_new ();
	g_autoptr(GrlImage)      image = NULL;
	g_autofree gchar        *dir = g_dir_make_tmp ("lrg-path-tracer-XXXXXX", NULL);
	g_autofree gchar        *file = g_build_filename (dir, "red.png", NULL);
	guint8                   red[4] = { 255, 0, 0, 255 };
	gdouble                  m[4];

	image = grl_image_new_from_pixels (1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, red);
	g_assert_true (grl_image_export (image, file));
	lrg_material_set_shading_model (mat, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_base_dir (mat, dir);
	lrg_material_set_texture_ref (mat, LRG_MATERIAL_SLOT_ALBEDO, "red.png");
	lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, plane), G_OBJECT (mat), NULL, NULL);
	set_ortho (pt, 0.0f, 5.0f, 0.0f, 1.0f);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	assert_near (m[0], 1.0, 1e-3);
	assert_near (m[1], 0.0, 1e-3);
	g_remove (file);
	g_rmdir (dir);
}

static void
test_slots_and_culling (void)
{
	g_autoptr(LrgPathTracer) pt = new_exact (16, 1);
	g_autoptr(LrgMeshData)   mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)   half = new_plane (1.0f, 2.0f);
	g_autoptr(LrgMaterial)   red = lrg_material_new ();
	g_autoptr(LrgMaterial)   green = lrg_material_new ();
	gfloat                   at[16];
	gfloat                   px[4];
	guint                    id;

	lrg_material_set_shading_model (red, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_base_color (red, 1.0f, 0.0f, 0.0f, 1.0f);
	lrg_material_set_shading_model (green, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_base_color (green, 0.0f, 1.0f, 0.0f, 1.0f);
	translation (at, -0.5f, 0.0f, 0.0f);
	lrg_mesh_data_begin_submesh (mesh, "left", 0);
	lrg_mesh_data_append (mesh, half, at);
	translation (at, 0.5f, 0.0f, 0.0f);
	lrg_mesh_data_begin_submesh (mesh, "right", 1);
	lrg_mesh_data_append (mesh, half, at);
	id = lrg_path_tracer_add_mesh (pt, mesh);
	lrg_path_tracer_set_mesh_material (pt, id, 0, G_OBJECT (red));
	lrg_path_tracer_set_mesh_material (pt, id, 1, G_OBJECT (green));
	lrg_path_tracer_add_instance (pt, id, NULL, NULL, NULL);
	set_ortho (pt, 0.0f, 5.0f, 0.0f, 2.0f);
	render (pt);
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW), 3, 8, px);
	assert_near (px[0], 1.0, 1e-4);
	assert_near (px[1], 0.0, 1e-4);
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW), 12, 8, px);
	assert_near (px[0], 0.0, 1e-4);
	assert_near (px[1], 1.0, 1e-4);

	/* from below: solid, unless single sides are asked for */
	set_ortho (pt, 0.0f, -5.0f, 0.0f, 2.0f);
	render (pt);
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW), 8, 8, px);
	g_assert_cmpfloat (px[0] + px[1], >, 0.9f);
	g_object_set (lrg_path_tracer_get_settings (pt), "backface-culling", TRUE, NULL);
	render (pt);
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW), 8, 8, px);
	g_assert_cmpfloat (px[0] + px[1], <, 1e-6f);
}

/* ==========================================================================
 * Instances, motion, lens
 * ========================================================================== */

/* Turned, stretched and mirrored instances look like the same mesh with
 * the transforms applied. */
static void
test_instances (void)
{
	g_autoptr(LrgPathTracer) a = new_exact (48, 64);
	g_autoptr(LrgPathTracer) b = new_exact (48, 64);
	g_autoptr(LrgMeshData)   box = new_box ();
	g_autoptr(LrgMeshData)   merged = lrg_mesh_data_new ();
	g_autoptr(LrgMaterial)   mat = lrg_material_new ();
	gfloat                   m[3][16];
	gdouble                  x[4];
	gdouble                  y[4];
	gsize                    n = 0;
	const gfloat            *da;
	const gfloat            *db;
	gsize                    i;
	gdouble                  diff = 0.0;

	for (i = 0; i < 3; i++)
	{
		gfloat loc[3] = { -1.2f + 1.2f * (gfloat)i, 0.2f * (gfloat)i, 0.0f };
		gfloat rot[3] = { 0.3f * (gfloat)i, 0.7f, 0.2f };
		gfloat scl[3] = { 0.4f, 0.3f, 0.5f };

		if (i == 1)
			scl[0] = -0.4f;
		lrg_math3d_compose (loc, rot, scl, m[i]);
		lrg_mesh_data_append (merged, box, m[i]);
	}
	lrg_mesh_data_set_smooth (merged, FALSE);
	lrg_material_set_base_color (mat, 0.7f, 0.5f, 0.3f, 1.0f);
	lrg_material_set_roughness (mat, 0.4f);
	lrg_path_tracer_add_instances (a, lrg_path_tracer_add_mesh (a, box), G_OBJECT (mat), &m[0][0], 48, NULL, 0);
	lrg_path_tracer_add_instance (b, lrg_path_tracer_add_mesh (b, merged), G_OBJECT (mat), NULL, NULL);
	g_assert_cmpuint (lrg_path_tracer_get_n_instances (a), ==, 3);
	g_assert_cmpuint (lrg_path_tracer_get_n_triangles (a), ==, lrg_path_tracer_get_n_triangles (b));
	lrg_path_tracer_set_sky_color (a, 1.0f, 0.8f, 0.6f);
	lrg_path_tracer_set_sky_color (b, 1.0f, 0.8f, 0.6f);
	set_ortho (a, 1.0f, 2.0f, 5.0f, 3.0f);
	set_ortho (b, 1.0f, 2.0f, 5.0f, 3.0f);
	render (a);
	render (b);
	save_shot (a, "instances");
	mean_of (a, LRG_PATH_TRACER_OUTPUT_RAW, x);
	mean_of (b, LRG_PATH_TRACER_OUTPUT_RAW, y);
	assert_near (x[0], y[0], 0.002);
	da = lrg_hdr_canvas_get_data (lrg_path_tracer_get_canvas (a, LRG_PATH_TRACER_OUTPUT_NORMAL), &n);
	db = lrg_hdr_canvas_get_data (lrg_path_tracer_get_canvas (b, LRG_PATH_TRACER_OUTPUT_NORMAL), NULL);
	for (i = 0; i < n; i++)
		diff = MAX (diff, fabs ((gdouble)da[i] - (gdouble)db[i]));
	g_assert_cmpfloat (diff, <, 0.05);
}

/* A hundred thousand instances of one mesh cost their transforms, not
 * their triangles. */
static void
test_many_instances (void)
{
	g_autoptr(LrgPathTracer) pt = new_exact (64, 4);
	g_autoptr(LrgMeshData)   sphere = new_sphere (0.5f, 16, 32);
	g_autofree gfloat       *m = g_new (gfloat, 100000 * 16);
	g_autofree gfloat       *c = g_new (gfloat, 100000 * 3);
	gdouble                  mean[4];
	guint                    i;

	for (i = 0; i < 100000; i++)
	{
		gfloat s = 0.3f;

		lrg_math3d_identity (m + i * 16);
		m[i * 16] = m[i * 16 + 5] = m[i * 16 + 10] = s;
		m[i * 16 + 12] = ((gfloat)(i % 316) - 158.0f) * 0.3f;
		m[i * 16 + 13] = 0.2f * sinf ((gfloat)i);
		m[i * 16 + 14] = ((gfloat)(i / 316) - 158.0f) * 0.3f;
		c[i * 3] = (gfloat)(i % 7) / 6.0f;
		c[i * 3 + 1] = (gfloat)(i % 5) / 4.0f;
		c[i * 3 + 2] = 0.5f;
	}
	i = lrg_path_tracer_add_instances (pt, lrg_path_tracer_add_mesh (pt, sphere), NULL, m, 1600000, c, 300000);
	g_assert_cmpuint (i, ==, 100000);
	g_assert_cmpuint (lrg_path_tracer_get_n_triangles (pt), >, 95000000u);
	lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
	set_ortho (pt, 3.0f, 9.0f, 5.0f, 6.0f);
	render (pt);
	save_shot (pt, "many");
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, mean);
	g_assert_cmpfloat (mean[0], >, 0.05);
	g_test_message ("100000 instances: %.2f s", lrg_path_tracer_get_render_time (pt));
}

/* A sheet sliding over half its width while the shutter is open covers
 * each place for as long as it is there. */
static void
test_motion (void)
{
	g_autoptr(LrgPathTracer) pt = new_exact (64, 1024);
	g_autoptr(LrgMeshData)   sheet = new_plane (1.0f, 4.0f);
	g_autoptr(LrgMaterial)   mat = lrg_material_new ();
	LrgHdrCanvas            *c;
	gfloat                   from[16];
	gfloat                   to[16];
	gfloat                   px[4];
	guint                    id;
	guint                    i;

	lrg_material_set_shading_model (mat, LRG_SHADING_MODEL_UNLIT);
	translation (from, -0.5f, 0.0f, 0.0f);
	translation (to, 1.5f, 0.0f, 0.0f);
	id = lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, sheet), G_OBJECT (mat), from, to);
	g_object_set (lrg_path_tracer_get_settings (pt), "filter-radius", 0.0f, NULL);
	set_ortho (pt, 0.0f, 5.0f, 0.0f, 4.0f);
	/* the sheet's middle runs from -0.5 to 0.5 */
	lrg_path_tracer_set_shutter (pt, 0.0f, 0.5f);
	if (memory_only (pt))
		return;
	render (pt);
	c = lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW);
	for (i = 0; i < 64; i++)
	{
		gfloat x = ((gfloat)i + 0.5f) / 16.0f - 2.0f;
		gfloat expect = CLAMP (1.0f - fabsf (x), 0.0f, 1.0f);

		lrg_hdr_canvas_get_pixel (c, (gint)i, 32, px);
		assert_near (px[0], expect, 0.01);
	}

	/* a closed shutter freezes the first moment */
	lrg_path_tracer_set_shutter (pt, 0.0f, 0.0f);
	render (pt);
	c = lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW);
	lrg_hdr_canvas_get_pixel (c, 24, 32, px);
	assert_near (px[0], 1.0, 1e-4);
	lrg_hdr_canvas_get_pixel (c, 34, 32, px);
	assert_near (px[0], 0.0, 1e-4);

	/* a camera that moves past a still sheet sees the same as a still one
	 * a moving sheet passes by */
	{
		LrgWorld3DView a;
		LrgWorld3DView b;

		lrg_world3d_view_init (&a, 1.0f, 1.0f);
		a.position[0] = a.target[0] = 0.5f;
		a.position[1] = 5.0f;
		a.position[2] = a.target[1] = a.target[2] = 0.0f;
		a.up[0] = a.up[1] = 0.0f;
		a.up[2] = -1.0f;
		a.orthographic = TRUE;
		a.ortho_height = 4.0f;
		b = a;
		b.position[0] = b.target[0] = -1.5f;
		lrg_path_tracer_set_view (pt, &a, &b);
		translation (from, 0.0f, 0.0f, 0.0f);
		g_assert_true (lrg_path_tracer_set_instance_matrix (pt, id, from, NULL));
		lrg_path_tracer_set_shutter (pt, 0.0f, 0.5f);
		render (pt);
		c = lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW);
		for (i = 8; i < 64; i += 8)
		{
			gfloat x = ((gfloat)i + 0.5f) / 16.0f - 2.0f;

			lrg_hdr_canvas_get_pixel (c, (gint)i, 32, px);
			assert_near (px[0], CLAMP (1.0f - fabsf (x), 0.0f, 1.0f), 0.01);
		}
		set_ortho (pt, 0.0f, 5.0f, 0.0f, 4.0f);
	}

	/* turning does not shrink: at a quarter turn half way the sheet's
	 * middle stays covered and its reach stays the same */
	{
		const gfloat loc[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
		const gfloat ra[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat rb[3] = { 0.0f, PI_F * 0.9f, 0.0f };

		lrg_math3d_compose (loc, ra, one, from);
		lrg_math3d_compose (loc, rb, one, to);
		g_assert_true (lrg_path_tracer_set_instance_matrix (pt, id, from, to));
		lrg_path_tracer_set_shutter (pt, 0.499f, 0.501f);
		render (pt);
		c = lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW);
		/* 81 degrees: it lies along X now */
		lrg_hdr_canvas_get_pixel (c, 5, 32, px);
		assert_near (px[0], 1.0, 1e-3);
		lrg_hdr_canvas_get_pixel (c, 32, 5, px);
		assert_near (px[0], 0.0, 1e-3);
	}
}

/* The circle a point is blurred to: with the plane in focus at F and the
 * point at D, its radius at D is the lens radius times |D - F| / F. */
static void
test_lens (void)
{
	g_autoptr(LrgPathTracer) pt = new_exact (101, 1024);
	g_autoptr(LrgMeshData)   dot = new_plane (0.02f, 0.02f);
	g_autoptr(LrgMaterial)   mat = lrg_material_new ();
	LrgWorld3DView           v;
	LrgHdrCanvas            *c;
	gfloat                   radius;
	gfloat                   at[16];
	gdouble                  sum[2] = { 0.0, 0.0 };
	gdouble                  far_out[2] = { 0.0, 0.0 };
	guint                    pass;

	lrg_material_set_shading_model (mat, LRG_SHADING_MODEL_UNLIT);
	translation (at, 0.0f, -10.0f, 0.0f);
	lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, dot), G_OBJECT (mat), at, NULL);
	lrg_world3d_view_init (&v, 1.0f, 1.0f);
	memset (v.position, 0, sizeof v.position);
	v.target[0] = v.target[2] = 0.0f;
	v.target[1] = -1.0f;
	v.up[0] = v.up[1] = 0.0f;
	v.up[2] = -1.0f;
	v.fovy = 2.0f * atanf (0.05f) * 180.0f / PI_F;
	lrg_path_tracer_set_view (pt, &v, NULL);
	g_assert_cmpfloat (lrg_path_tracer_get_lens_radius (pt), ==, 0.0f);

	/* a focal length of 0.2 / (2 x 0.05) = 2 at f/5: radius 0.2 */
	for (pass = 0; pass < 2; pass++)
	{
		gint x;
		gint y;

		lrg_path_tracer_set_lens (pt, 0.2f, 5.0f, pass == 0 ? 10.0f : 5.0f, pass == 0 ? 0 : 6, 0.0f);
		radius = lrg_path_tracer_get_lens_radius (pt);
		assert_near (radius, 0.2, 1e-4);
		if (memory_only (pt))
			return;
		render (pt);
		c = lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW);
		/* 101 pixels are 1 unit at distance 10 */
		for (y = 0; y < 101; y++)
		{
			for (x = 0; x < 101; x++)
			{
				gfloat  px[4];
				gdouble r = hypot (x - 50, y - 50) / 101.0;

				lrg_hdr_canvas_get_pixel (c, x, y, px);
				sum[pass] += (gdouble)px[0];
				if (r > (pass == 0 ? 0.03 : 0.24))
					far_out[pass] += (gdouble)px[0];
			}
		}
	}
	save_shot (pt, "lens");
	/* the light is spread, not lost */
	assert_near (sum[0], sum[1], sum[0] * 0.05);
	g_assert_cmpfloat (sum[0], >, 2.0);
	g_assert_cmpfloat (far_out[0], <, 1e-3);
	g_assert_cmpfloat (far_out[1], <, sum[1] * 0.002);
	/* and really spread: the middle is dim now */
	{
		gfloat px[4];

		lrg_hdr_canvas_get_pixel (c, 50, 50, px);
		g_assert_cmpfloat (px[0], <, 0.05f);
	}
}

/* ==========================================================================
 * Water
 * ========================================================================== */

static void
test_water_shape (void)
{
	g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (1.5f);
	g_autoptr(LrgPathTracerWater) sea = lrg_path_tracer_water_new (0.0f);
	g_autoptr(LrgWaterSurface)    surface = lrg_water_surface_new ();
	LrgWaterWave                  w = { { 1.0f, 0.5f }, 0.1f, 2.0f, 1.3f, 0.6f };
	LrgWaterWave                  bad = { { 0.0f, 0.0f }, 0.1f, 2.0f, 1.0f, 0.0f };
	gfloat                        bounds[4];
	gfloat                        h;
	gfloat                        n[3];
	gdouble                       worst = 0.0;
	gdouble                       lean = 0.0;
	guint                         i;

	lrg_path_tracer_water_evaluate (water, 3.0f, -2.0f, &h, n);
	assert_near (h, 1.5, 1e-6);
	assert_near (n[1], 1.0, 1e-6);
	lrg_path_tracer_water_set_level (water, 2.5f);
	g_assert_cmpfloat (lrg_path_tracer_water_get_level (water), ==, 2.5f);
	lrg_path_tracer_water_evaluate (water, 3.0f, -2.0f, &h, NULL);
	assert_near (h, 2.5, 1e-6);
	lrg_path_tracer_water_set_level (water, 1.5f);
	g_assert_false (lrg_path_tracer_water_get_bounds (water, bounds));
	g_assert_false (lrg_path_tracer_water_add_wave (water, &bad, 0.0f));

	/* the real-time water, sideways pull included */
	lrg_water_surface_set_wave (surface, 1, &w);
	lrg_water_surface_set_wave_scale (surface, 0.7f);
	lrg_path_tracer_water_set_bounds (water, -3.0f, -3.0f, 3.0f, 3.0f);
	g_assert_true (lrg_path_tracer_water_get_bounds (water, bounds));
	g_assert_cmpuint (lrg_path_tracer_water_add_surface_waves (water, surface), ==,
	                  lrg_water_surface_get_wave_count (surface));
	g_object_set (water, "time", 1.7f, NULL);
	for (i = 0; i < 400; i++)
	{
		gfloat x = (gfloat)(i % 20) * 0.25f - 2.4f;
		gfloat z = (gfloat)(i / 20) * 0.25f - 2.4f;
		gfloat off[3];
		gfloat nn[3];

		lrg_water_surface_evaluate (surface, x, z, 1.7f, off, nn);
		lrg_path_tracer_water_evaluate (water, x + off[0], z + off[2], &h, n);
		worst = MAX (worst, fabs ((gdouble)(h - 1.5f - off[1])));
		lean = MAX (lean, fabs ((gdouble)(n[0] - nn[0])));
	}
	g_test_message ("water: height error %.5f, normal error %.4f", worst, lean);
	g_assert_cmpfloat (worst, <, 0.002);
	g_assert_cmpfloat (lean, <, 0.03);

	/* endless water repeats after its tile and is the same for a seed */
	g_assert_cmpuint (lrg_path_tracer_water_add_random_waves (sea, 40, 0.3f, 6.0f, 0.08f, 20.0f, 30.0f, 5), ==, 40);
	g_assert_cmpuint (lrg_path_tracer_water_get_n_waves (sea), ==, 40);
	{
		gfloat a;
		gfloat b;

		lrg_path_tracer_water_evaluate (sea, 1.25f, 2.5f, &a, NULL);
		lrg_path_tracer_water_evaluate (sea, 1.25f + 32.0f, 2.5f - 64.0f, &b, NULL);
		assert_near (a, b, 1e-4);
		g_assert_cmpfloat (fabsf (a), >, 0.0f);
	}
	lrg_path_tracer_water_clear_waves (sea);
	lrg_path_tracer_water_add_ripple (sea, 1.0f, 1.0f, 0.5f, 0.02f, 0.4f, 2.0f);
	lrg_path_tracer_water_evaluate (sea, 1.6f, 1.0f, &h, NULL);
	/* a quarter wave out: the crest of the first ring */
	assert_near (h, 0.02f * expf (-0.05f), 1e-4);
	lrg_path_tracer_water_evaluate (sea, 1.0f, 1.0f, &h, NULL);
	assert_near (h, 0.0, 1e-6);
}

/* Water too wide for a table of its short waves, and a swell longer than the
 * tile of endless water: the waves are the ones that were given. */
static void
test_water_wide (void)
{
	const gfloat sizes[3] = { 50.0f, 500.0f, 4000.0f };
	guint        i;
	guint        k;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (0.0f);
		LrgWaterWave                  w = { { 1.0f, 0.0f }, 0.1f, 2.0f, 1.0f, 0.0f };
		gdouble                       off = 0.0;
		gdouble                       lean = 0.0;

		lrg_path_tracer_water_set_bounds (water, -0.5f * sizes[i], -0.5f * sizes[i], 0.5f * sizes[i], 0.5f * sizes[i]);
		g_assert_true (lrg_path_tracer_water_add_wave (water, &w, 0.0f));
		for (k = 0; k < 1000; k++)
		{
			gfloat x = -20.0f + 0.04f * (gfloat)k;
			gfloat h;
			gfloat n[3];

			lrg_path_tracer_water_evaluate (water, x, 3.0f, &h, n);
			off = MAX (off, fabs ((gdouble)h - 0.1 * sin (G_PI * (gdouble)x)));
			lean = MAX (lean, fabs (-(gdouble)(n[0] / n[1]) - 0.1 * G_PI * cos (G_PI * (gdouble)x)));
		}
		g_test_message ("%.0f units wide: height off by %.5f, slope by %.4f", (gdouble)sizes[i], off, lean);
		g_assert_cmpfloat (off, <, 0.002);
		g_assert_cmpfloat (lean, <, 0.01);
	}
	{
		g_autoptr(LrgPathTracerWater) sea = lrg_path_tracer_water_new (0.0f);
		LrgWaterWave                  w = { { 1.0f, 0.0f }, 2.0f, 200.0f, 1.0f, 0.0f };
		gdouble                       steepest = 0.0;

		g_assert_true (lrg_path_tracer_water_add_wave (sea, &w, 0.0f));
		for (k = 0; k < 2000; k++)
		{
			gfloat h;
			gfloat n[3];

			lrg_path_tracer_water_evaluate (sea, 0.1f * (gfloat)k, 0.0f, &h, n);
			steepest = MAX (steepest, fabs ((gdouble)(n[0] / n[1])));
		}
		assert_near (steepest, 2.0 * 2.0 * G_PI / 200.0, 1e-3);
	}
	/* waves that pull sideways, against the surface of real time */
	{
		g_autoptr(LrgWaterSurface)    surface = lrg_water_surface_new ();
		g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (0.0f);
		LrgWaterWave                  w = { { 0.8f, 0.6f }, 0.1f, 2.0f, 1.3f, 0.9f };
		gdouble                       off = 0.0;
		gdouble                       lean = 0.0;

		lrg_water_surface_set_wave (surface, 1, &w);
		lrg_path_tracer_water_set_bounds (water, -1000.0f, -1000.0f, 1000.0f, 1000.0f);
		lrg_path_tracer_water_add_surface_waves (water, surface);
		g_object_set (water, "time", 1.7f, NULL);
		for (k = 0; k < 400; k++)
		{
			gfloat x = (gfloat)(k % 20) * 0.45f - 4.0f;
			gfloat z = (gfloat)(k / 20) * 0.45f - 4.0f;
			gfloat o[3];
			gfloat no[3];
			gfloat n[3];
			gfloat h;

			lrg_water_surface_evaluate (surface, x, z, 1.7f, o, no);
			lrg_path_tracer_water_evaluate (water, x + o[0], z + o[2], &h, n);
			off = MAX (off, fabs ((gdouble)(h - o[1])));
			lean = MAX (lean, fabs ((gdouble)(n[0] - no[0])) + fabs ((gdouble)(n[2] - no[2])));
		}
		g_test_message ("pulled waves: height off by %.5f, normal by %.4f", off, lean);
		g_assert_cmpfloat (off, <, 0.001);
		g_assert_cmpfloat (lean, <, 0.005);
	}
	/* and rays meet that surface where it is */
	{
		g_autoptr(LrgPathTracer)      pt = new_exact (32, 1);
		g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (0.0f);
		LrgWorld3DView                v;
		gdouble                       off = 0.0;

		lrg_path_tracer_water_set_bounds (water, -1000.0f, -1000.0f, 1000.0f, 1000.0f);
		lrg_path_tracer_water_add_random_waves (water, 30, 0.4f, 40.0f, 0.05f, 20.0f, 60.0f, 3);
		lrg_path_tracer_set_water (pt, water);
		lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
		/* no spread: the ray of a pixel goes through its middle */
		g_object_set (lrg_path_tracer_get_settings (pt), "filter-radius", 0.0f, NULL);
		lrg_world3d_view_init (&v, 32.0f, 32.0f);
		v.position[0] = v.position[2] = 0.0f;
		v.position[1] = 30.0f;
		v.target[0] = v.target[2] = 0.0f;
		v.target[1] = 0.0f;
		v.up[0] = v.up[1] = 0.0f;
		v.up[2] = -1.0f;
		v.orthographic = TRUE;
		v.ortho_height = 64.0f;
		lrg_path_tracer_set_view (pt, &v, NULL);
		render (pt);
		for (k = 0; k < 32 * 32; k++)
		{
			gfloat px[4];
			gfloat h;

			lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_DEPTH), k % 32, k / 32, px);
			lrg_path_tracer_water_evaluate (water, ((gfloat)(k % 32) + 0.5f) * 2.0f - 32.0f,
			                                ((gfloat)(k / 32) + 0.5f) * 2.0f - 32.0f, &h, NULL);
			off = MAX (off, fabs ((gdouble)(30.0f - px[0] - h)));
		}
		g_test_message ("30 waves: depth off by %.5f", off);
		g_assert_cmpfloat (off, <, 0.001);
	}
}

/* Still water over a floor, looked at from straight above under an even
 * sky: reflection, then the floor through the water twice. */
static void
test_water_look (void)
{
	g_autoptr(LrgPathTracer)      pt = new_exact (8, 1024);
	g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (0.0f);
	const gfloat                  half[3] = { 0.72974f, 1.0f, 1.0f };   /* 0.5 linear */
	const gfloat                  grey[3] = { 0.72974f, 0.72974f, 0.72974f };
	gdouble                       m[4];
	gdouble                       f = (1.333 - 1.0) / (1.333 + 1.0);

	f *= f;
	lrg_path_tracer_water_set_color (water, half, 1.0f, NULL);
	lrg_path_tracer_water_set_floor (water, 1.0f, grey);
	lrg_path_tracer_set_water (pt, water);
	lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
	g_object_set (lrg_path_tracer_get_settings (pt), "max-bounces", 1u, NULL);
	set_ortho (pt, 0.0f, 5.0f, 0.0f, 1.0f);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	g_test_message ("water: %.4f %.4f", m[0], m[1]);
	/* green is not absorbed: at most sky-bright, at least the mirror and
	 * half of what gets in; red loses half on the way up and more down */
	g_assert_cmpfloat (m[1], >, f + (1.0 - f) * 0.5 * 0.85);
	g_assert_cmpfloat (m[1], <, f + (1.0 - f) * 0.5 * 1.0 + 0.1);
	g_assert_cmpfloat (m[0], <, m[1] * 0.35);
	g_assert_cmpfloat (m[0], >, f + (m[1] - f) * 0.1);

	/* deep water without a floor shows its own colour */
	lrg_path_tracer_water_set_floor (water, 0.0f, NULL);
	lrg_path_tracer_water_set_color (water, half, 1.0f, grey);
	lrg_path_tracer_water_set_color (water, grey, 1.0f, grey);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	assert_near (m[0], f + (1.0 - f) * 0.5, 0.01);
}

/* ==========================================================================
 * Rendering
 * ========================================================================== */

/* A scene with a bit of everything. */
static LrgPathTracer *
new_mixed (guint threads,
           guint seed)
{
	LrgPathTracer                *pt = lrg_path_tracer_new ();
	g_autoptr(LrgMeshData)        sphere = new_sphere (0.5f, 24, 48);
	g_autoptr(LrgMeshData)        plane = new_plane (8.0f, 8.0f);
	g_autoptr(LrgMaterial)        floor_mat = lrg_material_new ();
	g_autoptr(LrgMaterial)        glass = lrg_material_new ();
	g_autoptr(LrgMaterial)        metal = lrg_material_new ();
	g_autoptr(LrgEnvironment)     env = lrg_environment_new ();
	g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (0.05f);
	LrgPathTracerSettings        *s = lrg_path_tracer_get_settings (pt);
	LrgWorld3DView                v;
	LrgLight3DDesc                d;
	gfloat                        a[16];
	gfloat                        b[16];
	const gfloat                  glow[3] = { 5.0f, 4.0f, 3.0f };
	guint                         mesh;

	lrg_path_tracer_settings_set_size (s, 96, 64);
	g_object_set (s, "samples", 8u, "threads", threads, "seed", seed, "tile-size", 16u, NULL);
	lrg_material_set_base_color (floor_mat, 0.7f, 0.6f, 0.5f, 1.0f);
	lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, plane), G_OBJECT (floor_mat), NULL, NULL);
	mesh = lrg_path_tracer_add_mesh (pt, sphere);
	lrg_material_set_transmission (glass, 1.0f);
	lrg_material_set_roughness (glass, 0.0f);
	translation (a, -0.7f, 0.55f, 0.0f);
	lrg_path_tracer_add_instance (pt, mesh, G_OBJECT (glass), a, NULL);
	lrg_material_set_metallic (metal, 1.0f);
	lrg_material_set_roughness (metal, 0.25f);
	translation (a, 0.6f, 0.5f, 0.0f);
	translation (b, 0.9f, 0.6f, 0.0f);
	lrg_path_tracer_add_instance (pt, mesh, G_OBJECT (metal), a, b);
	translation (a, 0.0f, 3.0f, 1.0f);
	lrg_path_tracer_add_area_light (pt, LRG_PATH_TRACER_AREA_RECTANGLE, a, 1.0f, 1.0f, glow);
	lrg_light3d_desc_init (&d);
	d.kind = LRG_LIGHT3D_DIRECTIONAL;
	d.color[0] = d.color[1] = d.color[2] = 1.0f;
	d.intensity = 0.8f;
	d.direction[0] = 0.5f;
	d.direction[1] = -0.8f;
	d.direction[2] = -0.4f;
	lrg_path_tracer_add_light (pt, &d, -1.0f);
	lrg_path_tracer_set_environment (pt, env);
	lrg_path_tracer_water_set_bounds (water, -4.0f, 0.5f, 4.0f, 4.0f);
	lrg_path_tracer_water_add_random_waves (water, 12, 0.3f, 2.0f, 0.02f, 0.0f, 60.0f, 3);
	lrg_path_tracer_set_water (pt, water);

	lrg_world3d_view_init (&v, 96.0f, 64.0f);
	v.position[0] = 0.0f;
	v.position[1] = 1.4f;
	v.position[2] = 4.0f;
	v.target[0] = v.target[2] = 0.0f;
	v.target[1] = 0.4f;
	v.fovy = 40.0f;
	lrg_path_tracer_set_view (pt, &v, NULL);
	lrg_path_tracer_set_lens (pt, 0.024f, 1.4f, 4.0f, 7, 10.0f);
	return pt;
}

static GBytes *
canvas_bytes (LrgPathTracer *pt)
{
	gsize         n = 0;
	const gfloat *d = lrg_hdr_canvas_get_data (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR), &n);

	return g_bytes_new (d, n * sizeof (gfloat));
}

static void
quit_loop (GObject      *source,
           GAsyncResult *result,
           gpointer      data)
{
	GAsyncResult **out = data;

	*out = g_object_ref (result);
}

static void
check_thread (LrgPathTracer *pt,
              gdouble        fraction,
              guint          samples,
              gpointer       thread)
{
	g_assert_true (g_thread_self () == thread);
}

static void
test_repeatable (void)
{
	g_autoptr(LrgPathTracer) one = new_mixed (1, 7);
	g_autoptr(LrgPathTracer) three = new_mixed (3, 7);
	g_autoptr(LrgPathTracer) eight = new_mixed (8, 7);
	g_autoptr(LrgPathTracer) other = new_mixed (3, 8);
	g_autoptr(GBytes)        a = NULL;
	g_autoptr(GBytes)        b = NULL;
	g_autoptr(GBytes)        c = NULL;
	g_autoptr(GBytes)        d = NULL;
	g_autoptr(GBytes)        e = NULL;
	g_autoptr(GAsyncResult)  result = NULL;
	g_autoptr(GError)        error = NULL;

	render (one);
	render (three);
	render (eight);
	render (other);
	save_shot (one, "mixed");
	a = canvas_bytes (one);
	b = canvas_bytes (three);
	c = canvas_bytes (eight);
	d = canvas_bytes (other);
	g_assert_true (g_bytes_equal (a, b));
	g_assert_true (g_bytes_equal (a, c));
	g_assert_false (g_bytes_equal (a, d));

	/* and again, on another thread; news still comes in this one */
	g_signal_connect (three, "progress", G_CALLBACK (check_thread), g_thread_self ());
	lrg_path_tracer_render_async (three, NULL, quit_loop, &result);
	g_assert_true (lrg_path_tracer_is_running (three));
	/* the running render has its own copy of the scene */
	lrg_path_tracer_clear (three);
	g_assert_false (lrg_path_tracer_render (three, NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_PENDING);
	g_clear_error (&error);
	while (result == NULL)
		g_main_context_iteration (NULL, TRUE);
	g_assert_true (lrg_path_tracer_render_finish (three, result, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_path_tracer_is_running (three));
	e = canvas_bytes (three);
	g_assert_true (g_bytes_equal (a, e));
	g_assert_cmpuint (lrg_path_tracer_get_samples (three), ==, 8);
}

typedef struct
{
	gdouble       last;
	guint         calls;
	guint         pictures;
	guint         stop_at;       /* samples after which to cancel, 0 = never */
	GCancellable *cancellable;
} Watch;

static void
on_progress (LrgPathTracer *pt,
             gdouble        fraction,
             guint          samples,
             Watch         *w)
{
	g_assert_cmpfloat (fraction, >=, w->last);
	g_assert_cmpfloat (fraction, <=, 1.0);
	w->last = fraction;
	w->calls++;
	if (samples > 0 && lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR) != NULL)
		w->pictures++;
	if (w->stop_at > 0 && samples >= w->stop_at)
		g_cancellable_cancel (w->cancellable);
}

static void
test_progress_and_limits (void)
{
	g_autoptr(LrgPathTracer) pt = new_mixed (4, 1);
	g_autoptr(GCancellable)  cancellable = g_cancellable_new ();
	g_autoptr(GError)        error = NULL;
	LrgPathTracerSettings   *s = lrg_path_tracer_get_settings (pt);
	Watch                    w = { 0.0, 0, 0, 0, NULL };
	gulong                   id;

	id = g_signal_connect (pt, "progress", G_CALLBACK (on_progress), &w);
	render (pt);
	g_assert_cmpfloat (w.last, ==, 1.0);
	g_assert_cmpuint (w.calls, >=, 2);
	g_assert_cmpuint (w.pictures, >=, 1);

	/* cancelled: what was drawn is kept */
	memset (&w, 0, sizeof w);
	w.stop_at = 2;
	w.cancellable = cancellable;
	g_object_set (s, "samples", 1000000u, NULL);
	g_assert_false (lrg_path_tracer_render (pt, cancellable, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_assert_nonnull (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR));
	g_assert_cmpuint (lrg_path_tracer_get_samples (pt), >=, 2);
	g_assert_cmpfloat (w.last, <, 1.0);
	g_assert_false (lrg_path_tracer_is_running (pt));
	g_signal_handler_disconnect (pt, id);

	/* stopped before anything was drawn: the last picture stays */
	{
		g_autoptr(LrgHdrCanvas) shown = g_object_ref (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR));
		guint                   had = lrg_path_tracer_get_samples (pt);

		g_clear_error (&error);
		g_assert_false (lrg_path_tracer_render (pt, cancellable, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
		g_assert_true (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR) == shown);
		g_assert_cmpuint (lrg_path_tracer_get_samples (pt), ==, had);
	}

	/* a time limit is not an error, and even a short one gives a picture */
	g_object_set (s, "time-limit", 0.3f, NULL);
	render (pt);
	g_assert_cmpuint (lrg_path_tracer_get_samples (pt), >=, 1);
	g_assert_cmpuint (lrg_path_tracer_get_samples (pt), <, 1000000);
	g_object_set (s, "time-limit", 0.0001f, NULL);
	render (pt);
	g_assert_cmpuint (lrg_path_tracer_get_samples (pt), >=, 1);
}

static gdouble
error_to (LrgPathTracer *pt,
          LrgPathTracer *reference)
{
	gsize         n = 0;
	const gfloat *a = lrg_hdr_canvas_get_data (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR), &n);
	const gfloat *b = lrg_hdr_canvas_get_data (lrg_path_tracer_get_canvas (reference, LRG_PATH_TRACER_OUTPUT_RAW),
	                                           NULL);
	gdouble       sum = 0.0;
	gsize         i;

	for (i = 0; i < n; i++)
	{
		gdouble d = (gdouble)MIN (a[i], 2.0f) - (gdouble)MIN (b[i], 2.0f);

		sum += d * d;
	}
	return sqrt (sum / (gdouble)n);
}

static void
test_denoise (void)
{
	g_autoptr(LrgPathTracer) reference = new_mixed (4, 99);
	g_autoptr(LrgPathTracer) noisy = new_mixed (4, 1);
	g_autoptr(LrgPathTracer) clean = new_mixed (4, 1);
	g_autoptr(LrgPathTracer) fine = new_mixed (4, 1);
	gdouble                  before;
	gdouble                  after;
	gdouble                  best;

	g_object_set (lrg_path_tracer_get_settings (reference), "samples", 1024u, NULL);
	g_object_set (lrg_path_tracer_get_settings (noisy), "samples", 16u, "denoise", FALSE, NULL);
	g_object_set (lrg_path_tracer_get_settings (clean), "samples", 16u, NULL);
	g_object_set (lrg_path_tracer_get_settings (fine), "samples", 16u, "denoiser", LRG_PATH_TRACER_DENOISER_FINE, NULL);
	if (memory_only (fine) && memory_only (clean))
		return;
	render (reference);
	render (noisy);
	render (clean);
	save_shot (reference, "reference");
	save_shot (noisy, "noisy");
	save_shot (clean, "denoised");
	render (fine);
	save_shot (fine, "denoised-fine");
	best = error_to (fine, reference);
	before = error_to (noisy, reference);
	after = error_to (clean, reference);
	g_test_message ("error %.4f before, %.4f after, %.4f with the fine one", before, after, best);
	g_assert_cmpfloat (after, <, before * 0.8);
	g_assert_cmpfloat (best, <, before * 0.8);
}

/* Far water with small waves, where every pixel shows many: the fast
 * denoiser smears it, the fine one is nearer to the truth than the noise. */
static LrgPathTracer *
new_sea (guint samples,
         guint seed)
{
	LrgPathTracer                *pt = lrg_path_tracer_new ();
	g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (0.0f);
	g_autoptr(LrgEnvironment)     env = lrg_environment_new ();
	const gfloat                  zenith[3] = { 0.1f, 0.25f, 0.6f };
	const gfloat                  horizon[3] = { 0.7f, 0.75f, 0.8f };
	const gfloat                  color[3] = { 0.6f, 0.85f, 0.85f };
	const gfloat                  deep[3] = { 0.05f, 0.2f, 0.25f };
	LrgWorld3DView                v;

	lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (pt), 120, 68);
	g_object_set (lrg_path_tracer_get_settings (pt), "samples", samples, "seed", seed, "threads", 4u, NULL);
	lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_GRADIENT);
	lrg_environment_set_gradient (env, zenith, horizon, deep);
	lrg_path_tracer_set_environment (pt, env);
	lrg_path_tracer_water_set_color (water, color, 3.0f, deep);
	lrg_path_tracer_water_add_random_waves (water, 40, 0.3f, 6.0f, 0.06f, 30.0f, 25.0f, 3);
	lrg_path_tracer_set_water (pt, water);
	lrg_world3d_view_init (&v, 160.0f, 90.0f);
	v.position[0] = v.target[0] = 0.0f;
	v.position[1] = 3.0f;
	v.position[2] = 10.0f;
	v.target[1] = 1.0f;
	v.target[2] = -20.0f;
	v.fovy = 40.0f;
	lrg_path_tracer_set_view (pt, &v, NULL);
	return pt;
}

static void
test_denoise_sea (void)
{
	g_autoptr(LrgPathTracer) reference = new_sea (512, 99);
	g_autoptr(LrgPathTracer) raw = new_sea (16, 1);
	g_autoptr(LrgPathTracer) fast = new_sea (16, 1);
	g_autoptr(LrgPathTracer) fine = new_sea (16, 1);
	gdouble                  e[3];

	g_object_set (lrg_path_tracer_get_settings (raw), "denoise", FALSE, NULL);
	g_object_set (lrg_path_tracer_get_settings (fine), "denoiser", LRG_PATH_TRACER_DENOISER_FINE, NULL);
	if (memory_only (fine))
		return;
	render (reference);
	render (raw);
	render (fast);
	render (fine);
	e[0] = error_to (raw, reference);
	e[1] = error_to (fast, reference);
	e[2] = error_to (fine, reference);
	g_test_message ("sea: noise %.5f, fast %.5f, fine %.5f", e[0], e[1], e[2]);
	g_assert_cmpfloat (e[2], <, e[0] * 0.8);
	g_assert_cmpfloat (e[2], <, e[1] * 0.8);
}

/* One pixel of light too bright for the squares of its samples: the fine
 * denoiser leaves the rest of the picture alone. */
static void
test_denoise_blinding (void)
{
	g_autoptr(LrgPathTracer) pt = lrg_path_tracer_new ();
	LrgWorld3DView           v;
	gfloat                   m[16];
	const gfloat             bright[3] = { 1e22f, 1e22f, 1e22f };
	gfloat                   px[4];
	guint                    x;

	lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (pt), 48, 48);
	g_object_set (lrg_path_tracer_get_settings (pt), "samples", 8u, "denoiser", LRG_PATH_TRACER_DENOISER_FINE, NULL);
	lrg_path_tracer_set_sky_color (pt, 0.5f, 0.5f, 0.5f);
	lrg_math3d_identity (m);
	m[12] = 0.3f;
	lrg_path_tracer_add_area_light (pt, LRG_PATH_TRACER_AREA_SPHERE, m, 0.1f, 0.1f, bright);
	lrg_world3d_view_init (&v, 100.0f, 100.0f);
	v.position[0] = v.position[1] = 0.0f;
	v.position[2] = 10.0f;
	v.orthographic = TRUE;
	v.ortho_height = 4.0f;
	lrg_path_tracer_set_view (pt, &v, NULL);
	render (pt);
	for (x = 0; x < 48; x++)
	{
		lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR), x, 24, px);
		g_assert_true (isfinite (px[0]));
		if (x < 8 || x > 44)
			g_assert_cmpfloat_with_epsilon (px[0], 0.5f, 1e-3f);
	}
}

/* ==========================================================================
 * Worlds
 * ========================================================================== */

static LrgEntity3D *
add_shape (LrgWorld3D               *world,
           LrgMeshRendererComponent *mr,
           gfloat                    x,
           gfloat                    y,
           gfloat                    z)
{
	LrgEntity3D *e = lrg_entity3d_new ();

	lrg_entity3d_set_position_xyz (e, x, y, z);
	lrg_entity3d_add_component (e, LRG_COMPONENT (mr));
	lrg_world3d_add_entity (world, e);
	/* the world and the entity hold their own references */
	g_object_unref (mr);
	g_object_unref (e);
	return e;
}

static void
test_world (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)  pt = new_exact (64, 16);
	g_autoptr(LrgEnvironment) env = lrg_environment_new ();
	g_autoptr(LrgCamera3D)    camera = lrg_camera3d_new ();
	g_autoptr(LrgMeshData)    made = new_box ();
	LrgMeshRendererComponent *ball = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE);
	LrgMeshRendererComponent *twin = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE);
	LrgMeshRendererComponent *box = lrg_mesh_renderer_component_new_mesh_data (made);
	LrgMeshRendererComponent *hidden = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	LrgLightComponent        *light = lrg_light_component_new_with_kind (LRG_LIGHT3D_DIRECTIONAL);
	LrgEntity3D              *lamp = lrg_entity3d_new ();
	LrgEntity3D              *moving;
	gfloat                    px[4];

	lrg_mesh_renderer_component_set_color (ball, 1.0f, 0.0f, 0.0f, 1.0f);
	lrg_mesh_renderer_component_set_color (twin, 0.0f, 1.0f, 0.0f, 1.0f);
	moving = add_shape (world, ball, -2.0f, 0.0f, 0.0f);
	add_shape (world, twin, 0.0f, 0.0f, 0.0f);
	lrg_entity3d_set_scale_xyz (add_shape (world, box, 2.0f, 0.0f, 0.0f), 0.5f, 0.5f, 0.5f);
	lrg_mesh_renderer_component_set_layer (hidden, 5);
	add_shape (world, hidden, 0.0f, 0.0f, 2.0f);
	lrg_entity3d_add_component (lamp, LRG_COMPONENT (light));
	lrg_world3d_add_entity (world, lamp);
	g_object_unref (light);
	g_object_unref (lamp);
	lrg_world3d_set_environment (world, env);
	lrg_camera3d_set_position_xyz (camera, 0.0f, 0.0f, 10.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.0f, 0.0f);
	lrg_camera3d_set_fovy (camera, 6.0f);
	lrg_camera3d_set_projection (camera, LRG_PROJECTION_ORTHOGRAPHIC);
	lrg_camera_set_cull_mask (LRG_CAMERA (camera), LRG_RENDER_LAYERS_MASK_ALL & ~LRG_RENDER_LAYERS_BIT (5));
	lrg_path_tracer_set_camera (pt, camera, NULL);

	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 4);
	/* the two balls share a mesh */
	g_assert_cmpuint (lrg_path_tracer_get_n_meshes (pt), ==, 3);
	g_assert_cmpuint (lrg_path_tracer_get_n_lights (pt), ==, 1);
	render (pt);
	save_shot (pt, "world");
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO), 10, 32, px);
	g_assert_cmpfloat (px[0], >, 0.9f);
	g_assert_cmpfloat (px[1], <, 0.2f);
	/* not the box on layer 5 in front of it */
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO), 32, 32, px);
	g_assert_cmpfloat (px[1], >, 0.9f);
	g_assert_cmpfloat (px[0], <, 0.2f);
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_NORMAL), 53, 32, px);
	assert_near (px[2], 1.0, 0.01);

	/* the ball rises during the frame */
	lrg_entity3d_set_position_xyz (moving, -2.0f, 2.0f, 0.0f);
	g_assert_cmpuint (lrg_path_tracer_set_world_end (pt, world), ==, 1);
	lrg_path_tracer_set_shutter (pt, 0.0f, 1.0f);
	g_object_set (lrg_path_tracer_get_settings (pt), "transparent-background", TRUE, "samples", 256u, NULL);
	render (pt);
	/* half way up it is there for half of the time (1 of 2 units) */
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW), 10, 21, px);
	assert_near (px[3], 0.5, 0.04);
}

/* A glTF file without a window: two materials, a texture inside the file,
 * the component's colour as a tint, material overrides. */
static void
test_world_gltf (void)
{
	g_autofree gchar   *dir = g_dir_make_tmp ("lrg-path-tracer-XXXXXX", NULL);
	g_autofree gchar   *file = g_build_filename (dir, "two.glb", NULL);
	g_autofree gchar   *json = NULL;
	g_autofree gchar   *b64 = NULL;
	g_autofree guint8  *png = NULL;
	g_autoptr(GBytes)   glb = NULL;
	g_autoptr(GrlImage) green = NULL;
	const gfloat        bin[20] = {
		-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0,
		0, 1, 1, 1, 1, 0, 0, 0
	};
	const guint16       idx[6] = { 0, 1, 2, 0, 2, 3 };
	guint8              data[92];
	guint8              px8[4] = { 0, 255, 0, 255 };
	gsize               png_size = 0;
	guint               pass;

	memcpy (data, bin, 80);
	memcpy (data + 80, idx, 12);
	green = grl_image_new_from_pixels (1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px8);
	png = grl_image_export_to_memory (green, ".png", &png_size);
	g_assert_nonnull (png);
	b64 = g_base64_encode (png, png_size);
	json = g_strdup_printf (
		"{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,1]}],"
		"\"buffers\":[{\"byteLength\":92}],"
		"\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":80},"
		"{\"buffer\":0,\"byteOffset\":80,\"byteLength\":12}],"
		"\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\","
		"\"min\":[-1,-1,0],\"max\":[1,1,0]},"
		"{\"bufferView\":0,\"byteOffset\":48,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},"
		"{\"bufferView\":1,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
		"\"images\":[{\"uri\":\"data:image/png;base64,%s\"}],\"textures\":[{\"source\":0}],"
		"\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,0,0,1],\"metallicFactor\":0}},"
		"{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0},\"metallicFactor\":0}}],"
		"\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":1},\"indices\":2,\"material\":0}]},"
		"{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":1},\"indices\":2,\"material\":1}]}],"
		"\"nodes\":[{\"mesh\":0,\"translation\":[-1.5,0,0]},{\"mesh\":1,\"translation\":[1.5,0,0]}]}", b64);
	glb = test_glb_build (json, data, sizeof data);
	test_glb_write_bytes (file, g_bytes_get_data (glb, NULL), g_bytes_get_size (glb));

	for (pass = 0; pass < 3; pass++)
	{
		g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
		g_autoptr(LrgPathTracer)  pt = new_exact (40, 4);
		g_autoptr(LrgMaterial)    blue = lrg_material_new ();
		LrgMeshRendererComponent *mr = lrg_mesh_renderer_component_new_mesh (file);
		LrgHdrCanvas             *c;
		gfloat                    left[4];
		gfloat                    right[4];

		lrg_material_set_base_color (blue, 0.0f, 0.0f, 1.0f, 1.0f);
		if (pass == 1)
			lrg_mesh_renderer_component_set_submesh_material (mr, 1, blue);
		else if (pass == 2)
			lrg_mesh_renderer_component_set_material (mr, G_OBJECT (blue));
		else
			lrg_mesh_renderer_component_set_color (mr, 0.5f, 1.0f, 1.0f, 1.0f);
		add_shape (world, mr, 0.0f, 0.0f, 0.0f);
		g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
		g_assert_cmpuint (lrg_path_tracer_get_n_triangles (pt), ==, 4);
		set_ortho (pt, 0.0f, 0.0f, 5.0f, 6.0f);
		render (pt);
		c = lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO);
		lrg_hdr_canvas_get_pixel (c, 10, 20, left);
		lrg_hdr_canvas_get_pixel (c, 30, 20, right);
		if (pass == 2)
		{
			g_assert_cmpfloat (left[2], >, 0.9f);
			g_assert_cmpfloat (left[0], <, 0.1f);
		}
		else
		{
			/* and up to 4 % of white from the specular layer */
			assert_near (left[0], pass == 0 ? lin (0.5f) + 0.02f : 1.0f, 0.02);
			g_assert_cmpfloat (left[2], <, 0.1f);
		}
		g_assert_cmpfloat (right[pass == 0 ? 1 : 2], >, 0.9f);
		g_assert_cmpfloat (right[pass == 0 ? 2 : 1], <, 0.1f);
	}
	g_remove (file);
	g_rmdir (dir);
}

/* The water of a world becomes the tracer's, at its place and height. */
static void
test_world_water (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_exact (16, 64);
	g_autoptr(LrgWaterBody)  body = lrg_water_body_new (LRG_WATER_BODY_PLANE);
	LrgWaterComponent       *wc = lrg_water_component_new ();
	LrgEntity3D             *e = lrg_entity3d_new ();
	gfloat                   px[4];

	lrg_water_body_set_size (body, 2.0f, 2.0f);
	lrg_water_body_set_level (body, 0.5f);
	lrg_water_body_set_wave_scale (body, 0.0f);
	lrg_water_component_set_body (wc, body);
	lrg_entity3d_add_component (e, LRG_COMPONENT (wc));
	lrg_entity3d_set_position_xyz (e, 1.0f, 2.0f, 0.0f);
	lrg_world3d_add_entity (world, e);
	g_object_unref (wc);
	g_object_unref (e);
	lrg_path_tracer_add_world (pt, world);
	lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
	g_object_set (lrg_path_tracer_get_settings (pt), "transparent-background", TRUE, NULL);
	set_ortho (pt, 0.0f, 9.0f, 0.0f, 4.0f);
	render (pt);
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_DEPTH), 12, 8, px);
	assert_near (px[0], 9.0 - 2.5, 0.01);
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_DEPTH), 3, 8, px);
	assert_near (px[0], 0.0, 1e-6);
}

/* A white floor (albedo 0.5) below an even sky shows half of it, whatever
 * the number of bounces: nothing may be lost where paths are cut. */
static void
test_last_bounce (void)
{
	guint i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_floor (256, 0.5f);
		gdouble                  m[4];

		g_object_set (lrg_path_tracer_get_settings (pt), "max-bounces", i, NULL);
		lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
		if (memory_only (pt))
			return;
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		g_test_message ("%u bounces: %.4f", i, m[0]);
		/* ior 1 still reflects a little at grazing angles */
		assert_near (m[0], 0.5, 0.03);
	}
}

/* Glowing surfaces: hidden from bounced rays they still light the scene in
 * full; where alpha cuts holes no light comes out; a blended one gives its
 * share. */
static void
test_emitters (void)
{
	const gfloat L[3] = { 4.0f, 4.0f, 4.0f };
	gdouble      full = 0.5 * 4.0 / 5.0;
	gdouble      m[4];
	guint        i;

	{
		g_autoptr(LrgPathTracer) pt = new_floor (256, 0.01f);
		gfloat                   at[16];
		guint                    id;

		translation (at, 0.0f, 2.0f, 0.0f);
		id = lrg_path_tracer_add_area_light (pt, LRG_PATH_TRACER_AREA_DISK, at, 2.0f, 2.0f, L);
		lrg_path_tracer_set_instance_visibility (pt, id, LRG_PATH_TRACER_VISIBLE_SHADOW);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		g_test_message ("hidden light: %.4f, exact %.4f", m[0], full);
		assert_near (m[0], full, full * 0.02);
	}
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_floor (1024, 0.01f);
		g_autoptr(LrgMeshData)   sheet = new_plane (2.0f, 2.0f);
		g_autoptr(LrgMaterial)   glow = lrg_material_new ();
		gfloat                   at[16];
		gdouble                  expect;
		guint                    id;

		/* a 2 x 2 square at height 2: the form factor of its middle */
		expect = 4.0 / (gdouble)PI_F * atan (1.0 / sqrt (5.0)) / sqrt (5.0);
		expect *= 0.5 * (gdouble)lin (0.8f);
		lrg_material_set_base_color (glow, 0.0f, 0.0f, 0.0f, 0.25f);
		lrg_material_set_emission_color (glow, 0.8f, 0.8f, 0.8f);
		lrg_material_set_emission_strength (glow, 1.0f);
		lrg_material_set_double_sided (glow, TRUE);
		lrg_material_set_blend_mode (glow, i == 0 ? LRG_MATERIAL_BLEND_OPAQUE
		                             : i == 1 ? LRG_MATERIAL_BLEND_ALPHA : LRG_MATERIAL_BLEND_CUTOUT);
		translation (at, 0.0f, 2.0f, 0.0f);
		id = lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, sheet), G_OBJECT (glow), at, NULL);
		lrg_path_tracer_set_instance_visibility (pt, id, LRG_PATH_TRACER_VISIBLE_INDIRECT
		                                         | LRG_PATH_TRACER_VISIBLE_SHADOW);
		if (memory_only (pt))
			return;
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		expect *= i == 0 ? 1.0 : i == 1 ? 0.25 : 0.0;
		g_test_message ("glowing sheet %u: %.4f, exact %.4f", i, m[0], expect);
		assert_near (m[0], expect, 0.004);
	}
}

/* Feathers and leaves are often modelled with a face for each side in the
 * same place.  Passing through the one that is culled must not lose the
 * other. */
static void
test_double_faces (void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgPathTracer) pt = new_floor (4, 1.0f);
		g_autoptr(LrgMeshData)   sheet = new_plane (20.0f, 20.0f);
		g_autoptr(LrgMaterial)   red = lrg_material_new ();
		LrgLight3DDesc           d;
		gfloat                   at[16];
		gdouble                  m[4];
		guint                    id;

		/* the other side, first or last in the mesh */
		if (i == 0)
			lrg_mesh_data_add_quad (sheet, 0, 1, 2, 3);
		else
		{
			g_autoptr(LrgMeshData) back = new_plane (20.0f, 20.0f);

			lrg_mesh_data_flip (back);
			lrg_mesh_data_append (back, sheet, NULL);
			lrg_mesh_data_free (sheet);
			sheet = g_steal_pointer (&back);
		}
		lrg_material_set_shading_model (red, LRG_SHADING_MODEL_UNLIT);
		lrg_material_set_base_color (red, 1.0f, 0.0f, 0.0f, 1.0f);
		g_object_set (lrg_path_tracer_get_settings (pt), "backface-culling", TRUE, NULL);
		translation (at, 0.0f, 1.0f, 0.0f);
		id = lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, sheet), G_OBJECT (red), at, NULL);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		assert_near (m[0], 1.0, 1e-4);

		/* and its shadow */
		lrg_path_tracer_set_instance_visibility (pt, id, LRG_PATH_TRACER_VISIBLE_SHADOW);
		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_DIRECTIONAL;
		d.color[0] = d.color[1] = d.color[2] = 1.0f;
		d.intensity = 1.0f;
		d.direction[0] = d.direction[2] = 0.0f;
		d.direction[1] = -1.0f;
		lrg_path_tracer_add_light (pt, &d, 0.0f);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		assert_near (m[1], 0.0, 1e-4);
	}
}

/* Stained glass: the picture on a pane tints the light behind it. */
static void
test_stained_glass (void)
{
	g_autoptr(LrgPathTracer) pt = new_floor (16, 0.2f);
	g_autoptr(LrgMeshData)   pane = new_plane (20.0f, 20.0f);
	g_autoptr(LrgMaterial)   mat = lrg_material_new ();
	g_autoptr(GrlImage)      image = NULL;
	guint8                   green[4] = { 0, 255, 0, 255 };
	LrgLight3DDesc           d;
	gfloat                   at[16];
	gdouble                  m[4];
	gdouble                  open;
	guint                    id;

	image = grl_image_new_from_pixels (1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, green);
	lrg_material_set_transmission (mat, 1.0f);
	lrg_material_set_roughness (mat, 0.0f);
	lrg_material_set_thin_walled (mat, TRUE);
	lrg_path_tracer_set_material_image (pt, mat, LRG_MATERIAL_SLOT_ALBEDO, image);
	translation (at, 0.0f, 2.0f, 0.0f);
	id = lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, pane), G_OBJECT (mat), at, NULL);
	lrg_path_tracer_set_instance_visibility (pt, id, LRG_PATH_TRACER_VISIBLE_SHADOW);
	/* brighter than white is no light source */
	lrg_path_tracer_set_instance_color (pt, id, 4.0f, 4.0f, 4.0f);
	lrg_light3d_desc_init (&d);
	d.kind = LRG_LIGHT3D_DIRECTIONAL;
	d.color[0] = d.color[1] = d.color[2] = 1.0f;
	d.intensity = 1.0f;
	d.direction[0] = d.direction[2] = 0.0f;
	d.direction[1] = -1.0f;
	lrg_path_tracer_add_light (pt, &d, 0.0f);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	assert_near (m[0], 0.0, 1e-4);
	open = m[1];
	lrg_path_tracer_set_instance_visibility (pt, id, LRG_PATH_TRACER_VISIBLE_NONE);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	assert_near (m[1], 0.5, 0.01);
	/* two faces reflect 4 % each, over and over */
	assert_near (open / m[1], 1.0 - 0.08 / 1.04, 0.001);
}

/* A half blended clear sheet: rays find the light through its holes on
 * their own, so that part must not be counted twice. */
static void
test_blended_glass (void)
{
	g_autoptr(LrgPathTracer) pt = new_floor (1024, 0.01f);
	g_autoptr(LrgMeshData)   pane = new_plane (50.0f, 50.0f);
	g_autoptr(LrgMaterial)   mat = lrg_material_new ();
	gfloat                   at[16];
	gdouble                  open[4];
	gdouble                  m[4];
	guint                    id;

	lrg_material_set_base_color (mat, 1.0f, 1.0f, 1.0f, 0.5f);
	lrg_material_set_blend_mode (mat, LRG_MATERIAL_BLEND_ALPHA);
	lrg_material_set_transmission (mat, 1.0f);
	lrg_material_set_roughness (mat, 0.0f);
	lrg_material_set_ior (mat, 1.0f);      /* nothing is reflected */
	lrg_material_set_thin_walled (mat, TRUE);
	translation (at, 0.0f, 1.0f, 0.0f);
	id = lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, pane), G_OBJECT (mat), at, NULL);
	lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
	if (memory_only (pt))
		return;
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	lrg_path_tracer_set_instance_visibility (pt, id, LRG_PATH_TRACER_VISIBLE_NONE);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, open);
	g_test_message ("through the sheet %.4f, without it %.4f", m[0], open[0]);
	assert_near (m[0], open[0], 0.01);
}

/* A lamp inside a ball of coloured glass is as dim as the way out. */
static void
test_lamp_in_glass (void)
{
	g_autoptr(LrgPathTracer) pt = new_floor (64, 0.01f);
	g_autoptr(LrgMeshData)   ball = new_sphere (1.0f, 64, 128);
	g_autoptr(LrgMaterial)   mat = lrg_material_new ();
	LrgLight3DDesc           d;
	gfloat                   at[16];
	gdouble                  with[4];
	gdouble                  m[4];

	lrg_material_set_transmission (mat, 1.0f);
	lrg_material_set_roughness (mat, 0.0f);
	lrg_material_set_ior (mat, 1.0f);
	translation (at, 0.0f, 3.0f, 0.0f);
	lrg_path_tracer_set_instance_visibility (pt, lrg_path_tracer_add_instance (pt,
		lrg_path_tracer_add_mesh (pt, ball), G_OBJECT (mat), at, NULL), LRG_PATH_TRACER_VISIBLE_SHADOW);
	lrg_light3d_desc_init (&d);
	d.kind = LRG_LIGHT3D_POINT;
	d.color[0] = d.color[1] = d.color[2] = 1.0f;
	d.intensity = 1.0f;
	d.position[0] = d.position[2] = 0.0f;
	d.position[1] = 3.0f;
	lrg_path_tracer_add_light (pt, &d, 0.0f);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	g_assert_cmpfloat (m[0], >, 0.01);
	/* half is left after the radius of the ball */
	lrg_material_set_attenuation_color (mat, 0.72974f, 0.72974f, 0.72974f);
	lrg_material_set_attenuation_distance (mat, 1.0f);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, with);
	assert_near (with[0] / m[0], 0.5, 0.005);
}

/* Numbers that are not finite are refused or harmless, never a crash or a
 * black picture. */
static void
test_not_finite (void)
{
	g_autoptr(LrgPathTracer)      pt = new_floor (4, 1.0f);
	g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (-1.0f);
	LrgLight3DDesc                d;
	const gfloat                  hot[3] = { INFINITY, 1.0f, 1.0f };
	const gfloat                  nan3[3] = { NAN, NAN, NAN };
	gdouble                       m[4];

	lrg_light3d_desc_init (&d);
	d.kind = LRG_LIGHT3D_POINT;
	d.intensity = 1.0f;
	d.position[0] = NAN;
	g_assert_false (lrg_path_tracer_add_light (pt, &d, 0.0f));
	d.position[0] = 0.0f;
	g_assert_false (lrg_path_tracer_add_light (pt, &d, NAN));
	d.kind = LRG_LIGHT3D_DIRECTIONAL;
	d.color[0] = d.color[1] = d.color[2] = 1.0f;
	d.direction[0] = d.direction[2] = 0.0f;
	d.direction[1] = -1.0f;
	g_assert_true (lrg_path_tracer_add_light (pt, &d, 0.0f));
	g_assert_cmpuint (lrg_path_tracer_add_area_light (pt, LRG_PATH_TRACER_AREA_DISK, NULL, 1.0f, 1.0f, hot),
	                  ==, LRG_PATH_TRACER_INVALID_ID);
	lrg_path_tracer_set_sky_color (pt, NAN, INFINITY, 0.0f);

	lrg_path_tracer_water_add_ripple (water, NAN, 0.0f, 0.1f, 0.1f, 1.0f, 1.0f);
	lrg_path_tracer_water_add_ripple (water, 0.0f, 0.0f, 0.1f, INFINITY, 1.0f, 1.0f);
	lrg_path_tracer_water_set_color (water, nan3, NAN, nan3);
	lrg_path_tracer_water_set_floor (water, NAN, nan3);
	lrg_path_tracer_set_water (pt, water);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	assert_near (m[0], 0.5, 0.01);
	assert_near (m[1], 0.5, 0.01);

	/* a camera with no direction */
	{
		LrgWorld3DView v;

		lrg_world3d_view_init (&v, 1.0f, 1.0f);
		memcpy (v.target, v.position, sizeof v.target);
		lrg_path_tracer_set_view (pt, &v, NULL);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	}
	if (g_test_undefined ())
	{
		LrgWorld3DView v;

		lrg_world3d_view_init (&v, 1.0f, 1.0f);
		v.position[1] = NAN;
		g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*finite*");
		lrg_path_tracer_set_view (pt, &v, NULL);
		g_test_assert_expected_messages ();
	}
}

/* A pool: the sun comes in through its open side as well, and a camera
 * just under the waves is under water. */
static void
test_water_pool (void)
{
	const gfloat half[3] = { 0.72974f, 0.72974f, 0.72974f };   /* 0.5 linear */
	const gfloat black[3] = { 0.0f, 0.0f, 0.0f };
	gdouble      m[4];
	guint        i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgPathTracer)      pt = new_floor (64, 0.01f);
		g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (1.0f);
		LrgLight3DDesc                d;

		/* the ground is seen 0.5 from the side, the sun is low: 1 up for 4
		 * along, so its light has crossed the side 0.125 above the ground */
		lrg_path_tracer_water_set_bounds (water, -5.0f, -5.0f, 0.5f, 5.0f);
		lrg_path_tracer_water_set_color (water, half, 1.0f, black);
		lrg_path_tracer_set_water (pt, water);
		if (i == 1)
			lrg_path_tracer_water_set_floor (water, 0.5f, half);
		lrg_light3d_desc_init (&d);
		d.kind = LRG_LIGHT3D_DIRECTIONAL;
		d.color[0] = d.color[1] = d.color[2] = 1.0f;
		d.intensity = 1.0f;
		d.direction[0] = -4.0f;
		d.direction[1] = -1.0f;
		d.direction[2] = 0.0f;
		lrg_path_tracer_add_light (pt, &d, 0.0f);
		g_object_set (lrg_path_tracer_get_settings (pt), "samples", 4096u, NULL);
		set_ortho (pt, 0.0f, 9.0f, 0.0f, 0.01f);
		if (memory_only (pt))
			return;
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		{
			gdouble s = sqrt (17.0);
			gdouble f = (0.333 / 2.333) * (0.333 / 2.333);
			gdouble depth = i == 0 ? 1.0 : 0.5;
			/* through 0.5 of water to the side, and up to the surface */
			gdouble expect = (1.0 - f) * 0.5 / s * pow (0.5, 0.5 * s / 4.0) * pow (0.5, depth);

			g_test_message ("pool %u: %.5f, exact %.5f", i, m[0], expect);
			assert_near (m[0], expect, expect * 0.05);
		}
	}

	/* waves of 0.2: at -0.05 the camera is below the surface here */
	{
		g_autoptr(LrgPathTracer)      pt = new_exact (8, 4);
		g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (0.0f);
		LrgWaterWave                  w = { { 1.0f, 0.0f }, 0.2f, 8.0f, 0.0f, 0.0f };
		LrgWorld3DView                v;

		g_assert_true (lrg_path_tracer_water_add_wave (water, &w, 0.0f));
		lrg_path_tracer_water_set_color (water, half, 0.01f, black);
		lrg_path_tracer_set_water (pt, water);
		lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
		lrg_world3d_view_init (&v, 1.0f, 1.0f);
		v.position[0] = 2.0f;
		v.position[1] = -0.05f;
		v.position[2] = 0.0f;
		v.target[0] = 2.0f;
		v.target[1] = -1.0f;
		v.target[2] = 0.0f;
		v.up[0] = v.up[1] = 0.0f;
		v.up[2] = -1.0f;
		lrg_path_tracer_set_view (pt, &v, NULL);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		/* down into black water, not into the sky */
		assert_near (m[0], 0.0, 1e-3);
	}
}

/* Water seen from beside it: the way through an open side counts, and so
 * does the depth of what stands behind. */
static void
test_water_side (void)
{
	const gfloat half[3] = { 0.72974f, 0.72974f, 0.72974f };   /* 0.5 linear */
	const gfloat black[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgPathTracer)      pt = new_exact (8, 4);
	g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (1.0f);
	gdouble                       m[4];

	lrg_path_tracer_water_set_bounds (water, -1.0f, -1.0f, 1.0f, 1.0f);
	lrg_path_tracer_water_set_color (water, half, 1.0f, black);
	lrg_path_tracer_set_water (pt, water);
	lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
	set_ortho (pt, 0.0f, 0.0f, 9.0f, 0.1f);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	assert_near (m[0], 0.25, 1e-3);      /* two units of it */

	{
		g_autoptr(LrgMeshData) wall = new_plane (4.0f, 4.0f);
		g_autoptr(LrgMaterial) mat = lrg_material_new ();
		gfloat                 at[16] = { 1, 0, 0, 0,  0, 0, 1, 0,  0, -1, 0, 0,  0, 0, -3, 1 };

		/* white whatever the light, standing at z = -3 */
		lrg_material_set_shading_model (mat, LRG_SHADING_MODEL_UNLIT);
		lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, wall), G_OBJECT (mat), at, NULL);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
		assert_near (m[0], 0.25, 1e-3);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, m);
		assert_near (m[0], 12.0, 1e-3);
	}
}

/* Components that show equal meshes made in code share one. */
static void
test_world_shares_meshes (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_exact (32, 4);
	g_autoptr(LrgMeshData)   box = new_box ();
	g_autoptr(LrgMeshData)   plane = new_plane (1.0f, 1.0f);
	gfloat                   px[4];
	guint                    i;

	for (i = 0; i < 6; i++)
	{
		LrgMeshRendererComponent *mr = lrg_mesh_renderer_component_new_mesh_data (i == 5 ? plane : box);

		lrg_mesh_renderer_component_set_color (mr, i == 0 ? 1.0f : 0.0f, i == 0 ? 0.0f : 1.0f, 0.0f, 1.0f);
		add_shape (world, mr, -4.0f + 3.0f * (gfloat)i, 0.0f, 0.0f);
	}
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 6);
	g_assert_cmpuint (lrg_path_tracer_get_n_meshes (pt), ==, 2);
	set_ortho (pt, 0.0f, 0.0f, 9.0f, 12.0f);
	render (pt);
	/* each in its own colour */
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO), 5, 16, px);
	g_assert_cmpfloat (px[0], >, px[1] + 0.5f);
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO), 13, 16, px);
	g_assert_cmpfloat (px[1], >, px[0] + 0.5f);
}

static gboolean
gpu_init (void)
{
	/* never open a window on a developer's session: only on the isolated
	 * display of build-aux/xrun.sh, which has no Wayland one */
	if (g_getenv ("DISPLAY") == NULL || g_getenv ("WAYLAND_DISPLAY") != NULL)
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "test-path-tracer");
	return IsWindowReady ();
}

static void
test_gpu_textures (void)
{
	g_autoptr(LrgWorld3D)     world = NULL;
	g_autoptr(LrgPathTracer)  pt = NULL;
	g_autoptr(LrgMaterial)    mat = NULL;
	g_autoptr(GrlImage)       image = NULL;
	g_autoptr(GrlTexture)     texture = NULL;
	g_autoptr(LrgMeshData)    plane = NULL;
	g_autoptr(GrlModel)       model = NULL;
	g_autoptr(GError)         error = NULL;
	LrgMeshRendererComponent *mr;
	Texture2D                 made;
	guint8                    blue[16] = { 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255 };
	gdouble                   m[4];

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated display of build-aux/xrun.sh");
		return;
	}
	image = grl_image_new_from_pixels (2, 2, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, blue);
	texture = grl_texture_new_from_image (image);
	g_assert_nonnull (texture);
	plane = new_plane (4.0f, 4.0f);

	/* a texture set at run time has no file */
	pt = new_exact (8, 1);
	mat = lrg_material_new ();
	lrg_material_set_shading_model (mat, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_texture (mat, LRG_MATERIAL_SLOT_ALBEDO, texture);
	lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, plane), G_OBJECT (mat), NULL, NULL);
	set_ortho (pt, 0.0f, 5.0f, 0.0f, 1.0f);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_RAW, m);
	assert_near (m[0], 0.0, 1e-3);
	assert_near (m[2], 1.0, 1e-3);

	/* nor has a model made in code */
	lrg_path_tracer_clear (pt);
	model = lrg_mesh_data_to_model (plane, &error);
	g_assert_no_error (error);
	{
		Model *raw = (Model *)grl_model_get_handle (model);
		Image  own = GenImageColor (2, 2, (Color){ 0, 0, 255, 255 });

		made = LoadTextureFromImage (own);
		UnloadImage (own);
		raw->materials[raw->meshMaterial[0]].maps[MATERIAL_MAP_ALBEDO].texture = made;
	}
	world = lrg_world3d_new ();
	mr = lrg_mesh_renderer_component_new ();
	lrg_mesh_renderer_component_set_model (mr, model);
	add_shape (world, mr, 0.0f, 0.0f, 0.0f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	render (pt);
	mean_of (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, m);
	g_assert_cmpfloat (m[0], <, 0.1);
	g_assert_cmpfloat (m[2], >, 0.9);
	{
		/* the texture is ours to unload */
		Model *raw = (Model *)grl_model_get_handle (model);

		memset (&raw->materials[raw->meshMaterial[0]].maps[MATERIAL_MAP_ALBEDO].texture, 0, sizeof (Texture2D));
		UnloadTexture (made);
	}
}

static void
test_material_params (void)
{
	g_autoptr(LrgMaterial) m = lrg_material_new ();
	g_autoptr(LrgMaterial) child = NULL;
	g_autoptr(LrgMaterial) back = NULL;
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *plain = lrg_material_save_to_data (m, NULL);
	g_autofree gchar      *text = NULL;
	gfloat                 c[3];
	gfloat                 f = 0.0f;

	/* files of materials without them stay as they were */
	g_assert_null (strstr (plain, "translucency"));
	g_assert_null (strstr (plain, "ior"));
	g_assert_cmpfloat (lrg_material_get_translucency (m), ==, 0.0f);
	g_assert_cmpfloat (lrg_material_get_transmission (m), ==, 0.0f);
	assert_near (lrg_material_get_ior (m), 1.5, 1e-6);
	lrg_material_get_translucency_color (m, c);
	g_assert_cmpfloat (c[1], ==, 1.0f);

	lrg_material_set_translucency (m, 0.4f);
	g_object_set (m, "translucency-color-g", 0.5f, "clearcoat", 2.0f / 2.0f, NULL);
	lrg_material_set_transmission (m, 7.0f);
	lrg_material_set_ior (m, 0.2f);
	lrg_material_set_thin_walled (m, TRUE);
	lrg_material_set_attenuation_color (m, 0.1f, 0.2f, 0.3f);
	lrg_material_set_attenuation_distance (m, 12.0f);
	lrg_material_set_clearcoat_roughness (m, 0.2f);
	lrg_material_set_sheen (m, 0.6f);
	lrg_material_set_sheen_color (m, 0.9f, 0.8f, 0.7f);
	lrg_material_set_sheen_roughness (m, 0.3f);
	g_assert_cmpfloat (lrg_material_get_transmission (m), ==, 1.0f);
	g_assert_cmpfloat (lrg_material_get_ior (m), ==, 1.0f);

	child = lrg_material_new_instance (m);
	g_assert_cmpfloat (lrg_material_get_translucency (child), ==, 0.4f);
	g_assert_false (lrg_material_is_overridden (child, "translucency"));

	text = lrg_material_save_to_data (m, NULL);
	back = lrg_material_new_from_data (text, -1, NULL, NULL, &error);
	g_assert_no_error (error);
	assert_near (lrg_material_get_translucency (back), 0.4, 1e-6);
	lrg_material_get_translucency_color (back, c);
	assert_near (c[0], 1.0, 1e-6);
	assert_near (c[1], 0.5, 1e-6);
	g_assert_true (lrg_material_get_thin_walled (back));
	lrg_material_get_attenuation_color (back, c);
	assert_near (c[2], 0.3, 1e-6);
	assert_near (lrg_material_get_attenuation_distance (back), 12.0, 1e-6);
	assert_near (lrg_material_get_clearcoat (back), 1.0, 1e-6);
	assert_near (lrg_material_get_clearcoat_roughness (back), 0.2, 1e-6);
	assert_near (lrg_material_get_sheen (back), 0.6, 1e-6);
	lrg_material_get_sheen_color (back, c);
	assert_near (c[1], 0.8, 1e-6);
	assert_near (lrg_material_get_sheen_roughness (back), 0.3, 1e-6);
	g_object_get (back, "sheen-color-b", &f, NULL);
	assert_near (f, 0.7, 1e-6);
}

/* A room full of even smoke, looked through.  Black smoke leaves exp (-s L) of
 * an even sky (Beer and Lambert), white smoke all of it: what it takes out of
 * a way comes from others. */
static void
test_smoke (void)
{
	const gfloat              min[3] = { -2.0f, -2.0f, -2.0f };
	const gfloat              size[3] = { 4.0f, 4.0f, 4.0f };
	const gfloat              center[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirFlow)     flow = NULL;
	g_autoptr(LrgAirSmoke)    smoke = NULL;
	g_autoptr(LrgAirSnapshot) snap = NULL;
	LrgAirSample              air;
	guint                     i;
	guint                     k;

	/* six panes round 2 x 2 x 2 m, which the picture does not know of */
	for (i = 0; i < 6; i++)
	{
		gfloat half[3] = { 1.25f, 1.25f, 1.25f };
		gfloat m[16];

		lrg_math3d_identity (m);
		half[i / 2u] = 0.125f;
		m[12u + i / 2u] = i & 1u ? 1.125f : -1.125f;
		lrg_air_grid_add_box (grid, half, m, 1);
	}
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	flow = lrg_air_flow_new (grid);
	/* 1e-4 kg/m3 of 8700 m2/kg: 0.87 a metre */
	lrg_air_gas_get_outside (lrg_air_flow_get_gas (flow), &air);
	air.content[LRG_AIR_SOOT] = 1e-4f;
	g_assert_true (lrg_air_gas_fill (lrg_air_flow_get_gas (flow), lrg_air_snapshot_get_room_at (snap, center), &air));
	lrg_air_flow_step (flow, 0.0);
	smoke = lrg_air_smoke_new (flow, center, size, 0, LRG_AIR_BACKEND_CPU, NULL, NULL);
	g_assert_nonnull (smoke);
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgPathTracer) pt = new_exact (16, 1024);
		gdouble                  m[4];

		lrg_air_smoke_set_look (smoke, (gfloat) k, (gfloat) k, (gfloat) k, 48);
		g_object_set (lrg_path_tracer_get_settings (pt), "max-bounces", 1000u, NULL);
		lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
		lrg_path_tracer_set_smoke (pt, smoke);
		if (k == 0)
		{
			/* a cloudy liquid beside the picture leaves the smoke where it is */
			const gfloat                  low[3] = { 20.0f, 0.0f, 0.0f };
			const gfloat                  high[3] = { 20.04f, 0.04f, 0.04f };
			const gfloat                  box[3] = { 0.04f, 0.04f, 0.04f };
			g_autoptr(LrgLiquid)          water = lrg_liquid_new_preset ("water");
			g_autoptr(LrgLiquidMatter)    ink = lrg_liquid_matter_new_preset ("ink");
			g_autoptr(LrgLiquidParticles) liquid = lrg_liquid_particles_new (water, low, box, 0.01f, 2000, LRG_AIR_BACKEND_CPU, NULL, NULL);

			lrg_liquid_particles_add_matter (liquid, ink);
			lrg_liquid_particles_add_box (liquid, 0, low, high, NULL);
			lrg_liquid_particles_advance (liquid, 0.01f);
			g_assert_cmpuint (lrg_path_tracer_add_liquid (pt, liquid), ==, 1);
		}
		set_ortho (pt, 0.0f, 0.0f, 5.0f, 1.0f);
		if (memory_only (pt))
			continue;
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_COLOR, m);
		g_test_message ("%s smoke, 2 m: %.4f of the sky, expected %.4f", k == 0 ? "black" : "white", m[0], k == 0 ? exp (-1.74) : 1.0);
		assert_near (m[0], k == 0 ? exp (-1.74) : 1.0, 0.01);
		/* the next scene has none unless it says so */
		lrg_path_tracer_clear (pt);
		render (pt);
		mean_of (pt, LRG_PATH_TRACER_OUTPUT_COLOR, m);
		assert_near (m[0], 1.0, 1e-4);
	}

	/* a lamp in the middle is dimmed by the metre before it, not by what is
	 * behind it, and one in front of the smoke not at all */
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
	{
		gdouble lamp[4];

		lrg_air_smoke_set_look (smoke, 0.0f, 0.0f, 0.0f, 48);
		/* each without smoke and with it */
		for (k = 0; k < 4; k++)
		{
			g_autoptr(LrgPathTracer) pt = new_exact (16, 1024);
			LrgLight3DDesc           d;
			gdouble                  m[4];

			lrg_light3d_desc_init (&d);
			d.kind = LRG_LIGHT3D_POINT;
			d.position[0] = d.position[1] = 0.0f;
			d.position[2] = k >= 2 ? 2.0f : 0.0f;
			d.range = 1000.0f;
			d.intensity = 0.1f;
			lrg_path_tracer_add_light (pt, &d, 0.7f);
			g_object_set (lrg_path_tracer_get_settings (pt), "visible-lights", TRUE, NULL);
			if (k % 2u == 1)
				lrg_path_tracer_set_smoke (pt, smoke);
			set_ortho (pt, 0.0f, 0.0f, 5.0f, 0.1f);
			render (pt);
			mean_of (pt, LRG_PATH_TRACER_OUTPUT_COLOR, m);
			lamp[k] = m[0];
		}
		g_test_message ("a lamp in smoke %.4f, expected %.4f; before it %.4f", lamp[1] / lamp[0], exp (-0.87), lamp[3] / lamp[2]);
		assert_near (lamp[1] / lamp[0], exp (-0.87), 0.02);
		assert_near (lamp[3] / lamp[2], 1.0, 0.001);
	}
}

int
main (int   argc,
      char *argv[])
{
	guint i;
	gint  result;

	g_test_init (&argc, &argv, NULL);
	gpu_ready = gpu_init ();

	g_test_add_func ("/path-tracer/settings", test_settings);
	g_test_add_func ("/path-tracer/bad-input", test_bad_input);
	g_test_add_func ("/path-tracer/material-params", test_material_params);
	g_test_add_func ("/path-tracer/subsurface", test_subsurface);
	g_test_add_func ("/path-tracer/hdr-switch", test_hdr_switch);
	g_test_add_func ("/path-tracer/furnace/sheet", test_furnace_sheet);
	for (i = 0; i < G_N_ELEMENTS (furnaces); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/path-tracer/furnace/%s", furnaces[i].name);

		g_test_add_data_func (path, &furnaces[i], test_furnace);
	}
	g_test_add_func ("/path-tracer/grey", test_grey);
	g_test_add_func ("/path-tracer/lights", test_lights);
	g_test_add_func ("/path-tracer/area-light", test_area_light);
	g_test_add_func ("/path-tracer/sun-and-sky", test_sun_and_sky_agree);
	g_test_add_func ("/path-tracer/soft-shadow", test_soft_shadow);
	g_test_add_func ("/path-tracer/glass-slab", test_glass_slab);
	g_test_add_func ("/path-tracer/index-matched", test_index_matched);
	g_test_add_func ("/path-tracer/lamp-dimmed", test_lamp_dimmed);
	g_test_add_func ("/path-tracer/lamp-close", test_lamp_close);
	g_test_add_func ("/path-tracer/clear-shadow", test_clear_shadow);
	g_test_add_func ("/path-tracer/translucency", test_translucency);
	g_test_add_func ("/path-tracer/alpha", test_alpha);
	g_test_add_func ("/path-tracer/maps", test_maps);
	g_test_add_func ("/path-tracer/texture-file", test_texture_file);
	g_test_add_func ("/path-tracer/slots-and-culling", test_slots_and_culling);
	g_test_add_func ("/path-tracer/instances", test_instances);
	g_test_add_func ("/path-tracer/many-instances", test_many_instances);
	g_test_add_func ("/path-tracer/motion", test_motion);
	g_test_add_func ("/path-tracer/lens", test_lens);
	g_test_add_func ("/path-tracer/water/shape", test_water_shape);
	g_test_add_func ("/path-tracer/water/wide", test_water_wide);
	g_test_add_func ("/path-tracer/water/look", test_water_look);
	g_test_add_func ("/path-tracer/repeatable", test_repeatable);
	g_test_add_func ("/path-tracer/progress-and-limits", test_progress_and_limits);
	g_test_add_func ("/path-tracer/denoise", test_denoise);
	g_test_add_func ("/path-tracer/denoise-sea", test_denoise_sea);
	g_test_add_func ("/path-tracer/denoise-blinding", test_denoise_blinding);
	g_test_add_func ("/path-tracer/world/shapes", test_world);
	g_test_add_func ("/path-tracer/world/gltf", test_world_gltf);
	g_test_add_func ("/path-tracer/world/water", test_world_water);
	g_test_add_func ("/path-tracer/last-bounce", test_last_bounce);
	g_test_add_func ("/path-tracer/emitters", test_emitters);
	g_test_add_func ("/path-tracer/double-faces", test_double_faces);
	g_test_add_func ("/path-tracer/stained-glass", test_stained_glass);
	g_test_add_func ("/path-tracer/blended-glass", test_blended_glass);
	g_test_add_func ("/path-tracer/lamp-in-glass", test_lamp_in_glass);
	g_test_add_func ("/path-tracer/not-finite", test_not_finite);
	g_test_add_func ("/path-tracer/water/pool", test_water_pool);
	g_test_add_func ("/path-tracer/water/side", test_water_side);
	g_test_add_func ("/path-tracer/world/shares-meshes", test_world_shares_meshes);
	g_test_add_func ("/path-tracer/gpu/textures", test_gpu_textures);
	g_test_add_func ("/path-tracer/smoke", test_smoke);

	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
