/* test-air-gun.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A gun in a level: shots, casings, hits and what breaks, with the sounds of
 * all of it.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

static const gchar *level_text =
	"type: level\n"
	"name: range\n"
	"default_view: 3d\n"
	"nodes:\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -0.1, -4]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 12, size_y: 0.2, size_z: 16}}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [6, 0.1, 8]}]}\n"
	"    components:\n"
	"      - {type: air-surface3d, props: {material: tile}}\n"
	"  - name: Wall\n"
	"    transform: {location: [0, 1.5, -10.1]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 6, size_y: 3, size_z: 0.2}}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [3, 1.5, 0.1]}]}\n"
	"    components:\n"
	"      - {type: air-surface3d, props: {material: brick}}\n"
	"  - name: Gun\n"
	"    transform: {location: [0, 1.5, 0]}\n"
	"    components:\n"
	"      - {type: air-gun3d, props: {profile: rifle-556, max-casings: 8}}\n";

typedef struct
{
	guint   kinds[LRG_AIR_PULSE_BLAST + 1];
	gdouble muzzles[64];
	gdouble contact_peak;
	gdouble last_contact;
	guint   hits;
	guint   hit_material;
	gfloat  hit_at[3];
	guint   smokes;
	guint   shots;
} Heard;

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *sound,
          Heard          *heard)
{
	LrgAirPulseKind kind = lrg_air_pulse_get_kind (sound);
	guint           n;
	const gfloat   *p = lrg_air_pulse_get_samples (sound, &n);
	guint           i;

	if (kind == LRG_AIR_PULSE_MUZZLE)
	{
		gfloat d[3];

		g_assert_true (lrg_air_pulse_get_direction (sound, d));
		g_assert_cmpfloat_with_epsilon (d[2], -1.0f, 1e-4f);
		heard->muzzles[heard->kinds[kind] % 64] = lrg_air_pulse_get_time (sound);
	}
	if (kind == LRG_AIR_PULSE_CONTACT)
	{
		heard->last_contact = lrg_air_pulse_get_time (sound);
		for (i = 0; i < n; i++)
			heard->contact_peak = MAX (heard->contact_peak, fabsf (p[i]));
	}
	heard->kinds[kind]++;
}

static void
on_hit (LrgAirGunComponent *gun,
        LrgImpact          *blow,
        gfloat             *point,
        gfloat             *normal,
        guint               body,
        gdouble             time,
        Heard              *heard)
{
	heard->hits++;
	heard->hit_material = blow->surface;
	memcpy (heard->hit_at, point, sizeof heard->hit_at);
}

static void
on_smoke (LrgAirGunComponent *gun,
          gfloat             *point,
          gfloat             *direction,
          gdouble             mass,
          gdouble             temperature,
          Heard              *heard)
{
	g_assert_cmpfloat (mass, >, 1e-5);
	g_assert_cmpfloat (mass, <, 0.02);
	heard->smokes++;
}

static void
keep_muzzle (GPtrArray   *sounds,
             LrgAirPulse *sound)
{
	if (lrg_air_pulse_get_kind (sound) == LRG_AIR_PULSE_MUZZLE)
		g_ptr_array_add (sounds, lrg_air_pulse_ref (sound));
}

static void
on_shot (LrgAirGunComponent *gun,
         guint               number,
         gdouble             time,
         Heard              *heard)
{
	heard->shots++;
}

static LrgWorld3D *
make_level (const gchar *text,
            LrgLevel   **out_level)
{
	g_autofree gchar *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename (dir, "range.rlevel", NULL);
	g_autoptr(GError) error = NULL;
	LrgWorld3D       *world = lrg_world3d_new ();

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	*out_level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	(void) g_remove (path);
	(void) g_rmdir (dir);
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
}

static void
test_level (void)
{
	g_autoptr(LrgLevel)   level = NULL;
	g_autoptr(LrgWorld3D) world = make_level (level_text, &level);
	LrgAirGunComponent   *gun;
	LrgAirSoundBus       *bus = lrg_air_sound_bus_get (world);
	const gfloat          ear[3] = { 2.0f, 1.6f, -5.0f };
	Heard                 heard;
	guint                 entities;
	guint                 i;

	memset (&heard, 0, sizeof heard);
	gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Gun"), LRG_TYPE_AIR_GUN_COMPONENT));
	g_assert_nonnull (gun);
	/* the gun has made them: one for the level */
	g_assert_true (lrg_contact_sounds_get (world) == lrg_contact_sounds_get (world));
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (gun), ==, 30);
	g_signal_connect (bus, "sound", G_CALLBACK (on_sound), &heard);
	g_signal_connect (gun, "hit", G_CALLBACK (on_hit), &heard);
	g_signal_connect (gun, "smoke", G_CALLBACK (on_smoke), &heard);
	g_signal_connect (gun, "shot", G_CALLBACK (on_shot), &heard);
	lrg_air_sound_bus_set_listener (bus, ear);
	run (world, 0.1);
	entities = lrg_world3d_get_entity_count (world);

	/* a burst of five is five blasts 80 ms apart to the sample, at 60 Hz */
	g_assert_true (lrg_air_gun_component_fire (gun, 5, 0.0));
	run (world, 2.5);
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_MUZZLE], ==, 5);
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_CRACK], ==, 5);
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_ACTION], ==, 5);
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_HIT], ==, 5);
	g_assert_cmpuint (heard.shots, ==, 5);
	g_assert_cmpuint (heard.smokes, ==, 5);
	for (i = 1; i < 5; i++)
		g_assert_cmpfloat_with_epsilon (heard.muzzles[i] - heard.muzzles[i - 1], 60.0 / 750.0, 1e-6);
	g_assert_cmpuint (heard.hit_material, ==, LRG_IMPACT_MATERIAL_BRICK);
	g_assert_cmpfloat_with_epsilon (heard.hit_at[2], -10.0f, 0.01f);

	/* five casings lie on the tiles, each has bounced */
	g_assert_cmpuint (lrg_world3d_get_entity_count (world), >=, entities + 5);
	g_test_message ("%u contacts, the loudest %.1f dB peak at 1 m, the last %.2f s after the first shot",
	                heard.kinds[LRG_AIR_PULSE_CONTACT], 20.0 * log10 (heard.contact_peak / 20e-6), heard.last_contact - heard.muzzles[0]);
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_CONTACT], >=, 10);
	g_assert_cmpfloat (20.0 * log10 (heard.contact_peak / 20e-6), >, 80.0);
	g_assert_cmpfloat (20.0 * log10 (heard.contact_peak / 20e-6), <, 115.0);
	{
		LrgEntity3D *casing = lrg_world3d_find_by_name (world, "Casing");
		gfloat       at[3];

		g_assert_nonnull (casing);
		lrg_entity3d_get_world_position (casing, at);
		{
			g_autoptr(GPtrArray) bodies = lrg_world3d_find_with_component (world, LRG_TYPE_RIGID_BODY_COMPONENT);

			/* none has sunk into the floor or fallen through it */
			for (i = 0; i < bodies->len; i++)
			{
				lrg_entity3d_get_world_position (g_ptr_array_index (bodies, i), at);
				if (!g_str_equal (lrg_entity3d_get_name (g_ptr_array_index (bodies, i)), "Casing"))
					continue;
				g_test_message ("a casing at %.2f %.4f %.2f", at[0], at[1], at[2]);
				g_assert_cmpfloat (at[1], >, 0.003f);
				g_assert_cmpfloat (at[1], <, 0.03f);
			}
		}
		lrg_entity3d_get_world_position (casing, at);
		g_assert_cmpfloat (at[1], >, 0.0f);
		g_assert_cmpfloat (at[1], <, 0.03f);
		g_assert_cmpfloat (at[0], >, 0.3f);
	}

	/* the trigger held: until the magazine is empty, casings limited */
	g_assert_true (lrg_air_gun_component_fire (gun, 0, 0.0));
	run (world, 3.0);
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (gun), ==, 0);
	g_assert_cmpuint (heard.shots, ==, 30);
	g_assert_cmpuint (lrg_world3d_get_entity_count (world), <=, entities + 9);
	g_assert_false (lrg_air_gun_component_fire (gun, 1, 0.0));
	lrg_air_gun_component_reload (gun);
	g_assert_true (lrg_air_gun_component_fire (gun, 0, 0.0));
	run (world, 0.2);
	lrg_air_gun_component_release (gun);
	run (world, 0.5);
	g_assert_cmpuint (heard.shots, <, 35);
}

