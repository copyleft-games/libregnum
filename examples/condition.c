/* condition.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What things have been through (LrgCondition): a glass of water thrown at cotton,
 * wool and waxed cotton on a line, seen from near, from 120 m, and from near again
 * while they dry; and a painted sheet of steel with scratches, left out for sixty
 * years.
 *
 *   condition                               in a window
 *   condition --film cloth.mp4              a film (needs ffmpeg)
 *   condition --rust --film rust.mp4        sixty years of a sheet of steel
 *   condition --picture 6 cloth.png         one moment
 *   condition --compare                     how much the coarser detail differs, by frame;
 *                                           with --picture both pictures at that moment
 *   condition --bench                       what its pictures cost on the graphics card
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define WIDTH   (1280)
#define HEIGHT  (720)
#define PICTURE (256)      /* pixels of a cloth's texture */
#define N_CLOTH (3)
#define N_DROPS (160)
#define GLASS   (0.150)    /* kg thrown at each */
#define CLOTH_W (0.80)
#define CLOTH_H (1.00)
#define HOUR    (3600.0)

typedef struct
{
	const gchar          *name;
	const gchar          *stuff;
	gfloat                color[3];
	gdouble               thickness;
	gdouble               weight;     /* dry, kg */
	gfloat                x;
	LrgConditionTraits    traits;
	LrgCloth             *cloth;
	GrlMesh              *mesh;
	GrlTexture           *albedo;
	GrlTexture           *orm;
	LrgCondition         *finest;     /* the same without any saving: to compare, and for the count */
	gfloat               *noise;
	gdouble               dripped;
	gdouble               dried;
	gdouble               owed;       /* drops not yet drawn, kg */
} Cloth;

typedef struct
{
	LrgEntity3D *entity;
	gfloat       position[3];
	gfloat       velocity[3];
	gboolean     falls;
} Drop;

typedef struct
{
	GrlWindow           *window;
	LrgWorld3DRenderer  *renderer;
	GrlRenderTexture    *target;
	LrgWorld3D          *world;
	LrgConditionKinds   *kinds;
	LrgConditionSurface *surface;
	LrgConditionStore   *store;
	Cloth                cloths[N_CLOTH];
	Drop                 drops[N_DROPS];
	guint                next_drop;
	guint                water;
	gdouble              time;        /* of the world, s */
	gboolean             finest;      /* draw without any saving */
	guint32              random;
} Yard;

static gdouble
random_unit (Yard *yard)
{
	yard->random ^= yard->random << 13;
	yard->random ^= yard->random >> 17;
	yard->random ^= yard->random << 5;
	return (yard->random >> 8) / 16777216.0;
}

static GrlTexture *
texture_new (guint side)
{
	g_autofree guint8   *pixels = g_malloc0 (4 * side * side);
	g_autoptr(GrlImage)  image = grl_image_new_from_pixels ((gint) side, (gint) side, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	GrlTexture          *texture = grl_texture_new_from_image (image);

	GenTextureMipmaps (grl_texture_get_handle (texture));
	grl_texture_set_filter (texture, GRL_TEXTURE_FILTER_TRILINEAR);
	return texture;
}

static void
texture_update (GrlTexture   *texture,
                const guint8 *pixels)
{
	Texture2D *handle = grl_texture_get_handle (texture);

	/* with its smaller versions, or it flickers from afar */
	UpdateTexture (*handle, pixels);
	GenTextureMipmaps (handle);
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
	gfloat       up[4];
	gfloat       round[4];
	gfloat       q[4];
	gfloat       m[16];

	lrg_math3d_quat_from_axis_angle (axis_x, atan2f (d[1], sqrtf (d[0] * d[0] + d[2] * d[2])), up);
	lrg_math3d_quat_from_axis_angle (axis_y, atan2f (-d[0], -d[2]), round);
	lrg_math3d_quat_multiply (round, up, q);
	lrg_math3d_compose_quat (from, q, one, m);
	lrg_entity3d_set_local_matrix (camera, m);
}

static gboolean
yard_open (Yard        *yard,
           const gchar *data,
           gboolean     hidden)
{
	g_autofree gchar    *path = g_build_filename (data, "condition", "yard.rlevel", NULL);
	g_autoptr(GError)    error = NULL;
	g_autoptr(LrgLevel)  level = NULL;

	SetTraceLogLevel (LOG_WARNING);
	if (hidden)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	yard->window = grl_window_new (WIDTH, HEIGHT, "condition");
	if (!IsWindowReady ())
	{
		g_printerr ("condition: no window\n");
		return FALSE;
	}
	yard->renderer = lrg_world3d_renderer_new ();
	yard->target = grl_render_texture_new (WIDTH, HEIGHT);
	yard->world = lrg_world3d_new ();
	level = lrg_level_load_world3d (path, yard->world, &error);
	if (level == NULL)
	{
		g_printerr ("condition: %s\n", error->message);
		return FALSE;
	}
	yard->kinds = lrg_condition_kinds_new ();
	yard->water = (guint) lrg_condition_kinds_find_channel (yard->kinds, LRG_CONDITION_WATER);
	yard->random = 12345;
	return TRUE;
}

/* Something flat with the picture of its condition on it. */
static void
yard_hang (Yard       *yard,
           Cloth      *cloth,
           GrlModel  **model_out,
           GrlMesh    *mesh,
           gfloat      x,
           gfloat      top)
{
	g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new ();
	g_autoptr(LrgMaterial)              material = lrg_material_new ();
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
	g_autoptr(GrlModel)                 model = grl_model_new_from_mesh (mesh);
	const gfloat                        at[3] = { x, top, 0.0f };

	cloth->albedo = texture_new (PICTURE);
	cloth->orm = texture_new (PICTURE);
	lrg_material_set_texture (material, LRG_MATERIAL_SLOT_ALBEDO, cloth->albedo);
	lrg_material_set_texture (material, LRG_MATERIAL_SLOT_ORM, cloth->orm);
	lrg_material_set_roughness (material, 1.0f);
	lrg_material_set_double_sided (material, TRUE);
	lrg_material_set_alpha_cutoff (material, 0.5f);
	lrg_mesh_renderer_component_set_model (drawn, model);
	lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (material));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (drawn));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (yard->world, entity);
	if (model_out != NULL)
		*model_out = g_object_ref (model);
}

