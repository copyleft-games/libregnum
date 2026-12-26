/* test-failure-shapes.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Walls of several layers, scars on shapes that are no panels, what becomes lighter by
 * them, and what goes through a hole: sound, gas, smoke, water.
 */

#include <math.h>
#include <string.h>
#include <utime.h>

#include <libregnum.h>
#include <glib/gstdio.h>

static LrgSubstance *
get (const gchar *name)
{
	g_autoptr(GError) error = NULL;
	LrgSubstance     *found = lrg_substance_library_get (lrg_substance_library_get_default (), name, &error);

	g_assert_no_error (error);
	return found;
}

static void
bullet (LrgLoad *load,
        gdouble  speed)
{
	lrg_load_init_projectile (load, LRG_LOAD_NOSE_ROUND, 0.008, 0.009, speed, 1e8);
	load->seed = 7;
}

/* a cube, or what @primitive is, of @size */
static LrgEntity3D *
put (LrgWorld3D       *world,
     const gchar      *name,
     LrgPrimitiveType  primitive,
     const gfloat     *at,
     const gfloat     *size,
     const gchar      *made)
{
	LrgEntity3D                        *entity = lrg_entity3d_new_with_name (name);
	g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_primitive (primitive);

	lrg_entity3d_set_position (entity, at);
	if (primitive == LRG_PRIMITIVE_CUBE)
		lrg_mesh_renderer_component_set_size (looks, size[0], size[1], size[2]);
	else
		g_object_set (looks, "radius", size[0], "height", size[1], NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (looks));
	if (made != NULL)
	{
		g_autoptr(LrgFailureComponent) panel = lrg_failure_component_new (made);

		g_object_set (panel, "waits", TRUE, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (panel));
	}
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);
	return entity;
}

static LrgFailureComponent *
panel_of (LrgEntity3D *entity)
{
	return LRG_FAILURE_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_FAILURE_COMPONENT));
}

static void
switch_on (LrgWorld3D *world)
{
	g_autoptr(LrgFailureSettings) on = lrg_failure_settings_new ();

	lrg_failure_settings_set_all (on, LRG_FAILURE_SWITCH_ON);
	lrg_failure_settings_set_level (world, on);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "breaking", LRG_SUBSTANCE_SWITCH_ON);
}

static void
run (LrgWorld3D *world,
     guint       steps)
{
	while (steps-- > 0)
		lrg_world3d_step (world, 1.0f / 60.0f);
}

/* ------------------------------------------------------------------ */

typedef struct
{
	guint   n;
	gdouble z[8];
	gchar   name[8][LRG_FAILURE_NAME_SIZE];
} Heard;

static void
on_struck (LrgFailureSheet      *sheet,
           const LrgFailureMark *mark,
           const gdouble        *point,
           const gdouble        *way,
           Heard                *heard)
{
	g_assert_cmpuint (heard->n, <, 8);
	heard->z[heard->n] = point[2];
	g_strlcpy (heard->name[heard->n], mark->name, LRG_FAILURE_NAME_SIZE);
	heard->n++;
}

/* Each layer is hit by what the one before let through, whichever side it comes from. */
static void
test_layers (void)
{
	g_autoptr(LrgFailureSheet) wall = lrg_failure_sheet_new ("wall", 2.0, 2.0, 0.0125, lrg_substance_ask, get ("gypsum-board"));
	const gdouble              point[3] = { 0.0, 0.0, 0.0 };
	const gdouble              there[3] = { 0.0, 0.0, -1.0 };
	const gdouble              back[3] = { 0.0, 0.0, 1.0 };
	const gdouble              aslant[3] = { 1.0, 0.0, -1.0 };
	Heard                      heard = { 0 };
	LrgLoad                    load;
	LrgFailureMark             mark;
	gdouble                    thick;
	gdouble                    sum;

	g_assert_cmpuint (lrg_failure_sheet_add_layer (wall, 0.0, 0.08, lrg_substance_ask, get ("mineral-wool")), ==, 1);
	g_assert_cmpuint (lrg_failure_sheet_add_layer (wall, 0.05, 0.002, lrg_substance_ask, get ("mild-steel")), ==, 2);
	g_assert_cmpuint (lrg_failure_sheet_get_n_layers (wall), ==, 3);
	lrg_failure_sheet_get_size (wall, NULL, NULL, &thick);
	g_assert_cmpfloat_with_epsilon (thick, 0.1445, 1e-9);
	g_signal_connect (wall, "struck", G_CALLBACK (on_struck), &heard);
	bullet (&load, 360.0);
	g_assert_true (lrg_failure_sheet_strike (wall, &load, point, there, &mark));
	g_assert_true (mark.through);
	g_assert_cmpuint (heard.n, ==, 3);
	g_assert_cmpstr (heard.name[0], ==, "crater");
	g_assert_cmpstr (heard.name[2], ==, "hole");
	g_assert_cmpfloat_with_epsilon (heard.z[0], 0.07225, 1e-9);
	g_assert_cmpfloat_with_epsilon (heard.z[2], -0.07025, 1e-9);
	/* the energies of all of them are those that came */
	sum = mark.energy_layer + mark.energy_projectile + mark.energy_pieces + mark.energy_out;
	g_assert_cmpfloat_with_epsilon (sum, mark.energy_in, 1e-6 * mark.energy_in);
	/* one can look through */
	g_assert_cmpfloat (lrg_failure_sheet_get_thickness_at (wall, 0.0, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_failure_sheet_get_open_area (wall, NULL), >, 1e-5);
	/* a second one through the same hole meets nothing */
	heard.n = 0;
	g_assert_false (lrg_failure_sheet_strike (wall, &load, point, there, &mark));
	g_assert_true (mark.through);
	g_assert_cmpfloat (mark.speed_out, ==, 360.0);
	/* from behind the steel comes first */
	{
		const gdouble beside[3] = { 0.5, 0.0, 0.0 };

		g_assert_true (lrg_failure_sheet_strike (wall, &load, beside, back, &mark));
		g_assert_cmpstr (heard.name[0], ==, "hole");
		g_assert_cmpfloat (heard.z[0], <, 0.0);
	}
	/* aslant it hits each further on */
	{
		const gdouble low[3] = { -0.5, 0.5, 0.0 };
		gdouble       first[2];
		gdouble       last[2];

		g_assert_true (lrg_failure_sheet_strike (wall, &load, low, aslant, &mark));
		(void) lrg_failure_sheet_get_scar (wall, 2, first, NULL);
		(void) lrg_failure_sheet_get_scar (wall, lrg_failure_sheet_get_n_scars (wall) - 1u, last, NULL);
		g_assert_cmpfloat_with_epsilon (last[0] - first[0], 0.1425, 1e-6);
	}
	/* saved and read again, each layer has its scars */
	{
		g_autoptr(LrgStateBuffer)  out = lrg_state_buffer_new ();
		g_autoptr(GBytes)          bytes = NULL;
		g_autoptr(LrgStateBuffer)  in = NULL;
		g_autoptr(GError)          error = NULL;
		g_autoptr(LrgFailureSheet) other = lrg_failure_sheet_new ("wall", 2.0, 2.0, 0.0125, lrg_substance_ask, get ("gypsum-board"));

		(void) lrg_failure_sheet_add_layer (other, 0.0, 0.08, lrg_substance_ask, get ("mineral-wool"));
		(void) lrg_failure_sheet_add_layer (other, 0.05, 0.002, lrg_substance_ask, get ("mild-steel"));
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (wall), out);
		bytes = lrg_state_buffer_to_bytes (out);
		in = lrg_state_buffer_new_from_bytes (bytes);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), in, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (other), ==, lrg_failure_sheet_get_n_scars (wall));
		g_assert_cmpfloat (lrg_failure_sheet_get_lost_mass (other), ==, lrg_failure_sheet_get_lost_mass (wall));
		g_assert_cmpfloat (lrg_failure_sheet_get_thickness_at (other, 0.0, 0.0), ==, 0.0);
	}
	/* three slots for each */
	{
		g_autoptr(LrgMeshData) mesh = lrg_failure_sheet_make_mesh (wall, 1.0);

		g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (mesh, 0), ==, "skin");
		g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (mesh, 7), ==, "inside-3");
	}
}

