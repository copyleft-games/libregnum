/* test-wound-more.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Wounds where nobody thought of them: any place, distance and size, behind doors and
 * behind each other, in rain and without weight, animals, saves in the middle, and who
 * sinks down.  All of the blood is there each time.
 */

#include "wound-street.h"

/* A level around a street: its nodes as YAML. */
static void
open_level (Street      *street,
            guint        n,
            const gchar *nodes,
            const gchar *root)
{
	g_autofree gchar    *path = g_build_filename (folder, "level.rlevel", NULL);
	g_autofree gchar    *text = g_strdup_printf ("type: level\nname: test\ndefault_view: 3d\nmaterials: {wounds: on, bleeding: on, breaking: on}\n%s"
	                                             "nodes:\n  - name: Nothing\n    guid: a1000000-0000-4000-8000-000000000001\n%s", root, nodes);
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	open_street (street, 0, FALSE);
	level = lrg_level_load_world3d (path, street->world, &error);
	g_assert_no_error (error);
	g_unlink (path);
	add_people (street, n);
	lrg_world3d_step (street->world, 1.0f / 60.0f);
}

static LrgLoad
nine (gdouble speed)
{
	LrgLoad load;

	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.008, 0.00901, speed, 100e6);
	load.length = 0.0155;
	return load;
}

static LrgLoad
rifle (gdouble speed)
{
	LrgLoad load;

	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_POINTED, 0.00402, 0.0057, speed, 100e6);
	load.length = 0.0232;
	return load;
}

/* Somebody of any size, turned and laid down anyhow, shot at from anywhere. */
static void
test_hundred (gconstpointer data)
{
	static const gdouble steps[] = { 0.001, 1.0 / 240.0, 1.0 / 60.0, 0.1, 0.5 };
	const guint first = GPOINTER_TO_UINT (data);
	GRand  *rand = g_rand_new_with_seed (1225 + first);
	guint   hits = 0;
	guint   out[5] = { 0 };
	guint   i;

	for (i = first; i < first + 25; i++)
	{
		const gdouble step = steps[i % G_N_ELEMENTS (steps)];
		const gfloat  size = (gfloat) g_rand_double_range (rand, 0.7, 1.25);
		const gfloat  scale[3] = { size, size, size };
		const gfloat  tilt = i % 3 == 0 ? 1.5f : i % 3 == 1 ? 0.7f : 0.0f;       /* lies, half sits, stands */
		const gfloat  turn = (gfloat) g_rand_double_range (rand, 0.0, 6.28);
		const gfloat  q[4] = { sinf (0.5f * tilt) * cosf (0.5f * turn), cosf (0.5f * tilt) * sinf (0.5f * turn), -sinf (0.5f * tilt) * sinf (0.5f * turn),
		                       cosf (0.5f * tilt) * cosf (0.5f * turn) };
		const gfloat  at[3] = { (gfloat) g_rand_double_range (rand, -30.0, 30.0), tilt > 1.0f ? 0.14f : 0.0f, (gfloat) g_rand_double_range (rand, -30.0, 30.0) };
		Street        street;
		LrgEntity3D  *entity;
		LrgLoad       load = i % 4 == 0 ? rifle (g_rand_double_range (rand, 200.0, 950.0)) : nine (g_rand_double_range (rand, 20.0, 400.0));
		const gdouble came = lrg_load_get_energy (&load);
		gfloat        aim[3];
		gfloat        from[3];
		gfloat        way[3];
		gdouble       far = g_rand_double_range (rand, 0.05, 40.0);
		gdouble       given = 0.0;
		gfloat        length = 0.0f;
		guint         n;
		guint         k;

		open_street (&street, 1, TRUE);
		entity = lrg_component_get_entity (LRG_COMPONENT (street.who[0]));
		lrg_entity3d_set_scale (entity, scale);
		lrg_entity3d_set_rotation (entity, q);
		lrg_entity3d_set_position (entity, at);
		lrg_world3d_step (street.world, 1.0f / 60.0f);
		{
			/* at some bone of theirs, and a little beside it; one in five from straight above */
			static const gchar *const bones[] = { "hips", "chest", "head", "neck", "upper_arm.L", "lower_arm.R", "upper_leg.R", "lower_leg.L", "foot.L", "hand.L" };
			LrgPersonComponent       *person = LRG_PERSON_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT));

			g_assert_true (lrg_person_component_get_bone_position (person, bones[g_rand_int_range (rand, 0, G_N_ELEMENTS (bones))], aim));
		}
		for (k = 0; k < 3; k++)
		{
			aim[k] += (gfloat) g_rand_double_range (rand, -0.015, 0.015);
			way[k] = i % 5 == 0 ? (k == 1 ? -1.0f : 0.0f) : (gfloat) g_rand_double_range (rand, -1.0, 1.0);
			length += way[k] * way[k];
		}
		length = sqrtf (length);
		for (k = 0; k < 3; k++)
		{
			way[k] /= length;
			from[k] = aim[k] - (gfloat) far * way[k];
		}
		n = lrg_wound_component_strike (street.who[0], from, way, &load);
		hits += n > 0;
		if (n == 0)
			g_test_message ("%u: missed, tilt %.1f, %.1f m away", i, tilt, far);
		for (k = 0; k < lrg_bleeding_get_n_wounds (lrg_wound_component_get_bleeding (street.who[0])); k++)
		{
			const LrgWoundTrack *track = lrg_bleeding_get_track (lrg_wound_component_get_bleeding (street.who[0]), k);

			given += track->energy_body + track->energy_worn;
			out[track->outcome]++;
			g_assert_true (isfinite (track->depth) && track->depth < 2.5);
			/* it is where the body is, not at the middle of the world */
			g_assert_cmpfloat (fabsf (track->entry[0] - at[0]) + fabsf (track->entry[2] - at[2]), <, 4.5f);
		}
		/* never more than it came with */
		g_assert_cmpfloat (given + lrg_load_get_energy (&load), <=, came * 1.0001 + 1e-6);
		let_go_on (&street, step < 0.01 ? 0.03 : 12.0 * step, step);
		check_ledger (&street);
		close_street (&street);
	}
	g_test_message ("%u of 25 hit: %u stopped, %u bruises, %u grazes, %u lodged, %u through", hits, out[0], out[1], out[2], out[3], out[4]);
	g_assert_cmpuint (hits, >=, 22);
	g_rand_free (rand);
}

