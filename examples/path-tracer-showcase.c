/* path-tracer-showcase.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A stone in a lake at sunset with one of everything LrgPathTracer can
 * do: a ball of 2600 instanced, translucent feathers; glass with a green
 * tint; lacquer over a metallic red; brushed copper; velvet; a plant with
 * the sun behind its leaves; a coin spinning while the shutter is open; a
 * lamp; water with waves and rings; an environment painted with noise; a
 * lens that blurs what is out of focus.  The program only describes the
 * scene.  Headless: no window, no GL, no assets.
 *
 * Run:   ./build/release/examples/path-tracer-showcase
 *        ./build/release/examples/path-tracer-showcase --size 1920x1080 --samples 512 --out shots
 */

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <glib.h>
#include <libregnum.h>
#include <raylib.h>

#define PI_F (3.14159265358979323846f)

static gchar    *opt_out = NULL;
static gchar    *opt_size = NULL;
static gint      opt_samples = 64;
static gint      opt_threads = 0;
static gdouble   opt_time = 0.0;
static gboolean  opt_extra = FALSE;
static gboolean  opt_license = FALSE;

static GOptionEntry entries[] = {
	{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &opt_out, "Folder for the PNG (default: current folder)", "DIR" },
	{ "size", 's', 0, G_OPTION_ARG_STRING, &opt_size, "Image size (default: 640x360)", "WxH" },
	{ "samples", 'n', 0, G_OPTION_ARG_INT, &opt_samples, "Light paths per pixel (default: 64)", "N" },
	{ "threads", 't', 0, G_OPTION_ARG_INT, &opt_threads, "Worker threads (default: all processors)", "N" },
	{ "time-limit", 0, 0, G_OPTION_ARG_DOUBLE, &opt_time, "Stop after this many seconds", "S" },
	{ "extra", 'x', 0, G_OPTION_ARG_NONE, &opt_extra, "Also write the noisy picture, albedo and normals", NULL },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
	{ NULL }
};

/* ==========================================================================
 * Shapes
 * ========================================================================== */

static LrgMeshData *
make_sphere (void)
{
	LrgMeshData *m = lrg_mesh_data_new ();
	gint         i;
	gint         j;

	for (j = 0; j <= 48; j++)
	{
		for (i = 0; i < 96; i++)
		{
			gfloat a = 2.0f * PI_F * (gfloat)i / 96.0f;
			gfloat t = PI_F * (gfloat)j / 48.0f;

			lrg_mesh_data_add_vertex (m, sinf (t) * cosf (a), cosf (t), sinf (t) * sinf (a));
		}
	}
	for (j = 0; j < 48; j++)
	{
		for (i = 0; i < 96; i++)
		{
			guint a = (guint)(j * 96 + i);
			guint b = (guint)(j * 96 + (i + 1) % 96);

			if (j > 0)
				lrg_mesh_data_add_triangle (m, a, b, a + 96);
			if (j < 47)
				lrg_mesh_data_add_triangle (m, b, b + 96, a + 96);
		}
	}
	lrg_mesh_data_clean (m);
	lrg_mesh_data_compute_normals (m, 180.0f);
	return m;
}

