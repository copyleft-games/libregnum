/* test-substance-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Joints and straps between bodies of a level: fastening3d, strap3d.
 */

#include "lrg-physics-check.h"
#include "substance-numbers.h"

#define STEP (1.0f / 60.0f)

/* The entity keeps it. */
static void
give (LrgEntity3D *entity,
      gpointer     component)
{
	g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (component)));
	g_object_unref (component);
}

static LrgEntity3D *
add_box (LrgWorld3D  *world,
         const gchar *name,
         gfloat       mass,             /* 0: it does not move */
         gfloat       hx,
         gfloat       hy,
         gfloat       hz,
         gfloat       x,
         gfloat       y,
         gfloat       z)
{
	LrgEntity3D *entity = lrg_entity3d_new_with_name (name);
	const gfloat at[3] = { x, y, z };

	lrg_entity3d_set_position (entity, at);
	give (entity, lrg_collider_component3d_new_box (hx, hy, hz));
	if (mass > 0.0f)
	{
		LrgRigidBodyComponent *body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);

		g_object_set (body, "mass", mass, NULL);
		give (entity, body);
	}
	lrg_world3d_ensure_physics (world);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);        /* the world has it */
	return entity;
}

/* ==== the crate ==== */

typedef struct
{
	LrgWorld3D        *world;
	LrgEntity3D       *crate;
	LrgStrapComponent *straps[4];
	guint              snapped;
	guint              order[4];
	gdouble            times[4];
	guint              sounds;
	gdouble            loudest;
} Hold;

static void
on_snapped (LrgStrapComponent *strap,
            Hold              *hold)
{
	guint i;

	for (i = 0; i < 4; i++)
		if (hold->straps[i] == strap && hold->snapped < 4)
		{
			hold->order[hold->snapped] = i;
			hold->times[hold->snapped++] = lrg_world3d_get_fixed_time (hold->world);
		}
}

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *sound,
          Hold           *hold)
{
	const gfloat *s;
	guint         n;
	guint         i;

	gdouble       before = hold->loudest;

	hold->sounds++;
	s = lrg_air_pulse_get_samples (sound, &n);
	for (i = 0; i < n; i++)
	{
		g_assert_true (isfinite (s[i]));
		hold->loudest = MAX (hold->loudest, fabs (s[i]));
	}
	if (hold->loudest > before)
		g_test_message ("%.2f s: %.1f Pa", lrg_air_pulse_get_time (sound), hold->loudest);
}

static void
set_burn (Hold    *hold,
          gdouble  g)
{
	const gfloat gravity[3] = { (gfloat) (-9.80665 * g), 0.0f, 0.0f };

	g_assert_true (lrg_dynamics_world_set_gravity (lrg_world3d_ensure_physics (hold->world), gravity, NULL));
	if (hold->crate == NULL)
		return;
	lrg_dynamics_world_wake_body (lrg_world3d_get_physics (hold->world),
	                              lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (hold->crate, LRG_TYPE_RIGID_BODY_COMPONENT))), NULL);
}

/* A crate of two tonnes that floats behind a bulkhead, on four straps of 28 mm
 * (24.6 kN) that go to its corners, each a little outwards. */
static void
open_hold (Hold    *hold,
           gdouble  frayed)
{
	guint i;

	memset (hold, 0, sizeof *hold);
	hold->world = lrg_world3d_new ();
	set_burn (hold, 0.0);
	hold->crate = add_box (hold->world, "crate", 2000.0f, 0.7f, 0.6f, 0.6f, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < 4; i++)
	{
		const gfloat y = i < 2 ? 1.0f : -1.0f;
		const gfloat z = i % 2 == 0 ? 1.0f : -1.0f;

		hold->straps[i] = lrg_strap_component_new ();
		g_object_set (hold->straps[i], "from-x", 0.7f, "from-y", 0.55f * y, "from-z", 0.55f * z, "to-x", 2.4f, "to-y", 1.2f * y, "to-z", 1.2f * z,
		              "width", 0.028f, "thickness", 0.002f, "preload", 1500.0f, "frayed", i == 1 ? (gfloat) frayed : 0.0f, NULL);
		g_signal_connect (hold->straps[i], "snapped", G_CALLBACK (on_snapped), hold);
		give (hold->crate, hold->straps[i]);
	}
	g_signal_connect (lrg_air_sound_bus_get (hold->world), "sound", G_CALLBACK (on_sound), hold);
}

