/* test-voxel-fluid-fx.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Splash spray and surface ripples (0.28), without a window: the emitter
 * value type, LrgVoxelFluidFx's settings, a splash on dry ground (spray,
 * no ring) and on a pool (a ring that spreads and fades), droplets dying
 * where they land and leaving small rings in water, the caps, a paused
 * update, the same seed giving the same spray, and ambient emitters read
 * from a renderer (a waterfall's foot sprays, a running surface rings
 * that drift with the current, nothing out of range or with ambient off).
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* Fixture:
 * A world with stone, water (pale blue, liquid, not collidable) and lava
 * (glowing). Stone floor at Y -1 over X/Z -8..8; at X/Z 0..3 a pool of
 * full water at Y 0 sunk into a stone rim. */
typedef struct
{
	LrgVoxelWorld *world;
	guint16        stone;
	guint16        water;
	guint16        lava;
} Fixture;

static void
fixture_set_up (Fixture       *f,
                gconstpointer  data)
{
	LrgVoxelBlockRegistry *reg;
	LrgVoxelFluidParams    p;
	gint x;
	gint z;

	(void) data;
	f->world = lrg_voxel_world_new ();
	reg = lrg_voxel_world_get_registry (f->world);
	f->stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	f->water = lrg_voxel_block_registry_add (reg, "water", NULL);
	f->lava = lrg_voxel_block_registry_add (reg, "lava", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, f->water, LRG_VOXEL_RENDER_LIQUID);
	lrg_voxel_block_registry_set_collidable (reg, f->water, FALSE);
	lrg_voxel_block_registry_set_color (reg, f->water, 60, 90, 200, 160);
	lrg_voxel_block_registry_set_render_mode (reg, f->lava, LRG_VOXEL_RENDER_LIQUID);
	lrg_voxel_block_registry_set_collidable (reg, f->lava, FALSE);
	lrg_voxel_block_registry_set_emission (reg, f->lava, 15);
	lrg_voxel_fluid_params_init (&p);
	p.current = 1.2;
	lrg_voxel_block_registry_set_fluid (reg, f->water, &p);
	lrg_voxel_block_registry_set_fluid (reg, f->lava, &p);
	for (z = -8; z <= 8; z++)
		for (x = -8; x <= 8; x++)
		{
			lrg_voxel_world_set_voxel (f->world, x, -1, z, f->stone);
			if (x >= 0 && x <= 3 && z >= 0 && z <= 3)
				lrg_voxel_world_set_voxel_full (f->world, x, 0, z, f->water,
				                                lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL,
				                                                           LRG_VOXEL_FLUID_FLOW_NONE, FALSE));
			else if (x >= -1 && x <= 4 && z >= -1 && z <= 4)
				lrg_voxel_world_set_voxel (f->world, x, 0, z, f->stone);
		}
}

static void
fixture_tear_down (Fixture       *f,
                   gconstpointer  data)
{
	(void) data;
	g_clear_object (&f->world);
}

/* run:
 * Updates @fx for @seconds in 1/60 s steps, without a renderer. */
static void
run (LrgVoxelFluidFx *fx,
     gfloat           seconds)
{
	gint steps = (gint) (seconds * 60.0f + 0.5f);
	gint i;

	for (i = 0; i < steps; i++)
		lrg_voxel_fluid_fx_update (fx, 1.0f / 60.0f, NULL, 0.0, 0.0, 0.0);
}

/* test_emitter_type:
 * The emitter is a boxed plain value; its kinds are a registered enum. */
static void
test_emitter_type (void)
{
	LrgVoxelFluidEmitter em;
	g_autoptr(LrgVoxelFluidEmitter) copy = NULL;
	GEnumClass *klass;

	memset (&em, 0, sizeof (em));
	em.kind = LRG_VOXEL_FLUID_EMITTER_FLOW;
	em.block = 7;
	em.x = 1.5;
	em.y = -2.25;
	em.z = 3.0;
	em.strength = 1.2f;
	em.flow_x = -1.0f;
	copy = lrg_voxel_fluid_emitter_copy (&em);
	g_assert_cmpint (memcmp (copy, &em, sizeof (em)), ==, 0);
	g_assert_true (G_TYPE_IS_BOXED (lrg_voxel_fluid_emitter_get_type ()));
	g_assert_true (g_type_is_a (LRG_TYPE_VOXEL_FLUID_EMITTER, G_TYPE_BOXED));
	lrg_voxel_fluid_emitter_free (NULL);

	g_assert_true (G_TYPE_IS_ENUM (lrg_voxel_fluid_emitter_kind_get_type ()));
	klass = g_type_class_ref (LRG_TYPE_VOXEL_FLUID_EMITTER_KIND);
	g_assert_cmpstr (g_enum_get_value (klass, LRG_VOXEL_FLUID_EMITTER_SPLASH)->value_nick, ==, "splash");
	g_assert_cmpstr (g_enum_get_value (klass, LRG_VOXEL_FLUID_EMITTER_IMPACT)->value_nick, ==, "impact");
	g_assert_cmpstr (g_enum_get_value (klass, LRG_VOXEL_FLUID_EMITTER_FLOW)->value_nick, ==, "flow");
	g_type_class_unref (klass);
}

