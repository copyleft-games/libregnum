/* test-voxel-fluid.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Volumetric voxel fluids (0.26): the packed cell state, fluid
 * parameters in the block registry (API, YAML, checksum), and
 * LrgVoxelFluidSim: falling and settling with the amount kept, a U-bend
 * levelling through pressure, a hole at the foot of a dam draining it,
 * oil floating up through water, lava reacting with water, plants washed
 * away, unloaded chunks acting as walls, sources, momentum, the step
 * budget and intervals, awake cells handed between simulations, a
 * deterministic result, sampling a swimmer's box, and the mesher drawing
 * surfaces at their level.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* Fixture:
 * A world with stone, water (no evaporation, so amounts are exact),
 * oil, lava, obsidian, cobblestone and a plant; a closed stone basin is
 * built per test. */
typedef struct
{
	LrgVoxelWorld    *world;
	LrgVoxelFluidSim *sim;
	guint16           stone;
	guint16           water;
	guint16           oil;
	guint16           lava;
	guint16           obsidian;
	guint16           cobble;
	guint16           plant;
} Fixture;

static void
fixture_set_up (Fixture       *f,
                gconstpointer  data)
{
	LrgVoxelBlockRegistry *reg;
	LrgVoxelFluidParams    p;
	gint cx;
	gint cy;
	gint cz;

	(void) data;
	f->world = lrg_voxel_world_new ();
	reg = lrg_voxel_world_get_registry (f->world);
	f->stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	f->water = lrg_voxel_block_registry_add (reg, "water", NULL);
	f->oil = lrg_voxel_block_registry_add (reg, "oil", NULL);
	f->lava = lrg_voxel_block_registry_add (reg, "lava", NULL);
	f->obsidian = lrg_voxel_block_registry_add (reg, "obsidian", NULL);
	f->cobble = lrg_voxel_block_registry_add (reg, "cobblestone", NULL);
	f->plant = lrg_voxel_block_registry_add (reg, "plant", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, f->water, LRG_VOXEL_RENDER_LIQUID);
	lrg_voxel_block_registry_set_collidable (reg, f->water, FALSE);

	lrg_voxel_fluid_params_init (&p);
	p.evaporation = 0;
	lrg_voxel_block_registry_set_fluid (reg, f->water, &p);
	p.density = 870.0;
	p.viscosity = 0.5;
	p.min_level = 30;
	lrg_voxel_block_registry_set_fluid (reg, f->oil, &p);
	p.density = 3100.0;
	p.viscosity = 0.15;
	p.min_level = 200;
	p.interval = 3;
	lrg_voxel_block_registry_set_fluid (reg, f->lava, &p);

	/* chunks around the origin are loaded (empty): -1..1 on each axis */
	for (cz = -1; cz <= 1; cz++)
		for (cy = -1; cy <= 1; cy++)
			for (cx = -1; cx <= 1; cx++)
				lrg_voxel_world_ensure_chunk (f->world, cx, cy, cz);
	f->sim = lrg_voxel_fluid_sim_new (f->world);
}

static void
fixture_tear_down (Fixture       *f,
                   gconstpointer  data)
{
	(void) data;
	g_clear_object (&f->sim);
	g_clear_object (&f->world);
}

/* box_walls:
 * A stone basin: floor at y = 0 and walls around [x0, x1] x [z0, z1],
 * up to y = top. */
static void
basin (Fixture *f,
       gint     x0,
       gint     x1,
       gint     z0,
       gint     z1,
       gint     top)
{
	gint x;
	gint y;
	gint z;

	for (z = z0 - 1; z <= z1 + 1; z++)
		for (x = x0 - 1; x <= x1 + 1; x++)
		{
			lrg_voxel_world_set_voxel (f->world, x, 0, z, f->stone);
			if (x < x0 || x > x1 || z < z0 || z > z1)
				for (y = 1; y <= top; y++)
					lrg_voxel_world_set_voxel (f->world, x, y, z, f->stone);
		}
}

/* put:
 * Writes @amount of @fluid into a cell and wakes it. */
static void
put (Fixture *f,
     gint     x,
     gint     y,
     gint     z,
     guint16  fluid,
     guint    amount)
{
	lrg_voxel_world_set_voxel_full (f->world, x, y, z, fluid,
	                                lrg_voxel_fluid_state_new (amount, LRG_VOXEL_FLUID_FLOW_NONE, FALSE));
	lrg_voxel_fluid_sim_wake (f->sim, x, y, z);
}

static guint
amount_at (Fixture *f,
           gint     x,
           gint     y,
           gint     z,
           guint16  fluid)
{
	if (lrg_voxel_world_get_voxel (f->world, x, y, z) != fluid)
		return 0;
	return lrg_voxel_fluid_state_get_amount (lrg_voxel_world_get_state (f->world, x, y, z));
}

/* settle:
 * Steps until nothing is awake; returns the steps taken (fails past
 * @limit). */
static guint
settle (Fixture *f,
        guint    limit)
{
	guint steps = 0;

	while (lrg_voxel_fluid_sim_get_awake_count (f->sim) > 0)
	{
		lrg_voxel_fluid_sim_step (f->sim, NULL);
		steps++;
		if (steps > limit)
		{
			g_test_message ("still %u cells awake after %u steps",
			                lrg_voxel_fluid_sim_get_awake_count (f->sim), steps);
			g_assert_not_reached ();
		}
	}
	return steps;
}

static guint64
total (Fixture *f,
       guint16  fluid)
{
	static const gint lo[3] = { -32, -32, -32 };
	static const gint hi[3] = { 63, 63, 63 };

	return lrg_voxel_fluid_sim_count_fluid (f->sim, fluid, lo, hi);
}

/* ==========================================================================
 * State and parameters
 * ========================================================================== */

