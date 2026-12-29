/* test-soft-things.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * cushion3d, inflatable3d and cloth3d in a level, and what flies out of a pillow.
 */

#include "lrg-soft-test.h"

static void
switch_on (const gchar *text)
{
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_get_default (), text, NULL));
}

static LrgEntity3D *
add (LrgWorld3D  *world,
     const gchar *name,
     gpointer     one,
     gpointer     other,
     gdouble      x,
     gdouble      y,
     gdouble      z)
{
	LrgEntity3D *entity = lrg_entity3d_new_with_name (name);
	const gfloat at[3] = { (gfloat) x, (gfloat) y, (gfloat) z };

	lrg_entity3d_set_position (entity, at);
	g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (one)));
	g_object_unref (one);
	if (other != NULL)
	{
		g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (other)));
		g_object_unref (other);
	}
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);
	return entity;
}

static LrgWorld3D *
new_world (void)
{
	LrgWorld3D  *world = lrg_world3d_new ();
	const gfloat down[3] = { 0.0f, -9.81f, 0.0f };

	g_assert_true (lrg_dynamics_world_set_gravity (lrg_world3d_ensure_physics (world), down, NULL));
	(void) add (world, "floor", lrg_collider_component3d_new_box (5.0f, 0.5f, 5.0f), NULL, 0, -0.5, 0);
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / FRAME + 0.5); i++)
		lrg_world3d_step (world, (gfloat) FRAME);
}

static gfloat
ask (gpointer     object,
     const gchar *name)
{
	gfloat value = 0.0f;

	g_object_get (object, name, &value, NULL);
	return value;
}

static void
on_ripped (LrgCushionComponent *cushion,
           gdouble              length,
           guint               *times)
{
	g_assert_true (LRG_IS_CUSHION_COMPONENT (cushion));
	g_assert_cmpfloat (length, >, 0.0);
	(*times)++;
}

static void
on_burst (LrgInflatableComponent *bed,
          guint                  *times)
{
	g_assert_true (LRG_IS_INFLATABLE_COMPONENT (bed));
	(*times)++;
}

/* Nobody switched it on: a crate falls as if neither was there. */
static void
test_off (void)
{
	gfloat ends[2][3];
	guint  with;

	switch_on ("");
	for (with = 0; with < 2; with++)
	{
		g_autoptr(LrgWorld3D)  world = new_world ();
		LrgRigidBodyComponent *body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
		LrgEntity3D           *crate;

		g_object_set (body, "mass", 10.0f, NULL);
		crate = add (world, "crate", lrg_collider_component3d_new_box (0.2f, 0.2f, 0.2f), body, 0.03, 1.0, 0);
		if (with)
		{
			LrgCushionComponent    *cushion = lrg_cushion_component_new ();
			LrgInflatableComponent *bed = lrg_inflatable_component_new ();

			(void) add (world, "cushion", cushion, lrg_mesh_renderer_component_new (), 0, 0.1, 0);
			(void) add (world, "bed", bed, lrg_mesh_renderer_component_new (), 0, 0.1, 0);
			run (world, 1.0);
			g_assert_null (lrg_cushion_component_get_body (cushion));
			g_assert_null (lrg_inflatable_component_get_body (bed));
			g_assert_cmpfloat (ask (cushion, "weight"), ==, 0.0f);
			g_assert_false (lrg_cushion_component_rip (cushion, ends[0], 0.1));
			lrg_cushion_component_shake (cushion, 1.0);
			lrg_inflatable_component_puncture (bed, 1e-4);
		}
		else
			run (world, 1.0);
		lrg_entity3d_get_world_position (crate, ends[with]);
	}
	g_assert_cmpmem (ends[0], sizeof ends[0], ends[1], sizeof ends[1]);
}

/* A gap is to be seen: about as long as the slit, some cm wide, and on the cover. */
static void
see_slit (LrgWorld3D          *world,
          LrgCushionComponent *pillow,
          gfloat               length)
{
	LrgEntity3D       *entity;
	const LrgMeshData *mesh;
	const gfloat      *at, *skin;
	gfloat             from_end = 0.0f, wide = 0.0f;
	guint              n, n_skin, i, j;

	lrg_component_late_update (LRG_COMPONENT (pillow), (gfloat) FRAME);
	entity = lrg_world3d_find_by_name (world, "slits");
	g_assert_nonnull (entity);
	mesh = lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT)));
	g_assert_nonnull (mesh);
	at = lrg_mesh_data_get_positions (mesh, NULL);
	skin = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_cushion_component_get_body (pillow)), &n_skin);
	n = lrg_mesh_data_get_n_vertices (mesh);
	g_assert_cmpuint (n, ==, 63);                                  /* 9 along, 7 across */
	for (i = 0; i < n; i++)
	{
		gfloat nearest = G_MAXFLOAT;

		for (j = 0; j < n_skin / 3u; j++)
			nearest = MIN (nearest, hypotf (hypotf (at[3 * i] - skin[3 * j], at[3 * i + 1] - skin[3 * j + 1]), at[3 * i + 2] - skin[3 * j + 2]));
		g_assert_cmpfloat (nearest, <, 0.05f);
	}
	/* along it: where threads are cut the pillow draws its rim in, and the gap goes with it */
	for (i = 0; i < 8; i++)
		from_end += hypotf (hypotf (at[3 * i] - at[3 * i + 3], at[3 * i + 1] - at[3 * i + 4]), at[3 * i + 2] - at[3 * i + 5]);
	for (i = 0; i < 6; i++)
		wide += hypotf (hypotf (at[27 * i + 12] - at[27 * i + 39], at[27 * i + 13] - at[27 * i + 40]), at[27 * i + 14] - at[27 * i + 41]);
	g_test_message ("a slit of %.0f mm is seen %.0f mm long and %.0f wide", 1e3 * length, 1e3 * from_end, 1e3 * wide);
	g_assert_cmpfloat (from_end, >, 0.6f * length);
	g_assert_cmpfloat (from_end, <, 1.1f * length);
	g_assert_cmpfloat (wide, >, 0.015f);
	g_assert_cmpfloat (wide, <, 0.055f);
}

