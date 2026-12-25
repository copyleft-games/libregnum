/* ageing.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What time and heat do to things (LrgAgeing, LrgHeating): fifty years at the sea in a
 * minute for a plate of steel, a beam of oak, a plastic chair, a roof of copper and a
 * post of concrete; a painted plate with a scratch.
 *
 *   ageing                                  fifty years, in a window
 *   ageing --scratch                        the painted plate
 *   ageing --film years.mp4                 a film (needs ffmpeg)
 *   ageing --film b.mp4 --from 20 --to 40   a part of it, in seconds of the film
 *   ageing --picture 30 years.png           one moment
 *   ageing --numbers                        what becomes of them, as text
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define WIDTH  (1280)
#define HEIGHT (720)
#define SIDE   (320)          /* pixels of a picture on a thing */

typedef struct
{
	GrlWindow          *window;
	LrgWorld3DRenderer *renderer;
	GrlRenderTexture   *target;
	LrgWorld3D         *world;
	FILE               *pipe;
	const gchar        *picture;
	gdouble             from;
	gdouble             to;
	gboolean            hidden;
} Stage;

/* A thing with pictures on it. */
typedef struct
{
	LrgEntity3D *entity;
	LrgMaterial *material;
	GrlTexture  *albedo;
	GrlTexture  *orm;
	GrlTexture  *normal;
} Skin;

/* ==========================================================================
 * Drawing
 * ========================================================================== */

static LrgSubstance *
substance (const gchar *name)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstance      *s = lrg_substance_library_get (lrg_substance_library_get_default (), name, &error);

	if (s == NULL)
		g_error ("%s", error->message);
	return s;
}

static gfloat
grain (gint    x,
       gint    y,
       guint32 seed)
{
	guint32 h = seed ^ ((guint32) x * 0x9E3779B1u) ^ ((guint32) y * 0x85EBCA77u);

	h ^= h >> 15;
	h *= 0x2C1B3C6Du;
	h ^= h >> 12;
	h *= 0x297A2D39u;
	h ^= h >> 15;
	return (gfloat) (h / 4294967296.0);
}

static gfloat
cloud (gfloat  x,
       gfloat  y,
       guint32 seed)
{
	const gint ix = (gint) floorf (x), iy = (gint) floorf (y);
	gfloat     u = x - (gfloat) ix, v = y - (gfloat) iy;

	u = u * u * (3.0f - 2.0f * u);
	v = v * v * (3.0f - 2.0f * v);
	return (grain (ix, iy, seed) * (1.0f - u) + grain (ix + 1, iy, seed) * u) * (1.0f - v) +
	       (grain (ix, iy + 1, seed) * (1.0f - u) + grain (ix + 1, iy + 1, seed) * u) * v;
}

static GrlTexture *
texture_new (gboolean flat)
{
	g_autofree guint8   *pixels = g_malloc (4 * SIDE * SIDE);
	g_autoptr(GrlImage)  image = NULL;
	GrlTexture          *texture;
	guint                i;

	for (i = 0; i < SIDE * SIDE; i++)
	{
		pixels[4 * i] = pixels[4 * i + 1] = flat ? 128 : 255;
		pixels[4 * i + 2] = pixels[4 * i + 3] = 255;
	}
	image = grl_image_new_from_pixels (SIDE, SIDE, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	texture = grl_texture_new_from_image (image);
	GenTextureMipmaps (grl_texture_get_handle (texture));
	grl_texture_set_filter (texture, GRL_TEXTURE_FILTER_ANISOTROPIC_16X);
	return texture;
}

static void
texture_update (GrlTexture   *texture,
                const guint8 *pixels)
{
	Texture2D *handle = grl_texture_get_handle (texture);

	UpdateTexture (*handle, pixels);
	GenTextureMipmaps (handle);
}

static LrgEntity3D *
add_box (Stage       *stage,
         LrgMaterial *material,
         gfloat       x,
         gfloat       y,
         gfloat       z,
         gfloat       wide,
         gfloat       high,
         gfloat       deep)
{
	g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new ();
	g_autoptr(GrlMesh)                  mesh = grl_mesh_new_cube (wide, high, deep);
	g_autoptr(GrlModel)                 model = grl_model_new_from_mesh (mesh);
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
	const gfloat                        at[3] = { x, y, z };

	lrg_mesh_renderer_component_set_model (drawn, model);
	lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (material));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (drawn));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (stage->world, entity);
	return entity;                 /* the world has it */
}

static LrgMaterial *
plain (gfloat red,
       gfloat green,
       gfloat blue,
       gfloat rough,
       gfloat metal)
{
	LrgMaterial *material = lrg_material_new ();

	lrg_material_set_base_color (material, red, green, blue, 1.0f);
	lrg_material_set_roughness (material, rough);
	lrg_material_set_metallic (material, metal);
	return material;
}

static void
skin_init (Skin *skin)
{
	skin->albedo = texture_new (FALSE);
	skin->orm = texture_new (FALSE);
	skin->normal = texture_new (TRUE);
	skin->material = lrg_material_new ();
	lrg_material_set_texture (skin->material, LRG_MATERIAL_SLOT_ALBEDO, skin->albedo);
	lrg_material_set_texture (skin->material, LRG_MATERIAL_SLOT_ORM, skin->orm);
	lrg_material_set_texture (skin->material, LRG_MATERIAL_SLOT_NORMAL, skin->normal);
	lrg_material_set_roughness (skin->material, 1.0f);
	lrg_material_set_metallic (skin->material, 1.0f);
	lrg_material_set_double_sided (skin->material, TRUE);
	lrg_material_set_blend_mode (skin->material, LRG_MATERIAL_BLEND_CUTOUT);
	lrg_material_set_alpha_cutoff (skin->material, 0.5f);
}

static void
skin_clear (Skin *skin)
{
	g_clear_object (&skin->albedo);
	g_clear_object (&skin->orm);
	g_clear_object (&skin->normal);
	g_clear_object (&skin->material);
}

/* Colours, how high each spot stands, how rough and how much of a metal it is. */
typedef struct
{
	gfloat color[3 * SIDE * SIDE];
	gfloat relief[SIDE * SIDE];      /* m; NaN: a hole */
	gfloat rough[SIDE * SIDE];
	gfloat metal[SIDE * SIDE];
} Canvas;

