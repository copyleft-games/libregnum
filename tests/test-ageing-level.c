/* test-ageing-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What things of a level that age and burn do to each other, from a file alone, each of it
 * only where somebody has said so.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

static LrgSubstance *
get (const gchar *name)
{
	return lrg_substance_library_get (lrg_substance_library_get_default (), name, NULL);
}

static LrgWorld3D *
world_of (const gchar *parts,
          const gchar *nodes)
{
	g_autofree gchar             *text = g_strdup_printf ("type: level\nname: t\ndefault_view: 3d\nmaterials: {%s}\nnodes:\n%s", parts, nodes);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) rint (seconds * 60.0); i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
}

#define PART(world, name, TYPE) (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, name), TYPE))

static LrgAgeingComponent *
old (LrgWorld3D  *world,
     const gchar *name)
{
	return LRG_AGEING_COMPONENT (PART (world, name, LRG_TYPE_AGEING_COMPONENT));
}

/* a board of 1 m by 0.2, @thick, that lies on its ends, of @made */
static gchar *
board (const gchar *name,
       gdouble      x,
       gdouble      thick,
       const gchar *made,
       const gchar *ageing)
{
	gchar a[G_ASCII_DTOSTR_BUF_SIZE], b[G_ASCII_DTOSTR_BUF_SIZE];

	return g_strdup_printf (
		"  - name: %s\n    transform: {location: [%s, 1.5, 0]}\n    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: static}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.5, half-extent-y: %s, half-extent-z: 0.1}}\n"
		"      - {type: weight3d, props: {made-of: %s}}\n"
		"      - {type: shelf3d, props: {ends: lie}}\n%s",
		name, g_ascii_dtostr (a, sizeof a, x), g_ascii_dtostr (b, sizeof b, 0.5 * thick), made, ageing);
}

/* ==========================================================================
 * What gives way
 * ========================================================================== */

/* A steel sheet as a shelf that has rusted for years: it bends and strains as a thinner one
 * by the formula for beams, and with nothing said as the new one. */
static void
test_weakens (void)
{
	g_autofree gchar *new_ = board ("New", 0.0, 0.004, "mild-steel", "");
	g_autofree gchar *worn = board ("Worn", 3.0, 0.004, "mild-steel", "      - {type: ageing3d, props: {material: mild-steel, thickness: 0.004, climate: sea, years: 60}}\n");
	g_autofree gchar *nodes = g_strconcat (new_, worn, NULL);
	guint             said;

	for (said = 0; said < 2; said++)
	{
		g_autoptr(LrgWorld3D) world = world_of (said ? "weight: on, decay: { weakens: 1 }" : "weight: on, decay: on", nodes);
		LrgShelfComponent    *a = LRG_SHELF_COMPONENT (PART (world, "New", LRG_TYPE_SHELF_COMPONENT));
		LrgShelfComponent    *b = LRG_SHELF_COMPONENT (PART (world, "Worn", LRG_TYPE_SHELF_COMPONENT));
		gdouble               left, wide, own;

		run (world, 2.0);
		left = lrg_ageing_get_thickness (lrg_ageing_component_get_ageing (old (world, "Worn"))) / 0.004;
		g_assert_cmpfloat (left, <, 0.7);
		g_test_message ("%s: %.0f %% of the thickness is left; sag %.2f and %.2f mm, strain %.4f and %.4f", said ? "weakens" : "not said", 100.0 * left,
		                1e3 * lrg_shelf_component_get_sag (a), 1e3 * lrg_shelf_component_get_sag (b), lrg_shelf_component_get_strain (a), lrg_shelf_component_get_strain (b));
		if (!said)
		{
			g_assert_cmpfloat_with_epsilon (lrg_shelf_component_get_strain (b), lrg_shelf_component_get_strain (a), 1e-6);
			continue;
		}
		/* its own weight only: that goes with b h, what it bears with b h^2, stiffness b h^3 */
		wide = 1.0 - (1.0 - left) * 0.004 / 0.2;
		own = left * wide * (1.0 - (1.0 - left) * 0.004);
		physics_check ("ageing", "A rusted shelf is strained by its own weight, by a new one", "beam: b h by b h²", "", own / (wide * left * left),
		               lrg_shelf_component_get_strain (b) / lrg_shelf_component_get_strain (a), 0.01);
		physics_check ("ageing", "and sags by that", "beam: b h by b h³", "", own / (wide * left * left * left), lrg_shelf_component_get_sag (b) / lrg_shelf_component_get_sag (a), 0.02);
	}
}

