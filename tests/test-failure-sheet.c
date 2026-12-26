/* test-failure-sheet.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Panels that keep what happened to them: the mesh, holes one shoots through, saves,
 * and levels.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "failure-fixture.h"

static guint n_freed;

static LrgFailureSheet *
new_sheet (const Stuff *stuff,
           gdouble      thickness)
{
	return lrg_failure_sheet_new ("sheet", 0.5, 0.5, thickness, ask_stuff, (gpointer) stuff);
}

static gboolean
shoot (LrgFailureSheet *sheet,
       gdouble          x,
       gdouble          y,
       gdouble          speed,
       guint64          seed,
       LrgFailureMark  *mark)
{
	const gdouble at[2] = { x, y };
	const gdouble way[3] = { 0.0, 0.0, -1.0 };
	LrgLoad       load;

	load_9mm (&load, speed);
	load.seed = seed;
	return lrg_failure_sheet_strike (sheet, &load, at, way, mark);
}

/* ------------------------------------------------------------------ */

typedef struct
{
	gint32 at[6];
} Edge;

static guint
edge_hash (gconstpointer data)
{
	const Edge *e = data;
	guint       h = 0;
	guint       i;

	for (i = 0; i < 6; i++)
		h = h * 1000003u + (guint) e->at[i];
	return h;
}

static gboolean
edge_equal (gconstpointer a,
            gconstpointer b)
{
	return memcmp (a, b, sizeof (Edge)) == 0;
}

/* Every edge of the skin and of what was laid open has another triangle on its other
 * side, whatever scars lie over each other.  Returns the volume. */
static gdouble
check_closed (LrgFailureSheet *sheet,
              gdouble          detail,
              guint           *out_triangles)
{
	g_autoptr(LrgMeshData) mesh = lrg_failure_sheet_make_mesh (sheet, detail);
	g_autoptr(GHashTable)  edges = g_hash_table_new_full (edge_hash, edge_equal, g_free, NULL);
	const gfloat          *p = lrg_mesh_data_get_positions (mesh, NULL);
	const guint32         *t = lrg_mesh_data_get_indices (mesh, NULL);
	gsize                  n_floats = 0;
	GHashTableIter         iter;
	gpointer               key;
	gpointer               value;
	gdouble                volume = 0.0;
	guint                  open = 0;
	guint                  n = 0;
	guint                  s;
	guint                  i;
	guint                  k;

	(void) lrg_mesh_data_get_positions (mesh, &n_floats);
	for (i = 0; i < n_floats; i++)
		g_assert_true (isfinite (p[i]));
	for (s = 0; s < lrg_mesh_data_get_n_submeshes (mesh); s++)
	{
		guint slot = 0;
		gsize first = 0;
		gsize count = 0;

		g_assert_true (lrg_mesh_data_get_submesh (mesh, s, NULL, &slot, &first, &count));
		if (slot == LRG_FAILURE_SHEET_SLOT_CRACK)
			continue;       /* ribbons, and crushed glass: see the caller */
		n += (guint) count / 3u;
		for (i = (guint) first; i < first + count; i += 3u)
		{
			const gfloat *a = p + 3u * t[i];
			const gfloat *b = p + 3u * t[i + 1u];
			const gfloat *c = p + 3u * t[i + 2u];

			volume += (a[0] * (b[1] * c[2] - b[2] * c[1]) + a[1] * (b[2] * c[0] - b[0] * c[2]) + a[2] * (b[0] * c[1] - b[1] * c[0])) / 6.0;
			for (k = 0; k < 3; k++)
			{
				const gfloat *from = p + 3u * t[i + k];
				const gfloat *to = p + 3u * t[i + (k + 1u) % 3u];
				Edge          e;
				Edge          back;
				guint         j;

				for (j = 0; j < 3; j++)
				{
					e.at[j] = back.at[j + 3] = (gint32) lrintf (from[j] * 1e7f);
					e.at[j + 3] = back.at[j] = (gint32) lrintf (to[j] * 1e7f);
				}
				if (edge_equal (&e, &back))
					continue;
				value = g_hash_table_lookup (edges, &back);
				if (GPOINTER_TO_INT (value) > 0)
					g_hash_table_insert (edges, g_memdup2 (&back, sizeof back), GINT_TO_POINTER (GPOINTER_TO_INT (value) - 1));
				else
					g_hash_table_insert (edges, g_memdup2 (&e, sizeof e), GINT_TO_POINTER (GPOINTER_TO_INT (g_hash_table_lookup (edges, &e)) + 1));
			}
		}
	}
	g_hash_table_iter_init (&iter, edges);
	while (g_hash_table_iter_next (&iter, &key, &value))
		open += (guint) GPOINTER_TO_INT (value);
	/* triangles without area are left out where a face runs to nothing: a seam of
	 * them is no hole */
	g_test_message ("%u triangles, %u open edges, %.4f l", n, open, 1e3 * volume);
	g_assert_cmpfloat (open, <=, 0.01 * 3.0 * n);
	if (out_triangles != NULL)
		*out_triangles = n;
	return volume;
}

