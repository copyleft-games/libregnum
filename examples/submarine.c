/* submarine.c - a small submarine goes too deep, on libregnum
 *
 * Copyright 2026 Zach Podbielniak
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * data/depth/submarine.rlevel is 26 tons of mild steel.  Its crew lets water into
 * the trim tank.  In one film they stop it in time: a weld of the aft cabin cracks,
 * the cabin fills behind a hatch that holds, they blow the tanks and come up.  In
 * the other (--lost) nobody stops it: the walls bow, cracks run, and it is over in
 * hundredths of a second, which is then shown once more, slowly.  This program
 * turns the valves; what creaks and leaks, how fast it sinks and what becomes of it
 * is worked out.  Between the scenes time goes on unseen, step by step as well.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define RATE  48000u
#define STEP  (1.0 / 60.0)
#define LOUD  120.0            /* dB of a full sample, the same in all scenes */
#define WIDE  200.0            /* of the mixer, far from where anything is bent */

static const gchar license_text[] =
	"submarine - a small submarine goes too deep\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

/* What the film shows, and from when on in the life of the boat. */
typedef struct
{
	gdouble      from;             /* s since it began to sink; of @last: until it gives way */
	gdouble      length;           /* of the film */
	gboolean     inside;           /* places in the boat, or beside it and not turned with it */
	gfloat       eye[2][3];
	gfloat       target[2][3];
	gfloat       fov;
	const gchar *text;
	gboolean     last;             /* it goes by the end of the boat */
	gboolean     slow;             /* once more, slowly */
	gboolean     above;            /* heights are those above the sea */
	gfloat       dark;             /* a picture that ends in black, s */
} Scene;

static const Scene saved_scenes[] = {
	{ 8.0, 7.0, FALSE, { { -6.5f, 1.2f, -7.5f }, { -7.0f, 2.2f, -5.5f } }, { { 0.0f, 0.0f, -0.6f }, { 0.0f, 0.0f, 0.0f } }, 50.0f,
	  "The trim tank takes in water", FALSE, FALSE, FALSE, 0.0f },
	{ 203.0, 9.0, TRUE, { { -0.15f, 0.20f, 2.75f }, { -0.12f, 0.16f, 2.60f } }, { { -0.10f, 0.10f, 0.4f }, { -0.02f, 0.22f, 1.00f } }, 72.0f,
	  "The steel gives a little", FALSE, FALSE, FALSE, 0.0f },
	{ 215.0, 12.0, TRUE, { { -0.28f, 0.12f, 1.12f }, { -0.24f, 0.15f, 1.06f } }, { { 0.42f, 0.66f, 0.40f }, { 0.44f, 0.62f, 0.42f } }, 66.0f,
	  "A weld has cracked", FALSE, FALSE, FALSE, 0.0f },
	{ 232.0, 7.0, TRUE, { { -0.22f, 0.34f, -1.72f }, { -0.18f, 0.30f, -1.38f } }, { { 0.02f, 0.0f, 0.0f }, { 0.02f, 0.0f, 0.0f } }, 66.0f,
	  "The hatch holds", FALSE, FALSE, FALSE, 0.0f },
	{ 243.0, 9.0, FALSE, { { 7.0f, 0.4f, 3.0f }, { 6.6f, -1.8f, 3.8f } }, { { 0.0f, 0.0f, 0.6f }, { 0.0f, 0.4f, 0.4f } }, 50.0f,
	  "Compressed air into the tanks, full ahead", FALSE, FALSE, FALSE, 0.0f },
	{ 300.0, 9.0, TRUE, { { -0.18f, 0.40f, 2.72f }, { -0.14f, 0.42f, 2.60f } }, { { 0.05f, -0.15f, 0.6f }, { 0.08f, -0.18f, 0.6f } }, 74.0f,
	  "A ton of the sea is in it", FALSE, FALSE, FALSE, 0.0f },
	{ 354.0, 17.0, FALSE, { { -8.6f, 2.3f, -7.5f }, { -7.6f, 1.9f, -6.2f } }, { { 0.0f, 0.3f, 0.0f }, { 0.0f, 0.5f, -0.3f } }, 48.0f,
	  "Up", FALSE, FALSE, TRUE, 0.0f }
};

static const Scene lost_scenes[] = {
	{ 170.0, 7.0, FALSE, { { -6.0f, 0.9f, -6.8f }, { -6.4f, 1.6f, -5.0f } }, { { 0.0f, 0.0f, -0.6f }, { 0.0f, 0.0f, 0.0f } }, 50.0f,
	  "Nobody stops it", FALSE, FALSE, FALSE, 0.0f },
	{ 200.0, 10.0, TRUE, { { -0.15f, 0.20f, 2.75f }, { -0.12f, 0.16f, 2.60f } }, { { -0.10f, 0.10f, 0.4f }, { -0.02f, 0.22f, 1.00f } }, 72.0f,
	  "The walls come nearer: the string was taut", FALSE, FALSE, FALSE, 0.0f },
	{ 221.5, 10.5, TRUE, { { -0.28f, 0.12f, 1.12f }, { -0.24f, 0.15f, 1.06f } }, { { 0.42f, 0.66f, 0.40f }, { 0.44f, 0.62f, 0.42f } }, 66.0f,
	  "A crack in a weld", FALSE, FALSE, FALSE, 0.0f },
	{ 6.8, 10.5, TRUE, { { 0.05f, 0.22f, 0.28f }, { 0.02f, 0.24f, 0.36f } }, { { -0.12f, 0.10f, 2.4f }, { -0.15f, 0.12f, 2.4f } }, 80.0f,
	  "The more of them, the faster it goes", TRUE, FALSE, FALSE, 0.0f },
	{ 0.5, 11.0, FALSE, { { 10000.0f, 20.0f, 0.0f }, { 10000.0f, 20.0f, 0.0f } }, { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } }, 50.0f,
	  "Ten kilometres away, in the sea", TRUE, FALSE, FALSE, 0.0f },
	{ 0.02, 24.0, FALSE, { { -5.6f, 1.0f, 2.6f }, { -5.9f, 0.7f, 1.4f } }, { { 0.0f, 0.0f, 0.9f }, { 0.0f, 0.0f, 0.3f } }, 50.0f,
	  "", TRUE, TRUE, FALSE, 2.0f }
};

