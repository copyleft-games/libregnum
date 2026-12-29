/* strands.c - hair that swings
 *
 * Copyright 2026 Ben Doty
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Build: make -C examples run-strands
 *
 *   strands [--film FILE] [--picture FILE SECOND] [--from S] [--to S] [--numbers]
 *           [--shot swing|styles|close|hand|ball|wall|pillow|blanket]
 *
 * Somebody with hair to the chin turns round, stands in the wind, gets a bucket of
 * water over it, turns again, and is under water.  Other shots show eight styles turning
 * and in the wind, and what hair touches: a hand, a ball, a wall, a pillow, a blanket.
 * 120 hairs of each head are worked out as single hairs of 70 um that rub on each other;
 * all others follow.  The numbers in the picture are of this run.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define S      (2)            /* drawn twice as large as the film: hairs are thinner than a pixel */
#define WIDTH  (1280 * S)
#define HEIGHT (720 * S)
#define VIEWS  (8)
#define STYLES (8)

/* where a view stands in the picture, and from where it looks at what */
typedef struct
{
	int          x, y, w, h;
	gfloat       from[3];
	gfloat       to[3];
	const gchar *name;
} View;

/* from before, from one side and from behind, by the way the head looks */
static const View portrait[3] =
{
	{ 0, 0, 800, 720, { 1.18f, 1.60f, 0.0f }, { 0.0f, 1.55f, 0.0f }, "from before" },
	{ 802, 0, 478, 359, { 0.0f, 1.60f, 0.80f }, { 0.0f, 1.55f, 0.0f }, "from the side" },
	{ 802, 361, 478, 359, { -0.85f, 1.60f, 0.0f }, { 0.0f, 1.55f, 0.0f }, "from behind" }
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
	View                views[VIEWS];
	guint               n_views;
	const gchar        *shot;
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
			const int size = (i == 0 ? 26 : 20) * S;
			const int y = HEIGHT - 24 * S - 30 * S * (int) n--;

			DrawRectangle (24 * S, y - 5 * S, MeasureText (stage->lines[i], size) + 24 * S, 30 * S, Fade (BLACK, 0.55f));
			DrawText (stage->lines[i], 36 * S, y, size, RAYWHITE);
		}
}

static void
look_from (Stage      *stage,
           const View *views,
           guint       n)
{
	guint k;

	for (k = 0; k < VIEWS; k++)
		g_clear_object (&stage->seen[k]);
	memcpy (stage->views, views, n * sizeof *views);
	stage->n_views = n;
	for (k = 0; k < n; k++)
	{
		if (stage->renderer[k] == NULL)
			stage->renderer[k] = lrg_world3d_renderer_new ();
		stage->seen[k] = grl_render_texture_new (views[k].w * S, views[k].h * S);
	}
}

/* the same three views, turned to where the head of @stage looks */
static void
look_at_head (Stage *stage)
{
	const gfloat c = cosf (stage->home), z = sinf (stage->home);
	guint        k;

	for (k = 0; k < G_N_ELEMENTS (portrait); k++)
	{
		const gfloat *f = portrait[k].from;
		View         *v = &stage->views[k];

		v->to[0] = stage->middle[0];
		v->to[1] = 1.55f;
		v->to[2] = stage->middle[2];
		v->from[0] = v->to[0] + c * f[0] + z * f[2];
		v->from[1] = f[1];
		v->from[2] = v->to[2] - z * f[0] + c * f[2];
	}
}

