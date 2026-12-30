/* test-vehicle-effects.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * vehicle-sound3d, tire-marks3d and tire-smoke3d: what a vehicle of a level gives them,
 * that they are quiet or empty when it does nothing, and that it never feels them.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)
#define RATE 48000

static const gchar car[] =
	"name: Test car\n"
	"mass: 1200\n"
	"center: [0.0, 0.5, 0]\n"
	"gearbox: {kind: automatic}\n"
	"axles:\n"
	"  - {along: 1.3, steer: 0.6}\n"
	"  - {along: -1.3, driven: true}\n";

/* %s: more nodes, parts of the ground, parts of the car */
static const gchar level[] =
	"type: level\n"
	"name: road\n"
	"nodes:\n"
	"%s"
	"  - name: Ground\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 400, half-extent-y: 0.5, half-extent-z: 400}}\n"
	"%s"
	"  - name: Car\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.8}}\n"
	"      - {type: motor-vehicle3d, props: {aids: none}}\n"
	"%s";

static const gchar air[] =
	"  - name: Air\n"
	"    transform: {location: [0, 2, 3]}\n"
	"    components:\n"
	"      - {type: air-sound3d, props: {size-x: 20, size-y: 10, size-z: 20, cell: 0.5, live-cell: 0}}\n";
static const gchar gravel[] = "      - {type: drive-surface3d, props: {friction: 0.6}}\n";
static const gchar sounds[] = "      - {type: vehicle-sound3d}\n";

typedef struct
{
	LrgWorld3D               *world;
	LrgEntity3D              *entity;
	LrgMotorVehicleComponent *is;
	LrgVehicleSoundComponent *sound;
	LrgAirSound              *air;
	LrgAudioMixer            *mixer;
} Road;

