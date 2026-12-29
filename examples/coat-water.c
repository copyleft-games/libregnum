/* coat-water.c - the same water on feathers, fur, wool and hair
 *
 * Copyright 2026 Ben Doty
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Build: make -C examples run-coat-water
 *
 *   coat-water [--film FILE] [--picture FILE SECOND] [--from S] [--to S]
 *   coat-water --numbers      the same without a picture: what it says in numbers
 *
 * Five coats on pads of a tenth of a square metre get 300 g of water each, from a jet
 * of 1.8 m/s.  What they weigh is weighed before and after.  Then the duck's feathers are
 * washed with soap and get the same water, and the dog's coat is shaken as fast as a dog
 * of 30 kg shakes itself.  All numbers in the picture are of this run.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define WIDTH   (1280)
#define HEIGHT  (720)
#define STEP    (1.0 / 60.0)
#define PADS    (5)
#define APART   (0.50f)
#define POURED  (0.300)     /* kg */
#define JET     (1.8)       /* m/s */
#define POURS   (2.0)       /* s */
#define ACROSS  (0.055f)    /* m, radius of the jet */

typedef struct
{
	const gchar  *title;
	const gchar  *material;
	LrgGroomKind  kind;
	guint         count;
	gfloat        length;
	gfloat        width;
	gfloat        shows;       /* m of the coat over the skin, for what lies on it */
	gfloat        root[3];
	gfloat        tip[3];
} Kind;

static const Kind kinds[PADS] = {
	{ "Mallard, feathers of the wing", "duck-feathers", LRG_GROOM_KIND_FEATHERS, 0, 0.075f, 0.0f, 0.004f, { 0.16f, 0.13f, 0.10f }, { 0.36f, 0.31f, 0.25f } },
	{ "Sea otter", "otter-fur", LRG_GROOM_KIND_FUR, 70000, 0.014f, 0.00022f, 0.004f, { 0.055f, 0.032f, 0.020f }, { 0.16f, 0.095f, 0.055f } },
	{ "Dog with undercoat", "dog-coat", LRG_GROOM_KIND_FUR, 45000, 0.034f, 0.00030f, 0.005f, { 0.38f, 0.21f, 0.085f }, { 0.68f, 0.44f, 0.20f } },
	{ "Sheep, wool with its grease", "sheep-fleece", LRG_GROOM_KIND_FUR, 60000, 0.050f, 0.00030f, 0.022f, { 0.60f, 0.52f, 0.40f }, { 0.80f, 0.74f, 0.62f } },
	{ "Human hair, healthy", "human-hair", LRG_GROOM_KIND_HAIR, 40000, 0.22f, 0.00025f, 0.010f, { 0.085f, 0.040f, 0.018f }, { 0.21f, 0.105f, 0.045f } }
};

typedef struct
{
	const Kind        *kind;
	LrgEntity3D       *entity;
	LrgGroomComponent *fur;
	LrgCoatWater      *water;
	LrgSurfaceDrops   *drops;
	gfloat             at[3];
	gdouble            coat;        /* kg of dry coat */
	gdouble            came;        /* kg of water poured */
	gdouble            after;       /* kg in it a minute later, or below 0 */
	gfloat             turn;        /* radians round x */
} Pad;

typedef struct
{
	GrlWindow          *window;
	LrgWorld3DRenderer *renderer;
	GrlRenderTexture   *target;
	LrgWorld3D         *world;
	FILE               *pipe;
	const gchar        *data;
	const gchar        *film;
	const gchar        *picture;
	gdouble             moment;
	gdouble             from;
	gdouble             to;
	gboolean            numbers;
	guint               frame;
	gboolean            on;
	Pad                 pads[PADS];
	GRand              *rand;
	gchar              *lines[4];    /* what stands in the picture now */
	gchar              *labels[PADS];
	gdouble             slow;
} Stage;

/* ==========================================================================
 * Pads
 * ========================================================================== */

