/* procedural-gallery.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgProceduralTexture and LrgBackdrop, looked at from every side.
 *
 * Without options it needs no display and writes two sheets:
 *
 *   textures.png   the built-in textures on balls in a photo studio
 *   backdrops.png  the panoramas, each with a matte, a glossy and a
 *                  mirroring ball lit by it
 *
 * With --engine it draws the balls as meshes with LrgWorld3DRenderer
 * instead: material maps made by lrg_procedural_texture_save_material(),
 * the backdrop as environment and its sun as the shadow-casting light.
 *
 * Run:   ./build/release/examples/procedural-gallery --out shots
 *        build-aux/xrun.sh ./build/release/examples/procedural-gallery --engine --out shots
 */

#include <libregnum.h>
#include <raylib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#define BLURS (7)

static const gchar *const texture_names[] = {
	"felt", "ribbon", "bill", "feather", "skin", "metal", "stone", "wood"
};

/* ==========================================================================
 * Light from a panorama, on the CPU
 * ========================================================================== */

typedef struct
{
	LrgHdrImage *blur[BLURS];   /* each a quarter of the pixels of the last */
	gfloat       sh[LRG_ENVIRONMENT_SH_FLOATS];
	gfloat       sun[3];        /* towards it */
	gfloat       sun_color[3];
} Light;

static void
light_init (Light       *light,
            LrgBackdrop *backdrop,
            guint        width)
{
	g_autoptr(LrgEnvironment) environment = lrg_backdrop_create_environment (backdrop, width);
	guint i;

	light->blur[0] = g_object_ref (lrg_environment_get_equirect (environment));
	for (i = 1; i < BLURS; i++)
		light->blur[i] = lrg_hdr_image_resize (light->blur[i - 1],
		                                       lrg_hdr_image_get_width (light->blur[i - 1]) / 2,
		                                       lrg_hdr_image_get_height (light->blur[i - 1]) / 2);
	lrg_environment_compute_sh (environment, 64, light->sh);
	lrg_backdrop_get_sun_direction (backdrop, light->sun);
	lrg_backdrop_get_sun_color (backdrop, light->sun_color);
}

static void
light_clear (Light *light)
{
	guint i;

	for (i = 0; i < BLURS; i++)
		g_clear_object (&light->blur[i]);
}

