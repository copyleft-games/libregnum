/* test-air-join.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How the parts of the air work together in a level: air3d gives all of them
 * one grid; shots, panes and splashes are heard through rooms; blasts and
 * muzzles stir and warm the air; warm air carries sound faster; wind is heard
 * in the microphone; deep water closes a door to the air; it is saved and it
 * keeps to its budget.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define RATE 48000u
#define STEP (1.0f / 60.0f)

static void
near (const gchar *what,
      gdouble      got,
      gdouble      want,
      gdouble      share)
{
	g_test_message ("%s: %.5g, expected %.5g (%+.2f %%)", what, got, want, 100.0 * (got / want - 1.0));
	g_assert_cmpfloat (fabs (got - want), <=, share * fabs (want));
}

/* Two rooms of 4 x 2.5 x 4 m, a door of 1 x 2 m between them and a pane of 1 x 1
 * m to the outside in the second. */
static const gdouble walls[][6] = {
	{ -0.2, -0.2, -0.2, 8.4, 0.0, 4.2 }, { -0.2, 2.5, -0.2, 8.4, 2.7, 4.2 }, { -0.2, 0.0, -0.2, 0.0, 2.5, 4.2 },
	{ 0.0, 0.0, -0.2, 8.4, 2.5, 0.0 }, { 0.0, 0.0, 4.0, 8.4, 2.5, 4.2 },
	{ 4.0, 0.0, 0.0, 4.2, 2.5, 1.5 }, { 4.0, 0.0, 2.5, 4.2, 2.5, 4.0 }, { 4.0, 2.0, 1.5, 4.2, 2.5, 2.5 },
	{ 8.2, 0.0, 0.0, 8.4, 1.0, 4.0 }, { 8.2, 2.0, 0.0, 8.4, 2.5, 4.0 }, { 8.2, 1.0, 0.0, 8.4, 2.0, 1.5 }, { 8.2, 1.0, 2.5, 8.4, 2.0, 4.0 }
};

static LrgWorld3D *
make_level (const gchar *air,
            const gchar *more)
{
	GString             *s = g_string_new ("type: level\nname: join\ndefault_view: 3d\nnodes:\n");
	g_autofree gchar    *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar    *path = g_build_filename (dir, "join.rlevel", NULL);
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();
	guint                i;

	g_string_append_printf (s, "  - name: Air\n    guid: a4000000-0000-4000-8000-000000000001\n    transform: {location: [4.1, -1, 2]}\n"
	                           "    components:\n      - {type: air3d, props: {size-x: 14, size-y: 6, size-z: 10, %s}}\n", air);
	for (i = 0; i < G_N_ELEMENTS (walls); i++)
	{
		const gdouble *w = walls[i];

		g_string_append_printf (s, "  - name: Wall %u\n    transform: {location: [%.3f, %.3f, %.3f]}\n"
		                           "    visual: {kind: primitive, primitive: cube, params: {size_x: %.3f, size_y: %.3f, size_z: %.3f}}\n"
		                           "    physics: {body: static, shapes: [{kind: box, half_extents: [%.3f, %.3f, %.3f]}]}\n"
		                           "    components:\n      - {type: air-surface3d, props: {material: concrete}}\n",
		                        i, 0.5 * (w[0] + w[3]), 0.5 * (w[1] + w[4]), 0.5 * (w[2] + w[5]), w[3] - w[0], w[4] - w[1], w[5] - w[2],
		                        0.5 * (w[3] - w[0]), 0.5 * (w[4] - w[1]), 0.5 * (w[5] - w[2]));
	}
	g_string_append (s, "  - name: Pane\n    guid: a4000000-0000-4000-8000-000000000002\n    transform: {location: [8.3, 1.5, 2]}\n"
	                    "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.02, size_y: 1.0, size_z: 1.0}}\n"
	                    "    physics: {body: static, shapes: [{kind: box, half_extents: [0.01, 0.5, 0.5]}]}\n"
	                    "    components:\n      - {type: air-surface3d, props: {material: glass}}\n"
	                    "      - {type: air-pane3d, props: {size-x: 0.02, size-y: 1.0, size-z: 1.0, thickness: 0.004, strength: 45, shards: 12}}\n");
	if (more != NULL)
		g_string_append (s, more);
	g_assert_true (g_file_set_contents (path, s->str, -1, NULL));
	g_string_free (s, TRUE);
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	return world;
}

static LrgComponent *
part (LrgWorld3D  *world,
      const gchar *name,
      GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return lrg_entity3d_get_component (entity, type);
}

static LrgAirComponent *
air_of (LrgWorld3D *world)
{
	LrgAirComponent *air = lrg_air_component_find (world);

	g_assert_nonnull (air);
	lrg_air_component_set_offline (air, TRUE);
	lrg_world3d_set_audio_listener (world, NULL);
	g_assert_true (lrg_air_component_prepare (air));
	return air;
}

static LrgAirFlow *
flow_of (LrgAirComponent *air)
{
	return lrg_air_flow_component_get_flow (lrg_air_component_get_flow_component (air));
}

/* A listener is an entity. */
static void
listen_at (LrgWorld3D *world,
           gfloat      x,
           gfloat      y,
           gfloat      z)
{
	const gfloat at[3] = { x, y, z };

	g_autoptr(LrgEntity3D) ear = lrg_entity3d_new_with_name ("Ear");

	lrg_entity3d_set_position (ear, at);
	lrg_world3d_add_entity (world, ear);
	lrg_world3d_set_audio_listener (world, ear);
}

typedef struct
{
	guint   n[8];              /* by kind */
	gdouble first;
} Heard;

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *pulse,
          Heard          *heard)
{
	if (heard->n[lrg_air_pulse_get_kind (pulse)]++ == 0 && lrg_air_pulse_get_kind (pulse) == LRG_AIR_PULSE_MUZZLE)
		heard->first = lrg_air_pulse_get_time (pulse);
}

/* A frame of the level and its pressure at the ears, into @out (800 frames). */
static void
frame (LrgWorld3D      *world,
       LrgAirComponent *air,
       gfloat          *out)
{
	lrg_world3d_step (world, STEP);
	if (out == NULL)
		return;
	memset (out, 0, 2 * 800 * sizeof (gfloat));
	lrg_air_sound_render_pressure (lrg_air_sound_component_get_sound (lrg_air_component_get_sound_component (air)), out, 800, 2);
}

static gdouble
power_of (const gfloat *x,
          guint         n)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
		sum += (gdouble) x[i] * x[i];
	return sum;
}

/* ========================================================================== */

/* Off it does nothing; on there is one grid for all, and it goes again. */
static void
test_one_grid (void)
{
	g_autoptr(LrgWorld3D) world = make_level ("quality: off", NULL);
	LrgAirComponent      *air = lrg_air_component_find (world);
	LrgAirGrid           *grid;
	guint                 i;

	/* a slow machine has the grid of another thread later than after some steps */
	g_object_set (air, "background", FALSE, NULL);
	for (i = 0; i < 5; i++)
		lrg_world3d_step (world, STEP);
	g_assert_false (lrg_air_component_prepare (air));
	g_assert_null (lrg_air_component_get_flow_component (air));
	g_assert_null (lrg_air_flow_component_find (world));
	g_assert_null (lrg_air_sound_component_find (world));

	g_object_set (air, "quality", LRG_AIR_QUALITY_LOW, NULL);
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, STEP);
	grid = lrg_air_sound_component_get_grid (lrg_air_component_get_sound_component (air));
	g_assert_nonnull (grid);
	g_assert_true (lrg_air_flow_get_grid (flow_of (air)) == grid);
	g_assert_null (lrg_air_flow_component_get_smoke (lrg_air_component_get_flow_component (air)));
	/* low has cells of 25 cm, medium of 12.5 and smoke */
	{
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (grid);

		near ("cell", lrg_air_snapshot_get_cell_size (snap, 0), 0.25, 1e-6);
	}
	g_object_set (air, "quality", LRG_AIR_QUALITY_MEDIUM, NULL);
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, STEP);
	grid = lrg_air_sound_component_get_grid (lrg_air_component_get_sound_component (air));
	g_assert_true (lrg_air_flow_get_grid (flow_of (air)) == grid);
	g_assert_nonnull (lrg_air_flow_component_get_smoke (lrg_air_component_get_flow_component (air)));

	lrg_component_set_enabled (LRG_COMPONENT (air), FALSE);
	g_assert_null (lrg_air_flow_component_find (world));
	g_assert_null (lrg_air_sound_component_find (world));
	lrg_world3d_step (world, STEP);
}