/* a low dome of 36 cm, @over larger all round */
static LrgMeshData *
new_dome (gfloat over)
{
	enum { RINGS = 22, SEGMENTS = 56 };
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        r, s;

	lrg_mesh_data_add_vertex (mesh, 0.0f, 0.085f + over, 0.0f);
	for (r = 1; r <= RINGS; r++)
		for (s = 0; s < SEGMENTS; s++)
		{
			const gfloat a = 0.5f * (gfloat) G_PI * (gfloat) r / RINGS, b = 2.0f * (gfloat) G_PI * (gfloat) s / SEGMENTS;

			lrg_mesh_data_add_vertex (mesh, (0.18f + over) * sinf (a) * sinf (b), (0.085f + over) * cosf (a), (0.18f + over) * sinf (a) * cosf (b));
		}
	for (s = 0; s < SEGMENTS; s++)
		lrg_mesh_data_add_triangle (mesh, 0, 1 + s, 1 + (s + 1) % SEGMENTS);
	for (r = 1; r < RINGS; r++)
		for (s = 0; s < SEGMENTS; s++)
		{
			const guint a = 1 + (r - 1) * SEGMENTS + s, b = 1 + (r - 1) * SEGMENTS + (s + 1) % SEGMENTS;

			lrg_mesh_data_add_triangle (mesh, a, a + SEGMENTS, b + SEGMENTS);
			lrg_mesh_data_add_triangle (mesh, a, b + SEGMENTS, b);
		}
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

static LrgGroomCoat *
grow (const Kind  *kind,
      LrgMeshData *dome)
{
	g_autoptr(LrgGroom)      groom = lrg_groom_new (kind->material);
	g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new ("coat", kind->kind);
	g_autoptr(GError)        error = NULL;
	LrgGroomCoat            *coat;

	lrg_groom_layer_set_vector (layer, "root-color", kind->root[0], kind->root[1], kind->root[2]);
	lrg_groom_layer_set_vector (layer, "tip-color", kind->tip[0], kind->tip[1], kind->tip[2]);
	lrg_groom_layer_set_vector (layer, "comb-direction", 1.0f, -0.15f, 0.55f);
	g_object_set (layer, "skin-offset", 0.0008f, "root-depth", 0.001f, NULL);
	if (kind->kind == LRG_GROOM_KIND_FEATHERS)
	{
		LrgFeather *feather = lrg_groom_layer_get_feather (layer);

		g_object_set (feather, "barbs", 60, "width", 0.30f, "downy", 0.12f, "looseness", 0.25f, "splits", 0.1f, "tip-taper", 0.35f, NULL);
		lrg_feather_set_vector (feather, "base-color", 0.30f, 0.26f, 0.21f);
		lrg_feather_set_vector (feather, "middle-color", 0.15f, 0.115f, 0.08f);
		lrg_feather_set_vector (feather, "tip-color", 0.42f, 0.35f, 0.26f);
		lrg_feather_set_vector (feather, "shaft-color", 0.10f, 0.08f, 0.06f);
		g_object_set (layer, "length", kind->length, "overlap", 7.0f, "loft", 0.05f, "comb-random", 4.0f, "roll-random", 3.0f, "color-random", 0.25f, "roughness", 0.55f, NULL);
	}
	else
		g_object_set (layer, "count", kind->count, "length", kind->length, "width", kind->width, "clump-size", 0.012f, "clump", 0.25f, "roughness", 0.6f,
		              "frizz", 0.0008f, "collide", TRUE, "children", 24, NULL);
	if (g_str_equal (kind->material, "sheep-fleece"))
		g_object_set (layer, "lift", 75.0f, "comb", 0.25f, "segments", 14, "curl-radius", 0.0022f, "curl-turns", 5.0f, "curl-random", 0.3f, "clump", 0.55f,
		              "clump-size", 0.016f, "length-random", 0.15f, NULL);
	else if (kind->kind == LRG_GROOM_KIND_HAIR)
		g_object_set (layer, "lift", 40.0f, "comb", 0.8f, "segments", 16, "gravity", 1.0f, "clump-size", 0.02f, NULL);
	else if (g_str_equal (kind->material, "otter-fur"))
		g_object_set (layer, "lift", 35.0f, "comb", 0.8f, "clump", 0.1f, "segments", 6, NULL);
	else
		g_object_set (layer, "lift", 40.0f, "comb", 0.75f, "segments", 9, "length-random", 0.3f, NULL);
	lrg_groom_add_layer (groom, layer);
	coat = lrg_groom_grow (groom, dome, &error);
	if (coat == NULL)
		g_error ("%s", error->message);
	return coat;
}

/* the drops are the drawn water; what the coat takes is worked out by the coat */
static void
open_pad (Stage *stage,
          guint  i)
{
	Pad                           *pad = &stage->pads[i];
	const Kind                    *kind = &kinds[i];
	g_autoptr(LrgMeshData)         dome = new_dome (0.0f);
	g_autoptr(LrgMeshData)         outside = new_dome (kind->shows);
	g_autoptr(LrgGroomCoat)        coat = grow (kind, dome);
	g_autoptr(LrgConditionSurface) skin = NULL;
	LrgCoatTraits                  traits;
	gsize                          n, m;
	const gfloat                  *p = lrg_mesh_data_get_positions (dome, &n);
	const guint32                 *t = lrg_mesh_data_get_indices (dome, &m);

	pad->kind = kind;
	pad->at[0] = ((gfloat) i - 2.0f) * APART;
	pad->after = -1.0;
	if (!lrg_coat_traits_init (&traits, NULL, (gpointer) kind->material))
		g_error ("no material %s", kind->material);
	skin = lrg_condition_surface_new_mesh (p, n, NULL, t, m, 1024, NULL);
	pad->water = lrg_coat_water_new (skin, &traits);
	pad->coat = traits.mass * lrg_condition_surface_get_area (skin);
	pad->drops = lrg_surface_drops_new (outside, NULL, 0.006f, 6000, NULL);
	lrg_coat_water_set_drops (pad->water, pad->drops);
	if (stage->numbers)
		return;
	pad->entity = lrg_entity3d_new_with_name (kind->material);
	{
		g_autoptr(LrgMeshData)              tinted = lrg_mesh_data_copy (dome);
		g_autoptr(LrgMeshRendererComponent) body = NULL;
		g_autoptr(LrgSurfaceDropsComponent) shown = lrg_surface_drops_component_new (pad->drops);
		g_autoptr(LrgEntity3D)              wet = lrg_entity3d_new_with_name ("drops");

		lrg_groom_coat_tint_skin (coat, tinted);
		/* little light comes down to the skin */
		{
			gfloat *c = lrg_mesh_data_edit_colors (tinted);
			guint   v;

			for (v = 0; v < lrg_mesh_data_get_n_vertices (tinted) * 4; v++)
				if (v % 4 != 3)
					c[v] *= 0.3f;
		}
		body = lrg_mesh_renderer_component_new_mesh_data (tinted);
		lrg_entity3d_add_component (pad->entity, LRG_COMPONENT (body));
		pad->fur = lrg_groom_component_new (coat);
		g_object_set (pad->fur, "best-detail", LRG_GROOM_DETAIL_FULL, "card-distance", 50.0f, "simple-distance", 100.0f,
		              "shadow-detail", LRG_GROOM_DETAIL_CARD, NULL);
		lrg_groom_component_set_water (pad->fur, pad->water);
		lrg_entity3d_add_component (pad->entity, LRG_COMPONENT (pad->fur));
		lrg_entity3d_set_position (pad->entity, pad->at);
		lrg_world3d_add_entity (stage->world, pad->entity);
		g_object_set (shown, "sleeps", FALSE, NULL);
		lrg_entity3d_add_component (wet, LRG_COMPONENT (shown));
		lrg_world3d_add_entity (stage->world, wet);
	}
}

/* where the pad is now, for its water and its drops */
static void
hold (Pad *pad)
{
	const gfloat axis[3] = { 1.0f, 0.0f, 0.0f }, one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat       q[4], m[16];

	lrg_math3d_quat_from_axis_angle (axis, pad->turn, q);
	lrg_math3d_compose_quat (pad->at, q, one, m);
	lrg_coat_water_set_pose (pad->water, m, NULL);
	lrg_surface_drops_set_matrix (pad->drops, m);
	if (pad->entity != NULL)
		lrg_entity3d_set_local_matrix (pad->entity, m);
}

/* the jet: a part goes into the coat, the rest stays outside as drops */
static void
pour (Stage   *stage,
      Pad     *pad,
      gdouble  amount)
{
	const gfloat  top[3] = { 0.0f, 0.085f, 0.0f };
	const gdouble in = lrg_coat_water_splash (pad->water, top, ACROSS, amount, JET);
	gdouble       left = (amount - in) / 998.0;
	guint         i;

	pad->came += amount;
	/* what one sees come: drops of up to 60 ul */
	for (i = 0; i < 40 && left > 1e-10; i++)
	{
		const gdouble r = ACROSS * sqrt (g_rand_double (stage->rand)), a = g_rand_double_range (stage->rand, 0.0, 2.0 * G_PI);
		const gfloat  from[3] = { pad->at[0] + (gfloat) (r * cos (a)), 0.36f + (gfloat) g_rand_double_range (stage->rand, 0.0, 0.05), pad->at[2] + (gfloat) (r * sin (a)) };
		const gfloat  speed[3] = { 0.0f, -(gfloat) JET, 0.0f };
		const gdouble v = MIN (left, g_rand_double_range (stage->rand, 20e-9, 110e-9));

		lrg_surface_drops_add_falling (pad->drops, from, speed, v, 0.0f);
		left -= v;
	}
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

static void
look (Stage        *stage,
      const gfloat *from,
      const gfloat *to)
{
	LrgEntity3D *camera;
	gfloat       d[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
	const gfloat axis_x[3] = { 1.0f, 0.0f, 0.0f }, axis_y[3] = { 0.0f, 1.0f, 0.0f }, one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat       up[4], round[4], q[4], m[16];

	if (stage->world == NULL)
		return;
	camera = lrg_world3d_find_by_name (stage->world, "Camera");
	lrg_math3d_quat_from_axis_angle (axis_x, atan2f (d[1], sqrtf (d[0] * d[0] + d[2] * d[2])), up);
	lrg_math3d_quat_from_axis_angle (axis_y, atan2f (-d[0], -d[2]), round);
	lrg_math3d_quat_multiply (round, up, q);
	lrg_math3d_compose_quat (from, q, one, m);
	lrg_entity3d_set_local_matrix (camera, m);
}

G_GNUC_PRINTF (3, 4)
static void
say (Stage       *stage,
     guint        line,
     const gchar *format,
     ...)
{
	va_list args;

	g_free (stage->lines[line]);
	stage->lines[line] = NULL;
	if (format == NULL)
		return;
	va_start (args, format);
	stage->lines[line] = g_strdup_vprintf (format, args);
	va_end (args);
}

static void
hush (Stage *stage)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (stage->lines); i++)
		g_clear_pointer (&stage->lines[i], g_free);
	for (i = 0; i < PADS; i++)
		g_clear_pointer (&stage->labels[i], g_free);
}

static void
draw_words (Stage *stage)
{
	guint i, n = 0;

	for (i = 0; i < G_N_ELEMENTS (stage->lines); i++)
		n += stage->lines[i] != NULL;
	for (i = 0; i < G_N_ELEMENTS (stage->lines); i++)
		if (stage->lines[i] != NULL)
		{
			const int size = i == 0 ? 26 : 20;
			const int y = HEIGHT - 24 - 30 * (int) n;

			DrawRectangle (24, y - 5, MeasureText (stage->lines[i], size) + 24, 30, Fade (BLACK, 0.55f));
			DrawText (stage->lines[i], 36, y, size, RAYWHITE);
			n--;
		}
	for (i = 0; i < PADS; i++)
		if (stage->labels[i] != NULL)
		{
			g_auto(GStrv) rows = g_strsplit (stage->labels[i], "\n", -1);
			const int     x = WIDTH / 2 + ((int) i - 2) * 238;
			guint         r;

			for (r = 0; rows[r] != NULL; r++)
			{
				const int size = r == 0 ? 18 : 17;
				const int w = MeasureText (rows[r], size);

				DrawRectangle (x - w / 2 - 8, 96 + 26 * (int) r - 4, w + 16, 26, Fade (BLACK, 0.5f));
				DrawText (rows[r], x - w / 2, 96 + 26 * (int) r, size, RAYWHITE);
			}
		}
}

/* One frame of the film: a thirtieth of a second. */
static void
show (Stage *stage)
{
	const gdouble time = stage->frame++ / 30.0;
	Image         shot;

	if (stage->numbers || !stage->on)
		return;
	if (time < stage->from || (stage->picture != NULL && time < stage->moment))
		return;
	if (time > stage->to)
	{
		stage->on = FALSE;
		return;
	}
	lrg_world3d_step (stage->world, 1e-4f);
	BeginDrawing ();
	lrg_world3d_renderer_render (stage->renderer, stage->world, NULL, stage->target, stage->target != NULL ? WIDTH : 0, stage->target != NULL ? HEIGHT : 0);
	rlDrawRenderBatchActive ();
	if (stage->target == NULL)
	{
		draw_words (stage);
		EndDrawing ();
		stage->on = !WindowShouldClose ();
		return;
	}
	grl_render_texture_begin (stage->target);
	draw_words (stage);
	rlDrawRenderBatchActive ();
	memset (&shot, 0, sizeof shot);
	shot.data = rlReadScreenPixels (WIDTH, HEIGHT);
	grl_render_texture_end (stage->target);
	shot.width = WIDTH;
	shot.height = HEIGHT;
	shot.mipmaps = 1;
	shot.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	if (stage->pipe != NULL)
		stage->on = fwrite (shot.data, 4, WIDTH * HEIGHT, stage->pipe) == WIDTH * HEIGHT;
	if (stage->picture != NULL)
	{
		ExportImage (shot, stage->picture);
		stage->on = FALSE;
	}
	UnloadImage (shot);
	EndDrawing ();
}

static gboolean
stage_open (Stage *stage)
{
	g_autofree gchar   *path = g_build_filename (stage->data, "coat-water", "table.rlevel", NULL);
	g_autoptr(GError)   error = NULL;
	g_autoptr(LrgLevel) level = NULL;
	const gboolean      hidden = stage->film != NULL || stage->picture != NULL;

	SetTraceLogLevel (LOG_WARNING);
	if (hidden)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	stage->window = grl_window_new (WIDTH, HEIGHT, "coat-water");
	if (!IsWindowReady ())
	{
		g_printerr ("coat-water: no window\n");
		return FALSE;
	}
	stage->renderer = lrg_world3d_renderer_new ();
	if (hidden)
		stage->target = grl_render_texture_new (WIDTH, HEIGHT);
	stage->world = lrg_world3d_new ();
	level = lrg_level_load_world3d (path, stage->world, &error);
	if (level == NULL)
	{
		g_printerr ("coat-water: %s\n", error->message);
		return FALSE;
	}
	if (stage->film != NULL)
	{
		g_autofree gchar *quoted = g_shell_quote (stage->film);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 30 -i - "
		                                             "-c:v libx264 -crf 20 -pix_fmt yuv420p %s", WIDTH, HEIGHT, quoted);

		stage->pipe = popen (command, "w");
	}
	return TRUE;
}

