/* test-voxel-destructible.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelDestructible (0.16): voxel health and crack stages, block
 * materials and bedrock, blasts that a wall shields, determinism,
 * structural collapse (a T whose arms snap, a tower whose foot goes),
 * dust, debris that settles back into the world, the rollback state and
 * the drawing entry points without a window.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

typedef struct
{
	LrgVoxelWorld        *world;
	LrgDynamicsWorld     *dyn;
	LrgDestructionWorld  *dw;
	LrgVoxelDestructible *vd;
	guint16               stone;
	guint16               wood;
	guint16               bedrock;
} Scene;

/* a bedrock floor at y = 0 from -24 to 24 */
static void
scene_init (Scene *s)
{
	LrgVoxelBlockRegistry *reg;
	gint                   x;
	gint                   z;

	memset (s, 0, sizeof (*s));
	s->world = lrg_voxel_world_new ();
	reg = lrg_voxel_world_get_registry (s->world);
	s->stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	s->wood = lrg_voxel_block_registry_add (reg, "wood", NULL);
	s->bedrock = lrg_voxel_block_registry_add (reg, "bedrock", NULL);
	for (x = -24; x <= 24; x++)
		for (z = -24; z <= 24; z++)
			lrg_voxel_world_set_voxel (s->world, x, 0, z, s->bedrock);
	s->dyn = lrg_dynamics_world_new ();
	s->dw = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (s->dw, s->dyn);
	s->vd = lrg_voxel_destructible_new ("voxels", s->world, NULL);
	lrg_voxel_destructible_set_block_indestructible (s->vd, s->bedrock, TRUE);
	g_assert_true (lrg_destruction_world_add (s->dw, LRG_DESTRUCTIBLE (s->vd), NULL));
}

static void
scene_clear (Scene *s)
{
	g_clear_object (&s->vd);
	g_clear_object (&s->dw);
	g_clear_object (&s->dyn);
	g_clear_object (&s->world);
}

static void
box (Scene   *s,
     gint     x0,
     gint     y0,
     gint     z0,
     gint     x1,
     gint     y1,
     gint     z1,
     guint16  id)
{
	gint x;
	gint y;
	gint z;

	for (x = x0; x <= x1; x++)
		for (y = y0; y <= y1; y++)
			for (z = z0; z <= z1; z++)
				lrg_voxel_world_set_voxel (s->world, x, y, z, id);
}

static void
steps (Scene *s,
       guint  n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		lrg_dynamics_world_step (s->dyn, 1.0f / 60.0f, NULL, NULL);
		lrg_destruction_world_step (s->dw, 1.0 / 60.0);
	}
}

/* Health is toughness x volume; damage builds through four crack stages
 * and removes the voxel at its health; bedrock and air take nothing. */