static void
test_glance (void)
{
	/* aimed flat at the floor, a bullet flies on and hits the wall */
	g_autoptr(LrgLevel)   level = NULL;
	g_autoptr(LrgWorld3D) world = make_level (level_text, &level);
	LrgEntity3D          *entity = lrg_world3d_find_by_name (world, "Gun");
	LrgAirGunComponent   *gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_AIR_GUN_COMPONENT));
	const gfloat          down[3] = { -0.2f, 0.0f, 0.0f };
	Heard                 heard;

	memset (&heard, 0, sizeof heard);
	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_sound), &heard);
	g_signal_connect (gun, "hit", G_CALLBACK (on_hit), &heard);
	lrg_entity3d_set_rotation_euler (entity, down);
	run (world, 0.1);
	{
		/* the direction is not straight ahead now */
		g_signal_handlers_disconnect_by_func (lrg_air_sound_bus_get (world), on_sound, &heard);
	}
	g_assert_true (lrg_air_gun_component_fire (gun, 1, 0.0));
	run (world, 0.2);
	g_assert_cmpuint (heard.hits, ==, 2);
	g_assert_cmpuint (heard.hit_material, ==, LRG_IMPACT_MATERIAL_BRICK);
}

static void
test_contacts (void)
{
	/* any game: a wooden crate and a glass pane fall on concrete */
	g_autoptr(LrgDynamicsWorld) physics = lrg_dynamics_world_new ();
	g_autoptr(LrgAirSoundBus)   bus = lrg_air_sound_bus_new ();
	g_autoptr(LrgContactSounds) contacts = lrg_contact_sounds_new (physics, bus);
	g_autoptr(LrgPhysicsShape)  ground = lrg_physics_shape_new_box (5.0f, 0.5f, 5.0f);
	g_autoptr(LrgPhysicsShape)  crate = lrg_physics_shape_new_box (0.2f, 0.2f, 0.2f);
	const gfloat                gravity[3] = { 0.0f, -9.81f, 0.0f };
	const gfloat                below[3] = { 0.0f, -0.5f, 0.0f };
	const gfloat                above[3] = { 0.0f, 1.2f, 0.0f };
	LrgImpact                   as;
	Heard                       heard;
	guint                       floor_id;
	guint                       crate_id;
	guint                       i;
	gdouble                     first = 0.0;

	memset (&heard, 0, sizeof heard);
	g_signal_connect (bus, "sound", G_CALLBACK (on_sound), &heard);
	g_assert_true (lrg_dynamics_world_set_gravity (physics, gravity, NULL));
	g_assert_true (lrg_dynamics_world_add_body (physics, ground, LRG_DYNAMICS_BODY_STATIC, 0.0f, below, NULL, &floor_id, NULL));
	g_assert_true (lrg_dynamics_world_add_body (physics, crate, LRG_DYNAMICS_BODY_DYNAMIC, 5.0f, above, NULL, &crate_id, NULL));
	lrg_impact_init (&as, LRG_IMPACT_BODY_BLOCK, LRG_IMPACT_MATERIAL_WOOD, LRG_IMPACT_MATERIAL_CONCRETE);
	as.size = 0.4;
	lrg_contact_sounds_set_body (contacts, crate_id, &as);
	for (i = 0; i < 120; i++)
	{
		lrg_contact_sounds_set_time (contacts, i / 60.0);
		g_assert_true (lrg_dynamics_world_step (physics, 1.0f / 60.0f, NULL, NULL));
		if (lrg_contact_sounds_flush (contacts) > 0 && first == 0.0)
			first = heard.last_contact;
	}
	/* 1 m of fall: 0.4515 s, to a step */
	g_test_message ("a crate of 5 kg after %.4f s: %.1f dB peak at 1 m", first, 20.0 * log10 (heard.contact_peak / 20e-6));
	g_assert_cmpfloat_with_epsilon (first, sqrt (2.0 / 9.81), 1.0 / 60.0 + 0.002);
	g_assert_cmpfloat (heard.contact_peak, >, 0.02);

	/* nothing at all when nothing is fast enough */
	lrg_contact_sounds_set_limits (contacts, 100.0, 4);
	i = heard.kinds[LRG_AIR_PULSE_CONTACT];
	{
		const gfloat up[3] = { 0.0f, 3.0f, 0.0f };

		g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, crate_id, up, NULL));
	}
	{
		guint k;

		for (k = 0; k < 90; k++)
		{
			g_assert_true (lrg_dynamics_world_step (physics, 1.0f / 60.0f, NULL, NULL));
			g_assert_cmpuint (lrg_contact_sounds_flush (contacts), ==, 0);
		}
	}
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_CONTACT], ==, i);
}

