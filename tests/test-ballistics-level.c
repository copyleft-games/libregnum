/* test-ballistics-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Guns in levels with the part "ballistics": what a worn barrel leaves in paper, what
 * glances off a floor and goes through a board sideways, fragments along a plate, water,
 * somebody behind a wall, files and other players.
 */

#include "wound-street.h"
#include <math.h>

typedef struct
{
	guint     hits;
	guint     bodies[64];
	gfloat    points[64][3];
	gdouble   speeds[64];
	guint     glances;
	LrgGlance glance[16];
	guint     off[16];
	guint     legs;
	gdouble   yaw[64];          /* where each leg ends */
	GChecksum *sum;
} Seen;

static void
seen_hit (LrgAirGunComponent *gun,
          LrgImpact          *blow,
          gfloat             *point,
          gfloat             *normal,
          guint               body,
          gdouble             time,
          Seen               *seen)
{
	const guint i = MIN (seen->hits, 63u);

	seen->bodies[i] = body;
	seen->speeds[i] = blow->speed;
	memcpy (seen->points[i], point, sizeof seen->points[i]);
	seen->hits++;
	g_checksum_update (seen->sum, (const guchar *) point, 3 * sizeof (gfloat));
	g_checksum_update (seen->sum, (const guchar *) &blow->speed, sizeof blow->speed);
}

static void
seen_glance (LrgAirGunComponent *gun,
             LrgGlance          *glance,
             gfloat             *point,
             gfloat             *normal,
             gfloat             *way,
             guint               body,
             gdouble             time,
             Seen               *seen)
{
	const guint i = MIN (seen->glances, 15u);

	seen->glance[i] = *glance;
	seen->off[i] = body;
	seen->glances++;
}

static void
seen_flight (LrgAirGunComponent *gun,
             LrgFlight          *flight,
             gfloat             *from,
             gdouble             length,
             gdouble             time,
             Seen               *seen)
{
	LrgFlight there = *flight;

	(void) lrg_flight_advance (&there, length, 0.0, LRG_FLIGHT_AIR, NULL);
	seen->yaw[MIN (seen->legs, 63u)] = lrg_flight_get_yaw (&there);
	seen->legs++;
}

static LrgWorld3D *
open_level (const gchar         *text,
            LrgLevel           **level,
            LrgAirGunComponent **gun,
            Seen                *seen)
{
	g_autofree gchar *dir = g_dir_make_tmp ("ballistics-XXXXXX", NULL);
	g_autofree gchar *path = g_build_filename (dir, "yard.rlevel", NULL);
	g_autoptr(GError) error = NULL;
	LrgWorld3D       *world = lrg_world3d_new ();
	guint             i;

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	*level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	(void) g_remove (path);
	(void) g_rmdir (dir);
	*gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Gun"), LRG_TYPE_AIR_GUN_COMPONENT));
	memset (seen, 0, sizeof *seen);
	seen->sum = g_checksum_new (G_CHECKSUM_SHA256);
	g_signal_connect (*gun, "hit", G_CALLBACK (seen_hit), seen);
	g_signal_connect (*gun, "glances", G_CALLBACK (seen_glance), seen);
	g_signal_connect (*gun, "flies", G_CALLBACK (seen_flight), seen);
	for (i = 0; i < 4; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	return world;
}

static void
fire (LrgWorld3D         *world,
      LrgAirGunComponent *gun,
      gfloat              pitch)
{
	const gfloat turn[3] = { pitch, 0.0f, 0.0f };
	guint        i;

	lrg_entity3d_set_rotation_euler (lrg_component_get_entity (LRG_COMPONENT (gun)), turn);
	lrg_air_gun_component_reload (gun);
	g_assert_true (lrg_air_gun_component_fire (gun, 1, 0.0));
	for (i = 0; i < 6; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_air_gun_component_release (gun);
}

static LrgFailureSheet *
sheet_of (LrgWorld3D  *world,
          const gchar *name)
{
	LrgComponent *panel = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, name), LRG_TYPE_FAILURE_COMPONENT);

	g_assert_nonnull (panel);
	g_assert_nonnull (lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (panel)));
	return lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (panel));
}

/* The longest way across what is open round @x, @y, and the shortest, m. */
static void
measure_hole (LrgFailureSheet *sheet,
              gdouble          x,
              gdouble          y,
              gdouble         *longest,
              gdouble         *shortest)
{
	guint a;

	*longest = 0.0;
	*shortest = 1.0;
	for (a = 0; a < 36; a++)
	{
		const gdouble c = cos (G_PI * a / 36.0);
		const gdouble s = sin (G_PI * a / 36.0);
		gdouble       across = 0.0;
		gint          i;

		for (i = -160; i <= 160; i++)
			across += lrg_failure_sheet_get_thickness_at (sheet, x + 2e-4 * i * c, y + 2e-4 * i * s) > 0.0 ? 0.0 : 2e-4;
		*longest = MAX (*longest, across);
		*shortest = MIN (*shortest, across);
	}
}

static const gchar *range_text =
	"type: level\nname: range\ndefault_view: 3d\nmaterials: {breaking: on, ballistics: on}\nnodes:\n"
	"  - {name: Near, transform: {location: [0, 1.5, -1]}, visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 1, size_z: 0.0003}},\n"
	"     physics: {body: static, shapes: [{kind: box, half_extents: [0.5, 0.5, 0.0002]}]}, components: [{type: failure-panel3d, props: {made-of: paper}}]}\n"
	"  - {name: Far, transform: {location: [0, 1.5, -10]}, visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 1, size_z: 0.0003}},\n"
	"     physics: {body: static, shapes: [{kind: box, half_extents: [0.5, 0.5, 0.0002]}]}, components: [{type: failure-panel3d, props: {made-of: paper}}]}\n"
	"  - {name: Gun, transform: {location: [0, 1.5, 0]}, components: [{type: air-gun3d, props: {profile: pistol-9mm, max-casings: 0}}]}\n";