/* A panel says its layers, or its weight does. */
static void
test_words (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	const gfloat          size[3] = { 2.0f, 2.0f, 0.2f };
	const gfloat          a[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat          b[3] = { 5.0f, 0.0f, 0.0f };
	LrgEntity3D          *said;
	LrgEntity3D          *weighed;

	switch_on (world);
	said = put (world, "Said", LRG_PRIMITIVE_CUBE, a, size, "plaster 12 mm, brick, air 30 mm, mineral-wool 50 mm");
	weighed = put (world, "Weighed", LRG_PRIMITIVE_CUBE, b, size, "");
	{
		g_autoptr(LrgWeightComponent) weight = g_object_new (LRG_TYPE_WEIGHT_COMPONENT, "made-of", "gypsum-board 12.5 mm, mineral-wool", NULL);

		lrg_entity3d_add_component (weighed, LRG_COMPONENT (weight));
	}
	run (world, 2);
	g_assert_cmpuint (lrg_failure_sheet_get_n_layers (lrg_failure_component_get_sheet (panel_of (said))), ==, 3);
	/* from the outside in, and out again */
	g_assert_cmpuint (lrg_failure_sheet_get_n_layers (lrg_failure_component_get_sheet (panel_of (weighed))), ==, 3);
	{
		LrgLoad        load;
		LrgFailureMark mark;
		const gfloat   face[3] = { 0.0f, 0.0f, 0.1f };
		const gfloat   other[3] = { 5.0f, 0.0f, 0.1f };
		const gfloat   way[3] = { 0.0f, 0.0f, -1.0f };

		bullet (&load, 360.0);
		/* the brick stops it */
		g_assert_true (lrg_failure_component_strike (panel_of (said), &load, face, way, &mark));
		g_assert_false (mark.through);
		g_assert_cmpfloat (mark.depth, >, 0.012);
		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (lrg_failure_component_get_sheet (panel_of (said))), ==, 2);
		/* plasterboard does not */
		g_assert_true (lrg_failure_component_strike (panel_of (weighed), &load, other, way, &mark));
		g_assert_true (mark.through);
		g_assert_cmpfloat (mark.speed_out, >, 300.0);
	}
	run (world, 3);
}

/* ------------------------------------------------------------------ */

static gdouble
volume_of (const LrgMeshData *mesh)
{
	gsize          n_floats;
	gsize          n;
	const gfloat  *p = lrg_mesh_data_get_positions (mesh, &n_floats);
	const guint32 *t = lrg_mesh_data_get_indices (mesh, &n);
	gdouble        sum = 0.0;
	gsize          i;

	for (i = 0; i + 2u < n; i += 3u)
	{
		const gfloat *a = p + 3u * t[i];
		const gfloat *b = p + 3u * t[i + 1u];
		const gfloat *c = p + 3u * t[i + 2u];

		sum += ((gdouble) a[0] * ((gdouble) b[1] * c[2] - (gdouble) b[2] * c[1]) + (gdouble) a[1] * ((gdouble) b[2] * c[0] - (gdouble) b[0] * c[2])
		        + (gdouble) a[2] * ((gdouble) b[0] * c[1] - (gdouble) b[1] * c[0])) / 6.0;
	}
	return sum;
}

static LrgMeshData *
ball_of (gfloat radius)
{
	const gfloat         params[4] = { radius, 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgUvMesh) uv = lrg_uv_mesh_new_primitive (LRG_PRIMITIVE_UV_SPHERE, params);

	return lrg_mesh_data_new_from_uv_mesh (uv);
}

/* A ball of stone loses what flew off, a barrel gets two holes, and what is there of
 * a scar when one looks for it again. */
static void
test_shapes (void)
{
	g_autoptr(LrgMeshData)     ball = ball_of (0.15f);
	g_autoptr(LrgFailureSheet) stone = lrg_failure_sheet_new_for_mesh ("stone", ball, 0.0, lrg_substance_ask, get ("concrete"));
	g_autoptr(LrgFailureSheet) barrel = lrg_failure_sheet_new_for_mesh ("barrel", ball, 0.001, lrg_substance_ask, get ("mild-steel"));
	const gdouble              from[3] = { 0.02, 0.01, 0.15 };
	const gdouble              way[3] = { 0.0, 0.0, -1.0 };
	LrgLoad                    load;
	LrgFailureMark             mark;
	guint                      i;

	bullet (&load, 360.0);
	g_assert_true (lrg_failure_sheet_strike (stone, &load, from, way, &mark));
	g_assert_false (mark.through);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_CRATER);
	{
		g_autoptr(LrgMeshData) after = lrg_failure_sheet_make_mesh (stone, 1.0);
		const gdouble          before = volume_of (ball);
		const gdouble          gone = before - volume_of (after);
		const gdouble          flew = lrg_failure_sheet_get_lost_mass (stone) / lrg_substance_ask (get ("concrete"), "density", 293.15, 0.0, 0.0);

		g_test_message ("%.1f cm3 are missing, %.1f flew off, of %.0f", 1e6 * gone, 1e6 * flew, 1e6 * before);
		/* a crater is as wide on a ball as on a wall, but the ball falls away from it */
		g_assert_cmpfloat (gone, >, 0.3 * flew);
		g_assert_cmpfloat (gone, <, 1.5 * flew);
	}
	/* through one side and out of the other */
	g_assert_true (lrg_failure_sheet_strike (barrel, &load, from, way, &mark));
	g_assert_true (mark.through);
	g_assert_cmpuint (lrg_failure_sheet_get_n_scars (barrel), ==, 2);
	g_assert_cmpfloat (mark.speed_out, <, 345.0);
	{
		g_autoptr(LrgMeshData) after = lrg_failure_sheet_make_mesh (barrel, 1.0);

		g_assert_cmpuint (lrg_mesh_data_get_n_triangles (after), >, lrg_mesh_data_get_n_triangles (ball));
		g_assert_cmpuint (lrg_mesh_data_get_n_material_slots (after), ==, 3);
	}
	/* the next one finds the holes */
	g_assert_false (lrg_failure_sheet_strike (barrel, &load, from, way, &mark));
	g_assert_true (mark.through);
	g_assert_cmpfloat (mark.speed_out, ==, 360.0);
	/* from every side, and nothing odd comes out */
	for (i = 0; i < 60; i++)
	{
		const gdouble a = 2.4 * i;
		const gdouble b = 0.05 * i;
		const gdouble at[3] = { 0.2 * cos (a) * sin (b), 0.2 * cos (b), 0.2 * sin (a) * sin (b) };
		const gdouble in[3] = { -at[0], 0.02 - at[1], -at[2] };

		load.seed = i;
		(void) lrg_failure_sheet_strike (stone, &load, at, in, &mark);
		g_assert_true (isfinite (mark.speed_out));
	}
	{
		g_autoptr(LrgMeshData) after = lrg_failure_sheet_make_mesh (stone, 1.0);
		gsize                  n;
		const gfloat          *p = lrg_mesh_data_get_positions (after, &n);

		g_test_message ("%u scars, %u triangles", lrg_failure_sheet_get_n_scars (stone), lrg_mesh_data_get_n_triangles (after));
		while (n-- > 0)
			g_assert_true (fabsf (p[n]) < 0.151f);
	}
}