static void
skin_paint (Skin         *skin,
            const Canvas *canvas,
            gfloat        across,        /* m of the picture */
            gfloat        down)
{
	g_autofree guint8 *color = g_malloc (4 * SIDE * SIDE);
	g_autofree guint8 *orm = g_malloc (4 * SIDE * SIDE);
	g_autofree guint8 *normal = g_malloc (4 * SIDE * SIDE);
	gint               x, y, c;

	for (y = 0; y < SIDE; y++)
		for (x = 0; x < SIDE; x++)
		{
			const gint     i = y * SIDE + x;
			/* row 0 is the top, and on the card the bottom */
			const gint     o = (SIDE - 1 - y) * SIDE + x;
			const gboolean hole = isnan (canvas->relief[i]);
			const gfloat   left = canvas->relief[y * SIDE + MAX (x - 1, 0)], right = canvas->relief[y * SIDE + MIN (x + 1, SIDE - 1)];
			const gfloat   above = canvas->relief[MAX (y - 1, 0) * SIDE + x], below = canvas->relief[MIN (y + 1, SIDE - 1) * SIDE + x];
			gfloat         nx = (left - right) / (2.0f * across / SIDE), ny = (below - above) / (2.0f * down / SIDE);
			gfloat         length;

			if (!isfinite (nx) || !isfinite (ny))
				nx = ny = 0.0f;
			nx = CLAMP (nx, -1.5f, 1.5f);
			ny = CLAMP (ny, -1.5f, 1.5f);
			length = sqrtf (nx * nx + ny * ny + 1.0f);
			for (c = 0; c < 3; c++)
				color[4 * o + c] = (guint8) (CLAMP (canvas->color[3 * i + c], 0.0f, 1.0f) * 255.0f + 0.5f);
			color[4 * o + 3] = hole ? 0 : 255;
			orm[4 * o] = 255;
			orm[4 * o + 1] = (guint8) (CLAMP (canvas->rough[i], 0.04f, 1.0f) * 255.0f);
			orm[4 * o + 2] = (guint8) (CLAMP (canvas->metal[i], 0.0f, 1.0f) * 255.0f);
			orm[4 * o + 3] = 255;
			normal[4 * o] = (guint8) ((nx / length * 0.5f + 0.5f) * 255.0f);
			normal[4 * o + 1] = (guint8) ((ny / length * 0.5f + 0.5f) * 255.0f);
			normal[4 * o + 2] = (guint8) ((1.0f / length * 0.5f + 0.5f) * 255.0f);
			normal[4 * o + 3] = 255;
		}
	texture_update (skin->albedo, color);
	texture_update (skin->orm, orm);
	texture_update (skin->normal, normal);
}

/* What lrg_ageing_fill_map() has of a metal, painted or not.  Returns the share of it
 * that is holes. */
static gdouble
metal_paint (Skin         *skin,
             Canvas       *canvas,
             LrgAgeing    *thing,
             const gfloat *scratches,
             gfloat        across,
             gfloat        down,
             guint32       seed,
             gfloat        bare_rough,
             gfloat        coat_rough)
{
	g_autofree gfloat *crust = g_new (gfloat, SIDE * SIDE);
	const gboolean     coated = lrg_ageing_get_coat (thing, 0) != NULL;
	guint              holes = 0;
	guint              i;

	lrg_ageing_fill_map (thing, scratches, across, SIDE, SIDE, seed, canvas->color, canvas->relief, crust);
	for (i = 0; i < SIDE * SIDE; i++)
	{
		const gboolean paint = coated && canvas->relief[i] > 1e-5f && crust[i] < 0.7f;
		const gfloat   under = paint ? coat_rough : bare_rough;

		canvas->rough[i] = under + (0.92f - under) * crust[i];
		canvas->metal[i] = paint ? 0.0f : 1.0f - crust[i];
		holes += isnan (canvas->relief[i]) ? 1 : 0;
	}
	skin_paint (skin, canvas, across, down);
	return holes / (gdouble) (SIDE * SIDE);
}

