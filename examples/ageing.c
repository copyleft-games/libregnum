/* ageing.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What time and heat do to things (LrgAgeing, LrgHeating): fifty years at the sea in a
 * minute for a plate of steel, a beam of oak, a plastic chair, a roof of copper and a
 * post of concrete; a painted plate with a scratch; a fire that takes steel, aluminium,
 * oak, plastic and paper side by side.
 *
 *   ageing                                  fifty years, in a window
 *   ageing --scratch                        the painted plate
 *   ageing --fire                           the fire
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

	lrg_ageing_fill_map (thing, NULL, NULL, scratches, across, SIDE, SIDE, seed, canvas->color, canvas->relief, crust);
	for (i = 0; i < SIDE * SIDE; i++)
	{
		const gboolean paint = coated && canvas->relief[i] > 1e-5f && crust[i] < 0.7f;
		const gfloat   under = paint ? coat_rough : bare_rough;

		canvas->rough[i] = under + (0.92f - under) * crust[i];
		/* no mirror: there is little around to be seen in one */
		canvas->metal[i] = paint ? 0.0f : 0.45f * (1.0f - crust[i]);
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

/* ==========================================================================
 * A fire that takes five materials side by side
 * ========================================================================== */

#define BAYS      (5)
#define COLUMNS   (24)
#define ROWS      (28)            /* of the paper */
#define MOST      (28)
#define SPAN      (0.74f)         /* m between the piers */
#define LONG      (0.84f)         /* m of a strip, with what lies on them */
#define BAY       (0.93f)         /* m from one hearth to the next */
#define LIES      (0.62f)         /* m above the floor */
#define TRAY      (0.13f)
#define DEEP      (0.12f)         /* m of a strip, towards who looks */
#define PAPER_W   (0.42f)
#define PAPER_H   (0.40f)
#define FIRE_ENDS (12.0 * 60.0)
#define DROPS     (7)
#define TRAY_W    (0.60f)         /* m inside of its rims */
#define TRAY_D    (0.15f)

typedef struct
{
	LrgHeating         *parts[MOST];
	guint               n;
	gdouble             thickness;
	gdouble             was;           /* kg/m2 in the beginning */
	gfloat              middle;        /* x of the hearth */
	gdouble             bend[COLUMNS]; /* 1/m it stays bent by */
	gfloat              y[COLUMNS + 1];
	gboolean            gone[MOST];
	gdouble             since[MOST];   /* s since it is ash */
	GrlMesh            *mesh;
	Skin                skin;
	GrlTexture         *glow;
	LrgLiquidParticles *pool;
	gdouble             flames;        /* W/m2, evened out */
	gdouble             soot;          /* kg/(m2 s), evened out */
	gdouble             soot_was;
	gdouble             melted;        /* share that ran off */
	gdouble             burnt;         /* share that went off as gas */
	LrgHeating         *puddle;        /* what dripped off and burns on in the tray */
	gdouble             puddle_left;   /* m of it */
	LrgEntity3D        *puddle_box;
	LrgEntity3D        *drops[DROPS];
	gdouble             dripping;      /* share that runs off in a second */
} Strip;

static const struct
{
	const gchar *material;
	const gchar *title;
	gdouble      thickness;
} strips[BAYS] = {
	{ "mild-steel", "steel, 3 mm", 0.003 },
	{ "aluminium", "aluminium, 8 mm", 0.008 },
	{ "oak", "oak, 40 mm", 0.040 },
	{ "polypropylene", "polypropylene, 12 mm", 0.012 },
	{ "paper", "paper, 0.4 mm", 0.0004 }
};

/* flames and smoke: noise that rises, on a sheet that faces who looks */
static const gchar flame_shader[] =
	"#version 330\n"
	"in vec2 fragTexCoord; in vec4 fragColor; out vec4 finalColor;\n"
	"uniform float time; uniform float strength; uniform float soot; uniform float seed; uniform float smoke;\n"
	"float h(vec2 p){ p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }\n"
	"float n(vec2 p){ vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);\n"
	"  return mix(mix(h(i), h(i + vec2(1, 0)), f.x), mix(h(i + vec2(0, 1)), h(i + vec2(1, 1)), f.x), f.y); }\n"
	"float fbm(vec2 p){ return 0.5 * n(p) + 0.27 * n(p * 2.1 + 7.0) + 0.15 * n(p * 4.3 + 3.0) + 0.08 * n(p * 8.7); }\n"
	"void main(){\n"
	"  vec2 uv = vec2(fragTexCoord.x * 2.0 - 1.0, 1.0 - fragTexCoord.y);\n"
	"  if (smoke > 0.0) {\n"
	"    vec2 q = vec2(uv.x * 1.6 + seed, uv.y * 2.4 - time * 0.42);\n"
	"    float sway = (fbm(q * 0.7) - 0.5) * 1.3 * uv.y;\n"
	"    float across = smoothstep(1.0, 0.1, abs(uv.x + sway) / (0.40 + 0.55 * uv.y));\n"
	"    float d = smoothstep(0.30, 0.75, fbm(q * vec2(1.6, 1.2) + sway)) * across;\n"
	"    d *= smoothstep(0.0, 0.22, uv.y) * smoothstep(1.0, 0.45, uv.y);\n"
	"    finalColor = vec4(vec3(0.045, 0.040, 0.037), clamp(d * smoke, 0.0, 0.85));\n"
	"    return;\n"
	"  }\n"
	"  float t = time * 1.75;\n"
	"  vec2 p = vec2(uv.x * 3.3 + seed, uv.y * 1.9 - t);\n"
	"  float warp = (fbm(p * 0.9) - 0.5) * (0.25 + 0.9 * uv.y);\n"
	"  float x = uv.x + warp * 0.55;\n"
	"  float body = fbm(vec2(x * 4.6 + seed * 1.7, uv.y * 1.55 - t * 1.15));\n"
	"  float tongues = 0.55 + 0.75 * n(vec2(x * 3.1 + seed, t * 0.55));\n"
	"  float top = uv.y / max(strength * tongues, 0.02);\n"
	"  float f = body * 1.55 + 0.30 - top * 1.05;\n"
	"  f *= smoothstep(1.0, 0.72, abs(x)) * smoothstep(0.0, 0.14, uv.y) * smoothstep(1.0, 0.8, uv.y);\n"
	"  f = clamp(f, 0.0, 1.0); f = f * f * (3.0 - 2.0 * f);\n"
	"  vec3 thin = mix(vec3(0.75, 0.16, 0.02), vec3(1.0, 0.62, 0.20), smoothstep(0.25, 0.95, f));\n"
	"  vec3 fat = mix(vec3(0.62, 0.11, 0.01), vec3(1.0, 0.70, 0.26), smoothstep(0.15, 0.8, f));\n"
	"  vec3 c = mix(thin * 0.62, fat * 1.05, soot);\n"
	"  finalColor = vec4(c * f * fragColor.a, 1.0);\n"
	"}\n";

