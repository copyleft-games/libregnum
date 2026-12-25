/* test-bond-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Air and liquid joined in levels: written as text, played, saved and loaded,
 * switched off and on, thrown away.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G   (9.81)
#define RHO (998.2)

#define WALL(name, x, y, z, sx, sy, sz) \
	"  - name: " name "\n    transform: {location: [" #x ", " #y ", " #z "]}\n" \
	"    visual: {kind: primitive, primitive: cube, params: {size_x: " #sx ", size_y: " #sy ", size_z: " #sz "}}\n"

/* Two rooms of 4 x 2.5 x 4 m, a door between them, water a metre deep in the left one. */
static const gchar level_text[] =
	"type: level\n"
	"name: bond-test\n"
	"nodes:\n"
	WALL ("Floor", 0, -0.125, 0, 8.75, 0.25, 4.5)
	WALL ("Ceiling", 0, 2.625, 0, 8.75, 0.25, 4.5)
	WALL ("North", 0, 1.25, -2.125, 8.75, 2.5, 0.25)
	WALL ("South", 0, 1.25, 2.125, 8.75, 2.5, 0.25)
	WALL ("West", -4.25, 1.25, 0, 0.25, 2.5, 4)
	WALL ("East", 4.25, 1.25, 0, 0.25, 2.5, 4)
	WALL ("Between N", 0, 1.25, -1.25, 0.25, 2.5, 1.5)
	WALL ("Between S", 0, 1.25, 1.25, 0.25, 2.5, 1.5)
	WALL ("Over The Door", 0, 2.25, 0, 0.25, 0.5, 1)
	"  - name: Door\n"
	"    transform: {location: [0, 1, 0], rotation: [0, 1.570796, 0]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 2, size_z: 0.25}}\n"
	"    components:\n"
	"      - {type: hatch3d, props: {size-x: 1, size-y: 2, size-z: 0.25}}\n"
	"  - name: Air\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: air-flow3d, props: {size-x: 12, size-y: 5, size-z: 8, temperature: 278.15}}\n"
	"  - name: Water\n"
	"    transform: {location: [0, 1.5, 0]}\n"
	"    components:\n"
	"      - {type: liquid3d, props: {size-x: 9, size-y: 4, size-z: 5}}\n"
	"  - name: Bath\n"
	"    transform: {location: [-2, 0.05, 0]}\n"
	"    components:\n"
	"      - {type: liquid-source3d, props: {fill: 0.95}}\n"
	"  - name: Bond\n"
	"    components:\n"
	"      - {type: bond3d}\n"
	"  - name: Tank\n"
	"    transform: {location: [2, 1.2, 0]}\n"
	"    components:\n"
	"      - {type: vessel3d, props: {area: 0.2, height: 0.8, fill: 0.6, open-top: true}}\n"
	"  - name: Can\n"
	"    transform: {location: [3, 0.1, 0]}\n"
	"    components:\n"
	"      - {type: vessel3d, props: {area: 0.1, height: 0.8, open-top: true}}\n"
	"  - name: Hose\n"
	"    transform: {location: [2, 1.2, 0]}\n"
	"    components:\n"
	"      - {type: pipe3d, props: {from: Tank, to: Can, to-x: 1, to-y: -1.1, diameter: 0.02}}\n"
	"  - name: Kettle\n"
	"    transform: {location: [3, 0.8, 1.5]}\n"
	"    components:\n"
	"      - {type: vessel3d, props: {area: 0.03, height: 0.2, fill: 0.15, temperature: 370, watts: 8000, open-top: true}}\n"
	"  - name: Window\n"
	"    transform: {location: [4.2, 1.4, 0], rotation: [0, -1.570796, 0]}\n"
	"    visual: {kind: primitive, primitive: cube, material: {color: [0.7, 0.8, 0.9, 0.2], roughness: 0.05}, params: {size_x: 1, size_y: 1, size_z: 0.3}}\n"
	"    components:\n"
	"      - {type: dew3d, props: {area: 1}}\n"
	"  - name: Leak\n"
	"    transform: {location: [-2, 0.1, 1]}\n"
	"    components:\n"
	"      - {type: bond-source3d, props: {what: propane, rate: 5}}\n"
	"  - name: Spill\n"
	"    transform: {location: [2, 0.1, -1.5]}\n"
	"    components:\n"
	"      - {type: bond-source3d, props: {what: petrol, mass: 0.05}}\n";