/* The burn comes up within half a second and stays. */
static void
burn (Hold    *hold,
      gdouble  g,
      gdouble  seconds,
      gdouble  step)
{
	gdouble t;

	for (t = 0.0; t < seconds; t += step)
	{
		set_burn (hold, g * MIN (2.0 * t, 1.0));
		lrg_world3d_step (hold->world, (gfloat) step);
	}
}

static void
test_crate_holds (void)
{
	Hold    hold;
	gdouble cosine;
	gdouble tension = 0.0;
	gdouble one;
	guint   i;

	open_hold (&hold, 0.0);
	burn (&hold, 3.0, 5.0, STEP);
	g_assert_cmpuint (hold.snapped, ==, 0);
	for (i = 0; i < 4; i++)
		tension += lrg_strap_get_tension (lrg_strap_component_get_strap (hold.straps[i])) / 4.0;
	/* where it has gone to counts for their angle */
	{
		gfloat at[3];
		const gdouble across = hypot (0.65, 0.65);

		lrg_entity3d_get_world_position (hold.crate, at);
		cosine = (1.7 - at[0]) / hypot (1.7 - at[0], across);
	}
	one = 2000.0 * 3.0 * 9.80665 / (4.0 * cosine);
	physics_check ("straps", "a crate of 2 t in a burn of 3 g, on four", "m a / 4 cos", "kN", one / 1e3, tension / 1e3, 0.03 * one / 1e3);
	g_object_get (hold.straps[0], "tension", &(gfloat){ 0.0f }, NULL);
	g_assert_cmpfloat (lrg_strap_get_whole (lrg_strap_component_get_strap (hold.straps[0])), ==, 1.0);
	g_object_unref (hold.world);
}

/* One is frayed: it goes, and then the crate hangs on two, for the third pulls
 * from the wrong side. */
static void
test_crate_goes (void)
{
	Hold   hold;
	gfloat at[3];
	guint  i;

	open_hold (&hold, 0.42);
	burn (&hold, 3.0, 7.0, STEP);
	for (i = 0; i < hold.snapped; i++)
		g_test_message ("strap %u after %.2f s", hold.order[i], hold.times[i]);
	for (i = 0; i < 4; i++)
	{
		LrgStrap *strap = lrg_strap_component_get_strap (hold.straps[i]);

		g_test_message ("strap %u: %.1f kN of %.1f", i, lrg_strap_get_tension (strap) / 1e3, lrg_strap_get_strength (strap) / 1e3);
	}
	g_test_message ("%u sounds, up to %.0f Pa", hold.sounds, hold.loudest);
	g_assert_cmpuint (hold.snapped, ==, 4);
	g_assert_cmpuint (hold.order[0], ==, 1);
	/* the one across from it is the last but one at the earliest */
	g_assert_cmpuint (hold.order[1], !=, 2);
	g_assert_cmpfloat (hold.times[0], >, 0.4);
	g_assert_cmpfloat (hold.times[3] - hold.times[0], <, 3.0);
	lrg_entity3d_get_world_position (hold.crate, at);
	g_assert_cmpfloat (at[0], <, -5.0);
	g_assert_cmpuint (hold.sounds, >, 10);
	g_assert_cmpfloat (hold.loudest, >, 5.0);
	g_assert_cmpfloat (hold.loudest, <, 2000.0);
	/* a new one in its place */
	{
		g_autoptr(LrgStuff) steel = test_stuff ("steel", NULL);

		lrg_strap_component_set_stuff (hold.straps[0], steel);
	}
	lrg_strap_component_repair (hold.straps[1]);
	g_object_set (hold.straps[1], "frayed", 0.0f, NULL);
	lrg_world3d_step (hold.world, STEP);
	g_assert_cmpfloat (lrg_strap_get_whole (lrg_strap_component_get_strap (hold.straps[1])), ==, 1.0);
	g_object_unref (hold.world);
}

/* What a torn strap hung on is taken away: the half that is fastened stays, and falls
 * and hangs. */