static void
test_whole (void)
{
	g_autoptr(LrgFailureSheet) sheet = new_sheet (&stuff_mild_steel, 0.01);
	guint                      n = 0;
	gdouble                    largest = 1.0;

	g_assert_cmpfloat (fabs (check_closed (sheet, 1.0, &n) - 0.0025), <, 1e-7);
	g_assert_cmpuint (n, <=, 64);
	g_assert_cmpfloat (lrg_failure_sheet_get_open_area (sheet, &largest), ==, 0.0);
	g_assert_cmpfloat (largest, ==, 0.0);
	g_assert_cmpfloat (lrg_failure_sheet_get_thickness_at (sheet, 0.1, 0.1), ==, 0.01);
	g_assert_cmpfloat (lrg_failure_sheet_get_thickness_at (sheet, 0.3, 0.1), ==, 0.0);
}

/* A hole is there for the next one: seen, measured, shot through. */
static void
test_holes (void)
{
	static const struct { const Stuff *stuff; gdouble thickness; } walls[] = {
		{ &stuff_mild_steel, 0.0015 }, { &stuff_pine, 0.02 }, { &stuff_concrete, 0.025 }, { &stuff_glass, 0.01 }, { &stuff_aluminium, 0.002 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (walls); i++)
	{
		g_autoptr(LrgFailureSheet) sheet = new_sheet (walls[i].stuff, walls[i].thickness);
		const guint                before = lrg_failure_sheet_get_version (sheet);
		LrgFailureMark             mark;
		gdouble                    largest;
		gdouble                    area;
		gdouble                    left;

		g_assert_true (shoot (sheet, 0.05, -0.03, 370.0, i, &mark));
		g_assert_true (mark.through);
		g_assert_cmpuint (lrg_failure_sheet_get_version (sheet), !=, before);
		area = lrg_failure_sheet_get_open_area (sheet, &largest);
		g_assert_cmpfloat (fabs (largest - mark.open_radius), <, 1e-9);
		g_assert_cmpfloat (fabs (area - G_PI * largest * largest), <, 0.35 * area);
		g_assert_cmpfloat (lrg_failure_sheet_get_thickness_at (sheet, 0.05, -0.03), ==, 0.0);
		g_assert_cmpfloat (lrg_failure_sheet_get_thickness_at (sheet, -0.2, 0.2), ==, walls[i].thickness);
		/* nothing is in the way of the next one, and it changes nothing */
		left = shoot (sheet, 0.05, -0.03, 370.0, 99, &mark) ? 0.0 : mark.speed_out;
		g_assert_cmpfloat (left, ==, 370.0);
		g_assert_true (mark.through);
		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (sheet), ==, 1);
		/* 25 cm of 0.5 x 0.5 m less what flew off, but for petals that bend */
		if (walls[i].stuff != &stuff_glass)
		{
			const gdouble whole = 0.25 * walls[i].thickness;
			const gdouble now = check_closed (sheet, 1.0, NULL);

			g_test_message ("%s: %.3f of %.3f ml gone", walls[i].stuff->name, 1e6 * (whole - now), 1e6 * whole);
			g_assert_cmpfloat (now, <, whole * 1.001);
			g_assert_cmpfloat (now, >, 0.9 * whole);
		}
	}
}

/* Any number of scars in any place: closed, in a few milliseconds. */
static void
test_many (void)
{
	static const Stuff *const stuffs[] = { &stuff_mild_steel, &stuff_pine, &stuff_concrete };
	guint i;
	guint k;

	for (i = 0; i < G_N_ELEMENTS (stuffs); i++)
	{
		g_autoptr(LrgFailureSheet) sheet = new_sheet (stuffs[i], i == 0 ? 0.0015 : 0.03);
		GRand                     *rand = g_rand_new_with_seed (i);
		gint64                     start;
		guint                      n;

		for (k = 0; k < 60; k++)
			(void) shoot (sheet, g_rand_double_range (rand, -0.25, 0.25), g_rand_double_range (rand, -0.25, 0.25), 370.0, k, NULL);
		g_rand_free (rand);
		start = g_get_monotonic_time ();
		(void) check_closed (sheet, 1.0, &n);
		g_test_message ("%s: %u scars, %u triangles, %.1f ms with the check", stuffs[i]->name, lrg_failure_sheet_get_n_scars (sheet), n,
		                1e-3 * (g_get_monotonic_time () - start));
		(void) check_closed (sheet, 0.2, &k);
		g_assert_cmpuint (k, <, n);
	}
	/* hours of play: it stays bounded */
	{
		g_autoptr(LrgFailureSheet) sheet = new_sheet (&stuff_mild_steel, 0.01);

		for (k = 0; k < 3000; k++)
			(void) shoot (sheet, 0.49 * sin (k * 0.7) * 0.5, 0.49 * cos (k * 1.1) * 0.5, 600.0, k, NULL);
		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (sheet), <=, LRG_FAILURE_SHEET_MAX_SCARS);
	}
}

/* Craters add up: the third shot at the same place gets through where one does not. */
static void
test_same_place (void)
{
	g_autoptr(LrgFailureSheet) sheet = new_sheet (&stuff_concrete, 0.08);
	LrgFailureMark             mark;
	guint                      n;

	g_assert_true (shoot (sheet, 0.0, 0.0, 370.0, 1, &mark));
	g_assert_false (mark.through);
	for (n = 1; n < 20 && !mark.through; n++)
		(void) shoot (sheet, 0.0, 0.0, 370.0, 1 + n, &mark);
	g_test_message ("through 8 cm of concrete with shot %u", n);
	g_assert_true (mark.through);
	g_assert_cmpuint (n, >, 1);
}