static void
test_fluid_state (void)
{
	guint16 s;

	/* still, full water is state 0, which a generator writes for free */
	g_assert_cmpuint (lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL, LRG_VOXEL_FLUID_FLOW_NONE, FALSE), ==, 0);
	g_assert_cmpuint (lrg_voxel_fluid_state_get_amount (0), ==, LRG_VOXEL_FLUID_FULL);
	g_assert_cmpint (lrg_voxel_fluid_state_get_flow (0), ==, LRG_VOXEL_FLUID_FLOW_NONE);
	g_assert_false (lrg_voxel_fluid_state_is_source (0));
	g_assert_cmpfloat (lrg_voxel_fluid_state_get_level (0), ==, 1.0);

	s = lrg_voxel_fluid_state_new (250, LRG_VOXEL_FLUID_FLOW_NEG_Z, TRUE);
	g_assert_cmpuint (lrg_voxel_fluid_state_get_amount (s), ==, 250);
	g_assert_cmpint (lrg_voxel_fluid_state_get_flow (s), ==, LRG_VOXEL_FLUID_FLOW_NEG_Z);
	g_assert_true (lrg_voxel_fluid_state_is_source (s));
	g_assert_cmpfloat_with_epsilon (lrg_voxel_fluid_state_get_level (s), 0.25, 1e-9);

	/* a falling cell stands full; amounts clamp to 1 .. max */
	s = lrg_voxel_fluid_state_new (100, LRG_VOXEL_FLUID_FLOW_DOWN, FALSE);
	g_assert_cmpfloat (lrg_voxel_fluid_state_get_level (s), ==, 1.0);
	g_assert_cmpuint (lrg_voxel_fluid_state_get_amount (lrg_voxel_fluid_state_new (0, 0, FALSE)), ==, 1);
	g_assert_cmpuint (lrg_voxel_fluid_state_get_amount (lrg_voxel_fluid_state_new (99999, 0, FALSE)), ==,
	                  LRG_VOXEL_FLUID_MAX_AMOUNT);
	s = lrg_voxel_fluid_state_new (1500, LRG_VOXEL_FLUID_FLOW_POS_X, FALSE);
	g_assert_cmpuint (lrg_voxel_fluid_state_get_amount (s), ==, 1500);
	g_assert_cmpfloat (lrg_voxel_fluid_state_get_level (s), ==, 1.0);
	/* an unknown flow reads as none */
	g_assert_cmpint (lrg_voxel_fluid_state_get_flow (0x7000), ==, LRG_VOXEL_FLUID_FLOW_NONE);
	g_assert_cmpstr (g_enum_get_value (g_type_class_peek (LRG_TYPE_VOXEL_FLUID_FLOW) != NULL
	                                   ? g_type_class_peek (LRG_TYPE_VOXEL_FLUID_FLOW)
	                                   : g_type_class_ref (LRG_TYPE_VOXEL_FLUID_FLOW),
	                                   LRG_VOXEL_FLUID_FLOW_DOWN)->value_nick, ==, "down");
}

