/* test-firearm-level.c - guns in a level: files, shots, cases, flying bullets, heat and jams
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define DT (1.0f / 60.0f)

typedef struct
{
	LrgWorld3D          *world;
	LrgLevel            *level;
	LrgEntity3D         *entity;
	LrgFirearmComponent *gun;
	LrgAirGunComponent  *muzzle;
	guint                fired;
	guint                clicked;
	guint                thrown;
	guint                live;
	guint                jammed;
	guint                handled;
	guint                hits;
	gdouble              hit_time;
	gfloat               hit_at[3];
	gdouble              speed;
	gdouble              fired_time;
} Range;

static void
on_fired (LrgFirearmComponent *gun,
          gdouble              speed,
          gdouble              time,
          Range               *range)
{
	(void) gun;
	range->fired++;
	range->speed = speed;
	range->fired_time = time;
}

static void
on_clicked (LrgFirearmComponent *gun,
            Range               *range)
{
	(void) gun;
	range->clicked++;
}

static void
on_thrown (LrgFirearmComponent *gun,
           gboolean             live,
           gdouble              speed,
           Range               *range)
{
	(void) gun;
	g_assert_cmpfloat (speed, >, 0.0);
	range->thrown++;
	range->live += live ? 1u : 0u;
}

static void
on_jammed (LrgFirearmComponent *gun,
           LrgActionJam         jam,
           Range               *range)
{
	(void) gun;
	g_assert_cmpint (jam, !=, LRG_ACTION_JAM_NONE);
	range->jammed++;
}

static void
on_handled (LrgFirearmComponent *gun,
            Range               *range)
{
	(void) gun;
	range->handled++;
}

static void
on_hit (LrgAirGunComponent *muzzle,
        const LrgImpact    *blow,
        const gfloat       *at,
        const gfloat       *normal,
        guint               body,
        gdouble             time,
        Range              *range)
{
	(void) muzzle;
	(void) blow;
	(void) normal;
	(void) body;
	if (range->hits++ > 0)
		return;
	range->hit_time = time;
	memcpy (range->hit_at, at, sizeof range->hit_at);
}

/* A gun 1.5 m over a floor, that looks along -Z at a wall @far away. */
static void
open_range (Range       *range,
            const gchar *materials,
            const gchar *props,
            gdouble      far)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *yaml = g_strdup_printf (
		"type: level\n"
		"name: range\n"
		"materials: {%s}\n"
		"nodes:\n"
		"  - name: Floor\n"
		"    transform: {location: [0, -1, 0]}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [400, 1, 400]}]}\n"
		"  - name: Wall\n"
		"    transform: {location: [0, 5, %g]}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [20, 5, 0.5]}]}\n"
		"  - name: Gun\n"
		"    transform: {location: [0, 1.5, 0]}\n"
		"    components:\n"
		"      - {type: firearm3d, props: {%s}}\n"
		"    children:\n"
		"      - name: Muzzle\n"
		"        transform: {location: [0, 0, -0.127]}\n"
		"        components:\n"
		"          - {type: air-gun3d, props: {range: 900}}\n"
		"      - name: Slide\n"
		"      - name: Hammer\n",
		materials, -far - 0.5, props);

	memset (range, 0, sizeof *range);
	range->level = lrg_level_serializer_load_from_data (serializer, yaml, -1, &error);
	g_assert_no_error (error);
	range->world = lrg_world3d_new ();
	(void) lrg_world3d_ensure_physics (range->world);
	g_assert_true (lrg_level_instantiate_3d (range->level, range->world, NULL, &error));
	g_assert_no_error (error);
	range->entity = lrg_world3d_find_by_name (range->world, "Gun");
	range->gun = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (range->entity, LRG_TYPE_FIREARM_COMPONENT));
	range->muzzle = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (range->world, "Muzzle"), LRG_TYPE_AIR_GUN_COMPONENT));
	g_assert_nonnull (range->gun);
	g_assert_nonnull (range->muzzle);
	g_signal_connect (range->gun, "fired", G_CALLBACK (on_fired), range);
	g_signal_connect (range->gun, "clicked", G_CALLBACK (on_clicked), range);
	g_signal_connect (range->gun, "thrown", G_CALLBACK (on_thrown), range);
	g_signal_connect (range->gun, "jammed", G_CALLBACK (on_jammed), range);
	g_signal_connect (range->gun, "handled", G_CALLBACK (on_handled), range);
	g_signal_connect (range->muzzle, "hit", G_CALLBACK (on_hit), range);
}

static void
shut_range (Range *range)
{
	g_clear_object (&range->world);
	g_clear_object (&range->level);
}

static void
wait (Range  *range,
      gdouble seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / (gdouble) DT + 0.5); i++)
		lrg_world3d_step (range->world, DT);
}

static void
pull (Range *range)
{
	lrg_firearm_component_set_trigger (range->gun, TRUE);
	wait (range, 0.1);
	lrg_firearm_component_set_trigger (range->gun, FALSE);
	wait (range, 0.15);
}

