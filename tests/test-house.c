/* test-house.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * examples/data/house/house.rlevel: a room of wood, brick, plaster, glass, steel and cloth
 * in which nothing but "made-of" is said.  A shot, a fall, a splash, a fire and a shout
 * behind the wall give what the library says; and with everything off the level gives bit
 * for bit what it gave before there were materials.
 */

#include <glib/gstdio.h>
#include <libregnum.h>
#include <string.h>

#define STEP (1.0f / 60.0f)

#define near(a, b, room) g_assert_cmpfloat (fabs ((gdouble) (a) - (gdouble) (b)), <=, (room))

#if defined (__x86_64__) && defined (__GLIBC__)
/* what the library of 2ed9bd6c, before any module asked a material, gives for the level
 * without its weight3d, built with the same compiler */
static const gchar before[] = "3632834e0e71c868594d156a42adc85a4366f76a91a2a9952de928fda332322d";
#endif

/* @drop: lines with this in them are left out */
static LrgWorld3D *
open_house (const gchar *parts,
            const gchar *drop)
{
	g_autofree gchar    *file = g_strdup ("../examples/data/house/house.rlevel");
	g_autofree gchar    *dir = g_dir_make_tmp ("house-XXXXXX", NULL);
	g_autofree gchar    *path = g_build_filename (dir, "house.rlevel", NULL);
	g_autofree gchar    *text = NULL;
	g_autofree gchar    *plain = NULL;
	g_autoptr(GRegex)    pictures = g_regex_new ("material: [^,{]*, |^  sky: .*$|quality: high, ", G_REGEX_MULTILINE, 0, NULL);
	g_auto(GStrv)        lines = NULL;
	g_autoptr(GString)   out = g_string_new (NULL);
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();
	guint                i;

	g_assert_true (g_file_get_contents (file, &text, NULL, &error));
	/* textures take seconds and tell nothing here; coarser air does */
	plain = g_regex_replace_literal (pictures, text, -1, 0, "", 0, &error);
	g_assert_no_error (error);
	lines = g_strsplit (plain, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		if (drop != NULL && strstr (lines[i], drop) != NULL)
			continue;
		if (g_str_has_prefix (lines[i], "materials:"))
		{
			if (parts != NULL)
				g_string_append_printf (out, "%s\n", *parts != '\0' ? parts : lines[i]);
			continue;
		}
		g_string_append (out, lines[i]);
		g_string_append_c (out, '\n');
	}
	g_assert_true (g_file_set_contents (path, out->str, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_unlink (path);
	g_rmdir (dir);
	return world;
}

static LrgEntity3D *
thing_of (LrgWorld3D  *world,
          const gchar *name)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return entity;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, STEP);
}

static void
shoot (LrgWorld3D   *world,
       const gfloat *from,
       const gfloat *at)
{
	LrgEntity3D        *entity = thing_of (world, "Gun");
	LrgAirGunComponent *gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_AIR_GUN_COMPONENT));
	gfloat              turned[3] = { 0.0f, 0.0f, 0.0f };
	gfloat              way[3];
	guint               k;

	for (k = 0; k < 3; k++)
		way[k] = at[k] - from[k];
	turned[1] = atan2f (-way[0], -way[2]);
	turned[0] = atan2f (way[1], sqrtf (way[0] * way[0] + way[2] * way[2]));
	lrg_entity3d_set_position (entity, from);
	lrg_entity3d_set_rotation_euler (entity, turned);
	lrg_air_gun_component_reload (gun);
	(void) lrg_air_gun_component_fire (gun, 1, 0.0);
}

/* ==========================================================================
 * Off
 * ========================================================================== */

static void
sum_sound (LrgAirSoundBus *bus,
           LrgAirPulse    *pulse,
           GChecksum      *sum)
{
	guint         n;
	const gfloat *samples = lrg_air_pulse_get_samples (pulse, &n);

	(void) bus;
	g_checksum_update (sum, (const guchar *) samples, (gssize) (n * sizeof (gfloat)));
}

/* two seconds of falls and a shot: where everything is after each step, every sound, and
 * the air of the room */