static void
test_fluid_params (void)
{
	g_autoptr(LrgVoxelFluidParams)   p = lrg_voxel_fluid_params_new ();
	g_autoptr(LrgVoxelFluidParams)   q = NULL;
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) back = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) copy = NULL;
	g_autoptr(GError)                error = NULL;
	g_autofree gchar                *text = NULL;
	const LrgVoxelFluidParams       *got;
	guint64 before;
	guint16 water;
	guint16 tar;
	guint16 stone;
	static const gchar *yaml =
		"blocks:\n"
		"  - name: stone\n"
		"  - name: water\n"
		"    mode: liquid\n"
		"    fluid: true\n"
		"  - name: tar\n"
		"    fluid:\n"
		"      density: 1200\n"
		"      viscosity: 0.05\n"
		"      min-level: 300\n"
		"      evaporation: 0\n"
		"      momentum: 0\n"
		"      interval: 5\n"
		"      current: 0.1\n";

	g_assert_cmpfloat (p->density, ==, 1000.0);
	g_assert_cmpfloat (p->viscosity, ==, 1.0);
	g_assert_cmpuint (p->min_level, ==, 12);
	g_assert_cmpuint (p->evaporation, ==, 1);
	g_assert_cmpuint (p->interval, ==, 1);
	g_assert_true (lrg_voxel_fluid_params_validate (p, NULL));
	q = lrg_voxel_fluid_params_copy (p);
	g_assert_cmpmem (p, sizeof (*p), q, sizeof (*q));
	g_assert_true (g_type_is_a (LRG_TYPE_VOXEL_FLUID_PARAMS, G_TYPE_BOXED));

	/* out-of-range parameters are refused with a reason */
	q->viscosity = 0.0;
	g_assert_false (lrg_voxel_fluid_params_validate (q, &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	*q = *p;
	q->density = -1.0;
	g_assert_false (lrg_voxel_fluid_params_validate (q, NULL));
	*q = *p;
	q->interval = 0;
	g_assert_false (lrg_voxel_fluid_params_validate (q, NULL));
	*q = *p;
	q->momentum = 1.5;
	g_assert_false (lrg_voxel_fluid_params_validate (q, NULL));
	*q = *p;
	q->min_level = 5000;
	g_assert_false (lrg_voxel_fluid_params_validate (q, NULL));
	*q = *p;
	q->current = -1.0;
	g_assert_false (lrg_voxel_fluid_params_validate (q, NULL));

	/* the registry stores, reports and clears them; the checksum sees them */
	water = lrg_voxel_block_registry_add (reg, "water", NULL);
	g_assert_false (lrg_voxel_block_registry_is_fluid (reg, water));
	g_assert_null (lrg_voxel_block_registry_get_fluid (reg, water));
	before = lrg_voxel_block_registry_checksum (reg);
	lrg_voxel_block_registry_set_fluid (reg, water, p);
	g_assert_true (lrg_voxel_block_registry_is_fluid (reg, water));
	got = lrg_voxel_block_registry_get_fluid (reg, water);
	g_assert_nonnull (got);
	g_assert_cmpfloat (got->density, ==, 1000.0);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), !=, before);
	copy = lrg_voxel_block_registry_copy (reg);
	g_assert_true (lrg_voxel_block_registry_is_fluid (copy, water));
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (copy), ==, lrg_voxel_block_registry_checksum (reg));
	lrg_voxel_block_registry_set_fluid (reg, water, NULL);
	g_assert_false (lrg_voxel_block_registry_is_fluid (reg, water));
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), ==, before);
	g_assert_false (lrg_voxel_block_registry_is_fluid (reg, LRG_VOXEL_AIR));

	/* YAML: `fluid: true` is water, a mapping overrides each property */
	g_clear_object (&reg);
	reg = lrg_voxel_block_registry_new ();
	g_assert_true (lrg_voxel_block_registry_load_from_data (reg, yaml, -1, NULL, &error));
	g_assert_no_error (error);
	stone = lrg_voxel_block_registry_lookup (reg, "stone");
	water = lrg_voxel_block_registry_lookup (reg, "water");
	tar = lrg_voxel_block_registry_lookup (reg, "tar");
	g_assert_false (lrg_voxel_block_registry_is_fluid (reg, stone));
	g_assert_true (lrg_voxel_block_registry_is_fluid (reg, water));
	got = lrg_voxel_block_registry_get_fluid (reg, tar);
	g_assert_nonnull (got);
	g_assert_cmpfloat (got->density, ==, 1200.0);
	g_assert_cmpfloat_with_epsilon (got->viscosity, 0.05, 1e-12);
	g_assert_cmpuint (got->min_level, ==, 300);
	g_assert_cmpuint (got->evaporation, ==, 0);
	g_assert_cmpfloat (got->momentum, ==, 0.0);
	g_assert_cmpuint (got->interval, ==, 5);
	g_assert_cmpfloat_with_epsilon (got->current, 0.1, 1e-12);

	/* written back out and read again, the registries agree */
	text = lrg_voxel_block_registry_to_data (reg);
	g_assert_nonnull (strstr (text, "fluid:"));
	g_assert_true (lrg_voxel_block_registry_load_from_data (back, text, -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (back), ==, lrg_voxel_block_registry_checksum (reg));

	/* bad fluid YAML names the key */
	g_clear_object (&back);
	back = lrg_voxel_block_registry_new ();
	g_assert_false (lrg_voxel_block_registry_load_from_data (back,
	                "blocks:\n  - name: x\n    fluid:\n      viscosity: 2\n", -1, NULL, &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
	g_assert_nonnull (strstr (error->message, "viscosity"));
	g_clear_error (&error);
	g_assert_false (lrg_voxel_block_registry_load_from_data (back,
	                "blocks:\n  - name: x\n    fluid:\n      bogus: 1\n", -1, NULL, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_false (lrg_voxel_block_registry_load_from_data (back,
	                "blocks:\n  - name: x\n    fluid: maybe\n", -1, NULL, &error));
	g_assert_nonnull (error);
}

/* ==========================================================================
 * Simulation
 * ========================================================================== */

static void
test_fluid_fall_and_settle (Fixture       *f,
                            gconstpointer  data)
{
	g_autoptr(GArray) changes = g_array_new (FALSE, FALSE, sizeof (LrgVoxelFluidChange));
	guint  x;
	guint  z;
	guint  wet = 0;
	guint  steps;
	guint  i;

	(void) data;
	basin (f, 0, 8, 0, 8, 12);
	g_assert_true (LRG_IS_VOXEL_FLUID_SIM (f->sim));
	g_assert_true (lrg_voxel_fluid_sim_get_world (f->sim) == f->world);
	put (f, 4, 10, 4, f->water, 3000);
	g_assert_cmpuint (total (f, f->water), ==, 3000);
	g_assert_true (lrg_voxel_fluid_sim_is_awake (f->sim, 4, 10, 4));

	/* first step: it starts to fall (the overfull cell also pushes up) */
	g_assert_cmpuint (lrg_voxel_fluid_sim_step (f->sim, changes), >, 0);
	g_assert_cmpuint (changes->len, >, 0);
	for (i = 0; i < changes->len; i++)
	{
		LrgVoxelFluidChange *c = &g_array_index (changes, LrgVoxelFluidChange, i);

		g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, c->x, c->y, c->z), ==, c->new_id);
		g_assert_cmpuint (lrg_voxel_world_get_state (f->world, c->x, c->y, c->z), ==, c->new_state);
	}
	g_assert_cmpuint (amount_at (f, 4, 9, 4, f->water), >, 0);
	g_assert_cmpuint (lrg_voxel_fluid_sim_get_tick (f->sim), ==, 1);

	/* it comes to rest on the floor, every millibucket kept */
	steps = settle (f, 3000);
	g_test_message ("settled in %u steps", steps);
	g_assert_cmpuint (total (f, f->water), ==, 3000);
	g_assert_cmpuint (lrg_voxel_fluid_sim_step (f->sim, NULL), ==, 0);
	for (z = 0; z <= 8; z++)
		for (x = 0; x <= 8; x++)
		{
			guint a = amount_at (f, (gint) x, 1, (gint) z, f->water);

			g_assert_cmpuint (amount_at (f, (gint) x, 2, (gint) z, f->water), ==, 0);
			if (a > 0)
				wet++;
		}
	/* three cells of water over 81 floor cells: a shallow, even pool */
	g_assert_cmpuint (wet, >=, 60);
	for (z = 0; z <= 8; z++)
		for (x = 0; x <= 8; x++)
		{
			guint a = amount_at (f, (gint) x, 1, (gint) z, f->water);

			if (a > 0)
				g_assert_cmpuint (a, <=, 60);
		}
}

static void
test_fluid_utube (Fixture       *f,
                  gconstpointer  data)
{
	gint   y;
	gint   x;
	guint  left = 0;
	guint  right = 0;
	guint64 before;

	(void) data;
	/* a U: two shafts (x = 0 and x = 6, y = 1..20) joined by a tunnel
	 * along y = 1; everything else is stone */
	for (y = 0; y <= 21; y++)
		for (x = -1; x <= 7; x++)
		{
			lrg_voxel_world_set_voxel (f->world, x, y, -1, f->stone);
			lrg_voxel_world_set_voxel (f->world, x, y, 1, f->stone);
			if (!((x == 0 || x == 6) && y >= 1 && y <= 20) && !(y == 1 && x >= 0 && x <= 6))
				lrg_voxel_world_set_voxel (f->world, x, y, 0, f->stone);
		}
	/* the left shaft full up to y = 16 */
	for (y = 1; y <= 16; y++)
		put (f, 0, y, 0, f->water, LRG_VOXEL_FLUID_FULL);
	before = total (f, f->water);
	settle (f, 20000);
	g_assert_cmpuint (total (f, f->water), ==, before);

	/* both arms stand at the same level (within a fraction of a cell) */
	for (y = 2; y <= 20; y++)
	{
		left += amount_at (f, 0, y, 0, f->water);
		right += amount_at (f, 6, y, 0, f->water);
	}
	g_test_message ("left arm %u mB, right arm %u mB", left, right);
	g_assert_cmpint (ABS ((gint) left - (gint) right), <=, 600);
	/* 16 cells in the left arm, 7 into the tunnel: about 4.5 per arm */
	g_assert_cmpuint (right, >=, 3000);
	g_assert_cmpuint (amount_at (f, 3, 1, 0, f->water), ==, LRG_VOXEL_FLUID_FULL);
}

static void
test_fluid_dam_hole (Fixture       *f,
                     gconstpointer  data)
{
	g_autoptr(GArray) changes = g_array_new (FALSE, FALSE, sizeof (LrgVoxelFluidChange));
	gint  x;
	gint  y;
	gint  z;
	guint drained;
	gboolean moving = FALSE;
	guint i;
	guint s;

	(void) data;
	/* a reservoir x 0..5, z 0..5 full to y = 8, its east wall at x = 6;
	 * a dry channel runs east of it */
	basin (f, 0, 12, 0, 5, 10);
	for (z = 0; z <= 5; z++)
		for (y = 1; y <= 10; y++)
			lrg_voxel_world_set_voxel (f->world, 6, y, z, f->stone);
	for (z = 0; z <= 5; z++)
		for (y = 1; y <= 8; y++)
			for (x = 0; x <= 5; x++)
				lrg_voxel_world_set_voxel_full (f->world, x, y, z, f->water, 0);
	/* at rest nothing is awake: an ocean costs nothing */
	g_assert_cmpuint (lrg_voxel_fluid_sim_get_awake_count (f->sim), ==, 0);
	g_assert_cmpuint (lrg_voxel_fluid_sim_step (f->sim, NULL), ==, 0);

	/* a hole at the foot of the dam */
	lrg_voxel_world_set_voxel (f->world, 6, 1, 2, LRG_VOXEL_AIR);
	lrg_voxel_fluid_sim_wake (f->sim, 6, 1, 2);
	for (s = 0; s < 400; s++)
	{
		g_array_set_size (changes, 0);
		lrg_voxel_fluid_sim_step (f->sim, changes);
		for (i = 0; i < changes->len; i++)
		{
			LrgVoxelFluidChange *c = &g_array_index (changes, LrgVoxelFluidChange, i);
			LrgVoxelFluidFlow    flow = lrg_voxel_fluid_state_get_flow (c->new_state);

			if (c->x > 6 && c->new_id == f->water && flow == LRG_VOXEL_FLUID_FLOW_POS_X)
				moving = TRUE;
		}
	}
	/* water ran out through the hole, east, and the reservoir dropped */
	g_assert_true (moving);
	drained = 0;
	for (z = 0; z <= 5; z++)
		for (x = 0; x <= 5; x++)
			drained += LRG_VOXEL_FLUID_FULL - amount_at (f, x, 8, z, f->water);
	g_test_message ("the top layer lost %u mB", drained);
	g_assert_cmpuint (drained, >, 6 * LRG_VOXEL_FLUID_FULL);
	g_assert_cmpuint (amount_at (f, 10, 1, 2, f->water), >, 0);
}

static void
test_fluid_layering (Fixture       *f,
                     gconstpointer  data)
{
	gint y;

	(void) data;
	/* a 1x1 shaft: oil at the bottom, water on it */
	basin (f, 0, 0, 0, 0, 6);
	put (f, 0, 1, 0, f->oil, LRG_VOXEL_FLUID_FULL);
	put (f, 0, 2, 0, f->oil, LRG_VOXEL_FLUID_FULL);
	put (f, 0, 3, 0, f->water, LRG_VOXEL_FLUID_FULL);
	put (f, 0, 4, 0, f->water, LRG_VOXEL_FLUID_FULL);
	settle (f, 500);
	/* the water sank, the oil floats */
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 0, 1, 0), ==, f->water);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 0, 2, 0), ==, f->water);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 0, 3, 0), ==, f->oil);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 0, 4, 0), ==, f->oil);
	for (y = 1; y <= 4; y++)
		g_assert_cmpuint (lrg_voxel_fluid_state_get_amount (lrg_voxel_world_get_state (f->world, 0, y, 0)), ==,
		                  LRG_VOXEL_FLUID_FULL);

	/* oil poured onto a pool spreads over it and never mixes in */
	basin (f, 2, 6, 0, 4, 6);
	for (y = 0; y <= 4; y++)
	{
		gint x;

		for (x = 2; x <= 6; x++)
			put (f, x, 1, y, f->water, LRG_VOXEL_FLUID_FULL);
	}
	put (f, 4, 3, 2, f->oil, 2000);
	settle (f, 3000);
	g_assert_cmpuint (total (f, f->oil), ==, 4000);
	{
		gint x;
		gint z;

		for (z = 0; z <= 4; z++)
			for (x = 2; x <= 6; x++)
			{
				g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, x, 1, z), ==, f->water);
				g_assert_cmpuint (amount_at (f, x, 1, z, f->water), ==, LRG_VOXEL_FLUID_FULL);
			}
		g_assert_cmpuint (amount_at (f, 2, 2, 0, f->oil), >, 0);
	}
}