#define GUN(x) \
	"  - name: Gun\n    guid: a1000000-0000-4000-8000-000000000002\n    transform: {location: [" x ", 1.3, -0.282], rotation: [0, 1.5707963, 0]}\n" \
	"    components:\n      - {type: air-gun3d, props: {profile: pistol-9mm, spread: 0, damage: 0, flash: false, max-casings: 0, range: 40}}\n"
#define SHEET(x, thick, made) \
	"  - name: Sheet\n    guid: a1000000-0000-4000-8000-000000000003\n    transform: {location: [" x ", 1.0, 0]}\n" \
	"    visual: {kind: primitive, primitive: cube, params: {size_x: " thick ", size_y: 2, size_z: 2}}\n" \
	"    physics: {body: static, shapes: [{kind: box, half_extents: [" thick ", 1, 1]}]}\n" \
	"    components:\n      - {type: failure-panel3d, props: {made-of: " made "}}\n"

static LrgWoundTrack
fire_through (const gchar *nodes,
              guint       *hits)
{
	Street              street;
	LrgWoundTrack       track;
	LrgBleeding        *blood;
	LrgAirGunComponent *gun;

	open_level (&street, 1, nodes, "");
	gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (street.world, "Gun"), LRG_TYPE_AIR_GUN_COMPONENT));
	(void) lrg_air_gun_component_fire (gun, 1, 0.0);
	let_go_on (&street, 0.3, 1.0 / 60.0);
	blood = lrg_wound_component_get_bleeding (street.who[0]);
	memset (&track, 0, sizeof track);
	*hits = street.hits;
	if (lrg_bleeding_get_n_wounds (blood) > 0)
		track = *lrg_bleeding_get_track (blood, 0);
	check_ledger (&street);
	close_street (&street);
	return track;
}

/* What a door has left of a bullet is what hits; a wall is a wall, also for somebody who
 * leans on its other side. */
static void
test_doors (void)
{
	guint               hits = 0;
	const LrgWoundTrack open = fire_through (GUN ("4"), &hits);
	LrgWoundTrack       door;

	g_assert_cmpuint (hits, ==, 1);
	g_assert_cmpint (open.outcome, ==, LRG_WOUND_OUTCOME_THROUGH);
	door = fire_through (GUN ("4") SHEET ("1.0", "0.015", "pine"), &hits);
	g_test_message ("%.0f m/s in the open, %.0f behind 30 mm of pine", open.speed_in, door.speed_in);
	g_assert_cmpuint (hits, ==, 1);
	g_assert_cmpfloat (door.speed_in, <, 0.98 * open.speed_in);
	g_assert_cmpfloat (door.speed_in, >, 0.3 * open.speed_in);
	/* 8 mm of window glass: it costs a bullet something, and does not stop it (no number was
	 * found to hold it against) */
	{
		const LrgWoundTrack window = fire_through (GUN ("4") SHEET ("1.0", "0.004", "window-glass"), &hits);

		g_test_message ("%.0f m/s behind 8 mm of window glass", window.speed_in);
		g_assert_cmpuint (hits, ==, 1);
		g_assert_cmpfloat (window.speed_in, <, 0.995 * open.speed_in);
		g_assert_cmpfloat (window.speed_in, >, 0.5 * open.speed_in);
	}
	(void) fire_through (GUN ("4") SHEET ("0.35", "0.1", "concrete"), &hits);
	g_assert_cmpuint (hits, ==, 0);
	(void) fire_through (GUN ("4") SHEET ("-1.0", "0.1", "concrete"), &hits);
	g_assert_cmpuint (hits, ==, 1);
}