static gchar *
sum_of (LrgWorld3D *world)
{
	g_autoptr(GChecksum) sum = g_checksum_new (G_CHECKSUM_SHA256);
	g_autoptr(GPtrArray) bodies = lrg_world3d_get_components_of_type (world, LRG_TYPE_RIGID_BODY_COMPONENT);
	LrgAirComponent     *air = lrg_air_component_find (world);
	const gfloat         from[3] = { 1.6f, 1.45f, 1.6f }, at[3] = { 1.62f, 1.42f, -2.6f };
	const gfloat         middle[3] = { 0.0f, 1.0f, 0.0f };
	LrgAirSample         sample;
	guint                i, k;

	lrg_air_component_set_offline (air, TRUE);
	(void) lrg_air_component_prepare (air);
	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (sum_sound), sum);
	for (i = 0; i < 120; i++)
	{
		if (i == 40)
			shoot (world, from, at);
		lrg_world3d_step (world, STEP);
		for (k = 0; k < bodies->len; k++)
		{
			gfloat m[16];

			lrg_entity3d_get_world_matrix (lrg_component_get_entity (g_ptr_array_index (bodies, k)), m);
			g_checksum_update (sum, (const guchar *) m, sizeof m);
		}
	}
	memset (&sample, 0, sizeof sample);
	if (lrg_air_component_get_flow_component (air) != NULL && lrg_air_flow_component_get_flow (lrg_air_component_get_flow_component (air)) != NULL
	    && lrg_air_flow_sample (lrg_air_flow_component_get_flow (lrg_air_component_get_flow_component (air)), middle, &sample))
	{
		g_checksum_update (sum, (const guchar *) &sample.temperature, sizeof sample.temperature);
		g_checksum_update (sum, (const guchar *) sample.content, sizeof sample.content);
	}
	g_signal_handlers_disconnect_by_func (lrg_air_sound_bus_get (world), sum_sound, sum);
	return g_strdup (g_checksum_get_string (sum));
}

static void
test_off (void)
{
	g_autoptr(LrgWorld3D) bare = open_house (NULL, "weight3d");
	g_autoptr(LrgWorld3D) said = open_house (NULL, NULL);
	g_autoptr(LrgWorld3D) off = open_house ("materials: {all: off}", NULL);
	g_autofree gchar     *a = sum_of (bare);
	g_autofree gchar     *b = sum_of (said);
	g_autofree gchar     *c = sum_of (off);

	g_test_message ("%s", a);
	g_assert_cmpstr (a, ==, b);
	g_assert_cmpstr (a, ==, c);
	/* other processors and C libraries have other last digits */
#if defined (__x86_64__) && defined (__GLIBC__)
	g_assert_cmpstr (a, ==, before);
#endif
	{
		g_autoptr(LrgWorld3D) on = open_house ("", NULL);
		g_autofree gchar     *d = sum_of (on);

		g_assert_cmpstr (a, !=, d);
	}
}

/* half a second of falls and a shot, without the slow air: where all is, and what is heard */
typedef struct
{
	gchar *poses;
	gchar *sounds;
} Sums;

static Sums
sums_of (const gchar *parts)
{
	g_autoptr(LrgWorld3D) world = open_house (parts, "air3d");
	g_autoptr(GChecksum)  poses = g_checksum_new (G_CHECKSUM_SHA256);
	GChecksum            *sounds = g_checksum_new (G_CHECKSUM_SHA256);
	g_autoptr(GPtrArray)  bodies = lrg_world3d_get_components_of_type (world, LRG_TYPE_RIGID_BODY_COMPONENT);
	const gfloat          from[3] = { 1.6f, 1.45f, 1.6f }, at[3] = { 1.62f, 1.42f, -2.6f };
	Sums                  out;
	guint                 i, k;

	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (sum_sound), sounds);
	for (i = 0; i < 50; i++)
	{
		if (i == 10)
			shoot (world, from, at);
		lrg_world3d_step (world, STEP);
		for (k = 0; k < bodies->len; k++)
		{
			gfloat m[16];
			guint  j;

			lrg_entity3d_get_world_matrix (lrg_component_get_entity (g_ptr_array_index (bodies, k)), m);
			for (j = 0; j < 16; j++)
				g_assert_true (isfinite (m[j]) && fabsf (m[j]) < 100.0f);
			g_checksum_update (poses, (const guchar *) m, sizeof m);
		}
	}
	g_signal_handlers_disconnect_by_func (lrg_air_sound_bus_get (world), sum_sound, sounds);
	out.poses = g_strdup (g_checksum_get_string (poses));
	out.sounds = g_strdup (g_checksum_get_string (sounds));
	g_checksum_free (sounds);
	return out;
}

/* each part alone does its own thing and no other, and any two go together: those that do
 * not move things leave them where they were, beside any other */