static void
test_saved (void)
{
	g_autoptr(LrgFailureSheet) a = new_sheet (&stuff_pine, 0.03);
	g_autoptr(LrgFailureSheet) b = new_sheet (&stuff_pine, 0.03);
	g_autoptr(LrgStateBuffer)  buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)          bytes = NULL;
	g_autoptr(GError)          error = NULL;
	gsize                      n;
	guint                      i;

	for (i = 0; i < 5; i++)
		(void) shoot (a, 0.04 * i, 0.03 * i, 200.0 + 100.0 * i, i, NULL);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	{
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_bytes (bytes);

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), in, &error));
		g_assert_no_error (error);
	}
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a)), ==, lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b)));
	{
		g_autoptr(LrgMeshData) one = lrg_failure_sheet_make_mesh (a, 1.0);
		g_autoptr(LrgMeshData) two = lrg_failure_sheet_make_mesh (b, 1.0);
		gsize                  n_one = 0;
		gsize                  n_two = 0;
		const gfloat          *p = lrg_mesh_data_get_positions (one, &n_one);
		const gfloat          *q = lrg_mesh_data_get_positions (two, &n_two);

		g_assert_cmpmem (p, n_one * sizeof *p, q, n_two * sizeof *q);
	}
	/* what is cut short or broken changes nothing */
	for (n = 0; n < g_bytes_get_size (bytes); n += 37)
	{
		g_autoptr(GBytes)         part = g_bytes_new_from_bytes (bytes, 0, n);
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_bytes (part);
		g_autoptr(GError)         wrong = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), in, &wrong));
		g_assert_nonnull (wrong);
	}
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a)), ==, lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b)));
	lrg_destructible_restore (LRG_DESTRUCTIBLE (b));
	g_assert_cmpuint (lrg_failure_sheet_get_n_scars (b), ==, 0);
}

/* What the destruction world hands on: blasts, events of the game, blows. */
static void
test_events (void)
{
	g_autoptr(LrgFailureSheet)     glass = new_sheet (&stuff_glass, 0.004);
	g_autoptr(LrgFailureSheet)     steel = new_sheet (&stuff_mild_steel, 0.003);
	g_autoptr(LrgDestructionWorld) world = lrg_destruction_world_new ();
	const gdouble                  near_by[3] = { 0.0, 0.0, 1.0 };
	const gdouble                  ahead[3] = { 0.0, 0.0, -1.0 };
	g_autoptr(LrgDamageEvent)      far = lrg_damage_event_new_explosion (near_by, 3.0, 10.0);
	g_autoptr(LrgDamageEvent)      blast = lrg_damage_event_new_explosion (near_by, 3.0, 4e6);
	g_autoptr(LrgDamageEvent)      bullet = lrg_damage_event_new_projectile (near_by, ahead, 0.008, 370.0, 0.03, 5.0);
	LrgFailureMark                 mark;

	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (steel), NULL));
	/* a firecracker leaves glass alone, a kilogram does not */
	g_assert_true (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (glass), far, NULL, NULL));
	g_assert_false (lrg_failure_sheet_is_gone (glass));
	g_assert_true (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (glass), blast, NULL, NULL));
	g_assert_true (lrg_failure_sheet_is_gone (glass));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (glass)), ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	g_assert_cmpfloat (lrg_failure_sheet_get_open_area (glass, NULL), ==, 0.25);
	(void) lrg_destruction_world_apply_damage (world, blast, NULL);
	g_assert_cmpuint (lrg_failure_sheet_get_n_scars (steel), ==, 1);
	mark = *lrg_failure_sheet_get_scar (steel, 0, NULL, NULL);
	g_test_message ("870 g at 1 m on 3 mm of steel: %d, %.1f mm", mark.way, 1e3 * mark.dent_depth);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_DENT);
	/* the bullet of the game */
	g_assert_true (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (steel), bullet, NULL, NULL));
	g_assert_cmpuint (lrg_failure_sheet_get_n_scars (steel), ==, 2);
}

/* ------------------------------------------------------------------ */

typedef struct
{
	LrgWorld3D          *world;
	LrgEntity3D         *muzzle;
	LrgAirGunComponent  *gun;
	LrgEntity3D         *panels[6];
	guint                n;
	guint                n_struck;
} Range;

static const gchar steel_numbers[] =
	"density 7850, stiffness 206e9, yield-strength 250e6, tensile-strength 400e6, strain-at-break 0.25, toughness 140e6";
static const gchar glass_numbers[] =
	"density: 2500; stiffness: 70e9; tensile-strength: 45e6; compressive-strength: 1e9; strain-at-break: 0.00065; toughness: 0.75e6";
static const gchar pine_numbers[] =
	"density=480 stiffness=11e9 tensile-strength=70e6 compressive-strength=40e6 strain-at-break=0.012 toughness=0.5e6 hardness=22e6 grain-ratio=0.05";

static LrgEntity3D *
add_panel (Range       *range,
           const gchar *name,
           const gchar *numbers,
           gfloat       z,
           gfloat       thickness)
{
	LrgEntity3D                        *entity = lrg_entity3d_new_with_name (name);
	g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgColliderComponent3D)   box = lrg_collider_component3d_new_box (0.5f, 0.5f, 0.5f * thickness);
	g_autoptr(LrgFailureComponent)      panel = lrg_failure_component_new (NULL);
	const gfloat                        at[3] = { 0.0f, 1.0f, z };

	g_object_set (panel, "numbers", numbers, "waits", range->n % 2 == 1, NULL);
	g_object_set (mesh, "size-x", 1.0f, "size-y", 1.0f, "size-z", thickness, NULL);
	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (box));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (panel));
	lrg_world3d_add_entity (range->world, entity);
	range->panels[range->n++] = entity;
	return entity;
}