/* Through one into the other, as fast as it came out of the first. */
static void
test_behind (void)
{
	Street              street;
	LrgAirGunComponent *gun;
	const gfloat        back[3] = { -1.2f, 0.0f, 0.0f };
	LrgWoundTrack       one;
	LrgWoundTrack       two;

	open_level (&street, 2, GUN ("4"), "");
	lrg_entity3d_set_position (lrg_component_get_entity (LRG_COMPONENT (street.who[1])), back);
	lrg_world3d_step (street.world, 1.0f / 60.0f);
	gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (street.world, "Gun"), LRG_TYPE_AIR_GUN_COMPONENT));
	(void) lrg_air_gun_component_fire (gun, 1, 0.0);
	let_go_on (&street, 0.2, 1.0 / 60.0);
	g_assert_cmpuint (lrg_bleeding_get_n_wounds (lrg_wound_component_get_bleeding (street.who[0])), ==, 1);
	g_assert_cmpuint (lrg_bleeding_get_n_wounds (lrg_wound_component_get_bleeding (street.who[1])), ==, 1);
	one = *lrg_bleeding_get_track (lrg_wound_component_get_bleeding (street.who[0]), 0);
	two = *lrg_bleeding_get_track (lrg_wound_component_get_bleeding (street.who[1]), 0);
	g_test_message ("%.0f m/s, %.0f behind the first, %.0f into the second", one.speed_in, one.speed_out, two.speed_in);
	g_assert_cmpfloat (two.speed_in, <=, one.speed_out + 1e-6);
	g_assert_cmpfloat (two.speed_in, >, 0.95 * one.speed_out);
	close_street (&street);
}

static void
test_plate (void)
{
	g_autoptr(LrgOutfit) odd = lrg_outfit_new ();
	g_autoptr(GError)    none = NULL;
	static const struct { const gchar *layers; gboolean rifle; gdouble speed; gboolean holds; } vests[] = {
		{ "aramid-cloth 9 mm", FALSE, 360.0, TRUE }, { "aramid-cloth 9 mm", TRUE, 900.0, FALSE },
		{ "armour-steel 8 mm, aramid-cloth 9 mm", TRUE, 900.0, TRUE }
	};
	g_autoptr(LrgAnatomy) body = lrg_anatomy_new ();
	const gfloat          from[3] = { 3.0f, 1.28f, 0.05f };
	const gfloat          way[3] = { -1.0f, 0.0f, 0.0f };
	guint                 i;

	/* one that nobody knows is said, and not worn as nothing */
	g_assert_cmpint (lrg_outfit_add (odd, "vest", "unobtainium 8 mm", "chest", NULL, &none), ==, -1);
	g_assert_error (none, LRG_ANATOMY_ERROR, LRG_ANATOMY_ERROR_PARSE);
	for (i = 0; i < G_N_ELEMENTS (vests); i++)
	{
		g_autoptr(LrgOutfit) outfit = lrg_outfit_new ();
		g_autoptr(GArray)    tracks = NULL;
		g_autoptr(GError)    error = NULL;
		g_autofree gchar    *text = NULL;
		const LrgLoad        load = vests[i].rifle ? rifle (vests[i].speed) : nine (vests[i].speed);

		lrg_outfit_add (outfit, "vest", vests[i].layers, "chest belly", NULL, &error);
		g_assert_no_error (error);
		tracks = lrg_anatomy_shoot (body, outfit, NULL, NULL, 0, from, way, &load);
		g_assert_cmpuint (tracks->len, >, 0);
		text = lrg_wound_track_describe (&g_array_index (tracks, LrgWoundTrack, 0));
		g_test_message ("%s, %s: %s", vests[i].layers, vests[i].rifle ? "rifle" : "pistol", text);
		g_assert_cmpint (g_array_index (tracks, LrgWoundTrack, 0).outcome == LRG_WOUND_OUTCOME_STOPPED, ==, vests[i].holds);
	}
}

