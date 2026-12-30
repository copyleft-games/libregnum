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
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#include "../src/automotive/lrg-tire-smoke-private.h"

#define STEP (1.0f / 60.0f)
#define RATE 48000
#define W    320
#define H    240

static GrlWindow *window;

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
	"    transform: {location: [0, -0.5, 0], rotation: [0, 0, %g]}\n"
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
static const gchar marks[] = "      - {type: tire-marks3d}\n";
static const gchar smokes[] = "      - {type: tire-smoke3d}\n";
static const gchar sounds[] = "      - {type: vehicle-sound3d}\n";

typedef struct
{
	LrgWorld3D               *world;
	LrgEntity3D              *entity;
	LrgMotorVehicleComponent *is;
	LrgVehicleSoundComponent *sound;
	LrgTireMarksComponent    *marks;
	LrgTireSmokeComponent    *smoke;
	LrgAirSound              *air;
	LrgAudioMixer            *mixer;
} Road;

static void
open_slope (Road        *road,
            const gchar *nodes,
            gdouble      slope,
            const gchar *ground,
            const gchar *parts)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	g_autoptr(LrgLevel)           from = NULL;
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *text = g_strdup_printf (level, nodes, slope, ground, parts);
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
	road->marks = (LrgTireMarksComponent *) lrg_entity3d_get_component (road->entity, LRG_TYPE_TIRE_MARKS_COMPONENT);
	road->smoke = (LrgTireSmokeComponent *) lrg_entity3d_get_component (road->entity, LRG_TYPE_TIRE_SMOKE_COMPONENT);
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
open_road (Road        *road,
           const gchar *nodes,
           const gchar *ground,
           const gchar *parts)
{
	open_slope (road, nodes, 0.0, ground, parts);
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
	/* oil on asphalt */
	check_ground ("      - {type: drive-surface3d, props: {friction: 0.3, firm: 1}}\n", 0.25f, 0.35f, 0.0f, 0.0f, 0.0f);
}

/* What the components ask the vehicle for. */
static void
test_asked (void)
{
	Road             road;
	LrgMotorVehicle *vehicle;
	LrgMotorGround   ground;
	const gfloat     wind[3] = { -5.0f, 0.0f, 0.0f };

	open_road (&road, "", "      - {type: drive-surface3d, props: {friction: 0.7, wetness: 0.5}}\n", "");
	play (&road, 60);
	vehicle = lrg_motor_vehicle_component_get_vehicle (road.is);
	g_assert_true (lrg_motor_vehicle_get_ground (vehicle, 0, 0, &ground));
	g_assert_cmpfloat_with_epsilon (ground.friction, 0.7, 1e-4);
	g_assert_cmpfloat_with_epsilon (ground.wetness, 0.5, 1e-4);
	/* a wheel that it does not have stands on nothing */
	g_assert_false (lrg_motor_vehicle_get_ground (vehicle, 7, 0, &ground));
	g_assert_cmpfloat (ground.friction, ==, 1.0);
	g_assert_false (lrg_motor_vehicle_get_ground (vehicle, 0, 2, &ground));
	/* it only creeps in gear */
	g_assert_cmpfloat (lrg_motor_vehicle_get_air_speed (vehicle), <, 2.5);
	reach (&road, 10.0f);
	g_assert_cmpfloat (lrg_motor_vehicle_get_air_speed (vehicle), >, 9.5);
	g_assert_cmpfloat (lrg_motor_vehicle_get_air_speed (vehicle), <, 11.5);
	/* against the wind there is more of it */
	lrg_motor_vehicle_set_wind (vehicle, wind);
	g_assert_cmpfloat (lrg_motor_vehicle_get_air_speed (vehicle), >, 14.5);
	close_road (&road);
}

/* Another vehicle in the place of the test car. */
static void
swap_car (Road        *road,
          const gchar *text)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (text, -1, NULL, &error);

	g_assert_no_error (error);
	lrg_motor_vehicle_component_set_def (road->is, def);
}

/* How much of a tone that goes with the motor is in the left ear, picture by picture for a
 * second: it gets higher all the time while the car gets faster. */
static gdouble
hear_tone (Road   *road,
           gdouble order)
{
	gdouble all = 0.0;
	guint   i, k;

	for (i = 0; i < 60; i++)
	{
		g_autofree gfloat     *part = NULL;
		LrgVehicleSoundReading now;
		gdouble                c = 0.0, s = 0.0;
		gsize                  n;

		play (road, 1);
		g_assert_true (lrg_vehicle_sound_component_read (road->sound, &now));
		part = lrg_audio_mixer_render (road->mixer, RATE / 60, &n);
		for (k = 0; k + 1 < n; k += 2)
		{
			const gdouble phase = G_PI * k * order * (gdouble) now.motor_rpm / 60.0 / RATE;
			const gdouble window = 0.5 - 0.5 * cos (2.0 * G_PI * k / (gdouble) n);

			c += window * (gdouble) part[k] * cos (phase);
			s += window * (gdouble) part[k] * sin (phase);
		}
		all += c * c + s * s;
	}
	return sqrt (all);
}

