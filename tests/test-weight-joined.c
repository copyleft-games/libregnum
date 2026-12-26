/* test-weight-joined.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A level alone, without a line of code: cloth, boards, vehicles, pieces, bodies of
 * people and ropes weigh what the file says they are made of, once weight is on, and
 * go on as before while it is off.
 */

#include <glib/gstdio.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G    9.81
#define STEP (1.0f / 60.0f)

#define near(a, b, room) g_assert_cmpfloat (fabs ((gdouble) (a) - (gdouble) (b)), <=, (room))

typedef struct
{
	LrgWorld3D *world;
	LrgLevel   *level;
	gchar      *dir;
} Place;

static void
leave (Place *place)
{
	g_autofree gchar *path = g_build_filename (place->dir, "place.rlevel", NULL);

	g_clear_object (&place->world);
	g_clear_object (&place->level);
	g_unlink (path);
	g_rmdir (place->dir);
	g_free (place->dir);
}

/* @head stands before the nodes: "materials: weight" switches it on */
static void
enter (Place       *place,
       const gchar *head,
       const gchar *nodes)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = g_strconcat ("type: level\nname: place\n", head, "nodes:\n", nodes, NULL);
	g_autoptr(GError) error = NULL;

	place->dir = g_dir_make_tmp ("joined-XXXXXX", NULL);
	path = g_build_filename (place->dir, "place.rlevel", NULL);
	g_assert_true (g_file_set_contents (path, text, -1, &error));
	place->world = lrg_world3d_new ();
	place->level = lrg_level_load_world3d (path, place->world, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (place->world);
}

static void
run (Place   *place,
     gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (place->world, STEP);
}

static gpointer
part (Place       *place,
      const gchar *name,
      GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (place->world, name);

	g_assert_nonnull (entity);
	return lrg_entity3d_get_component (entity, type);
}

static gdouble
mass_of (Place *place,
         guint  body)
{
	return lrg_dynamics_world_get_mass (lrg_world3d_get_physics (place->world), body);
}

static gdouble
ask (const gchar *material,
     const gchar *property)
{
	LrgSubstance *substance = lrg_substance_library_get (lrg_substance_library_get_default (), material, NULL);

	g_assert_nonnull (substance);
	return lrg_substance_ask (substance, property, 293.15, 0.0, 0.0);
}

/* --- cloth --- */

static const gchar flag[] =
	"  - name: Flag\n"
	"    transform: {location: [0, 4, 0]}\n"
	"    components:\n"
	"      - {type: cloth3d, props: {width: 1.5, height: 1.0, columns: 16, rows: 11, pin-edges: top, wind-z: 2}}\n"
	"      - {type: weight3d, props: {made-of: cotton 0.5 mm}}\n";

/* degrees by which its lower edge hangs away from below the upper one, a mean of two
 * seconds */
static gdouble
leans (Place *place)
{
	LrgCloth *cloth = lrg_cloth_component_get_cloth (part (place, "Flag", LRG_TYPE_CLOTH_COMPONENT));
	gdouble   sum = 0.0;
	guint     i;

	for (i = 0; i < 120; i++)
	{
		gfloat p[3];

		run (place, 1.0 / 60.0);
		g_assert_true (lrg_cloth_get_position (cloth, 10 * 16 + 8, p));
		sum += atan2 (p[2], 4.0 - p[1]) * 180.0 / G_PI;
	}
	return sum / 120.0;
}

/* the wind blows along its face as far as it leans: sin a / cos^2 a = 1/2 rho C v^2 / (s g) */
static gdouble
should_lean (gdouble area_mass)
{
	const gdouble by = 0.5 * 1.225 * 2.0 * 2.0 / (area_mass * G);
	gdouble       low = 0.0, high = 0.5 * G_PI;
	guint         i;

	for (i = 0; i < 60; i++)
	{
		const gdouble a = 0.5 * (low + high);

		if (sin (a) < by * cos (a) * cos (a))
			low = a;
		else
			high = a;
	}
	return low * 180.0 / G_PI;
}

static void
test_flag (void)
{
	Place         off;
	Place         on;
	LrgCloth     *cloth;
	const gdouble dry = ask ("cotton", "density") * 0.5e-3;
	gfloat        density;
	gdouble       hangs_dry;
	gdouble       hangs_wet;

	enter (&off, "", flag);
	run (&off, 0.1);
	g_object_get (lrg_cloth_component_get_cloth (part (&off, "Flag", LRG_TYPE_CLOTH_COMPONENT)), "density", &density, NULL);
	near (density, 0.25, 0.0);
	leave (&off);

	enter (&on, "materials: {weight: on}\n", flag);
	cloth = lrg_cloth_component_get_cloth (part (&on, "Flag", LRG_TYPE_CLOTH_COMPONENT));
	run (&on, 6.0);
	g_object_get (cloth, "density", &density, NULL);
	physics_check ("weight", "A flag of half a millimetre of cotton in a level", "thickness by density", "kg/m2", dry, density, 1e-5);
	hangs_dry = leans (&on);
	physics_check ("weight", "It leans in a wind of 2 m/s, dry", "m g sin a = 1/2 rho C (v cos a)2 A", "degrees", should_lean (dry), hangs_dry, 1.5);
	g_object_set (part (&on, "Flag", LRG_TYPE_WEIGHT_COMPONENT), "wetness", 1.0, NULL);
	run (&on, 6.0);
	g_object_get (cloth, "density", &density, NULL);
	physics_check ("weight", "The same flag with its own weight of rain in it", "dry by (1 + wetness)", "kg/m2", 2.0 * dry, density, 1e-5);
	/* the one it holds to is no part of what hangs free */
	near (lrg_cloth_get_total_mass (cloth), 2.0 * dry * 1.5 * (1.0 - 0.5 / 10.0), 1e-3);
	hangs_wet = leans (&on);
	physics_check ("weight", "It leans in the same wind, wet", "m g sin a = 1/2 rho C (v cos a)2 A", "degrees", should_lean (2.0 * dry), hangs_wet, 1.5);
	/* it dries */
	g_object_set (part (&on, "Flag", LRG_TYPE_WEIGHT_COMPONENT), "wetness", 0.0, NULL);
	run (&on, 6.0);
	near (leans (&on), hangs_dry, 1.0);
	/* and one switch for the thing alone */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (lrg_world3d_find_by_name (on.world, "Flag"))), "weight", LRG_SUBSTANCE_SWITCH_OFF);
	run (&on, 0.1);
	g_object_get (cloth, "density", &density, NULL);
	near (density, 0.25, 0.0);
	leave (&on);
}