static void
test_half (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	const gfloat          down[3] = { 0.0f, -9.81f, 0.0f };
	LrgEntity3D          *ring = add_box (world, "ring", 0.0f, 0.05f, 0.05f, 0.05f, 0.0f, 3.0f, 0.0f);
	LrgEntity3D          *crate = add_box (world, "crate", 50.0f, 0.2f, 0.2f, 0.2f, 1.7f, 3.0f, 0.0f);
	LrgStrapComponent    *strap = lrg_strap_component_new ();
	LrgStrap             *line;
	gdouble               before[3];
	gdouble               after[3];
	gdouble               end[3];
	guint                 n;
	guint                 i;

	(void) lrg_dynamics_world_set_gravity (lrg_world3d_ensure_physics (world), down, NULL);
	g_object_set (strap, "target-guid", lrg_entity3d_ensure_guid (crate), "from-x", 0.05f, "to-x", -0.2f, "sounds", FALSE, "segments", 16u, NULL);
	(void) lrg_entity3d_add_component (ring, LRG_COMPONENT (strap));
	g_object_unref (strap);
	lrg_world3d_step (world, STEP);
	lrg_world3d_step (world, STEP);
	line = lrg_strap_component_get_strap (strap);
	g_assert_nonnull (line);
	lrg_strap_cut (line, 0.5, 1.0);
	lrg_world3d_step (world, STEP);
	g_assert_true (lrg_strap_get_snapped (line, NULL));
	lrg_world3d_remove_entity (world, crate);
	n = lrg_strap_get_n_points (line);
	/* its last point is at the ring; the torn end of that half is just past the middle */
	lrg_strap_get_point (line, n / 2u + 2u, before, NULL);
	for (i = 0; i < 180; i++)
		lrg_world3d_step (world, STEP);
	lrg_strap_get_point (line, n / 2u + 2u, after, NULL);
	lrg_strap_get_point (line, n - 1u, end, NULL);
	g_test_message ("its torn end was at %.2f m and hangs at %.2f m", before[1], after[1]);
	g_assert_cmpfloat (after[1], <, before[1] - 0.3);
	g_assert_cmpfloat_with_epsilon (end[1], 3.0, 1e-3);
	g_assert_cmpfloat_with_epsilon (end[0], 0.05, 1e-3);
}

/* A picture of any length gives the same story. */
static void
test_crate_steps (void)
{
	static const gdouble steps[] = { 0.001, 0.03, 0.1 };
	guint                s;

	for (s = 0; s < G_N_ELEMENTS (steps); s++)
	{
		Hold hold;
		guint i;

		open_hold (&hold, 0.42);
		for (i = 0; i < 4; i++)
			g_object_set (hold.straps[i], "sounds", FALSE, NULL);
		burn (&hold, 3.0, s == 0 ? 8.0 : 12.0, steps[s]);
		g_test_message ("pictures of %.3f s: %u snapped, the first after %.2f s", steps[s], hold.snapped, hold.times[0]);
		g_assert_cmpuint (hold.snapped, >=, 3);
		g_assert_cmpuint (hold.order[0], ==, 1);
		g_object_unref (hold.world);
	}
}

/* ==== boards ==== */

static void
count (gpointer  component,
       guint     n,
       guint    *sum)
{
	*sum += n;
}

static void
once (gpointer  component,
      guint    *sum)
{
	*sum += 1u;
}

static void
mend (LrgFasteningComponent *component,
      guint                  n,
      guint                 *left)
{
	/* a nail in its pocket for as long as it has some */
	if (*left > 0)
	{
		(*left)--;
		lrg_fastening_component_repair (component);
	}
}

/* Whoever hears that something gives may repair it on the spot. */
static void
test_mended (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	LrgEntity3D           *load = add_box (world, "load", 2000.0f, 0.3f, 0.3f, 0.3f, 0.0f, 0.0f, 0.0f);
	LrgFasteningComponent *nails = lrg_fastening_component_new ("nail");
	guint                  left = 5;
	guint                  broken = 0;
	guint                  i;

	g_object_set (nails, "axis-y", 1.0f, NULL);
	g_signal_connect (nails, "gave", G_CALLBACK (mend), &left);
	g_signal_connect (nails, "broken", G_CALLBACK (once), &broken);
	give (load, nails);
	for (i = 0; i < 120; i++)
		lrg_world3d_step (world, STEP);
	g_assert_cmpuint (left, ==, 0);
	g_assert_cmpuint (broken, ==, 1);
}

