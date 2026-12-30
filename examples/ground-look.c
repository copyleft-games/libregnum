/* ground-look.c - Ruts, heaps and holes, as they look
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Rolls a wheel over soils and takes pictures of what it leaves:
 *
 *   ground-look --out DIR              all pictures, 1920 by 1080
 *   ground-look --out DIR ruts-clay    one of them
 *   ground-look --self-test            draws small ones and looks whether there is anything
 *
 * Opens no window that anybody sees.
 */

#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <string.h>

#include "lrg-example-film.h"

typedef struct
{
	guint   soil;           /* LRG_GROUND_SOILS: lanes of all of them */
	gdouble slope;
	guint   layered;        /* clay is below it */
} Place;

typedef struct
{
	const gchar *name;
	const gchar *about;
	guint        soil;
	gint         what;      /* 0 ruts, 1 a heap, 2 a hole, 3 lanes, 4 in grass, 5 a wheel that spins */
	gdouble      eye[3];
	gdouble      at[3];
} Scene;

static const Scene scenes[] = {
	{ "ruts-sand", "ruts in dry sand", LRG_GROUND_SOIL_SAND, 0, { -0.6, 1.05, -2.9 }, { 0.3, -0.1, 0.4 } },
	{ "ruts-gravel", "ruts in gravel", LRG_GROUND_SOIL_GRAVEL, 0, { -0.6, 1.05, -2.9 }, { 0.3, -0.1, 0.4 } },
	{ "ruts-loam", "ruts in loam", LRG_GROUND_SOIL_LOAM, 0, { -0.6, 1.05, -2.9 }, { 0.3, -0.1, 0.4 } },
	{ "ruts-clay", "ruts in clay", LRG_GROUND_SOIL_CLAY, 0, { -0.6, 1.05, -2.9 }, { 0.3, -0.1, 0.4 } },
	{ "ruts-mud", "ruts in mud", LRG_GROUND_SOIL_MUD, 0, { -0.6, 1.05, -2.9 }, { 0.3, -0.1, 0.4 } },
	{ "ruts-snow", "ruts in snow", LRG_GROUND_SOIL_SNOW, 0, { -0.6, 1.05, -2.9 }, { 0.3, -0.1, 0.4 } },
	{ "heap", "a heap of sand on loam, and one of gravel", LRG_GROUND_SOIL_LOAM, 1, { -2.6, 1.5, -3.6 }, { 0.5, 0.25, 0.3 } },
	{ "hole", "a hole in loam over clay, with what was in it beside", LRG_GROUND_SOIL_LOAM, 2, { -1.6, 1.7, -2.6 }, { 0.3, -0.25, 0.2 } },
	{ "lanes", "one track over all six soils", LRG_GROUND_SOILS, 3, { -9.5, 3.2, -5.0 }, { 0.5, 0.0, 0.8 } },
	{ "grass", "ruts in a meadow that is drawn by a shader of its own", LRG_GROUND_SOIL_LOAM, 4, { -0.8, 1.1, -3.0 }, { 0.6, -0.1, 0.6 } },
	{ "spin", "a wheel that digs itself in, and what it throws", LRG_GROUND_SOIL_LOAM, 5, { 0.5, 0.55, -1.75 }, { -1.15, 0.25, 0.1 } },
};

static void
cover (gdouble         x,
       gdouble         z,
       LrgGroundCover *out,
       gpointer        user_data)
{
	const Place *place = user_data;
	/* not a table */
	const gdouble rise = 0.018 * sin (x * 1.3 + 0.4 * z) + 0.012 * sin (z * 2.1 - x * 0.7);

	out->surface = rise + place->slope * x;
	/* the lowest first */
	out->n_layers = 2;
	out->soils[0] = LRG_GROUND_SOIL_CLAY;
	out->thickness[0] = 0.8;
	out->thickness[1] = 0.3;
	if (place->soil == LRG_GROUND_SOILS)
		out->soils[1] = (guint) CLAMP ((gint) floor ((x + 0.12 * sin (z * 3.0) + 0.07 * sin (z * 7.7)) / 2.5 + 3.0), 0, 5);
	else
		out->soils[1] = place->soil;
	if (!place->layered)
	{
		out->n_layers = 1;
		out->soils[0] = out->soils[1];
		out->thickness[0] = 0.3;
	}
}

