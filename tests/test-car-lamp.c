/* test-car-lamp.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is seen and heard of the electrics of a car: lamps that follow their loads, with the
 * system and without it, the horn and the relay of the indicators.
 */

#include "lrg-test-car.h"

#define RATE 48000u

/* ==========================================================================
 * Lamps
 * ========================================================================== */

typedef struct
{
	TestCar                   car;
	LrgEntity3D              *entity;
	LrgCarLampComponent      *is;
	LrgLampComponent         *lamp;
	LrgLightComponent        *light;
	LrgMeshRendererComponent *mesh;
} Lamp;

/* A lens with a lamp3d on an entity of the car, and a light below it. */
static void
open_lamp (Lamp        *lamp,
           const gchar *loads,
           const gchar *more,
           gboolean     electric,
           gboolean     with_lamp)
{
	g_autoptr(LrgEntity3D)              below = lrg_entity3d_new ();
	g_autoptr(LrgLightComponent)        light = g_object_new (LRG_TYPE_LIGHT_COMPONENT, "intensity", 3.0f, NULL);
	g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new ();
	g_autoptr(LrgCarLampComponent)      is = lrg_car_lamp_component_new (loads);
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();

	memset (lamp, 0, sizeof *lamp);
	test_car_open (&lamp->car, more, electric ? "car-electric" : NULL);
	lrg_mesh_renderer_component_set_emission (mesh, 1.0f, 0.9f, 0.8f, 5.0f);
	g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh)));
	g_assert_true (lrg_entity3d_add_component (below, LRG_COMPONENT (light)));
	lrg_entity3d_add_child (entity, below);
	if (with_lamp)
	{
		g_autoptr(LrgLampComponent) has = lrg_lamp_component_new ();

		g_object_set (has, "on", FALSE, "color-r", 1.0f, "color-g", 0.9f, "color-b", 0.8f, NULL);
		g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (has)));
	}
	g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (is)));
	lrg_entity3d_add_child (lamp->car.entity, entity);
	lamp->entity = entity;
	lamp->is = is;
	lamp->light = light;
	lamp->mesh = mesh;
	lamp->lamp = (LrgLampComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_LAMP_COMPONENT);
}

static void
play (Lamp  *lamp,
      guint  frames)
{
	test_car_play (&lamp->car, frames);
	lamp->lamp = (LrgLampComponent *) lrg_entity3d_get_component (lamp->entity, LRG_TYPE_LAMP_COMPONENT);
}

static gfloat
get_glow (Lamp *lamp)
{
	gfloat strength;

	g_object_get (lamp->mesh, "emission-strength", &strength, NULL);
	return strength;
}

static void
throw_switch (Lamp         *lamp,
              LrgCarLights  lights,
              gint          indicator)
{
	LrgCarSwitches switches;

	lrg_motor_vehicle_component_get_switches (lamp->car.is, &switches);
	switches.lights = lights;
	switches.indicator = indicator;
	lrg_motor_vehicle_component_set_switches (lamp->car.is, &switches);
}

static LrgCarElectrics *
get_electrics (Lamp *lamp)
{
	return (LrgCarElectrics *) lrg_motor_vehicle_component_get_system (lamp->car.is, LRG_VEHICLE_SYSTEM_ELECTRIC);
}

