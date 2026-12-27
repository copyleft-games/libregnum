/* test-life-watch.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a level does and its creatures get to know: fires, blasts, shots, live wires,
 * wounds and bad air.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

/* A floor and a deer; %s are props of the life and more nodes. */
#define LEVEL(life, deer, more) \
	"type: level\nname: life-watch\nnodes:\n" \
	"  - {name: Life, components: [{type: life3d, props: {hour: 12, species: '', seed: 5, wind: '0 0'" life "}}]}\n" \
	"  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n" \
	"    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: static}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: 200, half-extent-y: 0.5, half-extent-z: 200}}\n" \
	"  - name: Doe\n    transform: {location: [" deer "]}\n" \
	"    components:\n      - {type: creature3d, props: {species: deer}}\n" more

static LrgWorld3D *
load_level (const gchar *text)
{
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
go_on (LrgWorld3D *world,
       gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / (gdouble) STEP + 0.5); i++)
		lrg_world3d_step (world, STEP);
}

static LrgLife *
life_of (LrgWorld3D *world)
{
	return lrg_life_component_get_life (lrg_life_component_find (world));
}

static LrgLifeReading
look_at (LrgWorld3D *world)
{
	LrgLifeReading reading;

	g_assert_true (lrg_life_read (life_of (world), lrg_life_find (life_of (world), "Doe"), &reading));
	return reading;
}

static gpointer
part (LrgWorld3D  *world,
      const gchar *name,
      GType        type)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (world, name);
	LrgComponent *component;

	g_assert_nonnull (entity);
	component = lrg_entity3d_get_component (entity, type);
	g_assert_nonnull (component);
	return component;
}

/* Whether the deer has noticed something of @kind. */
static gboolean
knows_of (LrgWorld3D  *world,
          const gchar *kind)
{
	LrgLifePercept all[16];
	const guint    n = lrg_life_get_percepts (life_of (world), lrg_life_find (life_of (world), "Doe"), all, G_N_ELEMENTS (all));
	guint          i;

	for (i = 0; i < n; i++)
		if (strcmp (all[i].kind, kind) == 0)
			return TRUE;
	return FALSE;
}

/* ==========================================================================
 * Fire
 * ========================================================================== */

/* Wood lies from x = 6 to 8. */
static gboolean
get_fuel (LrgFireSystem  *fire,
          const gdouble  *min,
          const gdouble  *max,
          const gchar   **material,
          gdouble        *fraction,
          const gchar   **owner_id,
          gpointer        user_data)
{
	(void) fire;
	(void) user_data;
	*material = "wood";
	*owner_id = NULL;
	*fraction = min[0] >= 5.9 && max[0] <= 8.1 && min[1] >= -0.1 && max[1] <= 1.1 && min[2] >= -1.1 && max[2] <= 1.1 ? 1.0 : 0.0;
	return TRUE;
}

static void
set_alight (LrgWorld3D *world)
{
	LrgFireSystem *fire = lrg_fire_component_find (world);
	const gdouble  at[3] = { 7.0, 0.5, 0.0 };

	g_assert_nonnull (fire);
	lrg_fire_system_set_fuel_func (fire, get_fuel, NULL, NULL);
	g_assert_cmpuint (lrg_fire_system_ignite (fire, at, 0.6, 1200.0), >, 0);
}

#define FIRE "  - {name: Burner, transform: {location: [100, 0, 0]}, components: [{type: fire3d, props: {lit: false}}]}\n"

static void
test_fire (void)
{
	g_autoptr(LrgWorld3D) world = load_level (LEVEL ("", "0, 0, 0", FIRE));
	const gdouble         middle[3] = { 7.0, 0.5, 0.0 };
	guint                 i;

	go_on (world, 2.0);
	g_assert_false (knows_of (world, "fire"));
	set_alight (world);
	for (i = 0; i < 20 && !knows_of (world, "fire"); i++)
		go_on (world, 0.25);
	g_assert_true (knows_of (world, "fire"));
	go_on (world, 6.0);
	g_assert_cmpfloat (look_at (world).position[0], <, -10.0);
	g_assert_cmpfloat (look_at (world).health, ==, 1.0);
	/* it is out, and is forgotten */
	(void) lrg_fire_system_extinguish (lrg_fire_component_find (world), middle, 10.0, 5000.0);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (lrg_fire_component_find (world)), ==, 0);
	go_on (world, 90.0);
	g_assert_false (knows_of (world, "fire"));
}