/* ==========================================================================
 * What happens
 * ========================================================================== */

static gdouble
in_it (Pad *pad)
{
	LrgCoatTotals t;

	lrg_coat_water_get_totals (pad->water, &t);
	return t.fibre + t.between;
}

/* a step of @dt for one pad, coat and drops */
static void
pass (Pad     *pad,
      gdouble  dt)
{
	hold (pad);
	lrg_coat_water_advance (pad->water, dt);
	lrg_surface_drops_advance (pad->drops, MIN (dt, STEP));
}

/* the camera from one place to another, as a hand moves it */
static void
glide (Stage        *stage,
       const gfloat *a,
       const gfloat *b,
       const gfloat *c,
       const gfloat *d,
       gdouble       t)
{
	const gfloat s = (gfloat) (t <= 0.0 ? 0.0 : t >= 1.0 ? 1.0 : t * t * (3.0 - 2.0 * t));
	gfloat       from[3], to[3];
	guint        i;

	for (i = 0; i < 3; i++)
	{
		from[i] = a[i] + (c[i] - a[i]) * s;
		to[i] = b[i] + (d[i] - b[i]) * s;
	}
	look (stage, from, to);
}

static const gfloat far_from[3] = { 0.0f, 1.05f, 2.75f }, far_to[3] = { 0.0f, 0.02f, 0.0f };