/* Without the system: they just shine when they are switched on. */
static void
test_stand_in (void)
{
	Lamp lamp;

	open_lamp (&lamp, "low", NULL, FALSE, TRUE);
	play (&lamp, 2);
	g_assert_null (get_electrics (&lamp));
	g_assert_cmpfloat (lrg_car_lamp_component_get_level (lamp.is), ==, 0.0f);
	g_assert_cmpfloat (get_glow (&lamp), ==, 0.0f);
	g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (lamp.light)));
	throw_switch (&lamp, LRG_CAR_LIGHTS_LOW, 0);
	play (&lamp, 2);
	g_assert_cmpfloat (lrg_car_lamp_component_get_level (lamp.is), ==, 1.0f);
	g_assert_cmpfloat_with_epsilon (get_glow (&lamp), 5.0f, 1e-4f);
	g_assert_true (lrg_component_get_enabled (LRG_COMPONENT (lamp.light)));
	g_assert_cmpfloat_with_epsilon (lrg_light_component_get_intensity (lamp.light), 3.0f, 1e-4f);
	/* the light goes by its 2.2th power, the glow does not */
	g_object_set (lamp.is, "brightness", 0.5f, NULL);
	play (&lamp, 2);
	g_assert_cmpfloat (lrg_car_lamp_component_get_level (lamp.is), ==, 1.0f);
	g_assert_cmpfloat_with_epsilon (get_glow (&lamp), 2.5f, 1e-4f);
	g_assert_cmpfloat_with_epsilon (lrg_light_component_get_intensity (lamp.light), 3.0f * powf (0.5f, 1.0f / 2.2f), 1e-3f);
	throw_switch (&lamp, LRG_CAR_LIGHTS_OFF, 0);
	play (&lamp, 2);
	g_assert_cmpfloat (get_glow (&lamp), ==, 0.0f);
	test_car_close (&lamp.car);
}

/* Side and brake lamp in one: both together are brighter than one. */
static void
test_weights (void)
{
	Lamp lamp;

	open_lamp (&lamp, " side : 0.25 ,brake", NULL, FALSE, TRUE);
	throw_switch (&lamp, LRG_CAR_LIGHTS_SIDE, 0);
	play (&lamp, 2);
	g_assert_cmpfloat_with_epsilon (lrg_car_lamp_component_get_level (lamp.is), 0.25f, 1e-5f);
	g_object_set (lamp.car.is, "brake", 1.0f, NULL);
	play (&lamp, 2);
	g_assert_cmpfloat_with_epsilon (lrg_car_lamp_component_get_level (lamp.is), 1.25f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (get_glow (&lamp), 6.25f, 1e-3f);
	test_car_close (&lamp.car);
}

/* Both sides blink in the time that UN R48 wants: 60 to 120 a minute. */
static void
test_blinks (void)
{
	guint with;

	for (with = 0; with < 2; with++)
	{
		Lamp     lamp;
		guint    i, lights = 0, n = 0;
		gboolean was = FALSE;

		open_lamp (&lamp, "left", NULL, with == 1, TRUE);
		throw_switch (&lamp, LRG_CAR_LIGHTS_OFF, 1);
		play (&lamp, 60);
		g_assert_cmpfloat (get_glow (&lamp), ==, 0.0f);
		throw_switch (&lamp, LRG_CAR_LIGHTS_OFF, -1);
		for (i = 0; i < 600; i++)
		{
			gboolean is;

			play (&lamp, 1);
			is = get_glow (&lamp) > 0.0f;
			lights += is && !was ? 1 : 0;
			n += is ? 1 : 0;
			was = is;
		}
		/* in ten seconds */
		g_assert_cmpuint (lights, >=, 10);
		g_assert_cmpuint (lights, <=, 20);
		g_assert_cmpuint (n, >, 180);
		g_assert_cmpuint (n, <, 480);
		test_car_close (&lamp.car);
	}
}

/* One dead bulb is dark, the other one is not; a weak battery makes them dim and red. */
static void
test_electrics (void)
{
	Lamp   lamp;
	gfloat full, green, now;

	open_lamp (&lamp, "low", NULL, TRUE, TRUE);
	throw_switch (&lamp, LRG_CAR_LIGHTS_LOW, 0);
	g_object_set (lamp.is, "bulb", 1, NULL);
	play (&lamp, 120);
	g_assert_nonnull (get_electrics (&lamp));
	full = lrg_car_lamp_component_get_level (lamp.is);
	g_assert_cmpfloat (full, >, 0.7f);
	g_object_get (lamp.lamp, "color-g", &green, NULL);
	g_assert_true (lrg_car_electrics_add_fault_by_name (get_electrics (&lamp), "bulb:low:0", NULL));
	play (&lamp, 2);
	g_assert_cmpfloat (lrg_car_lamp_component_get_level (lamp.is), >, 0.7f);
	g_object_set (lamp.is, "bulb", 0, NULL);
	/* it takes a moment to cool */
	play (&lamp, 60);
	g_assert_cmpfloat (lrg_car_lamp_component_get_level (lamp.is), ==, 0.0f);
	g_assert_cmpfloat (get_glow (&lamp), ==, 0.0f);
	g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (lamp.light)));
	/* as a whole: half of its light */
	g_object_set (lamp.is, "bulb", -1, NULL);
	play (&lamp, 2);
	g_assert_cmpfloat_with_epsilon (lrg_car_lamp_component_get_level (lamp.is), 0.5f * full, 0.08f);

	lrg_car_electrics_repair (get_electrics (&lamp));
	g_object_set (lamp.car.is, "ignition", FALSE, NULL);
	lrg_car_electrics_set_charge (get_electrics (&lamp), 0.02);
	play (&lamp, 120);
	g_assert_cmpfloat (lrg_car_lamp_component_get_level (lamp.is), <, 0.8f * full);
	g_assert_cmpfloat (lrg_car_lamp_component_get_level (lamp.is), >, 0.02f);
	g_object_get (lamp.lamp, "color-g", &now, NULL);
	g_assert_cmpfloat (now, <, green);
	/* with its colour goes nothing for good */
	lrg_component_set_enabled (LRG_COMPONENT (lamp.is), FALSE);
	g_object_get (lamp.lamp, "color-g", &now, NULL);
	g_assert_cmpfloat (now, ==, 0.9f);
	g_assert_false (lrg_lamp_component_get_on (lamp.lamp));
	test_car_close (&lamp.car);
}