/* A wet shirt has less room: more of the blood goes on to the floor. */
static void
test_wet (void)
{
	LrgWoundLedger l[2];
	guint          i;

	for (i = 0; i < 2; i++)
	{
		Street street;

		open_street (&street, 1, TRUE);
		if (i == 1)
			lrg_wound_component_wet (street.who[0], 0, 1.0);
		(void) shoot (&street, 0);
		let_go_on (&street, 90.0, 0.1);
		check_ledger (&street);
		lrg_wound_component_get_ledger (street.who[0], &l[i]);
		close_street (&street);
	}
	g_test_message ("dry: %.1f g in cloth, %.1f on the floor; wet: %.1f and %.1f", 1e3 * l[0].clothes, 1e3 * l[0].floor, 1e3 * l[1].clothes, 1e3 * l[1].floor);
	g_assert_cmpfloat (l[1].clothes, <, 0.85 * l[0].clothes);
	g_assert_cmpfloat (l[1].floor + l[1].skin, >, l[0].floor + l[0].skin);
}

#define WEATHER(props) "  - name: Weather\n    guid: a1000000-0000-4000-8000-000000000004\n    components:\n      - {type: condition-world3d, props: {" props "}}\n"
#define ROOF "  - name: Roof\n    guid: a1000000-0000-4000-8000-000000000005\n    transform: {location: [0, 3, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [6, 0.1, 6]}]}\n"

/* Rain takes it away, but not below a roof; and dry wind dries it sooner than damp air. */
static void
test_weather (gconstpointer data)
{
	const guint first = GPOINTER_TO_UINT (data);     /* rain, or air */
	static const gchar *const nodes[] = { WEATHER ("rain: 15"), WEATHER ("rain: 15") ROOF, WEATHER ("humidity: 0.2, wind: 5, temperature: 25"),
		WEATHER ("humidity: 0.95, temperature: 10") };
	LrgWoundLedger l[4];
	guint          i;

	for (i = first; i < first + 2; i++)
	{
		Street street;

		open_level (&street, 1, nodes[i], "");
		(void) shoot (&street, 0);
		let_go_on (&street, 60.0, 0.5);
		/* half an hour more */
		lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (street.world)), "bleeding", 60.0);
		let_go_on (&street, 30.0, 0.5);
		check_ledger (&street);
		lrg_wound_component_get_ledger (street.who[0], &l[i]);
		close_street (&street);
	}
	if (first == 0)
	{
		g_test_message ("washed away: %.1f g in the rain, %.1f below a roof", 1e3 * l[0].unseen, 1e3 * l[1].unseen);
		g_assert_cmpfloat (l[0].unseen, >, 0.2 * (l[0].lost - l[0].inside));
		g_assert_cmpfloat (l[1].unseen, <, 1e-4);
	}
	else
	{
		g_test_message ("dried: %.1f g in dry wind, %.1f in damp air", 1e3 * l[2].dried, 1e3 * l[3].dried);
		g_assert_cmpfloat (l[2].dried, >, 4.0 * l[3].dried);
	}
}

/* Nothing falls: it stands on the wound, lets go and floats. */
static void
test_weightless (void)
{
	Street             street;
	LrgPhysicsSettings none;
	LrgWoundLedger     l;
	g_autoptr(GError)  error = NULL;
	g_autoptr(LrgOutfit) nothing = lrg_outfit_new ();

	open_street (&street, 1, TRUE);
	lrg_physics_settings_init_default (&none);
	none.gravity[0] = none.gravity[1] = none.gravity[2] = 0.0f;
	lrg_world3d_set_physics_settings (street.world, &none, NULL, &error);
	g_assert_no_error (error);
	lrg_world3d_step (street.world, 1.0f / 60.0f);
	lrg_wound_component_set_outfit (street.who[0], nothing);
	(void) shoot (&street, 0);
	let_go_on (&street, 20.0, 0.1);
	check_ledger (&street);
	lrg_wound_component_get_ledger (street.who[0], &l);
	g_assert_cmpfloat (l.skin, >, 2e-3);
	g_assert_cmpfloat (l.floor, <, 1e-3);
	let_go_on (&street, 200.0, 0.1);
	check_ledger (&street);
	lrg_wound_component_get_ledger (street.who[0], &l);
	g_test_message ("%.1f g stand on the wound, %.1f float, %.1f found a floor", 1e3 * l.skin, 1e3 * l.air, 1e3 * l.floor);
	g_assert_cmpfloat (l.air + l.floor, >, 5e-3);
	close_street (&street);
}

