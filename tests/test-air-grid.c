/* test-air-grid.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirGrid: volumes and areas against the numbers of the shapes, no leaks
 * through thin and slanted walls on any level, rooms and openings, changes
 * against a grid made from nothing, rays against planes, voxel worlds, worlds
 * and threads.  Runs without a display.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

/* A box from corner to corner. */
static guint
box (LrgAirGrid *grid,
     gfloat      x0,
     gfloat      y0,
     gfloat      z0,
     gfloat      x1,
     gfloat      y1,
     gfloat      z1,
     guint       material)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       m[16];

	lrg_math3d_identity (m);
	m[12] = 0.5f * (x0 + x1);
	m[13] = 0.5f * (y0 + y1);
	m[14] = 0.5f * (z0 + z1);
	return lrg_air_grid_add_box (grid, half, m, material);
}

/* Six slabs of thickness @t around the inside @a to @b. */
static void
room (LrgAirGrid   *grid,
      const gfloat *a,
      const gfloat *b,
      gfloat        t,
      guint         material)
{
	box (grid, a[0] - t, a[1] - t, a[2] - t, a[0], b[1] + t, b[2] + t, material);
	box (grid, b[0], a[1] - t, a[2] - t, b[0] + t, b[1] + t, b[2] + t, material);
	box (grid, a[0] - t, a[1] - t, a[2] - t, b[0] + t, a[1], b[2] + t, material);
	box (grid, a[0] - t, b[1], a[2] - t, b[0] + t, b[1] + t, b[2] + t, material);
	box (grid, a[0] - t, a[1] - t, a[2] - t, b[0] + t, b[1] + t, a[2], material);
	box (grid, a[0] - t, a[1] - t, b[2], b[0] + t, b[1] + t, b[2] + t, material);
}

static void
door_matrix (gfloat  hinge_x,
             gfloat  hinge_y,
             gfloat  hinge_z,
             gfloat  half_width,
             gfloat  degrees,
             gfloat *out)
{
	const gfloat axis[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat at[3] = { hinge_x, hinge_y, hinge_z };
	gfloat       q[4];
	gfloat       turn[16];
	gfloat       shift[16];

	lrg_math3d_quat_from_axis_angle (axis, degrees * (gfloat) (G_PI / 180.0), q);
	lrg_math3d_compose_quat (at, q, one, turn);
	lrg_math3d_identity (shift);
	shift[12] = half_width;
	lrg_math3d_multiply (turn, shift, out);
}

/* The cells of @level that can be reached from the one at @point, and the
 * volume of them in m3. */
static guint8 *
reach (LrgAirSnapshot *snap,
       guint           level,
       const gfloat   *point,
       gdouble        *out_volume)
{
	const gfloat      h = lrg_air_snapshot_get_cell_size (snap, level);
	g_autoptr(GArray) queue = g_array_new (FALSE, FALSE, 3 * sizeof (gint));
	guint8           *seen;
	guint             n[3];
	gfloat            origin[3];
	gint              c[3];
	guint             head;
	guint             k;
	gdouble           volume = 0.0;

	lrg_air_snapshot_get_n_cells (snap, level, n);
	lrg_air_snapshot_get_origin (snap, origin);
	seen = g_malloc0 ((gsize) n[0] * n[1] * n[2]);
	for (k = 0; k < 3; k++)
		c[k] = (gint) floorf ((point[k] - origin[k]) / h);
	g_array_append_vals (queue, c, 1);
	seen[(guint) c[0] + n[0] * ((guint) c[1] + n[1] * (guint) c[2])] = 1;
	for (head = 0; head < queue->len; head++)
	{
		LrgAirCell cell;
		gint       at[3];

		memcpy (at, queue->data + (gsize) head * sizeof at, sizeof at);
		lrg_air_snapshot_get_cell (snap, level, at[0], at[1], at[2], &cell);
		volume += (gdouble) cell.volume * h * h * h;
		for (k = 0; k < 6; k++)
		{
			gint       d[3] = { at[0], at[1], at[2] };
			LrgAirCell other;
			gfloat     open;
			gsize      i;

			d[k / 2u] += k & 1u ? 1 : -1;
			if (!lrg_air_snapshot_get_cell (snap, level, d[0], d[1], d[2], &other))
				continue;
			open = k & 1u ? cell.face[k / 2u] : other.face[k / 2u];
			i = (gsize) d[0] + n[0] * ((gsize) d[1] + n[1] * (gsize) d[2]);
			if (open <= 0.0f || seen[i])
				continue;
			g_assert_cmpfloat (other.volume, >, 0.0f);
			seen[i] = 1;
			g_array_append_vals (queue, d, 1);
		}
	}
	*out_volume = volume;
	return seen;
}

static gboolean
is_seen (LrgAirSnapshot *snap,
         guint           level,
         const guint8   *seen,
         const gfloat   *point)
{
	const gfloat h = lrg_air_snapshot_get_cell_size (snap, level);
	gfloat       origin[3];
	guint        n[3];

	lrg_air_snapshot_get_n_cells (snap, level, n);
	lrg_air_snapshot_get_origin (snap, origin);
	return seen[(guint) ((point[0] - origin[0]) / h)
	            + n[0] * ((guint) ((point[1] - origin[1]) / h) + n[1] * (guint) ((point[2] - origin[2]) / h))] != 0;
}

/* ==========================================================================
 * Materials
 * ========================================================================== */

static void
test_materials (void)
{
	g_autoptr(LrgAirMaterial) tile = lrg_air_material_new_preset ("tile");
	g_autoptr(LrgAirMaterial) board = lrg_air_material_new_preset ("gypsum-board");
	g_autoptr(LrgAirMaterial) oak = lrg_air_material_new_guess ("Old oak door 02.png");
	g_autoptr(LrgAirMaterial) wall = lrg_air_material_new_guess ("bricks_red");
	g_autoptr(LrgAirMaterial) any = lrg_air_material_new_guess (NULL);
	g_autoptr(LrgAirMaterial) copy = lrg_air_material_copy (board);
	const gchar *const       *names = lrg_air_material_list_presets ();
	guint                     i;
	guint                     b;

	/* the published rows */
	g_assert_cmpfloat (lrg_air_material_get_absorption (tile, 1), ==, 0.01f);
	g_assert_cmpfloat (lrg_air_material_get_absorption (tile, 6), ==, 0.02f);
	g_assert_cmpfloat (lrg_air_material_get_absorption (board, 1), ==, 0.29f);
	g_assert_cmpfloat (lrg_air_material_get_absorption (board, 3), ==, 0.05f);
	g_assert_cmpfloat_with_epsilon (lrg_air_material_get_reflection (board, 3), 0.95f, 1e-6f);
	g_assert_cmpstr (lrg_air_material_get_name (oak), ==, "wood");
	g_assert_cmpstr (lrg_air_material_get_name (wall), ==, "brick");
	g_assert_cmpstr (lrg_air_material_get_name (any), ==, "plaster");
	g_assert_true (lrg_air_material_equal (board, copy));
	lrg_air_material_set_leakage (copy, 0.01f);
	g_assert_false (lrg_air_material_equal (board, copy));
	/* mass law: 20 kg/m2 at 500 Hz lose 20 log10 (10000) - 47 = 33 dB */
	g_assert_cmpfloat_with_epsilon (-10.0f * log10f (lrg_air_material_get_transmission (board, 3)), 33.0f, 0.01f);
	g_assert_null (lrg_air_material_new_preset ("unobtainium"));
	g_assert_cmpfloat (lrg_air_band_frequency (4), ==, 1000.0f);
	{
		gfloat conductivity;
		gfloat density;
		gfloat capacity;
		gfloat bands[LRG_AIR_N_BANDS] = { 2.0f, 0.5f, -1.0f, };

		g_assert_cmpfloat (lrg_air_material_get_leakage (copy), ==, 0.01f);
		lrg_air_material_set_wall_mass (copy, 200.0f);
		g_assert_cmpfloat (lrg_air_material_get_wall_mass (copy), ==, 200.0f);
		/* what leaks passes whatever the mass */
		g_assert_cmpfloat (lrg_air_material_get_transmission (copy, 7), >=, 0.01f);
		lrg_air_material_set_scattering (copy, bands);
		g_assert_cmpfloat (lrg_air_material_get_scattering (copy, 0), ==, 1.0f);
		g_assert_cmpfloat (lrg_air_material_get_scattering (copy, 2), ==, 0.0f);
		lrg_air_material_set_thermal (copy, 1.0f, 2.0f, 3.0f);
		lrg_air_material_get_thermal (copy, &conductivity, &density, &capacity);
		g_assert_cmpfloat (conductivity * 100.0f + density * 10.0f + capacity, ==, 123.0f);
	}
	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(LrgAirMaterial) m = lrg_air_material_new_preset (names[i]);

		for (b = 0; b < LRG_AIR_N_BANDS; b++)
		{
			g_assert_cmpfloat (lrg_air_material_get_absorption (m, b), >=, 0.0f);
			g_assert_cmpfloat (lrg_air_material_get_absorption (m, b), <=, 1.0f);
			g_assert_cmpfloat (lrg_air_material_get_scattering (m, b), <=, 1.0f);
			g_assert_cmpfloat (lrg_air_material_get_transmission (m, b), <=, 1.0f);
		}
	}
}

/* ==========================================================================
 * Volumes and leaks
 * ========================================================================== */

/* Walls that lie nowhere near the lattice: volume and area are still right. */
static void
test_box_room (void)
{
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { 6.0f, 4.0f, 6.0f };
	const gfloat              a[3] = { 1.03f, 0.57f, 0.91f };
	const gfloat              b[3] = { 4.87f, 3.02f, 4.58f };
	const gfloat              inside[3] = { 3.0f, 1.5f, 3.0f };
	const gfloat              outside[3] = { 0.4f, 3.7f, 0.4f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirMaterial) tile = lrg_air_material_new_preset ("tile");
	g_autoptr(LrgAirSnapshot) snap = NULL;
	const LrgAirRoom         *r;
	const gdouble             volume = (4.87 - 1.03) * (3.02 - 0.57) * (4.58 - 0.91);
	const gdouble             area = 2.0 * (3.84 * 2.45 + 3.84 * 3.67 + 2.45 * 3.67);
	guint                     material;
	guint                     level;

	material = lrg_air_grid_add_material (grid, tile);
	g_assert_cmpuint (material, ==, 2);
	g_assert_cmpuint (lrg_air_grid_add_material (grid, tile), ==, 2);
	room (grid, a, b, 0.06f, material);
	g_assert_true (lrg_air_grid_update (grid));
	g_assert_false (lrg_air_grid_update (grid));
	snap = lrg_air_grid_ref_snapshot (grid);
	for (level = 0; level < LRG_AIR_N_LEVELS; level++)
	{
		gdouble            found = 0.0;
		g_autofree guint8 *seen = reach (snap, level, inside, &found);

		g_test_message ("level %u: %.3f m3 of %.3f", level, found, volume);
		g_assert_false (is_seen (snap, level, seen, outside));
		g_assert_cmpfloat_with_epsilon (found, volume, 0.02 * volume);
	}
	r = lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, inside));
	g_assert_nonnull (r);
	g_assert_false (r->outside);
	g_test_message ("room: %.3f m3 of %.3f, %.2f m2 of %.2f", r->volume, volume, r->surface, area);
	g_assert_cmpfloat_with_epsilon (r->volume, volume, 0.02 * volume);
	g_assert_cmpfloat_with_epsilon (r->surface, area, 0.05 * area);
	g_assert_cmpfloat_with_epsilon (r->absorption[3], area * 0.01, 0.05 * area * 0.01);
	g_assert_cmpfloat_with_epsilon (r->center[0], 2.95f, 0.03f);
	g_assert_cmpfloat_with_epsilon (r->center[1], 1.795f, 0.03f);
	g_assert_cmpuint (lrg_air_snapshot_get_n_openings (snap), ==, 0);
	r = lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, outside));
	g_assert_true (r != NULL && r->outside);
}