/* A pillow rips, sheds, is stuffed again and sewn up; nothing is lost. */
static void
test_pillow (void)
{
	g_autoptr(LrgWorld3D) world = new_world ();
	LrgCushionComponent  *pillow = lrg_cushion_component_new ();
	const gfloat          seam[3] = { 0.3f, 0.09f, 0.0f }, all[3] = { 0, 0, 0 };
	guint                 ripped = 0, i;
	gdouble               before, out, flying;
	const LrgMeshData    *mesh;
	LrgEntity3D          *entity;

	switch_on ("soft");
	g_object_set (pillow, "filling", "down", "mass", 0.5f, NULL);
	g_signal_connect (pillow, "ripped", G_CALLBACK (on_ripped), &ripped);
	entity = add (world, "pillow", pillow, lrg_mesh_renderer_component_new (), 0, 0.1, 0);
	run (world, 1.0);
	g_assert_nonnull (lrg_cushion_component_get_body (pillow));
	before = ask (pillow, "weight");
	/* half a kilogram and its cover */
	g_assert_cmpfloat (before, >, 0.55);
	g_assert_cmpfloat (before, <, 0.65);
	g_assert_cmpfloat (ask (pillow, "warmth"), >, 2.0f);
	g_assert_null (lrg_cushion_component_get_fluff (pillow));
	lrg_component_late_update (LRG_COMPONENT (pillow), (gfloat) FRAME);
	mesh = lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT)));
	g_assert_nonnull (mesh);
	g_assert_true (lrg_cushion_component_rip (pillow, seam, 0.25));
	run (world, 1.0);
	g_assert_cmpuint (ripped, ==, 1);
	g_assert_cmpfloat_with_epsilon (ask (pillow, "hole"), 0.25, 1e-6);
	see_slit (world, pillow, 0.25f);
	for (i = 0; i < 3; i++)
	{
		lrg_cushion_component_shake (pillow, 1.0);
		run (world, 0.5);
	}
	g_assert_nonnull (lrg_cushion_component_get_fluff (pillow));
	out = lrg_soft_fluff_get_mass (lrg_cushion_component_get_fluff (pillow), &flying);
	g_test_message ("%.0f g of 500 are out, %.0f of them in the air", 1e3 * out, 1e3 * flying);
	g_assert_cmpfloat (out, >, 0.03);
	g_assert_cmpfloat (flying, >, 0.0);
	g_assert_cmpfloat_with_epsilon (ask (pillow, "spilled"), out, 1e-6);
	physics_check ("soft", "a pillow, its cover and all that flew out of it", "nothing is lost", "g", 1e3 * before, 1e3 * (ask (pillow, "weight") + out), 0.5);
	lrg_component_late_update (LRG_COMPONENT (pillow), (gfloat) FRAME);
	g_assert_nonnull (lrg_world3d_find_by_name (world, "fluff"));
	run (world, 8.0);
	out = lrg_soft_fluff_get_mass (lrg_cushion_component_get_fluff (pillow), &flying);
	g_assert_cmpfloat (flying, <, 0.05 * out);                  /* it lies about */
	g_assert_cmpfloat_with_epsilon (lrg_cushion_component_restuff (pillow, all, 100.0), out, 0.002);
	lrg_cushion_component_sew (pillow);
	run (world, 0.5);
	g_assert_cmpfloat_with_epsilon (ask (pillow, "weight"), before, 1e-3);
	g_assert_cmpfloat (ask (pillow, "hole"), ==, 0.0f);
	lrg_component_late_update (LRG_COMPONENT (pillow), (gfloat) FRAME);
	g_assert_null (lrg_world3d_find_by_name (world, "slits"));
	g_assert_cmpfloat (ask (pillow, "spilled"), <, 0.002f);
	lrg_cushion_component_repair (pillow);
	g_assert_null (lrg_cushion_component_get_fluff (pillow));
	run (world, 0.1);
}

static void
test_layers (void)
{
	g_autoptr(LrgWorld3D)  world = new_world ();
	LrgCushionComponent   *bed = lrg_cushion_component_new ();
	LrgRigidBodyComponent *body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	LrgEntity3D           *crate;
	LrgSoftBody           *soft;
	gfloat                 at[3];

	switch_on ("soft");
	g_object_set (bed, "shape", "box", "size-x", 0.9f, "size-y", 0.2f, "size-z", 0.9f, "layers", "springs 0.14, seat-foam 0.04, wool-filling", NULL);
	(void) add (world, "bed", bed, lrg_mesh_renderer_component_new (), 0, 0.1, 0);
	g_object_set (body, "mass", 40.0f, NULL);
	crate = add (world, "crate", lrg_collider_component3d_new_box (0.2f, 0.1f, 0.2f), body, 0, 0.32, 0);
	run (world, 3.0);
	soft = lrg_cushion_component_get_body (bed);
	g_assert_cmpuint (lrg_soft_body_get_n_fillings (soft), ==, 3);
	g_assert_cmpint (lrg_soft_filling_get_kind (lrg_soft_body_get_filling (soft, 0)), ==, LRG_SOFT_FILLING_SPRINGS);
	g_assert_cmpint (lrg_soft_filling_get_kind (lrg_soft_body_get_filling (soft, 2)), ==, LRG_SOFT_FILLING_FIBRES);
	g_assert_cmpuint (lrg_soft_body_get_n_springs (soft), >, 80);
	lrg_entity3d_get_world_position (crate, at);
	g_test_message ("40 kg sink in by %.0f mm; it is pressed by %.0f N", 1e3 * (0.3 - at[1]), ask (bed, "load"));
	g_assert_cmpfloat (at[1], <, 0.29f);
	g_assert_cmpfloat (at[1], >, 0.12f);
	/* what lies on it, twice: once on it, once under it; and its own weight */
	g_assert_cmpfloat (ask (bed, "load"), >, 1.8f * 40 * 9.81f);
	g_assert_cmpfloat (ask (bed, "load"), <, 3.5f * 40 * 9.81f);
	g_assert_cmpfloat (ask (bed, "flat"), >, 0.0f);
	/* a name that nobody knows is said and left out */
	g_test_expect_message ("Libregnum-World3D", G_LOG_LEVEL_WARNING, "*unobtainium*");
	g_test_expect_message ("Libregnum-World3D", G_LOG_LEVEL_WARNING, "*layer*");
	g_object_set (bed, "layers", "unobtainium 0.1, seat-foam", NULL);
	run (world, FRAME);
	g_test_assert_expected_messages ();
	g_assert_cmpuint (lrg_soft_body_get_n_fillings (lrg_cushion_component_get_body (bed)), ==, 1);
}

static void
test_bed (void)
{
	g_autoptr(LrgWorld3D)   world = new_world ();
	LrgInflatableComponent *bed = lrg_inflatable_component_new ();
	const gfloat            side[3] = { 0.4f, 0.1f, 0.0f };
	guint                   burst = 0;

	switch_on ("soft");
	g_object_set (bed, "size-x", 0.7f, "size-z", 0.7f, NULL);
	g_signal_connect (bed, "burst", G_CALLBACK (on_burst), &burst);
	(void) add (world, "bed", bed, lrg_mesh_renderer_component_new (), 0, 0.1, 0);
	run (world, 2.0);
	g_assert_cmpfloat_with_epsilon (ask (bed, "gas"), 3000.0f, 150.0f);
	g_assert_cmpfloat (ask (bed, "gas-mass"), >, 0.08f);
	lrg_inflatable_component_puncture (bed, 1e-4);
	g_assert_cmpfloat_with_epsilon (ask (bed, "leak"), 1e-4f, 1e-8f);
	run (world, 2.0);
	g_assert_cmpfloat (ask (bed, "gas"), <, 2500.0f);
	lrg_inflatable_component_patch (bed);
	lrg_inflatable_component_inflate (bed, 2000.0);
	run (world, 2.0);
	g_assert_cmpfloat_with_epsilon (ask (bed, "gas"), 2000.0f, 150.0f);
	g_assert_cmpuint (burst, ==, 0);
	/* more than its skin bears: 16 MPa x 0.4 mm */
	g_object_set (bed, "skin", 0.00002f, "pressure", 9000.0f, NULL);
	run (world, 1.0);
	g_assert_cmpuint (burst, >, 0);
	g_assert_cmpfloat (ask (bed, "gas"), <, 3000.0f);
	lrg_inflatable_component_repair (bed);
	run (world, FRAME);
	g_assert_true (lrg_soft_body_rip (lrg_inflatable_component_get_body (bed), side, 0.1, FALSE));
}