/* A shelf nailed under a beam, with ever more on it. */
static void
test_shelf (void)
{
	g_autoptr(LrgWorld3D)   world = lrg_world3d_new ();
	LrgEntity3D            *shelf = add_box (world, "shelf", 20.0f, 0.3f, 0.02f, 0.2f, 0.0f, 0.98f, 0.0f);
	LrgEntity3D            *beam = add_box (world, "beam", 0.0f, 0.5f, 0.1f, 0.1f, 0.0f, 1.11f, 0.0f);
	LrgFasteningComponent  *nails = lrg_fastening_component_new ("nail");
	LrgFastened            *joint;
	gdouble                 strength;
	gfloat                  at[3];
	gfloat                  mass = 20.0f;
	gfloat                  load;
	guint                   gave = 0;
	guint                   broken = 0;
	guint                   left;
	guint                   body;
	guint                   i;

	/* driven up through the shelf into the beam */
	g_object_set (nails, "axis-y", 1.0f, "anchor-y", 0.02f, "near-thickness", 0.04f, "far-thickness", 0.2f, "length", 0.09f, "width", 0.4f, "height", 0.15f,
	              "columns", 2u, "rows", 2u, "target-guid", lrg_entity3d_ensure_guid (beam), NULL);
	g_signal_connect (nails, "gave", G_CALLBACK (count), &gave);
	g_signal_connect (nails, "broken", G_CALLBACK (once), &broken);
	give (shelf, nails);
	for (i = 0; i < 60; i++)
		lrg_world3d_step (world, STEP);
	joint = lrg_fastening_component_get_fastened (nails);
	g_assert_nonnull (joint);
	strength = lrg_fastened_get_strength (joint, TRUE);
	g_object_get (nails, "load", &load, "left", &left, NULL);
	g_assert_cmpuint (left, ==, 4);
	physics_check ("joints", "a shelf of 20 kg on four nails uses", "m g / strength", "", 20.0 * 9.81 / strength, load, 0.02 * 20.0 * 9.81 / strength);
	/* ten kilos more each second */
	body = lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (shelf, LRG_TYPE_RIGID_BODY_COMPONENT)));
	for (i = 0; i < 3600 && broken == 0; i++)
	{
		if (i % 60 == 0)
		{
			mass += 10.0f;
			lrg_dynamics_world_set_mass (lrg_world3d_get_physics (world), body, mass, NULL);
			lrg_dynamics_world_wake_body (lrg_world3d_get_physics (world), body, NULL);
		}
		lrg_world3d_step (world, STEP);
	}
	g_test_message ("%.0f kg, strength %.0f N, %s", mass, strength, lrg_fastened_get_way (joint));
	g_assert_cmpuint (broken, ==, 1);
	g_assert_cmpuint (gave, ==, 4);
	g_assert_cmpfloat (mass * 9.81, >, 0.9 * strength);
	g_assert_cmpfloat (mass * 9.81, <, 1.35 * strength);
	for (i = 0; i < 60; i++)
		lrg_world3d_step (world, STEP);
	lrg_entity3d_get_world_position (shelf, at);
	g_assert_cmpfloat (at[1], <, -1.0);
	/* caught, and nailed again where it is now */
	{
		const gfloat still[3] = { 0.0f, 0.0f, 0.0f };

		lrg_dynamics_world_set_linear_velocity (lrg_world3d_get_physics (world), body, still, NULL);
		lrg_dynamics_world_set_mass (lrg_world3d_get_physics (world), body, 20.0f, NULL);
	}
	lrg_fastening_component_repair (nails);
	lrg_world3d_step (world, STEP);
	g_assert_cmpuint (lrg_fastened_get_left (lrg_fastening_component_get_fastened (nails)), ==, 4);
	g_assert_true (LRG_IS_ENTITY3D (beam));
}

/* What was saved goes on from there. */
static void
test_saved (void)
{
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	Hold                      first;
	Hold                      second;
	guint                     i;

	open_hold (&first, 0.3);
	open_hold (&second, 0.0);
	burn (&first, 3.0, 2.0, STEP);
	for (i = 0; i < 2; i++)
	{
		lrg_save_context_begin_section (out, i == 0 ? "a" : "b");
		g_assert_true (lrg_saveable_save (LRG_SAVEABLE (first.straps[i]), out, &error));
		g_assert_no_error (error);
		lrg_save_context_end_section (out);
	}
	g_assert_cmpstr (lrg_saveable_get_save_id (LRG_SAVEABLE (first.straps[0])), !=, NULL);
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	/* before the level has made its straps, as games do */
	for (i = 0; i < 2; i++)
	{
		g_assert_true (lrg_save_context_enter_section (in, i == 0 ? "a" : "b"));
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (second.straps[i]), in, &error));
		lrg_save_context_leave_section (in);
	}
	lrg_world3d_step (second.world, STEP);
	g_assert_cmpfloat (lrg_strap_get_whole (lrg_strap_component_get_strap (second.straps[1])), ==, lrg_strap_get_whole (lrg_strap_component_get_strap (first.straps[1])));
	g_assert_cmpfloat (lrg_strap_get_whole (lrg_strap_component_get_strap (second.straps[1])), <, 0.75);
	g_object_unref (first.world);
	g_object_unref (second.world);
}