/* A dog by a file of its own, without a person's look, turned and at some place. */
static void
test_animal (void)
{
	static const gchar dog[] =
		"version: 1\nname: dog\nheight: 0.6\nmass: 30\nmirror: true\nregions:\n"
		"  - {name: chest, bone: chest, from: [0.10, 0.50, 0], to: [0.35, 0.50, 0], radii: [0.12, 0.13], skin: 0.003, fat: 0.003, trunk: true}\n"
		"  - {name: belly, bone: spine, from: [-0.30, 0.50, 0], to: [0.10, 0.50, 0], radii: [0.10, 0.12], skin: 0.003, fat: 0.005, trunk: true}\n"
		"  - {name: foreleg.L, bone: foreleg.L, from: [0.33, 0.42, -0.08], to: [0.35, 0.05, -0.08], radii: [0.04, 0.02], skin: 0.002, fat: 0.001}\n"
		"  - {name: thigh.L, bone: thigh.L, from: [-0.30, 0.45, -0.08], to: [-0.30, 0.25, -0.08], radii: [0.07, 0.04], skin: 0.002, fat: 0.002}\n"
		"vessels:\n  - {name: aorta, kind: artery, bone: spine, from: [-0.25, 0.55, 0], to: [0.30, 0.55, 0], radius: 0.006}\n"
		"organs:\n  - {name: heart, kind: heart, bone: chest, at: [0.28, 0.45, 0], radii: [0.045, 0.045, 0.035]}\n";
	g_autofree gchar            *path = g_build_filename (folder, "dog.anatomy.yaml", NULL);
	g_autoptr(LrgEntity3D)       entity = lrg_entity3d_new_with_name ("dog");
	g_autoptr(LrgWoundComponent) wounds = lrg_wound_component_new ();
	const gfloat                 at[3] = { 7.0f, 0.0f, -4.0f };
	const gfloat                 turn[4] = { 0.0f, 0.70710678f, 0.0f, 0.70710678f };
	/* a quarter turn takes its nose from x to -z: the shot comes from the side */
	const gfloat                 from[3] = { 10.0f, 0.55f, -4.0f };
	const gfloat                 way[3] = { -1.0f, 0.0f, 0.0f };
	Street                       street;
	LrgLoad                      load = nine (360.0);
	LrgWoundLedger               l;
	const LrgWoundTrack         *track;
	LrgBloodFloor               *floor;
	gboolean                     near_it = FALSE;
	guint                        i;

	g_assert_true (g_file_set_contents (path, dog, -1, NULL));
	open_street (&street, 0, TRUE);
	g_object_set (wounds, "anatomy-path", path, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (wounds));
	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_set_rotation (entity, turn);
	lrg_world3d_add_entity (street.world, entity);
	lrg_world3d_step (street.world, 1.0f / 60.0f);
	g_assert_cmpuint (lrg_wound_component_strike (wounds, from, way, &load), ==, 1);
	/* 30 kg have 2.1 l */
	g_assert_cmpfloat (fabs (lrg_bleeding_get_volume (lrg_wound_component_get_bleeding (wounds)) - 2.1e-3), <, 1e-6);
	track = lrg_bleeding_get_track (lrg_wound_component_get_bleeding (wounds), 0);
	g_assert_cmpstr (track->artery, ==, "aorta");
	g_assert_cmpfloat (fabsf (track->entry[0] - 7.1f), <, 0.1f);
	g_assert_cmpfloat (fabsf (track->entry[2] + 4.0f), <, 0.01f);
	let_go_on (&street, 60.0, 0.1);
	lrg_wound_component_get_ledger (wounds, &l);
	g_test_message ("%.0f g lost, %.0f on the floor", 1e3 * l.lost, 1e3 * l.floor);
	g_assert_cmpfloat (l.lost, >, 0.2);
	g_assert_cmpfloat (l.floor, >, 0.01);
	floor = lrg_wound_level_component_get_floor (street.rules, 0);
	g_assert_nonnull (floor);
	for (i = 0; i < lrg_blood_floor_get_n_tiles (floor); i++)
	{
		gfloat corner[3];

		lrg_blood_floor_get_tile (floor, i, corner, NULL, NULL);
		near_it |= fabsf (corner[0] - 7.0f) < 1.5f && fabsf (corner[2] + 4.0f) < 1.5f;
	}
	g_assert_true (near_it);
	g_unlink (path);
	close_street (&street);
}

/* In the middle of it, with drops that fall and drops that run: nothing is lost, and it
 * goes on as it would have. */
