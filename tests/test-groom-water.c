/* test-groom-water.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What water does to the strands of a coat, `coat-water3d` in a level, and that only the
 * patch that changed goes to the card.  LRG_TEST_GROOM_SHOTS=DIR keeps the pictures.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>

#define W (640)
#define H (400)

static gboolean gpu_ready = FALSE;

/* a back of 60 x 40 cm that bulges, seen from above */
static LrgMeshData *
new_back (void)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        x, y;

	for (y = 0; y <= 24; y++)
		for (x = 0; x <= 36; x++)
		{
			const gfloat u = (gfloat) x / 36.0f - 0.5f, v = (gfloat) y / 24.0f - 0.5f;

			lrg_mesh_data_add_vertex (mesh, 0.6f * u, -0.2f * u * u - 0.25f * v * v, 0.4f * v);
		}
	for (y = 0; y < 24; y++)
		for (x = 0; x < 36; x++)
			lrg_mesh_data_add_quad (mesh, y * 37 + x, (y + 1) * 37 + x, (y + 1) * 37 + x + 1, y * 37 + x + 1);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

static LrgGroomCoat *
grow (LrgMeshData  *back,
      LrgGroomKind  kind,
      gfloat        length)
{
	g_autoptr(LrgGroom)      groom = lrg_groom_new ("back");
	g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new ("coat", kind);
	g_autoptr(GError)        error = NULL;
	LrgGroomCoat            *coat;

	lrg_groom_layer_scale (layer, 0.2f);
	g_object_set (layer, "length", length, NULL);
	if (kind != LRG_GROOM_KIND_FEATHERS)
		g_object_set (layer, "count", 24000, "width", 0.0006f, "skin-offset", 0.001f, "clump", 0.2f, "clump-size", 0.015f, "lift", 45.0f, "comb", 0.7f, NULL);
	lrg_groom_layer_set_vector (layer, "comb-direction", 1.0f, 0.0f, 0.2f);
	lrg_groom_add_layer (groom, layer);
	coat = lrg_groom_grow (groom, back, &error);
	g_assert_no_error (error);
	return coat;
}

static LrgCoatWater *
wets (const LrgMeshData *back,
      const gchar       *material,
      guint              spots)
{
	gsize                          n, m;
	const gfloat                  *p = lrg_mesh_data_get_positions (back, &n);
	const guint32                 *i = lrg_mesh_data_get_indices (back, &m);
	g_autoptr(LrgConditionSurface) skin = lrg_condition_surface_new_mesh (p, n, NULL, i, m, spots, NULL);
	LrgCoatTraits                  traits;

	g_assert_nonnull (skin);
	g_assert_true (lrg_coat_traits_init (&traits, NULL, (gpointer) material));
	return lrg_coat_water_new (skin, &traits);
}

/* the mean distance of the tips from the skin, and how many tips have another within 4 mm */
static void
tips (const LrgMeshData *mesh,
      gfloat            *out_height,
      gfloat            *out_brightness)
{
	const gfloat *p = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat *uv = lrg_mesh_data_get_uvs (mesh, NULL);
	const gfloat *c = lrg_mesh_data_get_colors (mesh, NULL);
	const guint   n = lrg_mesh_data_get_n_vertices (mesh);
	gdouble       high = 0.0, bright = 0.0;
	guint         i, k = 0;

	for (i = 0; i < n; i++)
		if (uv[i * 2] > 0.95f)
		{
			const gfloat u = p[i * 3] / 0.6f, v = p[i * 3 + 2] / 0.4f;

			high += p[i * 3 + 1] + 0.2f * u * u + 0.25f * v * v;
			bright += c[i * 4];
			k++;
		}
	*out_height = (gfloat) (high / MAX (k, 1));
	*out_brightness = (gfloat) (bright / MAX (k, 1));
}