typedef struct
{
	LrgWorld3D         *world;
	LrgLevel           *level;
	LrgEntity3D        *ship;
	LrgHullComponent   *home;
	LrgVesselComponent *vessel;
	LrgEntity3D        *ear;
	LrgAudioMixer      *mixer;         /* of a film; NULL live */
	gdouble             time;
	gboolean            stopped;
	gboolean            blown;
	gboolean            helm;          /* somebody else steers */
	guint               creaks;
	guint               leaks;
	gboolean            folded;
	gboolean            lost;          /* nobody stops it */
	gdouble             end;           /* when a shell gave way */
	gdouble             lasts;         /* and how long until its walls meet */
	gdouble             warned;
	gfloat              place[3];      /* where it was then */
	gdouble             light;         /* that the sky was made for */
	/* lamps that swing: angle and speed, across and along, fore and aft */
	gdouble             swing[2][4];
	gfloat              velocity[3];
	gdouble             shaken;
	LrgEntity3D        *lamps[2];      /* of whoever films */
	LrgEntity3D        *snow;
	LrgEntity3D        *water;         /* the surface, seen from above */
	gboolean            day;           /* the camera is above it */
} Boat;

static LrgComponent *
part_of (Boat        *boat,
         const gchar *name,
         GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (boat->world, name);

	return entity != NULL ? lrg_entity3d_get_component (entity, type) : NULL;
}

static void
on_event (LrgHullComponent   *home,
          const LrgHullEvent *event,
          Boat               *boat)
{
	static const gchar *const words[] = { "", "", "", "water comes in", "a wall tears", "the hull falls in", "a room is full", "a crack runs", "layers part", "the hatch is jammed" };
	LrgVesselGauges           g;

	(void) home;
	/* what is heard is felt as well */
	boat->shaken += event->kind <= LRG_HULL_EVENT_GROAN ? 0.02 : event->kind == LRG_HULL_EVENT_CRACK ? 0.5 : 0.1;
	if (event->kind <= LRG_HULL_EVENT_GROAN)
	{
		boat->creaks++;
		return;
	}
	if (event->kind == LRG_HULL_EVENT_LEAK)
		boat->leaks++;
	(void) lrg_vessel_component_get_gauges (boat->vessel, &g);
	g_print ("%6.1f s, %5.1f m, wall %u at %.2f %.2f %.2f: %s\n", boat->time, g.depth, event->part, event->position[0], event->position[1], event->position[2],
	         words[MIN ((guint) event->kind, G_N_ELEMENTS (words) - 1u)]);
	if (event->kind == LRG_HULL_EVENT_IMPLODE && !boat->folded)
	{
		boat->folded = TRUE;
		boat->end = boat->time;
		boat->lasts = event->duration;
		boat->warned = event->warning;
		lrg_entity3d_get_world_position (boat->ship, boat->place);
		g_print ("        its walls meet after %.1f ms; there were signs for %.0f s\n", 1e3 * event->duration, event->warning);
	}
}

/* The lamps of whoever films outside, and what drifts in the sea. */
static void
make_lamps (Boat *boat)
{
	g_autoptr(LrgMeshData) flakes = lrg_mesh_data_new ();
	g_autoptr(GRand)       luck = g_rand_new_with_seed (4);
	guint                  i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgLightComponent) light = lrg_light_component_new_with_kind (LRG_LIGHT3D_SPOT);

		boat->lamps[i] = lrg_entity3d_new_with_name (i == 0 ? "Left lamp" : "Right lamp");
		g_object_set (light, "intensity", 0.0f, "range", 26.0f, "cast-shadows", i == 0, NULL);
		lrg_entity3d_add_component (boat->lamps[i], LRG_COMPONENT (light));
		lrg_world3d_add_entity (boat->world, boat->lamps[i]);
	}
	{
		g_autoptr(LrgWaterComponent) sea = lrg_water_component_new ();

		g_object_set (sea, "body-path", g_file_test ("data/depth/submarine/sea.rwater", G_FILE_TEST_EXISTS) ? "data/depth/submarine/sea.rwater"
		                                                                                                    : "examples/data/depth/submarine/sea.rwater",
		              "environment-reflection", 1.0f, "ripple-strength", 0.10f, "ripple-size", 3.0f, "roughness", 0.05f, "marched-reflection", TRUE, NULL);
		boat->water = lrg_entity3d_new_with_name ("Surface");
		lrg_entity3d_add_component (boat->water, LRG_COMPONENT (sea));
		lrg_entity3d_set_visible (boat->water, FALSE);
		lrg_world3d_add_entity (boat->world, boat->water);
	}
	/* 12 m of the sea, eight times, which goes on the same way on all sides */
	for (i = 0; i < 1500u; i++)
	{
		const gfloat q[3] = { (gfloat) g_rand_double_range (luck, -12.0, 0.0), (gfloat) g_rand_double_range (luck, -12.0, 0.0), (gfloat) g_rand_double_range (luck, -12.0, 0.0) };
		const gfloat f = (gfloat) (0.0012 + 0.0032 * pow (g_rand_double (luck), 4.0));
		guint        copy;

		for (copy = 0; copy < 8; copy++)
		{
			const gfloat p[3] = { q[0] + (copy & 1u ? 12.0f : 0.0f), q[1] + (copy & 2u ? 12.0f : 0.0f), q[2] + (copy & 4u ? 12.0f : 0.0f) };
			const guint  at = lrg_mesh_data_add_vertex (flakes, p[0] - f, p[1], p[2] + 0.3f * f);

			(void) lrg_mesh_data_add_vertex (flakes, p[0] + f, p[1] + 0.4f * f, p[2] - 0.5f * f);
			(void) lrg_mesh_data_add_vertex (flakes, p[0] + 0.2f * f, p[1] + f, p[2] + f);
			(void) lrg_mesh_data_add_vertex (flakes, p[0], p[1] - f, p[2] - 0.6f * f);
			lrg_mesh_data_add_quad (flakes, at, at + 1u, at + 2u, at + 3u);
		}
	}
	lrg_mesh_data_compute_normals (flakes, 10.0f);
	{
		g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new_mesh_data (flakes);

		g_object_set (mesh, "roughness", 0.9f, "double-sided", TRUE, "cast-shadows", FALSE, NULL);
		lrg_mesh_renderer_component_set_color (mesh, 0.55f, 0.62f, 0.58f, 1.0f);
		boat->snow = lrg_entity3d_new_with_name ("What drifts");
		lrg_entity3d_add_component (boat->snow, LRG_COMPONENT (mesh));
		lrg_world3d_add_entity (boat->world, boat->snow);
	}
}

static void
turn_thing (Boat        *boat,
            const gchar *name,
            gfloat       x,
            gfloat       z)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (boat->world, name);
	const gfloat turn[3] = { x, 0.0f, z };

	if (entity != NULL)
		lrg_entity3d_set_rotation_euler (entity, turn);
}

/* Lamps on their hooks and the needles of the gauges.  A lamp is a pendulum of 20 cm
 * in a room that is pushed about. */