static void
test_worn (void)
{
	guint worn;

	for (worn = 0; worn < 2; worn++)
	{
		g_autoptr(LrgLevel)       level = NULL;
		LrgAirGunComponent       *gun;
		Seen                      seen;
		g_autoptr(LrgWorld3D)     world = open_level (range_text, &level, &gun, &seen);
		g_autoptr(LrgShotProfile) profile = lrg_shot_profile_new_preset ("pistol-9mm");
		gdouble                   longest[2];
		gdouble                   shortest[2];
		guint                     across = 0;
		guint                     i;

		g_assert_cmpfloat (lrg_shot_profile_get (profile, "twist"), ==, 250.0);
		lrg_shot_profile_set (profile, "barrel-wear", worn * 0.9);
		lrg_air_gun_component_set_shot_profile (gun, profile);
		for (i = 0; i < 6; i++)
		{
			const gfloat at[3] = { -0.3f + 0.12f * (gfloat) i, 1.5f, 0.0f };

			lrg_entity3d_set_position (lrg_component_get_entity (LRG_COMPONENT (gun)), at);
			memset (seen.points, 0, sizeof seen.points);
			seen.hits = 0;
			fire (world, gun, 0.0f);
			g_assert_cmpuint (seen.hits, ==, 2);
			/* its face looks along z: x and y are those of the level */
			measure_hole (sheet_of (world, "Near"), seen.points[0][0], seen.points[0][1] - 1.5, &longest[0], &shortest[0]);
			measure_hole (sheet_of (world, "Far"), seen.points[1][0], seen.points[1][1] - 1.5, &longest[1], &shortest[1]);
			g_test_message ("%s barrel, shot %u: %.1f x %.1f mm at 1 m, %.1f x %.1f mm at 10 m", worn ? "worn" : "good", i, 1e3 * longest[0], 1e3 * shortest[0], 1e3 * longest[1], 1e3 * shortest[1]);
			g_assert_cmpfloat (longest[0], <, 1.5 * shortest[0]);
			across += longest[1] > 1.4 * shortest[1] ? 1u : 0u;
			if (!worn)
				g_assert_cmpfloat (longest[1], <, 1.25 * shortest[1]);
		}
		if (worn)
			g_assert_cmpuint (across, >=, 3);
		/* and it is all there again from a file */
		{
			LrgFailureSheet          *sheet = sheet_of (world, "Far");
			g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();
			g_autoptr(LrgStateBuffer) again = lrg_state_buffer_new ();
			g_autoptr(GBytes)         a = NULL;
			g_autoptr(GBytes)         b = NULL;
			g_autoptr(LrgStateBuffer) back = NULL;
			g_autoptr(GError)         error = NULL;

			lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (sheet), state);
			a = lrg_state_buffer_to_bytes (state);
			back = lrg_state_buffer_new_from_bytes (a);
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sheet), back, &error));
			g_assert_no_error (error);
			lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (sheet), again);
			b = lrg_state_buffer_to_bytes (again);
			g_assert_true (g_bytes_equal (a, b));
		}
		g_checksum_free (seen.sum);
	}
}

/* Off the floor, and through a board that stands behind. */
#define FLOOR(surface, board, profile)  \
	"type: level\nname: floor\ndefault_view: 3d\nmaterials: {breaking: on, ballistics: on}\nnodes:\n" \
	"  - {name: Floor, transform: {location: [0, -0.1, -10]}, physics: {body: static, shapes: [{kind: box, half_extents: [3, 0.1, 12]}]},\n" \
	"     components: [{type: air-surface3d, props: {material: " surface "}}]}\n" \
	"  - {name: Board, transform: {location: [0, 0.75, " board "]}, visual: {kind: primitive, primitive: cube, params: {size_x: 2, size_y: 1.5, size_z: 0.012}},\n" \
	"     physics: {body: static, shapes: [{kind: box, half_extents: [1, 0.75, 0.006]}]}, components: [{type: failure-panel3d, props: {made-of: pine}}]}\n" \
	"  - {name: Gun, transform: {location: [0, 1.0, 0]}, components: [{type: air-gun3d, props: {profile: " profile ", max-casings: 0}}]}\n"

static void
count_whines (LrgAirSoundBus *bus,
              LrgAirPulse    *sound,
              guint          *n)
{
	*n += lrg_air_pulse_get_kind (sound) == LRG_AIR_PULSE_RICOCHET ? 1u : 0u;
}