/* EN 1991-1-2, 3.2.3: burning oil, in kelvin; then it is put out */
static gdouble
fire_gas (gdouble seconds)
{
	const gdouble m = MIN (seconds, FIRE_ENDS) / 60.0;
	const gdouble gas = 1080.0 * (1.0 - 0.325 * exp (-0.167 * m) - 0.675 * exp (-2.5 * m));

	return seconds <= 0.0 ? 293.15 : 293.15 + gas * (seconds < FIRE_ENDS ? 1.0 : exp (-(seconds - FIRE_ENDS) / 25.0));
}

/* What a hot thing shines with, for a screen: red from 800 K, then orange and yellow
 * (Planck's law at 610, 545 and 465 nm). */
static void
shine (gdouble  kelvin,
       gfloat  *out)
{
	static const gdouble waves[3] = { 610e-9, 545e-9, 465e-9 };
	guint c;

	for (c = 0; c < 3; c++)
	{
		const gdouble light = pow (waves[0] / waves[c], 5.0) *
		                      exp (0.014387769 / waves[0] / 1330.0 - 0.014387769 / waves[c] / MAX (kelvin, 300.0));

		out[c] = (gfloat) MIN (pow (light, 1.0 / 2.2), 1.0);
	}
}

static gfloat
strip_x (const Strip *strip,
         guint        i)
{
	return strip->middle + LONG * ((gfloat) i / COLUMNS - 0.5f);
}

/* Top, front and bottom of a strip as thick, as deep and as bent as it is. */
static void
strip_shape (const Strip *strip,
             gfloat      *position,
             gfloat      *normal)
{
	guint i, k, v = 0;

	for (i = 0; i <= COLUMNS; i++)
	{
		const guint  a = i > 0 ? i - 1 : 0, b = MIN (i, COLUMNS - 1u);
		const guint  after = MIN (i + 1, (guint) COLUMNS), before = i > 0 ? i - 1 : 0;
		const gfloat slope = (strip->y[after] - strip->y[before]) / (LONG * (gfloat) (after - before) / COLUMNS);
		const gfloat length = sqrtf (1.0f + slope * slope);
		const gfloat y = strip->y[i];
		const gfloat thick = strip->gone[a] || strip->gone[b] ? 0.0f :
		                     0.5f * (gfloat) (lrg_heating_get_thickness (strip->parts[a]) + lrg_heating_get_thickness (strip->parts[b]));
		/* what burns or runs off goes from the edges too */
		const gfloat left = thick > 0.0f ? 0.5f * DEEP * CLAMP (0.35f + 0.65f * thick / (gfloat) strip->thickness, 0.0f, 1.0f) : 0.0f;
		const gfloat at[6][5] = {
			{ y + thick, -left, 0, 1, 0 }, { y + thick, left, 0, 1, 0 },
			{ y + thick, left, 0, 0, 1 }, { y, left, 0, 0, 1 },
			{ y, left, 0, -1, 0 }, { y, -left, 0, -1, 0 }
		};

		for (k = 0; k < 6; k++, v++)
		{
			position[3 * v] = strip_x (strip, i);
			position[3 * v + 1] = at[k][0];
			position[3 * v + 2] = at[k][1];
			normal[3 * v] = -slope / length * at[k][3];
			normal[3 * v + 1] = at[k][3] / length;
			normal[3 * v + 2] = at[k][4];
		}
	}
}