static void
near_of (const Pad *pad,
         gfloat    *from,
         gfloat    *to)
{
	from[0] = pad->at[0] + 0.10f;
	from[1] = 0.40f;
	from[2] = 0.56f;
	to[0] = pad->at[0];
	to[1] = 0.055f;
	to[2] = 0.0f;
}

/* pours over one pad and watches it for @seconds */
static void
watch (Stage       *stage,
       guint        i,
       gdouble      seconds,
       const gchar *words)
{
	Pad          *pad = &stage->pads[i];
	const gdouble before = in_it (pad);
	const gdouble came = pad->came;
	gfloat        a[3], b[3];
	guint         f, k;

	near_of (pad, a, b);
	for (f = 0; f < (guint) (seconds * 30.0) && stage->on; f++)
	{
		for (k = 0; k < 2; k++)
		{
			const gdouble t = (f * 2 + k) * STEP;

			if (t >= 0.8 && t < 0.8 + POURS)
				pour (stage, pad, POURED * STEP / POURS);
			pass (pad, STEP);
		}
		look (stage, a, b);
		say (stage, 0, "%s", pad->kind->title);
		say (stage, 1, "%s", words);
		say (stage, 2, "poured on %3.0f g   in the coat %5.1f g   the coat weighs %.0f g, with water %.0f g", 1000.0 * (pad->came - came), 1000.0 * in_it (pad),
		     1000.0 * pad->coat, 1000.0 * (pad->coat + in_it (pad)));
		show (stage);
	}
	(void) before;
}