static gfloat
dot (const gfloat *a,
     const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void
shade (const Light               *light,
       const LrgProceduralSample *surface,
       const gfloat              *n,
       const gfloat              *v,
       gfloat                    *out)
{
	gfloat f0[3];
	gfloat r[3];
	gfloat a[3];
	gfloat b[3];
	gfloat h[3];
	gfloat diffuse[3];
	gfloat nv = MAX (dot (n, v), 0.0f);
	gfloat nl = MAX (dot (n, light->sun), 0.0f);
	gfloat rough = MAX (surface->roughness, 0.04f);
	gfloat level = MIN (sqrtf (rough) * BLURS * 0.95f, BLURS - 1.001f);
	gfloat fresnel = powf (1.0f - nv, 5.0f) * (1.0f - 0.7f * rough);
	gfloat a2 = rough * rough * rough * rough;
	gfloat nh;
	gfloat len;
	gfloat lobe;
	guint i = (guint) level;
	guint c;

	for (c = 0; c < 3; c++)
	{
		r[c] = 2.0f * nv * n[c] - v[c];
		h[c] = light->sun[c] + v[c];
		f0[c] = 0.04f + (surface->color[c] - 0.04f) * surface->metallic;
	}
	len = sqrtf (dot (h, h));
	nh = len > 0.0f ? MAX (dot (n, h) / len, 0.0f) : 0.0f;
	lobe = nh * nh * (a2 - 1.0f) + 1.0f;
	/* the engine's scale: a white surface facing the sun has its colour */
	lobe = MIN (a2 / (lobe * lobe) * 0.25f / MAX (0.3f, nv), 40.0f);
	lrg_environment_sh_irradiance (light->sh, n, diffuse);
	lrg_hdr_image_sample_direction (light->blur[i], r, a);
	lrg_hdr_image_sample_direction (light->blur[i + 1], r, b);
	for (c = 0; c < 3; c++)
	{
		gfloat spec = f0[c] + (1.0f - f0[c]) * fresnel;
		gfloat mirror = a[c] + (b[c] - a[c]) * (level - i);

		out[c] = surface->emission[c] +
		         (1.0f - surface->metallic) * surface->color[c] * (1.0f - spec) *
		         (diffuse[c] * surface->occlusion + light->sun_color[c] * nl) +
		         spec * (mirror * surface->occlusion + light->sun_color[c] * nl * lobe);
	}
}

/* a ball of radius @radius seen from +Z, over what the canvas holds */
static void
draw_ball (LrgHdrCanvas         *canvas,
           const Light          *light,
           LrgProceduralTexture *texture,
           const LrgProceduralSample *plain,
           gfloat                cx,
           gfloat                cy,
           gfloat                radius)
{
	gint x;
	gint y;
	gint s;

	for (y = (gint) (cy - radius) - 1; y <= (gint) (cy + radius) + 1; y++)
		for (x = (gint) (cx - radius) - 1; x <= (gint) (cx + radius) + 1; x++)
		{
			gfloat sum[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			guint c;

			for (s = 0; s < 4; s++)
			{
				const gfloat v[3] = { 0.0f, 0.0f, 1.0f };
				gfloat px = (x + (s % 2 + 0.5f) / 2.0f - cx) / radius;
				gfloat py = (cy - (y + (s / 2 + 0.5f) / 2.0f)) / radius;
				gfloat r2 = px * px + py * py;
				LrgProceduralPoint point;
				LrgProceduralSample surface;
				gfloat n[3];
				gfloat rgb[3];

				if (r2 >= 1.0f)
					continue;
				lrg_procedural_point_init (&point);
				point.normal[0] = px;
				point.normal[1] = py;
				point.normal[2] = sqrtf (1.0f - r2);
				memcpy (n, point.normal, sizeof (n));
				/* half a unit wide, so a texture made for one unit fits */
				for (c = 0; c < 3; c++)
					point.position[c] = 0.5f * point.normal[c];
				memcpy (point.view_dir, v, sizeof (v));
				point.uv[0] = 0.5f + atan2f (n[0], n[2]) / (gfloat) G_PI;
				point.uv[1] = acosf (n[1]) / (gfloat) G_PI;
				point.curvature = 2.0f;
				/* the pixel stretches towards the rim */
				point.footprint = 0.5f / radius / 2.0f / MAX (n[2], 0.15f);
				point.uv_footprint = 0.7f * point.footprint;
				point.dpdu[0] = 0.5f * (gfloat) G_PI * n[2];
				point.dpdu[2] = -0.5f * (gfloat) G_PI * n[0];
				point.dpdv[1] = -0.5f * (gfloat) G_PI * sqrtf (1.0f - py * py);
				if (texture != NULL)
				{
					lrg_procedural_texture_evaluate (texture, &point, &surface, NULL);
					lrg_procedural_texture_evaluate_normal (texture, &point, n, NULL);
				}
				else
					surface = *plain;
				shade (light, &surface, n, v, rgb);
				for (c = 0; c < 3; c++)
					sum[c] += rgb[c];
				sum[3] += 1.0f;
			}
			if (sum[3] > 0.0f)
				lrg_hdr_canvas_blend_over (canvas, x, y, sum[0] / sum[3], sum[1] / sum[3], sum[2] / sum[3],
				                           sum[3] / 4.0f);
		}
}

static gboolean
save (LrgHdrCanvas *canvas,
      const gchar  *directory,
      const gchar  *name)
{
	g_autoptr(GrlImage) image = lrg_hdr_canvas_to_image (canvas, LRG_TONEMAP_OPERATOR_ACES, 0.0f, TRUE);
	g_autofree gchar *path = g_build_filename (directory, name, NULL);

	if (image == NULL || !grl_image_export (image, path))
	{
		g_printerr ("could not write %s\n", path);
		return FALSE;
	}
	g_print ("%s\n", path);
	return TRUE;
}

static gboolean
draw_textures (const gchar *directory,
               guint        tile)
{
	g_autoptr(LrgHdrCanvas) canvas = lrg_hdr_canvas_new (tile * 4, tile * 2);
	g_autoptr(LrgBackdrop) studio = lrg_backdrop_new (LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_STUDIO);
	Light light;
	guint i;

	light_init (&light, studio, 1024);
	lrg_hdr_canvas_clear (canvas, 0.09f, 0.09f, 0.095f, 1.0f);
	for (i = 0; i < G_N_ELEMENTS (texture_names); i++)
	{
		g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset ((LrgProceduralPreset) i);

		draw_ball (canvas, &light, texture, NULL, (i % 4 + 0.5f) * tile, (i / 4 + 0.5f) * tile, 0.46f * tile);
	}
	light_clear (&light);
	return save (canvas, directory, "textures.png");
}

static gboolean
draw_backdrops (const gchar *directory,
                guint        height)
{
	static const struct
	{
		LrgBackdropSky     sky;
		LrgBackdropScenery scenery;
		gfloat             hour;
	} shots[] = {
		{ LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_NONE, LRG_BACKDROP_AUTO },
		{ LRG_BACKDROP_SKY_CLOUDY, LRG_BACKDROP_SCENERY_FOREST, LRG_BACKDROP_AUTO },
		{ LRG_BACKDROP_SKY_CLOUDY, LRG_BACKDROP_SCENERY_MEADOW, 16.0f },
		{ LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_MOUNTAINS, LRG_BACKDROP_AUTO },
		{ LRG_BACKDROP_SKY_CLOUDY, LRG_BACKDROP_SCENERY_CITY, 14.0f },
		{ LRG_BACKDROP_SKY_SUNSET, LRG_BACKDROP_SCENERY_WATERSIDE, LRG_BACKDROP_AUTO },
		{ LRG_BACKDROP_SKY_OVERCAST, LRG_BACKDROP_SCENERY_WATERSIDE, LRG_BACKDROP_AUTO },
		{ LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_STUDIO, LRG_BACKDROP_AUTO }
	};
	const guint width = height * 2;
	g_autoptr(LrgHdrCanvas) canvas = lrg_hdr_canvas_new (width * 2, height * 4);
	gfloat *to = lrg_hdr_canvas_get_data (canvas, NULL);
	guint i;
	guint x;
	guint y;

	for (i = 0; i < G_N_ELEMENTS (shots); i++)
	{
		g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (shots[i].sky, shots[i].scenery);
		LrgProceduralSample plain;
		const gfloat *from;
		guint left = i % 2 * width;
		guint top = i / 2 * height;
		Light light;

		lrg_backdrop_set_time_of_day (backdrop, shots[i].hour);
		light_init (&light, backdrop, width);
		from = lrg_hdr_image_get_data (light.blur[0], NULL);
		for (y = 0; y < height; y++)
			for (x = 0; x < width; x++)
			{
				gfloat *pixel = to + (((gsize) top + y) * width * 2 + left + x) * 4;

				memcpy (pixel, from + ((gsize) y * width + x) * 3, 3 * sizeof (gfloat));
				pixel[3] = 1.0f;
			}
		memset (&plain, 0, sizeof (plain));
		plain.occlusion = 1.0f;
		plain.color[0] = plain.color[1] = plain.color[2] = 0.7f;
		plain.roughness = 1.0f;
		draw_ball (canvas, &light, NULL, &plain, left + width * 0.32f, top + height * 0.76f, height * 0.18f);
		plain.color[0] = 0.45f;
		plain.color[1] = plain.color[2] = 0.03f;
		plain.roughness = 0.15f;
		draw_ball (canvas, &light, NULL, &plain, left + width * 0.5f, top + height * 0.76f, height * 0.18f);
		plain.color[0] = plain.color[1] = plain.color[2] = 0.95f;
		plain.roughness = 0.0f;
		plain.metallic = 1.0f;
		draw_ball (canvas, &light, NULL, &plain, left + width * 0.68f, top + height * 0.76f, height * 0.18f);
		light_clear (&light);
	}
	return save (canvas, directory, "backdrops.png");
}

/* ==========================================================================
 * The engine's renderer
 * ========================================================================== */

/* a ball with uv, @segments around */
static LrgMeshData *
make_ball (guint  segments,
           gfloat radius)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint rings = segments / 2;
	guint x;
	guint y;

	for (y = 0; y <= rings; y++)
		for (x = 0; x <= segments; x++)
		{
			gfloat a = 2.0f * (gfloat) G_PI * x / segments;
			gfloat b = (gfloat) G_PI * y / rings;
			gfloat n[3];
			gfloat uv[2];
			guint v;

			n[0] = sinf (b) * sinf (a);
			n[1] = cosf (b);
			n[2] = sinf (b) * cosf (a);
			uv[0] = 2.0f * x / segments;
			uv[1] = (gfloat) y / rings;
			v = lrg_mesh_data_add_vertex (mesh, radius * n[0], radius * n[1], radius * n[2]);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, v, n);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
		}
	for (y = 0; y < rings; y++)
		for (x = 0; x < segments; x++)
		{
			guint a = y * (segments + 1) + x;

			lrg_mesh_data_add_quad (mesh, a, a + segments + 1, a + segments + 2, a + 1);
		}
	return mesh;
}