/* A sheet without thickness, turned to many angles, parts a closed grid. */
static void
test_no_leaks (void)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 4.0f, 4.0f, 4.0f };
	guint        turn;

	for (turn = 0; turn < 24; turn++)
	{
		g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
		g_autoptr(LrgAirSnapshot) snap = NULL;
		gfloat                    euler[3] = { 0.13f * (gfloat) turn, 0.29f * (gfloat) turn, 0.41f * (gfloat) turn };
		const gfloat              at[3] = { 2.0f + 0.017f * (gfloat) turn, 2.0f, 2.0f };
		const gfloat              one[3] = { 1.0f, 1.0f, 1.0f };
		const gfloat              sheet[12] = { -9.0f, 0.0f, -9.0f, 9.0f, 0.0f, -9.0f, 9.0f, 0.0f, 9.0f, -9.0f, 0.0f, 9.0f };
		const guint32             indices[6] = { 0, 2, 1, 0, 3, 2 };
		gfloat                    q[4];
		gfloat                    m[16];
		gfloat                    up[3] = { 0.0f, 1.0f, 0.0f };
		gfloat                    n[3];
		gfloat                    p[2][3];
		guint                     level;
		guint                     k;

		lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
		lrg_math3d_euler_to_quat (euler, q);
		lrg_math3d_compose_quat (at, q, one, m);
		lrg_math3d_quat_rotate_vector (q, up, n);
		lrg_air_grid_add_mesh (grid, sheet, 12, indices, 6, m, 1, NULL);
		lrg_air_grid_update (grid);
		snap = lrg_air_grid_ref_snapshot (grid);
		for (k = 0; k < 3; k++)
		{
			p[0][k] = at[k] + n[k] * 1.3f;
			p[1][k] = at[k] - n[k] * 1.3f;
		}
		for (level = 0; level < LRG_AIR_N_LEVELS; level++)
		{
			gdouble            volume[2];
			g_autofree guint8 *above = reach (snap, level, p[0], &volume[0]);
			g_autofree guint8 *below = reach (snap, level, p[1], &volume[1]);

			g_assert_false (is_seen (snap, level, above, p[1]));
			g_assert_false (is_seen (snap, level, below, p[0]));
			/* all the air is on one side or the other */
			g_assert_cmpfloat_with_epsilon (volume[0] + volume[1], 64.0, level == 2 ? 3.5 : 1.6);
		}
	}
}

/* ==========================================================================
 * Rooms and changes
 * ========================================================================== */

/* Two rooms, a corridor beside them and the world outside:
 *
 *   z 6 +--------+--------+
 *       |   A    |   B    window (1.2 x 1.2)
 *     3 +--door--+--gap---+
 *       |     corridor    |  1.6 wide
 *   1.4 +-----------------+
 */
typedef struct
{
	LrgAirGrid *grid;
	guint       door;
	guint       pane;
} House;

static void
house_init (House *h,
            gfloat cell)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 12.0f, 4.0f, 8.0f };
	const gfloat half[3] = { 0.45f, 1.0f, 0.02f };
	gfloat       m[16];

	h->grid = lrg_air_grid_new (min, size, cell);
	box (h->grid, -1.0f, -1.0f, -1.0f, 13.0f, 0.5f, 9.0f, 1);        /* ground */
	box (h->grid, 1.9f, 0.5f, 1.3f, 10.1f, 3.1f, 1.4f, 1);           /* front */
	box (h->grid, 1.9f, 0.5f, 6.0f, 10.1f, 3.1f, 6.1f, 1);           /* back */
	box (h->grid, 1.9f, 0.5f, 1.3f, 2.0f, 3.1f, 6.1f, 1);            /* left */
	/* right, with a window at z 3.9 .. 5.1, y 1.4 .. 2.6 */
	box (h->grid, 10.0f, 0.5f, 1.3f, 10.1f, 3.1f, 3.9f, 1);
	box (h->grid, 10.0f, 0.5f, 5.1f, 10.1f, 3.1f, 6.1f, 1);
	box (h->grid, 10.0f, 0.5f, 3.9f, 10.1f, 1.4f, 5.1f, 1);
	box (h->grid, 10.0f, 2.6f, 3.9f, 10.1f, 3.1f, 5.1f, 1);
	h->pane = box (h->grid, 10.03f, 1.4f, 3.9f, 10.05f, 2.6f, 5.1f, 1);
	box (h->grid, 1.9f, 3.0f, 1.3f, 10.1f, 3.1f, 6.1f, 1);           /* roof */
	box (h->grid, 5.95f, 0.5f, 3.0f, 6.05f, 3.1f, 6.1f, 1);          /* between A and B */
	/* corridor wall with two door holes 0.9 x 2.0: x 3.5 .. 4.4 and 7.5 .. 8.4 */
	box (h->grid, 1.9f, 0.5f, 3.0f, 3.5f, 3.1f, 3.1f, 1);
	box (h->grid, 4.4f, 0.5f, 3.0f, 7.5f, 3.1f, 3.1f, 1);
	box (h->grid, 8.4f, 0.5f, 3.0f, 10.1f, 3.1f, 3.1f, 1);
	box (h->grid, 3.5f, 2.5f, 3.0f, 4.4f, 3.1f, 3.1f, 1);
	box (h->grid, 7.5f, 2.5f, 3.0f, 8.4f, 3.1f, 3.1f, 1);
	door_matrix (3.5f, 1.5f, 3.05f, 0.45f, 0.0f, m);
	h->door = lrg_air_grid_add_box (h->grid, half, m, 1);
	g_assert_true (lrg_air_grid_update (h->grid));
}

static void
turn_door (House *h,
           gfloat degrees)
{
	gfloat m[16];

	door_matrix (3.5f, 1.5f, 3.05f, 0.45f, degrees, m);
	lrg_air_grid_set_shape_matrix (h->grid, h->door, m);
	lrg_air_grid_update (h->grid);
}

static const gfloat in_a[3] = { 3.0f, 1.5f, 4.5f };
static const gfloat in_b[3] = { 8.0f, 1.5f, 4.5f };
static const gfloat in_hall[3] = { 6.0f, 1.5f, 2.2f };
static const gfloat in_open[3] = { 11.3f, 3.5f, 7.0f };

/* The opening between the rooms at two points. */
static const LrgAirOpening *
between (LrgAirSnapshot *snap,
         const gfloat   *p,
         const gfloat   *q)
{
	guint a = lrg_air_snapshot_get_room_at (snap, p);
	guint b = lrg_air_snapshot_get_room_at (snap, q);
	guint i;

	for (i = 0; i < lrg_air_snapshot_get_n_openings (snap); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (snap, i);

		if (o->room_a == MIN (a, b) && o->room_b == MAX (a, b))
			return o;
	}
	return NULL;
}

static void
print_rooms (LrgAirSnapshot *snap)
{
	guint i;

	for (i = 0; i < lrg_air_snapshot_get_n_rooms (snap); i++)
	{
		const LrgAirRoom *r = lrg_air_snapshot_get_room (snap, i);

		g_test_message ("room %u%s: %.2f m3, %.1f m2, %.1f %.1f %.1f .. %.1f %.1f %.1f", r->id, r->outside ? " (outside)" : "",
		                r->volume, r->surface, r->min[0], r->min[1], r->min[2], r->max[0], r->max[1], r->max[2]);
	}
	for (i = 0; i < lrg_air_snapshot_get_n_openings (snap); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (snap, i);

		g_test_message ("opening %u - %u: %.2f m2 at %.2f %.2f %.2f", o->room_a, o->room_b, o->area, o->center[0], o->center[1],
		                o->center[2]);
	}
}

static void
test_rooms (void)
{
	House                     h;
	g_autoptr(LrgAirSnapshot) shut = NULL;
	g_autoptr(LrgAirSnapshot) half = NULL;
	g_autoptr(LrgAirSnapshot) open = NULL;
	g_autoptr(LrgAirSnapshot) broken = NULL;
	const LrgAirOpening      *o;
	const LrgAirRoom         *r;
	guint                     a;
	guint                     b;
	guint                     hall;
	gfloat                    lo[3];
	gfloat                    hi[3];

	house_init (&h, 0.125f);
	shut = lrg_air_grid_ref_snapshot (h.grid);
	print_rooms (shut);
	a = lrg_air_snapshot_get_room_at (shut, in_a);
	b = lrg_air_snapshot_get_room_at (shut, in_b);
	hall = lrg_air_snapshot_get_room_at (shut, in_hall);
	g_assert_cmpuint (a, !=, 0);
	g_assert_cmpuint (b, !=, 0);
	g_assert_cmpuint (hall, !=, 0);
	g_assert_cmpuint (a, !=, b);
	g_assert_cmpuint (a, !=, hall);
	g_assert_cmpuint (b, !=, hall);
	g_assert_cmpuint (lrg_air_snapshot_get_n_rooms (shut), ==, 4);
	r = lrg_air_snapshot_find_room (shut, a);
	g_assert_cmpfloat_with_epsilon (r->volume, 3.95f * 2.5f * 2.9f, 0.8f);
	g_assert_null (between (shut, in_a, in_hall));
	g_assert_null (between (shut, in_b, in_open));
	/* the hole without a door: 0.9 x 2.0 */
	o = between (shut, in_b, in_hall);
	g_assert_nonnull (o);
	g_assert_cmpfloat_with_epsilon (o->area, 1.8f, 0.27f);
	g_assert_cmpfloat_with_epsilon (o->center[0], 7.95f, 0.1f);
	g_assert_cmpfloat_with_epsilon (o->center[1], 1.5f, 0.15f);
	g_assert_cmpfloat_with_epsilon (o->center[2], 3.05f, 0.3f);
	g_assert_cmpfloat (fabsf (o->normal[2]), >, 0.95f);

	/* the door opens; numbers of the rooms stay */
	turn_door (&h, -40.0f);
	half = lrg_air_grid_ref_snapshot (h.grid);
	turn_door (&h, -90.0f);
	open = lrg_air_grid_ref_snapshot (h.grid);
	print_rooms (open);
	g_assert_cmpuint (lrg_air_snapshot_get_room_at (open, in_a), ==, a);
	g_assert_cmpuint (lrg_air_snapshot_get_room_at (open, in_b), ==, b);
	g_assert_cmpuint (lrg_air_snapshot_get_room_at (open, in_hall), ==, hall);
	o = between (open, in_a, in_hall);
	g_assert_nonnull (o);
	g_assert_cmpfloat_with_epsilon (o->area, 1.8f, 0.3f);
	o = between (half, in_a, in_hall);
	g_assert_nonnull (o);
	/* from the edge of the leaf to the frame it shuts against: 0.62 m; cells
	 * of 25 cm see that within a third */
	g_test_message ("door at 40 degrees: %.2f m2 of %.2f", o->area, 2.0 * 2.0 * 0.9 * sin (G_PI / 9.0));
	g_assert_cmpfloat_with_epsilon (o->area, 1.23f, 0.41f);
	/* what a system must look at again is near the door, and the old picture
	 * is what it was */
	g_assert_true (lrg_air_snapshot_get_changed_box (open, lrg_air_snapshot_get_serial (half), lo, hi));
	g_assert_cmpfloat (hi[0], <=, 8.0f);
	g_assert_false (lrg_air_snapshot_get_changed_box (open, lrg_air_snapshot_get_serial (open), lo, hi));
	g_assert_null (between (shut, in_a, in_hall));

	/* the pane breaks */
	lrg_air_grid_set_shape_enabled (h.grid, h.pane, FALSE);
	g_assert_true (lrg_air_grid_update (h.grid));
	broken = lrg_air_grid_ref_snapshot (h.grid);
	print_rooms (broken);
	o = between (broken, in_b, in_open);
	g_assert_nonnull (o);
	g_assert_cmpfloat_with_epsilon (o->area, 1.44f, 0.3f);
	g_assert_cmpuint (lrg_air_snapshot_get_room_at (broken, in_b), ==, b);
	g_object_unref (h.grid);
}

/* A grid that was changed step by step has the cells of one made at once. */
static void
test_changes_match (void)
{
	House                     h;
	House                     fresh;
	g_autoptr(LrgAirSnapshot) one = NULL;
	g_autoptr(LrgAirSnapshot) two = NULL;
	guint                     level;
	guint                     n[3];
	guint                     x;
	guint                     y;
	guint                     z;

	house_init (&h, 0.125f);
	house_init (&fresh, 0.125f);
	turn_door (&h, -20.0f);
	turn_door (&h, -75.0f);
	turn_door (&h, -33.0f);
	lrg_air_grid_set_shape_enabled (h.grid, h.pane, FALSE);
	lrg_air_grid_update (h.grid);
	lrg_air_grid_set_shape_enabled (h.grid, h.pane, TRUE);
	lrg_air_grid_update (h.grid);
	{
		gfloat m[16];

		g_object_unref (fresh.grid);
		house_init (&fresh, 0.125f);
		door_matrix (3.5f, 1.5f, 3.05f, 0.45f, -33.0f, m);
		lrg_air_grid_set_shape_matrix (fresh.grid, fresh.door, m);
		/* closed and opened sides make it work out everything */
		lrg_air_grid_update (fresh.grid);
	}
	one = lrg_air_grid_ref_snapshot (h.grid);
	two = lrg_air_grid_ref_snapshot (fresh.grid);
	for (level = 0; level < LRG_AIR_N_LEVELS; level++)
	{
		lrg_air_snapshot_get_n_cells (one, level, n);
		for (z = 0; z < n[2]; z++)
			for (y = 0; y < n[1]; y++)
				for (x = 0; x < n[0]; x++)
				{
					LrgAirCell a;
					LrgAirCell b;

					lrg_air_snapshot_get_cell (one, level, (gint) x, (gint) y, (gint) z, &a);
					lrg_air_snapshot_get_cell (two, level, (gint) x, (gint) y, (gint) z, &b);
					a.room = b.room = 0;
					g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
				}
	}
	g_assert_cmpuint (lrg_air_snapshot_get_n_rooms (one), ==, lrg_air_snapshot_get_n_rooms (two));
	g_assert_cmpuint (lrg_air_snapshot_get_n_openings (one), ==, lrg_air_snapshot_get_n_openings (two));
	g_object_unref (h.grid);
	g_object_unref (fresh.grid);
}