static void
move_things (Boat   *boat,
             gdouble dt)
{
	static const gchar *const names[] = { "Lamp aft", "Lamp fore" };
	LrgVesselGauges           g;
	LrgHullRoomState          aft;
	gfloat                    m[16];
	guint                     i;
	guint                     k;

	if (!lrg_vessel_component_get_gauges (boat->vessel, &g))
		return;
	lrg_entity3d_get_world_matrix (boat->ship, m);
	/* the way down as the boat sees it */
	for (i = 0; i < 2; i++)
	{
		gdouble *s = boat->swing[i];
		guint    round;

		for (round = 0; round < 4; round++)
			for (k = 0; k < 2; k++)
			{
				const gdouble rest = k == 0 ? asin (CLAMP (m[1], -1.0f, 1.0f)) : -asin (CLAMP (m[9], -1.0f, 1.0f));
				const gdouble h = MIN (dt, 0.05) * 0.25;

				s[2 + k] += (-9.81 / 0.2 * sin (s[k] + rest) - 0.5 * s[2 + k] + 9.0 * boat->shaken * sin (17.0 * boat->time + 2.0 * k + i)) * h;
				s[k] += s[2 + k] * h;
			}
		turn_thing (boat, names[i], (gfloat) s[1], (gfloat) s[0]);
	}
	boat->shaken *= exp (-dt / 0.25);
	(void) lrg_hull_room_component_get_state (LRG_HULL_ROOM_COMPONENT (part_of (boat, "Aft cabin", LRG_TYPE_HULL_ROOM_COMPONENT)), &aft);
	{
		/* from 7 to 5 o'clock: 200 m, 1.2 of the load, 3 bar */
		static const gchar *const needles[] = { "Needle depth", "Needle load", "Needle air" };
		const gdouble             shows[3] = { g.depth / 200.0, g.load / 1.2, 1e-5 * aft.air.pressure / 3.0 };

		for (i = 0; i < 3; i++)
			turn_thing (boat, needles[i], (gfloat) ((-135.0 + 270.0 * CLAMP (shows[i], 0.0, 1.02)) * G_PI / -180.0), -0.12f);
	}
	turn_thing (boat, "Screw", 0.0f, (gfloat) fmod (boat->time * 9.0 * CLAMP (g.speed + 0.05, 0.0, 1.0), 2.0 * G_PI));
	/* where walls have met there is no light, and nothing that was in it */
	if (boat->folded && boat->time > boat->end + 0.3 * boat->lasts)
		for (i = 0; i < 2; i++)
		{
			LrgEntity3D *things = lrg_world3d_find_by_name (boat->world, i == 0 ? "Things aft" : "Things fore");

			if (things != NULL && lrg_entity3d_get_active (things))
				lrg_entity3d_set_active (things, FALSE);
		}
}

static gboolean
open_boat (Boat         *boat,
           const gchar  *path,
           gboolean      film,
           gboolean      lost,
           gboolean      mute,
           GError      **error)
{
	g_autoptr(LrgAirSoundComponent) sound = lrg_air_sound_component_new ();
	g_autoptr(LrgEntity3D)          player = lrg_entity3d_new_with_name ("What is heard");
	const gfloat                    at[3] = { 0.0f, -20.0f, 0.0f };

	memset (boat, 0, sizeof *boat);
	boat->light = -1.0;
	boat->lost = lost;
	boat->world = lrg_world3d_new ();
	boat->level = lrg_level_load_world3d (path, boat->world, error);
	if (boat->level == NULL)
		return FALSE;
	boat->ship = lrg_world3d_find_by_name (boat->world, "Submarine");
	if (boat->ship != NULL)
	{
		boat->home = LRG_HULL_COMPONENT (lrg_entity3d_get_component (boat->ship, LRG_TYPE_HULL_COMPONENT));
		boat->vessel = LRG_VESSEL_COMPONENT (lrg_entity3d_get_component (boat->ship, LRG_TYPE_VESSEL_COMPONENT));
	}
	if (boat->home == NULL || boat->vessel == NULL || part_of (boat, "Trim tank", LRG_TYPE_HULL_ROOM_COMPONENT) == NULL
	    || part_of (boat, "Aft cabin", LRG_TYPE_HULL_ROOM_COMPONENT) == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s needs a Submarine with a Trim tank and an Aft cabin", path);
		return FALSE;
	}
	lrg_entity3d_set_position (boat->ship, at);
	/* a film is the same each time */
	g_object_set (boat->home, "background", !film, NULL);
	boat->ear = lrg_entity3d_new_with_name ("Ears");
	lrg_world3d_add_entity (boat->world, boat->ear);
	lrg_world3d_set_audio_listener (boat->world, boat->ear);
	g_object_set (sound, "full-scale", (gfloat) (film ? WIDE : LOUD), NULL);
	lrg_entity3d_add_component (player, LRG_COMPONENT (sound));
	lrg_world3d_add_entity (boat->world, player);
	g_object_set (boat->home, "sound", !mute, NULL);
	if (film && !mute)
	{
		boat->mixer = lrg_audio_mixer_new (RATE, 2);
		lrg_air_sound_component_set_mixer (sound, boat->mixer);
	}
	lrg_world3d_step (boat->world, (gfloat) STEP);
	(void) lrg_hull_component_prepare (boat->home);
	g_signal_connect (boat->home, "event", G_CALLBACK (on_event), boat);
	make_lamps (boat);
	return TRUE;
}

static void
close_boat (Boat *boat)
{
	g_clear_object (&boat->ear);
	g_clear_object (&boat->world);
	g_clear_object (&boat->level);
	g_clear_object (&boat->mixer);
}

/* What the crew does. */
static void
crew (Boat *boat)
{
	LrgHullRoomState aft;
	LrgVesselGauges  g;

	if (boat->helm || !lrg_vessel_component_get_gauges (boat->vessel, &g))
		return;
	(void) lrg_hull_room_component_get_state (LRG_HULL_ROOM_COMPONENT (part_of (boat, "Aft cabin", LRG_TYPE_HULL_ROOM_COMPONENT)), &aft);
	if (boat->time == 0.0)
		g_object_set (part_of (boat, "Trim tank", LRG_TYPE_HULL_ROOM_COMPONENT), "pump", -1.0f, NULL);
	if (boat->lost)
		return;
	if (!boat->stopped && g.depth > 108.0)
	{
		boat->stopped = TRUE;
		g_object_set (part_of (boat, "Trim tank", LRG_TYPE_HULL_ROOM_COMPONENT), "pump", 1.0f, NULL);
		g_print ("%6.1f s, %5.1f m: the trim pump runs the other way\n", boat->time, g.depth);
	}
	if (!boat->blown && aft.water > 26.0)
	{
		boat->blown = TRUE;
		g_object_set (boat->vessel, "ballast", -1.0f, "throttle", 1.0f, NULL);
		g_object_set (part_of (boat, "Aft cabin", LRG_TYPE_HULL_ROOM_COMPONENT), "pump", 1.0f, NULL);
		g_print ("%6.1f s, %5.1f m: %.0f kg of water aft; they blow the tanks\n", boat->time, g.depth, aft.water);
	}
}