static void
test_mesh (void)
{
	const LrgGroomKind     kinds[] = { LRG_GROOM_KIND_FUR, LRG_GROOM_KIND_HAIR, LRG_GROOM_KIND_FEATHERS };
	const gchar *const     materials[] = { "dog-coat", "human-hair", "duck-feathers" };
	g_autoptr(LrgMeshData) back = new_back ();
	guint                  k, d;

	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgGroomCoat) coat = grow (back, kinds[k], 0.05f);
		g_autoptr(LrgCoatWater) water = wets (back, materials[k], 256);

		for (d = 0; d < 3; d++)
		{
			g_autoptr(LrgMeshData) dry = lrg_groom_coat_layer_to_mesh (coat, 0, (LrgGroomDetail) d);
			g_autoptr(LrgMeshData) still = lrg_groom_coat_layer_to_wet_mesh (coat, 0, (LrgGroomDetail) d, water);
			gsize                  n;

			/* dry it is the same to the bit */
			(void) lrg_mesh_data_get_positions (dry, &n);
			g_assert_cmpuint (lrg_mesh_data_get_n_vertices (dry), ==, lrg_mesh_data_get_n_vertices (still));
			g_assert_cmpmem (lrg_mesh_data_get_positions (dry, NULL), n * 4, lrg_mesh_data_get_positions (still, NULL), n * 4);
			g_assert_cmpmem (lrg_mesh_data_get_normals (dry, NULL), n * 4, lrg_mesh_data_get_normals (still, NULL), n * 4);
			(void) lrg_mesh_data_get_colors (dry, &n);
			g_assert_cmpmem (lrg_mesh_data_get_colors (dry, NULL), n * 4, lrg_mesh_data_get_colors (still, NULL), n * 4);
		}
		lrg_coat_water_wash (water, NULL, 0.0, k == 2 ? 1.0 : 0.0);
		(void) lrg_coat_water_splash (water, NULL, 0.0, 1.0, 4.0);
		for (d = 0; d < 20; d++)
			lrg_coat_water_advance (water, 0.1);
		for (d = 0; d < 3; d++)
		{
			g_autoptr(LrgMeshData) dry = lrg_groom_coat_layer_to_mesh (coat, 0, (LrgGroomDetail) d);
			g_autoptr(LrgMeshData) wet = lrg_groom_coat_layer_to_wet_mesh (coat, 0, (LrgGroomDetail) d, water);
			gfloat                 high[2], bright[2];
			const gfloat          *p = lrg_mesh_data_get_positions (wet, NULL);
			guint                  i;

			tips (dry, &high[0], &bright[0]);
			tips (wet, &high[1], &bright[1]);
			g_test_message ("%s, detail %u: tips %.1f mm high dry, %.1f wet; brightness %.3f and %.3f", materials[k], d, 1000.0 * high[0], 1000.0 * high[1], bright[0], bright[1]);
			/* long hair lies on the skin already */
			if (k == 1)
				g_assert_cmpfloat (fabsf (high[1] - high[0]), <, 1e-3);
			else
				g_assert_cmpfloat (high[1], <, 0.95 * high[0]);
			g_assert_cmpfloat (high[1], >, -1e-3);
			g_assert_cmpfloat (bright[1], <, 0.8 * bright[0]);
			for (i = 0; i < lrg_mesh_data_get_n_vertices (wet) * 3; i++)
				g_assert_true (isfinite (p[i]));
		}
	}
}