static void
test_sound_electric (void)
{
	static const gchar     electric[] =
		"version: 1\nname: Electric\nmass: 1600\ncenter: [0.0, 0.45, 0]\n"
		"motor: {peak_torque: 310, peak_power: 150, limit_rpm: 16000, battery: 60}\n"
		"axles:\n  - {along: 1.3, steer: 0.6}\n  - {along: -1.3, driven: true, ratio: 9.2}\n";
	Road                   road;
	LrgVehicleSoundReading now;
	LrgMotorWheel          wheel;
	gdouble                tone, beside;

	open_road (&road, air, "", sounds);
	swap_car (&road, electric);
	/* a full battery takes nothing */
	lrg_motor_vehicle_set_charge (lrg_motor_vehicle_component_get_vehicle (road.is), 0.6);
	(void) hear (&road, 120, NULL);
	/* it stands: no engine, no motor */
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpfloat (now.rpm, ==, 0.0f);
	g_assert_false (now.running);
	g_assert_cmpfloat (now.motor_rpm, <, 5.0f);
	g_assert_cmpuint (now.n_playing, ==, 0);

	g_object_set (road.sound, "tire-volume", 0.0f, "wind-volume", 0.0f, NULL);
	g_object_set (road.is, "throttle", 0.6f, NULL);
	(void) hear (&road, 90, NULL);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_true (lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (road.is), 1, 0, &wheel));
	g_assert_cmpfloat_with_epsilon ((gdouble) now.motor_rpm, wheel.spin * 9.2 * 60.0 / (2.0 * G_PI), 0.03 * (gdouble) now.motor_rpm);
	g_assert_cmpfloat (now.motor_load, >, 0.3f);
	g_assert_cmpfloat (now.motor_load, <, 1.0f);
	/* only the motor is heard, by its own orders */
	g_assert_cmpuint (now.n_playing, ==, 1);
	tone = hear_tone (&road, 24.0);
	beside = hear_tone (&road, 20.5);
	g_test_message ("24 a turn: %.2e, beside it %.2e", tone, beside);
	g_assert_cmpfloat (tone, >, 5.0 * beside);
	/* it brakes into the battery, and that is heard as well */
	g_object_set (road.is, "throttle", 0.0f, "brake", 0.3f, NULL);
	(void) hear (&road, 20, NULL);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpfloat (now.motor_load, <, -0.1f);
	g_assert_cmpuint (now.n_playing, ==, 1);
	/* who does not want it does not have it */
	g_object_set (road.sound, "motor-volume", 0.0f, NULL);
	(void) hear (&road, 2, NULL);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpuint (now.n_playing, ==, 0);
	close_road (&road);
}

static void
test_sound_hybrid (void)
{
	static const gchar     hybrid[] =
		"version: 1\nname: Hybrid\nmass: 1400\ncenter: [0.0, 0.5, 0]\n"
		"engine: {displacement: 1.5, peak_torque: [250, 1800], peak_power: [110, 5500]}\n"
		"motor: {peak_torque: 160, peak_power: 40, limit_rpm: 9000, battery: 1.5}\n"
		"gearbox: {kind: automatic}\n"
		"axles:\n  - {along: 1.3, steer: 0.6}\n  - {along: -1.3, driven: true}\n";
	Road                   road;
	LrgVehicleSoundReading now;

	open_road (&road, air, "", sounds);
	/* one with an engine alone has no motor */
	g_object_set (road.is, "throttle", 0.5f, NULL);
	(void) hear (&road, 60, NULL);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpfloat (now.motor_rpm, ==, 0.0f);
	g_assert_cmpfloat (lrg_motor_vehicle_get_motor_rpm (lrg_motor_vehicle_component_get_vehicle (road.is)), ==, 0.0);
	close_road (&road);

	open_road (&road, air, "", sounds);
	swap_car (&road, hybrid);
	g_object_set (road.sound, "tire-volume", 0.0f, "wind-volume", 0.0f, NULL);
	g_object_set (road.is, "throttle", 0.7f, NULL);
	(void) hear (&road, 180, NULL);
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	/* both are heard; the motor turns with the gearbox, which the engine drives */
	g_assert_true (now.running);
	g_assert_cmpfloat (now.motor_rpm, >, 800.0f);
	g_assert_cmpfloat (now.motor_rpm, <, 1.1f * now.rpm);
	g_assert_cmpfloat (now.motor_load, >, 0.1f);
	g_assert_cmpuint (now.n_playing, ==, 2);
	close_road (&road);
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
	{
		/* an engine that begins anew with every picture pushes steadily to one side */
		g_autoptr(GArray) all = g_array_new (FALSE, FALSE, sizeof (gfloat));
		gdouble           push = 0.0;
		guint             i;

		idle = hear (&road, 60, all);
		for (i = 0; i < all->len; i++)
			push += (gdouble) g_array_index (all, gfloat, i);
		g_assert_cmpfloat (fabs (push / all->len), <, 0.05 * idle);
	}
	g_assert_true (lrg_vehicle_sound_component_read (road.sound, &now));
	g_assert_cmpuint (now.n_playing, ==, 1);
	g_assert_cmpfloat (idle, >, 1e-5);
	/* louder at work, with tires and wind */
	g_object_set (road.is, "throttle", 1.0f, "brake", 0.0f, NULL);
	/* while it is still near: the ear stays where it is */
	g_assert_cmpfloat (hear (&road, 60, NULL), >, 2.0 * idle);
	(void) hear (&road, 180, NULL);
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

/* ==========================================================================
 * Marks
 * ========================================================================== */

/* How wide a piece is where it ends, and how long. */
static gfloat
get_width (const gfloat *corners)
{
	return sqrtf (powf (corners[9] - corners[6], 2.0f) + powf (corners[10] - corners[7], 2.0f) + powf (corners[11] - corners[8], 2.0f));
}

static void
test_marks_sliding (void)
{
	Road            road;
	LrgMotorVehicle *vehicle;
	LrgMotorWheel   wheel;
	gdouble         width;
	gfloat          corners[12], dark, middle, from = 0.0f, to = -1e6f;
	guint           i, n;

	open_road (&road, "", "", marks);
	g_assert_nonnull (road.marks);
	/* who drives gently leaves nothing */
	g_object_set (road.is, "throttle", 0.15f, NULL);
	play (&road, 400);
	g_object_set (road.is, "throttle", 0.0f, "brake", 0.15f, NULL);
	play (&road, 100);
	g_assert_cmpuint (lrg_tire_marks_component_get_n_pieces (road.marks), ==, 0);
	g_assert_false (lrg_tire_marks_component_get_piece (road.marks, 0, corners, &dark));

	/* nor who gets faster just so; locked wheels do */
	g_object_set (road.is, "brake", 0.0f, NULL);
	reach (&road, 12.0f);
	lrg_tire_marks_component_clear (road.marks);
	g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
	play (&road, 40);
	n = lrg_tire_marks_component_get_n_pieces (road.marks);
	g_assert_cmpuint (n, >, 20);
	vehicle = lrg_motor_vehicle_component_get_vehicle (road.is);
	g_assert_true (lrg_motor_vehicle_get_wheel (vehicle, 0, 0, &wheel));
	lrg_tire_get_footprint (lrg_motor_vehicle_get_tire (vehicle, 0, 0), wheel.load, NULL, &width, NULL);
	for (i = 0; i < 4; i++)
	{
		g_assert_true (lrg_tire_marks_component_get_piece (road.marks, i, corners, &dark));
		g_assert_cmpfloat (dark, >, 0.4f);
		g_assert_cmpfloat (dark, <=, 1.0f);
		/* as wide as what touches: the car goes straight on */
		g_assert_cmpfloat_with_epsilon (get_width (corners), (gfloat) width, 0.03f);
		/* on the ground, under a wheel */
		g_assert_cmpfloat (corners[1], >, 0.0f);
		g_assert_cmpfloat (corners[1], <, 0.01f);
		middle = 0.5f * (corners[8] + corners[11]);
		g_assert_cmpfloat_with_epsilon (fabsf (middle), fabsf (wheel.contact[2]), 0.05f);
	}
	/* they reach from where it began to where the front wheels are */
	from = 1e6f;
	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_tire_marks_component_get_piece (road.marks, i, corners, NULL));
		from = MIN (from, corners[0]);
		to = MAX (to, corners[6]);
	}
	g_assert_cmpfloat (fabsf (to - wheel.contact[0]), <, 0.5f);
	g_assert_cmpfloat (to - from, >, 5.0f);

	/* it stands: they stay as they are */
	play (&road, 200);
	n = lrg_tire_marks_component_get_n_pieces (road.marks);
	play (&road, 200);
	g_assert_cmpuint (lrg_tire_marks_component_get_n_pieces (road.marks), ==, n);
	lrg_tire_marks_component_clear (road.marks);
	g_assert_cmpuint (lrg_tire_marks_component_get_n_pieces (road.marks), ==, 0);
	close_road (&road);
}