/* Made from code in a world without a level, and taken out again. */
static void
test_from_code (void)
{
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)     entity = lrg_entity3d_new_with_name ("Air");
	g_autoptr(LrgAirComponent) air = lrg_air_component_new (LRG_AIR_QUALITY_LOW);
	guint                      i;

	g_object_set (air, "size-x", 8.0f, "size-y", 4.0f, "size-z", 8.0f, NULL);
	g_assert_false (lrg_air_component_prepare (air));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (air));
	lrg_world3d_add_entity (world, entity);
	g_assert_true (lrg_air_component_find (world) == air);
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, STEP);
	g_assert_nonnull (lrg_air_component_get_sound_component (air));
	g_assert_true (lrg_world3d_remove_entity (world, entity));
	g_assert_null (lrg_air_component_find (world));
	g_assert_null (lrg_air_component_get_sound_component (air));
	lrg_world3d_step (world, STEP);
}

/* A level that names its own components keeps them. */
static void
test_own_components (void)
{
	g_autoptr(LrgWorld3D) world = make_level ("quality: medium, wind-speed: 9", "  - name: Mine\n    transform: {location: [4.1, -1, 2]}\n"
	                                          "    components:\n      - {type: air-flow3d, props: {wind-speed: 3, size-x: 10}}\n");
	LrgAirComponent      *air = air_of (world);
	gfloat                speed;

	g_assert_true (LRG_COMPONENT (lrg_air_component_get_flow_component (air)) == part (world, "Mine", LRG_TYPE_AIR_FLOW_COMPONENT));
	g_object_get (lrg_air_component_get_flow_component (air), "wind-speed", &speed, NULL);
	near ("wind", speed, 3.0, 1e-6);
	g_assert_true (lrg_air_flow_get_grid (flow_of (air)) == lrg_air_sound_component_get_grid (lrg_air_component_get_sound_component (air)));
}

static LrgAirPulse *
click (gfloat  x,
       gdouble time)
{
	gfloat samples[64] = { 0.0f };
	gfloat at[3] = { x, 1.5f, 0.0f };

	/* a hump of 8 samples, which no filter hurts */
	guint i;

	for (i = 0; i < 16; i++)
		samples[i] = 10.0f * (0.5f - 0.5f * cosf ((gfloat) i * (gfloat) G_PI / 8.0f));
	return lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, samples, 64, at, time);
}

static gdouble
centre_of (const gfloat *x,
           guint         from,
           guint         to,
           gdouble      *out_peak)
{
	gdouble sum = 0.0;
	gdouble at = 0.0;
	guint   i;

	*out_peak = 0.0;
	for (i = from; i < to; i++)
	{
		sum += (gdouble) x[2 * i] * x[2 * i];
		at += (gdouble) x[2 * i] * x[2 * i] * i;
		*out_peak = MAX (*out_peak, fabs (x[2 * i]));
	}
	return at / sum;
}

/* Pulses come at their time to the sample, at the speed the air gives. */
static void
test_time_of_pulses (void)
{
	const gdouble          kelvin[2] = { 293.15, 253.15 };
	guint                  k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgAirSound) sound = lrg_air_sound_new (RATE, 16);
		g_autoptr(LrgAirFlow)  flow = lrg_air_flow_new (NULL);
		g_autoptr(LrgAirState) state = NULL;
		g_autoptr(LrgAirPulse) a = click (34.32f, 0.1);
		g_autoptr(LrgAirPulse) b = click (34.32f, 0.1777);
		g_autofree gfloat     *out = g_new0 (gfloat, 2 * RATE);
		const gfloat           ear[3] = { 0.0f, 1.5f, 0.0f };
		LrgAirSample           air;
		gdouble                peak;
		gdouble                first;
		gdouble                second;
		guint                  i;

		lrg_air_sample_init_standard (&air, 101325.0, kelvin[k], 0.0);
		lrg_air_gas_set_outside (lrg_air_flow_get_gas (flow), &air);
		lrg_air_flow_step (flow, STEP);
		state = lrg_air_flow_ref_state (flow);
		lrg_air_sound_set_state (sound, state);
		lrg_air_sound_set_offline (sound, TRUE);
		lrg_air_sound_set_ears (sound, LRG_AIR_EARS_POINT);
		lrg_air_sound_set_listener (sound, ear, NULL, NULL);
		for (i = 0; i < 60; i++)
		{
			lrg_air_sound_follow (sound, i / 60.0);
			/* in the frame they belong to, as a level gives them */
			if (i == 6)
				g_assert_cmpuint (lrg_air_sound_play_pulse (sound, a), !=, 0);
			if (i == 10)
				g_assert_cmpuint (lrg_air_sound_play_pulse (sound, b), !=, 0);
			lrg_air_sound_update (sound);
			lrg_air_sound_render_pressure (sound, out + 2 * 800 * i, 800, 2);
		}
		/* the middle of the hump is sample 8 */
		{
			const gdouble c = sqrt (1.4 * 8.314462 / 0.0289652 * kelvin[k]);
			const gdouble want = 0.1 * RATE + 256.0 + 8.0 + 34.32 / c * RATE;

			first = centre_of (out, (guint) want - 1000, (guint) want + 1000, &peak);
			second = centre_of (out, (guint) (want + 0.0777 * RATE) - 1000, (guint) (want + 0.0777 * RATE) + 1000, &peak);
			g_test_message ("%.0f K: %.1f m/s, first at sample %.2f, expected %.2f; second %.2f later, expected %.2f", kelvin[k], c, first,
			                want, second - first, 0.0777 * RATE);
			/* 5 m/s2 of the mixture and 1 sample */
			g_assert_cmpfloat (fabs (first - want), <, 12.0);
			g_assert_cmpfloat (fabs (second - first - 0.0777 * RATE), <, 0.6);
			near ("peak", peak, 10.0 / 34.32, 0.12);
		}
	}
}

/* 150 g on the ground, 20 m away over flat ground: 162.2 dB by Swisdak's table,
 * whether the ground is drawn or not. */