/* Any mesh in a level, and a crate that is hit from the side. */
static void
test_things (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	const gfloat          a[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat          b[3] = { 3.0f, 0.0f, 0.0f };
	const gfloat          round[3] = { 0.12f, 0.6f, 0.0f };
	const gfloat          cube[3] = { 0.4f, 0.4f, 0.4f };
	const gfloat          side[3] = { -1.0f, 0.0f, 0.0f };
	LrgEntity3D          *post;
	LrgEntity3D          *crate;
	LrgLoad               load;
	LrgFailureMark        mark;

	switch_on (world);
	post = put (world, "Post", LRG_PRIMITIVE_CYLINDER, a, round, "pine");
	crate = put (world, "Crate", LRG_PRIMITIVE_CUBE, b, cube, "pine 15 mm");
	run (world, 2);
	bullet (&load, 360.0);
	{
		const gfloat at[3] = { 0.12f, 0.05f, 0.0f };
		const gfloat box[3] = { 3.2f, 0.05f, 0.03f };

		g_assert_true (lrg_failure_component_strike (panel_of (post), &load, at, side, &mark));
		g_assert_false (mark.through);
		g_assert_true (mark.stuck);
		g_assert_true (lrg_failure_component_strike (panel_of (crate), &load, box, side, &mark));
		g_assert_true (mark.through);
		g_assert_cmpuint (lrg_failure_sheet_get_n_scars (lrg_failure_component_get_sheet (panel_of (crate))), ==, 2);
	}
	run (world, 3);
	{
		LrgComponent *looks = lrg_entity3d_get_component (post, LRG_TYPE_MESH_RENDERER_COMPONENT);

		g_assert_nonnull (lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (looks)));
		/* it is as it was when it goes */
		g_object_ref (post);
		(void) lrg_world3d_remove_entity (world, post);
		g_assert_null (lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (looks)));
		g_object_unref (post);
	}
}

/* What breaks off is weighed no longer. */
/* What broke out is gone from what it weighs, whether its body goes by its weight3d or
 * not; and what falls to pieces shares out what was left: nothing is weighed twice. */
static void
lose_weight (gboolean weighs)
{
	g_autoptr(LrgWorld3D)              world = lrg_world3d_new ();
	const gfloat                       at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                       size[3] = { 0.5f, 0.5f, 0.06f };
	const gfloat                       no_pull[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                       way[3] = { 0.0f, 0.0f, -1.0f };
	LrgEntity3D                       *slab = put (world, "Slab", LRG_PRIMITIVE_CUBE, at, size, "");
	LrgDynamicsWorld                  *physics = lrg_world3d_ensure_physics (world);
	g_autoptr(LrgDestructibleComponent) chunks = g_object_new (LRG_TYPE_DESTRUCTIBLE_COMPONENT, "chunk-count", 7u, NULL);
	g_autoptr(GError)                  error = NULL;
	guint                              body;
	guint                              i;
	gdouble                            before;
	gdouble                            after;
	gdouble                            lost;
	gdouble                            sum = 0.0;
	LrgLoad                            load;

	switch_on (world);
	if (weighs)
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "weight", LRG_SUBSTANCE_SWITCH_ON);
	lrg_dynamics_world_set_gravity (physics, no_pull, NULL);
	{
		g_autoptr(LrgWeightComponent)     weight = g_object_new (LRG_TYPE_WEIGHT_COMPONENT, "made-of", "concrete", NULL);
		g_autoptr(LrgColliderComponent3D) box = lrg_collider_component3d_new_box (0.25f, 0.25f, 0.03f);
		g_autoptr(LrgRigidBodyComponent)  moves = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);

		lrg_entity3d_add_component (slab, LRG_COMPONENT (box));
		lrg_entity3d_add_component (slab, LRG_COMPONENT (moves));
		lrg_entity3d_add_component (slab, LRG_COMPONENT (weight));
		lrg_entity3d_add_component (slab, LRG_COMPONENT (chunks));
		run (world, 3);
		body = lrg_rigid_body_component_get_body_id (moves);
	}
	before = lrg_dynamics_world_get_mass (physics, body);
	/* a body follows its weight from a thousandth on (keep-up): five of them are more */
	for (i = 0; i < 5; i++)
	{
		const gfloat face[3] = { -0.2f + 0.1f * i, i % 2u == 0 ? -0.1f : 0.1f, 0.03f };

		bullet (&load, 200.0);
		g_assert_true (lrg_failure_component_strike (panel_of (slab), &load, face, way, NULL));
	}
	run (world, 3);
	lost = lrg_failure_sheet_get_lost_mass (lrg_failure_component_get_sheet (panel_of (slab)));
	g_assert_false (lrg_destructible_component_is_broken (chunks));
	after = lrg_dynamics_world_get_mass (physics, body);
	g_test_message ("weight %s: %.3f kg, then %.3f; %.1f g flew off", weighs ? "on" : "off", before, after, 1e3 * lost);
	g_assert_cmpfloat (lost, >, 0.01);
	g_assert_cmpfloat_with_epsilon (before - after, lost, weighs ? 1e-3 * before : 1e-4 * before);
	g_assert_cmpfloat (before - after, >, 0.5 * lost);
	if (!weighs)
		return;
	(void) lrg_destructible_component_fracture (chunks, NULL, NULL, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_destructible_component_is_broken (chunks));
	for (i = 0; i < lrg_destructible_component_get_chunk_count (chunks); i++)
		sum += lrg_dynamics_world_get_mass (physics, lrg_destructible_component_get_chunk_body (chunks, i));
	g_test_message ("in pieces %.3f kg", sum);
	g_assert_cmpfloat_with_epsilon (sum + lost, before, 2e-4 * before);
}

static void
test_lighter (void)
{
	lose_weight (FALSE);
	lose_weight (TRUE);
}