/* A pane of 1 m2 and a brick wall, @metres from 1 kg of TNT: what breaks. */
static void
blast_at (gdouble   metres,
          gboolean *out_pane,
          gboolean *out_wall)
{
	g_autofree gchar *text = g_strdup_printf (
		"type: level\n"
		"name: blast\n"
		"default_view: 3d\n"
		"nodes:\n"
		"  - name: Ground\n"
		"    transform: {location: [0, -0.5, 0]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 400, size_y: 1, size_z: 400}}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [200, 0.5, 200]}]}\n"
		"  - name: Pane\n"
		"    transform: {location: [0, 0.5, %.2f]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 1, size_z: 0.004}}\n"
		"    destructible: {material: glass, pattern: radial, chunks: 16}\n"
		"  - name: Bricks\n"
		"    transform: {location: [%.2f, 0.5, 0]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.1, size_y: 1, size_z: 1}}\n"
		"    destructible: {material: brick, pattern: brick, chunks: 16}\n", metres, metres);
	g_autoptr(LrgLevel)      level = NULL;
	g_autoptr(LrgWorld3D)    world = make_level (text, &level);
	g_autoptr(LrgBlastField) field = lrg_blast_field_new (NULL);
	const gfloat             at[3] = { 0.0f, 0.1f, 0.0f };
	LrgDestructionWorld     *things;
	guint                    i;

	run (world, 0.1);
	things = lrg_world3d_get_destruction (world);
	g_assert_cmpuint (lrg_destruction_world_get_count (things), ==, 2);
	lrg_blast_field_add_charge (field, at, 1.0, LRG_BLAST_BURST_GROUND, 0.0);
	(void) lrg_blast_field_damage (field, things, 1.0, 3);
	run (world, 0.5);
	*out_pane = *out_wall = FALSE;
	for (i = 0; i < lrg_destruction_world_get_count (things); i++)
	{
		LrgDestructible *thing = lrg_destruction_world_get_nth (things, i);
		gboolean         broken = lrg_destructible_get_state (thing) >= LRG_DESTRUCTIBLE_STATE_BROKEN;

		if (g_str_equal (lrg_destruction_material_get_name (lrg_destructible_get_material (thing)), "glass"))
			*out_pane = broken;
		else
			*out_wall = broken;
	}
}