/* A lake with a bell in it that is lighter than the water its air pushes away. */
static const gchar lake_text[] =
	"type: level\n"
	"name: lake\n"
	"nodes:\n"
	"  - name: Lake\n"
	"    components:\n"
	"      - {type: water3d}\n"
	"  - name: Water\n"
	"    components:\n"
	"      - {type: liquid3d, props: {water-depth: 30}}\n"
	"  - name: Bond\n"
	"    components:\n"
	"      - {type: bond3d}\n"
	"  - name: Bell\n"
	"    transform: {location: [0, -4, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 800}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.1, half-extent-y: 0.1, half-extent-z: 0.1}}\n"
	"      - {type: vessel3d, props: {area: 1, height: 1.2, open-bottom: true}}\n";

static LrgEntity3D *
find (LrgWorld3D  *world,
      const gchar *name)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return entity;
}

static LrgWorld3D *
load (const gchar *text)
{
	g_autofree gchar    *path = g_build_filename (g_get_tmp_dir (), "lrg-test-bond-XXXXXX.rlevel", NULL);
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();
	gint                 fd = g_mkstemp (path);

	g_assert_cmpint (fd, >=, 0);
	g_close (fd, NULL);
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_assert_nonnull (level);
	g_unlink (path);
	lrg_world3d_ensure_physics (world);
	if (lrg_world3d_find_by_name (world, "Lake") != NULL)
	{
		LrgWaterComponent *lake = LRG_WATER_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Lake"), LRG_TYPE_WATER_COMPONENT));

		lrg_water_body_set_wave_count (lrg_water_component_get_body (lake), 0);
		lrg_water_component_rebuild (lake);
	}
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint n = (guint) (seconds * 60.0 + 0.5);

	while (n-- > 0)
		lrg_world3d_step (world, 1.0f / 60.0f);
}

static LrgBondVessel
state_of (LrgWorld3D  *world,
          const gchar *name)
{
	LrgBondVessel v;

	g_assert_true (lrg_vessel_component_get_state (LRG_VESSEL_COMPONENT (lrg_entity3d_get_component (find (world, name), LRG_TYPE_VESSEL_COMPONENT)), &v));
	return v;
}

static LrgBondComponent *
bond_of (LrgWorld3D *world)
{
	return LRG_BOND_COMPONENT (lrg_entity3d_get_component (find (world, "Bond"), LRG_TYPE_BOND_COMPONENT));
}

static LrgAirGas *
gas_of (LrgWorld3D *world)
{
	return lrg_air_flow_get_gas (lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world)));
}

static void
air_at (LrgWorld3D   *world,
        gfloat        x,
        LrgAirSample *out)
{
	const gfloat at[3] = { x, 2.0f, 0.0f };

	g_assert_true (lrg_air_flow_sample (lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world)), at, out));
}