static gboolean
read_rust (GObject  *entity,
           gdouble  *out_temperature,
           gdouble  *out_wetness,
           gdouble  *out_loss,
           gdouble  *out_rot,
           gpointer  user_data)
{
	(void) out_rot;
	*out_loss = *(gdouble *) user_data;
	*out_temperature = 280.0;
	return TRUE;
}

/* Nails that rust hold less, until they do not. */
static void
test_rust (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	LrgEntity3D           *plate = add_box (world, "plate", 100.0f, 0.3f, 0.02f, 0.2f, 0.0f, 0.0f, 0.0f);
	LrgFasteningComponent *bolts = lrg_fastening_component_new ("bolt");
	g_autoptr(LrgStuff)    steel = test_stuff ("steel", NULL);
	gdouble                loss = 0.0;
	gdouble                before;
	guint                  i;

	lrg_stuff_set_condition_reader (read_rust, &loss, NULL);
	lrg_fastening_component_set_stuffs (bolts, steel, steel);
	/* hung from the level itself */
	g_object_set (bolts, "axis-y", 1.0f, "diameter", 0.008f, "near-thickness", 0.01f, "far-thickness", 0.01f, NULL);
	give (plate, bolts);
	for (i = 0; i < 90; i++)
		lrg_world3d_step (world, STEP);
	before = lrg_fastened_get_strength (lrg_fastening_component_get_fastened (bolts), TRUE);
	loss = 0.002;
	for (i = 0; i < 90; i++)
		lrg_world3d_step (world, STEP);
	g_assert_cmpfloat_with_epsilon (lrg_fastened_get_strength (lrg_fastening_component_get_fastened (bolts), TRUE), 0.25 * before, 0.01 * before);
	g_assert_cmpuint (lrg_fastened_get_left (lrg_fastening_component_get_fastened (bolts)), ==, 4);
	loss = 0.005;
	for (i = 0; i < 90; i++)
		lrg_world3d_step (world, STEP);
	g_assert_cmpuint (lrg_fastened_get_left (lrg_fastening_component_get_fastened (bolts)), ==, 0);
	lrg_stuff_set_condition_reader (NULL, NULL, NULL);
}

static void
on_became (LrgChangeComponent *component,
           const gchar        *name,
           GString            *story)
{
	g_string_append_printf (story, "%s ", name);
}

/* A roll in an oven, saved half done. */
static void
test_oven (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	LrgEntity3D              *roll = add_box (world, "roll", 0.0f, 0.04f, 0.03f, 0.04f, 0.0f, 0.0f, 0.0f);
	LrgChangeComponent       *change = lrg_change_component_new (NULL);
	LrgMeshRendererComponent *mesh = lrg_mesh_renderer_component_new ();
	LrgChangeComponent       *again = lrg_change_component_new (NULL);
	g_autoptr(GString)        story = g_string_new (NULL);
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autofree gchar         *text = NULL;
	g_autofree gchar         *now = NULL;
	gfloat                    color[2][4];
	gfloat                    surface;
	guint                     i;

	g_assert_null (lrg_change_component_get_changing (change));
	g_object_set (change, "rule-path", "../data/changes/bread.change.yaml", "shape", (guint) LRG_CHANGING_BALL, "size", 0.06f, "cells", 10u, "temperature", 493.0f, "film", 20.0f,
	              "time-scale", 60.0f, NULL);
	g_signal_connect (change, "became", G_CALLBACK (on_became), story);
	give (roll, change);
	give (roll, mesh);
	lrg_world3d_step (world, STEP);
	lrg_mesh_renderer_component_get_color (mesh, color[0]);
	for (i = 0; i < 10 * 60; i++)
		lrg_world3d_step (world, STEP);
	lrg_save_context_begin_section (out, "roll");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (change), out, NULL));
	lrg_save_context_end_section (out);
	for (i = 0; i < 12 * 60; i++)
		lrg_world3d_step (world, STEP);
	g_assert_cmpstr (story->str, ==, "bread ");
	g_object_get (change, "is-now", &now, "surface-temperature", &surface, NULL);
	g_assert_cmpstr (now, ==, "bread");
	g_assert_cmpfloat (surface, >, 400.0f);
	lrg_mesh_renderer_component_get_color (mesh, color[1]);
	g_test_message ("from %.2f %.2f %.2f to %.2f %.2f %.2f", color[0][0], color[0][1], color[0][2], color[1][0], color[1][1], color[1][2]);
	g_assert_cmpfloat (color[1][0], <, 0.9f * color[0][0]);
	text = lrg_save_context_to_string (out, NULL);
	in = lrg_save_context_new_for_load (text, NULL);
	g_assert_true (lrg_save_context_enter_section (in, "roll"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (again), in, NULL));
	g_object_set (again, "rule-path", "../data/changes/bread.change.yaml", "shape", (guint) LRG_CHANGING_BALL, "size", 0.06f, "cells", 10u, NULL);
	g_assert_cmpfloat (lrg_changing_get_temperature (lrg_change_component_get_changing (again), 1.0), >, 320.0);
	lrg_change_component_restart (again);
	g_assert_cmpfloat (lrg_changing_get_temperature (lrg_change_component_get_changing (again), 1.0), <, 294.0);
	g_object_unref (again);
}