/* --- boards --- */

static gchar *
board (const gchar *shelf,
       const gchar *things)
{
	return g_strdup_printf (
		"  - name: Shelf\n"
		"    transform: {location: [0, 1, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: static}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.6, half-extent-y: 0.009, half-extent-z: 0.12}}\n"
		"      - {type: weight3d, props: {made-of: pine}}\n"
		"      - {type: shelf3d, props: {%s}}\n"
		"%s", shelf, things);
}

static gchar *
block (const gchar *name,
       gdouble      x,
       gdouble      y,
       gdouble      half_x,
       gdouble      mass)
{
	gchar at[5][G_ASCII_DTOSTR_BUF_SIZE];

	/* one on an edge would fall over */
	return g_strdup_printf (
		"  - name: %s\n"
		"    transform: {location: [%s, %s, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: %s}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: %s, half-extent-y: %s, half-extent-z: 0.1}}\n",
		name, g_ascii_dtostr (at[0], sizeof at[0], x), g_ascii_dtostr (at[1], sizeof at[1], y),
		g_ascii_dtostr (at[2], sizeof at[2], mass), g_ascii_dtostr (at[3], sizeof at[3], half_x),
		g_ascii_dtostr (at[4], sizeof at[4], MIN (0.05, 2.0 * half_x)));
}

static void
test_shelf (void)
{
	const gdouble length = 1.2, breadth = 0.24, thick = 0.018;
	const gdouble inertia = breadth * thick * thick * thick / 12.0;
	const gdouble stiff = ask ("pine", "stiffness") * inertia;
	const gdouble own = ask ("pine", "density") * breadth * thick * G;        /* N/m */
	static const struct
	{
		const gchar *ends;
		const gchar *source;
		gdouble      where;
		gdouble      line;       /* w L^4 / E I by this */
		gdouble      point;      /* P L^3 / E I by this */
	} held[] = {
		{ "", "Euler and Bernoulli: 5 w L4 / 384 E I + P L3 / 48 E I", 0.0, 384.0 / 5.0, 48.0 },
		{ "ends: held", "w L4 / 384 E I + P L3 / 192 E I", 0.0, 384.0, 192.0 },
		{ "ends: one", "w L4 / 8 E I + P L3 / 3 E I", 0.595, 8.0, 3.0 }
	};
	static const gchar *const words[] = { "Pine shelf of 1.2 m on two pegs, 10 kg in its middle, sags", "The same with its ends let into the wall",
		                              "The same held at one end only, 1 kg at the other" };
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (held); i++)
	{
		const gdouble     mass = i == 2 ? 1.0 : 10.0;
		g_autofree gchar *thing = block ("Weight", held[i].where, 1.009 + 0.0101, 0.005, mass);
		g_autofree gchar *nodes = board (held[i].ends, thing);
		gdouble           reach = length;
		gfloat            p[3];
		gfloat            q[3];
		Place             place;
		gdouble           sag;

		enter (&place, "materials: {weight: on}\n", nodes);
		run (&place, 4.0);
		sag = lrg_shelf_component_get_sag (part (&place, "Shelf", LRG_TYPE_SHELF_COMPONENT));
		if (i == 2)
		{
			/* so thin a thing may have gone a step while the board swung: where it is
			 * now it stays */
			lrg_entity3d_get_world_position (lrg_world3d_find_by_name (place.world, "Weight"), p);
			run (&place, 4.0);
			lrg_entity3d_get_world_position (lrg_world3d_find_by_name (place.world, "Weight"), q);
			near (p[0], q[0], 0.001);
			reach = q[0] + 0.6;
			sag = lrg_shelf_component_get_sag (part (&place, "Shelf", LRG_TYPE_SHELF_COMPONENT));
		}
		physics_check ("weight", words[i], held[i].source, "mm",
		               1000.0 * (own * pow (length, 4.0) / (held[i].line * stiff) +
		                         mass * G * (i == 2 ? reach * reach * (3.0 * length - reach) / (6.0 * stiff) : pow (length, 3.0) / (held[i].point * stiff))),
		               1000.0 * sag, 0.02 * 1000.0 * sag);
		near (lrg_shelf_component_get_load (part (&place, "Shelf", LRG_TYPE_SHELF_COMPONENT)), mass, 0.01 * mass);
		if (i == 0)
		{
			/* what stands on it went down with it */
			lrg_entity3d_get_world_position (lrg_world3d_find_by_name (place.world, "Weight"), p);
			near (p[1], 1.009 + 0.01 - sag, 0.0015);
		}
		leave (&place);
	}
}