static void
test_level (void)
{
	g_autoptr(LrgWorld3D) world = load (level_text);
	LrgHatchComponent    *door = LRG_HATCH_COMPONENT (lrg_entity3d_get_component (find (world, "Door"), LRG_TYPE_HATCH_COMPONENT));
	LrgPipeComponent     *hose = LRG_PIPE_COMPONENT (lrg_entity3d_get_component (find (world, "Hose"), LRG_TYPE_PIPE_COMPONENT));
	LrgDewComponent      *window = LRG_DEW_COMPONENT (lrg_entity3d_get_component (find (world, "Window"), LRG_TYPE_DEW_COMPONENT));
	LrgBondFlow           flow;
	LrgAirSample          left;
	LrgAirSample          right;
	gdouble               handle;
	gdouble               load;
	gdouble               had;

	run (world, 2.0);
	g_assert_true (lrg_bond_component_find (world) == bond_of (world));
	air_at (world, -2.0f, &left);
	air_at (world, 2.0f, &right);
	g_assert_cmpuint (left.room, !=, right.room);
	load = lrg_hatch_component_get_load (door, &handle);
	physics_check ("bond", "A shut door with a metre of water behind it", "rho g w h² / 2, and the air", "N", 0.5 * RHO * G + (left.pressure - right.pressure) * 2.0,
	               load, 0.03 * 0.5 * RHO * G + 40.0);
	g_assert_cmpfloat_with_epsilon (handle, 0.5 * fabs (load), 1e-6);
	/* the hose drains the tank into the can */
	g_assert_true (lrg_pipe_component_get_flow (hose, &flow));
	g_assert_cmpfloat (flow.liquid, >, 5e-4);
	had = state_of (world, "Tank").liquid[0] + state_of (world, "Can").liquid[0];
	run (world, 30.0);
	g_assert_cmpfloat_with_epsilon (state_of (world, "Tank").liquid[0] + state_of (world, "Can").liquid[0], had, 0.5);
	g_assert_cmpfloat (state_of (world, "Can").liquid[0], >, 20.0);
	/* a valve */
	g_object_set (hose, "open", 0.0f, NULL);
	run (world, 1.0);
	had = state_of (world, "Can").liquid[0];
	run (world, 5.0);
	g_assert_cmpfloat_with_epsilon (state_of (world, "Can").liquid[0], had, 1e-2);
	/* the leak under water is in the air over it, and only there */
	run (world, 60.0);
	air_at (world, -2.0f, &left);
	air_at (world, 2.0f, &right);
	g_assert_cmpfloat (left.content[LRG_AIR_PROPANE], >, 0.005f);
	g_assert_cmpfloat (right.content[LRG_AIR_PROPANE], <, 1e-9f);
	g_assert_cmpfloat (right.content[LRG_AIR_PETROL_VAPOUR], >, 1e-4f);
	/* and the window has steamed up */
	run (world, 120.0);
	g_test_message ("fog %.2f", lrg_dew_component_get_fog (window));
	g_assert_cmpfloat (lrg_dew_component_get_fog (window), >, 0.2f);
	{
		LrgMeshRendererComponent *mesh = LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (find (world, "Window"), LRG_TYPE_MESH_RENDERER_COMPONENT));
		GObject                  *material;
		gfloat                    alpha = 0.0f;

		lrg_world3d_update (world, 1.0f / 60.0f);
		material = lrg_mesh_renderer_component_get_material (mesh);
		if (LRG_IS_MATERIAL (material))
		{
			gfloat color[4];

			lrg_material_get_base_color (LRG_MATERIAL (material), color);
			alpha = color[3];
		}
		else
			g_object_get (mesh, "color-a", &alpha, NULL);
		g_assert_cmpfloat (alpha, >, 0.3f);
	}
}

/* The water in the left room comes through the open door, and the air changes places
 * with it. */
static void
test_door_opens (void)
{
	g_autoptr(LrgWorld3D) world = load (level_text);
	LrgHatchComponent    *door = LRG_HATCH_COMPONENT (lrg_entity3d_get_component (find (world, "Door"), LRG_TYPE_HATCH_COMPONENT));
	LrgLiquidFlow        *flow;
	LrgLiquidSample       s;
	const gfloat          right[3] = { 2.0f, 0.1f, 1.0f };
	gfloat                away[3] = { 0.0f, 20.0f, 0.0f };

	run (world, 1.0);
	lrg_entity3d_set_position (find (world, "Door"), away);
	run (world, 60.0);
	flow = lrg_liquid_component_get_flow (LRG_LIQUID_COMPONENT (lrg_entity3d_get_component (find (world, "Water"), LRG_TYPE_LIQUID_COMPONENT)));
	g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), right, &s));
	g_assert_cmpfloat_with_epsilon (s.surface, 0.5f, 0.05f);
	g_assert_cmpfloat (fabs (lrg_hatch_component_get_load (door, NULL)), <, 1.0);
}