static void
tire (gdouble   deflection,
      gdouble  *load,
      gdouble  *length,
      gdouble  *width,
      gpointer  user_data)
{
	const gdouble radius = 0.36;

	*load = 180000.0 * deflection;
	*length = 2.0 * sqrt (MAX (2.0 * radius * deflection - deflection * deflection, 0.0));
	*width = 0.235;
}

/* Rolls a wheel with @weight N on it over the ground, @spin times as fast as it goes. */
static void
roll (LrgGround         *ground,
      LrgGroundRenderer *renderer,
      const gdouble     *from,
      const gdouble     *to,
      gdouble            weight,
      gdouble            speed,
      gdouble            spin,
      LrgGroundTread     tread,
      LrgGroundSpray    *spray)
{
	const gdouble  dt = 1.0 / 120.0;
	const gdouble  way = hypot (to[0] - from[0], to[1] - from[1]);
	const guint    n = (guint) (way / speed / dt);
	LrgGroundTrack track;
	LrgGroundWheel wheel;
	gdouble        rolled = 0.0;
	gdouble        last[2];
	gdouble        up = 0.0;
	gdouble        hub = lrg_ground_get_height (ground, from[0], from[1]) + 0.36;
	guint          i;

	memset (&track, 0, sizeof track);
	memset (&wheel, 0, sizeof wheel);
	wheel.ahead[0] = (to[0] - from[0]) / way;
	wheel.ahead[1] = (to[1] - from[1]) / way;
	wheel.radius = 0.36;
	wheel.lug = 0.008;
	last[0] = from[0];
	last[1] = from[1];
	for (i = 0; i < n; i++)
	{
		const gdouble    t = (gdouble) i / n;
		LrgGroundFooting footing;
		gboolean         on;

		wheel.hub[0] = from[0] + t * (to[0] - from[0]);
		wheel.hub[2] = from[1] + t * (to[1] - from[1]);
		wheel.hub[1] = hub;
		on = lrg_ground_feel_wheel (ground, &wheel, tire, NULL, &footing);
		/* a quarter of a car on it, without springs */
		up += ((on ? footing.load : 0.0) / (weight / 9.81) - 9.81 - up * 60.0) * dt;
		up = CLAMP (up, -1.0, 1.0);
		hub += up * dt;
		wheel.way += speed * dt;
		rolled += speed * (1.0 + spin) * dt;
		lrg_ground_roll_wheel (ground, &wheel, on ? &footing : NULL, -spin * speed, 0.0, dt, &track);
		if (on)
		{
			const gdouble here[2] = { wheel.hub[0], wheel.hub[2] };

			lrg_ground_renderer_add_print (renderer, last, here, wheel.ahead, footing.length, footing.width, rolled, tread, 0.009);
			last[0] = here[0];
			last[1] = here[1];
			if (spray != NULL && track.thrown > 0.0)
			{
				const gdouble at[3] = { here[0] - 0.12 * wheel.ahead[0], footing.height + 0.03, here[1] - 0.12 * wheel.ahead[1] };
				const gdouble fast = MIN (spin * speed, 14.0);
				const gdouble velocity[3] = { -0.75 * fast * wheel.ahead[0], 0.55 * fast, -0.75 * fast * wheel.ahead[1] };

				lrg_ground_spray_throw (spray, at, velocity, track.thrown, footing.soil);
			}
		}
		lrg_ground_step (ground, dt);
		if (spray != NULL)
			lrg_ground_spray_step (spray, dt);
	}
}

static void
settle (LrgGround *ground)
{
	guint i;

	for (i = 0; i < 4000 && lrg_ground_step (ground, 1.0 / 60.0); i++)
		;
}