/* A car that slides sideways draws as wide as its tires are long. */
static void
test_marks_sideways (void)
{
	Road          road;
	LrgMotorWheel wheel;
	gdouble       length, width;
	gfloat        corners[12];

	open_road (&road, "", "", marks);
	play (&road, 60);
	lrg_tire_marks_component_clear (road.marks);
	{
		LrgRigidBodyComponent *body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (road.entity, LRG_TYPE_RIGID_BODY_COMPONENT);
		const gfloat           aside[3] = { 0.0f, 0.0f, 8.0f };

		g_assert_true (lrg_dynamics_world_set_linear_velocity (lrg_world3d_get_physics (road.world), lrg_rigid_body_component_get_body_id (body), aside, NULL));
	}
	play (&road, 20);
	g_assert_cmpuint (lrg_tire_marks_component_get_n_pieces (road.marks), >, 4);
	g_assert_true (lrg_tire_marks_component_get_piece (road.marks, 0, corners, NULL));
	g_assert_true (lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (road.is), 0, 1, &wheel));
	lrg_tire_get_footprint (lrg_motor_vehicle_get_tire (lrg_motor_vehicle_component_get_vehicle (road.is), 0, 1), wheel.load, &length, &width, NULL);
	g_test_message ("%.3f m, a tire touches %.3f m along and %.3f m across", (gdouble) get_width (corners), length, width);
	/* it lies across the way, that is along the car */
	g_assert_cmpfloat (fabsf (corners[9] - corners[6]), >, 0.6f * (gfloat) length);
	close_road (&road);
}

/* On a slope they lie in it. */
static void
test_marks_slope (void)
{
	const gdouble slope = 0.12;
	Road          road;
	gfloat        corners[12];
	guint         i, k, n;

	open_slope (&road, "", slope, "", marks);
	reach (&road, 8.0f);
	g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
	play (&road, 30);
	n = lrg_tire_marks_component_get_n_pieces (road.marks);
	g_assert_cmpuint (n, >, 8);
	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_tire_marks_component_get_piece (road.marks, i, corners, NULL));
		for (k = 0; k < 12; k += 3)
		{
			/* the ground is a box of half a metre up that turns about its middle */
			const gdouble above = -sin (slope) * (gdouble) corners[k] + cos (slope) * ((gdouble) corners[k + 1] + 0.5) - 0.5;

			g_assert_cmpfloat (above, >, 0.0005);
			g_assert_cmpfloat (above, <, 0.006);
		}
	}
	close_road (&road);
}