/* A life that is given back its state, fires and all, goes on as the first one did. */
static void
test_state (void)
{
	g_autoptr(LrgWorld3D)     world = load_level (LEVEL (", deterministic: true", "0, 0, 0", FIRE));
	g_autoptr(LrgStateBuffer) then = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) first = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) second = lrg_state_buffer_new ();
	LrgSimStateful           *life = LRG_SIM_STATEFUL (lrg_life_component_find (world));
	g_autoptr(GError)         error = NULL;
	guint                     size;
	guint                     n;

	go_on (world, 0.1);
	set_alight (world);
	go_on (world, 1.1);
	lrg_sim_stateful_save_state (life, then);
	/* both begin with no fire of theirs, or with all of them: it stays alight meanwhile */
	lrg_sim_stateful_save_state (life, first);
	lrg_state_buffer_rewind (then);
	g_assert_true (lrg_sim_stateful_load_state (life, then, &error));
	g_assert_no_error (error);
	lrg_sim_stateful_save_state (life, second);
	g_assert_cmpmem (lrg_state_buffer_get_data (first, NULL), lrg_state_buffer_get_size (first),
	                 lrg_state_buffer_get_data (second, NULL), lrg_state_buffer_get_size (second));
	/* no second fire where the first is */
	go_on (world, 1.0);
	(void) lrg_fire_system_extinguish (lrg_fire_component_find (world), (const gdouble[3]) { 7.0, 0.5, 0.0 }, 10.0, 5000.0);
	go_on (world, 90.0);
	g_assert_false (knows_of (world, "fire"));
	/* one that is cut off anywhere is refused, and changes nothing */
	size = (guint) lrg_state_buffer_get_size (first);
	lrg_state_buffer_reset (then);
	lrg_sim_stateful_save_state (life, then);
	for (n = 0; n < size; n += 1 + size / 200)
	{
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (first, NULL), n);
		g_autoptr(GError)         why = NULL;

		g_assert_false (lrg_sim_stateful_load_state (life, cut, &why));
		g_assert_nonnull (why);
	}
	lrg_state_buffer_reset (second);
	lrg_sim_stateful_save_state (life, second);
	g_assert_cmpmem (lrg_state_buffer_get_data (then, NULL), lrg_state_buffer_get_size (then),
	                 lrg_state_buffer_get_data (second, NULL), lrg_state_buffer_get_size (second));
}

/* ==========================================================================
 * Noises
 * ========================================================================== */

static void
test_blast (void)
{
	const gdouble at[3] = { 40.0, 0.0, 0.0 };
	guint         round;

	for (round = 0; round < 3; round++)
	{
		g_autoptr(LrgWorld3D)     world = load_level (LEVEL ("", "0, 0, 0", ""));
		LrgDestructionWorld      *destruction = lrg_world3d_get_destruction (world);
		const gdouble             way[3] = { 1.0, 0.0, 0.0 };
		/* a blow that breaks nothing is not heard */
		g_autoptr(LrgDamageEvent) event = round == 2 ? lrg_damage_event_new_impact (at, way, 1e4, 10.0, 1.0)
		                                             : lrg_damage_event_new_explosion (at, 5.0, 4.184e6);

		if (round == 1)
			/* fire is looked at, not heard */
			event->type = LRG_DAMAGE_TYPE_THERMAL;
		go_on (world, 1.0);
		g_assert_true (lrg_destruction_world_queue_damage (destruction, event, NULL));
		go_on (world, 1.0);
		g_assert_true (knows_of (world, "blast") == (round == 0));
		g_assert_false (knows_of (world, "crash"));
		if (round == 0)
			g_assert_cmpint (look_at (world).action, ==, LRG_LIFE_ACTION_FLEE);
	}
}

static void
test_shot (void)
{
	g_autoptr(LrgWorld3D) world = load_level (LEVEL ("", "0, 0, 0",
		"  - {name: Gun, transform: {location: [60, 1, 0]}, components: [{type: air-gun3d}]}\n"
		"  - {name: Charge, transform: {location: [0, 0, 300]}, components: [{type: air-charge3d}]}\n"));

	go_on (world, 1.0);
	g_signal_emit_by_name (part (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), "shot", 1u, 0.0);
	go_on (world, 1.0);
	g_assert_true (knows_of (world, "shot"));
	g_assert_false (knows_of (world, "blast"));
	g_assert_cmpfloat (look_at (world).velocity[0], <, 0.0);
	g_signal_emit_by_name (part (world, "Charge", LRG_TYPE_AIR_CHARGE_COMPONENT), "exploded", 1.0, 0.0);
	go_on (world, 1.0);
	g_assert_true (knows_of (world, "blast"));
	/* a life that is gone hears no more, and one that is back hears once */
	lrg_component_set_enabled (part (world, "Life", LRG_TYPE_LIFE_COMPONENT), FALSE);
	g_signal_emit_by_name (part (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), "shot", 2u, 0.0);
	lrg_component_set_enabled (part (world, "Life", LRG_TYPE_LIFE_COMPONENT), TRUE);
	go_on (world, 0.5);
	g_assert_false (knows_of (world, "shot"));
	g_signal_emit_by_name (part (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), "shot", 3u, 0.0);
	go_on (world, 0.5);
	g_assert_true (knows_of (world, "shot"));
}