/* ==========================================================================
 * On a thread of its own
 * ========================================================================== */

/* Every cell of @one is that of @two, and there are as many rooms. */
static void
same_cells (LrgAirSnapshot *one,
            LrgAirSnapshot *two)
{
	guint level;
	guint n[3];
	guint x;
	guint y;
	guint z;

	for (level = 0; level < LRG_AIR_N_LEVELS; level++)
	{
		lrg_air_snapshot_get_n_cells (one, level, n);
		for (z = 0; z < n[2]; z++)
			for (y = 0; y < n[1]; y++)
				for (x = 0; x < n[0]; x++)
				{
					LrgAirCell a;
					LrgAirCell b;

					lrg_air_snapshot_get_cell (one, level, (gint) x, (gint) y, (gint) z, &a);
					lrg_air_snapshot_get_cell (two, level, (gint) x, (gint) y, (gint) z, &b);
					a.room = b.room = 0;
					g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
				}
	}
	g_assert_cmpuint (lrg_air_snapshot_get_n_rooms (one), ==, lrg_air_snapshot_get_n_rooms (two));
	g_assert_cmpuint (lrg_air_snapshot_get_n_openings (one), ==, lrg_air_snapshot_get_n_openings (two));
}

/* A yard with @n x @n sheds of 4 x 3 x 4 m, 8 m apart, cells of 12.5 cm. */
static LrgAirGrid *
sheds (guint n)
{
	const gfloat min[3] = { 0.0f, -0.5f, 0.0f };
	const gfloat size[3] = { 8.0f * (gfloat) n, 7.5f, 8.0f * (gfloat) n };
	LrgAirGrid  *grid = lrg_air_grid_new (min, size, 0.125f);
	guint        i;

	box (grid, 0.0f, -0.5f, 0.0f, size[0], 0.0f, size[2], 1);
	for (i = 0; i < n * n; i++)
	{
		const gfloat a[3] = { 8.0f * (gfloat) (i % n) + 2.0f, 0.2f, 8.0f * (gfloat) (i / n) + 2.0f };
		const gfloat b[3] = { a[0] + 4.0f, 3.2f, a[2] + 4.0f };

		room (grid, a, b, 0.2f, 1);
	}
	return grid;
}

/* Shapes that come, go and move while the thread works count with the update
 * after that one, and in the end all is as if it had been done at once. */
static void
test_background (void)
{
	g_autoptr(LrgAirGrid)     grid = sheds (2);
	g_autoptr(LrgAirGrid)     fresh = sheds (2);
	g_autoptr(LrgAirSnapshot) before = lrg_air_grid_ref_snapshot (grid);
	g_autoptr(LrgAirSnapshot) one = NULL;
	g_autoptr(LrgAirSnapshot) two = NULL;
	g_autoptr(LrgAirMaterial) glass = lrg_air_material_new_preset ("glass");
	const guint               pane = lrg_air_grid_add_material (grid, glass);
	gfloat                    m[16];
	guint                     here = LRG_AIR_NO_SHAPE;
	guint                     stays;
	guint                     told = 0;
	guint                     while_busy = 0;
	guint                     i;

	g_assert_cmpuint (lrg_air_grid_add_material (fresh, glass), ==, pane);
	stays = box (grid, 3.0f, 0.2f, 3.0f, 3.1f, 2.0f, 4.0f, 1);
	for (i = 0; i < 300; i++)
	{
		const gfloat x = 2.5f + 0.01f * (gfloat) (i % 60u);

		while_busy += lrg_air_grid_is_updating (grid);
		/* one that lives for a frame or a few */
		if (here != LRG_AIR_NO_SHAPE && i % 3 == 0)
		{
			lrg_air_grid_remove_shape (grid, here);
			here = LRG_AIR_NO_SHAPE;
		}
		if (here == LRG_AIR_NO_SHAPE)
			here = box (grid, x, 0.2f, 10.5f, x + 0.5f, 1.2f, 11.0f, pane);
		door_matrix (3.5f + 0.001f * (gfloat) i, 1.5f, 3.05f, 0.45f, -0.2f * (gfloat) i, m);
		m[0] = m[5] = m[10] = 1.0f;
		m[2] = m[8] = 0.0f;
		lrg_air_grid_set_shape_matrix (grid, stays, m);
		lrg_air_grid_set_shape_enabled (grid, stays, i % 7 != 0);
		told += lrg_air_grid_update_in_background (grid, 0);
		g_usleep (2000);
	}
	lrg_air_grid_remove_shape (grid, here);
	lrg_air_grid_set_shape_enabled (grid, stays, TRUE);
	/* until nothing comes any more */
	while (lrg_air_grid_update_in_background (grid, 10000) || lrg_air_grid_is_updating (grid))
		told++;
	g_test_message ("%u snapshots in 300 frames; a thread was at work in %u", told, while_busy);
	g_assert_cmpuint (told, >, 2);
	g_assert_cmpuint (while_busy, >, 10);
	g_assert_false (lrg_air_grid_update (grid));

	lrg_air_grid_set_shape_matrix (fresh, box (fresh, 3.0f, 0.2f, 3.0f, 3.1f, 2.0f, 4.0f, 1), m);
	while (lrg_air_grid_update (fresh))
		;
	one = lrg_air_grid_ref_snapshot (grid);
	two = lrg_air_grid_ref_snapshot (fresh);
	same_cells (one, two);
	/* what was there first is as it was */
	g_assert_cmpuint (lrg_air_snapshot_get_serial (before), ==, 0);
	g_assert_cmpuint (lrg_air_snapshot_get_n_rooms (before), ==, 0);
}

/* The caller of a large one goes on at once, and may leave: a level that is
 * unloaded while its grid is made. */
static void
test_background_leaves (void)
{
	gdouble asked = 1.0;
	gdouble left = 1.0;
	guint   turn;

	/* shares of the work that goes on beside; other programs may hold up this
	 * thread or that one, but not each time */
	for (turn = 0; turn < 6 && (asked >= 0.1 || left >= 0.4); turn++)
	{
		LrgAirGrid *grid = sheds (10);
		gint64      start = g_get_monotonic_time ();
		gdouble     back;
		gdouble     whole;

		g_assert_false (lrg_air_grid_update_in_background (grid, 0));
		back = (gdouble) (g_get_monotonic_time () - start) * 1e-3;
		while (!lrg_air_grid_update_in_background (grid, 50))
			;
		whole = (gdouble) (g_get_monotonic_time () - start) * 1e-3;
		g_object_unref (grid);
		asked = MIN (asked, back / whole);

		grid = sheds (10);
		(void) lrg_air_grid_update_in_background (grid, 0);
		g_usleep ((gulong) (whole * 300.0));
		if (lrg_air_grid_is_updating (grid))
		{
			start = g_get_monotonic_time ();
			g_object_unref (grid);
			left = MIN (left, (gdouble) (g_get_monotonic_time () - start) * 1e-3 / whole);
		}
		else
			g_object_unref (grid);
		g_test_message ("%.0f ms of work: the caller had it back after %.4f of it, and left in the middle within %.2f", whole, asked, left);
	}
	g_assert_cmpfloat (asked, <, 0.1);
	g_assert_cmpfloat (left, <, 0.4);
}

/* ==========================================================================
 * Rays
 * ========================================================================== */