static void
open_road (Road        *road,
           const gchar *nodes,
           const gchar *ground,
           const gchar *parts)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	g_autoptr(LrgLevel)           from = NULL;
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *text = g_strdup_printf (level, nodes, ground, parts);
	LrgAirSoundComponent         *listens;

	memset (road, 0, sizeof *road);
	from = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	g_assert_no_error (error);
	road->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (road->world);
	g_assert_true (lrg_level_instantiate_3d (from, road->world, NULL, &error));
	g_assert_no_error (error);
	road->entity = lrg_world3d_find_by_name (road->world, "Car");
	road->is = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (road->entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	road->sound = (LrgVehicleSoundComponent *) lrg_entity3d_get_component (road->entity, LRG_TYPE_VEHICLE_SOUND_COMPONENT);
	def = lrg_motor_vehicle_def_new_from_data (car, -1, NULL, &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_component_set_def (road->is, def);
	/* no audio device: the sound comes when it is asked for, as in a film */
	listens = lrg_air_sound_component_find (road->world);
	if (listens != NULL)
	{
		road->air = lrg_air_sound_component_get_sound (listens);
		road->mixer = lrg_audio_mixer_new (RATE, 2);
		lrg_air_sound_set_offline (road->air, TRUE);
		lrg_air_sound_component_set_mixer (listens, road->mixer);
		lrg_world3d_set_audio_listener (road->world, lrg_component_get_entity (LRG_COMPONENT (listens)));
	}
}

static void
close_road (Road *road)
{
	g_clear_object (&road->world);
	g_clear_object (&road->mixer);
}

static void
play (Road  *road,
      guint  steps)
{
	while (steps-- > 0)
		lrg_world3d_step (road->world, STEP);
}

/* Some steps with their sound; the mean loudness of it, and all of it when wanted. */
static gdouble
hear (Road   *road,
      guint   steps,
      GArray *all)
{
	gdouble sum = 0.0;
	gsize   n = 0;

	while (steps-- > 0)
	{
		g_autofree gfloat *out = NULL;
		gsize              got, i;

		play (road, 1);
		out = lrg_audio_mixer_render (road->mixer, RATE / 60, &got);
		/* both ears */
		g_assert_cmpuint (got, ==, RATE / 60 * 2);
		for (i = 0; i < got; i++)
		{
			g_assert_true (isfinite (out[i]));
			sum += (gdouble) out[i] * (gdouble) out[i];
		}
		if (all != NULL)
			g_array_append_vals (all, out, got);
		n += got;
	}
	return sqrt (sum / (gdouble) n);
}

static gfloat
get_number (Road        *road,
            const gchar *name)
{
	gfloat out;

	g_object_get (road->is, name, &out, NULL);
	return out;
}

static void
reach (Road   *road,
       gfloat  speed)
{
	guint i;

	g_object_set (road->is, "throttle", 0.5f, NULL);
	for (i = 0; i < 2400 && get_number (road, "speed") < speed; i++)
		play (road, 1);
	g_assert_cmpuint (i, <, 2400);
}

/* ==========================================================================
 * Sound
 * ========================================================================== */

/* What reaches the sounds is what the vehicle does, with or without anything to play it. */
static void
test_sound_values (void)
{
	Road                       road;
	LrgVehicleSoundReading     now;
	LrgVehicleSoundTireReading tire;
	gfloat                     load = 0.0f;
	guint                      i;

	open_road (&road, "", "", sounds);
	g_assert_nonnull (road.sound);
	/* in gear it would creep */
	g_object_set (road.is, "brake", 1.0f, NULL);
	play (&road, 60);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpuint (now.n_tires, ==, 4);
	g_assert_cmpuint (now.n_playing, ==, 0);
	g_assert_true (now.running);
	g_assert_cmpfloat_with_epsilon (now.rpm, get_number (&road, "rpm"), 5.0f);
	g_assert_cmpfloat (now.wind, <, 0.1f);
	for (i = 0; i < 4; i++)
	{
		g_assert_true (lrg_vehicle_sound_component_read_tire (road.sound, i, &tire));
		load += tire.load;
		g_assert_cmpfloat (tire.speed, <, 0.05f);
		g_assert_cmpfloat (tire.slide, <, 0.2f);
		/* dry asphalt, and in its corner of the car */
		g_assert_cmpfloat (tire.looseness, ==, 0.0f);
		g_assert_cmpfloat_with_epsilon (tire.roughness, 0.3f, 1e-4f);
		g_assert_cmpfloat_with_epsilon (tire.position[0], i < 2 ? 1.3f : -1.3f, 0.05f);
		g_assert_true ((tire.position[2] > 0.0f) == (i % 2 == 1));
	}
	g_assert_cmpfloat_with_epsilon (load, 1200.0f * 9.81f, 400.0f);
	g_assert_false (lrg_vehicle_sound_component_read_tire (road.sound, 4, &tire));

	/* wheels that spin on the spot slide and do not roll */
	g_object_set (road.is, "throttle", 1.0f, "brake", 0.0f, NULL);
	play (&road, 30);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpfloat (now.load, >, 0.5f);

	reach (&road, 20.0f);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpfloat_with_epsilon (now.wind, 20.0f, 0.3f);
	g_assert_true (lrg_vehicle_sound_component_read_tire (road.sound, 0, &tire));
	g_assert_cmpfloat_with_epsilon (tire.speed, 20.0f, 0.5f);
	/* pushed by its wheels it holds back */
	g_object_set (road.is, "throttle", 0.0f, NULL);
	play (&road, 40);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpfloat (now.load, <, 0.0f);
	/* locked wheels slide as fast as the car goes, and do not roll */
	g_object_set (road.is, "brake", 1.0f, NULL);
	play (&road, 40);
	g_assert_true (lrg_vehicle_sound_component_read_tire (road.sound, 0, &tire));
	g_assert_cmpfloat (tire.slide, >, 0.8f * get_number (&road, "speed"));
	g_assert_cmpfloat (tire.speed, <, 0.5f);

	/* one for all, and one for each side */
	g_object_set (road.sound, "tires", 1u, NULL);
	play (&road, 200);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpuint (now.n_tires, ==, 1);
	g_assert_true (lrg_vehicle_sound_component_read_tire (road.sound, 0, &tire));
	g_assert_cmpfloat_with_epsilon (tire.load, 1200.0f * 9.81f, 100.0f);
	g_object_set (road.sound, "tires", 3u, NULL);
	play (&road, 1);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpuint (now.n_tires, ==, 2);
	g_object_set (road.sound, "tires", 16u, NULL);
	play (&road, 1);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpuint (now.n_tires, ==, 4);

	/* no vehicle, nothing to say */
	lrg_component_set_enabled (LRG_COMPONENT (road.is), FALSE);
	play (&road, 1);
	g_assert_false (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpfloat (now.rpm, ==, 0.0f);
	g_assert_false (lrg_vehicle_sound_component_read_tire (road.sound, 0, &tire));
	close_road (&road);
}

static void
check_ground (const gchar *surface,
              gfloat       rough_from,
              gfloat       rough_to,
              gfloat       loose_from,
              gfloat       loose_to,
              gfloat       wetness)
{
	Road                       road;
	LrgVehicleSoundTireReading tire;

	open_road (&road, "", surface, sounds);
	play (&road, 60);
	g_assert_true (lrg_vehicle_sound_component_read_tire (road.sound, 2, &tire));
	g_assert_cmpfloat (tire.roughness, >=, rough_from);
	g_assert_cmpfloat (tire.roughness, <=, rough_to);
	g_assert_cmpfloat (tire.looseness, >=, loose_from);
	g_assert_cmpfloat (tire.looseness, <=, loose_to);
	g_assert_cmpfloat (tire.wetness, ==, wetness);
	close_road (&road);
}

static void
test_sound_ground (void)
{
	check_ground (gravel, 0.8f, 1.0f, 0.9f, 1.0f, 0.0f);
	check_ground ("      - {type: drive-surface3d, props: {friction: 0.7, wetness: 1}}\n", 0.25f, 0.35f, 0.0f, 0.05f, 1.0f);
	check_ground ("      - {type: drive-surface3d, props: {friction: 0.3}}\n", 0.0f, 0.1f, 0.9f, 1.0f, 0.0f);
	check_ground ("      - {type: drive-surface3d, props: {friction: 0.1}}\n", 0.0f, 0.1f, 0.0f, 0.3f, 0.0f);
}

static void
test_sound_silence (void)
{
	Road                   road;
	LrgVehicleSoundReading now;
	gdouble                idle, off;

	open_road (&road, air, "", sounds);
	/* as if it had been parked: nothing turns, nothing rolls */
	g_object_set (road.is, "running", FALSE, "ignition", FALSE, NULL);
	(void) hear (&road, 60, NULL);
	off = hear (&road, 60, NULL);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpfloat (now.rpm, <, 1.0f);
	g_assert_cmpuint (now.n_playing, ==, 0);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (road.air), ==, 0);
	g_assert_cmpfloat (off, ==, 0.0);
	close_road (&road);

	open_road (&road, air, "", sounds);
	g_object_set (road.is, "brake", 1.0f, NULL);
	(void) hear (&road, 120, NULL);
	idle = hear (&road, 60, NULL);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpuint (now.n_playing, ==, 1);
	g_assert_cmpfloat (idle, >, 1e-5);
	/* louder at work, with tires and wind */
	g_object_set (road.is, "throttle", 1.0f, "brake", 0.0f, NULL);
	g_assert_cmpfloat (hear (&road, 240, NULL), >, 2.0 * idle);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpuint (now.n_playing, ==, 6);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (road.air), ==, 6);
	/* each part can be taken out */
	g_object_set (road.sound, "tire-volume", 0.0f, "wind-volume", 0.0f, NULL);
	(void) hear (&road, 30, NULL);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpuint (now.n_playing, ==, 1);
	g_object_set (road.sound, "engine-volume", 0.0f, NULL);
	(void) hear (&road, 30, NULL);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (road.air), ==, 0);
	close_road (&road);
}