static void
test_shelf_breaks (void)
{
	const gdouble length = 1.2, breadth = 0.24, thick = 0.018;
	const gdouble own = ask ("pine", "density") * breadth * thick * G;
	/* it stands on its two edges, 0.12 m apart: M = P (L - 0.12) / 4 + w L^2 / 8 = strength b t^2 / 6 */
	const gdouble most = (ask ("pine", "bending-strength") * breadth * thick * thick / 6.0 - own * length * length / 8.0) * 4.0 / (length - 0.12) / G;
	const gdouble whole = ask ("pine", "density") * breadth * thick * length;
	const gdouble loads[] = { 0.95 * most, 1.05 * most };
	guint         i;

	for (i = 0; i < 2; i++)
	{
		/* let down slowly: sand that is poured onto it */
		g_autofree gchar  *nodes = board ("",
			"  - name: Weight\n"
			"    transform: {location: [0, 1.0592, 0]}\n"
			"    components:\n"
			"      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
			"      - {type: collider3d, props: {kind: box, half-extent-x: 0.06, half-extent-y: 0.05, half-extent-z: 0.1}}\n"
			"      - {type: weight3d, props: {made-of: pine}}\n");
		const gdouble      empty = ask ("pine", "density") * 0.12 * 0.1 * 0.2;
		gdouble            broke = 0.0;
		LrgShelfComponent *shelf;
		Place             place;
		guint             k;

		enter (&place, "materials: {weight: on}\n", nodes);
		shelf = part (&place, "Shelf", LRG_TYPE_SHELF_COMPONENT);
		run (&place, 1.0);
		for (k = 1; k <= 900; k++)
		{
			const gdouble poured = k < 300 ? 0.8 * k / 300.0 : 0.8 + 0.2 * (k - 300.0) / 600.0;

			g_object_set (part (&place, "Weight", LRG_TYPE_WEIGHT_COMPONENT), "load", MAX (loads[i] * poured - empty, 0.0), NULL);
			run (&place, 1.0 / 60.0);
			if (broke == 0.0 && lrg_shelf_component_is_broken (shelf))
				broke = loads[i] * poured;
		}
		run (&place, 1.5);
		g_assert_cmpint (lrg_shelf_component_is_broken (shelf), ==, i == 1);
		if (i == 0)
		{
			g_test_message ("carries %.4g of %.4g kg, strain %.4f, sag %.1f mm", lrg_shelf_component_get_load (shelf), loads[i], lrg_shelf_component_get_strain (shelf), 1000.0 * lrg_shelf_component_get_sag (shelf));
			physics_check ("weight", "Strain of that shelf under 95 % of what breaks it", "stress by strength, linear in the load", "%", 95.0, 100.0 * lrg_shelf_component_get_strain (shelf), 1.0);
		}
		else
		{
			LrgRigidBodyComponent *a = part (&place, "Shelf (first half)", LRG_TYPE_RIGID_BODY_COMPONENT);
			LrgRigidBodyComponent *b = part (&place, "Shelf (second half)", LRG_TYPE_RIGID_BODY_COMPONENT);
			gfloat                 p[3];

			physics_check ("weight", "Sand poured into a box on a pine shelf of 1.2 m by 24 cm by 18 mm breaks it at", "strength b t2 / 6 = P (L - 0.12) / 4 + w L2 / 8", "kg",
			               most, broke, 0.03 * most);
			physics_check ("weight", "The two halves of a broken shelf weigh together", "what it weighed", "kg", whole,
			               mass_of (&place, lrg_rigid_body_component_get_body_id (a)) + mass_of (&place, lrg_rigid_body_component_get_body_id (b)), 1e-4 * whole);
			lrg_entity3d_get_world_position (lrg_world3d_find_by_name (place.world, "Weight"), p);
			g_assert_cmpfloat (p[1], <, 0.5);
			/* it can be put back */
			lrg_shelf_component_restore (shelf);
			run (&place, 0.2);
			g_assert_false (lrg_shelf_component_is_broken (shelf));
			g_assert_null (lrg_world3d_find_by_name (place.world, "Shelf (first half)"));
			g_assert_true (lrg_rigid_body_component_get_body_id (part (&place, "Shelf", LRG_TYPE_RIGID_BODY_COMPONENT)) != LRG_PHYSICS_NO_BODY);
		}
		leave (&place);
	}
	{
		/* a tenth of that breaks it when it falls from high enough: P (1 + sqrt (1 + 2 h / d)) */
		const gdouble stiff = ask ("pine", "stiffness") * breadth * thick * thick * thick / 12.0;
		const gdouble mass = 0.1 * most;
		const gdouble gives = mass * G * pow (length, 3.0) / (48.0 * stiff);
		const gdouble high = 0.5 * gives * (9.0 * 9.0 - 1.0);
		const gdouble tries[] = { 0.8, 1.2 };
		g_autofree gchar *thing = NULL;
		g_autofree gchar *nodes = NULL;
		Place             place;

		for (i = 0; i < 2; i++)
		{
			g_autofree gchar *falls = block ("Weight", 0.0, 1.009 + 0.05 + tries[i] * high, 0.06, mass);
			g_autofree gchar *all = board ("", falls);

			enter (&place, "materials: {weight: on}\n", all);
			run (&place, 1.5);
			g_test_message ("%.1f kg from %.0f mm: %s", mass, 1000.0 * tries[i] * high,
			                lrg_shelf_component_is_broken (part (&place, "Shelf", LRG_TYPE_SHELF_COMPONENT)) ? "breaks" : "holds");
			g_assert_cmpint (lrg_shelf_component_is_broken (part (&place, "Shelf", LRG_TYPE_SHELF_COMPONENT)), ==, i == 1);
			leave (&place);
		}
		thing = block ("Weight", 0.0, 1.009 + 0.0502, 0.06, 1.2 * most);
		nodes = board ("", thing);
		/* nothing of it while weight is off */
		enter (&place, "", nodes);
		run (&place, 2.0);
		g_assert_false (lrg_shelf_component_is_broken (part (&place, "Shelf", LRG_TYPE_SHELF_COMPONENT)));
		near (lrg_shelf_component_get_sag (part (&place, "Shelf", LRG_TYPE_SHELF_COMPONENT)), 0.0, 0.0);
		leave (&place);
	}
}

static LrgShelfComponent *
plank (LrgWorld3D *world)
{
	g_autoptr(LrgEntity3D)              board = lrg_entity3d_new_with_name ("Plank");
	g_autoptr(LrgShelfComponent)        shelf = lrg_shelf_component_new ();
	g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgColliderComponent3D)   box = lrg_collider_component3d_new_box (0.5f, 0.01f, 0.15f);

	lrg_mesh_renderer_component_set_size (looks, 1.0f, 0.02f, 0.3f);
	lrg_entity3d_add_component (board, LRG_COMPONENT (looks));
	lrg_entity3d_add_component (board, LRG_COMPONENT (box));
	lrg_entity3d_add_component (board, LRG_COMPONENT (shelf));
	lrg_world3d_add_entity (world, board);
	return shelf;
}

/* A shelf that broke is broken again where a save is read before the level runs; and it is
 * put back also when something of it went meanwhile. */