static void
test_blast_level (void)
{
	guint ground;

	for (ground = 0; ground < 2; ground++)
	{
		const gfloat             min[3] = { -4.0f, -1.0f, -6.0f };
		const gfloat             size[3] = { 32.0f, 8.0f, 12.0f };
		const gfloat             charge[3] = { 0.0f, 0.1f, 0.0f };
		const gfloat             ear[3] = { 20.0f, 0.1f, 0.0f };
		g_autoptr(LrgAirGrid)    grid = lrg_air_grid_new (min, size, 0.25f);
		g_autoptr(LrgAirSound)   sound = lrg_air_sound_new (RATE, 4);
		g_autoptr(LrgBlastField) field = lrg_blast_field_new (NULL);
		g_autoptr(GPtrArray)     pulses = NULL;
		g_autofree gfloat       *out = g_new0 (gfloat, 2 * 800);
		LrgBlastWave             wave;
		gdouble                  peak = 0.0;
		guint                    i;
		guint                    j;

		if (ground)
		{
			g_autoptr(LrgAirMaterial) hard = lrg_air_material_new_preset ("concrete");
			const gfloat              half[3] = { 20.0f, 0.5f, 10.0f };
			gfloat                    m[16];

			lrg_math3d_identity (m);
			m[12] = 12.0f;
			m[13] = -0.5f;
			lrg_air_grid_add_box (grid, half, m, lrg_air_grid_add_material (grid, hard));
			lrg_air_grid_update (grid);
			lrg_air_sound_set_live (sound, 0.0f, 0.5f, 12.0f, NULL);
			lrg_air_sound_set_grid (sound, grid);
		}
		lrg_blast_field_add_charge (field, charge, 0.15, LRG_BLAST_BURST_GROUND, 0.0);
		pulses = lrg_blast_field_make_sounds (field, ear);
		g_assert_cmpuint (pulses->len, ==, 1);
		g_assert_true (lrg_air_pulse_get_grounded (g_ptr_array_index (pulses, 0)));
		lrg_air_sound_set_offline (sound, TRUE);
		lrg_air_sound_set_ears (sound, LRG_AIR_EARS_POINT);
		lrg_air_sound_set_listener (sound, ear, NULL, NULL);
		lrg_air_sound_follow (sound, 0.0);
		lrg_air_sound_play_pulse (sound, g_ptr_array_index (pulses, 0));
		for (i = 0; i < 12; i++)
		{
			lrg_air_sound_update (sound);
			memset (out, 0, 2 * 800 * sizeof (gfloat));
			lrg_air_sound_render_pressure (sound, out, 800, 2);
			for (j = 0; j < 800; j++)
				peak = MAX (peak, fabs (out[2 * j]));
		}
		(void) lrg_blast_wave_init (&wave, 0.15, 20.0, LRG_BLAST_BURST_GROUND);
		g_test_message ("%s: %.1f dB, expected %.1f", ground ? "drawn ground" : "open", 20.0 * log10 (peak / 20e-6), 20.0 * log10 (wave.peak / 20e-6));
		g_assert_cmpfloat (fabs (20.0 * log10 (peak / wave.peak)), <, 2.0);
	}
}

#define DOOR "  - name: Door\n    transform: {location: [4.1, 1.0, 2.0]}\n" \
             "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.04, size_y: 2.0, size_z: 1.0}}\n" \
             "    components:\n      - {type: air-surface3d, props: {material: wood}}\n"

/* A magazine in a closed room: heard at the shooter, in the next room and there
 * behind a shut door; its gas warms the room and leaves soot, casings land. */
static void
test_magazine (void)
{
	const gchar          *gun = DOOR "  - name: Gun\n    transform: {location: [2.0, 1.4, 1.0]}\n    components:\n"
	                            "      - {type: air-gun3d, props: {profile: pistol-9mm}}\n";
	static const gchar   *names[] = { "shooter", "next room", "behind the door" };
	gdouble               power[3];
	guint                 place;

	for (place = 0; place < 3; place++)
	{
		g_autoptr(LrgWorld3D) world = make_level ("quality: medium", gun);
		LrgAirComponent      *air;
		LrgAirFlow           *flow;
		LrgAirGunComponent   *weapon = LRG_AIR_GUN_COMPONENT (part (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT));
		const gfloat          here[3] = { 2.0f, 1.25f, 2.0f };
		g_autofree gfloat    *out = g_new (gfloat, 2 * 800);
		Heard                 heard = { { 0 }, 0.0 };
		gdouble               joules = 0.0;
		gdouble               soot = 0.0;
		gdouble               kept = 0.0;
		guint                 rounds;
		guint                 room;
		guint                 i;
		LrgAirSample          before;
		LrgAirSample          after;

		lrg_entity3d_set_active (lrg_world3d_find_by_name (world, "Door"), place == 2);
		air = air_of (world);
		flow = flow_of (air);
		if (place == 0)
			listen_at (world, 2.0f, 1.6f, 1.5f);
		else
			listen_at (world, 7.5f, 1.6f, 3.6f);
		g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_sound), &heard);
		frame (world, air, out);
		{
			g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));

			room = lrg_air_snapshot_get_room_at (snap, here);
		}
		g_assert_true (lrg_air_gas_get_room (lrg_air_flow_get_gas (flow), room, &before));
		rounds = lrg_air_gun_component_get_rounds (weapon);
		g_assert_true (lrg_air_gun_component_fire (weapon, 0, 0.0));
		power[place] = 0.0;
		for (i = 0; i < 240; i++)
		{
			frame (world, air, out);
			power[place] += power_of (out, 1600);
			if (g_getenv ("AIR_JOIN_TRACE") != NULL && i % 6 == 0)
				g_test_message ("%u: %.1f dB, %u playing", i, 10.0 * log10 (power_of (out, 1600) + 1e-9),
				                lrg_air_sound_get_n_playing (lrg_air_sound_component_get_sound (lrg_air_component_get_sound_component (air))));
		}
		g_assert_cmpuint (heard.n[LRG_AIR_PULSE_MUZZLE], ==, rounds);
		g_assert_cmpuint (heard.n[LRG_AIR_PULSE_HIT], >=, rounds);
		g_assert_cmpuint (heard.n[LRG_AIR_PULSE_CONTACT], >=, rounds);
		g_assert_true (lrg_air_gas_get_room (lrg_air_flow_get_gas (flow), room, &after));
		/* what the powder left in the air of both rooms */
		{
			gdouble      mass[LRG_AIR_N_SPECIES];
			gdouble      energy = 0.5 * 0.001 * lrg_shot_profile_get (lrg_air_gun_component_get_shot_profile (weapon), "bullet-mass")
			                      * pow (lrg_shot_profile_get (lrg_air_gun_component_get_shot_profile (weapon), "bullet-speed"), 2.0);

			lrg_air_gas_get_total (lrg_air_flow_get_gas (flow), mass, NULL);
			kept = mass[LRG_AIR_SOOT];
			joules = 1.1 * energy * rounds;
			soot = 2e-5 * energy / 1700.0 * rounds;
		}
		g_test_message ("%s: %.1f dB, %u shots, %u hits, %u contacts; %.2f K warmer, %.2g mg/m3 of soot; %.0f J and %.3g mg went in, %.3g mg are there",
		                names[place], 10.0 * log10 (power[place]), heard.n[LRG_AIR_PULSE_MUZZLE],
		                heard.n[LRG_AIR_PULSE_HIT], heard.n[LRG_AIR_PULSE_CONTACT], (gdouble) (after.temperature - before.temperature),
		                1e6 * (gdouble) after.content[LRG_AIR_SOOT], joules, soot * 1e6, kept * 1e6);
		near ("soot in all rooms", kept, soot, 0.02);
		g_assert_cmpfloat (after.temperature, >, before.temperature);
		g_assert_cmpfloat (after.content[LRG_AIR_SOOT], >, 0.0f);
	}
	/* Bare concrete, 72 m2 at 2 %, and 2 m2 of door: what is in the next room is
	 * S / (A + S) of what is in this, 2.3 dB less; the shooter stands behind
	 * the muzzle, where little comes straight.  The casings are nearer too. */
	g_assert_cmpfloat (10.0 * log10 (power[0] / power[1]), >, 0.0);
	g_assert_cmpfloat (10.0 * log10 (power[0] / power[1]), <, 5.0);
	/* 12 kg/m2 of door */
	g_assert_cmpfloat (10.0 * log10 (power[1] / power[2]), >, 10.0);
	g_assert_cmpfloat (10.0 * log10 (power[1] / power[2]), <, 40.0);
}

/* A bullet takes a pane and flies on; the wind after a blast takes one too, and
 * the room keeps the pressure only while it is closed. */
