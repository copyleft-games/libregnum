/* test-power-recipes.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The recipes of docs/guides/power-recipes.org, read from that page and played: each
 * does what is written beside it.
 */

#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

/* The level under the heading with this CUSTOM_ID, and what a test adds to it. */
static LrgWorld3D *
load_recipe (const gchar *id,
             const gchar *more)
{
	static const gchar            begin[] = "#+begin_src yaml :load level\n";
	g_autofree gchar             *page = g_test_build_filename (G_TEST_DIST, "..", "docs", "guides", "power-recipes.org", NULL);
	g_autofree gchar             *mark = g_strdup_printf (":CUSTOM_ID: %s\n", id);
	g_autofree gchar             *text = NULL;
	g_autofree gchar             *nodes = NULL;
	g_autofree gchar             *whole = NULL;
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = NULL;
	LrgWorld3D                   *world = lrg_world3d_new ();
	const gchar                  *from;
	const gchar                  *to;

	g_assert_true (g_file_get_contents (page, &text, NULL, &error));
	g_assert_no_error (error);
	from = strstr (text, mark);
	g_assert_nonnull (from);
	from = strstr (from, begin);
	g_assert_nonnull (from);
	from += strlen (begin);
	to = strstr (from, "#+end_src");
	g_assert_nonnull (to);
	nodes = g_strndup (from, (gsize) (to - from));
	whole = g_strconcat ("type: level\nname: recipe\nnodes:\n", nodes, more, NULL);
	level = lrg_level_serializer_load_from_data (serializer, whole, -1, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	return world;
}

static void
play (LrgWorld3D *world,
      gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, STEP);
}

static gpointer
get (LrgWorld3D  *world,
     const gchar *name,
     GType        type)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (world, name);
	LrgComponent *found;

	g_assert_nonnull (entity);
	found = lrg_entity3d_get_component (entity, type);
	g_assert_nonnull (found);
	return found;
}

static LrgWiringReading
meter (LrgWorld3D  *world,
       const gchar *name)
{
	LrgWiringReading now;

	g_assert_true (lrg_electric_part_component_read (get (world, name, LRG_TYPE_ELECTRIC_PART_COMPONENT), &now));
	return now;
}

static gboolean
runs (LrgWorld3D  *world,
      const gchar *name)
{
	return meter (world, name).share > 0.8;
}

static void
set (LrgWorld3D  *world,
     const gchar *name,
     gdouble      value)
{
	g_assert_true (lrg_control_component_set (get (world, name, LRG_TYPE_CONTROL_COMPONENT), value));
}

/* Pressed and let go. */
static void
press (LrgWorld3D  *world,
       const gchar *name)
{
	set (world, name, 1.0);
	play (world, 0.1);
	set (world, name, 0.0);
}

static void
close_part (LrgWorld3D  *world,
            const gchar *name,
            gboolean     closed)
{
	(void) lrg_electric_part_component_set_closed (get (world, name, LRG_TYPE_ELECTRIC_PART_COMPONENT), closed);
}

/* Nothing in a recipe names what is not there. */
static void
assert_complete (LrgWorld3D *world)
{
	LrgWiring     *wiring = lrg_electric_component_get_wiring (lrg_electric_component_find (world));
	g_auto(GStrv)  loose = NULL;
	g_auto(GStrv)  asks = NULL;

	play (world, 0.05);
	loose = lrg_wiring_get_loose (wiring);
	asks = lrg_control_net_get_loose (lrg_wiring_get_controls (wiring));
	if (loose != NULL && loose[0] != NULL)
		g_error ("nothing is called %s", loose[0]);
	if (asks != NULL && asks[0] != NULL)
		g_error ("no block is called %s", asks[0]);
}

static void
test_stairs (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-stairs", NULL);

	assert_complete (world);
	play (world, 1.0);
	g_assert_false (runs (world, "Stair Lamp"));
	press (world, "Button Above");
	play (world, 40.0);
	g_assert_true (runs (world, "Stair Lamp"));
	/* once more, from below: a whole minute from here */
	press (world, "Button Below");
	play (world, 50.0);
	g_assert_true (runs (world, "Stair Lamp"));
	play (world, 11.0);
	g_assert_false (runs (world, "Stair Lamp"));
}

static void
test_two_switches (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-two-switches", NULL);
	guint                 i;

	assert_complete (world);
	for (i = 0; i < 4; i++)
	{
		set (world, "Door North", (gdouble) (i & 1u));
		set (world, "Door South", (gdouble) (i >> 1));
		play (world, 1.0);
		g_assert_true (runs (world, "Lamp") == (i == 1 || i == 2));
	}
}

static void
test_emergency (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-emergency", NULL);
	gdouble               had;

	assert_complete (world);
	play (world, 5.0);
	g_assert_false (runs (world, "Exit Sign"));
	close_part (world, "Grid", FALSE);
	play (world, 1.0);
	g_assert_true (runs (world, "Exit Sign"));
	/* 10 W out of 84 Wh for a minute */
	had = meter (world, "Battery").level;
	play (world, 60.0);
	g_assert_cmpfloat_with_epsilon (had - meter (world, "Battery").level, 10.0 / 60.0 / 84.0, 2e-4);
	close_part (world, "Grid", TRUE);
	play (world, 1.0);
	g_assert_false (runs (world, "Exit Sign"));
}