static void
add_mesh (LrgWorld3D        *world,
          const LrgMeshData *mesh,
          LrgMaterial       *material,
          gfloat             x,
          gfloat             y,
          gfloat             z)
{
	LrgMeshRendererComponent *renderer = lrg_mesh_renderer_component_new_mesh_data (mesh);
	LrgEntity3D *entity = lrg_entity3d_new ();
	const gfloat at[3] = { x, y, z };

	lrg_mesh_renderer_component_set_material (renderer, G_OBJECT (material));
	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (renderer));
	lrg_world3d_add_entity (world, entity);
	g_object_unref (renderer);
	g_object_unref (entity);
}

static gboolean
draw_engine (const gchar        *directory,
             LrgBackdropSky      sky,
             LrgBackdropScenery  scenery)
{
	const gint width = 1920;
	const gint height = 1080;
	LrgEngine *engine = lrg_engine_get_default ();
	g_autoptr(GrlWindow) window = NULL;
	g_autoptr(LrgWorld3D) world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (sky, scenery);
	g_autoptr(LrgEnvironment) environment = NULL;
	g_autoptr(LrgCamera3D) camera = NULL;
	g_autoptr(GrlRenderTexture) target = NULL;
	g_autoptr(GrlTexture) picture = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(LrgLightComponent) sun = NULL;
	g_autoptr(LrgEntity3D) sun_entity = NULL;
	g_autoptr(LrgMeshData) ball = make_ball (96, 0.5f);
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = g_build_filename (directory, "engine.png", NULL);
	guint i;

	if (!lrg_engine_startup (engine, &error))
	{
		g_printerr ("%s\n", error->message);
		return FALSE;
	}
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	window = grl_window_new (320, 240, "procedural gallery");
	world = lrg_world3d_new ();
	for (i = 0; i < G_N_ELEMENTS (texture_names); i++)
	{
		g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset ((LrgProceduralPreset) i);
		g_autoptr(LrgMaterial) material = NULL;

		lrg_procedural_texture_set_tileable (texture, TRUE);
		material = lrg_procedural_texture_save_material (texture, directory, 1024, 1024, &error);
		if (material == NULL)
		{
			g_printerr ("%s\n", error->message);
			return FALSE;
		}
		add_mesh (world, ball, material, (i % 4 - 1.5f) * 1.15f, 0.5f, (i / 4) * 1.25f - 0.6f);
	}
	/* a stone floor painted into the vertices of a grid */
	{
		g_autoptr(LrgProceduralTexture) stone = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_STONE);
		g_autoptr(LrgMeshData) floor_mesh = lrg_mesh_data_new ();
		g_autoptr(LrgMaterial) material = lrg_material_new ();
		const guint n = 220;
		guint x;
		guint z;

		for (z = 0; z <= n; z++)
			for (x = 0; x <= n; x++)
				lrg_mesh_data_add_vertex (floor_mesh, (x / (gfloat) n - 0.5f) * 7.0f, 0.0f,
				                          (z / (gfloat) n - 0.5f) * 5.0f);
		for (z = 0; z < n; z++)
			for (x = 0; x < n; x++)
				lrg_mesh_data_add_quad (floor_mesh, z * (n + 1) + x, (z + 1) * (n + 1) + x,
				                        (z + 1) * (n + 1) + x + 1, z * (n + 1) + x + 1);
		if (!lrg_procedural_texture_apply_to_mesh (stone, floor_mesh, 0.0f, FALSE, &error) ||
		    !lrg_procedural_texture_displace_mesh (stone, floor_mesh, 0.0f, 1.0f, &error))
		{
			g_printerr ("%s\n", error->message);
			return FALSE;
		}
		lrg_mesh_data_compute_normals (floor_mesh, 180.0f);
		lrg_material_set_base_color (material, 1.0f, 1.0f, 1.0f, 1.0f);
		lrg_material_set_metallic (material, 0.0f);
		lrg_material_set_roughness (material, 0.9f);
		add_mesh (world, floor_mesh, material, 0.0f, 0.0f, 0.0f);
	}

	sun_entity = lrg_entity3d_new_with_name ("Sun");
	sun = lrg_light_component_new ();
	lrg_entity3d_add_component (sun_entity, LRG_COMPONENT (sun));
	lrg_backdrop_apply_to_light (backdrop, sun);
	lrg_light_component_set_cast_shadows (sun, TRUE);
	lrg_world3d_add_entity (world, sun_entity);

	environment = lrg_backdrop_create_environment (backdrop, 4096);
	lrg_environment_set_resolution (environment, 1024);
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_fallback_sun (renderer, FALSE);
	lrg_world3d_renderer_set_environment (renderer, environment);
	lrg_world3d_renderer_set_flags (renderer, LRG_WORLD3D_RENDER_FLAG_SHADOWS | LRG_WORLD3D_RENDER_FLAG_SKY |
	                                          LRG_WORLD3D_RENDER_FLAG_CLEAR);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_position_xyz (camera, 0.0f, 1.9f, 5.4f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.55f, 0.0f);
	lrg_camera3d_set_fovy (camera, 36.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);
	if (!lrg_world3d_renderer_bake_environment (renderer, &error))
	{
		g_printerr ("environment: %s\n", error->message);
		return FALSE;
	}
	target = grl_render_texture_new (width, height);
	/* the maps load during the first frame */
	for (i = 0; i < 2; i++)
	{
		grl_window_begin_drawing (window);
		lrg_world3d_renderer_render (renderer, world, camera, target, width, height);
		grl_window_end_drawing (window);
	}
	picture = grl_render_texture_get_texture (target);
	image = grl_texture_to_image (picture);
	grl_image_flip_vertical (image);
	if (!grl_image_export (image, path))
	{
		g_printerr ("could not write %s\n", path);
		return FALSE;
	}
	g_print ("%s\n", path);
	lrg_world3d_renderer_release (renderer);
	/* before the window goes, which has what they are made of */
	g_clear_object (&picture);
	g_clear_object (&target);
	g_clear_object (&renderer);
	g_clear_object (&world);
	lrg_engine_shutdown (engine);
	return TRUE;
}