static void
test_glass (void)
{
	gboolean pane;
	gboolean wall;

	/* 1 kg at 20 m: 6.1 kPa, every pane of 1 m2 goes (DDESB: from 2.5 kPa
	 * on), a wall does not care; at 150 m: 0.3 kPa, hardly one in a thousand;
	 * at half a metre bricks go too */
	blast_at (20.0, &pane, &wall);
	g_assert_true (pane);
	g_assert_false (wall);
	blast_at (150.0, &pane, &wall);
	g_assert_false (pane);
	g_assert_false (wall);
	blast_at (0.6, &pane, &wall);
	g_assert_true (pane);
	g_assert_true (wall);
}

static void
test_holder (void)
{
	/* a gun inside the body of who holds it does not shoot him; a blank hits
	 * nothing; a weapon file is found beside the level */
	static const gchar *text =
		"type: level\n"
		"name: holder\n"
		"default_view: 3d\n"
		"nodes:\n"
		"  - name: Brick wall\n"
		"    transform: {location: [0, 1.5, -10.1]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 6, size_y: 3, size_z: 0.2}}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [3, 1.5, 0.1]}]}\n"
		"  - name: Guard\n"
		"    transform: {location: [0, 1, 0]}\n"
		"    physics: {body: kinematic, shapes: [{kind: box, half_extents: [0.4, 1, 0.4]}]}\n"
		"    components:\n"
		"      - {type: air-gun3d, props: {profile: pistol-9mm, profile-path: own-gun.yaml, damage: 0}}\n"
		"  - name: Other\n"
		"    transform: {location: [2, 1, 0]}\n"
		"    components:\n"
		"      - {type: air-gun3d, props: {profile-path: own-gun.yaml}}\n";
	g_autofree gchar     *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar     *path = g_build_filename (dir, "holder.rlevel", NULL);
	g_autofree gchar     *weapon = g_build_filename (dir, "own-gun.yaml", NULL);
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgLevel)   level = NULL;
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgAirGunComponent   *gun;
	LrgAirGunComponent   *other;
	Heard                 heard;

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	g_assert_true (g_file_set_contents (weapon, "type: shot-profile\npreset: rifle-308\nmagazine: 7\n", -1, NULL));
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	run (world, 0.1);
	(void) g_remove (path);
	(void) g_remove (weapon);
	(void) g_rmdir (dir);
	gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Guard"), LRG_TYPE_AIR_GUN_COMPONENT));
	other = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Other"), LRG_TYPE_AIR_GUN_COMPONENT));
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (gun), ==, 7);
	g_assert_cmpfloat (lrg_shot_profile_get (lrg_air_gun_component_get_shot_profile (gun), "blast"), ==, 4500.0);

	memset (&heard, 0, sizeof heard);
	g_signal_connect (gun, "hit", G_CALLBACK (on_hit), &heard);
	g_assert_true (lrg_air_gun_component_fire (gun, 1, 0.0));
	run (world, 0.1);
	g_assert_cmpuint (heard.hits, ==, 1);
	g_assert_cmpuint (heard.hit_material, ==, LRG_IMPACT_MATERIAL_BRICK);
	g_assert_cmpfloat_with_epsilon (heard.hit_at[2], -10.0f, 0.01f);

	lrg_shot_profile_set (lrg_air_gun_component_get_shot_profile (gun), "bullet-speed", 0.0);
	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_sound), &heard);
	g_assert_true (lrg_air_gun_component_fire (gun, 1, 0.0));
	run (world, 0.1);
	g_assert_cmpuint (heard.hits, ==, 1);
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_MUZZLE], ==, 1);
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_CRACK], ==, 0);
	g_assert_true (isfinite (heard.muzzles[0]));

	/* the preset takes over when the file is taken away */
	g_object_set (gun, "profile-path", NULL, NULL);
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (gun), ==, 17);

	/* two guns that fire at once are two guns, not one twice as loud */
	{
		GPtrArray *sounds = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_air_pulse_unref);
		gulong     id;

		g_object_set (gun, "profile", "rifle-308", NULL);
		id = g_signal_connect_swapped (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (keep_muzzle), sounds);
		g_assert_true (lrg_air_gun_component_fire (gun, 1, 0.0));
		g_assert_true (lrg_air_gun_component_fire (other, 1, 0.0));
		run (world, 0.1);
		g_signal_handler_disconnect (lrg_air_sound_bus_get (world), id);
		g_assert_cmpuint (sounds->len, ==, 2);
		{
			guint         n;
			guint         m;
			const gfloat *a = lrg_air_pulse_get_samples (g_ptr_array_index (sounds, 0), &n);
			const gfloat *b = lrg_air_pulse_get_samples (g_ptr_array_index (sounds, 1), &m);

			g_assert_true (n != m || memcmp (a, b, sizeof (gfloat) * n) != 0);
		}
		g_ptr_array_unref (sounds);
	}
}

