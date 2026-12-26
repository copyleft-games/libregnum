/* test-surface-drops-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Drops in a level: on a mesh, on cloth and on a skinned model, with a bath under
 * them; and on the screen, which needs a window (build-aux/xrun.sh).
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define W (400)
#define H (250)

static GrlWindow *window;

/* A plate of @side metres that faces +z, upright. */
static LrgMeshData *
new_pane (gfloat side)
{
	const gfloat  h = 0.5f * side;
	const gfloat  p[12] = { -h, -h, 0.0f, h, -h, 0.0f, h, h, 0.0f, -h, h, 0.0f };
	const guint32 t[6] = { 0, 1, 2, 0, 2, 3 };

	return lrg_mesh_data_new_from_triangles (p, 12, t, 6, NULL);
}

static void
check_sum (LrgSurfaceDrops *d)
{
	LrgSurfaceDropsTotals t;

	lrg_surface_drops_get_totals (d, &t);
	g_assert_cmpfloat (fabs (t.drops + t.film + t.falling + t.drunk + t.dried + t.left - t.added), <=, 2e-6 * t.added + 1e-18);
}

static void
on_landed (LrgSurfaceDropsComponent *c,
           gdouble                   x,
           gdouble                   y,
           gdouble                   z,
           gdouble                   volume,
           gdouble                   speed,
           gdouble                  *sum)
{
	g_assert_cmpfloat (volume, >, 0.0);
	g_assert_cmpfloat (speed, >, 0.0);
	sum[0] += volume;
	sum[1] = y;
}

static const gchar basin[] =
	"type: level\n"
	"name: drops\n"
	"nodes:\n"
	"  - {name: Bottom, transform: {location: [0, -1.0, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 1.2, size_y: 0.2, size_z: 1.2}}}\n"
	"  - {name: North, transform: {location: [0, -0.8, -0.55]}, visual: {kind: primitive, primitive: cube, params: {size_x: 1.2, size_y: 0.6, size_z: 0.1}}}\n"
	"  - {name: South, transform: {location: [0, -0.8, 0.55]}, visual: {kind: primitive, primitive: cube, params: {size_x: 1.2, size_y: 0.6, size_z: 0.1}}}\n"
	"  - {name: East, transform: {location: [0.55, -0.8, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.1, size_y: 0.6, size_z: 1.2}}}\n"
	"  - {name: West, transform: {location: [-0.55, -0.8, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.1, size_y: 0.6, size_z: 1.2}}}\n"
	"  - name: Water\n"
	"    transform: {location: [0, -0.6, 0]}\n"
	"    components:\n"
	"      - {type: liquid3d, props: {size-x: 1.2, size-y: 1.0, size-z: 1.2, cell: 0.1}}\n"
	"  - name: Fill\n"
	"    transform: {location: [0, -0.88, 0]}\n"
	"    components:\n"
	"      - {type: liquid-source3d, props: {fill: 0.1}}\n"
	"  - name: Pane\n"
	"    components:\n"
	"      - {type: surface-drops3d, props: {rain: 200, advancing-angle: 60, receding-angle: 25, max-drops: 2000, sleeps: false}}\n";

/* Rain on a pane runs down and falls into the basin under it; dipped into the
 * basin it comes out wet. */