/* a dog that falls into a pond, in a level; only where the part is on */
static void
test_level (void)
{
	guint on;

	for (on = 0; on < 2; on++)
	{
		g_autoptr(LrgWorld3D)            world = lrg_world3d_new ();
		g_autoptr(LrgEntity3D)           dog = lrg_entity3d_new_with_name ("Dog");
		g_autoptr(LrgMeshData)           back = new_back ();
		g_autoptr(LrgGroomCoat)          coat = grow (back, LRG_GROOM_KIND_FUR, 0.03f);
		LrgMeshRendererComponent        *body = lrg_mesh_renderer_component_new_mesh_data (back);
		LrgGroomComponent               *fur = lrg_groom_component_new (coat);
		LrgCoatWaterComponent           *wet = lrg_coat_water_component_new ("dog-coat");
		LrgWeightComponent              *weight = (LrgWeightComponent *) g_object_new (LRG_TYPE_WEIGHT_COMPONENT, NULL);
		const gfloat                     at[3] = { 0.0f, 0.0f, 0.0f };
		LrgCoatWater                    *water;
		gdouble                          load = -1.0;
		guint                            i;

		if (on)
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "coats", LRG_SUBSTANCE_SWITCH_ON);
		lrg_entity3d_add_component (dog, LRG_COMPONENT (body));
		lrg_entity3d_add_component (dog, LRG_COMPONENT (fur));
		lrg_entity3d_add_component (dog, LRG_COMPONENT (wet));
		lrg_entity3d_add_component (dog, LRG_COMPONENT (weight));
		lrg_world3d_add_entity (world, dog);
		g_object_set (wet, "body-mass", 20.0, "rain", 0.0, NULL);
		for (i = 0; i < 10; i++)
			lrg_world3d_step (world, 1.0f / 30.0f);
		water = lrg_coat_water_component_get_water (wet);
		if (!on)
		{
			g_assert_null (water);
			g_assert_null (lrg_groom_component_get_water (fur));
			g_assert_cmpfloat (lrg_coat_water_component_splash (wet, at, 0.2, 1.0, 4.0), ==, 0.0);
			g_assert_cmpfloat (lrg_coat_water_component_shake (wet), ==, 0.0);
		}
		else
		{
			g_assert_nonnull (water);
			g_assert_true (lrg_groom_component_get_water (fur) == water);
			g_assert_cmpfloat (lrg_coat_water_component_splash (wet, at, 0.2, 0.3, 4.0), >, 0.2);
			for (i = 0; i < 60; i++)
				lrg_world3d_step (world, 1.0f / 30.0f);
			g_object_get (weight, "load", &load, NULL);
			g_assert_cmpfloat (load, >, 0.05);
			g_assert_cmpfloat (lrg_coat_water_component_shake (wet), >, 0.03);
			for (i = 0; i < 6; i++)
				lrg_world3d_step (world, 1.0f / 30.0f);
			{
				LrgCoatTotals t;

				lrg_coat_water_get_totals (water, &t);
				g_object_get (weight, "load", &load, NULL);
				g_assert_cmpfloat_with_epsilon (load, t.mass, 2e-3);
			}
			/* switched off it is as if nothing had been */
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "coats", LRG_SUBSTANCE_SWITCH_OFF);
			lrg_world3d_step (world, 1.0f / 30.0f);
			g_assert_null (lrg_coat_water_component_get_water (wet));
			g_assert_null (lrg_groom_component_get_water (fur));
			g_object_get (weight, "load", &load, NULL);
			g_assert_cmpfloat (load, <, 1e-6);
		}
		g_object_unref (body);
		g_object_unref (fur);
		g_object_unref (wet);
		g_object_unref (weight);
	}
}

/* a wet dog in a save, with the weight of the water once and not twice */
static void
test_save (void)
{
	const gfloat              at[3] = { 0.0f, 0.0f, 0.0f };
	LrgWorld3D               *worlds[2];
	LrgCoatWaterComponent    *wet[2];
	LrgWeightComponent       *weight[2];
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save (), in = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	LrgCoatTotals             a, b;
	gdouble                   load = 0.0;
	guint                     w, i;

	for (w = 0; w < 2; w++)
	{
		g_autoptr(LrgEntity3D)              dog = lrg_entity3d_new_with_name ("Dog");
		g_autoptr(LrgMeshData)              back = new_back ();
		g_autoptr(LrgMeshRendererComponent) body = lrg_mesh_renderer_component_new_mesh_data (back);

		worlds[w] = lrg_world3d_new ();
		wet[w] = lrg_coat_water_component_new ("dog-coat");
		weight[w] = (LrgWeightComponent *) g_object_new (LRG_TYPE_WEIGHT_COMPONENT, NULL);
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (worlds[w])), "coats", LRG_SUBSTANCE_SWITCH_ON);
		lrg_entity3d_add_component (dog, LRG_COMPONENT (body));
		lrg_entity3d_add_component (dog, LRG_COMPONENT (wet[w]));
		lrg_entity3d_add_component (dog, LRG_COMPONENT (weight[w]));
		lrg_world3d_add_entity (worlds[w], dog);
	}
	for (i = 0; i < 10; i++)
		lrg_world3d_step (worlds[0], 1.0f / 30.0f);
	g_assert_cmpfloat (lrg_coat_water_component_splash (wet[0], at, 0.2, 0.3, 4.0), >, 0.2);
	for (i = 0; i < 30; i++)
		lrg_world3d_step (worlds[0], 1.0f / 30.0f);
	g_assert_nonnull (lrg_saveable_get_save_id (LRG_SAVEABLE (wet[0])));
	lrg_save_context_begin_section (out, "coat");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (wet[0]), out, &error));
	lrg_save_context_end_section (out);
	lrg_save_context_begin_section (out, "weight");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (weight[0]), out, &error));
	lrg_save_context_end_section (out);
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	/* before the other one has a coat at all */
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (in, "coat"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (wet[1]), in, &error));
	lrg_save_context_leave_section (in);
	g_assert_true (lrg_save_context_enter_section (in, "weight"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (weight[1]), in, &error));
	lrg_save_context_leave_section (in);
	lrg_coat_water_get_totals (lrg_coat_water_component_get_water (wet[0]), &a);
	g_assert_cmpfloat (a.mass, >, 0.05);
	for (i = 0; i < 2; i++)
		lrg_world3d_step (worlds[1], 1.0f / 30.0f);
	g_assert_nonnull (lrg_coat_water_component_get_water (wet[1]));
	lrg_coat_water_get_totals (lrg_coat_water_component_get_water (wet[1]), &b);
	g_assert_cmpfloat_with_epsilon (a.mass, b.mass, 0.03 * a.mass);
	g_object_get (weight[1], "load", &load, NULL);
	g_assert_cmpfloat_with_epsilon (load, b.mass, 0.03 * a.mass);
	for (w = 0; w < 2; w++)
	{
		g_object_unref (wet[w]);
		g_object_unref (weight[w]);
		g_object_unref (worlds[w]);
	}
}