/* A pillow that condition3d says is wet weighs more, keeps less warm, and its cotton packs. */
static void
test_wet (void)
{
	g_autoptr(LrgWorld3D)  world = new_world ();
	LrgCushionComponent   *pillow = lrg_cushion_component_new ();
	LrgConditionComponent *past = lrg_condition_component_new ("cotton-filling", 0.1);
	gfloat                 dry, warm, high;
	gfloat                 low[3], top[3];

	switch_on ("soft, soaking");
	g_object_set (pillow, "filling", "cotton-filling", "mass", 1.0f, NULL);
	(void) add (world, "sky", lrg_condition_world_component_new (), NULL, 0, 0, 0);
	(void) add (world, "pillow", pillow, past, 0, 0.1, 0);
	run (world, 2.0);
	dry = ask (pillow, "weight");
	warm = ask (pillow, "warmth");
	g_assert_true (lrg_soft_thing_get_bounds (LRG_SOFT_THING (lrg_cushion_component_get_body (pillow)), low, top));
	high = top[1];
	g_assert_cmpfloat (lrg_condition_component_happen (past, LRG_CONDITION_WATER, NULL, 0.0, 1.0), >, 0.0);
	run (world, 3.0);
	g_assert_true (lrg_soft_thing_get_bounds (LRG_SOFT_THING (lrg_cushion_component_get_body (pillow)), low, top));
	g_test_message ("dry %.2f kg, %.1f K m2/W, %.0f mm; wet %.2f kg, %.1f, %.0f", dry, warm, 1e3 * high, ask (pillow, "weight"), ask (pillow, "warmth"), 1e3 * top[1]);
	g_assert_cmpfloat (ask (pillow, "weight"), >, 1.2f * dry);
	g_assert_cmpfloat (ask (pillow, "warmth"), <, 0.5f * warm);
	g_assert_cmpfloat (top[1], <, high - 0.003f);
}

/* ==== what sleeps must wake ==== */

typedef struct
{
	LrgWorld3D            *world;
	LrgDynamicsWorld      *physics;
	LrgCushionComponent   *pillow;
	LrgConditionComponent *past;
	LrgSoftThing          *thing;
	guint                  table;
	guint                  crate;
	gdouble                at;          /* s since it was disturbed */
} Sleeper;

static void
wake_nothing (Sleeper *it)
{
	(void) it;
}

static void
wake_push (Sleeper *it)
{
	const gfloat push[3] = { 12.0f, 0.0f, 0.0f };

	if (it->at < 0.5)
		g_assert_true (lrg_dynamics_world_apply_force (it->physics, it->crate, push, NULL));
}

static void
wake_heavier (Sleeper *it)
{
	if (it->at == 0.0)
		g_assert_true (lrg_dynamics_world_set_mass (it->physics, it->crate, 12.0f, NULL));
}

static void
wake_unload (Sleeper *it)
{
	if (it->at == 0.0)
		g_assert_true (lrg_dynamics_world_remove_body (it->physics, it->crate, NULL));
}

static void
wake_touch (Sleeper *it)
{
	if (it->at == 0.0)
		(void) soft_box (it->physics, 0.3, 0.04, 0.04, 0.04, 0.17, 0.62, 0.0);
}

static void
wake_no_table (Sleeper *it)
{
	if (it->at == 0.0)
		g_assert_true (lrg_dynamics_world_remove_body (it->physics, it->table, NULL));
}

static void
wake_gravity (Sleeper *it)
{
	const gfloat down[3] = { 0.0f, -2.0f, 0.0f };

	if (it->at == 0.0)
		g_assert_true (lrg_dynamics_world_set_gravity (it->physics, down, NULL));
}

static void
wake_water (Sleeper *it)
{
	if (it->at == 0.0)
		g_assert_cmpfloat (lrg_condition_component_happen (it->past, LRG_CONDITION_WATER, NULL, 0.0, 1.0), >, 0.0);
}

static void
wake_warmth (Sleeper *it)
{
	if (it->at == 0.0)
		lrg_soft_thing_set_state (it->thing, 353.0, 0.0);
}

/* A pillow on a table, alone or with a crate of 3 kg on it, comes to rest and sleeps.  Whatever is
 * done to it or to the crate wakes it at once, it does what it would have done, and when nothing is
 * done it stays where it is, also when somebody wakes it: to sleep is not to be held. */