static guint
count_marks (const gchar *ground)
{
	Road  road;
	guint n;

	open_road (&road, "", ground, marks);
	reach (&road, 10.0f);
	lrg_tire_marks_component_clear (road.marks);
	g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
	play (&road, 60);
	n = lrg_tire_marks_component_get_n_pieces (road.marks);
	close_road (&road);
	return n;
}

static void
test_marks_ground (void)
{
	g_assert_cmpuint (count_marks (""), >, 20);
	g_assert_cmpuint (count_marks (gravel), ==, 0);
	g_assert_cmpuint (count_marks ("      - {type: drive-surface3d, props: {friction: 0.3}}\n"), ==, 0);
}

/* No more than were allowed, and the oldest go. */
static void
test_marks_cap (void)
{
	Road   road;
	gfloat corners[12], oldest;
	guint  i;

	open_road (&road, "", "", marks);
	g_object_set (road.marks, "max-pieces", 64u, NULL);
	reach (&road, 20.0f);
	lrg_tire_marks_component_clear (road.marks);
	g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
	for (i = 0; i < 200 && lrg_tire_marks_component_get_n_pieces (road.marks) < 64; i++)
		play (&road, 1);
	g_assert_true (lrg_tire_marks_component_get_piece (road.marks, 63, corners, NULL));
	oldest = corners[0];
	play (&road, 60);
	g_assert_cmpuint (lrg_tire_marks_component_get_n_pieces (road.marks), ==, 64);
	g_assert_true (lrg_tire_marks_component_get_piece (road.marks, 63, corners, NULL));
	g_assert_cmpfloat (corners[0], >, oldest + 1.0f);
	g_assert_false (lrg_tire_marks_component_get_piece (road.marks, 64, NULL, NULL));
	/* another cap begins anew */
	g_object_set (road.marks, "max-pieces", 128u, NULL);
	g_assert_cmpuint (lrg_tire_marks_component_get_n_pieces (road.marks), ==, 0);
	close_road (&road);
}

/* ==========================================================================
 * Smoke
 * ========================================================================== */

static guint
count_puffs (Road *road)
{
	return lrg_particle_system_get_active_count (lrg_tire_smoke_component_get_system (road->smoke));
}

typedef struct
{
	gdouble mean[3];
	gdouble highest;
	gdouble sum;
	guint   n;
} Cloud;

static void
add_puff (const LrgParticle *particle,
          gpointer           user_data)
{
	Cloud *cloud = user_data;

	cloud->mean[0] += (gdouble) particle->position_x;
	cloud->mean[1] += (gdouble) particle->position_y;
	cloud->mean[2] += (gdouble) particle->position_z;
	cloud->highest = MAX (cloud->highest, (gdouble) particle->position_y);
	cloud->sum += (gdouble) particle->position_x * 3.0 + (gdouble) particle->position_y * 5.0 + (gdouble) particle->position_z * 7.0;
	cloud->n++;
}

static Cloud
see_cloud (Road *road)
{
	Cloud cloud;
	guint k;

	memset (&cloud, 0, sizeof cloud);
	lrg_particle_system_foreach_active (lrg_tire_smoke_component_get_system (road->smoke), add_puff, &cloud);
	for (k = 0; k < 3 && cloud.n > 0; k++)
		cloud.mean[k] /= (gdouble) cloud.n;
	return cloud;
}

/* From 20 m/s with all wheels locked. */
static Cloud
smoke_out (const gchar *ground,
           const gchar *parts,
           guint        steps,
           gfloat      *heat)
{
	Road  road;
	Cloud cloud;

	open_road (&road, "", ground, parts);
	reach (&road, 20.0f);
	lrg_particle_system_clear (lrg_tire_smoke_component_get_system (road.smoke));
	g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
	play (&road, steps);
	if (heat != NULL)
		*heat = lrg_tire_smoke_component_get_heat (road.smoke, 0, 0);
	cloud = see_cloud (&road);
	close_road (&road);
	return cloud;
}

static void
test_smoke_heat (void)
{
	Road          road;
	LrgMotorWheel wheel;
	Cloud         one, two;
	gfloat        heat;
	guint         i;

	open_road (&road, "", "", smokes);
	g_assert_nonnull (road.smoke);
	/* who drives gently does not smoke */
	g_object_set (road.is, "throttle", 0.15f, NULL);
	play (&road, 400);
	g_assert_cmpuint (count_puffs (&road), ==, 0);
	g_assert_cmpfloat (lrg_tire_smoke_component_get_heat (road.smoke, 0, 0), <, 2000.0f);
	/* locked tires do, near where they are, and it clears */
	reach (&road, 20.0f);
	g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
	play (&road, 60);
	g_assert_cmpfloat (lrg_tire_smoke_component_get_heat (road.smoke, 0, 0), >, 20000.0f);
	g_assert_cmpuint (count_puffs (&road), >, 30);
	g_assert_true (lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (road.is), 0, 0, &wheel));
	one = see_cloud (&road);
	g_assert_cmpfloat (one.mean[0], <, (gdouble) wheel.contact[0]);
	g_assert_cmpfloat (one.mean[0], >, (gdouble) wheel.contact[0] - 25.0);
	g_assert_cmpfloat (one.mean[1], >, 0.0);
	g_assert_cmpfloat (fabs (one.mean[2]), <, 0.4);
	g_assert_cmpfloat (one.highest, <, 3.0);
	play (&road, 600);
	g_assert_cmpuint (count_puffs (&road), ==, 0);
	g_assert_cmpfloat (lrg_tire_smoke_component_get_heat (road.smoke, 0, 0), <, 100.0f);
	g_assert_cmpfloat (lrg_tire_smoke_component_get_heat (road.smoke, 99, 0), ==, 0.0f);
	g_assert_cmpfloat (lrg_tire_smoke_component_get_heat (road.smoke, 0, 99), ==, 0.0f);
	close_road (&road);

	/* the same drive smokes the same */
	one = smoke_out ("", smokes, 60, NULL);
	two = smoke_out ("", smokes, 60, NULL);
	g_assert_cmpuint (one.n, ==, two.n);
	g_assert_true (one.sum == two.sum);

	/* stones do not */
	one = smoke_out (gravel, smokes, 60, &heat);
	g_assert_cmpuint (one.n, ==, 0);
	g_assert_cmpfloat (heat, <, 1000.0f);
	/* and never more than were allowed */
	for (i = 20; i < 100; i += 40)
		g_assert_cmpuint (smoke_out ("", "      - {type: tire-smoke3d, props: {max-puffs: 16}}\n", i + 40, NULL).n, <=, 16);
}