static void
test_rays (void)
{
	const gfloat              min[3] = { -4.0f, -4.0f, -4.0f };
	const gfloat              size[3] = { 8.0f, 8.0f, 8.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirMaterial) glass = lrg_air_material_new_preset ("glass");
	g_autoptr(LrgAirSnapshot) snap = NULL;
	const gfloat              half[3] = { 3.0f, 3.0f, 0.01f };
	const gfloat              axis[3] = { 0.267261f, 0.534522f, 0.801784f };
	const gfloat              one[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat              at[3] = { 0.11f, 0.05f, 0.07f };
	const gfloat              z[3] = { 0.0f, 0.0f, 1.0f };
	gfloat                    q[4];
	gfloat                    m[16];
	gfloat                    n[3];
	guint                     material;
	guint                     hits = 0;
	guint                     i;
	guint                     k;
	gdouble                   worst = 0.0;
	LrgAirHit                 hit;
	const gfloat              up[3] = { 0.0f, 2.0f, 0.0f };
	const gfloat              start[3] = { -3.6f, 1.0f, 3.3f };

	/* a pane 2 cm thick, turned about a slanted axis */
	material = lrg_air_grid_add_material (grid, glass);
	lrg_math3d_quat_from_axis_angle (axis, 0.7f, q);
	lrg_math3d_compose_quat (at, q, one, m);
	lrg_math3d_quat_rotate_vector (q, z, n);
	lrg_air_grid_add_box (grid, half, m, material);
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	for (i = 0; i < 400; i++)
	{
		gfloat  o[3];
		gfloat  d[3];
		gdouble along = 0.0;
		gdouble slope = 0.0;
		gdouble t;

		/* from 1.5 m above the pane to somewhere on its middle */
		for (k = 0; k < 3; k++)
		{
			o[k] = at[k] + n[k] * 1.5f + 0.3f * sinf ((gfloat) (i * (k + 3u)));
			d[k] = at[k] + 0.9f * sinf ((gfloat) (i * 7u + k * 2u)) * (1.0f - fabsf (n[k])) - o[k];
			along += n[k] * (o[k] - at[k]);
			slope += n[k] * d[k];
		}
		t = (along - 0.01) / -slope;
		if (!lrg_air_snapshot_trace (snap, o, d, 20.0f, &hit))
			continue;
		hits++;
		t *= sqrt ((gdouble) d[0] * d[0] + (gdouble) d[1] * d[1] + (gdouble) d[2] * d[2]);
		worst = MAX (worst, fabs (t - hit.distance));
		g_assert_cmpuint (hit.material, ==, material);
		g_assert_cmpfloat (hit.normal[0] * n[0] + hit.normal[1] * n[1] + hit.normal[2] * n[2], >, 0.995f);
	}
	g_test_message ("%u of 400 rays hit, worst distance off by %.4f m", hits, worst);
	g_assert_cmpuint (hits, ==, 400);
	g_assert_cmpfloat (worst, <, 0.03);
	/* up through the open top */
	g_assert_false (lrg_air_snapshot_trace (snap, start, up, 50.0f, NULL));
	/* a closed side is a wall */
	{
		const gfloat down[3] = { 0.0f, -1.0f, 0.0f };

		g_assert_true (lrg_air_snapshot_trace (snap, start, down, 50.0f, &hit));
		g_assert_cmpfloat_with_epsilon (hit.distance, 5.0f, 1e-3f);
	}
}

static void
unit (gfloat *d)
{
	const gfloat length = sqrtf (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);

	d[0] /= length;
	d[1] /= length;
	d[2] /= length;
}

/* Rays that go on from the wall they met, as sound does.  They began at the
 * wrong side of walls that stood beyond the middle between two points of the
 * lattice, and left the room.  Turned walls still lose some in the corners, in
 * proportion to the cells.  Between flat hard walls a ray that is mirrored
 * is a straight line through the images of the room, so every place it meets
 * the walls is known; and with what scatters by Lambert's law the mean way
 * between two walls is 4 V / S whatever the shape. */
static void
test_rays_stay_in (void)
{
	static const gfloat cells[3] = { 0.25f, 0.125f, 0.0625f };
	const gfloat        min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat        size[3] = { 6.0f, 4.0f, 6.0f };
	guint               c;
	guint               shift;
	guint               turned;

	for (c = 0; c < 3; c++)
		for (shift = 0; shift < 4; shift++)
			for (turned = 0; turned < 2; turned++)
			{
				const gfloat              off = 0.013f + 0.031f * (gfloat) shift;
				const gfloat              a[3] = { 1.3f + off, 1.0f + off, 1.5f + off };
				const gfloat              b[3] = { 3.7f + off, 2.5f + off, 3.58f + off };
				const gfloat              t = shift & 1u ? 0.02f : 0.2f;      /* thinner than a cell, too */
				const gfloat              axis[3] = { 0.36f, 0.48f, 0.8f };
				g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, cells[c]);
				g_autoptr(LrgAirMaterial) tile = lrg_air_material_new_preset ("tile");
				g_autoptr(LrgAirSnapshot) snap = NULL;
				g_autoptr(GRand)          rand = g_rand_new_with_seed (7);
				const guint               material = lrg_air_grid_add_material (grid, tile);
				gfloat                    side[3];
				gfloat                    middle[3];
				gfloat                    q[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
				gfloat                    back[4];
				gdouble                   length = 0.0;
				gdouble                   worst = 0.0;
				guint                     n_hits = 0;
				guint                     n = 0;
				guint                     lost = 0;
				guint                     i;
				guint                     k;
				guint                     w;

				if (turned)
					lrg_math3d_quat_from_axis_angle (axis, 0.4f, q);
				for (k = 0; k < 3; k++)
				{
					side[k] = b[k] - a[k];
					middle[k] = 0.5f * (a[k] + b[k]);
					back[k] = -q[k];
				}
				back[3] = q[3];
				for (w = 0; w < 6; w++)
				{
					const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
					gfloat       half[3] = { 0.5f * side[0] + t, 0.5f * side[1] + t, 0.5f * side[2] + t };
					gfloat       at[3] = { 0.0f, 0.0f, 0.0f };
					gfloat       m[16];

					half[w / 2u] = 0.5f * t;
					at[w / 2u] = (w & 1u ? 0.5f : -0.5f) * (side[w / 2u] + t);
					lrg_math3d_quat_rotate_vector (q, at, at);
					for (k = 0; k < 3; k++)
						at[k] += middle[k];
					lrg_math3d_compose_quat (at, q, one, m);
					lrg_air_grid_add_box (grid, half, m, material);
				}
				lrg_air_grid_update (grid);
				snap = lrg_air_grid_ref_snapshot (grid);
				for (i = 0; i < 400; i++)
				{
					const gboolean mirror = i < 100;
					gfloat         p[3];
					gfloat         d[3];
					gdouble        start[3];
					gdouble        way[3];
					gdouble        gone = 0.0;
					guint          bounce;

					for (k = 0; k < 3; k++)
					{
						p[k] = (gfloat) g_rand_double_range (rand, -0.4, 0.4) * side[k];
						d[k] = (gfloat) g_rand_double_range (rand, -1.0, 1.0);
					}
					unit (d);
					for (k = 0; k < 3; k++)
					{
						start[k] = p[k] + 0.5 * side[k];
						way[k] = d[k];
					}
					lrg_math3d_quat_rotate_vector (q, p, p);
					lrg_math3d_quat_rotate_vector (q, d, d);
					for (k = 0; k < 3; k++)
						p[k] += middle[k];
					for (bounce = 0; bounce < 60; bounce++)
					{
						LrgAirHit hit;
						gfloat    in[3];
						gfloat    facing = 0.0f;

						if (!lrg_air_snapshot_trace (snap, p, d, 100.0f, &hit))
						{
							lost++;
							break;
						}
						for (k = 0; k < 3; k++)
							in[k] = hit.position[k] - middle[k];
						lrg_math3d_quat_rotate_vector (back, in, in);
						for (k = 0; k < 3; k++)
							if (fabsf (in[k]) > 0.5f * side[k] + 0.02f)
								break;
						if (k < 3)
						{
							lost++;
							break;
						}
						n_hits++;
						gone += hit.distance;
						if (mirror && !turned && bounce < 12)
							for (k = 0; k < 3; k++)
							{
								/* the straight line, folded into the room */
								gdouble x = fabs (fmod (start[k] + way[k] * gone, 2.0 * side[k]));

								if (x > side[k])
									x = 2.0 * side[k] - x;
								worst = MAX (worst, fabs (x - (in[k] + 0.5 * side[k])));
							}
						if (!mirror && bounce > 0)
						{
							length += hit.distance;
							n++;
						}
						for (k = 0; k < 3; k++)
							facing += d[k] * hit.normal[k];
						if (mirror)
							for (k = 0; k < 3; k++)
								d[k] -= 2.0f * facing * hit.normal[k];
						else
						{
							gdouble z = g_rand_double_range (rand, -1.0, 1.0);
							gdouble turn = g_rand_double_range (rand, 0.0, 2.0 * G_PI);

							d[0] = hit.normal[0] * 1.0001f + (gfloat) (sqrt (1.0 - z * z) * cos (turn));
							d[1] = hit.normal[1] * 1.0001f + (gfloat) (sqrt (1.0 - z * z) * sin (turn));
							d[2] = hit.normal[2] * 1.0001f + (gfloat) z;
							unit (d);
						}
						/* 1 mm, and on a line that goes on as if there were no gap */
						for (k = 0; k < 3; k++)
							p[k] = hit.position[k] + hit.normal[k] * 1e-3f;
					}
				}
				{
					const gdouble volume = side[0] * side[1] * side[2];
					const gdouble surface = 2.0 * (side[0] * side[1] + side[1] * side[2] + side[2] * side[0]);

					g_test_message ("cells of %.4f m, walls of %.2f m moved by %.3f%s: %.2f %% of rays lost at a wall, 4V/S %.3f m, found %.3f, "
					                "worst place %.4f m", (gdouble) cells[c], (gdouble) t, (gdouble) off, turned ? ", turned" : "",
					                100.0 * lost / n_hits, 4.0 * volume / surface, length / n, worst);
					g_assert_cmpfloat ((gdouble) lost / n_hits, <, turned ? 0.1 * cells[c] : 0.005);
					g_assert_cmpfloat (fabs (length / n / (4.0 * volume / surface) - 1.0), <, 0.02);
					g_assert_cmpfloat (worst, <, 0.02);
				}
			}
}

/* ==========================================================================
 * Voxels and worlds
 * ========================================================================== */

static void
test_voxels (void)
{
	const gfloat                     min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                     size[3] = { 8.0f, 8.0f, 8.0f };
	g_autoptr(LrgVoxelBlockRegistry) registry = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelWorld)         world = lrg_voxel_world_new ();
	g_autoptr(LrgAirGrid)            grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirSnapshot)        snap = NULL;
	g_autoptr(LrgAirSnapshot)        after = NULL;
	g_autoptr(GError)                error = NULL;
	const gfloat                     inside[3] = { 3.5f, 2.5f, 3.5f };
	const gfloat                     outside[3] = { 7.5f, 7.5f, 7.5f };
	const LrgAirRoom                *r;
	const LrgAirOpening             *o;
	LrgAirCell                       cell;
	guint16                          brick;
	gint                             x;
	gint                             y;
	gint                             z;

	brick = lrg_voxel_block_registry_add (registry, "red_bricks", &error);
	g_assert_no_error (error);
	lrg_voxel_world_set_registry (world, registry);
	/* a hollow cube: outside 1 .. 6, inside 2 .. 5, 27 m3 */
	for (z = 1; z < 6; z++)
		for (y = 1; y < 6; y++)
			for (x = 1; x < 6; x++)
				if (x == 1 || x == 5 || y == 1 || y == 5 || z == 1 || z == 5)
					lrg_voxel_world_set_voxel (world, x, y, z, brick);
	g_assert_cmpuint (lrg_air_grid_add_voxels (grid, world), !=, LRG_AIR_NO_SHAPE);
	g_assert_true (lrg_air_grid_update (grid));
	snap = lrg_air_grid_ref_snapshot (grid);
	print_rooms (snap);
	r = lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, inside));
	g_assert_nonnull (r);
	g_assert_false (r->outside);
	g_assert_cmpfloat_with_epsilon (r->volume, 27.0f, 0.05f);
	g_assert_cmpfloat_with_epsilon (r->surface, 54.0f, 0.5f);
	lrg_air_snapshot_get_cell (snap, 0, 8, 12, 12, &cell);
	g_assert_cmpstr (lrg_air_material_get_name (lrg_air_snapshot_get_material (snap, cell.material)), ==, "brick");
	/* one block goes: a hole of a square metre */
	lrg_voxel_world_set_voxel (world, 5, 3, 3, 0);
	g_assert_true (lrg_air_grid_update (grid));
	after = lrg_air_grid_ref_snapshot (grid);
	print_rooms (after);
	o = between (after, inside, outside);
	g_assert_nonnull (o);
	g_assert_cmpfloat_with_epsilon (o->area, 1.0f, 0.1f);
	/* and comes back */
	lrg_voxel_world_set_voxel (world, 5, 3, 3, brick);
	g_assert_true (lrg_air_grid_update (grid));
	g_clear_pointer (&after, lrg_air_snapshot_unref);
	after = lrg_air_grid_ref_snapshot (grid);
	g_assert_null (between (after, inside, outside));
}

static const gchar *level_text =
	"type: level\n"
	"name: air\n"
	"default_view: 3d\n"
	"nodes:\n"
	"  - name: Floor\n"
	"    transform: {location: [4, 0, 4]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 8, size_y: 0.4, size_z: 8}}\n"
	"    components:\n"
	"      - {type: air-surface3d, props: {material: tile}}\n"
	"  - name: Oak door\n"
	"    transform: {location: [4, 1.2, 4]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 2, size_z: 0.05}}\n"
	"  - name: Ghost\n"
	"    transform: {location: [2, 1.2, 2]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 1, size_z: 1}}\n"
	"    components:\n"
	"      - {type: air-surface3d, props: {solid: false}}\n"
	"  - name: Invisible stone\n"
	"    transform: {location: [6, 1.2, 6]}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [0.5, 0.5, 0.5]}]}\n";

static void
test_world (void)
{
	const gfloat              min[3] = { 0.0f, -0.5f, 0.0f };
	const gfloat              size[3] = { 8.0f, 4.0f, 8.0f };
	g_autofree gchar         *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar         *path = g_build_filename (dir, "air.rlevel", NULL);
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgLevel)       level = NULL;
	g_autoptr(GError)         error = NULL;
	LrgEntity3D              *door;
	LrgAirHit                 hit;
	const gfloat              down[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat              ahead[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat              above[3] = { 1.0f, 3.0f, 1.0f };
	const gfloat              before[3] = { 4.0f, 1.2f, 3.0f };
	const gfloat              in_ghost[3] = { 2.0f, 1.2f, 2.0f };
	const gfloat              in_stone[3] = { 6.0f, 1.2f, 6.0f };

	g_assert_true (g_file_set_contents (path, level_text, -1, NULL));
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	{
		LrgComponent *c = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Ghost"), LRG_TYPE_AIR_SURFACE_COMPONENT);

		g_assert_nonnull (c);
		g_assert_false (lrg_air_surface_component_get_solid (LRG_AIR_SURFACE_COMPONENT (c)));
	}
	g_assert_cmpuint (lrg_air_grid_sync_world (grid, world), ==, 3);
	g_assert_true (lrg_air_grid_update (grid));
	g_assert_cmpuint (lrg_air_grid_sync_world (grid, world), ==, 0);
	g_assert_false (lrg_air_grid_update (grid));
	snap = lrg_air_grid_ref_snapshot (grid);
	g_assert_true (lrg_air_snapshot_trace (snap, above, down, 10.0f, &hit));
	g_assert_cmpfloat_with_epsilon (hit.distance, 2.8f, 0.01f);
	g_assert_cmpstr (lrg_air_material_get_name (lrg_air_snapshot_get_material (snap, hit.material)), ==, "tile");
	g_assert_true (lrg_air_snapshot_trace (snap, before, ahead, 10.0f, &hit));
	g_assert_cmpfloat_with_epsilon (hit.distance, 0.975f, 0.01f);
	g_assert_cmpstr (lrg_air_material_get_name (lrg_air_snapshot_get_material (snap, hit.material)), ==, "wood");
	g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, in_ghost), !=, 0);
	g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, in_stone), ==, 0);

	/* a door that moves, then one that is hidden */
	door = lrg_world3d_find_by_name (world, "Oak door");
	g_assert_nonnull (door);
	lrg_entity3d_set_position_xyz (door, 4.0f, 1.2f, 5.0f);
	g_assert_cmpuint (lrg_air_grid_sync_world (grid, world), ==, 1);
	g_assert_true (lrg_air_grid_update (grid));
	lrg_air_snapshot_unref (snap);
	snap = lrg_air_grid_ref_snapshot (grid);
	g_assert_true (lrg_air_snapshot_trace (snap, before, ahead, 10.0f, &hit));
	g_assert_cmpfloat_with_epsilon (hit.distance, 1.975f, 0.01f);
	lrg_entity3d_set_active (door, FALSE);
	g_assert_cmpuint (lrg_air_grid_sync_world (grid, world), ==, 1);
	g_assert_true (lrg_air_grid_update (grid));
	lrg_air_snapshot_unref (snap);
	snap = lrg_air_grid_ref_snapshot (grid);
	g_assert_false (lrg_air_snapshot_trace (snap, before, ahead, 10.0f, &hit));
}

