/* test-nav-rebaker.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgNavRebaker: a wall across a corridor blocks the way; removing its
 * solid and letting the rebaker debounce and bake on its worker opens a
 * path; the worker's mesh equals a synchronous bake of the same input.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

static const gfloat extents[3] = { 1.0f, 1.0f, 1.0f };

static void
quad (GArray       *tris,
      const gfloat *a,
      const gfloat *b,
      const gfloat *c,
      const gfloat *d)
{
	g_array_append_vals (tris, a, 3);
	g_array_append_vals (tris, b, 3);
	g_array_append_vals (tris, c, 3);
	g_array_append_vals (tris, a, 3);
	g_array_append_vals (tris, c, 3);
	g_array_append_vals (tris, d, 3);
}

static void
box (GArray *tris,
     gfloat  x0,
     gfloat  y0,
     gfloat  z0,
     gfloat  x1,
     gfloat  y1,
     gfloat  z1)
{
	const gfloat p[8][3] = {
		{ x0, y0, z0 }, { x1, y0, z0 }, { x1, y0, z1 }, { x0, y0, z1 },
		{ x0, y1, z0 }, { x1, y1, z0 }, { x1, y1, z1 }, { x0, y1, z1 },
	};

	quad (tris, p[0], p[1], p[2], p[3]);
	quad (tris, p[4], p[5], p[6], p[7]);
	quad (tris, p[0], p[1], p[5], p[4]);
	quad (tris, p[1], p[2], p[6], p[5]);
	quad (tris, p[2], p[3], p[7], p[6]);
	quad (tris, p[3], p[0], p[4], p[7]);
}

/* corridor:
 * A 20 x 6 m floor, and a 0.5 m wall across it at x = 10 as solid 1. */
static LrgNavRebaker *
corridor (void)
{
	LrgNavRebaker    *rb = lrg_nav_rebaker_new ();
	g_autoptr(GArray) floor = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) wall = g_array_new (FALSE, FALSE, sizeof (gfloat));
	const gfloat      a[3] = { 0.0f, 0.0f, -3.0f };
	const gfloat      b[3] = { 20.0f, 0.0f, -3.0f };
	const gfloat      c[3] = { 20.0f, 0.0f, 3.0f };
	const gfloat      d[3] = { 0.0f, 0.0f, 3.0f };

	quad (floor, a, b, c, d);
	lrg_nav_rebaker_add_triangles (rb, (const gfloat *) floor->data, floor->len, TRUE);
	box (wall, 9.75f, 0.0f, -3.5f, 10.25f, 3.0f, 3.5f);
	lrg_nav_rebaker_set_solid (rb, 1, (const gfloat *) wall->data, wall->len);
	return rb;
}

static gboolean
has_path (LrgNavPolyMesh *mesh)
{
	const gfloat      from[3] = { 2.0f, 0.0f, 0.0f };
	const gfloat      to[3] = { 18.0f, 0.0f, 0.0f };
	g_autofree gfloat *p = NULL;
	guint             n = 0;

	p = lrg_nav_poly_mesh_find_path (mesh, from, to, extents, 0, NULL, NULL, NULL, &n, NULL);
	return p != NULL && n >= 6;
}

static void
on_rebaked (LrgNavRebaker  *rb,
            LrgNavPolyMesh *mesh,
            guint          *count)
{
	(*count)++;
}