static void
test_health_and_cracks (void)
{
	Scene                             s;
	g_autoptr(LrgDestructionMaterial) wood = lrg_destruction_material_new_preset ("wood", NULL);

	scene_init (&s);
	g_assert_true (lrg_voxel_destructible_get_world (s.vd) == s.world);
	g_object_set (s.vd, "structural", FALSE, NULL);
	lrg_voxel_world_set_voxel (s.world, 3, 1, 3, s.stone);
	/* stone: 500 kJ/m3 x 1 m3 */
	g_assert_cmpfloat_with_epsilon (lrg_voxel_destructible_get_health (s.vd, 3, 1, 3), 5.0e5, 1e-6);
	g_assert_cmpfloat (lrg_voxel_destructible_get_health (s.vd, 3, 0, 3), ==, 0.0);
	g_assert_cmpfloat (lrg_voxel_destructible_get_health (s.vd, 3, 5, 3), ==, 0.0);
	g_assert_cmpuint (lrg_voxel_destructible_get_crack_stage (s.vd, 3, 1, 3), ==, 0);
	g_assert_false (lrg_voxel_destructible_damage_voxel (s.vd, 3, 1, 3, 1.3e5));
	g_assert_cmpuint (lrg_voxel_destructible_get_crack_stage (s.vd, 3, 1, 3), ==, 1);
	g_assert_false (lrg_voxel_destructible_damage_voxel (s.vd, 3, 1, 3, 3.0e5));
	g_assert_cmpuint (lrg_voxel_destructible_get_crack_stage (s.vd, 3, 1, 3), ==, 3);
	g_assert_cmpfloat_with_epsilon (lrg_voxel_destructible_get_damage (s.vd, 3, 1, 3), 4.3e5, 1e-6);
	g_assert_cmpuint (lrg_voxel_destructible_get_damaged_count (s.vd), ==, 1);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (s.vd)), ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	g_assert_true (lrg_voxel_destructible_damage_voxel (s.vd, 3, 1, 3, 1.0e5));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 3, 1, 3), ==, 0);
	g_assert_cmpuint (lrg_voxel_destructible_get_damaged_count (s.vd), ==, 0);
	g_assert_false (lrg_voxel_destructible_damage_voxel (s.vd, 3, 0, 3, 1.0e12));
	g_assert_false (lrg_voxel_destructible_damage_voxel (s.vd, 3, 1, 3, 1.0e12));
	/* block materials */
	g_assert_true (lrg_voxel_destructible_get_block_material (s.vd, s.wood) ==
	               lrg_destructible_get_material (LRG_DESTRUCTIBLE (s.vd)));
	lrg_voxel_destructible_set_block_material (s.vd, s.wood, wood);
	g_assert_true (lrg_voxel_destructible_get_block_material (s.vd, s.wood) == wood);
	lrg_voxel_world_set_voxel (s.world, 4, 1, 3, s.wood);
	g_assert_cmpfloat_with_epsilon (lrg_voxel_destructible_get_health (s.vd, 4, 1, 3),
	                                lrg_destruction_material_health_for_volume (wood, 1.0), 1e-6);
	lrg_voxel_destructible_set_block_material (s.vd, s.wood, NULL);
	g_assert_true (lrg_voxel_destructible_get_block_material (s.vd, s.wood) != wood);
	lrg_voxel_destructible_set_block_indestructible (s.vd, s.bedrock, FALSE);
	g_assert_cmpfloat (lrg_voxel_destructible_get_health (s.vd, 3, 0, 3), >, 0.0);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (s.vd));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (s.vd)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	scene_clear (&s);
}

/* blast_target:
 * A 2 MJ explosion at x = 0 with an optional 4-voxel stone wall at
 * x = 2-5 (each voxel absorbs its blast resistance x health = 0.5 MJ);
 * returns the damage a stone column at x = 7 took. */
static gdouble
blast_target (gboolean wall,
              guint64 *checksum)
{
	Scene                     s;
	g_autoptr(LrgDamageEvent) e = NULL;
	gdouble                   at[3] = { 0.5, 3.5, 0.5 };
	gdouble                   d = 0.0;
	gint                      y;

	scene_init (&s);
	g_object_set (s.vd, "structural", FALSE, NULL);
	box (&s, 7, 1, -1, 7, 6, 1, s.stone);
	if (wall)
		box (&s, 2, 1, -8, 5, 9, 8, s.stone);
	e = lrg_damage_event_new_explosion (at, 9.0, 2.0e6);
	lrg_destruction_world_apply_damage (s.dw, e, NULL);
	for (y = 1; y <= 6; y++)
		d += lrg_voxel_destructible_get_damage (s.vd, 7, y, 0) +
		     (lrg_voxel_world_get_voxel (s.world, 7, y, 0) == 0 ? 5.0e5 : 0.0);
	if (checksum != NULL)
		*checksum = lrg_voxel_world_checksum (s.world) ^ (guint64) lrg_voxel_destructible_get_damaged_count (s.vd);
	scene_clear (&s);
	return d;
}

/* A wall in the way absorbs the rays: the column behind it is spared. */
static void
test_blast_shielding (void)
{
	gdouble open = blast_target (FALSE, NULL);
	gdouble shielded = blast_target (TRUE, NULL);

	g_test_message ("column damage: open %g, behind a wall %g", open, shielded);
	g_assert_cmpfloat (open, >, 0.0);
	g_assert_cmpfloat (shielded, <, open * 0.25);
}

/* The same event on the same world gives the same world, byte for byte. */
static void
test_blast_determinism (void)
{
	guint64 a = 0;
	guint64 b = 1;

	blast_target (TRUE, &a);
	blast_target (TRUE, &b);
	g_assert_cmpuint (a, ==, b);
}

/* a T: a 2 x 2 tower x 0-1, z 0-1, y 1-10 with 2 x 2 arms of 10 either
 * side on y 9-10 */
static void
build_t (Scene *s)
{
	box (s, 0, 1, 0, 1, 10, 1, s->stone);
	box (s, -10, 9, 0, -1, 10, 1, s->stone);
	box (s, 2, 9, 0, 11, 10, 1, s->stone);
}