typedef struct
{
	LrgWorld3D         *world;
	LrgWorld3DRenderer *renderer;
	LrgCamera3D        *camera;
	LrgGroomComponent  *fur;
} Scene;

static void
scene_open (Scene              *s,
            const LrgMeshData  *back,
            LrgGroomCoat       *coat,
            LrgGroomDetail      detail)
{
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)              sun = lrg_entity3d_new ();
	g_autoptr(LrgMeshData)              skin = lrg_mesh_data_copy (back);
	g_autoptr(LrgMeshRendererComponent) body = NULL;
	g_autoptr(LrgLightComponent)        light = lrg_light_component_new_with_kind (LRG_LIGHT3D_DIRECTIONAL);
	g_autoptr(GrlColor)                 background = grl_color_new (90, 110, 130, 255);
	g_autoptr(GrlColor)                 ambient = grl_color_new (120, 125, 135, 255);
	const gfloat                        turn[3] = { -0.9f, 0.9f, 0.0f };

	lrg_groom_coat_tint_skin (coat, skin);
	body = lrg_mesh_renderer_component_new_mesh_data (skin);
	s->world = lrg_world3d_new ();
	s->renderer = lrg_world3d_renderer_new ();
	s->camera = lrg_camera3d_new ();
	s->fur = lrg_groom_component_new (coat);
	g_object_set (s->fur, "best-detail", detail, "card-distance", 100.0f, "simple-distance", 100.0f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (s->fur));
	lrg_world3d_add_entity (s->world, entity);
	lrg_light_component_set_intensity (light, 3.0f);
	lrg_entity3d_set_rotation_euler (sun, turn);
	lrg_entity3d_add_component (sun, LRG_COMPONENT (light));
	lrg_world3d_add_entity (s->world, sun);
	lrg_camera3d_set_position_xyz (s->camera, 0.1f, 0.62f, 0.62f);
	lrg_camera3d_set_target_xyz (s->camera, 0.0f, -0.02f, 0.02f);
	lrg_camera3d_set_fovy (s->camera, 32.0f);
	lrg_world3d_renderer_set_background (s->renderer, background);
	lrg_world3d_renderer_set_ambient (s->renderer, ambient);
	lrg_world3d_renderer_set_flags (s->renderer, LRG_WORLD3D_RENDER_FLAG_CLEAR | LRG_WORLD3D_RENDER_FLAG_SHADOWS);
}