static void
yard_add_cloths (Yard *yard)
{
	static const Cloth what[N_CLOTH] = {
		{ .name = "cotton", .stuff = "cotton", .color = { 0.42f, 0.60f, 0.80f }, .thickness = 4e-4, .weight = 0.16 * 0.8, .x = -1.36f },
		{ .name = "wool", .stuff = "wool", .color = { 0.74f, 0.58f, 0.40f }, .thickness = 1.5e-3, .weight = 0.375 * 0.8, .x = -0.40f },
		{ .name = "waxed cotton", .stuff = "waxed-cotton", .color = { 0.44f, 0.47f, 0.30f }, .thickness = 6e-4, .weight = 0.33 * 0.8, .x = 0.56f }
	};
	LrgConditionWeather weather;
	guint               i;
	guint               k;

	yard->surface = lrg_condition_surface_new_grid (64, 80, CLOTH_W, CLOTH_H);
	yard->store = lrg_condition_store_new (yard->kinds, 0.0);
	/* a mild day with some wind */
	lrg_condition_weather_init (&weather);
	weather.temperature = 294.0;
	weather.humidity = 0.55;
	weather.wind = 0.6;
	lrg_condition_store_set_weather (yard->store, 0, &weather);
	for (i = 0; i < N_CLOTH; i++)
	{
		Cloth            *cloth = &yard->cloths[i];
		LrgConditionThing thing;

		*cloth = what[i];
		(void) lrg_condition_traits_init (&cloth->traits, NULL, (gpointer) cloth->stuff, cloth->thickness);
		memset (&thing, 0, sizeof thing);
		thing.surface = yard->surface;
		thing.traits = cloth->traits;
		thing.position[0] = cloth->x + 0.4f;
		thing.position[1] = 1.4f;
		lrg_condition_store_add (yard->store, i, &thing);
		cloth->finest = lrg_condition_new_on (yard->kinds, yard->surface, 0.0);
		cloth->noise = g_new (gfloat, PICTURE * PICTURE);
		for (k = 0; k < PICTURE * PICTURE; k++)
		{
			const guint  x = k % PICTURE;
			const guint  y = k / PICTURE;
			const gfloat weave = i == 1 ? 0.10f * sinf ((gfloat) x * 0.785f) * sinf ((gfloat) y * 0.785f) : 0.04f * (((x ^ y) & 1) != 0 ? 1.0f : -1.0f);

			cloth->noise[k] = 1.0f + weave + (gfloat) (random_unit (yard) - 0.5) * 0.07f;
		}
		cloth->cloth = lrg_cloth_new_grid (25, 31, (gfloat) CLOTH_W, (gfloat) CLOTH_H);
		g_object_set (cloth->cloth, "bend-mode", LRG_CLOTH_BEND_DISTANCE, NULL);
		for (k = 0; k < 25; k += 4)
			(void) lrg_cloth_pin (cloth->cloth, lrg_cloth_get_grid_index (cloth->cloth, k, 0));
		cloth->mesh = lrg_cloth_create_mesh (cloth->cloth, NULL);
		yard_hang (yard, cloth, NULL, cloth->mesh, cloth->x, 1.9f);
	}

	for (i = 0; i < N_DROPS; i++)
	{
		g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE);
		g_autoptr(LrgMaterial)              material = lrg_material_new ();
		const gfloat                        hidden[3] = { 0.0f, -5.0f, 0.0f };
		const gfloat                        small = 0.006f + 0.004f * (gfloat) random_unit (yard);
		const gfloat                        size[3] = { small, small * 1.3f, small };

		lrg_material_set_base_color (material, 0.80f, 0.88f, 0.95f, 1.0f);
		lrg_material_set_roughness (material, 0.08f);
		lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (material));
		yard->drops[i].entity = lrg_entity3d_new ();
		lrg_entity3d_add_component (yard->drops[i].entity, LRG_COMPONENT (drawn));
		lrg_entity3d_set_scale (yard->drops[i].entity, size);
		lrg_entity3d_set_position (yard->drops[i].entity, hidden);
		lrg_world3d_add_entity (yard->world, yard->drops[i].entity);
	}
}