/* one step of a sixtieth of a second */
static void
step (Stage *stage)
{
	const gfloat axis[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       q[4];

	if (stage->kim != NULL)
	{
		lrg_math3d_quat_from_axis_angle (axis, stage->yaw, q);
		lrg_entity3d_set_rotation (stage->kim, q);
	}
	lrg_world3d_step (stage->world, 1.0f / 60.0f);
	if (stage->kim == NULL)
		return;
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

/* a thirtieth of a second: two steps, one picture */
static void
show (Stage *stage)
{
	const gdouble time = stage->frame++ / 30.0;
	Image         shot;
	guint         k;

	step (stage);
	step (stage);
	if (stage->numbers || !stage->on || time < stage->from || (stage->picture != NULL && time < stage->moment))
		return;
	if (time > stage->to)
	{
		stage->on = FALSE;
		return;
	}
	BeginDrawing ();
	for (k = 0; k < stage->n_views; k++)
	{
		const View *v = &stage->views[k];

		lrg_camera3d_set_position_xyz (stage->camera, v->from[0], v->from[1], v->from[2]);
		lrg_camera3d_set_target_xyz (stage->camera, v->to[0], v->to[1], v->to[2]);
		lrg_world3d_renderer_render (stage->renderer[k], stage->world, stage->camera, stage->seen[k], v->w * S, v->h * S);
	}
	rlDrawRenderBatchActive ();
	if (stage->target != NULL)
		grl_render_texture_begin (stage->target);
	ClearBackground (BLACK);
	for (k = 0; k < stage->n_views; k++)
	{
		const View           *v = &stage->views[k];
		g_autoptr(GrlTexture) t = grl_render_texture_get_texture (stage->seen[k]);

		DrawTextureRec (*(const Texture2D *) grl_texture_get_handle (t), (Rectangle) { 0.0f, 0.0f, v->w * S, -v->h * S }, (Vector2) { v->x * S, v->y * S }, WHITE);
		if (v->name != NULL)
			DrawText (v->name, (v->x + 12) * S, (v->y + 10) * S, 20 * S, RAYWHITE);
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
open_world (Stage *stage)
{
	g_autofree gchar   *path = g_build_filename (stage->data, "coat-water", "portrait.rlevel", NULL);
	g_autoptr(GError)   error = NULL;
	g_autoptr(LrgLevel) level = NULL;

	stage->world = lrg_world3d_new ();
	level = lrg_level_load_world3d (path, stage->world, &error);
	if (level == NULL)
		g_printerr ("strands: %s\n", error->message);
	lrg_world3d_ensure_physics (stage->world);
	return level != NULL;
}

static gboolean
stage_open (Stage *stage)
{
	const gboolean hidden = stage->film != NULL || stage->picture != NULL;

	SetTraceLogLevel (LOG_WARNING);
	if (hidden || stage->numbers)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	stage->window = grl_window_new (hidden ? 1280 : WIDTH, hidden ? 720 : HEIGHT, "strands");
	if (!IsWindowReady ())
	{
		g_printerr ("strands: no window\n");
		return FALSE;
	}
	stage->camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (stage->camera, 32.0f);
	if (hidden)
		stage->target = grl_render_texture_new (WIDTH, HEIGHT);
	if (stage->film != NULL)
	{
		g_autofree gchar *quoted = g_shell_quote (stage->film);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 30 -i - "
		                                             "-vf scale=1920:1080:flags=area -c:v libx264 -crf 19 -pix_fmt yuv420p %s", WIDTH, HEIGHT, quoted);

		stage->pipe = popen (command, "w");
	}
	return TRUE;
}

/* somebody of examples/data/soft with hair of @style */
static LrgEntity3D *
new_person (Stage       *stage,
            const gchar *style,
            gfloat       x,
            gfloat       z,
            gfloat       yaw)
{
	g_autofree gchar  *from = g_build_filename (stage->data, "soft", "robin.person.yaml", NULL);
	g_autofree gchar  *folder = g_canonicalize_filename (stage->data, NULL), *text = NULL, *one = NULL, *two = NULL, *name = NULL, *path = NULL, *put = NULL, *start = NULL;
	g_autoptr(GString) all = NULL;
	g_autoptr(GError)  error = NULL;
	LrgEntity3D       *entity = lrg_entity3d_new_with_name (style);
	LrgPersonComponent *person;
	const gfloat       axis[3] = { 0.0f, 1.0f, 0.0f };
	gfloat             q[4];

	if (!g_file_get_contents (from, &text, NULL, &error))
		g_error ("strands: %s", error->message);
	/* the same file with another groom, for files elsewhere */
	all = g_string_new (text);
	put = g_strdup_printf ("groom: \"style:%s\"", style);
	(void) g_string_replace (all, "groom: robin-hair.rgroom", put, 0);
	start = g_strdup_printf (" %s/", folder);
	(void) g_string_replace (all, " ../", start, 0);
	name = g_strdup_printf ("strands-%s-%d.person.yaml", style, (int) getpid ());
	path = g_build_filename (g_get_tmp_dir (), name, NULL);
	if (!g_file_set_contents (path, all->str, -1, &error))
		g_error ("strands: %s", error->message);
	person = lrg_person_component_new (path);
	g_object_set (person, "middle-distance", 6.0f, "wait", TRUE, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (person));
	g_object_unref (person);
	lrg_math3d_quat_from_axis_angle (axis, yaw, q);
	lrg_entity3d_set_rotation (entity, q);
	lrg_entity3d_set_position_xyz (entity, x, 0.0f, z);
	lrg_world3d_add_entity (stage->world, entity);
	lrg_world3d_step (stage->world, 1.0f / 60.0f);
	(void) g_remove (path);
	return entity;
}

static LrgPersonComponent *
person_of (LrgEntity3D *entity)
{
	return LRG_PERSON_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT));
}

/* the mean of what the hair of everybody costs in a step */
static gdouble
cost_of (LrgEntity3D **who,
         guint         n)
{
	gdouble sum = 0.0;
	guint   i, k;

	for (i = 0; i < n; i++)
	{
		g_autoptr(GPtrArray) children = lrg_entity3d_get_children (who[i]);

		for (k = 0; k < children->len; k++)
		{
			LrgComponent        *fur = lrg_entity3d_get_component (g_ptr_array_index (children, k), LRG_TYPE_GROOM_COMPONENT);
			LrgGroomMotionReport r;

			if (fur == NULL || lrg_groom_component_get_motion (LRG_GROOM_COMPONENT (fur)) == NULL)
				continue;
			lrg_groom_motion_get_report (lrg_groom_component_get_motion (LRG_GROOM_COMPONENT (fur)), &r);
			sum += r.milliseconds;
		}
	}
	return sum;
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

	{
		g_autofree gchar *who = g_build_filename (stage->data, "coat-water", "kim.person.yaml", NULL);

		stage->kim = lrg_entity3d_new_with_name ("Kim");
		stage->person = lrg_person_component_new (who);
		/* the cards of the same hair come at 4 m */
		g_object_set (stage->person, "middle-distance", 4.0f, NULL);
		lrg_entity3d_add_component (stage->kim, LRG_COMPONENT (stage->person));
		lrg_world3d_add_entity (stage->world, stage->kim);
	}
	look_from (stage, portrait, G_N_ELEMENTS (portrait));
	stage->yaw = stage->home = -1.0f;
	look_at_head (stage);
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
		look_at_head (stage);
	}
	if (stage->fur == NULL)
	{
		g_printerr ("strands: nobody's hair swings\n");
		return;
	}
	stage->worst = stage->spent = stage->spent_n = 0;
	dry = turn (stage, "A quick turn of 70 degrees, and back", "Hair rubs on hair and comes to rest as a measured tress does. Still wrong: a little stays in the face");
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

/* ==========================================================================
 * Styles
 * ========================================================================== */

/* 1 while @t is in the turn that begins at @from, and goes to @a */
static gfloat
turned (gdouble t,
        gdouble from,
        gdouble takes)
{
	const gdouble s = CLAMP ((t - from) / takes, 0.0, 1.0);

	return (gfloat) (s * s * (3.0 - 2.0 * s));
}

/* all of them at the size of a game, or four from near by */
static void
show_styles (Stage    *stage,
             gboolean  close)
{
	static const gchar *const all[STYLES] = { "long", "waves", "bob", "curls", "ponytail", "braid", "bun", "slick" }, *const some[4] = { "ponytail", "braid", "waves", "curls" };
	const gchar *const       *titles = close ? some : all;
	const guint               heads = close ? 4 : STYLES;
	LrgEntity3D              *who[STYLES];
	View                      views[STYLES];
	guint                     i, n;

	memset (views, 0, sizeof views);
	for (i = 0; i < heads; i++)
	{
		const gfloat x = 0.0f, z = 2.4f * (gfloat) i;

		who[i] = new_person (stage, titles[i], x, z, 0.0f);
		views[i].x = (gint) (i % 4) * 320;
		views[i].y = (gint) (i / 4) * 360;
		views[i].w = 318;
		views[i].h = 358;
		views[i].from[0] = i < 4 ? 1.25f : 0.95f;
		views[i].from[1] = 1.64f;
		views[i].from[2] = z + (i < 4 ? 0.45f : 1.0f);
		views[i].to[0] = x - 0.03f;
		views[i].to[1] = i < 4 ? 1.52f : 1.56f;
		views[i].to[2] = z;
		views[i].name = titles[i];
		if (close)
		{
			views[i].x = (gint) (i % 2) * 640;
			views[i].y = (gint) (i / 2) * 360;
			views[i].w = 638;
			views[i].h = 358;
			views[i].from[0] = -0.60f;
			views[i].from[1] = 1.66f;
			views[i].from[2] = z + 0.42f;
			views[i].to[0] = x - 0.04f;
			views[i].to[1] = 1.50f;
		}
	}
	look_from (stage, views, heads);
	for (n = 0; n < 30; n++)
	{
		step (stage);
		step (stage);
	}
	/* all round, a quick turn and back, then wind */
	for (n = 0; n < 630 && stage->on; n++)
	{
		const gdouble t = n / 30.0;
		const gfloat  yaw = 6.2831853f * turned (t, 0.5, 6.0) + 1.2f * turned (t, 7.5, 0.35) - 2.2f * turned (t, 9.3, 0.45) + 1.0f * turned (t, 11.2, 0.35);
		const gfloat  axis[3] = { 0.0f, 1.0f, 0.0f };
		const gfloat  gust = 1.0f + 0.35f * sinf ((gfloat) n * 0.17f) + 0.2f * sinf ((gfloat) n * 0.41f + 1.0f), wind = (t > 13.0 && t < 18.5 ? 7.0f : 0.0f) * gust;
		g_autofree gchar *text = g_strdup_printf ("%.2f 0 %.2f", -0.5f * wind, -0.87f * wind);
		gfloat        q[4];

		lrg_math3d_quat_from_axis_angle (axis, yaw, q);
		for (i = 0; i < heads; i++)
		{
			lrg_entity3d_set_rotation (who[i], q);
			g_object_set (person_of (who[i]), "wind", text, NULL);
		}
		hush (stage);
		say (stage, 0, t < 7.0 ? close ? "Four of them from near by" : "Eight styles, each some twenty lines in data/hair/styles.hair.yaml" : t < 13.0 ? "A quick turn, and back" : t < 18.5 ? "Wind of 7 m/s, in gusts" : "Still air again");
		say (stage, 1, t < 7.0 ? "still wrong: hairlines are too sharp; a braid is laid and not woven" :
		     t < 13.0 ? "still wrong: light and shade are of the hair as it was combed, so dark places show where it is thrown apart" : "still wrong: locks that were blown apart do not find together as they were");
		say (stage, 2, "120 hairs of each are worked out: %.1f ms a step for all, on all threads together", cost_of (who, heads));
		show (stage);
	}
}

static void
run_styles (Stage *stage)
{
	show_styles (stage, FALSE);
}

static void
run_close (Stage *stage)
{
	show_styles (stage, TRUE);
}

/* ==========================================================================
 * What hair touches
 * ========================================================================== */

static LrgEntity3D *
new_solid (Stage              *stage,
           LrgPrimitiveType    primitive,
           LrgComponent       *collider,
           LrgDynamicsBodyKind kind,
           gfloat              x,
           gfloat              y,
           gfloat              z,
           const gfloat       *size,
           const gfloat       *color)
{
	LrgEntity3D              *entity = lrg_entity3d_new ();
	LrgMeshRendererComponent *mesh = lrg_mesh_renderer_component_new_primitive (primitive);
	LrgRigidBodyComponent    *body = lrg_rigid_body_component_new (kind);
	g_autoptr(LrgMaterial)    paint = lrg_material_new ();

	lrg_material_set_base_color (paint, color[0], color[1], color[2], 1.0f);
	lrg_material_set_roughness (paint, 0.7f);
	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (paint));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh));
	lrg_entity3d_add_component (entity, collider);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	lrg_entity3d_set_position_xyz (entity, x, y, z);
	lrg_entity3d_set_scale (entity, size);
	lrg_world3d_add_entity (stage->world, entity);
	g_object_unref (mesh);
	g_object_unref (body);
	g_object_unref (collider);
	return entity;
}