/* An oak board that lay in the wet for years breaks under a load that a new one bears. */
static void
test_rotten_breaks (void)
{
	g_autofree gchar     *sound = board ("Sound", 0.0, 0.03, "oak", "      - {type: ageing3d, props: {material: oak, thickness: 0.03, climate: jungle, years: 0}}\n");
	g_autofree gchar     *rotten = board ("Rotten", 3.0, 0.03, "oak", "      - {type: ageing3d, props: {material: oak, thickness: 0.03, climate: jungle, years: 25}}\n");
	g_autofree gchar     *nodes = g_strconcat (sound, rotten,
	                      "  - name: Load A\n    transform: {location: [0, 1.62, 0]}\n    components:\n      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 150}}\n"
	                      "      - {type: collider3d, props: {kind: box, half-extent-x: 0.1, half-extent-y: 0.1, half-extent-z: 0.1}}\n"
	                      "  - name: Load B\n    transform: {location: [3, 1.62, 0]}\n    components:\n      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 150}}\n"
	                      "      - {type: collider3d, props: {kind: box, half-extent-x: 0.1, half-extent-y: 0.1, half-extent-z: 0.1}}\n", NULL);
	g_autoptr(LrgWorld3D) world = world_of ("weight: on, decay: { weakens: 1 }", nodes);

	run (world, 3.0);
	g_test_message ("strain of the sound one %.2f; the rotten one %s", lrg_shelf_component_get_strain (LRG_SHELF_COMPONENT (PART (world, "Sound", LRG_TYPE_SHELF_COMPONENT))),
	                lrg_shelf_component_is_broken (LRG_SHELF_COMPONENT (PART (world, "Rotten", LRG_TYPE_SHELF_COMPONENT))) ? "broke" : "holds");
	g_assert_false (lrg_shelf_component_is_broken (LRG_SHELF_COMPONENT (PART (world, "Sound", LRG_TYPE_SHELF_COMPONENT))));
	g_assert_true (lrg_shelf_component_is_broken (LRG_SHELF_COMPONENT (PART (world, "Rotten", LRG_TYPE_SHELF_COMPONENT))));
}

/* A beam in the standard fire from above and below: what is left of its strength against the
 * reduced cross-section of EN 1995-1-2 (0.55 mm/min for hard wood, 7 mm that bear nothing,
 * 1.25 for the 20 % value of strength), and steel by its critical temperature. */
static void
test_heat_weakens (void)
{
	g_autofree gchar     *beam = board ("Beam", 0.0, 0.08, "oak", "      - {type: ageing3d, props: {material: oak, thickness: 0.08}}\n");
	g_autofree gchar     *bar = board ("Bar", 3.0, 0.01, "mild-steel", "      - {type: ageing3d, props: {material: mild-steel, thickness: 0.01}}\n");
	g_autofree gchar     *nodes = g_strconcat (beam, bar, NULL);
	g_autoptr(LrgWorld3D) world = world_of ("weight: on, heat: { heat-weakens: 1 }", nodes);
	LrgShelfComponent    *shelf = LRG_SHELF_COMPONENT (PART (world, "Beam", LRG_TYPE_SHELF_COMPONENT));
	LrgShelfComponent    *steel = LRG_SHELF_COMPONENT (PART (world, "Bar", LRG_TYPE_SHELF_COMPONENT));
	LrgHeating           *oak = lrg_ageing_component_get_heating (old (world, "Beam"));
	LrgHeating           *iron = lrg_ageing_component_get_heating (old (world, "Bar"));
	gdouble               was, was_iron, weigh, mass;
	guint                 i, k;

	run (world, 1.0);
	was = lrg_shelf_component_get_strain (shelf);
	was_iron = lrg_shelf_component_get_strain (steel);
	mass = lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (PART (world, "Beam", LRG_TYPE_WEIGHT_COMPONENT)));
	g_assert_cmpfloat (was, >, 0.0);
	for (i = 0; i < 1200; i++)
	{
		LrgHeatFace f;

		lrg_heat_face_init (&f, 293.15 + 345.0 * log10 (8.0 * i / 60.0 + 1.0), 25.0);
		f.oxygen = 0.3;
		for (k = 0; k < 2; k++)
			lrg_heating_set_face (oak, k, &f);
		lrg_heating_advance (oak, 1.0);
	}
	run (world, 1.0);
	weigh = lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (PART (world, "Beam", LRG_TYPE_WEIGHT_COMPONENT)));
	{
		const gdouble gone = 0.55 * 20.0 + 7.0;
		const gdouble bears = 1.25 * (1.0 - 2.0 * gone / 80.0) * (1.0 - 2.0 * gone / 80.0) * (1.0 - 2.0 * gone / 200.0);

		g_test_message ("20 min of the standard fire: %.1f of 80 mm are sound, it weighs %.2f kg of %.2f, strain %.4f from %.4f", 1e3 * lrg_heating_get_sound_thickness (oak), weigh, mass,
		                lrg_shelf_component_get_strain (shelf), was);
		physics_check ("heating", "What an oak beam of 80 by 200 mm still bears after 20 min of the standard fire", "EN 1995-1-2, 4.2.2", "%", 100.0 * bears,
		               100.0 * was / lrg_shelf_component_get_strain (shelf) * weigh / mass, 12.0);
	}
	g_assert_cmpfloat (weigh, <, 0.85 * mass);
	/* steel at 600 C bears 47 % (EN 1993-1-2, table 3.1) */
	for (k = 0; k < 2; k++)
	{
		LrgHeatFace f;

		lrg_heat_face_init (&f, 873.15, 1000.0);
		lrg_heating_set_face (iron, k, &f);
	}
	lrg_heating_advance (iron, 1200.0);
	run (world, 1.0);
	physics_check ("heating", "What a steel bar at 600 °C still bears", "EN 1993-1-2, table 3.1", "%", 47.0, 100.0 * was_iron / lrg_shelf_component_get_strain (steel), 2.0);
	/* and when nothing is left it does not hang in the air */
	for (k = 0; k < 2; k++)
	{
		LrgHeatFace f;

		lrg_heat_face_init (&f, 1300.0, 25.0);
		f.flame = TRUE;
		lrg_heating_set_face (oak, k, &f);
	}
	for (i = 0; i < 240 && !lrg_shelf_component_is_broken (shelf); i++)
	{
		lrg_heating_advance (oak, 60.0);
		run (world, 0.1);
	}
	g_test_message ("it breaks after %u minutes more", i);
	g_assert_true (lrg_shelf_component_is_broken (shelf));
}