/* Eight shots, a new magazine by itself, eight cases, and a slide that moves. */
static void
test_pistol (void)
{
	g_autoptr(GPtrArray) bodies = NULL;
	Range        range;
	guint        i, rounds, lies = 0;
	gfloat       at[3], back = 0.0f;
	LrgActionJam jam;

	open_range (&range, "", "firearm: pistol-1911", 20.0);
	wait (&range, 0.2);
	g_object_get (range.gun, "rounds", &rounds, "jam", &jam, NULL);
	g_assert_cmpuint (rounds, ==, 7);
	g_assert_cmpint (jam, ==, LRG_ACTION_JAM_NONE);
	g_assert_cmpstr (lrg_firearm_get_name (lrg_firearm_component_get_firearm (range.gun)), !=, NULL);
	for (i = 0; i < 7u; i++)
	{
		guint t;

		lrg_firearm_component_set_trigger (range.gun, TRUE);
		for (t = 0; t < 8u; t++)
		{
			wait (&range, (gdouble) DT);
			lrg_entity3d_get_position (lrg_world3d_find_by_name (range.world, "Slide"), at);
			back = MAX (back, at[2]);
		}
		lrg_firearm_component_set_trigger (range.gun, FALSE);
		wait (&range, 0.15);
	}
	g_assert_cmpuint (range.fired, ==, 7);
	g_assert_cmpuint (range.thrown, ==, 7);
	g_assert_cmpuint (range.live, ==, 0);
	g_assert_cmpuint (range.hits, ==, 7);
	g_assert_cmpfloat (range.speed, >, 245.0);
	g_assert_cmpfloat (back, >, 0.02f);
	g_assert_cmpfloat (back, <, 0.0521f);
	/* the first eight hundredth of a second: the others come at once */
	g_assert_cmpfloat_with_epsilon (range.hit_at[1], 1.5f, 0.05f);
	/* a new magazine */
	wait (&range, 3.0);
	g_assert_cmpuint (range.handled, ==, 3);
	g_object_get (range.gun, "rounds", &rounds, NULL);
	g_assert_cmpuint (rounds, ==, 7);
	/* the cases lie on the floor, to its right */
	bodies = lrg_world3d_find_with_component (range.world, LRG_TYPE_RIGID_BODY_COMPONENT);
	for (i = 0; i < bodies->len; i++)
	{
		LrgEntity3D *one = g_ptr_array_index (bodies, i);

		if (g_strcmp0 (lrg_entity3d_get_name (one), "Casing") != 0)
			continue;
		lrg_entity3d_get_world_position (one, at);
		g_assert_cmpfloat (at[1], <, 0.05f);
		g_assert_cmpfloat (at[1], >, 0.0f);
		g_assert_cmpfloat (at[0], >, 0.1f);
		lies++;
	}
	g_assert_cmpuint (lies, ==, 7);
	shut_range (&range);
}

/* With the switch a bullet takes its time and falls, and hits where the sight was zeroed. */
static void
test_flight (void)
{
	Range          range;
	LrgTrajectory  now;
	guint          most = 0, t;

	open_range (&range, "trajectory: true", "firearm: pistol-1911", 100.0);
	wait (&range, 0.2);
	lrg_firearm_component_set_trigger (range.gun, TRUE);
	for (t = 0; t < 400u; t++)
	{
		wait (&range, (gdouble) DT);
		/* what breaks off at the wall comes later */
		if (range.hits == 0)
			most = MAX (most, lrg_firearm_component_get_n_flying (range.gun));
		if (t == 10u)
		{
			g_assert_true (lrg_firearm_component_get_flying (range.gun, 0, &now));
			g_assert_cmpfloat (now.position[2], <, -20.0);
			g_assert_cmpfloat (now.position[2], >, -60.0);
		}
	}
	g_assert_false (lrg_firearm_component_get_flying (range.gun, 99, &now));
	g_assert_cmpuint (most, ==, 1);
	/* and its pieces the floor */
	g_assert_cmpuint (range.hits, >=, 1);
	g_test_message ("100 m in %.3f s, %.2f m lower", range.hit_time - range.fired_time, 1.5 - (gdouble) range.hit_at[1]);
	/* 0.80 m of fall in 0.405 s, 0.27 of them taken back by a sight that is zeroed at 25 m;
	 * and it strays by 0.09 m at the most */
	g_assert_cmpfloat_with_epsilon (range.hit_time - range.fired_time, 0.41, 0.02);
	g_assert_cmpfloat_with_epsilon (1.5 - (gdouble) range.hit_at[1], 0.53, 0.1);
	g_assert_cmpuint (lrg_firearm_component_get_n_flying (range.gun), ==, 0);
	shut_range (&range);
	/* and without it is there at once, and straight */
	open_range (&range, "", "firearm: pistol-1911", 100.0);
	wait (&range, 0.2);
	pull (&range);
	g_assert_cmpuint (range.hits, ==, 1);
	g_assert_cmpfloat_with_epsilon (range.hit_at[1], 1.5f, 0.2f);
	g_assert_cmpuint (lrg_firearm_component_get_n_flying (range.gun), ==, 0);
	shut_range (&range);
}

/* Sand in it, a weak cartridge, and hands that do or do not put it right. */
static void
test_jams (void)
{
	Range          range;
	LrgFirearmDirt dirt;
	const gdouble  strengths[] = { 0.35, 1.0, 1.0, 1.0, 1.0 };
	LrgActionJam   jam;

	open_range (&range, "fouling: true", "firearm: pistol-1911, hands: false", 20.0);
	wait (&range, 0.2);
	pull (&range);
	g_assert_cmpuint (range.fired, ==, 1);
	lrg_firearm_component_get_dirt (range.gun, &dirt);
	g_assert_cmpfloat (dirt.carbon, >, 0.0);
	lrg_action_load (lrg_firearm_component_get_action (range.gun), strengths, 5);
	pull (&range);
	pull (&range);
	g_assert_cmpuint (range.jammed, ==, 1);
	g_object_get (range.gun, "jam", &jam, NULL);
	g_assert_cmpint (jam, ==, LRG_ACTION_JAM_STOVEPIPE);
	pull (&range);
	g_assert_cmpuint (range.fired, ==, 3);
	g_object_set (range.gun, "hands", TRUE, NULL);
	wait (&range, 1.5);
	pull (&range);
	g_assert_cmpuint (range.fired, ==, 4);
	/* three grams of sand */
	dirt.sand = 0.003;
	lrg_firearm_component_set_dirt (range.gun, &dirt);
	pull (&range);
	g_assert_cmpuint (range.jammed, >=, 2);
	shut_range (&range);
}