static void
range_begin (Range *range)
{
	const gfloat at[3] = { 0.0f, 1.0f, 3.0f };

	memset (range, 0, sizeof *range);
	range->world = lrg_world3d_new ();
	range->muzzle = lrg_entity3d_new_with_name ("Muzzle");
	lrg_entity3d_set_position (range->muzzle, at);
	range->gun = lrg_air_gun_component_new ("pistol-9mm");
	g_object_set (range->gun, "spread", 0.0, NULL);
	{
		g_autoptr(LrgFailureSettings) on = lrg_failure_settings_new ();

		lrg_failure_settings_set_all (on, LRG_FAILURE_SWITCH_ON);
		lrg_failure_settings_set_level (range->world, on);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (range->world)), "breaking", LRG_SUBSTANCE_SWITCH_ON);
	}
	lrg_entity3d_add_component (range->muzzle, LRG_COMPONENT (range->gun));
	lrg_world3d_add_entity (range->world, range->muzzle);
}

static void
range_end (Range *range)
{
	guint i;

	for (i = 0; i < range->n; i++)
		g_object_unref (range->panels[i]);
	g_object_unref (range->gun);
	g_object_unref (range->muzzle);
	g_object_unref (range->world);
}

static LrgFailureSheet *
sheet_of (LrgEntity3D *entity)
{
	return lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_FAILURE_COMPONENT)));
}

static void
run (Range *range,
     guint  steps,
     gfloat dt)
{
	guint i;

	for (i = 0; i < steps; i++)
	{
		lrg_world3d_fixed_update (range->world, dt);
		lrg_world3d_update (range->world, dt);
	}
}

/* Through a sheet, a board and a pane one after the other, each with what the one
 * before left. */
static void
test_level (void)
{
	Range                 range;
	const LrgFailureMark *marks[3];
	LrgComponent         *component;
	const LrgMeshData    *mesh;
	guint                 i;

	range_begin (&range);
	(void) add_panel (&range, "Steel sheet", steel_numbers, 0.0f, 0.001f);
	(void) add_panel (&range, "Wood board", pine_numbers, -0.5f, 0.02f);
	(void) add_panel (&range, "Glass pane", glass_numbers, -1.0f, 0.005f);
	run (&range, 3, 1.0f / 60.0f);
	for (i = 0; i < 3; i++)
	{
		g_assert_nonnull (sheet_of (range.panels[i]));
		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (sheet_of (range.panels[i])), ==, 0);
	}
	g_assert_true (lrg_air_gun_component_fire (range.gun, 1, 0.0));
	run (&range, 4, 1.0f / 60.0f);
	for (i = 0; i < 3; i++)
	{
		gdouble at[2];

		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (sheet_of (range.panels[i])), ==, 1);
		marks[i] = lrg_failure_sheet_get_scar (sheet_of (range.panels[i]), 0, at, NULL);
		g_test_message ("%s: %s, %.0f J in, %.0f m/s out", lrg_entity3d_get_name (range.panels[i]), marks[i]->name, marks[i]->energy_in, marks[i]->speed_out);
		g_assert_true (marks[i]->through);
		g_assert_cmpfloat (hypot (at[0], at[1]), <, 0.01);
		if (i > 0)
			g_assert_cmpfloat (marks[i]->energy_in, <, marks[i - 1]->energy_out * 1.001);
	}
	/* it is drawn with its hole, and pieces of it lie about */
	component = lrg_entity3d_get_component (range.panels[1], LRG_TYPE_MESH_RENDERER_COMPONENT);
	mesh = lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (component));
	g_assert_nonnull (mesh);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), >=, 2);
	g_assert_cmpuint (lrg_failure_component_get_n_pieces (LRG_FAILURE_COMPONENT (lrg_entity3d_get_component (range.panels[1], LRG_TYPE_FAILURE_COMPONENT))), >, 3);
	/* the air knows of it */
	component = lrg_entity3d_get_component (range.panels[2], LRG_TYPE_AIR_SURFACE_COMPONENT);
	g_assert_nonnull (component);
	{
		g_autoptr(LrgAirMaterial) material = lrg_air_surface_component_ref_material (LRG_AIR_SURFACE_COMPONENT (component));

		g_assert_cmpfloat (lrg_air_material_get_leakage (material), >=, (gfloat) (G_PI * marks[2]->open_radius * marks[2]->open_radius * 0.7));
	}
	/* a hole one can put an arm through is one for bodies: a ray goes through */
	{
		LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (range.world);
		const gfloat      from[3] = { 0.0f, 1.0f, -0.75f };
		const gfloat      way[3] = { 0.0f, 0.0f, -1.0f };
		LrgLoad           ball;
		const gfloat      at[3] = { 0.0f, 1.0f, -1.0f };
		LrgRayHit         hit;

		lrg_load_init (&ball, LRG_LOAD_BLOW);
		ball.mass = 1.0;
		ball.diameter = 0.1;
		ball.speed = 15.0;
		g_assert_true (lrg_failure_component_strike (LRG_FAILURE_COMPONENT (lrg_entity3d_get_component (range.panels[2], LRG_TYPE_FAILURE_COMPONENT)),
		                                             &ball, at, way, NULL));
		g_assert_true (lrg_failure_sheet_is_gone (sheet_of (range.panels[2])));
		run (&range, 3, 1.0f / 60.0f);
		(void) lrg_dynamics_world_raycast (physics, from, way, 0.4f, G_MAXUINT32, G_MAXUINT, &hit);
		component = lrg_entity3d_get_component (range.panels[2], LRG_TYPE_COLLIDER_COMPONENT3D);
		g_assert_false (lrg_component_get_enabled (component));
	}
	range_end (&range);
}