static void
test_shelf_kept (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgWorld3D)     next = lrg_world3d_new ();
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) again = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) back = NULL;
	g_autofree gchar         *yaml = NULL;
	g_autofree gchar         *twice = NULL;
	g_autoptr(GError)         error = NULL;
	LrgShelfComponent        *shelf = plank (world);
	LrgShelfComponent        *read = plank (next);
	LrgComponent             *looks;

	lrg_world3d_ensure_physics (world);
	lrg_world3d_step (world, STEP);
	g_assert_true (lrg_shelf_component_break (shelf, 0.3));
	lrg_save_context_begin_section (context, "shelf");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (shelf), context, &error));
	lrg_save_context_end_section (context);
	yaml = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);

	/* nothing runs there yet */
	g_assert_null (lrg_world3d_get_physics (next));
	back = lrg_save_context_new_for_load (yaml, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (back, "shelf"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (read), back, &error));
	lrg_save_context_leave_section (back);
	/* saved at once it is the same */
	lrg_save_context_begin_section (again, "shelf");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (read), again, &error));
	lrg_save_context_end_section (again);
	twice = lrg_save_context_to_string (again, &error);
	g_assert_nonnull (strstr (twice, "broken-at"));
	lrg_world3d_step (next, STEP);
	g_assert_true (lrg_shelf_component_is_broken (read));
	g_assert_nonnull (lrg_world3d_find_by_name (next, "Plank (first half)"));

	/* what it switched off goes */
	looks = lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (shelf)), LRG_TYPE_MESH_RENDERER_COMPONENT);
	g_assert_false (lrg_component_get_enabled (looks));
	g_object_add_weak_pointer (G_OBJECT (looks), (gpointer *) &looks);
	(void) lrg_entity3d_remove_component (lrg_component_get_entity (LRG_COMPONENT (shelf)), looks);
	g_assert_null (looks);
	lrg_shelf_component_restore (shelf);
	g_assert_false (lrg_shelf_component_is_broken (shelf));
	g_assert_null (lrg_world3d_find_by_name (world, "Plank (first half)"));
	/* and one that left the level and comes back takes its halves with it */
	g_assert_true (lrg_shelf_component_break (shelf, 0.5));
	{
		g_autoptr(LrgEntity3D) board = g_object_ref (lrg_component_get_entity (LRG_COMPONENT (shelf)));

		(void) lrg_world3d_remove_entity (world, board);
		lrg_world3d_add_entity (world, board);
		lrg_shelf_component_restore (shelf);
		g_assert_null (lrg_world3d_find_by_name (world, "Plank (first half)"));
	}
}

/* --- vehicles --- */

/* m it takes to stop from 10 m/s */
static gdouble
stops_in (const gchar *head,
          const gchar *things,
          gdouble     *out_load,
          gdouble     *out_mass)
{
	g_autofree gchar *nodes = g_strconcat (
		"  - name: Truck\n"
		"    transform: {location: [0, 1, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: kinematic, friction: 1}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 1, half-extent-y: 0.1, half-extent-z: 2}}\n"
		"      - {type: weight3d, props: {made-of: mild-steel 100 mm}}\n"
		"      - {type: vehicle3d, props: {acceleration: 3, braking: 5, max-speed: 10}}\n", things, NULL);
	LrgVehicleComponent *truck;
	Place                place;
	gfloat               p[3];
	gfloat               speed = 10.0f;
	gdouble              from;
	guint                i;

	enter (&place, head, nodes);
	truck = part (&place, "Truck", LRG_TYPE_VEHICLE_COMPONENT);
	run (&place, 1.0);
	g_object_set (truck, "throttle", 1.0f, NULL);
	run (&place, 25.0);
	near (lrg_vehicle_get_speed (lrg_vehicle_component_get_vehicle (truck)), 10.0, 1e-3);
	*out_load = lrg_vehicle_component_get_load (truck);
	*out_mass = lrg_vehicle_get_mass (lrg_vehicle_component_get_vehicle (truck));
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (place.world, "Truck"), p);
	from = p[2];
	g_object_set (truck, "throttle", 0.0f, "brake", 1.0f, NULL);
	for (i = 0; i < 3000 && speed > 0.05f; i++)
	{
		run (&place, 1.0 / 60.0);
		g_object_get (truck, "speed", &speed, NULL);
	}
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (place.world, "Truck"), p);
	leave (&place);
	return p[2] - from;
}

static void
test_truck (void)
{
	static const gchar crate[] =
		"  - name: Crate\n"
		"    transform: {location: [0, 1.605, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: dynamic, friction: 1}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.8, half-extent-y: 0.5, half-extent-z: 1.5}}\n"
		"      - {type: weight3d, props: {made-of: pine 20 mm, filling: sand, filling-kind: fixed, filling-level: 0.5}}\n";
	gdouble own = 2.0 * 0.2 * 4.0 * 7850.0;
	gdouble load[3];
	gdouble mass[3];
	gdouble way[3];

	way[0] = stops_in ("materials: {weight: on}\n", "", &load[0], &mass[0]);
	way[1] = stops_in ("materials: {weight: on}\n", crate, &load[1], &mass[1]);
	way[2] = stops_in ("", crate, &load[2], &mass[2]);
	near (mass[0], own, 1e-3 * own);
	near (load[0], 0.0, 1e-6);
	near (load[2], 0.0, 0.0);
	near (mass[2], 1200.0, 0.0);
	{
		const gdouble pine = ask ("pine", "density") * (1.6 * 1.0 * 3.0 - 1.56 * 0.96 * 2.96);
		const gdouble sand = ask ("sand", "density") * 0.5 * 1.56 * 0.96 * 2.96;

		physics_check ("weight", "A crate half full of sand on the bed of a truck in a level", "volume by density", "kg", pine + sand, load[1], 0.02 * (pine + sand));
		physics_check ("weight", "That truck takes longer to stop from 10 m/s, times the way of the empty one", "the same brakes stop more: (m + load) / m", "",
		               (own + pine + sand) / own, way[1] / way[0], 0.03);
	}
	/* off: it stops as ever */
	g_assert_cmpfloat (way[2], <, 1.2 * way[0]);
}

/* --- pieces --- */