/* The mean height of the ground under a snapshot by rays from above. */
static gfloat
ground_at (LrgAirSnapshot *snap,
           gfloat          x,
           gfloat          z)
{
	const gfloat from[3] = { x, 7.0f, z };
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	LrgAirHit    hit;

	return lrg_air_snapshot_trace (snap, from, down, 50.0f, &hit) ? hit.position[1] : -100.0f;
}

static LrgAirSnapshot *
look_again (LrgAirGrid *grid,
            LrgWorld3D *world)
{
	lrg_air_grid_sync_world (grid, world);
	lrg_air_grid_update (grid);
	return lrg_air_grid_ref_snapshot (grid);
}

/* Terrain is solid below its surface; a changed height and a hole count. */
static void
test_terrain (void)
{
	const gfloat                   min[3] = { -8.0f, -4.0f, -8.0f };
	const gfloat                   size[3] = { 16.0f, 12.0f, 16.0f };
	g_autoptr(LrgAirGrid)          grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgWorld3D)          world = lrg_world3d_new ();
	g_autoptr(LrgTerrainAsset)     asset = lrg_terrain_asset_new (16, 16.0f, 1, 1);
	g_autoptr(LrgTerrainComponent) terrain = lrg_terrain_component_new_with_asset (asset);
	g_autoptr(LrgEntity3D)         entity = lrg_entity3d_new_with_name ("Hill");
	g_autoptr(LrgAirSnapshot)      flat = NULL;
	g_autoptr(LrgAirSnapshot)      hill = NULL;
	LrgAirCell                     cell;
	guint                          x;
	guint                          z;
	gfloat                         h = -100.0f;
	gfloat                         px = 0.0f;
	gfloat                         pz = 0.0f;

	lrg_entity3d_add_component (entity, LRG_COMPONENT (terrain));
	lrg_world3d_add_entity (world, entity);
	flat = look_again (grid, world);
	/* wherever its corner is, some of it is under the grid */
	for (x = 0; x < 14 && h < -50.0f; x++)
		for (z = 0; z < 14 && h < -50.0f; z++)
		{
			px = -6.9f + (gfloat) x;
			pz = -6.9f + (gfloat) z;
			h = ground_at (flat, px, pz);
			if (h < -3.9f)
				h = -100.0f;
		}
	g_assert_cmpfloat_with_epsilon (h, 0.0f, 0.01f);
	lrg_air_snapshot_get_cell (flat, 0, (gint) ((px + 8.0f) * 4.0f), 6, (gint) ((pz + 8.0f) * 4.0f), &cell);
	g_assert_cmpfloat (cell.volume, ==, 0.0f);
	/* nothing changed, nothing to do */
	g_assert_cmpuint (lrg_air_grid_sync_world (grid, world), ==, 0);
	for (z = 0; z <= 16; z++)
		for (x = 0; x <= 16; x++)
			lrg_terrain_asset_set_height (asset, x, z, 2.0f);
	hill = look_again (grid, world);
	g_assert_cmpfloat_with_epsilon (ground_at (hill, px, pz), 2.0f, 0.02f);
}

/* A wall that breaks lets through where its pieces have gone. */
static void
test_broken (void)
{
	const gfloat              min[3] = { -4.0f, -4.0f, -4.0f };
	const gfloat              size[3] = { 8.0f, 8.0f, 8.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)    wall = lrg_entity3d_new_with_name ("Wall");
	LrgMeshRendererComponent *cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	LrgDestructibleComponent *dc = lrg_destructible_component_new ();
	const gfloat              here[3] = { 0.0f, 0.0f, 0.1f };
	const gfloat              from[3] = { 0.2f, 0.1f, 3.0f };
	const gfloat              ahead[3] = { 0.0f, 0.0f, -1.0f };
	g_autoptr(LrgAirSnapshot) whole = NULL;
	g_autoptr(LrgAirSnapshot) cracked = NULL;
	g_autoptr(LrgAirSnapshot) fallen = NULL;
	LrgAirHit                 hit;
	guint                     i;

	lrg_world3d_ensure_physics (world);
	lrg_mesh_renderer_component_set_size (cube, 2.0f, 2.0f, 0.2f);
	g_object_set (dc, "chunk-count", 6, "auto-break", FALSE, NULL);
	lrg_entity3d_add_component (wall, LRG_COMPONENT (cube));
	lrg_entity3d_add_component (wall, LRG_COMPONENT (dc));
	g_object_unref (cube);
	g_object_unref (dc);
	lrg_world3d_add_entity (world, wall);
	whole = look_again (grid, world);
	g_assert_true (lrg_air_snapshot_trace (whole, from, ahead, 6.0f, &hit));
	g_assert_cmpfloat_with_epsilon (hit.distance, 2.9f, 0.01f);
	g_assert_true (lrg_destructible_component_fracture (dc, here, NULL, NULL));
	cracked = look_again (grid, world);
	/* the pieces stand where the wall stood */
	g_assert_true (lrg_air_snapshot_trace (cracked, from, ahead, 6.0f, &hit));
	g_assert_cmpfloat_with_epsilon (hit.distance, 2.9f, 0.05f);
	for (i = 0; i < 180; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	fallen = look_again (grid, world);
	g_assert_false (lrg_air_snapshot_trace (fallen, from, ahead, 6.0f, &hit));
}

/* Components, sides, shapes that go, and what is drawn of it all. */
static void
test_the_rest (void)
{
	const gfloat                      min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                      size[3] = { 4.0f, 4.0f, 4.0f };
	const gfloat                      a[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat                      b[3] = { 3.0f, 3.0f, 3.0f };
	const gfloat                      middle[3] = { 2.0f, 2.0f, 2.0f };
	g_autoptr(LrgAirGrid)             grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirSnapshot)         snap = NULL;
	g_autoptr(LrgAirSnapshot)         same = NULL;
	g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new ("carpet");
	g_autoptr(LrgAirMaterial)         own = lrg_air_material_new ("moon dust");
	g_autoptr(LrgAirMaterial)         got = NULL;
	g_autoptr(LrgDebugDraw)           draw = lrg_debug_draw_new ();
	gfloat                            corner[3];
	guint                             n[3];
	guint                             lid;

	got = lrg_air_surface_component_ref_material (surface);
	g_assert_cmpstr (lrg_air_material_get_name (got), ==, "carpet");
	g_clear_object (&got);
	lrg_air_surface_component_set_custom (surface, own);
	got = lrg_air_surface_component_ref_material (surface);
	g_assert_true (got == own);
	lrg_air_surface_component_set_solid (surface, FALSE);
	g_assert_false (lrg_air_surface_component_get_solid (surface));

	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_ALL);
	room (grid, a, b, 0.1f, 1);
	lid = box (grid, 0.5f, 3.05f, 0.5f, 3.5f, 3.2f, 3.5f, 1);
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	same = lrg_air_snapshot_ref (snap);
	g_assert_true (same == snap);
	g_assert_cmpuint (lrg_air_snapshot_get_open_sides (snap), ==, LRG_AIR_SIDE_ALL);
	lrg_air_snapshot_get_origin (snap, corner);
	lrg_air_snapshot_get_n_cells (snap, 1, n);
	g_assert_cmpfloat (corner[1], ==, 0.0f);
	g_assert_cmpuint (n[0], ==, 16);
	g_assert_cmpfloat (lrg_air_snapshot_get_cell_size (snap, 2), ==, 0.5f);
	g_assert_cmpfloat_with_epsilon (lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, middle))->volume, 8.0f,
	                                0.1f);
	lrg_debug_draw_set_enabled (draw, TRUE);
	lrg_air_grid_debug_draw (grid, draw, LRG_AIR_DEBUG_ROOMS, NULL, 0.0f);
	/* the twelve edges of the one room that is not outside */
	g_assert_cmpuint (lrg_debug_draw_get_line_count (draw, TRUE) + lrg_debug_draw_get_line_count (draw, FALSE), ==, 12);
	lrg_air_grid_debug_draw (grid, draw, LRG_AIR_DEBUG_WALLS | LRG_AIR_DEBUG_OPENINGS, middle, 1.2f);
	g_assert_cmpuint (lrg_debug_draw_get_line_count (draw, TRUE) + lrg_debug_draw_get_line_count (draw, FALSE), >, 500);

	/* the lid lies on the roof: without it the roof is still there */
	lrg_air_grid_remove_shape (grid, lid);
	g_assert_true (lrg_air_grid_update (grid));
	lrg_air_snapshot_unref (snap);
	snap = lrg_air_grid_ref_snapshot (grid);
	{
		const gfloat over[3] = { 2.0f, 3.15f, 2.0f };

		g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, middle), !=, 0);
		g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, over), !=, 0);
		g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, over), !=, lrg_air_snapshot_get_room_at (snap, middle));
	}
}

/* ==========================================================================
 * Threads, memory, speed
 * ========================================================================== */

typedef struct
{
	LrgAirGrid *grid;
	gint        stop;
	gint        reads;
} Reader;

static gpointer
read_all_the_time (gpointer data)
{
	Reader *r = data;

	while (!g_atomic_int_get (&r->stop))
	{
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (r->grid);
		const gfloat              to_b[3] = { 1.0f, 0.0f, 0.02f };
		LrgAirHit                 hit;

		/* the wall between A and B never moves */
		g_assert_true (lrg_air_snapshot_trace (snap, in_a, to_b, 20.0f, &hit));
		g_assert_cmpfloat_with_epsilon (hit.distance, 2.95f, 0.02f);
		g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, in_a), !=, 0);
		g_atomic_int_inc (&r->reads);
	}
	return NULL;
}

static void
test_threads (void)
{
	House    h;
	Reader   reader = { NULL, 0, 0 };
	GThread *threads[4];
	gint64   start;
	guint    i;

	house_init (&h, 0.125f);
	reader.grid = h.grid;
	for (i = 0; i < 4; i++)
		threads[i] = g_thread_new ("reader", read_all_the_time, &reader);
	start = g_get_monotonic_time ();
	for (i = 0; i < 90; i++)
		turn_door (&h, -(gfloat) i);
	g_test_message ("door: %.2f ms an update with four readers", (gdouble) (g_get_monotonic_time () - start) / 90000.0);
	g_atomic_int_set (&reader.stop, 1);
	for (i = 0; i < 4; i++)
		g_thread_join (threads[i]);
	g_assert_cmpint (reader.reads, >, 0);
	g_object_unref (h.grid);
}

/* A box of a house that stands in the middle of the place, turned by @turn. */
static guint
turned_box (LrgAirGrid *grid,
            gfloat      turn,
            gfloat      x0,
            gfloat      y0,
            gfloat      z0,
            gfloat      x1,
            gfloat      y1,
            gfloat      z1)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       around[16];
	gfloat       shift[16];
	gfloat       m[16];

	door_matrix (8.07f, 0.03f, 8.04f, 0.0f, turn, around);
	lrg_math3d_identity (shift);
	shift[12] = 0.5f * (x0 + x1);
	shift[13] = 0.5f * (y0 + y1);
	shift[14] = 0.5f * (z0 + z1);
	lrg_math3d_multiply (around, shift, m);
	return lrg_air_grid_add_box (grid, half, m, 1);
}

/* Houses do not stand along the lattice.  Two rooms of 4 x 2.6 x 6 m behind
 * walls of 6 cm, at any angle: no leak on any level, the volume right, and the
 * door found with its size. */