static GrlMesh *
strip_mesh (const Strip *strip)
{
	static const gfloat  one[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
	static const guint16 first[3] = { 0, 1, 2 };
	GrlMesh             *mesh = grl_mesh_new_custom (one, 3, one, first, 3);
	Mesh                *handle = grl_mesh_get_handle (mesh);
	Mesh                 m;
	guint                i, k, f = 0;

	memset (&m, 0, sizeof m);
	m.vertexCount = 6 * (COLUMNS + 1);
	m.triangleCount = 6 * COLUMNS;
	m.vertices = RL_MALLOC (sizeof (float) * 3 * (gsize) m.vertexCount);
	m.normals = RL_MALLOC (sizeof (float) * 3 * (gsize) m.vertexCount);
	m.texcoords = RL_MALLOC (sizeof (float) * 2 * (gsize) m.vertexCount);
	m.indices = RL_MALLOC (sizeof (unsigned short) * 3 * (gsize) m.triangleCount);
	strip_shape (strip, m.vertices, m.normals);
	for (i = 0; i <= COLUMNS; i++)
		for (k = 0; k < 6; k++)
		{
			/* each side has a third of the picture */
			m.texcoords[2 * (6 * i + k)] = (gfloat) i / COLUMNS;
			m.texcoords[2 * (6 * i + k) + 1] = 1.0f - (gfloat) (k / 2 + k % 2) / 3.0f;
		}
	for (i = 0; i < COLUMNS; i++)
		for (k = 0; k < 3; k++)
		{
			const guint a = 6 * i + 2 * k;
			const guint corner[6] = { a, a + 1, a + 7, a, a + 7, a + 6 };
			guint       c;

			for (c = 0; c < 6; c++)
				m.indices[f++] = (unsigned short) corner[c];
		}
	UploadMesh (&m, true);
	/* the wrapper unloads what it holds */
	UnloadMesh (*handle);
	*handle = m;
	return mesh;
}

/* The temperature, the flames, the bend and what runs off, @dt further. */
static void
strip_step (Strip    *strip,
            guint     bay,
            gdouble   seconds,
            gdouble   dt)
{
	const gdouble  gas = fire_gas (seconds);
	const gboolean paper = bay == BAYS - 1;
	gdouble        flames = 0.0, soot = 0.0, left = 0.0, gone = 0.0, ran = 0.0;
	gdouble        down = 0.0, slope = 0.0, load;
	guint          i, k;

	for (i = 0; i < strip->n; i++)
	{
		/* the middle of a hearth is hotter than its ends; what hangs is hotter below */
		const gdouble way = 2.0 * (i + 0.5) / strip->n - 1.0;
		const gdouble by = paper ? 1.0 - 0.9 * (strip->n - 1.0 - i) / strip->n : 1.0 - 0.28 * way * way;
		LrgHeatFace   f;
		LrgHeatBooks  b;

		for (k = 0; k < 2; k++)
		{
			gdouble watts = 0.0;

			lrg_heat_face_init (&f, 293.15 + (gas - 293.15) * by, seconds < FIRE_ENDS ? 35.0 : 12.0);
			f.flame = seconds < FIRE_ENDS;
			/* the oil has used up a third of the oxygen */
			f.oxygen = seconds < FIRE_ENDS ? 0.65 : 1.0;
			/* the flames of what burns below lick up at the paper */
			if (paper)
			{
				guint below;

				/* a decimetre high */
				for (below = i + 1; below < MIN (i + 8, strip->n); below++)
					if (lrg_heating_is_burning (strip->parts[below], k, NULL))
						f.temperature = MAX (f.temperature, 1150.0 - 70.0 * (below - i));
			}
			/* through the flames it sees the cold hall, too */
			f.radiant = pow (0.7 * pow (f.temperature, 4.0) + 0.3 * pow (293.15, 4.0), 0.25);
			f.fall = 0.5 * DEEP;
			lrg_heating_set_face (strip->parts[i], k, &f);
			if (lrg_heating_is_burning (strip->parts[i], k, &watts))
				flames += watts;
		}
		lrg_heating_advance (strip->parts[i], dt);
		lrg_heating_get_books (strip->parts[i], &b);
		soot += b.soot + 0.3 * b.smoke;
		left += b.solid + b.char_left + b.ash + b.water;
		gone += b.smoke + b.burnt + b.char_burnt + b.steam;
		ran += b.melt + b.slag;
		if (paper)
		{
			/* char of paper hardly holds together, ash not at all */
			if (b.solid < 0.02 * strip->was)
				strip->since[i] += b.char_left > 0.0 ? 0.25 * dt : dt;
			continue;
		}
		if (strip->pool != NULL)
		{
			const gfloat lip[3] = { CLAMP (strip->middle + LONG * ((gfloat) (i + 0.5) / COLUMNS - 0.5f), strip->middle - 0.27f, strip->middle + 0.27f),
			                        strip->y[i] - 0.012f, 0.035f * sinf ((gfloat) i * 2.4f) };

			(void) lrg_heating_pour (strip->parts[i], strip->pool, 0, 0, lip, 0.010f, LONG * DEEP / COLUMNS);
		}
		if (lrg_heating_get_thickness (strip->parts[i]) < 0.05 * strip->thickness)
			strip->gone[i] = TRUE;
	}
	strip->dripping += ((ran / (strip->was * strip->n) - strip->melted) / dt - strip->dripping) * -expm1 (-dt / 1.5);
	strip->melted = ran / (strip->was * strip->n);
	strip->burnt = gone / (strip->was * strip->n);
	/* what burns has no time to set: it goes on in the tray when all of it is there */
	if (bay == 3)
	{
		const gdouble whole = strip->was * LONG * DEEP;

		if (strip->puddle == NULL)
			strip->puddle_left = strip->melted * whole / (TRAY_W * TRAY_D) / 905.0;
		if (strip->puddle == NULL && strip->melted + strip->burnt > 0.97)
			strip->puddle = lrg_heating_new_of (substance (strips[bay].material), LRG_HEAT_PLATE, strip->puddle_left, 0.0, 620.0);
		if (strip->puddle != NULL)
		{
			LrgHeatFace  f;
			LrgHeatBooks b;
			gdouble      watts = 0.0;

			lrg_heat_face_init (&f, gas, seconds < FIRE_ENDS ? 25.0 : 10.0);
			f.oxygen = seconds < FIRE_ENDS ? 0.65 : 1.0;
			f.flame = TRUE;
			lrg_heating_set_face (strip->puddle, 0, &f);
			lrg_heat_face_init (&f, 293.15 + 0.4 * (gas - 293.15), 10.0);
			lrg_heating_set_face (strip->puddle, 1, &f);
			lrg_heating_advance (strip->puddle, dt);
			lrg_heating_get_books (strip->puddle, &b);
			strip->puddle_left = lrg_heating_get_thickness (strip->puddle);
			strip->burnt += (b.burnt + b.smoke) * TRAY_W * TRAY_D / whole;
			soot += (b.soot + 0.3 * b.smoke) * TRAY_W * TRAY_D / (LONG * DEEP) * strip->n;
			if (lrg_heating_is_burning (strip->puddle, 0, &watts))
				flames += watts * strip->n;
		}
	}
	strip->flames += (flames / strip->n - strip->flames) * -expm1 (-dt / 1.5);
	strip->soot += (MAX (soot - strip->soot_was, 0.0) / strip->n / dt - strip->soot) * -expm1 (-dt / 2.0);
	strip->soot_was = soot;
	if (paper)
		return;

	/* A beam on two piers that bears itself.  Each place bends as hot as it is, and does not
	 * bend back when it cools. */
	load = left / strip->n * 9.80665;
	for (i = 0; i < COLUMNS; i++)
	{
		const gdouble x = (i + 0.5) / COLUMNS * LONG - 0.5 * (LONG - SPAN);
		const gdouble moment = x > 0.0 && x < SPAN ? 0.5 * load * x * (SPAN - x) : 0.0;
		gdouble       bow = moment > 0.0 && !strip->gone[i] ? lrg_heating_get_bow (strip->parts[i], moment) : 0.0;

		/* where it bears no more it gives way as fast as a hot bar does, until it hangs */
		bow = MIN (bow, strip->bend[i] + 0.15 * dt);
		strip->bend[i] = MIN (MAX (strip->bend[i], bow), 3.2);
	}
	/* from how it bends to where it is */
	strip->y[0] = 0.0f;
	for (i = 0; i < COLUMNS; i++)
	{
		slope += strip->bend[i] * LONG / COLUMNS;
		down += slope * LONG / COLUMNS;
		strip->y[i + 1] = (gfloat) down;
	}
	for (i = 0; i <= COLUMNS; i++)
		strip->y[i] = MAX (LIES + strip->y[i] - (gfloat) (down * i / COLUMNS), TRAY + 0.05f);
}

static void
strip_paint (Strip   *strip,
             guint    bay,
             Canvas  *c,
             gdouble  time)
{
	static const gchar * const names[] = { "red", "green", "blue" };
	static const gfloat        rough[BAYS] = { 0.42f, 0.30f, 0.85f, 0.35f, 0.9f };
	g_autofree guint8         *glow = g_malloc (4 * SIDE * SIDE);
	const gboolean             paper = bay == BAYS - 1, wood = bay == 2;
	gdouble                    color[MOST][3], hot[MOST], coal[MOST], embers[MOST];
	gint                       x, y, k;
	guint                      i;

	for (i = 0; i < strip->n; i++)
	{
		LrgHeatBooks b;

		for (k = 0; k < 3; k++)
			color[i][k] = lrg_heating_ask (strip->parts[i], names[k], 293.0, 0.0, 0.0);
		lrg_heating_get_books (strip->parts[i], &b);
		hot[i] = MAX (lrg_heating_get_face_temperature (strip->parts[i], 0), lrg_heating_get_face_temperature (strip->parts[i], 1));
		coal[i] = wood || paper ? CLAMP (lrg_heating_get_char_depth (strip->parts[i], 0) / (0.12 * strip->thickness), 0.0, 1.0) : 0.0;
		embers[i] = b.char_left > 0.0 ? 1.0 : 0.0;
	}
	for (y = 0; y < SIDE; y++)
		for (x = 0; x < SIDE; x++)
		{
			const gint    at = y * SIDE + x;
			guint8       *shines = &glow[4 * ((SIDE - 1 - y) * SIDE + x)];
			const gfloat  u = (gfloat) x / SIDE, v = (gfloat) y / SIDE;
			/* the fire does not go along a ruler */
			const gfloat  fray = paper ? 2.2f * (cloud (u * 5.0f, 1.0f, 71) - 0.5f) + (cloud (u * 19.0f, v * 19.0f, 72) - 0.5f) :
			                     0.5f * (cloud (v * 9.0f, u * 20.0f, 73) - 0.5f);
			const gfloat  place = CLAMP ((paper ? v : u) * (gfloat) strip->n - 0.5f + fray, 0.0f, (gfloat) strip->n - 1.001f);
			const guint   a = (guint) place;
			const gfloat  s = place - (gfloat) a;
			const gfloat  charred = (gfloat) (coal[a] * (1.0f - s) + coal[a + 1] * s);
			const gdouble kelvin = hot[a] * (1.0f - s) + hot[a + 1] * s;
			gfloat        light[3], shade = 1.0f, dim = 1.0f;

			c->relief[at] = 0.0f;
			c->rough[at] = rough[bay];
			c->metal[at] = bay < 2 ? 0.85f : 0.0f;
			if (wood)
			{
				/* char cracks into scales across the grain, and embers glow in the cracks */
				const gfloat cu = u * 24.0f + 0.7f * cloud (u * 9.0f, v * 30.0f, 81);
				const gfloat cv = v * 13.0f + 0.7f * cloud (u * 30.0f, v * 9.0f, 82) + 0.5f * (gfloat) ((gint) cu & 1);
				const gfloat edge = MAX (fabsf (cu - floorf (cu) - 0.5f), fabsf (cv - floorf (cv) - 0.5f));
				const gfloat crack = CLAMP ((edge - 0.40f) * 10.0f, 0.0f, 1.0f) * charred;
				const gfloat fibre = cloud (u * 20.0f, v * 260.0f, 83);
				const gfloat flicker = cloud (u * 11.0f + (gfloat) time * 0.05f, v * 11.0f - (gfloat) time * 0.21f, 85);

				shade = (0.78f + 0.4f * fibre) * (1.0f - 0.6f * crack) * (1.0f + 0.5f * charred * cloud (u * 24.0f, v * 13.0f, 84));
				c->relief[at] = -0.0022f * crack - 2e-4f * fibre;
				dim = 0.10f + 1.05f * crack + 0.75f * flicker * flicker * flicker;
			}
			else if (bay == 0)
				/* scale that lifts in flakes */
				shade = 1.0f + 0.12f * (cloud (u * 60.0f, v * 30.0f, 86) - 0.5f) * (gfloat) CLAMP ((kelvin - 500.0) / 400.0, 0.0, 1.0);
			else if (paper)
			{
				const gfloat   ash = (gfloat) (strip->since[a] * (1.0f - s) + strip->since[a + 1] * s);
				const gfloat   row = v * 34.0f, in_row = row - floorf (row);
				const gboolean print = in_row > 0.45f && in_row < 0.80f && u > 0.10f && u < 0.90f && v > 0.08f && v < 0.92f &&
				                       cloud (u * 60.0f, floorf (row) * 3.7f, 74) > 0.36f;
				const gfloat   flake = 0.7f * cloud (u * 13.0f, v * 13.0f, 75) + 0.3f * cloud (u * 47.0f, v * 47.0f, 76);

				if (print && charred < 0.5f)
					shade = 0.45f;
				/* ash bears nothing: it leaves in flakes */
				c->relief[at] = ash > 0.0f && flake < 0.20f + 0.10f * ash ? NAN : 4e-4f * cloud (u * 30.0f, v * 30.0f, 77) * charred;
				dim = (gfloat) MAX (embers[a], embers[a + 1]) * (0.15f + 1.2f * powf (cloud (u * 40.0f, v * 40.0f - (gfloat) time, 78), 2.0f));
			}
			shine (kelvin, light);
			for (k = 0; k < 3; k++)
			{
				c->color[3 * at + k] = (gfloat) (color[a][k] * (1.0f - s) + color[a + 1][k] * s) * shade;
				shines[k] = (guint8) (CLAMP (light[k] * dim, 0.0f, 1.0f) * 255.0f);
			}
			shines[3] = 255;
		}
	skin_paint (&strip->skin, c, paper ? PAPER_W : LONG, paper ? PAPER_H : 0.2f);
	texture_update (strip->glow, glow);
}

static void
strip_open (Stage *stage,
            Strip *strip,
            guint  bay)
{
	LrgSubstance        *stuff = substance (strips[bay].material);
	g_autoptr(LrgLiquid) melt = NULL;
	LrgHeatBooks         b;
	guint                i;

	memset (strip, 0, sizeof *strip);
	strip->n = bay == BAYS - 1 ? ROWS : COLUMNS;
	strip->thickness = strips[bay].thickness;
	strip->middle = ((gfloat) bay - 0.5f * (BAYS - 1)) * BAY;
	for (i = 0; i < strip->n; i++)
		strip->parts[i] = lrg_heating_new_of (stuff, LRG_HEAT_PLATE, strip->thickness, 0.0, 293.15);
	lrg_heating_get_books (strip->parts[0], &b);
	strip->was = b.solid + b.water;
	for (i = 0; i <= COLUMNS; i++)
		strip->y[i] = LIES;
	if (stage == NULL)
		return;

	skin_init (&strip->skin);
	strip->glow = texture_new (FALSE);
	lrg_material_set_texture (strip->skin.material, LRG_MATERIAL_SLOT_EMISSION, strip->glow);
	lrg_material_set_emission_color (strip->skin.material, 1.0f, 1.0f, 1.0f);
	lrg_material_set_emission_strength (strip->skin.material, 2.5f);
	if (bay == BAYS - 1)
		(void) add_box (stage, strip->skin.material, strip->middle, LIES + 0.24f - 0.5f * PAPER_H, 0.0f, PAPER_W, PAPER_H, 0.001f);
	else
	{
		g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new ();
		g_autoptr(GrlModel)                 model = NULL;
		g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();

		strip->mesh = strip_mesh (strip);
		model = grl_model_new_from_mesh (strip->mesh);
		lrg_mesh_renderer_component_set_model (drawn, model);
		lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (strip->skin.material));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (drawn));
		lrg_world3d_add_entity (stage->world, entity);
	}
	/* what melts before the oil goes out has a tray to run into */
	melt = lrg_heating_create_melt (strip->parts[0], FALSE);
	if (melt != NULL && melt->freezing_point < 1300.0f && bay == 1)
	{
		const gfloat min[3] = { strip->middle - 0.30f, TRAY, -0.075f };
		const gfloat size[3] = { 0.60f, 0.62f, 0.15f };

		strip->pool = lrg_liquid_particles_new (melt, min, size, 0.010f, 24000, LRG_AIR_BACKEND_AUTO, NULL, NULL);
	}
	if (bay == 3)
	{
		g_autoptr(LrgMaterial) amber = plain (0.62f, 0.57f, 0.46f, 0.12f, 0.0f);

		strip->puddle_box = add_box (stage, amber, strip->middle, -1.0f, 0.0f, TRAY_W, 1.0f, TRAY_D);
		for (i = 0; i < DROPS; i++)
			strip->drops[i] = add_box (stage, amber, strip->middle, -1.0f, 0.0f, 0.007f, 0.018f, 0.007f);
	}
	if (strip->pool != NULL)
	{
		g_autoptr(LrgLiquidParticlesComponent) component = lrg_liquid_particles_component_new (strip->pool);
		g_autoptr(LrgEntity3D)                 entity = lrg_entity3d_new ();

		lrg_liquid_renderer_set_foam (lrg_liquid_particles_component_get_renderer (component), 0.0f);
		lrg_liquid_renderer_set_smoothing (lrg_liquid_particles_component_get_renderer (component), 2.5f);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
		lrg_world3d_add_entity (stage->world, entity);
	}
}