/* Hot barrels: only with the switch, and a cartridge that goes off by itself. */
static void
test_heat (void)
{
	Range         range;
	LrgBarrelHeat heat;
	guint         i;

	open_range (&range, "barrel-heat: true", "firearm: pistol-1911", 20.0);
	wait (&range, 0.2);
	pull (&range);
	lrg_firearm_component_get_heat (range.gun, &heat);
	g_assert_cmpfloat (heat.kelvin[0], >, 293.2);
	for (i = 0; i < LRG_BARREL_LAYERS; i++)
		heat.kelvin[i] = 640.0;
	lrg_firearm_component_set_heat (range.gun, &heat);
	/* the case has to get warm first, for a second and a half */
	wait (&range, 1.2);
	g_assert_cmpuint (range.fired, ==, 1);
	wait (&range, 0.8);
	g_assert_cmpuint (range.fired, ==, 2);
	shut_range (&range);
	open_range (&range, "", "firearm: pistol-1911", 20.0);
	pull (&range);
	lrg_firearm_component_get_heat (range.gun, &heat);
	g_assert_cmpfloat (heat.kelvin[0], ==, 293.15);
	shut_range (&range);
}

/* What stops a bullet, or a piece of one, has stopped it: none is ever behind the wall or
 * under the floor, and after a while none is left. */
static void
test_stopped (void)
{
	Range         range;
	LrgTrajectory one;
	guint         i, k, most = 0;

	open_range (&range, "trajectory: true", "firearm: pistol-1911", 50.0);
	wait (&range, 0.1);
	lrg_firearm_component_set_trigger (range.gun, TRUE);
	for (i = 0; i < 180u; i++)
	{
		const guint n = lrg_firearm_component_get_n_flying (range.gun);

		wait (&range, (gdouble) DT);
		most = MAX (most, n);
		for (k = 0; lrg_firearm_component_get_flying (range.gun, k, &one); k++)
		{
			g_assert_cmpfloat (one.position[2], >, -50.1);
			g_assert_cmpfloat (one.position[1], >, -0.1);
		}
	}
	g_assert_cmpuint (range.fired, ==, 1);
	g_assert_cmpuint (most, >, 0);
	g_assert_cmpuint (lrg_firearm_component_get_n_flying (range.gun), ==, 0);
	shut_range (&range);
}

/* The case of a shot lies on the floor in the end, and not in it, and it was heard. */
static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *sound,
          guint          *rings)
{
	(void) bus;
	if (lrg_air_pulse_get_kind (sound) == LRG_AIR_PULSE_CONTACT)
		(*rings)++;
}

static void
test_case (void)
{
	Range        range;
	LrgEntity3D *casing;
	gfloat       at[3];
	guint        rings = 0;

	open_range (&range, "", "firearm: pistol-1911", 20.0);
	g_signal_connect (lrg_air_sound_bus_get (range.world), "sound", G_CALLBACK (on_sound), &rings);
	wait (&range, 0.1);
	lrg_firearm_component_set_trigger (range.gun, TRUE);
	wait (&range, 5.0);
	g_assert_cmpuint (range.thrown, ==, 1);
	casing = lrg_world3d_find_by_name (range.world, "Casing");
	g_assert_nonnull (casing);
	lrg_entity3d_get_world_position (casing, at);
	g_test_message ("%.1f mm above the floor, %.2f m away, heard %u times", 1e3 * (gdouble) at[1], hypot ((gdouble) at[0], (gdouble) at[2]), rings);
	/* 12 mm thick */
	g_assert_cmpfloat (at[1], >, 0.003f);
	g_assert_cmpfloat (at[1], <, 0.013f);
	shut_range (&range);
}

/* What a list of systems says goes before the level, and what the thing itself says before
 * that. */
static void
test_presets (void)
{
	const gchar *const          *names = lrg_firearm_system_list ();
	Range                        range;
	g_autoptr(LrgSubstanceParts) parts = lrg_substance_parts_new ();
	guint                        i;

	for (i = 0; names[i] != NULL; i++)
	{
		g_assert_cmpint (lrg_firearm_preset_has (LRG_FIREARM_PRESET_UNSAID, names[i]), ==, LRG_SUBSTANCE_SWITCH_UNSAID);
		g_assert_cmpint (lrg_firearm_preset_has (LRG_FIREARM_PRESET_SIMPLE, names[i]), ==, LRG_SUBSTANCE_SWITCH_OFF);
		g_assert_cmpint (lrg_firearm_preset_has (LRG_FIREARM_PRESET_FULL, names[i]), ==, LRG_SUBSTANCE_SWITCH_ON);
	}
	g_assert_cmpuint (i, ==, 5);
	g_assert_cmpint (lrg_firearm_preset_has (LRG_FIREARM_PRESET_STANDARD, LRG_FIREARM_SYSTEM_TRAJECTORY), ==, LRG_SUBSTANCE_SWITCH_ON);
	g_assert_cmpint (lrg_firearm_preset_has (LRG_FIREARM_PRESET_STANDARD, LRG_FIREARM_SYSTEM_FOULING), ==, LRG_SUBSTANCE_SWITCH_OFF);
	g_assert_cmpint (lrg_firearm_preset_has (LRG_FIREARM_PRESET_FULL, "wheels"), ==, LRG_SUBSTANCE_SWITCH_UNSAID);
	lrg_firearm_preset_apply (LRG_FIREARM_PRESET_FULL, parts);
	g_assert_cmpint (lrg_substance_parts_get (parts, LRG_FIREARM_SYSTEM_BARREL_HEAT), ==, LRG_SUBSTANCE_SWITCH_ON);

	/* the level says no, the gun yes */
	open_range (&range, "trajectory: false", "firearm: pistol-1911, systems: standard", 50.0);
	g_assert_true (lrg_firearm_system_is_on (G_OBJECT (range.entity), LRG_FIREARM_PRESET_STANDARD, LRG_FIREARM_SYSTEM_TRAJECTORY));
	g_assert_false (lrg_firearm_system_is_on (G_OBJECT (range.entity), LRG_FIREARM_PRESET_UNSAID, LRG_FIREARM_SYSTEM_TRAJECTORY));
	wait (&range, 0.1);
	lrg_firearm_component_set_trigger (range.gun, TRUE);
	wait (&range, 0.1);
	g_assert_cmpuint (range.fired, ==, 1);
	g_assert_cmpuint (lrg_firearm_component_get_n_flying (range.gun), ==, 1);
	shut_range (&range);
	/* the level yes, the thing itself no */
	open_range (&range, "trajectory: true", "firearm: pistol-1911, systems: full", 50.0);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (range.entity)), LRG_FIREARM_SYSTEM_TRAJECTORY, LRG_SUBSTANCE_SWITCH_OFF);
	wait (&range, 0.1);
	lrg_firearm_component_set_trigger (range.gun, TRUE);
	wait (&range, 0.1);
	g_assert_cmpuint (range.fired, ==, 1);
	g_assert_cmpuint (lrg_firearm_component_get_n_flying (range.gun), ==, 0);
	shut_range (&range);
}