static void
test_fluid_reaction (Fixture       *f,
                     gconstpointer  data)
{
	g_autoptr(GArray) changes = g_array_new (FALSE, FALSE, sizeof (LrgVoxelFluidChange));
	guint s;

	(void) data;
	basin (f, 0, 6, 0, 0, 4);
	lrg_voxel_fluid_sim_add_reaction (f->sim, f->lava, f->water, f->stone, f->stone);
	/* a later call for the same pair replaces it */
	lrg_voxel_fluid_sim_add_reaction (f->sim, f->lava, f->water, f->obsidian, f->cobble);
	put (f, 0, 1, 0, f->lava, LRG_VOXEL_FLUID_FULL);
	put (f, 1, 1, 0, f->water, LRG_VOXEL_FLUID_FULL);
	put (f, 5, 1, 0, f->lava, 300);
	put (f, 6, 1, 0, f->water, LRG_VOXEL_FLUID_FULL);
	for (s = 0; s < 3; s++)
		lrg_voxel_fluid_sim_step (f->sim, changes);
	/* deep lava hardens to obsidian, thin lava to cobblestone */
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 0, 1, 0), ==, f->obsidian);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 5, 1, 0), ==, f->cobble);
	/* the changes report it (lava runs every third step, so earlier
	 * changes are the water spreading) */
	{
		gboolean seen = FALSE;
		guint    i;

		for (i = 0; i < changes->len; i++)
		{
			LrgVoxelFluidChange *c = &g_array_index (changes, LrgVoxelFluidChange, i);

			if (c->x == 0 && c->y == 1 && c->z == 0 && c->old_id == f->lava && c->new_id == f->obsidian)
				seen = TRUE;
		}
		g_assert_true (seen);
	}
	/* the water is untouched by a one-sided reaction */
	g_assert_cmpuint (total (f, f->water), ==, 2 * LRG_VOXEL_FLUID_FULL);
}