/* test_settings:
 * Defaults and setters, and the world it was made for. */
static void
test_settings (Fixture       *f,
               gconstpointer  data)
{
	g_autoptr(LrgVoxelFluidFx) fx = lrg_voxel_fluid_fx_new (f->world);

	(void) data;
	g_assert_true (lrg_voxel_fluid_fx_get_world (fx) == f->world);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_max_particles (fx), ==, 2048);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_max_ripples (fx), ==, 256);
	g_assert_cmpfloat (lrg_voxel_fluid_fx_get_range (fx), ==, 32.0);
	g_assert_true (lrg_voxel_fluid_fx_get_ambient (fx));
	g_assert_cmpfloat (lrg_voxel_fluid_fx_get_daylight (fx), ==, 1.0f);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (fx), ==, 0);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_ripple_count (fx), ==, 0);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_emitter_count (fx), ==, 0);

	lrg_voxel_fluid_fx_set_max_particles (fx, 10);
	lrg_voxel_fluid_fx_set_max_ripples (fx, 3);
	lrg_voxel_fluid_fx_set_range (fx, 12.5);
	lrg_voxel_fluid_fx_set_ambient (fx, FALSE);
	lrg_voxel_fluid_fx_set_daylight (fx, 0.25f);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_max_particles (fx), ==, 10);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_max_ripples (fx), ==, 3);
	g_assert_cmpfloat (lrg_voxel_fluid_fx_get_range (fx), ==, 12.5);
	g_assert_false (lrg_voxel_fluid_fx_get_ambient (fx));
	g_assert_cmpfloat (lrg_voxel_fluid_fx_get_daylight (fx), ==, 0.25f);
	/* daylight is clamped, and nonsense reads as full day */
	lrg_voxel_fluid_fx_set_daylight (fx, 3.0f);
	g_assert_cmpfloat (lrg_voxel_fluid_fx_get_daylight (fx), ==, 1.0f);
	lrg_voxel_fluid_fx_set_daylight (fx, NAN);
	g_assert_cmpfloat (lrg_voxel_fluid_fx_get_daylight (fx), ==, 1.0f);
	/* reading past the end */
	g_assert_false (lrg_voxel_fluid_fx_get_particle (fx, 0, NULL, NULL));
	g_assert_false (lrg_voxel_fluid_fx_get_ripple (fx, 0, NULL, NULL, NULL));
}

/* test_splash_dry:
 * On dry ground a splash throws spray upwards and outwards and makes no
 * ring; the droplets rise, fall back and die on the stone before their
 * lives end. */
static void
test_splash_dry (Fixture       *f,
                 gconstpointer  data)
{
	g_autoptr(LrgVoxelFluidFx) fx = lrg_voxel_fluid_fx_new (f->world);
	gdouble p[3];
	gfloat  v[3];
	guint   n;
	guint   i;
	guint   rising = 0;

	(void) data;
	lrg_voxel_fluid_fx_splash (fx, -5.5, 0.0, -5.5, f->water, 1.0f);
	n = lrg_voxel_fluid_fx_get_particle_count (fx);
	/* 14 drops and 5 puffs of mist */
	g_assert_cmpuint (n, ==, 19);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_ripple_count (fx), ==, 0);
	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_voxel_fluid_fx_get_particle (fx, i, p, v));
		g_assert_cmpfloat (fabs (p[0] + 5.5), <=, 0.26);
		g_assert_cmpfloat (fabs (p[2] + 5.5), <=, 0.26);
		g_assert_cmpfloat (v[1], >, 0.0f);
	}
	/* a moment later they are all higher up */
	run (fx, 0.05f);
	for (i = 0; i < lrg_voxel_fluid_fx_get_particle_count (fx); i++)
	{
		g_assert_true (lrg_voxel_fluid_fx_get_particle (fx, i, p, NULL));
		if (p[1] > 0.025)
			rising++;
	}
	g_assert_cmpuint (rising, ==, n);
	/* the shortest-lived drop lives 0.8 s; by 0.75 s every one has
	 * landed (and the mist, at most 0.7 s, is gone) */
	run (fx, 0.7f);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (fx), ==, 0);

	/* nothing for nothing, or for nonsense */
	lrg_voxel_fluid_fx_splash (fx, 0.0, 0.0, 0.0, f->water, 0.0f);
	lrg_voxel_fluid_fx_splash (fx, NAN, 0.0, 0.0, f->water, 1.0f);
	lrg_voxel_fluid_fx_splash (fx, 0.0, 1e12, 0.0, f->water, 1.0f);
	lrg_voxel_fluid_fx_ripple (fx, 0.0, 0.0, 0.0, f->water, 0.0f);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (fx), ==, 0);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_ripple_count (fx), ==, 0);
}