/* A charge in a level: crates in the open and behind a wall, a pane. */
static void
test_charge (void)
{
	static const gchar *text =
		"type: level\n"
		"name: charge\n"
		"default_view: 3d\n"
		"nodes:\n"
		"  - name: Ground\n"
		"    transform: {location: [0, -0.5, 0]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 60, size_y: 1, size_z: 60}}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [30, 0.5, 30]}]}\n"
		"  - name: Concrete wall\n"
		"    transform: {location: [3, 1.5, 0]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.3, size_y: 3, size_z: 12}}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [0.15, 1.5, 6]}]}\n"
		"  - name: Open crate\n"
		"    transform: {location: [-6, 0.3, 0]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.6, size_y: 0.6, size_z: 0.6}}\n"
		"    physics: {body: dynamic, mass: 5, shapes: [{kind: box, half_extents: [0.3, 0.3, 0.3]}]}\n"
		"  - name: Hidden crate\n"
		"    transform: {location: [6, 0.3, 0]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.6, size_y: 0.6, size_z: 0.6}}\n"
		"    physics: {body: dynamic, mass: 5, shapes: [{kind: box, half_extents: [0.3, 0.3, 0.3]}]}\n"
		"  - name: Pane\n"
		"    transform: {location: [0, 1, -12]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 1, size_z: 0.004}}\n"
		"    destructible: {material: glass, pattern: radial, chunks: 16}\n"
		"  - name: Bomb\n"
		"    transform: {location: [0, 0.1, 0]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.2, size_y: 0.2, size_z: 0.2}}\n"
		"    components:\n"
		"      - {type: air-charge3d, props: {mass: 0.5, explosive: c4, fuse: 0.5}}\n";
	g_autoptr(LrgLevel)    level = NULL;
	g_autoptr(LrgWorld3D)  world = make_level (text, &level);
	LrgAirChargeComponent *charge;
	LrgEntity3D           *open = lrg_world3d_find_by_name (world, "Open crate");
	LrgEntity3D           *hidden = lrg_world3d_find_by_name (world, "Hidden crate");
	LrgDestructible       *pane;
	Heard                  heard;
	guint                  step;
	guint                  entities;
	gdouble                moved = 0.0;
	gdouble                broke = 0.0;
	gfloat                 a[3];
	gfloat                 b[3];
	gfloat                 from[3];
	LrgBlastWave           wave;

	memset (&heard, 0, sizeof heard);
	charge = LRG_AIR_CHARGE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Bomb"), LRG_TYPE_AIR_CHARGE_COMPONENT));
	g_assert_nonnull (charge);
	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_sound), &heard);
	run (world, 0.4);
	g_assert_null (lrg_air_charge_component_get_field (charge));
	entities = lrg_world3d_get_entity_count (world);
	lrg_entity3d_get_world_position (open, from);
	pane = lrg_destruction_world_get_nth (lrg_world3d_get_destruction (world), 0);
	for (step = 0; step < 90; step++)
	{
		gdouble time = lrg_world3d_get_fixed_time (world);

		lrg_world3d_step (world, 1.0f / 60.0f);
		lrg_entity3d_get_world_position (open, a);
		if (moved == 0.0 && fabsf (a[0] - from[0]) > 0.01f)
			moved = time;
		if (broke == 0.0 && lrg_destructible_get_state (pane) >= LRG_DESTRUCTIBLE_STATE_BROKEN)
			broke = time;
	}
	lrg_entity3d_get_world_position (hidden, b);
	g_test_message ("open crate moved at %.3f s to %.2f, hidden one to %.2f; pane broke at %.3f s", moved, a[0], b[0], broke);
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_BLAST], ==, 1);
	/* both go away from it, the one behind the wall much less */
	g_assert_cmpfloat (a[0], <, -6.3f);
	g_assert_cmpfloat (b[0], >=, 5.99f);
	g_assert_cmpfloat (b[0] - 6.0f, <, 0.5f * (-6.0f - a[0]));
	/* the pane goes when the wave is there, not with the flash */
	(void) lrg_blast_wave_init (&wave, 0.5 * 1.37, 12.0, LRG_BLAST_BURST_GROUND);
	g_assert_cmpfloat (broke, >=, 0.5 + wave.arrival - 1.0 / 60.0 - 1e-3);
	g_assert_cmpfloat (broke, <=, 0.5 + wave.arrival + 3.0 / 60.0);
	/* it is over: no light left, no second time */
	g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (world, "Bomb")));
	g_assert_null (lrg_world3d_find_by_name (world, "Explosion"));
	g_assert_cmpuint (lrg_world3d_get_entity_count (world), >=, entities);
	g_assert_false (lrg_air_charge_component_detonate (charge, 0.0));
	run (world, 1.0);
	g_assert_null (lrg_air_charge_component_get_field (charge));
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_BLAST], ==, 1);
}