static void
two_views (Stage        *stage,
           const gfloat *to,
           const gfloat *from,
           const gfloat *other)
{
	View views[2];

	memset (views, 0, sizeof views);
	views[0].w = 798;
	views[0].h = 720;
	views[1].x = 802;
	views[1].w = 478;
	views[1].h = 720;
	memcpy (views[0].from, from, sizeof views[0].from);
	memcpy (views[1].from, other, sizeof views[1].from);
	memcpy (views[0].to, to, sizeof views[0].to);
	memcpy (views[1].to, to, sizeof views[1].to);
	look_from (stage, views, 2);
}

static void
run_hand (Stage *stage)
{
	const gfloat to[3] = { -0.08f, 1.50f, 0.0f }, from[3] = { -0.75f, 1.62f, 0.95f }, other[3] = { -1.0f, 1.62f, -0.85f };
	LrgEntity3D *who[2];
	guint        n;

	who[0] = new_person (stage, "long", 0.0f, 0.0f, 0.0f);
	who[1] = new_person (stage, "bun", -0.46f, 0.10f, 0.0f);
	two_views (stage, to, from, other);
	for (n = 0; n < 30; n++)
		step (stage);
	for (n = 0; n < 210 && stage->on; n++)
	{
		const gfloat t = (gfloat) n / 30.0f, down = 0.5f - 0.5f * cosf (3.1415927f * MIN (fmodf (t, 3.5f) / 2.6f, 1.0f));
		const gfloat hand[3] = { -0.10f - 0.05f * (t > 6.4f ? t - 6.4f : 0.0f), 1.70f - 0.36f * down, 0.05f };

		(void) lrg_person_component_reach (person_of (who[1]), "hand.R", hand, 0.4f);
		hush (stage);
		say (stage, 0, "The hand of somebody else");
		say (stage, 1, "still wrong: 6 of 100 strands go through the hand at rest (32 at first), 15 as it moves (44); fingers do not close on hair");
		show (stage);
	}
}