static void
test_bell (void)
{
	g_autoptr(LrgWorld3D) world = load (lake_text);
	LrgBondVessel         v;
	gfloat                at[3];

	run (world, 90.0);
	v = state_of (world, "Bell");
	lrg_entity3d_get_world_position (find (world, "Bell"), at);
	g_test_message ("bell at %.2f, %.0f Pa", at[1], v.air.pressure);
	/* it has come up and hangs where its air carries it */
	g_assert_cmpfloat (at[1], >, -1.2f);
	physics_check ("bond", "A bell of 800 kg afloat on its air: lift", "Archimedes", "N", 800.0 * G, v.lift, 0.03 * 800.0 * G);
}

static gchar *
save (LrgWorld3D *world)
{
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(GError)         error = NULL;
	gchar                    *text;

	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (bond_of (world)), context, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	return text;
}

static void
test_save (void)
{
	g_autoptr(LrgWorld3D)     world = load (level_text);
	g_autoptr(LrgWorld3D)     other = load (level_text);
	g_autofree gchar         *text = NULL;
	g_autoptr(LrgSaveContext) context = NULL;
	g_autoptr(GError)         error = NULL;
	gdouble                   had;

	run (world, 20.0);
	text = save (world);
	had = state_of (world, "Can").liquid[0];
	context = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	/* before the first step, as a game does */
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (bond_of (other)), context, &error));
	run (other, 1.0 / 60.0);
	g_assert_cmpfloat_with_epsilon (state_of (other, "Can").liquid[0], had, 0.05);
	/* the spill is not spilled again */
	g_assert_cmpuint (lrg_bond_get_slicks (lrg_bond_component_get_bond (bond_of (other)))->len, ==,
	                  lrg_bond_get_slicks (lrg_bond_component_get_bond (bond_of (world)))->len);
}

static LrgComponent *
part_of (LrgWorld3D  *world,
         const gchar *name,
         GType        type)
{
	LrgComponent *part = lrg_entity3d_get_component (find (world, name), type);

	g_assert_nonnull (part);
	return part;
}

static void
load_save (LrgWorld3D  *world,
           const gchar *text)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_load (text, &error);

	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (bond_of (world)), context, &error));
	run (world, 1.0 / 60.0);
}

/* What was switched in a game, and what went and came again in it, is so in the next one,
 * where all is in the order of the level again. */
static void
test_save_switched (void)
{
	g_autoptr(LrgWorld3D) world = load (level_text);
	g_autoptr(LrgWorld3D) other = load (level_text);
	g_autofree gchar     *text = NULL;
	LrgComponent         *hose;
	gdouble               had[3];
	gfloat                open;
	gfloat                watts;
	gboolean              top;
	gboolean              bottom;

	run (world, 5.0);
	/* the tank becomes the last, with 0.6 m again */
	lrg_component_set_enabled (part_of (world, "Tank", LRG_TYPE_VESSEL_COMPONENT), FALSE);
	run (world, 0.1);
	lrg_component_set_enabled (part_of (world, "Tank", LRG_TYPE_VESSEL_COMPONENT), TRUE);
	run (world, 2.0);
	/* set, and saved before the next step */
	g_object_set (part_of (world, "Hose", LRG_TYPE_PIPE_COMPONENT), "open", 0.0f, "pump-pressure", 2e4f, "pump-flow", 0.001f, NULL);
	g_object_set (part_of (world, "Kettle", LRG_TYPE_VESSEL_COMPONENT), "watts", 100.0f, "open-top", FALSE, NULL);
	g_object_set (part_of (world, "Can", LRG_TYPE_VESSEL_COMPONENT), "open-bottom", TRUE, NULL);
	text = save (world);
	had[0] = state_of (world, "Tank").liquid[0];
	had[1] = state_of (world, "Can").liquid[0];
	had[2] = state_of (world, "Kettle").liquid[0];
	g_assert_cmpfloat (fabs (had[0] - had[1]), >, 20.0);
	load_save (other, text);
	g_assert_cmpfloat_with_epsilon (state_of (other, "Tank").liquid[0], had[0], 0.05);
	g_assert_cmpfloat_with_epsilon (state_of (other, "Kettle").liquid[0], had[2], 0.05);
	g_object_get (part_of (other, "Kettle", LRG_TYPE_VESSEL_COMPONENT), "watts", &watts, "open-top", &top, NULL);
	g_assert_cmpfloat (watts, ==, 100.0f);
	g_assert_false (top);
	g_object_get (part_of (other, "Can", LRG_TYPE_VESSEL_COMPONENT), "open-bottom", &bottom, NULL);
	g_assert_true (bottom);
	/* the valve is shut in the component too: another change does not open it */
	hose = part_of (other, "Hose", LRG_TYPE_PIPE_COMPONENT);
	g_object_get (hose, "open", &open, NULL);
	g_assert_cmpfloat (open, ==, 0.0f);
	g_object_get (hose, "pump-pressure", &open, NULL);
	g_assert_cmpfloat (open, ==, 2e4f);
	g_object_set (hose, "loss", 0.7f, NULL);
	run (other, 3.0);
	g_assert_cmpfloat_with_epsilon (state_of (other, "Tank").liquid[0], had[0], 0.1);
}