/* A level loads it with what it likes; what does not go in is told of, and its own stay. */
static void
test_load (void)
{
	static const gchar *const props[3] = { "firearm: pistol-1911", "firearm: pistol-1911, cartridge: 45-acp-jhp", "firearm: pistol-1911, cartridge: 9x19" };
	gdouble                   speed[3];
	guint                     i;

	for (i = 0; i < 3u; i++)
	{
		g_autofree gchar *loaded = NULL;
		Range             range;

		if (i == 2)
			g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*does not go into a chamber*");
		open_range (&range, "", props[i], 20.0);
		wait (&range, 0.1);
		if (i == 2)
			g_test_assert_expected_messages ();
		lrg_firearm_component_set_trigger (range.gun, TRUE);
		wait (&range, 0.3);
		g_assert_cmpuint (range.fired, ==, 1);
		speed[i] = range.speed;
		g_object_get (range.gun, "cartridge", &loaded, NULL);
		g_assert_cmpstr (loaded, ==, i == 0 ? NULL : i == 1 ? "45-acp-jhp" : "9x19");
		shut_range (&range);
	}
	g_test_message ("%.1f m/s, %.1f with a hollow point, %.1f", speed[0], speed[1], speed[2]);
	g_assert_cmpfloat (speed[1], >, speed[0] + 5.0);
	g_assert_cmpfloat_with_epsilon (speed[2], speed[0], 1e-9);
}

static void
on_bang (LrgAirSoundBus *bus,
         LrgAirPulse    *sound,
         gdouble        *loudest)
{
	const gfloat *samples;
	guint         n, i;

	(void) bus;
	if (lrg_air_pulse_get_kind (sound) != LRG_AIR_PULSE_MUZZLE)
		return;
	samples = lrg_air_pulse_get_samples (sound, &n);
	for (i = 0; i < n; i++)
		*loudest = MAX (*loudest, fabs ((gdouble) samples[i]));
}

/* 30 dB are a thirtieth of the pressure, and the gun is as it was without the tube. */
static void
test_suppressor (void)
{
	static const gchar *const props[2] = { "firearm: pistol-1911", "firearm: pistol-1911, suppressor: 30" };
	gdouble                   loudest[2] = { 0.0, 0.0 };
	guint                     i;

	for (i = 0; i < 2u; i++)
	{
		Range range;

		open_range (&range, "", props[i], 20.0);
		g_signal_connect (lrg_air_sound_bus_get (range.world), "sound", G_CALLBACK (on_bang), &loudest[i]);
		wait (&range, 0.1);
		g_assert_cmpint (lrg_world3d_find_by_name (range.world, "Suppressor") != NULL, ==, i == 1);
		lrg_firearm_component_set_trigger (range.gun, TRUE);
		wait (&range, 0.3);
		g_assert_cmpuint (range.fired, ==, 1);
		g_assert_cmpfloat (loudest[i], >, 0.0);
		if (i == 1)
		{
			gdouble again = 0.0;

			g_object_set (range.gun, "suppressor", 0.0f, NULL);
			g_signal_handlers_disconnect_by_data (lrg_air_sound_bus_get (range.world), &loudest[i]);
			g_signal_connect (lrg_air_sound_bus_get (range.world), "sound", G_CALLBACK (on_bang), &again);
			lrg_firearm_component_set_trigger (range.gun, FALSE);
			wait (&range, 0.3);
			lrg_firearm_component_set_trigger (range.gun, TRUE);
			wait (&range, 0.3);
			g_assert_cmpfloat (again, >, 0.5 * loudest[0]);
		}
		shut_range (&range);
	}
	g_test_message ("%.0f Pa, and %.1f with a suppressor", loudest[0], loudest[1]);
	g_assert_cmpfloat (loudest[1], <, 0.06 * loudest[0]);
	g_assert_cmpfloat (loudest[1], >, 0.015 * loudest[0]);
}

static gboolean
is_seen (Range       *range,
         const gchar *name)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (range->world, name);

	return entity != NULL && lrg_entity3d_get_visible (entity);
}

/* A tracer is a streak while it burns, and no other bullet is; a barrel shines once it is
 * hot enough, and not when nobody asked for heat. */