/* Without a lamp3d beside it, it makes one and takes it along. */
static void
test_own_lamp (void)
{
	Lamp   lamp;
	gfloat color[3];

	open_lamp (&lamp, "low", NULL, FALSE, FALSE);
	g_object_set (lamp.is, "color-r", 1.0f, "color-g", 0.5f, "color-b", 0.25f, NULL);
	g_assert_null (lamp.lamp);
	throw_switch (&lamp, LRG_CAR_LIGHTS_LOW, 0);
	play (&lamp, 3);
	g_assert_nonnull (lamp.lamp);
	g_assert_cmpfloat_with_epsilon (get_glow (&lamp), 5.0f, 1e-4f);
	lrg_light_component_get_color (lamp.light, color);
	g_assert_cmpfloat_with_epsilon (color[1], 0.5f, 1e-5f);
	g_object_set (lamp.is, "color-g", 0.75f, NULL);
	play (&lamp, 2);
	lrg_light_component_get_color (lamp.light, color);
	g_assert_cmpfloat_with_epsilon (color[1], 0.75f, 1e-5f);
	g_assert_true (lrg_entity3d_remove_component (lamp.entity, LRG_COMPONENT (lamp.is)));
	g_assert_null (lrg_entity3d_get_component (lamp.entity, LRG_TYPE_LAMP_COMPONENT));
	g_assert_cmpfloat_with_epsilon (get_glow (&lamp), 5.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon (lrg_light_component_get_intensity (lamp.light), 3.0f, 1e-4f);
	test_car_close (&lamp.car);
}

/* A lamp that somebody switched on by hand shines, whatever the car says; one on no car is
 * left alone; one on a car that is switched off is dark. */
static void
test_others (void)
{
	Lamp lamp;

	open_lamp (&lamp, "low", NULL, FALSE, TRUE);
	play (&lamp, 2);
	lrg_lamp_component_set_on (lamp.lamp, TRUE);
	play (&lamp, 2);
	g_assert_cmpfloat_with_epsilon (get_glow (&lamp), 5.0f, 1e-4f);
	throw_switch (&lamp, LRG_CAR_LIGHTS_LOW, 0);
	play (&lamp, 2);
	throw_switch (&lamp, LRG_CAR_LIGHTS_OFF, 0);
	play (&lamp, 2);
	g_assert_true (lrg_lamp_component_get_on (lamp.lamp));
	lrg_lamp_component_set_on (lamp.lamp, FALSE);
	throw_switch (&lamp, LRG_CAR_LIGHTS_LOW, 0);
	play (&lamp, 2);
	g_assert_cmpfloat_with_epsilon (get_glow (&lamp), 5.0f, 1e-4f);
	lrg_component_set_enabled (LRG_COMPONENT (lamp.car.is), FALSE);
	play (&lamp, 2);
	g_assert_cmpfloat (get_glow (&lamp), ==, 0.0f);
	lrg_component_set_enabled (LRG_COMPONENT (lamp.car.is), TRUE);
	play (&lamp, 2);
	g_assert_cmpfloat_with_epsilon (get_glow (&lamp), 5.0f, 1e-4f);
	/* taken off the car: it is dark, as its lamp3d says, and may be lit by it */
	g_object_ref (lamp.entity);
	lrg_entity3d_remove_child (lamp.car.entity, lamp.entity);
	lrg_world3d_add_entity (lamp.car.world, lamp.entity);
	play (&lamp, 2);
	g_assert_cmpfloat (get_glow (&lamp), ==, 0.0f);
	lrg_lamp_component_set_on (lamp.lamp, TRUE);
	play (&lamp, 2);
	g_assert_cmpfloat_with_epsilon (get_glow (&lamp), 5.0f, 1e-4f);
	g_object_unref (lamp.entity);
	test_car_close (&lamp.car);
}

static void
test_words (void)
{
	static const gchar *const bad[] = { "lamp", "low: x", "low: -1", "low:", ": 1", "low brake", "low: 1 2", "low: nan" };
	g_autoptr(LrgCarLampComponent) is = lrg_car_lamp_component_new (NULL);
	g_autofree gchar              *loads = NULL;
	gfloat                         brightness, r, g, b;
	gint                           bulb;
	guint                          i;

	g_object_get (is, "loads", &loads, "bulb", &bulb, "brightness", &brightness, "color-r", &r, "color-g", &g, "color-b", &b, NULL);
	g_assert_cmpstr (loads, ==, "");
	g_assert_cmpint (bulb, ==, -1);
	g_assert_cmpfloat (brightness * r * g * b, ==, 1.0f);
	g_assert_cmpfloat (lrg_car_lamp_component_get_level (is), ==, 0.0f);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*no list of loads*");
		g_object_set (is, "loads", bad[i], NULL);
		g_test_assert_expected_messages ();
	}
	g_object_set (is, "loads", "side: 0.3, brake,", NULL);
}