static void
begin_anew (LrgChangeComponent *change,
            const gchar        *name,
            guint              *times)
{
	(*times)++;
	lrg_change_component_restart (change);
}

static LrgChangeComponent *
add_dough (LrgWorld3D *world)
{
	LrgEntity3D        *roll = add_box (world, "roll", 0.0f, 0.04f, 0.03f, 0.04f, 0.0f, 0.0f, 0.0f);
	LrgChangeComponent *change = lrg_change_component_new (NULL);

	g_object_set (change, "rule-path", "../data/changes/bread.change.yaml", "shape", (guint) LRG_CHANGING_BALL, "size", 0.06f, "cells", 10u, "temperature", 493.0f, "film", 20.0f,
	              "time-scale", 60.0f, "grows", TRUE, NULL);
	give (roll, change);
	give (roll, lrg_mesh_renderer_component_new ());
	return change;
}

static gfloat
height_of (LrgChangeComponent *change)
{
	gfloat scale[3];

	lrg_entity3d_get_scale (lrg_component_get_entity (LRG_COMPONENT (change)), scale);
	return scale[1];
}

/* A game loaded over one that went on: dough that had not been in the oven is dough
 * again, and what had risen does not rise from there once more. */
static void
test_oven_again (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgWorld3D)     second = lrg_world3d_new ();
	LrgChangeComponent       *change = add_dough (world);
	LrgChangeComponent       *copy = add_dough (second);
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autofree gchar         *text = NULL;
	const gfloat              flat = height_of (change);
	gfloat                    risen;
	gfloat                    scale[3];
	guint                     times = 0;
	guint                     i;

	lrg_save_context_begin_section (out, "before");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (change), out, NULL));
	lrg_save_context_end_section (out);
	for (i = 0; i < 10 * 60; i++)
		lrg_world3d_step (world, STEP);
	risen = height_of (change);
	g_assert_cmpfloat (risen, >, 1.05f * flat);
	lrg_save_context_begin_section (out, "risen");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (change), out, NULL));
	lrg_save_context_end_section (out);
	text = lrg_save_context_to_string (out, NULL);
	in = lrg_save_context_new_for_load (text, NULL);

	/* another game, whose roll was saved as high as it was */
	lrg_entity3d_get_scale (lrg_component_get_entity (LRG_COMPONENT (copy)), scale);
	scale[1] = risen;
	lrg_entity3d_set_scale (lrg_component_get_entity (LRG_COMPONENT (copy)), scale);
	g_assert_true (lrg_save_context_enter_section (in, "risen"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (copy), in, NULL));
	lrg_save_context_leave_section (in);
	for (i = 0; i < 60; i++)
	{
		lrg_world3d_step (world, STEP);
		lrg_world3d_step (second, STEP);
	}
	g_assert_cmpfloat_with_epsilon (height_of (copy), height_of (change), 0.01f * flat);

	g_assert_true (lrg_save_context_enter_section (in, "before"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (change), in, NULL));
	lrg_save_context_leave_section (in);
	g_assert_cmpfloat (lrg_changing_get_temperature (lrg_change_component_get_changing (change), 1.0), <, 294.0);
	g_assert_cmpfloat_with_epsilon (height_of (change), flat, 1e-6f);

	/* somebody takes the bread out and puts new dough in when told of it */
	g_signal_connect (change, "became", G_CALLBACK (begin_anew), &times);
	for (i = 0; i < 60 * 60 && times == 0; i++)
		lrg_world3d_step (world, STEP);
	g_assert_cmpuint (times, ==, 1);
	g_assert_cmpfloat (lrg_changing_get_temperature (lrg_change_component_get_changing (change), 1.0), <, 294.0);
}