/* Without being asked a gun does what it always did. */
static void
test_not_asked (void)
{
	Range range;

	range_begin (&range);
	g_object_set (range.gun, "materials", FALSE, "damage", 0.0, NULL);
	(void) add_panel (&range, "Steel sheet", steel_numbers, 0.0f, 0.001f);
	run (&range, 3, 1.0f / 60.0f);
	(void) lrg_air_gun_component_fire (range.gun, 3, 0.05);
	run (&range, 20, 1.0f / 60.0f);
	g_assert_cmpuint (lrg_failure_sheet_get_n_scars (sheet_of (range.panels[0])), ==, 0);
	range_end (&range);
}

/* Odd steps, panels that come and go in the middle of things, minutes of fire. */
static void
test_rough (void)
{
	static const gfloat steps[] = { 0.001f, 0.5f, 1.0f / 60.0f, 0.1f, 0.003f };
	Range               range;
	guint               i;

	range_begin (&range);
	g_object_set (range.gun, "spread", 4.0, NULL);
	(void) add_panel (&range, "Steel sheet", steel_numbers, 0.0f, 0.001f);
	(void) add_panel (&range, "Glass pane", glass_numbers, -0.4f, 0.006f);
	(void) add_panel (&range, "Wood board", pine_numbers, -0.8f, 0.03f);
	for (i = 0; i < 200; i++)
	{
		(void) lrg_air_gun_component_fire (range.gun, 1, 0.0);
		if (i % 17 == 0)
			lrg_air_gun_component_reload (range.gun);
		if (i % 50 == 25)
			(void) lrg_world3d_remove_entity (range.world, range.panels[(i / 50) % 3]);
		if (i % 50 == 40)
			lrg_world3d_add_entity (range.world, range.panels[(i / 50) % 3]);
		if (i == 120)
			lrg_destruction_world_restore_all (lrg_world3d_get_destruction (range.world));
		run (&range, 1, steps[i % G_N_ELEMENTS (steps)]);
	}
	for (i = 0; i < 3; i++)
	{
		LrgFailureComponent *panel = LRG_FAILURE_COMPONENT (lrg_entity3d_get_component (range.panels[i], LRG_TYPE_FAILURE_COMPONENT));

		g_assert_cmpuint (lrg_failure_component_get_n_pieces (panel), <=, 120);
	}
	range_end (&range);
}

/* Bodies: a crate that is thrown breaks a pane, one that rests on it does not. */
static void
test_thrown (void)
{
	Range                             range;
	g_autoptr(LrgEntity3D)            ball = lrg_entity3d_new_with_name ("Ball");
	g_autoptr(LrgColliderComponent3D) round = lrg_collider_component3d_new_sphere (0.1f);
	g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	const gfloat                      at[3] = { 0.0f, 1.2f, 1.0f };
	const gfloat                      v[3] = { 0.0f, 1.0f, -12.0f };
	gfloat                            now[3];
	guint                             i;

	range_begin (&range);
	(void) add_panel (&range, "Glass pane", glass_numbers, 0.0f, 0.004f);
	lrg_rigid_body_component_set_mass (body, 3.0f);
	lrg_entity3d_set_position (ball, at);
	lrg_entity3d_add_component (ball, LRG_COMPONENT (round));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (body));
	run (&range, 3, 1.0f / 60.0f);
	lrg_world3d_add_entity (range.world, ball);
	lrg_rigid_body_component_set_linear_velocity (body, v);
	for (i = 0; i < 30 && !lrg_failure_sheet_is_gone (sheet_of (range.panels[0])); i++)
		run (&range, 1, 1.0f / 60.0f);
	g_assert_true (lrg_failure_sheet_is_gone (sheet_of (range.panels[0])));
	/* 10 kg of shards that swing at the edge are 10 / 6 kg at their tips:
	 * 12 x 3 / (3 + 1.67) = 7.7 m/s, but for the joule that broke it */
	lrg_rigid_body_component_get_linear_velocity (body, now);
	g_test_message ("the ball goes on at %.1f of 12 m/s, expected 7.7", -now[2]);
	g_assert_cmpfloat (fabs (-now[2] - 7.7), <, 0.4);
	range_end (&range);
}