/* A round slab with an uneven side, or a coin. */
static LrgMeshData *
make_slab (gfloat rough)
{
	enum { N = 160 };
	static const gfloat ring[6][2] = {
		{ 0.94f, 0.0f }, { 0.98f, -0.012f }, { 1.0f, -0.05f }, { 1.02f, -0.35f }, { 1.05f, -0.7f }, { 1.08f, -1.0f }
	};
	LrgMeshData *m = lrg_mesh_data_new ();
	guint        top;
	gint         i;
	gint         j;

	for (j = 0; j < 6; j++)
	{
		for (i = 0; i < N; i++)
		{
			gfloat a = 2.0f * PI_F * (gfloat)i / (gfloat)N;
			gfloat p[3];
			gfloat r;

			p[0] = cosf (a) * 2.0f;
			p[1] = ring[j][1] * 6.0f;
			p[2] = sinf (a) * 2.0f;
			r = ring[j][0] * (1.0f + rough * lrg_noise_fbm3 (p[0], p[1], p[2], 5, 2.0f, 0.5f, 0, 11));
			lrg_mesh_data_add_vertex (m, r * cosf (a), ring[j][1], r * sinf (a));
		}
	}
	for (j = 0; j < 5; j++)
	{
		for (i = 0; i < N; i++)
		{
			guint a = (guint)(j * N + i);
			guint b = (guint)(j * N + (i + 1) % N);

			lrg_mesh_data_add_quad (m, a, b, b + N, a + N);
		}
	}
	top = lrg_mesh_data_add_vertex (m, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < N; i++)
		lrg_mesh_data_add_triangle (m, top, (guint)((i + 1) % N), (guint)i);
	/* the flat top stays flat up to its edge */
	lrg_mesh_data_compute_normals (m, 12.0f);
	return m;
}

/* One flat strip along the points @p, @w wide at its middle. */
static void
add_strip (LrgMeshData *m,
           gfloat       p[][3],
           gint         n,
           gfloat       w,
           const gfloat across[3])
{
	guint base = lrg_mesh_data_get_n_vertices (m);
	gint  i;

	for (i = 0; i < n; i++)
	{
		gfloat h = w * (1.0f - 0.85f * (gfloat)i / (gfloat)(n - 1));

		lrg_mesh_data_add_vertex (m, p[i][0] - across[0] * h, p[i][1] - across[1] * h, p[i][2] - across[2] * h);
		lrg_mesh_data_add_vertex (m, p[i][0] + across[0] * h, p[i][1] + across[1] * h, p[i][2] + across[2] * h);
	}
	for (i = 0; i < n - 1; i++)
	{
		guint a = base + (guint)i * 2u;

		lrg_mesh_data_add_quad (m, a, a + 1u, a + 3u, a + 2u);
	}
}

/* A feather along +Y, a unit long: a shaft (slot 0) and barbs (slot 1). */
static LrgMeshData *
make_feather (void)
{
	const gfloat side[3] = { 1.0f, 0.0f, 0.0f };
	LrgMeshData *m = lrg_mesh_data_new ();
	gfloat       p[8][3];
	gint         i;
	gint         k;
	gint         s;

	lrg_mesh_data_begin_submesh (m, "shaft", 0);
	for (i = 0; i < 8; i++)
	{
		gfloat y = (gfloat)i / 7.0f * 0.95f;

		p[i][0] = 0.0f;
		p[i][1] = y;
		p[i][2] = 0.22f * y * y + 0.004f;
	}
	add_strip (m, p, 8, 0.011f, side);
	lrg_mesh_data_begin_submesh (m, "vane", 1);
	for (s = -1; s <= 1; s += 2)
	{
		for (i = 0; i < 46; i++)
		{
			gfloat y0 = 0.08f + 0.88f * (gfloat)i / 45.0f;
			gfloat len = 0.30f * MIN (1.0f, sqrtf (y0 / 0.3f)) * powf (1.02f - y0, 0.4f);
			gfloat a = 0.95f - 0.45f * y0 + 0.05f * sinf ((gfloat)(i * 7 + s));
			gfloat across[3];

			for (k = 0; k < 4; k++)
			{
				gfloat t = (gfloat)k / 3.0f;
				gfloat aa = a - 0.35f * t * t;
				gfloat x = (gfloat)s * len * t * sinf (aa);
				gfloat y = y0 + len * t * cosf (aa);

				p[k][0] = x;
				p[k][1] = y;
				p[k][2] = 0.22f * y * y - 0.5f * x * x + 0.0015f * (gfloat)(i % 2);
			}
			across[0] = -(gfloat)s * cosf (a);
			across[1] = sinf (a);
			across[2] = 0.0f;
			add_strip (m, p, 4, 0.0125f, across);
		}
	}
	lrg_mesh_data_set_smooth (m, TRUE);
	return m;
}