/* Mud on the body beside a lamp dims it, as much as it hides, and rain or a hose brings it back. */
static void
test_dirty (void)
{
	Lamp                             lamp;
	g_autoptr(LrgEntity3D)           skin = lrg_entity3d_new_with_name ("Skin");
	g_autoptr(LrgConditionComponent) remembers = lrg_condition_component_new ("mild-steel", 0.001);
	LrgWorld3D                      *world;
	g_autoptr(LrgMeshRendererComponent) shape = lrg_mesh_renderer_component_new ();
	const gfloat                     place[3] = { 0.45f, 0.0f, 0.0f };
	gfloat                           at[3];
	gfloat                           clean, dirty;

	open_lamp (&lamp, "low", NULL, FALSE, TRUE);
	lrg_entity3d_set_position (lamp.entity, place);
	world = lrg_entity3d_get_world (lamp.car.entity);
	g_assert_true (lrg_entity3d_add_component (skin, LRG_COMPONENT (shape)));
	g_object_set (remembers, "kinds", "mud", NULL);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "soaking", LRG_SUBSTANCE_SWITCH_ON);
	g_assert_true (lrg_entity3d_add_component (skin, LRG_COMPONENT (remembers)));
	lrg_entity3d_add_child (lamp.car.entity, skin);
	throw_switch (&lamp, LRG_CAR_LIGHTS_LOW, 0);
	play (&lamp, 600);
	clean = get_glow (&lamp);
	g_assert_cmpfloat (clean, >, 0.0f);
	lrg_entity3d_get_world_position (lamp.entity, at);
	g_assert_cmpfloat (lrg_condition_component_happen (remembers, "mud", at, 0.6, 0.5), >, 0.0);
	play (&lamp, 60);
	dirty = get_glow (&lamp);
	g_test_message ("the lamp glows with %.2f, with mud on it %.2f", (gdouble) clean, (gdouble) dirty);
	g_assert_cmpfloat (dirty, <, 0.6f * clean);
	g_assert_cmpfloat (dirty, >, 0.0f);
	/* the body is gone, and its dirt with it */
	lrg_entity3d_remove_child (lamp.car.entity, skin);
	g_clear_object (&skin);
	play (&lamp, 600);
	g_assert_cmpfloat (get_glow (&lamp), ==, clean);
	test_car_close (&lamp.car);
}