/* how many seconds of the fire go by in a second of the film, @seconds into it */
static gdouble
fire_pace (gdouble seconds)
{
	/* the paper as fast as it burns, the rest faster */
	if (seconds < 11.0)
		return 3.0;
	if (seconds < 28.0)
		return 1.0;
	return seconds < 690.0 ? MIN (1.0 + (seconds - 28.0) * 0.6, 18.0) : MIN (18.0 + (seconds - 690.0) * 0.3, 35.0);
}

#define FILM_FIRE (76.0)

/* A sheet of flames or smoke from @bottom up. */
static void
flame_sheet (Shader        flame,
             const Strip  *strip,
             gfloat        wide,
             gfloat        bottom,
             gfloat        tall,
             gfloat        z,
             guint8        alpha,
             gfloat        strength,
             gfloat        fat,
             gfloat        smoke,
             gfloat        seed,
             gfloat        time)
{
	SetShaderValue (flame, GetShaderLocation (flame, "time"), &time, SHADER_UNIFORM_FLOAT);
	SetShaderValue (flame, GetShaderLocation (flame, "strength"), &strength, SHADER_UNIFORM_FLOAT);
	SetShaderValue (flame, GetShaderLocation (flame, "soot"), &fat, SHADER_UNIFORM_FLOAT);
	SetShaderValue (flame, GetShaderLocation (flame, "seed"), &seed, SHADER_UNIFORM_FLOAT);
	SetShaderValue (flame, GetShaderLocation (flame, "smoke"), &smoke, SHADER_UNIFORM_FLOAT);
	rlBegin (RL_QUADS);
	rlColor4ub (255, 255, 255, alpha);
	rlTexCoord2f (0, 1);
	rlVertex3f (strip->middle - wide, bottom, z);
	rlTexCoord2f (1, 1);
	rlVertex3f (strip->middle + wide, bottom, z);
	rlTexCoord2f (1, 0);
	rlVertex3f (strip->middle + wide, bottom + tall, z);
	rlTexCoord2f (0, 0);
	rlVertex3f (strip->middle - wide, bottom + tall, z);
	rlEnd ();
	rlDrawRenderBatchActive ();
}