/* ------------------------------------------------------------------ */

/* Two rooms of 2.4 x 2.4 x 2.5 m with a board between them. */
typedef struct
{
	LrgWorld3D  *world;
	LrgEntity3D *board;
	LrgAirGrid  *grid;
} House;

static void
build (House       *house,
       const gchar *made,
       gfloat       thick)
{
	static const gfloat walls[6][6] = {
		{ 0.0f, -0.125f, 0.0f, 3.0f, 0.25f, 5.5f }, { 0.0f, 2.525f, 0.0f, 3.0f, 0.25f, 5.5f }, { -1.325f, 1.2f, 0.0f, 0.25f, 2.4f, 5.5f },
		{ 1.325f, 1.2f, 0.0f, 0.25f, 2.4f, 5.5f }, { 0.0f, 1.2f, 2.625f, 2.4f, 2.4f, 0.25f }, { 0.0f, 1.2f, -2.625f, 2.4f, 2.4f, 0.25f }
	};
	const gfloat        middle[3] = { 0.0f, 1.2f, 0.0f };
	const gfloat        size[3] = { 2.4f, 2.4f, thick };
	const gfloat        low[3] = { -2.0f, -0.5f, -3.0f };
	const gfloat        all[3] = { 4.0f, 3.5f, 6.0f };
	guint               i;

	house->world = lrg_world3d_new ();
	switch_on (house->world);
	for (i = 0; i < 6; i++)
	{
		LrgEntity3D                      *wall = put (house->world, "Wall", LRG_PRIMITIVE_CUBE, walls[i], walls[i] + 3, NULL);
		g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new ("concrete");

		lrg_entity3d_add_component (wall, LRG_COMPONENT (surface));
	}
	house->board = put (house->world, "Board", LRG_PRIMITIVE_CUBE, middle, size, made);
	run (house->world, 2);
	house->grid = lrg_air_grid_new (low, all, 0.125f);
}

static LrgAirSnapshot *
look (House *house)
{
	(void) lrg_air_grid_sync_world (house->grid, house->world);
	(void) lrg_air_grid_update (house->grid);
	return lrg_air_grid_ref_snapshot (house->grid);
}

static void
tear_down (House *house)
{
	g_object_unref (house->grid);
	g_object_unref (house->world);
}

/* a ball of 100 kg, 45 cm across */
static void
break_through (House *house)
{
	const gfloat   at[3] = { 0.0f, 1.2f, 0.05f };
	const gfloat   way[3] = { 0.0f, 0.0f, -1.0f };
	LrgFailureMark mark;
	LrgLoad        load;

	lrg_load_init (&load, LRG_LOAD_BLOW);
	load.mass = 100.0;
	load.diameter = 0.45;
	load.speed = 20.0;
	load.seed = 3;
	g_assert_true (lrg_failure_component_strike (panel_of (house->board), &load, at, way, &mark));
	g_assert_true (mark.through);
	g_assert_cmpfloat (mark.open_radius, >, 0.2);
	g_assert_false (lrg_failure_sheet_is_gone (lrg_failure_component_get_sheet (panel_of (house->board))));
	run (house->world, 3);
}

static void
shoot (House *house,
       guint  shots)
{
	guint i;

	for (i = 0; i < shots; i++)
	{
		const gfloat at[3] = { -0.6f + 0.12f * (gfloat) (i % 11u), 0.8f + 0.1f * (gfloat) (i / 11u), 0.05f };
		const gfloat way[3] = { 0.0f, 0.0f, -1.0f };
		LrgLoad      load;

		bullet (&load, 360.0);
		g_assert_true (lrg_failure_component_strike (panel_of (house->board), &load, at, way, NULL));
	}
	run (house->world, 3);
}

static const gfloat front[3] = { 0.0f, 1.2f, 1.2f };
static const gfloat behind[3] = { 0.0f, 1.2f, -1.2f };

/* how much of a sound gets from the front room to the one behind, by energy, 1 kHz */
static gdouble
passes (LrgAirSnapshot *snap)
{
	g_autoptr(LrgAirPaths) paths = lrg_air_paths_new (snap);
	LrgAirPath             path;
	LrgAirHit              hit;
	const gfloat           way[3] = { 0.0f, 0.0f, -1.0f };

	lrg_air_paths_set_listener (paths, behind, 50.0f);
	if (lrg_air_paths_find (paths, front, &path))
		return 1.0;
	g_assert_true (lrg_air_snapshot_trace (snap, front, way, 3.0f, &hit));
	return lrg_air_material_get_transmission (lrg_air_snapshot_get_material (snap, hit.material), 4);
}

static void
test_sound (void)
{
	House                      house;
	g_autoptr(LrgAirSnapshot)  whole = NULL;
	g_autoptr(LrgAirSnapshot)  shot = NULL;
	g_autoptr(LrgAirSnapshot)  open = NULL;
	gdouble                    before;
	gdouble                    leaks;

	build (&house, "pine", 0.02f);
	whole = look (&house);
	before = passes (whole);
	g_assert_cmpuint (lrg_air_snapshot_get_room_at (whole, front), !=, lrg_air_snapshot_get_room_at (whole, behind));
	/* bullet holes are too small for cells: they are leaks */
	shoot (&house, 33);
	shot = look (&house);
	leaks = passes (shot);
	g_test_message ("%.6f of the sound through the board, %.6f with 33 holes", before, leaks);
	g_assert_cmpfloat (leaks - before, >, 0.5 * 33.0 * G_PI * 0.004 * 0.004 / 5.76);
	g_assert_cmpfloat (leaks, <, 0.01);
	/* an open one is a way */
	break_through (&house);
	open = look (&house);
	g_assert_cmpfloat (passes (open), ==, 1.0);
	tear_down (&house);
}

/* kg of methane behind the board after @seconds, of 1 kg in front of it */
static gdouble
leak (House  *house,
      gdouble seconds)
{
	g_autoptr(LrgAirSnapshot) snap = look (house);
	g_autoptr(LrgAirGas)      gas = lrg_air_gas_new (snap);
	const guint               from = lrg_air_snapshot_get_room_at (snap, front);
	const guint               to = lrg_air_snapshot_get_room_at (snap, behind);
	LrgAirSample              air;
	gdouble                   t;

	g_assert_cmpuint (from, !=, 0);
	g_assert_cmpfloat (lrg_air_gas_release (gas, from, LRG_AIR_METHANE, 1.0, 293.15), >, 0.99);
	/* and warmth, that it does not only spread */
	lrg_air_gas_heat (gas, from, 2e4);
	for (t = 0.0; t < seconds; t += 0.05)
		lrg_air_gas_step (gas, 0.05);
	g_assert_true (lrg_air_gas_get_room (gas, to, &air));
	return air.content[LRG_AIR_METHANE] * lrg_air_snapshot_find_room (snap, to)->volume;
}