/* A leaf along +Y: a folded, bent blade. */
static LrgMeshData *
make_leaf (void)
{
	LrgMeshData *m = lrg_mesh_data_new ();
	gint         i;
	gint         j;

	for (j = 0; j <= 20; j++)
	{
		gfloat y = (gfloat)j / 20.0f;
		gfloat w = 0.23f * powf (MAX (sinf (PI_F * powf (y, 0.75f)), 0.0f), 0.9f) + 0.004f;

		for (i = -4; i <= 4; i++)
		{
			gfloat x = (gfloat)i / 4.0f;
			gfloat c[4] = { 0.05f, 0.17f, 0.015f, 1.0f };
			guint  v = lrg_mesh_data_add_vertex (m, x * w, y, 0.35f * fabsf (x) * w - 0.45f * y * y
			                                     + 0.012f * sinf (y * 40.0f + fabsf (x) * 5.0f) * fabsf (x));

			if (i == 0)
			{
				c[0] = 0.16f;
				c[1] = 0.26f;
				c[2] = 0.05f;
			}
			lrg_mesh_data_set_vertex (m, LRG_MESH_ATTRIBUTE_COLOR, v, c);
		}
	}
	for (j = 0; j < 20; j++)
		for (i = 0; i < 8; i++)
			lrg_mesh_data_add_quad (m, (guint)(j * 9 + i), (guint)(j * 9 + i + 1), (guint)(j * 9 + i + 10),
			                        (guint)(j * 9 + i + 9));
	lrg_mesh_data_compute_normals (m, 180.0f);
	return m;
}

/* ==========================================================================
 * Placing
 * ========================================================================== */