/* It goes with the air of the level: the wind blows to the side of the car. */
static void
test_smoke_wind (void)
{
	static const gchar blows[] =
		"  - name: Weather\n"
		"    components:\n"
		"      - {type: air-flow3d, props: {size-x: 240, size-y: 12, size-z: 40, cell: 2, wind-speed: 8, wind-heading: 90}}\n";
	gdouble aside[2];
	guint   i;

	for (i = 0; i < 2; i++)
	{
		Road road;

		open_road (&road, i == 0 ? "" : blows, "", smokes);
		reach (&road, 20.0f);
		g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
		play (&road, 90);
		aside[i] = see_cloud (&road).mean[2] - (gdouble) lrg_entity3d_peek_world_matrix (road.entity)[14];
		close_road (&road);
	}
	g_test_message ("%.2f m aside without wind, %.2f m with it", aside[0], aside[1]);
	g_assert_cmpfloat (fabs (aside[0]), <, 0.3);
	g_assert_cmpfloat (aside[1], >, 0.8);
}

/* Every one of the @n puffs of @in is in one group and only there, and in its box. */
static void
check_groups (const SmokePuff  *in,
              guint             n,
              const SmokePuff  *out,
              const SmokeGroup *groups,
              guint             n_groups)
{
	g_autofree gboolean *seen = g_new0 (gboolean, n + 1);
	guint                at = 0, i, j, k;

	g_assert_cmpuint (n_groups, <=, SMOKE_GROUPS);
	for (i = 0; i < n_groups; i++)
	{
		g_assert_cmpuint (groups[i].first, ==, at);
		g_assert_cmpuint (groups[i].n, >, 0);
		at += groups[i].n;
		for (j = groups[i].first; j < at; j++)
		{
			/* its number is in the seed */
			const guint which = (guint) out[j].seed;

			g_assert_cmpuint (which, <, n);
			g_assert_false (seen[which]);
			seen[which] = TRUE;
			g_assert_cmpmem (&out[j], sizeof (SmokePuff), &in[which], sizeof (SmokePuff));
			for (k = 0; k < 3; k++)
			{
				g_assert_cmpfloat (out[j].place[k] - out[j].radius, >=, groups[i].low[k]);
				g_assert_cmpfloat (out[j].place[k] + out[j].radius, <=, groups[i].high[k]);
			}
		}
	}
	g_assert_cmpuint (at, ==, n);
}

/* Puffs become groups that the renderer can put in order. */
static void
test_smoke_groups (void)
{
	static const guint    many[] = { 0, 1, 2, 47, 48, 49, 600, 3000 };
	g_autoptr(GRand)      rand = g_rand_new_with_seed (46);
	g_autofree SmokePuff *in = g_new0 (SmokePuff, 3000);
	g_autofree SmokePuff *out = g_new0 (SmokePuff, 3000);
	g_autofree SmokePuff *again = g_new0 (SmokePuff, 3000);
	SmokeGroup            groups[SMOKE_GROUPS], twice[SMOKE_GROUPS];
	const gfloat          eye[3] = { 0.0f, 1.0f, 50.0f };
	guint                 round, size, n, i, k;

	/* from a dense cloud to puffs that are all far from each other */
	for (round = 0; round < 6; round++)
		for (size = 0; size < G_N_ELEMENTS (many); size++)
		{
			const gdouble wide = 0.4 * pow (4.0, round);

			for (i = 0; i < many[size]; i++)
			{
				for (k = 0; k < 3; k++)
					in[i].place[k] = (gfloat) g_rand_double_range (rand, -wide, wide);
				in[i].radius = (gfloat) g_rand_double_range (rand, 0.05, 2.0);
				in[i].thick = (gfloat) g_rand_double (rand);
				in[i].seed = (gfloat) i;
			}
			n = smoke_share_out (in, many[size], out, groups);
			g_assert_true ((n == 0) == (many[size] == 0));
			check_groups (in, many[size], out, groups, n);
			/* the same puffs, the same groups */
			g_assert_cmpuint (smoke_share_out (in, many[size], again, twice), ==, n);
			g_assert_cmpmem (again, many[size] * sizeof (SmokePuff), out, many[size] * sizeof (SmokePuff));
			g_assert_cmpmem (twice, n * sizeof (SmokeGroup), groups, n * sizeof (SmokeGroup));
			/* and they are all in their boxes when these reach out to the eye */
			for (i = 0; i < n; i++)
				smoke_reach_out (&groups[i], eye);
			check_groups (in, many[size], out, groups, n);
		}

	/* one group for what lies together, two for what does not, and small puffs apart from
	 * the large ones among them */
	memset (in, 0, 4 * sizeof (SmokePuff));
	for (i = 0; i < 4; i++)
	{
		in[i].place[0] = 0.2f + 0.2f * (gfloat) i;
		in[i].radius = 0.3f;
		in[i].seed = (gfloat) i;
	}
	g_assert_cmpuint (smoke_share_out (in, 4, out, groups), ==, 1);
	in[2].place[0] = 5.5f;
	g_assert_cmpuint (smoke_share_out (in, 4, out, groups), ==, 2);
	in[1].radius = 1.5f;
	g_assert_cmpuint (smoke_share_out (in, 4, out, groups), ==, 3);

	/* a box ends up with its middle a radius nearer to the eye */
	in[0].place[0] = 0.0f;
	g_assert_cmpuint (smoke_share_out (in, 1, out, groups), ==, 1);
	smoke_reach_out (&groups[0], eye);
	{
		gfloat far = 0.0f;

		for (k = 0; k < 3; k++)
			far += powf (0.5f * (groups[0].low[k] + groups[0].high[k]) - eye[k], 2.0f);
		g_assert_cmpfloat_with_epsilon (sqrtf (far), sqrtf (1.0f + 2500.0f) - 0.3f, 1e-3f);
	}
	/* never beyond an eye in it, nor when the eye is its middle */
	smoke_reach_out (&groups[0], in[0].place);
	g_assert_true (isfinite (groups[0].low[0]) && isfinite (groups[0].high[2]));
}