static void
test_gas (void)
{
	House   house;
	gdouble before;
	gdouble holes;
	gdouble open;

	build (&house, "pine", 0.02f);
	before = leak (&house, 20.0);
	shoot (&house, 33);
	holes = leak (&house, 20.0);
	break_through (&house);
	open = leak (&house, 20.0);
	g_test_message ("after 20 s behind it: %.5f kg of methane, %.5f through 33 bullet holes, %.5f through a hole of 45 cm", before, holes, open);
	g_assert_cmpfloat (holes, >, before + 1e-4);
	/* most of it is the push of the warmth, for which small holes do; a draft needs one
	 * that is high */
	g_assert_cmpfloat (open, >, 1.5 * holes);
	tear_down (&house);
}

/* soot behind the board */
static gdouble
smoke_behind (House *house)
{
	const gfloat               center[3] = { 0.0f, 1.2f, 0.0f };
	const gfloat               size[3] = { 2.0f, 2.0f, 4.0f };
	const gfloat               at[3] = { 0.0f, 1.2f, 0.5f };
	const gfloat               way[3] = { 0.0f, 0.0f, -3.0f };
	g_autoptr(LrgAirSnapshot)  snap = look (house);
	g_autoptr(LrgAirFlow)      flow = lrg_air_flow_new (house->grid);
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgAirSmoke)     smoke = NULL;
	g_autofree gfloat         *cells = NULL;
	gfloat                     low[3];
	gfloat                     high[3];
	gfloat                     cell = 0.0f;
	guint                      n[3];
	guint                      n_cells;
	gdouble                    all = 0.0;
	gdouble                    there = 0.0;
	guint                      i;

	lrg_air_flow_step (flow, 1.0f / 60.0f);
	lrg_air_flow_finish (flow);
	smoke = lrg_air_smoke_new (flow, center, size, 0, LRG_AIR_BACKEND_CPU, NULL, &error);
	g_assert_no_error (error);
	lrg_air_smoke_puff (smoke, at, 0.3f, way, 0.01f, 0.0f);
	for (i = 0; i < 60; i++)
	{
		lrg_air_flow_step (flow, 1.0f / 60.0f);
		lrg_air_smoke_step (smoke, 1.0f / 60.0f);
	}
	lrg_air_smoke_finish (smoke);
	cells = lrg_air_smoke_read (smoke, n);
	n_cells = n[0] * n[1] * n[2];
	lrg_air_smoke_get_box (smoke, low, high, &cell);
	for (i = 0; i < n_cells; i++)
	{
		const gfloat z = low[2] + (0.5f + (gfloat) (i / (n[0] * n[1]))) * cell;

		all += cells[5u * i + 4u];
		if (z < -0.15f)
			there += cells[5u * i + 4u];
	}
	g_assert_cmpfloat (all, >, 0.0);
	return there / all;
}

static void
test_smoke (void)
{
	House   house;
	gdouble before;
	gdouble after;

	build (&house, "pine", 0.02f);
	before = smoke_behind (&house);
	break_through (&house);
	after = smoke_behind (&house);
	g_test_message ("%.4f of the smoke behind the board, %.4f with a hole in it", before, after);
	g_assert_cmpfloat (before, <, 0.001);
	g_assert_cmpfloat (after, >, 0.05);
	tear_down (&house);
}

static gdouble
depth_at (LrgLiquidFlow *flow,
          gfloat         x)
{
	const gfloat    p[3] = { x, 0.1f, 0.6f };
	LrgLiquidSample s;

	return lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), p, &s) ? s.surface : 0.0;
}

/* A basin of water behind a board; then there is a hole in it. */
static void
test_water (void)
{
	static const gchar text[] =
		"type: level\nname: basin\nmaterials: {breaking: on}\ndefault_view: 3d\nnodes:\n"
		"  - {name: Flood, transform: {location: [0, 1.5, 0]}, components: [{type: liquid3d, props: {size-x: 8, size-y: 4, size-z: 4, cell: 0.25}}]}\n"
		"  - {name: Floor, transform: {location: [0, -0.125, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 8, size_y: 0.25, size_z: 4}}}\n"
		"  - {name: Wall N, transform: {location: [0, 1, -1.875]}, visual: {kind: primitive, primitive: cube, params: {size_x: 8, size_y: 2, size_z: 0.25}}}\n"
		"  - {name: Wall S, transform: {location: [0, 1, 1.875]}, visual: {kind: primitive, primitive: cube, params: {size_x: 8, size_y: 2, size_z: 0.25}}}\n"
		"  - {name: Wall W, transform: {location: [-3.875, 1, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.25, size_y: 2, size_z: 3.5}}}\n"
		"  - {name: Wall E, transform: {location: [3.875, 1, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.25, size_y: 2, size_z: 3.5}}}\n"
		"  - {name: Dam, transform: {location: [0.125, 1, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.05, size_y: 2, size_z: 3.5}},\n"
		"     components: [{type: failure-panel3d, props: {made-of: pine, waits: true}}]}\n"
		"  - {name: Pool, transform: {location: [-2, 0.05, 0.5]}, components: [{type: liquid-source3d, props: {fill: 0.95}}]}\n";
	g_autofree gchar     *path = g_build_filename (g_get_tmp_dir (), "lrg-test-basin-XXXXXX.rlevel", NULL);
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(LrgLevel)   level = NULL;
	g_autoptr(GError)     error = NULL;
	const gfloat          at[3] = { 0.1f, 0.5f, 0.0f };
	const gfloat          way[3] = { 1.0f, 0.0f, 0.0f };
	LrgLiquidFlow        *flow;
	LrgFailureMark        mark;
	LrgLoad               load;
	gdouble               before;
	gdouble               volume;
	gint                  fd = g_mkstemp (path);

	g_close (fd, NULL);
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	(void) g_unlink (path);
	(void) lrg_world3d_ensure_physics (world);
	run (world, 1200);
	flow = lrg_liquid_component_get_flow (LRG_LIQUID_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Flood"), LRG_TYPE_LIQUID_COMPONENT)));
	g_assert_nonnull (flow);
	before = depth_at (flow, -2.0f);
	volume = lrg_liquid_flow_get_volume (flow);
	g_assert_cmpfloat (before, >, 0.8);
	g_assert_cmpfloat (depth_at (flow, 2.0f), ==, 0.0);
	lrg_load_init (&load, LRG_LOAD_BLOW);
	load.mass = 200.0;
	load.diameter = 0.6;
	load.speed = 25.0;
	g_assert_true (lrg_failure_component_strike (panel_of (lrg_world3d_find_by_name (world, "Dam")), &load, at, way, &mark));
	g_assert_true (mark.through);
	g_assert_false (lrg_failure_sheet_is_gone (lrg_failure_component_get_sheet (panel_of (lrg_world3d_find_by_name (world, "Dam")))));
	run (world, 1200);
	g_test_message ("%.3f m of water before, %.3f and %.3f m after a hole of %.0f cm", before, depth_at (flow, -2.0f), depth_at (flow, 2.0f), 200.0 * mark.open_radius);
	/* as far down as the hole, or level on both sides */
	g_assert_cmpfloat (depth_at (flow, 2.0f), >, 0.2);
	g_assert_cmpfloat (depth_at (flow, -2.0f), <, before - 0.2);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), volume, 0.02 * volume);
}

/* ------------------------------------------------------------------ */