static void
test_wakes (void)
{
	static const struct {
		const gchar *name;
		void       (*act) (Sleeper *it);
		gboolean     loaded;
		gboolean     wakes;
		gdouble      up;            /* how the load goes, or its top: at least so far up, or down when below 0, m */
	} ways[] = {
		{ "nothing", wake_nothing, TRUE, FALSE, 0.0 },
		{ "nothing, alone", wake_nothing, FALSE, FALSE, 0.0 },
		{ "push", wake_push, TRUE, TRUE, 0.0 },
		{ "heavier", wake_heavier, TRUE, TRUE, -0.003 },
		{ "load taken off", wake_unload, TRUE, TRUE, 0.003 },
		{ "touch", wake_touch, FALSE, TRUE, 0.0 },
		{ "no table", wake_no_table, TRUE, TRUE, -0.2 },
		{ "gravity", wake_gravity, TRUE, TRUE, 0.002 },
		{ "water", wake_water, TRUE, TRUE, -0.001 },
		{ "warmth", wake_warmth, TRUE, TRUE, 0.0 }
	};
	guint i, f, bad = 0;

	for (i = 0; i < G_N_ELEMENTS (ways); i++)
	{
		g_autoptr(LrgWorld3D) world = NULL;
		Sleeper               it = { NULL };
		gfloat                low[3], top[3], high, crate[3], now[3];
		gdouble               went;
		gint                  slept = -1, woke = -1;

		switch_on ("soft, soaking");
		it.world = world = new_world ();
		it.physics = lrg_world3d_ensure_physics (world);
		it.pillow = lrg_cushion_component_new ();
		it.past = lrg_condition_component_new ("cotton-filling", 0.1);
		g_object_set (it.pillow, "filling", "cotton-filling", "mass", 1.0f, NULL);
		it.table = soft_box (it.physics, 0.0, 0.5, 0.2, 0.5, 0.0, 0.2, 0.0);
		(void) add (world, "sky", lrg_condition_world_component_new (), NULL, 0, 0, 0);
		(void) add (world, "pillow", it.pillow, it.past, 0, 0.5, 0);
		if (ways[i].loaded)
			it.crate = soft_box (it.physics, 3.0, 0.1, 0.05, 0.1, 0.0, 0.68, 0.0);
		for (f = 0; f < 720 && slept < 0; f++)
		{
			run (world, FRAME);
			it.thing = LRG_SOFT_THING (lrg_cushion_component_get_body (it.pillow));
			if (lrg_soft_thing_is_asleep (it.thing))
				slept = (gint) f;
		}
		run (world, 0.5);
		g_assert_true (lrg_soft_thing_get_bounds (it.thing, low, top));
		high = top[1];
		if (ways[i].loaded)
			soft_place (it.physics, it.crate, crate);
		for (f = 0; f < 120; f++)
		{
			it.at = f * FRAME;
			ways[i].act (&it);
			run (world, FRAME);
			if (woke < 0 && !lrg_soft_thing_is_asleep (it.thing))
				woke = (gint) f;
		}
		if (!ways[i].wakes)
		{
			/* woken for nothing it does not stir */
			lrg_soft_thing_wake (it.thing);
			run (world, 1.0);
		}
		g_assert_true (lrg_soft_thing_get_bounds (it.thing, low, top));
		memset (now, 0, sizeof now);
		if (ways[i].loaded && ways[i].act != wake_unload)
		{
			soft_place (it.physics, it.crate, now);
			now[0] -= crate[0];
			now[1] -= crate[1];
		}
		/* (a ball has to fall first, and what is wet is told to the pillow twice a second) */
		/* the load, or its top without one: it bulges beside a load that presses harder */
		went = ways[i].loaded && ways[i].act != wake_unload ? now[1] : top[1] - high;
		g_test_message ("%s: asleep after frame %d, woke in frame %d; its top goes by %.2f mm, the crate by %.2f aside and %.2f up",
		                ways[i].name, slept, woke, 1e3 * (top[1] - high), 1e3 * now[0], 1e3 * now[1]);
		if (slept < 0 || (ways[i].wakes ? woke < 0 || woke > (ways[i].act == wake_touch || ways[i].act == wake_water ? 30 : 2) : woke >= 0 || fabs (top[1] - high) > 5e-4 || fabsf (now[1]) > 5e-4f) ||
		    (ways[i].up > 0.0 && !(went > ways[i].up)) || (ways[i].up < 0.0 && !(went < ways[i].up)) ||
		    (ways[i].act == wake_push && !(now[0] > 0.002f)))
		{
			g_test_message ("%s: WRONG", ways[i].name);
			bad++;
		}
	}
	g_assert_cmpuint (bad, ==, 0);
}

/* An air bed that empties lets down what lies on it, and does not throw it off. */
static void
test_sag (void)
{
	g_autoptr(LrgWorld3D)      world = new_world ();
	LrgDynamicsWorld          *physics = lrg_world3d_ensure_physics (world);
	LrgInflatableComponent    *bed = lrg_inflatable_component_new ();
	g_autoptr(LrgPhysicsShape) crate = lrg_physics_shape_new_box (0.2f, 0.1f, 0.2f);
	const gfloat               from[3] = { 0.0f, 0.31f, 0.0f };
	gfloat                     at[3], was = 1.0f;
	gdouble                    heaviest = 0.0;
	guint                      id, s;

	switch_on ("soft");
	g_object_set (bed, "size-x", 0.7f, "size-y", 0.2f, "size-z", 0.7f, NULL);
	(void) add (world, "bed", bed, lrg_mesh_renderer_component_new (), 0, 0.101, 0);
	run (world, 0.2);
	g_assert_true (lrg_dynamics_world_add_body (physics, crate, LRG_DYNAMICS_BODY_DYNAMIC, 30.0f, from, NULL, &id, NULL));
	run (world, 1.5);
	lrg_inflatable_component_puncture (bed, 5e-4);
	for (s = 0; s < 480; s++)
	{
		run (world, FRAME);
		heaviest = MAX (heaviest, ask (bed, "load"));
		if (s % 30 != 29)
			continue;
		soft_place (physics, id, at);
		g_assert_cmpfloat (at[1], <, was + 0.01f);
		was = at[1];
	}
	g_test_message ("after 8 s 30 kg lie at %.0f mm; the most that pressed on it: %.0f N", 1e3 * (at[1] - 0.1), heaviest);
	g_assert_cmpfloat (at[1] - 0.1, <, 0.1);
	/* its weight counts above and below */
	g_assert_cmpfloat (heaviest, <, 3.0 * 2.0 * 30.0 * 9.81);
}

/* What falls on a mattress limply, thick and thin, comes to rest on it, and jumps no higher than
 * it fell from: a depth that was measured in the shape at rest once threw feet out for ever. */
static void
test_fall (void)
{
	static const gchar *const beds[] = { "springs 0.15, seat-foam 0.04, wool-filling", "seat-foam 0.14, memory-foam" };
	static const gfloat       limbs[5][5] = { { 0.12f, 0.12f, 0.1f, -0.15f, 14.0f }, { 0.12f, 0.06f, -0.15f, -0.15f, 9.0f }, { 0.07f, 0.17f, 0.1f, 0.2f, 6.0f }, { 0.05f, 0.17f, -0.1f, 0.2f, 3.5f }, { 0.04f, 0.08f, -0.25f, 0.2f, 1.0f } };
	const gfloat              lying[4] = { 0.70710678f, 0.0f, 0.0f, 0.70710678f };
	guint                     b, i, s;

	for (b = 0; b < G_N_ELEMENTS (beds); b++)
	{
		g_autoptr(LrgWorld3D) world = new_world ();
		LrgDynamicsWorld     *physics = lrg_world3d_ensure_physics (world);
		LrgCushionComponent  *bed = lrg_cushion_component_new ();
		LrgSoftBody          *body;
		guint                 ids[5];
		gdouble               moving = 0.0, strained = 0.0, highest = 0.0;
		gfloat                low[3], high[3], at[3];

		switch_on ("soft");
		g_object_set (bed, "shape", "box", "layers", beds[b], "size-x", 0.9f, "size-y", 0.2f, "size-z", 0.9f, NULL);
		(void) add (world, "bed", bed, lrg_mesh_renderer_component_new (), 0, 0.101, 0);
		run (world, 0.3);
		body = lrg_cushion_component_get_body (bed);
		/* its layers are as high as they were to be: nothing pulls */
		g_assert_true (lrg_soft_thing_get_bounds (LRG_SOFT_THING (body), low, high));
		g_assert_cmpfloat_with_epsilon (high[1] - low[1], 0.2f, 0.004f);
		for (i = 0; i < 5; i++)
		{
			g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_capsule (limbs[i][0], limbs[i][1]);
			const gfloat               from[3] = { limbs[i][2], 0.75f, limbs[i][3] };

			g_assert_true (lrg_dynamics_world_add_body (physics, shape, LRG_DYNAMICS_BODY_DYNAMIC, limbs[i][4], from, lying, &ids[i], NULL));
		}
		for (s = 0; s < 210; s++)
		{
			run (world, FRAME);
			for (i = 0; i < 5 && s > 25; i++)
			{
				soft_place (physics, ids[i], at);
				highest = MAX (highest, at[1]);
			}
			if (s >= 180)
			{
				gdouble now;

				lrg_soft_thing_get_energy (LRG_SOFT_THING (body), &now, &strained);
				moving = MAX (moving, now);
			}
		}
		g_test_message ("%s: jumps to %.2f m of 0.75; %.2g J after 3 s", beds[b], highest, moving);
		g_assert_cmpfloat (highest, <, 0.75);
		g_assert_cmpfloat (moving, <, 0.5);
		g_assert_true (lrg_soft_thing_get_bounds (LRG_SOFT_THING (body), low, high));
		g_assert_cmpfloat (high[1], <, 0.23f);
	}
}