static void
test_turned_house (void)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 16.0f, 4.0f, 16.0f };
	const gfloat t = 0.06f;
	guint        i;

	for (i = 0; i < 9; i++)
	{
		const gfloat              turn = 11.0f * (gfloat) i;
		const gdouble             a = turn * G_PI / 180.0;
		const gfloat              in_a[3] = { 8.07f - 2.0f * (gfloat) cos (a), 1.5f, 8.04f + 2.0f * (gfloat) sin (a) };
		const gfloat              in_b[3] = { 8.07f + 2.0f * (gfloat) cos (a), 1.5f, 8.04f - 2.0f * (gfloat) sin (a) };
		const gfloat              above[3] = { 8.07f, 3.5f, 8.04f };
		g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
		g_autoptr(LrgAirSnapshot) shut = NULL;
		g_autoptr(LrgAirSnapshot) open = NULL;
		const LrgAirRoom         *room;
		const LrgAirOpening      *door;
		guint                     leaf;
		guint                     level;

		turned_box (grid, turn, -4.0f - t, 0.0f, -3.0f - t, 4.0f + t, 0.2f, 3.0f + t);
		turned_box (grid, turn, -4.0f - t, 2.8f, -3.0f - t, 4.0f + t, 2.8f + t, 3.0f + t);
		turned_box (grid, turn, -4.0f - t, 0.2f, -3.0f - t, -4.0f, 2.8f, 3.0f + t);
		turned_box (grid, turn, 4.0f, 0.2f, -3.0f - t, 4.0f + t, 2.8f, 3.0f + t);
		turned_box (grid, turn, -4.0f, 0.2f, -3.0f - t, 4.0f, 2.8f, -3.0f);
		turned_box (grid, turn, -4.0f, 0.2f, 3.0f, 4.0f, 2.8f, 3.0f + t);
		turned_box (grid, turn, 0.0f, 0.2f, -3.0f, t, 2.8f, -1.0f);
		turned_box (grid, turn, 0.0f, 0.2f, -0.1f, t, 2.8f, 3.0f);
		turned_box (grid, turn, 0.0f, 2.2f, -1.0f, t, 2.8f, -0.1f);
		leaf = turned_box (grid, turn, 0.0f, 0.2f, -1.0f, t, 2.2f, -0.1f);
		lrg_air_grid_update (grid);
		shut = lrg_air_grid_ref_snapshot (grid);
		for (level = 0; level < LRG_AIR_N_LEVELS; level++)
		{
			gdouble            volume;
			g_autofree guint8 *seen = reach (shut, level, in_a, &volume);

			g_assert_false (is_seen (shut, level, seen, in_b));
			g_assert_false (is_seen (shut, level, seen, above));
		}
		g_assert_cmpuint (lrg_air_snapshot_get_n_rooms (shut), ==, 3);
		room = lrg_air_snapshot_find_room (shut, lrg_air_snapshot_get_room_at (shut, in_a));
		g_assert_nonnull (room);
		g_assert_cmpfloat_with_epsilon (room->volume, 4.0f * 2.6f * 6.0f, 0.02f * 62.4f);

		lrg_air_grid_set_shape_enabled (grid, leaf, FALSE);
		lrg_air_grid_update (grid);
		lrg_air_grid_update (grid);
		open = lrg_air_grid_ref_snapshot (grid);
		g_assert_cmpuint (lrg_air_snapshot_get_n_openings (open), ==, 1);
		door = lrg_air_snapshot_get_opening (open, 0);
		g_test_message ("turned %.0f degrees: room %.2f m3 of 62.4, door %.2f m2 of 1.80", (gdouble) turn, (gdouble) room->volume,
		                (gdouble) door->area);
		g_assert_cmpfloat_with_epsilon (door->area, 1.8f, 0.45f);
		g_assert_cmpfloat (fabs (door->normal[0] * cos (a) - door->normal[2] * sin (a)), >, 0.95);
	}
}

/* Empty space costs next to nothing. */
/* Two rooms with a brick wall of 0.2 m between them, a closed door in it, and a
 * table in the first. */
static void
test_walls (void)
{
	const gfloat              min[3] = { -2.0f, -2.0f, -2.0f };
	const gfloat              size[3] = { 14.0f, 8.0f, 8.0f };
	const gfloat              a[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              b[3] = { 4.0f, 3.0f, 3.5f };
	const gfloat              c[3] = { 4.2f, 0.0f, 0.0f };
	const gfloat              d[3] = { 8.0f, 3.0f, 3.5f };
	const gfloat              in_a[3] = { 2.0f, 2.0f, 2.0f };
	const gfloat              in_c[3] = { 6.0f, 2.0f, 2.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirMaterial) brick = lrg_air_material_new_preset ("brick");
	g_autoptr(LrgAirMaterial) wood = lrg_air_material_new_preset ("door");
	guint                     m_brick = lrg_air_grid_add_material (grid, brick);
	guint                     m_door = lrg_air_grid_add_material (grid, wood);
	guint                     door;
	gfloat                    away[16];
	guint                     turn;

	/* all but the wall between, which has a hole of 0.9 x 2.0 m at z 1.0 */
	box (grid, -0.2f, -0.2f, -0.2f, 0.0f, 3.2f, 3.7f, m_brick);
	box (grid, 8.0f, -0.2f, -0.2f, 8.2f, 3.2f, 3.7f, m_brick);
	box (grid, -0.2f, -0.2f, -0.2f, 8.2f, 0.0f, 3.7f, m_brick);
	box (grid, -0.2f, 3.0f, -0.2f, 8.2f, 3.2f, 3.7f, m_brick);
	box (grid, -0.2f, -0.2f, -0.2f, 8.2f, 3.2f, 0.0f, m_brick);
	box (grid, -0.2f, -0.2f, 3.5f, 8.2f, 3.2f, 3.7f, m_brick);
	box (grid, b[0], a[1], a[2], c[0], b[1], 1.0f, m_brick);
	box (grid, b[0], a[1], 1.9f, c[0], b[1], d[2], m_brick);
	box (grid, b[0], 2.0f, a[2], c[0], b[1], d[2], m_brick);
	door = box (grid, 4.08f, 0.0f, 1.0f, 4.12f, 2.0f, 1.9f, m_door);
	lrg_math3d_identity (away);
	away[12] = 4.1f;
	away[13] = 1.0f;
	away[14] = 1.45f;
	for (turn = 0; turn < 3; turn++)
	{
		g_autoptr(LrgAirSnapshot) snap = NULL;
		gfloat                    to_wall = 0.0f;
		gfloat                    to_door = 0.0f;
		gfloat                    leak = 0.0f;
		gfloat                    outer = 0.0f;
		guint                     first;
		guint                     second;
		guint                     i;

		/* closed; open; closed again through the live path */
		lrg_air_grid_set_shape_enabled (grid, door, turn != 1);
		while (lrg_air_grid_update (grid))
			;
		snap = lrg_air_grid_ref_snapshot (grid);
		first = lrg_air_snapshot_get_room_at (snap, in_a);
		second = lrg_air_snapshot_get_room_at (snap, in_c);
		g_assert_cmpuint (first, !=, 0);
		g_assert_cmpuint (second, !=, 0);
		g_assert_cmpuint (first, !=, second);
		for (i = 0; i < lrg_air_snapshot_get_n_walls (snap); i++)
		{
			const LrgAirWall *w = lrg_air_snapshot_get_wall (snap, i);

			g_assert_cmpfloat (w->area, >, 0.0f);
			if (w->room_a == MIN (first, second) && w->room_b == MAX (first, second))
			{
				if (w->material_a == m_door && w->material_b == m_door)
				{
					to_door += w->area;
					leak += w->leakage;
					g_assert_cmpfloat_with_epsilon (w->thickness, 0.04f, 0.01f);
				}
				else if (w->material_a == m_brick && w->material_b == m_brick)
				{
					to_wall += w->area;
					g_assert_cmpfloat (w->leakage, ==, 0.0f);
					g_assert_cmpfloat_with_epsilon (w->thickness, 0.2f, 0.02f);
					g_assert_cmpfloat_with_epsilon (w->normal[0], first < second ? 1.0f : -1.0f, 0.05f);
				}
			}
			else if (w->room_a == first || w->room_b == first)
				outer += w->area;
		}
		g_test_message ("%u: wall %.2f (8.70), door %.2f (1.80), cracks %.4f, to the outside %.2f (62.50)", turn,
		                (gdouble) to_wall, (gdouble) to_door, (gdouble) leak, (gdouble) outer);
		/* 3 x 3.5 less 0.9 x 2 */
		g_assert_cmpfloat_with_epsilon (to_wall, 8.7f, 0.45f);
		g_assert_cmpfloat_with_epsilon (to_door, turn == 1 ? 0.0f : 1.8f, 0.15f);
		g_assert_cmpfloat_with_epsilon (leak, turn == 1 ? 0.0f : 0.0108f, 0.001f);
		/* 2 x 4 x 3 + 2 x 4 x 3.5 + 3 x 3.5, less the wall between */
		g_assert_cmpfloat_with_epsilon (outer, 62.5f, 3.0f);
	}
}

/* A room that was open to the outside and is closed again is a room again, and
 * one of its own: _lrg_air_rooms_update() never floods the outside, so the
 * space behind what closed has to be found from the change itself. */
static void
test_shut_in (void)
{
	const gfloat              min[3] = { -2.0f, -1.0f, -2.0f };
	const gfloat              size[3] = { 12.0f, 7.0f, 12.0f };
	const gfloat              inside[3] = { 2.0f, 1.0f, 2.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	guint                     wall;
	guint                     closed = 0;
	guint                     turn;

	/* a box of 4 x 3 x 4 m whose far wall comes and goes */
	box (grid, -0.25f, -0.25f, -0.25f, 4.25f, 0.0f, 4.25f, 1);
	box (grid, -0.25f, 3.0f, -0.25f, 4.25f, 3.25f, 4.25f, 1);
	box (grid, -0.25f, 0.0f, -0.25f, 0.0f, 3.0f, 4.25f, 1);
	box (grid, 4.0f, 0.0f, -0.25f, 4.25f, 3.0f, 4.25f, 1);
	box (grid, 0.0f, 0.0f, -0.25f, 4.0f, 3.0f, 0.0f, 1);
	wall = box (grid, 0.0f, 0.0f, 4.0f, 4.0f, 3.0f, 4.25f, 1);
	for (turn = 0; turn < 5; turn++)
	{
		const LrgAirRoom *found;
		guint             id;

		if (turn > 0)
			lrg_air_grid_set_shape_enabled (grid, wall, turn % 2 == 0);
		while (lrg_air_grid_update (grid))
			;
		g_clear_pointer (&snap, lrg_air_snapshot_unref);
		snap = lrg_air_grid_ref_snapshot (grid);
		id = lrg_air_snapshot_get_room_at (snap, inside);
		found = id != 0 ? lrg_air_snapshot_find_room (snap, id) : NULL;
		if (found == NULL)
			g_error ("no room at all after turn %u", turn);
		g_test_message ("turn %u, wall %s: room %u, outside %d, %.2f m3", turn, turn % 2 == 0 ? "closed" : "open", id,
		                found->outside, (gdouble) found->volume);
		if (turn % 2 == 0)
		{
			/* closed: a room of its own, with the volume of the box */
			g_assert_false (found->outside);
			g_assert_cmpfloat (fabs ((gdouble) found->volume - 48.0), <, 1.0);
			if (turn > 0)
				g_assert_cmpuint (id, !=, closed);        /* the air in it is new */
			closed = id;
		}
		else
			g_assert_true (found->outside);
	}
}

/* Two carts in a gallery that is open at one end: the search from the one deep
 * inside meets what the search from the other has seen, which is open too. */
static void
test_two_at_once (void)
{
	const gfloat          min[3] = { -2.0f, -1.0f, -3.0f };
	const gfloat          size[3] = { 34.0f, 6.0f, 8.0f };
	const gfloat          half[3] = { 0.25f, 0.25f, 0.2f };
	const gfloat          deep[3] = { 2.0f, 1.5f, 1.0f };
	g_autoptr(LrgAirGrid) grid = lrg_air_grid_new (min, size, 0.125f);
	gfloat                m[16];
	guint                 cart[2];
	guint                 i;
	guint                 k;

	box (grid, -20.0f, -2.0f, -20.0f, 60.0f, 0.0f, 40.0f, 1);
	box (grid, -0.5f, 2.0f, -0.5f, 24.0f, 2.5f, 2.5f, 1);
	box (grid, -0.5f, 0.0f, -0.5f, 0.0f, 2.0f, 2.5f, 1);
	box (grid, 0.0f, 0.0f, -0.5f, 24.0f, 2.0f, 0.0f, 1);
	box (grid, 0.0f, 0.0f, 2.0f, 24.0f, 2.0f, 2.5f, 1);
	lrg_math3d_identity (m);
	m[13] = 0.5f;
	m[14] = 1.0f;
	for (k = 0; k < 2; k++)
	{
		m[12] = k == 0 ? 20.0f : 4.0f;
		cart[k] = lrg_air_grid_add_box (grid, half, m, 1);
	}
	while (lrg_air_grid_update (grid))
		;
	for (i = 1; i <= 10; i++)
	{
		g_autoptr(LrgAirSnapshot) snap = NULL;
		const LrgAirRoom         *room;

		for (k = 0; k < 2; k++)
		{
			m[12] = (k == 0 ? 20.0f : 4.0f) + 0.1f * (gfloat) i;
			lrg_air_grid_set_shape_matrix (grid, cart[k], m);
		}
		lrg_air_grid_update (grid);
		snap = lrg_air_grid_ref_snapshot (grid);
		room = lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, deep));
		g_assert_nonnull (room);
		g_assert_true (room->outside);
	}
}

