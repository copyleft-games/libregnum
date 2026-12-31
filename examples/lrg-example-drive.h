/* lrg-example-drive.h - Examples of motor vehicles
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the driving examples share: a level with vehicles, somebody at each
 * wheel, a picture with its words, a film with its sound, and a run without
 * any of them that checks what the film claims.
 *
 * An example fills in an ExampleDriveShow and hands it to example_drive_main().
 * Include it after <libregnum.h>, <graylib.h> and <raylib.h>.
 */

#pragma once

#include "lrg-example-film.h"

#include <math.h>
#include <rlgl.h>

#define DRIVE_STEP (1.0f / 60.0f)

typedef struct
{
	LrgEntity3D              *entity;
	LrgMotorVehicleComponent *motor;
	LrgRigidBodyComponent    *body;
	LrgMotorReading           now;
	gfloat                    m[16];        /* where it is, column by column */
	gfloat                    speed[3];
	gfloat                    turning;      /* rad/s to the right */
	gfloat                    slip;         /* rad that it moves to the right of where it points */
	gfloat                    aside;        /* g */
	gfloat                    before[3];
} ExampleCar;

typedef struct _ExampleDrive ExampleDrive;

typedef struct
{
	const gchar *name;
	const gchar *summary;
	const gchar *level;                             /* below the data folder */
	gdouble      length;                            /* s */
	gsize        size;                              /* of what it keeps for itself */
	void       (*open)  (ExampleDrive *drive);
	void       (*step)  (ExampleDrive *drive);      /* pedals and wheels, before each step */
	void       (*look)  (ExampleDrive *drive, gfloat *eye, gfloat *target, gfloat *fov);
	void       (*write) (ExampleDrive *drive);      /* words on the picture */
	gboolean   (*check) (ExampleDrive *drive);      /* whether what it shows happened */
} ExampleDriveShow;

struct _ExampleDrive
{
	const ExampleDriveShow *show;
	gpointer                own;
	gchar                  *data;           /* folder */
	LrgWorld3D             *world;
	LrgEntity3D            *ear;
	LrgAudioMixer          *mixer;
	Font                    large;
	Font                    small;
	gint                    height;
	guint                   frame;
	gdouble                 time;           /* s of the film */
	gdouble                 clock;          /* s in the level: more, once time is lapsed */
	guint                   lapse;          /* steps of the level for each picture; 1 at first */
	gfloat                  slow;           /* 8: an eighth of the speed, with the fixed step of the world to match; 1 at first */
	gfloat                  paced;          /* the @slow that the world has its steps for */
	gfloat                  usual;          /* s, its fixed step when nothing is slow */
	gboolean                draws;
	/* adds what no part of the level sounds like, set by open(); two channels */
	void                  (*hear) (ExampleDrive *drive, gfloat *samples, guint n_frames);
};

