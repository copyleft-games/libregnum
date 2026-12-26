/* test-made-of-fire.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How fast fire goes over things that say what they are made of: by thermal inertia,
 * point of ignition, thickness and water, held against what was measured of boards; and
 * what burns gets thinner.
 */

#include <glib/gstdio.h>
#include <libregnum.h>
#include <string.h>

#include "lrg-physics-check.h"

#define STEP (1.0f / 60.0f)

#define near(a, b, room) g_assert_cmpfloat (fabs ((gdouble) (a) - (gdouble) (b)), <=, (room))

/* ==========================================================================
 * Levels
 * ========================================================================== */

static LrgWorld3D *
open_level (const gchar *head,
            const gchar *nodes)
{
	g_autofree gchar    *dir = g_dir_make_tmp ("made-of-XXXXXX", NULL);
	g_autofree gchar    *path = g_build_filename (dir, "place.rlevel", NULL);
	g_autofree gchar    *text = g_strconcat ("type: level\nname: place\n", head, "\nnodes:\n", nodes, NULL);
	g_autoptr(GError)    error = NULL;
	g_autoptr(LrgLevel)  level = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();

	g_assert_true (g_file_set_contents (path, text, -1, &error));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_unlink (path);
	g_rmdir (dir);
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, STEP);
}

static LrgEntity3D *
thing_of (LrgWorld3D  *world,
          const gchar *name)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return entity;
}

/* a box of the level: what is drawn, what is touched, and more components */
static gchar *
box (const gchar *name,
     gdouble      x,
     gdouble      y,
     gdouble      z,
     gdouble      w,
     gdouble      h,
     gdouble      d,
     const gchar *kind,
     const gchar *made_of,
     const gchar *more)
{
	g_autoptr(GString) s = g_string_new (NULL);
	gchar              n[9][G_ASCII_DTOSTR_BUF_SIZE];
	const gdouble      v[9] = { x, y, z, w, h, d, 0.5 * w, 0.5 * h, 0.5 * d };
	guint              i;

	for (i = 0; i < 9; i++)
		g_ascii_formatd (n[i], sizeof n[i], "%.6g", v[i]);
	g_string_append_printf (s, "  - name: %s\n    transform: {location: [%s, %s, %s]}\n"
	                        "    visual: {kind: primitive, primitive: cube, params: {size_x: %s, size_y: %s, size_z: %s}}\n    components:\n",
	                        name, n[0], n[1], n[2], n[3], n[4], n[5]);
	/* a sheet of paper is too thin for a collider */
	if (kind != NULL)
		g_string_append_printf (s, "      - {type: rigid-body3d, props: {body-kind: %s}}\n"
	                        "      - {type: collider3d, props: {kind: box, half-extent-x: %s, half-extent-y: %s, half-extent-z: %s}}\n",
	                        kind, n[6], n[7], n[8]);
	if (made_of != NULL)
		g_string_append_printf (s, "      - {type: weight3d, props: {made-of: \"%s\"}}\n", made_of);
	if (more != NULL)
		g_string_append_printf (s, "      - %s\n", more);
	return g_string_free (g_steal_pointer (&s), FALSE);
}

/* cells of a fire, and the box they are looked for in */
typedef struct
{
	gdouble low[3];
	gdouble high[3];
	guint   burning;
	gdouble hottest;
	gdouble farthest;            /* along x, of what burns */
	gdouble highest;             /* along y */
	gdouble fuel;                /* mean share that is left of all that has some */
	guint   n;
} Look;

static void
count (const gdouble *position,
       gdouble        temperature,
       gdouble        fuel,
       gboolean       burning,
       gpointer       user_data)
{
	Look *look = user_data;
	guint k;

	for (k = 0; k < 3; k++)
		if (position[k] < look->low[k] || position[k] > look->high[k])
			return;
	look->hottest = MAX (look->hottest, temperature);
	look->fuel += fuel;
	look->n++;
	if (!burning)
		return;
	look->burning++;
	look->farthest = MAX (look->farthest, position[0]);
	look->highest = MAX (look->highest, position[1]);
}

static Look
look_at (LrgFireSystem *fire,
         gdouble        low_y,
         gdouble        high_y)
{
	Look look = { { -100.0, low_y, -100.0 }, { 100.0, high_y, 100.0 }, 0, 0.0, -100.0, -100.0, 0.0, 0 };

	lrg_fire_system_foreach_cell (fire, count, &look);
	return look;
}