static void
test_pieces (void)
{
	static const gchar vase[] =
		"  - name: Block\n"
		"    transform: {location: [0, 10, 0]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.4, size_y: 0.3, size_z: 0.2}}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: dynamic, linear-damping: 0, angular-damping: 0}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.2, half-extent-y: 0.15, half-extent-z: 0.1}}\n"
		"      - {type: weight3d, props: {made-of: granite, wetness: 0.002}}\n"
		"      - {type: destructible3d, props: {chunk-count: 9}}\n";
	const gdouble whole = ask ("granite", "density") * 0.4 * 0.3 * 0.2 * 1.002;
	const gfloat  v[3] = { 3.0f, 1.0f, -2.0f }, w[3] = { 1.0f, 4.0f, -2.0f };
	guint         on;

	for (on = 0; on < 2; on++)
	{
		LrgDestructibleComponent *pieces;
		LrgDynamicsWorld         *physics;
		LrgRigidBodyComponent    *body;
		Place                     place;
		gfloat                    was[3], spun[3], before[3] = { 0 }, after[3] = { 0 }, turned[3] = { 0 }, center[3];
		gdouble                   sum = 0.0;
		guint                     i, k;

		enter (&place, on ? "materials: {weight: on}\n" : "", vase);
		physics = lrg_world3d_get_physics (place.world);
		body = part (&place, "Block", LRG_TYPE_RIGID_BODY_COMPONENT);
		pieces = part (&place, "Block", LRG_TYPE_DESTRUCTIBLE_COMPONENT);
		run (&place, 0.05);
		lrg_rigid_body_component_set_linear_velocity (body, v);
		lrg_rigid_body_component_set_angular_velocity (body, w);
		run (&place, 0.05);
		lrg_dynamics_world_get_linear_velocity (physics, lrg_rigid_body_component_get_body_id (body), was, NULL);
		lrg_dynamics_world_get_angular_velocity (physics, lrg_rigid_body_component_get_body_id (body), spun, NULL);
		lrg_dynamics_world_get_center_of_mass (physics, lrg_rigid_body_component_get_body_id (body), center, NULL);
		for (k = 0; k < 3; k++)
			before[k] = (gfloat) (whole * was[k]);
		g_assert_true (lrg_destructible_component_fracture (pieces, NULL, NULL, NULL));
		g_assert_cmpuint (lrg_destructible_component_get_chunk_count (pieces), ==, 9);
		for (i = 0; i < 9; i++)
		{
			const guint   id = lrg_destructible_component_get_chunk_body (pieces, i);
			const gdouble m = lrg_dynamics_world_get_mass (physics, id);
			gfloat        u[3], at[3];

			lrg_dynamics_world_get_linear_velocity (physics, id, u, NULL);
			lrg_dynamics_world_get_center_of_mass (physics, id, at, NULL);
			sum += m;
			for (k = 0; k < 3; k++)
				after[k] += (gfloat) (m * u[k]);
			for (k = 0; k < 3; k++)
				turned[k] += (gfloat) (m * ((at[(k + 1) % 3] - center[(k + 1) % 3]) * (u[(k + 2) % 3] - was[(k + 2) % 3]) -
				                            (at[(k + 2) % 3] - center[(k + 2) % 3]) * (u[(k + 1) % 3] - was[(k + 1) % 3])));
		}
		if (on)
		{
			physics_check ("weight", "Nine pieces of a block of wet granite weigh together", "what it weighed", "kg", whole, sum, 2e-3 * whole);
			physics_check ("weight", "They fly on with the momentum it had, across", "Newton's first law", "kg m/s", before[0], after[0], 5e-3 * before[0]);
			for (k = 0; k < 3; k++)
				near (after[k], before[k], 0.005 * whole * 4.0);
			g_assert_cmpfloat (turned[1], >, 0.0);
		}
		else
		{
			/* as ever: the density of the component, and they begin at rest */
			near (sum, 24.0, 0.05);
			near (after[0], 0.0, 1e-3);
		}
		leave (&place);
	}
}

static gdouble
standing (LrgDestructibleMesh *mesh)
{
	LrgStressSolver *solver = lrg_destructible_mesh_get_stress_solver (mesh);
	gdouble          sum = 0.0;
	guint            i;

	for (i = 0; i < lrg_destructible_mesh_get_chunk_count (mesh); i++)
		if (lrg_destructible_mesh_get_chunk_state (mesh, i) == LRG_DESTRUCTION_CHUNK_ATTACHED)
			sum += lrg_stress_solver_get_node_mass (solver, i);
	return sum;
}

static void
test_wall (void)
{
	static const gchar wall[] =
		"  - name: Wall\n"
		"    transform: {location: [0, 1, 0]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 2, size_y: 2, size_z: 0.3}}\n"
		"    components:\n"
		"      - {type: weight3d, props: {made-of: brick}}\n"
		"      - {type: destructible-mesh3d, props: {material: brick, chunk-count: 24}}\n"
		"  - name: Safe\n"
		"    transform: {location: [0, 2.255, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 300}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.25, half-extent-y: 0.25, half-extent-z: 0.14}}\n";
	const gdouble        whole = ask ("brick", "density") * 2.0 * 2.0 * 0.3;
	LrgDestructibleMesh *mesh;
	LrgDamageEvent      *blow;
	LrgDestructionWorld *destruction;
	LrgDynamicsWorld    *physics;
	const gdouble        at[3] = { 0.8, 1.8, 0.0 };
	const gdouble        way[3] = { 0.0, 0.0, 1.0 };
	Place                place;
	gdouble              rest;
	gdouble              fell = 0.0;
	guint                i;
	guint                n = 0;

	enter (&place, "materials: {weight: on}\n", wall);
	run (&place, 3.0);
	mesh = lrg_destructible_mesh_component_get_destructible (part (&place, "Wall", LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT));
	g_assert_nonnull (mesh);
	physics_check ("weight", "The stress in a brick wall of a level counts it and the safe on it", "volume by density + 300 kg", "kg", whole + 300.0, standing (mesh), 0.02 * whole);
	/* rain */
	g_object_set (part (&place, "Wall", LRG_TYPE_WEIGHT_COMPONENT), "wetness", 0.1, NULL);
	run (&place, 1.0);
	near (standing (mesh), 1.1 * whole + 300.0, 0.02 * whole);
	/* a corner is knocked off: what is left is lighter by what fell */
	destruction = lrg_world3d_get_destruction (place.world);
	physics = lrg_world3d_get_physics (place.world);
	blow = lrg_damage_event_new_impact (at, way, 3000.0, 20.0, 0.4);
	g_assert_nonnull (blow);
	g_assert_true (lrg_destruction_world_queue_damage (destruction, blow, NULL));
	lrg_damage_event_free (blow);
	run (&place, 0.2);
	for (i = 0; i < lrg_destructible_mesh_get_chunk_count (mesh); i++)
		if (lrg_destructible_mesh_get_chunk_state (mesh, i) != LRG_DESTRUCTION_CHUNK_ATTACHED)
			n++;
	g_assert_cmpuint (n, >, 0);
	g_assert_cmpuint (n, <, 24);
	rest = standing (mesh);
	for (i = 0; i < lrg_destructible_mesh_get_chunk_count (mesh); i++)
		if (lrg_destructible_mesh_get_chunk_state (mesh, i) != LRG_DESTRUCTION_CHUNK_ATTACHED)
			fell += lrg_fracture_chunk_get_volume (lrg_destructible_mesh_get_chunk (mesh, i, NULL)) * ask ("brick", "density") * 1.1;
	g_test_message ("%u chunks of %.1f kg off; %.1f kg stand", n, fell, rest);
	g_assert_cmpfloat (rest + fell, >, 1.1 * whole - 0.02 * whole);
	g_assert_cmpfloat (rest, <, 1.1 * whole + 300.0 - fell + 0.03 * whole);
	(void) physics;
	leave (&place);
}