/* Finds a car of the level and gives it a driver, if there are people here. */
static G_GNUC_UNUSED void
example_drive_find (ExampleDrive *drive,
                    ExampleCar   *car,
                    const gchar  *name,
                    const gchar  *who)
{
	car->entity = lrg_world3d_find_by_name (drive->world, name);
	if (car->entity == NULL)
		g_error ("%s: there is no %s in the level", drive->show->name, name);
	car->motor = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (car->entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	car->body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (car->entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	if (drive->draws && who != NULL)
	{
		g_autofree gchar          *path = g_strdup_printf ("%s/../examples/data/life/people/%s.person.yaml", drive->data, who);
		g_autoptr(LrgEntity3D)     entity = lrg_entity3d_new ();
		g_autofree gchar          *label = g_strdup_printf ("driver of %s", name);
		g_autoptr(LrgPersonComponent) person = NULL;

		if (!g_file_test (path, G_FILE_TEST_EXISTS))
			return;
		person = lrg_person_component_new (path);
		lrg_entity3d_set_name (entity, label);
		g_object_set (person, "drives", name, "seat-time", 0.0, NULL);
		(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (person));
		lrg_world3d_add_entity (drive->world, entity);
	}
}

/* What a car does now, after a step. */
static G_GNUC_UNUSED void
example_drive_read (ExampleCar *car)
{
	LrgMotorVehicle *vehicle = lrg_motor_vehicle_component_get_vehicle (car->motor);
	gfloat           spin[3];
	gfloat           ahead = 0.0f;
	gfloat           right = 0.0f;
	gfloat           pull = 0.0f;
	guint            k;

	lrg_entity3d_get_world_matrix (car->entity, car->m);
	lrg_rigid_body_component_get_linear_velocity (car->body, car->speed);
	lrg_rigid_body_component_get_angular_velocity (car->body, spin);
	for (k = 0; k < 3; k++)
	{
		ahead += car->speed[k] * car->m[k];
		right += car->speed[k] * car->m[8 + k];
		pull += (car->speed[k] - car->before[k]) * car->m[8 + k] / DRIVE_STEP;
		car->before[k] = car->speed[k];
	}
	car->turning = -spin[1];
	car->slip = hypotf (ahead, right) > 2.0f ? atan2f (right, ahead) : 0.0f;
	car->aside += 0.1f * (pull / 9.81f - car->aside);
	if (vehicle != NULL)
		lrg_motor_vehicle_read (vehicle, &car->now);
}

/* A point given in the space of a car, in the world. */
static G_GNUC_UNUSED void
example_drive_place (const ExampleCar *car,
                     gfloat            ahead,
                     gfloat            up,
                     gfloat            right,
                     gfloat           *at)
{
	guint k;

	for (k = 0; k < 3; k++)
		at[k] = car->m[k] * ahead + car->m[4 + k] * up + car->m[8 + k] * right + car->m[12 + k];
}

/* Words at a place of a picture of 1920 x 1080. */
static G_GNUC_UNUSED void
example_drive_write (ExampleDrive *drive,
                     gboolean      big,
                     gfloat        x,
                     gfloat        y,
                     Color         color,
                     const gchar  *text)
{
	const gfloat  unit = (gfloat) drive->height / 1080.0f;
	const gfloat  size = (big ? 54.0f : 30.0f) * unit;
	const Font    font = big ? drive->large : drive->small;
	const Vector2 at = { x * unit, y * unit };
	const Vector2 under = { at.x + 2.0f * unit, at.y + 2.0f * unit };

	DrawTextEx (font, text, under, size, 0.0f, (Color) { 0, 0, 0, 190 });
	DrawTextEx (font, text, at, size, 0.0f, color);
}

/* Something dark behind words, so that they are read on anything. */
static G_GNUC_UNUSED void
example_drive_panel (ExampleDrive *drive,
                     gfloat        x,
                     gfloat        y,
                     gfloat        width,
                     gfloat        height)
{
	const gfloat unit = (gfloat) drive->height / 1080.0f;

	DrawRectangleRounded ((Rectangle) { x * unit, y * unit, width * unit, height * unit }, 0.12f, 8, (Color) { 12, 14, 18, 165 });
}

/* A font of this machine with a degree sign in it, or raylib's where there is none. */
static Font
example_drive_font (gint size)
{
	static const gchar *const places[] = {
		"/usr/share/fonts/rsms-inter-vf-fonts/InterVariable.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
		"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf"
	};
	gint  signs[96];
	guint i;

	for (i = 0; i < 95; i++)
		signs[i] = 32 + (gint) i;
	signs[95] = 0xb0;
	for (i = 0; i < G_N_ELEMENTS (places); i++)
		if (g_file_test (places[i], G_FILE_TEST_EXISTS))
			return LoadFontEx (places[i], size, signs, 96);
	return GetFontDefault ();
}

/* The folder with vehicles in it: beside the examples, or here. */
static gchar *
example_drive_data (const gchar *given)
{
	static const gchar *const places[] = { "../data", "data" };
	guint                     i;

	if (given != NULL)
		return g_canonicalize_filename (given, NULL);
	for (i = 0; i < G_N_ELEMENTS (places); i++)
	{
		g_autofree gchar *path = g_build_filename (places[i], "vehicles", NULL);

		if (g_file_test (path, G_FILE_TEST_IS_DIR))
			return g_canonicalize_filename (places[i], NULL);
	}
	return NULL;
}

/* One picture's worth of what is heard. */
static void
example_drive_hear (ExampleDrive *drive,
                    ExampleFilm  *film,
                    gdouble       length)
{
	const guint        want = EXAMPLE_FILM_RATE / 60u;
	const gfloat       fade = (gfloat) CLAMP (MIN (drive->time, length - drive->time) / 0.3, 0.0, 1.0);
	gsize              n = 0;
	g_autofree gfloat *part = lrg_audio_mixer_render (drive->mixer, want, &n);
	g_autofree gfloat *out = g_new0 (gfloat, want * 2u);
	gsize              i;

	for (i = 0; i < want * 2u && i < n; i++)
		out[i] = part[i];
	if (drive->hear != NULL)
		drive->hear (drive, out, want);
	for (i = 0; i < want * 2u; i++)
		out[i] *= fade;
	if (film != NULL)
		example_film_add_sound (film, out, want);
}

/* Takes everything out of a level that is only seen: making the meshes takes a minute. */
static void
example_drive_strip (LrgNode *node)
{
	GPtrArray *children = lrg_node_get_children (node);
	guint      i;

	/* boxes and the like cost nothing, and a panel takes its size from one */
	if (lrg_node_get_visual (node) != NULL && lrg_node_visual_get_kind (lrg_node_get_visual (node)) != LRG_NODE_VISUAL_PRIMITIVE)
		lrg_node_set_visual (node, NULL);
	for (i = 0; children != NULL && i < children->len; i++)
		example_drive_strip ((LrgNode *) g_ptr_array_index (children, i));
}

/* Slow motion is a world that takes smaller steps, not one that waits: without this the
 * same picture stands until a whole step has come together. */
static void
example_drive_pace (ExampleDrive *drive)
{
	const gfloat now = lrg_world3d_get_fixed_step (drive->world);

	if (drive->paced <= 0.0f)
		drive->paced = 1.0f;
	if (drive->slow == drive->paced)
	{
		if (drive->slow <= 1.0f)
			drive->usual = now;
		return;
	}
	if (drive->slow > 1.0f)
		lrg_world3d_set_fixed_step (drive->world, MIN (DRIVE_STEP / drive->slow, drive->usual > 0.0f ? drive->usual : DRIVE_STEP));
	/* a show that has set its own step just now knows better */
	else if (now < drive->usual)
		lrg_world3d_set_fixed_step (drive->world, drive->usual);
	drive->paced = drive->slow;
}

/*
 * example_drive_main:
 *
 * All of a driving example: its options, its level, and one of a film, pictures,
 * a window to look at, or a run that only checks.
 */
static int
example_drive_main (int                     argc,
                    char                  **argv,
                    const ExampleDriveShow *show)
{
	g_autoptr(GOptionContext)      context = g_option_context_new (NULL);
	g_autoptr(GError)              error = NULL;
	g_autofree gchar              *film_path = NULL;
	g_autofree gchar              *shot = NULL;
	g_autofree gchar              *given = NULL;
	g_autofree gchar              *level_path = NULL;
	g_autofree gchar              *cars = NULL;
	g_autofree gchar              *text = NULL;
	g_autoptr(GrlWindow)           window = NULL;
	g_autoptr(GrlRenderTexture)    canvas = NULL;
	g_autoptr(LrgWorld3DRenderer)  renderer = NULL;
	g_autoptr(LrgLevel)            level = NULL;
	ExampleFilm                   *film = NULL;
	ExampleDrive                   drive;
	LrgAirSoundComponent          *air = NULL;
	gdouble                        from = 0.0;
	gdouble                        until = 0.0;
	gint                           width = 1920;
	gint                           height = 1080;
	gint                           frames = 0;
	gboolean                       license = FALSE;
	gboolean                       mute = FALSE;
	gboolean                       test = FALSE;
	gboolean                       good = TRUE;
	guint                          last, k;
	gfloat                         seen[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };     /* from where, and which way */
	const GOptionEntry             entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film_path, "Write a film with its sound", "FILE.mp4" },
		{ "mute", 0, 0, G_OPTION_ARG_NONE, &mute, "A film without sound", NULL },
		{ "screenshot", 0, 0, G_OPTION_ARG_FILENAME, &shot, "Write the last picture", "FILE.png" },
		{ "frames", 0, 0, G_OPTION_ARG_INT, &frames, "End after so many pictures", "N" },
		{ "from", 0, 0, G_OPTION_ARG_DOUBLE, &from, "Begin the film there", "SECONDS" },
		{ "until", 0, 0, G_OPTION_ARG_DOUBLE, &until, "And end it there", "SECONDS" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of the picture (1920)", "PIXELS" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of the picture (1080)", "PIXELS" },
		{ "data", 0, 0, G_OPTION_ARG_FILENAME, &given, "The folder that has vehicles/ in it", "FOLDER" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &test, "Drive without a picture and check what happened", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		G_OPTION_ENTRY_NULL
	};

	memset (&drive, 0, sizeof drive);
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_summary (context, show->summary);
	text = g_strdup_printf ("Examples:\n  %s\n  %s --film /tmp/%s.mp4\n  %s --screenshot shot.png --frames 600\n  %s --self-test\n",
	                        show->name, show->name, show->name, show->name, show->name);
	g_option_context_set_description (context, text);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("%s: %s\n", show->name, error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s - an example of libregnum\nCopyright 2026 Zach Podbielniak\n\n"
		         "This program is free software: you can redistribute it and/or modify\n"
		         "it under the terms of the GNU Affero General Public License as published by\n"
		         "the Free Software Foundation, either version 3 of the License, or\n"
		         "(at your option) any later version.\n", show->name);
		return 0;
	}
	drive.show = show;
	drive.data = example_drive_data (given);
	if (drive.data == NULL)
	{
		g_printerr ("%s: no vehicles here; run it in examples/ or name the folder with --data\n", show->name);
		return 1;
	}
	cars = g_build_filename (drive.data, "vehicles", NULL);
	(void) g_setenv ("LRG_VEHICLE_PATH", cars, FALSE);
	drive.draws = !test;
	drive.height = CLAMP (height, 64, 4320);
	width = CLAMP (width, 64, 7680);
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("%s: %s\n", show->name, error->message);
		return 1;
	}
	SetTraceLogLevel (LOG_WARNING);
	if (drive.draws)
	{
		if (film_path != NULL || shot != NULL)
			window = example_film_window (show->name);
		else
		{
			window = grl_window_new (width, drive.height, show->name);
			grl_window_set_target_fps (window, 60);
		}
		if (window == NULL || !IsWindowReady ())
		{
			g_printerr ("%s: nothing to draw on\n", show->name);
			return 1;
		}
		drive.large = example_drive_font (drive.height * 76 / 1080);
		drive.small = example_drive_font (drive.height * 40 / 1080);
		SetTextureFilter (drive.large.texture, TEXTURE_FILTER_BILINEAR);
		SetTextureFilter (drive.small.texture, TEXTURE_FILTER_BILINEAR);
	}
	drive.world = lrg_world3d_new ();
	level_path = g_build_filename (drive.data, show->level, NULL);
	{
		g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();

		level = lrg_level_serializer_load_from_file (serializer, level_path, &error);
		if (level != NULL && test)
		{
			lrg_level_set_environment (level, NULL);
			example_drive_strip (lrg_level_get_root (level));
		}
		if (level != NULL && !lrg_level_instantiate_3d_with_base_dir (level, drive.world, NULL, drive.data, &error))
			g_clear_object (&level);
	}
	if (level == NULL)
	{
		g_printerr ("%s: %s\n", show->name, error->message);
		return 1;
	}
	(void) lrg_world3d_ensure_physics (drive.world);
	/* nobody listens to a test, nor to pictures */
	if ((test || film_path == NULL || mute) && lrg_world3d_find_by_name (drive.world, "Air") != NULL
	    && (test || shot != NULL || film_path != NULL))
		lrg_world3d_remove_entity (drive.world, lrg_world3d_find_by_name (drive.world, "Air"));
	{
		g_autoptr(LrgEntity3D) ear = lrg_entity3d_new ();

		lrg_entity3d_set_name (ear, "Ears");
		lrg_world3d_add_entity (drive.world, ear);
		drive.ear = ear;
		lrg_world3d_set_audio_listener (drive.world, ear);
	}
	if (film_path != NULL && !mute && lrg_world3d_find_by_name (drive.world, "Air") != NULL)
	{
		air = (LrgAirSoundComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (drive.world, "Air"), LRG_TYPE_AIR_SOUND_COMPONENT);
		drive.mixer = lrg_audio_mixer_new (EXAMPLE_FILM_RATE, 2);
		lrg_air_sound_component_set_mixer (air, drive.mixer);
	}
	drive.own = g_malloc0 (show->size);
	show->open (&drive);
	if (drive.draws)
	{
		renderer = lrg_world3d_renderer_new ();
		lrg_world3d_renderer_set_base_dir (renderer, drive.data);
	}
	if (film_path != NULL)
	{
		film = example_film_open (film_path, width, drive.height, 60, &error);
		if (film == NULL)
		{
			g_printerr ("%s: %s\n", show->name, error->message);
			return 1;
		}
	}
	else if (shot != NULL)
		canvas = grl_render_texture_new (width, drive.height);
	last = (guint) ((until > 0.0 ? MIN (until, show->length) : show->length) * 60.0);
	if (frames > 0)
		last = MIN (last, (guint) frames);
	for (drive.frame = 0; drive.frame < last && good; drive.frame++)
	{
		const gboolean     shown = drive.draws && drive.time >= from && (shot == NULL || film != NULL || drive.frame + 40u >= last);
		GrlRenderTexture  *on = film != NULL ? film->canvas : canvas;
		gfloat             eye[3] = { 0.0f, 2.0f, 8.0f };
		gfloat             target[3] = { 0.0f, 1.0f, 0.0f };
		gfloat             fov = 50.0f;

		if (window != NULL && film == NULL && shot == NULL && grl_window_should_close (window))
			break;
		drive.lapse = MAX (drive.lapse, 1u);
		drive.slow = MAX (drive.slow, 1.0f);
		for (k = 0; k == 0 || k < drive.lapse; k++)
		{
			show->step (&drive);
			example_drive_pace (&drive);
			lrg_world3d_step (drive.world, DRIVE_STEP / drive.slow);
			drive.clock += DRIVE_STEP / drive.slow;
		}
		drive.time += DRIVE_STEP;
		show->look (&drive, eye, target, &fov);
		{
			const gfloat way[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
			const gfloat turn[3] = { atan2f (way[1], hypotf (way[0], way[2])), atan2f (-way[0], -way[2]), 0.0f };

			lrg_entity3d_set_position (drive.ear, eye);
			lrg_entity3d_set_rotation_euler (drive.ear, turn);
		}
		if (drive.mixer != NULL)
			example_drive_hear (&drive, drive.time >= from ? film : NULL, last / 60.0);
		if (!shown)
			continue;
		{
			g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();

			lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
			lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
			lrg_camera3d_set_fovy (camera, fov);
			{
				/* another view, not the same one a little further: nothing of the picture before
				 * goes on, least of all how bright it was */
				const gfloat way[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
				const gfloat long_way = MAX (sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), 1e-6f);
				const gfloat jump = hypotf (hypotf (eye[0] - seen[0], eye[1] - seen[1]), eye[2] - seen[2]);
				const gfloat same = (way[0] * seen[3] + way[1] * seen[4] + way[2] * seen[5]) / long_way;

				if (jump > 1.5f || same < 0.94f)
					lrg_world3d_renderer_reset_history (renderer);
				for (k = 0; k < 3u; k++)
				{
					seen[k] = eye[k];
					seen[k + 3u] = way[k] / long_way;
				}
			}
			grl_window_begin_drawing (window);
			lrg_world3d_renderer_render (renderer, drive.world, camera, on, on != NULL ? 0 : width, on != NULL ? 0 : drive.height);
			rlDrawRenderBatchActive ();
			if (on != NULL)
				grl_render_texture_begin (on);
			show->write (&drive);
			rlDrawRenderBatchActive ();
			if (on != NULL)
				grl_render_texture_end (on);
			if (film != NULL)
				good = example_film_add_picture (film, &error);
			grl_window_end_drawing (window);
		}
	}
	if (good && shot != NULL)
		good = example_film_save_picture (film != NULL ? film->canvas : canvas, shot);
	if (film != NULL)
		good = example_film_close (film, good ? &error : NULL) && good;
	if (!good)
		g_printerr ("%s: %s\n", show->name, error != NULL ? error->message : "cannot write the picture");
	if (test)
	{
		good = show->check (&drive);
		g_print ("%s: %s\n", show->name, good ? "passed" : "FAILED");
	}
	if (renderer != NULL)
		lrg_world3d_renderer_release (renderer);
	g_clear_object (&drive.world);
	g_clear_object (&drive.mixer);
	g_free (drive.own);
	g_free (drive.data);
	return good ? 0 : 1;
}