static void
yard_drop (Yard         *yard,
           const gfloat *position,
           const gfloat *velocity)
{
	Drop *drop = &yard->drops[yard->next_drop++ % N_DROPS];

	memcpy (drop->position, position, sizeof drop->position);
	memcpy (drop->velocity, velocity, sizeof drop->velocity);
	drop->falls = TRUE;
}

/* Lets the world go on by @step seconds, a frame of the film. */
static void
yard_step (Yard         *yard,
           gdouble       step,
           const gfloat *eye)
{
	guint i;
	guint k;

	yard->time += step;
	lrg_condition_store_update (yard->store, yard->time, eye, 3);
	for (i = 0; i < N_CLOTH; i++)
	{
		Cloth            *cloth = &yard->cloths[i];
		LrgConditionFlows flows;

		lrg_condition_advance (cloth->finest, &cloth->traits, lrg_condition_store_get_history (yard->store, 0), 0.0, yard->time, &flows);
		cloth->dripped += flows.dripped;
		cloth->dried += flows.dried;
		cloth->owed = step < 0.1 ? cloth->owed + flows.dripped : 0.0;
		/* drops of 0.1 g: four of them are drawn as one */
		while (cloth->owed > 0.0004)
		{
			guint         column = 0;
			guint         tries;
			gfloat        at[3];
			gfloat        spot[3];
			const gfloat  still[3] = { 0.0f, -0.1f, 0.0f };

			cloth->owed -= 0.0004;
			for (tries = 0; tries < 30; tries++)
			{
				column = (guint) (random_unit (yard) * 64.0);
				spot[0] = (gfloat) ((column + 0.5) / 64.0 * CLOTH_W);
				spot[1] = (gfloat) -CLOTH_H;
				spot[2] = 0.0f;
				if (lrg_condition_get_at (cloth->finest, yard->water, lrg_condition_surface_find_cell (yard->surface, spot)) > 0.9 * cloth->traits.capacity)
					break;
			}
			(void) lrg_cloth_get_position (cloth->cloth, lrg_cloth_get_grid_index (cloth->cloth, column * 25 / 64, 30), at);
			at[0] += cloth->x;
			at[1] += 1.9f;
			yard_drop (yard, at, still);
		}
	}
	for (i = 0; i < N_DROPS; i++)
	{
		Drop *drop = &yard->drops[i];

		if (!drop->falls)
			continue;
		drop->velocity[1] -= 9.81f / 60.0f;
		for (k = 0; k < 3; k++)
			drop->position[k] += drop->velocity[k] / 60.0f;
		if (drop->position[1] < 0.02f || drop->position[2] < 0.01f * (drop->velocity[2] < -0.5f ? 1.0f : -100.0f))
		{
			drop->falls = FALSE;
			drop->position[1] = -5.0f;
		}
		lrg_entity3d_set_position (drop->entity, drop->position);
	}
}

/* What is heavy with water moves less. */
static void
yard_blow (Yard  *yard,
           guint  frame)
{
	guint i;

	for (i = 0; i < N_CLOTH; i++)
	{
		Cloth       *cloth = &yard->cloths[i];
		const gfloat load = (gfloat) lrg_condition_get_added_mass (cloth->finest, 0.0);
		const gfloat slack = (gfloat) cloth->weight / ((gfloat) cloth->weight + load);
		const gfloat t = (gfloat) frame / 60.0f;
		gfloat       wind[3];

		wind[0] = 0.4f * slack * sinf (1.3f * t + (gfloat) i);
		wind[1] = 0.0f;
		wind[2] = slack * (0.8f + 0.7f * sinf (0.9f * t + 1.7f * (gfloat) i) + 0.4f * sinf (2.3f * t));
		lrg_cloth_set_wind (cloth->cloth, wind);
		lrg_cloth_step (cloth->cloth, 1.0f / 60.0f);
		(void) lrg_cloth_update_mesh (cloth->cloth, cloth->mesh);
	}
}