/* What twenty lamps of a car cost with each picture. */
static void
test_cost (void)
{
	Lamp   lamp;
	guint  i;
	gint64 from;

	if (!g_test_perf ())
	{
		g_test_skip ("perf only");
		return;
	}
	open_lamp (&lamp, "low", NULL, TRUE, TRUE);
	throw_switch (&lamp, LRG_CAR_LIGHTS_LOW, 0);
	play (&lamp, 10);
	from = g_get_monotonic_time ();
	for (i = 0; i < 100000; i++)
		LRG_COMPONENT_GET_CLASS (lamp.is)->update (LRG_COMPONENT (lamp.is), 0.0f);
	g_test_message ("%.3f us a lamp and picture", (gdouble) (g_get_monotonic_time () - from) / 1e5);
	test_car_close (&lamp.car);
}

/* ==========================================================================
 * Sounds
 * ========================================================================== */

/* Root of the mean square of @frames from now on, in dB, and the most of them. */
static gdouble
hear (LrgCarSound *sound,
      guint        frames,
      gfloat      *most)
{
	g_autofree gfloat *out = g_new0 (gfloat, frames);
	gdouble            sum = 0.0;
	guint              i;

	g_assert_true (lrg_audio_source_render (LRG_AUDIO_SOURCE (sound), out, frames, 1, RATE));
	if (most != NULL)
		*most = 0.0f;
	for (i = 0; i < frames; i++)
	{
		g_assert_true (isfinite (out[i]));
		sum += (gdouble) out[i] * (gdouble) out[i];
		if (most != NULL)
			*most = MAX (*most, fabsf (out[i]));
	}
	return 10.0 * log10 (sum / frames / 4e-10 + 1e-12);
}

/* dB of one frequency in a second of sound. */
static gdouble
get_tone (const gfloat *out,
          gdouble       hertz)
{
	gdouble a = 0.0, b = 0.0;
	guint   i;

	for (i = 0; i < RATE; i++)
	{
		const gdouble window = 1.0 - cos (2.0 * G_PI * i / RATE);

		a += out[i] * window * cos (2.0 * G_PI * hertz * i / RATE);
		b += out[i] * window * sin (2.0 * G_PI * hertz * i / RATE);
	}
	return 10.0 * log10 ((a * a + b * b) * 2.0 / ((gdouble) RATE * RATE) / 4e-10 + 1e-12);
}

/* UN R28: 105 to 118 dB(A) at 2 m, that is 6 more at one, and more of it between 1800 and
 * 3550 Hz than above. */