static void
test_structure_arms_snap (void)
{
	Scene    s;
	gint     lo[3] = { -12, 1, -1 };
	gint     hi[3] = { 13, 11, 2 };
	gboolean structural = FALSE;

	scene_init (&s);
	build_t (&s);
	g_object_get (s.vd, "structural", &structural, NULL);
	g_assert_true (structural);
	/* full-strength stone holds it */
	lrg_voxel_destructible_check_structure (s.vd, lo, hi);
	steps (&s, 2);
	g_assert_cmpuint (lrg_voxel_destructible_get_fallen_count (s.vd), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 11, 10, 0), ==, s.stone);
	/* each arm (40 voxels, 104 t) bends its 2 x 2 m root with about
	 * 104000 x 9.81 x 5 m = 5.1 MN m: 6 M / A^1.5 = 3.8 MPa of tension
	 * against stone's 5 MPa; the foot carries 120 voxels in compression,
	 * 0.76 MPa against 100 MPa. At a tenth of the strength the arms snap
	 * and the tower stands. */
	g_object_set (s.vd, "strength-scale", 0.1, NULL);
	lrg_voxel_destructible_check_structure (s.vd, lo, hi);
	steps (&s, 2);
	g_test_message ("fell %u voxels, %u bodies", lrg_voxel_destructible_get_fallen_count (s.vd),
	                lrg_voxel_destructible_get_body_count (s.vd));
	g_assert_cmpuint (lrg_voxel_destructible_get_fallen_count (s.vd), >=, 40);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 11, 10, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, -10, 10, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 0, 2, 0), ==, s.stone);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), >=, 1);
	g_assert_nonnull (lrg_voxel_destructible_get_body (s.vd, 0));
	g_assert_null (lrg_voxel_destructible_get_body (s.vd, 999));
	scene_clear (&s);
}

/* Taking the tower's foot out drops the rest as one body, which settles
 * back into the world as voxels when its lifetime ends. */
static void
test_structure_foot (void)
{
	Scene  s;
	gint   x;
	gint   z;
	gsize  count = 0;
	gint   y;

	scene_init (&s);
	box (&s, 0, 1, 0, 1, 10, 1, s.stone);
	for (x = 0; x <= 1; x++)
		for (z = 0; z <= 1; z++)
			lrg_voxel_destructible_damage_voxel (s.vd, x, 1, z, 1.0e9);
	steps (&s, 1);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), ==, 1);
	g_assert_cmpuint (lrg_voxel_destructible_get_fallen_count (s.vd), ==, 36);
	g_assert_cmpuint (lrg_voxel_body_get_voxel_count (lrg_voxel_destructible_get_body (s.vd, 0)), ==, 36);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 0, 5, 0), ==, 0);
	/* settle: back into the world, all 36 voxels */
	g_object_set (s.vd, "debris-lifetime", 0.05, NULL);
	steps (&s, 5);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), ==, 0);
	for (x = -4; x <= 5; x++)
		for (y = 1; y <= 12; y++)
			for (z = -4; z <= 5; z++)
				count += lrg_voxel_world_get_voxel (s.world, x, y, z) == s.stone ? 1 : 0;
	g_assert_cmpuint (count, ==, 36);
	scene_clear (&s);
}

/* A 4 x 4 tower 10 high whose foot is cut down to a 2-voxel stub at
 * one corner: the stub stands on an unbroken column, but it is over the
 * edit, so the graph judges it. Its 4 MN on 2 m2 at about 1.4 m off the
 * stub's middle is far outside the kern (tension about 10 MPa against
 * stone's 5): the tower comes off even at full strength. Two stubs at
 * opposite corners keep the resultant in the kern: it stands. */
static void
test_structure_undercut (void)
{
	guint pass;

	for (pass = 0; pass < 2; pass++)
	{
		Scene s;
		gint  x;
		gint  z;

		scene_init (&s);
		box (&s, 0, 1, 0, 3, 10, 3, s.stone);
		for (x = 0; x <= 3; x++)
			for (z = 0; z <= 3; z++)
			{
				gboolean keep = (x == 0 && z <= 1) || (pass == 1 && x == 3 && z >= 2);

				if (!keep)
					lrg_voxel_destructible_damage_voxel (s.vd, x, 1, z, 1.0e9);
			}
		steps (&s, 2);
		if (pass == 0)
		{
			g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), ==, 1);
			g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 2, 6, 2), ==, 0);
		}
		else
		{
			g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), ==, 0);
			g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 2, 6, 2), ==, s.stone);
		}
		scene_clear (&s);
	}
}