static void
look_from (LrgWorld3D   *world,
           const gfloat *from,
           const gfloat *to)
{
	LrgEntity3D *camera = lrg_world3d_find_by_name (world, "Camera");
	const gfloat d[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
	const gfloat axis_x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat axis_y[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat       up[4], round[4], q[4], m[16];

	lrg_math3d_quat_from_axis_angle (axis_x, atan2f (d[1], sqrtf (d[0] * d[0] + d[2] * d[2])), up);
	lrg_math3d_quat_from_axis_angle (axis_y, atan2f (-d[0], -d[2]), round);
	lrg_math3d_quat_multiply (round, up, q);
	lrg_math3d_compose_quat (from, q, one, m);
	lrg_entity3d_set_local_matrix (camera, m);
}

static void
say (const gchar *text,
     gint         x,
     gint         y,
     gint         size)
{
	DrawText (text, x + 1, y + 1, size, (Color) { 0, 0, 0, 170 });
	DrawText (text, x, y, size, (Color) { 245, 245, 240, 255 });
}

static gboolean
stage_open (Stage       *stage,
            const gchar *data,
            const gchar *level_name)
{
	g_autofree gchar    *path = g_build_filename (data, "ageing", level_name, NULL);
	g_autoptr(GError)    error = NULL;
	g_autoptr(LrgLevel)  level = NULL;

	SetTraceLogLevel (LOG_WARNING);
	if (stage->hidden)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	stage->window = grl_window_new (WIDTH, HEIGHT, "ageing");
	if (!IsWindowReady ())
	{
		g_printerr ("ageing: no window\n");
		return FALSE;
	}
	stage->renderer = lrg_world3d_renderer_new ();
	stage->target = grl_render_texture_new (WIDTH, HEIGHT);
	stage->world = lrg_world3d_new ();
	level = lrg_level_load_world3d (path, stage->world, &error);
	if (level == NULL)
		g_printerr ("ageing: %s\n", error->message);
	return level != NULL;
}

/* Whether the frame at @t is wanted; those before are reckoned but not drawn. */
static gboolean
stage_wants (Stage   *stage,
             gdouble  t)
{
	return t >= stage->from - 1e-9;
}

static void
stage_begin (Stage *stage)
{
	BeginDrawing ();
	lrg_world3d_step (stage->world, 1.0f / 60.0f);
	lrg_world3d_renderer_render (stage->renderer, stage->world, NULL, stage->target, WIDTH, HEIGHT);
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (stage->target);
}

/* Returns FALSE when that was the last one. */
static gboolean
stage_end (Stage *stage)
{
	gboolean goes_on = TRUE;

	rlDrawRenderBatchActive ();
	if (stage->hidden)
	{
		Image shot;

		memset (&shot, 0, sizeof shot);
		shot.width = WIDTH;
		shot.height = HEIGHT;
		shot.mipmaps = 1;
		shot.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
		shot.data = rlReadScreenPixels (WIDTH, HEIGHT);
		grl_render_texture_end (stage->target);
		if (stage->pipe != NULL && fwrite (shot.data, 4, WIDTH * HEIGHT, stage->pipe) != WIDTH * HEIGHT)
			goes_on = FALSE;
		if (stage->picture != NULL)
		{
			if (!ExportImage (shot, stage->picture))
				g_printerr ("ageing: %s cannot be written\n", stage->picture);
			goes_on = FALSE;
		}
		UnloadImage (shot);
	}
	else
	{
		const Texture2D *seen;

		grl_render_texture_end (stage->target);
		seen = grl_texture_get_handle (grl_render_texture_get_texture (stage->target));
		DrawTextureRec (*seen, (Rectangle) { 0, 0, WIDTH, -HEIGHT }, (Vector2) { 0, 0 }, WHITE);
		goes_on = !WindowShouldClose ();
	}
	EndDrawing ();
	return goes_on;
}

/* ==========================================================================
 * Fifty years at the sea
 * ========================================================================== */

#define PLATE     (0.003)      /* m of steel */
#define BEAM      (0.16)
#define ROOF      (0.0007)
#define POST      (0.22)
#define COVER     (0.040)
#define YEARS     (50.0)
#define CHAIR_BOXES (11)

typedef struct
{
	LrgClimate  *sea;
	LrgAgeing   *plate, *beam, *chair, *roof, *post, *bar;
	Skin         plate_skin, beam_skin, roof_skin, post_skin, chair_skin;
	LrgEntity3D *boxes[CHAIR_BOXES];
	gfloat       home[CHAIR_BOXES][3];
	gdouble      broke;               /* the year; below 0: not yet */
	Canvas      *canvas;
} Shore;

static void
shore_make (Shore *shore)
{
	memset (shore, 0, sizeof *shore);
	shore->sea = lrg_climate_new ("sea");
	shore->plate = lrg_ageing_new_of (substance ("mild-steel"), PLATE, 2);
	shore->beam = lrg_ageing_new_of (substance ("oak"), BEAM, 2);
	shore->chair = lrg_ageing_new_of (substance ("garden-plastic"), 0.004, 2);
	shore->roof = lrg_ageing_new_of (substance ("copper"), ROOF, 1);
	shore->post = lrg_ageing_new_of (substance ("concrete"), POST, 2);
	shore->bar = lrg_ageing_new_of (substance ("mild-steel"), 0.012, 2);
	lrg_ageing_set_inside (shore->post, shore->bar, COVER);
	lrg_ageing_set_climate (shore->plate, shore->sea);
	lrg_ageing_set_climate (shore->beam, shore->sea);
	lrg_ageing_set_climate (shore->chair, shore->sea);
	lrg_ageing_set_climate (shore->roof, shore->sea);
	lrg_ageing_set_climate (shore->post, shore->sea);
	shore->broke = -1.0;
	shore->canvas = g_new0 (Canvas, 1);
}

static gdouble
of (LrgAgeing   *thing,
    const gchar *property)
{
	return lrg_ageing_ask (thing, property, 288.0, 0.0, 0.0);
}

static void
shore_look (Shore   *shore,
            gdouble  years)
{
	const gdouble time = years * LRG_YEAR;

	lrg_ageing_look (shore->plate, time);
	lrg_ageing_look (shore->beam, time);
	lrg_ageing_look (shore->chair, time);
	lrg_ageing_look (shore->roof, time);
	lrg_ageing_look (shore->post, time);
	/* somebody sits down on it, or a gust throws it over: its legs bend by 2 % */
	if (shore->broke < 0.0 && of (shore->chair, "strain-at-break") < 0.02)
		shore->broke = years;
}

static void
shore_clear (Shore *shore)
{
	g_clear_object (&shore->plate);
	g_clear_object (&shore->beam);
	g_clear_object (&shore->chair);
	g_clear_object (&shore->roof);
	g_clear_object (&shore->post);
	g_clear_object (&shore->bar);
	g_clear_object (&shore->sea);
	skin_clear (&shore->plate_skin);
	skin_clear (&shore->beam_skin);
	skin_clear (&shore->roof_skin);
	skin_clear (&shore->post_skin);
	skin_clear (&shore->chair_skin);
	g_free (shore->canvas);
}

/* Boards of wood: grain along u, checks that open as it weathers, rot in patches. */
static void
beam_paint (Shore *shore)
{
	Canvas       *c = shore->canvas;
	const gdouble color[3] = { of (shore->beam, "red"), of (shore->beam, "green"), of (shore->beam, "blue") };
	const gfloat  gone = (gfloat) (0.5 * (BEAM - lrg_ageing_get_thickness (shore->beam)));       /* m, from a face */
	const gfloat  weak = (gfloat) (1.0 - of (shore->beam, "bending-strength") / lrg_substance_ask (substance ("oak"), "bending-strength", 288.0, 0.0, 0.0));
	const gfloat  open = 1.0f - expf (-(gfloat) (lrg_ageing_get_time (shore->beam) / LRG_YEAR) / 9.0f);
	gint          x, y, k;

	for (y = 0; y < SIDE; y++)
		for (x = 0; x < SIDE; x++)
		{
			const gint   i = y * SIDE + x;
			const gfloat u = (gfloat) x / SIDE, v = (gfloat) y / SIDE;
			const gfloat bend = 0.35f * cloud (u * 3.0f, v * 2.0f, 3) + 0.05f * cloud (u * 14.0f, v * 6.0f, 4);
			const gfloat ring = (v + 0.25f * bend) * 17.0f;
			const gfloat early = powf (0.5f + 0.5f * sinf (ring * 6.2832f + 2.0f * cloud (u * 5.0f, v * 30.0f, 5)), 1.5f);
			const gfloat fibre = cloud (u * 26.0f, v * 220.0f, 6);
			/* checks: long thin cracks along the grain */
			const gfloat line = fabsf (cloud (u * 2.2f, (v + 0.10f * bend) * 11.0f, 9) - 0.5f);
			const gfloat check = open * CLAMP (1.0f - line / (0.022f * open + 0.002f), 0.0f, 1.0f) * CLAMP (cloud (u * 4.0f, v * 7.0f, 10) * 3.0f - 1.1f, 0.0f, 1.0f);
			const gfloat rot = CLAMP ((weak * 1.22f - 0.75f * cloud (u * 3.5f, v * 3.0f, 11) - 0.35f * cloud (u * 14.0f, v * 11.0f, 12)) * 3.0f, 0.0f, 1.0f);

			/* early wood goes first, and the late stands out in ridges */
			c->relief[i] = -gone * (0.6f + 0.8f * early) - 0.0045f * check - 2e-4f * fibre - 0.004f * rot * cloud (u * 40.0f, v * 30.0f, 13);
			for (k = 0; k < 3; k++)
			{
				const gfloat dark[3] = { 0.20f, 0.13f, 0.085f };
				gfloat       value = (gfloat) color[k] * (0.80f + 0.26f * early + 0.16f * (fibre - 0.5f));

				value += (dark[k] * (0.7f + 0.6f * fibre) - value) * rot * 0.85f;
				c->color[3 * i + k] = value * (1.0f - 0.80f * check);
			}
			c->rough[i] = 0.62f + 0.33f * open;
			c->metal[i] = 0.0f;
		}
	skin_paint (&shore->beam_skin, c, 1.7f, (gfloat) BEAM * 1.2f);
}

/* Concrete with bars near its edges: sand shows as frost takes the skin, cracks open over
 * the bars, rust weeps out, and in the end the cover falls. */
static void
post_paint (Shore *shore)
{
	Canvas       *c = shore->canvas;
	const gdouble color[3] = { of (shore->post, "red"), of (shore->post, "green"), of (shore->post, "blue") };
	const gfloat  gone = (gfloat) (0.5 * (POST - lrg_ageing_get_thickness (shore->post)));
	const gfloat  crack = (gfloat) lrg_ageing_get_crack_width (shore->post);
	const gfloat  bare = CLAMP (gone / 0.0015f, 0.0f, 1.0f);
	gint          x, y, k;

	for (y = 0; y < SIDE; y++)
	{
		const gfloat v = (gfloat) y / SIDE;       /* 1.7 m from top to bottom */

		for (x = 0; x < SIDE; x++)
		{
			const gint   i = y * SIDE + x;
			const gfloat u = (gfloat) x / SIDE;       /* 0.22 m */
			const gfloat fine = cloud (u * 90.0f, v * 700.0f, 21), coarse = cloud (u * 26.0f, v * 200.0f, 22);
			const gfloat stone = CLAMP ((coarse - 0.52f) * 7.0f, 0.0f, 1.0f) * bare;
			const gfloat hole = cloud (u * 40.0f, v * 310.0f, 23) > 0.93f ? 1.0f : 0.0f;
			gfloat       weep = 0.0f, split = 0.0f, spall = 0.0f, steel = 0.0f;
			gint         b;

			for (b = 0; b < 2; b++)
			{
				/* over each bar a crack that wanders */
				const gfloat at = (b == 0 ? 0.16f : 0.84f) + 0.050f * (cloud (v * 9.0f, 1.0f + b * 7.0f, 31) - 0.5f) + 0.022f * (cloud (v * 60.0f, 2.0f + b * 7.0f, 32) - 0.5f);
				const gfloat reach = CLAMP ((crack * 1e3f * 1.6f + 0.25f - fabsf (v - (b == 0 ? 0.62f : 0.45f)) * 2.4f), 0.0f, 1.0f);
				const gfloat wide = crack / (gfloat) POST * 1.4f * reach * (0.5f + cloud (v * 30.0f, 3.0f + b, 33));
				const gfloat off = fabsf (u - at);
				/* the cover comes off when the crack is a millimetre and more */
				const gfloat falls = (crack * 1e3f - 1.2f) * 0.26f - fabsf (v - (b == 0 ? 0.66f : 0.36f)) * 3.2f + 0.45f * (cloud (v * 16.0f, 5.0f + b * 3.0f, 34) - 0.5f);
				const gfloat edge = CLAMP (falls * 3.0f, 0.3f, 1.0f) * (0.15f + 0.10f * cloud (v * 34.0f, 8.0f + b * 3.0f, 35) + 0.05f * cloud (v * 140.0f, 9.0f, 37));

				if (crack > 0.0f && reach > 0.0f)
				{
					split = MAX (split, CLAMP ((wide * 0.5f + 0.0026f - off) / 0.0030f, 0.0f, 1.0f) * reach);
					weep = MAX (weep, reach * expf (-off * off / 0.0016f) * CLAMP (crack * 1e3f * 0.9f, 0.0f, 0.75f) *
					            (0.35f + 0.9f * cloud (u * 60.0f, v * 5.0f, 36)));
				}
				if (falls > 0.0f && off < edge)
				{
					/* darker towards the rim, where it is steep */
					spall = CLAMP ((edge - off) / 0.035f, 0.2f, 1.0f);
					if (off < 0.030f)
						steel = 1.0f - off * off / (0.030f * 0.030f);
				}
			}
			c->relief[i] = -gone * (1.0f - 0.8f * stone) * 0.9f - 0.0022f * hole - 0.0040f * split - 1.6e-4f * fine;
			if (spall > 0.0f)
				c->relief[i] = -0.012f - 0.004f * coarse - 0.0015f * fine + 0.010f * sqrtf (steel);
			for (k = 0; k < 3; k++)
			{
				static const gfloat rust[3] = { 0.47f, 0.24f, 0.11f };
				static const gfloat pebble[3] = { 0.52f, 0.46f, 0.39f };
				/* weather makes it darker, and there is green at its foot */
				const gfloat damp = CLAMP ((v - 0.80f) * 3.0f, 0.0f, 0.5f) * bare;
				gfloat       value = (gfloat) color[k] * (0.92f + 0.10f * fine + 0.08f * coarse) * (1.0f - 0.16f * bare * cloud (u * 5.0f, v * 9.0f, 24));

				value += (pebble[k] * (0.7f + 0.7f * cloud (u * 20.0f, v * 150.0f, 25)) - value) * stone * 0.7f;
				value *= 1.0f - damp * (k == 1 ? 0.25f : 0.55f);
				value *= 1.0f - 0.45f * hole;
				if (spall > 0.0f)
				{
					value = (gfloat) color[k] * (0.45f + 0.35f * spall) * (0.80f + 0.35f * coarse + 0.20f * fine);
					value += (rust[k] * (0.55f + 0.7f * fine) - value) * (steel > 0.0f ? 0.96f : 0.30f);
				}
				value += (rust[k] - value) * CLAMP (weep, 0.0f, 0.9f) * (steel > 0.0f ? 0.0f : 1.0f);
				c->color[3 * i + k] = value * (1.0f - 0.78f * split * (spall > 0.0f ? 0.0f : 1.0f));
			}
			c->rough[i] = 0.93f;
			c->metal[i] = 0.0f;
		}
	}
	skin_paint (&shore->post_skin, c, (gfloat) POST, 1.7f);
}

static void
chair_paint (Shore *shore)
{
	Canvas       *c = shore->canvas;
	const gdouble color[3] = { of (shore->chair, "red"), of (shore->chair, "green"), of (shore->chair, "blue") };
	const gfloat  brittle = (gfloat) CLAMP (1.0 - log (of (shore->chair, "strain-at-break") / 0.004) / log (3.0 / 0.004), 0.0, 1.0);
	gint          x, y, k;

	/* it gets dull, chalky and dirty, and covered with a net of fine cracks */
	for (y = 0; y < SIDE; y++)
		for (x = 0; x < SIDE; x++)
		{
			const gint   i = y * SIDE + x;
			const gfloat u = (gfloat) x / SIDE, v = (gfloat) y / SIDE;
			const gfloat net = MIN (fabsf (cloud (u * 17.0f, v * 17.0f, 41) - 0.5f), fabsf (cloud (u * 23.0f, v * 23.0f, 42) - 0.5f));
			const gfloat split = CLAMP (1.0f - net / 0.010f, 0.0f, 1.0f) * CLAMP (brittle * 2.2f - 1.0f, 0.0f, 0.6f);
			const gfloat dirt = brittle * (0.05f + 0.20f * cloud (u * 6.0f, v * 6.0f, 43) * cloud (u * 30.0f, v * 30.0f, 44));

			c->relief[i] = -6e-4f * split;
			for (k = 0; k < 3; k++)
				c->color[3 * i + k] = (gfloat) color[k] * (1.0f - dirt * (k == 2 ? 1.25f : k == 1 ? 0.85f : 0.9f)) * (1.0f - 0.5f * split);
			c->rough[i] = 0.30f + 0.62f * brittle;
			c->metal[i] = 0.0f;
		}
	skin_paint (&shore->chair_skin, c, 0.45f, 0.45f);
}

static void
turn (LrgEntity3D  *entity,
      const gfloat *at,
      gfloat        about_x,
      gfloat        about_y,
      gfloat        about_z)
{
	const gfloat axes[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
	const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat       x[4], y[4], z[4], a[4], q[4], m[16];

	lrg_math3d_quat_from_axis_angle (axes[0], about_x, x);
	lrg_math3d_quat_from_axis_angle (axes[1], about_y, y);
	lrg_math3d_quat_from_axis_angle (axes[2], about_z, z);
	lrg_math3d_quat_multiply (y, x, a);
	lrg_math3d_quat_multiply (a, z, q);
	lrg_math3d_compose_quat (at, q, one, m);
	lrg_entity3d_set_local_matrix (entity, m);
}

/* a chair of seat, back and legs; what falls when its legs break */
static const struct
{
	gfloat at[3], size[3];
	gfloat lies[3], turned[3];
} chair_boxes[CHAIR_BOXES] = {
	{ { 0.00f, 0.43f, 0.00f }, { 0.46f, 0.030f, 0.44f }, { -0.02f, 0.115f, 0.04f }, { 0.22f, 0.25f, 0.05f } },
	{ { 0.00f, 0.88f, -0.225f }, { 0.46f, 0.055f, 0.025f }, { 0.00f, 0.09f, -0.62f }, { -1.35f, 0.15f, 0.03f } },
	{ { -0.15f, 0.65f, -0.215f }, { 0.055f, 0.42f, 0.018f }, { -0.17f, 0.06f, -0.42f }, { -1.42f, 0.15f, 0.06f } },
	{ { -0.05f, 0.65f, -0.215f }, { 0.055f, 0.42f, 0.018f }, { -0.06f, 0.06f, -0.40f }, { -1.42f, 0.15f, 0.02f } },
	{ { 0.05f, 0.65f, -0.215f }, { 0.055f, 0.42f, 0.018f }, { 0.05f, 0.06f, -0.41f }, { -1.42f, 0.15f, 0.04f } },
	{ { 0.15f, 0.65f, -0.215f }, { 0.055f, 0.42f, 0.018f }, { 0.20f, 0.025f, -0.36f }, { -1.55f, 0.60f, 0.06f } },
	{ { -0.21f, 0.21f, 0.20f }, { 0.040f, 0.42f, 0.040f }, { -0.36f, 0.022f, 0.24f }, { 1.57f, 0.90f, 0.00f } },
	{ { 0.21f, 0.21f, 0.20f }, { 0.040f, 0.42f, 0.040f }, { 0.33f, 0.022f, 0.30f }, { 1.57f, -0.60f, 0.00f } },
	{ { -0.21f, 0.21f, -0.20f }, { 0.040f, 0.42f, 0.040f }, { -0.24f, 0.022f, -0.14f }, { 1.57f, 1.45f, 0.00f } },
	{ { 0.21f, 0.21f, -0.20f }, { 0.040f, 0.42f, 0.040f }, { 0.30f, 0.022f, -0.06f }, { 1.57f, 0.30f, 0.00f } },
	{ { 0.00f, 0.38f, 0.21f }, { 0.40f, 0.050f, 0.020f }, { 0.05f, 0.026f, 0.42f }, { 0.10f, 0.35f, 0.00f } }
};

#define CHAIR_X (0.20f)
#define CHAIR_Z (0.45f)
#define CHAIR_TURN (0.55f)

static void
chair_place (Shore   *shore,
             gdouble  since)       /* s since it broke; below 0: it stands */
{
	guint i;
	guint k;

	for (i = 0; i < CHAIR_BOXES; i++)
	{
		/* it falls as things fall, half a metre in a third of a second */
		const gfloat way = since <= 0.0 ? 0.0f : (gfloat) CLAMP ((since / 0.33) * (since / 0.33), 0.0, 1.0);
		gfloat       at[3];

		for (k = 0; k < 3; k++)
			at[k] = chair_boxes[i].at[k] + (chair_boxes[i].lies[k] - chair_boxes[i].at[k]) * way;
		{
			/* it stands a little turned */
			const gfloat x = at[0], z = at[2];

			at[0] = CHAIR_X + cosf (CHAIR_TURN) * x + sinf (CHAIR_TURN) * z;
			at[2] = CHAIR_Z - sinf (CHAIR_TURN) * x + cosf (CHAIR_TURN) * z;
		}
		turn (shore->boxes[i], at, chair_boxes[i].turned[0] * way + (i > 0 && i < 6 ? -0.10f * (1.0f - way) : 0.0f), CHAIR_TURN + chair_boxes[i].turned[1] * way,
		      chair_boxes[i].turned[2] * way);
	}
}

static void
shore_furnish (Stage *stage,
               Shore *shore)
{
	g_autoptr(LrgMaterial) dark = plain (0.17f, 0.17f, 0.18f, 0.7f, 0.0f);
	g_autoptr(LrgMaterial) stone = plain (0.42f, 0.41f, 0.40f, 0.95f, 0.0f);
	gint                   i;

	skin_init (&shore->plate_skin);
	skin_init (&shore->beam_skin);
	skin_init (&shore->roof_skin);
	skin_init (&shore->post_skin);
	skin_init (&shore->chair_skin);

	/* the plate between two posts of slate */
	(void) add_box (stage, shore->plate_skin.material, -2.30f, 0.78f, 0.0f, 1.0f, 1.0f, 0.006f);
	(void) add_box (stage, dark, -2.83f, 0.70f, 0.0f, 0.07f, 1.40f, 0.07f);
	(void) add_box (stage, dark, -1.77f, 0.70f, 0.0f, 0.07f, 1.40f, 0.07f);
	/* the beam on two stones, seen from above and in front */
	(void) add_box (stage, shore->beam_skin.material, -1.32f, 0.32f, 1.05f, 1.7f, (gfloat) BEAM, (gfloat) BEAM);
	(void) add_box (stage, stone, -1.92f, 0.12f, 1.05f, 0.22f, 0.24f, 0.26f);
	(void) add_box (stage, stone, -0.72f, 0.12f, 1.05f, 0.22f, 0.24f, 0.26f);
	/* the chair */
	for (i = 0; i < CHAIR_BOXES; i++)
		shore->boxes[i] = add_box (stage, shore->chair_skin.material, 0.0f, 0.0f, 0.0f, chair_boxes[i].size[0], chair_boxes[i].size[1], chair_boxes[i].size[2]);
	chair_place (shore, -1.0);
	/* a small roof that leans towards who looks */
	{
		LrgEntity3D *sheet = add_box (stage, shore->roof_skin.material, 0.0f, 0.0f, 0.0f, 1.25f, 0.95f, 0.008f);
		const gfloat at[3] = { 1.36f, 1.22f, 0.0f };

		turn (sheet, at, -0.62f, 0.0f, 0.0f);
		/* standing seams */
		for (i = 0; i < 4; i++)
		{
			LrgEntity3D *seam = add_box (stage, shore->roof_skin.material, 0.0f, 0.0f, 0.0f, 0.012f, 0.95f, 0.030f);
			const gfloat where[3] = { 1.36f - 0.62f + 0.4133f * (gfloat) i, 1.22f + 0.012f, 0.016f };

			turn (seam, where, -0.62f, 0.0f, 0.0f);
		}
	}
	(void) add_box (stage, dark, 0.82f, 0.45f, 0.30f, 0.07f, 0.90f, 0.07f);
	(void) add_box (stage, dark, 1.90f, 0.45f, 0.30f, 0.07f, 0.90f, 0.07f);
	(void) add_box (stage, dark, 0.82f, 0.72f, -0.30f, 0.07f, 1.44f, 0.07f);
	(void) add_box (stage, dark, 1.90f, 0.72f, -0.30f, 0.07f, 1.44f, 0.07f);
	/* the post, turned a little */
	{
		LrgEntity3D *post = add_box (stage, shore->post_skin.material, 0.0f, 0.0f, 0.0f, (gfloat) POST, 1.7f, (gfloat) POST);
		const gfloat at[3] = { 2.50f, 0.85f, 0.25f };

		turn (post, at, 0.0f, -0.35f, 0.0f);
	}
}

/* slabs of old concrete under it all */
static void
lay_quay (Stage *stage,
          Skin  *skin)
{
	g_autofree Canvas *c = g_new0 (Canvas, 1);
	gint               x, y, k;

	skin_init (skin);
	for (y = 0; y < SIDE; y++)
		for (x = 0; x < SIDE; x++)
		{
			const gint   i = y * SIDE + x;
			const gfloat u = (gfloat) x / SIDE, v = (gfloat) y / SIDE;
			const gfloat edge = MIN (MIN (u, 1.0f - u), MIN (v, 1.0f - v));
			const gfloat fine = grain (x, y, 61), wide = cloud (u * 4.0f, v * 4.0f, 62), spots = cloud (u * 30.0f, v * 30.0f, 63);
			const gfloat joint = CLAMP (1.0f - edge / 0.006f, 0.0f, 1.0f);
			const gfloat shade = (0.82f + 0.22f * wide + 0.12f * (spots - 0.5f) + 0.10f * (fine - 0.5f)) * (1.0f - 0.55f * joint);

			c->relief[i] = 6e-4f * fine + 0.0015f * spots - 0.008f * joint;
			for (k = 0; k < 3; k++)
				c->color[3 * i + k] = (0.55f - 0.012f * (gfloat) k) * shade;
			c->rough[i] = 0.95f;
		}
	skin_paint (skin, c, 1.5f, 1.5f);
	for (y = 0; y < 3; y++)
		for (x = 0; x < 9; x++)
			(void) add_box (stage, skin->material, -6.0f + 1.5f * (gfloat) x, -0.02f, -0.45f + 1.5f * (gfloat) y, 1.5f, 0.05f, 1.5f);
}

#define FILM_YEARS (62.0)

static void
caption (const gchar *head,
         const gchar *first,
         const gchar *second,
         gint         x)
{
	say (head, x, HEIGHT - 104, 22);
	say (first, x, HEIGHT - 72, 18);
	say (second, x, HEIGHT - 44, 18);
}

static int
run_years (Stage *stage)
{
	Shore         shore;
	Skin          quay;
	const gdouble end = MIN (stage->to, FILM_YEARS);
	gdouble       broke_at = -1.0;
	gdouble       holes = 0.0;
	guint         frame;
	guint         painted = 0;

	shore_make (&shore);
	shore_furnish (stage, &shore);
	lay_quay (stage, &quay);
	for (frame = 0; frame / 60.0 < end; frame++)
	{
		const gdouble t = frame / 60.0;
		/* the first years slower, for much of it happens at once */
		const gdouble s = CLAMP ((t - 3.0) / 55.0, 0.0, 1.0);
		const gdouble years = YEARS * (0.35 * s + 0.65 * s * s);
		const gfloat  eye[3] = { -0.35f + 0.55f * (gfloat) (t / FILM_YEARS), 1.72f, 5.35f };
		const gfloat  at[3] = { -0.02f, 0.62f, 0.0f };
		gchar         a[96], b[96];

		shore_look (&shore, years);
		if (shore.broke >= 0.0 && broke_at < 0.0)
			broke_at = t;
		if (!stage_wants (stage, t))
			continue;
		/* each picture every fifth frame, one after the other */
		if (painted == 0 || frame % 5 == 0)
			holes = metal_paint (&shore.plate_skin, shore.canvas, shore.plate, NULL, 1.0f, 1.0f, 11, 0.38f, 0.4f);
		if (painted == 0 || frame % 5 == 1)
			beam_paint (&shore);
		if (painted == 0 || frame % 5 == 2)
			chair_paint (&shore);
		if (painted == 0 || frame % 5 == 3)
			(void) metal_paint (&shore.roof_skin, shore.canvas, shore.roof, NULL, 1.25f, 0.95f, 12, 0.30f, 0.4f);
		if (painted == 0 || frame % 5 == 4)
			post_paint (&shore);
		painted++;
		if (broke_at >= 0.0)
			chair_place (&shore, t - broke_at);
		look_from (stage->world, eye, at);
		stage_begin (stage);
		DrawRectangle (0, HEIGHT - 116, WIDTH, 116, (Color) { 0, 0, 0, 120 });
		g_snprintf (a, sizeof a, "%.*f years at the sea", years < 3.0 ? 1 : 0, years);
		say (a, 24, 18, 32);
		g_snprintf (a, sizeof a, "%.2f mm of 3.00 left", 1e3 * lrg_ageing_get_thickness (shore.plate));
		{
			gdouble crust;

			(void) lrg_ageing_get_mass (shore.plate, &crust, NULL);
			if (holes >= 0.001)
				g_snprintf (b, sizeof b, "holes in %.1f %% of it", 100.0 * holes);
			else
				g_snprintf (b, sizeof b, "%.1f kg/m2 of rust on it", crust);
		}
		caption ("steel plate", a, b, 24);
		g_snprintf (a, sizeof a, "bears %.0f %% of when new", 100.0 * of (shore.beam, "bending-strength") * pow (lrg_ageing_get_thickness (shore.beam) / BEAM, 2.0) /
		            lrg_substance_ask (substance ("oak"), "bending-strength", 288.0, 0.0, 0.0));
		g_snprintf (b, sizeof b, "weather took %.1f mm", 0.5e3 * (BEAM - lrg_ageing_get_thickness (shore.beam)));
		caption ("oak beam", a, b, 290);
		g_snprintf (a, sizeof a, "stretches %.*f %%", of (shore.chair, "strain-at-break") > 0.1 ? 0 : 1, 100.0 * MAX (of (shore.chair, "strain-at-break"), 0.001));
		if (shore.broke >= 0.0)
			g_snprintf (b, sizeof b, "broke after %.0f years", shore.broke);
		else
			g_snprintf (b, sizeof b, "breaks below 2 %%");
		caption ("plastic chair", a, b, 545);
		g_snprintf (a, sizeof a, "%.0f um of 700 gone", 1e6 * (ROOF - lrg_ageing_get_thickness (shore.roof)));
		g_snprintf (b, sizeof b, "%s", lrg_ageing_get_amount (shore.roof, "corrosion", NULL) < 1e-6 ? "" : lrg_ageing_get_amount (shore.roof, "corrosion", NULL) < 6e-6 ? "a brown skin" : "patina, which keeps it");
		caption ("copper roof", a, b, 770);
		g_snprintf (a, sizeof a, "salt %.0f mm deep, steel at 40", 1e3 * of (shore.post, "crust-depth"));
		if (lrg_ageing_get_crack_width (shore.post) > 0.0)
			g_snprintf (b, sizeof b, "bars rust: cracks of %.1f mm", 1e3 * lrg_ageing_get_crack_width (shore.post));
		else
			g_snprintf (b, sizeof b, "no cracks");
		caption ("concrete post", a, b, 1000);
		if (!stage_end (stage))
			break;
	}
	skin_clear (&quay);
	shore_clear (&shore);
	return 0;
}

static int
print_years (void)
{
	Shore shore;
	guint year;

	shore_make (&shore);
	g_print ("year  steel mm  rust kg/m2 | oak bears  gone mm | plastic stretches | copper um | salt mm  crack mm  bar um\n");
	for (year = 0; year <= 50; year += year < 10 ? 1 : 5)
	{
		gdouble crust;

		shore_look (&shore, year);
		(void) lrg_ageing_get_mass (shore.plate, &crust, NULL);
		g_print ("%4u  %8.3f  %10.2f | %9.3f %8.2f | %17.4f | %9.2f | %7.1f %9.2f %7.0f\n", year, 1e3 * lrg_ageing_get_thickness (shore.plate), crust,
		         of (shore.beam, "bending-strength") / lrg_substance_ask (substance ("oak"), "bending-strength", 288.0, 0.0, 0.0),
		         1e3 * (BEAM - lrg_ageing_get_thickness (shore.beam)), of (shore.chair, "strain-at-break"),
		         1e6 * (ROOF - lrg_ageing_get_thickness (shore.roof)), 1e3 * of (shore.post, "crust-depth"), 1e3 * lrg_ageing_get_crack_width (shore.post),
		         1e6 * (0.012 - lrg_ageing_get_thickness (shore.bar)));
	}
	g_free (shore.canvas);
	shore.canvas = NULL;
	shore_clear (&shore);
	return 0;
}

/* ==========================================================================
 * A painted plate with a scratch
 * ========================================================================== */

#define FILM_SCRATCH (30.0)
#define SCRATCHED    (0.60)      /* m, both ways */

static gfloat
off_line (gfloat x,
          gfloat y,
          gfloat x0,
          gfloat y0,
          gfloat x1,
          gfloat y1)
{
	const gfloat dx = x1 - x0, dy = y1 - y0;
	const gfloat s = CLAMP (((x - x0) * dx + (y - y0) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);

	return hypotf (x - x0 - s * dx, y - y0 - s * dy);
}

static int
run_scratch (Stage *stage)
{
	static const gchar * const with[2] = { "paint alone", "zinc under the paint" };
	/* where somebody dragged a nail over it, by shares of its side */
	static const gfloat  lines[][4] = { { 0.16f, 0.30f, 0.47f, 0.24f }, { 0.47f, 0.24f, 0.80f, 0.36f }, { 0.30f, 0.56f, 0.66f, 0.50f } };
	const gdouble        end = MIN (stage->to, FILM_SCRATCH);
	g_autoptr(LrgClimate) sea = lrg_climate_new ("sea");
	LrgAgeing           *plates[2] = { NULL, NULL };
	g_autofree gfloat   *off = g_new (gfloat, SIDE * SIDE);
	g_autofree Canvas   *canvas = g_new0 (Canvas, 1);
	g_autoptr(LrgMaterial) dark = plain (0.17f, 0.17f, 0.18f, 0.7f, 0.0f);
	Skin                 skins[2];
	Skin                 quay;
	gdouble              length = 0.0;
	gboolean             first = TRUE;
	guint                frame;
	guint                i;
	guint                k;

	for (i = 0; i < SIDE * SIDE; i++)
	{
		const gfloat x = ((gfloat) (i % SIDE) + 0.5f) / SIDE, y = ((gfloat) (i / SIDE) + 0.5f) / SIDE;
		const gfloat shake = 0.004f * (cloud (x * 40.0f, y * 40.0f, 51) - 0.5f);

		off[i] = 1.0f;
		for (k = 0; k < G_N_ELEMENTS (lines); k++)
			off[i] = MIN (off[i], (gfloat) SCRATCHED * off_line (x, y + shake, lines[k][0], lines[k][1], lines[k][2], lines[k][3]));
	}
	for (k = 0; k < G_N_ELEMENTS (lines); k++)
		length += SCRATCHED * hypot (lines[k][2] - lines[k][0], lines[k][3] - lines[k][1]);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgAgeing) zinc = lrg_ageing_new_of (substance ("zinc"), 85e-6, 1);
		g_autoptr(LrgAgeing) paint = lrg_ageing_new_of (substance ("paint"), 160e-6, 1);

		plates[i] = lrg_ageing_new_of (substance ("mild-steel"), 0.003, 1);
		if (i == 1)
			(void) lrg_ageing_add_coat (plates[i], zinc);
		(void) lrg_ageing_add_coat (plates[i], paint);
		lrg_ageing_set_climate (plates[i], sea);
		lrg_ageing_keep_map (plates[i]);
		lrg_ageing_scratch (plates[i], length / (SCRATCHED * SCRATCHED), 2e-3);
		skin_init (&skins[i]);
		(void) add_box (stage, skins[i].material, i == 0 ? -0.36f : 0.36f, 1.15f, 0.8f, (gfloat) SCRATCHED, (gfloat) SCRATCHED, 0.006f);
		(void) add_box (stage, dark, i == 0 ? -0.36f : 0.36f, 0.43f, 0.76f, 0.06f, 0.84f, 0.06f);
	}
	lay_quay (stage, &quay);
	for (frame = 0; frame / 60.0 < end; frame++)
	{
		const gdouble t = frame / 60.0;
		const gdouble years = 20.0 * CLAMP ((t - 2.0) / 25.0, 0.0, 1.0);
		const gfloat  eye[3] = { -0.10f + 0.2f * (gfloat) (t / FILM_SCRATCH), 1.32f, 2.55f };
		const gfloat  at[3] = { 0.0f, 1.08f, 0.8f };
		gchar         a[96], b[96];

		if (!stage_wants (stage, t))
			continue;
		for (i = 0; i < 2; i++)
			if (first || frame % 4 == 2 * i)
			{
				lrg_ageing_look (plates[i], years * LRG_YEAR);
				(void) metal_paint (&skins[i], canvas, plates[i], off, (gfloat) SCRATCHED, (gfloat) SCRATCHED, 17, 0.35f, 0.32f);
			}
		first = FALSE;
		look_from (stage->world, eye, at);
		stage_begin (stage);
		DrawRectangle (0, HEIGHT - 116, WIDTH, 116, (Color) { 0, 0, 0, 120 });
		g_snprintf (a, sizeof a, "%.1f years at the sea, scratched on the first day", years);
		say (a, 24, 18, 30);
		for (i = 0; i < 2; i++)
		{
			gdouble deepest;

			(void) lrg_ageing_get_amount (plates[i], "corrosion", &deepest);
			g_snprintf (a, sizeof a, "%.1f %% bare, rust has crept %.0f mm under the paint", 100.0 * lrg_ageing_get_bare_share (plates[i]), 1e3 * lrg_ageing_get_creep (plates[i]));
			g_snprintf (b, sizeof b, "%.2f mm of steel gone in the scratch", 1e3 * deepest);
			caption (with[i], a, b, i == 0 ? 90 : 690);
		}
		if (!stage_end (stage))
			break;
	}
	for (i = 0; i < 2; i++)
	{
		skin_clear (&skins[i]);
		g_clear_object (&plates[i]);
	}
	skin_clear (&quay);
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	static gchar      *film = NULL;
	static gchar      *data = NULL;
	static gboolean    scratch = FALSE;
	static gboolean    numbers = FALSE;
	static gdouble     moment = -1.0;
	static gdouble     from = 0.0;
	static gdouble     to = 1e9;
	static gchar     **rest = NULL;
	const GOptionEntry entries[] = {
		{ "scratch", 's', 0, G_OPTION_ARG_NONE, &scratch, "A painted plate with a scratch", NULL },
		{ "numbers", 'n', 0, G_OPTION_ARG_NONE, &numbers, "Say what becomes of the things, without a picture", NULL },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film to FILE (needs ffmpeg)", "FILE" },
		{ "from", 0, 0, G_OPTION_ARG_DOUBLE, &from, "Begin the film at SECONDS", "SECONDS" },
		{ "to", 0, 0, G_OPTION_ARG_DOUBLE, &to, "End it there", "SECONDS" },
		{ "picture", 'p', 0, G_OPTION_ARG_DOUBLE, &moment, "Write the picture after SECONDS to the file named last", "SECONDS" },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Where the levels are (data)", "DIR" },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &rest, NULL, "[PICTURE]" },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new ("- what time does to things");
	g_autoptr(GError)         error = NULL;
	Stage                     stage;
	int                       status;

	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("ageing: %s\n", error->message);
		return 2;
	}
	if (moment >= 0.0 && (rest == NULL || rest[0] == NULL))
	{
		g_printerr ("ageing: --picture needs a file\n");
		return 2;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("ageing: %s\n", error->message);
		return 1;
	}
	/* nothing of this goes on in a game that does not ask for it */
	lrg_ageing_settings_set_all (lrg_ageing_settings_get_default (), 1.0);
	if (numbers)
		return print_years ();
	memset (&stage, 0, sizeof stage);
	stage.from = moment >= 0.0 ? moment : from;
	stage.to = to;
	stage.picture = moment >= 0.0 ? rest[0] : NULL;
	stage.hidden = film != NULL || stage.picture != NULL;
	if (!stage_open (&stage, data != NULL ? data : "data", "shore.rlevel"))
		return 1;
	if (film != NULL)
	{
		g_autofree gchar *quoted = g_shell_quote (film);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - "
		                                             "-c:v libx264 -crf 20 -pix_fmt yuv420p %s", WIDTH, HEIGHT, quoted);

		stage.pipe = popen (command, "w");
	}
	status = scratch ? run_scratch (&stage) : run_years (&stage);
	if (stage.pipe != NULL)
		pclose (stage.pipe);
	g_clear_object (&stage.target);
	g_clear_object (&stage.world);
	g_clear_object (&stage.renderer);
	g_clear_object (&stage.window);
	return status;
}