static void
prepare (const Scene       *scene,
         LrgGround         *ground,
         LrgGroundRenderer *renderer,
         LrgGroundSpray    *spray)
{
	const gdouble a[4][2] = { { -5.0, -0.55 }, { 5.0, 0.15 }, { -5.0, 1.0 }, { 5.0, 1.7 } };
	guint         i;

	switch (scene->what)
	{
	case 0:
	case 4:
		/* a car to and fro, and once across */
		for (i = 0; i < 2; i++)
			roll (ground, renderer, a[i * 2], a[i * 2 + 1], 4200.0, 2.0, 0.05, scene->what == 4 ? LRG_GROUND_TREAD_LUGS : LRG_GROUND_TREAD_BLOCKS, NULL);
		if (scene->what == 0)
		{
			const gdouble b[2][2] = { { 0.7, -4.0 }, { 1.5, 5.0 } };

			roll (ground, renderer, b[0], b[1], 3000.0, 2.0, 0.02, LRG_GROUND_TREAD_ROAD, NULL);
		}
		break;
	case 1:
		for (i = 0; i < 260; i++)
		{
			lrg_ground_pour (ground, 0.0, 0.0, 0.18, LRG_GROUND_SOIL_SAND, 2.2);
			lrg_ground_pour (ground, 1.9, 1.2, 0.18, LRG_GROUND_SOIL_GRAVEL, 1.8);
			lrg_ground_step (ground, 1.0 / 60.0);
		}
		break;
	case 2:
		/* wide above and narrow below */
		for (i = 0; i < 90; i++)
		{
			const gdouble deep = i / 90.0;
			const gdouble away = 0.42 * (1.0 - deep) * sqrt (fmod (i * 0.618, 1.0));
			const gdouble x = away * cos (i * 2.4);
			const gdouble z = away * sin (i * 2.4);
			const gdouble there = 0.75 * sqrt (((i * 37) % 90) / 90.0);
			gdouble       masses[LRG_GROUND_SOILS];
			guint         soil;

			lrg_ground_dig (ground, x, z, 0.15 + 0.10 * (1.0 - deep), 0.02 - 0.62 * deep, masses);
			for (soil = 0; soil < lrg_ground_get_n_soils (ground); soil++)
				if (masses[soil] > 0.001)
					lrg_ground_pour (ground, 1.5 + there * cos (i * 2.4), 1.0 + there * sin (i * 2.4), 0.22, soil, masses[soil]);
			lrg_ground_step (ground, 1.0 / 30.0);
		}
		break;
	case 3:
		for (i = 0; i < 2; i++)
		{
			const gdouble from[2] = { -7.6, i * 1.5 };
			const gdouble to[2] = { 7.6, i * 1.5 };

			roll (ground, renderer, from, to, 4200.0, 2.0, 0.05, LRG_GROUND_TREAD_BLOCKS, NULL);
		}
		break;
	default:
		{
			const gdouble from[2] = { -3.0, 0.0 };
			const gdouble half[2] = { -1.0, 0.0 };
			const gdouble to[2] = { -0.72, 0.0 };

			roll (ground, renderer, from, half, 4200.0, 2.0, 0.05, LRG_GROUND_TREAD_BLOCKS, NULL);
			roll (ground, renderer, half, to, 4200.0, 0.25, 26.0, LRG_GROUND_TREAD_BLOCKS, spray);
			return;
		}
	}
	settle (ground);
}

/* ---- a meadow, as some terrain would draw it ---- */

typedef struct
{
	GrlShader *shader;
	GrlShader *depth;
	Mesh       mesh;
} Meadow;