/* A blanket of the level lies on a mattress of it, though nobody said so. */
static void
test_blanket (void)
{
	guint on;

	for (on = 0; on < 2; on++)
	{
		g_autoptr(LrgWorld3D) world = new_world ();
		LrgCushionComponent  *bed = lrg_cushion_component_new ();
		LrgClothComponent    *blanket = lrg_cloth_component_new ();
		LrgEntity3D          *entity;
		LrgSubstancePartsComponent *parts;
		const gfloat          flat[4] = { 0.70710678f, 0.0f, 0.0f, 0.70710678f };
		const gfloat         *x;
		gfloat                lowest = 10.0f;
		guint                 n, i;

		switch_on ("soft");
		g_object_set (bed, "shape", "box", "size-x", 0.8f, "size-y", 0.2f, "size-z", 0.8f, "filling", "seat-foam", NULL);
		(void) add (world, "bed", bed, lrg_mesh_renderer_component_new (), 0, 0.1, 0);
		lrg_cloth_component_set_grid (blanket, 13, 13, 0.6f, 0.6f);
		lrg_cloth_component_set_pin_edges (blanket, 0);
		entity = add (world, "blanket", blanket, NULL, -0.3, 0.35, 0.3);
		lrg_entity3d_set_rotation (entity, flat);
		if (on == 0)
		{
			/* this one is not to know of it */
			parts = lrg_substance_parts_component_new ("soft: off");
			g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (parts)));
			g_object_unref (parts);
		}
		run (world, 2.0);
		x = lrg_cloth_get_positions (lrg_cloth_component_get_cloth (blanket), &n);
		for (i = 1; i < n; i += 3)
			lowest = MIN (lowest, x[i]);
		g_test_message ("%s: its lowest corner is at %.3f m", on ? "joined" : "not joined", lowest);
		if (on)
		{
			g_assert_cmpfloat (lowest, >, 0.17f);
			g_assert_cmpfloat (lowest, <, 0.24f);
		}
		else
			g_assert_cmpfloat (lowest, <, 0.1f);
	}
}

typedef struct
{
	gdouble loudest;
	guint   n;
} Heard;

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *pulse,
          Heard          *heard)
{
	guint         n, i;
	const gfloat *samples = lrg_air_pulse_get_samples (pulse, &n);

	(void) bus;
	heard->n++;
	for (i = 0; i < n; i++)
		heard->loudest = MAX (heard->loudest, fabs (samples[i]));
}

/* It lands on foam, and on a board: a soft landing is a soft sound.  A leak hisses. */
static void
test_sound (void)
{
	Heard heard[3];
	guint i;

	switch_on ("soft");
	memset (heard, 0, sizeof heard);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgWorld3D) world = new_world ();

		g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_sound), &heard[i]);
		if (i < 2)
		{
			LrgCushionComponent *cushion = lrg_cushion_component_new ();

			g_object_set (cushion, "shape", "box", "size-x", 0.4f, "size-y", 0.12f, "size-z", 0.4f, "filling", "seat-foam", "sounds", i == 0, NULL);
			(void) add (world, "cushion", cushion, lrg_mesh_renderer_component_new (), 0, 0.5, 0);
			run (world, 1.0);
		}
		else
		{
			LrgInflatableComponent *bed = lrg_inflatable_component_new ();

			g_object_set (bed, "size-x", 0.6f, "size-z", 0.6f, NULL);
			(void) add (world, "bed", bed, lrg_mesh_renderer_component_new (), 0, 0.1, 0);
			run (world, 1.5);
			memset (&heard[i], 0, sizeof heard[i]);
			lrg_inflatable_component_puncture (bed, 1e-4);
			run (world, 0.5);
		}
	}
	g_test_message ("a cushion that falls 44 cm: %.0f dB at 1 m; a hole of 1 cm2: %.0f dB", 20 * log10 (heard[0].loudest / 2e-5), 20 * log10 (heard[2].loudest / 2e-5));
	g_assert_cmpuint (heard[0].n, >, 0);
	g_assert_cmpuint (heard[1].n, ==, 0);
	g_assert_cmpfloat (heard[0].loudest, >, 1e-3);
	g_assert_cmpfloat (heard[0].loudest, <, 3.0);
	g_assert_cmpfloat (heard[2].loudest, >, 5e-4);
	g_assert_cmpfloat (heard[2].loudest, <, 0.3);
}

static void
save_and_load (LrgComponent *from,
               LrgComponent *to)
{
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;

	g_assert_nonnull (lrg_saveable_get_save_id (LRG_SAVEABLE (from)));
	lrg_save_context_begin_section (out, "it");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (from), out, &error));
	lrg_save_context_end_section (out);
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (in, "it"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (to), in, &error));
}

/* A blanket that lay on the floor lies there after a save, in the folds that it had; where
 * soft is off a save has nothing of it, as before. */