static void
test_parts (void)
{
	static const struct { const gchar *name; gboolean moves; gboolean sounds; } parts[] = {
		{ "weight", TRUE, TRUE }, { "friction", TRUE, TRUE }, { "breaking", TRUE, TRUE }, { "impacts", FALSE, TRUE }, { "sound", FALSE, FALSE },
		{ "soaking", FALSE, FALSE }, { "decay", FALSE, FALSE }, { "heat", FALSE, FALSE }, { "sinking", FALSE, FALSE }, { "fillings", FALSE, FALSE },
		{ "pushing", FALSE, FALSE }, { "drops", FALSE, FALSE }, { "joints", FALSE, FALSE }, { "change", FALSE, FALSE }, { "loose", FALSE, FALSE }
	};
	const guint n = G_N_ELEMENTS (parts);
	Sums        alone[G_N_ELEMENTS (parts)];
	Sums        off = sums_of (NULL);
	guint       i, k;

	for (i = 0; i < n; i++)
	{
		g_autofree gchar *line = g_strdup_printf ("materials: {%s: on}", parts[i].name);

		alone[i] = sums_of (line);
		g_test_message ("%s alone: things %s, sounds %s", parts[i].name, g_str_equal (alone[i].poses, off.poses) ? "as ever" : "elsewhere", g_str_equal (alone[i].sounds, off.sounds) ? "as ever" : "others");
		if (!parts[i].moves)
			g_assert_cmpstr (alone[i].poses, ==, off.poses);
		if (!parts[i].sounds)
			g_assert_cmpstr (alone[i].sounds, ==, off.sounds);
	}
	g_assert_cmpstr (alone[0].poses, !=, off.poses);
	g_assert_cmpstr (alone[1].poses, !=, off.poses);
	g_assert_cmpstr (alone[3].sounds, !=, off.sounds);
	/* those that did something, or that the engine asks here, two by two */
	for (i = 0; i < 8; i++)
		for (k = i + 1; k < 8; k++)
		{
			g_autofree gchar *line = g_strdup_printf ("materials: {%s: on, %s: on}", parts[i].name, parts[k].name);
			Sums              both = sums_of (line);

			if ((!parts[k].moves && g_strcmp0 (both.poses, alone[i].poses) != 0) || (!parts[k].sounds && g_strcmp0 (both.sounds, alone[i].sounds) != 0))
				g_test_message ("%s and %s: not as %s alone", parts[i].name, parts[k].name, parts[i].name);
			if (!parts[k].moves)
				g_assert_cmpstr (both.poses, ==, alone[i].poses);
			if (!parts[k].sounds)
				g_assert_cmpstr (both.sounds, ==, alone[i].sounds);
			g_free (both.poses);
			g_free (both.sounds);
		}
	for (i = 0; i < n; i++)
	{
		g_free (alone[i].poses);
		g_free (alone[i].sounds);
	}
	g_free (off.poses);
	g_free (off.sounds);
}

/* ==========================================================================
 * On
 * ========================================================================== */

typedef struct
{
	LrgFailureMark last;
	guint          n;
	gdouble        came;
} Struck;

static void
on_struck (LrgFailureComponent  *panel,
           const LrgFailureMark *mark,
           const gfloat         *point,
           const gfloat         *way,
           Struck               *struck)
{
	(void) panel;
	(void) point;
	(void) way;
	if (struck->n++ == 0)
		struck->came = mark->energy_in;
	struck->last = *mark;
}

static void
test_shot (void)
{
	static const struct
	{
		const gchar *thing;
		gfloat       from[3];
		gfloat       at[3];
		gboolean     through;
	} shots[] = {
		{ "Door", { 1.6f, 1.45f, 1.6f }, { 1.62f, 1.42f, -2.6f }, TRUE },
		{ "North wall", { 0.8f, 1.5f, 1.6f }, { -0.3f, 2.12f, -2.5f }, FALSE },
		{ "Window", { -1.5f, 1.4f, 0.6f }, { 3.22f, 1.55f, -0.1f }, TRUE },
		{ "Locker", { -0.6f, 1.4f, 1.6f }, { -0.92f, 1.32f, -1.975f }, TRUE },
		{ "Sheet", { 2.3f, 1.4f, 1.6f }, { 2.33f, 1.42f, -1.2f }, TRUE }
	};
	g_autoptr(LrgWorld3D) world = open_house ("", NULL);
	guint                 i;

	run (world, 0.2);
	for (i = 0; i < G_N_ELEMENTS (shots); i++)
	{
		/* nobody put a panel there: it has one because it says what it is made of */
		LrgComponent *panel = lrg_entity3d_get_component (thing_of (world, shots[i].thing), LRG_TYPE_FAILURE_COMPONENT);
		Struck        struck;

		memset (&struck, 0, sizeof struck);
		g_assert_nonnull (panel);
		g_signal_connect (panel, "struck", G_CALLBACK (on_struck), &struck);
		shoot (world, shots[i].from, shots[i].at);
		run (world, 0.2);
		g_assert_cmpuint (struck.n, >, 0);
		g_test_message ("%s: %.0f J came, %.0f J went on%s", shots[i].thing, struck.came, struck.last.energy_out, struck.last.through ? "" : ", it stopped");
		g_assert_true (struck.last.through == shots[i].through);
		g_signal_handlers_disconnect_by_func (panel, on_struck, &struck);
	}
}