static void
test_wall_opens (void)
{
	g_autoptr(LrgNavRebaker) rb = corridor ();
	g_autoptr(GError)        error = NULL;
	guint                    signals = 0;
	guint                    i;

	g_signal_connect (rb, "rebaked", G_CALLBACK (on_rebaked), &signals);
	g_assert_null (lrg_nav_rebaker_get_nav_mesh (rb));
	g_assert_true (lrg_nav_rebaker_is_pending (rb));
	g_assert_true (lrg_nav_rebaker_bake_now (rb, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_nav_rebaker_is_pending (rb));
	g_assert_cmpuint (lrg_nav_rebaker_get_bake_count (rb), ==, 1);
	g_assert_cmpuint (signals, ==, 1);
	g_assert_false (has_path (lrg_nav_rebaker_get_nav_mesh (rb)));

	/* the wall breaks: after the debounce the worker bakes, the next
	 * update swaps the new mesh in */
	g_object_set (rb, "debounce", 0.2, NULL);
	g_assert_true (lrg_nav_rebaker_remove_solid (rb, 1));
	g_assert_false (lrg_nav_rebaker_remove_solid (rb, 1));
	g_assert_cmpuint (lrg_nav_rebaker_get_solid_count (rb), ==, 0);
	g_assert_false (lrg_nav_rebaker_update (rb, 0.1));
	g_assert_false (lrg_nav_rebaker_is_baking (rb));
	g_assert_false (lrg_nav_rebaker_update (rb, 0.15));
	g_assert_true (lrg_nav_rebaker_is_baking (rb));
	/* the old mesh is in use meanwhile */
	g_assert_false (has_path (lrg_nav_rebaker_get_nav_mesh (rb)));
	lrg_nav_rebaker_wait (rb);
	for (i = 0; i < 10 && !lrg_nav_rebaker_update (rb, 0.016); i++)
		lrg_nav_rebaker_wait (rb);
	g_assert_cmpuint (lrg_nav_rebaker_get_bake_count (rb), ==, 2);
	g_assert_cmpuint (signals, ==, 2);
	g_assert_false (lrg_nav_rebaker_is_baking (rb));
	g_assert_false (lrg_nav_rebaker_is_pending (rb));
	g_assert_true (has_path (lrg_nav_rebaker_get_nav_mesh (rb)));
}

/* The worker's bake of an input equals the synchronous one. */
static void
test_worker_equals_sync (void)
{
	g_autoptr(LrgNavRebaker)  a = corridor ();
	g_autoptr(LrgNavRebaker)  b = corridor ();
	g_autoptr(LrgNavPolyMesh) agent = lrg_nav_poly_mesh_new ();
	g_autofree gchar         *da = NULL;
	g_autofree gchar         *db = NULL;
	guint                     i;

	g_object_set (agent, "agent-radius", 0.35f, NULL);
	lrg_nav_rebaker_set_agent (a, agent);
	lrg_nav_rebaker_set_agent (b, agent);
	g_object_set (a, "debounce", 0.0, NULL);
	g_assert_true (lrg_nav_rebaker_bake_now (b, NULL));
	for (i = 0; i < 100 && lrg_nav_rebaker_get_nav_mesh (a) == NULL; i++)
	{
		lrg_nav_rebaker_update (a, 0.016);
		lrg_nav_rebaker_wait (a);
	}
	g_assert_nonnull (lrg_nav_rebaker_get_nav_mesh (a));
	da = lrg_nav_poly_mesh_get_input_digest (lrg_nav_rebaker_get_nav_mesh (a));
	db = lrg_nav_poly_mesh_get_input_digest (lrg_nav_rebaker_get_nav_mesh (b));
	g_assert_cmpstr (da, ==, db);
	{
		gfloat r;

		g_object_get (lrg_nav_rebaker_get_nav_mesh (a), "agent-radius", &r, NULL);
		g_assert_cmpfloat (r, ==, 0.35f);
	}
}

/* A change during a bake leads to another bake; dropping the rebaker
 * mid-bake is safe. */
static void
test_change_during_bake (void)
{
	g_autoptr(LrgNavRebaker) rb = corridor ();
	g_autoptr(GArray)        pillar = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint                    i;

	g_object_set (rb, "debounce", 0.0, NULL);
	lrg_nav_rebaker_update (rb, 0.016);
	g_assert_true (lrg_nav_rebaker_is_baking (rb));
	box (pillar, 4.0f, 0.0f, -0.5f, 5.0f, 3.0f, 0.5f);
	lrg_nav_rebaker_set_solid (rb, 2, (const gfloat *) pillar->data, pillar->len);
	lrg_nav_rebaker_remove_solid (rb, 1);
	for (i = 0; i < 200 && lrg_nav_rebaker_get_bake_count (rb) < 2; i++)
	{
		lrg_nav_rebaker_wait (rb);
		lrg_nav_rebaker_update (rb, 0.016);
	}
	lrg_nav_rebaker_wait (rb);
	lrg_nav_rebaker_update (rb, 0.016);
	g_assert_cmpuint (lrg_nav_rebaker_get_bake_count (rb), >=, 2);
	g_assert_true (has_path (lrg_nav_rebaker_get_nav_mesh (rb)));

	/* mid-bake drop */
	{
		LrgNavRebaker *gone = corridor ();

		g_object_set (gone, "debounce", 0.0, NULL);
		lrg_nav_rebaker_update (gone, 0.016);
		g_object_unref (gone);
	}
	/* bad input is ignored */
	lrg_nav_rebaker_add_triangles (rb, NULL, 0, TRUE);
	lrg_nav_rebaker_set_solid (rb, 3, (const gfloat *) pillar->data, 4);
	g_assert_cmpuint (lrg_nav_rebaker_get_solid_count (rb), ==, 1);
}

/* An input that does not bake (no walkable triangles) fails once and
 * then waits for a change instead of retrying every update. */
static void
test_failure_waits (void)
{
	g_autoptr(LrgNavRebaker) rb = lrg_nav_rebaker_new ();
	g_autoptr(GArray)        pillar = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GError)        error = NULL;
	guint                    i;

	box (pillar, 0.0f, 0.0f, 0.0f, 1.0f, 2.0f, 1.0f);
	lrg_nav_rebaker_set_solid (rb, 1, (const gfloat *) pillar->data, pillar->len);
	g_object_set (rb, "debounce", 0.0, NULL);
	g_assert_false (lrg_nav_rebaker_bake_now (rb, &error));
	g_assert_nonnull (error);
	for (i = 0; i < 50; i++)
	{
		lrg_nav_rebaker_update (rb, 0.016);
		g_assert_false (lrg_nav_rebaker_is_baking (rb));
	}
	g_assert_cmpuint (lrg_nav_rebaker_get_bake_count (rb), ==, 0);
	/* a change: it tries again (on the worker) */
	lrg_nav_rebaker_remove_solid (rb, 1);
	lrg_nav_rebaker_set_solid (rb, 1, (const gfloat *) pillar->data, pillar->len);
	lrg_nav_rebaker_update (rb, 0.016);
	g_assert_true (lrg_nav_rebaker_is_baking (rb));
	lrg_nav_rebaker_wait (rb);
	lrg_nav_rebaker_update (rb, 0.016);
	for (i = 0; i < 20; i++)
	{
		lrg_nav_rebaker_update (rb, 0.016);
		g_assert_false (lrg_nav_rebaker_is_baking (rb));
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/nav-rebaker/wall-opens", test_wall_opens);
	g_test_add_func ("/nav-rebaker/worker-equals-sync", test_worker_equals_sync);
	g_test_add_func ("/nav-rebaker/change-during-bake", test_change_during_bake);
	g_test_add_func ("/nav-rebaker/failure-waits", test_failure_waits);
	return g_test_run ();
}