static void
test_shines (void)
{
	g_autofree gchar *folder = g_dir_make_tmp ("lrg-firearm-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename (folder, "tracer.firearm.yaml", NULL);
	g_autofree gchar *props = g_strdup_printf ("firearm: %s", path);
	Range             range;
	LrgBarrelHeat     heat;
	guint             i, seen = 0;

	g_assert_true (g_file_set_contents (path, "cartridge: 5.56x45\naction: {kind: gas}\nbarrel: {length: 0.5}\n"
	                                          "bullet: {curve: g7, coefficient: 0.15, tracer: 0.0004, burns: 0.5, dark: 0.05}\n", -1, NULL));
	open_range (&range, "trajectory: true, barrel-heat: true", props, 390.0);
	wait (&range, 0.1);
	lrg_firearm_component_set_trigger (range.gun, TRUE);
	for (i = 0; i < 20u; i++)
	{
		wait (&range, (gdouble) DT);
		if (is_seen (&range, "Tracer"))
			seen++;
	}
	g_assert_cmpuint (range.fired, ==, 1);
	g_assert_cmpuint (seen, >, 8);
	g_assert_cmpuint (seen, <, 20);
	wait (&range, 2.0);
	g_assert_false (is_seen (&range, "Tracer"));

	g_assert_false (is_seen (&range, "Hot barrel"));
	lrg_firearm_component_get_heat (range.gun, &heat);
	for (i = 0; i < LRG_BARREL_LAYERS; i++)
		heat.kelvin[i] = 1050.0;
	lrg_firearm_component_set_heat (range.gun, &heat);
	wait (&range, 0.1);
	g_assert_true (is_seen (&range, "Hot barrel"));
	wait (&range, 300.0);
	g_assert_false (is_seen (&range, "Hot barrel"));
	shut_range (&range);

	open_range (&range, "trajectory: true", "firearm: pistol-1911", 100.0);
	lrg_firearm_component_set_trigger (range.gun, TRUE);
	wait (&range, 0.2);
	g_assert_cmpuint (range.fired, ==, 1);
	g_assert_null (lrg_world3d_find_by_name (range.world, "Tracer"));
	shut_range (&range);
	g_assert_cmpint (g_remove (path), ==, 0);
	g_assert_cmpint (g_rmdir (folder), ==, 0);
}

/* So much sand that no hand gets it going: taken apart it is clean, and shoots again. */
static void
test_clean (void)
{
	g_auto(GStrv)  names = lrg_firearm_list ();
	Range          range, other;
	LrgFirearmDirt dirt;
	LrgFirearmPart part;
	gfloat         apart = 0.0f, most = 0.0f;
	gboolean       rod = FALSE;
	const gdouble  strengths[] = { 0.02, 1.0, 1.0, 1.0 };
	guint          i, k, before;

	open_range (&range, "fouling: true", "firearm: pistol-1911", 20.0);
	wait (&range, 0.2);
	lrg_firearm_component_get_dirt (range.gun, &dirt);
	dirt.sand = 0.003;
	lrg_firearm_component_set_dirt (range.gun, &dirt);
	pull (&range);
	wait (&range, 5.0);
	pull (&range);
	g_assert_cmpuint (range.fired, ==, 1);
	g_assert_cmpuint (range.jammed, >=, 1);
	before = range.handled;
	g_assert_true (lrg_firearm_component_clean (range.gun, 6.0));
	g_assert_false (lrg_firearm_component_clean (range.gun, 6.0));
	for (i = 0; i < 330u; i++)
	{
		/* it does not matter who pulls */
		lrg_firearm_component_set_trigger (range.gun, i % 40u < 10u);
		wait (&range, (gdouble) DT);
		g_object_get (range.gun, "apart", &apart, NULL);
		most = MAX (most, apart);
		if (i == 180u)
		{
			gfloat at[3];

			lrg_entity3d_get_position (lrg_world3d_find_by_name (range.world, "Slide"), at);
			g_assert_cmpfloat_with_epsilon (at[2], -0.20f, 1e-4f);
			/* saved in pieces, it is in pieces when it is loaded */
			{
				g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
				g_autoptr(GBytes)         bytes = NULL;
				g_autoptr(LrgStateBuffer) from = NULL;
				gfloat                    there;

				lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (range.gun), buffer);
				bytes = lrg_state_buffer_to_bytes (buffer);
				from = lrg_state_buffer_new_from_bytes (bytes);
				open_range (&other, "fouling: true", "firearm: pistol-1911", 20.0);
				wait (&other, 0.1);
				g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other.gun), from, NULL));
				g_object_get (other.gun, "apart", &there, NULL);
				g_assert_cmpfloat (there, ==, apart);
				shut_range (&other);
			}
		}
	}
	g_assert_cmpfloat (most, ==, 1.0f);
	g_assert_cmpuint (range.fired, ==, 1);
	lrg_firearm_component_set_trigger (range.gun, FALSE);
	wait (&range, 2.0);
	g_object_get (range.gun, "apart", &apart, NULL);
	g_assert_cmpfloat (apart, ==, 0.0f);
	g_assert_cmpuint (range.handled, >, before);
	lrg_firearm_component_get_dirt (range.gun, &dirt);
	g_assert_cmpfloat (dirt.sand, ==, 0.0);
	g_assert_cmpfloat (dirt.oil, ==, 1.0);
	pull (&range);
	g_assert_cmpuint (range.fired, ==, 2);

	/* a bullet that stays in the barrel: a rod is seen */
	lrg_action_load (lrg_firearm_component_get_action (range.gun), strengths, 4);
	pull (&range);
	pull (&range);
	for (i = 0; i < 600u; i++)
	{
		LrgEntity3D *one = lrg_world3d_find_by_name (range.world, "Rod");

		wait (&range, (gdouble) DT);
		rod = rod || (one != NULL && lrg_entity3d_get_visible (one));
	}
	g_assert_true (rod);
	g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (range.world, "Rod")));
	i = range.fired;
	pull (&range);
	g_assert_cmpuint (range.fired, ==, i + 1u);
	shut_range (&range);

	/* all that are shipped can be taken apart */
	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(LrgFirearm) gun = lrg_firearm_find (names[i], NULL);
		guint                 steps = 0;

		for (k = 0; lrg_firearm_get_part (gun, k, &part); k++)
			steps = MAX (steps, part.step);
		g_assert_cmpuint (steps, >, 0);
	}
}