static void
test_blast_and_panes (void)
{
	guint stage;

	for (stage = 0; stage < 2; stage++)
	{
		const gchar          *things = DOOR "  - name: Gun\n    transform: {location: [6.0, 1.5, 2.0], rotation: [0, -1.5708, 0]}\n    components:\n"
		                               "      - {type: air-gun3d, props: {profile: pistol-9mm}}\n"
		                               "  - name: Charge\n    transform: {location: [6.2, 0.05, 2.0]}\n    components:\n"
		                               "      - {type: air-charge3d, props: {mass: 0.01, on-ground: true}}\n";
		g_autoptr(LrgWorld3D) world = make_level ("quality: medium", things);
		LrgAirComponent      *air = air_of (world);
		LrgAirFlow           *flow = flow_of (air);
		LrgAirPaneComponent  *pane = LRG_AIR_PANE_COMPONENT (part (world, "Pane", LRG_TYPE_AIR_PANE_COMPONENT));
		Heard                 heard = { { 0 }, 0.0 };
		const gfloat          here[3] = { 6.0f, 2.0f, 1.0f };
		LrgAirSample          sample;
		gdouble               most = 0.0;
		gdouble               fastest = 0.0;
		guint                 shards = 0;
		guint                 i;

		listen_at (world, 5.0f, 1.6f, 3.0f);
		g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_sound), &heard);
		lrg_world3d_step (world, STEP);
		if (stage == 0)
			g_assert_true (lrg_air_gun_component_fire (LRG_AIR_GUN_COMPONENT (part (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT)), 1, 0.0));
		else
			g_assert_true (lrg_air_charge_component_detonate (LRG_AIR_CHARGE_COMPONENT (part (world, "Charge", LRG_TYPE_AIR_CHARGE_COMPONENT)), 0.0));
		for (i = 0; i < 90; i++)
		{
			gfloat v[3];

			lrg_world3d_step (world, STEP);
			(void) lrg_air_flow_sample (flow, here, &sample);
			most = MAX (most, sample.pressure - 101325.0);
			if (g_getenv ("AIR_JOIN_TRACE") != NULL && i < 12)
				g_test_message ("%u: %.1f Pa %.2f K room %u soot %.3g, load %.3f", i, sample.pressure - 101325.0, (gdouble) sample.temperature,
				                sample.room, (gdouble) sample.content[LRG_AIR_SOOT], lrg_air_pane_component_get_load (pane));
			lrg_air_flow_get_velocity (here, v, flow);
			fastest = MAX (fastest, sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
		}
		{
			g_autoptr(GPtrArray) bodies = lrg_world3d_get_components_of_type (world, LRG_TYPE_RIGID_BODY_COMPONENT);

			for (i = 0; i < bodies->len; i++)
				shards += g_str_has_prefix (lrg_entity3d_get_name (lrg_component_get_entity (g_ptr_array_index (bodies, i))), "Glass shard");
		}
		g_test_message ("%s: pane %.2f, %u shards, %u hits, %u contacts, %u blasts; at most %.0f Pa and %.1f m/s", stage == 0 ? "bullet" : "10 g",
		                lrg_air_pane_component_get_load (pane), shards, heard.n[LRG_AIR_PULSE_HIT], heard.n[LRG_AIR_PULSE_CONTACT],
		                heard.n[LRG_AIR_PULSE_BLAST], most, fastest);
		g_assert_cmpfloat (lrg_air_pane_component_get_load (pane), ==, 1.0);
		g_assert_cmpuint (shards, >=, 9);
		g_assert_cmpuint (heard.n[LRG_AIR_PULSE_HIT], >=, 1);
		g_assert_cmpuint (heard.n[LRG_AIR_PULSE_CONTACT], >, 0);
		if (stage == 1)
		{
			g_assert_cmpuint (heard.n[LRG_AIR_PULSE_BLAST], ==, 1);
			g_assert_cmpfloat (fastest, >, 3.0);
			/* Weibull: 2.25 MPa (0.01 / 40)^0.72 = 5.7 kPa in the closed room, less
			 * what leaves by the pane in the first sixtieth of a second */
			g_assert_cmpfloat (most, >, 1000.0);
			g_assert_cmpfloat (most, <, 6000.0);
		}
		/* the hole is there */
		(void) lrg_air_flow_sample (flow, here, &sample);
		g_assert_cmpfloat (fabs (sample.pressure - 101325.0), <, 60.0);
	}
}

/* Water up to the lintel of the door parts the air of two rooms; what falls into
 * it is heard. */
static void
test_deep_water (void)
{
	const gchar          *water = "  - name: Water\n    transform: {location: [4.1, 1.25, 2.0]}\n    components:\n"
	                              "      - {type: liquid3d, props: {size-x: 9, size-y: 2.6, size-z: 5, cell: 0.25}}\n"
	                              "  - name: Spring\n    transform: {location: [2.0, 0.05, 2.0]}\n    components:\n"
	                              "      - {type: liquid-source3d, props: {fill: 2.2, radius: 0.3}}\n"
	                              "  - name: Crate\n    transform: {location: [6.0, 2.42, 1.0]}\n    components: []\n";
	guint                 deep;

	for (deep = 0; deep < 2; deep++)
	{
		g_autoptr(LrgWorld3D) world = make_level ("quality: medium", water);
		LrgAirComponent      *air;
		LrgAirFlow           *flow;
		Heard                 heard = { { 0 }, 0.0 };
		const gfloat          left[3] = { 2.0f, 2.4f, 2.0f };
		const gfloat          right[3] = { 6.0f, 2.4f, 2.0f };
		LrgAirSample          a;
		LrgAirSample          b;
		guint                 i;

		if (deep == 0)
			g_object_set (part (world, "Spring", LRG_TYPE_LIQUID_SOURCE_COMPONENT), "fill", 0.2f, NULL);
		air = air_of (world);
		flow = flow_of (air);
		listen_at (world, 2.0f, 2.4f, 3.0f);
		g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_sound), &heard);
		for (i = 0; i < 90; i++)
			lrg_world3d_step (world, STEP);
		/* 1000 Pa more on one side: they are even at once, or not at all */
		(void) lrg_air_flow_sample (flow, left, &a);
		g_assert_cmpuint (a.room, !=, 0);
		lrg_air_gas_heat (lrg_air_flow_get_gas (flow), a.room, 30000.0);
		lrg_world3d_step (world, STEP);
		for (i = 0; i < 30; i++)
			lrg_world3d_step (world, STEP);
		(void) lrg_air_flow_sample (flow, left, &a);
		(void) lrg_air_flow_sample (flow, right, &b);
		g_test_message ("water %.1f m: rooms %u and %u, %.1f and %.1f Pa", deep ? 2.2 : 0.2, a.room, b.room, a.pressure - 101325.0, b.pressure - 101325.0);
		if (deep)
		{
			g_assert_cmpuint (a.room, !=, b.room);
			g_assert_cmpfloat (a.pressure - b.pressure, >, 500.0);
		}
		else
			g_assert_cmpfloat (fabs (a.pressure - b.pressure), <, 20.0);
	}
}

/* A body that falls into water makes a sound, water that pours one that goes
 * on. */