/* ==========================================================================
 * Neighbours
 * ========================================================================== */

#define BLOCK(name, x, y, sx, sy, sz, props) \
	"  - name: " name "\n    transform: {location: [" x ", " y ", 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: " sx ", size_y: " sy ", size_z: " sz "}}\n" \
	"    components:\n      - {type: ageing3d, props: {" props "}}\n"

static void
set_calm (LrgHeating *thing)
{
	LrgHeatFace f;
	guint       k;

	/* nothing around it takes or gives */
	for (k = 0; k < 2; k++)
	{
		lrg_heat_face_init (&f, lrg_heating_get_face_temperature (thing, k), 0.0);
		f.radiant = 0.0;
		lrg_heating_set_face (thing, k, &f);
	}
}

/* all through it */
static void
bring_to (LrgHeating *thing,
          gdouble     kelvin)
{
	LrgHeatFace f;
	guint       k;

	lrg_heat_face_init (&f, kelvin, 1e4);
	for (k = 0; k < 2; k++)
		lrg_heating_set_face (thing, k, &f);
	lrg_heating_advance (thing, 3600.0);
	g_assert_cmpfloat_with_epsilon (lrg_heating_get_temperature (thing, NAN), kelvin, 0.5);
}

static gdouble
heat_of (LrgHeating *thing)
{
	LrgHeatBooks b;

	lrg_heating_get_books (thing, &b);
	return b.heat_stored;
}

static void
test_neighbours (void)
{
	static const gchar nodes[] =
		/* a hot plate on a cold one, and a third that stands off; the last is far */
		BLOCK ("Under", "0", "0", "1", "0.02", "1", "material: mild-steel, thickness: 0.02")
		BLOCK ("Upper", "0", "0.03", "1", "0.04", "1", "material: mild-steel, thickness: 0.04")
		BLOCK ("Apart", "0", "0.35", "1", "0.02", "1", "material: mild-steel, thickness: 0.02")
		BLOCK ("Far", "6", "0", "1", "0.02", "1", "material: mild-steel, thickness: 0.02");
	guint said;

	for (said = 0; said < 2; said++)
	{
		g_autoptr(LrgWorld3D) world = world_of (said ? "heat: { neighbours: 1, touching: 1000 }" : "heat: on", nodes);
		static const gchar * const names[] = { "Under", "Upper", "Apart", "Far" };
		LrgHeating           *things[4];
		guint                 i;

		for (i = 0; i < 4; i++)
			things[i] = lrg_ageing_component_get_heating (old (world, names[i]));
		bring_to (things[1], 800.0);
		run (world, 1.0 / 60.0);
		for (i = 0; i < 4; i++)
		{
			LrgHeatFace f;

			set_calm (things[i]);
			lrg_heating_get_face (things[i], 0, &f);
			g_assert_cmpfloat (f.transfer, ==, 0.0);
		}
		run (world, 60.0);
		for (i = 0; i < 4; i++)
			g_test_message ("%s: %s %.1f K", said ? "neighbours" : "not said", names[i], lrg_heating_get_temperature (things[i], NAN));
		if (!said)
		{
			g_assert_cmpfloat (lrg_heating_get_temperature (things[0], NAN), <, 293.2);
			continue;
		}
		/* 1000 W/(m2 K) between them and L / 3 k in each: 675 in all, so that a minute brings the
		 * thin one two fifths of the way to the thick one */
		g_assert_cmpfloat_with_epsilon (lrg_heating_get_temperature (things[0], NAN), 485.0, 15.0);
		g_assert_cmpfloat (lrg_heating_get_temperature (things[2], NAN), >, 294.0);
		g_assert_cmpfloat (lrg_heating_get_temperature (things[2], NAN), <, 500.0);
		g_assert_cmpfloat (lrg_heating_get_temperature (things[3], NAN), <, 293.2);
	}
	/* one that is smaller, of other stuff, on a large one: warmth goes by where they touch */
	{
		g_autoptr(LrgWorld3D) world = world_of ("heat: { neighbours: 1 }",
		                      BLOCK ("A", "0", "0", "0.5", "0.02", "0.5", "material: copper, thickness: 0.02")
		                      BLOCK ("B", "0", "0.04", "1", "0.06", "1", "material: oak, thickness: 0.06"));
		LrgHeating           *a = lrg_ageing_component_get_heating (old (world, "A"));
		LrgHeating           *b = lrg_ageing_component_get_heating (old (world, "B"));
		const gdouble         was = heat_of (b);

		bring_to (a, 600.0);
		run (world, 1.0 / 60.0);
		set_calm (a);
		set_calm (b);
		run (world, 30.0);
		g_test_message ("copper %.0f K, oak %.0f K where it lies on it and %.0f K above", lrg_heating_get_temperature (a, NAN), lrg_heating_get_face_temperature (b, 1),
		                lrg_heating_get_face_temperature (b, 0));
		/* its lower face, which is the one that touches */
		g_assert_cmpfloat (lrg_heating_get_face_temperature (b, 1), >, 310.0);
		g_assert_cmpfloat (lrg_heating_get_face_temperature (b, 0), <, 294.0);
		g_assert_cmpfloat (heat_of (b), >, was);
	}
}

