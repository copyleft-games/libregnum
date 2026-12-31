/* test-boots-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Feet, guns, fires and smoke on several machines: a rollback session, a host with its guests,
 * and bullets that a server judges.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "net-rollback.h"

#define DT (1.0f / 60.0f)

/* ------------------------------------------------------------- rollback ---- */

/* Where three people stand: what a game would keep. */
#define PLACES_TYPE (places_get_type ())
G_DECLARE_FINAL_TYPE (Places, places, TEST, PLACES, GObject)

struct _Places
{
	GObject      parent_instance;
	LrgEntity3D *who[ROLLBACK_PLAYERS];
	gfloat       x[ROLLBACK_PLAYERS];
	gfloat       turn[ROLLBACK_PLAYERS];
};

static void
places_put (Places *self)
{
	guint i;

	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		const gfloat turn[3] = { 0.0f, self->turn[i], 0.0f };

		lrg_entity3d_set_position_xyz (self->who[i], self->x[i], 0.0f, 2.0f * (gfloat) i);
		lrg_entity3d_set_rotation_euler (self->who[i], turn);
	}
}

static void
places_save (LrgSimStateful *stateful,
             LrgStateBuffer *buffer)
{
	Places *self = TEST_PLACES (stateful);
	guint   i;

	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		lrg_state_buffer_write_float (buffer, self->x[i]);
		lrg_state_buffer_write_float (buffer, self->turn[i]);
	}
}

static gboolean
places_load (LrgSimStateful  *stateful,
             LrgStateBuffer  *buffer,
             GError         **error)
{
	Places *self = TEST_PLACES (stateful);
	guint   i;

	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		self->x[i] = lrg_state_buffer_read_float (buffer);
		self->turn[i] = lrg_state_buffer_read_float (buffer);
	}
	places_put (self);
	return lrg_state_buffer_check (buffer, error);
}

static void
places_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->save_state = places_save;
	iface->load_state = places_load;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (Places, places, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, places_stateful_init))

static void
places_class_init (PlacesClass *klass)
{
	(void) klass;
}

static void
places_init (Places *self)
{
	(void) self;
}

#define SOLDIER(n, gun) \
	"  - name: Who" n "\n" \
	"    components:\n" \
	"      - {type: walker3d, props: {footwear: boot, mass: 90, load: 15}}\n" \
	"      - {type: rigid-body3d, props: {body-kind: kinematic}}\n" \
	"      - {type: collider3d, props: {kind: capsule, radius: 0.3, half-height: 0.6, offset-y: 0.95}}\n" \
	"    children:\n" \
	"      - name: Gun" n "\n" \
	"        transform: {location: [0.1, 1.4, 0]}\n" \
	"        components:\n" \
	"          - {type: firearm3d, props: {firearm: " gun "}}\n" \
	"        children:\n" \
	"          - name: Muzzle" n "\n" \
	"            transform: {location: [0, 0, -0.127]}\n" \
	"            components:\n" \
	"              - {type: air-gun3d, props: {range: 900, max-casings: 0}}\n"

/* Three with guns that fire dirt and jam, a wood fire that lights what is beside it, a tin of
 * smoke, a grenade, and a box that bullets push. */
static const gchar arena_level[] =
	"type: level\n"
	"name: arena\n"
	"materials: {trajectory: true, barrel-heat: true, fouling: true, projectiles: true, smoke-hides: on, air-outdoors: on, effort: on}\n"
	"nodes:\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -1, 0]}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [100, 1, 100]}]}\n"
	"  - name: Wall\n"
	"    transform: {location: [0, 5, -60]}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [40, 5, 0.5]}]}\n"
	"  - name: Box\n"
	"    transform: {location: [0.2, 0.41, -8]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 60}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.4, half-extent-y: 0.4, half-extent-z: 0.4}}\n"
	"  - name: Fire\n"
	"    transform: {location: [3, 0.1, 4]}\n"
	"    components:\n"
	"      - {type: flame3d, props: {kind: wood, watts: 900000, radius: 0.5, catches: true, growth: 2, mass: 30}}\n"
	"  - name: Chair\n"
	"    transform: {location: [3.9, 0.1, 4]}\n"
	"    components:\n"
	"      - {type: flame3d, props: {material: soft-foam, watts: 200000, radius: 0.4, lit: false, catches: true, growth: 20, mass: 3}}\n"
	"  - name: Tin\n"
	"    transform: {location: [-3, 0.1, 3]}\n"
	"    components:\n"
	"      - {type: smoke3d, props: {rate: 8, lasts: 1.5, smoking: false}}\n"
	SOLDIER ("0", "pistol-1911")
	SOLDIER ("1", "pistol-1911")
	SOLDIER ("2", "pistol-1911");