static gfloat
hearth_burns (gdouble seconds)
{
	return seconds <= 0.0 ? 0.0f : (gfloat) CLAMP (seconds < FIRE_ENDS ? 0.25 + seconds / 12.0 : 1.0 - (seconds - FIRE_ENDS) / 25.0, 0.0, 1.0);
}

static void
draw_flames (Shader        flame,
             const Strip  *all,
             const gfloat *eye,
             const gfloat *look,
             gdouble       time,
             gdouble       seconds)
{
	const gfloat hearth = hearth_burns (seconds);
	Camera3D     camera;
	guint        i;

	memset (&camera, 0, sizeof camera);
	camera.position = (Vector3) { eye[0], eye[1], eye[2] };
	camera.target = (Vector3) { look[0], look[1], look[2] };
	camera.up = (Vector3) { 0.0f, 1.0f, 0.0f };
	camera.fovy = 37.0f;
	camera.projection = CAMERA_PERSPECTIVE;
	BeginMode3D (camera);
	rlDisableDepthMask ();
	rlDisableBackfaceCulling ();
	BeginShaderMode (flame);
	BeginBlendMode (BLEND_ADDITIVE);
	for (i = 0; i < BAYS; i++)
	{
		const Strip *strip = &all[i];
		const gfloat own = sqrtf ((gfloat) CLAMP (strip->flames / 260e3, 0.0, 1.0));
		const gfloat seed = 3.7f * (gfloat) i;

		/* the oil: behind the strip and, thinner, before it */
		if (hearth > 0.02f)
		{
			flame_sheet (flame, strip, 0.40f, TRAY - 0.08f, 0.84f, -0.10f, 215, 0.90f * hearth, 0.25f, 0.0f, seed, (gfloat) time);
			flame_sheet (flame, strip, 0.40f, TRAY - 0.08f, 0.84f, 0.10f, 88, 0.90f * hearth, 0.25f, 0.0f, seed + 11.0f, (gfloat) time);
		}
		/* and its own */
		if (own > 0.05f)
			flame_sheet (flame, strip, i == BAYS - 1 ? 0.25f : 0.38f, i == BAYS - 1 ? LIES - 0.22f : strip->puddle != NULL ? TRAY - 0.10f : strip->y[COLUMNS / 2] - 0.09f, 0.95f, 0.075f, 200,
			             0.95f * own, 0.95f, 0.0f, seed + 22.0f, (gfloat) time);
	}
	EndBlendMode ();
	BeginBlendMode (BLEND_ALPHA);
	for (i = 0; i < BAYS; i++)
	{
		const gfloat thick = (gfloat) CLAMP (all[i].soot * 900.0, 0.0, 1.0);

		if (thick > 0.01f)
			flame_sheet (flame, &all[i], 0.62f, LIES + 0.16f, 1.35f, 0.02f, 255, 0.0f, 1.0f, thick, 5.3f * (gfloat) i, (gfloat) time);
	}
	EndBlendMode ();
	EndShaderMode ();
	rlEnableBackfaceCulling ();
	rlEnableDepthMask ();
	EndMode3D ();
}