static void
step (Boat   *boat,
      gdouble dt)
{
	crew (boat);
	lrg_world3d_step (boat->world, (gfloat) dt);
	boat->time += dt;
	move_things (boat, dt);
}

/* Where somebody is who looks, and hears, from a scene. */
static void
place_camera (Boat        *boat,
              const Scene *scene,
              gdouble      since,
              gfloat      *eye,
              gfloat      *target)
{
	const gdouble x = CLAMP (since / scene->length, 0.0, 1.0);
	const gfloat  f = (gfloat) (x * x * (3.0 - 2.0 * x));
	gfloat        m[16];
	guint         k;

	for (k = 0; k < 3; k++)
	{
		eye[k] = scene->eye[0][k] + f * (scene->eye[1][k] - scene->eye[0][k]);
		target[k] = scene->target[0][k] + f * (scene->target[1][k] - scene->target[0][k]);
	}
	if (scene->inside)
	{
		lrg_entity3d_transform_point (boat->ship, eye, eye);
		lrg_entity3d_transform_point (boat->ship, target, target);
	}
	else
	{
		/* whoever films stays when it is lost, and looks after it */
		const gdouble gone = boat->folded ? boat->time - boat->end : 0.0;
		const gfloat  after = (gfloat) (0.45 * (1.0 - exp (-MAX (gone - 0.5, 0.0) / 1.5)));

		lrg_entity3d_get_world_matrix (boat->ship, m);
		for (k = 0; k < 3; k++)
		{
			const gfloat at = boat->folded ? boat->place[k] : m[12 + k];

			/* a camera above the sea stays there */
			if (scene->above && k == 1)
				continue;
			eye[k] += at;
			target[k] += at + (boat->folded ? after * (m[12 + k] - at) : 0.0f);
		}
	}
	lrg_entity3d_set_position (boat->ear, eye);
}

/* A sixtieth of a second of the sound. */
static void
hear (Boat   *boat,
      GArray *sound,
      gdouble fade)
{
	gsize              n = 0;
	g_autofree gfloat *part = lrg_audio_mixer_render (boat->mixer, RATE / 60u, &n);
	const guint        at = sound->len;
	const gdouble      gain = pow (10.0, 0.05 * (WIDE - LOUD)) * fade;
	guint              i;

	g_array_set_size (sound, at + RATE / 60u * 2u);
	for (i = 0; i < RATE / 60u * 2u && i < n; i++)
		g_array_index (sound, gfloat, at + i) = (gfloat) (gain * part[i]);
}

static gboolean
save_sound (const gchar  *path,
            GArray       *sound,
            GError      **error)
{
	g_autoptr(LrgWaveData) wave = NULL;
	gfloat                *x = (gfloat *) (gpointer) sound->data;
	gfloat                 most = 0.0f;
	guint                  cut = 0;
	guint                  i;

	for (i = 0; i < sound->len; i++)
	{
		most = MAX (most, fabsf (x[i]));
		cut += fabsf (x[i]) > 1.0f;
		x[i] = CLAMP (x[i], -1.0f, 1.0f);
	}
	g_print ("sound: a full sample is %.0f dB, the largest is %.1f dB of it, %u are cut off\n", LOUD, 20.0 * log10 (MAX (most, 1e-9f)), cut);
	wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) sound->data, (gsize) sound->len * sizeof (gfloat));
	if (wave == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "No sound");
		return FALSE;
	}
	return lrg_wave_data_export_wav (wave, path, error);
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

static Font
load_font (const gchar *path,
           gint         size)
{
	static const gchar *const places[] = {
		"/usr/share/fonts/rsms-inter-vf-fonts/InterVariable.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
		"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf",
		"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"
	};
	Font  font = GetFontDefault ();
	guint i;

	for (i = 0; path == NULL && i < G_N_ELEMENTS (places); i++)
		if (g_file_test (places[i], G_FILE_TEST_EXISTS))
			path = places[i];
	if (path != NULL)
		font = LoadFontEx (path, size, NULL, 0);
	SetTextureFilter (font.texture, TEXTURE_FILTER_BILINEAR);
	return font;
}

/* Whether there is nothing to be seen: for those who were in it, and for whoever is
 * too far away. */
static gboolean
is_dark (const Boat  *boat,
         const Scene *scene)
{
	return scene->last && !scene->slow && ((scene->inside && boat->folded) || fabsf (scene->eye[0][0]) > 500.0f);
}

/* What stands on a black picture. */
static void
write_dark (const Boat  *boat,
            const Scene *scene,
            Font         small,
            gint         width,
            gint         height)
{
	const gfloat  unit = (gfloat) height / 1080.0f;
	const gdouble gone = boat->folded ? boat->time - boat->end : 0.0;
	gchar         line[160];
	Vector2       size;

	DrawRectangle (0, 0, width, height, BLACK);
	if (scene->inside)
	{
		if (gone < 1.5)
			return;
		g_snprintf (line, sizeof line, "It took %.0f ms.  There had been signs for %.0f s", 1e3 * boat->lasts, boat->warned);
	}
	else if (boat->folded)
		g_snprintf (line, sizeof line, "%s: %.1f s", scene->text, gone);
	else
		g_snprintf (line, sizeof line, "%s", scene->text);
	size = MeasureTextEx (small, line, 32.0f * unit, 0.0f);
	DrawTextEx (small, line, (Vector2) { 0.5f * ((gfloat) width - size.x), 0.5f * (gfloat) height }, 32.0f * unit, 0.0f, (Color) { 150, 160, 160, 255 });
}