/* A matrix with the Y axis along @up, turned by @spin around it. */
static void
place (gfloat       *m,
       const gfloat *at,
       const gfloat *up,
       gfloat        spin,
       gfloat        size)
{
	gfloat y[3];
	gfloat x[3];
	gfloat z[3];
	gfloat l = sqrtf (up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
	gfloat c = cosf (spin);
	gfloat s = sinf (spin);
	gint   k;

	for (k = 0; k < 3; k++)
		y[k] = up[k] / l;
	x[0] = fabsf (y[1]) < 0.95f ? y[2] : 0.0f;
	x[1] = fabsf (y[1]) < 0.95f ? 0.0f : -y[2];
	x[2] = fabsf (y[1]) < 0.95f ? -y[0] : y[1];
	l = sqrtf (x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
	for (k = 0; k < 3; k++)
		x[k] /= l;
	z[0] = x[1] * y[2] - x[2] * y[1];
	z[1] = x[2] * y[0] - x[0] * y[2];
	z[2] = x[0] * y[1] - x[1] * y[0];
	lrg_math3d_identity (m);
	for (k = 0; k < 3; k++)
	{
		m[k] = (x[k] * c + z[k] * s) * size;
		m[4 + k] = y[k] * size;
		m[8 + k] = (z[k] * c - x[k] * s) * size;
		m[12 + k] = at[k];
	}
}

static void
add_ball (LrgPathTracer *pt,
          guint          sphere,
          LrgMaterial   *mat,
          gfloat         x,
          gfloat         y,
          gfloat         z,
          gfloat         r)
{
	gfloat m[16];

	lrg_math3d_identity (m);
	m[0] = m[5] = m[10] = r;
	m[12] = x;
	m[13] = y;
	m[14] = z;
	lrg_path_tracer_add_instance (pt, sphere, G_OBJECT (mat), m, NULL);
}

/* ==========================================================================
 * The scene
 * ========================================================================== */

/* An evening sky, bright where the sun is, with clouds and far hills. */
static LrgEnvironment *
make_sky (const gfloat *sun)
{
	enum { W = 2048, H = 1024 };
	g_autoptr(LrgHdrImage) image = lrg_hdr_image_new (W, H);
	LrgEnvironment        *env = lrg_environment_new ();
	gint                   x;
	gint                   y;
	gint                   k;

	/* the middle of a panorama looks along -Z, its right half to +X */
	for (y = 0; y < H; y++)
	{
		for (x = 0; x < W; x++)
		{
			gfloat t = ((gfloat)y + 0.5f) / (gfloat)H * PI_F;
			gfloat p = (((gfloat)x + 0.5f) / (gfloat)W - 0.5f) * 2.0f * PI_F;
			gfloat d[3];
			gfloat c[3];
			gfloat near_sun;
			gfloat h;
			gfloat cloud;
			gfloat hills;

			d[0] = sinf (t) * sinf (p);
			d[1] = cosf (t);
			d[2] = -sinf (t) * cosf (p);
			h = MAX (d[1], 0.0f);
			near_sun = MAX (d[0] * sun[0] + d[1] * sun[1] + d[2] * sun[2], 0.0f);
			c[0] = 0.13f + 0.75f * expf (-h * 7.0f) + 1.6f * powf (near_sun, 14.0f) + 7.0f * powf (near_sun, 220.0f);
			c[1] = 0.22f + 0.36f * expf (-h * 6.0f) + 0.75f * powf (near_sun, 18.0f) + 4.2f * powf (near_sun, 260.0f);
			c[2] = 0.48f + 0.10f * expf (-h * 4.0f) + 0.22f * powf (near_sun, 22.0f) + 1.8f * powf (near_sun, 300.0f);
			cloud = lrg_noise_fbm3 (d[0] / (h + 0.18f) * 0.9f, 3.0f, d[2] / (h + 0.18f) * 1.7f, 6, 2.0f, 0.52f, 0, 5);
			cloud = CLAMP ((cloud - 0.02f) * 2.6f, 0.0f, 1.0f) * (1.0f - expf (-h * 14.0f));
			c[0] += cloud * (0.35f + 1.3f * powf (near_sun, 5.0f));
			c[1] += cloud * (0.22f + 0.62f * powf (near_sun, 5.0f));
			c[2] += cloud * (0.24f + 0.30f * powf (near_sun, 5.0f));
			hills = 0.045f + 0.05f * lrg_noise_fbm3 (cosf (p) * 2.6f, 0.0f, sinf (p) * 2.6f, 6, 2.0f, 0.5f, 0, 9);
			hills = CLAMP (0.5f + (hills - d[1]) * (gfloat)H / PI_F, 0.0f, 1.0f);
			if (hills > 0.0f)
			{
				gfloat haze = 0.35f + 0.65f * powf (near_sun, 6.0f);
				gfloat far_off[3];

				far_off[0] = 0.10f + 0.40f * haze * haze;
				far_off[1] = 0.10f + 0.19f * haze * haze;
				far_off[2] = 0.15f + 0.08f * haze * haze;
				for (k = 0; k < 3; k++)
					c[k] += (far_off[k] - c[k]) * hills;
			}
			for (k = 0; k < 3; k++)
				c[k] = MAX (c[k], 0.0f);
			lrg_hdr_image_set_pixel (image, (guint)x, (guint)y, c);
		}
	}
	lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_EQUIRECT);
	lrg_environment_set_equirect (env, image);
	return env;
}

static void
add_feathers (LrgPathTracer *pt,
              guint          sphere,
              gfloat         cx,
              gfloat         cy,
              gfloat         cz,
              gfloat         r)
{
	enum { COUNT = 2600 };
	g_autoptr(LrgMeshData) feather = make_feather ();
	g_autoptr(LrgMaterial) vane = lrg_material_new ();
	g_autoptr(LrgMaterial) shaft = NULL;
	g_autoptr(LrgMaterial) skin = lrg_material_new ();
	g_autofree gfloat     *m = g_new (gfloat, COUNT * 16);
	g_autofree gfloat     *c = g_new (gfloat, COUNT * 3);
	guint                  mesh = lrg_path_tracer_add_mesh (pt, feather);
	gint                   i;

	lrg_material_set_base_color (vane, 0.95f, 0.93f, 0.90f, 1.0f);
	lrg_material_set_roughness (vane, 0.5f);
	lrg_material_set_translucency (vane, 0.4f);
	lrg_material_set_translucency_color (vane, 1.0f, 0.93f, 0.84f);
	/* the shaft is the same stuff, but thick */
	shaft = lrg_material_new_instance (vane);
	lrg_material_set_translucency (shaft, 0.0f);
	lrg_path_tracer_set_mesh_material (pt, mesh, 0, G_OBJECT (shaft));
	lrg_path_tracer_set_mesh_material (pt, mesh, 1, G_OBJECT (vane));
	lrg_material_set_base_color (skin, 0.55f, 0.42f, 0.36f, 1.0f);
	lrg_material_set_roughness (skin, 1.0f);
	add_ball (pt, sphere, skin, cx, cy, cz, r * 0.72f);

	for (i = 0; i < COUNT; i++)
	{
		gfloat y = 1.0f - 2.0f * ((gfloat)i + 0.5f) / (gfloat)COUNT;
		gfloat a = (gfloat)i * 2.39996323f;
		gfloat s = sqrtf (1.0f - y * y);
		gfloat n[3];
		gfloat at[3];
		gfloat up[3];
		gfloat jit = lrg_noise_simplex3 ((gfloat)i * 1.7f, 0.0f, 0.0f, 3);

		n[0] = s * cosf (a);
		n[1] = y;
		n[2] = s * sinf (a);
		at[0] = cx + n[0] * r * 0.70f;
		at[1] = cy + n[1] * r * 0.70f;
		at[2] = cz + n[2] * r * 0.70f;
		/* they lie down and to the back */
		up[0] = n[0] * 0.75f + 0.12f * jit - 0.15f;
		up[1] = n[1] * 0.75f - 0.45f;
		up[2] = n[2] * 0.75f - 0.10f;
		place (m + i * 16, at, up, a * 3.0f, r * (0.36f + 0.06f * jit));
		c[i * 3] = 0.93f + 0.07f * jit;
		c[i * 3 + 1] = 0.90f + 0.08f * jit;
		c[i * 3 + 2] = 0.86f + 0.10f * jit;
	}
	lrg_path_tracer_add_instances (pt, mesh, NULL, m, COUNT * 16, c, COUNT * 3);
}

static void
add_plant (LrgPathTracer *pt,
           gfloat         x,
           gfloat         y,
           gfloat         z)
{
	g_autoptr(LrgMeshData) leaf = make_leaf ();
	g_autoptr(LrgMaterial) mat = lrg_material_new ();
	guint                  mesh = lrg_path_tracer_add_mesh (pt, leaf);
	gint                   i;

	lrg_material_set_roughness (mat, 0.35f);
	lrg_material_set_translucency (mat, 0.55f);
	lrg_material_set_translucency_color (mat, 1.0f, 1.0f, 0.45f);
	for (i = 0; i < 15; i++)
	{
		gfloat a = (gfloat)i * 2.39996323f;
		gfloat t = (gfloat)i / 14.0f;
		gfloat at[3];
		gfloat up[3];
		gfloat m[16];

		at[0] = x;
		at[1] = y;
		at[2] = z;
		up[0] = cosf (a) * (0.75f - 0.55f * t);
		up[1] = 0.55f + 0.7f * t;
		up[2] = sinf (a) * (0.75f - 0.55f * t);
		/* the blade bends down: its hollow side to the stem */
		place (m, at, up, PI_F, 0.62f + 0.25f * t);
		lrg_path_tracer_add_instance (pt, mesh, G_OBJECT (mat), m, NULL);
	}
}

static void
build_scene (LrgPathTracer *pt)
{
	g_autoptr(LrgMeshData)        ball = make_sphere ();
	g_autoptr(LrgMeshData)        slab = make_slab (0.16f);
	g_autoptr(LrgMeshData)        disc = make_slab (0.0f);
	g_autoptr(LrgMaterial)        stone = lrg_material_new ();
	g_autoptr(LrgMaterial)        glass = lrg_material_new ();
	g_autoptr(LrgMaterial)        lacquer = lrg_material_new ();
	g_autoptr(LrgMaterial)        copper = lrg_material_new ();
	g_autoptr(LrgMaterial)        velvet = lrg_material_new ();
	g_autoptr(LrgMaterial)        gold = lrg_material_new ();
	g_autoptr(LrgEnvironment)     env = NULL;
	g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (-0.22f);
	gfloat                        sun[3] = { 0.55f, 0.26f, -0.80f };
	const gfloat                  tint[3] = { 0.45f, 0.75f, 0.72f };
	const gfloat                  deep[3] = { 0.10f, 0.24f, 0.26f };
	const gfloat                  lamp[3] = { 26.0f, 15.0f, 7.0f };
	LrgLight3DDesc                d;
	gfloat                        l = sqrtf (0.55f * 0.55f + 0.26f * 0.26f + 0.80f * 0.80f);
	gfloat                        m[16];
	gfloat                        e[16];
	gfloat                       *col;
	gsize                         n = 0;
	const gfloat                 *pos;
	guint                         sphere;
	guint                         i;
	gint                          k;

	/* --- light --- */
	for (k = 0; k < 3; k++)
		sun[k] /= l;
	env = make_sky (sun);
	lrg_path_tracer_set_environment (pt, env);
	lrg_light3d_desc_init (&d);
	d.kind = LRG_LIGHT3D_DIRECTIONAL;
	d.color[0] = 1.0f;
	d.color[1] = 0.80f;
	d.color[2] = 0.58f;
	d.intensity = 1.75f;
	for (k = 0; k < 3; k++)
		d.direction[k] = -sun[k];
	lrg_path_tracer_add_light (pt, &d, 0.6f);
	lrg_math3d_identity (m);
	m[12] = -1.32f;
	m[13] = 0.17f;
	m[14] = 0.60f;
	lrg_path_tracer_add_area_light (pt, LRG_PATH_TRACER_AREA_SPHERE, m, 0.16f, 0.16f, lamp);

	/* --- the stone, wet and dark near the water --- */
	pos = lrg_mesh_data_get_positions (slab, &n);
	col = lrg_mesh_data_edit_colors (slab);
	for (i = 0; i < n / 3; i++)
	{
		gfloat g = 0.20f + 0.10f * lrg_noise_fbm3 (pos[i * 3] * 6.0f, pos[i * 3 + 1] * 12.0f, pos[i * 3 + 2] * 6.0f,
		                                          5, 2.0f, 0.5f, 0, 21);

		if (pos[i * 3 + 1] < -0.04f)
			g *= 0.45f;
		col[i * 4] = g * 1.05f;
		col[i * 4 + 1] = g;
		col[i * 4 + 2] = g * 0.92f;
		col[i * 4 + 3] = 1.0f;
	}
	lrg_material_set_roughness (stone, 0.55f);
	lrg_math3d_identity (m);
	m[0] = 2.15f;
	m[10] = 1.45f;
	m[5] = 1.6f;
	lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, slab), G_OBJECT (stone), m, NULL);

	/* --- on it --- */
	sphere = lrg_path_tracer_add_mesh (pt, ball);
	add_feathers (pt, sphere, -0.10f, 0.50f, -0.10f, 0.56f);

	lrg_material_set_transmission (glass, 1.0f);
	lrg_material_set_roughness (glass, 0.0f);
	lrg_material_set_attenuation_color (glass, 0.45f, 0.90f, 0.70f);
	lrg_material_set_attenuation_distance (glass, 0.9f);
	add_ball (pt, sphere, glass, 0.98f, 0.33f, 0.34f, 0.33f);

	lrg_material_set_base_color (lacquer, 0.72f, 0.05f, 0.06f, 1.0f);
	lrg_material_set_metallic (lacquer, 0.6f);
	lrg_material_set_roughness (lacquer, 0.5f);
	lrg_material_set_clearcoat (lacquer, 1.0f);
	add_ball (pt, sphere, lacquer, 0.44f, 0.17f, 0.80f, 0.17f);

	lrg_material_set_base_color (copper, 0.96f, 0.64f, 0.50f, 1.0f);
	lrg_material_set_metallic (copper, 1.0f);
	lrg_material_set_roughness (copper, 0.32f);
	add_ball (pt, sphere, copper, -0.88f, 0.26f, 0.38f, 0.26f);

	lrg_material_set_base_color (velvet, 0.22f, 0.12f, 0.45f, 1.0f);
	lrg_material_set_roughness (velvet, 1.0f);
	lrg_material_set_sheen (velvet, 1.0f);
	lrg_material_set_sheen_color (velvet, 0.85f, 0.75f, 1.0f);
	lrg_material_set_sheen_roughness (velvet, 0.45f);
	add_ball (pt, sphere, velvet, -0.40f, 0.18f, 0.84f, 0.18f);

	add_plant (pt, -1.35f, 0.0f, -0.35f);

	/* a coin on its edge turns 40 degrees while the shutter is open */
	lrg_material_set_base_color (gold, 1.0f, 0.84f, 0.45f, 1.0f);
	lrg_material_set_metallic (gold, 1.0f);
	lrg_material_set_roughness (gold, 0.18f);
	{
		const gfloat at[3] = { 0.04f, 0.13f, 1.06f };
		const gfloat r0[3] = { PI_F * 0.5f, 0.5f, 0.0f };
		const gfloat r1[3] = { PI_F * 0.5f, 1.2f, 0.0f };
		const gfloat size[3] = { 0.12f, 0.018f, 0.12f };

		lrg_math3d_compose (at, r0, size, m);
		lrg_math3d_compose (at, r1, size, e);
		lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, disc), G_OBJECT (gold), m, e);
		lrg_path_tracer_set_shutter (pt, 0.0f, 1.0f);
	}

	/* --- around it --- */
	lrg_path_tracer_water_set_color (water, tint, 1.2f, deep);
	lrg_path_tracer_water_add_random_waves (water, 48, 0.22f, 5.0f, 0.030f, 35.0f, 38.0f, 12);
	lrg_path_tracer_water_add_ripple (water, 1.9f, 1.75f, 0.05f, 0.012f, 0.16f, 0.5f);
	lrg_path_tracer_set_water (pt, water);
}

