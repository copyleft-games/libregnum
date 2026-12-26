/* strands.c - hair that swings
 *
 * Copyright 2026 Ben Doty
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Build: make -C examples run-strands
 *
 *   strands [--film FILE] [--picture FILE SECOND] [--from S] [--to S] [--numbers]
 *
 * Somebody with hair to the chin turns round, stands in the wind, gets a bucket of
 * water over it, turns again, and is under water.  120 hairs are worked out as single
 * hairs of 70 um by the soft solver; all others follow.  The numbers in the picture are of
 * this run.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define WIDTH  (1280)
#define HEIGHT (720)
#define VIEWS  (3)

/* from before, from one side and from behind: where each stands in the picture, and from where it looks */
static const struct
{
	int          x, y, w, h;
	gfloat       from[3];
	const gchar *name;
} views[VIEWS] =
{
	{ 0, 0, 800, 720, { 1.18f, 1.60f, 0.0f }, "from before" },
	{ 802, 0, 478, 359, { 0.0f, 1.60f, 0.80f }, "from the side" },
	{ 802, 361, 478, 359, { -0.85f, 1.60f, 0.0f }, "from behind" }
};

typedef struct
{
	GrlWindow          *window;
	LrgWorld3DRenderer *renderer[VIEWS];
	GrlRenderTexture   *seen[VIEWS];
	LrgCamera3D        *camera;
	GrlRenderTexture   *target;
	LrgWorld3D         *world;
	FILE               *pipe;
	const gchar        *data, *film, *picture;
	gdouble             moment, from, to;
	guint               frame;
	gboolean            on;
	gboolean            numbers;
	gchar              *lines[4];
	gfloat              tint;

	LrgEntity3D        *kim;
	LrgPersonComponent *person;
	LrgGroomComponent  *fur;       /* of the hair, once it is there */
	LrgCoatWater       *water;
	gfloat              yaw;
	gfloat              home;      /* the way the cameras take for forward: that of the head at rest */
	gfloat              middle[3]; /* what they look at: where it is then */
	LrgEntity3D        *head;      /* its hair is in the space of the head */
	gdouble             worst, spent;
	guint               spent_n;
} Stage;

G_GNUC_PRINTF (3, 4)
static void
say (Stage       *stage,
     guint        line,
     const gchar *format,
     ...)
{
	va_list args;

	g_free (stage->lines[line]);
	va_start (args, format);
	stage->lines[line] = g_strdup_vprintf (format, args);
	va_end (args);
}

static void
hush (Stage *stage)
{
	guint i;

	for (i = 0; i < 4; i++)
		g_clear_pointer (&stage->lines[i], g_free);
}

static void
find_hair (Stage *stage)
{
	g_autoptr(GPtrArray) children = lrg_entity3d_get_children (stage->kim);
	guint                i;

	for (i = 0; i < children->len && stage->fur == NULL; i++)
	{
		LrgComponent *c = lrg_entity3d_get_component (g_ptr_array_index (children, i), LRG_TYPE_GROOM_COMPONENT);

		if (c != NULL && lrg_groom_component_get_motion (LRG_GROOM_COMPONENT (c)) != NULL)
		{
			stage->fur = LRG_GROOM_COMPONENT (c);
			stage->head = g_ptr_array_index (children, i);
		}
	}
	if (stage->fur == NULL)
		return;
	/* where it is wet: spots on the head */
	{
		LrgPerson                     *who = lrg_person_component_get_person (stage->person);
		const LrgMeshData             *head = lrg_person_get_part_mesh (who, 0, 0);
		gsize                          n, k;
		const gfloat                  *p = lrg_mesh_data_get_positions (head, &n);
		const guint32                 *t = lrg_mesh_data_get_indices (head, &k);
		g_autoptr(LrgConditionSurface) skin = lrg_condition_surface_new_mesh (p, n, NULL, t, k, 1024, NULL);
		LrgCoatTraits                  traits;

		if (!lrg_coat_traits_init (&traits, NULL, (gpointer) "human-hair"))
			g_error ("no human hair");
		stage->water = lrg_coat_water_new (skin, &traits);
	}
}