static void
test_floor (void)
{
	static const gchar   *text = FLOOR ("concrete", "-9", "pistol-9mm");
	g_autoptr(LrgLevel)   level = NULL;
	LrgAirGunComponent   *gun;
	Seen                  seen;
	g_autoptr(LrgWorld3D) world = open_level (text, &level, &gun, &seen);
	gdouble               longest;
	gdouble               shortest;
	guint                 whines = 0;
	g_autofree gchar     *first = NULL;

	/* 9 degrees: it reaches the floor after 6.4 m */
	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (count_whines), &whines);
	/* straight into the board: nothing to whine about */
	fire (world, gun, -0.02f);
	g_assert_cmpuint (seen.hits, >=, 1);
	g_assert_cmpuint (whines, ==, 0);
	seen.hits = seen.glances = seen.legs = 0;
	fire (world, gun, -9.0f * (gfloat) G_PI / 180.0f);
	g_assert_cmpuint (whines, >=, 1);
	g_assert_cmpuint (seen.glances, ==, 1);
	g_assert_cmpint (seen.glance[0].way, ==, LRG_GLANCE_WAY_SPRING);
	g_assert_cmpfloat (seen.glance[0].rise, <, 9.0 * G_PI / 180.0);
	g_assert_cmpuint (seen.hits, >=, 2);
	g_assert_cmpfloat (seen.points[1][2], >, -9.1f);
	g_assert_cmpfloat (seen.points[1][1], <, 0.5f);
	g_assert_cmpfloat (seen.speeds[1], <, seen.speeds[0]);
	g_assert_cmpfloat (seen.yaw[1], >, 0.35);
	measure_hole (sheet_of (world, "Board"), seen.points[1][0], seen.points[1][1] - 0.75, &longest, &shortest);
	g_test_message ("turned by %.0f degrees at the board: a hole of %.1f x %.1f mm", seen.yaw[1] * 180.0 / G_PI, 1e3 * longest, 1e3 * shortest);
	g_checksum_free (seen.sum);

	/* the same again gives the same */
	{
		guint i;

		for (i = 0; i < 2; i++)
		{
			g_autoptr(LrgLevel)   other = NULL;
			LrgAirGunComponent   *same;
			Seen                  look;
			g_autoptr(LrgWorld3D) twin = open_level (text, &other, &same, &look);

			fire (twin, same, -0.16f);
			fire (twin, same, -0.4f);
			if (i == 0)
				first = g_strdup (g_checksum_get_string (look.sum));
			else
				g_assert_cmpstr (first, ==, g_checksum_get_string (look.sum));
			g_checksum_free (look.sum);
		}
	}
}

/* At forty degrees nothing of it stays whole, and the pieces go along the plate: into what
 * stands on it, close to it. */
static void
test_fragments (void)
{
	static const gchar   *text = FLOOR ("metal", "-2.2", "pistol-9mm");
	g_autoptr(LrgLevel)   level = NULL;
	LrgAirGunComponent   *gun;
	Seen                  seen;
	g_autoptr(LrgWorld3D) world = open_level (text, &level, &gun, &seen);
	guint                 low = 0;
	guint                 i;

	fire (world, gun, -40.0f * (gfloat) G_PI / 180.0f);
	g_assert_cmpuint (seen.glances, >=, 1);
	g_assert_cmpint (seen.glance[0].way, ==, LRG_GLANCE_WAY_BREAK);
	g_assert_cmpfloat (seen.glance[0].mass_broken, >, 0.4 * 0.008);
	for (i = 1; i < MIN (seen.hits, 64u); i++)
		low += seen.bodies[i] != seen.bodies[0] && seen.points[i][1] < 0.35f ? 1u : 0u;
	g_test_message ("%u hits, %u of them low on the board; %.1f g of it broke up", seen.hits, low, 1e3 * seen.glance[0].mass_broken);
	g_assert_cmpuint (low, >=, 2);
	g_checksum_free (seen.sum);
}

static void
test_water (void)
{
	static const gchar *text =
		"type: level\nname: pond\ndefault_view: 3d\nmaterials: {ballistics: on}\nnodes:\n"
		"  - {name: Pond, transform: {location: [0, 1, 0]}, components: [{type: liquid3d, props: {size-x: 5, size-y: 3, size-z: 24, cell: 0.25}}]}\n"
		"  - {name: Bath, transform: {location: [0, 0.1, 0]}, components: [{type: liquid-source3d, props: {fill: 0.5}}]}\n"
		"  - {name: Ground, transform: {location: [0, -0.125, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 5, size_y: 0.25, size_z: 24}},\n"
		"     physics: {body: static, shapes: [{kind: box, half_extents: [2.5, 0.125, 12]}]}}\n"
		"  - {name: Left, transform: {location: [-2.375, 0.4, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.25, size_y: 0.8, size_z: 24}}}\n"
		"  - {name: Right, transform: {location: [2.375, 0.4, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.25, size_y: 0.8, size_z: 24}}}\n"
		"  - {name: Head, transform: {location: [0, 0.4, -11.875]}, visual: {kind: primitive, primitive: cube, params: {size_x: 5, size_y: 0.8, size_z: 0.25}}}\n"
		"  - {name: Foot, transform: {location: [0, 0.4, 11.875]}, visual: {kind: primitive, primitive: cube, params: {size_x: 5, size_y: 0.8, size_z: 0.25}}}\n"
		"  - {name: Gun, transform: {location: [0, 1.1, 11]}, components: [{type: air-gun3d, props: {profile: pistol-9mm, max-casings: 0}}]}\n";
	g_autoptr(LrgLevel)   level = NULL;
	LrgAirGunComponent   *gun;
	Seen                  seen;
	g_autoptr(LrgWorld3D) world = open_level (text, &level, &gun, &seen);

	/* at 5 degrees it skips, at 30 it goes in and is soon spent */
	fire (world, gun, -5.0f * (gfloat) G_PI / 180.0f);
	g_assert_cmpuint (seen.glances, >=, 1);
	g_assert_cmpint (seen.glance[0].way, ==, LRG_GLANCE_WAY_SKIM);
	g_assert_cmpuint (seen.off[0], ==, G_MAXUINT);
	seen.glances = seen.hits = 0;
	seen.speeds[0] = 0.0;
	fire (world, gun, -30.0f * (gfloat) G_PI / 180.0f);
	g_assert_cmpuint (seen.glances, ==, 0);
	/* a metre of water took most of it before the ground did */
	g_assert_cmpuint (seen.hits, <=, 1);
	g_assert_cmpfloat (seen.speeds[0], <, 150.0);
	g_checksum_free (seen.sum);
}