static Image
scene_shoot (Scene       *s,
             const gchar *name)
{
	const gchar    *dir = g_getenv ("LRG_TEST_GROOM_SHOTS");
	RenderTexture2D screen = LoadRenderTexture (W * 2, H * 2);
	Image           image;

	BeginDrawing ();
	BeginTextureMode (screen);
	lrg_world3d_renderer_render (s->renderer, s->world, s->camera, NULL, W * 2, H * 2);
	EndTextureMode ();
	EndDrawing ();
	image = LoadImageFromTexture (screen.texture);
	ImageFlipVertical (&image);
	ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	ImageResize (&image, W, H);
	if (dir != NULL)
	{
		g_autofree gchar *path = g_strdup_printf ("%s/wet-%s.png", dir, name);

		g_assert_true (ExportImage (image, path));
	}
	UnloadRenderTexture (screen);
	return image;
}

static void
scene_close (Scene *s)
{
	lrg_world3d_renderer_release (s->renderer);
	g_object_unref (s->fur);
	g_object_unref (s->camera);
	g_object_unref (s->renderer);
	g_object_unref (s->world);
}

static gdouble
brightness (Image image,
            gint  x0,
            gint  x1)
{
	const guint8 *px = (const guint8 *) image.data;
	gdouble       sum = 0.0;
	gint          x, y, n = 0;

	for (y = H / 3; y < 2 * H / 3; y++)
		for (x = x0; x < x1; x++, n++)
			sum += px[(y * W + x) * 4] + px[(y * W + x) * 4 + 1] + px[(y * W + x) * 4 + 2];
	return sum / (3.0 * n);
}

static void
test_gpu_wet (void)
{
	static const struct
	{
		LrgGroomKind kind;
		const gchar *material;
		gfloat       length;
	} all[] = {
		{ LRG_GROOM_KIND_FUR, "dog-coat", 0.03f }, { LRG_GROOM_KIND_HAIR, "human-hair", 0.2f }, { LRG_GROOM_KIND_FEATHERS, "duck-feathers", 0.05f }
	};
	const gfloat           left[3] = { -0.18f, 0.0f, 0.0f };
	g_autoptr(LrgMeshData) back = NULL;
	guint                  k, i;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	back = new_back ();
	for (k = 0; k < G_N_ELEMENTS (all); k++)
	{
		const LrgGroomDetail detail = k == 0 ? LRG_GROOM_DETAIL_FULL : LRG_GROOM_DETAIL_CARD;

		{
			g_autoptr(LrgGroomCoat) coat = grow (back, all[k].kind, all[k].length);
			g_autoptr(LrgCoatWater) water = wets (back, all[k].material, 1024);
			g_autofree gchar       *dry_name = g_strdup_printf ("%s-dry", all[k].material);
			Scene                   s;
			Image                   before, plain, after;
			gdouble                 differs = 0.0;
			gsize                   sent, whole;

			scene_open (&s, back, coat, detail);
			plain = scene_shoot (&s, "plain");
			lrg_groom_component_set_water (s.fur, water);
			before = scene_shoot (&s, dry_name);
			/* dry, with water that could come, it looks the same */
			for (i = 0; i < W * H * 4; i++)
				differs += abs (((guint8 *) plain.data)[i] - ((guint8 *) before.data)[i]);
			g_test_message ("%s: dry with water differs by %.3f of 255", all[k].material, differs / (W * H * 4));
			g_assert_cmpfloat (differs / (W * H * 4), <, 1.0);
			(void) lrg_groom_component_get_sent (s.fur, NULL);
			if (k == 2)
				lrg_coat_water_wash (water, left, 0.2, 1.0);
			(void) lrg_coat_water_splash (water, left, 0.2, 0.4, 4.0);
			for (i = 0; i < 30; i++)
				lrg_coat_water_advance (water, 0.1);
			after = scene_shoot (&s, all[k].material);
			sent = lrg_groom_component_get_sent (s.fur, &whole);
			g_test_message ("%s: %" G_GSIZE_FORMAT " of %" G_GSIZE_FORMAT " kB sent", all[k].material, sent / 1024, whole / 1024);
			g_assert_cmpuint (sent, >, 0);
			g_assert_cmpfloat ((gdouble) sent, <, 0.8 * whole);
			g_assert_cmpfloat (brightness (after, W / 8, 3 * W / 8), <, 0.93 * brightness (before, W / 8, 3 * W / 8));
			g_assert_cmpfloat_with_epsilon (brightness (after, 3 * W / 4, 7 * W / 8), brightness (before, 3 * W / 4, 7 * W / 8), 6.0);
			/* nothing changes: nothing is sent */
			UnloadImage (scene_shoot (&s, "again"));
			g_assert_cmpuint (lrg_groom_component_get_sent (s.fur, NULL), ==, 0);
			UnloadImage (before);
			UnloadImage (plain);
			UnloadImage (after);
			scene_close (&s);
		}
	}
}