static void
run_ball (Stage *stage)
{
	const gfloat to[3] = { -0.02f, 1.48f, 0.0f }, from[3] = { -0.95f, 1.60f, 0.85f }, other[3] = { 1.2f, 1.60f, 0.5f };
	const gfloat size[3] = { 0.16f, 0.16f, 0.16f }, red[3] = { 0.55f, 0.05f, 0.03f }, speed[3] = { 0.0f, 1.25f, -3.0f };
	LrgEntity3D *ball;
	guint        n;

	(void) new_person (stage, "long", 0.0f, 0.0f, 0.0f);
	two_views (stage, to, from, other);
	for (n = 0; n < 30; n++)
		step (stage);
	for (n = 0; n < 20 && stage->on; n++)
	{
		say (stage, 0, "A ball of 16 cm at 3 m/s");
		show (stage);
	}
	ball = new_solid (stage, LRG_PRIMITIVE_UV_SPHERE, LRG_COMPONENT (lrg_collider_component3d_new_sphere (0.5f)), LRG_DYNAMICS_BODY_DYNAMIC, -0.205f, 1.41f, 0.95f, size, red);
	lrg_rigid_body_component_set_linear_velocity (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (ball, LRG_TYPE_RIGID_BODY_COMPONENT)), speed);
	for (n = 0; n < 100 && stage->on; n++)
	{
		say (stage, 1, "still wrong: the ball does not feel the hair");
		show (stage);
	}
}