static void
draw_words (Stage *stage)
{
	guint i, n = 0;

	for (i = 0; i < 4; i++)
		n += stage->lines[i] != NULL;
	for (i = 0; i < 4; i++)
		if (stage->lines[i] != NULL)
		{
			const int size = i == 0 ? 26 : 20;
			const int y = HEIGHT - 24 - 30 * (int) n--;

			DrawRectangle (24, y - 5, MeasureText (stage->lines[i], size) + 24, 30, Fade (BLACK, 0.55f));
			DrawText (stage->lines[i], 36, y, size, RAYWHITE);
		}
}

/* a thirtieth of a second: two steps, one picture */
static void
show (Stage *stage)
{
	const gfloat  axis[3] = { 0.0f, 1.0f, 0.0f };
	const gdouble time = stage->frame++ / 30.0;
	gfloat        q[4];
	Image         shot;
	guint         k;

	for (k = 0; k < 2; k++)
	{
		lrg_math3d_quat_from_axis_angle (axis, stage->yaw, q);
		lrg_entity3d_set_rotation (stage->kim, q);
		lrg_world3d_step (stage->world, 1.0f / 60.0f);
		if (stage->fur == NULL)
			find_hair (stage);
		else
		{
			LrgGroomMotionReport r;

			lrg_groom_motion_get_report (lrg_groom_component_get_motion (stage->fur), &r);
			stage->worst = MAX (stage->worst, r.milliseconds);
			stage->spent += r.milliseconds;
			stage->spent_n++;
		}
		if (stage->water != NULL && lrg_groom_component_get_water (stage->fur) != NULL)
			lrg_coat_water_advance (stage->water, 1.0 / 60.0);
	}
	if (stage->numbers || !stage->on || time < stage->from || (stage->picture != NULL && time < stage->moment))
		return;
	if (time > stage->to)
	{
		stage->on = FALSE;
		return;
	}
	BeginDrawing ();
	for (k = 0; k < VIEWS; k++)
	{
		const gfloat to[3] = { stage->middle[0], 1.55f, stage->middle[2] };
		const gfloat c = cosf (stage->home), z = sinf (stage->home);
		const gfloat *f = views[k].from;
		const gfloat  from[3] = { to[0] + c * f[0] + z * f[2], f[1], to[2] - z * f[0] + c * f[2] };

		lrg_camera3d_set_position_xyz (stage->camera, from[0], from[1], from[2]);
		lrg_camera3d_set_target_xyz (stage->camera, to[0], to[1], to[2]);
		lrg_world3d_renderer_render (stage->renderer[k], stage->world, stage->camera, stage->seen[k], views[k].w, views[k].h);
	}
	rlDrawRenderBatchActive ();
	if (stage->target != NULL)
		grl_render_texture_begin (stage->target);
	ClearBackground (BLACK);
	for (k = 0; k < VIEWS; k++)
	{
		g_autoptr(GrlTexture) t = grl_render_texture_get_texture (stage->seen[k]);

		DrawTextureRec (*(const Texture2D *) grl_texture_get_handle (t), (Rectangle) { 0.0f, 0.0f, views[k].w, -views[k].h }, (Vector2) { views[k].x, views[k].y }, WHITE);
		DrawText (views[k].name, views[k].x + 12, views[k].y + 10, 20, RAYWHITE);
	}
	if (stage->tint > 0.0f)
		DrawRectangle (0, 0, WIDTH, HEIGHT, Fade ((Color) { 10, 70, 90, 255 }, stage->tint));
	draw_words (stage);
	if (stage->target == NULL)
	{
		EndDrawing ();
		stage->on = !WindowShouldClose ();
		return;
	}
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
	g_autofree gchar   *path = g_build_filename (stage->data, "coat-water", "portrait.rlevel", NULL);
	g_autofree gchar   *who = g_build_filename (stage->data, "coat-water", "kim.person.yaml", NULL);
	g_autoptr(GError)   error = NULL;
	g_autoptr(LrgLevel) level = NULL;
	const gboolean      hidden = stage->film != NULL || stage->picture != NULL;
	guint               i;

	SetTraceLogLevel (LOG_WARNING);
	if (hidden || stage->numbers)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	stage->window = grl_window_new (WIDTH, HEIGHT, "strands");
	if (!IsWindowReady ())
	{
		g_printerr ("strands: no window\n");
		return FALSE;
	}
	stage->camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (stage->camera, 32.0f);
	for (i = 0; i < VIEWS; i++)
	{
		stage->renderer[i] = lrg_world3d_renderer_new ();
		stage->seen[i] = grl_render_texture_new (views[i].w, views[i].h);
	}
	if (hidden)
		stage->target = grl_render_texture_new (WIDTH, HEIGHT);
	stage->world = lrg_world3d_new ();
	level = lrg_level_load_world3d (path, stage->world, &error);
	if (level == NULL)
	{
		g_printerr ("strands: %s\n", error->message);
		return FALSE;
	}
	stage->kim = lrg_entity3d_new_with_name ("Kim");
	stage->person = lrg_person_component_new (who);
	/* the cards of the same hair come at 4 m */
	g_object_set (stage->person, "middle-distance", 4.0f, NULL);
	lrg_entity3d_add_component (stage->kim, LRG_COMPONENT (stage->person));
	lrg_world3d_add_entity (stage->world, stage->kim);
	if (stage->film != NULL)
	{
		g_autofree gchar *quoted = g_shell_quote (stage->film);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 30 -i - "
		                                             "-c:v libx264 -crf 20 -pix_fmt yuv420p %s", WIDTH, HEIGHT, quoted);

		stage->pipe = popen (command, "w");
	}
	return TRUE;
}