typedef struct
{
	LrgWorld3D          *world;
	Places              *places;
	LrgWalkerComponent  *walkers[ROLLBACK_PLAYERS];
	LrgFirearmComponent *guns[ROLLBACK_PLAYERS];
	LrgFlameComponent   *fires[2];
	LrgSmokeComponent   *tin;
	GPtrArray           *parts;          /* all that is a state, in order */
} Arena;

static guint arena_shots, arena_jams;

static GBytes *
state_of (gpointer stateful)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (stateful), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static LrgWorld3D *
load_world (const gchar *yaml)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, yaml, -1, &error);
	LrgWorld3D                   *world;

	g_assert_no_error (error);
	world = lrg_world3d_new ();
	(void) lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	return world;
}

static gpointer
part_of (LrgWorld3D  *world,
         const gchar *name,
         GType        type)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (world, name);
	LrgComponent *part;

	g_assert_nonnull (entity);
	part = lrg_entity3d_get_component (entity, type);
	g_assert_nonnull (part);
	return part;
}

static gpointer
arena_make (LrgSimulation *simulation,
            guint64        seed)
{
	Arena *self = g_new0 (Arena, 1);
	guint  i;

	(void) seed;
	self->world = load_world (arena_level);
	self->parts = g_ptr_array_new_with_free_func (g_object_unref);
	self->places = g_object_new (PLACES_TYPE, NULL);
	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		g_autofree gchar *who = g_strdup_printf ("Who%u", i), *gun = g_strdup_printf ("Gun%u", i);
		LrgFirearmDirt    dirt;

		self->places->who[i] = lrg_world3d_find_by_name (self->world, who);
		self->walkers[i] = part_of (self->world, who, LRG_TYPE_WALKER_COMPONENT);
		self->guns[i] = part_of (self->world, gun, LRG_TYPE_FIREARM_COMPONENT);
		lrg_firearm_component_get_dirt (self->guns[i], &dirt);
		dirt.sand = 0.0008 + 0.0004 * (gdouble) i;
		dirt.oil = 0.3;
		lrg_firearm_component_set_dirt (self->guns[i], &dirt);
	}
	self->fires[0] = part_of (self->world, "Fire", LRG_TYPE_FLAME_COMPONENT);
	self->fires[1] = part_of (self->world, "Chair", LRG_TYPE_FLAME_COMPONENT);
	self->tin = part_of (self->world, "Tin", LRG_TYPE_SMOKE_COMPONENT);
	places_put (self->places);
	/* bodies and models are found with the first step */
	lrg_world3d_step (self->world, DT);
	/* the clock first, and bodies last */
	g_ptr_array_add (self->parts, lrg_world_time_new (self->world));
	g_ptr_array_add (self->parts, g_object_ref (self->places));
	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		g_ptr_array_add (self->parts, g_object_ref (self->walkers[i]));
		g_ptr_array_add (self->parts, g_object_ref (self->guns[i]));
	}
	g_ptr_array_add (self->parts, g_object_ref (self->fires[0]));
	g_ptr_array_add (self->parts, g_object_ref (self->fires[1]));
	g_ptr_array_add (self->parts, g_object_ref (self->tin));
	g_ptr_array_add (self->parts, g_object_ref (lrg_smoke_veil_of (self->world)));
	g_ptr_array_add (self->parts, g_object_ref (lrg_open_air_of (self->world)));
	g_ptr_array_add (self->parts, lrg_dynamics_state_new (lrg_world3d_get_physics (self->world)));
	for (i = 0; i < self->parts->len; i++)
		lrg_simulation_add_object (simulation, g_ptr_array_index (self->parts, i));
	return self;
}