/* Takes what is hit out of the level at once: of a pane only what makes it one. */
static void
take_away (LrgAirGunComponent *gun,
           LrgImpact          *blow,
           gfloat             *point,
           gfloat             *normal,
           guint               body,
           gdouble             time,
           LrgWorld3D         *world)
{
	LrgEntity3D  *what = lrg_world3d_find_body_entity (world, body);
	LrgComponent *pane = what != NULL ? lrg_entity3d_get_component (what, LRG_TYPE_AIR_PANE_COMPONENT) : NULL;

	if (pane != NULL)
		lrg_entity3d_remove_component (what, pane);
	else if (what != NULL)
		(void) lrg_world3d_remove_entity (world, what);
}

static void
count_broke (LrgAirPaneComponent *pane,
             gdouble              pressure,
             guint               *n)
{
	*n += 1;
}

/* A pane or a board that is gone when the shot has been heard of. */
static void
test_gone (void)
{
	static const gchar *text =
		"type: level\nname: gone\ndefault_view: 3d\nmaterials: {breaking: on, ballistics: on}\nnodes:\n"
		"  - {name: Pane, transform: {location: [0, 1, -3]}, visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 1, size_z: 0.02}},\n"
		"     physics: {body: static, shapes: [{kind: box, half_extents: [0.5, 0.5, 0.01]}]},\n"
		"     components: [{type: air-surface3d, props: {material: glass}}, {type: air-pane3d, props: {size-x: 1, size-y: 1, size-z: 0.02}}]}\n"
		"  - {name: Board, transform: {location: [0, 1, -5]}, visual: {kind: primitive, primitive: cube, params: {size_x: 2, size_y: 1.5, size_z: 0.012}},\n"
		"     physics: {body: static, shapes: [{kind: box, half_extents: [1, 0.75, 0.006]}]}, components: [{type: failure-panel3d, props: {made-of: pine}}]}\n"
		"  - {name: Gun, transform: {location: [0, 1, 0]}, components: [{type: air-gun3d, props: {profile: pistol-9mm, max-casings: 0}}]}\n";
	g_autoptr(LrgLevel)   level = NULL;
	LrgAirGunComponent   *gun;
	Seen                  seen;
	g_autoptr(LrgWorld3D) world = open_level (text, &level, &gun, &seen);
	g_autoptr(LrgComponent) pane = NULL;
	guint                 broke = 0;
	guint                 i;

	g_set_object (&pane, lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Pane"), LRG_TYPE_AIR_PANE_COMPONENT));
	g_assert_nonnull (pane);
	g_signal_connect (pane, "broke", G_CALLBACK (count_broke), &broke);
	g_signal_connect (gun, "hit", G_CALLBACK (take_away), world);
	fire (world, gun, 0.0f);
	g_assert_cmpuint (seen.hits, >=, 1);
	g_assert_null (lrg_component_get_entity (pane));
	/* what is no pane any more does not break */
	g_assert_cmpuint (broke, ==, 0);
	for (i = 0; i < 3; i++)
		fire (world, gun, 0.0f);
	g_assert_null (lrg_world3d_find_by_name (world, "Pane"));
	g_assert_null (lrg_world3d_find_by_name (world, "Board"));
	g_checksum_free (seen.sum);
}

/* A bullet that turns over on its way is slowed more than one that flies nose first:
 * where it has fallen long before, it hits nothing. */
static void
test_spent (void)
{
	static const gchar *text =
		"type: level\nname: far\ndefault_view: 3d\nmaterials: {ballistics: on}\nnodes:\n"
		"  - {name: Wall, transform: {location: [0, 0, -720]}, physics: {body: static, shapes: [{kind: box, half_extents: [200, 200, 1]}]}}\n"
		"  - {name: Gun, transform: {location: [0, 1, 0]}, components: [{type: air-gun3d, props: {profile: pistol-9mm, max-casings: 0, range: 2000}}]}\n";
	g_autoptr(LrgLevel)       level = NULL;
	LrgAirGunComponent       *gun;
	Seen                      seen;
	g_autoptr(LrgWorld3D)     world = open_level (text, &level, &gun, &seen);
	g_autoptr(LrgShotProfile) smooth = lrg_shot_profile_new_preset ("pistol-9mm");
	guint                     i;

	lrg_shot_profile_set (smooth, "spread", 0.0);
	lrg_shot_profile_set (smooth, "bullet-speed", 360.0);
	lrg_shot_profile_set (smooth, "bullet-reach", 300.0);
	lrg_air_gun_component_set_shot_profile (gun, smooth);
	/* with its spin it comes there */
	fire (world, gun, 0.0f);
	g_assert_cmpuint (seen.hits, ==, 1);
	g_assert_cmpfloat (seen.speeds[0], >, 30.0);
	seen.hits = 0;
	lrg_shot_profile_set (smooth, "barrel-wear", 1.0);
	for (i = 0; i < 8; i++)
		fire (world, gun, 0.0f);
	g_assert_cmpuint (seen.hits, ==, 0);
	g_checksum_free (seen.sum);
}

static void
keep_track (LrgWoundComponent   *who,
            const LrgWoundTrack *track,
            guint                seed,
            LrgWoundTrack       *kept)
{
	*kept = *track;
}

/* Straight, and off a wall first: the same bullet makes a larger and longer hole. */
static void
test_somebody (void)
{
	Street                 street;
	g_autoptr(LrgEntity3D) shooter = lrg_entity3d_new_with_name ("shooter");
	LrgAirGunComponent    *gun = g_object_new (LRG_TYPE_AIR_GUN_COMPONENT, NULL);
	LrgWoundTrack          straight;
	LrgWoundTrack          turned;
	const gfloat           at[3] = { 3.0f, 1.3f, -0.282f };
	const gfloat           turn[3] = { 0.0f, (gfloat) G_PI_2, 0.0f };
	g_autoptr(LrgShotProfile) worn = lrg_shot_profile_new_preset ("rifle-308");
	guint                  i;

	open_street (&street, 1, TRUE);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (street.world)), "ballistics", LRG_SUBSTANCE_SWITCH_ON);
	memset (&straight, 0, sizeof straight);
	memset (&turned, 0, sizeof turned);
	g_object_set (gun, "max-casings", 0, "profile", "rifle-308", NULL);
	lrg_entity3d_add_component (shooter, LRG_COMPONENT (gun));
	lrg_entity3d_set_position (shooter, at);
	lrg_entity3d_set_rotation_euler (shooter, turn);
	lrg_world3d_add_entity (street.world, shooter);
	g_signal_connect (street.who[0], "hit", G_CALLBACK (keep_track), &straight);
	lrg_shot_profile_set (worn, "spread", 0.0);
	lrg_air_gun_component_set_shot_profile (gun, worn);
	g_assert_true (lrg_air_gun_component_fire (gun, 1, 0.0));
	for (i = 0; i < 4; i++)
		lrg_world3d_step (street.world, 1.0f / 60.0f);
	g_assert_cmpuint (street.hits, ==, 1);
	g_assert_cmpfloat (fabsf (straight.lie_in[0]) + fabsf (straight.lie_in[1]) + fabsf (straight.lie_in[2]), ==, 0.0f);
	g_signal_handlers_disconnect_by_func (street.who[0], keep_track, &straight);
	g_signal_connect (street.who[0], "hit", G_CALLBACK (keep_track), &turned);

	/* a barrel that turns nothing, from where the bullet has the way to turn over */
	lrg_shot_profile_set (worn, "barrel-wear", 1.0);
	for (i = 0; i < 40 && !(hypotf (hypotf (turned.lie_in[0], turned.lie_in[1]), turned.lie_in[2]) > 0.004f); i++)
	{
		const gfloat back[3] = { 7.0f + 0.2f * (gfloat) i, 1.3f, -0.282f };
		guint        s;

		lrg_entity3d_set_position (shooter, back);
		lrg_air_gun_component_reload (gun);
		(void) lrg_air_gun_component_fire (gun, 1, 0.0);
		for (s = 0; s < 4; s++)
			lrg_world3d_step (street.world, 1.0f / 60.0f);
	}
	g_test_message ("a hole of %.1f mm and one of %.1f; it lies %.1f mm to each side", 2e3 * straight.hole_in, 2e3 * turned.hole_in,
	                1e3 * hypotf (hypotf (turned.lie_in[0], turned.lie_in[1]), turned.lie_in[2]));
	g_assert_cmpfloat (turned.hole_in, >, 1.2 * straight.hole_in);
	/* saved with it */
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(GBytes) saved = lrg_wound_component_save (street.who[0]);
		g_autoptr(GBytes) again = NULL;

		g_assert_nonnull (saved);
		g_assert_true (lrg_wound_component_load (street.who[0], saved, &error));
		g_assert_no_error (error);
		again = lrg_wound_component_save (street.who[0]);
		g_assert_nonnull (again);
		{
			LrgBleeding         *blood = lrg_wound_component_get_bleeding (street.who[0]);
			const LrgWoundTrack *last = lrg_bleeding_get_track (blood, lrg_bleeding_get_n_wounds (blood) - 1u);

			g_assert_nonnull (last);
			g_assert_cmpfloat (last->lie_in[1], ==, turned.lie_in[1]);
			g_assert_cmpfloat (last->hole_in, ==, turned.hole_in);
		}
	}
	g_object_unref (gun);
	close_street (&street);
}