static void
test_splash (void)
{
	const gchar          *water = "  - name: Water\n    transform: {location: [4.1, 1.25, 2.0]}\n    components:\n"
	                              "      - {type: liquid3d, props: {size-x: 9, size-y: 2.6, size-z: 5, cell: 0.25}}\n"
	                              "  - name: Pool\n    transform: {location: [2.0, 0.05, 2.0]}\n    components:\n"
	                              "      - {type: liquid-source3d, props: {fill: 0.4, radius: 0.3}}\n"
	                              "  - name: Ball\n    transform: {location: [2.0, 2.0, 2.0]}\n"
	                              "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.2, size_y: 0.2, size_z: 0.2}}\n"
	                              "    physics: {body: dynamic, mass: 4, shapes: [{kind: box, half_extents: [0.1, 0.1, 0.1]}]}\n";
	g_autoptr(LrgWorld3D) world = make_level ("quality: medium", water);
	LrgAirComponent      *air = air_of (world);
	Heard                 heard = { { 0 }, 0.0 };
	g_autofree gfloat    *out = g_new (gfloat, 2 * 800);
	gdouble               before = 0.0;
	gdouble               after = 0.0;
	guint                 i;

	listen_at (world, 1.0f, 1.6f, 3.0f);
	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_sound), &heard);
	for (i = 0; i < 90; i++)
	{
		frame (world, air, out);
		if (heard.n[LRG_AIR_PULSE_OTHER] == 0)
			before = MAX (before, power_of (out, 1600));
		else
			after = MAX (after, power_of (out, 1600));
	}
	g_test_message ("%u splashes; frame power %.3g before, %.3g after", heard.n[LRG_AIR_PULSE_OTHER], before, after);
	g_assert_cmpuint (heard.n[LRG_AIR_PULSE_OTHER], >=, 1);
	g_assert_cmpfloat (after, >, 100.0 * MAX (before, 1e-9));
}

/* The level at one ear after a moment, with a steady hum in the room. */
static gdouble
level_there (LrgWorld3D      *world,
             LrgAirComponent *air,
             gfloat          *out,
             gfloat           y,
             gdouble         *apart)
{
	gdouble sum = 0.0;
	gdouble mid = 0.0;
	guint   i;
	guint   k;

	listen_at (world, 2.0f, y, 2.0f);
	for (i = 0; i < 60; i++)
	{
		lrg_world3d_step (world, STEP);
		memset (out, 0, 2 * 800 * sizeof (gfloat));
		(void) lrg_audio_source_render (LRG_AUDIO_SOURCE (lrg_air_sound_component_get_sound (lrg_air_component_get_sound_component (air))),
		                                out, 800, 2, 48000);
		if (i >= 30)
			for (k = 0; k < 800; k++)
			{
				sum += 0.5 * (out[k * 2] * out[k * 2] + out[k * 2 + 1] * out[k * 2 + 1]);
				mid += (out[k * 2] - out[k * 2 + 1]) * (out[k * 2] - out[k * 2 + 1]);
			}
	}
	*apart = mid / MAX (sum, 1e-30);
	return 10.0 * log10 (MAX (sum, 1e-30));
}

/* Under water what is in the room is some 32 dB quieter and has no side, and out
 * of it all is as before. */
static void
test_under_water (void)
{
	const gchar          *water = "  - name: Water\n    transform: {location: [4.1, 1.25, 2.0]}\n    components:\n"
	                              "      - {type: liquid3d, props: {size-x: 9, size-y: 2.6, size-z: 5, cell: 0.25}}\n"
	                              "  - name: Pool\n    transform: {location: [2.0, 0.05, 2.0]}\n    components:\n"
	                              "      - {type: liquid-source3d, props: {fill: 1.0, radius: 0.3}}\n";
	g_autoptr(LrgWorld3D) world = make_level ("quality: medium", water);
	LrgAirComponent      *air = air_of (world);
	LrgAirSoundComponent *ears;
	g_autofree gfloat    *samples = g_new (gfloat, 48000 * 6);
	g_autofree gfloat    *out = g_new (gfloat, 2 * 800);
	const gfloat          from[3] = { 3.2f, 1.7f, 1.0f };
	gdouble               before;
	gdouble               under;
	gdouble               after;
	gdouble               apart[3];
	guint                 i;

	for (i = 0; i < 48000 * 6; i++)
		samples[i] = 0.5f * sinf ((gfloat) (2.0 * G_PI * 500.0 * (i % 4800) / 48000.0));
	listen_at (world, 2.0f, 1.6f, 2.0f);
	for (i = 0; i < 20; i++)
		frame (world, air, out);
	ears = lrg_air_component_get_sound_component (air);
	g_object_set (ears, "ears", LRG_AIR_EARS_HEADPHONES, NULL);
	g_assert_cmpuint (lrg_air_sound_play (lrg_air_sound_component_get_sound (ears), samples, 48000 * 6, TRUE, from), !=, 0);
	/* Waves are worked out for the place under water when somebody is there, and
	 * say more of the room above, too: once down and up before anything counts. */
	(void) level_there (world, air, out, 0.5f, &apart[0]);
	(void) level_there (world, air, out, 0.5f, &apart[0]);
	/* the room answers after a while */
	for (i = 0; i < 4; i++)
		before = level_there (world, air, out, 1.6f, &apart[0]);
	under = level_there (world, air, out, 0.5f, &apart[1]);
	after = level_there (world, air, out, 1.6f, &apart[2]);
	g_test_message ("in the air 0 dB, under water %.1f, out again %.1f; the ears differ by %.3f, %.2g, %.3f", under - before, after - before,
	                apart[0], apart[1], apart[2]);
	/* 6 dB for the surface, 38 for the ear at 500 Hz, and it is another place */
	g_assert_cmpfloat_with_epsilon (under - before, -32.0, 5.0);
	g_assert_cmpfloat (apart[0], >, 0.01);
	g_assert_cmpfloat (apart[1], <, 1e-6);
	g_assert_cmpfloat_with_epsilon (apart[2], apart[0], 0.1 * apart[0]);
	g_assert_cmpfloat_with_epsilon (after - before, 0.0, 1.5);
}

/* Jets fly as particles and are no falls of the flood: they are heard where they
 * land.  0.031 m3/s at 4 m/s, 10 cm wide, 1.9 m down, arrives as if it had fallen
 * 2.7 m; by Hathway, Kang and Johnson (2014) 76 dB of sound power a metre and the
 * square of the drop that is 75 dB.  72 m2 of bare concrete that take a fiftieth
 * make 4 / 1.44 as much of it, 79 dB. */
static void
test_jet (void)
{
	const gchar          *water = "  - name: Water\n    transform: {location: [4.1, 1.25, 2.0]}\n    components:\n"
	                              "      - {type: liquid3d, props: {size-x: 9, size-y: 2.6, size-z: 5, cell: 0.25}}\n"
	                              "  - name: Spray\n    transform: {location: [2.0, 1.1, 2.0]}\n    components:\n"
	                              "      - {type: liquid-particles3d, props: {size-x: 1, size-y: 2, size-z: 1, cell: 0.05, max-particles: 20000}}\n"
	                              "  - name: Pipe\n    transform: {location: [2.0, 2.0, 2.0]}\n    components:\n"
	                              "      - {type: liquid-source3d, props: {jet: true, rate: 0, radius: 0.05, velocity-y: -4}}\n";
	g_autoptr(LrgWorld3D) world = make_level ("quality: medium", water);
	LrgAirComponent      *air = air_of (world);
	LrgComponent         *pipe = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Pipe"), LRG_TYPE_LIQUID_SOURCE_COMPONENT);
	g_autofree gfloat    *out = g_new (gfloat, 2 * 800);
	gdouble               level[3];
	guint                 turn;
	guint                 i;

	listen_at (world, 1.0f, 1.6f, 3.0f);
	for (turn = 0; turn < 3; turn++)
	{
		gdouble sum = 0.0;

		g_object_set (pipe, "rate", turn == 1 ? 0.031f : 0.0f, NULL);
		for (i = 0; i < 60; i++)
		{
			frame (world, air, out);
			/* what the room has of the last turn is gone by then */
			if (i >= 45)
				sum += power_of (out, 1600);
		}
		level[turn] = 10.0 * log10 (MAX (sum / (15.0 * 1600.0), 1e-20) / 4e-10);
	}
	g_test_message ("before %.1f dB, a jet %.1f, shut off %.1f", level[0], level[1], level[2]);
	g_assert_cmpfloat_with_epsilon (level[1], 79.0, 6.0);
	g_assert_cmpfloat (level[0], <, level[1] - 30.0);
	g_assert_cmpfloat (level[2], <, level[1] - 12.0);
}