/* ==========================================================================
 * Fire, melt, pools
 * ========================================================================== */

static void
test_fires (void)
{
	static const gchar nodes[] =
		"  - name: Brazier\n    transform: {location: [0, 0.25, 0]}\n    components:\n      - {type: fire3d, props: {temperature: 1200, radius: 0.6, cell-size: 0.25}}\n"
		BLOCK ("Plank", "0", "0.6", "0.4", "0.02", "0.4", "material: pine, thickness: 0.02")
		BLOCK ("Away", "8", "0.6", "0.4", "0.02", "0.4", "material: pine, thickness: 0.02");
	guint said;

	for (said = 0; said < 2; said++)
	{
		g_autoptr(LrgWorld3D) world = world_of (said ? "heat: { fires: 1 }" : "heat: on", nodes);
		LrgFireSystem        *fire;
		LrgHeating           *plank = lrg_ageing_component_get_heating (old (world, "Plank"));
		LrgHeating           *away = lrg_ageing_component_get_heating (old (world, "Away"));
		LrgHeatBooks          b;

		g_assert_null (lrg_fire_component_find (world));
		run (world, 60.0);
		fire = lrg_fire_component_find (world);
		g_assert_nonnull (fire);
		lrg_heating_get_books (plank, &b);
		g_test_message ("%s: %.0f K over the brazier, %.2f kg/m2 burnt; %.0f K far from it; %u cells", said ? "fires" : "not said", lrg_heating_get_face_temperature (plank, 1), b.burnt,
		                lrg_heating_get_face_temperature (away, 1), lrg_fire_system_get_cell_count (fire));
		if (!said)
		{
			g_assert_cmpfloat (lrg_heating_get_face_temperature (plank, 1), <, 294.0);
			continue;
		}
		g_assert_cmpfloat (lrg_heating_get_face_temperature (plank, 1), >, 600.0);
		g_assert_cmpfloat (b.burnt, >, 0.1);
		g_assert_cmpfloat (lrg_heating_get_face_temperature (away, 1), <, 294.0);
		/* the brazier is put out: a thin board does not go on by itself for long */
		g_object_set (PART (world, "Brazier", LRG_TYPE_FIRE_COMPONENT), "lit", FALSE, NULL);
		lrg_fire_system_extinguish (fire, (const gdouble[3]) { 0.0, 0.25, 0.0 }, 5.0, 5000.0);
		/* a fire of the game's own takes its place, and goes again */
		{
			g_autoptr(LrgFireSystem) other = lrg_fire_system_new (lrg_world3d_get_destruction (world));

			lrg_fire_component_share (world, other);
			g_assert_true (lrg_fire_component_find (world) == other);
			run (world, 0.1);
			lrg_fire_component_share (world, NULL);
			g_assert_null (lrg_fire_component_find (world));
		}
	}
	{
		g_autoptr(LrgFireComponent) one = lrg_fire_component_new ();

		g_assert_nonnull (one);
	}
}