static void
test_middle (void)
{
	static const gdouble when[] = { 0.02, 0.6, 9.0, 45.0 };
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (when); i++)
	{
		Street            a;
		Street            b;
		LrgWoundLedger    one;
		LrgWoundLedger    two;
		g_autoptr(GError) error = NULL;
		g_autoptr(GBytes) who = NULL;
		g_autoptr(GBytes) floor = NULL;

		open_street (&a, 1, TRUE);
		open_street (&b, 1, TRUE);
		if (i % 2 == 1)
		{
			/* an outfit code has put on is not in a file */
			g_autoptr(LrgOutfit) nothing = lrg_outfit_new ();

			lrg_wound_component_set_outfit (a.who[0], nothing);
			lrg_wound_component_set_outfit (b.who[0], nothing);
		}
		(void) shoot (&a, 0);
		let_go_on (&a, when[i], 1.0 / 60.0);
		who = lrg_wound_component_save (a.who[0]);
		floor = lrg_wound_level_component_save (a.rules);
		g_assert_true (lrg_wound_component_load (b.who[0], who, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_wound_level_component_load (b.rules, floor, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_outfit_get_n (lrg_wound_component_get_outfit (b.who[0])), ==, i % 2 == 1 ? 0 : 1);
		lrg_wound_component_get_ledger (a.who[0], &one);
		lrg_wound_component_get_ledger (b.who[0], &two);
		g_test_message ("after %.2f s: in the air %.3f and %.3f g, on skin %.3f and %.3f", when[i], 1e3 * one.air, 1e3 * two.air, 1e3 * one.skin, 1e3 * two.skin);
		g_assert_cmpfloat (fabs (one.air - two.air), <, 1e-6 + 0.02 * one.air);
		g_assert_cmpfloat (fabs (one.skin - two.skin), <, 1e-6 + 0.03 * one.skin);
		check_ledger (&b);
		let_go_on (&a, 20.0, 0.1);
		let_go_on (&b, 20.0, 0.1);
		check_ledger (&b);
		lrg_wound_component_get_ledger (a.who[0], &one);
		lrg_wound_component_get_ledger (b.who[0], &two);
		g_assert_cmpfloat (fabs (one.lost - two.lost), <, 1e-6);
		g_assert_cmpfloat (fabs (one.floor - two.floor), <, 0.25 * one.floor + 3e-4);
		close_street (&a);
		close_street (&b);
	}
}

/* m above the ground */
static gfloat
high (LrgPersonComponent *person,
      const gchar        *bone)
{
	gfloat at[3] = { 0.0f, NAN, 0.0f };

	g_assert_true (lrg_person_component_get_bone_position (person, bone, at));
	g_assert_true (isfinite (at[0]) && isfinite (at[1]) && isfinite (at[2]));
	return at[1];
}

#define GROUND "  - name: Ground\n    guid: a1000000-0000-4000-8000-000000000006\n    transform: {location: [0, -0.1, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [20, 0.1, 20]}]}\n"

/* Who has lost two fifths of it sinks down within some seconds, and lies; the pool is
 * where they lie.  Who does not lose as much stands. */
static void
test_falls (gconstpointer data)
{
	const gdouble step = 1.0 / GPOINTER_TO_UINT (data);
	Street              street;
	LrgPersonComponent *person;
	LrgBleeding        *blood;
	const gfloat        from[3] = { 3.0f, 0.740f, -0.0800f };
	const gfloat        way[3] = { -1.0f, 0.0f, 0.0f };
	LrgLoad             load = nine (360.0);
	gdouble             t;
	gdouble             began = 0.0;
	gdouble             lies = 0.0;
	gfloat              fastest = 0.0f;
	gfloat              was;

	open_level (&street, 2, GROUND, "");
	g_object_set (street.who[0], "falls", TRUE, NULL);
	g_object_set (street.who[1], "falls", TRUE, NULL);
	person = LRG_PERSON_COMPONENT (lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (street.who[0])), LRG_TYPE_PERSON_COMPONENT));
	blood = lrg_wound_component_get_bleeding (street.who[0]);
	g_assert_cmpuint (lrg_wound_component_strike (street.who[0], from, way, &load), >=, 1);
	(void) shoot (&street, 1);
	/* fast until it matters */
	lrg_world3d_set_fixed_step (street.world, 0.1f);
	while (lrg_bleeding_get_strength (blood) >= 1.0)
	{
		lrg_world3d_step (street.world, 0.1f);
		began += 0.1;
		g_assert_cmpfloat (began, <, 400.0);
		g_assert_null (lrg_person_component_get_ragdoll (person));
	}
	was = high (person, "chest");
	lrg_world3d_set_fixed_step (street.world, (gfloat) step);
	for (t = 0.0; t < 14.0; t += step)
	{
		gfloat now;

		lrg_world3d_step (street.world, (gfloat) step);
		now = high (person, "chest");
		fastest = MAX (fastest, (was - now) / (gfloat) step);
		was = now;
		if (lies == 0.0 && now < 0.45f)
			lies = t;
	}
	g_test_message ("step %.4f s: weak after %.0f s, down %.1f s later, %.1f m/s at most; hips at %.2f m, chest %.2f, head %.2f", step, began, lies, fastest,
	                high (person, "hips"), high (person, "chest"), high (person, "head"));
	g_assert_cmpfloat (lies, >, 0.8);
	g_assert_cmpfloat (lies, <, 12.0);
	g_assert_cmpfloat (high (person, "hips"), <, 0.35f);
	g_assert_cmpfloat (high (person, "hips"), >, 0.0f);
	g_assert_cmpfloat (high (person, "head"), >, -0.02f);
	/* the other one bleeds a little and stands */
	person = LRG_PERSON_COMPONENT (lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (street.who[1])), LRG_TYPE_PERSON_COMPONENT));
	g_assert_null (lrg_person_component_get_ragdoll (person));
	g_assert_cmpfloat (high (person, "hips"), >, 0.9f);
	/* away with both, in the middle of it */
	lrg_world3d_remove_entity (street.world, lrg_component_get_entity (LRG_COMPONENT (street.who[0])));
	let_go_on (&street, 0.2, 1.0 / 60.0);
	close_street (&street);
}