static void
meadow_open (Meadow    *meadow,
             LrgGround *ground)
{
	static const gchar vs[] =
		"#version 330 core\nin vec3 vertexPosition;\nuniform mat4 mvp;\nout vec3 fragPosition;\n"
		"void main() { fragPosition = vertexPosition; gl_Position = mvp * vec4(vertexPosition, 1.0); }\n";
	static const gchar shade[] =
		"float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5); }\n"
		"float noise(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);\n"
		"    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y); }\n"
		"void main() {\n"
		"    if (lrg_ground_cut(fragPosition)) discard;\n"
		"    vec2 w = fragPosition.xz;\n"
		"    float a = noise(w * 1.3), b = noise(w * 9.0), c = noise(vec2(w.x * 160.0, w.y * 60.0)), d = noise(vec2(w.x * 70.0, w.y * 190.0));\n"
		/* far away blades are too fine to be seen one by one */
		"    float fine = 1.0 - smoothstep(0.002, 0.012, length(fwidth(w)));\n"
		"    c = mix(0.5, c, fine); d = mix(0.5, d, fine); b = mix(0.5, b, 1.0 - smoothstep(0.03, 0.2, length(fwidth(w))));\n"
		"    LrgSurface s;\n"
		"    s.albedo = vec4(mix(vec3(0.050, 0.075, 0.018), vec3(0.17, 0.19, 0.055), 0.25 * a + 0.25 * b + 0.5 * c * d), 1.0);\n"
		"    s.normal = normalize(vec3((c - 0.5) * 1.1, 1.0, (d - 0.5) * 1.1));\n"
		"    s.metallic = 0.0; s.roughness = 0.9; s.occlusion = 0.55 + 0.45 * c; s.emission = vec3(0.0);\n"
		"    finalColor = lrg_light_surface(fragPosition, vec3(0.0, 1.0, 0.0), w, s);\n"
		"}\n";
	g_autofree gchar *fs = g_strconcat ("#version 330 core\nin vec3 fragPosition;\nout vec4 finalColor;\n",
	                                    lrg_light_set_get_glsl_library (), lrg_ground_renderer_get_cut_glsl (), shade, NULL);
	g_autoptr(GError) error = NULL;
	const gint        n = 240;
	gint              i;
	gint              k;

	meadow->shader = lrg_glsl_shader_new_from_memory (vs, fs, &error);
	if (meadow->shader == NULL)
		g_error ("%s", error->message);
	memset (&meadow->mesh, 0, sizeof meadow->mesh);
	meadow->mesh.vertexCount = (n + 1) * (n + 1);
	meadow->mesh.triangleCount = n * n * 2;
	meadow->mesh.vertices = MemAlloc ((unsigned int) (meadow->mesh.vertexCount * 3) * sizeof (float));
	meadow->mesh.indices = MemAlloc ((unsigned int) (meadow->mesh.triangleCount * 3) * sizeof (unsigned short));
	for (k = 0; k <= n; k++)
		for (i = 0; i <= n; i++)
		{
			float         *v = &meadow->mesh.vertices[(k * (n + 1) + i) * 3];
			const gdouble  x = (i - n / 2) * 0.12;
			const gdouble  z = (k - n / 2) * 0.12;
			LrgGroundCover out;
			Place          place = { 0, 0.0, 0 };

			cover (x, z, &out, &place);
			v[0] = (float) x;
			v[1] = (float) out.surface;
			v[2] = (float) z;
			if (i < n && k < n)
			{
				unsigned short      *t = &meadow->mesh.indices[(k * n + i) * 6];
				const unsigned short a = (unsigned short) (k * (n + 1) + i);

				t[0] = a;
				t[1] = t[4] = (unsigned short) (a + n + 1);
				t[2] = t[3] = (unsigned short) (a + 1);
				t[5] = (unsigned short) (a + n + 2);
			}
		}
	UploadMesh (&meadow->mesh, false);
}

static void
meadow_draw (Meadow            *meadow,
             LrgGroundRenderer *renderer,
             LrgLightSet       *lights)
{
	Material     material = LoadMaterialDefault ();
	const Matrix one = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

	material.shader = *(const Shader *) grl_shader_get_handle (meadow->shader);
	lrg_light_set_bind_shader (lights, meadow->shader);
	lrg_ground_renderer_bind_cut (renderer, material.shader.id, 8);
	DrawMesh (meadow->mesh, material, one);
	material.shader.id = rlGetShaderIdDefault ();
	MemFree (material.maps);
}

/* ---- a picture ---- */

static gdouble
seconds (void)
{
	return g_get_monotonic_time () * 1e-6;
}