/* What the renderer gets of a car that smokes: items that together have each puff once. */
static void
test_smoke_items (void)
{
	Road                     road;
	g_autoptr(LrgRenderList) list = lrg_render_list_new ();
	g_autoptr(LrgCamera3D)   camera = lrg_camera3d_new ();
	const SmokeCloud        *cloud = NULL;
	guint                    items = 0, puffs = 0, i, k;
	gfloat                   nearest = G_MAXFLOAT, farthest = 0.0f, at[3];
	gboolean                 got[SMOKE_GROUPS] = { FALSE };

	open_road (&road, "", "", smokes);
	reach (&road, 20.0f);
	g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
	play (&road, 60);
	lrg_world3d_set_frustum_culling (road.world, FALSE);
	lrg_entity3d_get_world_position (road.entity, at);
	lrg_camera3d_set_position_xyz (camera, at[0] - 25.0f, 1.5f, 5.0f);
	lrg_camera3d_set_target_xyz (camera, at[0], 0.5f, 0.0f);
	lrg_world3d_collect_render (road.world, LRG_CAMERA (camera), list);
	for (i = 0; i < lrg_render_list_get_n_items (list, LRG_RENDER_CATEGORY_TRANSPARENT); i++)
	{
		const LrgRenderItem *item = lrg_render_list_get_item (list, LRG_RENDER_CATEGORY_TRANSPARENT, i);
		const SmokeItem     *part = item->user_data;
		const SmokeGroup    *group;
		guint                j;

		if (item->component != LRG_COMPONENT (road.smoke))
			continue;
		g_assert_true (cloud == NULL || cloud == part->cloud);
		cloud = part->cloud;
		g_assert_cmpuint (part->group, <, cloud->n_groups);
		g_assert_false (got[part->group]);
		got[part->group] = TRUE;
		group = &cloud->groups[part->group];
		for (j = group->first; j < group->first + group->n; j++)
		{
			const SmokePuff *puff = &cloud->puffs[j];

			g_assert_cmpfloat (puff->place[0] - puff->radius, >=, item->bounds.min.x);
			g_assert_cmpfloat (puff->place[0] + puff->radius, <=, item->bounds.max.x);
			g_assert_cmpfloat (puff->place[1] - puff->radius, >=, item->bounds.min.y);
			g_assert_cmpfloat (puff->place[1] + puff->radius, <=, item->bounds.max.y);
			g_assert_cmpfloat (puff->place[2] - puff->radius, >=, item->bounds.min.z);
			g_assert_cmpfloat (puff->place[2] + puff->radius, <=, item->bounds.max.z);
		}
		puffs += group->n;
		items++;
		nearest = MIN (nearest, item->view_depth);
		farthest = MAX (farthest, item->view_depth);
	}
	g_assert_nonnull (cloud);
	/* never more than the cap, and spread out in depth */
	g_assert_cmpuint (items, >, 3);
	g_assert_cmpuint (items, <=, SMOKE_GROUPS);
	g_assert_cmpuint (items, ==, cloud->n_groups);
	g_assert_cmpuint (puffs, ==, cloud->n_puffs);
	g_assert_cmpfloat (farthest - nearest, >, 1.0f);
	for (k = 0; k < cloud->n_groups; k++)
		g_assert_true (got[k]);
	/* those that are not drawn are the ones too thin to see */
	g_assert_cmpuint (puffs, <=, count_puffs (&road));
	g_assert_cmpuint (puffs * 2, >, count_puffs (&road));
	/* the list may outlive the car */
	close_road (&road);
	lrg_render_list_clear (list);
}