static void
test_flicker (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-flicker", NULL);
	gboolean              was = FALSE;
	guint                 changes = 0;
	guint                 on = 0;
	guint                 i;

	assert_complete (world);
	for (i = 0; i < 1200; i++)
	{
		const gboolean now = meter (world, "Tube").watts > 1.0;

		changes += now != was;
		on += now;
		was = now;
		play (world, 1.0 / 60.0);
	}
	g_assert_cmpuint (changes, >, 60);
	g_assert_cmpuint (on, >, 400);
	g_assert_cmpuint (on, <, 900);
}

static void
test_generator (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-generator", NULL);
	guint                 starts = 0;
	gboolean              was = FALSE;
	gdouble               least = 1.0;
	gdouble               most = 0.0;
	guint                 i;

	assert_complete (world);
	/* an hour and a half, by the second */
	for (i = 0; i < 5400; i++)
	{
		const gdouble level = meter (world, "Battery").level;
		const gboolean now = lrg_control_part_component_is_on (get (world, "Start", LRG_TYPE_CONTROL_PART_COMPONENT));

		starts += now && !was;
		was = now;
		least = MIN (least, level);
		most = MAX (most, level);
		g_assert_true (meter (world, "Radio").share > 0.8);
		play (world, 1.0);
	}
	g_assert_cmpuint (starts, >=, 1);
	g_assert_cmpuint (starts, <, 12);
	g_assert_cmpfloat_with_epsilon (least, 0.3, 0.01);
	g_assert_cmpfloat_with_epsilon (most, 0.9, 0.01);
}

static void
test_shed (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-shed", NULL);

	assert_complete (world);
	play (world, 20.0);
	g_assert_true (runs (world, "Heater"));
	close_part (world, "Oven", TRUE);
	play (world, 4.0);
	g_assert_true (runs (world, "Heater"));
	play (world, 2.0);
	g_assert_false (runs (world, "Heater"));
	g_assert_true (runs (world, "Oven"));
	g_assert_true (runs (world, "Lamp"));
	close_part (world, "Oven", FALSE);
	play (world, 10.0);
	g_assert_false (runs (world, "Heater"));
	press (world, "Again");
	play (world, 10.0);
	g_assert_true (runs (world, "Heater"));
	g_assert_true (meter (world, "Main").closed);
}

static void
test_substation (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-substation", NULL);

	assert_complete (world);
	play (world, 1.0);
	g_assert_cmpfloat_with_epsilon (meter (world, "Houses").volts, 230.0, 6.0);
	g_assert_cmpfloat (meter (world, "High Line").amps, <, 5.0);
	close_part (world, "High Line", FALSE);
	play (world, 1.0);
	g_assert_cmpfloat (meter (world, "Houses").volts, <, 1.0);
}

static gdouble
height (LrgWorld3D  *world,
        const gchar *name)
{
	gfloat at[3];

	lrg_entity3d_get_position (lrg_world3d_find_by_name (world, name), at);
	return (gdouble) at[1];
}

static void
test_portcullis (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-portcullis",
		"- name: Knight\n"
		"  transform: {location: [0, 1.0, 3]}\n"
		"  components:\n"
		"    - {type: collider3d, props: {kind: box, half-extent-x: 0.3, half-extent-y: 0.8, half-extent-z: 0.3}}\n"
		"    - {type: rigid-body3d, props: {mass: 90}}\n");
	gdouble               from = height (world, "Portcullis");

	assert_complete (world);
	play (world, 6.0);
	g_assert_cmpfloat_with_epsilon (height (world, "Portcullis"), from + 2.0, 0.05);
	/* the power fails */
	close_part (world, "Grid", FALSE);
	play (world, 2.0);
	g_assert_cmpfloat_with_epsilon (height (world, "Portcullis"), from, 0.05);
	close_part (world, "Grid", TRUE);
	play (world, 6.0);
	g_assert_cmpfloat_with_epsilon (height (world, "Portcullis"), from + 2.0, 0.05);
	/* and nobody stands there any more */
	(void) lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "Knight"));
	play (world, 2.0);
	g_assert_cmpfloat_with_epsilon (height (world, "Portcullis"), from, 0.05);
}