/* The instruments, and what is going on. */
static void
write_gauges (Boat        *boat,
              const Scene *scene,
              gdouble      since,
              Font         large,
              Font         small,
              gint         width,
              gint         height)
{
	const gfloat     unit = (gfloat) height / 1080.0f;
	const Color      white = { 240, 244, 242, 255 };
	const Color      grey = { 190, 204, 204, 255 };
	const Color      red = { 255, 120, 90, 255 };
	const gfloat     left = 64.0f * unit;
	LrgHullRoomState aft;
	LrgVesselGauges  g;
	gchar            line[200];
	Vector2          size;

	if (!lrg_vessel_component_get_gauges (boat->vessel, &g))
		return;
	(void) lrg_hull_room_component_get_state (LRG_HULL_ROOM_COMPONENT (part_of (boat, "Aft cabin", LRG_TYPE_HULL_ROOM_COMPONENT)), &aft);
	DrawRectangleGradientV (0, height - (gint) (210.0f * unit), width, (gint) (210.0f * unit), (Color) { 0, 0, 0, 0 }, (Color) { 0, 0, 0, 190 });
	if (scene->slow)
	{
		const gdouble gone = MAX (boat->time - boat->end, 0.0);

		if (gone < 1.0)
			g_snprintf (line, sizeof line, "%.1f ms", 1e3 * gone);
		else
			g_snprintf (line, sizeof line, "%.1f s", gone);
		DrawTextEx (large, line, (Vector2) { left, (gfloat) height - 150.0f * unit }, 76.0f * unit, 0.0f, white);
		g_snprintf (line, sizeof line, gone < boat->lasts ? "The same, slowly.  Its walls meet after %.0f ms" : "Its walls have met after %.0f ms", 1e3 * boat->lasts);
		DrawTextEx (small, line, (Vector2) { left, (gfloat) height - 72.0f * unit }, 32.0f * unit, 0.0f, grey);
	}
	else
	{
		const gboolean gone = boat->folded && scene->last;

		g_snprintf (line, sizeof line, "%.0f m", MAX (g.depth, 0.0));
		DrawTextEx (large, line, (Vector2) { left, (gfloat) height - 150.0f * unit }, 76.0f * unit, 0.0f, g.load > 0.8 || gone ? red : white);
		if (gone)
			g_snprintf (line, sizeof line, "It took %.0f ms", 1e3 * boat->lasts);
		else
			g_snprintf (line, sizeof line, "%s%sLoad %.0f %%", scene->text, scene->text[0] != '\0' ? ".  " : "", 100.0 * MIN (g.load, 1.0));
		DrawTextEx (small, line, (Vector2) { left, (gfloat) height - 72.0f * unit }, 32.0f * unit, 0.0f, grey);
	}
	if (!boat->folded)
	{
		if (boat->lost)
			g_snprintf (line, sizeof line, "Aft cabin %.0f kg of water, %.2f bar    %.0f dB is full volume", aft.water, 1e-5 * aft.air.pressure, LOUD);
		else
			g_snprintf (line, sizeof line, "Aft %.0f kg, %.2f bar    Tanks %.0f %%    Bottle %.0f bar    Bow %+.0f deg    %.0f dB is full volume", aft.water,
			            1e-5 * aft.air.pressure, 100.0 * g.ballast, 1e-5 * g.air, g.pitch, LOUD);
		size = MeasureTextEx (small, line, 28.0f * unit, 0.0f);
		DrawTextEx (small, line, (Vector2) { (gfloat) width - left - size.x, (gfloat) height - 69.0f * unit }, 28.0f * unit, 0.0f, grey);
	}
	if (scene->dark > 0.0f && since > scene->length - scene->dark)
		DrawRectangle (0, 0, width, height, (Color) { 0, 0, 0, (guchar) (255.0 * CLAMP ((since - scene->length + scene->dark) / (0.8 * scene->dark), 0.0, 1.0)) });
}

static FILE *
open_film (const gchar *path,
           gint         width,
           gint         height,
           guint        rate)
{
	g_autofree gchar *quoted = g_shell_quote (path);
	g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r %u -i - -vf vflip "
	                                             "-c:v libx264 -preset veryfast -crf 17 -pix_fmt yuv420p -movflags +faststart %s",
	                                             width, height, rate, quoted);

	return popen (command, "w");
}