static void
test_fall (void)
{
	g_autoptr(LrgWorld3D) world = open_house ("", NULL);
	LrgSubstanceLibrary  *library = lrg_substance_library_get_default ();
	const guint           density = lrg_substance_property_find ("density");
	static const struct
	{
		const gchar *thing;
		const gchar *of;
		gdouble      volume;             /* m3 of solid */
	} things[] = {
		{ "Falling crate", "pine", 0.35 * 0.35 * 0.35 - 0.326 * 0.326 * 0.326 }, { "Falling tin", "mild-steel", 0.027 - 0.2984 * 0.2984 * 0.2984 }, { "Falling brick", "brick", 0.24 * 0.071 * 0.115 },
		{ "Falling marble", "window-glass", 4.0 / 3.0 * G_PI * 6.4e-5 }, { "Falling ball", "rubber", 4.0 / 3.0 * G_PI * 1.25e-4 }
	};
	gdouble               top[2] = { 0.0, 0.0 };
	guint                 i, k;

	run (world, 0.1);
	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		LrgRigidBodyComponent *body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (thing_of (world, things[i].thing), LRG_TYPE_RIGID_BODY_COMPONENT));
		const gdouble          kg = lrg_dynamics_world_get_mass (lrg_world3d_get_physics (world), lrg_rigid_body_component_get_body_id (body));
		const gdouble          want = things[i].volume * lrg_substance_get (lrg_substance_library_get (library, things[i].of, NULL), density);

		g_test_message ("%s: %.3f kg", things[i].thing, kg);
		near (kg, want, 1e-3 * want);
	}
	/* rubber comes back higher than a brick */
	run (world, 0.45);
	for (i = 0; i < 40; i++)
	{
		run (world, STEP);
		for (k = 0; k < 2; k++)
		{
			gfloat at[3];

			lrg_entity3d_get_world_position (thing_of (world, k == 0 ? "Falling ball" : "Falling brick"), at);
			top[k] = MAX (top[k], at[1]);
		}
	}
	g_assert_cmpfloat (top[0], >, top[1] + 0.2);
}

/* the hottest there is in the upper half of a crate at @at */
typedef struct
{
	gfloat  at[3];
	gdouble hottest;
} Upper;

static void
look_up (const gdouble *position,
         gdouble        temperature,
         gdouble        fuel,
         gboolean       burning,
         gpointer       user_data)
{
	Upper *upper = user_data;

	(void) fuel;
	(void) burning;
	if (position[1] > 0.25 && position[1] < 0.5 && fabs (position[0] - upper->at[0]) < 0.25 && fabs (position[2] - upper->at[2]) < 0.25)
		upper->hottest = MAX (upper->hottest, temperature);
}

static void
test_splash_and_fire (void)
{
	g_autoptr(LrgWorld3D)    world = open_house ("", NULL);
	g_autoptr(LrgFireSystem) fire = NULL;
	static const gchar *const names[3] = { "Dry crate", "Wet crate", "Bricks" };
	guint                     burnt[3] = { 0, 0, 0 };
	LrgComponent             *crate;
	guint                     i, k;

	run (world, 0.2);
	/* 1.6 litres over nine kilograms of pine */
	crate = lrg_entity3d_get_component (thing_of (world, "Wet crate"), LRG_TYPE_CONDITION_COMPONENT);
	g_assert_nonnull (crate);
	g_assert_cmpfloat (lrg_condition_component_happen (LRG_CONDITION_COMPONENT (crate), LRG_CONDITION_WATER, NULL, 0.0, 1.8), >, 1.0);
	run (world, 0.1);
	{
		gdouble wetness;

		g_object_get (lrg_entity3d_get_component (thing_of (world, "Wet crate"), LRG_TYPE_WEIGHT_COMPONENT), "wetness", &wetness, NULL);
		g_test_message ("%.2f kg of water by kg of wood", wetness);
		g_assert_cmpfloat (wetness, >, 0.1);
	}
	/* minutes in seconds */
	lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (world)), "heat", 30.0);
	fire = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	g_object_set (fire, "cell-size", 0.25, NULL);
	for (i = 0; i < 300; i++)
	{
		for (k = 0; i < 100 && k < 3; k++)
		{
			gfloat  at[3];
			gdouble foot[3];

			lrg_entity3d_get_world_position (thing_of (world, names[k]), at);
			foot[0] = at[0];
			foot[1] = 0.12;
			foot[2] = at[2] + 0.2;
			lrg_fire_system_ignite (fire, foot, 0.12, 950.0);
		}
		lrg_fire_system_step (fire, 1.0 / 60.0);
		run (world, STEP);
		for (k = 0; k < 3; k++)
		{
			Upper upper;

			upper.hottest = 0.0;
			lrg_entity3d_get_world_position (thing_of (world, names[k]), upper.at);
			lrg_fire_system_foreach_cell (fire, look_up, &upper);
			if (upper.hottest > 800.0)
				burnt[k]++;
		}
	}
	g_test_message ("steps above 800 K: %u dry, %u wet, %u brick", burnt[0], burnt[1], burnt[2]);
	g_assert_cmpuint (burnt[0], >, 60);
	g_assert_cmpuint (burnt[1], <, burnt[0] / 2u);
	g_assert_cmpuint (burnt[2], ==, 0);
}