static void
on_fired (LrgFirearmComponent *gun,
          gdouble              speed,
          gdouble              time,
          gpointer             data)
{
	arena_shots++;
}

static void
on_jammed (LrgFirearmComponent *gun,
           LrgActionJam         jam,
           gpointer             data)
{
	arena_jams++;
}

static void
arena_tick (gpointer       game,
            LrgSimulation *simulation,
            gdouble        step)
{
	Arena *self = (Arena *) game;
	guint  i;

	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		const guint64 held = lrg_input_snapshot_get_down_mask (lrg_simulation_get_input (simulation, i));

		self->places->x[i] += ((held & 1u) != 0 ? 0.025f : 0.0f) - ((held & 2u) != 0 ? 0.013f : 0.0f);
		self->places->turn[i] += (held & 4u) != 0 ? 0.01f : 0.0f;
		lrg_firearm_component_set_trigger (self->guns[i], (held & 8u) != 0);
		if ((held & 16u) != 0)
			lrg_smoke_component_start (self->tin);
		if ((held & 32u) != 0)
			lrg_flame_component_quench (self->fires[0], LRG_QUENCH_AGENT_WATER_SPRAY, 0.02);
	}
	places_put (self->places);
	lrg_world3d_step (self->world, (gfloat) step);
	/* what everybody's pictures and creatures would ask at some time */
	(void) lrg_smoke_veil_of (self->world);
	(void) lrg_open_air_of (self->world);
}

static void
arena_clear (gpointer game)
{
	Arena *self = (Arena *) game;

	g_clear_pointer (&self->parts, g_ptr_array_unref);
	g_clear_object (&self->places);
	g_clear_object (&self->world);
	g_free (self);
}

/* one tick without a session */
static void
play (Arena         *self,
      LrgSimulation *simulation,
      const guint32 *held)
{
	LrgInputSnapshot *inputs[ROLLBACK_PLAYERS];
	guint             i;

	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		inputs[i] = lrg_input_snapshot_new ();
		lrg_input_snapshot_set_down_mask (inputs[i], held[i]);
	}
	lrg_simulation_step (simulation, inputs, ROLLBACK_PLAYERS);
	arena_tick (self, simulation, 1.0 / 60.0);
	for (i = 0; i < ROLLBACK_PLAYERS; i++)
		lrg_input_snapshot_free (inputs[i]);
}

static const RollbackGame arena = { arena_make, arena_tick, arena_clear, 6 };

static void
test_rollback (void)
{
	const guint seeds = g_test_slow () ? 60 : 12;
	guint       i;

	for (i = 0; i < seeds; i++)
		rollback_check (&arena, 1000u + i, 300);
}