/* a nick of an enumeration, or a message and FALSE */
static gboolean
parse_nick (GType        type,
            const gchar *nick,
            gint        *out)
{
	g_autoptr(GEnumClass) klass = g_type_class_ref (type);
	GEnumValue *value = g_enum_get_value_by_nick (klass, nick);
	guint i;

	if (value != NULL)
	{
		*out = value->value;
		return TRUE;
	}
	g_printerr ("%s: expected one of", nick);
	for (i = 0; i < klass->n_values; i++)
		g_printerr (" %s", klass->values[i].value_nick);
	g_printerr ("\n");
	return FALSE;
}

int
main (int    argc,
      char **argv)
{
	static gchar *opt_out = NULL;
	static gchar *opt_sky = NULL;
	static gchar *opt_scenery = NULL;
	static gint opt_size = 480;
	static gboolean opt_engine = FALSE;
	static gboolean opt_license = FALSE;
	static const GOptionEntry entries[] = {
		{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &opt_out, "Directory to write to (created if missing)", "DIR" },
		{ "size", 0, 0, G_OPTION_ARG_INT, &opt_size, "Height of one picture of a sheet in pixels, 32 .. 2048 (480)", "N" },
		{ "engine", 'e', 0, G_OPTION_ARG_NONE, &opt_engine, "Draw with the engine's renderer (needs a display)", NULL },
		{ "sky", 0, 0, G_OPTION_ARG_STRING, &opt_sky, "Sky of --engine: clear cloudy overcast sunset", "SKY" },
		{ "scenery", 0, 0, G_OPTION_ARG_STRING, &opt_scenery,
		  "Scenery of --engine: none forest meadow mountains city waterside studio", "SCENERY" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Show the license", NULL },
		{ NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new ("- procedural textures and backdrops as PNG sheets");
	g_autoptr(GError) error = NULL;
	gint sky = LRG_BACKDROP_SKY_CLOUDY;
	gint scenery = LRG_BACKDROP_SCENERY_MEADOW;

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
	                                  "Examples:\n"
	                                  "  procedural-gallery --out /tmp/gallery\n"
	                                  "  procedural-gallery --out /tmp/gallery --size 960\n"
	                                  "  procedural-gallery --out /tmp/gallery --engine --sky sunset\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("%s\n", error->message);
		return 2;
	}
	if (opt_license)
	{
		g_print ("procedural-gallery - part of libregnum\n"
		         "Copyright 2026 Zach Podbielniak\n"
		         "License: AGPL-3.0-or-later <https://www.gnu.org/licenses/agpl-3.0.html>\n");
		return 0;
	}
	if ((opt_sky != NULL && !parse_nick (LRG_TYPE_BACKDROP_SKY, opt_sky, &sky)) ||
	    (opt_scenery != NULL && !parse_nick (LRG_TYPE_BACKDROP_SCENERY, opt_scenery, &scenery)))
		return 2;
	if (opt_size < 32 || opt_size > 2048)
	{
		g_printerr ("--size: expected 32 .. 2048, got %d\n", opt_size);
		return 2;
	}
	if (opt_out != NULL && g_mkdir_with_parents (opt_out, 0755) != 0)
	{
		g_printerr ("--out: cannot create %s\n", opt_out);
		return 1;
	}
	SetTraceLogLevel (LOG_WARNING);
	if (opt_engine)
		return draw_engine (opt_out != NULL ? opt_out : ".", (LrgBackdropSky) sky,
		                    (LrgBackdropScenery) scenery) ? 0 : 1;
	if (opt_out == NULL)
		opt_out = g_strdup (".");
	return draw_textures (opt_out, (guint) opt_size) && draw_backdrops (opt_out, (guint) opt_size) ? 0 : 1;
}