/* the plastic on its way down, and in its tray */
static void
strip_drip (Strip  *strip,
            gdouble t)
{
	const gfloat deep = (gfloat) strip->puddle_left;
	const gfloat size[3] = { 1.0f, MAX (deep, 1e-4f), 1.0f };
	const gfloat at[3] = { strip->middle, deep > 2e-4f ? TRAY + 0.5f * deep : -1.0f, 0.0f };
	guint        i;

	if (strip->puddle_box == NULL)
		return;
	lrg_entity3d_set_scale (strip->puddle_box, size);
	lrg_entity3d_set_position (strip->puddle_box, at);
	for (i = 0; i < DROPS; i++)
	{
		/* each falls for a third of a second and waits for the next */
		const gdouble turn = t * (1.6 + 0.23 * i) + 0.37 * i;
		const gdouble way = (turn - floor (turn)) / (1.6 + 0.23 * i);
		const gfloat  x = grain ((gint) floor (turn), (gint) i, 95);
		const guint   place = (guint) (x * 0.7f * COLUMNS + 0.15f * COLUMNS);
		const gfloat  y = strip->y[place] - (gfloat) (0.5 * 9.81 * way * way);
		const gfloat  where[3] = { strip_x (strip, place), strip->dripping * 90.0 > grain ((gint) floor (turn), (gint) i, 96) && y > TRAY ? y : -1.0f,
		                           0.08f * (grain ((gint) floor (turn), (gint) i, 97) - 0.5f) };

		lrg_entity3d_set_position (strip->drops[i], where);
	}
}