/* what everybody has in them */
static void
label_all (Stage *stage)
{
	guint i;

	for (i = 0; i < PADS; i++)
	{
		Pad          *pad = &stage->pads[i];
		LrgCoatTotals t;

		lrg_coat_water_get_totals (pad->water, &t);
		g_free (stage->labels[i]);
		stage->labels[i] = g_strdup_printf ("%s\n%.0f g + %.0f g water\nkeeps warm: %.2f", pad->kind->material, 1000.0 * pad->coat, 1000.0 * (t.fibre + t.between), t.insulation);
	}
}

static void
run (Stage *stage)
{
	static const gchar *const words[PADS] = {
		"105 degrees on wax, barbules of 5 um: they bear 2.1 kPa, the jet pushes with 1.6",
		"119000 hairs a cm2: a felt that holds its air. That it bears 2.5 kPa is a guess",
		"2200 hairs a cm2: 0.02 kPa part them, and water that is in stays in",
		"6000 fibres a cm2 with wax: turns a drop away, not a jet",
		"102 degrees going on, 55 coming off: repels at first, then holds on"
	};
	gfloat  a[3], b[3], c[3], d[3];
	gdouble acceleration, f, thrown = 0.0;
	guint   i, k, n;

	/* all five, dry */
	for (n = 0; n < 100 && stage->on; n++)
	{
		label_all (stage);
		say (stage, 0, "The same water on five coats");
		say (stage, 1, "300 g each, at 1.8 m/s. What becomes of it follows from the fibres: how thick, how far apart, how greasy");
		near_of (&stage->pads[0], c, d);
		glide (stage, far_from, far_to, c, d, (n - 70.0) / 30.0);
		show (stage);
	}
	hush (stage);
	for (i = 0; i < PADS; i++)
	{
		watch (stage, i, 5.2, words[i]);
		if (i + 1 < PADS)
		{
			near_of (&stage->pads[i], a, b);
			near_of (&stage->pads[i + 1], c, d);
			hush (stage);
			for (n = 0; n < 14 && stage->on; n++)
			{
				glide (stage, a, b, c, d, n / 14.0);
				show (stage);
			}
		}
	}
	/* a minute goes by in four seconds */
	hush (stage);
	near_of (&stage->pads[PADS - 1], a, b);
	for (n = 0; n < 150 && stage->on; n++)
	{
		for (i = 0; i < PADS; i++)
			for (k = 0; k < 4; k++)
				pass (&stage->pads[i], n < 120 ? 0.125 : 1e-4);
		glide (stage, a, b, far_from, far_to, n / 25.0);
		label_all (stage);
		say (stage, 0, "Then they drip for a minute");
		say (stage, 1, "%.0f s   \"keeps warm\" in m2 K/W: the air between the hairs does that", MIN (n, 120) * 0.5);
		show (stage);
	}
	for (i = 0; i < PADS; i++)
	{
		LrgCoatTotals t;

		stage->pads[i].after = in_it (&stage->pads[i]);
		lrg_coat_water_get_totals (stage->pads[i].water, &t);
		g_print ("%-15s coat %4.0f g, water %5.1f g after a minute (%4.1f in the fibres), warm %.2f\n", kinds[i].material, 1000.0 * stage->pads[i].coat,
		         1000.0 * stage->pads[i].after, 1000.0 * t.fibre, t.insulation);
	}

	/* the duck again, with soap */
	hush (stage);
	near_of (&stage->pads[0], c, d);
	for (n = 0; n < 60 && stage->on; n++)
	{
		say (stage, 0, "Mallard, washed with soap");
		say (stage, 1, "Without its wax water stands at 80 degrees on a barbule, with soap in it at 40: nothing bears any more");
		glide (stage, far_from, far_to, c, d, n / 30.0);
		show (stage);
	}
	(void) lrg_surface_drops_wipe (stage->pads[0].drops, NULL, 0.0f);
	lrg_coat_water_wash (stage->pads[0].water, NULL, 0.0, 1.0);
	watch (stage, 0, 6.0, "The same feathers, the same water: it runs in");
	for (n = 0; n < 60 * 30; n++)
		lrg_coat_water_advance (stage->pads[0].water, 1.0 / 30.0);
	g_print ("washed duck     water %5.1f g after a minute\n", 1000.0 * in_it (&stage->pads[0]));

	/* the dog shakes itself, ten times slower than it is */
	hush (stage);
	near_of (&stage->pads[0], a, b);
	near_of (&stage->pads[2], c, d);
	c[1] += 0.04f;
	c[2] += 0.16f;
	f = lrg_coat_law_get_shake (30.0, &acceleration);
	for (n = 0; n < 30 && stage->on; n++)
	{
		say (stage, 0, "The dog shakes itself");
		glide (stage, a, b, c, d, n / 30.0);
		show (stage);
	}
	{
		Pad          *dog = &stage->pads[2];
		const gdouble had = in_it (dog), turns = 0.5 * G_PI;
		const gdouble slow = 10.0;
		const gdouble drop = 0.4 * 2.0 * G_PI * 0.0728 * 1.4e-3 / acceleration / 998.0;
		const gdouble dt = 1.0 / 30.0 / slow;
		gdouble       t = 0.0;

		/* the pad is small, a chest is 12 cm: it turns round a place below it */
		for (n = 0; n < 240 && stage->on; n++)
		{
			const gdouble grows = MIN (t * f / 1.5, 1.0) * CLAMP ((0.75 - t) * 8.0, 0.0, 1.0);
			const gdouble w = 2.0 * G_PI * f;
			gdouble       went;

			dog->turn = (gfloat) (turns * 0.6 * grows * sin (w * t));
			hold (dog);
			went = lrg_coat_water_shake (dog->water, acceleration * grows * fabs (sin (w * t)));
			thrown += went;
			/* the drops that fly, in the size that a lock lets go of; no more than 500 a picture
			 * are drawn */
			for (k = 0; k < 500 && went > drop * 998.0; k++, went -= drop * 998.0)
			{
				const gdouble q = g_rand_double_range (stage->rand, -1.2, 1.2) + dog->turn, x = g_rand_double_range (stage->rand, -0.15, 0.15);
				const gfloat  at[3] = { dog->at[0] + (gfloat) x, (gfloat) (0.13 * cos (q)) - 0.02f, (gfloat) (0.20 * sin (q)) };
				const gdouble v = 0.12 * turns * w * grows * (g_rand_double_range (stage->rand, 0.5, 1.0));
				const gdouble way = cos (w * t) > 0.0 ? 1.0 : -1.0;
				const gfloat  speed[3] = { (gfloat) g_rand_double_range (stage->rand, -0.4, 0.4), (gfloat) (-way * v * sin (q) + 0.35 * v * cos (q)), (gfloat) (way * v * cos (q) + 0.35 * v * sin (q)) };

				lrg_surface_drops_add_falling (dog->drops, at, speed, 4.0 * drop, 0.0f);
			}
			lrg_surface_drops_advance (dog->drops, dt);
			lrg_coat_water_advance (dog->water, dt);
			t += dt;
			say (stage, 0, "The dog shakes itself, ten times slower than it is");
			say (stage, 1, "%.1f times a second for a dog of 30 kg (Dickerson and others 2012); its skin feels up to %.0f g", f, acceleration / 9.81);
			say (stage, 2, "had %.0f g of water   thrown off %.0f g   left %.0f g", 1000.0 * had, 1000.0 * thrown, 1000.0 * in_it (dog));
			look (stage, c, d);
			show (stage);
		}
		g_print ("dog             shakes %.2f Hz, %.0f g; had %.1f g, threw %.1f g, has %.1f g\n", f, acceleration / 9.81, 1000.0 * had, 1000.0 * thrown, 1000.0 * in_it (dog));
	}

	hush (stage);
	for (n = 0; n < 150 && stage->on; n++)
	{
		say (stage, 0, "What is worked out, what is guessed");
		say (stage, 1, "Worked out: what gets in, where it runs, how much stays, the size of the locks, what a shake throws off");
		say (stage, 2, "From papers: angles, thickness and distance of fibres, the pressure that wets a goose's feather");
		say (stage, 3, "Guessed: how close wet hairs lie (60 %%), what otter fur bears, how fast water runs down, how much darker it gets");
		label_all (stage);
		glide (stage, c, d, far_from, far_to, n / 40.0);
		show (stage);
	}
	hush (stage);
}