/* Aluminium melts over a liquid-particles3d that knows nothing of it, and runs into it. */
static void
test_melt_runs (void)
{
	static const gchar nodes[] =
		"  - name: Mould\n    transform: {location: [0, 0.2, 0]}\n    components:\n      - {type: liquid-particles3d, props: {liquid: water, size-x: 0.4, size-y: 0.4, size-z: 0.4, cell: 0.02, max-particles: 20000, fill: 0}}\n"
		BLOCK ("Sheet", "0", "0.5", "0.3", "0.006", "0.3", "material: aluminium, thickness: 0.006, fall: 0.15");
	guint said;

	for (said = 0; said < 2; said++)
	{
		g_autoptr(LrgWorld3D) world = world_of (said ? "heat: { melt-runs: 1 }" : "heat: on", nodes);
		LrgLiquidParticles   *particles;
		LrgHeating           *sheet = lrg_ageing_component_get_heating (old (world, "Sheet"));
		LrgHeatBooks          b;
		LrgHeatFace           f;
		gdouble               there = 0.0;
		guint                 i;

		run (world, 0.1);
		particles = lrg_liquid_particles_component_get_particles (LRG_LIQUID_PARTICLES_COMPONENT (PART (world, "Mould", LRG_TYPE_LIQUID_PARTICLES_COMPONENT)));
		g_assert_nonnull (particles);
		g_assert_cmpuint (lrg_liquid_particles_get_n_liquids (particles), ==, 1);
		lrg_heat_face_init (&f, 1300.0, 60.0);
		lrg_heating_set_face (sheet, 0, &f);
		lrg_heating_set_face (sheet, 1, &f);
		for (i = 0; i < 900; i++)
		{
			lrg_heating_advance (sheet, 0.2);
			run (world, 1.0 / 60.0);
		}
		lrg_heating_get_books (sheet, &b);
		if (lrg_liquid_particles_get_n_liquids (particles) > 1)
			there = lrg_liquid_particles_get_count (particles) * lrg_liquid_particles_get_particle_volume (particles) * lrg_liquid_particles_get_liquid (particles, 1)->density;
		g_test_message ("%s: %.2f kg melted off, %.2f kg in the mould, %u liquids", said ? "melt-runs" : "not said", 0.09 * b.melt, there, lrg_liquid_particles_get_n_liquids (particles));
		g_assert_cmpfloat (0.09 * b.melt, >, 0.5);
		if (!said)
		{
			g_assert_cmpuint (lrg_liquid_particles_get_count (particles), ==, 0);
			continue;
		}
		g_assert_cmpfloat_with_epsilon (lrg_liquid_particles_get_liquid (particles, 1)->freezing_point, 861.15, 1.0);
		g_assert_cmpfloat_with_epsilon (there, 0.09 * b.melt, 0.05);
	}
}

/* Plastic drips from a sheet in flames, and burns on below it; a save in the middle. */
static void
test_pools (void)
{
	static const gchar nodes[] =
		"  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n    components:\n      - {type: rigid-body3d, props: {body-kind: static}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 5, half-extent-y: 0.5, half-extent-z: 5}}\n"
		BLOCK ("Sheet", "0", "1", "0.3", "0.3", "0.01", "material: polypropylene, thickness: 0.01, fall: 0.3");
	guint said;

	for (said = 0; said < 2; said++)
	{
		g_autoptr(LrgWorld3D) world = world_of (said ? "heat: { pools: 1 }" : "heat: on", nodes);
		LrgAgeingComponent   *sheet = old (world, "Sheet");
		LrgHeating           *thing = lrg_ageing_component_get_heating (sheet);
		LrgEntity3D          *seen;
		LrgHeatBooks          b;
		LrgHeatFace           f;
		guint                 i;

		lrg_heat_face_init (&f, 1200.0, 25.0);
		f.flame = TRUE;
		f.fall = 0.3;
		lrg_heating_set_face (thing, 0, &f);
		lrg_heating_set_face (thing, 1, &f);
		for (i = 0; i < 600; i++)
		{
			lrg_heating_advance (thing, 0.2);
			run (world, 1.0 / 60.0);
		}
		lrg_heating_get_books (thing, &b);
		seen = lrg_world3d_find_by_name (world, "Sheet (pool)");
		g_test_message ("%s: %.3f kg dripped", said ? "pools" : "not said", 0.09 * b.melt);
		g_assert_cmpfloat (b.melt, >, 0.1);
		g_assert_cmpint (seen != NULL, ==, said == 1);
		if (!said)
			continue;
		{
			gfloat                  at[3], size[3];

			lrg_entity3d_get_world_position (seen, at);
			lrg_entity3d_get_world_scale (seen, size);
			g_test_message ("the pool lies at %.3f and is %.2f m wide", (gdouble) at[1], 2.0 * (gdouble) size[0]);
			g_assert_cmpfloat (at[1], >, -0.001);
			g_assert_cmpfloat (at[1], <, 0.02);
			g_assert_cmpfloat (size[0], >, 0.05f);
		}
	}
}

/* ==========================================================================
 * Its condition, and saves
 * ========================================================================== */

static void
test_own_condition (void)
{
	static const gchar nodes[] =
		"  - name: Weather\n    components:\n      - {type: condition-world3d, props: {humidity: 0.95, temperature: 15}}\n"
		"  - name: Gate\n    visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 1, size_z: 0.01}}\n    components:\n"
		"      - {type: ageing3d, props: {material: mild-steel, thickness: 0.004, climate: sea, years-per-second: 0.1}}\n"
		"      - {type: condition3d, props: {material: mild-steel, thickness: 0.004}}\n";
	gdouble rust[2];
	guint   said;

	for (said = 0; said < 2; said++)
	{
		g_autoptr(LrgWorld3D)  world = world_of (said ? "decay: { own-condition: 1 }, heat: on" : "decay: on, heat: on", nodes);
		LrgConditionComponent *beside;
		const LrgCondition    *condition;
		g_autoptr(LrgConditionKinds) kinds = lrg_condition_kinds_new ();
		gdouble                lost;

		run (world, 20.0);
		beside = LRG_CONDITION_COMPONENT (PART (world, "Gate", LRG_TYPE_CONDITION_COMPONENT));
		condition = lrg_condition_component_get_condition (beside);
		g_assert_nonnull (condition);
		rust[said] = lrg_condition_get (condition, (guint) lrg_condition_kinds_find_channel (kinds, "rust"));
		lost = lrg_ageing_get_amount (lrg_ageing_component_get_ageing (old (world, "Gate")), "corrosion", NULL);
		g_test_message ("%s: two years at the sea in 20 s: %.1f um of rust by itself, %.3g by its condition", said ? "own-condition" : "not said", 1e6 * lost, 1e6 * rust[said]);
		/* it is damp there all the time, by the sea four hours in nine */
		if (said)
			g_assert_cmpfloat_with_epsilon (rust[said] / lost, pow (8766.0 / 4000.0, 0.523), 0.25);
		else
			g_assert_cmpfloat (rust[said], <, 1e-2 * lost);
	}
}