/* ---- what is no bullet ---- */

/* A ball of 4 cm that is thrown at a floor, by the solver of bodies with the part "friction"
 * and by the law of glancing: where they meet they have to say the same. */
static void
test_border (void)
{
	static const struct { const gchar *ball; const gchar *floor; } pairs[] = { { "granite", "granite" }, { "mild-steel", "concrete" }, { "oak", "granite" } };
	static const gdouble speeds[] = { 2.0, 6.0 };
	guint                p;
	guint                v;

	for (p = 0; p < G_N_ELEMENTS (pairs); p++)
		for (v = 0; v < G_N_ELEMENTS (speeds); v++)
		{
			g_autofree gchar *text = g_strdup_printf (
				"type: level\nname: floor\ndefault_view: 3d\nmaterials: {friction: on, weight: on}\nnodes:\n"
				"  - {name: Floor, transform: {location: [0, -0.5, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 20, size_y: 1, size_z: 20}},\n"
				"     physics: {body: static, shapes: [{kind: box, half_extents: [10, 0.5, 10]}]}, components: [{type: weight3d, props: {made-of: %s}}]}\n"
				"  - {name: Ball, transform: {location: [0, 0.1, 0]}, visual: {kind: primitive, primitive: sphere, params: {radius: 0.02}},\n"
				"     physics: {body: dynamic, shapes: [{kind: sphere, radius: 0.02}]}, components: [{type: weight3d, props: {made-of: %s}}]}\n"
				"  - {name: Gun, transform: {location: [0, 5, 0]}, components: [{type: air-gun3d, props: {profile: pistol-9mm}}]}\n", pairs[p].floor, pairs[p].ball);
			const gfloat          throws[3] = { (gfloat) (speeds[v] * cos (0.6)), (gfloat) (-speeds[v] * sin (0.6)), 0.0f };
			g_autoptr(LrgLevel)   level = NULL;
			LrgAirGunComponent   *gun;
			Seen                  seen;
			g_autoptr(LrgWorld3D) world = open_level (text, &level, &gun, &seen);
			LrgEntity3D          *ball = lrg_world3d_find_by_name (world, "Ball");
			LrgRigidBodyComponent *body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (ball, LRG_TYPE_RIGID_BODY_COMPONENT));
			const gfloat          above[3] = { 0.0f, 0.021f, 0.0f };
			gfloat                after[3] = { 0.0f, 0.0f, 0.0f };
			LrgGlanceCase         about;
			LrgGlance             glance;
			LrgLoad               load;
			gfloat                still[3] = { 0.0f, 0.0f, 0.0f };
			LrgDynamicsWorld     *physics = lrg_world3d_ensure_physics (world);
			const guint           id = lrg_rigid_body_component_get_body_id (body);
			const gfloat          turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
			guint                 i;

			g_assert_true (lrg_dynamics_world_set_pose (physics, id, above, turn, NULL));
			g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, id, throws, NULL));
			g_assert_true (lrg_dynamics_world_set_angular_velocity (physics, id, still, NULL));
			for (i = 0; i < 40 && !(after[1] > 0.0f); i++)
			{
				lrg_world3d_step (world, 1.0f / 480.0f);
				g_assert_true (lrg_dynamics_world_get_linear_velocity (physics, id, after, NULL));
			}
			lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, lrg_substance_ask (lrg_substance_library_get (lrg_substance_library_get_default (), pairs[p].ball, NULL), "density", NAN, NAN, NAN) * 4.0 / 3.0 * G_PI * 8e-6,
			                          0.04, speeds[v], 0.0);
			load.length = 0.04;
			load.angle = G_PI_2 - 0.6;
			g_assert_true (lrg_glance_case_init (&about, &load, pairs[p].ball, pairs[p].floor, 0.0));
			g_assert_true (lrg_glance_case_strike (&about, &glance));
			g_test_message ("%s on %s at %.0f m/s: the solver %.2f along, %.2f up; the law %.2f along, %.2f up (way %d)", pairs[p].ball, pairs[p].floor, speeds[v], after[0], after[1],
			                glance.speed * cos (glance.rise), glance.speed * sin (glance.rise), glance.way);
			g_assert_cmpfloat (fabs (after[0] - glance.speed * cos (glance.rise)), <, 0.12 * speeds[v]);
			g_assert_cmpfloat (fabs (after[1] - glance.speed * sin (glance.rise)), <, 0.12 * speeds[v]);
			g_checksum_free (seen.sum);
		}
}