static gdouble
report (Stage                *stage,
        LrgGroomMotionReport *r)
{
	memset (r, 0, sizeof *r);
	if (stage->fur != NULL)
		lrg_groom_motion_get_report (lrg_groom_component_get_motion (stage->fur), r);
	return r->lag;
}

static void
set_wind (Stage  *stage,
          gfloat  speed)
{
	g_autofree gchar *text = g_strdup_printf ("%.2f 0 %.2f", 0.35f * speed, -0.94f * speed);

	g_object_set (stage->person, "wind", text, NULL);
}

/* 80 degrees to each side, quickly, with a rest between; gives the farthest the tips were behind */
static gdouble
turn (Stage       *stage,
      const gchar *title,
      const gchar *words)
{
	const gfloat home = stage->yaw;
	gdouble      most = 0.0;
	guint        n;

	for (n = 0; n < 190 && stage->on; n++)
	{
		const gdouble        t = n / 30.0;
		const gdouble        a = CLAMP ((t - 0.4) / 0.35, 0.0, 1.0), b = CLAMP ((t - 2.2) / 0.45, 0.0, 1.0), c = CLAMP ((t - 4.2) / 0.35, 0.0, 1.0);
		LrgGroomMotionReport r;

		stage->yaw = home + (gfloat) (1.2 * (a * a * (3 - 2 * a)) - 2.4 * (b * b * (3 - 2 * b)) + 1.2 * (c * c * (3 - 2 * c)));
		most = MAX (most, report (stage, &r));
		say (stage, 0, "%s", title);
		say (stage, 1, "%s", words);
		say (stage, 2, "%u hairs worked out, %u follow   tips %3.0f mm behind   longer by %.2f %%   %.1f ms a step", r.guides, r.strands, 1000.0 * r.lag, 100.0 * r.stretch, r.milliseconds);
		show (stage);
	}
	stage->yaw = home;
	return most;
}