/* the same from code, set off by hand in an open place */
static void
test_charge_code (void)
{
	g_autoptr(LrgWorld3D)            world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)           entity = lrg_entity3d_new_with_name ("Mine");
	g_autoptr(LrgAirChargeComponent) charge = lrg_air_charge_component_new (0.1, NULL);
	const gfloat                     ear[3] = { 30.0f, 0.0f, 0.0f };
	Heard                            heard;

	memset (&heard, 0, sizeof heard);
	lrg_air_charge_component_set_snapshot (charge, NULL);
	g_object_set (charge, "walls", 0.0, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (charge));
	lrg_world3d_add_entity (world, entity);
	lrg_air_sound_bus_set_listener (lrg_air_sound_bus_get (world), ear);
	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_sound), &heard);
	run (world, 0.2);
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_BLAST], ==, 0);
	g_assert_true (lrg_air_charge_component_detonate (charge, 0.1));
	run (world, 0.05);
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_BLAST], ==, 0);
	run (world, 0.1);
	g_assert_cmpuint (heard.kinds[LRG_AIR_PULSE_BLAST], ==, 1);
	g_assert_nonnull (lrg_air_charge_component_get_field (charge));
	/* taken out while the wave runs */
	(void) lrg_world3d_remove_entity (world, entity);
	run (world, 0.1);
	g_assert_null (lrg_world3d_find_by_name (world, "Explosion"));
}