/* Thirty years, a fire in the middle and a save every few of them: as without saves. */
static void
test_saves (void)
{
	static const gchar nodes[] =
		BLOCK ("Beam", "0", "1", "1", "0.08", "0.2", "material: oak, thickness: 0.08, climate: country, years-per-second: 0.5")
		BLOCK ("Plate", "3", "1", "1", "0.004", "1", "material: mild-steel, thickness: 0.004, climate: sea, coat: paint, years-per-second: 0.5");
	gdouble left[2][2] = { { 0.0 } }, warm[2] = { 0.0 };
	guint   saved;

	for (saved = 0; saved < 2; saved++)
	{
		LrgWorld3D *world = world_of ("decay: on, heat: on", nodes);
		guint       part, k;

		for (part = 0; part < 12; part++)
		{
			LrgHeating *beam = lrg_ageing_component_get_heating (old (world, "Beam"));
			LrgHeatFace f;

			if (part == 6 || part == 7)
				for (k = 0; k < 2; k++)
				{
					/* a fire of ten minutes, over a save */
					lrg_heat_face_init (&f, 1100.0, 25.0);
					f.oxygen = 0.4;
					lrg_heating_set_face (beam, k, &f);
				}
			else
				for (k = 0; k < 2; k++)
				{
					lrg_heat_face_init (&f, 293.15, 10.0);
					f.oxygen = 0.0;
					lrg_heating_set_face (beam, k, &f);
				}
			if (part == 6 || part == 7)
				lrg_heating_advance (beam, 300.0);
			else if (part == 8)
				lrg_heating_advance (beam, 36000.0);
			run (world, 5.0);
			if (saved && part < 11)
			{
				static const gchar * const names[] = { "Beam", "Plate" };
				g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
				LrgWorld3D               *next = world_of ("decay: on, heat: on", nodes);
				g_autoptr(GError)         error = NULL;
				g_autofree gchar         *yaml = NULL;
				g_autoptr(LrgSaveContext) back = NULL;

				for (k = 0; k < 2; k++)
				{
					lrg_save_context_begin_section (context, names[k]);
					g_assert_true (lrg_saveable_save (LRG_SAVEABLE (old (world, names[k])), context, &error));
					lrg_save_context_end_section (context);
				}
				g_assert_no_error (error);
				yaml = lrg_save_context_to_string (context, &error);
				g_assert_no_error (error);
				back = lrg_save_context_new_for_load (yaml, &error);
				g_assert_no_error (error);
				for (k = 0; k < 2; k++)
				{
					g_assert_true (lrg_save_context_enter_section (back, names[k]));
					g_assert_true (lrg_saveable_load (LRG_SAVEABLE (old (next, names[k])), back, &error));
					lrg_save_context_leave_section (back);
				}
				g_object_unref (world);
				world = next;
			}
		}
		left[saved][0] = lrg_ageing_get_thickness (lrg_ageing_component_get_ageing (old (world, "Beam")));
		left[saved][1] = lrg_ageing_get_thickness (lrg_ageing_component_get_ageing (old (world, "Plate")));
		warm[saved] = lrg_heating_get_sound_thickness (lrg_ageing_component_get_heating (old (world, "Beam")));
		g_test_message ("%s: beam %.3f mm left of 80, plate %.4f of 4; %.3f mm of the beam sound after the fire", saved ? "with ten saves" : "at once", 1e3 * left[saved][0], 1e3 * left[saved][1],
		                1e3 * warm[saved]);
		g_object_unref (world);
	}
	/* it aged on as thin as the fire left it */
	g_assert_cmpfloat (left[0][0], <, 0.074);
	g_assert_cmpfloat_with_epsilon (left[0][0], left[1][0], 1e-6);
	g_assert_cmpfloat_with_epsilon (left[0][1], left[1][1], 1e-6);
	g_assert_cmpfloat_with_epsilon (warm[0], warm[1], 1e-6);
}

/* What a fire took of a thing it took once, however often the thing leaves the level and
 * comes back. */