static void
strip_caption (const Strip *strip,
               guint        bay)
{
	const guint middle = strip->n / 2;
	gchar       a[96], b[96];

	b[0] = '\0';
	if (bay == 3 && strip->puddle != NULL)
		g_snprintf (a, sizeof a, strip->puddle_left > 1e-5 ? "all in the tray, %.1f mm deep" : "nothing is left", 1e3 * strip->puddle_left);
	else if (bay == BAYS - 1)
		g_snprintf (a, sizeof a, strip->since[0] > 0.0 ? "%.0f %% left, char and ash" : "%.0f %% left", 100.0 * (1.0 - strip->burnt));
	else if (strip->gone[middle])
		g_snprintf (a, sizeof a, "gone in the middle");
	else
		g_snprintf (a, sizeof a, "%.0f C in the middle", lrg_heating_get_temperature (strip->parts[middle], NAN) - 273.15);
	if (bay == 0)
		g_snprintf (b, sizeof b, "sags by %.0f mm", 1e3 * (LIES - strip->y[COLUMNS / 2]));
	else if (bay == 1)
		g_snprintf (b, sizeof b, "%.0f %% has run off", 100.0 * strip->melted);
	else if (bay == 2)
		g_snprintf (b, sizeof b, "%.0f mm of 40 still sound", 1e3 * lrg_heating_get_sound_thickness (strip->parts[middle]));
	else if (bay == 3 && strip->puddle != NULL && strip->puddle_left <= 1e-5)
		g_snprintf (b, sizeof b, "it burnt in the tray");
	else if (bay == 3 && strip->puddle != NULL)
		g_snprintf (b, sizeof b, "%.0f %% burnt", MIN (100.0 * strip->burnt, 100.0));
	else if (bay == 3)
		g_snprintf (b, sizeof b, "%.0f %% dripped, %.0f %% burnt", 100.0 * strip->melted, 100.0 * strip->burnt);
	caption (strips[bay].title, a, b, 34 + (gint) bay * 250);
}

static void
hearths_furnish (Stage *stage)
{
	g_autoptr(LrgMaterial) brick = plain (0.33f, 0.17f, 0.12f, 0.95f, 0.0f);
	g_autoptr(LrgMaterial) iron = plain (0.10f, 0.10f, 0.11f, 0.6f, 0.3f);
	const gfloat           pier = 0.5f * SPAN + 0.045f;
	guint                  i;

	for (i = 0; i < BAYS; i++)
	{
		const gfloat x = ((gfloat) i - 0.5f * (BAYS - 1)) * BAY;

		(void) add_box (stage, brick, x - pier, 0.5f * LIES - 0.002f, 0.0f, 0.09f, LIES, 0.24f);
		(void) add_box (stage, brick, x + pier, 0.5f * LIES - 0.002f, 0.0f, 0.09f, LIES, 0.24f);
		/* the tray and its rims */
		(void) add_box (stage, iron, x, TRAY - 0.012f, 0.0f, 0.66f, 0.020f, 0.20f);
		(void) add_box (stage, iron, x, TRAY + 0.005f, 0.085f, 0.66f, 0.025f, 0.010f);
		(void) add_box (stage, iron, x - 0.31f, TRAY + 0.005f, 0.0f, 0.010f, 0.025f, 0.17f);
		(void) add_box (stage, iron, x + 0.31f, TRAY + 0.005f, 0.0f, 0.010f, 0.025f, 0.17f);
		if (i < BAYS - 1)
			continue;
		/* a wire to hang the paper from */
		(void) add_box (stage, iron, x, LIES + 0.243f, 0.0f, SPAN + 0.14f, 0.006f, 0.006f);
		(void) add_box (stage, iron, x - pier, LIES + 0.12f, 0.0f, 0.012f, 0.25f, 0.012f);
		(void) add_box (stage, iron, x + pier, LIES + 0.12f, 0.0f, 0.012f, 0.25f, 0.012f);
	}
}

static int
run_fire (Stage *stage)
{
	static Strip       all[BAYS];
	g_autofree Canvas *canvas = g_new0 (Canvas, 1);
	const gdouble      end = MIN (stage->to, FILM_FIRE);
	LrgEntity3D       *glows[2] = { lrg_world3d_find_by_name (stage->world, "Glow left"), lrg_world3d_find_by_name (stage->world, "Glow right") };
	Skin               floor;
	Texture2D          dust;
	Shader             flame = LoadShaderFromMemory (NULL, flame_shader);
	gdouble            seconds = -2.0;
	gboolean           first = TRUE;
	guint              frame, i, k;

	lay_quay (stage, &floor);
	lrg_material_set_base_color (floor.material, 0.42f, 0.40f, 0.38f, 1.0f);
	{
		Image noise = GenImageWhiteNoise (256, 256, 0.5f);

		dust = LoadTextureFromImage (noise);
		SetTextureWrap (dust, TEXTURE_WRAP_REPEAT);
		UnloadImage (noise);
	}
	hearths_furnish (stage);
	for (i = 0; i < BAYS; i++)
		strip_open (stage, &all[i], i);
	for (frame = 0; frame / 60.0 < end; frame++)
	{
		const gdouble t = frame / 60.0;
		const gdouble pace = fire_pace (seconds);
		const gfloat  eye[3] = { 0.0f, 1.95f, 4.30f - 0.15f * (gfloat) (t / FILM_FIRE) };
		const gfloat  look[3] = { 0.0f, 0.47f, 0.0f };
		gchar         a[96];

		seconds += pace / 60.0;
		for (i = 0; i < BAYS; i++)
		{
			const gfloat around = (gfloat) (293.15 + 0.8 * (fire_gas (seconds) - 293.15));

			if (seconds > 0.0)
				strip_step (&all[i], i, seconds, pace / 60.0);
			if (all[i].pool == NULL)
				continue;
			lrg_liquid_particles_set_surroundings (all[i].pool, around, 25.0f, around, 60.0f);
			(void) lrg_liquid_particles_advance (all[i].pool, 1.0f / 60.0f);
		}
		if (!stage_wants (stage, t))
			continue;
		for (i = 0; i < BAYS; i++)
		{
			if (first || frame % BAYS == i)
				strip_paint (&all[i], i, canvas, t);
			if (all[i].mesh != NULL)
			{
				Mesh     *m = grl_mesh_get_handle (all[i].mesh);
				const int size = (int) sizeof (float) * 3 * m->vertexCount;

				strip_shape (&all[i], m->vertices, m->normals);
				UpdateMeshBuffer (*m, 0, m->vertices, size, 0);
				UpdateMeshBuffer (*m, 2, m->normals, size, 0);
			}
		}
		for (k = 0; k < 2; k++)
			if (glows[k] != NULL)
			{
				/* the light of flames comes from here and there */
				const gfloat at[3] = { (k == 0 ? -1.2f : 1.2f) + 0.10f * (cloud ((gfloat) t * 6.0f, (gfloat) k, 91) - 0.5f),
				                       hearth_burns (seconds) > 0.02f ? 0.72f + 0.12f * cloud ((gfloat) t * 8.0f, (gfloat) k, 92) : -30.0f, 0.55f };

				lrg_entity3d_set_position (glows[k], at);
			}
		strip_drip (&all[3], t);
		first = FALSE;
		look_from (stage->world, eye, look);
		stage_begin (stage);
		draw_flames (flame, all, eye, look, t, seconds);
		/* a little grain, or the dark wall shows steps */
		BeginBlendMode (BLEND_ADDITIVE);
		DrawTextureRec (dust, (Rectangle) { (gfloat) (frame * 37 % 256), (gfloat) (frame * 91 % 256), WIDTH, HEIGHT }, (Vector2) { 0, 0 }, (Color) { 9, 9, 9, 255 });
		EndBlendMode ();
		DrawRectangle (0, HEIGHT - 116, WIDTH, 116, (Color) { 0, 0, 0, 140 });
		if (seconds < 0.0)
			g_snprintf (a, sizeof a, "five things, and oil that is lit under them");
		else
			g_snprintf (a, sizeof a, "%u:%02u   %s %.0f C", (guint) (seconds / 60.0), (guint) fmod (seconds, 60.0),
			            seconds < FIRE_ENDS ? "in the fire" : "the fire is out,", fire_gas (seconds) - 273.15);
		say (a, 24, 18, 30);
		if (pace > 1.0)
		{
			g_snprintf (a, sizeof a, "%.0f times as fast", pace);
			say (a, 24, 54, 20);
		}
		for (i = 0; i < BAYS; i++)
			strip_caption (&all[i], i);
		if (!stage_end (stage))
			break;
	}
	UnloadShader (flame);
	UnloadTexture (dust);
	skin_clear (&floor);
	for (i = 0; i < BAYS; i++)
	{
		for (k = 0; k < all[i].n; k++)
			g_clear_object (&all[i].parts[k]);
		g_clear_object (&all[i].pool);
		g_clear_object (&all[i].puddle);
		g_clear_object (&all[i].mesh);
		g_clear_object (&all[i].glow);
		skin_clear (&all[i].skin);
	}
	return 0;
}