static void
run_wall (Stage *stage)
{
	const gfloat to[3] = { -0.10f, 1.50f, 0.0f }, from[3] = { 0.35f, 1.66f, 1.15f }, other[3] = { 0.9f, 1.75f, -0.75f };
	const gfloat size[3] = { 0.1f, 2.4f, 3.0f }, grey[3] = { 0.42f, 0.38f, 0.33f };
	LrgEntity3D *who = new_person (stage, "waves", 0.0f, 0.0f, 0.0f);
	guint        n;

	(void) new_solid (stage, LRG_PRIMITIVE_CUBE, LRG_COMPONENT (lrg_collider_component3d_new_box (0.5f, 0.5f, 0.5f)), LRG_DYNAMICS_BODY_STATIC, -0.55f, 1.2f, 0.0f, size, grey);
	two_views (stage, to, from, other);
	for (n = 0; n < 30; n++)
		step (stage);
	for (n = 0; n < 150 && stage->on; n++)
	{
		const gfloat t = (gfloat) n / 30.0f;

		lrg_entity3d_set_position_xyz (who, -0.31f * (turned (t, 0.5, 0.6) - turned (t, 3.2, 0.7)), 0.0f, 0.0f);
		say (stage, 0, "Back to a wall, and away");
		say (stage, 1, "still wrong: hair pressed flat takes its room to the sides only by its friction");
		show (stage);
	}
}