static void
test_horn (void)
{
	g_autoptr(LrgCarSound) sound = lrg_car_sound_new (RATE, 7);
	g_autofree gfloat     *out = g_new0 (gfloat, RATE);
	gdouble                full, weak, middle = 0.0, above = 0.0;
	guint                  i;

	g_assert_cmpfloat (hear (sound, RATE / 10, NULL), <, -100.0);
	lrg_car_sound_set_horn (sound, 1.0f);
	(void) hear (sound, RATE / 4, NULL);
	full = hear (sound, RATE, NULL);
	g_assert_cmpfloat (full, >, 111.0);
	g_assert_cmpfloat (full, <, 124.0);
	g_assert_true (lrg_audio_source_render (LRG_AUDIO_SOURCE (sound), out, RATE, 1, RATE));
	g_assert_cmpfloat (get_tone (out, 400.0), >, get_tone (out, 440.0) + 40.0);
	g_assert_cmpfloat (get_tone (out, 500.0), >, get_tone (out, 540.0) + 40.0);
	for (i = 1; i <= 14; i++)
	{
		guint k;

		for (k = 0; k < 2; k++)
		{
			const gdouble hertz = (k == 0 ? 400.0 : 500.0) * i;
			const gdouble p = pow (10.0, get_tone (out, hertz) / 10.0);

			if (hertz > 3550.0)
				above += p;
			else if (hertz >= 1800.0)
				middle += p;
		}
	}
	g_assert_cmpfloat (middle, >, above);
	/* half of it: 6 dB less, and lower */
	lrg_car_sound_set_horn (sound, 0.5f);
	(void) hear (sound, RATE / 4, NULL);
	weak = hear (sound, RATE, NULL);
	g_assert_cmpfloat_with_epsilon (full - weak, 6.02, 0.3);
	memset (out, 0, RATE * sizeof *out);
	g_assert_true (lrg_audio_source_render (LRG_AUDIO_SOURCE (sound), out, RATE, 1, RATE));
	g_assert_cmpfloat (get_tone (out, 390.0), >, get_tone (out, 400.0) + 30.0);
	/* another one */
	lrg_car_sound_set_pitch (sound, 300.0f);
	lrg_car_sound_set_horn (sound, 1.0f);
	(void) hear (sound, RATE / 4, NULL);
	memset (out, 0, RATE * sizeof *out);
	g_assert_true (lrg_audio_source_render (LRG_AUDIO_SOURCE (sound), out, RATE, 1, RATE));
	g_assert_cmpfloat (get_tone (out, 300.0), >, get_tone (out, 400.0) + 40.0);
	/* and it falls silent, wholly */
	lrg_car_sound_set_horn (sound, NAN);
	(void) hear (sound, RATE, NULL);
	g_assert_cmpfloat (hear (sound, RATE / 10, NULL), <, -100.0);
}

static void
test_click (void)
{
	g_autoptr(LrgCarSound) sound = lrg_car_sound_new (RATE, 3), again = lrg_car_sound_new (RATE, 3);
	gfloat                 closes, opens, same;

	/* told before it is played, as a vehicle does */
	lrg_car_sound_click (sound, TRUE);
	lrg_car_sound_click (again, TRUE);
	lrg_audio_source_reset (LRG_AUDIO_SOURCE (sound));
	(void) hear (sound, 4800, &closes);
	(void) hear (again, 4800, &same);
	g_assert_cmpfloat (closes, ==, same);
	g_assert_cmpfloat (closes, >, 0.005f);
	g_assert_cmpfloat (closes, <, 0.1f);
	g_assert_cmpfloat (hear (sound, 4800, NULL), <, -60.0);
	lrg_car_sound_click (sound, FALSE);
	(void) hear (sound, 4800, &opens);
	g_assert_cmpfloat (opens, >, 0.3f * closes);
	g_assert_cmpfloat (opens, <, closes);
}