static void
test_comes_back (void)
{
	static const gchar nodes[] = BLOCK ("Beam", "0", "1", "1", "0.08", "0.2", "material: oak, thickness: 0.08, climate: country");
	g_autoptr(LrgWorld3D)  world = world_of ("decay: on, heat: on", nodes);
	LrgAgeingComponent    *beam = old (world, "Beam");
	LrgHeating            *thing = lrg_ageing_component_get_heating (beam);
	g_autoptr(LrgEntity3D) entity = g_object_ref (lrg_world3d_find_by_name (world, "Beam"));
	LrgHeatFace            f;
	gdouble                left;
	guint                  k;

	lrg_heat_face_init (&f, 1100.0, 25.0);
	f.oxygen = 0.4;
	lrg_heating_set_face (thing, 0, &f);
	lrg_heating_set_face (thing, 1, &f);
	lrg_heating_advance (thing, 900.0);
	lrg_heat_face_init (&f, 293.15, 10.0);
	f.oxygen = 0.0;
	lrg_heating_set_face (thing, 0, &f);
	lrg_heating_set_face (thing, 1, &f);
	lrg_heating_advance (thing, 36000.0);
	run (world, 0.5);
	left = lrg_ageing_get_thickness (lrg_ageing_component_get_ageing (beam));
	g_assert_cmpfloat (left, <, 0.075);
	g_assert_cmpfloat (left, >, 0.02);
	for (k = 0; k < 4; k++)
	{
		lrg_world3d_remove_entity (world, entity);
		run (world, 0.1);
		lrg_world3d_add_entity (world, entity);
		run (world, 0.5);
		g_assert_cmpfloat_with_epsilon (lrg_ageing_get_thickness (lrg_ageing_component_get_ageing (beam)), left, 1e-6);
	}
}

static void
take_away (LrgHeating  *heating,
           guint        face,
           gboolean     by_flame,
           LrgEntity3D *entity)
{
	LrgWorld3D *world = lrg_entity3d_get_world (entity);

	(void) face;
	(void) by_flame;
	if (world == NULL)
		return;
	lrg_world3d_remove_entity (world, entity);
	/* and it is another thing from now on: this heating is let go of */
	g_object_set (lrg_entity3d_get_component (entity, LRG_TYPE_AGEING_COMPONENT), "thickness", 0.01, NULL);
	g_assert_true (LRG_IS_HEATING (heating));
}

/* Who hears that a thing caught fire takes it out of the level and changes it. */
static void
test_taken_when_lit (void)
{
	static const gchar nodes[] = BLOCK ("Board", "0", "1", "1", "0.02", "0.2", "material: pine, thickness: 0.02");
	g_autoptr(LrgWorld3D)  world = world_of ("heat: { fires: 1, neighbours: 1 }", nodes);
	LrgAgeingComponent    *plank = old (world, "Board");
	g_autoptr(LrgHeating)  thing = g_object_ref (lrg_ageing_component_get_heating (plank));
	g_autoptr(LrgEntity3D) entity = g_object_ref (lrg_world3d_find_by_name (world, "Board"));
	LrgHeatFace            f;
	guint                  k;

	g_signal_connect (thing, "lit", G_CALLBACK (take_away), entity);
	lrg_heat_face_init (&f, 1400.0, 40.0);
	f.flame = TRUE;
	lrg_heating_set_face (thing, 0, &f);
	lrg_heating_set_face (thing, 1, &f);
	for (k = 0; k < 6000 && lrg_entity3d_get_world (entity) != NULL; k++)
		run (world, 1.0 / 60.0);
	g_assert_null (lrg_entity3d_get_world (entity));
	g_assert_true (lrg_ageing_component_get_heating (plank) != thing);
	/* nothing of the level was made for what is not in it */
	lrg_world3d_add_entity (world, entity);
	run (world, 0.1);
	g_assert_cmpfloat (lrg_heating_get_temperature (lrg_ageing_component_get_heating (plank), NAN), <, 294.0);
}

/* What has run off a thing and is saved: loaded before the thing is in a level, it lies
 * there when it is. */
static void
test_pool_waits (void)
{
	static const gchar nodes[] =
		"  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n    components:\n      - {type: rigid-body3d, props: {body-kind: static}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 5, half-extent-y: 0.5, half-extent-z: 5}}\n"
		BLOCK ("Sheet", "0", "1", "0.3", "0.3", "0.01", "material: polypropylene, thickness: 0.01, fall: 0.3");
	g_autoptr(LrgWorld3D)     world = world_of ("heat: { pools: 1 }", nodes);
	g_autoptr(LrgWorld3D)     next = world_of ("heat: { pools: 1 }", nodes);
	g_autoptr(LrgEntity3D)    entity = g_object_ref (lrg_world3d_find_by_name (next, "Sheet"));
	LrgHeating               *thing = lrg_ageing_component_get_heating (old (world, "Sheet"));
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) again = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) back = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	g_autofree gchar         *text_again = NULL;
	LrgHeatFace               f;
	guint                     i;

	lrg_heat_face_init (&f, 1200.0, 25.0);
	f.flame = TRUE;
	f.fall = 0.3;
	lrg_heating_set_face (thing, 0, &f);
	lrg_heating_set_face (thing, 1, &f);
	for (i = 0; i < 600; i++)
	{
		lrg_heating_advance (thing, 0.2);
		run (world, 1.0 / 60.0);
	}
	g_assert_nonnull (lrg_world3d_find_by_name (world, "Sheet (pool)"));
	lrg_save_context_begin_section (context, "Sheet");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (old (world, "Sheet")), context, &error));
	lrg_save_context_end_section (context);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	g_assert_nonnull (strstr (text, "pool"));

	back = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	/* the game says it, or outside of the level nothing would be on */
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "heat: { pools: 1 }", NULL));
	lrg_world3d_remove_entity (next, entity);
	g_assert_true (lrg_save_context_enter_section (back, "Sheet"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_entity3d_get_component (entity, LRG_TYPE_AGEING_COMPONENT)), back, &error));
	lrg_save_context_leave_section (back);
	/* saved again as it waits it is not lost */
	lrg_save_context_begin_section (again, "Sheet");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (lrg_entity3d_get_component (entity, LRG_TYPE_AGEING_COMPONENT)), again, &error));
	lrg_save_context_end_section (again);
	text_again = lrg_save_context_to_string (again, &error);
	g_assert_nonnull (strstr (text_again, "pool"));

	lrg_world3d_add_entity (next, entity);
	run (next, 0.1);
	g_assert_nonnull (lrg_world3d_find_by_name (next, "Sheet (pool)"));
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "", NULL));
}