/* shears: the same coat but for a strip that is cut short */
static void
test_gpu_patch (void)
{
	g_autoptr(LrgMeshData)   back = NULL;
	g_autoptr(LrgGroomCoat)  coat = NULL;
	g_autoptr(LrgGroomCoat)  cut = NULL;
	g_autoptr(LrgGroomCoat)  other = NULL;
	g_autoptr(LrgGroom)      groom = NULL;
	g_autoptr(LrgGroomLayer) layer = NULL;
	g_autoptr(LrgGroomShape) shears = NULL;
	const gfloat             middle[3] = { 0.1f, 0.0f, 0.0f };
	Scene                    s;
	Image                    a, b, c;
	gsize                    sent, whole;
	gint64                   start;
	gdouble                  differs = 0.0;
	guint                    i;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	back = new_back ();
	groom = lrg_groom_new ("back");
	layer = lrg_groom_layer_new ("coat", LRG_GROOM_KIND_FUR);
	lrg_groom_layer_scale (layer, 0.2f);
	g_object_set (layer, "length", 0.05f, "count", 24000, "width", 0.0006f, "skin-offset", 0.001f, NULL);
	lrg_groom_add_layer (groom, layer);
	coat = lrg_groom_grow (groom, back, NULL);
	shears = lrg_groom_shape_new_sphere (middle[0], 0.09f, 0.0f, 0.08f);
	lrg_groom_layer_add_trim (layer, shears);
	cut = lrg_groom_grow (groom, back, NULL);
	g_object_set (layer, "count", 100, NULL);
	other = lrg_groom_grow (groom, back, NULL);

	scene_open (&s, back, coat, LRG_GROOM_DETAIL_FULL);
	a = scene_shoot (&s, "uncut");
	g_assert_false (lrg_groom_component_set_patch (s.fur, other, middle, 0.12f));
	/* the first time all of it is laid out */
	g_assert_true (lrg_groom_component_set_patch (s.fur, coat, middle, 0.12f));
	UnloadImage (scene_shoot (&s, "laid"));
	(void) lrg_groom_component_get_sent (s.fur, NULL);
	start = g_get_monotonic_time ();
	g_assert_true (lrg_groom_component_set_patch (s.fur, cut, middle, 0.12f));
	start = g_get_monotonic_time () - start;
	b = scene_shoot (&s, "cut");
	sent = lrg_groom_component_get_sent (s.fur, &whole);
	g_test_message ("a cut: %" G_GSIZE_FORMAT " of %" G_GSIZE_FORMAT " kB sent, %.1f ms", sent / 1024, whole / 1024, start / 1000.0);
	g_assert_cmpuint (sent, >, 0);
	g_assert_cmpfloat ((gdouble) sent, <, 0.35 * whole);
	/* and it is what the whole new coat looks like */
	lrg_groom_component_set_coat (s.fur, coat);
	lrg_groom_component_set_coat (s.fur, cut);
	c = scene_shoot (&s, "cut-whole");
	for (i = 0; i < W * H * 4; i++)
		differs += abs (((guint8 *) b.data)[i] - ((guint8 *) c.data)[i]);
	g_assert_cmpfloat (differs / (W * H * 4), <, 1.0);
	UnloadImage (a);
	UnloadImage (b);
	UnloadImage (c);
	scene_close (&s);
}