static void
take (const Scene      *scene,
      GrlRenderTexture *canvas,
      const gchar      *folder)
{
	const gint                   width = grl_render_texture_get_width (canvas);
	const gint                   height = grl_render_texture_get_height (canvas);
	Place                        place = { 0, 0.0, 0 };
	g_autoptr(LrgGround)         ground = lrg_ground_new (0.05);
	g_autoptr(LrgGroundRenderer) renderer = NULL;
	g_autoptr(LrgGroundSpray)    spray = NULL;
	g_autoptr(LrgLightSet)       lights = lrg_light_set_new ();
	g_autoptr(LrgShadowRenderer) shadows = lrg_shadow_renderer_new ();
	g_autoptr(LrgSkyDome)        sky = lrg_sky_dome_new ();
	g_autoptr(GrlColor)          ambient = grl_color_new (132, 146, 174, 255);
	g_autoptr(GrlColor)          zenith = grl_color_new (92, 132, 186, 255);
	g_autoptr(GrlColor)          horizon = grl_color_new (222, 208, 190, 255);
	g_autoptr(GrlVector3)        eye = grl_vector3_new ((gfloat) scene->eye[0], (gfloat) scene->eye[1], (gfloat) scene->eye[2]);
	/* 15 degrees above the horizon, from the side */
	g_autoptr(GrlVector3)        way = grl_vector3_new (-0.80f, -0.30f, -0.55f);
	const gfloat                 from[3] = { (gfloat) scene->eye[0], (gfloat) scene->eye[1], (gfloat) scene->eye[2] };
	const gfloat                 up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat                       forward[3];
	gfloat                       size;
	Meadow                       meadow;
	Camera3D                     camera;
	gdouble                      began;
	gdouble                      sent;
	guint                        i;
	guint                        n;

	place.soil = scene->soil;
	place.layered = scene->what == 2;
	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		LrgGroundSoil soil;

		lrg_ground_soil_init (&soil, (LrgGroundSoilKind) i);
		if (!lrg_ground_add_soil (ground, &soil, NULL, NULL))
			g_error ("no such soil");
	}
	lrg_ground_set_cover_func (ground, cover, &place, NULL);
	renderer = lrg_ground_renderer_new (ground);
	spray = lrg_ground_spray_new (renderer);
	memset (&meadow, 0, sizeof meadow);
	if (scene->what == 4)
		meadow_open (&meadow, ground);
	else
		lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 24.0, 24.0);
	prepare (scene, ground, renderer, spray);

	lrg_light_set_set_ambient (lights, ambient);
	lrg_light_set_set_directional_rgb (lights, way, 1.55f, 1.32f, 1.02f);
	lrg_shadow_renderer_set_sun (shadows, 2048, 3, 30.0f, 0.7f);
	lrg_light_set_set_shadow_renderer (lights, shadows);
	{
		g_autoptr(GrlColor) haze = grl_color_new (214, 204, 192, 255);

		lrg_light_set_set_fog (lights, LRG_FOG_TYPE_LINEAR, haze, 1.0f, 14.0f, 60.0f);
	}
	lrg_sky_dome_set_zenith_color (sky, zenith);
	lrg_sky_dome_set_horizon_color (sky, horizon);

	began = seconds ();
	lrg_ground_renderer_set_budget (renderer, 4096);
	n = lrg_ground_renderer_update (renderer, lights, scene->eye);
	sent = seconds () - began;

	memset (&camera, 0, sizeof camera);
	camera.position = (Vector3) { from[0], from[1], from[2] };
	camera.target = (Vector3) { (float) scene->at[0], (float) scene->at[1], (float) scene->at[2] };
	camera.up = (Vector3) { 0.0f, 1.0f, 0.0f };
	camera.fovy = 42.0f;
	camera.projection = CAMERA_PERSPECTIVE;
	forward[0] = camera.target.x - from[0];
	forward[1] = camera.target.y - from[1];
	forward[2] = camera.target.z - from[2];
	size = sqrtf (forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
	for (i = 0; i < 3; i++)
		forward[i] /= size;

	lrg_shadow_renderer_update (shadows, lights, from, forward, up, camera.fovy, (gfloat) width / (gfloat) height, 0.05f);
	for (i = 0; i < lrg_shadow_renderer_get_pass_count (shadows); i++)
	{
		if (!lrg_shadow_renderer_begin_pass (shadows, i))
			continue;
		lrg_ground_renderer_draw_depth (renderer, shadows);
		lrg_ground_spray_draw_depth (spray, shadows);
		lrg_shadow_renderer_end_pass (shadows);
	}
	lrg_light_set_apply (lights, from[0], from[1], from[2]);
	grl_render_texture_begin (canvas);
	rlSetClipPlanes (0.05, 200.0);
	ClearBackground (BLACK);
	BeginMode3D (camera);
	lrg_sky_dome_draw (sky, eye);
	if (scene->what == 4)
		meadow_draw (&meadow, renderer, lights);
	lrg_ground_renderer_draw (renderer, lights);
	lrg_ground_spray_draw (spray, lights);
	EndMode3D ();
	grl_render_texture_end (canvas);

	g_print ("%s: %u tiles sent in %.2f ms, %u there\n", scene->name, n, sent * 1000.0, lrg_ground_renderer_get_n_tiles (renderer));
	if (folder != NULL)
	{
		g_autofree gchar *name = g_strconcat (scene->name, ".png", NULL);
		g_autofree gchar *path = g_build_filename (folder, name, NULL);

		example_film_save_picture (canvas, path);
	}
	if (meadow.shader != NULL)
	{
		lrg_light_set_forget_shader (lights, meadow.shader);
		g_object_unref (meadow.shader);
		UnloadMesh (meadow.mesh);
	}
	lrg_ground_spray_release_gpu (spray);
	lrg_ground_renderer_release_gpu (renderer);
	lrg_light_set_set_shadow_renderer (lights, NULL);
	lrg_shadow_renderer_release_gpu (shadows);
}