/* a strip of boards, 1.6 m long, lying; one end is lit, and all of it, and the room, is
 * @warm.  Metres a second from the first quarter to the third; 0 when it went out before. */
static gdouble
creep_over (const gchar *head,
            const gchar *made_of,
            gdouble      thick,
            gdouble      warm,
            gdouble      dt)
{
	g_autofree gchar         *strip = box ("Strip", 0, 0.05, 0.05, 1.6, thick, 0.1, thick < 0.002 ? NULL : "static", made_of, NULL);
	g_autoptr(LrgWorld3D)     world = open_level (head, strip);
	g_autoptr(LrgFireSystem)  fire = NULL;
	const gdouble             at[3] = { -0.75, 0.05, 0.05 };
	gdouble                   begin = NAN, end = NAN, t;

	run (world, 0.05);
	fire = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	g_object_set (fire, "cell-size", 0.1, "ambient-temperature", warm, NULL);
	(void) lrg_fire_system_ignite (fire, at, 0.0, 1000.0);
	for (t = 0.0; t < 40000.0 && isnan (end); t += dt)
	{
		Look look;

		lrg_fire_system_step (fire, dt);
		look = look_at (fire, 0.0, 0.1);
		if (isnan (begin) && look.farthest > -0.4)
			begin = t;
		if (look.farthest > 0.4)
			end = t;
		if (look.burning == 0)
			break;
	}
	return isnan (end) || end <= begin ? 0.0 : 0.8 / (end - begin);
}