/* hair that swings on the card: at rest the same picture, in the wind another one */
/* the skin below wet hair gets dark, the skin of a dry coat has nothing on it */
static void
test_gpu_skin (void)
{
	g_autoptr(LrgMeshData)  back = NULL;
	g_autoptr(LrgGroomCoat) coat = NULL;
	g_autoptr(LrgCoatWater) water = NULL;
	Scene                   s;
	LrgEntity3D            *entity, *damp;
	guint                   i;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	back = new_back ();
	coat = grow (back, LRG_GROOM_KIND_HAIR, 0.1f);
	scene_open (&s, back, coat, LRG_GROOM_DETAIL_CARD);
	entity = lrg_component_get_entity (LRG_COMPONENT (s.fur));
	water = wets (back, "human-hair", 256);
	lrg_groom_component_set_water (s.fur, water);
	for (i = 0; i < 30; i++)
		lrg_world3d_step (s.world, 1.0f / 60.0f);
	g_assert_null (lrg_entity3d_find_child (entity, "condition", FALSE));
	(void) lrg_coat_water_splash (water, NULL, 0.0, 1.0, 4.0);
	lrg_coat_water_advance (water, 0.1);
	for (i = 0; i < 30; i++)
		lrg_world3d_step (s.world, 1.0f / 60.0f);
	damp = lrg_entity3d_find_child (entity, "condition", FALSE);
	g_assert_nonnull (damp);
	g_assert_true (lrg_entity3d_get_active (damp));
	/* the hair away: the picture of the skin alone, wet and dry */
	{
		Image   wet, dry;
		gdouble sum[2] = { 0.0, 0.0 };

		lrg_component_set_enabled (LRG_COMPONENT (s.fur), FALSE);
		wet = scene_shoot (&s, "skin-wet");
		lrg_entity3d_set_active (damp, FALSE);
		dry = scene_shoot (&s, "skin-dry");
		for (i = 0; i < W * H * 4; i++)
		{
			sum[0] += ((const guint8 *) wet.data)[i];
			sum[1] += ((const guint8 *) dry.data)[i];
		}
		g_test_message ("skin: %.2f of 255 wet, %.2f dry", sum[0] / (W * H * 4), sum[1] / (W * H * 4));
		g_assert_cmpfloat (sum[0], <, 0.98 * sum[1]);
		lrg_component_set_enabled (LRG_COMPONENT (s.fur), TRUE);
		UnloadImage (wet);
		UnloadImage (dry);
	}
	/* and it goes with the water */
	lrg_groom_component_set_water (s.fur, NULL);
	g_assert_null (lrg_entity3d_find_child (entity, "condition", FALSE));
	scene_close (&s);
}