/* Something is missing on one side: the rest is there, and it is said what is not. */
static void
test_save_unfit (void)
{
	g_autoptr(LrgWorld3D) world = load (level_text);
	g_autoptr(LrgWorld3D) other = load (level_text);
	g_autofree gchar     *text = NULL;
	gdouble               had;

	run (world, 5.0);
	lrg_component_set_enabled (part_of (world, "Kettle", LRG_TYPE_VESSEL_COMPONENT), FALSE);
	run (world, 0.1);
	text = save (world);
	had = state_of (world, "Can").liquid[0];
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*not in both*vessel Kettle#0*");
	load_save (other, text);
	g_test_assert_expected_messages ();
	g_assert_cmpfloat_with_epsilon (state_of (other, "Can").liquid[0], had, 0.05);
	g_assert_cmpfloat (state_of (other, "Kettle").liquid[0], >, 1.0);
	/* a damaged one changes nothing, lids included */
	{
		gchar *at = strstr (text, "floors");

		g_assert_nonnull (at);
		*at = 'x';
		g_object_set (part_of (other, "Can", LRG_TYPE_VESSEL_COMPONENT), "open-top", FALSE, NULL);
		run (other, 0.1);
		had = state_of (other, "Can").liquid[0];
		g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*is damaged*");
		load_save (other, text);
		g_test_assert_expected_messages ();
		g_assert_cmpfloat_with_epsilon (state_of (other, "Can").liquid[0], had, 0.05);
	}
}

/* kg of all liquids and all gases that never change, and joules. */
static void
sum_books (LrgWorld3D *world,
           gdouble    *out)
{
	LrgBondLedger l;
	guint         i;

	lrg_bond_get_ledger (lrg_bond_component_get_bond (bond_of (world)), &l);
	out[0] = out[1] = 0.0;
	for (i = 0; i < LRG_BOND_MAX_LIQUIDS; i++)
		out[0] += l.liquid[i] + l.liquid_left[i] - l.liquid_made[i];
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		out[1] += l.gas[i] + l.gas_left[i] - l.gas_made[i];
	out[2] = l.energy + l.energy_left - l.heat - l.work;
}

/* The floors and the air go, one after the other: what they had is in the books as gone. */
static void
test_books_stay (void)
{
	g_autoptr(LrgWorld3D) world = load (level_text);
	gdouble               before[3];
	gdouble               after[3];
	guint                 k;

	/* none comes after the start */
	lrg_component_set_enabled (part_of (world, "Leak", LRG_TYPE_BOND_SOURCE_COMPONENT), FALSE);
	run (world, 3.0);
	for (k = 0; k < 2; k++)
	{
		sum_books (world, before);
		lrg_component_set_enabled (k == 0 ? part_of (world, "Water", LRG_TYPE_LIQUID_COMPONENT) : LRG_COMPONENT (lrg_air_flow_component_find (world)), FALSE);
		run (world, 1.0);
		sum_books (world, after);
		g_test_message ("%.3g kg of liquid, %.3g kg of gas, %.3g J", after[0] - before[0], after[1] - before[1], after[2] - before[2]);
		g_assert_cmpfloat_with_epsilon (after[0], before[0], 1e-5);
		g_assert_cmpfloat_with_epsilon (after[1], before[1], 1e-5);
		g_assert_cmpfloat_with_epsilon (after[2], before[2], 1e-6 * fabs (before[2]) + 1.0);
	}
}