static void
test_alarm (void)
{
	/* somebody falls past the eye and is gone */
	static const gchar    thief[] =
		"- name: Thief\n"
		"  transform: {location: [0, 6, -4]}\n"
		"  components:\n"
		"    - {type: collider3d, props: {kind: sphere, radius: 0.3}}\n"
		"    - {type: rigid-body3d, props: {mass: 70}}\n";
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-alarm", thief);
	g_autoptr(LrgWorld3D) dark = load_recipe ("recipe-alarm", thief);
	guint                 loud = 0;
	guint                 i;

	assert_complete (world);
	play (world, 20.0);
	for (i = 0; i < 600; i++)
	{
		loud += meter (world, "Siren").watts > 1.0;
		play (world, 1.0 / 60.0);
	}
	g_assert_cmpuint (loud, >, 270);
	g_assert_cmpuint (loud, <, 330);
	press (world, "Reset");
	play (world, 2.0);
	for (i = 0; i < 120; i++)
	{
		g_assert_cmpfloat (meter (world, "Siren").watts, <, 1.0);
		play (world, 1.0 / 60.0);
	}
	/* without the grid it neither sees nor remembers */
	close_part (dark, "Grid", FALSE);
	play (dark, 10.0);
	close_part (dark, "Grid", TRUE);
	play (dark, 2.0);
	g_assert_false (lrg_control_part_component_is_on (get (dark, "Alarm", LRG_TYPE_CONTROL_PART_COMPONENT)));
}

static void
test_levers (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-levers", NULL);
	guint                 i;

	assert_complete (world);
	for (i = 0; i < 8; i++)
	{
		set (world, "Lever 1", (gdouble) (i & 1u));
		set (world, "Lever 2", (gdouble) (i >> 1 & 1u));
		set (world, "Lever 3", (gdouble) (i >> 2));
		play (world, 0.8);
		g_assert_false (i == 5 && runs (world, "Lock"));
		play (world, 0.7);
		g_assert_true (runs (world, "Lock") == (i == 5));
	}
}

static void
test_thermostat (void)
{
	/* K, and whether it heats: it is remembered between the two */
	static const struct { gfloat kelvin; gboolean heats; } days[] = {
		{ 288.0f, TRUE }, { 293.0f, TRUE }, { 294.5f, FALSE }, { 293.0f, FALSE }, { 291.0f, TRUE }
	};
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-thermostat", NULL);
	guint                 i;

	assert_complete (world);
	for (i = 0; i < G_N_ELEMENTS (days); i++)
	{
		g_object_set (lrg_electric_component_find (world), "ambient", (gdouble) days[i].kelvin, NULL);
		play (world, 1.0);
		g_assert_true (runs (world, "Radiator") == days[i].heats);
	}
}

static void
test_fence (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-fence", NULL);
	const LrgShock       *cow = lrg_shock_component_get_shock (get (world, "Cow", LRG_TYPE_SHOCK_COMPONENT));
	gdouble               most = 0.0;
	guint                 pulses = 0;
	gboolean              was = FALSE;
	guint                 i;

	assert_complete (world);
	/* it leans on it for five minutes */
	for (i = 0; i < 60 * 300; i++)
	{
		const gboolean now = cow->amps > 0.0005;

		pulses += now && !was;
		was = now;
		most = MAX (most, cow->amps);
		g_assert_false (cow->fibrillating);
		play (world, 1.0 / 60.0);
	}
	g_assert_cmpfloat (most, >, 0.005);
	g_assert_cmpfloat (most, <, 0.0101);
	g_assert_cmpuint (pulses, >, 200);
	g_assert_cmpuint (pulses, <, 250);
	g_assert_true (lrg_shock_is_awake (cow));
}

static void
test_fire (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-fire", NULL);
	g_autoptr(LrgWorld3D) right = load_recipe ("recipe-fire", NULL);
	guint                 i;

	assert_complete (world);
	for (i = 0; i < 600 && meter (world, "Thin Cable").harm == 0; i++)
		play (world, 1.0);
	g_test_message ("wrong after %u s: %u", i, (guint) meter (world, "Thin Cable").harm);
	g_assert_cmpuint (meter (world, "Thin Cable").harm & (LRG_WIRING_HARM_BURNT | LRG_WIRING_HARM_SHORT), !=, 0);
	/* as it should have been */
	g_object_set (get (right, "Wrong Fuse", LRG_TYPE_BREAKER_COMPONENT), "amps", 10.0, NULL);
	play (right, 600.0);
	g_assert_cmpuint (meter (right, "Thin Cable").harm, ==, 0);
	g_assert_true (meter (right, "Wrong Fuse").broken);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));

	g_test_add_func ("/power-recipes/stairs", test_stairs);
	g_test_add_func ("/power-recipes/two-switches", test_two_switches);
	g_test_add_func ("/power-recipes/emergency", test_emergency);
	g_test_add_func ("/power-recipes/flicker", test_flicker);
	g_test_add_func ("/power-recipes/generator", test_generator);
	g_test_add_func ("/power-recipes/shed", test_shed);
	g_test_add_func ("/power-recipes/substation", test_substation);
	g_test_add_func ("/power-recipes/portcullis", test_portcullis);
	g_test_add_func ("/power-recipes/alarm", test_alarm);
	g_test_add_func ("/power-recipes/levers", test_levers);
	g_test_add_func ("/power-recipes/thermostat", test_thermostat);
	g_test_add_func ("/power-recipes/fence", test_fence);
	g_test_add_func ("/power-recipes/fire", test_fire);
	return g_test_run ();
}