static void
test_creep (void)
{
	/* phi / (k rho c) and the point of ignition of NBSIR 84-2943, table 2 */
	static const struct
	{
		const gchar *made_of;
		gdouble      thick;
		const gchar *what;
		gdouble      ratio;                /* m K2/s */
		gdouble      ignition;             /* C */
		gdouble      warm;                 /* C */
		gdouble      room;                 /* share of it */
		const gchar *source;
	} boards[] = {
		{ "plywood", 0.0127, "Plywood of 13 mm", 24.0, 390.0, 200.0, 0.3, "Quintiere and Harkleroad 1984, NBSIR 84-2943, table 2 (fitted to it)" },
		{ "plywood", 0.0127, "Plywood of 13 mm", 24.0, 390.0, 160.0, 0.3, "Quintiere and Harkleroad 1984, NBSIR 84-2943, table 2 (fitted to it)" },
		{ "acrylic", 0.0127, "Acrylic of 13 mm (type G)", 14.0, 378.0, 180.0, 0.3, "Quintiere and Harkleroad 1984, NBSIR 84-2943, table 2" },
		{ "chipboard", 0.0127, "Chipboard of 13 mm", 11.0, 390.0, 200.0, 0.4, "Quintiere and Harkleroad 1984, NBSIR 84-2943, table 2 (one of three sources of its point of ignition)" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (boards); i++)
	{
		const gdouble left = boards[i].ignition - boards[i].warm;
		const gdouble want = 1000.0 * boards[i].ratio / (left * left);
		const gdouble v = 1000.0 * creep_over ("materials: {heat: on}", boards[i].made_of, boards[i].thick, boards[i].warm + 273.15, 1.0);

		physics_check ("materials", physics_words ("%s, face at %.0f C: flames creep over it", boards[i].what, boards[i].warm), boards[i].source, "mm/s", want, v, boards[i].room * want);
	}
	{
		/* no board, plastic or carpet of that table but one keeps a flame below 40 C */
		static const gchar *const cold[] = { "plywood", "oak", "pine", "acrylic", "chipboard" };
		const gdouble             floor = 1000.0 * creep_over ("materials: {heat: on}", "oak", 0.022, 473.15, 1.0);

		for (i = 0; i < G_N_ELEMENTS (cold); i++)
			g_assert_cmpfloat (creep_over ("materials: {heat: on}", cold[i], 0.02, 293.15, 1.0), ==, 0.0);
		g_test_message ("oak at 200 C: %.2f mm/s", floor);
		g_assert_cmpfloat (floor, >, 0.1);
		g_assert_cmpfloat (floor, <, 3.0);
	}
	{
		/* what is thin goes on by itself; what is wet does not */
		const gdouble paper = 1000.0 * creep_over ("materials: {heat: on}", "paper", 0.0002, 293.15, 0.05);
		const gdouble card = 1000.0 * creep_over ("materials: {heat: on}", "cardboard", 0.004, 293.15, 0.25);

		g_test_message ("paper of 0.2 mm %.2f mm/s, corrugated card %.2f mm/s", paper, card);
		g_assert_cmpfloat (paper, >, 0.5);
		g_assert_cmpfloat (paper, <, 6.0);
		g_assert_cmpfloat (card, >, 0.3);
		g_assert_cmpfloat (card, <, 6.0);
	}
	{
		/* the step does not count, and the factor of the part does */
		const gdouble slow = creep_over ("materials: {heat: on}", "plywood", 0.0127, 473.15, 1.0);
		const gdouble fine = creep_over ("materials: {heat: on}", "plywood", 0.0127, 473.15, 0.1);
		const gdouble fast = creep_over ("materials: {heat: 20}", "plywood", 0.0127, 473.15, 0.1);
		const gdouble more = creep_over ("materials: {heat: {on: on, spreads: 2}}", "plywood", 0.0127, 473.15, 1.0);

		near (fine / slow, 1.0, 0.05);
		near (fast / slow, 20.0, 1.0);
		near (more / slow, 2.0, 0.1);
	}
}

/* a crate lit all round its foot on a floor of oak: the floor smoulders under it and no farther */
static void
test_floor (void)
{
	g_autofree gchar         *floor = box ("Floor", 0, -0.05, 0, 6, 0.1, 6, "static", "oak 22 mm, concrete", NULL);
	g_autofree gchar         *crate = box ("Crate", 0.25, 0.25, 0.25, 0.5, 0.5, 0.5, "static", "pine 15 mm", NULL);
	g_autofree gchar         *nodes = g_strconcat (floor, crate, NULL);
	g_autoptr(LrgWorld3D)     world = open_level ("materials: {heat: on, weight: on}", nodes);
	g_autoptr(LrgFireSystem)  fire = NULL;
	const gdouble             at[3] = { 0.25, 0.12, 0.25 };
	gdouble                   before, after, charred, farthest = -100.0;
	guint                     most = 0, i;

	run (world, 0.05);
	before = lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Crate"), LRG_TYPE_WEIGHT_COMPONENT)));
	fire = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	g_object_set (fire, "cell-size", 0.25, NULL);
	for (i = 0; i < 4 * 3600; i++)
	{
		Look look;

		if (i < 60)
			(void) lrg_fire_system_ignite (fire, at, 0.2, 950.0);
		lrg_fire_system_step (fire, 0.25);
		if (i % 4 == 0)
			run (world, STEP);
		look = look_at (fire, 0.0, 0.6);
		most = MAX (most, look.burning);
		look = look_at (fire, -0.3, 0.0);
		farthest = MAX (farthest, look.farthest);
	}
	after = lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Crate"), LRG_TYPE_WEIGHT_COMPONENT)));
	g_object_get (lrg_entity3d_get_component (thing_of (world, "Crate"), LRG_TYPE_WEIGHT_COMPONENT), "charred", &charred, NULL);
	g_test_message ("%u cells of the crate burnt at once; the floor as far as %.2f m; %.2f kg were %.2f, %.1f mm charred", most, farthest, after, before, 1000.0 * charred);
	g_assert_cmpuint (most, >, 4);
	/* the crate ends at 0.5 */
	g_assert_cmpfloat (farthest, <, 1.0);
	/* an hour takes most of 15 mm of pine, and what is left of it is char: 13 % */
	g_assert_cmpfloat (charred, >, 0.005);
	g_assert_cmpfloat (charred, <=, 0.0151);
	g_assert_cmpfloat (after, <, 0.8 * before);
	g_assert_cmpfloat (after, >, 0.1 * before);
}

/* up a wall fire goes much faster than along it */
static void
test_up (void)
{
	g_autofree gchar         *wall = box ("Wall", 0.05, 1.05, 0.05, 2.1, 2.1, 0.02, "static", "pine", NULL);
	g_autoptr(LrgWorld3D)     world = open_level ("materials: {heat: on}", wall);
	g_autoptr(LrgFireSystem)  fire = NULL;
	const gdouble             at[3] = { 0.05, 0.05, 0.05 };
	gdouble                   up = 0.0, along = 0.0, t;

	run (world, 0.05);
	fire = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	g_object_set (fire, "cell-size", 0.1, NULL);
	(void) lrg_fire_system_ignite (fire, at, 0.0, 1000.0);
	for (t = 0.0; t < 600.0; t += 0.25)
	{
		const Look look = look_at (fire, 0.0, 2.2);

		lrg_fire_system_step (fire, 0.25);
		up = MAX (up, look.highest);
		along = MAX (along, look.farthest);
		if (up > 1.9)
			break;
	}
	g_test_message ("%.2f m up and %.2f m along after %.0f s: %.1f mm/s", up, along, t, 1000.0 * up / MAX (t, 1.0));
	g_assert_cmpfloat (up, >, 1.0);
	g_assert_cmpfloat (along, <, 0.5 * up);
}

/* saved while flames creep towards a spot that does not burn yet */
static void
test_saved (void)
{
	g_autofree gchar         *strip = box ("Strip", 0, 0.05, 0.05, 1.6, 0.0127, 0.1, "static", "plywood", NULL);
	g_autoptr(LrgWorld3D)     world = open_level ("materials: {heat: 3}", strip);
	g_autoptr(LrgFireSystem)  fire = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	g_autoptr(LrgFireSystem)  other = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) read = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;
	const gdouble             at[3] = { -0.75, 0.05, 0.05 };
	guint                     i;

	g_object_set (fire, "cell-size", 0.1, "ambient-temperature", 473.15, NULL);
	(void) lrg_fire_system_ignite (fire, at, 0.0, 1000.0);
	for (i = 0; i < 70; i++)
		lrg_fire_system_step (fire, 1.0);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (fire), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	read = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), read, &error));
	g_assert_no_error (error);
	for (i = 0; i < 300; i++)
	{
		const Look a = look_at (fire, 0.0, 0.1), b = look_at (other, 0.0, 0.1);

		lrg_fire_system_step (fire, 1.0);
		lrg_fire_system_step (other, 1.0);
		g_assert_cmpuint (a.burning, ==, b.burning);
		near (a.farthest, b.farthest, 0.0);
		near (a.hottest, b.hottest, 0.0);
	}
}