static void
run (Stage *stage)
{
	gdouble      dry, wet, wind[3], still = 0.0, blown = 0.0;
	guint        n, i;

	stage->yaw = stage->home = -1.0f;
	/* the first pictures: the body is made, the hair settles */
	for (n = 0; n < 20; n++)
		show (stage);
	if (stage->head != NULL)
	{
		const gfloat origin[3] = { 0.0f, 1.62f, 0.0f }, ahead[3] = { 1.0f, 1.62f, 0.0f };
		gfloat       m[16], a[3];

		lrg_entity3d_get_world_matrix (stage->head, m);
		lrg_math3d_transform_point (m, origin, stage->middle);
		lrg_math3d_transform_point (m, ahead, a);
		stage->home = atan2f (stage->middle[2] - a[2], a[0] - stage->middle[0]);
	}
	if (stage->fur == NULL)
	{
		g_printerr ("strands: nobody's hair swings\n");
		return;
	}
	stage->worst = stage->spent = stage->spent_n = 0;
	dry = turn (stage, "Hair that swings", "Each guide is one hair of 70 um and 4 GPa, clamped in the skin; the others follow the four round them");
	g_print ("dry: tips up to %.0f mm behind; a step %.2f ms, at worst %.2f\n", 1000.0 * dry, stage->spent / MAX (stage->spent_n, 1), stage->worst);

	for (i = 0; i < 3; i++)
	{
		static const gfloat speeds[3] = { 3.0f, 8.0f, 0.0f };

		for (n = 0; n < (i == 2 ? 60u : 110u) && stage->on; n++)
		{
			LrgGroomMotionReport r;
			/* gusts, or it would stand still */
			const gfloat         gust = 1.0f + 0.35f * sinf (n * 0.17f) + 0.2f * sinf (n * 0.41f + 1.0f);

			set_wind (stage, speeds[i] * gust);
			/* the mean of the second half */
			if (n == 0)
				wind[i] = 0.0;
			(void) report (stage, &r);
			if (n >= (i == 2 ? 30u : 55u))
				wind[i] += r.lag / (i == 2 ? 30.0 : 55.0);
			hush (stage);
			say (stage, 0, i == 2 ? "Still air again" : "Wind of %.0f m/s from the side, in gusts", speeds[i]);
			say (stage, 1, "The hair of a head stands in its own lee: a hair feels a hundredth of what one alone would (a guess, by area)");
			say (stage, 2, "tips %3.0f mm from where they rest   %.1f ms a step", 1000.0 * r.lag, r.milliseconds);
			show (stage);
		}
		g_print ("wind %.0f: tips %.0f mm away in the mean\n", speeds[i], 1000.0 * wind[i]);
	}

	/* a bucket */
	lrg_groom_component_set_water (stage->fur, stage->water);
	for (n = 0; n < 150 && stage->on; n++)
	{
		LrgCoatTotals        t;
		LrgGroomMotionReport r;
		const gfloat         top[3] = { -0.03f, 1.75f, 0.0f };

		if (n >= 15 && n < 60)
			(void) lrg_coat_water_splash (stage->water, top, 0.16, 0.6 / 45.0, 2.0);
		lrg_coat_water_get_totals (stage->water, &t);
		(void) report (stage, &r);
		hush (stage);
		say (stage, 0, "Six tenths of a litre of water");
		say (stage, 1, "Water gets between the hairs and draws them into locks; what is too much runs down and drips");
		say (stage, 2, "in the hair %3.0f g, of it %.0f g in the fibres   %.0f g ran off or dripped", 1000.0 * (t.between + t.fibre), 1000.0 * t.fibre, 1000.0 * (t.dripped + t.ran_off));
		show (stage);
	}
	hush (stage);
	wet = turn (stage, "The same turn, wet", "Heavier and softer, in locks; behind is counted from where dry hair rests");
	g_print ("wet: tips up to %.0f mm behind\n", 1000.0 * wet);
	hush (stage);
	for (n = 0; n < 45 && stage->on; n++)
	{
		LrgGroomMotionReport r;

		(void) report (stage, &r);
		if (n >= 30)
			still += r.lag / 15.0;
		say (stage, 0, "Wet, in still air");
		say (stage, 2, "tips %3.0f mm from where dry hair rests", 1000.0 * r.lag);
		show (stage);
	}
	for (n = 0; n < 100 && stage->on; n++)
	{
		LrgGroomMotionReport r;

		set_wind (stage, 8.0f * (1.0f + 0.35f * sinf (n * 0.17f) + 0.2f * sinf (n * 0.41f + 1.0f)));
		(void) report (stage, &r);
		if (n >= 50)
			blown += r.lag / 50.0;
		say (stage, 0, "Wind of 8 m/s on wet hair");
		say (stage, 2, "tips %3.0f mm from where dry hair rests; wet in still air %.0f, dry in this wind %.0f", 1000.0 * r.lag, 1000.0 * still, 1000.0 * wind[1]);
		show (stage);
	}
	set_wind (stage, 0.0f);
	g_print ("wet: %.0f mm in still air, %.0f in 8 m/s\n", 1000.0 * still, 1000.0 * blown);

	/* under water */
	hush (stage);
	for (n = 0; n < 260 && stage->on; n++)
	{
		LrgGroomMotionReport r;
		const gfloat         flow[3] = { -0.25f * CLAMP (((gfloat) n - 130.0f) / 20.0f, 0.0f, 1.0f), 0.04f, 0.06f * sinf (n * 0.05f) };
		const gdouble        t = CLAMP ((n / 30.0 - 1.5) / 0.8, 0.0, 1.0);

		lrg_groom_motion_set_bath (lrg_groom_component_get_motion (stage->fur), 5.0, flow);
		lrg_coat_water_set_bath (stage->water, 5.0, 0.2);
		stage->tint = 0.45f * MIN (n / 15.0f, 1.0f);
		stage->yaw = -1.0f + 1.0f * (gfloat) (t * t * (3.0 - 2.0 * t));
		(void) report (stage, &r);
		say (stage, 0, "Under water (the water itself is not drawn, only its colour)");
		say (stage, 1, n > 130 ? "A stream of 0.25 m/s from the front, as for one who swims: it takes the hair along" : "It weighs a quarter and takes water along: it floats after the head");
		say (stage, 2, "tips %3.0f mm from where they rest", 1000.0 * r.lag);
		show (stage);
	}
	g_print ("a step %.2f ms in the mean, at worst %.2f\n", stage->spent / MAX (stage->spent_n, 1), stage->worst);
	hush (stage);
}