static void
test_fluid_washes_plants (Fixture       *f,
                          gconstpointer  data)
{
	g_autoptr(GArray) changes = g_array_new (FALSE, FALSE, sizeof (LrgVoxelFluidChange));
	gboolean washed = FALSE;
	guint s;
	guint i;

	(void) data;
	basin (f, 0, 6, 0, 0, 4);
	lrg_voxel_world_set_voxel (f->world, 3, 1, 0, f->plant);
	g_assert_false (lrg_voxel_fluid_sim_is_washable (f->sim, f->plant));
	lrg_voxel_fluid_sim_set_washable (f->sim, f->plant, TRUE);
	g_assert_true (lrg_voxel_fluid_sim_is_washable (f->sim, f->plant));
	put (f, 0, 1, 0, f->water, LRG_VOXEL_FLUID_FULL);
	put (f, 1, 1, 0, f->water, LRG_VOXEL_FLUID_FULL);
	for (s = 0; s < 200 && !washed; s++)
	{
		g_array_set_size (changes, 0);
		lrg_voxel_fluid_sim_step (f->sim, changes);
		for (i = 0; i < changes->len; i++)
		{
			LrgVoxelFluidChange *c = &g_array_index (changes, LrgVoxelFluidChange, i);

			if (c->x == 3 && c->old_id == f->plant && c->new_id == f->water)
				washed = TRUE;
		}
	}
	g_assert_true (washed);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 3, 1, 0), ==, f->water);

	/* not washable: a wall */
	lrg_voxel_fluid_sim_set_washable (f->sim, f->plant, FALSE);
	g_assert_false (lrg_voxel_fluid_sim_is_washable (f->sim, f->plant));
	lrg_voxel_fluid_sim_set_washable (f->sim, LRG_VOXEL_AIR, TRUE);
	g_assert_false (lrg_voxel_fluid_sim_is_washable (f->sim, LRG_VOXEL_AIR));
}

static void
test_fluid_unloaded_walls (Fixture       *f,
                           gconstpointer  data)
{
	gint x;

	(void) data;
	/* a floor running from chunk 0 to the edge of chunk 1 (x = 63); the
	 * chunk beyond (x >= 64) is not loaded */
	for (x = 40; x <= 70; x++)
		lrg_voxel_world_set_voxel (f->world, x, 0, 0, f->stone);
	lrg_voxel_world_remove_chunk (f->world, 2, 0, 0);
	g_assert_false (lrg_voxel_world_has_chunk (f->world, 2, 0, 0));
	for (x = 60; x <= 63; x++)
	{
		lrg_voxel_world_set_voxel (f->world, x, 1, 1, f->stone);
		lrg_voxel_world_set_voxel (f->world, x, 1, -1, f->stone);
	}
	put (f, 63, 1, 0, f->water, LRG_VOXEL_FLUID_FULL);
	put (f, 62, 1, 0, f->water, LRG_VOXEL_FLUID_FULL);
	settle (f, 2000);
	/* it spread west only; nothing crossed into the unloaded chunk */
	g_assert_false (lrg_voxel_world_has_chunk (f->world, 2, 0, 0));
	g_assert_cmpuint (amount_at (f, 58, 1, 0, f->water), >, 0);
	g_assert_cmpuint (total (f, f->water), ==, 2 * LRG_VOXEL_FLUID_FULL);
}

static void
test_fluid_source (Fixture       *f,
                   gconstpointer  data)
{
	guint s;

	(void) data;
	basin (f, 0, 20, 0, 0, 3);
	lrg_voxel_world_set_voxel_full (f->world, 0, 1, 0, f->water,
	                                lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL,
	                                                           LRG_VOXEL_FLUID_FLOW_NONE, TRUE));
	lrg_voxel_fluid_sim_wake (f->sim, 0, 1, 0);
	for (s = 0; s < 200; s++)
	{
		lrg_voxel_fluid_sim_step (f->sim, NULL);
		g_assert_cmpuint (amount_at (f, 0, 1, 0, f->water), >=, LRG_VOXEL_FLUID_FULL);
		g_assert_true (lrg_voxel_fluid_state_is_source (lrg_voxel_world_get_state (f->world, 0, 1, 0)));
	}
	/* it keeps running: far more than one cell has come out of it */
	g_assert_cmpuint (total (f, f->water), >, 5 * LRG_VOXEL_FLUID_FULL);
}

static void
test_fluid_momentum (Fixture       *f,
                     gconstpointer  data)
{
	g_autoptr(GArray) changes = g_array_new (FALSE, FALSE, sizeof (LrgVoxelFluidChange));
	guint s;
	guint i;
	guint flowing_east = 0;

	(void) data;
	/* a dam break in a long channel: a full column of water at the west
	 * end runs east as a moving front */
	basin (f, 0, 30, 0, 0, 6);
	{
		gint y;
		gint x;

		for (x = 0; x <= 2; x++)
			for (y = 1; y <= 4; y++)
				put (f, x, y, 0, f->water, LRG_VOXEL_FLUID_FULL);
	}
	for (s = 0; s < 40; s++)
	{
		g_array_set_size (changes, 0);
		lrg_voxel_fluid_sim_step (f->sim, changes);
		for (i = 0; i < changes->len; i++)
			if (lrg_voxel_fluid_state_get_flow (g_array_index (changes, LrgVoxelFluidChange, i).new_state) ==
			    LRG_VOXEL_FLUID_FLOW_POS_X)
				flowing_east++;
	}
	g_assert_cmpuint (flowing_east, >, 10);
	/* the front got well away from the dam */
	g_assert_cmpuint (amount_at (f, 10, 1, 0, f->water), >, 0);
	g_assert_cmpuint (total (f, f->water), ==, 12 * LRG_VOXEL_FLUID_FULL);
}

static void
test_fluid_budget_and_interval (Fixture       *f,
                                gconstpointer  data)
{
	guint lava_steps;

	(void) data;
	basin (f, 0, 10, 0, 10, 4);
	lrg_voxel_fluid_sim_set_max_cells (f->sim, 0);
	g_assert_cmpuint (lrg_voxel_fluid_sim_get_max_cells (f->sim), ==, 1);
	lrg_voxel_fluid_sim_set_max_cells (f->sim, 2);
	put (f, 1, 1, 1, f->water, 800);
	put (f, 5, 1, 5, f->water, 800);
	put (f, 9, 1, 9, f->water, 800);
	/* within the budget two cells run; the third waits awake */
	lrg_voxel_fluid_sim_step (f->sim, NULL);
	g_assert_true (lrg_voxel_fluid_sim_is_awake (f->sim, 9, 1, 9));
	g_assert_cmpuint (amount_at (f, 9, 1, 9, f->water), ==, 800);
	lrg_voxel_fluid_sim_set_max_cells (f->sim, 16384);
	settle (f, 3000);
	g_assert_cmpuint (total (f, f->water), ==, 2400);

	/* lava (interval 3) moves only every third step */
	lrg_voxel_fluid_sim_clear (f->sim);
	put (f, 5, 3, 5, f->lava, LRG_VOXEL_FLUID_FULL);
	lava_steps = 0;
	while (amount_at (f, 5, 3, 5, f->lava) == LRG_VOXEL_FLUID_FULL && lava_steps < 10)
	{
		lrg_voxel_fluid_sim_step (f->sim, NULL);
		lava_steps++;
	}
	g_assert_cmpuint (lava_steps, >=, 1);
	g_assert_cmpuint (lava_steps, <=, 3);
	g_assert_cmpuint ((lrg_voxel_fluid_sim_get_tick (f->sim)) % 3, ==, 0);
}