static void
test_cloth_saved (void)
{
	guint on;

	for (on = 0; on < 2; on++)
	{
		LrgWorld3D           *worlds[2] = { new_world (), new_world () };
		LrgClothComponent    *cloths[2];
		const gfloat         *p, *q;
		gfloat                off = 0.0f;
		guint                 n, i;

		switch_on (on ? "soft: on" : "");
		for (i = 0; i < 2; i++)
		{
			cloths[i] = lrg_cloth_component_new ();
			lrg_cloth_component_set_grid (cloths[i], 13, 13, 0.6f, 0.6f);
			lrg_cloth_component_set_pin_edges (cloths[i], 0);
			(void) add (worlds[i], "cloth", cloths[i], NULL, 0, 0.9, 0);
		}
		run (worlds[0], 2.5);
		save_and_load (LRG_COMPONENT (cloths[0]), LRG_COMPONENT (cloths[1]));
		lrg_world3d_step (worlds[1], (gfloat) FRAME);
		p = lrg_cloth_get_positions (lrg_cloth_component_get_cloth (cloths[0]), &n);
		q = lrg_cloth_get_positions (lrg_cloth_component_get_cloth (cloths[1]), &n);
		for (i = 0; i < n; i++)
			off = MAX (off, fabsf (p[i] - q[i]));
		g_test_message ("soft %s: over a save the cloth is %.1f mm off", on ? "on" : "off", 1e3 * off);
		if (on)
			g_assert_cmpfloat (off, <, 0.02f);
		else
			g_assert_cmpfloat (off, >, 0.2f);          /* it hangs where the level has it */
		g_object_unref (worlds[0]);
		g_object_unref (worlds[1]);
	}
}

/* Everything soft is set and read from one script. */
static void
test_lua (void)
{
	g_autoptr(LrgScriptingLua) lua = lrg_scripting_lua_new ();
	g_autoptr(GError)          error = NULL;
	g_auto(GValue)             done = G_VALUE_INIT;
	const struct
	{
		const gchar *name;
		gpointer     one;
	} all[] = {
		{ "rod", lrg_rod_component_new () }, { "spring", lrg_spring_component_new () }, { "block", lrg_soft_body_component_new () },
		{ "cushion", lrg_cushion_component_new () }, { "bed", lrg_inflatable_component_new () }, { "rope", lrg_rope_component_new () },
		{ "cloth", lrg_cloth_component_new () }, { "flesh", lrg_flesh_component_new () }, { "living", lrg_living_component_new () },
		{ "coat", lrg_coat_water_component_new ("dog-coat") },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (all); i++)
	{
		g_auto(GValue) value = G_VALUE_INIT;

		g_value_init (&value, G_TYPE_OBJECT);
		g_value_take_object (&value, all[i].one);
		g_assert_true (lrg_scripting_set_global (LRG_SCRIPTING (lua), all[i].name, &value, &error));
		g_assert_no_error (error);
	}
	lrg_scripting_load_file (LRG_SCRIPTING (lua), "fixtures/soft-all.lua", &error);
	g_assert_no_error (error);
	g_assert_true (lrg_scripting_get_global (LRG_SCRIPTING (lua), "soft_done", &done, &error));
	g_assert_cmpfloat (G_VALUE_HOLDS_DOUBLE (&done) ? g_value_get_double (&done) : (gdouble) g_value_get_int64 (&done), ==, G_N_ELEMENTS (all));
}

typedef struct
{
	LrgWorld3D             *world;
	LrgCushionComponent    *pillow;
	LrgInflatableComponent *bed;
} Room;

static void
furnish (Room *room)
{
	room->world = new_world ();
	room->pillow = lrg_cushion_component_new ();
	room->bed = lrg_inflatable_component_new ();
	g_object_set (room->bed, "size-x", 0.5f, "size-z", 0.5f, NULL);
	(void) add (room->world, "pillow", room->pillow, lrg_mesh_renderer_component_new (), 0, 0.1, 0);
	(void) add (room->world, "bed", room->bed, lrg_mesh_renderer_component_new (), 1.5, 0.1, 0);
}

static void
use_up (Room *room)
{
	const gfloat seam[3] = { 0.3f, 0.09f, 0.0f };

	run (room->world, 1.2);
	g_assert_true (lrg_cushion_component_rip (room->pillow, seam, 0.2));
	lrg_cushion_component_shake (room->pillow, 1.0);
	lrg_inflatable_component_puncture (room->bed, 5e-5);
	run (room->world, 0.5);
	lrg_inflatable_component_patch (room->bed);
	run (room->world, 0.2);
}

static void
compare (Room *a,
         Room *b)
{
	static const gchar *const of_pillow[] = { "weight", "hole", "spilled", "worn" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (of_pillow); i++)
		g_assert_cmpfloat_with_epsilon (ask (a->pillow, of_pillow[i]), ask (b->pillow, of_pillow[i]), 2e-4);
	g_assert_cmpfloat_with_epsilon (ask (a->bed, "gas-mass"), ask (b->bed, "gas-mass"), 1e-4);
	g_assert_cmpfloat (ask (a->bed, "gas"), <, 2900.0f);
	g_assert_cmpfloat_with_epsilon (ask (a->bed, "gas"), ask (b->bed, "gas"), 60.0f);
}

static void
test_saved (void)
{
	Room first, second;

	switch_on ("soft");
	furnish (&first);
	furnish (&second);
	use_up (&first);
	save_and_load (LRG_COMPONENT (first.pillow), LRG_COMPONENT (second.pillow));
	save_and_load (LRG_COMPONENT (first.bed), LRG_COMPONENT (second.bed));
	run (first.world, FRAME);
	run (second.world, FRAME);
	compare (&first, &second);
	g_object_unref (first.world);
	g_object_unref (second.world);
}