/* What the guide says, word for word: its gun and its level shoot a whole magazine. */
static void
test_guide (void)
{
	g_autofree gchar             *text = NULL;
	g_autofree gchar             *folder = g_dir_make_tmp ("lrg-guide-XXXXXX", NULL);
	g_autofree gchar             *below = g_build_filename (folder, "firearms", NULL);
	g_autofree gchar             *file = g_build_filename (below, "carbine.firearm.yaml", NULL);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(GError)             error = NULL;
	g_auto(GStrv)                 blocks = NULL;
	g_autofree gchar             *whole = NULL;
	LrgFirearmComponent          *gun;
	Range                         range;
	guint                         i;

	g_assert_true (g_file_get_contents ("../docs/guides/build-a-firearm.org", &text, NULL, &error));
	g_assert_no_error (error);
	blocks = g_strsplit (text, "#+begin_src yaml\n", 3);
	g_assert_cmpuint (g_strv_length (blocks), ==, 3);
	for (i = 1; i < 3u; i++)
		*strstr (blocks[i], "#+end_src") = '\0';
	g_assert_cmpint (g_mkdir (below, 0700), ==, 0);
	g_assert_true (g_file_set_contents (file, blocks[1], -1, &error));
	/* a level names files from its project, a test from where it runs */
	whole = g_strdup (blocks[2]);
	{
		g_auto(GStrv) parts = g_strsplit (whole, "firearms/carbine.firearm.yaml", 2);

		g_assert_nonnull (parts[1]);
		g_free (whole);
		whole = g_strconcat (parts[0], file, parts[1], NULL);
	}
	level = lrg_level_serializer_load_from_data (serializer, whole, -1, &error);
	g_assert_no_error (error);
	(void) lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	gun = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Carbine"), LRG_TYPE_FIREARM_COMPONENT));
	memset (&range, 0, sizeof range);
	g_signal_connect (gun, "fired", G_CALLBACK (on_fired), &range);
	g_signal_connect (gun, "jammed", G_CALLBACK (on_jammed), &range);
	for (i = 0; i < 20u * 20u; i++)
	{
		lrg_firearm_component_set_trigger (gun, i % 20u >= 10u);
		lrg_world3d_step (world, DT);
	}
	g_test_message ("%u shots, %u jams, %.0f m/s", range.fired, range.jammed, range.speed);
	g_assert_cmpuint (range.fired, ==, 20);
	g_assert_cmpuint (range.jammed, ==, 0);
	g_assert_cmpint (g_remove (file), ==, 0);
	g_assert_cmpint (g_rmdir (below), ==, 0);
	g_assert_cmpint (g_rmdir (folder), ==, 0);
}

/* A gun that was saved with a bullet in the air and half way through its cycle goes on as if
 * nothing had been, and what is damaged changes nothing. */
static void
test_save (void)
{
	Range                     a, b;
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) from = NULL;
	g_autoptr(LrgSaveContext) context = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;
	LrgTrajectory             one, other;
	guint                     i;

	open_range (&a, "trajectory: true, fouling: true, barrel-heat: true", "firearm: pistol-1911", 100.0);
	open_range (&b, "trajectory: true, fouling: true, barrel-heat: true", "firearm: pistol-1911", 100.0);
	wait (&a, 0.2);
	wait (&b, 0.2);
	lrg_firearm_component_set_trigger (a.gun, TRUE);
	wait (&a, 5.0 / 60.0);
	wait (&b, 5.0 / 60.0);
	g_assert_cmpuint (a.fired, ==, 1);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.gun), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	for (i = 0; i < g_bytes_get_size (bytes); i += 31u)
	{
		g_autoptr(GBytes)         part = g_bytes_new_from_bytes (bytes, 0, i);
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_bytes (part);
		g_autoptr(GError)         told = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b.gun), cut, &told));
		g_assert_nonnull (told);
	}
	g_assert_cmpuint (lrg_firearm_component_get_n_flying (b.gun), ==, 0);
	from = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b.gun), from, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_firearm_component_get_n_flying (b.gun), ==, 1);
	for (i = 0; i < 12u; i++)
	{
		wait (&a, 1.0 / 60.0);
		wait (&b, 1.0 / 60.0);
		g_assert_true (lrg_firearm_component_get_flying (a.gun, 0, &one));
		g_assert_true (lrg_firearm_component_get_flying (b.gun, 0, &other));
		g_assert_cmpmem (&one, sizeof one, &other, sizeof other);
	}
	wait (&a, 1.0);
	wait (&b, 1.0);
	g_assert_cmpfloat (a.hit_at[1], ==, b.hit_at[1]);
	shut_range (&b);
	/* into a save game and out of it, before the level has made a step */
	context = lrg_save_context_new_for_save ();
	lrg_save_context_begin_section (context, "gun");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (a.gun), context, &error));
	lrg_save_context_end_section (context);
	g_assert_no_error (error);
	{
		g_autofree gchar *text = lrg_save_context_to_string (context, &error);
		guint             left, right;

		g_assert_no_error (error);
		g_clear_object (&context);
		context = lrg_save_context_new_for_load (text, &error);
		g_assert_no_error (error);
		open_range (&b, "trajectory: true, fouling: true, barrel-heat: true", "firearm: pistol-1911", 100.0);
		g_assert_true (lrg_save_context_enter_section (context, "gun"));
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (b.gun), context, &error));
		g_assert_no_error (error);
		wait (&b, 1.0 / 60.0);
		g_object_get (a.gun, "rounds", &left, NULL);
		g_object_get (b.gun, "rounds", &right, NULL);
		g_assert_cmpuint (left, ==, right);
		g_assert_cmpstr (lrg_saveable_get_save_id (LRG_SAVEABLE (b.gun)), !=, NULL);
	}
	shut_range (&a);
	shut_range (&b);
}