/* The floor holds what rests on it; below the floor nothing is needed. */
static void
test_floor (void)
{
	Scene s;
	gint  lo[3] = { 10, 3, 10 };
	gint  hi[3] = { 11, 3, 11 };
	gint  floor_y = 0;

	scene_init (&s);
	g_object_get (s.vd, "floor-y", &floor_y, NULL);
	g_assert_cmpint (floor_y, ==, 0);
	/* a slab at y = 3 with nothing under it: floating, it falls */
	box (&s, 10, 3, 10, 13, 3, 13, s.stone);
	g_object_set (s.vd, "floor-y", G_MININT, NULL);
	lrg_voxel_destructible_check_structure (s.vd, lo, hi);
	steps (&s, 1);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 10, 3, 10), ==, 0);
	/* raised floor: the same slab is held */
	box (&s, 10, 3, 10, 13, 3, 13, s.stone);
	g_object_set (s.vd, "floor-y", 3, NULL);
	lrg_voxel_destructible_check_structure (s.vd, lo, hi);
	steps (&s, 1);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 10, 3, 10), ==, s.stone);
	scene_clear (&s);
}

/* A loose piece under min-debris turns to dust. */
static void
test_dust (void)
{
	Scene s;
	gint  lo[3] = { 5, 5, 5 };
	gint  hi[3] = { 6, 5, 5 };

	scene_init (&s);
	box (&s, 5, 5, 5, 6, 5, 5, s.stone);
	lrg_voxel_destructible_check_structure (s.vd, lo, hi);
	steps (&s, 1);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 5, 5, 5), ==, 0);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), ==, 0);
	g_assert_cmpuint (lrg_voxel_destructible_get_fallen_count (s.vd), ==, 2);
	scene_clear (&s);
}

/* Damage and pieces in flight round trip; bad states change nothing. */
static void
test_state (void)
{
	Scene                     s;
	g_autoptr(LrgStateBuffer) buf = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) again = lrg_state_buffer_new ();
	g_autoptr(GError)         error = NULL;
	gint                      x;
	gint                      z;
	guint                     damaged;

	scene_init (&s);
	box (&s, 0, 1, 0, 1, 10, 1, s.stone);
	lrg_voxel_destructible_damage_voxel (s.vd, 0, 7, 0, 2.0e5);
	lrg_voxel_destructible_damage_voxel (s.vd, 1, 8, 1, 3.0e5);
	for (x = 0; x <= 1; x++)
		for (z = 0; z <= 1; z++)
			lrg_voxel_destructible_damage_voxel (s.vd, x, 1, z, 1.0e9);
	steps (&s, 3);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), ==, 1);
	damaged = lrg_voxel_destructible_get_damaged_count (s.vd);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (s.vd), buf);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (s.vd));
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), ==, 0);
	g_assert_cmpuint (lrg_voxel_destructible_get_damaged_count (s.vd), ==, 0);
	{
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                               lrg_state_buffer_get_size (buf));

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s.vd), in, &error));
		g_assert_no_error (error);
	}
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), ==, 1);
	g_assert_cmpuint (lrg_voxel_destructible_get_damaged_count (s.vd), ==, damaged);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (s.vd), again);
	g_assert_cmpuint (lrg_state_buffer_get_size (again), ==, lrg_state_buffer_get_size (buf));
	g_assert_cmpint (memcmp (lrg_state_buffer_get_data (again, NULL), lrg_state_buffer_get_data (buf, NULL),
	                         lrg_state_buffer_get_size (buf)), ==, 0);
	{
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                                lrg_state_buffer_get_size (buf) - 7);
		g_autoptr(GError)         e = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s.vd), cut, &e));
		g_assert_error (e, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), ==, 1);
	}
	scene_clear (&s);
}

/* Drawing needs a window: without one these do nothing. */
static void
test_draw_headless (void)
{
	Scene                   s;
	g_autoptr(LrgVoxelMesher) mesher = NULL;

	scene_init (&s);
	mesher = lrg_voxel_mesher_new (lrg_voxel_world_get_registry (s.world));
	lrg_voxel_destructible_set_debris_shader (s.vd, NULL);
	lrg_voxel_destructible_draw_debris (s.vd, mesher);
	lrg_voxel_destructible_draw_cracks (s.vd);
	lrg_voxel_destructible_release_gpu (s.vd);
	scene_clear (&s);
}

/* A state saved between an edit and the step that checks it keeps the
 * check: the loaded run drops the tower the original run dropped. */