/* --- people --- */

static void
put_node (GString      *nodes,
          const gchar  *name,
          gdouble       x,
          gdouble       y,
          const gchar  *children)
{
	gchar a[2][G_ASCII_DTOSTR_BUF_SIZE];

	g_string_append_printf (nodes, "%s{\"name\":\"%s\",\"translation\":[%s,%s,0]%s%s%s}", nodes->len > 0 ? "," : "", name,
	                        g_ascii_dtostr (a[0], sizeof a[0], x), g_ascii_dtostr (a[1], sizeof a[1], y), children != NULL ? ",\"children\":[" : "",
	                        children != NULL ? children : "", children != NULL ? "]" : "");
}

static void
test_person (void)
{
	g_autoptr(GString) bones = g_string_new (NULL);
	g_autofree gchar  *dir = g_dir_make_tmp ("person-XXXXXX", NULL);
	g_autofree gchar  *path = g_build_filename (dir, "person.gltf", NULL);
	g_autofree gchar  *gltf = NULL;
	g_autofree gchar  *nodes = NULL;
	g_autoptr(GError)  error = NULL;
	guint              on;

	put_node (bones, "Hips", 0, 1.0, "1,3,6");
	put_node (bones, "Spine", 0, 0.2, "2,9,12");
	put_node (bones, "Head", 0, 0.4, NULL);
	put_node (bones, "LeftUpLeg", 0.1, 0, "4");
	put_node (bones, "LeftLeg", 0, -0.45, "5");
	put_node (bones, "LeftFoot", 0, -0.45, NULL);
	put_node (bones, "RightUpLeg", -0.1, 0, "7");
	put_node (bones, "RightLeg", 0, -0.45, "8");
	put_node (bones, "RightFoot", 0, -0.45, NULL);
	put_node (bones, "LeftArm", 0.2, 0.3, "10");
	put_node (bones, "LeftForeArm", 0.3, 0, "11");
	put_node (bones, "LeftHand", 0.25, 0, NULL);
	put_node (bones, "RightArm", -0.2, 0.3, "13");
	put_node (bones, "RightForeArm", -0.3, 0, "14");
	put_node (bones, "RightHand", -0.25, 0, NULL);
	gltf = g_strdup_printf ("{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[%s],"
	                        "\"skins\":[{\"joints\":[0,1,2,3,4,5,6,7,8,9,10,11,12,13,14]}]}", bones->str);
	g_assert_true (g_file_set_contents (path, gltf, -1, &error));
	nodes = g_strdup_printf ("  - name: Person\n"
	                         "    transform: {location: [0, 5, 0]}\n"
	                         "    components:\n"
	                         "      - {type: ragdoll3d, props: {skeleton-path: \"%s\", body-mass: 80, female: 0}}\n", path);
	for (on = 0; on < 2; on++)
	{
		LrgRagdoll *ragdoll;
		Place       place;
		gdouble     sum = 0.0;
		gdouble     thigh = 0.0;
		gdouble     hand = 0.0;
		guint       i;

		enter (&place, on ? "materials: {weight: on}\n" : "", nodes);
		run (&place, 0.1);
		ragdoll = lrg_ragdoll_component_get_ragdoll (part (&place, "Person", LRG_TYPE_RAGDOLL_COMPONENT));
		g_assert_nonnull (ragdoll);
		g_assert_cmpuint (lrg_ragdoll_get_part_count (ragdoll), ==, 15);
		for (i = 0; i < 15; i++)
		{
			const gchar  *bone = lrg_physics_asset_get_part (lrg_ragdoll_get_asset (ragdoll), i)->bone;
			const gdouble m = mass_of (&place, lrg_ragdoll_get_body (ragdoll, i));

			sum += m;
			if (g_str_equal (bone, "LeftUpLeg"))
				thigh = m;
			if (g_str_equal (bone, "RightHand"))
				hand = m;
		}
		near (sum, 80.0, 1e-3);
		if (on)
		{
			physics_check ("weight", "Thigh of a man of 80 kg who falls in a level", "de Leva 1996, table 4: 14.16 %", "kg", 11.33, thigh, 0.02);
			physics_check ("weight", "His hand", "de Leva 1996, table 4: 0.61 %", "kg", 0.488, hand, 0.005);
		}
		else
			g_assert_cmpfloat (hand, >, 1.0);
		leave (&place);
	}
	g_unlink (path);
	g_rmdir (dir);
}

/* --- ropes --- */

/* links with a joint between each two hold a bucket; the top one gives way at 150 N */
static void
test_rope (void)
{
	g_autoptr(GString) nodes = g_string_new (NULL);
	Place              place;
	const gdouble      link = ask ("hemp-rope", "density") * (G_PI * 0.012 * 0.012 * 0.16 + 4.0 / 3.0 * G_PI * pow (0.012, 3.0));
	gdouble            sum = 0.0;
	guint              i;
	gfloat             p[3];

	g_string_append (nodes, "  - name: Hook\n"
	                        "    guid: e2000000-0000-4000-8000-000000000000\n"
	                        "    transform: {location: [0, 3, 0]}\n"
	                        "    components:\n"
	                        "      - {type: rigid-body3d, props: {body-kind: static}}\n"
	                        "      - {type: collider3d, props: {kind: sphere, radius: 0.01}}\n");
	for (i = 0; i < 8; i++)
	{
		gchar y[G_ASCII_DTOSTR_BUF_SIZE];

		g_string_append_printf (nodes,
		                        "  - name: Link%u\n"
		                        "    guid: e2000000-0000-4000-8000-00000000000%u\n"
		                        "    transform: {location: [0, %s, 0]}\n"
		                        "    components:\n"
		                        "      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
		                        "      - {type: collider3d, props: {kind: capsule, radius: 0.012, half-height: 0.08}}\n"
		                        "      - {type: weight3d, props: {made-of: hemp-rope}}\n"
		                        "      - {type: joint3d, props: {kind: point, target-guid: e2000000-0000-4000-8000-00000000000%u, anchor-y: 0.1%s}}\n",
		                        i, i + 1u, g_ascii_dtostr (y, sizeof y, 2.9 - 0.2 * i), i, i == 0 ? ", break-force: 12" : "");
	}
	enter (&place, "materials: {weight: on}\n", nodes->str);
	run (&place, 3.0);
	for (i = 0; i < 8; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Link%u", i);

		sum += mass_of (&place, lrg_rigid_body_component_get_body_id (part (&place, name, LRG_TYPE_RIGID_BODY_COMPONENT)));
	}
	physics_check ("weight", "A hemp rope of eight links in a level", "volume by density", "kg", 8.0 * link, sum, 1e-3 * link);
	/* it holds itself while dry and gives way soaked */
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (place.world, "Link7"), p);
	near (p[1], 1.5, 0.03);
	g_assert_cmpfloat (sum * G, <, 12.0);
	for (i = 0; i < 8; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Link%u", i);

		g_object_set (part (&place, name, LRG_TYPE_WEIGHT_COMPONENT), "wetness", 14.0 / (sum * G) - 1.0, NULL);
	}
	run (&place, 1.0);
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (place.world, "Link7"), p);
	g_assert_cmpfloat (p[1], <, 0.0);
	leave (&place);
}