static void
test_fluid_take_chunk (Fixture       *f,
                       gconstpointer  data)
{
	g_autoptr(LrgVoxelFluidSim) other = lrg_voxel_fluid_sim_new (f->world);
	g_autoptr(GArray)          kept = NULL;
	g_autoptr(GArray)          taken = NULL;
	guint i;

	(void) data;
	lrg_voxel_fluid_sim_wake_cell (f->sim, 3, 4, 5);
	lrg_voxel_fluid_sim_wake_cell (f->sim, -1, -1, -1);
	lrg_voxel_fluid_sim_wake_cell (f->sim, 40, 0, 0);
	/* out-of-range cells are ignored */
	lrg_voxel_fluid_sim_wake_cell (f->sim, 0, 100000, 0);
	g_assert_cmpuint (lrg_voxel_fluid_sim_get_awake_count (f->sim), ==, 3);

	/* the chunks holding them: (0,0,0), (-1,-1,-1) and (1,0,0) */
	{
		g_autoptr(GArray) chunks = lrg_voxel_fluid_sim_get_awake_chunks (f->sim);
		g_autoptr(GArray) none = NULL;

		g_assert_cmpuint (chunks->len, ==, 9);
		none = lrg_voxel_fluid_sim_take_chunk (f->sim, 5, 5, 5, FALSE);
		g_assert_cmpuint (none->len, ==, 0);
	}

	/* saving keeps them awake */
	kept = lrg_voxel_fluid_sim_take_chunk (f->sim, 0, 0, 0, FALSE);
	g_assert_cmpuint (kept->len, ==, 3);
	g_assert_cmpint (g_array_index (kept, gint, 0), ==, 3);
	g_assert_cmpint (g_array_index (kept, gint, 1), ==, 4);
	g_assert_cmpint (g_array_index (kept, gint, 2), ==, 5);
	g_assert_cmpuint (lrg_voxel_fluid_sim_get_awake_count (f->sim), ==, 3);

	/* moving them hands them over; negative chunks work too */
	taken = lrg_voxel_fluid_sim_take_chunk (f->sim, -1, -1, -1, TRUE);
	g_assert_cmpuint (taken->len, ==, 3);
	g_assert_cmpint (g_array_index (taken, gint, 0), ==, -1);
	g_assert_false (lrg_voxel_fluid_sim_is_awake (f->sim, -1, -1, -1));
	for (i = 0; i < taken->len; i += 3)
		lrg_voxel_fluid_sim_wake_cell (other, g_array_index (taken, gint, i),
		                               g_array_index (taken, gint, i + 1), g_array_index (taken, gint, i + 2));
	g_assert_true (lrg_voxel_fluid_sim_is_awake (other, -1, -1, -1));
	g_assert_cmpuint (lrg_voxel_fluid_sim_get_awake_count (f->sim), ==, 2);
	{
		g_autoptr(GArray) chunks = lrg_voxel_fluid_sim_get_awake_chunks (f->sim);

		g_assert_cmpuint (chunks->len, ==, 6);
	}
	lrg_voxel_fluid_sim_clear (f->sim);
	g_assert_cmpuint (lrg_voxel_fluid_sim_get_awake_count (f->sim), ==, 0);
	{
		g_autoptr(GArray) chunks = lrg_voxel_fluid_sim_get_awake_chunks (f->sim);

		g_assert_cmpuint (chunks->len, ==, 0);
	}
	/* many cells: the tables grow and removal keeps the rest findable */
	for (i = 0; i < 2000; i++)
		lrg_voxel_fluid_sim_wake_cell (f->sim, (gint) (i % 50), (gint) (i / 50), 7);
	g_assert_cmpuint (lrg_voxel_fluid_sim_get_awake_count (f->sim), ==, 2000);
	g_clear_pointer (&taken, g_array_unref);
	taken = lrg_voxel_fluid_sim_take_chunk (f->sim, 1, 0, 0, TRUE);
	g_assert_cmpuint (taken->len / 3, ==, 18 * 32);
	g_assert_cmpuint (lrg_voxel_fluid_sim_get_awake_count (f->sim), ==, 2000 - 18 * 32);
	for (i = 0; i < 2000; i++)
		g_assert_true (lrg_voxel_fluid_sim_is_awake (f->sim, (gint) (i % 50), (gint) (i / 50), 7) ==
		               ((i % 50) < 32 || (i / 50) >= 32));
}

/* review fixes: a tiny budget still reaches every cell (the queue is
 * first come, first served, not by position), and a sealed box of
 * overfull cells keeps every millibucket (inflows never exceed what a
 * cell can hold, so clamping destroys nothing) */
static void
test_fluid_fair_and_conserved (Fixture       *f,
                               gconstpointer  data)
{
	static const gint lo[3] = { 20, 1, 0 };
	static const gint hi[3] = { 22, 3, 2 };
	guint64 before;
	guint   s;
	gint    x;
	gint    y;
	gint    z;

	(void) data;
	basin (f, 0, 16, 0, 0, 3);
	lrg_voxel_fluid_sim_set_max_cells (f->sim, 1);
	/* puddles from low X to high X: the high ones must move too */
	for (x = 0; x <= 16; x += 4)
		put (f, x, 1, 0, f->water, 900);
	for (s = 0; s < 400; s++)
		lrg_voxel_fluid_sim_step (f->sim, NULL);
	g_assert_cmpuint (amount_at (f, 16, 1, 0, f->water), <, 900);
	g_assert_cmpuint (amount_at (f, 0, 1, 0, f->water), <, 900);
	lrg_voxel_fluid_sim_set_max_cells (f->sim, 16384);

	/* a sealed 3 x 3 x 3 box, every cell pressed full past full */
	for (z = -1; z <= 3; z++)
		for (y = 0; y <= 4; y++)
			for (x = 19; x <= 23; x++)
				lrg_voxel_world_set_voxel (f->world, x, y, z, f->stone);
	for (z = 0; z <= 2; z++)
		for (y = 1; y <= 3; y++)
			for (x = 20; x <= 22; x++)
				put (f, x, y, z, f->water, (guint) (3000 + 400 * ((x + y + z) % 3)));
	before = lrg_voxel_fluid_sim_count_fluid (f->sim, f->water, lo, hi);
	for (s = 0; s < 200; s++)
		lrg_voxel_fluid_sim_step (f->sim, NULL);
	g_assert_cmpuint (lrg_voxel_fluid_sim_count_fluid (f->sim, f->water, lo, hi), ==, before);
	for (z = 0; z <= 2; z++)
		for (y = 1; y <= 3; y++)
			for (x = 20; x <= 22; x++)
				g_assert_cmpuint (amount_at (f, x, y, z, f->water), <=, LRG_VOXEL_FLUID_MAX_AMOUNT);
}