static const gchar air[] =
	"type: level\n"
	"name: air\n"
	"nodes:\n"
	"  - name: Ears\n"
	"    transform: {location: [3, 1.5, 0]}\n"
	"    components:\n"
	"      - {type: air-sound3d, props: {size-x: 20, size-y: 10, size-z: 20, cell: 0.5, live-cell: 0}}\n";

/* In a car, with its electrics and without: the horn is one more sound, and so is the relay
 * while it blinks. */
static void
test_vehicle (void)
{
	guint with;

	for (with = 0; with < 2; with++)
	{
		g_autoptr(LrgLevelSerializer)       serializer = lrg_level_serializer_new ();
		g_autoptr(GError)                   error = NULL;
		g_autoptr(LrgLevel)                 level = lrg_level_serializer_load_from_data (serializer, air, -1, &error);
		g_autoptr(LrgAudioMixer)            mixer = lrg_audio_mixer_new (RATE, 2);
		g_autoptr(LrgVehicleSoundComponent) sound = lrg_vehicle_sound_component_new ();
		LrgAirSoundComponent               *ears;
		LrgAirSound                        *all;
		LrgCarSwitches                      switches;
		LrgVehicleSoundReading              now;
		Lamp                                lamp;
		guint                               quiet;

		g_assert_no_error (error);
		open_lamp (&lamp, "low", NULL, with == 1, TRUE);
		g_assert_true (lrg_level_instantiate_3d (level, lamp.car.world, NULL, &error));
		ears = lrg_air_sound_component_find (lamp.car.world);
		all = lrg_air_sound_component_get_sound (ears);
		lrg_air_sound_set_offline (all, TRUE);
		lrg_air_sound_component_set_mixer (ears, mixer);
		lrg_world3d_set_audio_listener (lamp.car.world, lrg_component_get_entity (LRG_COMPONENT (ears)));
		g_assert_true (lrg_entity3d_add_component (lamp.car.entity, LRG_COMPONENT (sound)));
		play (&lamp, 30);
		g_assert_true (lrg_vehicle_sound_component_read (sound, &now));
		quiet = now.n_playing;
		lrg_motor_vehicle_component_get_switches (lamp.car.is, &switches);
		switches.horn = TRUE;
		lrg_motor_vehicle_component_set_switches (lamp.car.is, &switches);
		play (&lamp, 5);
		g_assert_true (lrg_vehicle_sound_component_read (sound, &now));
		g_assert_cmpuint (now.n_playing, ==, quiet + 1);
		g_object_set (sound, "horn-volume", 0.0f, NULL);
		play (&lamp, 2);
		g_assert_true (lrg_vehicle_sound_component_read (sound, &now));
		g_assert_cmpuint (now.n_playing, ==, quiet);
		switches.horn = FALSE;
		switches.hazard = TRUE;
		lrg_motor_vehicle_component_set_switches (lamp.car.is, &switches);
		play (&lamp, 60);
		g_assert_true (lrg_vehicle_sound_component_read (sound, &now));
		g_assert_cmpuint (now.n_playing, ==, quiet + 1);
		g_object_set (sound, "relay-volume", 0.0f, "horn-pitch", 350.0f, NULL);
		play (&lamp, 30);
		g_assert_true (lrg_vehicle_sound_component_read (sound, &now));
		g_assert_cmpuint (now.n_playing, ==, quiet);
		test_car_close (&lamp.car);
	}
}