/* ==========================================================================
 * Its body
 * ========================================================================== */

static void
test_wire (void)
{
	g_autoptr(LrgWorld3D) world = load_level (LEVEL ("", "10, 0, 0.2",
		"      - {type: shock3d, props: {shoes: 0}}\n"
		"  - {name: Electric, components: [{type: electric3d}]}\n"
		"  - {name: Grid, transform: {location: [0, 1, 0]}, components: [{type: power-source3d, props: {volts: 230, ohms: 0.05, earth-ohms: 5}}]}\n"
		"  - {name: Guard, transform: {location: [1, 1, 0]}, components: [{type: breaker3d, props: {from: Grid, kind: residual}}]}\n"
		"  - {name: Fence, components: [{type: wire3d, props: {from: Guard, to: Post, cores: 1, insulation: ''}}]}\n"
		"  - {name: Post, transform: {location: [21, 1, 0]}, components: [{type: socket3d}]}\n"));
	LrgLifeReading now;
	guint          i;

	g_object_set (part (world, "Doe", LRG_TYPE_CREATURE_COMPONENT), "guided", TRUE, NULL);
	for (i = 0; i < 40 && !knows_of (world, "shock"); i++)
		go_on (world, 0.05);
	g_assert_true (knows_of (world, "shock"));
	now = look_at (world);
	g_assert_true (now.alive);
	g_assert_cmpfloat (now.health, <, 1.0);
	g_assert_cmpfloat (now.health, >, 0.9);
	/* one whose heart stops is dead */
	g_signal_emit_by_name (part (world, "Doe", LRG_TYPE_SHOCK_COMPONENT), "fell");
	go_on (world, 0.1);
	g_assert_cmpuint (lrg_life_count (life_of (world), "deer"), ==, 0);
}

static void
test_wound (void)
{
	g_autoptr(LrgWorld3D) world = load_level (LEVEL ("", "0, 0, 0",
		"      - {type: wound3d}\n"
		"  - {name: Rules, components: [{type: wounds3d}]}\n"));
	LrgWoundComponent    *wound = part (world, "Doe", LRG_TYPE_WOUND_COMPONENT);
	const gfloat          from[3] = { 20.0f, 0.74f, -0.08f };
	const gfloat          way[3] = { -1.0f, 0.0f, 0.0f };
	LrgLoad               load;
	gdouble               loss;
	gdouble               well;

	g_object_set (part (world, "Doe", LRG_TYPE_CREATURE_COMPONENT), "guided", TRUE, "facing", 0.0f, NULL);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "wounds", LRG_SUBSTANCE_SWITCH_ON);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "bleeding", LRG_SUBSTANCE_SWITCH_ON);
	lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (world)), "bleeding", 10.0);
	go_on (world, 0.5);
	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.008, 0.00901, 360.0, 100e6);
	load.length = 0.0155;
	g_assert_cmpuint (lrg_wound_component_strike (wound, from, way, &load), >=, 1);
	go_on (world, 0.5);
	g_assert_true (knows_of (world, "shot"));
	well = look_at (world).health;
	g_assert_cmpfloat (well, <, 1.0);
	g_assert_cmpfloat (well, >, 0.8);
	/* it runs out, and with it the strength */
	go_on (world, 2.0);
	loss = lrg_bleeding_get_loss (lrg_wound_component_get_bleeding (wound));
	g_assert_cmpfloat (loss, >, 0.02);
	g_assert_cmpfloat (look_at (world).health, <, well);
	g_assert_cmpfloat (look_at (world).health, <=, 1.0 - loss / 0.45 + 0.02);
}

/* ==========================================================================
 * Air
 * ========================================================================== */

#define SLAB(x, y, z, a, b, c) \
	"  - name: Concrete wall\n    transform: {location: [" #x ", " #y ", " #z "]}\n" \
	"    visual: {kind: primitive, primitive: cube, params: {size_x: " #a ", size_y: " #b ", size_z: " #c "}}\n"