/* A splinter of steel flat along a plate, a pebble on a pond, an arrow on sand. */
static void
test_others (void)
{
	static const struct
	{
		const gchar *what;
		const gchar *on;
		gdouble      mass, diameter, length, speed, flat, steep;
		LrgGlanceWay way;
	} rows[] = {
		{ "mild-steel", "mild-steel", 0.5e-3, 3e-3, 9e-3, 200.0, 10.0, 0.0, LRG_GLANCE_WAY_SPRING },
		{ "granite", "water", 0.09, 0.04, 0.04, 12.0, 6.0, 40.0, LRG_GLANCE_WAY_SKIM },
		{ "window-glass", "concrete", 2e-3, 8e-3, 16e-3, 30.0, 15.0, 0.0, LRG_GLANCE_WAY_PLOUGH },
		{ "oak", "sand", 0.03, 8e-3, 0.7, 50.0, 3.0, 60.0, LRG_GLANCE_WAY_PLOUGH }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		const gdouble up[3] = { 0.0, 1.0, 0.0 };
		gdouble       way[3] = { cos (rows[i].flat * G_PI / 180.0), -sin (rows[i].flat * G_PI / 180.0), 0.0 };
		LrgGlanceCase about;
		LrgGlance     glance;
		LrgFlight     flight;
		LrgLoad       load;

		lrg_load_init_projectile (&load, LRG_LOAD_NOSE_FLAT, rows[i].mass, rows[i].diameter, rows[i].speed, 0.0);
		load.length = rows[i].length;
		g_assert_true (lrg_glance_case_init (&about, &load, rows[i].what, rows[i].on, 0.0));
		about.gravity = 9.81;
		lrg_flight_init (&flight, &load, way, 0.0, 0.0, NULL, 4);
		g_assert_true (lrg_flight_glance (&flight, &about, up, &glance, NULL));
		g_test_message ("%s off %s: comes at %.0f degrees, leaves at %.1f with %.2f of its speed, %.1f mm deep, turns %.0f a second (way %d)", rows[i].what, rows[i].on, rows[i].flat,
		                glance.rise * 180.0 / G_PI, glance.speed / rows[i].speed, 1e3 * glance.depth, lrg_flight_get_turning (&flight) / (2.0 * G_PI), glance.way);
		g_assert_cmpint (glance.way, ==, rows[i].way);
		g_assert_cmpfloat (flight.way[1], >, 0.0);
		if (rows[i].steep > 0.0)
		{
			about.load = load;
			about.load.angle = G_PI_2 - rows[i].steep * G_PI / 180.0;
			g_assert_false (lrg_glance_case_strike (&about, &glance));
		}
	}
}