/* A film can be made again: offline the wind of another thread, the sums that
 * several threads make and what the card is late with come at the same step each
 * time, so papers fly the same way to the last bit. */
static void
test_again (void)
{
	const gchar *papers = "  - name: Paper 1\n    transform: {location: [2.0, 1.0, 1.0]}\n"
	                      "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.21, size_y: 0.003, size_z: 0.3}}\n"
	                      "    physics: {body: dynamic, mass: 0.005, shapes: [{kind: box, half_extents: [0.105, 0.0015, 0.15]}]}\n"
	                      "  - name: Paper 2\n    transform: {location: [6.0, 1.8, 2.0], rotation: [0.2, 0.4, 0]}\n"
	                      "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.21, size_y: 0.003, size_z: 0.3}}\n"
	                      "    physics: {body: dynamic, mass: 0.005, shapes: [{kind: box, half_extents: [0.105, 0.0015, 0.15]}]}\n"
	                      "  - name: Fire\n    transform: {location: [2.0, 0.3, 2.0]}\n    components:\n"
	                      "      - {type: air-smoke3d, props: {soot: 0.1, watts: 2000, radius: 0.2}}\n";
	/* kept from one part of the test to the next: all are the same as the first */
	static gfloat   first[60][32];
	static gboolean has_first;
	guint           turn;
	guint           i;

	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgWorld3D) world = make_level ("quality: high, sound: false, wind-speed: 6, wind-heading: 90", papers);
		LrgAirComponent      *air = air_of (world);

		lrg_air_pane_component_break (LRG_AIR_PANE_COMPONENT (part (world, "Pane", LRG_TYPE_AIR_PANE_COMPONENT)));
		for (i = 0; i < 60; i++)
		{
			gfloat now[32];

			if (i == 20)
				g_object_set (air, "wind-heading", 240.0f, "wind-speed", 14.0f, NULL);
			lrg_world3d_step (world, STEP);
			lrg_entity3d_get_world_matrix (lrg_world3d_find_by_name (world, "Paper 1"), now);
			lrg_entity3d_get_world_matrix (lrg_world3d_find_by_name (world, "Paper 2"), now + 16);
			if (!has_first)
				memcpy (first[i], now, sizeof now);
			else if (memcmp (first[i], now, sizeof now) != 0)
				g_error ("step %u of the %u. time is another", i, turn + 1u);
		}
		has_first = TRUE;
	}
}

/* The rumble of wind has the levels of van den Berg's formula in thirds of an
 * octave, and a microphone in a gale gets it. */
static void
test_wind_noise (void)
{
	const gdouble              speeds[2] = { 5.0, 15.0 };
	const gdouble              thirds[4] = { 20.0, 63.0, 200.0, 630.0 };
	guint                      v;
	guint                      f;

	for (v = 0; v < 2; v++)
	{
		g_autoptr(LrgAirWindNoise) wind = lrg_air_wind_noise_new (0.18f);
		const guint                n = 60 * RATE;
		g_autofree gfloat         *x = g_new0 (gfloat, n);

		lrg_air_wind_noise_set_diameter (wind, 0.09f);
		lrg_air_wind_noise_set_speed (wind, (gfloat) speeds[v]);
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (wind), x, n, 1, RATE);
		for (f = 0; f < 4; f++)
		{
			/* the mean of single lines over the band, each over a second */
			gdouble sum = 0.0;
			guint   lines = 0;
			gdouble at;
			gdouble got;
			gdouble want = lrg_air_wind_noise_get_level (speeds[v], 0.09, thirds[f]);
			guint   s;

			for (at = floor (thirds[f] * pow (2.0, -1.0 / 6.0)) + 1.0; at <= thirds[f] * pow (2.0, 1.0 / 6.0); at += MAX (floor (thirds[f] / 100.0), 1.0))
			{
				for (s = 2; s < 60; s += 3)
				{
					const gdouble w = 2.0 * cos (2.0 * G_PI * at / RATE);
					gdouble       s1 = 0.0;
					gdouble       s2 = 0.0;
					guint         i;

					for (i = 0; i < RATE; i++)
					{
						/* von Hann's window, or the low part leaks into all */
						const gdouble s0 = x[s * RATE + i] * (0.5 - 0.5 * cos (2.0 * G_PI * i / RATE)) + w * s1 - s2;

						s2 = s1;
						s1 = s0;
					}
					/* power in 1 Hz: the window keeps 3 / 8 of it */
					sum += 2.0 / 0.375 * (s1 * s1 + s2 * s2 - w * s1 * s2) / ((gdouble) RATE * RATE);
				}
				lines++;
			}
			sum = sum / (20.0 * lines) * thirds[f] * (pow (2.0, 1.0 / 6.0) - pow (2.0, -1.0 / 6.0));
			got = 10.0 * log10 (sum / 4e-10);
			g_test_message ("%.0f m/s, %.0f Hz: %.1f dB, expected %.1f", speeds[v], thirds[f], got, want);
			physics_check ("sound", physics_words ("Rumble of %.0f m/s in a microphone, %.0f Hz", speeds[v], thirds[f]), "van den Berg 2006", "dB", want,
			               got, 2.0);
			g_assert_cmpfloat (fabs (got - want), <, 2.0);
		}
	}
	/* A storm on a window that is gone, heard in the room: 10 + 50 lg v + 10 lg A
	 * of sound power, in a room of A = 1.5 m2 that is 4 / A of it in level. */
	{
		g_autoptr(LrgWorld3D) world = make_level ("quality: medium, wind-speed: 24, wind-heading: 180", NULL);
		LrgAirComponent      *air = air_of (world);
		g_autofree gfloat    *out = g_new (gfloat, 2 * 800);
		const gfloat          hole[3] = { 7.7f, 1.5f, 2.0f };
		gdouble               power[2] = { 0.0, 0.0 };
		gfloat                through[3];
		guint                 i;

		/* no shards: they would rattle over the floor in this wind */
		g_object_set (part (world, "Pane", LRG_TYPE_AIR_PANE_COMPONENT), "shards", 0u, NULL);
		listen_at (world, 5.5f, 1.6f, 3.0f);
		for (i = 0; i < 240; i++)
		{
			if (i == 60)
			{
				g_autoptr(LrgEntity3D) wall = g_object_ref (lrg_world3d_find_by_name (world, "Wall 2"));

				/* and one across it, for there is no draught without */
				lrg_entity3d_set_active (wall, FALSE);
				lrg_air_pane_component_break (LRG_AIR_PANE_COMPONENT (part (world, "Pane", LRG_TYPE_AIR_PANE_COMPONENT)));
			}
			frame (world, air, out);
			if (i >= 30 && i < 60)
				power[0] += power_of (out, 1600) / (30.0 * 1600.0);
			if (i >= 210)
				power[1] += power_of (out, 1600) / (30.0 * 1600.0);
		}
		lrg_air_flow_get_velocity (hole, through, flow_of (air));
		g_test_message ("storm: %.1f dB behind the pane, %.1f dB when it is gone, %.1f m/s in the jet of 1 m2", 10.0 * log10 (power[0] / 4e-10 + 1e-9),
		                10.0 * log10 (power[1] / 4e-10), fabs (through[0]));
		g_assert_cmpfloat (fabs (through[0]), >, 3.0);
		/* there is the way out too, and a bit of it comes straight */
		g_assert_cmpfloat (fabs (10.0 * log10 (power[1] / 4e-10) - (10.0 + 50.0 * log10 (fabs (through[0])) + 10.0 * log10 (0.61 * 4.0 / 1.5))), <, 6.0);
	}
	{
		g_autoptr(LrgWorld3D) world = make_level ("quality: medium, wind-speed: 15, microphone: body-camera", NULL);
		LrgAirComponent      *air = air_of (world);
		LrgAudioSource       *sound = LRG_AUDIO_SOURCE (lrg_air_sound_component_get_sound (lrg_air_component_get_sound_component (air)));
		gdouble               power[2] = { 0.0, 0.0 };
		g_autofree gfloat    *out = g_new (gfloat, 2 * 800);
		guint                 i;

		for (v = 0; v < 2; v++)
		{
			if (v == 0)
				listen_at (world, 2.0f, 1.6f, 2.0f);
			else
				listen_at (world, 4.0f, 4.0f, 2.0f);
			for (i = 0; i < 90; i++)
			{
				lrg_world3d_step (world, STEP);
				memset (out, 0, 2 * 800 * sizeof (gfloat));
				(void) lrg_audio_source_render (sound, out, 800, 2, RATE);
				if (i >= 60)
					power[v] += power_of (out, 1600) / (30.0 * 1600.0);
			}
		}
		g_test_message ("body camera: %.1f dB of full scale in the room, %.1f on the roof", 10.0 * log10 (power[0]), 10.0 * log10 (power[1]));
		g_assert_cmpfloat (10.0 * log10 (power[1] / power[0]), >, 15.0);
	}
}