static gboolean
join_sound (const gchar *pictures,
            const gchar *sound,
            const gchar *film)
{
	const gchar *const argv[] = { "ffmpeg", "-loglevel", "error", "-y", "-i", pictures, "-i", sound, "-c:v", "copy", "-c:a", "aac",
	                              "-b:a", "320k", "-movflags", "+faststart", film, NULL };
	gint               status = 1;

	return g_spawn_sync (NULL, (gchar **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, NULL)
	       && g_spawn_check_wait_status (status, NULL);
}

/* Light goes with the depth.  A third is left at 100 m: a clear sea, and a camera
 * that is opened further than an eye. */
static void
dim (Boat    *boat,
     gdouble  depth,
     gboolean above)
{
	LrgEnvironment *environment = lrg_world3d_get_environment (boat->world);
	const gfloat    left = (gfloat) exp (-MAX (depth, 0.0) / 90.0);
	const gfloat    deep[4] = { 0.004f + 0.03f * left, 0.02f + 0.16f * left, 0.035f + 0.21f * left, 1.0f };
	LrgEntity3D    *sun = lrg_world3d_find_by_name (boat->world, "Light from above");
	LrgComponent   *light = sun != NULL ? lrg_entity3d_get_component (sun, LRG_TYPE_LIGHT_COMPONENT) : NULL;

	if (above)
	{
		const gfloat haze[4] = { 0.52f, 0.62f, 0.70f, 1.0f };
		const gfloat zenith[3] = { 0.16f, 0.30f, 0.52f };
		const gfloat ground[3] = { 0.03f, 0.10f, 0.13f };

		if (!boat->day && environment != NULL)
		{
			static const gchar *const lamps[] = { "Headlight", "Light aft", "Light fore" };
			guint                     i;

			/* in the sun they are nothing, and the water knows of no walls round them */
			for (i = 0; i < G_N_ELEMENTS (lamps); i++)
			{
				LrgEntity3D  *lamp = lrg_world3d_find_by_name (boat->world, lamps[i]);
				LrgComponent *shines = lamp != NULL ? lrg_entity3d_get_component (lamp, LRG_TYPE_LIGHT_COMPONENT) : NULL;

				if (shines != NULL)
					g_object_set (shines, "intensity", 0.0f, NULL);
			}
			lrg_environment_set_fog (environment, TRUE, LRG_FOG_TYPE_EXPONENTIAL, haze, 0.004f, 0.0f, 100.0f);
			lrg_environment_set_gradient (environment, zenith, haze, ground);
		}
		boat->day = TRUE;
		boat->light = -1.0;
		if (light != NULL)
			g_object_set (light, "intensity", 2.4f, "color-r", 1.0f, "color-g", 0.95f, "color-b", 0.86f, NULL);
		return;
	}
	if (environment != NULL)
	{
		const gfloat zenith[3] = { 0.12f * left, 0.42f * left, 0.52f * left };
		const gfloat ground[3] = { 0.005f * left, 0.02f * left, 0.035f * left };

		lrg_environment_set_fog (environment, TRUE, LRG_FOG_TYPE_EXPONENTIAL, deep, 0.05f, 0.0f, 100.0f);
		/* a new sky is a new light from all sides: not in every frame */
		if (fabs (left - boat->light) > 0.03)
		{
			boat->light = left;
			lrg_environment_set_gradient (environment, zenith, deep, ground);
		}
	}
	if (light != NULL)
		g_object_set (light, "intensity", 0.02f + 1.2f * left, NULL);
}

/* The keys of somebody who steers: arrows, W and S, B and V, space. */
static void
take_helm (Boat *boat)
{
	const gfloat throttle = (gfloat) (IsKeyDown (KEY_W) - IsKeyDown (KEY_S));
	const gfloat rudder = (gfloat) (IsKeyDown (KEY_RIGHT) - IsKeyDown (KEY_LEFT));
	const gfloat planes = (gfloat) (IsKeyDown (KEY_UP) - IsKeyDown (KEY_DOWN));

	boat->helm = TRUE;
	g_object_set (boat->vessel, "throttle", throttle, "rudder", rudder, "planes", planes, NULL);
	if (IsKeyPressed (KEY_B))
		g_object_set (boat->vessel, "ballast", -1.0f, NULL);
	if (IsKeyPressed (KEY_V))
		g_object_set (boat->vessel, "ballast", 1.0f, NULL);
	if (IsKeyPressed (KEY_SPACE))
	{
		gboolean        hold;
		LrgVesselGauges g;

		g_object_get (boat->vessel, "hold-depth", &hold, NULL);
		(void) lrg_vessel_component_get_gauges (boat->vessel, &g);
		g_object_set (boat->vessel, "hold-depth", !hold, "target-depth", (gfloat) CLAMP (g.depth, 0.0, 12000.0), NULL);
	}
	if (IsKeyPressed (KEY_P))
	{
		/* a plug on every hole, good for 15 bar */
		LrgHull *hull = lrg_hull_component_get_hull (boat->home);
		guint    i;

		for (i = 1; i <= lrg_hull_get_n_parts (hull); i++)
			(void) lrg_hull_patch (hull, i, 1.5e6);
	}
}

/* How long a step of a slow scene is: the fold fills ten seconds, and what comes
 * after gets as fast as it is within some more. */
static gdouble
slow_step (const Boat *boat,
           gdouble     lasts)
{
	const gdouble slowest = lasts / (10.0 * 60.0);

	if (!boat->folded)
		return 4.0 * slowest;
	return CLAMP (slowest + 0.022 * (boat->time - boat->end - 1.2 * lasts), slowest, STEP);
}

/* What lights and floats round about whoever films. */
static void
light_scene (Boat         *boat,
             const Scene  *scene,
             const gfloat *eye,
             const gfloat *target,
             gdouble       depth)
{
	gfloat p[3];
	guint  i;
	guint  k;

	for (i = 0; i < 2; i++)
	{
		LrgComponent *light = lrg_entity3d_get_component (boat->lamps[i], LRG_TYPE_LIGHT_COMPONENT);
		gfloat        way[3];
		gfloat        turn[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat  aside = i == 0 ? -2.6f : 2.2f;

		for (k = 0; k < 3; k++)
			way[k] = target[k] - eye[k];
		{
			const gfloat flat = MAX (hypotf (way[0], way[2]), 1e-3f);

			p[0] = eye[0] - aside * way[2] / flat;
			p[1] = eye[1] + (i == 0 ? 2.2f : 0.6f);
			p[2] = eye[2] + aside * way[0] / flat;
			for (k = 0; k < 3; k++)
				way[k] = target[k] - p[k];
			turn[0] = atan2f (way[1], hypotf (way[0], way[2]));
			turn[1] = atan2f (-way[0], -way[2]);
		}
		lrg_entity3d_set_active (boat->lamps[i], !scene->inside && !scene->above);
		lrg_entity3d_set_position (boat->lamps[i], p);
		lrg_entity3d_set_rotation_euler (boat->lamps[i], turn);
		g_object_set (light, "intensity", scene->inside || scene->above ? 0.0f : (gfloat) ((i == 0 ? 2.1 : 0.8) * CLAMP ((depth - 15.0) / 60.0, 0.0, 1.0)), NULL);
	}
	for (k = 0; k < 3; k++)
		p[k] = 12.0f * floorf (eye[k] / 12.0f + 0.5f);
	lrg_entity3d_set_position (boat->snow, p);
	/* the surface goes along, in steps of its cells */
	p[0] = 12.0f * floorf (eye[0] / 12.0f + 0.5f);
	p[1] = 0.0f;
	p[2] = 12.0f * floorf (eye[2] / 12.0f + 0.5f);
	lrg_entity3d_set_position (boat->water, p);
	lrg_entity3d_set_visible (boat->water, scene->above);
	lrg_entity3d_set_visible (boat->snow, !scene->inside && !scene->above && depth > 6.0);
}

static int
tell_story (const gchar *level,
            gboolean     lost)
{
	g_autoptr(GError) error = NULL;
	Boat              boat;
	guint             i;

	if (!open_boat (&boat, level, TRUE, lost, TRUE, &error))
	{
		g_printerr ("submarine: %s\n", error->message);
		return 1;
	}
	for (i = 0; i < 60u * 460u && !(boat.folded && boat.time > boat.end + 4.0); i++)
	{
		step (&boat, STEP);
		if (i % 600u == 599u)
		{
			LrgVesselGauges  g;
			LrgHullRoomState aft;

			(void) lrg_vessel_component_get_gauges (boat.vessel, &g);
			(void) lrg_hull_room_component_get_state (LRG_HULL_ROOM_COMPONENT (part_of (&boat, "Aft cabin", LRG_TYPE_HULL_ROOM_COMPONENT)), &aft);
			g_print ("%6.1f s, %5.1f m, %+.2f m/s, load %.2f, aft %4.0f kg at %.2f bar, string %.1f mm, rail %.1f mm\n", boat.time, g.depth, g.climb, g.load, aft.water,
			         1e-5 * aft.air.pressure,
			         1e3 * lrg_hull_mount_component_get_sag (LRG_HULL_MOUNT_COMPONENT (part_of (&boat, "String", LRG_TYPE_HULL_MOUNT_COMPONENT)), NULL),
			         1e3 * lrg_hull_mount_component_get_sag (LRG_HULL_MOUNT_COMPONENT (part_of (&boat, "Rail", LRG_TYPE_HULL_MOUNT_COMPONENT)), NULL));
		}
	}
	close_boat (&boat);
	return 0;
}

static int
run (const gchar *film,
     const gchar *keep_sound,
     const gchar *pictures,
     const gchar *font,
     const gchar *level,
     gboolean     steer,
     gboolean     lost,
     gboolean     story,
     gboolean     mute,
     gint         first,
     guint        every,
     gdouble      begin,
     gdouble      until,
     gint         width,
     gint         height,
     guint        rate)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(GrlRenderTexture)   canvas = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GArray)             sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	g_autofree gchar             *directory = g_path_get_dirname (level);
	g_autofree gchar             *silent = film != NULL ? g_strconcat (film, ".pictures.mp4", NULL) : NULL;
	g_autofree gchar             *heard = keep_sound != NULL ? g_strdup (keep_sound) : film != NULL ? g_strconcat (film, ".wav", NULL) : NULL;
	const gboolean                draws = film != NULL || pictures != NULL || keep_sound == NULL;
	const gboolean                live = film == NULL && pictures == NULL && keep_sound == NULL;
	static const Scene            helm = { 0.0, 1e9, FALSE, { { -7.0f, 2.5f, 7.5f }, { 0.0f, 0.0f, 0.0f } }, { { 0.0f, 0.0f, -1.0f }, { 0.0f, 0.0f, 0.0f } },
	                                      55.0f, "You steer: W S arrows, B blow, V vent, space holds the depth, P plugs, C inside", FALSE, FALSE, FALSE, 0.0f };
	static const Scene            cabin = { 0.0, 1e9, TRUE, { { -0.35f, 0.15f, -0.4f }, { 0.0f, 0.0f, 0.0f } }, { { 0.3f, 0.1f, -2.6f }, { 0.0f, 0.0f, 0.0f } },
	                                       70.0f, "You steer: W S arrows, B blow, V vent, space holds the depth, P plugs, C outside", FALSE, FALSE, FALSE, 0.0f };
	const Scene                  *scenes = lost ? lost_scenes : saved_scenes;
	const guint                   n_scenes = steer ? 1u : lost ? G_N_ELEMENTS (lost_scenes) : G_N_ELEMENTS (saved_scenes);
	Boat                          boat;
	Font                          large;
	Font                          small;
	FILE                         *pipe = NULL;
	gdouble                       spent[2] = { 0.0, 0.0 };
	gdouble                       end = 0.0;           /* when it gives way, known from a run before */
	gdouble                       lasts = 0.0;
	guint                         drawn = 0;
	guint                         steps = 0;
	guint                         scene;
	gboolean                      done = FALSE;
	gboolean                      below = FALSE;

	if (story)
		return tell_story (level, lost);
	if (lost && !steer)
	{
		if (!open_boat (&boat, level, TRUE, lost, TRUE, &error))
		{
			g_printerr ("submarine: %s\n", error->message);
			return 1;
		}
		while (!boat.folded && boat.time < 900.0)
			step (&boat, STEP);
		end = boat.time;
		lasts = boat.lasts;
		close_boat (&boat);
		g_print ("so much for what will happen\n");
	}
	SetTraceLogLevel (LOG_WARNING);
	if (draws)
	{
		if (!live)
			SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (live ? width : 640, live ? height : 360, "submarine");
		if (!IsWindowReady ())
		{
			g_printerr ("submarine: no window\n");
			return 1;
		}
		if (live)
			grl_window_set_target_fps (window, 60);
		else
			canvas = grl_render_texture_new (width, height);
		large = load_font (font, height * 76 / 1080);
		small = load_font (font, height * 32 / 1080);
		renderer = lrg_world3d_renderer_new ();
		lrg_world3d_renderer_set_base_dir (renderer, directory);
	}
	if (!open_boat (&boat, level, !live, lost && !steer, mute, &error))
	{
		g_printerr ("submarine: %s\n", error->message);
		return 1;
	}
	if (pictures != NULL)
		g_mkdir_with_parents (pictures, 0755);
	if (film != NULL)
		pipe = open_film (silent, width, height, rate);

	for (scene = 0; scene < n_scenes && !done; scene++)
	{
		const Scene  *s = steer ? &helm : &scenes[scene];
		const gdouble from = s->last ? end - s->from : s->from;
		guint         frame;

		if (!steer && first > 0 && (gint) scene + 1 != first)
			continue;
		if (boat.time > from + STEP)
		{
			/* back in time: the same boat goes down again, step by step as before */
			close_boat (&boat);
			if (!open_boat (&boat, level, !live, lost, mute, &error))
				return 1;
		}
		/* what is not shown happens all the same */
		while (!steer && boat.time < from - 0.5 * STEP)
		{
			gint64 start = g_get_monotonic_time ();
			gfloat eye[3];
			gfloat target[3];

			place_camera (&boat, s, 0.0, eye, target);
			step (&boat, STEP);
			if (boat.mixer != NULL)
			{
				gsize n;

				g_free (lrg_audio_mixer_render (boat.mixer, RATE / 60u, &n));
			}
			spent[0] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
			steps++;
		}
		for (frame = 0; live && steer ? TRUE : (gdouble) frame < MIN (s->length, until) * 60.0 - 0.5; frame++)
		{
			const gdouble          since = frame * STEP;
			const gboolean         shown = since > begin - 1e-6;
			const gboolean         keep = !shown ? FALSE : film != NULL ? frame % (60u / rate) == 0 : pictures != NULL && frame % (60u * every) == 30u * every;
			g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
			gint64                 start = g_get_monotonic_time ();
			LrgVesselGauges        g;
			gfloat                 eye[3];
			gfloat                 target[3];

			if (live && grl_window_should_close (window))
			{
				done = TRUE;
				break;
			}
			if (steer)
			{
				take_helm (&boat);
				if (IsKeyPressed (KEY_C))
					below = !below;
				s = below ? &cabin : &helm;
			}
			if (s->slow)
			{
				const gdouble dt = slow_step (&boat, lasts);

				lrg_world3d_set_fixed_step (boat.world, (gfloat) dt);
				step (&boat, dt);
			}
			else
				step (&boat, STEP);
			place_camera (&boat, s, since, eye, target);
			if (boat.mixer != NULL && !shown)
			{
				gsize n;

				g_free (lrg_audio_mixer_render (boat.mixer, RATE / 60u, &n));
			}
			else if (boat.mixer != NULL)
			{
				/* a film of hundredths of a second has no sound that could be heard; it
				 * comes back when time goes on as it does */
				const gdouble dt = s->slow ? slow_step (&boat, lasts) : STEP;

				/* and nobody in it hears it to its end */
				const gdouble ears = s->inside && s->last && boat.folded ? CLAMP (1.0 - (boat.time - boat.end) / boat.lasts, 0.0, 1.0) : 1.0;

				hear (&boat, sound, ears * CLAMP (MIN (since, s->length - since) / 0.15, 0.0, 1.0) * (dt >= STEP ? 1.0 : 0.0));
			}
			spent[0] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
			steps++;
			/* what is drawn takes light and shadow from the pictures before it */
			if (!draws || (!live && !keep && !(film != NULL && since > begin - 0.2) && !(pictures != NULL && frame % (60u * every) >= 30u * every - MIN (6u, 30u * every)
			                             && frame % (60u * every) < 30u * every)))
				continue;
			start = g_get_monotonic_time ();
			(void) lrg_vessel_component_get_gauges (boat.vessel, &g);
			dim (&boat, g.depth, s->above);
			light_scene (&boat, s, eye, target, g.depth);
			lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
			lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
			lrg_camera3d_set_fovy (camera, s->fov);
			grl_window_begin_drawing (window);
			if (!is_dark (&boat, s))
				lrg_world3d_renderer_render (renderer, boat.world, camera, canvas, 0, 0);
			rlDrawRenderBatchActive ();
			if (canvas != NULL)
				grl_render_texture_begin (canvas);
			if (is_dark (&boat, s))
				write_dark (&boat, s, small, width, height);
			else
				write_gauges (&boat, s, since, large, small, width, height);
			rlDrawRenderBatchActive ();
			if (canvas != NULL)
				grl_render_texture_end (canvas);
			if (keep)
			{
				g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (canvas);
				Image                 image = LoadImageFromTexture (*(const Texture2D *) grl_texture_get_handle (texture));

				drawn++;
				if (pipe != NULL)
					(void) fwrite (image.data, 4, (gsize) width * (gsize) height, pipe);
				if (pictures != NULL)
				{
					g_autofree gchar *path = g_strdup_printf ("%s/%s-%u-%02u.png", pictures, lost ? "lost" : "saved", scene + 1u, frame / 60u);

					ImageFlipVertical (&image);
					ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
					ExportImage (image, path);
				}
				UnloadImage (image);
			}
			grl_window_end_drawing (window);
			spent[1] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
		}
	}
	g_print ("%u steps of %.2f ms with their sound, %.2f ms for each of %u pictures; %u creaks, %u leaks%s\n", steps, spent[0] / MAX (steps, 1u),
	         spent[1] / MAX (drawn, 1u), drawn, boat.creaks, boat.leaks, boat.folded ? "; lost" : "");
	if (heard != NULL && !mute && !save_sound (heard, sound, &error))
		g_printerr ("submarine: cannot write %s: %s\n", heard, error->message);
	if (pipe != NULL)
	{
		if (pclose (pipe) != 0 || (mute ? rename (silent, film) != 0 : !join_sound (silent, heard, film)))
			g_printerr ("submarine: the pictures are in %s and the sound in %s\n", silent, heard);
		else if (!mute)
		{
			(void) remove (silent);
			if (keep_sound == NULL)
				(void) remove (heard);
		}
	}
	if (renderer != NULL)
		lrg_world3d_renderer_release (renderer);
	close_boat (&boat);
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- a small submarine goes too deep");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *sound = NULL;
	g_autofree gchar         *pictures = NULL;
	g_autofree gchar         *font = NULL;
	g_autofree gchar         *level = NULL;
	gboolean                  steer = FALSE;
	gboolean                  lost = FALSE;
	gboolean                  story = FALSE;
	gboolean                  mute = FALSE;
	gboolean                  license = FALSE;
	gint                      scene = 0;
	gint                      every = 2;
	gdouble                   begin = 0.0;
	gdouble                   until = 1e9;
	gint                      width = 1920;
	gint                      height = 1080;
	gint                      rate = 60;
	const GOptionEntry        entries[] = {
		{ "steer", 0, 0, G_OPTION_ARG_NONE, &steer, "Steer it yourself", NULL },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with its sound to FILE.mp4 (needs ffmpeg)", "FILE" },
		{ "sound", 's', 0, G_OPTION_ARG_FILENAME, &sound, "Write the sound to FILE.wav; without --film no window is needed", "FILE" },
		{ "pictures", 'p', 0, G_OPTION_ARG_FILENAME, &pictures, "Write pictures to DIR", "DIR" },
		{ "every", 0, 0, G_OPTION_ARG_INT, &every, "Seconds from one of them to the next (2)", "S" },
		{ "scene", 0, 0, G_OPTION_ARG_INT, &scene, "Only this scene, from 1", "N" },
		{ "begin", 0, 0, G_OPTION_ARG_DOUBLE, &begin, "Show nothing of a scene before this second of it", "S" },
		{ "until", 0, 0, G_OPTION_ARG_DOUBLE, &until, "And nothing from this one on", "S" },
		{ "font", 0, 0, G_OPTION_ARG_FILENAME, &font, "A .ttf file for the gauges", "FILE" },
		{ "lost", 0, 0, G_OPTION_ARG_NONE, &lost, "Nobody stops it", NULL },
		{ "story", 0, 0, G_OPTION_ARG_NONE, &story, "Only tell what happens, without a window", NULL },
		{ "mute", 0, 0, G_OPTION_ARG_NONE, &mute, "A film without its sound, which is faster", NULL },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of the picture", "PX" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of the picture", "PX" },
		{ "rate", 0, 0, G_OPTION_ARG_INT, &rate, "Pictures a second of the film: 60, 30 or 20", "N" },
		{ "level", 'l', 0, G_OPTION_ARG_FILENAME, &level, "Another level", "FILE" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Run it from the examples directory.\n\nExamples:\n"
		"  submarine                                 # the story, in a window\n"
		"  submarine --steer                         # W S arrows, B blow, V vent, space, P, C\n"
		"  submarine --film /tmp/dive.mp4\n"
		"  submarine --lost --film /tmp/lost.mp4     # too deep\n"
		"  submarine --lost --story                  # what happens, and when\n"
		"  submarine --sound /tmp/dive.wav\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("submarine: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if ((rate != 60 && rate != 30 && rate != 20) || every < 1 || every > 1000 || width < 64 || height < 64 || width > 8192 || height > 8192)
	{
		g_printerr ("submarine: see --help for what --rate, --every, --width and --height can be\n");
		return 1;
	}
	if (steer && (film != NULL || pictures != NULL || sound != NULL))
	{
		g_printerr ("submarine: --steer needs somebody at a window\n");
		return 1;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("submarine: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	if (level == NULL)
		level = g_strdup (g_file_test ("data/depth/submarine.rlevel", G_FILE_TEST_EXISTS) ? "data/depth/submarine.rlevel"
		                                                                                  : "examples/data/depth/submarine.rlevel");
	return run (film, sound, pictures, font, level, steer, lost, story, mute, scene, (guint) every, begin, until, width, height, (guint) rate);
}