/* Nonsense comes out as something finite. */
static void
test_odd (void)
{
	static const gdouble odd[] = { NAN, INFINITY, -1.0, 0.0, 1e300 };
	guint                i;
	guint                k;

	for (i = 0; i < G_N_ELEMENTS (odd); i++)
		for (k = 0; k < 6; k++)
		{
			const gdouble    way[3] = { k == 5 ? odd[i] : 0.3, -0.4, 0.0 };
			const gdouble    up[3] = { 0.0, 1.0, 0.0 };
			LrgGlanceCase    about;
			LrgGlance        glance;
			LrgFlight        flight;
			LrgFlightMeeting meeting;
			LrgLoad          load;

			lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, k == 0 ? odd[i] : 0.008, k == 1 ? odd[i] : 0.009, k == 2 ? odd[i] : 300.0, k == 3 ? odd[i] : 1e8);
			load.length = k == 4 ? odd[i] : 0.015;
			lrg_flight_init (&flight, &load, way, 0.25, 0.0, NULL, 2);
			(void) lrg_flight_advance (&flight, 3.0, 400.0, LRG_FLIGHT_AIR, NULL);
			g_assert_true (isfinite (flight.load.speed) && isfinite (lrg_flight_get_yaw (&flight)));
			(void) lrg_glance_case_init (&about, &load, NULL, "concrete", 0.0);
			(void) lrg_flight_glance (&flight, &about, up, &glance, NULL);
			g_assert_true (isfinite (glance.speed) && isfinite (glance.energy_face) && isfinite (flight.way[0]) && isfinite (flight.load.speed));
			memset (&meeting, 0, sizeof meeting);
			meeting.density = 500.0;
			meeting.path = 0.01;
			meeting.normal[1] = 1.0;
			meeting.speed_in = 200.0;
			meeting.speed_out = 100.0;
			lrg_flight_disturb (&flight, &meeting, NULL);
			g_assert_true (isfinite (flight.way[0] + flight.axis[1] + flight.momentum[2]));
		}
}

/* It swells and fades twice in each turn, as fast as it is told to. */
static void
test_whine (void)
{
	static const gdouble turns[] = { 40.0, 160.0 };
	LrgImpact            blow;
	guint                t;

	lrg_impact_init (&blow, LRG_IMPACT_BODY_BULLET, LRG_IMPACT_MATERIAL_LEAD, LRG_IMPACT_MATERIAL_CONCRETE);
	blow.mass = 0.008;
	blow.size = 0.009;
	blow.length = 0.015;
	blow.speed = 300.0;
	blow.seed = 3;
	for (t = 0; t < G_N_ELEMENTS (turns); t++)
	{
		guint              n = 0;
		g_autofree gfloat *samples = lrg_impact_make_whine (&blow, 250.0, 2.0 * G_PI * turns[t], &n);
		gdouble            best = 0.0;
		guint              found = 0;
		guint              f;

		g_assert_cmpuint (n, >, 9600);
		/* the loudest beat of its power over the first fifth of a second */
		for (f = 30; f <= 500; f += 5)
		{
			gdouble a = 0.0;
			gdouble b = 0.0;
			guint   i;

			for (i = 0; i < 9600; i++)
			{
				const gdouble power = samples[i] * samples[i] * (0.5 - 0.5 * cos (2.0 * G_PI * i / 9600.0));

				g_assert_true (isfinite (samples[i]));
				a += power * cos (2.0 * G_PI * f * i / LRG_AIR_PULSE_RATE);
				b += power * sin (2.0 * G_PI * f * i / LRG_AIR_PULSE_RATE);
			}
			if (hypot (a, b) > best)
			{
				best = hypot (a, b);
				found = f;
			}
		}
		g_test_message ("%.0f turns a second: it beats %u times", turns[t], found);
		/* in that time the air takes a seventh of its speed and of its turning */
		g_assert_cmpfloat (fabs (found - 2.0 * 0.86 * turns[t]), <, 0.2 * turns[t]);
	}
}

/* ---- laws of a game ---- */

static gboolean
always_back (const LrgGlanceCase *about,
             LrgGlance           *glance,
             gpointer             user_data)
{
	guint *asked = user_data;

	(*asked)++;
	/* twice as fast as it came, which nobody lets it be */
	glance->way = LRG_GLANCE_WAY_SPRING;
	glance->rise = 1.0;
	glance->speed = 2.0 * about->load.speed;
	return TRUE;
}

static gboolean
turn_round (LrgFlight              *self,
            const LrgFlightMeeting *meeting,
            const LrgBallistics    *rules,
            gpointer                user_data)
{
	guint k;

	for (k = 0; k < 3; k++)
		self->axis[k] = -self->way[k];
	(*(guint *) user_data)++;
	return TRUE;
}