/* Somebody holds it: the sights are between their eye and the target, their hand is at the
 * grip, a shot pushes it up when that is asked for, and they change the magazine. */
static void
test_shooter (void)
{
	static const gchar *const materials[2] = { "", "handling: true" };
	guint                     i;

	for (i = 0; i < 2u; i++)
	{
		g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgLevel)           level = NULL;
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		g_autofree gchar             *pistol = g_canonicalize_filename ("../data/firearms/pistol-1911.rprefab", NULL);
		g_autofree gchar             *yaml = g_strdup_printf (
			"type: level\n"
			"name: shooter\n"
			"materials: {%s}\n"
			"nodes:\n"
			"  - {name: Target, transform: {location: [30, 1.4, 2]}}\n"
			"  - name: Sam\n"
			"    components:\n"
			"      - {type: person3d, props: {person-path: ../examples/data/photoreal-game/people/sam.person.yaml}}\n"
			"      - {type: shooter3d, props: {gun: Pistol, target: Target}}\n"
			"  - name: Pistol\n"
			"    prefab: {source: %s, storage: reference}\n", materials[i], pistol);
		LrgShooterComponent *shooter;
		LrgFirearmComponent *gun;
		LrgPersonComponent  *person;
		LrgAim               aim;
		gfloat               hand[3], grip[3], ahead[3], at[3], off = 0.0f, most = 0.0f;
		guint                t, k, left;

		level = lrg_level_serializer_load_from_data (serializer, yaml, -1, &error);
		g_assert_no_error (error);
		(void) lrg_world3d_ensure_physics (world);
		g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, "../data", &error));
		g_assert_no_error (error);
		shooter = LRG_SHOOTER_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Sam"), LRG_TYPE_SHOOTER_COMPONENT));
		person = LRG_PERSON_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Sam"), LRG_TYPE_PERSON_COMPONENT));
		for (t = 0; t < 60u; t++)
			lrg_world3d_step (world, DT);
		gun = lrg_shooter_component_get_gun (shooter);
		g_assert_nonnull (gun);
		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "GripRight"), grip);
		g_assert_true (lrg_person_component_get_bone_position (person, "hand.R", hand));
		for (k = 0; k < 3; k++)
			off += (hand[k] - grip[k]) * (hand[k] - grip[k]);
		g_test_message ("the wrist is %.0f mm from the grip", 1e3 * sqrt ((gdouble) off));
		g_assert_cmpfloat (sqrtf (off), <, 0.12f);
		if (i == 0)
		{
			/* the sights are 17.3 mm above the barrel, and that line goes through the eye */
			gfloat eye[3], bore[3];

			g_assert_true (lrg_person_component_get_bone_position (person, "eye.R", eye));
			lrg_entity3d_inverse_transform_point (lrg_component_get_entity (LRG_COMPONENT (gun)), eye, eye);
			lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "Chamber"), bore);
			lrg_entity3d_inverse_transform_point (lrg_component_get_entity (LRG_COMPONENT (gun)), bore, bore);
			g_test_message ("the eye is %.1f mm above the barrel and %.1f mm aside", 1e3 * (gdouble) (eye[1] - bore[1]), 1e3 * (gdouble) eye[0]);
			g_assert_cmpfloat_with_epsilon (eye[1] - bore[1], 0.0173f, 0.002f);
			g_assert_cmpfloat_with_epsilon (eye[0], 0.0f, 0.002f);
		}
		/* along the line to the target */
		lrg_entity3d_get_forward (lrg_component_get_entity (LRG_COMPONENT (gun)), ahead);
		lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (gun)), at);
		g_assert_cmpfloat_with_epsilon (at[1] + ahead[1] * (30.0f - at[0]) / ahead[0], 1.4f, i == 0 ? 0.08f : 0.6f);
		g_assert_cmpfloat_with_epsilon (at[2] + ahead[2] * (30.0f - at[0]) / ahead[0], 2.0f, i == 0 ? 0.08f : 0.6f);
		/* all of a magazine */
		for (t = 0; t < 240u; t++)
		{
			lrg_firearm_component_set_trigger (gun, t < 210u && t % 30u < 8u);
			lrg_world3d_step (world, DT);
			lrg_shooter_component_get_aim (shooter, &aim);
			most = MAX (most, (gfloat) aim.up);
		}
		g_test_message ("it goes up by %.1f degrees", (gdouble) most * 180.0 / G_PI);
		if (i == 0)
			g_assert_cmpfloat (most, ==, 0.0f);
		else
		{
			g_assert_cmpfloat (most, >, 0.12f);
			g_assert_cmpfloat (most, <, 0.45f);
		}
		for (t = 0; t < 180u; t++)
			lrg_world3d_step (world, DT);
		g_object_get (gun, "rounds", &left, NULL);
		g_assert_cmpuint (left, ==, 7);
		/* at another place, and down */
		{
			const gfloat there[3] = { 20.0f, 6.0f, -3.0f };

			lrg_shooter_component_aim_at (shooter, there);
			for (t = 0; t < 30u; t++)
				lrg_world3d_step (world, DT);
			lrg_entity3d_get_forward (lrg_component_get_entity (LRG_COMPONENT (gun)), ahead);
			g_assert_cmpfloat (ahead[1], >, 0.12f);
			g_object_set (shooter, "raised", FALSE, NULL);
			for (t = 0; t < 60u; t++)
				lrg_world3d_step (world, DT);
			lrg_entity3d_get_forward (lrg_component_get_entity (LRG_COMPONENT (gun)), ahead);
			g_assert_cmpfloat (ahead[1], <, -0.2f);
		}
	}
	{
		g_autoptr(LrgShooterComponent) alone = lrg_shooter_component_new ();

		g_assert_null (lrg_shooter_component_get_gun (alone));
	}
}