/* The host rips, the guest sees it; there nothing rips, wears or bursts by itself. */
static void
test_net (void)
{
	Room                  host, guest;
	g_autoptr(LrgSoftNet) here = NULL;
	g_autoptr(LrgSoftNet) there = NULL;
	g_autoptr(GBytes)     news = NULL;
	g_autoptr(GError)     error = NULL;

	switch_on ("soft");
	furnish (&host);
	furnish (&guest);
	here = lrg_soft_net_new (host.world, TRUE);
	there = lrg_soft_net_new (guest.world, FALSE);
	use_up (&host);
	run (guest.world, 1.5);
	g_assert_cmpfloat (ask (guest.pillow, "hole"), ==, 0.0f);
	news = lrg_soft_net_make_state (here);
	g_assert_true (lrg_soft_net_apply (there, news, &error));
	g_assert_no_error (error);
	compare (&host, &guest);
	/* what is torn there bears nothing: nobody pulls it wider */
	run (guest.world, 0.5);
	g_assert_cmpfloat_with_epsilon (ask (guest.pillow, "hole"), 0.2f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (ask (guest.pillow, "spilled"), ask (host.pillow, "spilled"), 2e-4f);
	g_object_unref (host.world);
	g_object_unref (guest.world);
}

/* ==== what flies ==== */

static void
blow_sideways (const gfloat *points,
               gfloat       *velocities,
               guint         n,
               gpointer      data)
{
	guint i;

	(void) points;
	for (i = 0; i < n; i += 3)
		velocities[i] = *(const gfloat *) data;
}

static void
test_fluff (void)
{
	g_autoptr(LrgSoftFluff)     fluff = lrg_soft_fluff_new (1e-4, 0.3);
	g_autoptr(LrgSoftFluff)     other = lrg_soft_fluff_new (1e-4, 0.3);
	g_autoptr(LrgDynamicsWorld) physics = lrg_dynamics_world_new ();
	g_autoptr(LrgStateBuffer)   buffer = lrg_state_buffer_new ();
	const gfloat                at[3] = { 0, 1.5f, 0 }, floor_at[3] = { 0, 0, 0 };
	gfloat                      wind = 1.0f, turn[4];
	const gfloat               *x;
	gdouble                     flying, mean = 0.0;
	guint                       i, n;

	(void) soft_box (physics, 0, 50, 0.5, 50, 0, -0.5, 0);
	g_assert_null (lrg_soft_fluff_get_points (fluff, &n));
	lrg_soft_fluff_add (fluff, 0.0301, at, NULL, 0.05);
	g_assert_cmpfloat_with_epsilon (lrg_soft_fluff_get_mass (fluff, &flying), 0.0301, 1e-7);
	for (i = 0; i < 60; i++)
		lrg_soft_fluff_step (fluff, FRAME, NULL, NULL, physics);
	x = lrg_soft_fluff_get_points (fluff, &n);
	for (i = 0; i < n; i += 3)
		mean += x[i + 1] / (n / 3u);
	g_assert_cmpfloat_with_epsilon (mean, 1.2, 0.05);              /* a second at 0.3 m/s */
	for (i = 0; i < 120; i++)
		lrg_soft_fluff_step (fluff, FRAME, blow_sideways, &wind, physics);
	x = lrg_soft_fluff_get_points (fluff, &n);
	for (i = 0, mean = 0.0; i < n; i += 3)
		mean += x[i] / (n / 3u);
	g_assert_cmpfloat_with_epsilon (mean, 2.0, 0.15);              /* it goes with the wind */
	for (i = 0; i < 400; i++)
		lrg_soft_fluff_step (fluff, FRAME, NULL, NULL, physics);
	(void) lrg_soft_fluff_get_mass (fluff, &flying);
	g_assert_cmpfloat (flying, ==, 0.0);
	x = lrg_soft_fluff_get_points (fluff, &n);
	for (i = 0; i < n; i += 3)
		g_assert_cmpfloat (x[i + 1], >, 0.0f);
	g_assert_true (lrg_soft_fluff_get_turn (fluff, 0, turn));
	g_assert_false (lrg_soft_fluff_get_turn (fluff, 100000, turn));
	/* a stronger one takes it up again */
	wind = 3.0f;
	for (i = 0; i < 20; i++)
		lrg_soft_fluff_step (fluff, FRAME, blow_sideways, &wind, physics);
	(void) lrg_soft_fluff_get_mass (fluff, &flying);
	g_assert_cmpfloat (flying, >, 0.01);
	lrg_soft_fluff_save_state (fluff, buffer);
	lrg_state_buffer_rewind (buffer);
	g_assert_true (lrg_soft_fluff_load_state (other, buffer, NULL));
	g_assert_cmpfloat (lrg_soft_fluff_get_mass (other, NULL), ==, lrg_soft_fluff_get_mass (fluff, NULL));
	g_assert_false (lrg_soft_fluff_load_state (other, buffer, NULL));
	/* more than there is room for: fewer, that stand for more */
	lrg_soft_fluff_add (other, 2.0, at, NULL, 0.5);
	(void) lrg_soft_fluff_get_points (other, &n);
	g_assert_cmpuint (n / 3u, <=, 4000);
	g_assert_cmpfloat_with_epsilon (lrg_soft_fluff_get_mass (other, NULL), 2.0301, 1e-4);
	g_assert_cmpfloat (lrg_soft_fluff_gather (fluff, at, 0.01), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_soft_fluff_gather (fluff, floor_at, 1000.0), 0.0301, 1e-7);
	g_assert_cmpfloat (lrg_soft_fluff_get_mass (fluff, NULL), ==, 0.0);
}

/* A rope hangs from a hook to a body, lies on a crate and across a pillow, and presses that;
 * a save has it where it was.  Without the part there is none. */
static void
test_rope (void)
{
	g_autoptr(LrgWorld3D) world = NULL, other = NULL;
	LrgRopeComponent     *rope = NULL, *there = NULL;
	g_autofree gfloat    *alone = NULL;
	guint                 turn, i, k, n, n_alone = 0, n_rope, n_over = 0, n_pressed = 0;
	gdouble               pressed = 0.0;
	gfloat                bare, lowest, middle[3];
	const gfloat         *p, *q, *x;

	switch_on ("");
	{
		g_autoptr(LrgWorld3D) off = new_world ();

		rope = lrg_rope_component_new ();
		(void) add (off, "rope", rope, lrg_mesh_renderer_component_new (), 0, 1, 0);
		run (off, 0.2);
		g_assert_null (lrg_rope_component_get_rope (rope));
	}
	switch_on ("soft: on");
	/* A pillow alone, and one with a rope of hemp across it, 2 kg.  One of steel is 17 kg: it squashes
	 * the pillow to the floor, and slides off it still. */
	for (turn = 0; turn < 2; turn++)
	{
		LrgCushionComponent *pillow = lrg_cushion_component_new ();

		g_clear_object (&world);
		world = new_world ();
		(void) add (world, "pillow", pillow, lrg_mesh_renderer_component_new (), 0, 0.1, 0);
		if (turn == 1)
		{
			rope = lrg_rope_component_new ();
			g_object_set (rope, "from-x", -0.6f, "to-x", 0.6f, "to-y", 0.4f, "to-z", 0.02f, "length", 1.7f, "radius", 0.02f, "segments", 32, "material", "hemp-rope", NULL);
			g_object_set (rope, "from-y", 0.8f, "to-y", 1.2f, NULL);
			(void) add (world, "rope", rope, lrg_mesh_renderer_component_new (), 0, 0.4, 0.02);
			/* let down on it: the rope goes on when its ends are moved */
			for (i = 0; i <= 60; i++)
			{
				g_object_set (rope, "from-y", 0.8f - 0.8f * (gfloat) i / 60.0f, "to-y", 1.2f - 0.8f * (gfloat) i / 60.0f, NULL);
				lrg_world3d_step (world, (gfloat) FRAME);
			}
		}
		run (world, turn == 0 ? 3.0 + 61.0 * FRAME : 3.0);
		x = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_cushion_component_get_body (pillow)), &n);
		n /= 3u;       /* so many places */
		if (turn == 0)
		{
			alone = g_memdup2 (x, 3u * sizeof (gfloat) * n);
			n_alone = n;
			continue;
		}
		g_assert_cmpuint (n, ==, n_alone);
		p = lrg_rope_get_points (lrg_rope_component_get_rope (rope), &n_rope);
		/* the rope lies across it, and what is near below the rope is pressed in: that it stood lower
		 * in its middle was so once while the rope lay on the floor */
		for (k = 0; k < n_rope; k++)
			if (fabsf (p[3 * k]) < 0.15f)
			{
				n_over++;
				g_assert_cmpfloat (p[3 * k + 1], >, 0.10f);
				g_assert_cmpfloat (fabsf (p[3 * k + 2]), <, 0.15f);
				for (i = 0; i < n; i++)
					if (hypotf (x[3 * i] - p[3 * k], x[3 * i + 2] - p[3 * k + 2]) < 0.04f && alone[3 * i + 1] > 0.12f)
					{
						pressed += alone[3 * i + 1] - x[3 * i + 1];
						n_pressed++;
					}
			}
		g_assert_cmpuint (n_over, >=, 4);
		g_assert_cmpuint (n_pressed, >=, 4);
		g_test_message ("%u points of a rope lie over the pillow, and press it in by %.0f mm", n_over, 1000.0 * pressed / n_pressed);
		g_assert_cmpfloat (pressed / n_pressed, >, 0.005);
		/* and stays there: it went on at half a metre a second */
		memcpy (middle, p + 3 * 16, sizeof middle);
		run (world, 0.5);
		p = lrg_rope_get_points (lrg_rope_component_get_rope (rope), NULL);
		g_test_message ("in half a second its middle comes %.0f mm off", 1000.0 * hypot (hypot (p[48] - middle[0], p[49] - middle[1]), p[50] - middle[2]));
		g_assert_cmpfloat (hypot (hypot (p[48] - middle[0], p[49] - middle[1]), p[50] - middle[2]), <, 0.03);
	}
	g_assert_nonnull (lrg_rope_component_get_rope (rope));
	g_assert_cmpfloat (ask (rope, "tension"), <, 0.9f);
	p = lrg_rope_get_points (lrg_rope_component_get_rope (rope), &n);
	g_assert_cmpuint (n, ==, 33);
	/* on the floor beside it, and not in it */
	for (i = 0, lowest = 1.0f; i < n; i++)
		lowest = MIN (lowest, p[3 * i + 1]);
	g_assert_cmpfloat (lowest, >, 0.012f);
	g_assert_cmpfloat (p[3 * 16 + 1], >, 0.05f);
	g_assert_nonnull (lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (rope)), LRG_TYPE_MESH_RENDERER_COMPONENT))));
	/* into another level, where it is not made yet */
	other = new_world ();
	there = lrg_rope_component_new ();
	g_object_set (there, "from-x", -0.6f, "to-x", 0.6f, "to-y", 0.4f, "to-z", 0.02f, "length", 1.7f, "radius", 0.02f, "segments", 32, "material", "hemp-rope", NULL);
	(void) add (other, "rope", there, lrg_mesh_renderer_component_new (), 0, 0.4, 0.02);
	save_and_load (LRG_COMPONENT (rope), LRG_COMPONENT (there));
	lrg_world3d_step (other, (gfloat) FRAME);
	p = lrg_rope_get_points (lrg_rope_component_get_rope (rope), &n);
	q = lrg_rope_get_points (lrg_rope_component_get_rope (there), &n);
	for (i = 0, bare = 0.0f; i < 3 * n; i++)
		bare += fabsf (p[i] - q[i]) / (gfloat) (3 * n);
	lrg_rope_component_reset (there);
	lrg_world3d_step (other, (gfloat) FRAME);
	q = lrg_rope_get_points (lrg_rope_component_get_rope (there), &n);
	for (i = 0, lowest = 0.0f; i < 3 * n; i++)
		lowest += fabsf (p[i] - q[i]) / (gfloat) (3 * n);
	/* it has taken a step since, without the pillow that held it */
	g_test_message ("over a save the points of the rope are %.1f mm off, of a new one %.1f mm", 1000.0f * bare, 1000.0f * lowest);
	g_assert_cmpfloat (bare, <, 0.25f * lowest);
	lrg_rope_component_reset (there);
	g_assert_null (lrg_rope_component_get_rope (there));
	switch_on ("");
}