/* The car goes while it smokes. */
static void
test_smoke_goes (void)
{
	Road               road;
	LrgParticleSystem *system;

	open_road (&road, "", "", smokes);
	reach (&road, 20.0f);
	g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
	play (&road, 60);
	g_assert_cmpuint (count_puffs (&road), >, 30);
	/* without its vehicle no more come, and what is there clears */
	lrg_component_set_enabled (LRG_COMPONENT (road.is), FALSE);
	g_object_set (road.is, "brake", 0.0f, NULL);
	play (&road, 700);
	g_assert_cmpuint (count_puffs (&road), ==, 0);
	lrg_component_set_enabled (LRG_COMPONENT (road.is), TRUE);

	system = g_object_ref (lrg_tire_smoke_component_get_system (road.smoke));
	g_object_add_weak_pointer (G_OBJECT (system), (gpointer *) &system);
	lrg_world3d_remove_entity (road.world, road.entity);
	play (&road, 5);
	close_road (&road);
	/* only we hold it */
	g_object_unref (system);
	g_assert_null (system);
	{
		g_autoptr(LrgTireSmokeComponent) alone = lrg_tire_smoke_component_new ();

		g_assert_nonnull (lrg_tire_smoke_component_get_system (alone));
	}
}

/* ==========================================================================
 * On the screen
 * ========================================================================== */

/* The mean of a few pixels about the middle, 0 to 255. */
static gdouble
draw (Road               *road,
      LrgWorld3DRenderer *renderer,
      LrgCamera3D        *camera)
{
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new (W, H);
	guint8                     *data;
	gdouble                     sum = 0.0;
	gint                        x, y;

	lrg_world3d_renderer_render (renderer, road->world, camera, target, W, H);
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (target);
	data = rlReadScreenPixels (W, H);
	grl_render_texture_end (target);
	for (y = H / 2 - 4; y < H / 2 + 4; y++)
		for (x = W / 2 - 4; x < W / 2 + 4; x++)
			sum += data[4 * (y * W + x)] + data[4 * (y * W + x) + 1] + data[4 * (y * W + x) + 2];
	MemFree (data);
	return sum / (3.0 * 64.0);
}

/* A camera above looks straight down at a place. */
static void
look_down (LrgCamera3D *camera,
           gfloat       x,
           gfloat       z)
{
	lrg_camera3d_set_position_xyz (camera, x, 2.0f, z + 0.05f);
	lrg_camera3d_set_target_xyz (camera, x, 0.0f, z);
	lrg_camera3d_set_fovy (camera, 40.0f);
}

static const gchar scenery[] =
	"  - name: Sun\n"
	"    transform: {rotation: [-1, 0.4, 0]}\n"
	"    visual: {kind: light, params: {light_type: directional, intensity: 1.0}}\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -0.05, 0]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 300, size_y: 0.1, size_z: 300}}\n";

static void
test_marks_seen (void)
{
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	Road                          road;
	gfloat                        corners[12], x, z;
	gdouble                       bare, on;

	if (window == NULL)
	{
		g_test_skip ("no window");
		return;
	}
	open_road (&road, scenery, "", marks);
	renderer = lrg_world3d_renderer_new ();
	camera = lrg_camera3d_new ();
	reach (&road, 10.0f);
	g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
	play (&road, 120);
	g_assert_true (lrg_tire_marks_component_get_piece (road.marks, 30, corners, NULL));
	x = 0.25f * (corners[0] + corners[3] + corners[6] + corners[9]);
	z = 0.25f * (corners[2] + corners[5] + corners[8] + corners[11]);
	look_down (camera, x, z);
	(void) draw (&road, renderer, camera);
	on = draw (&road, renderer, camera);
	/* half a metre beside it is bare ground, and all is that without them */
	look_down (camera, x, z + (z < 0.0f ? 0.5f : -0.5f));
	bare = draw (&road, renderer, camera);
	look_down (camera, x, z);
	g_object_set (road.marks, "strength", 0.0f, NULL);
	g_test_message ("on the mark %.1f, beside it %.1f, without it %.1f", on, bare, draw (&road, renderer, camera));
	g_assert_cmpfloat (bare, >, 40.0);
	g_assert_cmpfloat (on, <, 0.8 * bare);
	g_assert_cmpfloat (fabs (draw (&road, renderer, camera) - bare), <, 2.0);
	g_object_set (road.marks, "strength", 1.0f, NULL);
	g_assert_cmpfloat (draw (&road, renderer, camera), <, on);
	/* nobody sees them from too far away */
	g_object_set (road.marks, "distance", 1.5f, NULL);
	g_assert_cmpfloat (fabs (draw (&road, renderer, camera) - bare), <, 2.0);
	close_road (&road);
	lrg_world3d_renderer_release (renderer);
}

/* It is seen before the ground, and gone when nobody wants it. */
static void
test_smoke_seen (void)
{
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	Road                          road;
	Cloud                         cloud;
	gdouble                       bare, on, thick;

	if (window == NULL)
	{
		g_test_skip ("no window");
		return;
	}
	open_road (&road, scenery, "", smokes);
	renderer = lrg_world3d_renderer_new ();
	camera = lrg_camera3d_new ();
	reach (&road, 20.0f);
	g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
	play (&road, 100);
	cloud = see_cloud (&road);
	look_down (camera, (gfloat) cloud.mean[0], (gfloat) cloud.mean[2]);
	lrg_camera3d_set_position_xyz (camera, (gfloat) cloud.mean[0], 9.0f, (gfloat) cloud.mean[2] + 0.05f);
	(void) draw (&road, renderer, camera);
	on = draw (&road, renderer, camera);
	g_object_set (road.smoke, "density", 0.0f, NULL);
	bare = draw (&road, renderer, camera);
	g_object_set (road.smoke, "density", 6.0f, NULL);
	thick = draw (&road, renderer, camera);
	g_test_message ("without %.1f, with %.1f, six times as thick %.1f", bare, on, thick);
	g_assert_cmpfloat (fabs (on - bare), >, 3.0);
	g_assert_cmpfloat (fabs (thick - bare), >, 1.3 * fabs (on - bare));
	g_object_set (road.smoke, "distance", 3.0f, NULL);
	g_assert_cmpfloat (fabs (draw (&road, renderer, camera) - bare), <, 0.5);
	close_road (&road);
	lrg_world3d_renderer_release (renderer);
}