static int
print_fire (void)
{
	static Strip all[BAYS];
	guint        i, k, n;

	for (i = 0; i < BAYS; i++)
		strip_open (NULL, &all[i], i);
	g_print (" time  fire C | steel C  sag mm | aluminium C  sag mm  run off | oak C  sound mm | plastic C  dripped  burnt | paper left\n");
	for (n = 1; n <= 12000; n++)
	{
		const gdouble s = 0.1 * n;

		for (i = 0; i < BAYS; i++)
			strip_step (&all[i], i, s, 0.1);
		if (n % 300 != 0 && !(n < 120 && n % 20 == 0))
			continue;
		g_print ("%5.0f  %6.0f | %7.0f %7.0f | %11.0f %7.0f %7.0f%% | %5.0f %9.1f | %9.0f %7.0f%% %5.0f%% | %8.0f%%\n", s, fire_gas (s) - 273.15,
		         lrg_heating_get_temperature (all[0].parts[COLUMNS / 2], NAN) - 273.15, 1e3 * (LIES - all[0].y[COLUMNS / 2]),
		         lrg_heating_get_temperature (all[1].parts[COLUMNS / 2], NAN) - 273.15, 1e3 * (LIES - all[1].y[COLUMNS / 2]), 100.0 * all[1].melted,
		         lrg_heating_get_temperature (all[2].parts[COLUMNS / 2], NAN) - 273.15, 1e3 * lrg_heating_get_sound_thickness (all[2].parts[COLUMNS / 2]),
		         lrg_heating_get_temperature (all[3].parts[COLUMNS / 2], NAN) - 273.15, 100.0 * all[3].melted, 100.0 * all[3].burnt, 100.0 * (1.0 - all[4].burnt));
	}
	for (i = 0; i < BAYS; i++)
	{
		for (k = 0; k < all[i].n; k++)
			g_clear_object (&all[i].parts[k]);
		g_clear_object (&all[i].puddle);
	}
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	static gchar      *film = NULL;
	static gchar      *data = NULL;
	static gboolean    scratch = FALSE;
	static gboolean    fire = FALSE;
	static gboolean    numbers = FALSE;
	static gdouble     moment = -1.0;
	static gdouble     from = 0.0;
	static gdouble     to = 1e9;
	static gchar     **rest = NULL;
	const GOptionEntry entries[] = {
		{ "scratch", 's', 0, G_OPTION_ARG_NONE, &scratch, "A painted plate with a scratch", NULL },
		{ "fire", 'F', 0, G_OPTION_ARG_NONE, &fire, "A fire that takes five materials side by side", NULL },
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
	(void) lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "decay, heat", NULL);
	if (numbers)
		return fire ? print_fire () : print_years ();
	memset (&stage, 0, sizeof stage);
	stage.from = moment >= 0.0 ? moment : from;
	stage.to = to;
	stage.picture = moment >= 0.0 ? rest[0] : NULL;
	stage.hidden = film != NULL || stage.picture != NULL;
	if (!stage_open (&stage, data != NULL ? data : "data", fire ? "hearth.rlevel" : "shore.rlevel"))
		return 1;
	if (film != NULL)
	{
		g_autofree gchar *quoted = g_shell_quote (film);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - "
		                                             "-c:v libx264 -crf 21 -pix_fmt yuv420p %s", WIDTH, HEIGHT, quoted);

		stage.pipe = popen (command, "w");
	}
	status = fire ? run_fire (&stage) : scratch ? run_scratch (&stage) : run_years (&stage);
	if (stage.pipe != NULL)
		pclose (stage.pipe);
	g_clear_object (&stage.target);
	g_clear_object (&stage.world);
	g_clear_object (&stage.renderer);
	g_clear_object (&stage.window);
	return status;
}