/* what a game may do as it hears that a cushion rips */
static void
on_ripped_clear (LrgCushionComponent *cushion,
                 gdouble              length,
                 LrgWorld3D          *world)
{
	(void) cushion;
	(void) length;
	lrg_world3d_clear (world);
}

/* The world takes its flock and its slits with everything else, and the cushion goes after them;
 * then a level that is cleared in the very signal. */
static void
test_cleared (void)
{
	const gfloat seam[3] = { 0.3f, 0.6f, 0.0f };
	guint        way;

	switch_on ("soft");
	for (way = 0; way < 3; way++)
	{
		g_autoptr(LrgWorld3D) world = new_world ();
		LrgCushionComponent  *pillow = lrg_cushion_component_new ();
		guint                 i;

		g_object_ref (pillow);
		(void) add (world, "pillow", pillow, lrg_mesh_renderer_component_new (), 0, 0.6, 0);
		run (world, 0.1);
		if (way == 2)
			g_signal_connect (pillow, "ripped", G_CALLBACK (on_ripped_clear), world);
		g_assert_true (lrg_cushion_component_rip (pillow, seam, 0.25));
		for (i = 0; i < 20; i++)
		{
			lrg_cushion_component_shake (pillow, 1.0);
			run (world, FRAME);
		}
		if (way == 1)
		{
			LrgEntity3D *flock = lrg_world3d_find_by_name (world, "fluff");
			LrgEntity3D *slits = lrg_world3d_find_by_name (world, "slits");

			/* somebody else takes away only what shows it */
			g_assert_nonnull (slits);
			lrg_world3d_remove_entity (world, slits);
			if (flock != NULL)
				lrg_world3d_remove_entity (world, flock);
			run (world, 0.1);
		}
		lrg_world3d_clear (world);
		run (world, 0.1);
		g_object_unref (pillow);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/soft-things/off", test_off);
	g_test_add_func ("/soft-things/fluff", test_fluff);
	g_test_add_func ("/soft-things/pillow", test_pillow);
	g_test_add_func ("/soft-things/layers", test_layers);
	g_test_add_func ("/soft-things/bed", test_bed);
	g_test_add_func ("/soft-things/wet", test_wet);
	g_test_add_func ("/soft-things/wakes", test_wakes);
	g_test_add_func ("/soft-things/sag", test_sag);
	g_test_add_func ("/soft-things/fall", test_fall);
	g_test_add_func ("/soft-things/blanket", test_blanket);
	g_test_add_func ("/soft-things/sound", test_sound);
	g_test_add_func ("/soft-things/saved", test_saved);
	g_test_add_func ("/soft-things/rope", test_rope);
	g_test_add_func ("/soft-things/cloth-saved", test_cloth_saved);
	g_test_add_func ("/soft-things/cleared", test_cleared);
	g_test_add_func ("/soft-things/lua", test_lua);
	g_test_add_func ("/soft-things/net", test_net);
	return g_test_run ();
}