static void
yard_throw (Yard *yard)
{
	guint i;
	guint k;

	for (i = 0; i < N_CLOTH; i++)
	{
		Cloth *cloth = &yard->cloths[i];

		for (k = 0; k < 12; k++)
		{
			const gdouble far_off = k == 0 ? 0.0 : 0.05 + 0.14 * random_unit (yard);
			const gdouble way = 2.0 * G_PI * random_unit (yard);
			const gfloat  at[3] = { (gfloat) (0.40 + far_off * cos (way)), (gfloat) (-0.36 + far_off * sin (way)), 0.0f };
			const gdouble radius = k == 0 ? 0.12 : 0.02 + 0.04 * random_unit (yard);
			const gdouble amount = GLASS * (1.0 - cloth->traits.refusal) * (k == 0 ? 0.70 : 0.30 / 11.0);

			(void) lrg_condition_store_happen (yard->store, i, yard->water, at, radius, amount);
			(void) lrg_condition_add (cloth->finest, yard->water, at, radius, amount);
		}
		/* what the wax refuses falls at once */
		cloth->dripped += GLASS * cloth->traits.refusal;
	}
}

/* The picture of a cloth: water makes it darker and shinier. */
static void
cloth_paint (Yard  *yard,
             guint  which)
{
	Cloth              *cloth = &yard->cloths[which];
	const LrgCondition *seen = yard->finest ? cloth->finest : lrg_condition_store_look (yard->store, which);
	g_autofree guint8  *wet = g_malloc (PICTURE * PICTURE);
	g_autofree guint8  *color = g_malloc (4 * PICTURE * PICTURE);
	g_autofree guint8  *orm = g_malloc (4 * PICTURE * PICTURE);
	guint               i;
	guint               k;

	lrg_condition_fill_texture (seen, (gint) yard->water, 1.2 * cloth->traits.capacity,
	                            yard->finest ? 1.0 : lrg_condition_store_get_fade (yard->store, which), PICTURE, PICTURE, wet);
	for (i = 0; i < PICTURE * PICTURE; i++)
	{
		const gfloat share = 1.0f - expf (-(gfloat) wet[i] / 255.0f * 1.2f * 5.0f);
		const gfloat shade = cloth->noise[i] * (1.0f - 0.55f * share);

		for (k = 0; k < 3; k++)
			color[4 * i + k] = (guint8) CLAMP (cloth->color[k] * shade * 255.0f, 0.0f, 255.0f);
		color[4 * i + 3] = 255;
		orm[4 * i] = 255;
		orm[4 * i + 1] = (guint8) ((0.95f - 0.45f * share) * 255.0f);
		orm[4 * i + 2] = 0;
		orm[4 * i + 3] = 255;
	}
	texture_update (cloth->albedo, color);
	texture_update (cloth->orm, orm);
}

static Image
yard_shoot (Yard *yard)
{
	Image shot;

	lrg_world3d_step (yard->world, 1.0f / 60.0f);
	lrg_world3d_renderer_render (yard->renderer, yard->world, NULL, yard->target, WIDTH, HEIGHT);
	rlDrawRenderBatchActive ();
	memset (&shot, 0, sizeof shot);
	shot.width = WIDTH;
	shot.height = HEIGHT;
	shot.mipmaps = 1;
	shot.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	return shot;
}

static void
yard_read (Yard  *yard,
           Image *shot)
{
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (yard->target);
	shot->data = rlReadScreenPixels (WIDTH, HEIGHT);
	grl_render_texture_end (yard->target);
}

static void
say_line (const gchar *text,
          gint         x,
          gint         y,
          gint         size)
{
	DrawText (text, x + 1, y + 1, size, (Color) { 0, 0, 0, 170 });
	DrawText (text, x, y, size, (Color) { 245, 245, 240, 255 });
}

static void
cloth_caption (Yard    *yard,
               gdouble  distance)
{
	g_autofree gchar *head = NULL;
	const guint       minutes = (guint) (yard->time / 60.0);
	guint             i;

	grl_render_texture_begin (yard->target);
	DrawRectangle (0, HEIGHT - 128, WIDTH, 128, (Color) { 0, 0, 0, 110 });
	head = g_strdup_printf ("%02u:%02u:%02u    from %.0f m", minutes / 60, minutes % 60, (guint) fmod (yard->time, 60.0), distance);
	say_line (head, 20, 14, 26);
	for (i = 0; i < N_CLOTH; i++)
	{
		const Cloth        *cloth = &yard->cloths[i];
		const LrgCondition *seen = lrg_condition_store_look (yard->store, i);
		const gint          x = 30 + (gint) i * 425;
		g_autofree gchar   *a = g_strdup_printf ("%.0f g in it", lrg_condition_get (seen, yard->water) * lrg_condition_get_area (seen) * 1e3);
		g_autofree gchar   *b = g_strdup_printf ("%.0f g fell off, %.0f g dried", cloth->dripped * 1e3, cloth->dried * 1e3);
		g_autofree gchar   *c = g_strdup_printf ("kept in %u spots, %.1f kB", lrg_condition_get_detail (seen), lrg_condition_get_memory (seen) / 1e3);

		say_line (cloth->name, x, HEIGHT - 120, 26);
		say_line (a, x + 190, HEIGHT - 118, 22);
		say_line (b, x, HEIGHT - 84, 20);
		say_line (c, x, HEIGHT - 52, 20);
	}
	grl_render_texture_end (yard->target);
}

/* ==========================================================================
 * Cloth
 * ========================================================================== */