/* --- what a thing has been through --- */

/* Water over a tin and a cloth: a condition3d beside the weight3d
 * is enough.  What lies on it counts as much as what is in it, and makes it slippery. */
static void
test_splash (void)
{
	static const gchar things[] =
		"  - name: Block\n"
		"    transform: {location: [0, 0.1, 0]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.2, size_y: 0.2, size_z: 0.2}}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.1, half-extent-y: 0.1, half-extent-z: 0.1}}\n"
		"      - {type: weight3d, props: {made-of: mild-steel 0.5 mm}}\n"
		"      - {type: condition3d, props: {material: mild-steel, thickness: 0.2}}\n"
		"  - name: Floor\n"
		"    transform: {location: [0, -0.5, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: static}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 5, half-extent-y: 0.5, half-extent-z: 5}}\n"
		"      - {type: weight3d, props: {made-of: mild-steel}}\n"
		"  - name: Flag\n"
		"    transform: {location: [0, 4, 0]}\n"
		"    components:\n"
		"      - {type: cloth3d, props: {width: 1.5, height: 1.0, columns: 16, rows: 11, pin-edges: top}}\n"
		"      - {type: weight3d, props: {made-of: cotton 0.5 mm}}\n"
		"      - {type: condition3d, props: {material: cotton, thickness: 0.0005}}\n";
	/* a tin of half a millimetre */
	const gdouble steel = ask ("mild-steel", "density") * (0.008 - 0.199 * 0.199 * 0.199);
	const gdouble cotton = ask ("cotton", "density") * 0.5e-3;
	guint         way;

	for (way = 0; way < 2; way++)
	{
		Place                  place;
		LrgConditionComponent *block;
		LrgConditionComponent *flag_was;
		LrgTouches            *touches;
		guint                  body;
		gfloat                 density;

		enter (&place, way == 0 ? "materials: {weight: on, friction: on}\n" : "materials: {weight: on, friction: on, soaking: on}\n", things);
		run (&place, 0.2);
		block = part (&place, "Block", LRG_TYPE_CONDITION_COMPONENT);
		flag_was = part (&place, "Flag", LRG_TYPE_CONDITION_COMPONENT);
		touches = lrg_touches_get (lrg_world3d_get_physics (place.world));
		body = lrg_rigid_body_component_get_body_id (part (&place, "Block", LRG_TYPE_RIGID_BODY_COMPONENT));
		near (mass_of (&place, body), steel, 1e-3);
		near (lrg_touches_get_body (touches, body)->water, 0.0, 0.0);
		/* where nothing is remembered, what is said by hand stays */
		if (way == 0)
		{
			g_object_set (part (&place, "Flag", LRG_TYPE_WEIGHT_COMPONENT), "wetness", 0.5, NULL);
			g_assert_cmpfloat (lrg_condition_component_happen (block, "film", NULL, 0.0, 0.2), ==, 0.0);
			run (&place, 0.2);
			near (mass_of (&place, body), steel, 1e-3);
			g_object_get (lrg_cloth_component_get_cloth (part (&place, "Flag", LRG_TYPE_CLOTH_COMPONENT)), "density", &density, NULL);
			near (density, 1.5 * cotton, 1e-4);
			leave (&place);
			continue;
		}
		g_assert_cmpfloat (lrg_condition_component_happen (block, "film", NULL, 0.0, 0.05), >, 0.04);
		g_assert_cmpfloat (lrg_condition_component_happen (flag_was, "film", NULL, 0.0, 0.3), >, 0.2);
		run (&place, 1.0);
		{
			const LrgCondition *was = lrg_condition_component_get_condition (block);
			const gdouble       on_it = lrg_condition_get_added_mass (was, 0.0);

			g_assert_cmpfloat (on_it, >, 0.01);
			/* the weight follows a frame later */
			run (&place, 2.0 / 60.0);
			physics_check ("weight", "A tin that water was thrown at gains", "what stands on it (condition3d)", "kg", on_it, mass_of (&place, body) - steel, 0.005 * steel);
			g_assert_cmpfloat (lrg_touches_get_body (touches, body)->water, >, 0.2);
		}
		{
			const gdouble in_it = lrg_condition_get_added_mass (lrg_condition_component_get_condition (flag_was), 0.0);

			g_assert_cmpfloat (in_it, >, 0.1);
			run (&place, 2.0 / 60.0);
			g_object_get (lrg_cloth_component_get_cloth (part (&place, "Flag", LRG_TYPE_CLOTH_COMPONENT)), "density", &density, NULL);
			physics_check ("weight", "A flag that water was thrown at", "cotton and what is in and on it (condition3d)", "kg/m2", cotton + in_it / 1.5, density, 2e-3);
		}
		leave (&place);
	}
}

/* A name nobody knows, everywhere: things go on as they are without weight, and nothing
 * is told to weigh nothing. */