static void
on_progress (LrgPathTracer *pt,
             gdouble        fraction,
             guint          samples,
             gpointer       data)
{
	gint *shown = data;
	gint  now = (gint)(fraction * 10.0);

	if (now == *shown)
		return;
	*shown = now;
	g_print ("%d %% (%u samples)\n", now * 10, samples);
}

static gboolean
write_canvas (LrgHdrCanvas       *canvas,
              LrgTonemapOperator  op,
              gfloat              exposure,
              const gchar        *dir,
              const gchar        *name)
{
	g_autofree gchar    *path = g_build_filename (dir, name, NULL);
	g_autoptr(GrlImage)  image = lrg_hdr_canvas_to_image (canvas, op, exposure, TRUE);

	if (image == NULL || !grl_image_export (image, path))
	{
		g_printerr ("Could not write %s\n", path);
		return FALSE;
	}
	g_print ("%s\n", path);
	return TRUE;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) ctx = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgPathTracer)  pt = NULL;
	LrgPathTracerSettings    *settings;
	LrgWorld3DView            view;
	const gchar              *dir;
	guint                     width = 640;
	guint                     height = 360;
	gchar                     tail;
	gint                      shown = -1;

	ctx = g_option_context_new ("- render a still life with the path tracer");
	g_option_context_add_main_entries (ctx, entries, NULL);
	g_option_context_set_description (ctx,
		"Writes path-tracer-showcase.png.  CPU only; no display is needed.\n"
		"\n"
		"Examples:\n"
		"  path-tracer-showcase                                   # 640x360, 64 samples\n"
		"  path-tracer-showcase --samples 8 --size 320x180        # quick look\n"
		"  path-tracer-showcase --samples 512 --size 1920x1080 --out shots\n");
	if (!g_option_context_parse (ctx, &argc, &argv, &error))
	{
		g_printerr ("%s\n", error->message);
		return 2;
	}
	if (opt_license)
	{
		g_print ("path-tracer-showcase - part of libregnum\n"
		         "Copyright 2026 Zach Podbielniak\n"
		         "License: AGPL-3.0-or-later <https://www.gnu.org/licenses/agpl-3.0.html>\n");
		return 0;
	}
	if (opt_size != NULL &&
	    (sscanf (opt_size, "%ux%u%c", &width, &height, &tail) != 2 || width < 16 || height < 16 ||
	     width > 8192 || height > 8192))
	{
		g_printerr ("--size: expected WxH (16x16 .. 8192x8192), got \"%s\"\n", opt_size);
		return 2;
	}
	if (opt_samples < 1 || opt_samples > 1000000 || opt_threads < 0 || opt_threads > 1024 || opt_time < 0.0)
	{
		g_printerr ("--samples, --threads or --time-limit is out of range\n");
		return 2;
	}
	SetTraceLogLevel (LOG_WARNING);

	pt = lrg_path_tracer_new ();
	settings = lrg_path_tracer_get_settings (pt);
	lrg_path_tracer_settings_set_size (settings, width, height);
	g_object_set (settings, "samples", (guint)opt_samples, "threads", (guint)opt_threads,
	              "time-limit", (gfloat)opt_time, NULL);
	build_scene (pt);

	/* a 50 mm lens at f/2 when the stone is two metres wide */
	lrg_world3d_view_init (&view, (gfloat)width, (gfloat)height);
	view.position[0] = 0.55f;
	view.position[1] = 1.05f;
	view.position[2] = 4.9f;
	view.target[0] = -0.06f;
	view.target[1] = 0.33f;
	view.target[2] = 0.0f;
	view.fovy = 27.0f;
	lrg_path_tracer_set_view (pt, &view, NULL);
	lrg_path_tracer_set_lens (pt, 0.055f, 2.0f, 4.45f, 7, 12.0f);

	g_print ("%u instances of %u meshes, %.1f million triangles\n", lrg_path_tracer_get_n_instances (pt),
	         lrg_path_tracer_get_n_meshes (pt), (gdouble)lrg_path_tracer_get_n_triangles (pt) / 1e6);
	g_signal_connect (pt, "progress", G_CALLBACK (on_progress), &shown);
	if (!lrg_path_tracer_render (pt, NULL, &error))
	{
		g_printerr ("%s\n", error->message);
		return 1;
	}
	g_print ("%ux%u, %u samples, %.1f s\n", width, height, lrg_path_tracer_get_samples (pt),
	         lrg_path_tracer_get_render_time (pt));

	dir = opt_out != NULL ? opt_out : ".";
	if (g_mkdir_with_parents (dir, 0755) != 0)
	{
		g_printerr ("Could not create %s\n", dir);
		return 1;
	}
	if (!write_canvas (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR), LRG_TONEMAP_OPERATOR_ACES,
	                   0.1f, dir, "path-tracer-showcase.png"))
		return 1;
	if (opt_extra &&
	    (!write_canvas (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_RAW), LRG_TONEMAP_OPERATOR_ACES,
	                    0.1f, dir, "path-tracer-showcase-noisy.png") ||
	     !write_canvas (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO), LRG_TONEMAP_OPERATOR_NONE,
	                    0.0f, dir, "path-tracer-showcase-albedo.png") ||
	     !write_canvas (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_NORMAL), LRG_TONEMAP_OPERATOR_NONE,
	                    0.0f, dir, "path-tracer-showcase-normal.png")))
		return 1;
	return 0;
}