/* The film: from near as fast as the world, away and back in twelve seconds while
 * it goes twenty times as fast, and near again, ever faster, until they are dry. */
#define FRAMES_CLOTH (42 * 60)
#define LEAVES       (17.0)
#define IS_BACK      (LEAVES + 13.0)

/* Seconds of the world in a frame of the film. */
static gdouble
pace_cloth (gdouble t)
{
	if (t < LEAVES)
		return 1.0 / 60.0;
	if (t < IS_BACK)
		return 20.0 / 60.0;
	return MIN (20.0 * pow (10.0, (t - IS_BACK) / 2.0), 2200.0) / 60.0;
}

static gdouble
distance_cloth (gdouble t)
{
	gdouble u;

	if (t < LEAVES + 1.0 || t > IS_BACK)
		return 2.6;
	/* away, to 120 m, and back: even to the eye */
	u = 0.5 - 0.5 * cos (2.0 * G_PI * (t - LEAVES - 1.0) / 12.0);
	return 2.6 * pow (120.0 / 2.6, u);
}

/* The largest and the mean difference between two pictures. */
static void
compare_images (const Image *a,
                const Image *b,
                guint       *most,
                gdouble     *mean)
{
	const guint8 *x = a->data;
	const guint8 *y = b->data;
	gdouble       sum = 0.0;
	guint         i;

	*most = 0;
	for (i = 0; i < 4 * WIDTH * HEIGHT; i++)
	{
		const guint d = (guint) ABS ((gint) x[i] - (gint) y[i]);

		*most = MAX (*most, d);
		sum += d;
	}
	*mean = sum / (4.0 * WIDTH * HEIGHT);
}

static int
run_cloth (Yard        *yard,
           FILE        *pipe,
           const gchar *picture,
           gdouble      moment,
           gboolean     hidden,
           gboolean     compare)
{
	guint frame;
	guint worst = 0;

	yard_add_cloths (yard);
	for (frame = 0; frame < FRAMES_CLOTH; frame++)
	{
		const gdouble t = frame / 60.0;
		const gdouble distance = distance_cloth (t);
		const gfloat  eye[3] = { 0.0f, 1.40f + 0.02f * (gfloat) (distance - 2.6), (gfloat) distance };
		const gfloat  to[3] = { 0.0f, 1.22f, 0.0f };
		Image         shot;
		guint         i;

		if (!hidden && WindowShouldClose ())
			break;
		/* the water is on its way for a third of a second */
		if (frame >= 100 && frame < 112)
			for (i = 0; i < N_CLOTH * 3; i++)
			{
				const gfloat from[3] = { yard->cloths[i % N_CLOTH].x + 0.4f + (gfloat) (random_unit (yard) - 0.5) * 0.1f, 1.2f, 1.6f };
				const gfloat way[3] = { (gfloat) (random_unit (yard) - 0.5) * 0.8f, 2.4f + (gfloat) random_unit (yard) * 0.7f, -5.0f };

				yard_drop (yard, from, way);
			}
		if (frame == 121)
			yard_throw (yard);
		yard_step (yard, pace_cloth (t), eye);
		yard_blow (yard, frame);
		if (picture != NULL && t < moment)
			continue;
		look_from (yard->world, eye, to);
		BeginDrawing ();
		for (i = 0; i < N_CLOTH; i++)
			cloth_paint (yard, i);
		shot = yard_shoot (yard);
		if (compare && t > LEAVES && t < IS_BACK + 1.0 && frame % 4 == 0)
		{
			/* the same frame, drawn from spots nobody ever made coarser */
			Image   other;
			guint   most;
			gdouble mean;

			yard_read (yard, &shot);
			yard->finest = TRUE;
			for (i = 0; i < N_CLOTH; i++)
				cloth_paint (yard, i);
			other = yard_shoot (yard);
			yard_read (yard, &other);
			yard->finest = FALSE;
			compare_images (&shot, &other, &most, &mean);
			if (picture != NULL && t >= moment)
			{
				g_autofree gchar *beside = g_strconcat (picture, "-finest.png", NULL);

				(void) ExportImage (shot, picture);
				(void) ExportImage (other, beside);
				frame = FRAMES_CLOTH;
			}
			g_print ("%5.2f s  %6.1f m  %4u spots  fade %.2f  most %3u  mean %.4f of 255\n", t, distance,
			         lrg_condition_get_detail (lrg_condition_store_look (yard->store, 0)), lrg_condition_store_get_fade (yard->store, 0), most, mean);
			worst = MAX (worst, most);
			UnloadImage (other);
			UnloadImage (shot);
			EndDrawing ();
			continue;
		}
		cloth_caption (yard, distance);
		if (hidden)
		{
			yard_read (yard, &shot);
			if (pipe != NULL && fwrite (shot.data, 4, WIDTH * HEIGHT, pipe) != WIDTH * HEIGHT)
				frame = FRAMES_CLOTH;
			if (picture != NULL)
			{
				if (!ExportImage (shot, picture))
					g_printerr ("condition: %s cannot be written\n", picture);
				frame = FRAMES_CLOTH;
			}
			UnloadImage (shot);
		}
		else
		{
			const Texture2D *seen = grl_texture_get_handle (grl_render_texture_get_texture (yard->target));

			DrawTextureRec (*seen, (Rectangle) { 0, 0, WIDTH, -HEIGHT }, (Vector2) { 0, 0 }, WHITE);
		}
		EndDrawing ();
	}
	if (compare)
		g_print ("worst: %u of 255\n", worst);
	return 0;
}