/* Everything about them can be written into a level and comes out again. */
/* A loaf in a closed kitchen: its steam is in the air of the kitchen. */
static void
test_air (void)
{
	gdouble damp[2];
	gdouble warm[2];
	guint   on;

	for (on = 0; on < 2; on++)
	{
		g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
		LrgAirFlowComponent   *air = lrg_air_flow_component_new ();
		LrgEntity3D           *kitchen = lrg_entity3d_new_with_name ("kitchen");
		LrgEntity3D           *loaf;
		LrgChangeComponent    *change = lrg_change_component_new (NULL);
		LrgAirSample           sample;
		const gfloat           at[3] = { 0.0f, 1.0f, 0.0f };
		gdouble                vapour;
		guint                  i;

		lrg_world3d_ensure_physics (world);
		/* six walls round 4 x 3 x 4 m */
		add_box (world, "floor", 0.0f, 2.5f, 0.25f, 2.5f, 0.0f, -0.25f, 0.0f);
		add_box (world, "ceiling", 0.0f, 2.5f, 0.25f, 2.5f, 0.0f, 3.25f, 0.0f);
		add_box (world, "west", 0.0f, 0.25f, 2.0f, 2.5f, -2.25f, 1.5f, 0.0f);
		add_box (world, "east", 0.0f, 0.25f, 2.0f, 2.5f, 2.25f, 1.5f, 0.0f);
		add_box (world, "north", 0.0f, 2.5f, 2.0f, 0.25f, 0.0f, 1.5f, -2.25f);
		add_box (world, "south", 0.0f, 2.5f, 2.0f, 0.25f, 0.0f, 1.5f, 2.25f);
		g_object_set (air, "size-x", 6.0f, "size-y", 5.0f, "size-z", 6.0f, "cell", 0.25f, NULL);
		give (kitchen, air);
		lrg_world3d_add_entity (world, kitchen);
		g_object_unref (kitchen);
		loaf = lrg_entity3d_new_with_name ("loaf");
		lrg_entity3d_set_position (loaf, at);
		g_object_set (change, "rule-path", "../data/changes/bread.change.yaml", "shape", (guint) LRG_CHANGING_LAYER, "size", 0.03f, "cells", 8u, "temperature", 500.0f, "film", 25.0f,
		              "time-scale", 30.0f, "dry-mass", 2.0f, "to-air", on == 1, "grows", TRUE, "below-temperature", 480.0f, NULL);
		give (loaf, change);
		lrg_world3d_add_entity (world, loaf);
		g_object_unref (loaf);
		for (i = 0; i < 60 * 60; i++)
			lrg_world3d_step (world, STEP);
		g_assert_true (lrg_air_flow_sample (lrg_air_flow_component_get_flow (air), at, &sample));
		g_assert_false (sample.outside);
		damp[on] = sample.content[LRG_AIR_WATER_VAPOUR];
		warm[on] = sample.temperature;
		lrg_changing_get_given (lrg_change_component_get_changing (change), &vapour, NULL, NULL, NULL);
		g_test_message ("%s: %.2f kg of steam from the loaf, %.1f g/m3 and %.1f K in the kitchen", on ? "to the air" : "to nobody", 2.0 * vapour, 1e3 * damp[on], warm[on]);
		if (on == 1)
			physics_check ("change", "steam of a loaf in a closed kitchen of 48 m3", "what it lost", "kg", 2.0 * vapour, 48.0 * (damp[1] - damp[0]), 0.1 * 2.0 * vapour);
		{
			gfloat scale[3];

			lrg_entity3d_get_scale (loaf, scale);
			g_assert_cmpfloat (scale[1], >, 1.2);
			g_assert_cmpfloat (scale[0], ==, 1.0);
		}
	}
	/* its oven is not the kitchen: only the steam brings its warmth */
	g_assert_cmpfloat (warm[1], >, warm[0]);
	g_assert_cmpfloat (warm[1], <, warm[0] + 10.0);
}

static void
test_types (void)
{
	static const gchar *const names[] = { "fastening3d", "strap3d", "change3d" };
	guint                     n;

	for (n = 0; n < G_N_ELEMENTS (names); n++)
	{
		g_autoptr(LrgRegistry) registry = lrg_registry_new ();
		GType                type;
		g_autoptr(GObject)   part = NULL;
		g_autofree GParamSpec **specs = NULL;
		guint                n_specs;
		guint                i;

		lrg_registry_register_builtin (registry);
		type = lrg_registry_lookup (registry, names[n]);
		g_assert_cmpuint (type, !=, G_TYPE_INVALID);
		part = g_object_new (type, NULL);
		specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (part), &n_specs);
		for (i = 0; i < n_specs; i++)
		{
			g_auto(GValue) value = G_VALUE_INIT;
			g_auto(GValue) again = G_VALUE_INIT;

			if (specs[i]->owner_type != type || (specs[i]->flags & G_PARAM_WRITABLE) == 0)
				continue;
			g_value_init (&value, specs[i]->value_type);
			g_value_init (&again, specs[i]->value_type);
			if (G_VALUE_HOLDS_FLOAT (&value))
				g_value_set_float (&value, 0.75f);
			else if (G_VALUE_HOLDS_UINT (&value))
				g_value_set_uint (&value, MAX (G_PARAM_SPEC_UINT (specs[i])->minimum, 3));
			else if (G_VALUE_HOLDS_BOOLEAN (&value))
				g_value_set_boolean (&value, FALSE);
			else
				g_value_set_string (&value, "something");
			g_object_set_property (part, specs[i]->name, &value);
			g_object_get_property (part, specs[i]->name, &again);
			g_assert_cmpint (g_param_values_cmp (specs[i], &value, &again), ==, 0);
		}
	}
}