/* What a ray straight down from @from hits, and how far below. */
static LrgAirMaterial *
below (LrgAirGrid   *grid,
       LrgWorld3D   *world,
       const gfloat *from,
       gfloat       *out_distance)
{
	const gfloat              down[3] = { 0.0f, -1.0f, 0.0f };
	g_autoptr(LrgAirSnapshot) snap = NULL;
	LrgAirHit                 hit;

	lrg_air_grid_sync_world (grid, world);
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	g_assert_true (lrg_air_snapshot_trace (snap, from, down, 10.0f, &hit));
	*out_distance = hit.distance;
	return g_object_ref (lrg_air_snapshot_get_material (snap, hit.material));
}

/* A material of the game's own is known by more than its name. */
static void
test_custom_surface (void)
{
	const gfloat                      min[3] = { -2.0f, -1.0f, -2.0f };
	const gfloat                      size[3] = { 4.0f, 4.0f, 4.0f };
	const gfloat                      from[3] = { 0.0f, 2.5f, 0.0f };
	g_autoptr(LrgWorld3D)             world = lrg_world3d_new ();
	g_autoptr(LrgAirGrid)             grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgEntity3D)            slab = lrg_entity3d_new ();
	g_autoptr(LrgColliderComponent3D) shape = lrg_collider_component3d_new_box (1.0f, 0.5f, 1.0f);
	g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new (NULL);
	gfloat                            takes[LRG_AIR_N_BANDS];
	gfloat                            distance;
	guint                             turn;
	guint                             b;

	lrg_entity3d_add_component (slab, LRG_COMPONENT (shape));
	lrg_entity3d_add_component (slab, LRG_COMPONENT (surface));
	lrg_world3d_add_entity (world, slab);
	for (turn = 1; turn <= 3; turn++)
	{
		g_autoptr(LrgAirMaterial) panel = lrg_air_material_new ("panel");
		g_autoptr(LrgAirMaterial) found = NULL;

		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			takes[b] = 0.25f * (gfloat) turn;
		lrg_air_material_set_absorption (panel, takes);
		lrg_air_surface_component_set_custom (surface, panel);
		found = below (grid, world, from, &distance);
		g_assert_cmpfloat_with_epsilon (lrg_air_material_get_absorption (found, 4), 0.25f * (gfloat) turn, 1e-4f);
	}
	/* the same one, with other numbers, set again */
	{
		g_autoptr(LrgAirMaterial) panel = lrg_air_surface_component_ref_material (surface);
		g_autoptr(LrgAirMaterial) found = NULL;

		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			takes[b] = 0.1f;
		lrg_air_material_set_absorption (panel, takes);
		lrg_air_surface_component_set_custom (surface, panel);
		found = below (grid, world, from, &distance);
		g_assert_cmpfloat_with_epsilon (lrg_air_material_get_absorption (found, 4), 0.1f, 1e-4f);
	}
}

/* A floor without end goes where its entity goes, and stays a floor. */
static void
test_plane_moves (void)
{
	const gfloat                      min[3] = { -2.0f, -2.0f, -2.0f };
	const gfloat                      size[3] = { 4.0f, 6.0f, 4.0f };
	const gfloat                      from[3] = { 0.0f, 3.0f, 0.0f };
	g_autoptr(LrgWorld3D)             world = lrg_world3d_new ();
	g_autoptr(LrgAirGrid)             grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgEntity3D)            ground = lrg_entity3d_new ();
	g_autoptr(LrgColliderComponent3D) shape = lrg_collider_component3d_new (LRG_COLLIDER3D_PLANE);
	guint                             i;

	lrg_entity3d_add_component (ground, LRG_COMPONENT (shape));
	lrg_world3d_add_entity (world, ground);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgAirMaterial) found = NULL;
		gfloat                    distance;

		lrg_entity3d_set_position_xyz (ground, 0.0f, (gfloat) i, 0.0f);
		found = below (grid, world, from, &distance);
		g_assert_cmpfloat_with_epsilon (distance, 3.0f - (gfloat) i, 0.01f);
	}
}

/* Places that are none, asked beside a solid corner of the grid. */
static void
test_no_numbers (void)
{
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { 2.0f, 2.0f, 2.0f };
	const gfloat              wrong[] = { NAN, INFINITY, -INFINITY, 1e30f, -1e30f };
	const gfloat              ahead[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat              middle[3] = { 1.0f, 1.0f, 1.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirPaths)    paths = NULL;
	g_autoptr(LrgAirSnapshot) snap = NULL;
	guint                     i;
	guint                     k;

	box (grid, -1.0f, -1.0f, -1.0f, 0.5f, 0.5f, 0.5f, 1);
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	paths = lrg_air_paths_new (snap);
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
		for (k = 0; k < 4; k++)
		{
			gfloat    p[3] = { 0.1f, 0.1f, 0.1f };
			LrgAirHit hit;
			LrgAirPath path;

			p[k % 3u] = wrong[i];
			if (k == 3)
				p[1] = p[2] = wrong[i];
			g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, p), ==, 0);
			g_assert_false (lrg_air_snapshot_trace (snap, p, ahead, 5.0f, &hit));
			lrg_air_paths_set_listener (paths, p, 5.0f);
			(void) lrg_air_paths_find (paths, middle, &path);
			lrg_air_paths_set_listener (paths, middle, 5.0f);
			(void) lrg_air_paths_find (paths, p, &path);
		}
	g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, middle), !=, 0);
}

/* A grid without a place, as a script can make one, is refused and no crash. */
static void
test_without_a_box (void)
{
	g_autoptr(LrgAirGrid) grid = g_object_new (LRG_TYPE_AIR_GRID, NULL);

	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*snapshot != NULL*");
	g_assert_false (lrg_air_grid_update (grid));
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*snapshot != NULL*");
	g_assert_false (lrg_air_grid_update_in_background (grid, 0));
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*snapshot != NULL*");
	g_assert_null (lrg_air_grid_ref_snapshot (grid));
	g_test_assert_expected_messages ();
}

static void
test_memory (void)
{
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { 128.0f, 32.0f, 128.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	gsize                     bytes;
	gint64                    start = g_get_monotonic_time ();

	box (grid, 60.0f, -1.0f, 60.0f, 64.0f, 3.0f, 64.0f, 1);
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	bytes = lrg_air_snapshot_get_memory (snap);
	g_test_message ("%.1f MiB for 33.5 million cells, %.0f ms", (gdouble) bytes / 1048576.0,
	                (gdouble) (g_get_monotonic_time () - start) / 1000.0);
	g_assert_cmpuint (bytes, <, 2u << 20);
}

/* Three walls in one place: which of them is heard must not hang on which others
 * went away before, or in what order, or a level is another one each time. */
static void
test_same_place (void)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 4.0f, 2.0f, 4.0f };
	guint        heard[2];
	guint        turn;

	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
		g_autoptr(LrgAirSnapshot) snap = NULL;
		const gfloat              from[3] = { 0.5f, 1.0f, 2.0f };
		const gfloat              ahead[3] = { 1.0f, 0.0f, 0.0f };
		guint                     first = 0;
		guint                     i;
		LrgAirHit                 hit;

		for (i = turn; i < 3; i++)
		{
			static const gchar *const names[] = { "brick", "wood", "carpet" };
			g_autoptr(LrgAirMaterial) material = lrg_air_material_new_preset (names[i]);
			const guint               shape = box (grid, 2.0f, 0.0f, 0.0f, 3.0f, 2.0f, 4.0f, lrg_air_grid_add_material (grid, material));

			if (i == 0)
				first = shape;
		}
		(void) lrg_air_grid_update (grid);
		if (turn == 0)
		{
			lrg_air_grid_remove_shape (grid, first);
			(void) lrg_air_grid_update (grid);
		}
		snap = lrg_air_grid_ref_snapshot (grid);
		g_assert_true (lrg_air_snapshot_trace (snap, from, ahead, 3.0f, &hit));
		g_assert_cmpfloat_with_epsilon (hit.distance, 1.5f, 0.01f);
		heard[turn] = g_str_hash (lrg_air_material_get_name (lrg_air_snapshot_get_material (snap, hit.material)));
	}
	g_assert_cmpuint (heard[0], ==, heard[1]);
}

/* ==========================================================================
 * At rest: the rooms do not hang on what was there before
 * ========================================================================== */

typedef struct
{
	gfloat   from[3];
	gfloat   to[3];
	gboolean on;
	guint    shape;
} Block;

static void
add_block (GArray  *blocks,
           gfloat   x0,
           gfloat   y0,
           gfloat   z0,
           gfloat   x1,
           gfloat   y1,
           gfloat   z1,
           gboolean on)
{
	Block b = { { x0, y0, z0 }, { x1, y1, z1 }, FALSE, 0 };

	b.on = on;
	g_array_append_val (blocks, b);
}

/* A new grid of the blocks as they are now.  With @keep their numbers in it are
 * noted. */
static LrgAirGrid *
grid_of (GArray       *blocks,
         const gfloat *min,
         const gfloat *size,
         gfloat        cell,
         gboolean      keep)
{
	LrgAirGrid *grid = lrg_air_grid_new (min, size, cell);
	guint       i;

	for (i = 0; i < blocks->len; i++)
	{
		Block *b = &g_array_index (blocks, Block, i);
		guint  shape = box (grid, b->from[0], b->from[1], b->from[2], b->to[0], b->to[1], b->to[2], 1);

		lrg_air_grid_set_shape_enabled (grid, shape, b->on);
		if (keep)
			b->shape = shape;
	}
	while (lrg_air_grid_update (grid))
		;
	return grid;
}

static void
turn_block (LrgAirGrid *grid,
            GArray     *blocks,
            guint       i,
            gboolean    on)
{
	Block *b = &g_array_index (blocks, Block, i);

	b->on = on;
	lrg_air_grid_set_shape_enabled (grid, b->shape, on);
}

/* How many cells of level 1 are in another room in @grid than in a new grid of
 * @blocks, whatever the rooms are called. */
static guint
unlike_new (LrgAirGrid   *grid,
            GArray       *blocks,
            const gfloat *min,
            const gfloat *size,
            gfloat        cell)
{
	g_autoptr(LrgAirGrid)     fresh = grid_of (blocks, min, size, cell, FALSE);
	g_autoptr(LrgAirSnapshot) one = lrg_air_grid_ref_snapshot (grid);
	g_autoptr(LrgAirSnapshot) two = lrg_air_grid_ref_snapshot (fresh);
	g_autoptr(GHashTable)     there = g_hash_table_new (NULL, NULL);
	g_autoptr(GHashTable)     back = g_hash_table_new (NULL, NULL);
	guint                     n[3];
	guint                     x;
	guint                     y;
	guint                     z;
	guint                     wrong = 0;

	lrg_air_snapshot_get_n_cells (one, 1, n);
	for (z = 0; z < n[2]; z++)
		for (y = 0; y < n[1]; y++)
			for (x = 0; x < n[0]; x++)
			{
				const LrgAirRoom *room[2];
				LrgAirCell        a;
				LrgAirCell        b;

				lrg_air_snapshot_get_cell (one, 1, (gint) x, (gint) y, (gint) z, &a);
				lrg_air_snapshot_get_cell (two, 1, (gint) x, (gint) y, (gint) z, &b);
				if (a.volume <= 0.0f)
					continue;
				if (a.room == 0 || b.room == 0)
				{
					wrong += a.room != b.room;
					continue;
				}
				if (!g_hash_table_contains (there, GUINT_TO_POINTER ((guint) a.room)))
					g_hash_table_insert (there, GUINT_TO_POINTER ((guint) a.room), GUINT_TO_POINTER ((guint) b.room));
				if (!g_hash_table_contains (back, GUINT_TO_POINTER ((guint) b.room)))
					g_hash_table_insert (back, GUINT_TO_POINTER ((guint) b.room), GUINT_TO_POINTER ((guint) a.room));
				room[0] = lrg_air_snapshot_find_room (one, a.room);
				room[1] = lrg_air_snapshot_find_room (two, b.room);
				g_assert_nonnull (room[0]);
				g_assert_nonnull (room[1]);
				wrong += GPOINTER_TO_UINT (g_hash_table_lookup (there, GUINT_TO_POINTER ((guint) a.room))) != b.room
				         || GPOINTER_TO_UINT (g_hash_table_lookup (back, GUINT_TO_POINTER ((guint) b.room))) != a.room
				         || room[0]->outside != room[1]->outside;
			}
	if (lrg_air_snapshot_get_n_rooms (one) != lrg_air_snapshot_get_n_rooms (two))
		wrong++;
	return wrong;
}