/* ==========================================================================
 * Rust
 * ========================================================================== */

#define FRAMES_RUST (14 * 60)
#define YEAR        (365.25 * 86400.0)

static int
run_rust (Yard        *yard,
          FILE        *pipe,
          const gchar *picture,
          gdouble      moment,
          gboolean     hidden)
{
	g_autoptr(LrgConditionSurface) shape = lrg_condition_surface_new_grid (192, 128, 1.8, 1.2);
	g_autoptr(LrgConditionHistory) history = lrg_condition_history_new (0.0);
	g_autoptr(LrgCondition)        plate = lrg_condition_new_on (yard->kinds, shape, 0.0);
	g_autoptr(LrgCloth)            flat = lrg_cloth_new_grid (3, 3, 1.8f, 1.2f);
	g_autoptr(GrlMesh)             mesh = lrg_cloth_create_mesh (flat, NULL);
	g_autofree guint8             *paint = g_malloc (PICTURE * PICTURE);
	g_autofree guint8             *rust = g_malloc (PICTURE * PICTURE);
	g_autofree guint8             *color = g_malloc (4 * PICTURE * PICTURE);
	g_autofree guint8             *orm = g_malloc (4 * PICTURE * PICTURE);
	g_autofree gfloat             *noise = g_new (gfloat, PICTURE * PICTURE);
	const guint                    layer = (guint) lrg_condition_kinds_find_layer (yard->kinds, "paint");
	const guint                    channel = (guint) lrg_condition_kinds_find_channel (yard->kinds, LRG_CONDITION_RUST);
	Cloth                          sheet;
	LrgConditionTraits             steel;
	LrgConditionWeather            weather;
	const gfloat                   eye[3] = { 0.0f, 1.35f, 2.1f };
	const gfloat                   to[3] = { 0.0f, 1.28f, 0.0f };
	guint                          frame;
	guint                          i;
	guint                          k;

	memset (&sheet, 0, sizeof sheet);
	yard_hang (yard, &sheet, NULL, mesh, -0.9f, 1.9f);
	(void) lrg_condition_traits_init (&steel, NULL, (gpointer) "steel", 3e-4);
	for (i = 0; i < PICTURE * PICTURE; i++)
		noise[i] = 1.0f + 0.25f * (gfloat) (random_unit (yard) - 0.5);
	/* paint, a little uneven, and what somebody did to it */
	lrg_condition_add_layer (plate, layer, NULL, 0.0, 0.055 * 2.16, 0.0);
	for (i = 0; i < 5; i++)
	{
		/* rubbed places: many light touches around one point */
		const gdouble x = 0.2 + 1.4 * random_unit (yard);
		const gdouble y = 0.2 + 0.8 * random_unit (yard);

		for (k = 0; k < 160; k++)
		{
			const gdouble far_off = 0.20 * random_unit (yard) * random_unit (yard);
			const gdouble way = 2.0 * G_PI * random_unit (yard);
			const gfloat  at[3] = { (gfloat) (x + 1.5 * far_off * cos (way)), (gfloat) (-y + far_off * sin (way)), 0.0f };

			(void) lrg_condition_wipe (plate, at, 0.010 + 0.015 * random_unit (yard), 0.012 * random_unit (yard));
		}
	}
	for (k = 0; k < 4; k++)
		for (i = 0; i <= 160; i++)
		{
			const gfloat u = (gfloat) i / 160.0f;
			const gfloat at[3] = { 0.22f + 0.38f * (gfloat) k + 0.30f * u, -0.18f - 0.09f * (gfloat) k - 0.60f * u + 0.04f * sinf (6.0f * u + (gfloat) k), 0.0f };

			(void) lrg_condition_wipe (plate, at, 0.007 + 0.004 * random_unit (yard), 1.0);
		}
	/* the edges, where paint never holds */
	for (i = 0; i < 700; i++)
	{
		const gdouble u = random_unit (yard);
		const gfloat  at[3] = { (gfloat) (i % 2 == 0 ? 1.8 * u : i % 4 == 1 ? 0.0 : 1.8), (gfloat) (i % 2 == 0 ? -1.2 : -1.2 * u), 0.0f };

		(void) lrg_condition_wipe (plate, at, 0.008 + 0.020 * random_unit (yard), 0.030 * random_unit (yard));
	}
	/* the weather by months: damp winters */
	lrg_condition_weather_init (&weather);
	for (i = 0; i < 12 * 61; i++)
	{
		weather.temperature = 283.0 - 8.0 * cos (i / 6.0 * G_PI);
		weather.humidity = i % 12 < 3 || i % 12 > 8 ? 0.88 : 0.65;
		lrg_condition_history_set (history, i * YEAR / 12.0, &weather);
	}

	for (frame = 0; frame < FRAMES_RUST; frame++)
	{
		const gdouble t = frame / 60.0;
		const gdouble years = CLAMP ((t - 1.5) * 6.0, 0.0, 60.0);
		g_autofree gchar *head = NULL;
		gdouble       least = 1.0;
		Image         shot;

		if (!hidden && WindowShouldClose ())
			break;
		if (picture != NULL && t < moment)
			continue;
		lrg_condition_advance (plate, &steel, history, 0.0, years * YEAR, NULL);
		lrg_condition_fill_texture (plate, -1, 0.055, 1.0, PICTURE, PICTURE, paint);
		lrg_condition_fill_texture (plate, (gint) channel, 3e-4, 1.0, PICTURE, PICTURE, rust);
		for (i = 0; i < PICTURE * PICTURE; i++)
		{
			static const gfloat coat[3] = { 0.22f, 0.42f, 0.36f };
			static const gfloat bare[3] = { 0.60f, 0.61f, 0.62f };
			static const gfloat young[3] = { 0.62f, 0.32f, 0.12f };
			static const gfloat old[3] = { 0.30f, 0.15f, 0.08f };
			const gfloat        covered = CLAMP (((gfloat) paint[i] / 255.0f - 0.25f) / 0.45f, 0.0f, 1.0f);
			const gfloat        gone = (gfloat) rust[i] / 255.0f;
			const gfloat        rusty = 1.0f - expf (-gone * 45.0f);
			const gfloat        deep = CLAMP (gone * 1.6f, 0.0f, 1.0f);
			const gfloat        shows = CLAMP (rusty * (1.25f - covered) + 0.5f * covered * rusty, 0.0f, 1.0f);

			for (k = 0; k < 3; k++)
			{
				const gfloat below = bare[k] * (1.0f - covered) + coat[k] * covered;
				const gfloat brown = (young[k] * (1.0f - deep) + old[k] * deep) * noise[i];

				color[4 * i + k] = (guint8) CLAMP ((below * (1.0f - shows) + brown * shows) * 255.0f, 0.0f, 255.0f);
			}
			color[4 * i + 3] = gone >= 0.985f ? 0 : 255;
			orm[4 * i] = 255;
			orm[4 * i + 1] = (guint8) ((0.35f + 0.6f * shows) * 255.0f);
			orm[4 * i + 2] = (guint8) ((1.0f - covered) * (1.0f - shows) * 220.0f);
			orm[4 * i + 3] = 255;
		}
		texture_update (sheet.albedo, color);
		texture_update (sheet.orm, orm);
		for (i = 0; i < lrg_condition_surface_get_n_cells (shape); i++)
			least = MIN (least, lrg_condition_get_thickness (plate, 3e-4, (gint) i));
		look_from (yard->world, eye, to);
		BeginDrawing ();
		shot = yard_shoot (yard);
		grl_render_texture_begin (yard->target);
		DrawRectangle (0, HEIGHT - 70, WIDTH, 70, (Color) { 0, 0, 0, 110 });
		head = g_strdup_printf ("%2.0f years outdoors: 0.30 mm of steel are %.2f mm on average, %.2f mm at the thinnest", years,
		                        lrg_condition_get_thickness (plate, 3e-4, -1) * 1e3, least * 1e3);
		say_line (head, 30, HEIGHT - 48, 26);
		grl_render_texture_end (yard->target);
		if (hidden)
		{
			yard_read (yard, &shot);
			if (pipe != NULL && fwrite (shot.data, 4, WIDTH * HEIGHT, pipe) != WIDTH * HEIGHT)
				frame = FRAMES_RUST;
			if (picture != NULL)
			{
				if (!ExportImage (shot, picture))
					g_printerr ("condition: %s cannot be written\n", picture);
				frame = FRAMES_RUST;
			}
			UnloadImage (shot);
		}
		else
		{
			const Texture2D *seen = grl_texture_get_handle (grl_render_texture_get_texture (yard->target));

			DrawTextureRec (*seen, (Rectangle) { 0, 0, WIDTH, -HEIGHT }, (Vector2) { 0, 0 }, WHITE);
		}
		EndDrawing ();
	}
	g_clear_object (&sheet.albedo);
	g_clear_object (&sheet.orm);
	return 0;
}