/* test_splash_pool:
 * In the pool a splash makes a ring on the surface that spreads and
 * fades until it is gone; the falling drops sink into the water (dying
 * early, some leaving small rings). */
static void
test_splash_pool (Fixture       *f,
                  gconstpointer  data)
{
	g_autoptr(LrgVoxelFluidFx) fx = lrg_voxel_fluid_fx_new (f->world);
	gdouble c[3];
	gfloat  r0;
	gfloat  a0;
	gfloat  r1;
	gfloat  a1;

	(void) data;
	/* the fluid is read from the point when no block is given */
	lrg_voxel_fluid_fx_splash (fx, 2.0, 0.92, 2.0, LRG_VOXEL_AIR, 2.0f);
	/* 24 drops and 8 puffs */
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (fx), ==, 32);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_ripple_count (fx), ==, 1);
	g_assert_true (lrg_voxel_fluid_fx_get_ripple (fx, 0, c, &r0, &a0));
	g_assert_cmpfloat (c[0], ==, 2.0);
	g_assert_cmpfloat (c[2], ==, 2.0);
	/* the ring sits on the drawn surface: a full pool is drawn 0.92 high */
	g_assert_cmpfloat (fabs (c[1] - 0.92), <, 1e-9);
	/* even when the point given is the cell's top */
	lrg_voxel_fluid_fx_ripple (fx, 1.0, 1.0, 1.0, f->water, 1.0f);
	g_assert_true (lrg_voxel_fluid_fx_get_ripple (fx, 1, c, NULL, NULL));
	g_assert_cmpfloat (fabs (c[1] - 0.92), <, 1e-9);

	run (fx, 0.3f);
	g_assert_true (lrg_voxel_fluid_fx_get_ripple (fx, 0, NULL, &r1, &a1));
	g_assert_cmpfloat (r1, >, r0);
	g_assert_cmpfloat (a1, <, a0);

	/* the drops are back in the water before any could die of age, and
	 * a few left rings of their own */
	run (fx, 0.45f);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (fx), ==, 0);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_ripple_count (fx), >, 1);

	/* everything fades out in a few seconds */
	run (fx, 3.0f);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_ripple_count (fx), ==, 0);

	/* a ripple on its own */
	lrg_voxel_fluid_fx_ripple (fx, 1.0, 1.0, 1.0, f->water, 1.5f);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_ripple_count (fx), ==, 1);
	lrg_voxel_fluid_fx_clear (fx);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_ripple_count (fx), ==, 0);
}

/* test_caps:
 * The caps limit what a splash makes; 0 turns a kind off. */
static void
test_caps (Fixture       *f,
           gconstpointer  data)
{
	g_autoptr(LrgVoxelFluidFx) fx = lrg_voxel_fluid_fx_new (f->world);

	(void) data;
	lrg_voxel_fluid_fx_set_max_particles (fx, 5);
	lrg_voxel_fluid_fx_set_max_ripples (fx, 0);
	lrg_voxel_fluid_fx_splash (fx, 2.0, 0.92, 2.0, f->water, 2.0f);
	lrg_voxel_fluid_fx_splash (fx, 2.0, 0.92, 2.0, f->water, 2.0f);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (fx), ==, 5);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_ripple_count (fx), ==, 0);
	lrg_voxel_fluid_fx_set_max_particles (fx, 0);
	lrg_voxel_fluid_fx_clear (fx);
	lrg_voxel_fluid_fx_splash (fx, 2.0, 0.92, 2.0, f->water, 2.0f);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (fx), ==, 0);
}

/* test_paused:
 * An update of 0 seconds (a paused game) moves nothing; neither does a
 * nonsense step. */