static void
test_shout (void)
{
	g_autoptr(LrgWorld3D)     world = open_house ("", NULL);
	const gfloat              lo[3] = { -4.5f, -0.5f, -7.0f }, size[3] = { 9.0f, 4.0f, 11.0f };
	static const gfloat       from[2][3] = { { -0.4f, 1.6f, -3.6f }, { 1.65f, 1.6f, -3.6f } }, to[2][3] = { { -0.4f, 1.55f, -1.15f }, { 1.65f, 1.55f, -1.15f } };
	static const gchar *const walls[2] = { "North wall", "Door" };
	guint                     round, i, b;

	run (world, 0.1);
	for (round = 0; round < 2; round++)
	{
		g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (lo, size, 0.125f);
		g_autoptr(LrgAirSnapshot) snap = NULL;

		lrg_air_grid_sync_world (grid, world);
		(void) lrg_air_grid_update (grid);
		snap = lrg_air_grid_ref_snapshot (grid);
		for (i = 0; i < 2; i++)
		{
			g_autoptr(LrgMadeOf) made = lrg_made_of_find (thing_of (world, walls[i]));
			gfloat               loss[LRG_AIR_N_BANDS];

			g_assert_cmpuint (lrg_air_snapshot_get_wall_loss (snap, from[i], to[i], loss), ==, 1);
			for (b = 0; b < LRG_AIR_N_BANDS; b++)
				near (loss[b], lrg_made_of_get_sound_loss (made, lrg_air_band_frequency (b)), 0.1);
			g_test_message ("%s, %s: %.0f dB at 500 Hz", walls[i], lrg_made_of_get_text (made), loss[3]);
		}
		/* one word is another one while the level runs */
		g_object_set (lrg_entity3d_get_component (thing_of (world, "Door"), LRG_TYPE_WEIGHT_COMPONENT), "made-of", "concrete", NULL);
	}
}

/* levels that come and go, and parts that are switched while things burn and fall */
static void
test_come_and_go (void)
{
	guint i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgWorld3D)    world = open_house (i == 1 ? NULL : "", NULL);
		g_autoptr(LrgFireSystem) fire = lrg_fire_system_new (lrg_world3d_get_destruction (world));
		const gdouble            at[3] = { -0.55, 0.12, 0.4 };
		guint                    k;

		for (k = 0; k < 40; k++)
		{
			lrg_fire_system_ignite (fire, at, 0.2, 950.0);
			lrg_fire_system_step (fire, 1.0 / 60.0);
			run (world, STEP);
			if (k % 10 == 5)
				lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), LRG_SUBSTANCE_PARTS_ALL, k % 20 == 5 ? LRG_SUBSTANCE_SWITCH_OFF : LRG_SUBSTANCE_SWITCH_ON);
			if (k == 25)
				(void) lrg_world3d_remove_entity (world, thing_of (world, "Dry crate"));
		}
		if (i == 2)
		{
			/* the fire outlives the level */
			g_clear_object (&world);
			lrg_fire_system_step (fire, 1.0 / 60.0);
		}
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/house/off", test_off);
	g_test_add_func ("/house/parts", test_parts);
	g_test_add_func ("/house/shot", test_shot);
	g_test_add_func ("/house/fall", test_fall);
	g_test_add_func ("/house/splash-and-fire", test_splash_and_fire);
	g_test_add_func ("/house/shout", test_shout);
	g_test_add_func ("/house/come-and-go", test_come_and_go);
	return g_test_run ();
}