/* a falling trickle is thin for swimmers (the mesher still draws a
 * column), and absurd boxes are refused rather than walked */
static void
test_fluid_trickle_and_range (Fixture       *f,
                              gconstpointer  data)
{
	LrgVoxelFluidSample s;
	gdouble lo[3] = { 0.1, 5.0, 0.1 };
	gdouble hi[3] = { 0.9, 6.0, 0.9 };
	gdouble far_lo[3] = { -1e300, 0.0, 0.0 };
	gdouble far_hi[3] = { 1e300, 1.0, 1.0 };

	(void) data;
	lrg_voxel_world_set_voxel_full (f->world, 0, 5, 0, f->water,
	                                lrg_voxel_fluid_state_new (20, LRG_VOXEL_FLUID_FLOW_DOWN, FALSE));
	g_assert_true (lrg_voxel_fluid_sample_box (f->world, lo, hi, &s));
	g_assert_cmpfloat (s.fraction, <, 0.05);
	g_assert_cmpuint (lrg_voxel_fluid_at_point (f->world, 0.5, 5.5, 0.5, NULL), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_fluid_at_point (f->world, 0.5, 5.01, 0.5, NULL), ==, f->water);
	g_assert_false (lrg_voxel_fluid_sample_box (f->world, far_lo, far_hi, &s));
	g_assert_cmpuint (lrg_voxel_fluid_at_point (f->world, 1e300, 0.0, 0.0, NULL), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_fluid_at_point (f->world, 0.0, -1e9, 0.0, NULL), ==, LRG_VOXEL_AIR);
}

/* run_scene:
 * A small scene from scratch; returns the world's checksum after it. */
static guint64
run_scene (void)
{
	Fixture f;
	guint64 sum;
	guint   s;

	fixture_set_up (&f, NULL);
	basin (&f, 0, 10, 0, 6, 8);
	put (&f, 2, 6, 2, f.water, 4000);
	put (&f, 8, 3, 4, f.oil, 1500);
	put (&f, 5, 1, 5, f.lava, 900);
	lrg_voxel_fluid_sim_add_reaction (f.sim, f.lava, f.water, f.obsidian, f.cobble);
	for (s = 0; s < 150; s++)
		lrg_voxel_fluid_sim_step (f.sim, NULL);
	sum = lrg_voxel_world_checksum (f.world);
	fixture_tear_down (&f, NULL);
	return sum;
}

static void
test_fluid_deterministic (void)
{
	g_assert_cmpuint (run_scene (), ==, run_scene ());
}