static void
test_basin (void)
{
	g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
	g_autoptr(GError)                   error = NULL;
	g_autoptr(LrgLevel)                 level = NULL;
	g_autofree gchar                   *dir = g_dir_make_tmp ("drops-XXXXXX", NULL);
	g_autofree gchar                   *path = g_build_filename (dir, "basin.rlevel", NULL);
	g_autoptr(LrgMeshData)              mesh = new_pane (0.3f);
	g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new_mesh_data (mesh);
	LrgEntity3D                        *pane;
	LrgSurfaceDropsComponent           *c;
	LrgSurfaceDrops                    *d;
	LrgSurfaceDropsTotals               t;
	gdouble                             landed[2] = { 0.0, 0.0 };
	guint                               i;

	g_assert_true (g_file_set_contents (path, basin, -1, &error));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	(void) g_remove (path);
	(void) g_rmdir (dir);
	pane = lrg_world3d_find_by_name (world, "Pane");
	g_assert_nonnull (pane);
	/* leans back, so that the rain meets it */
	lrg_entity3d_add_component (pane, LRG_COMPONENT (drawn));
	{
		const gfloat x[3] = { -1.0f, 0.0f, 0.0f };
		const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
		const gfloat at[3] = { 0.0f, 0.0f, 0.0f };
		gfloat       q[4];
		gfloat       m[16];

		lrg_math3d_quat_from_axis_angle (x, 0.6f, q);
		lrg_math3d_compose_quat (at, q, one, m);
		lrg_entity3d_set_local_matrix (pane, m);
	}
	c = LRG_SURFACE_DROPS_COMPONENT (lrg_entity3d_get_component (pane, LRG_TYPE_SURFACE_DROPS_COMPONENT));
	g_signal_connect (c, "landed", G_CALLBACK (on_landed), landed);
	for (i = 0; i < 60 * 12; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	d = lrg_surface_drops_component_get_drops (c);
	g_assert_nonnull (d);
	lrg_surface_drops_get_totals (d, &t);
	g_test_message ("%.2f ml came, %.2f landed at %.2f m, %.2f went", t.added * 1e6, landed[0] * 1e6, landed[1], t.left * 1e6);
	g_assert_cmpfloat (t.added, >, 5e-6);
	g_assert_cmpfloat (landed[0], >, 1e-6);
	g_assert_cmpfloat (landed[1], <, -0.7);
	check_sum (d);

	/* into the bath and out */
	g_object_set (c, "rain", 0.0f, NULL);
	for (i = 0; i < 120; i++)
	{
		const gfloat at[3] = { 0.0f, -0.8f * sinf ((gfloat) G_PI * (gfloat) i / 119.0f), 0.0f };

		lrg_entity3d_set_position (pane, at);
		lrg_world3d_step (world, 1.0f / 60.0f);
	}
	lrg_surface_drops_get_totals (d, &t);
	g_test_message ("out of the bath with %.2f ml", (t.drops + t.film) * 1e6);
	g_assert_cmpfloat (t.drops + t.film, >, 1e-6);
	check_sum (d);
	/* let the water out of the level: where it was nothing gets wet any more */
	(void) lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "Water"));
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_surface_drops_get_totals (d, &t);
	landed[0] = t.added;
	for (i = 0; i < 120; i++)
	{
		const gfloat at[3] = { 0.0f, -0.8f * sinf ((gfloat) G_PI * (gfloat) i / 119.0f), 0.0f };

		lrg_entity3d_set_position (pane, at);
		lrg_world3d_step (world, 1.0f / 60.0f);
	}
	lrg_surface_drops_get_totals (d, &t);
	g_assert_cmpfloat (t.added, ==, landed[0]);
}

/* On cloth, which bends under them. */
static void
test_cloth (void)
{
	g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)              flag = lrg_entity3d_new ();
	g_autoptr(LrgClothComponent)        cloth = lrg_cloth_component_new_flag (0.6f, 0.4f);
	g_autoptr(LrgSurfaceDropsComponent) wet = lrg_surface_drops_component_new (NULL);
	LrgSurfaceDrops                    *d;
	const LrgSurfaceDrop               *o;
	guint                               n;
	guint                               i;
	guint                               k;

	g_object_set (wet, "film", 0.2f, "uptake", 0.02f, "capacity", 0.1f, "transfer", 0.01f, "humidity", 0.4f, "sleeps", FALSE, NULL);
	lrg_entity3d_add_component (flag, LRG_COMPONENT (cloth));
	lrg_entity3d_add_component (flag, LRG_COMPONENT (wet));
	lrg_world3d_add_entity (world, flag);
	for (i = 0; i < 240; i++)
		lrg_world3d_step (world, i % 7 == 0 ? 0.05f : 1.0f / 60.0f);
	d = lrg_surface_drops_component_get_drops (wet);
	g_assert_nonnull (d);
	o = lrg_surface_drops_get_drops (d, &n);
	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
			g_assert_true (isfinite (o[i].position[k]) && fabsf (o[i].position[k]) < 5.0f);
	{
		LrgSurfaceDropsTotals t;

		lrg_surface_drops_get_totals (d, &t);
		g_assert_cmpfloat (t.drunk, >, 0.0);
		g_assert_cmpfloat (t.dried, >, 0.0);
	}
	check_sum (d);
}

static LrgSurfaceDropsComponent *
add_pane (LrgWorld3D   *world,
          LrgEntity3D **out_entity,
          gfloat        side)
{
	g_autoptr(LrgEntity3D)              pane = lrg_entity3d_new ();
	g_autoptr(LrgMeshData)              mesh = new_pane (side);
	g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new_mesh_data (mesh);
	g_autoptr(LrgSurfaceDropsComponent) wet = lrg_surface_drops_component_new (NULL);

	g_object_set (wet, "sleeps", FALSE, "max-drops", 3000, NULL);
	lrg_entity3d_set_name (pane, "pane");
	lrg_entity3d_add_component (pane, LRG_COMPONENT (drawn));
	lrg_entity3d_add_component (pane, LRG_COMPONENT (wet));
	lrg_world3d_add_entity (world, pane);
	if (out_entity != NULL)
		*out_entity = pane;
	return wet;
}