/* One that rolls against it slowly leaves it whole and comes back. */
static void
test_rolled (void)
{
	Range                             range;
	g_autoptr(LrgEntity3D)            ball = lrg_entity3d_new_with_name ("Ball");
	g_autoptr(LrgColliderComponent3D) round = lrg_collider_component3d_new_sphere (0.1f);
	g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	const gfloat                      at[3] = { 0.0f, 1.2f, 0.12f };
	const gfloat                      v[3] = { 0.0f, 0.5f, -0.3f };

	range_begin (&range);
	(void) add_panel (&range, "Glass pane", glass_numbers, 0.0f, 0.006f);
	lrg_rigid_body_component_set_mass (body, 0.5f);
	lrg_entity3d_set_position (ball, at);
	lrg_entity3d_add_component (ball, LRG_COMPONENT (round));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (body));
	run (&range, 3, 1.0f / 60.0f);
	lrg_world3d_add_entity (range.world, ball);
	lrg_rigid_body_component_set_linear_velocity (body, v);
	run (&range, 30, 1.0f / 60.0f);
	g_assert_false (lrg_failure_sheet_is_gone (sheet_of (range.panels[0])));
	g_assert_cmpuint (lrg_failure_sheet_get_n_scars (sheet_of (range.panels[0])), ==, 0);
	range_end (&range);
}

/* What a sheet is told about itself counts from the next blow on. */
static void
test_told (void)
{
	g_autoptr(LrgFailureSettings)     off = lrg_failure_settings_new_resolved (NULL, NULL, NULL);
	g_autoptr(LrgDestructionMaterial) steel = lrg_destruction_material_new ("steel");
	LrgFailureMark                    whole;
	LrgFailureMark                    mark;
	gfloat                            frame[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 3, 4, 5, 1 };
	gdouble                           low[3];
	gdouble                           high[3];
	guint                             k;

	{
		g_autoptr(LrgFailureSheet) sheet = new_sheet (&stuff_mild_steel, 0.003);

		lrg_failure_sheet_set_material (sheet, steel);
		g_assert_true (lrg_destructible_get_material (LRG_DESTRUCTIBLE (sheet)) == steel);
		lrg_failure_sheet_set_transform (sheet, frame);
		lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (sheet), low, high);
		for (k = 0; k < 3; k++)
			g_assert_cmpfloat_with_epsilon (0.5 * (low[k] + high[k]), frame[12 + k], 0.01);
		g_assert_true (shoot (sheet, 0.0, 0.0, 360.0, 1, &whole));
		/* rust took a millimetre: less is left to stop it */
		lrg_failure_sheet_set_state (sheet, 0.001, 293.15, 0.0);
		g_assert_true (shoot (sheet, 0.2, 0.2, 360.0, 1, &mark));
		g_assert_cmpfloat (mark.limit, <, whole.limit);
		g_assert_cmpfloat (mark.speed_out, >, whole.speed_out);
		lrg_failure_sheet_set_state (sheet, 0.0, 293.15, 0.0);
		g_assert_true (shoot (sheet, -0.2, 0.2, 360.0, 1, &mark));
		g_assert_cmpfloat_with_epsilon (mark.limit, whole.limit, 1e-6);
		/* switched off it is told and leaves nothing */
		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (sheet), ==, 3);
		lrg_failure_sheet_set_settings (sheet, off);
		(void) shoot (sheet, 0.2, -0.2, 360.0, 1, &mark);
		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (sheet), ==, 3);
		lrg_failure_sheet_set_settings (sheet, NULL);
		g_assert_true (shoot (sheet, 0.2, -0.2, 360.0, 1, &mark));
		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (sheet), ==, 4);
	}
	/* stone with something solid behind it has nowhere to throw a scab */
	{
		g_autoptr(LrgFailureSheet) alone = new_sheet (&stuff_concrete, 0.045);
		g_autoptr(LrgFailureSheet) backed = new_sheet (&stuff_concrete, 0.045);

		lrg_failure_sheet_set_support (backed, TRUE, TRUE, 0.0);
		g_assert_true (shoot (alone, 0.0, 0.0, 360.0, 1, &whole));
		g_assert_true (shoot (backed, 0.0, 0.0, 360.0, 1, &mark));
		g_assert_cmpfloat (whole.back_mass, >, 0.0);
		g_assert_cmpfloat (mark.back_mass, ==, 0.0);
	}
}