static void
test_paused (Fixture       *f,
             gconstpointer  data)
{
	g_autoptr(LrgVoxelFluidFx) fx = lrg_voxel_fluid_fx_new (f->world);
	gdouble a[3];
	gdouble b[3];

	(void) data;
	lrg_voxel_fluid_fx_splash (fx, 2.0, 0.92, 2.0, f->water, 1.0f);
	g_assert_true (lrg_voxel_fluid_fx_get_particle (fx, 0, a, NULL));
	lrg_voxel_fluid_fx_update (fx, 0.0f, NULL, 0.0, 0.0, 0.0);
	lrg_voxel_fluid_fx_update (fx, NAN, NULL, 0.0, 0.0, 0.0);
	lrg_voxel_fluid_fx_update (fx, -1.0f, NULL, 0.0, 0.0, 0.0);
	g_assert_true (lrg_voxel_fluid_fx_get_particle (fx, 0, b, NULL));
	g_assert_cmpmem (a, sizeof (a), b, sizeof (b));
	/* a long step is cut to a tenth of a second: the drop has not flown off */
	lrg_voxel_fluid_fx_update (fx, 30.0f, NULL, 0.0, 0.0, 0.0);
	g_assert_true (lrg_voxel_fluid_fx_get_particle (fx, 0, b, NULL));
	g_assert_cmpfloat (fabs (b[1] - a[1]), <, 0.6);
}

/* test_deterministic:
 * The same seed and calls give the same spray; another seed does not. */
static void
test_deterministic (Fixture       *f,
                    gconstpointer  data)
{
	g_autoptr(LrgVoxelFluidFx) a = lrg_voxel_fluid_fx_new (f->world);
	g_autoptr(LrgVoxelFluidFx) b = lrg_voxel_fluid_fx_new (f->world);
	g_autoptr(LrgVoxelFluidFx) c = lrg_voxel_fluid_fx_new (f->world);
	gdouble pa[3];
	gdouble pb[3];
	gdouble pc[3];
	guint   i;
	gboolean differs = FALSE;

	(void) data;
	lrg_voxel_fluid_fx_set_seed (a, 42);
	lrg_voxel_fluid_fx_set_seed (b, 42);
	lrg_voxel_fluid_fx_set_seed (c, 43);
	lrg_voxel_fluid_fx_splash (a, -4.0, 0.0, -4.0, f->water, 1.5f);
	lrg_voxel_fluid_fx_splash (b, -4.0, 0.0, -4.0, f->water, 1.5f);
	lrg_voxel_fluid_fx_splash (c, -4.0, 0.0, -4.0, f->water, 1.5f);
	run (a, 0.2f);
	run (b, 0.2f);
	run (c, 0.2f);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (a), ==,
	                  lrg_voxel_fluid_fx_get_particle_count (b));
	for (i = 0; i < lrg_voxel_fluid_fx_get_particle_count (a); i++)
	{
		g_assert_true (lrg_voxel_fluid_fx_get_particle (a, i, pa, NULL));
		g_assert_true (lrg_voxel_fluid_fx_get_particle (b, i, pb, NULL));
		g_assert_cmpmem (pa, sizeof (pa), pb, sizeof (pb));
		if (lrg_voxel_fluid_fx_get_particle (c, i, pc, NULL) && memcmp (pa, pc, sizeof (pa)) != 0)
			differs = TRUE;
	}
	g_assert_true (differs);
}

/* waterfall:
 * A falling column of water from Y 6 down to 1 over the pool's cell
 * (1, 0, 1), a running surface at Y 0 from X -6 to -3 (Z -6, on the
 * floor, flowing +X), and a lava fall onto the floor at (-6, 0..2, 6). */
static void
waterfall (Fixture *f)
{
	gint y;
	gint x;

	for (y = 1; y <= 6; y++)
		lrg_voxel_world_set_voxel_full (f->world, 1, y, 1, f->water,
		                                lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL,
		                                                           LRG_VOXEL_FLUID_FLOW_DOWN, FALSE));
	for (x = -6; x <= -3; x++)
		lrg_voxel_world_set_voxel_full (f->world, x, 0, -6, f->water,
		                                lrg_voxel_fluid_state_new (500, LRG_VOXEL_FLUID_FLOW_POS_X, FALSE));
	for (y = 0; y <= 2; y++)
		lrg_voxel_world_set_voxel_full (f->world, -6, y, 6, f->lava,
		                                lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL,
		                                                           LRG_VOXEL_FLUID_FLOW_DOWN, FALSE));
}

/* test_ambient:
 * With a renderer, the emitters near the eye play by themselves: spray
 * and rings at the waterfall's foot and the lava's, rings drifting +X on
 * the running surface. Out of range, or with ambient off, nothing. */