static void
run_pillow (Stage *stage)
{
	const gfloat         to[3] = { -1.62f, 0.78f, 0.0f }, from[3] = { -2.15f, 1.75f, 0.85f }, other[3] = { -1.55f, 2.15f, -0.45f };
	const gfloat         size[3] = { 2.2f, 0.1f, 1.2f }, wood[3] = { 0.28f, 0.20f, 0.14f }, axis[3] = { 0.0f, 0.0f, 1.0f };
	LrgEntity3D         *who = new_person (stage, "long", 0.0f, 0.0f, 0.0f), *bed = lrg_entity3d_new_with_name ("Pillow");
	LrgCushionComponent *pillow = lrg_cushion_component_new ();
	guint                n;

	lrg_substance_parts_set (lrg_substance_parts_get_default (), "soft", LRG_SUBSTANCE_SWITCH_ON);
	(void) new_solid (stage, LRG_PRIMITIVE_CUBE, LRG_COMPONENT (lrg_collider_component3d_new_box (0.5f, 0.5f, 0.5f)), LRG_DYNAMICS_BODY_STATIC, -1.1f, 0.45f, 0.0f, size, wood);
	g_object_set (pillow, "filling", "seat-foam", "size-x", 0.5f, "size-y", 0.16f, "size-z", 0.75f, "sounds", FALSE, NULL);
	{
		g_autoptr(LrgMeshRendererComponent) cover = lrg_mesh_renderer_component_new ();

		g_object_set (cover, "color-r", 0.62f, "color-g", 0.66f, "color-b", 0.72f, "roughness", 0.9f, NULL);
		lrg_entity3d_add_component (bed, LRG_COMPONENT (cover));
	}
	lrg_entity3d_add_component (bed, LRG_COMPONENT (pillow));
	lrg_entity3d_set_position_xyz (bed, -1.66f, 0.60f, 0.0f);
	lrg_world3d_add_entity (stage->world, bed);
	two_views (stage, to, from, other);
	for (n = 0; n < 200 && stage->on; n++)
	{
		const gfloat t = (gfloat) n / 30.0f, up = 0.50f * (1.0f - turned (t, 0.4, 1.4));
		gfloat       q[4];

		/* on the back, from above */
		lrg_math3d_quat_from_axis_angle (axis, 1.5707963f, q);
		lrg_entity3d_set_rotation (who, q);
		lrg_entity3d_set_position_xyz (who, 0.0f, 0.77f + up, 0.0f);
		say (stage, 0, "Hair spreads on a pillow");
		say (stage, 1, "still wrong: the pillow does not feel the head here");
		show (stage);
	}
	g_object_unref (pillow);
}