static void
test_state_keeps_checks (void)
{
	Scene                     s;
	g_autoptr(LrgStateBuffer) buf = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) world = lrg_state_buffer_new ();
	gint                      x;
	gint                      z;

	scene_init (&s);
	box (&s, 0, 1, 0, 1, 10, 1, s.stone);
	for (x = 0; x <= 1; x++)
		for (z = 0; z <= 1; z++)
			lrg_voxel_destructible_damage_voxel (s.vd, x, 1, z, 1.0e9);
	/* saved before the step that checks */
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (s.world), world);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (s.vd), buf);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (s.vd));
	{
		g_autoptr(LrgStateBuffer) a = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (world, NULL),
		                                                              lrg_state_buffer_get_size (world));
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                              lrg_state_buffer_get_size (buf));

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s.world), a, NULL));
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s.vd), b, NULL));
	}
	steps (&s, 1);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), ==, 1);
	scene_clear (&s);
}

/* A one-voxel staircase of metal (blast resistance far beyond the
 * charge) shields what is behind it: no ray slips through a corner. */
static void
test_diagonal_wall (void)
{
	Scene                             s;
	g_autoptr(LrgDestructionMaterial) metal = lrg_destruction_material_new_preset ("metal", NULL);
	g_autoptr(LrgDamageEvent)         e = NULL;
	gdouble                           at[3] = { 0.5, 3.5, 0.5 };
	gint                              i;
	gint                              y;
	guint16                           wall;

	scene_init (&s);
	wall = s.wood;
	lrg_voxel_destructible_set_block_material (s.vd, wall, metal);
	g_object_set (s.vd, "structural", FALSE, NULL);
	/* the staircase x + z = 4 from x = -4 .. 8, and a target past it */
	for (i = -4; i <= 8; i++)
		for (y = 1; y <= 8; y++)
			lrg_voxel_world_set_voxel (s.world, i, y, 4 - i, wall);
	box (&s, 4, 2, 4, 4, 4, 4, s.stone);
	e = lrg_damage_event_new_explosion (at, 9.0, 3.0e6);
	lrg_destruction_world_apply_damage (s.dw, e, NULL);
	for (y = 2; y <= 4; y++)
	{
		g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 4, y, 4), ==, s.stone);
		g_assert_cmpfloat (lrg_voxel_destructible_get_damage (s.vd, 4, y, 4), ==, 0.0);
	}
	scene_clear (&s);
}

/* An inverted box is refused; max-debris 0 turns loose pieces to dust. */
static void
test_checks_and_no_debris (void)
{
	Scene s;
	gint  lo[3] = { 5, 5, 5 };
	gint  hi[3] = { 4, 5, 5 };
	gint  x;
	gint  z;

	scene_init (&s);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*assertion*failed*");
	lrg_voxel_destructible_check_structure (s.vd, lo, hi);
	g_test_assert_expected_messages ();
	g_object_set (s.vd, "max-debris", 0u, NULL);
	box (&s, 0, 1, 0, 1, 10, 1, s.stone);
	for (x = 0; x <= 1; x++)
		for (z = 0; z <= 1; z++)
			lrg_voxel_destructible_damage_voxel (s.vd, x, 1, z, 1.0e9);
	steps (&s, 1);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (s.vd), ==, 0);
	g_assert_cmpuint (lrg_voxel_destructible_get_fallen_count (s.vd), ==, 36);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (s.world, 0, 5, 0), ==, 0);
	scene_clear (&s);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/voxel-destructible/health-and-cracks", test_health_and_cracks);
	g_test_add_func ("/voxel-destructible/blast-shielding", test_blast_shielding);
	g_test_add_func ("/voxel-destructible/blast-determinism", test_blast_determinism);
	g_test_add_func ("/voxel-destructible/structure-arms-snap", test_structure_arms_snap);
	g_test_add_func ("/voxel-destructible/structure-foot", test_structure_foot);
	g_test_add_func ("/voxel-destructible/structure-undercut", test_structure_undercut);
	g_test_add_func ("/voxel-destructible/floor", test_floor);
	g_test_add_func ("/voxel-destructible/dust", test_dust);
	g_test_add_func ("/voxel-destructible/state", test_state);
	g_test_add_func ("/voxel-destructible/draw-headless", test_draw_headless);
	g_test_add_func ("/voxel-destructible/state-keeps-checks", test_state_keeps_checks);
	g_test_add_func ("/voxel-destructible/diagonal-wall", test_diagonal_wall);
	g_test_add_func ("/voxel-destructible/checks-and-no-debris", test_checks_and_no_debris);
	return g_test_run ();
}