/* A wall of blocks of 5 cm: concrete, then planks behind it. */
static void
test_blocks (void)
{
	g_autoptr(LrgVoxelWorld)        world = lrg_voxel_world_new ();
	LrgVoxelBlockRegistry          *registry = lrg_voxel_world_get_registry (world);
	const guint16                   stone = lrg_voxel_block_registry_add (registry, "stone", NULL);
	const guint16                   planks = lrg_voxel_block_registry_add (registry, "planks", NULL);
	g_autoptr(LrgVoxelDestructible) wall = NULL;
	g_autoptr(LrgFailureVoxels)     hits = NULL;
	g_autoptr(GError)               error = NULL;
	const gdouble                   at[3] = { 0.525, 0.525, 1.0 };
	const gdouble                   way[3] = { 0.0, 0.0, -1.0 };
	gdouble                         out[3];
	gdouble                         damage;
	LrgFailureMark                  mark;
	LrgLoad                         load;
	gint                            x;
	gint                            y;
	guint                           shots;

	lrg_voxel_world_set_voxel_size (world, 0.05f);
	for (y = 0; y < 21; y++)
		for (x = 0; x < 21; x++)
		{
			lrg_voxel_world_set_voxel (world, x, y, 2, stone);
			lrg_voxel_world_set_voxel (world, x, y, 0, planks);
		}
	wall = lrg_voxel_destructible_new ("wall", world, NULL);
	hits = lrg_failure_voxels_new (wall);
	g_assert_true (lrg_failure_voxels_set_block (hits, stone, "concrete", &error));
	g_assert_no_error (error);
	g_assert_true (lrg_failure_voxels_set_block (hits, planks, "pine", &error));
	g_assert_false (lrg_failure_voxels_set_block (hits, planks, "no such thing", &error));
	g_clear_error (&error);
	/* a pistol bullet stays in 5 cm of concrete and takes a part of a block along */
	bullet (&load, 360.0);
	g_assert_true (lrg_failure_voxels_strike (hits, &load, NULL, at, way, &mark, out));
	g_assert_false (mark.through);
	damage = lrg_voxel_destructible_get_damage (wall, 10, 10, 2) / lrg_voxel_destructible_get_health (wall, 10, 10, 2);
	g_test_message ("%.2f of the block is gone after one", damage);
	g_assert_cmpfloat (damage, >, 0.03);
	g_assert_cmpfloat (damage, <, 1.0);
	for (shots = 1; shots < 60 && lrg_voxel_world_get_voxel (world, 10, 10, 2) != 0; shots++)
		(void) lrg_failure_voxels_strike (hits, &load, NULL, at, way, &mark, out);
	g_test_message ("and all of it after %u", shots);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 10, 10, 2), ==, 0);
	/* the next one goes through the opening and through the planks */
	g_assert_true (lrg_failure_voxels_strike (hits, &load, NULL, at, way, &mark, out));
	g_assert_true (mark.through);
	g_assert_cmpfloat (mark.speed_out, >, 100.0);
	g_assert_cmpfloat (mark.speed_out, <, 330.0);
	g_assert_cmpfloat_with_epsilon (out[2], 0.0, 0.01);
	g_assert_cmpfloat_with_epsilon (mark.energy_layer + mark.energy_projectile + mark.energy_pieces + mark.energy_out, mark.energy_in, 1e-6 * mark.energy_in);
	/* a rifle goes through both */
	{
		const gdouble beside[3] = { 0.225, 0.225, 1.0 };

		lrg_load_init_projectile (&load, LRG_LOAD_NOSE_POINTED, 0.042, 0.0127, 890.0, 1.9e9);
		g_assert_true (lrg_failure_voxels_strike (hits, &load, NULL, beside, way, &mark, NULL));
		g_assert_true (mark.through);
	}
	/* from a gun in a level: only when it is switched on */
	{
		g_autoptr(LrgWorld3D)         level = lrg_world3d_new ();
		g_autoptr(LrgFailureSettings) off = lrg_failure_settings_new ();

		lrg_failure_voxels_join (hits, level);
		lrg_failure_voxels_join (hits, NULL);
		lrg_failure_voxels_join (hits, level);
		load.seed = 4;
		damage = lrg_voxel_destructible_get_damage (wall, 15, 15, 2);
		{
			const gdouble there[3] = { 0.775, 0.775, 1.0 };

			g_assert_true (lrg_failure_voxels_strike (hits, &load, off, there, way, &mark, NULL));
			g_assert_cmpfloat (lrg_voxel_destructible_get_damage (wall, 15, 15, 2), ==, damage);
		}
	}
}

/* What can dent dents as deep as the numbers say, and chunks lose what stayed in them. */
static void
test_others (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	const gfloat          a[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat          b[3] = { 3.0f, 0.0f, 0.0f };
	const gfloat          sheet[3] = { 1.0f, 1.0f, 0.004f };
	const gfloat          slab[3] = { 1.0f, 1.0f, 0.1f };
	const gfloat          way[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat          at[3] = { 0.02f, 0.02f, 0.002f };
	const gfloat          there[3] = { 3.02f, 0.02f, 0.05f };
	LrgEntity3D          *door;
	LrgEntity3D          *wall;
	LrgFailureMark        mark;
	LrgLoad               load;
	LrgDeformableMesh    *dents;
	LrgDestructibleMesh  *chunks;
	guint                 i;

	switch_on (world);
	(void) lrg_world3d_ensure_physics (world);
	door = put (world, "Door", LRG_PRIMITIVE_CUBE, a, sheet, "mild-steel");
	wall = put (world, "Wall", LRG_PRIMITIVE_CUBE, b, slab, "concrete");
	{
		g_autoptr(LrgDeformableComponent)       deformable = lrg_deformable_component_new ();
		g_autoptr(LrgDestructibleMeshComponent) destructible = lrg_destructible_mesh_component_new ();

		g_object_set (deformable, "subdivisions", 40u, NULL);
		lrg_entity3d_add_component (door, LRG_COMPONENT (deformable));
		lrg_entity3d_add_component (wall, LRG_COMPONENT (destructible));
		run (world, 3);
		dents = lrg_deformable_component_get_deformable (deformable);
		chunks = lrg_destructible_mesh_component_get_destructible (destructible);
	}
	g_assert_nonnull (dents);
	g_assert_nonnull (chunks);
	bullet (&load, 360.0);
	g_assert_true (lrg_failure_component_strike (panel_of (door), &load, at, way, &mark));
	g_assert_false (mark.through);
	g_assert_cmpfloat (mark.dent_depth, >, 0.0005);
	g_test_message ("a dent of %.2f mm, %.2f in the mesh", 1e3 * mark.dent_depth, 1e3 * lrg_deformable_mesh_get_max_displacement (dents));
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (dents), >, 0.3 * mark.dent_depth);
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (dents), <=, 1.001 * mark.dent_depth);
	/* a rifle takes the wall down, chunk by chunk */
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (chunks)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	for (i = 0; i < 400 && lrg_destructible_get_state (LRG_DESTRUCTIBLE (chunks)) == LRG_DESTRUCTIBLE_STATE_INTACT; i++)
	{
		const gfloat place[3] = { there[0] + 0.03f * (gfloat) (i % 5u), there[1] + 0.03f * (gfloat) (i / 5u % 5u), there[2] };

		lrg_load_init_projectile (&load, LRG_LOAD_NOSE_POINTED, 0.042, 0.0127, 890.0, 1.9e9);
		load.seed = i;
		(void) lrg_failure_component_strike (panel_of (wall), &load, place, way, &mark);
	}
	g_test_message ("a chunk fell after %u of .50", i);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (chunks)), !=, LRG_DESTRUCTIBLE_STATE_INTACT);
	run (world, 5);
}