/* a saved game that was tampered with, or written by what had gone wrong: how fast it burns is no number */
static void
test_saved_nonsense (void)
{
	static const gchar        was[] = "|0.5|1.5";
	static const gchar        is[] = "|nan|nan";
	g_autofree gchar         *strip = box ("Strip", 0, 0.05, 0.05, 1.6, 0.0127, 0.1, "static", "plywood", NULL);
	g_autoptr(LrgWorld3D)     world = open_level ("materials: {heat: {factor: 0.5, spreads: 1.5}}", strip);
	g_autoptr(LrgFireSystem)  fire = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	g_autoptr(LrgFireSystem)  other = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) read = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GBytes)         nonsense = NULL;
	g_autoptr(GError)         error = NULL;
	const gdouble             at[3] = { -0.75, 0.05, 0.05 };
	guint8                   *data;
	gsize                     n;
	gsize                     k;
	guint                     found = 0;
	guint                     i;

	g_object_set (fire, "cell-size", 0.1, "ambient-temperature", 473.15, NULL);
	(void) lrg_fire_system_ignite (fire, at, 0.0, 1000.0);
	for (i = 0; i < 70; i++)
		lrg_fire_system_step (fire, 1.0);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (fire), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	data = g_memdup2 (g_bytes_get_data (bytes, &n), g_bytes_get_size (bytes));
	for (k = 0; k + strlen (was) <= n; k++)
		if (memcmp (data + k, was, strlen (was)) == 0)
		{
			memcpy (data + k, is, strlen (is));
			found++;
		}
	g_assert_cmpuint (found, >, 0);
	nonsense = g_bytes_new_take (data, n);
	read = lrg_state_buffer_new_from_bytes (nonsense);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), read, &error));
	g_assert_no_error (error);
	for (i = 0; i < 300; i++)
	{
		Look look;

		lrg_fire_system_step (other, 1.0);
		look = look_at (other, 0.0, 0.1);
		g_assert_true (isfinite (look.fuel) && isfinite (look.hottest));
	}
	/* it burns as if nothing had been said */
	g_assert_cmpuint (look_at (other, 0.0, 0.1).burning, >, 0);
	g_assert_cmpfloat (look_at (other, 0.0, 0.1).farthest, >, -0.6);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/made-of-fire/creep", test_creep);
	g_test_add_func ("/made-of-fire/floor", test_floor);
	g_test_add_func ("/made-of-fire/up", test_up);
	g_test_add_func ("/made-of-fire/saved", test_saved);
	g_test_add_func ("/made-of-fire/saved-nonsense", test_saved_nonsense);
	return g_test_run ();
}