static gdouble
no_air (LrgFireSystem *fire,
        const gdouble *position,
        gdouble        energy,
        gdouble        temperature,
        gpointer       user_data)
{
	(void) fire;
	(void) position;
	(void) energy;
	(void) temperature;
	(void) user_data;
	return 1.0;
}

static void
count_up (gpointer count)
{
	(*(guint *) count)++;
}

/* The fire burns the air of the level with the number the first burning thing says, also
 * when that is said, changed or taken back while it burns, and when another air comes. */
static void
test_fire_air (void)
{
	static const gchar nodes[] =
		"  - name: Air\n    transform: {location: [0, 0, 0]}\n    components:\n      - {type: air-flow3d, props: {size-x: 4, size-y: 4, size-z: 4, cell: 0.25}}\n"
		"  - name: Brazier\n    transform: {location: [0, 0.25, 0]}\n    components:\n      - {type: fire3d, props: {lit: false, cell-size: 0.25}}\n";
	g_autoptr(LrgWorld3D)    world = world_of ("heat: on", nodes);
	g_autoptr(LrgFireSystem) fire = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	LrgComponent            *brazier = PART (world, "Brazier", LRG_TYPE_FIRE_COMPONENT);
	static const struct
	{
		gdouble  power;
		gboolean other;                /* air */
		gboolean joins;                /* what was there is replaced */
	} steps[] = {
		{ 0.0, FALSE, FALSE }, { 1.0, FALSE, TRUE }, { 1.0, FALSE, FALSE }, { 3.0, FALSE, TRUE }, { 3.0, TRUE, TRUE },
		{ 3.0, FALSE, FALSE }, { 0.0, FALSE, TRUE }, { 0.0, FALSE, FALSE }, { 2.0, FALSE, TRUE }
	};
	guint                    i;

	lrg_fire_component_share (world, fire);
	for (i = 0; i < G_N_ELEMENTS (steps); i++)
	{
		guint gone = 0;

		if (steps[i].other)
		{
			g_autoptr(LrgEntity3D)         entity = lrg_entity3d_new ();
			g_autoptr(LrgAirFlowComponent) air = lrg_air_flow_component_new ();

			lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "Air"));
			g_object_set (air, "size-x", 4.0f, "size-y", 4.0f, "size-z", 4.0f, NULL);
			lrg_entity3d_add_component (entity, LRG_COMPONENT (air));
			lrg_world3d_add_entity (world, entity);
		}
		lrg_fire_system_set_air_func (fire, no_air, &gone, count_up);
		g_object_set (brazier, "air-power", steps[i].power, NULL);
		/* somebody looks for the air every half second */
		run (world, 1.0);
		g_assert_cmpuint (gone, ==, steps[i].joins ? 1 : 0);
		lrg_fire_system_set_air_func (fire, NULL, NULL, NULL);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_assert_nonnull (get ("oak"));
	g_test_add_func ("/ageing-level/weakens", test_weakens);
	g_test_add_func ("/ageing-level/rotten-breaks", test_rotten_breaks);
	g_test_add_func ("/ageing-level/heat-weakens", test_heat_weakens);
	g_test_add_func ("/ageing-level/neighbours", test_neighbours);
	g_test_add_func ("/ageing-level/fires", test_fires);
	g_test_add_func ("/ageing-level/melt-runs", test_melt_runs);
	g_test_add_func ("/ageing-level/pools", test_pools);
	g_test_add_func ("/ageing-level/own-condition", test_own_condition);
	g_test_add_func ("/ageing-level/saves", test_saves);
	g_test_add_func ("/ageing-level/comes-back", test_comes_back);
	g_test_add_func ("/ageing-level/taken-when-lit", test_taken_when_lit);
	g_test_add_func ("/ageing-level/pool-waits", test_pool_waits);
	g_test_add_func ("/ageing-level/fire-air", test_fire_air);
	return g_test_run ();
}