static void
test_laws (void)
{
	guint         asked = 0;
	guint         turned = 0;
	LrgGlanceCase about;
	LrgGlance     glance;
	LrgLoad       load;

	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.008, 0.009, 360.0, 100e6);
	load.angle = 0.0;
	g_assert_true (lrg_glance_case_init (&about, &load, NULL, "pine", 0.0));
	g_assert_false (lrg_glance_case_init (&about, &load, NULL, "no such thing", 0.0));
	g_assert_false (lrg_glance_case_init (&about, &load, "no such thing", "pine", 0.0));
	g_assert_true (lrg_glance_case_init (&about, &load, "granite", "pine", 0.0));
	g_assert_cmpfloat (lrg_glance_case_get_resistance (&about), >, 1e7);
	g_assert_false (lrg_glance_case_strike (&about, &glance));
	g_assert_cmpfloat_with_epsilon (glance.energy_face, 0.5 * 0.008 * 360.0 * 360.0, 1e-6);

	lrg_glance_register ("back", always_back, &asked, NULL);
	{
		g_auto(GStrv) names = lrg_glance_list ();

		g_assert_cmpstr (names[0], ==, "back");
		g_assert_cmpstr (names[1], ==, "groove");
		g_assert_null (names[2]);
	}
	g_assert_true (lrg_glance_case_strike (&about, &glance));
	g_assert_cmpuint (asked, ==, 1);
	g_assert_cmpfloat (glance.speed, <=, 360.0);
	g_assert_cmpfloat (glance.energy_out, <=, glance.energy_in);
	g_assert_true (lrg_glance_unregister ("back"));
	g_assert_false (lrg_glance_unregister ("back"));
	g_assert_false (lrg_glance_case_strike (&about, &glance));

	{
		const gdouble ahead[3] = { 0.0, 0.0, -1.0 };
		LrgFlight     one;
		LrgFlight    *other;

		lrg_flight_init (&one, &load, ahead, 0.25, 0.0, NULL, 1);
		other = lrg_flight_copy (&one);
		g_assert_cmpmem (other, sizeof *other, &one, sizeof one);
		lrg_flight_free (other);
		lrg_flight_free (NULL);
	}
	lrg_flight_register_disturbance ("round", turn_round, &turned, NULL);
	{
		const gdouble    ahead[3] = { 0.0, 0.0, -1.0 };
		g_auto(GStrv)    names = lrg_flight_list_disturbances ();
		LrgFlightMeeting meeting;
		LrgFlight        flight;

		g_assert_cmpstr (names[0], ==, "round");
		g_assert_cmpstr (names[1], ==, "pushed-aside");
		memset (&meeting, 0, sizeof meeting);
		meeting.density = 500.0;
		meeting.path = 0.01;
		meeting.normal[2] = 1.0;
		meeting.speed_in = 360.0;
		meeting.speed_out = 300.0;
		lrg_flight_init (&flight, &load, ahead, 0.25, 0.0, NULL, 1);
		lrg_flight_disturb (&flight, &meeting, NULL);
		g_assert_cmpuint (turned, ==, 1);
		g_assert_cmpfloat (lrg_flight_get_yaw (&flight), >, 3.0);
		g_assert_cmpfloat (flight.load.speed, ==, 300.0);
	}
	g_assert_true (lrg_flight_unregister_disturbance ("round"));
}

static void
test_rules (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgBallistics) off = lrg_ballistics_new_for (G_OBJECT (world));
	g_autoptr(LrgBallistics) on = NULL;
	g_autoptr(LrgBallistics) held = NULL;
	g_auto(GStrv)            names = lrg_substance_part_list_settings ("ballistics");
	g_autofree gchar        *cost = lrg_substance_part_describe_cost ("ballistics");
	guint                    i;

	g_assert_false (lrg_ballistics_is_on (NULL));
	g_assert_false (lrg_ballistics_is_on (off));
	g_assert_nonnull (cost);
	g_assert_cmpfloat (lrg_ballistics_get_constant (NULL, "stability"), ==, 30.0);
	g_assert_true (isnan (lrg_ballistics_get_constant (NULL, "no such")));
	g_assert_cmpuint (g_strv_length (names), >=, 20);
	for (i = 0; names[i] != NULL; i++)
	{
		g_autofree gchar *words = lrg_substance_part_describe ("ballistics", names[i]);

		g_assert_nonnull (words);
		g_assert_true (isfinite (lrg_ballistics_get_constant (off, names[i])));
	}
	(void) lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (world)), "ballistics: {factor: 2, bounces: 1, scatter: 99}", NULL);
	on = lrg_ballistics_new_for (G_OBJECT (world));
	held = lrg_ballistics_ref (on);
	g_assert_true (lrg_ballistics_is_on (held));
	{
		/* one of them may go first */
		LrgBallistics *mine = lrg_ballistics_ref (on);

		lrg_ballistics_unref (mine);
		lrg_ballistics_unref (NULL);
	}
	g_assert_cmpfloat (lrg_ballistics_get_constant (on, "factor"), ==, 2.0);
	g_assert_cmpfloat (lrg_ballistics_get_constant (on, "bounces"), ==, 1.0);
	/* no more than it can be */
	g_assert_cmpfloat (lrg_ballistics_get_constant (on, "scatter"), ==, 1.0);
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	make_files ();
	g_test_add_func ("/ballistics-level/rules", test_rules);
	g_test_add_func ("/ballistics-level/laws", test_laws);
	g_test_add_func ("/ballistics-level/worn", test_worn);
	g_test_add_func ("/ballistics-level/floor", test_floor);
	g_test_add_func ("/ballistics-level/fragments", test_fragments);
	g_test_add_func ("/ballistics-level/water", test_water);
	g_test_add_func ("/ballistics-level/gone", test_gone);
	g_test_add_func ("/ballistics-level/spent", test_spent);
	g_test_add_func ("/ballistics-level/somebody", test_somebody);
	g_test_add_func ("/ballistics-level/border", test_border);
	g_test_add_func ("/ballistics-level/others", test_others);
	g_test_add_func ("/ballistics-level/odd", test_odd);
	g_test_add_func ("/ballistics-level/whine", test_whine);
	result = g_test_run ();
	drop_files ();
	return result;
}