/* ==========================================================================
 * The graphics card
 * ========================================================================== */

/* What it costs to bring the spots of a hundred things to the card, one byte each. */
static int
bench (Yard *yard)
{
	static const guint sides[] = { 32, 64, 128 };
	guint              k;

	g_print ("%s\n", rlGetVersion () == RL_OPENGL_33 ? "OpenGL 3.3" : "OpenGL");
	for (k = 0; k < G_N_ELEMENTS (sides); k++)
	{
		const guint        n = sides[k];
		g_autofree guint8 *pixels = g_malloc0 (n * n);
		Image              image;
		Texture2D          textures[100];
		gint64             t0;
		gdouble            sent;
		gdouble            done;
		guint              round;
		guint              i;

		memset (&image, 0, sizeof image);
		image.data = pixels;
		image.width = image.height = (int) n;
		image.mipmaps = 1;
		image.format = PIXELFORMAT_UNCOMPRESSED_GRAYSCALE;
		for (i = 0; i < 100; i++)
			textures[i] = LoadTextureFromImage (image);
		BeginDrawing ();
		for (i = 0; i < 100; i++)
			DrawTexture (textures[i], (int) i, 0, WHITE);
		EndDrawing ();
		free (rlReadScreenPixels (4, 4));
		t0 = g_get_monotonic_time ();
		for (round = 0; round < 50; round++)
			for (i = 0; i < 100; i++)
				UpdateTexture (textures[i], pixels);
		sent = (gdouble) (g_get_monotonic_time () - t0) / 5000.0;
		/* reading a pixel waits until the card is done */
		BeginDrawing ();
		for (i = 0; i < 100; i++)
			DrawTexture (textures[i], (int) i, 0, WHITE);
		EndDrawing ();
		free (rlReadScreenPixels (4, 4));
		done = (gdouble) (g_get_monotonic_time () - t0) / 5000.0;
		g_print ("%3u x %3u spots: %u bytes of video memory, %.1f us to send, %.1f us until the card has it\n", n, n, n * n, sent, done);
		for (i = 0; i < 100; i++)
			UnloadTexture (textures[i]);
	}
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	static gchar      *film = NULL;
	static gchar      *data = NULL;
	static gboolean    rust = FALSE;
	static gboolean    costs = FALSE;
	static gboolean    compare = FALSE;
	static gdouble     moment = -1.0;
	static gchar     **rest = NULL;
	const GOptionEntry entries[] = {
		{ "rust", 'r', 0, G_OPTION_ARG_NONE, &rust, "A painted sheet of steel through sixty years", NULL },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film to FILE (needs ffmpeg)", "FILE" },
		{ "picture", 'p', 0, G_OPTION_ARG_DOUBLE, &moment, "Write the picture after SECONDS to the file named last", "SECONDS" },
		{ "compare", 'c', 0, G_OPTION_ARG_NONE, &compare, "Say how much the coarser detail differs from the finest", NULL },
		{ "bench", 'b', 0, G_OPTION_ARG_NONE, &costs, "Say what the pictures cost on the graphics card", NULL },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Where the levels are (data)", "DIR" },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &rest, NULL, "[PICTURE]" },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new ("- what things have been through");
	g_autoptr(GError)         error = NULL;
	const gchar              *picture = NULL;
	gboolean                  hidden;
	FILE                     *pipe = NULL;
	Yard                      yard;
	guint                     i;
	int                       status;

	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("condition: %s\n", error->message);
		return 2;
	}
	hidden = moment >= 0.0;
	if (hidden)
	{
		if (rest == NULL || rest[0] == NULL)
		{
			g_printerr ("condition: --picture needs a file\n");
			return 2;
		}
		picture = rest[0];
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("condition: %s\n", error->message);
		return 1;
	}
	memset (&yard, 0, sizeof yard);
	if (!yard_open (&yard, data != NULL ? data : "data", hidden || film != NULL || compare || costs))
		return 1;
	if (film != NULL)
	{
		g_autofree gchar *quoted = g_shell_quote (film);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - "
		                                             "-c:v libx264 -crf 19 -pix_fmt yuv420p %s", WIDTH, HEIGHT, quoted);

		pipe = popen (command, "w");
	}
	if (costs)
		status = bench (&yard);
	else if (rust)
		status = run_rust (&yard, pipe, picture, moment, hidden || film != NULL);
	else
		status = run_cloth (&yard, pipe, picture, moment, hidden || film != NULL || compare, compare);
	if (pipe != NULL)
		pclose (pipe);

	for (i = 0; i < N_CLOTH; i++)
	{
		Cloth *cloth = &yard.cloths[i];

		g_clear_object (&cloth->cloth);
		g_clear_object (&cloth->mesh);
		g_clear_object (&cloth->albedo);
		g_clear_object (&cloth->orm);
		g_clear_pointer (&cloth->finest, lrg_condition_free);
		g_free (cloth->noise);
	}
	for (i = 0; i < N_DROPS; i++)
		g_clear_object (&yard.drops[i].entity);
	g_clear_object (&yard.store);
	g_clear_object (&yard.surface);
	g_clear_object (&yard.kinds);
	g_clear_object (&yard.world);
	lrg_world3d_renderer_release (yard.renderer);
	g_clear_object (&yard.renderer);
	g_clear_object (&yard.target);
	g_clear_object (&yard.window);
	return status;
}