/* The horn as loud as it is at @at, with a cabin that takes @loss. */
static gdouble
loud_at (const gfloat *at,
         gfloat        loss)
{
	g_autoptr(LrgLevelSerializer)       serializer = lrg_level_serializer_new ();
	g_autoptr(GError)                   error = NULL;
	g_autoptr(LrgLevel)                 level = lrg_level_serializer_load_from_data (serializer, air, -1, &error);
	g_autoptr(LrgAudioMixer)            mixer = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(LrgVehicleSoundComponent) sound = lrg_vehicle_sound_component_new ();
	g_autofree gfloat                  *heard = g_new0 (gfloat, 2 * RATE / 60);
	LrgAirSoundComponent               *ears;
	LrgCarSwitches                      switches;
	Lamp                                lamp;
	gdouble                             sum = 0.0;
	guint                               i, k;

	g_assert_no_error (error);
	open_lamp (&lamp, "low", NULL, FALSE, TRUE);
	g_assert_true (lrg_level_instantiate_3d (level, lamp.car.world, NULL, &error));
	ears = lrg_air_sound_component_find (lamp.car.world);
	lrg_air_sound_set_offline (lrg_air_sound_component_get_sound (ears), TRUE);
	lrg_air_sound_component_set_mixer (ears, mixer);
	lrg_entity3d_set_position (lrg_component_get_entity (LRG_COMPONENT (ears)), at);
	lrg_world3d_set_audio_listener (lamp.car.world, lrg_component_get_entity (LRG_COMPONENT (ears)));
	g_object_set (sound, "cabin-silence", loss, "engine-volume", 0.0f, "tire-volume", 0.0f, "wind-volume", 0.0f, NULL);
	g_assert_true (lrg_entity3d_add_component (lamp.car.entity, LRG_COMPONENT (sound)));
	lrg_motor_vehicle_component_get_switches (lamp.car.is, &switches);
	switches.horn = TRUE;
	lrg_motor_vehicle_component_set_switches (lamp.car.is, &switches);
	for (i = 0; i < 90; i++)
	{
		play (&lamp, 1);
		memset (heard, 0, 2 * RATE / 60 * sizeof (gfloat));
		lrg_audio_source_render (LRG_AUDIO_SOURCE (lrg_air_sound_component_get_sound (ears)), heard, RATE / 60, 2, RATE);
		for (k = 0; i >= 45 && k < 2 * RATE / 60; k++)
			sum += (gdouble) heard[k] * heard[k];
	}
	test_car_close (&lamp.car);
	return 10.0 * log10 (MAX (sum, 1e-30));
}

/* Who sits in the car hears its horn through the cabin, who stands beside it does not. */
static void
test_cabin_silence (void)
{
	const gfloat inside[3] = { -0.2f, 1.1f, -0.35f };
	const gfloat beside[3] = { 0.0f, 1.5f, 3.0f };
	const gdouble open = loud_at (inside, 0.0f), shut = loud_at (inside, 25.0f);

	g_test_message ("in it %.1f dB, through the cabin %.1f", open, shut);
	/* 400 Hz and what is above it */
	g_assert_cmpfloat (open - shut, >, 20.0);
	g_assert_cmpfloat (open - shut, <, 45.0);
	g_assert_cmpfloat (loud_at (beside, 0.0f), ==, loud_at (beside, 25.0f));
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	g_test_add_func ("/car-lamp/stand-in", test_stand_in);
	g_test_add_func ("/car-lamp/weights", test_weights);
	g_test_add_func ("/car-lamp/blinks", test_blinks);
	g_test_add_func ("/car-lamp/electrics", test_electrics);
	g_test_add_func ("/car-lamp/own-lamp", test_own_lamp);
	g_test_add_func ("/car-lamp/others", test_others);
	g_test_add_func ("/car-lamp/words", test_words);
	g_test_add_func ("/car-lamp/dirty", test_dirty);
	g_test_add_func ("/car-lamp/cost", test_cost);
	g_test_add_func ("/car-lamp/sound/horn", test_horn);
	g_test_add_func ("/car-lamp/sound/click", test_click);
	g_test_add_func ("/car-lamp/sound/cabin-silence", test_cabin_silence);
	g_test_add_func ("/car-lamp/sound/vehicle", test_vehicle);
	return g_test_run ();
}