static void
run_blanket (Stage *stage)
{
	const gfloat       to[3] = { -0.05f, 1.45f, 0.0f }, from[3] = { 1.0f, 1.75f, 1.15f }, other[3] = { -1.15f, 1.70f, 0.75f }, side[3] = { 1.0f, 0.0f, 0.0f };
	LrgEntity3D       *who = new_person (stage, "curls", 0.0f, 0.0f, 0.0f), *entity = lrg_entity3d_new_with_name ("Blanket");
	LrgClothComponent *sheet = lrg_cloth_component_new ();
	LrgFleshComponent *flesh = lrg_flesh_component_new ();
	gfloat             q[4];
	guint              n;

	lrg_substance_parts_set (lrg_substance_parts_get_default (), "living", LRG_SUBSTANCE_SWITCH_ON);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "flesh", LRG_SUBSTANCE_SWITCH_ON);
	lrg_entity3d_add_component (who, LRG_COMPONENT (flesh));
	g_object_set (sheet, "columns", 41, "rows", 41, "width", 1.0f, "height", 1.0f, "pin-edges", 0, "thickness", 0.012f, "friction", 0.6f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (sheet));
	lrg_math3d_quat_from_axis_angle (side, -1.5707963f, q);
	lrg_entity3d_set_rotation (entity, q);
	lrg_entity3d_set_position_xyz (entity, -0.72f, 2.05f, -0.5f);
	two_views (stage, to, from, other);
	for (n = 0; n < 40; n++)
		step (stage);
	lrg_world3d_add_entity (stage->world, entity);
	for (n = 0; n < 150 && stage->on; n++)
	{
		say (stage, 0, "A blanket falls on hair, and slides off");
		say (stage, 1, "still wrong: some hair comes through as it lands (2 of 100 strands, 71 at first); it lies on a layer of guessed thickness");
		show (stage);
	}
	g_object_unref (sheet);
	g_object_unref (flesh);
}

static const struct
{
	const gchar *name;
	void       (*run) (Stage *stage);
} shots[] =
{
	{ "swing", run }, { "styles", run_styles }, { "close", run_close }, { "hand", run_hand }, { "ball", run_ball }, { "wall", run_wall }, { "pillow", run_pillow }, { "blanket", run_blanket }
};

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
	stage.data = g_getenv ("LRG_EXAMPLE_DATA") != NULL ? g_getenv ("LRG_EXAMPLE_DATA") : g_file_test ("data/coat-water", G_FILE_TEST_IS_DIR) ? "data" : "examples/data";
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
		else if (g_str_equal (argv[k], "--shot") && k + 1 < argc)
			stage.shot = argv[++k];
		else if (g_str_equal (argv[k], "--numbers"))
			stage.numbers = TRUE;
		else
		{
			g_printerr ("strands [--film FILE] [--picture FILE SECOND] [--from S] [--to S] [--numbers]\n        [--shot swing|styles|close|hand|ball|wall|pillow|blanket]\n");
			return 1;
		}
	}
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "coats", LRG_SUBSTANCE_SWITCH_ON);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "strands", LRG_SUBSTANCE_SWITCH_ON);
	if (!stage_open (&stage) || !open_world (&stage))
		return 1;
	for (k = 0; k < (int) G_N_ELEMENTS (shots); k++)
		if (g_strcmp0 (stage.shot != NULL ? stage.shot : "swing", shots[k].name) == 0)
			break;
	if (k == (int) G_N_ELEMENTS (shots))
	{
		g_printerr ("strands: there is no shot \"%s\"\n", stage.shot);
		return 1;
	}
	shots[k].run (&stage);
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