static void
test_fluid_sample (Fixture       *f,
                   gconstpointer  data)
{
	LrgVoxelFluidSample  s;
	g_autoptr(LrgVoxelFluidSample) copy = NULL;
	g_autoptr(LrgVoxelFluidChange) ch = NULL;
	LrgVoxelFluidChange  c = { 1, 2, 3, 4, 5, 6, 7, 0 };
	gdouble lo[3] = { 1.2, 1.0, 1.2 };
	gdouble hi[3] = { 1.8, 3.0, 1.8 };
	gdouble surface = 0.0;

	(void) data;
	/* a pool 1.5 cells deep: one full layer and a half one on it */
	basin (f, 0, 3, 0, 3, 4);
	{
		gint x;
		gint z;

		for (z = 0; z <= 3; z++)
			for (x = 0; x <= 3; x++)
			{
				lrg_voxel_world_set_voxel_full (f->world, x, 1, z, f->water, 0);
				lrg_voxel_world_set_voxel_full (f->world, x, 2, z, f->water,
				                                lrg_voxel_fluid_state_new (500, LRG_VOXEL_FLUID_FLOW_POS_X,
				                                                           FALSE));
			}
	}
	/* a body standing in it, 2 cells tall: three quarters under */
	g_assert_true (lrg_voxel_fluid_sample_box (f->world, lo, hi, &s));
	g_assert_cmpuint (s.fluid, ==, f->water);
	g_assert_cmpfloat_with_epsilon (s.volume, 0.36 * 1.5, 1e-9);
	g_assert_cmpfloat_with_epsilon (s.fraction, 0.75, 1e-9);
	g_assert_cmpfloat_with_epsilon (s.density, 1000.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (s.viscosity, 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (s.surface, 2.5, 1e-9);
	/* the upper third of the wet part moves east */
	g_assert_cmpfloat (s.flow[0], >, 0.0);
	g_assert_cmpfloat (s.flow[2], ==, 0.0);
	copy = lrg_voxel_fluid_sample_copy (&s);
	g_assert_cmpfloat (copy->volume, ==, s.volume);

	/* dry boxes and broken boxes */
	lo[1] = 5.0;
	hi[1] = 6.0;
	g_assert_false (lrg_voxel_fluid_sample_box (f->world, lo, hi, &s));
	g_assert_cmpuint (s.fluid, ==, LRG_VOXEL_AIR);
	g_assert_cmpfloat (s.volume, ==, 0.0);
	hi[1] = 4.0;
	g_assert_false (lrg_voxel_fluid_sample_box (f->world, lo, hi, &s));

	/* points: under the half cell's surface, above it, in the full layer */
	g_assert_cmpuint (lrg_voxel_fluid_at_point (f->world, 1.5, 2.25, 1.5, &surface), ==, f->water);
	g_assert_cmpfloat_with_epsilon (surface, 2.5, 1e-9);
	g_assert_cmpuint (lrg_voxel_fluid_at_point (f->world, 1.5, 2.75, 1.5, NULL), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_fluid_at_point (f->world, 1.5, 1.99, 1.5, &surface), ==, f->water);
	g_assert_cmpfloat (surface, ==, 2.0);
	g_assert_cmpuint (lrg_voxel_fluid_at_point (f->world, 1.5, 7.0, 1.5, NULL), ==, LRG_VOXEL_AIR);

	/* the change record is a boxed copy; the frees take NULL */
	ch = lrg_voxel_fluid_change_copy (&c);
	g_assert_cmpmem (ch, sizeof (*ch), &c, sizeof (c));
	lrg_voxel_fluid_change_free (lrg_voxel_fluid_change_copy (&c));
	lrg_voxel_fluid_change_free (NULL);
	lrg_voxel_fluid_sample_free (lrg_voxel_fluid_sample_copy (&s));
	lrg_voxel_fluid_sample_free (NULL);
	lrg_voxel_fluid_params_free (lrg_voxel_fluid_params_new ());
	lrg_voxel_fluid_params_free (NULL);
}

static void
test_fluid_mesh (Fixture       *f,
                 gconstpointer  data)
{
	g_autoptr(LrgVoxelMesher)   mesher = lrg_voxel_mesher_new (lrg_voxel_world_get_registry (f->world));
	g_autoptr(LrgVoxelMeshData) opaque = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) clear = lrg_voxel_mesh_data_new ();
	const gfloat *pos;
	guint  n;
	guint  i;
	gfloat top = -1.0f;
	gfloat bottom = 100.0f;

	(void) data;
	/* one lone half-full cell of water on the floor */
	basin (f, 0, 2, 0, 2, 3);
	lrg_voxel_world_set_voxel_full (f->world, 1, 1, 1, f->water,
	                                lrg_voxel_fluid_state_new (500, LRG_VOXEL_FLUID_FLOW_NONE, FALSE));
	g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, f->world, 0, 0, 0, opaque, clear));
	pos = lrg_voxel_mesh_data_get_positions (clear, &n);
	g_assert_cmpuint (n, >, 0);
	for (i = 0; i < n / 3; i++)
	{
		top = MAX (top, pos[i * 3 + 1]);
		bottom = MIN (bottom, pos[i * 3 + 1]);
	}
	/* its surface stands half way up, its floor on the stone */
	g_assert_cmpfloat_with_epsilon (top, 1.5f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (bottom, 1.0f, 1e-5f);

	/* a neighbour full to the brim pulls the shared corners up: the
	 * surface slopes, and still meets the brim's cap */
	lrg_voxel_world_set_voxel_full (f->world, 2, 1, 1, f->water, 0);
	lrg_voxel_mesh_data_clear (opaque);
	lrg_voxel_mesh_data_clear (clear);
	g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, f->world, 0, 0, 0, opaque, clear));
	pos = lrg_voxel_mesh_data_get_positions (clear, &n);
	top = -1.0f;
	for (i = 0; i < n / 3; i++)
		top = MAX (top, pos[i * 3 + 1]);
	g_assert_cmpfloat (top, >, 1.5f);
	g_assert_cmpfloat (top, <, 2.0f);

	/* water under water draws no surface between them: the column's top
	 * is the upper cell's, capped just below the brim (y = 2.92) */
	lrg_voxel_world_set_voxel_full (f->world, 1, 2, 1, f->water,
	                                lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL, LRG_VOXEL_FLUID_FLOW_DOWN,
	                                                           FALSE));
	lrg_voxel_mesh_data_clear (opaque);
	lrg_voxel_mesh_data_clear (clear);
	g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, f->world, 0, 0, 0, opaque, clear));
	pos = lrg_voxel_mesh_data_get_positions (clear, &n);
	top = -1.0f;
	for (i = 0; i < n / 3; i++)
		top = MAX (top, pos[i * 3 + 1]);
	g_assert_cmpfloat_with_epsilon (top, 2.92f, 1e-5f);
	/* no fluid in the opaque pass */
	pos = lrg_voxel_mesh_data_get_positions (opaque, &n);
	for (i = 0; i < n / 3; i++)
		g_assert_false (pos[i * 3 + 0] > 1.0f && pos[i * 3 + 0] < 2.0f &&
		                pos[i * 3 + 1] > 1.0f && pos[i * 3 + 1] < 3.0f &&
		                pos[i * 3 + 2] > 1.0f && pos[i * 3 + 2] < 2.0f);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/fluid/state", test_fluid_state);
	g_test_add_func ("/voxel/fluid/params", test_fluid_params);
	g_test_add ("/voxel/fluid/fall-and-settle", Fixture, NULL, fixture_set_up, test_fluid_fall_and_settle,
	            fixture_tear_down);
	g_test_add ("/voxel/fluid/u-tube", Fixture, NULL, fixture_set_up, test_fluid_utube, fixture_tear_down);
	g_test_add ("/voxel/fluid/dam-hole", Fixture, NULL, fixture_set_up, test_fluid_dam_hole, fixture_tear_down);
	g_test_add ("/voxel/fluid/layering", Fixture, NULL, fixture_set_up, test_fluid_layering, fixture_tear_down);
	g_test_add ("/voxel/fluid/reaction", Fixture, NULL, fixture_set_up, test_fluid_reaction, fixture_tear_down);
	g_test_add ("/voxel/fluid/washes-plants", Fixture, NULL, fixture_set_up, test_fluid_washes_plants,
	            fixture_tear_down);
	g_test_add ("/voxel/fluid/unloaded-walls", Fixture, NULL, fixture_set_up, test_fluid_unloaded_walls,
	            fixture_tear_down);
	g_test_add ("/voxel/fluid/source", Fixture, NULL, fixture_set_up, test_fluid_source, fixture_tear_down);
	g_test_add ("/voxel/fluid/momentum", Fixture, NULL, fixture_set_up, test_fluid_momentum, fixture_tear_down);
	g_test_add ("/voxel/fluid/budget-and-interval", Fixture, NULL, fixture_set_up,
	            test_fluid_budget_and_interval, fixture_tear_down);
	g_test_add ("/voxel/fluid/take-chunk", Fixture, NULL, fixture_set_up, test_fluid_take_chunk,
	            fixture_tear_down);
	g_test_add_func ("/voxel/fluid/deterministic", test_fluid_deterministic);
	g_test_add ("/voxel/fluid/fair-and-conserved", Fixture, NULL, fixture_set_up, test_fluid_fair_and_conserved,
	            fixture_tear_down);
	g_test_add ("/voxel/fluid/trickle-and-range", Fixture, NULL, fixture_set_up, test_fluid_trickle_and_range,
	            fixture_tear_down);
	g_test_add ("/voxel/fluid/sample", Fixture, NULL, fixture_set_up, test_fluid_sample, fixture_tear_down);
	g_test_add ("/voxel/fluid/mesh", Fixture, NULL, fixture_set_up, test_fluid_mesh, fixture_tear_down);

	return g_test_run ();
}