/* Only one bond joins the air and the water of a level.  When another goes that one stays,
 * and when it goes itself the other takes over. */
static void
test_two_bonds (void)
{
	g_autoptr(LrgWorld3D)       world = load (level_text);
	g_autoptr(LrgEntity3D)      more = lrg_entity3d_new_with_name ("Another Bond");
	g_autoptr(LrgBondComponent) other = lrg_bond_component_new ();
	LrgBondComponent           *first = bond_of (world);
	LrgAirGas                  *gas;
	gdouble                     before[3];
	gdouble                     after[3];

	lrg_entity3d_add_component (more, LRG_COMPONENT (other));
	lrg_world3d_add_entity (world, more);
	run (world, 2.0);
	g_assert_true (lrg_bond_component_find (world) == first);
	gas = gas_of (world);
	lrg_component_set_enabled (part_of (world, "Leak", LRG_TYPE_BOND_SOURCE_COMPONENT), FALSE);
	sum_books (world, before);
	lrg_entity3d_remove_component (more, LRG_COMPONENT (other));
	run (world, 1.0);
	g_assert_true (gas_of (world) == gas);
	sum_books (world, after);
	g_assert_cmpfloat_with_epsilon (after[1], before[1], 1e-5);
	lrg_entity3d_add_component (more, LRG_COMPONENT (other));
	lrg_component_set_enabled (LRG_COMPONENT (first), FALSE);
	run (world, 1.0);
	g_assert_true (lrg_bond_component_find (world) == other);
	g_assert_true (gas_of (world) == gas);
	g_assert_cmpfloat (state_of (world, "Tank").liquid[0], >, 1.0);
}

/* Switched off, taken out, put in again, other levels: nothing is left over. */
static void
test_comes_and_goes (void)
{
	guint i;

	for (i = 0; i < 12; i++)
	{
		g_autoptr(LrgWorld3D) world = load (i % 3 == 2 ? lake_text : level_text);
		LrgComponent         *bond = LRG_COMPONENT (bond_of (world));

		run (world, 0.5);
		lrg_component_set_enabled (bond, FALSE);
		run (world, 0.2);
		lrg_component_set_enabled (bond, TRUE);
		run (world, 0.2);
		if (i % 3 == 0)
		{
			lrg_component_set_enabled (lrg_entity3d_get_component (find (world, "Tank"), LRG_TYPE_VESSEL_COMPONENT), FALSE);
			run (world, 0.2);
			lrg_component_set_enabled (lrg_entity3d_get_component (find (world, "Tank"), LRG_TYPE_VESSEL_COMPONENT), TRUE);
			lrg_component_set_enabled (LRG_COMPONENT (lrg_air_flow_component_find (world)), FALSE);
			run (world, 0.2);
		}
		if (i % 3 == 1)
		{
			lrg_entity3d_remove_component (find (world, "Can"), lrg_entity3d_get_component (find (world, "Can"), LRG_TYPE_VESSEL_COMPONENT));
			run (world, 0.2);
			lrg_entity3d_remove_component (find (world, "Bond"), bond);
			run (world, 0.5);
			g_assert_nonnull (gas_of (world));
		}
	}
}