/* Carbon monoxide leaks into a shut stable, 4 x 2.5 x 4 m. */
static void
test_gas (void)
{
	guint round;

	for (round = 0; round < 2; round++)
	{
		g_autofree gchar     *text = g_strdup_printf (LEVEL (", deterministic: %s", "0, 0, 0",
			"  - name: Air\n    transform: {location: [0, -1, 0]}\n"
			"    components:\n      - {type: air3d, props: {size-x: 8, size-y: 6, size-z: 8, sound: false, smoke: false, quality: low}}\n"
			SLAB (0, -0.1, 0, 4.4, 0.2, 4.4) SLAB (0, 2.6, 0, 4.4, 0.2, 4.4)
			SLAB (-2.1, 1.25, 0, 0.2, 2.5, 4.4) SLAB (2.1, 1.25, 0, 0.2, 2.5, 4.4)
			SLAB (0, 1.25, -2.1, 4.4, 2.5, 0.2) SLAB (0, 1.25, 2.1, 4.4, 2.5, 0.2)
			"  - name: Leak\n    transform: {location: [1.5, 1, 0]}\n"
			"    components:\n      - {type: air-source3d, props: {species: carbon-monoxide, rate: 4}}\n"), round == 1 ? "true" : "false");
		g_autoptr(LrgWorld3D) world = load_level (text);
		guint                 i;

		/* every step waits for its air, however busy the machine is */
		lrg_air_component_set_offline (lrg_air_component_find (world), TRUE);
		g_assert_true (lrg_air_component_prepare (lrg_air_component_find (world)));
		g_object_set (part (world, "Doe", LRG_TYPE_CREATURE_COMPONENT), "guided", TRUE, NULL);
		for (i = 0; i < 60 && !knows_of (world, "gas"); i++)
			go_on (world, 0.5);
		g_assert_true (knows_of (world, "gas") == (round == 0));
		g_assert_true ((look_at (world).health < 1.0) == (round == 0));
	}
}

/* A lamp that goes out at night is noticed by who looks there; by day, behind a wall or
 * when nothing was on, nobody does.  A state goes on where it was. */
static void
test_lamp_out (void)
{
#define LAMP "  - name: Lamp\n    transform: {location: [30, 4, 0]}\n    visual: {kind: light, params: {light_type: point, intensity: 2, range: 10}}\n"
#define SCREEN "  - name: Screen\n    transform: {location: [15, 5, 0]}\n    components:\n      - {type: rigid-body3d, props: {body-kind: static}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.2, half-extent-y: 5, half-extent-z: 40}}\n"
	static const struct
	{
		const gchar *what;
		const gchar *more;
		gdouble      hour;
		gboolean     on;
		gboolean     noticed;
	} cases[] = {
		{ "at night", LAMP, 1.0, TRUE, TRUE },
		{ "by day", LAMP, 12.0, TRUE, FALSE },
		{ "behind a wall", LAMP SCREEN, 1.0, TRUE, FALSE },
		{ "it was off", LAMP, 1.0, FALSE, FALSE }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar     *text = g_strconcat (LEVEL ("", "0, 0, 0", ""), cases[i].more, NULL);
		g_autoptr(LrgWorld3D) world = load_level (text);
		LrgComponent         *lamp = part (world, "Lamp", LRG_TYPE_LIGHT_COMPONENT);

		(void) lrg_world_clock_set_date (lrg_life_component_get_clock (lrg_life_component_find (world)), 2026, 1, 10, cases[i].hour);
		lrg_component_set_enabled (lamp, cases[i].on);
		go_on (world, 0.1);
		g_object_set (part (world, "Doe", LRG_TYPE_CREATURE_COMPONENT), "guided", TRUE, NULL);
		g_assert_true (lrg_species_set_number (lrg_life_get_species (life_of (world), "deer"), "field", 360.0, NULL));
		go_on (world, 1.0);
		g_assert_false (knows_of (world, "lamp-out"));
		if (i == 0)
		{
			/* loaded after it went out, it goes out again */
			g_autoptr(LrgStateBuffer) then = lrg_state_buffer_new ();
			g_autoptr(GError)         error = NULL;

			lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_life_component_find (world)), then);
			lrg_component_set_enabled (lamp, FALSE);
			go_on (world, 1.0);
			g_assert_true (knows_of (world, "lamp-out"));
			lrg_state_buffer_rewind (then);
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_life_component_find (world)), then, &error));
			g_assert_no_error (error);
			g_assert_false (knows_of (world, "lamp-out"));
		}
		lrg_component_set_enabled (lamp, FALSE);
		go_on (world, 1.0);
		g_test_message ("%s", cases[i].what);
		g_assert_true (knows_of (world, "lamp-out") == cases[i].noticed);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/life-watch/fire", test_fire);
	g_test_add_func ("/life-watch/state", test_state);
	g_test_add_func ("/life-watch/blast", test_blast);
	g_test_add_func ("/life-watch/shot", test_shot);
	g_test_add_func ("/life-watch/wire", test_wire);
	g_test_add_func ("/life-watch/wound", test_wound);
	g_test_add_func ("/life-watch/gas", test_gas);
	g_test_add_func ("/life-watch/lamp-out", test_lamp_out);
	return g_test_run ();
}