static void
test_ambient (Fixture       *f,
              gconstpointer  data)
{
	g_autoptr(LrgVoxelRenderer) r = NULL;
	g_autoptr(LrgVoxelFluidFx)  fx = lrg_voxel_fluid_fx_new (f->world);
	g_autoptr(LrgVoxelFluidFx)  far = lrg_voxel_fluid_fx_new (f->world);
	g_autoptr(LrgVoxelFluidFx)  off = lrg_voxel_fluid_fx_new (f->world);
	gint     i;
	guint    k;
	guint    j;
	gboolean drift = FALSE;

	(void) data;
	waterfall (f);
	r = lrg_voxel_renderer_new (f->world);
	lrg_voxel_renderer_set_mesh_budget (r, 64);
	lrg_voxel_renderer_update (r, 0.0f, 0.0f, 0.0f);
	lrg_voxel_fluid_fx_set_ambient (off, FALSE);
	lrg_voxel_fluid_fx_set_range (far, 4.0);

	for (i = 0; i < 60; i++)
	{
		lrg_voxel_fluid_fx_update (fx, 1.0f / 60.0f, r, 0.0, 2.0, 0.0);
		lrg_voxel_fluid_fx_update (off, 1.0f / 60.0f, r, 0.0, 2.0, 0.0);
		lrg_voxel_fluid_fx_update (far, 1.0f / 60.0f, r, 200.0, 2.0, 0.0);
	}
	/* the water's foot, the lava's foot and four running cells */
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_emitter_count (fx), ==, 6);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (fx), >, 4);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_ripple_count (fx), >, 0);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_emitter_count (off), ==, 0);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (off), ==, 0);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_emitter_count (far), ==, 0);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (far), ==, 0);

	/* the running surface's rings (Z near -5.5) move towards +X: a ring
	 * seen now is seen again one step later, 0.6 voxels a second on */
	for (i = 0; i < 1200 && !drift; i++)
	{
		g_autoptr(GArray) before = g_array_new (FALSE, FALSE, sizeof (gdouble) * 3);

		for (k = 0; k < lrg_voxel_fluid_fx_get_ripple_count (fx); k++)
		{
			gdouble c[3];

			g_assert_true (lrg_voxel_fluid_fx_get_ripple (fx, k, c, NULL, NULL));
			if (c[2] < -5.0)
				g_array_append_vals (before, c, 1);
		}
		lrg_voxel_fluid_fx_update (fx, 1.0f / 60.0f, r, 0.0, 2.0, 0.0);
		for (k = 0; k < lrg_voxel_fluid_fx_get_ripple_count (fx) && !drift; k++)
		{
			gdouble c[3];

			g_assert_true (lrg_voxel_fluid_fx_get_ripple (fx, k, c, NULL, NULL));
			for (j = 0; j < before->len; j++)
			{
				const gdouble *b = (const gdouble *) (before->data + j * sizeof (gdouble) * 3);

				if (c[2] == b[2] && fabs (c[0] - b[0] - 0.6 / 60.0) < 1e-5)
					drift = TRUE;
			}
		}
	}
	g_assert_true (drift);

	/* switching ambient off forgets the emitters */
	lrg_voxel_fluid_fx_set_ambient (fx, FALSE);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_emitter_count (fx), ==, 0);
	/* drawing without a window does nothing (and does not crash) */
	lrg_voxel_fluid_fx_draw (fx, r);
	lrg_voxel_fluid_fx_draw (fx, NULL);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/fluid-fx/emitter-type", test_emitter_type);
	g_test_add ("/voxel/fluid-fx/settings", Fixture, NULL, fixture_set_up, test_settings, fixture_tear_down);
	g_test_add ("/voxel/fluid-fx/splash-dry", Fixture, NULL, fixture_set_up, test_splash_dry, fixture_tear_down);
	g_test_add ("/voxel/fluid-fx/splash-pool", Fixture, NULL, fixture_set_up, test_splash_pool, fixture_tear_down);
	g_test_add ("/voxel/fluid-fx/caps", Fixture, NULL, fixture_set_up, test_caps, fixture_tear_down);
	g_test_add ("/voxel/fluid-fx/paused", Fixture, NULL, fixture_set_up, test_paused, fixture_tear_down);
	g_test_add ("/voxel/fluid-fx/deterministic", Fixture, NULL, fixture_set_up, test_deterministic,
	            fixture_tear_down);
	g_test_add ("/voxel/fluid-fx/ambient", Fixture, NULL, fixture_set_up, test_ambient, fixture_tear_down);

	return g_test_run ();
}