/* ==========================================================================
 * All of them
 * ========================================================================== */

/* What the vehicle with its body is after a drive with slides, to the bit. */
static GBytes *
drive_about (const gchar *nodes,
             const gchar *parts)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	Road                      road;

	open_road (&road, nodes, "", parts);
	g_object_set (road.is, "throttle", 1.0f, NULL);
	play (&road, 200);
	g_object_set (road.is, "steer", 1.0f, NULL);
	play (&road, 90);
	g_object_set (road.is, "steer", -0.5f, "brake", 1.0f, "throttle", 0.0f, NULL);
	play (&road, 40);
	if (road.marks != NULL)
		g_assert_cmpuint (lrg_tire_marks_component_get_n_pieces (road.marks), >, 50);
	if (road.smoke != NULL)
		g_assert_cmpuint (lrg_particle_system_get_active_count (lrg_tire_smoke_component_get_system (road.smoke)), >, 10);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (road.is), buffer);
	close_road (&road);
	return lrg_state_buffer_to_bytes (buffer);
}

static void
test_never_felt (void)
{
	g_autofree gchar  *all = g_strconcat (sounds, marks, smokes, NULL);
	g_autoptr(GBytes)  bare = drive_about ("", "");
	g_autoptr(GBytes)  with = drive_about (air, all);

	g_assert_cmpuint (g_bytes_get_size (bare), >, 500);
	g_assert_cmpmem (g_bytes_get_data (bare, NULL), g_bytes_get_size (bare), g_bytes_get_data (with, NULL), g_bytes_get_size (with));
}

/* What they are at first is what their properties say, and odd numbers do no harm. */
static void
test_properties (void)
{
	const GType types[] = { LRG_TYPE_VEHICLE_SOUND_COMPONENT, LRG_TYPE_TIRE_MARKS_COMPONENT, LRG_TYPE_TIRE_SMOKE_COMPONENT };
	guint       t, i, n;

	for (t = 0; t < G_N_ELEMENTS (types); t++)
	{
		g_autoptr(GObject)      is = g_object_new (types[t], NULL);
		g_autofree GParamSpec **all = g_object_class_list_properties (G_OBJECT_GET_CLASS (is), &n);

		for (i = 0; i < n; i++)
		{
			g_auto(GValue) value = G_VALUE_INIT;

			if (all[i]->owner_type != types[t])
				continue;
			g_value_init (&value, all[i]->value_type);
			g_object_get_property (is, all[i]->name, &value);
			g_assert_true (g_param_value_defaults (all[i], &value));
			g_assert_cmpstr (g_param_spec_get_blurb (all[i]), !=, NULL);
			g_object_set_property (is, all[i]->name, &value);
		}
	}
	{
		g_autoptr(LrgTireMarksComponent) alone = lrg_tire_marks_component_new ();

		lrg_tire_marks_component_clear (alone);
		g_assert_cmpuint (lrg_tire_marks_component_get_n_pieces (alone), ==, 0);
	}
}

int
main (int    argc,
      char **argv)
{
	int failed;

	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", TRUE);
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	if (g_getenv ("DISPLAY") != NULL)
	{
		SetTraceLogLevel (LOG_WARNING);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (W, H, "marks");
		if (!IsWindowReady ())
			g_clear_object (&window);
	}

	g_test_add_func ("/vehicle-effects/sound/values", test_sound_values);
	g_test_add_func ("/vehicle-effects/sound/ground", test_sound_ground);
	g_test_add_func ("/vehicle-effects/sound/silence", test_sound_silence);
	g_test_add_func ("/vehicle-effects/sound/below", test_sound_below);
	g_test_add_func ("/vehicle-effects/sound/again", test_sound_again);
	g_test_add_func ("/vehicle-effects/sound/goes-away", test_sound_goes_away);
	g_test_add_func ("/vehicle-effects/sound/electric", test_sound_electric);
	g_test_add_func ("/vehicle-effects/sound/hybrid", test_sound_hybrid);
	g_test_add_func ("/vehicle-effects/marks/sliding", test_marks_sliding);
	g_test_add_func ("/vehicle-effects/marks/sideways", test_marks_sideways);
	g_test_add_func ("/vehicle-effects/marks/slope", test_marks_slope);
	g_test_add_func ("/vehicle-effects/marks/ground", test_marks_ground);
	g_test_add_func ("/vehicle-effects/marks/cap", test_marks_cap);
	g_test_add_func ("/vehicle-effects/marks/seen", test_marks_seen);
	g_test_add_func ("/vehicle-effects/smoke/heat", test_smoke_heat);
	g_test_add_func ("/vehicle-effects/smoke/wind", test_smoke_wind);
	g_test_add_func ("/vehicle-effects/smoke/groups", test_smoke_groups);
	g_test_add_func ("/vehicle-effects/smoke/items", test_smoke_items);
	g_test_add_func ("/vehicle-effects/smoke/goes", test_smoke_goes);
	g_test_add_func ("/vehicle-effects/smoke/seen", test_smoke_seen);
	g_test_add_func ("/vehicle-effects/asked", test_asked);
	g_test_add_func ("/vehicle-effects/never-felt", test_never_felt);
	g_test_add_func ("/vehicle-effects/properties", test_properties);
	failed = g_test_run ();
	g_clear_object (&window);
	lrg_engine_shutdown (lrg_engine_get_default ());
	return failed;
}