static void
test_properties (void)
{
	g_autoptr(LrgAirGunComponent)      gun = lrg_air_gun_component_new ("shotgun-12");
	g_autoptr(LrgAirContactsComponent) contacts = lrg_air_contacts_component_new ();
	g_autoptr(LrgShotProfile)          own = lrg_shot_profile_new_preset ("rifle-308");
	g_autoptr(LrgAirSoundBus)          bus = lrg_air_sound_bus_new ();
	g_autoptr(LrgAirFreeField)         field = lrg_air_free_field_new ();
	gfloat                             ear[3] = { 1.0f, 2.0f, 3.0f };

	g_assert_true (LRG_IS_COMPONENT (contacts));
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (gun), ==, 6);
	lrg_air_gun_component_set_shot_profile (gun, own);
	g_assert_true (lrg_air_gun_component_get_shot_profile (gun) == own);
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (gun), ==, 20);
	g_assert_false (lrg_air_sound_bus_get_listener (bus, ear));
	ear[0] = 5.0f;
	lrg_air_sound_bus_set_listener (bus, ear);
	lrg_air_sound_bus_set_field (bus, field);
	g_assert_true (lrg_air_sound_bus_get_listener (bus, ear));
	g_assert_cmpfloat (ear[0], ==, 5.0f);
	{
		const gfloat           click[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
		const gfloat           at[3] = { 5.0f, 2.0f, 13.0f };
		g_autoptr(LrgAirPulse) sound = lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, click, 4, at, 0.0);
		gfloat                 out[4800] = { 0.0f };
		gfloat                 peak = 0.0f;
		guint                  i;

		ear[1] = 2.0f;
		ear[2] = 3.0f;
		lrg_air_sound_bus_set_listener (bus, ear);
		lrg_air_sound_bus_emit (bus, sound);
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (field), out, 4800, 1, 48000);
		for (i = 0; i < 4800; i++)
			peak = MAX (peak, fabsf (out[i]));
		g_assert_cmpfloat (peak, >, 0.04f);
		g_assert_cmpfloat (peak, <, 0.11f);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air/gun/properties", test_properties);
	g_test_add_func ("/air/gun/contacts", test_contacts);
	g_test_add_func ("/air/gun/level", test_level);
	g_test_add_func ("/air/gun/glance", test_glance);
	g_test_add_func ("/air/gun/glass", test_glass);
	g_test_add_func ("/air/gun/holder", test_holder);
	g_test_add_func ("/air/charge/level", test_charge);
	g_test_add_func ("/air/charge/code", test_charge_code);
	return g_test_run ();
}