/* Somebody says that no drops are wanted, for all, and that they are for this. */
static void
test_switch (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	LrgEntity3D              *pane;
	LrgSurfaceDropsComponent *c = add_pane (world, &pane, 0.2f);
	LrgSubstanceParts        *all = lrg_substance_parts_get_default ();

	g_object_set (c, "film", 0.1f, NULL);
	lrg_substance_parts_set (all, "drops", LRG_SUBSTANCE_SWITCH_OFF);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_null (lrg_surface_drops_component_get_drops (c));
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (pane)), "drops", LRG_SUBSTANCE_SWITCH_ON);
	g_assert_true (lrg_substance_parts_set_setting (all, "drops", "splash", "80", NULL));
	lrg_substance_parts_set_factor (all, "drops", 2.0);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_nonnull (lrg_surface_drops_component_get_drops (c));
	g_assert_cmpfloat (lrg_surface_drops_get_constant (lrg_surface_drops_component_get_drops (c), "splash"), ==, 80.0);
	g_assert_cmpfloat (lrg_surface_drops_get_constant (lrg_surface_drops_component_get_drops (c), "run-speed"), ==, 2.0);
	g_assert_true (lrg_substance_parts_set_setting (all, "drops", "splash", NULL, NULL));
	lrg_substance_parts_set_factor (all, "drops", NAN);
	lrg_substance_parts_set (all, "drops", LRG_SUBSTANCE_SWITCH_UNSAID);
}

/* Saved with its level and loaded into another copy of it, before that has a mesh. */
static void
test_save (void)
{
	g_autoptr(LrgWorld3D)     a = lrg_world3d_new ();
	g_autoptr(LrgWorld3D)     b = lrg_world3d_new ();
	LrgSurfaceDropsComponent *from = add_pane (a, NULL, 0.2f);
	LrgSurfaceDropsComponent *to = add_pane (b, NULL, 0.2f);
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autofree gchar         *text = NULL;
	g_autoptr(GError)         error = NULL;
	LrgSurfaceDropsTotals     t[2];
	guint                     n[2];
	guint                     i;

	g_object_set (from, "film", 0.1f, NULL);
	for (i = 0; i < 90; i++)
		lrg_world3d_step (a, 1.0f / 60.0f);
	g_assert_true (g_str_has_prefix (lrg_saveable_get_save_id (LRG_SAVEABLE (from)), "surface-drops-"));
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (from), out, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (to), in, &error));
	/* and once more on, before anything was made of it */
	{
		g_autoptr(LrgSaveContext) again = lrg_save_context_new_for_save ();

		g_assert_true (lrg_saveable_save (LRG_SAVEABLE (to), again, &error));
	}
	lrg_world3d_step (a, 1.0f / 60.0f);
	lrg_world3d_step (b, 1.0f / 60.0f);
	lrg_surface_drops_get_totals (lrg_surface_drops_component_get_drops (from), &t[0]);
	lrg_surface_drops_get_totals (lrg_surface_drops_component_get_drops (to), &t[1]);
	(void) lrg_surface_drops_get_drops (lrg_surface_drops_component_get_drops (from), &n[0]);
	(void) lrg_surface_drops_get_drops (lrg_surface_drops_component_get_drops (to), &n[1]);
	g_test_message ("%u and %u drops, %.3f and %.3f ml", n[0], n[1], t[0].drops * 1e6, t[1].drops * 1e6);
	g_assert_cmpuint (n[0], >, 10);
	g_assert_cmpuint (n[0], ==, n[1]);
	g_assert_cmpfloat_with_epsilon (t[0].drops, t[1].drops, 1e-12);
}

/* Puts another number of drops, which makes them anew. */
static void
on_landed_change (LrgSurfaceDropsComponent *c,
                  gdouble                   x,
                  gdouble                   y,
                  gdouble                   z,
                  gdouble                   volume,
                  gdouble                   speed,
                  guint                    *n)
{
	g_object_set (c, "max-drops", 1000u + ++*n, NULL);
}

/* Who hears of a drop that lands may change the thing it comes from; and drops that
 * somebody still holds do not call a component that let them go. */