static void
test_unknown (void)
{
	static const gchar things[] =
		"  - name: Truck\n"
		"    transform: {location: [0, 1, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: kinematic}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 1, half-extent-y: 0.1, half-extent-z: 1}}\n"
		"      - {type: weight3d, props: {made-of: unobtainium}}\n"
		"      - {type: vehicle3d, props: {mass: 900}}\n"
		"  - name: Shelf\n"
		"    transform: {location: [5, 1, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: static}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.6, half-extent-y: 0.009, half-extent-z: 0.12}}\n"
		"      - {type: weight3d, props: {made-of: unobtainium}}\n"
		"      - {type: shelf3d}\n"
		"  - name: Crate\n"
		"    transform: {location: [5, 1.06, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.05, half-extent-y: 0.05, half-extent-z: 0.05}}\n"
		"      - {type: weight3d, props: {made-of: unobtainium}}\n"
		"  - name: Flag\n"
		"    transform: {location: [0, 4, 0]}\n"
		"    components:\n"
		"      - {type: cloth3d, props: {width: 1.5, height: 1.0, columns: 16, rows: 11, pin-edges: top}}\n"
		"      - {type: weight3d, props: {made-of: unobtainium 1 mm}}\n";
	Place  place;
	gfloat density;
	gfloat mass;

	enter (&place, "materials: {weight: on, friction: on, fillings: on, sinking: on}\n", things);
	run (&place, 0.5);
	mass = lrg_vehicle_get_mass (lrg_vehicle_component_get_vehicle (part (&place, "Truck", LRG_TYPE_VEHICLE_COMPONENT)));
	near (mass, 900.0, 0.0);
	near (mass_of (&place, lrg_rigid_body_component_get_body_id (part (&place, "Crate", LRG_TYPE_RIGID_BODY_COMPONENT))), 1.0, 0.0);
	near (lrg_shelf_component_get_sag (part (&place, "Shelf", LRG_TYPE_SHELF_COMPONENT)), 0.0, 0.0);
	g_assert_false (lrg_shelf_component_is_broken (part (&place, "Shelf", LRG_TYPE_SHELF_COMPONENT)));
	g_object_get (lrg_cloth_component_get_cloth (part (&place, "Flag", LRG_TYPE_CLOTH_COMPONENT)), "density", &density, NULL);
	near (density, 0.25, 0.0);
	leave (&place);
}

/* The same made in code: no level file, no names. */
static void
test_code (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgShelfComponent    *shelf = lrg_shelf_component_new ();
	LrgVehicleComponent  *truck = lrg_vehicle_component_new ();
	LrgRagdollComponent  *doll = lrg_ragdoll_component_new ();
	LrgComponent         *all[3] = { LRG_COMPONENT (shelf), LRG_COMPONENT (truck), LRG_COMPONENT (doll) };
	LrgEntity3D          *things[3];
	const gfloat          at[3][3] = { { 0, 1, 0 }, { 10, 1, 0 }, { 20, 1, 0 } };
	gdouble               sum = 0.0;
	guint                 i;

	lrg_world3d_ensure_physics (world);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "weight", LRG_SUBSTANCE_SWITCH_ON);
	for (i = 0; i < 3; i++)
	{
		things[i] = lrg_entity3d_new ();
		lrg_entity3d_set_position (things[i], at[i]);
		if (i < 2)
		{
			g_autoptr(LrgColliderComponent3D) shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "half-extent-x", 0.6f, "half-extent-y", 0.009f, "half-extent-z", 0.12f, NULL);
			g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (i == 0 ? LRG_DYNAMICS_BODY_STATIC : LRG_DYNAMICS_BODY_KINEMATIC);
			g_autoptr(LrgWeightComponent)     weight = lrg_weight_component_new ("pine");

			lrg_entity3d_add_component (things[i], LRG_COMPONENT (shape));
			lrg_entity3d_add_component (things[i], LRG_COMPONENT (body));
			lrg_entity3d_add_component (things[i], LRG_COMPONENT (weight));
		}
		lrg_entity3d_add_component (things[i], all[i]);
		g_object_unref (all[i]);
		lrg_world3d_add_entity (world, things[i]);
	}
	/* neither an asset nor a skeleton was named, and it says so */
	g_test_expect_message ("Libregnum-World3D", G_LOG_LEVEL_WARNING, "*there is no skeleton*");
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, STEP);
	g_test_assert_expected_messages ();
	g_assert_cmpfloat (lrg_shelf_component_get_strain (shelf), <, 0.05);
	g_assert_nonnull (lrg_vehicle_component_get_vehicle (truck));
	near (lrg_vehicle_component_get_load (truck), 0.0, 0.0);
	g_assert_null (lrg_ragdoll_component_get_ragdoll (doll));
	/* somebody breaks it over their knee, off its middle, and only once */
	g_assert_true (lrg_shelf_component_break (shelf, 0.7));
	g_assert_false (lrg_shelf_component_break (shelf, 0.7));
	g_assert_true (lrg_shelf_component_is_broken (shelf));
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, STEP);
	{
		g_autoptr(GPtrArray) all_bodies = lrg_world3d_find_with_component (world, LRG_TYPE_RIGID_BODY_COMPONENT);

		for (i = 0; i < all_bodies->len; i++)
		{
			LrgRigidBodyComponent *body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (g_ptr_array_index (all_bodies, i), LRG_TYPE_RIGID_BODY_COMPONENT);

			if (lrg_rigid_body_component_get_body_kind (body) == LRG_DYNAMICS_BODY_DYNAMIC)
				sum += lrg_dynamics_world_get_mass (lrg_world3d_get_physics (world), lrg_rigid_body_component_get_body_id (body));
		}
	}
	near (sum, ask ("pine", "density") * 1.2 * 0.018 * 0.24, 1e-3);
	for (i = 0; i < 3; i++)
		g_object_unref (things[i]);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/weight-joined/flag", test_flag);
	g_test_add_func ("/weight-joined/shelf", test_shelf);
	g_test_add_func ("/weight-joined/shelf-breaks", test_shelf_breaks);
	g_test_add_func ("/weight-joined/shelf-kept", test_shelf_kept);
	g_test_add_func ("/weight-joined/truck", test_truck);
	g_test_add_func ("/weight-joined/pieces", test_pieces);
	g_test_add_func ("/weight-joined/wall", test_wall);
	g_test_add_func ("/weight-joined/person", test_person);
	g_test_add_func ("/weight-joined/rope", test_rope);
	g_test_add_func ("/weight-joined/splash", test_splash);
	g_test_add_func ("/weight-joined/unknown", test_unknown);
	g_test_add_func ("/weight-joined/code", test_code);
	return g_test_run ();
}