/* On an entity below the car it finds the car, and above nothing it is quiet. */
static void
test_sound_below (void)
{
	Road                   road;
	LrgEntity3D           *exhaust = lrg_entity3d_new ();
	LrgVehicleSoundReading now;

	open_road (&road, air, "", "");
	g_assert_null (road.sound);
	road.sound = lrg_vehicle_sound_component_new ();
	g_assert_true (lrg_entity3d_add_component (exhaust, LRG_COMPONENT (road.sound)));
	g_object_unref (road.sound);
	lrg_world3d_add_entity (road.world, exhaust);
	play (&road, 1);
	g_assert_false (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_true (lrg_world3d_remove_entity (road.world, exhaust));
	lrg_entity3d_add_child (road.entity, exhaust);
	(void) hear (&road, 30, NULL);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpuint (now.n_playing, >, 0);
	g_object_unref (exhaust);
	close_road (&road);
}

static GArray *
record (void)
{
	Road    road;
	GArray *all = g_array_new (FALSE, FALSE, sizeof (gfloat));

	open_road (&road, air, "", sounds);
	g_object_set (road.is, "throttle", 1.0f, NULL);
	(void) hear (&road, 120, all);
	g_object_set (road.is, "steer", 1.0f, "brake", 1.0f, NULL);
	(void) hear (&road, 60, all);
	close_road (&road);
	return all;
}

/* A film has the same sound each time it is made. */
static void
test_sound_again (void)
{
	g_autoptr(GArray) first = record ();
	g_autoptr(GArray) second = record ();

	g_assert_cmpmem (first->data, first->len * sizeof (gfloat), second->data, second->len * sizeof (gfloat));
}

/* However it goes away, nothing of it goes on, and nobody holds it. */
static void
test_sound_goes_away (void)
{
	guint way;

	for (way = 0; way < 5; way++)
	{
		Road     road;
		gpointer sound;

		open_road (&road, air, "", sounds);
		g_object_set (road.is, "throttle", 1.0f, NULL);
		(void) hear (&road, 120, NULL);
		g_assert_cmpuint (lrg_air_sound_get_n_playing (road.air), >, 1);
		sound = road.sound;
		g_object_add_weak_pointer (G_OBJECT (sound), &sound);
		if (way == 0)
			g_assert_true (lrg_world3d_remove_entity (road.world, road.entity));
		else if (way == 1)
			lrg_component_set_enabled (LRG_COMPONENT (road.sound), FALSE);
		else if (way == 2)
			lrg_entity3d_set_active (road.entity, FALSE);
		else if (way == 3)
			lrg_component_set_enabled (LRG_COMPONENT (road.is), FALSE);
		else
			lrg_component_set_enabled (LRG_COMPONENT (lrg_air_sound_component_find (road.world)), FALSE);
		if (way == 0)
			g_assert_null (sound);
		(void) hear (&road, 30, NULL);
		if (way > 0)
		{
			LrgVehicleSoundReading now;

			(void) lrg_vehicle_sound_component_read (road.sound, &now);
			g_assert_cmpuint (now.n_playing, ==, 0);
		}
		/* one that is switched off does not render, so it does not see that they ended */
		if (way < 4)
			g_assert_cmpuint (lrg_air_sound_get_n_playing (road.air), ==, 0);
		close_road (&road);
		g_assert_null (sound);
	}
}

int
main (int    argc,
      char **argv)
{
	int failed;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));

	g_test_add_func ("/vehicle-effects/sound/values", test_sound_values);
	g_test_add_func ("/vehicle-effects/sound/ground", test_sound_ground);
	g_test_add_func ("/vehicle-effects/sound/silence", test_sound_silence);
	g_test_add_func ("/vehicle-effects/sound/below", test_sound_below);
	g_test_add_func ("/vehicle-effects/sound/again", test_sound_again);
	g_test_add_func ("/vehicle-effects/sound/goes-away", test_sound_goes_away);
	failed = g_test_run ();
	lrg_engine_shutdown (lrg_engine_get_default ());
	return failed;
}