/* One that goes back by up to six ticks again and again, and one that does not: part by part. */
static void
test_each (void)
{
	LrgSimulation           *sims[2] = { lrg_simulation_new (1), lrg_simulation_new (1) };
	g_autoptr(GRand)         random = g_rand_new_with_seed (5);
	Arena                   *of[2];
	guint32                  held[ROLLBACK_PLAYERS] = { 0 }, all[400][ROLLBACK_PLAYERS];
	GBytes                  *kept[400] = { NULL };
	guint                    t, i, k, back;

	for (i = 0; i < 2; i++)
	{
		lrg_simulation_set_n_players (sims[i], ROLLBACK_PLAYERS);
		lrg_simulation_set_actions (sims[i], rollback_actions);
		of[i] = arena_make (sims[i], 1);
	}
	for (t = 0; t < G_N_ELEMENTS (all); t++)
	{
		for (i = 0; i < ROLLBACK_PLAYERS; i++)
		{
			if (g_rand_int_range (random, 0, 12) == 0)
				held[i] ^= 1u << g_rand_int_range (random, 0, 6);
			all[t][i] = held[i];
		}
		kept[t] = lrg_simulation_save_bytes (sims[1]);
		play (of[0], sims[0], all[t]);
		play (of[1], sims[1], all[t]);
		back = t % 5u == 4u ? 1u + t % 6u : 0u;
		if (back > 0)
		{
			g_autoptr(GError) error = NULL;

			g_assert_true (lrg_simulation_load_bytes (sims[1], kept[t + 1u - back], &error));
			g_assert_no_error (error);
			for (k = t + 1u - back; k <= t; k++)
				play (of[1], sims[1], all[k]);
		}
		for (i = 0; i < of[0]->parts->len; i++)
		{
			GObject *one = g_ptr_array_index (of[0]->parts, i), *two = g_ptr_array_index (of[1]->parts, i);

			g_autoptr(GBytes) a = state_of (one), b = state_of (two);

			if (!g_bytes_equal (a, b))
			{
				const guint8 *x = g_bytes_get_data (a, NULL), *y = g_bytes_get_data (b, NULL);
				gsize         n = 0;

				while (n < g_bytes_get_size (a) && n < g_bytes_get_size (b) && x[n] == y[n])
					n++;
				g_error ("tick %u: part %u, %s, is another from byte %" G_GSIZE_FORMAT " on (%" G_GSIZE_FORMAT " and %" G_GSIZE_FORMAT ") after going back %u",
				         t, i, lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (one)), n, g_bytes_get_size (a), g_bytes_get_size (b), back);
			}
		}
	}
	for (t = 0; t < G_N_ELEMENTS (all); t++)
		g_bytes_unref (kept[t]);
	for (i = 0; i < 2; i++)
	{
		arena_clear (of[i]);
		g_object_unref (sims[i]);
	}
}

/* That those matches had something in them. */
static void
test_arena (void)
{
	g_autoptr(LrgSimulation) simulation = lrg_simulation_new (1);
	Arena                   *self;
	guint                    t, i, puffs = 0;
	LrgBurnPhase             was = LRG_BURN_PHASE_COLD;

	lrg_simulation_set_n_players (simulation, ROLLBACK_PLAYERS);
	self = arena_make (simulation, 1);
	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		g_signal_connect (self->guns[i], "fired", G_CALLBACK (on_fired), NULL);
		g_signal_connect (self->guns[i], "jammed", G_CALLBACK (on_jammed), NULL);
	}
	for (t = 0; t < 300; t++)
	{
		guint32 held[ROLLBACK_PLAYERS];

		for (i = 0; i < ROLLBACK_PLAYERS; i++)
			held[i] = 1u | ((t / 12u) % 2u != 0 ? 8u : 0u) | (t == 20 ? 16u : 0u);
		play (self, simulation, held);
		puffs = MAX (puffs, lrg_smoke_veil_get_count (lrg_smoke_veil_of (self->world)));
		if (was == LRG_BURN_PHASE_COLD)
			was = lrg_flame_component_get_phase (self->fires[1]);
	}
	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		LrgFootstep step;

		g_assert_true (lrg_walker_component_get_step (self->walkers[i], &step));
	}
	g_test_message ("%u shots, %u jams, %u puffs, phase %d", arena_shots, arena_jams, puffs, was);
	g_assert_cmpuint (arena_shots, >=, 8);
	g_assert_cmpuint (arena_jams, >, 0);
	g_assert_cmpuint (puffs, >, 0);
	g_assert_cmpint (was, !=, LRG_BURN_PHASE_COLD);
	arena_clear (self);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/boots-net/rollback/arena", test_arena);
	g_test_add_func ("/boots-net/rollback/each", test_each);
	g_test_add_func ("/boots-net/rollback/session", test_rollback);
	return g_test_run ();
}