/* The ears of a level reach its sound, also when they are changed while it runs. */
static void
test_ears (void)
{
	g_autoptr(LrgWorld3D)  world = make_level ("quality: medium, ears: binaural, head: ku100", NULL);
	LrgAirComponent       *air = air_of (world);
	LrgAirSoundComponent  *sound = lrg_air_component_get_sound_component (air);
	g_autofree gchar      *head = NULL;
	LrgAirEars             ears;

	g_object_get (sound, "ears", &ears, "head", &head, NULL);
	g_assert_cmpint (ears, ==, LRG_AIR_EARS_BINAURAL);
	g_assert_cmpstr (head, ==, "ku100");
	g_clear_pointer (&head, g_free);
	g_object_set (air, "ears", LRG_AIR_EARS_SPEAKERS, "head", NULL, NULL);
	g_object_get (sound, "ears", &ears, "head", &head, NULL);
	g_assert_cmpint (ears, ==, LRG_AIR_EARS_SPEAKERS);
	g_assert_null (head);
	g_object_get (air, "ears", &ears, "head", &head, NULL);
	g_assert_cmpint (ears, ==, LRG_AIR_EARS_SPEAKERS);
	g_assert_null (head);
}

/* The box of smoke, the waves and the wind follow the budget, never the exact
 * mode. */
static void
test_budget (void)
{
	g_autoptr(LrgWorld3D) world = make_level ("quality: high, budget: 0.01, wind-speed: 5", NULL);
	LrgAirComponent      *air = lrg_air_component_find (world);
	gdouble               grid;
	gdouble               flow;
	gdouble               smoke;
	gdouble               sound;
	guint                 i;

	for (i = 0; i < 125; i++)
		lrg_world3d_step (world, STEP);
	g_assert_cmpuint (lrg_air_component_get_thrift (air), ==, 3);
	g_assert_cmpfloat (lrg_air_component_get_cost (air, &grid, &flow, &smoke, &sound), >, 0.01);
	g_test_message ("ms a frame on this machine: grid %.2f, wind and rooms %.2f, smoke %.2f, sound %.2f", grid, flow, smoke, sound);
	g_object_set (air, "budget", 1000.0f, NULL);
	for (i = 0; i < 35 * 11; i++)
		lrg_world3d_step (world, STEP);
	g_assert_cmpuint (lrg_air_component_get_thrift (air), <, 3);
	lrg_air_component_set_offline (air, TRUE);
	g_assert_cmpuint (lrg_air_component_get_thrift (air), ==, 0);
}

/* A saved game: gas in a room, a hole where a pane was, water on the floor. */
static void
test_save (void)
{
	const gchar         *water = DOOR "  - name: Water\n    transform: {location: [4.1, 1.25, 2.0]}\n    components:\n"
	                             "      - {type: liquid3d, props: {size-x: 9, size-y: 2.6, size-z: 5, cell: 0.25}}\n"
	                             "  - name: Pool\n    transform: {location: [2.0, 0.05, 2.0]}\n    components:\n"
	                             "      - {type: liquid-source3d, props: {fill: 0.1, radius: 0.3}}\n";
	const gfloat         left[3] = { 2.0f, 1.6f, 2.0f };
	g_autofree gchar    *text = NULL;
	g_autoptr(GError)    error = NULL;
	LrgAirSample         was;
	gfloat               volume;
	guint                turn;

	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgWorld3D)     world = make_level ("quality: medium", water);
		LrgAirComponent          *air = air_of (world);
		LrgAirPaneComponent      *pane = LRG_AIR_PANE_COMPONENT (part (world, "Pane", LRG_TYPE_AIR_PANE_COMPONENT));
		LrgLiquidComponent       *liquid = LRG_LIQUID_COMPONENT (part (world, "Water", LRG_TYPE_LIQUID_COMPONENT));
		g_autoptr(LrgSaveContext) context = NULL;
		LrgAirSample              sample;
		guint                     i;

		if (turn == 0)
		{
			const gfloat at[3] = { 3.0f, 0.1f, 3.0f };

			for (i = 0; i < 5; i++)
				lrg_world3d_step (world, STEP);
			(void) lrg_air_flow_sample (flow_of (air), left, &sample);
			(void) lrg_air_gas_release (lrg_air_flow_get_gas (flow_of (air)), sample.room, LRG_AIR_PROPANE, 1.0, 300.0);
			(void) lrg_liquid_flow_add_volume (lrg_liquid_component_get_flow (liquid), at, 0.5f, 0.7f, NULL);
			lrg_air_pane_component_break (pane);
			for (i = 0; i < 60; i++)
				lrg_world3d_step (world, STEP);
			(void) lrg_air_flow_sample (flow_of (air), left, &was);
			volume = lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid));
			context = lrg_save_context_new_for_save ();
			g_assert_true (lrg_saveable_save (LRG_SAVEABLE (air), context, &error));
			g_assert_no_error (error);
			text = lrg_save_context_to_string (context, &error);
			g_assert_no_error (error);
			continue;
		}
		context = lrg_save_context_new_for_load (text, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (air), context, &error));
		g_assert_no_error (error);
		g_assert_false (lrg_entity3d_get_active (lrg_component_get_entity (LRG_COMPONENT (pane))));
		(void) lrg_air_flow_sample (flow_of (air), left, &sample);
		near ("pressure", sample.pressure, was.pressure, 1e-4);
		near ("temperature", sample.temperature, was.temperature, 1e-3);
		near ("propane", sample.content[LRG_AIR_PROPANE], was.content[LRG_AIR_PROPANE], 1e-3);
		lrg_world3d_step (world, STEP);
		near ("water", lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid)), volume, 1e-3);
	}
}

/* The wind of the level is that of its trees, its water and the liquid on its
 * floors. */