int
main (int    argc,
      char **argv)
{
	Stage             stage;
	g_autoptr(GError) error = NULL;
	guint             i;
	int               k;

	memset (&stage, 0, sizeof stage);
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("coat-water: %s\n", error->message);
		return 1;
	}
	stage.data = g_getenv ("LRG_EXAMPLE_DATA") != NULL ? g_getenv ("LRG_EXAMPLE_DATA") : g_file_test ("data/coat-water", G_FILE_TEST_IS_DIR) ? "data" : "examples/data";
	stage.to = 1e9;
	stage.on = TRUE;
	stage.rand = g_rand_new_with_seed (5);
	for (k = 1; k < argc; k++)
	{
		if (g_str_equal (argv[k], "--film") && k + 1 < argc)
			stage.film = argv[++k];
		else if (g_str_equal (argv[k], "--picture") && k + 2 < argc)
		{
			stage.picture = argv[++k];
			stage.moment = g_ascii_strtod (argv[++k], NULL);
		}
		else if (g_str_equal (argv[k], "--from") && k + 1 < argc)
			stage.from = g_ascii_strtod (argv[++k], NULL);
		else if (g_str_equal (argv[k], "--to") && k + 1 < argc)
			stage.to = g_ascii_strtod (argv[++k], NULL);
		else if (g_str_equal (argv[k], "--numbers"))
			stage.numbers = TRUE;
		else
		{
			g_printerr ("coat-water [--film FILE] [--picture FILE SECOND] [--from S] [--to S] [--numbers]\n");
			return 1;
		}
	}
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "coats", LRG_SUBSTANCE_SWITCH_ON);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "drops", LRG_SUBSTANCE_SWITCH_ON);
	if (!stage.numbers && !stage_open (&stage))
		return 1;
	for (i = 0; i < PADS; i++)
		open_pad (&stage, i);
	run (&stage);
	if (stage.pipe != NULL)
		pclose (stage.pipe);
	for (i = 0; i < PADS; i++)
	{
		lrg_coat_water_set_drops (stage.pads[i].water, NULL);
		g_clear_object (&stage.pads[i].fur);
		g_clear_object (&stage.pads[i].entity);
		g_clear_object (&stage.pads[i].drops);
		g_clear_object (&stage.pads[i].water);
	}
	g_clear_object (&stage.world);
	if (stage.renderer != NULL)
		lrg_world3d_renderer_release (stage.renderer);
	g_clear_object (&stage.renderer);
	g_clear_object (&stage.target);
	g_clear_object (&stage.window);
	g_rand_free (stage.rand);
	return 0;
}