/* Saved before the level had made them, a strap and a joint are whole when that is
 * loaded, whatever became of them since.  How a strap is turned is for the eye, and mends
 * nothing. */
static void
test_anew (void)
{
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autofree gchar         *text = NULL;
	Hold                      hold;
	LrgFasteningComponent    *nails = lrg_fastening_component_new ("nail");
	LrgEntity3D              *shelf;

	open_hold (&hold, 0.0);
	shelf = add_box (hold.world, "shelf", 1.0f, 0.1f, 0.1f, 0.1f, 0.0f, 5.0f, 0.0f);
	give (shelf, nails);
	lrg_save_context_begin_section (out, "strap");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (hold.straps[0]), out, NULL));
	lrg_save_context_end_section (out);
	lrg_save_context_begin_section (out, "nails");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (nails), out, NULL));
	lrg_save_context_end_section (out);
	text = lrg_save_context_to_string (out, NULL);
	in = lrg_save_context_new_for_load (text, NULL);

	lrg_world3d_step (hold.world, STEP);
	lrg_strap_cut (lrg_strap_component_get_strap (hold.straps[0]), 0.5, 0.5);
	g_assert_cmpfloat (lrg_strap_get_whole (lrg_strap_component_get_strap (hold.straps[0])), <, 0.9);
	g_object_set (hold.straps[0], "turn", 30.0f, NULL);
	lrg_world3d_step (hold.world, STEP);
	g_assert_cmpfloat (lrg_strap_get_whole (lrg_strap_component_get_strap (hold.straps[0])), <, 0.9);
	g_assert_nonnull (lrg_fastening_component_get_fastened (nails));
	{
		const gdouble pull[3] = { 1e7, 0.0, 0.0 };
		const gdouble still[3] = { 0.0, 0.0, 0.0 };

		g_assert_cmpuint (lrg_fastened_load (lrg_fastening_component_get_fastened (nails), pull, still, STEP), >, 0);
		g_assert_cmpuint (lrg_fastened_get_left (lrg_fastening_component_get_fastened (nails)), ==, 0);
	}

	g_assert_true (lrg_save_context_enter_section (in, "strap"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (hold.straps[0]), in, NULL));
	lrg_save_context_leave_section (in);
	g_assert_true (lrg_save_context_enter_section (in, "nails"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (nails), in, NULL));
	lrg_save_context_leave_section (in);
	lrg_world3d_step (hold.world, STEP);
	g_assert_cmpfloat (lrg_strap_get_whole (lrg_strap_component_get_strap (hold.straps[0])), ==, 1.0);
	g_assert_cmpuint (lrg_fastened_get_left (lrg_fastening_component_get_fastened (nails)), >, 0);
	g_object_unref (hold.world);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* all of it is off until somebody switches it on */
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "joints, change", NULL));
	g_test_add_func ("/substance/level/crate-holds", test_crate_holds);
	g_test_add_func ("/substance/level/crate-goes", test_crate_goes);
	g_test_add_func ("/substance/level/half", test_half);
	g_test_add_func ("/substance/level/crate-steps", test_crate_steps);
	g_test_add_func ("/substance/level/shelf", test_shelf);
	g_test_add_func ("/substance/level/mended", test_mended);
	g_test_add_func ("/substance/level/saved", test_saved);
	g_test_add_func ("/substance/level/anew", test_anew);
	g_test_add_func ("/substance/level/rust", test_rust);
	g_test_add_func ("/substance/level/oven", test_oven);
	g_test_add_func ("/substance/level/oven-again", test_oven_again);
	g_test_add_func ("/substance/level/air", test_air);
	g_test_add_func ("/substance/level/types", test_types);
	return g_test_run ();
}