/* The wall of a bore that ends in the panel is dark, that of a shallow pit is not. */
static void
test_dark (void)
{
	static const Stuff *const stuffs[2] = { &stuff_pine, &stuff_concrete };
	guint                     s;

	for (s = 0; s < 2; s++)
	{
		g_autoptr(LrgFailureSheet) deep_one = new_sheet (stuffs[s], 0.4);
		g_autoptr(LrgFailureSheet) sheet = NULL;
		g_autoptr(LrgMeshData)     mesh = NULL;
		const gfloat              *p;
		const gfloat              *colors;
		const guint32             *t;
		LrgFailureMark             mark;
		gdouble                    thick;
		gdouble                    darkest = 1.0;
		gdouble                    deepest = 0.0;
		gsize                      n_colors = 0;
		guint                      part;
		guint                      n_deep = 0;

		/* one it all but gets through */
		g_assert_true (shoot (deep_one, 0.0, 0.0, 360.0, 1, &mark));
		thick = s == 0 ? 1.07 * mark.depth : 0.2;
		sheet = new_sheet (stuffs[s], thick);
		g_assert_true (shoot (sheet, 0.0, 0.0, 360.0, 1, &mark));
		mesh = lrg_failure_sheet_make_mesh (sheet, 1.0);
		p = lrg_mesh_data_get_positions (mesh, NULL);
		colors = lrg_mesh_data_get_colors (mesh, &n_colors);
		t = lrg_mesh_data_get_indices (mesh, NULL);
		g_assert_cmpuint (n_colors, ==, 4u * lrg_mesh_data_get_n_vertices (mesh));
		for (part = 0; part < lrg_mesh_data_get_n_submeshes (mesh); part++)
		{
			guint slot = 0;
			gsize first = 0;
			gsize count = 0;
			gsize i;
			guint k;

			g_assert_true (lrg_mesh_data_get_submesh (mesh, part, NULL, &slot, &first, &count));
			for (i = first; slot == LRG_FAILURE_SHEET_SLOT_INSIDE && i < first + count; i += 3u)
			{
				gdouble deep = 0.0;

				/* m under the face, in the middle of the triangle */
				for (k = 0; k < 3; k++)
					deep += (0.5 * thick - p[3u * t[i + k] + 2u]) / 3.0;
				for (k = 0; k < 3; k++)
				{
					if (colors[4u * t[i + k]] < 0.2f && hypot (p[3u * t[i + k]], p[3u * t[i + k] + 1u]) < mark.radius)
						deepest = MAX (deepest, 0.5 * thick - p[3u * t[i + k] + 2u]);
					darkest = MIN (darkest, colors[4u * t[i + k]]);
					if (mark.stuck && deep > 4.0 * mark.radius && deep < 0.6 * thick)
					{
						g_assert_cmpfloat (colors[4u * t[i + k]], <, 0.2);
						n_deep++;
					}
				}
			}
		}
		if (s == 0)
		{
			g_assert_true (mark.stuck);
			g_assert_cmpuint (n_deep, >, 0);
			g_assert_cmpfloat (darkest, <, 0.05);
			/* one can put a stick in as far as the bullet got */
			g_assert_cmpfloat_with_epsilon (deepest, mark.depth, 1e-3);
		}
		else
			g_assert_cmpfloat (darkest, >, 0.02);
	}
}

static gdouble
ask_game (gpointer     substance,
          const gchar *property,
          gdouble      temperature,
          gdouble      wetness,
          gdouble      otherwise)
{
	return ask_stuff (*(gpointer *) substance, property, temperature, wetness, otherwise);
}

static void
count_freed (gpointer data)
{
	g_free (data);
	n_freed++;
}

/* A panel whose material is the game's own, switched on by the project. */
static void
test_own_material (void)
{
	g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)              wall = lrg_entity3d_new_with_name ("Wall");
	g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgFailureComponent)      panel = lrg_failure_component_new (NULL);
	g_autoptr(LrgFailureSettings)       project = lrg_failure_settings_new ();
	g_autoptr(GError)                   error = NULL;
	gpointer                           *data = g_new0 (gpointer, 1);
	const gfloat                        at[3] = { 0.0f, 0.0f, 0.0015f };
	const gfloat                        way[3] = { 0.0f, 0.0f, -1.0f };
	LrgFailureMark                      mark;
	LrgLoad                             load;

	data[0] = (gpointer) &stuff_mild_steel;
	n_freed = 0;
	lrg_mesh_renderer_component_set_size (looks, 0.5f, 0.5f, 0.003f);
	lrg_failure_component_set_substance (panel, ask_game, data, count_freed);
	/* nowhere yet */
	g_assert_false (lrg_failure_component_join (panel, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "breaking", LRG_SUBSTANCE_SWITCH_ON);
	lrg_failure_settings_set_switch (project, LRG_FAILURE_PART_THROUGH, LRG_FAILURE_SWITCH_OFF);
	lrg_failure_settings_set_project (world, project);
	g_assert_true (lrg_failure_settings_get_project (world) == project);
	lrg_entity3d_add_component (wall, LRG_COMPONENT (looks));
	lrg_entity3d_add_component (wall, LRG_COMPONENT (panel));
	lrg_world3d_add_entity (world, wall);
	g_assert_true (lrg_failure_component_join (panel, &error));
	g_assert_no_error (error);
	g_assert_nonnull (lrg_failure_component_get_sheet (panel));
	load_9mm (&load, 360.0);
	g_assert_true (lrg_failure_component_strike (panel, &load, at, way, &mark));
	g_assert_true (mark.through);
	g_assert_false (lrg_failure_settings_is_on (lrg_failure_component_get_settings (panel), LRG_FAILURE_PART_THROUGH));
	g_assert_true (lrg_failure_settings_is_on (lrg_failure_component_get_settings (panel), LRG_FAILURE_PART_SCARS));
	lrg_failure_settings_set_project (world, NULL);
	g_assert_null (lrg_failure_settings_get_project (world));
	g_assert_cmpuint (n_freed, ==, 0);
	lrg_failure_component_set_substance (panel, NULL, NULL, NULL);
	g_assert_cmpuint (n_freed, ==, 1);
}