/* The body somebody walks about in is switched off while they lie.  It is on again when
 * they have their strength back, also when they became somebody else meanwhile. */
static void
test_stands_again (void)
{
	Street                             street;
	LrgPersonComponent                *person;
	LrgEntity3D                       *entity;
	g_autoptr(LrgRigidBodyComponent)   body = NULL;
	g_autofree gchar                  *path = NULL;

	open_level (&street, 1, GROUND, "");
	entity = lrg_component_get_entity (LRG_COMPONENT (street.who[0]));
	person = LRG_PERSON_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT));
	body = g_object_new (LRG_TYPE_RIGID_BODY_COMPONENT, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	let_go_on (&street, 0.1, 1.0 / 60.0);
	g_object_set (person, "strength", 0.2f, NULL);
	let_go_on (&street, 0.1, 1.0 / 60.0);
	g_assert_nonnull (lrg_person_component_get_ragdoll (person));
	g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (body)));
	g_object_get (person, "person-path", &path, NULL);
	g_object_set (person, "person-path", NULL, NULL);
	g_object_set (person, "person-path", path, "strength", 1.0f, NULL);
	let_go_on (&street, 0.1, 1.0 / 60.0);
	g_assert_true (lrg_component_get_enabled (LRG_COMPONENT (body)));
	close_street (&street);
}

/* A hand on it holds some of it back, and leaves its print on a wall. */
static void
test_hand (void)
{
	Street              street;
	LrgPersonComponent *person;
	LrgBleedingFlow     open;
	LrgBleedingFlow     held;
	LrgBloodFloor      *wall = NULL;
	const gfloat        there[3] = { 0.42f, 1.25f, -0.15f };
	guint               i;

	open_level (&street, 1, GROUND
	            "  - name: Wall\n    guid: a1000000-0000-4000-8000-000000000007\n    transform: {location: [0.55, 1.5, 0]}\n"
	            "    physics: {body: static, shapes: [{kind: box, half_extents: [0.1, 1.5, 4]}]}\n", "");
	person = LRG_PERSON_COMPONENT (lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (street.who[0])), LRG_TYPE_PERSON_COMPONENT));
	(void) shoot (&street, 0);
	g_assert_false (lrg_wound_component_hold (street.who[0], "nose", 0, 1e4));
	g_assert_false (lrg_wound_component_hold (street.who[0], "hand.R", 7, 1e4));
	let_go_on (&street, 1.0, 1.0 / 60.0);
	(void) lrg_bleeding_get_flow (lrg_wound_component_get_bleeding (street.who[0]), 0, &open);
	g_assert_true (lrg_wound_component_hold (street.who[0], "hand.R", 0, 9000.0));
	let_go_on (&street, 20.0, 1.0 / 60.0);
	(void) lrg_bleeding_get_flow (lrg_wound_component_get_bleeding (street.who[0]), 0, &held);
	g_test_message ("%.1f ml a minute, %.1f with a hand on it", 6e7 * open.rate, 6e7 * held.rate);
	g_assert_cmpfloat (held.rate, <, 0.5 * open.rate);
	check_ledger (&street);
	/* and to the wall */
	g_assert_true (lrg_wound_component_hold (street.who[0], "hand.R", -1, 0.0));
	g_assert_true (lrg_person_component_reach (person, "hand.R", there, 0.5f));
	let_go_on (&street, 2.0, 1.0 / 60.0);
	for (i = 0; i < lrg_wound_level_component_get_n_floors (street.rules); i++)
	{
		LrgBloodFloor *one = lrg_wound_level_component_get_floor (street.rules, i);
		gfloat         along[3];
		gfloat         corner[3];

		if (lrg_blood_floor_get_n_tiles (one) > 0 && lrg_blood_floor_get_tile (one, 0, corner, along, NULL) && fabsf (corner[0] - 0.45f) < 0.02f && along[0] == 0.0f)
			wall = one;
	}
	g_assert_nonnull (wall);
	g_assert_cmpuint (lrg_blood_floor_get_n_stains (wall), >=, 1);
	g_assert_cmpuint (lrg_blood_floor_get_n_stains (wall), <, 12);
	/* laid flat on it the palm looks at it, and makes one print more */
	{
		const gfloat flat[3] = { 0.43f, 1.30f, 0.20f };
		const gfloat into[3] = { 1.0f, 0.0f, 0.0f };
		const guint  before = lrg_blood_floor_get_n_stains (wall);

		g_assert_true (lrg_person_component_reach (person, "hand.R", NULL, 0.3f));
		let_go_on (&street, 1.0, 1.0 / 60.0);
		g_assert_false (lrg_person_component_lay_hand (person, "nose", flat, into, 0.5f));
		g_assert_true (lrg_person_component_lay_hand (person, "hand.R", flat, into, 0.5f));
		let_go_on (&street, 2.0, 1.0 / 60.0);
		g_assert_cmpuint (lrg_blood_floor_get_n_stains (wall), >, before);
	}
	close_street (&street);
}