static void
test_files (void)
{
	static const struct { const gchar *text; const gchar *says; } wrong[] = {
		{ "colour: red\n", "unknown key" }, { "cartridge: none-such\n", "there is no cartridge" }, { "action: {kind: magic}\n", "/action/kind" },
		{ "action: {travel: 9}\n", "/action/travel" }, { "action: {travel: 0.02}\n", "/action" }, { "barrel: {width: 0.004}\n", "/barrel/width" },
		{ "parts: [{motion: slide}]\n", "needs a node" }, { "parts: [{node: A, motion: jump}]\n", "/parts/0/motion" }, { "parts: [{node: A, move: [1, 2]}]\n", "/parts/0/move" },
		{ "bullet: {curve: g8}\n", "/bullet/curve" }, { "handling: {hands: 3}\n", "/handling/hands" }, { "- 1\n", "" }, { "name: [\n", "" },
	};
	g_autoptr(LrgFirearm) gun = NULL;
	g_autoptr(LrgFirearm) none = NULL;
	g_autoptr(GError)     error = NULL;
	g_auto(GStrv)         names = lrg_firearm_list ();
	LrgFirearmPart        part;
	LrgFirearmHandling    handling;
	LrgTrajectoryBody     bullet;
	LrgBarrelSpec         barrel;
	LrgActionSpec         action;
	LrgActionReading      now;
	guint                 i;

	g_assert_true (g_strv_contains ((const gchar *const *) names, "pistol-1911"));
	gun = lrg_firearm_find ("pistol-1911", &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_firearm_get_sound (gun), ==, "pistol-45");
	lrg_firearm_get_handling (gun, &handling);
	lrg_firearm_get_bullet (gun, &bullet);
	lrg_firearm_get_barrel (gun, &barrel);
	lrg_firearm_get_action (gun, &action);
	g_assert_cmpfloat_with_epsilon (handling.mass, 1.1, 1e-6);
	g_assert_cmpfloat_with_epsilon (bullet.mass, 14.9e-3, 1e-6);
	g_assert_cmpfloat_with_epsilon (barrel.length, action.barrel, 1e-9);
	g_assert_cmpuint (action.capacity, ==, 7);
	g_assert_true (lrg_firearm_get_part (gun, 0, &part));
	g_assert_cmpstr (part.node, ==, "Slide");
	g_assert_false (lrg_firearm_get_part (gun, 99, &part));
	memset (&now, 0, sizeof now);
	now.slide = 0.026;
	now.hand = LRG_ACTION_HAND_DROP;
	now.hand_part = 0.25;
	g_assert_cmpfloat_with_epsilon (lrg_firearm_get_motion (gun, LRG_FIREARM_MOTION_SLIDE, &now), 0.5, 1e-6);
	g_assert_cmpfloat_with_epsilon (lrg_firearm_get_motion (gun, LRG_FIREARM_MOTION_MAGAZINE, &now), 0.25, 1e-6);
	g_assert_null (lrg_firearm_new_from_file ("/no/such.firearm.yaml", &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	none = lrg_firearm_find ("no-such-gun", &error);
	g_assert_null (none);
	g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE);
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError)     told = NULL;
		g_autoptr(LrgFirearm) made = lrg_firearm_new_from_data (wrong[i].text, -1, "x.firearm.yaml", &told);

		g_assert_null (made);
		g_assert_error (told, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE);
		if (strstr (told->message, wrong[i].says) == NULL)
			g_error ("%s: %s", wrong[i].text, told->message);
	}
	/* pieces of cartridges have the sizes of them */
	{
		gfloat                  low[3], high[3];
		g_autoptr(LrgMeshData)  mesh = lrg_cartridge_make_mesh (lrg_firearm_get_cartridge (gun), LRG_CARTRIDGE_PIECE_CASE);

		g_assert_null (lrg_cartridge_make_mesh (lrg_firearm_get_cartridge (gun), LRG_CARTRIDGE_PIECE_HULL));
		g_assert_true (lrg_mesh_data_get_bounds (mesh, low, high));
		g_assert_cmpfloat_with_epsilon (low[2], -0.0228f, 1e-4f);
		g_assert_cmpfloat_with_epsilon (high[2], 0.0f, 1e-4f);
		g_assert_cmpfloat_with_epsilon (high[0], 0.006f, 2e-4f);
	}
	g_assert_cmpuint (LRG_TYPE_CARTRIDGE_PIECE, !=, LRG_TYPE_FIREARM_MOTION);
	{
		g_autoptr(LrgFirearmComponent) alone = lrg_firearm_component_new (NULL);

		g_assert_null (lrg_firearm_component_get_firearm (alone));
		g_assert_null (lrg_firearm_component_get_action (alone));
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/firearm/files", test_files);
	g_test_add_func ("/firearm/pistol", test_pistol);
	g_test_add_func ("/firearm/flight", test_flight);
	g_test_add_func ("/firearm/jams", test_jams);
	g_test_add_func ("/firearm/heat", test_heat);
	g_test_add_func ("/firearm/stopped", test_stopped);
	g_test_add_func ("/firearm/case", test_case);
	g_test_add_func ("/firearm/presets", test_presets);
	g_test_add_func ("/firearm/load", test_load);
	g_test_add_func ("/firearm/suppressor", test_suppressor);
	g_test_add_func ("/firearm/shines", test_shines);
	g_test_add_func ("/firearm/clean", test_clean);
	g_test_add_func ("/firearm/guide", test_guide);
	g_test_add_func ("/firearm/save", test_save);
	g_test_add_func ("/firearm/shooter", test_shooter);
	return g_test_run ();
}