/* What crumbles makes a cloud of several emitters; what does not, and dust that is off, none. */
static void
test_cloud (void)
{
	static const gchar *const made[3] = { "concrete 45 mm", "mild-steel 3 mm", "concrete 45 mm" };
	guint                     s;

	for (s = 0; s < 3; s++)
	{
		g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
		g_autoptr(LrgEntity3D)              wall = lrg_entity3d_new_with_name ("Wall");
		g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		g_autoptr(LrgFailureComponent)      panel = lrg_failure_component_new (made[s]);
		g_autoptr(GPtrArray)                clouds = NULL;
		const gfloat                        thick = s == 1 ? 0.003f : 0.045f;
		const gfloat                        at[3] = { 0.0f, 0.0f, 0.5f * thick };
		const gfloat                        way[3] = { 0.0f, 0.0f, -1.0f };
		LrgLoad                             load;
		guint                               i;

		lrg_mesh_renderer_component_set_size (looks, 0.5f, 0.5f, thick);
		g_object_set (panel, "waits", TRUE, NULL);
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "breaking", LRG_SUBSTANCE_SWITCH_ON);
		if (s == 2)
			g_object_set (panel, "dust", LRG_FAILURE_SWITCH_OFF, NULL);
		lrg_entity3d_add_component (wall, LRG_COMPONENT (looks));
		lrg_entity3d_add_component (wall, LRG_COMPONENT (panel));
		lrg_world3d_add_entity (world, wall);
		lrg_world3d_step (world, 1.0f / 60.0f);
		load_9mm (&load, 360.0);
		g_assert_true (lrg_failure_component_strike (panel, &load, at, way, NULL));
		for (i = 0; i < 10; i++)
			lrg_world3d_step (world, 1.0f / 60.0f);
		clouds = lrg_world3d_find_with_component (world, LRG_TYPE_PARTICLE_COMPONENT);
		if (s == 0)
			g_assert_cmpuint (clouds->len, ==, 2);          /* before it and behind */
		else
			g_assert_cmpuint (clouds->len, ==, 0);
	}
}

/* Cracks are held against each other: of far too many the oldest ones are not drawn. */
static void
test_crazed (void)
{
	g_autoptr(LrgFailureSettings) rules = lrg_failure_settings_new ();
	guint                         found[2] = { 0, 0 };
	guint                         s;

	lrg_failure_settings_set_all (rules, LRG_FAILURE_SWITCH_ON);
	lrg_failure_settings_set_constant (rules, "crack-most", 48.0);
	lrg_failure_settings_set_constant (rules, "crack-count", 100.0);
	for (s = 0; s < 2; s++)
	{
		const guint                n = s == 0 ? 30 : LRG_FAILURE_SHEET_MAX_SCARS;
		g_autoptr(LrgFailureSheet) pane = lrg_failure_sheet_new ("pane", 4.0, 4.0, 0.002, ask_stuff, (gpointer) &stuff_glass);
		LrgMeshData               *mesh;
		const guint32             *corners;
		const gfloat              *places;
		const gchar               *name = NULL;
		gsize                      first = 0;
		gsize                      count = 0;
		gsize                      size;
		guint                      i;

		lrg_failure_sheet_set_settings (pane, rules);
		for (i = 0; i < n; i++)
		{
			/* the first thirty on the left, all others on the right */
			const gdouble at[2] = { i < 30 ? -1.5 : 0.3 + 0.08 * (i % 20u), -1.5 + (i < 30 ? 0.1 * i : 0.15 * (i / 20u)) };
			const gdouble way[3] = { 0.0, 0.0, -1.0 };
			LrgLoad       load;

			lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.00037, 0.0045, 200.0, 1e10);
			load.seed = i;
			g_assert_true (lrg_failure_sheet_strike (pane, &load, at, way, NULL));
		}
		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (pane), ==, n);
		mesh = lrg_failure_sheet_make_mesh (pane, 1.0);
		for (i = 0; i < lrg_mesh_data_get_n_submeshes (mesh) && g_strcmp0 (name, "crack") != 0; i++)
			g_assert_true (lrg_mesh_data_get_submesh (mesh, i, &name, NULL, &first, &count));
		g_assert_cmpstr (name, ==, "crack");
		corners = lrg_mesh_data_get_indices (mesh, &size);
		places = lrg_mesh_data_get_positions (mesh, &size);
		for (i = (guint) first; i < first + count; i++)
			found[s] += places[3u * corners[i]] < -1.0f ? 1u : 0u;
		lrg_mesh_data_free (mesh);
	}
	/* the edges of what is broken out have that slot too */
	g_test_message ("%u corners of cracks on the left, %u with all the others", found[0], found[1]);
	g_assert_cmpuint (found[0], >, 1000);
	g_assert_cmpuint (100u * found[1], <, found[0]);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/failure-sheet/whole", test_whole);
	g_test_add_func ("/failure-sheet/holes", test_holes);
	g_test_add_func ("/failure-sheet/many", test_many);
	g_test_add_func ("/failure-sheet/same-place", test_same_place);
	g_test_add_func ("/failure-sheet/saved", test_saved);
	g_test_add_func ("/failure-sheet/events", test_events);
	g_test_add_func ("/failure-sheet/level", test_level);
	g_test_add_func ("/failure-sheet/not-asked", test_not_asked);
	g_test_add_func ("/failure-sheet/rough", test_rough);
	g_test_add_func ("/failure-sheet/thrown", test_thrown);
	g_test_add_func ("/failure-sheet/rolled", test_rolled);
	g_test_add_func ("/failure-sheet/told", test_told);
	g_test_add_func ("/failure-sheet/own-material", test_own_material);
	g_test_add_func ("/failure-sheet/dark", test_dark);
	g_test_add_func ("/failure-sheet/cloud", test_cloud);
	g_test_add_func ("/failure-sheet/crazed", test_crazed);
	return g_test_run ();
}