static void
test_followers (void)
{
	g_autoptr(LrgAirFlow)         flow = lrg_air_flow_new (NULL);
	g_autoptr(LrgFoliage)         foliage = lrg_foliage_new ();
	g_autoptr(LrgWaterComponent)  water = lrg_water_component_new ();
	LrgWaterSurface              *surface = lrg_water_component_get_surface (water);
	const gfloat                  scale = lrg_water_surface_get_wave_scale (surface);
	gfloat                        x;
	gfloat                        z;
	guint                         i;

	g_object_set (lrg_air_flow_get_wind (flow), "speed", 10.0f, "heading", 0.0f, "turbulence", 0.0f, NULL);
	g_assert_true (lrg_air_flow_lead (flow, G_OBJECT (foliage), NULL, 1.0f));
	g_assert_true (lrg_air_flow_lead (flow, G_OBJECT (water), NULL, 1.0f));
	for (i = 0; i < 60 * 60; i++)
		lrg_air_flow_step (flow, STEP);
	lrg_foliage_get_wind (foliage, &x, &z);
	near ("wind on trees", x, 10.0, 0.02);
	g_assert_cmpfloat (fabs (z), <, 0.1);
	/* twice the breeze it was made for: waves four times as high */
	near ("waves", lrg_water_surface_get_wave_scale (surface), 4.0 * scale, 0.05);
	/* what it had before comes back */
	lrg_foliage_set_wind (foliage, 3.0f, 4.0f);
	lrg_foliage_get_wind (foliage, &x, &z);
	near ("set by hand", x + z, 7.0, 1e-6);
	lrg_air_flow_release (flow, G_OBJECT (foliage));
	lrg_foliage_get_wind (foliage, &x, &z);
	g_assert_cmpfloat (fabs (x) + fabs (z), <, 1e-6);
	lrg_air_flow_release (flow, G_OBJECT (water));
	near ("waves again", lrg_water_surface_get_wave_scale (surface), scale, 1e-6);
}

static void
slab (LrgWorld3D  *world,
      const gchar *name,
      gfloat       x,
      gfloat       y,
      gfloat       z,
      gfloat       sx,
      gfloat       sy,
      gfloat       sz)
{
	const gfloat              at[3] = { x, y, z };
	const gfloat              size[3] = { sx, sy, sz };
	LrgMeshRendererComponent *look = lrg_mesh_renderer_component_new ();
	g_autoptr(LrgEntity3D)    entity = lrg_entity3d_new_with_name (name);

	lrg_mesh_renderer_component_set_primitive (look, LRG_PRIMITIVE_CUBE);
	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_set_scale (entity, size);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (look));
	g_object_unref (look);
	lrg_world3d_add_entity (world, entity);
}

/* A town of closed sheds that nobody prepared: the game goes on while its grid
 * is made, then there are rooms with air in them, and a wall that goes is known
 * two steps later. */
static void
test_background (void)
{
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgAirComponent) air = lrg_air_component_new (LRG_AIR_QUALITY_MEDIUM);
	g_autoptr(LrgEntity3D)     middle = lrg_entity3d_new_with_name ("Air");
	const gfloat               at[3] = { 40.0f, -1.0f, 40.0f };
	const gfloat               inside[3] = { 4.0f, 1.5f, 4.0f };
	LrgAirFlow                *flow = NULL;
	LrgAirSample               sample;
	gint64                     begun;
	gdouble                    worst = 0.0;
	gdouble                    second = 0.0;
	gdouble                    first = 0.0;
	gdouble                    whole;
	guint                      steps = 0;
	guint                      i;

	slab (world, "Ground", 40.0f, -0.5f, 40.0f, 80.0f, 1.0f, 80.0f);
	for (i = 0; i < 100; i++)
	{
		const gfloat x = 8.0f * (gfloat) (i % 10u) + 4.0f;
		const gfloat z = 8.0f * (gfloat) (i / 10u) + 4.0f;

		slab (world, i == 0 ? "Left" : "Wall", x - 2.1f, 1.6f, z, 0.2f, 3.2f, 4.4f);
		slab (world, "Wall", x + 2.1f, 1.6f, z, 0.2f, 3.2f, 4.4f);
		slab (world, "Wall", x, 1.6f, z - 2.1f, 4.4f, 3.2f, 0.2f);
		slab (world, "Wall", x, 1.6f, z + 2.1f, 4.4f, 3.2f, 0.2f);
		slab (world, "Roof", x, 3.3f, z, 4.4f, 0.2f, 4.4f);
	}
	g_object_set (air, "size-x", 80.0f, "size-y", 9.0f, "size-z", 80.0f, "smoke", FALSE, NULL);
	lrg_entity3d_set_position (middle, at);
	lrg_entity3d_add_component (middle, LRG_COMPONENT (air));
	lrg_world3d_add_entity (world, middle);

	begun = g_get_monotonic_time ();
	for (;;)
	{
		const gint64 start = g_get_monotonic_time ();
		gdouble      took;

		lrg_world3d_step (world, STEP);
		took = (gdouble) (g_get_monotonic_time () - start) * 1e-3;
		if (steps++ == 0)
			first = took;
		else
		{
			/* the longest but one: another program may hold up a frame */
			second = MAX (second, MIN (worst, took));
			worst = MAX (worst, took);
		}
		flow = lrg_air_component_get_flow_component (air) != NULL
		       ? lrg_air_flow_component_get_flow (lrg_air_component_get_flow_component (air)) : NULL;
		if (flow != NULL)
			break;
		g_usleep (5000);
	}
	whole = (gdouble) (g_get_monotonic_time () - begun) * 1e-3;
	g_test_message ("grid after %.0f ms and %u steps; the first took %.0f ms, the longest of the others %.1f", whole, steps, first, worst);
	g_assert_cmpuint (steps, >, 5);
	g_assert_cmpfloat (first, <, 0.8 * whole);
	g_assert_cmpfloat (second, <, 0.2 * whole);
	/* the shed is closed, and what is in it is air of a room */
	g_assert_true (lrg_air_flow_sample (flow, inside, &sample));
	g_assert_false (sample.outside);
	near ("pressure in a shed", sample.pressure, 101325.0, 0.01);
	near ("warmth in a shed", sample.temperature, 293.15, 0.01);

	/* a wall that goes is gone two steps later */
	lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "Left"));
	for (i = 1; i < 300; i++)
	{
		const gfloat              left[3] = { -1.0f, 0.0f, 0.0f };
		g_autoptr(LrgAirSnapshot) snap = NULL;

		lrg_world3d_step (world, STEP);
		snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
		if (!lrg_air_snapshot_trace (snap, inside, left, 10.0f, NULL))
			break;
		g_usleep (2000);
	}
	g_test_message ("a wall that went is known after %u steps", i);
	g_assert_cmpuint (i, >=, 2);
	g_assert_cmpuint (i, <, 60);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/air/join/one-grid", test_one_grid);
	g_test_add_func ("/air/join/from-code", test_from_code);
	g_test_add_func ("/air/join/own-components", test_own_components);
	g_test_add_func ("/air/join/time-of-pulses", test_time_of_pulses);
	g_test_add_func ("/air/join/blast-level", test_blast_level);
	g_test_add_func ("/air/join/magazine", test_magazine);
	g_test_add_func ("/air/join/blast-and-panes", test_blast_and_panes);
	g_test_add_func ("/air/join/deep-water", test_deep_water);
	g_test_add_func ("/air/join/splash", test_splash);
	g_test_add_func ("/air/join/under-water", test_under_water);
	g_test_add_func ("/air/join/jet", test_jet);
	/* eight times in all */
	g_test_add_func ("/air/join/again/1", test_again);
	g_test_add_func ("/air/join/again/2", test_again);
	g_test_add_func ("/air/join/again/3", test_again);
	g_test_add_func ("/air/join/again/4", test_again);
	g_test_add_func ("/air/join/wind-noise", test_wind_noise);
	g_test_add_func ("/air/join/budget", test_budget);
	g_test_add_func ("/air/join/save", test_save);
	g_test_add_func ("/air/join/followers", test_followers);
	g_test_add_func ("/air/join/background", test_background);
	g_test_add_func ("/air/join/ears", test_ears);
	return g_test_run ();
}