static void
test_landed (void)
{
	g_autoptr(LrgWorld3D)           world = lrg_world3d_new ();
	LrgSurfaceDropsComponent       *c = add_pane (world, NULL, 0.2f);
	g_autoptr(LrgEntity3D)          floor_ = lrg_entity3d_new ();
	g_autoptr(LrgRigidBodyComponent) body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_STATIC);
	g_autoptr(LrgColliderComponent3D) box = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_BOX, NULL);
	g_autoptr(LrgSurfaceDrops)      kept = NULL;
	const gfloat                    under[3] = { 0.0f, -1.0f, 0.0f };
	guint                           n = 0;
	guint                           i;

	lrg_entity3d_add_component (floor_, LRG_COMPONENT (body));
	lrg_entity3d_add_component (floor_, LRG_COMPONENT (box));
	lrg_entity3d_set_position (floor_, under);
	lrg_world3d_add_entity (world, floor_);
	lrg_world3d_ensure_physics (world);
	g_object_set (c, "film", 0.5f, "advancing-angle", 60.0f, "receding-angle", 20.0f, NULL);
	g_signal_connect (c, "landed", G_CALLBACK (on_landed_change), &n);
	for (i = 0; i < 60 * 8 && n < 2; i++)
	{
		lrg_world3d_step (world, 1.0f / 60.0f);
		if (kept == NULL)
			g_set_object (&kept, lrg_surface_drops_component_get_drops (c));
	}
	g_assert_cmpuint (n, >=, 2);
	g_assert_nonnull (kept);
	g_assert_true (kept != lrg_surface_drops_component_get_drops (c));
	/* the old ones go on by themselves, and nobody is told */
	n = 0;
	for (i = 0; i < 60 * 5; i++)
		lrg_surface_drops_advance (kept, 1.0 / 60.0);
	g_assert_cmpuint (n, ==, 0);
}

/* The water in the air of the room, kg. */
static gdouble
steam_in (LrgWorld3D *world)
{
	gdouble all[LRG_AIR_N_SPECIES];

	lrg_air_gas_get_total (lrg_air_flow_get_gas (lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world))), all, NULL);
	return all[LRG_AIR_WATER_VAPOUR];
}

/* What had dried before a game was saved does not come into the air once more, whether
 * there are drops when it is loaded or they are made after that. */
static void
test_steam (void)
{
	static const gdouble walls[][6] = {
		{ -0.2, -0.2, -0.2, 2.2, 0.0, 2.2 }, { -0.2, 2.0, -0.2, 2.2, 2.2, 2.2 }, { -0.2, 0.0, -0.2, 0.0, 2.0, 2.2 },
		{ 0.0, 0.0, -0.2, 2.2, 2.0, 0.0 }, { 0.0, 0.0, 2.0, 2.2, 2.0, 2.2 }, { 2.0, 0.0, 0.0, 2.2, 2.0, 2.0 }
	};
	g_autoptr(GString)        s = g_string_new ("type: level\nname: room\nnodes:\n  - name: Air\n    transform: {location: [1, -1, 1]}\n    components:\n"
	                                            "      - {type: air-flow3d, props: {size-x: 5, size-y: 5, size-z: 5, cell: 0.125}}\n");
	g_autofree gchar         *dir = g_dir_make_tmp ("drops-XXXXXX", NULL);
	g_autofree gchar         *path = g_build_filename (dir, "room.rlevel", NULL);
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgLevel)       level = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autofree gchar         *text = NULL;
	const gfloat              middle[3] = { 1.0f, 1.0f, 1.0f };
	LrgEntity3D              *pane;
	LrgSurfaceDropsComponent *c;
	LrgSurfaceDropsTotals     saved;
	LrgSurfaceDropsTotals     t;
	guint                     i;
	guint                     k;

	for (i = 0; i < G_N_ELEMENTS (walls); i++)
	{
		const gdouble *w = walls[i];

		g_string_append_printf (s, "  - name: Wall %u\n    transform: {location: [%.3f, %.3f, %.3f]}\n"
		                           "    visual: {kind: primitive, primitive: cube, params: {size_x: %.3f, size_y: %.3f, size_z: %.3f}}\n"
		                           "    components:\n      - {type: air-surface3d, props: {material: concrete}}\n",
		                        i, 0.5 * (w[0] + w[3]), 0.5 * (w[1] + w[4]), 0.5 * (w[2] + w[5]), w[3] - w[0], w[4] - w[1], w[5] - w[2]);
	}
	g_assert_true (g_file_set_contents (path, s->str, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	(void) g_remove (path);
	(void) g_rmdir (dir);
	c = add_pane (world, &pane, 0.2f);
	lrg_entity3d_set_position (pane, middle);
	g_object_set (c, "film", 0.05f, "transfer", 0.05f, "humidity", 0.2f, NULL);
	for (i = 0; i < 120; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (c), out, &error));
	g_assert_no_error (error);
	lrg_surface_drops_get_totals (lrg_surface_drops_component_get_drops (c), &saved);
	g_assert_cmpfloat (saved.dried, >, 1e-9);
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgSaveContext) in = NULL;
		gdouble                   before;
		gdouble                   dried;
		gdouble                   came;

		for (i = 0; i < 60; i++)
			lrg_world3d_step (world, 1.0f / 60.0f);
		/* the second time there are none */
		if (k == 1)
			g_object_set (c, "max-drops", 2000, NULL);
		in = lrg_save_context_new_for_load (text, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (c), in, &error));
		before = steam_in (world);
		for (i = 0; i < 6; i++)
			lrg_world3d_step (world, 1.0f / 60.0f);
		came = steam_in (world) - before;
		lrg_surface_drops_get_totals (lrg_surface_drops_component_get_drops (c), &t);
		dried = (t.dried - saved.dried) * 998.2;
		g_test_message ("%.4f mg dried, %.4f mg came into the room; %.4f mg had dried before", dried * 1e6, came * 1e6, saved.dried * 998.2e6);
		g_assert_cmpfloat (dried, >, 0.0);
		g_assert_cmpfloat (fabs (came - dried), <, 0.05 * dried);
	}
}