typedef struct
{
	LrgEntity3D *thing;
	guint        n;
} Taker;

static void
take_away (GObject        *from,
           LrgFailureMark *mark,
           gpointer        at,
           gpointer        way,
           Taker          *taker)
{
	LrgWorld3D *world = lrg_entity3d_get_world (taker->thing);

	taker->n++;
	if (world != NULL)
		(void) lrg_world3d_remove_entity (world, taker->thing);
}

/* Who hears of a hit takes the thing away: nothing is asked of it any more, and what lay
 * behind is not hit. */
static void
test_taken (void)
{
	static const struct
	{
		LrgPrimitiveType  kind;
		gfloat            size[3];
		const gchar      *made;
	} things[] = {
		{ LRG_PRIMITIVE_CUBE, { 1.0f, 1.0f, 0.14f }, "plaster 12 mm, brick, plaster 12 mm" },
		{ LRG_PRIMITIVE_CYLINDER, { 0.3f, 0.9f, 0.0f }, "mild-steel 1 mm" },
		{ LRG_PRIMITIVE_CUBE, { 1.0f, 1.0f, 0.004f }, "window-glass" }
	};
	const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat way[3] = { 0.0f, 0.0f, -1.0f };
	guint        i;

	for (i = 0; i < 2 * G_N_ELEMENTS (things); i++)
	{
		const guint           k = i / 2u;
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		const gfloat          at[3] = { 0.0f, 0.0f, k == 1 ? 0.3f : 0.5f * things[k].size[2] };
		Taker                 taker = { NULL, 0 };
		LrgFailureSheet      *sheet;
		LrgFailureMark        mark;
		LrgLoad               load;

		switch_on (world);
		taker.thing = put (world, "Thing", things[k].kind, origin, things[k].size, things[k].made);
		run (world, 2);
		sheet = lrg_failure_component_get_sheet (panel_of (taker.thing));
		g_assert_nonnull (sheet);
		g_object_add_weak_pointer (G_OBJECT (sheet), (gpointer *) &sheet);
		g_signal_connect (i % 2u == 0 ? G_OBJECT (sheet) : G_OBJECT (panel_of (taker.thing)), "struck", G_CALLBACK (take_away), &taker);
		bullet (&load, 360.0);
		g_assert_true (lrg_failure_component_strike (panel_of (taker.thing), &load, at, way, &mark));
		g_assert_cmpuint (taker.n, ==, 1);
		g_assert_cmpuint (lrg_world3d_get_entity_count (world), ==, 0);
		g_assert_null (sheet);
	}
}

/* A sheet that somebody holds when its thing is gone is not hit any more. */
static void
test_kept (void)
{
	LrgWorld3D                *world = lrg_world3d_new ();
	const gfloat               origin[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               size[3] = { 1.0f, 1.0f, 0.14f };
	const gdouble              at[2] = { 0.1, 0.1 };
	const gdouble              way[3] = { 0.0, 0.0, -1.0 };
	g_autoptr(LrgFailureSheet) sheet = NULL;
	LrgEntity3D               *wall;
	LrgFailureMark             mark;
	LrgLoad                    load;

	switch_on (world);
	wall = put (world, "Wall", LRG_PRIMITIVE_CUBE, origin, size, "plaster 12 mm, brick");
	run (world, 1);
	sheet = g_object_ref (lrg_failure_component_get_sheet (panel_of (wall)));
	g_object_unref (world);
	bullet (&load, 360.0);
	g_assert_false (lrg_failure_sheet_strike (sheet, &load, at, way, &mark));
	g_assert_cmpfloat (mark.speed_out, ==, load.speed);
	g_assert_cmpuint (lrg_failure_sheet_get_n_scars (sheet), ==, 0);
	/* it can be looked at */
	lrg_mesh_data_free (lrg_failure_sheet_make_mesh (sheet, 1.0));
}

/* No file is read again and again because nothing can be made of it. */
static void
test_barren (void)
{
	static const gchar *const texts[2] = {
		"v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\n# 1 2 3\n# 1 2 4\n# 1 3 4\n# 2 3 4\n",
		"v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n"
	};
	g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)              thing = lrg_entity3d_new_with_name ("Rock");
	g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgFailureComponent)      panel = lrg_failure_component_new ("concrete");
	g_autofree gchar                   *dir = g_dir_make_tmp ("failure-XXXXXX", NULL);
	g_autofree gchar                   *file = g_build_filename (dir, "rock.obj", NULL);
	struct utimbuf                      then = { 1000000000, 1000000000 };

	g_assert_cmpuint (strlen (texts[0]), ==, strlen (texts[1]));
	switch_on (world);
	g_assert_true (g_file_set_contents (file, texts[0], -1, NULL));
	g_assert_cmpint (g_utime (file, &then), ==, 0);
	lrg_mesh_renderer_component_set_mesh_asset (looks, file);
	lrg_entity3d_add_component (thing, LRG_COMPONENT (looks));
	lrg_entity3d_add_component (thing, LRG_COMPONENT (panel));
	lrg_world3d_add_entity (world, thing);
	run (world, 2);
	g_assert_null (lrg_failure_component_get_sheet (panel));
	/* it looks as it did: nobody reads it */
	g_assert_true (g_file_set_contents (file, texts[1], -1, NULL));
	g_assert_cmpint (g_utime (file, &then), ==, 0);
	run (world, 2);
	g_assert_null (lrg_failure_component_get_sheet (panel));
	/* it was changed */
	then.modtime++;
	g_assert_cmpint (g_utime (file, &then), ==, 0);
	run (world, 2);
	g_assert_nonnull (lrg_failure_component_get_sheet (panel));
	(void) g_unlink (file);
	(void) g_rmdir (dir);
}