/* Made by code, as a game does. */
static void
test_made (void)
{
	g_autoptr(LrgWorld3D)             world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)            entity = lrg_entity3d_new_with_name ("Tank");
	g_autoptr(LrgEntity3D)            shown = lrg_entity3d_new_with_name ("Water in it");
	g_autoptr(LrgBondComponent)       bond = lrg_bond_component_new ();
	g_autoptr(LrgVesselComponent)     tank = lrg_vessel_component_new (0.5f, 1.0f);
	g_autoptr(LrgPipeComponent)       pipe = lrg_pipe_component_new ("Tank", NULL, 0.02f);
	g_autoptr(LrgHatchComponent)      hatch = lrg_hatch_component_new (1.0f, 2.0f);
	g_autoptr(LrgDewComponent)        dew = lrg_dew_component_new (2.0f);
	g_autoptr(LrgBondSourceComponent) leak = lrg_bond_source_component_new ("crude-oil", 0.0f);
	LrgBondVessel                     v;
	LrgBondFlow                       f;
	gfloat                            scale[3];

	g_assert_false (lrg_vessel_component_get_state (tank, &v));
	g_assert_false (lrg_pipe_component_get_flow (pipe, &f));
	g_object_set (tank, "fill", 0.5f, "open-top", TRUE, "shows", "Water in it", NULL);
	g_object_set (pipe, "to-x", 3.0f, "to-y", -1.0f, NULL);
	g_object_set (leak, "mass", 5.0f, "lit", TRUE, "flames", "Water in it", NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (bond));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (tank));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (pipe));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (hatch));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (dew));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (leak));
	lrg_world3d_add_entity (world, entity);
	lrg_world3d_add_entity (world, shown);
	run (world, 5.0);
	lrg_world3d_update (world, 1.0f / 60.0f);
	g_assert_true (lrg_vessel_component_get_state (tank, &v));
	g_assert_true (lrg_pipe_component_get_flow (pipe, &f));
	g_assert_cmpfloat (f.liquid, >, 1e-4);
	g_assert_cmpfloat (v.liquid[0], <, 249.0);
	lrg_entity3d_get_scale (shown, scale);
	g_assert_cmpfloat_with_epsilon (scale[1], v.surface - v.position[1], 0.01);
	g_assert_cmpfloat (lrg_dew_component_get_fog (dew), ==, 0.0f);
	g_assert_cmpfloat (fabs (lrg_hatch_component_get_load (hatch, NULL)), <, 1e-3);
	g_assert_cmpuint (lrg_bond_get_slicks (lrg_bond_component_get_bond (bond))->len, ==, 1);
	g_assert_cmpfloat (g_array_index (lrg_bond_get_slicks (lrg_bond_component_get_bond (bond)), LrgBondSlick, 0).fire, >, 1e4);
	g_object_set (pipe, "diameter", 100.0f, "open", 0.5f, NULL);
	run (world, 1.0);
	g_assert_true (lrg_pipe_component_get_flow (pipe, &f));
	g_assert_true (isfinite (f.liquid));
}

/* Everything there is, from frames of a millisecond to half a second. */
static void
test_frames (void)
{
	static const gfloat   steps[5] = { 0.001f, 1.0f / 60.0f, 0.5f, 0.1f, 0.033f };
	g_autoptr(LrgWorld3D) world = load (level_text);
	guint                 i;

	for (i = 0; i < 600; i++)
	{
		LrgAirSample air;

		if (i == 200)
			g_object_set (lrg_entity3d_get_component (find (world, "Spill"), LRG_TYPE_BOND_SOURCE_COMPONENT), "lit", TRUE, NULL);
		lrg_world3d_step (world, steps[i % 5]);
		air_at (world, 2.0f, &air);
		g_assert_true (isfinite (air.pressure) && air.pressure > 5e4 && air.pressure < 1e6);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/bond/level/plays", test_level);
	g_test_add_func ("/bond/level/door-opens", test_door_opens);
	g_test_add_func ("/bond/level/bell", test_bell);
	g_test_add_func ("/bond/level/save", test_save);
	g_test_add_func ("/bond/level/save-switched", test_save_switched);
	g_test_add_func ("/bond/level/save-unfit", test_save_unfit);
	g_test_add_func ("/bond/level/books-stay", test_books_stay);
	g_test_add_func ("/bond/level/two-bonds", test_two_bonds);
	g_test_add_func ("/bond/level/comes-and-goes", test_comes_and_goes);
	g_test_add_func ("/bond/level/made", test_made);
	g_test_add_func ("/bond/level/frames", test_frames);
	return g_test_run ();
}