/* A ball of water flies against a pane and is drops there; what falls off the pane
 * is part of the pool below it again.  All of it is somewhere. */
static void
test_splashes (void)
{
	g_autoptr(LrgWorld3D)                  world = lrg_world3d_new ();
	LrgSurfaceDropsComponent              *c = add_pane (world, NULL, 0.16f);
	const gfloat                           min[3] = { -0.12f, -0.14f, -0.04f };
	const gfloat                           size[3] = { 0.24f, 0.24f, 0.16f };
	const gfloat                           at[3] = { 0.0f, 0.03f, 0.08f };
	const gfloat                           v[3] = { 0.0f, 0.0f, -1.2f };
	g_autoptr(LrgEntity3D)                 pool = lrg_entity3d_new ();
	g_autoptr(LrgLiquidParticles)          p = lrg_liquid_particles_new (NULL, min, size, 0.004f, 60000, LRG_AIR_BACKEND_CPU, NULL, NULL);
	g_autoptr(LrgLiquidParticlesComponent) shown = lrg_liquid_particles_component_new (p);
	LrgSurfaceDrops                       *d;
	LrgSurfaceDropsTotals                  t;
	const gdouble                          one = lrg_liquid_particles_get_particle_volume (p);
	gdouble                                came;
	gdouble                                most = 0.0;
	guint                                  least = G_MAXUINT;
	guint                                  i;

	g_object_set (c, "splashes", TRUE, "advancing-angle", 60.0f, "receding-angle", 20.0f, NULL);
	lrg_entity3d_add_component (pool, LRG_COMPONENT (shown));
	lrg_world3d_add_entity (world, pool);
	came = lrg_liquid_particles_add_ball (p, 0, at, 0.012f, v) * one;
	for (i = 0; i < 240; i++)
	{
		lrg_world3d_step (world, 1.0f / 60.0f);
		d = lrg_surface_drops_component_get_drops (c);
		lrg_surface_drops_get_totals (d, &t);
		most = MAX (most, t.drops + t.film);
		least = MIN (least, lrg_liquid_particles_get_count (p));
	}
	g_test_message ("%.2f ml came; at most %.2f on the pane, %.2f now, %.2f fell off it; %.2f ml in the pool, at least %.2f", came * 1e6, most * 1e6,
	                (t.drops + t.film) * 1e6, t.left * 1e6, lrg_liquid_particles_get_count (p) * one * 1e6, least * one * 1e6);
	g_assert_cmpfloat (most, >, 0.3 * came);
	g_assert_cmpfloat (t.left, >, 0.1 * came);
	g_assert_cmpuint (lrg_liquid_particles_get_count (p), >, least);
	check_sum (d);
	/* what fell and is no whole particle yet waits: less than one of them */
	g_assert_cmpfloat (fabs (lrg_liquid_particles_get_count (p) * one + t.drops + t.film + t.falling - came), <, 1.01 * one + 1e-3 * came);
}

/* Beside a condition3d: it is of its material, water that lies on wax is beads here,
 * and nobody near means that the condition has it all. */