/* A house of 5 x 3 x 5 m.  Its front, the last three, has a doorway of 1 x 2 m. */
static GArray *
front_house (void)
{
	GArray *blocks = g_array_new (FALSE, TRUE, sizeof (Block));

	add_block (blocks, -20.0f, -4.0f, -20.0f, 40.0f, 0.0f, 40.0f, TRUE);
	add_block (blocks, -0.25f, 3.0f, -0.25f, 5.25f, 3.25f, 5.25f, TRUE);
	add_block (blocks, -0.25f, 0.0f, -0.25f, 0.0f, 3.0f, 5.25f, TRUE);
	add_block (blocks, 0.0f, 0.0f, -0.25f, 5.25f, 3.0f, 0.0f, TRUE);
	add_block (blocks, 0.0f, 0.0f, 5.0f, 5.25f, 3.0f, 5.25f, TRUE);
	add_block (blocks, 5.0f, 0.0f, 0.0f, 5.25f, 3.0f, 2.0f, TRUE);
	add_block (blocks, 5.0f, 0.0f, 3.0f, 5.25f, 3.0f, 5.0f, TRUE);
	add_block (blocks, 5.0f, 2.0f, 2.0f, 5.25f, 3.0f, 3.0f, TRUE);
	return blocks;
}

/* A house without a front is outside.  With a front that has a doorway it is a
 * room again, also when it was never shut. */
static void
test_becomes_room (void)
{
	const gfloat              min[3] = { -3.0f, -1.0f, -3.0f };
	const gfloat              size[3] = { 16.0f, 7.0f, 11.0f };
	const gfloat              in[3] = { 2.0f, 1.0f, 2.5f };
	g_autoptr(GArray)         blocks = front_house ();
	g_autoptr(LrgAirGrid)     grid = grid_of (blocks, min, size, 0.125f, TRUE);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	const LrgAirRoom         *found;
	guint                     turn;
	guint                     i;

	for (turn = 0; turn < 2; turn++)
	{
		for (i = 5; i < 8; i++)
			turn_block (grid, blocks, i, turn == 1);
		while (lrg_air_grid_update (grid))
			;
		g_clear_pointer (&snap, lrg_air_snapshot_unref);
		snap = lrg_air_grid_ref_snapshot (grid);
		found = lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, in));
		g_assert_nonnull (found);
		g_test_message ("front %d: %s, %.1f m3", turn, found->outside ? "outside" : "a room", (gdouble) found->volume);
		g_assert_true (found->outside == (turn == 0));
		g_assert_cmpuint (unlike_new (grid, blocks, min, size, 0.125f), ==, 0);
	}
	g_assert_cmpfloat (fabs ((gdouble) found->volume - 75.0), <, 2.0);
}

/* The niche in front of a door in a thick wall belongs to the outside when the
 * door is shut, also when it was a part of the room while the door was open.
 * Every room keeps its number all the while. */
static void
test_niche (void)
{
	const gfloat          min[3] = { -3.0f, -1.0f, -3.0f };
	const gfloat          size[3] = { 16.0f, 6.0f, 14.0f };
	const gfloat          in[2][3] = { { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 3.2f } };
	g_autoptr(GArray)     blocks = g_array_new (FALSE, TRUE, sizeof (Block));
	g_autoptr(LrgAirGrid) grid = NULL;
	guint                 id[2] = { 0, 0 };
	guint                 turn;
	guint                 i;

	add_block (blocks, -20.0f, -4.0f, -20.0f, 40.0f, 0.0f, 40.0f, TRUE);
	add_block (blocks, -0.39f, 2.61f, -0.39f, 6.51f, 3.0f, 4.95f, TRUE);
	add_block (blocks, -0.39f, 0.0f, -0.39f, 0.0f, 2.61f, 4.95f, TRUE);
	add_block (blocks, 0.0f, 0.0f, -0.39f, 6.12f, 2.61f, 0.0f, TRUE);
	add_block (blocks, 0.0f, 0.0f, 4.56f, 6.12f, 2.61f, 4.95f, TRUE);
	add_block (blocks, 6.12f, 0.0f, -0.39f, 6.51f, 2.61f, 0.79f, TRUE);
	add_block (blocks, 6.12f, 0.0f, 1.79f, 6.51f, 2.61f, 4.95f, TRUE);
	add_block (blocks, 6.12f, 2.0f, 0.79f, 6.51f, 2.61f, 1.79f, TRUE);
	/* the wall between the rooms ends at the doorway, whose leaf is the last */
	add_block (blocks, 0.0f, 0.0f, 1.76f, 6.12f, 2.61f, 1.94f, TRUE);
	add_block (blocks, 6.12f, 0.0f, 0.79f, 6.18f, 2.0f, 1.79f, TRUE);
	grid = grid_of (blocks, min, size, 0.25f, TRUE);
	for (turn = 0; turn < 5; turn++)
	{
		g_autoptr(LrgAirSnapshot) snap = NULL;

		if (turn > 0)
			turn_block (grid, blocks, blocks->len - 1u, turn % 2 == 0);
		while (lrg_air_grid_update (grid))
			;
		snap = lrg_air_grid_ref_snapshot (grid);
		print_rooms (snap);
		for (i = 0; i < 2; i++)
		{
			if (turn == 0)
				id[i] = lrg_air_snapshot_get_room_at (snap, in[i]);
			g_assert_cmpuint (id[i], !=, 0);
			g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, in[i]), ==, id[i]);
		}
		g_assert_cmpuint (lrg_air_snapshot_get_n_rooms (snap), ==, 3);
		g_assert_cmpuint (unlike_new (grid, blocks, min, size, 0.25f), ==, 0);
	}
}

/* Looking for rooms gives way to what changes meanwhile, and is made up for:
 * nothing that was asked for is left, and no room is that of a state between. */
static void
test_changed_meanwhile (void)
{
	const gfloat          min[3] = { -3.0f, -1.0f, -3.0f };
	const gfloat          size[3] = { 16.0f, 7.0f, 11.0f };
	g_autoptr(GArray)     blocks = front_house ();
	g_autoptr(LrgAirGrid) grid = grid_of (blocks, min, size, 0.125f, TRUE);
	guint                 turn;
	guint                 busy = 0;
	guint                 i;

	for (turn = 0; turn < 12; turn++)
	{
		for (i = 5; i < 8; i++)
			turn_block (grid, blocks, i, turn % 2 == 1);
		/* the borders near it, and then the rooms: that is under way when the
		 * next wall goes, a little later each time */
		while (!lrg_air_grid_update_in_background (grid, 10000))
			;
		(void) lrg_air_grid_update_in_background (grid, 0);
		g_usleep (1000u * turn);
		busy += lrg_air_grid_is_updating (grid);
		turn_block (grid, blocks, 2, turn % 3 != 0);
		while (lrg_air_grid_update_in_background (grid, 60000) || lrg_air_grid_is_updating (grid))
			;
		g_assert_false (lrg_air_grid_update (grid));
		g_assert_cmpuint (unlike_new (grid, blocks, min, size, 0.125f), ==, 0);
	}
	g_test_message ("a wall went while rooms were looked for in %u of 12 turns", busy);
}

/* A village of random houses in which walls and doors come and go: only a part
 * of it is searched then, and it finds what a new grid finds. */
static void
test_like_new (void)
{
	const gfloat          min[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat          size[3] = { 48.0f, 9.0f, 32.0f };
	g_autoptr(GRand)      rand = g_rand_new_with_seed (41);
	g_autoptr(GArray)     blocks = g_array_new (FALSE, TRUE, sizeof (Block));
	g_autoptr(GArray)     loose = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(LrgAirGrid) grid = NULL;
	guint                 turn;
	guint                 i;
	guint                 k;

	add_block (blocks, -20.0f, -4.0f, -20.0f, 90.0f, 0.0f, 90.0f, TRUE);
	for (i = 0; i < 6; i++)
	{
		const gfloat x = 3.0f + 15.0f * (gfloat) (i % 3u);
		const gfloat z = 3.0f + 15.0f * (gfloat) (i / 3u);
		const gfloat wall = (gfloat) g_rand_double_range (rand, 0.1, 0.6);
		const gfloat to_x = x + (gfloat) g_rand_double_range (rand, 5.0, 9.0);
		const gfloat to_z = z + (gfloat) g_rand_double_range (rand, 4.0, 7.0);
		const gfloat top = (gfloat) g_rand_double_range (rand, 2.2, 3.2);
		const gfloat door = z + (gfloat) g_rand_double_range (rand, 0.5, to_z - z - 1.6);

		add_block (blocks, x - wall, top, z - wall, to_x + wall, top + wall, to_z + wall, TRUE);
		add_block (blocks, x - wall, 0.0f, z - wall, x, top, to_z + wall, TRUE);
		add_block (blocks, x, 0.0f, z - wall, to_x, top, z, TRUE);
		add_block (blocks, x, 0.0f, to_z, to_x, top, to_z + wall, TRUE);
		add_block (blocks, to_x, 0.0f, z - wall, to_x + wall, top, door, TRUE);
		add_block (blocks, to_x, 0.0f, door + 1.0f, to_x + wall, top, to_z + wall, TRUE);
		add_block (blocks, to_x, 2.0f, door, to_x + wall, top, door + 1.0f, TRUE);
		/* a front, the leaf and walls within come and go */
		for (k = blocks->len - 3u; k < blocks->len; k++)
			g_array_append_val (loose, k);
		for (k = 0; k < 5; k++)
		{
			const gfloat at_x = (gfloat) g_rand_double_range (rand, x + 0.8, to_x - 0.8);
			const gfloat at_z = (gfloat) g_rand_double_range (rand, z + 0.8, to_z - 0.8);
			const guint  n = blocks->len;

			g_array_append_val (loose, n);
			if (k == 0)
				add_block (blocks, to_x, 0.0f, door, to_x + 0.06f, 2.0f, door + 1.0f, TRUE);
			else if (k == 1)
				add_block (blocks, x, 0.0f, at_z, to_x, top, at_z + 0.1f, FALSE);
			else if (k == 2)
				add_block (blocks, at_x, 0.0f, z, at_x + 0.2f, top, to_z - 0.9f, TRUE);
			else
				add_block (blocks, at_x, 0.0f, z, at_x + 0.2f, top, to_z, FALSE);
		}
	}
	grid = grid_of (blocks, min, size, 0.25f, TRUE);
	for (turn = 0; turn < 24; turn++)
	{
		const guint many = (guint) g_rand_int_range (rand, 1, 4);
		const guint moves = (guint) g_rand_int_range (rand, 1, 3);
		guint       wrong;

		for (k = 0; k < moves; k++)
		{
			for (i = 0; i < many; i++)
			{
				const guint which = g_array_index (loose, guint, g_rand_int_range (rand, 0, (gint) loose->len));

				turn_block (grid, blocks, which, !g_array_index (blocks, Block, which).on);
			}
			(void) lrg_air_grid_update (grid);
		}
		while (lrg_air_grid_update (grid))
			;
		wrong = unlike_new (grid, blocks, min, size, 0.25f);
		if (wrong > 0)
			g_test_message ("turn %u: %u cells", turn, wrong);
		g_assert_cmpuint (wrong, ==, 0);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air-grid/materials", test_materials);
	g_test_add_func ("/air-grid/box-room", test_box_room);
	g_test_add_func ("/air-grid/no-leaks", test_no_leaks);
	g_test_add_func ("/air-grid/rooms", test_rooms);
	g_test_add_func ("/air-grid/changes-match", test_changes_match);
	g_test_add_func ("/air-grid/background", test_background);
	g_test_add_func ("/air-grid/background-leaves", test_background_leaves);
	g_test_add_func ("/air-grid/rays", test_rays);
	g_test_add_func ("/air-grid/rays-stay-in", test_rays_stay_in);
	g_test_add_func ("/air-grid/voxels", test_voxels);
	g_test_add_func ("/air-grid/world", test_world);
	g_test_add_func ("/air-grid/terrain", test_terrain);
	g_test_add_func ("/air-grid/broken", test_broken);
	g_test_add_func ("/air-grid/the-rest", test_the_rest);
	g_test_add_func ("/air-grid/turned-house", test_turned_house);
	g_test_add_func ("/air-grid/threads", test_threads);
	g_test_add_func ("/air-grid/walls", test_walls);
	g_test_add_func ("/air-grid/memory", test_memory);
	g_test_add_func ("/air-grid/shut-in", test_shut_in);
	g_test_add_func ("/air-grid/same-place", test_same_place);
	g_test_add_func ("/air-grid/two-at-once", test_two_at_once);
	g_test_add_func ("/air-grid/becomes-room", test_becomes_room);
	g_test_add_func ("/air-grid/niche", test_niche);
	g_test_add_func ("/air-grid/changed-meanwhile", test_changed_meanwhile);
	g_test_add_func ("/air-grid/like-new", test_like_new);
	g_test_add_func ("/air-grid/custom-surface", test_custom_surface);
	g_test_add_func ("/air-grid/plane-moves", test_plane_moves);
	g_test_add_func ("/air-grid/no-numbers", test_no_numbers);
	g_test_add_func ("/air-grid/without-a-box", test_without_a_box);
	return g_test_run ();
}