/* Whether a picture has something on it: light and dark. */
static gboolean
has_something (GrlRenderTexture *canvas)
{
	Image    image = example_film_read_canvas (canvas);
	Color   *pixels = LoadImageColors (image);
	const gint n = image.width * image.height;
	gdouble  sum = 0.0;
	gdouble  squares = 0.0;
	gint     i;

	for (i = 0; i < n; i++)
	{
		sum += pixels[i].g;
		squares += (gdouble) pixels[i].g * pixels[i].g;
	}
	UnloadImageColors (pixels);
	UnloadImage (image);
	sum /= n;
	return sum > 20.0 && sum < 235.0 && squares / n - sum * sum > 50.0;
}

int
main (int    argc,
      char **argv)
{
	g_autofree gchar            *folder = NULL;
	gboolean                     self_test = FALSE;
	gboolean                     license = FALSE;
	g_auto(GStrv)                names = NULL;
	const GOptionEntry           entries[] = {
		{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &folder, "Where the pictures go", "DIR" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &self_test, "Draw small ones and look at them", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_STRING_ARRAY, &names, NULL, "[PICTURE...]" },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext)    options = g_option_context_new (NULL);
	g_autoptr(GError)            error = NULL;
	g_autoptr(GrlWindow)         window = NULL;
	g_autoptr(GrlRenderTexture)  canvas = NULL;
	guint                        i;
	guint                        n = 0;

	g_option_context_add_main_entries (options, entries, NULL);
	g_option_context_set_summary (options, "Ruts, heaps and holes, as they look.");
	g_option_context_set_description (options, "Examples:\n  ground-look --out pictures\n  ground-look --out pictures ruts-clay hole\n"
	                                  "  ground-look --self-test\n");
	if (!g_option_context_parse (options, &argc, &argv, &error))
	{
		g_printerr ("ground-look: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("Copyright 2026 Zach Podbielniak\nAGPL-3.0-or-later\n");
		return 0;
	}
	if (folder == NULL && !self_test)
	{
		g_printerr ("ground-look: say --out DIR or --self-test\n");
		return 2;
	}
	if (folder != NULL)
		g_mkdir_with_parents (folder, 0755);
	SetTraceLogLevel (LOG_WARNING);
	window = example_film_window ("ground-look");
	if (window == NULL)
	{
		g_printerr ("ground-look: nothing can be drawn here\n");
		return self_test ? 77 : 1;
	}
	canvas = self_test ? grl_render_texture_new (480, 270) : grl_render_texture_new (1920, 1080);
	for (i = 0; i < G_N_ELEMENTS (scenes); i++)
	{
		if (names != NULL && !g_strv_contains ((const gchar *const *) names, scenes[i].name))
			continue;
		take (&scenes[i], canvas, folder);
		n++;
		if (self_test && !has_something (canvas))
		{
			g_printerr ("ground-look: there is nothing on %s\n", scenes[i].name);
			return 1;
		}
	}
	if (n == 0)
	{
		g_printerr ("ground-look: there is no such picture\n");
		return 2;
	}
	return 0;
}