static void
test_condition (void)
{
	g_autoptr(LrgWorld3D)            world = lrg_world3d_new ();
	LrgEntity3D                     *pane;
	LrgSurfaceDropsComponent        *c = add_pane (world, &pane, 0.2f);
	g_autoptr(LrgConditionComponent) knows = lrg_condition_component_new ("waxed-cotton", 4e-4);
	const LrgSurfaceDrop            *o;
	LrgSurfaceDropsTotals            t;
	const LrgCondition              *now;
	gdouble                          there;
	guint                            n;
	guint                            i;

	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "soaking", LRG_SUBSTANCE_SWITCH_ON);
	g_object_set (c, "sleeps", TRUE, NULL);
	lrg_entity3d_add_component (pane, LRG_COMPONENT (knows));
	/* a view of it, as nobody draws here */
	for (i = 0; i < 20; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	{
		const gfloat at[3] = { 0.0f, 0.02f, 0.0f };

		/* a glass of water over it */
		g_assert_cmpfloat (lrg_condition_component_happen (knows, "film", at, 0.07, 0.004), >, 0.0039);
	}
	for (i = 0; i < 80; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_surface_drops_get_totals (lrg_surface_drops_component_get_drops (c), &t);
	o = lrg_surface_drops_get_drops (lrg_surface_drops_component_get_drops (c), &n);
	g_test_message ("%u beads and films of %.2f g of 4; the first at %.0f degrees", n, t.added * 998.2e3, n > 0 ? o->angle : 0.0f);
	g_assert_cmpfloat (t.added * 998.2, >, 0.0025);
	g_assert_cmpuint (n, >, 20);
	check_sum (lrg_surface_drops_component_get_drops (c));
	/* two seconds without anybody */
	for (i = 0; i < 200; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_surface_drops_get_totals (lrg_surface_drops_component_get_drops (c), &t);
	now = lrg_condition_component_get_condition (knows);
	there = lrg_condition_get_added_mass (now, 800.0);
	g_test_message ("left here %.4f g, there %.2f g", (t.drops + t.film) * 998.2e3, there * 1e3);
	/* most has run off the wax; that nothing is lost on the way is for the join test */
	g_assert_cmpfloat (there, >, 0.1e-3);
	g_assert_cmpfloat (t.drops + t.film, <, 1e-10);
}

static const gchar scales[] =
	"type: level\n"
	"name: scales\n"
	"materials: {weight: on, soaking: on}\n"
	"nodes:\n"
	"  - name: Floor\n"
	"    transform: {location: [0, 0.49, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 2, half-extent-y: 0.5, half-extent-z: 2}}\n"
	"  - name: Lid\n"
	"    transform: {location: [0, 1.0, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.2, half-extent-y: 0.01, half-extent-z: 0.2}}\n"
	"      - {type: weight3d, props: {made-of: waxed-cotton 20 mm}}\n"
	"      - {type: condition3d, props: {material: waxed-cotton, thickness: 0.02}}\n"
	"      - {type: surface-drops3d, props: {sleeps: false, max-drops: 3000}}\n";

/* Water weighs on a thing once, whoever keeps it: the condition, or the drops that
 * take it over. */
static void
test_weight (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgLevel)       level = NULL;
	g_autofree gchar         *dir = g_dir_make_tmp ("drops-XXXXXX", NULL);
	g_autofree gchar         *path = g_build_filename (dir, "scales.rlevel", NULL);
	const gfloat              at[3] = { 0.0f, 1.01f, 0.0f };
	LrgEntity3D              *lid;
	LrgWeightComponent       *w;
	LrgSurfaceDropsComponent *c;
	LrgSurfaceDropsTotals     t;
	gdouble                   dry;
	gdouble                   wet;
	guint                     i;

	g_assert_true (g_file_set_contents (path, scales, -1, &error));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	(void) g_remove (path);
	(void) g_rmdir (dir);
	lid = lrg_world3d_find_by_name (world, "Lid");
	{
		const gfloat                        p[12] = { -0.2f, 0.01f, -0.2f, -0.2f, 0.01f, 0.2f, 0.2f, 0.01f, 0.2f, 0.2f, 0.01f, -0.2f };
		const guint32                       tris[6] = { 0, 1, 2, 0, 2, 3 };
		g_autoptr(LrgMeshData)              top = lrg_mesh_data_new_from_triangles (p, 12, tris, 6, NULL);
		g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new_mesh_data (top);

		lrg_entity3d_add_component (lid, LRG_COMPONENT (drawn));
	}
	w = LRG_WEIGHT_COMPONENT (lrg_entity3d_get_component (lid, LRG_TYPE_WEIGHT_COMPONENT));
	c = LRG_SURFACE_DROPS_COMPONENT (lrg_entity3d_get_component (lid, LRG_TYPE_SURFACE_DROPS_COMPONENT));
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	dry = lrg_weight_component_get_mass (w);
	g_assert_cmpfloat (dry, >, 1.0);
	/* 40 g on top of it, where they stay */
	g_assert_cmpfloat (lrg_condition_component_happen (LRG_CONDITION_COMPONENT (lrg_entity3d_get_component (lid, LRG_TYPE_CONDITION_COMPONENT)), "film", at, 0.12, 0.040), >, 0.0399);
	for (i = 0; i < 60; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	wet = lrg_weight_component_get_mass (w);
	lrg_surface_drops_get_totals (lrg_surface_drops_component_get_drops (c), &t);
	g_test_message ("%.4f kg dry, %.1f g more with water, %.1f g of it as drops and film, %.1f g fell", dry, (wet - dry) * 1e3, (t.drops + t.film) * 998.2e3, t.left * 998.2e3);
	g_assert_cmpfloat (t.drops + t.film, >, 10e-6);
	physics_check ("drops", "What a waxed lid weighs more with 40 g of water thrown on it", "sum, less what fell", "g", 40.0 - (t.left + t.falling) * 998.2e3, (wet - dry) * 1e3, 1.5);
}

static void
test_props (void)
{
	g_autoptr(LrgSurfaceDropsComponent) c = lrg_surface_drops_component_new (NULL);
	guint                               n;
	guint                               i;
	g_autofree GParamSpec             **all = g_object_class_list_properties (G_OBJECT_GET_CLASS (c), &n);

	for (i = 0; i < n; i++)
	{
		g_auto(GValue) value = G_VALUE_INIT;

		if (all[i]->owner_type != LRG_TYPE_SURFACE_DROPS_COMPONENT)
			continue;
		g_value_init (&value, all[i]->value_type);
		g_object_get_property (G_OBJECT (c), all[i]->name, &value);
		g_assert_true (g_param_value_defaults (all[i], &value));
		g_object_set_property (G_OBJECT (c), all[i]->name, &value);
	}
	g_assert_null (lrg_surface_drops_component_get_drops (c));
	g_assert_nonnull (lrg_surface_drops_component_get_renderer (c));
}

/* ==========================================================================
 * On the screen
 * ========================================================================== */

static Image
draw (LrgWorld3D         *world,
      LrgWorld3DRenderer *renderer)
{
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new (W, H);
	Image                       shot;

	lrg_world3d_renderer_render (renderer, world, NULL, target, W, H);
	rlDrawRenderBatchActive ();
	memset (&shot, 0, sizeof shot);
	grl_render_texture_begin (target);
	shot.data = rlReadScreenPixels (W, H);
	grl_render_texture_end (target);
	shot.width = W;
	shot.height = H;
	shot.mipmaps = 1;
	shot.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	return shot;
}

/* A drop on a pane is a lens: what is above behind it is seen below in it.  And
 * where there is none, nothing changes. */
static void
test_lens (void)
{
	g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
	LrgWorld3DRenderer                 *renderer;
	g_autoptr(LrgCameraComponent)       camera = lrg_camera_component_new ();
	g_autoptr(LrgEntity3D)              eye = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)              pane = lrg_entity3d_new ();
	g_autoptr(LrgMeshData)              mesh = new_pane (0.2f);
	g_autoptr(LrgSurfaceDrops)          d = lrg_surface_drops_new (mesh, NULL, 0.02f, 100, NULL);
	g_autoptr(LrgSurfaceDropsComponent) c = lrg_surface_drops_component_new (d);
	const gfloat                        from[3] = { 0.0f, 0.0f, 0.1f };
	const gfloat                        at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                        none[3] = { 0.0f, 0.0f, 0.0f };
	Image                               before;
	Image                               after;
	guint                               i;
	gint                                r;

	if (window == NULL)
	{
		g_test_skip ("no window");
		return;
	}
	/* red above, blue below, 3 m away */
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgEntity3D)              e = lrg_entity3d_new ();
		g_autoptr(LrgMeshRendererComponent) wall = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		g_autoptr(LrgMaterial)              color = lrg_material_new ();
		const gfloat                        there[3] = { 0.0f, i == 0 ? 5.0f : -5.0f, -3.0f };

		lrg_material_set_base_color (color, i == 0 ? 0.9f : 0.05f, 0.05f, i == 0 ? 0.05f : 0.9f, 1.0f);
		g_object_set (wall, "size-x", 20.0f, "size-y", 10.0f, "size-z", 0.1f, NULL);
		lrg_mesh_renderer_component_set_material (wall, G_OBJECT (color));
		lrg_entity3d_add_component (e, LRG_COMPONENT (wall));
		lrg_entity3d_set_position (e, there);
		lrg_world3d_add_entity (world, e);
	}
	g_object_set (camera, "near", 0.01f, NULL);
	lrg_entity3d_add_component (eye, LRG_COMPONENT (camera));
	lrg_entity3d_set_position (eye, from);
	lrg_world3d_add_entity (world, eye);
	lrg_entity3d_add_component (pane, LRG_COMPONENT (c));
	lrg_world3d_add_entity (world, pane);
	renderer = lrg_world3d_renderer_new ();
	before = draw (world, renderer);
	lrg_surface_drops_set_gravity (d, none);
	lrg_surface_drops_set_angles (d, 80.0, 60.0);
	g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 60e-9, NULL, 0.0f));
	after = draw (world, renderer);
	/* a drop of 4 mm radius, 10 cm away */
	r = (gint) (0.5f * 0.0035f / 0.1f * (gfloat) H);
	{
		const Color above = GetImageColor (after, W / 2, H / 2 - r);
		const Color below = GetImageColor (after, W / 2, H / 2 + r);
		const Color was = GetImageColor (before, W / 2, H / 2 - r);

		g_test_message ("above %d %d %d, below %d %d %d, without it above %d %d %d", above.r, above.g, above.b, below.r, below.g, below.b, was.r, was.g, was.b);
		g_assert_cmpint (was.r, >, was.b + 40);
		g_assert_cmpint (above.b, >, above.r + 30);
		g_assert_cmpint (below.r, >, below.b + 30);
	}
	for (i = 0; i < W; i += 9)
	{
		const Color a = GetImageColor (before, (int) i, 10);
		const Color b = GetImageColor (after, (int) i, 10);

		g_assert_cmpint (abs (a.r - b.r) + abs (a.g - b.g) + abs (a.b - b.b), <, 4);
	}
	UnloadImage (before);
	UnloadImage (after);
	{
		LrgSurfaceDropsRenderer   *look = lrg_surface_drops_component_get_renderer (c);
		g_autoptr(LrgSurfaceDropsRenderer) other = lrg_surface_drops_renderer_new ();
		g_autoptr(LrgLiquidMatter) ink = lrg_liquid_matter_new_preset ("ink");
		Image                      again;

		lrg_surface_drops_renderer_set_stain (look, ink);
		lrg_surface_drops_renderer_set_stain (look, NULL);
		/* so large that no drop is */
		lrg_surface_drops_renderer_set_smallest (look, 1000.0f);
		lrg_surface_drops_add_film (d, NULL, 0.0f, 1e-4, 10.0f);
		again = draw (world, renderer);
		UnloadImage (again);
		lrg_surface_drops_renderer_set_smallest (look, 2.0f);
		lrg_surface_drops_renderer_release_gpu (look);
		again = draw (world, renderer);
		UnloadImage (again);
		g_assert_cmpuint (lrg_surface_drops_renderer_draw (look, d, lrg_world3d_renderer_get_light_set (renderer)), <=, 1);
		lrg_surface_drops_renderer_release_gpu (look);
		lrg_surface_drops_renderer_release_gpu (other);
	}
	lrg_world3d_renderer_release (renderer);
	g_object_unref (renderer);
}

int
main (int    argc,
      char **argv)
{
	int result;

	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", TRUE);
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	if (g_getenv ("DISPLAY") != NULL)
	{
		SetTraceLogLevel (LOG_WARNING);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (W, H, "drops");
		if (!IsWindowReady ())
			g_clear_object (&window);
	}
	g_test_add_func ("/surface-drops/level/basin", test_basin);
	g_test_add_func ("/surface-drops/level/cloth", test_cloth);
	g_test_add_func ("/surface-drops/level/props", test_props);
	g_test_add_func ("/surface-drops/level/switch", test_switch);
	g_test_add_func ("/surface-drops/level/save", test_save);
	g_test_add_func ("/surface-drops/level/landed", test_landed);
	g_test_add_func ("/surface-drops/level/steam", test_steam);
	g_test_add_func ("/surface-drops/level/splashes", test_splashes);
	g_test_add_func ("/surface-drops/level/condition", test_condition);
	g_test_add_func ("/surface-drops/level/weight", test_weight);
	g_test_add_func ("/surface-drops/level/lens", test_lens);
	result = g_test_run ();
	g_clear_object (&window);
	return result;
}