/* Without the blood of a person who is not there, and a level that goes in the middle. */
static void
test_levels (void)
{
	Street street;
	guint  i;

	for (i = 0; i < 4; i++)
	{
		open_level (&street, 3, GROUND, "");
		g_object_set (street.who[0], "falls", TRUE, NULL);
		(void) shoot (&street, i % 3);
		let_go_on (&street, 0.05 + 0.4 * i, 1.0 / 60.0);
		/* switched off and on again while it runs */
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (street.world)), "bleeding", LRG_SUBSTANCE_SWITCH_OFF);
		let_go_on (&street, 0.2, 1.0 / 60.0);
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (street.world)), "wounds", LRG_SUBSTANCE_SWITCH_OFF);
		let_go_on (&street, 0.2, 1.0 / 60.0);
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (street.world)), "wounds", LRG_SUBSTANCE_SWITCH_ON);
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (street.world)), "bleeding", LRG_SUBSTANCE_SWITCH_ON);
		let_go_on (&street, 0.2, 1.0 / 60.0);
		check_ledger (&street);
		close_street (&street);
	}
}

int
main (int    argc,
      char **argv)
{
	gint status;

	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	make_files ();
	g_test_add_data_func ("/wound-more/anywhere-1", GUINT_TO_POINTER (0), test_hundred);
	g_test_add_data_func ("/wound-more/anywhere-2", GUINT_TO_POINTER (25), test_hundred);
	g_test_add_data_func ("/wound-more/anywhere-3", GUINT_TO_POINTER (50), test_hundred);
	g_test_add_data_func ("/wound-more/anywhere-4", GUINT_TO_POINTER (75), test_hundred);
	g_test_add_func ("/wound-more/doors", test_doors);
	g_test_add_func ("/wound-more/behind", test_behind);
	g_test_add_func ("/wound-more/plate", test_plate);
	g_test_add_func ("/wound-more/wet", test_wet);
	g_test_add_data_func ("/wound-more/weather-rain", GUINT_TO_POINTER (0), test_weather);
	g_test_add_data_func ("/wound-more/weather-air", GUINT_TO_POINTER (2), test_weather);
	g_test_add_func ("/wound-more/weightless", test_weightless);
	g_test_add_func ("/wound-more/animal", test_animal);
	g_test_add_func ("/wound-more/middle", test_middle);
	g_test_add_data_func ("/wound-more/falls-240", GUINT_TO_POINTER (240), test_falls);
	g_test_add_data_func ("/wound-more/falls-60", GUINT_TO_POINTER (60), test_falls);
	g_test_add_data_func ("/wound-more/falls-30", GUINT_TO_POINTER (30), test_falls);
	g_test_add_func ("/wound-more/stands-again", test_stands_again);
	g_test_add_func ("/wound-more/hand", test_hand);
	g_test_add_func ("/wound-more/levels", test_levels);
	status = g_test_run ();
	drop_files ();
	return status;
}