static void
test_gpu_swing (void)
{
	g_autoptr(LrgMeshData)  back = NULL;
	g_autoptr(LrgGroomCoat) coat = NULL;
	Scene                   s;
	Image                   pictures[4];
	gdouble                 differs[3] = { 0.0, 0.0, 0.0 };
	guint                   i, k;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	back = new_back ();
	coat = grow (back, LRG_GROOM_KIND_HAIR, 0.2f);
	scene_open (&s, back, coat, LRG_GROOM_DETAIL_CARD);
	g_object_set (s.fur, "motion-response", 0.0f, NULL);
	pictures[0] = scene_shoot (&s, "swing-off");
	lrg_world3d_step (s.world, 1.0f / 60.0f);
	g_assert_null (lrg_groom_component_get_motion (s.fur));
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (s.world)), "strands", LRG_SUBSTANCE_SWITCH_ON);
	for (i = 0; i < 5; i++)
		lrg_world3d_step (s.world, 1.0f / 60.0f);
	g_assert_nonnull (lrg_groom_component_get_motion (s.fur));
	pictures[1] = scene_shoot (&s, "swing-rest");
	/* as wind = 1 does */
	lrg_groom_component_set_wind (s.fur, 0.0f, 0.0f, -1.0f);
	for (i = 0; i < 60; i++)
		lrg_world3d_step (s.world, 1.0f / 60.0f);
	pictures[2] = scene_shoot (&s, "swing-wind");
	/* the processor makes the same of it: where there is hair in one picture and none in the
	 * other.  A coat on the card whose strands all follow one guide looks like hair, too */
	{
		LrgGroomMotion                      *motion = lrg_groom_component_get_motion (s.fur);
		g_autoptr(LrgMeshData)               mesh = lrg_groom_coat_layer_to_mesh (coat, 0, LRG_GROOM_DETAIL_FULL);
		g_autoptr(LrgMeshRendererComponent)  moved = NULL;
		Image                                bare, card, processor;
		guint                                either = 0, one = 0;

		g_object_set (s.fur, "best-detail", LRG_GROOM_DETAIL_FULL, NULL);
		/* a picture shows the last step that is ready and waits for none: here both are to show the same one */
		(void) lrg_groom_motion_get_shifts (motion, &i, &k);
		card = scene_shoot (&s, "swing-card");
		lrg_component_set_enabled (LRG_COMPONENT (s.fur), FALSE);
		bare = scene_shoot (&s, "swing-bare");
		g_assert_true (lrg_groom_motion_move_mesh (motion, mesh, LRG_GROOM_DETAIL_FULL, 1.0f));
		moved = lrg_mesh_renderer_component_new_mesh_data (mesh);
		lrg_entity3d_add_component (lrg_component_get_entity (LRG_COMPONENT (s.fur)), LRG_COMPONENT (moved));
		processor = scene_shoot (&s, "swing-processor");
		lrg_component_set_enabled (LRG_COMPONENT (moved), FALSE);
		lrg_component_set_enabled (LRG_COMPONENT (s.fur), TRUE);
		g_object_set (s.fur, "best-detail", LRG_GROOM_DETAIL_CARD, NULL);
		for (i = 0; i < W * H; i++)
		{
			const guint8 *b = (const guint8 *) bare.data + i * 4, *c = (const guint8 *) card.data + i * 4, *p = (const guint8 *) processor.data + i * 4;
			const gboolean in_card = abs (c[0] - b[0]) + abs (c[1] - b[1]) + abs (c[2] - b[2]) > 24;
			const gboolean in_processor = abs (p[0] - b[0]) + abs (p[1] - b[1]) + abs (p[2] - b[2]) > 24;

			/* against the sky; the skin has the colour of the hair */
			if (memcmp (b, bare.data, 4) != 0)
				continue;
			either += in_card || in_processor;
			one += in_card != in_processor;
		}
		g_test_message ("of %u pixels with hair before the sky %u are on the card alone or on the processor alone", either, one);
		g_assert_cmpuint (either, >, 1000);
		g_assert_cmpuint (one * 10, <, either);
		UnloadImage (bare);
		UnloadImage (card);
		UnloadImage (processor);
	}
	/* far away it sways */
	g_object_set (s.fur, "motion-distance", 0.1f, NULL);
	lrg_groom_component_set_wind (s.fur, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < 400; i++)
		lrg_world3d_step (s.world, 1.0f / 60.0f);
	pictures[3] = scene_shoot (&s, "swing-far");
	for (k = 0; k < 3; k++)
	{
		for (i = 0; i < W * H * 4; i++)
			differs[k] += abs (((guint8 *) pictures[0].data)[i] - ((guint8 *) pictures[k + 1].data)[i]);
		differs[k] /= W * H * 4;
	}
	g_test_message ("against the coat that does not swing: at rest %.3f, in the wind %.3f, far away %.3f of 255", differs[0], differs[1], differs[2]);
	g_assert_cmpfloat (differs[0], <, 0.5);
	g_assert_cmpfloat (differs[1], >, 1.0);
	g_assert_cmpfloat (differs[2], <, 0.5);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (s.world)), "strands", LRG_SUBSTANCE_SWITCH_OFF);
	lrg_world3d_step (s.world, 1.0f / 60.0f);
	g_assert_null (lrg_groom_component_get_motion (s.fur));
	for (k = 0; k < 4; k++)
		UnloadImage (pictures[k]);
	scene_close (&s);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	if (g_getenv ("DISPLAY") != NULL && g_getenv ("WAYLAND_DISPLAY") == NULL)
	{
		SetTraceLogLevel (LOG_WARNING);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		InitWindow (W, H, "test-groom-water");
		gpu_ready = IsWindowReady ();
	}
	g_test_add_func ("/groom-water/mesh", test_mesh);
	g_test_add_func ("/groom-water/level", test_level);
	g_test_add_func ("/groom-water/save", test_save);
	g_test_add_func ("/groom-water/gpu/wet", test_gpu_wet);
	g_test_add_func ("/groom-water/gpu/patch", test_gpu_patch);
	g_test_add_func ("/groom-water/gpu/skin", test_gpu_skin);
	g_test_add_func ("/groom-water/gpu/swing", test_gpu_swing);
	return g_test_run ();
}