/* More layers than a sheet has: those in front break by themselves, and it is said once. */
static void
test_many_layers (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(GString)    made = g_string_new ("pine 1 mm");
	const gfloat          origin[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat          size[3] = { 1.0f, 1.0f, 0.04f };
	LrgFailureSheet      *sheet;
	LrgEntity3D          *board;
	gdouble               all = 0.0;
	guint                 i;

	for (i = 1; i < 40; i++)
		g_string_append (made, i % 2u == 0 ? ", pine 1 mm" : ", mild-steel 1 mm");
	switch_on (world);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Board has 40 layers*");
	board = put (world, "Board", LRG_PRIMITIVE_CUBE, origin, size, made->str);
	run (world, 3);
	g_test_assert_expected_messages ();
	sheet = lrg_failure_component_get_sheet (panel_of (board));
	g_assert_nonnull (sheet);
	g_assert_cmpuint (lrg_failure_sheet_get_n_layers (sheet), ==, 32);
	lrg_failure_sheet_get_size (sheet, NULL, NULL, &all);
	g_assert_cmpfloat_with_epsilon (all, 0.04, 1e-6);
}

/* Pieces with a body that fall off the world are taken out; those that lie somewhere stay. */
static void
test_falls_off (void)
{
	guint floor;

	for (floor = 0; floor < 2; floor++)
	{
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(GPtrArray)  before = NULL;
		g_autoptr(GPtrArray)  after = NULL;
		const gfloat          origin[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat          size[3] = { 1.0f, 1.0f, 0.006f };
		const gfloat          at[3] = { 0.0f, 0.0f, 0.003f };
		const gfloat          way[3] = { 0.0f, 0.0f, -1.0f };
		LrgEntity3D          *pane;
		LrgLoad               ball;

		switch_on (world);
		pane = put (world, "Pane", LRG_PRIMITIVE_CUBE, origin, size, "window-glass");
		if (floor == 1)
		{
			g_autoptr(LrgEntity3D)            ground = lrg_entity3d_new_with_name ("Ground");
			g_autoptr(LrgColliderComponent3D) box = lrg_collider_component3d_new_box (50.0f, 0.5f, 50.0f);
			const gfloat                      low[3] = { 0.0f, -1.5f, 0.0f };

			lrg_entity3d_set_position (ground, low);
			lrg_entity3d_add_component (ground, LRG_COMPONENT (box));
			lrg_world3d_add_entity (world, ground);
		}
		run (world, 2);
		lrg_load_init (&ball, LRG_LOAD_BLOW);
		ball.mass = 1.0;
		ball.diameter = 0.1;
		ball.speed = 15.0;
		g_assert_true (lrg_failure_component_strike (panel_of (pane), &ball, at, way, NULL));
		run (world, 5);
		before = lrg_world3d_find_with_component (world, LRG_TYPE_RIGID_BODY_COMPONENT);
		g_assert_cmpuint (before->len, >, 0);
		/* 1000 m take 14.3 s */
		run (world, 1000);
		after = lrg_world3d_find_with_component (world, LRG_TYPE_RIGID_BODY_COMPONENT);
		g_assert_cmpuint (after->len, ==, floor == 1 ? before->len : 0);
	}
}

/* What holds a panel's air is as it was when the panel goes. */
static void
test_shut (void)
{
	g_autoptr(LrgWorld3D)          world = lrg_world3d_new ();
	g_autoptr(LrgAirMaterial)      material = NULL;
	g_autoptr(LrgFailureComponent) panel = NULL;
	const gfloat                   origin[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                   size[3] = { 1.0f, 1.0f, 0.001f };
	const gfloat                   at[3] = { 0.0f, 0.0f, 0.0005f };
	const gfloat                   way[3] = { 0.0f, 0.0f, -1.0f };
	LrgEntity3D                   *pane;
	LrgAirSurfaceComponent        *surface;
	LrgLoad                        load;
	gfloat                         tight;

	switch_on (world);
	pane = put (world, "Pane", LRG_PRIMITIVE_CUBE, origin, size, "mild-steel");
	panel = g_object_ref (panel_of (pane));
	run (world, 2);
	surface = LRG_AIR_SURFACE_COMPONENT (lrg_entity3d_get_component (pane, LRG_TYPE_AIR_SURFACE_COMPONENT));
	material = lrg_air_surface_component_ref_material (surface);
	tight = lrg_air_material_get_leakage (material);
	bullet (&load, 360.0);
	g_assert_true (lrg_failure_component_strike (panel, &load, at, way, NULL));
	run (world, 3);
	g_clear_object (&material);
	material = lrg_air_surface_component_ref_material (surface);
	g_assert_cmpfloat (lrg_air_material_get_leakage (material), >, tight);
	(void) lrg_entity3d_remove_component (pane, LRG_COMPONENT (panel));
	g_clear_object (&material);
	material = lrg_air_surface_component_ref_material (surface);
	g_assert_cmpfloat (lrg_air_material_get_leakage (material), ==, tight);
}

/* A board whose grain is turned after it was drawn looks like one that was never drawn
 * before: nothing of the old one is left in it. */
static void
test_turned (void)
{
	const gfloat     origin[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat     size[3] = { 1.0f, 1.0f, 0.02f };
	const gfloat     at[2][3] = { { -0.1f, 0.05f, 0.01f }, { 0.25f, -0.2f, 0.01f } };
	const gfloat     way[3] = { 0.0f, 0.0f, -1.0f };
	LrgMeshData     *meshes[2];
	guint            i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		LrgEntity3D          *board;
		LrgLoad               load;

		switch_on (world);
		board = put (world, "Board", LRG_PRIMITIVE_CUBE, origin, size, "pine");
		run (world, 2);
		bullet (&load, 360.0);
		g_assert_true (lrg_failure_component_strike (panel_of (board), &load, at[0], way, NULL));
		if (i == 0)
			run (world, 2);
		g_object_set (panel_of (board), "grain", 60.0, NULL);
		g_assert_true (lrg_failure_component_strike (panel_of (board), &load, at[1], way, NULL));
		run (world, 2);
		meshes[i] = lrg_mesh_data_copy (lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (board, LRG_TYPE_MESH_RENDERER_COMPONENT))));
	}
	{
		gsize         n[2];
		const gfloat *p[2];

		p[0] = lrg_mesh_data_get_positions (meshes[0], &n[0]);
		p[1] = lrg_mesh_data_get_positions (meshes[1], &n[1]);
		g_assert_cmpmem (p[0], n[0] * sizeof (gfloat), p[1], n[1] * sizeof (gfloat));
	}
	lrg_mesh_data_free (meshes[0]);
	lrg_mesh_data_free (meshes[1]);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/failure-shapes/layers", test_layers);
	g_test_add_func ("/failure-shapes/words", test_words);
	g_test_add_func ("/failure-shapes/shapes", test_shapes);
	g_test_add_func ("/failure-shapes/things", test_things);
	g_test_add_func ("/failure-shapes/lighter", test_lighter);
	g_test_add_func ("/failure-shapes/blocks", test_blocks);
	g_test_add_func ("/failure-shapes/others", test_others);
	g_test_add_func ("/failure-shapes/sound", test_sound);
	g_test_add_func ("/failure-shapes/gas", test_gas);
	g_test_add_func ("/failure-shapes/smoke", test_smoke);
	g_test_add_func ("/failure-shapes/water", test_water);
	g_test_add_func ("/failure-shapes/taken", test_taken);
	g_test_add_func ("/failure-shapes/kept", test_kept);
	g_test_add_func ("/failure-shapes/barren", test_barren);
	g_test_add_func ("/failure-shapes/many-layers", test_many_layers);
	g_test_add_func ("/failure-shapes/falls-off", test_falls_off);
	g_test_add_func ("/failure-shapes/shut", test_shut);
	g_test_add_func ("/failure-shapes/turned", test_turned);
	return g_test_run ();
}