int
main (int    argc,
      char **argv)
{
	Stage             stage;
	g_autoptr(GError) error = NULL;
	int               k;

	memset (&stage, 0, sizeof stage);
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("strands: %s\n", error->message);
		return 1;
	}
	stage.data = g_getenv ("LRG_EXAMPLE_DATA") != NULL ? g_getenv ("LRG_EXAMPLE_DATA") : "examples/data";
	stage.to = 1e9;
	stage.on = TRUE;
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
			g_printerr ("strands [--film FILE] [--picture FILE SECOND] [--from S] [--to S] [--numbers]\n");
			return 1;
		}
	}
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "coats", LRG_SUBSTANCE_SWITCH_ON);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "strands", LRG_SUBSTANCE_SWITCH_ON);
	/* long hair: at rest as it hangs by itself, round the head */
	(void) lrg_substance_parts_set_setting (lrg_substance_parts_get_default (), "strands", "comb-holds", "0", NULL);
	if (!stage_open (&stage))
		return 1;
	run (&stage);
	if (stage.pipe != NULL)
		pclose (stage.pipe);
	hush (&stage);
	g_clear_object (&stage.water);
	g_clear_object (&stage.person);
	g_clear_object (&stage.kim);
	g_clear_object (&stage.world);
	g_clear_object (&stage.camera);
	for (k = 0; k < VIEWS; k++)
	{
		if (stage.renderer[k] != NULL)
			lrg_world3d_renderer_release (stage.renderer[k]);
		g_clear_object (&stage.renderer[k]);
		g_clear_object (&stage.seen[k]);
	}
	g_clear_object (&stage.target);
	g_clear_object (&stage.window);
	return 0;
}
