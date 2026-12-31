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
	const guint seeds = g_test_slow () ? 60 : 6;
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

/* The clock goes back, and takes nothing that is none. */
static void
test_clock (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgWorldTime)   time = lrg_world_time_new (world);
	g_autoptr(GBytes)         then = NULL, now = NULL;
	g_autoptr(LrgStateBuffer) back = NULL;
	guint                     i, k;

	g_assert_true (lrg_world_time_get_world (time) == world);
	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (time)), ==, "world-time");
	for (i = 0; i < 10; i++)
		lrg_world3d_step (world, 0.013f);
	then = state_of (time);
	{
		const gdouble was = lrg_world3d_get_fixed_time (world);

		for (i = 0; i < 10; i++)
			lrg_world3d_step (world, 0.013f);
		g_assert_cmpfloat (lrg_world3d_get_fixed_time (world), >, was);
		back = lrg_state_buffer_new_from_bytes (then);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (time), back, NULL));
		g_assert_cmpfloat (lrg_world3d_get_fixed_time (world), ==, was);
	}
	now = state_of (time);
	g_assert_true (g_bytes_equal (then, now));
	for (i = 0; i < g_bytes_get_size (then); i++)
	{
		g_autoptr(GBytes)         cut = g_bytes_new_from_bytes (then, 0, i);
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_bytes (cut);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (time), in, NULL));
	}
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new (), from = NULL;
		g_autoptr(GBytes)         bytes = NULL;
		g_autoptr(GError)         error = NULL;

		lrg_state_buffer_write_uint32 (in, k == 0 ? 1u : 9u);
		lrg_state_buffer_write_double (in, k == 0 ? NAN : 1.0);
		lrg_state_buffer_write_double (in, 1.0);
		lrg_state_buffer_write_float (in, 0.0f);
		bytes = lrg_state_buffer_to_bytes (in);
		from = lrg_state_buffer_new_from_bytes (bytes);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (time), from, &error));
		g_assert_error (error, LRG_REPLAY_ERROR, (gint) (k == 0 ? LRG_REPLAY_ERROR_PARSE : LRG_REPLAY_ERROR_VERSION));
	}
	g_clear_pointer (&now, g_bytes_unref);
	now = state_of (time);
	g_assert_true (g_bytes_equal (then, now));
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

/* ------------------------------------------------------- host and guests ---- */

#define MOST 1200u

/* One of each: a walker, a gun that jams, fires, smoke, a hose, grenades and a well. */
static const gchar camp_level[] =
	"type: level\n"
	"name: camp\n"
	"materials: {trajectory: true, barrel-heat: true, fouling: true, smoke-hides: on, air-outdoors: on, effort: on}\n"
	"nodes:\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -1, 0]}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [100, 1, 100]}]}\n"
	"  - name: Mud\n"
	"    transform: {location: [-1.5, 0.005, 0]}\n"
	"    components:\n"
	"      - {type: ground3d, props: {size-x: 2, size-z: 2, soil: mud, depth: 0.3}}\n"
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
	"  - name: Hose\n"
	"    transform: {location: [-6, 1, 8]}\n"
	"    components:\n"
	"      - {type: sprayer3d, props: {on: false}}\n"
	"  - name: Frag\n"
	"    transform: {location: [20, 0.1, 20]}\n"
	"    components:\n"
	"      - {type: grenade3d, props: {kind: fragmentation, fuse: 0.8}}\n"
	"  - name: Bottle\n"
	"    transform: {location: [-20, 0.1, 20]}\n"
	"    components:\n"
	"      - {type: grenade3d, props: {kind: incendiary, fuse: 0.6}}\n"
	"  - name: Well\n"
	"    transform: {location: [60, 0, 60]}\n"
	"    components:\n"
	"      - {type: blowout3d}\n"
	"  - name: Who\n"
	"    components:\n"
	"      - {type: walker3d, props: {footwear: boot, mass: 90, load: 15}}\n"
	"  - name: Gun\n"
	"    transform: {location: [0, 1.5, 0]}\n"
	"    components:\n"
	"      - {type: firearm3d, props: {firearm: pistol-1911}}\n"
	"    children:\n"
	"      - name: Muzzle\n"
	"        transform: {location: [0, 0, -0.127]}\n"
	"        components:\n"
	"          - {type: air-gun3d, props: {range: 900}}\n"
	"  - name: Wall\n"
	"    transform: {location: [0, 5, -60]}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [40, 5, 0.5]}]}\n";

enum { WALKER, GUN, FIRE, CHAIR, TIN, HOSE, FRAG, BOTTLE, WELL, N_THINGS };

typedef struct
{
	LrgWorld3D *world;
	LrgAirNet  *net;
	GObject    *things[N_THINGS];
	guint       steps, slips, fired, thrown, jams, hands, caught, out, ended, off, emptied, lit, dead;
	gdouble     fired_at[64];
	gdouble     speeds[64];
	gsize       bytes;
	gfloat      x;
} Camp;

static void
camp_count (Camp *self,
            guint offset)
{
	++*(guint *) (gpointer) ((guint8 *) self + offset);
}

static void camp_stepped (LrgWalkerComponent *w, guint side, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, steps)); }
static void camp_slipped (LrgWalkerComponent *w, guint side, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, slips)); }
static void camp_thrown (LrgFirearmComponent *g, gboolean live, gdouble speed, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, thrown)); }
static void camp_jammed (LrgFirearmComponent *g, LrgActionJam jam, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, jams)); }
static void camp_handled (LrgFirearmComponent *g, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, hands)); }
static void camp_caught (LrgFlameComponent *f, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, caught)); }
static void camp_out (LrgFlameComponent *f, gboolean burnt, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, out)); }
static void camp_ended (LrgSmokeComponent *s, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, ended)); }
static void camp_off (LrgGrenadeComponent *g, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, off)); }
static void camp_lit (LrgBlowoutComponent *b, gboolean again, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, lit)); }
static void camp_dead (LrgBlowoutComponent *b, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, dead)); }
static void camp_emptied (LrgSprayerComponent *b, Camp *self) { camp_count (self, G_STRUCT_OFFSET (Camp, emptied)); }

static void
camp_fired (LrgFirearmComponent *gun,
            gdouble              speed,
            gdouble              time,
            Camp                *self)
{
	if (self->fired < G_N_ELEMENTS (self->fired_at))
	{
		self->fired_at[self->fired] = time;
		self->speeds[self->fired] = speed;
	}
	self->fired++;
}

static void
open_camp (Camp        *self,
           gboolean     host,
           const gchar *yaml)
{
	static const gchar *const names[N_THINGS] = { "Who", "Gun", "Fire", "Chair", "Tin", "Hose", "Frag", "Bottle", "Well" };
	guint                     i;

	memset (self, 0, sizeof *self);
	self->world = load_world (yaml);
	self->net = lrg_air_net_new (self->world, host);
	g_object_set (self->net, "things", TRUE, "shared-clock", TRUE, NULL);
	for (i = 0; i < N_THINGS; i++)
	{
		const GType types[N_THINGS] = { LRG_TYPE_WALKER_COMPONENT, LRG_TYPE_FIREARM_COMPONENT, LRG_TYPE_FLAME_COMPONENT, LRG_TYPE_FLAME_COMPONENT, LRG_TYPE_SMOKE_COMPONENT,
		                                LRG_TYPE_SPRAYER_COMPONENT, LRG_TYPE_GRENADE_COMPONENT, LRG_TYPE_GRENADE_COMPONENT, LRG_TYPE_BLOWOUT_COMPONENT };

		self->things[i] = part_of (self->world, names[i], types[i]);
	}
	g_signal_connect (self->things[WALKER], "stepped", G_CALLBACK (camp_stepped), self);
	g_signal_connect (self->things[WALKER], "slipped", G_CALLBACK (camp_slipped), self);
	g_signal_connect (self->things[GUN], "fired", G_CALLBACK (camp_fired), self);
	g_signal_connect (self->things[GUN], "thrown", G_CALLBACK (camp_thrown), self);
	g_signal_connect (self->things[GUN], "jammed", G_CALLBACK (camp_jammed), self);
	g_signal_connect (self->things[GUN], "handled", G_CALLBACK (camp_handled), self);
	for (i = FIRE; i <= CHAIR; i++)
	{
		g_signal_connect (self->things[i], "caught", G_CALLBACK (camp_caught), self);
		g_signal_connect (self->things[i], "went-out", G_CALLBACK (camp_out), self);
	}
	g_signal_connect (self->things[TIN], "ended", G_CALLBACK (camp_ended), self);
	g_signal_connect (self->things[HOSE], "empty", G_CALLBACK (camp_emptied), self);
	g_signal_connect (self->things[FRAG], "goes-off", G_CALLBACK (camp_off), self);
	g_signal_connect (self->things[BOTTLE], "goes-off", G_CALLBACK (camp_off), self);
	g_signal_connect (self->things[WELL], "caught", G_CALLBACK (camp_lit), self);
	g_signal_connect (self->things[WELL], "went-out", G_CALLBACK (camp_dead), self);
}

static void
close_camp (Camp *self)
{
	g_clear_object (&self->net);
	g_clear_object (&self->world);
}

/* What happens in the camp at step @t: only the host decides, all are walked by the game. */
static void
camp_step (Camp *self,
           guint t,
           gboolean host)
{
	/* it stands still for a while, or its feet slide on the mud */
	self->x = -3.0f + 0.022f * (gfloat) MIN (t, 200u);
	lrg_entity3d_set_position_xyz (lrg_component_get_entity (LRG_COMPONENT (self->things[WALKER])), self->x, 0.0f, 0.0f);
	if (host)
	{
		lrg_firearm_component_set_trigger (LRG_FIREARM_COMPONENT (self->things[GUN]), t % 24u >= 12u);
		if (t == 170)
		{
			/* it falls into the sand: only the host knows */
			LrgFirearmDirt dirt;

			lrg_firearm_component_get_dirt (LRG_FIREARM_COMPONENT (self->things[GUN]), &dirt);
			dirt.sand = 0.0012;
			dirt.oil = 0.3;
			lrg_firearm_component_set_dirt (LRG_FIREARM_COMPONENT (self->things[GUN]), &dirt);
		}
		if (t == 30)
			lrg_smoke_component_start (LRG_SMOKE_COMPONENT (self->things[TIN]));
		if (t == 40)
		{
			(void) lrg_grenade_component_arm (LRG_GRENADE_COMPONENT (self->things[FRAG]));
			(void) lrg_grenade_component_arm (LRG_GRENADE_COMPONENT (self->things[BOTTLE]));
		}
		if (t == 50)
			g_object_set (self->things[HOSE], "on", TRUE, NULL);
		if (t == 90)
			g_object_set (self->things[HOSE], "on", FALSE, NULL);
		if (t == 60)
			(void) lrg_blowout_component_light (LRG_BLOWOUT_COMPONENT (self->things[WELL]));
		if (t == 150)
			(void) lrg_blowout_component_put_out (LRG_BLOWOUT_COMPONENT (self->things[WELL]));
		if (t == 200)
			lrg_flame_component_put_out (LRG_FLAME_COMPONENT (self->things[CHAIR]));
	}
	lrg_world3d_step (self->world, DT);
}

static void
give (Camp      *to,
      GPtrArray *messages)
{
	guint i;

	for (i = 0; messages != NULL && i < messages->len; i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_cmpuint (g_bytes_get_size (g_ptr_array_index (messages, i)), <=, MOST);
		to->bytes += g_bytes_get_size (g_ptr_array_index (messages, i));
		g_assert_true (lrg_air_net_apply (to->net, g_ptr_array_index (messages, i), &error));
		g_assert_no_error (error);
	}
}

/* what LrgAirNet has sent always: the blast of a charge */
static void
give_events (Camp *from,
             Camp *to)
{
	g_autoptr(GBytes) events = lrg_air_net_take_events (from->net);

	if (events != NULL)
		g_assert_true (lrg_air_net_apply (to->net, events, NULL));
}

static void
assert_alike (Camp *a,
              Camp *b,
              guint from,
              guint to)
{
	guint i;

	for (i = from; i <= to; i++)
	{
		g_autoptr(GBytes) one = state_of (a->things[i]), two = state_of (b->things[i]);

		if (!g_bytes_equal (one, two))
			g_error ("thing %u is another there", i);
	}
}

/* A guest who hears everything sees, step by step, what the host sees; and one who comes late has
 * everything as well. */
static void
test_guest (void)
{
	Camp                 host, guest, late;
	g_autoptr(GPtrArray) welcome = NULL;
	guint                t, i;
	gsize                events = 0;

	open_camp (&host, TRUE, camp_level);
	open_camp (&guest, FALSE, camp_level);
	g_assert_true (lrg_air_net_needs_things (guest.net));
	g_assert_false (lrg_air_net_needs_things (host.net));
	welcome = lrg_air_net_make_things (host.net, TRUE, MOST);
	give (&guest, welcome);
	g_assert_false (lrg_air_net_needs_things (guest.net));
	for (t = 0; t < 420; t++)
	{
		g_autoptr(GPtrArray) news = NULL, states = NULL;

		/* what a guest does with its gun by itself does nothing */
		lrg_firearm_component_set_trigger (LRG_FIREARM_COMPONENT (guest.things[GUN]), t % 7u == 0);
		camp_step (&host, t, TRUE);
		give_events (&host, &guest);
		news = lrg_air_net_take_things (host.net, MOST);
		give (&guest, news);
		for (i = 0; news != NULL && i < news->len; i++)
			events += g_bytes_get_size (g_ptr_array_index (news, i));
		if (t % 60u == 59u)
		{
			states = lrg_air_net_make_things (host.net, FALSE, MOST);
			g_assert_nonnull (states);
			give (&guest, states);
		}
		camp_step (&guest, t, FALSE);
		if (t == 300)
		{
			g_autoptr(GPtrArray) all = NULL;

			open_camp (&late, FALSE, camp_level);
			lrg_world3d_step (late.world, DT);
			all = lrg_air_net_make_things (host.net, TRUE, MOST);
			g_assert_cmpuint (all->len, >, 3);
			g_object_set (late.net, "shared-clock", FALSE, "delay", 0.0, NULL);
			give (&late, all);
			g_assert_false (lrg_air_net_needs_things (late.net));
			camp_step (&late, t, FALSE);
			for (i = 0; i < 2; i++)
			{
				const gfloat from[3] = { i == 0 ? -8.0f : -6.0f, 1.0f + 2.5f * (gfloat) i, 4.0f }, to[3] = { 8.0f, 1.0f + 2.5f * (gfloat) i, 4.0f };
				const gdouble seen = lrg_smoke_veil_get_depth (lrg_smoke_veil_of (host.world), from, to);

				g_assert_cmpfloat (seen, >, 0.05);
				g_assert_cmpfloat_with_epsilon (lrg_smoke_veil_get_depth (lrg_smoke_veil_of (late.world), from, to), seen, 0.05 * seen);
			}
			g_assert_cmpuint (lrg_walker_component_get_n_marks (LRG_WALKER_COMPONENT (host.things[WALKER])), >, 0);
			g_assert_cmpuint (lrg_walker_component_get_n_marks (LRG_WALKER_COMPONENT (late.things[WALKER])), ==, lrg_walker_component_get_n_marks (LRG_WALKER_COMPONENT (host.things[WALKER])));
			for (i = FIRE; i <= CHAIR; i++)
			{
				gdouble burnt[2];

				(void) lrg_flame_component_get_heat (LRG_FLAME_COMPONENT (host.things[i]), NULL, NULL, &burnt[0]);
				(void) lrg_flame_component_get_heat (LRG_FLAME_COMPONENT (late.things[i]), NULL, NULL, &burnt[1]);
				g_assert_cmpfloat (burnt[0], >, 0.0);
				g_assert_cmpfloat_with_epsilon (burnt[1], burnt[0], 0.02 * burnt[0] + 1e-4);
				g_assert_cmpint (lrg_flame_component_get_phase (LRG_FLAME_COMPONENT (late.things[i])), ==, lrg_flame_component_get_phase (LRG_FLAME_COMPONENT (host.things[i])));
			}
			g_assert_true (lrg_grenade_component_has_gone_off (LRG_GRENADE_COMPONENT (late.things[FRAG])));
			g_assert_false (lrg_entity3d_get_visible (lrg_component_get_entity (LRG_COMPONENT (late.things[BOTTLE]))));
			/* what has been is not heard again */
			g_assert_cmpuint (late.off + late.fired + late.steps, ==, 0);
			close_camp (&late);
		}
	}
	g_test_message ("%u steps %u slips %u shots %u cases %u jams %u hands %u caught %u out; %" G_GSIZE_FORMAT " bytes of events, %" G_GSIZE_FORMAT " in all, in 7 s", host.steps, host.slips, host.fired, host.thrown, host.jams,
	                host.hands, host.caught, host.out, events, guest.bytes);
	g_test_message ("%u steps %u slips %u shots %u cases %u jams %u hands %u caught %u out there", guest.steps, guest.slips, guest.fired, guest.thrown, guest.jams, guest.hands, guest.caught, guest.out);
	/* the last words have been heard with one step more */
	g_assert_cmpuint (host.steps, >, 4);
	g_assert_cmpuint (host.fired, >, 3);
	g_assert_cmpuint (host.jams, >, 0);
	g_assert_cmpuint (host.hands, >, 0);
	g_assert_cmpuint (host.caught, >, 0);
	g_assert_cmpuint (host.off, ==, 2);
	g_assert_cmpuint (host.ended, ==, 1);
	g_assert_cmpuint (host.lit, ==, 1);
	g_assert_cmpuint (host.dead, ==, 1);
	g_assert_cmpuint (guest.steps, ==, host.steps);
	g_assert_cmpuint (guest.slips, ==, host.slips);
	g_assert_cmpuint (guest.fired, ==, host.fired);
	g_assert_cmpuint (guest.thrown, ==, host.thrown);
	g_assert_cmpuint (guest.jams, ==, host.jams);
	g_assert_cmpuint (guest.hands, ==, host.hands);
	g_assert_cmpuint (guest.caught, ==, host.caught);
	g_assert_cmpuint (guest.off, ==, 2);
	g_assert_cmpuint (guest.ended, ==, 1);
	g_assert_cmpuint (guest.lit, ==, 1);
	g_assert_cmpuint (guest.dead, ==, 1);
	for (i = 0; i < MIN (host.fired, G_N_ELEMENTS (host.fired_at)); i++)
	{
		g_assert_cmpfloat (guest.fired_at[i], ==, host.fired_at[i]);
		g_assert_cmpfloat (guest.speeds[i], ==, host.speeds[i]);
	}
	g_assert_cmpuint (lrg_walker_component_get_n_marks (LRG_WALKER_COMPONENT (guest.things[WALKER])), ==, lrg_walker_component_get_n_marks (LRG_WALKER_COMPONENT (host.things[WALKER])));
	/* and it goes on the same by itself */
	assert_alike (&host, &guest, WALKER, WELL);
	{
		g_autoptr(GBytes) a = state_of (lrg_smoke_veil_of (host.world)), b = state_of (lrg_smoke_veil_of (guest.world));

		g_assert_true (g_bytes_equal (a, b));
	}
	close_camp (&guest);
	close_camp (&host);
}

/* A message is lost: the guest knows it, and a set puts everything right.  Two times, late or in
 * pieces that do not follow each other they do no harm. */
static void
test_loss (void)
{
	Camp                 host, guest;
	g_autoptr(GPtrArray) kept = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref), first = NULL, all = NULL, again = NULL;
	guint                t, i;

	open_camp (&host, TRUE, camp_level);
	open_camp (&guest, FALSE, camp_level);
	first = lrg_air_net_make_things (host.net, TRUE, LRG_AIR_NET_LEAST);
	give (&guest, first);
	for (t = 0; t < 120; t++)
	{
		g_autoptr(GPtrArray) news = NULL;

		camp_step (&host, t, TRUE);
		give_events (&host, &guest);
		news = lrg_air_net_take_things (host.net, LRG_AIR_NET_LEAST);
		for (i = 0; news != NULL && i < news->len; i++)
		{
			g_assert_cmpuint (g_bytes_get_size (g_ptr_array_index (news, i)), <=, LRG_AIR_NET_LEAST);
			g_ptr_array_add (kept, g_bytes_ref (g_ptr_array_index (news, i)));
			/* every fifth goes astray, and every third comes twice */
			if (kept->len % 5u == 0)
				continue;
			g_assert_true (lrg_air_net_apply (guest.net, g_ptr_array_index (news, i), NULL));
			if (kept->len % 3u == 0)
				g_assert_true (lrg_air_net_apply (guest.net, g_ptr_array_index (news, i), NULL));
		}
		camp_step (&guest, t, FALSE);
	}
	g_assert_cmpuint (kept->len, >, 20);
	g_assert_true (lrg_air_net_needs_things (guest.net));
	/* what is old says nothing new */
	for (i = 0; i < kept->len; i++)
		g_assert_true (lrg_air_net_apply (guest.net, g_ptr_array_index (kept, i), NULL));
	g_assert_true (lrg_air_net_needs_things (guest.net));

	/* a set of which one is lost is none */
	all = lrg_air_net_make_things (host.net, TRUE, LRG_AIR_NET_LEAST);
	g_assert_cmpuint (all->len, >, 6);
	for (i = 0; i < all->len; i++)
		if (i != 4)
			g_assert_true (lrg_air_net_apply (guest.net, g_ptr_array_index (all, i), NULL));
	g_assert_true (lrg_air_net_needs_things (guest.net));
	/* nor is one that comes the wrong way round */
	for (i = all->len; i > 0; i--)
		g_assert_true (lrg_air_net_apply (guest.net, g_ptr_array_index (all, i - 1u), NULL));
	g_assert_true (lrg_air_net_needs_things (guest.net));
	again = lrg_air_net_make_things (host.net, TRUE, LRG_AIR_NET_LEAST);
	for (i = 0; i < again->len; i++)
		g_assert_true (lrg_air_net_apply (guest.net, g_ptr_array_index (again, i), NULL));
	g_assert_false (lrg_air_net_needs_things (guest.net));
	for (; t < 240; t++)
	{
		g_autoptr(GPtrArray) news = NULL;

		camp_step (&host, t, TRUE);
		give_events (&host, &guest);
		news = lrg_air_net_take_things (host.net, MOST);
		give (&guest, news);
		camp_step (&guest, t, FALSE);
	}
	g_assert_false (lrg_air_net_needs_things (guest.net));
	{
		g_autoptr(GPtrArray) states = lrg_air_net_make_things (host.net, FALSE, MOST);

		give (&guest, states);
		camp_step (&host, t, TRUE);
		camp_step (&guest, t, FALSE);
	}
	/* what the host was asked for in that last step comes with the next message */
	assert_alike (&host, &guest, WALKER, WALKER);
	assert_alike (&host, &guest, FIRE, WELL);
	close_camp (&guest);
	close_camp (&host);
}

/* Messages that need one to six steps, and a guest whose clock is another: a burst keeps its rhythm,
 * nothing comes twice and nothing is left out. */
static void
test_jitter (void)
{
	Camp        host, guest;
	GPtrArray  *way[400] = { NULL };
	GRand      *random = g_rand_new_with_seed (3);
	guint       t, i, comes = 0;

	open_camp (&host, TRUE, camp_level);
	open_camp (&guest, FALSE, camp_level);
	g_object_set (guest.net, "shared-clock", FALSE, "delay", 0.12, NULL);
	for (t = 0; t < 77; t++)
		lrg_world3d_step (guest.world, DT);
	{
		g_autoptr(GPtrArray) welcome = lrg_air_net_make_things (host.net, TRUE, MOST);

		give (&guest, welcome);
	}
	for (t = 0; t < 360; t++)
	{
		GPtrArray *news;
		guint      needs;

		if (t < 320)
		{
			camp_step (&host, t, TRUE);
			news = lrg_air_net_take_things (host.net, MOST);
			/* in order, as all that arrives does */
			needs = t + (guint) g_rand_int_range (random, 0, 6);
			comes = MAX (comes, needs);
			if (news != NULL && way[comes] == NULL)
				way[comes] = news;
			else if (news != NULL)
			{
				for (i = 0; i < news->len; i++)
					g_ptr_array_add (way[comes], g_bytes_ref (g_ptr_array_index (news, i)));
				g_ptr_array_unref (news);
			}
		}
		give (&guest, way[t]);
		g_clear_pointer (&way[t], g_ptr_array_unref);
		camp_step (&guest, t, FALSE);
	}
	g_test_message ("%u and %u shots, %u and %u steps, %u and %u jams, %u and %u cases", host.fired, guest.fired, host.steps, guest.steps, host.jams, guest.jams, host.thrown, guest.thrown);
	g_assert_false (lrg_air_net_needs_things (guest.net));
	g_assert_cmpuint (guest.fired, ==, host.fired);
	g_assert_cmpuint (guest.steps, ==, host.steps);
	g_assert_cmpuint (guest.jams, ==, host.jams);
	g_assert_cmpuint (guest.thrown, ==, host.thrown);
	g_assert_cmpuint (guest.caught, ==, host.caught);
	g_assert_cmpuint (guest.off, ==, host.off);
	for (i = 1; i < host.fired; i++)
		g_assert_cmpfloat_with_epsilon (guest.fired_at[i] - guest.fired_at[i - 1u], host.fired_at[i] - host.fired_at[i - 1u], 0.018);
	g_rand_free (random);
	close_camp (&guest);
	close_camp (&host);
}

/* Bytes of everything that messages can change. */
static GBytes *
all_of (Camp *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	guint                     i;

	for (i = 0; i < N_THINGS; i++)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->things[i]), buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_smoke_veil_of (self->world)), buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_open_air_of (self->world)), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

/* Cut, turned over, with numbers that cannot be, noise: refused as a whole and nothing is another,
 * or taken, and the level goes on. */
static void
test_hostile (void)
{
	const guint          rounds = g_test_slow () ? 20000 : 1500;
	Camp                 host, guest, good;
	g_autoptr(GPtrArray) real = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref), all = NULL, last = NULL;
	g_autoptr(GRand)     random = g_rand_new_with_seed (11);
	guint                t, i, k, taken = 0;

	open_camp (&host, TRUE, camp_level);
	open_camp (&guest, FALSE, camp_level);
	open_camp (&good, FALSE, camp_level);
	for (t = 0; t < 130; t++)
	{
		g_autoptr(GPtrArray) news = NULL;

		camp_step (&host, t, TRUE);
		news = lrg_air_net_take_things (host.net, 6000);
		for (i = 0; news != NULL && i < news->len; i++)
			g_ptr_array_add (real, g_bytes_ref (g_ptr_array_index (news, i)));
	}
	all = lrg_air_net_make_things (host.net, TRUE, 60000);
	for (i = 0; i < all->len; i++)
		g_ptr_array_add (real, g_bytes_ref (g_ptr_array_index (all, i)));
	lrg_world3d_step (guest.world, DT);

	/* each length of a set is refused but the ends of its records, and changes nothing */
	{
		GBytes           *whole = g_ptr_array_index (all, 0);
		g_autoptr(GBytes) before = all_of (&guest), after = NULL;
		guint             fine = 0;

		for (i = 0; i < g_bytes_get_size (whole); i += 7)
		{
			g_autoptr(GBytes) cut = g_bytes_new_from_bytes (whole, 0, i);
			g_autoptr(GError) error = NULL;

			if (lrg_air_net_apply (guest.net, cut, &error))
				fine++;
			else
				g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
		}
		g_assert_cmpuint (fine, <, 8);
		after = all_of (&guest);
		g_assert_true (g_bytes_equal (before, after));
	}
	for (t = 0; t < rounds; t++)
	{
		GBytes            *from = g_ptr_array_index (real, t % 3u == 0 ? real->len - 1u : (guint) g_rand_int_range (random, 0, (gint) real->len));
		gsize              size = g_bytes_get_size (from);
		g_autofree guint8 *data = g_memdup2 (g_bytes_get_data (from, NULL), size);
		g_autoptr(GBytes)  bytes = NULL, before = NULL;
		g_autoptr(GError)  error = NULL;

		switch (t % 5u)
		{
		case 0:
			size = (gsize) g_rand_int_range (random, 0, (gint) size);
			break;
		case 1:
		{
			/* a number somewhere */
			static const gdouble numbers[] = { 1e308, -1e308, NAN, INFINITY, 0.0, -1.0, 1e-300, 1e9, 1e5, -1e5, 100.0 };

			for (k = 0; k < 1u + t % 4u; k++)
				memcpy (data + g_rand_int_range (random, 24, (gint) size - 8), &numbers[g_rand_int_range (random, 0, G_N_ELEMENTS (numbers))], 8);
			break;
		}
		case 2:
			for (k = 24; k < size; k++)
				data[k] = (guint8) g_rand_int (random);
			break;
		default:
			for (k = 0; k < 1u + t % 7u; k++)
				data[g_rand_int_range (random, 0, (gint) size)] ^= (guint8) (1u << g_rand_int_range (random, 0, 8));
			break;
		}
		/* a new count each time, or most would be old */
		if (size > 24 && t % 2u == 0)
		{
			const guint32 number = GUINT32_TO_LE (1000u + t);

			memcpy (data + 20, &number, 4);
		}
		bytes = g_bytes_new (data, size);
		before = all_of (&guest);
		if (lrg_air_net_apply (guest.net, bytes, &error))
			taken++;
		else
		{
			g_autoptr(GBytes) after = all_of (&guest);

			g_assert_nonnull (error);
			g_assert_true (error->domain == G_IO_ERROR);
			g_assert_true (g_bytes_equal (before, after));
		}
		if (t % 10u == 0)
			lrg_world3d_step (guest.world, DT);
	}
	g_test_message ("%u of %u were taken", taken, rounds);
	g_assert_cmpuint (taken, >, 0);
	g_assert_cmpuint (taken, <, rounds);
	for (i = 0; i < 30; i++)
		lrg_world3d_step (guest.world, DT);

	/* and one who heard nothing of it takes what is real */
	give (&good, NULL);
	last = lrg_air_net_make_things (host.net, TRUE, MOST);
	give (&good, last);
	g_assert_false (lrg_air_net_needs_things (good.net));
	close_camp (&good);
	close_camp (&guest);
	close_camp (&host);
}

/* Off it is not there: the messages of before are the same to the byte, and nobody takes those of
 * things. */
static void
test_off (void)
{
	Camp                 host, plain, guest;
	g_autoptr(GPtrArray) all = NULL, before = NULL;
	guint                t, i, told = 0;

	open_camp (&host, TRUE, camp_level);
	open_camp (&plain, TRUE, camp_level);
	open_camp (&guest, FALSE, camp_level);
	g_object_set (plain.net, "things", FALSE, NULL);
	g_object_set (guest.net, "things", FALSE, NULL);
	{
		gboolean on = TRUE;

		g_object_get (guest.net, "things", &on, NULL);
		g_assert_false (on);
	}
	g_assert_false (lrg_air_net_needs_things (guest.net));
	for (t = 0; t < 60; t++)
	{
		g_autoptr(GBytes) a = NULL, b = NULL;

		camp_step (&host, t, TRUE);
		camp_step (&plain, t, TRUE);
		a = lrg_air_net_take_events (host.net);
		b = lrg_air_net_take_events (plain.net);
		/* a shot of a firearm3d is told as a thing, and then not as a shot of an air-gun3d too */
		g_assert_null (a);
		if (b != NULL)
		{
			told++;
			g_assert_cmpuint (((const guint8 *) g_bytes_get_data (b, NULL))[4], ==, 1);
			g_assert_true (lrg_air_net_apply (guest.net, b, NULL));
		}
		camp_step (&guest, t, FALSE);
	}
	g_assert_cmpuint (told, >, 0);
	g_assert_cmpuint (plain.fired, ==, told);
	all = lrg_air_net_make_things (host.net, TRUE, MOST);
	for (i = 0; i < all->len; i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_cmpuint (((const guint8 *) g_bytes_get_data (g_ptr_array_index (all, i), NULL))[4], ==, 2);
		g_assert_false (lrg_air_net_apply (guest.net, g_ptr_array_index (all, i), &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
	}
	close_camp (&guest);
	close_camp (&plain);
	close_camp (&host);
}

/* Nobody called that, a host without things, and marks of many steps in small pieces. */
static void
test_strangers (void)
{
	static const gchar   bare[] = "type: level\nname: bare\nnodes:\n  - name: Tin\n    components:\n      - {type: smoke3d, props: {smoking: false}}\n";
	g_autoptr(LrgWorld3D) world = load_world (bare);
	g_autoptr(LrgWorld3D) empty = lrg_world3d_new ();
	g_autoptr(LrgAirNet)  net = lrg_air_net_new (world, FALSE);
	g_autoptr(LrgAirNet)  of_empty = lrg_air_net_new (empty, TRUE);
	g_autoptr(GPtrArray)  all = NULL, none = NULL;
	Camp                  host;
	gboolean              smoking = FALSE;
	guint                 t;
	guint                 i;

	open_camp (&host, TRUE, camp_level);
	for (t = 0; t < 40; t++)
		camp_step (&host, t, TRUE);
	all = lrg_air_net_make_things (host.net, TRUE, MOST);
	g_object_set (net, "things", TRUE, NULL);
	for (i = 0; i < all->len; i++)
		g_assert_true (lrg_air_net_apply (net, g_ptr_array_index (all, i), NULL));
	g_assert_false (lrg_air_net_needs_things (net));
	for (t = 0; t < 10; t++)
		lrg_world3d_step (world, DT);
	/* the one that has a name here has heard it */
	g_object_get (part_of (world, "Tin", LRG_TYPE_SMOKE_COMPONENT), "smoking", &smoking, NULL);
	g_assert_true (smoking);

	/* nothing at all is a set too */
	g_object_set (of_empty, "things", TRUE, NULL);
	g_assert_null (lrg_air_net_take_things (of_empty, MOST));
	g_assert_null (lrg_air_net_make_things (of_empty, FALSE, MOST));
	none = lrg_air_net_make_things (of_empty, TRUE, MOST);
	g_assert_cmpuint (none->len, ==, 1);
	close_camp (&host);
}

/* ------------------------------------------------------------- a server ---- */

#define RUNS 6.0

/* where everybody is after step @t of the server: a runner who crosses at @far m, x = 6 s */
static void
note_all (LrgLagCompensator *lag,
          gdouble            far,
          guint              t)
{
	const LrgLagPose there = { { (gfloat) (RUNS * (gdouble) t / 60.0), 0.0f, (gfloat) -far }, { 0.0f, 0.0f, 0.0f, 1.0f } };
	const LrgLagPose here = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } };

	g_assert_true (lrg_lag_compensator_record (lag, 7, (gdouble) t / 60.0, &there, 1, FALSE));
	g_assert_true (lrg_lag_compensator_record (lag, 1, (gdouble) t / 60.0, &here, 1, FALSE));
}

/* a server that has run for @steps, with a runner and who shoots; the head is a ball */
static LrgLagCompensator *
make_server (gdouble far,
             guint   steps)
{
	LrgLagCompensator *lag = lrg_lag_compensator_new (0.4);
	const LrgLagShape  shapes[2] = {
		{ LRG_LAG_SHAPE_CAPSULE, 0, 1, { 0.0f, 0.3f, 0.0f }, { 0.0f, 1.3f, 0.0f }, 0.22f },
		{ LRG_LAG_SHAPE_SPHERE, 0, 2, { 0.0f, 1.62f, 0.0f }, { 0.0f, 0.0f, 0.0f }, 0.12f }
	};
	guint              t;

	g_assert_true (lrg_lag_compensator_add_entity (lag, 7, shapes, 2, 1, NULL));
	g_assert_true (lrg_lag_compensator_add_entity (lag, 1, shapes, 2, 1, NULL));
	for (t = 0; t <= steps; t++)
		note_all (lag, far, t);
	return lag;
}

/* The bullet of a .308 out of the muzzle at 1.4 m, that looks at (@x, @y) at @far */
static void
begin_bullet (LrgTrajectory     *bullet,
              LrgTrajectoryBody *body,
              gdouble            x,
              gdouble            y,
              gdouble            far)
{
	const gdouble at[3] = { 0.0, 1.4, 0.0 };
	const gdouble size = sqrt (x * x + (y - 1.4) * (y - 1.4) + far * far);
	const gdouble velocity[3] = { 820.0 * x / size, 820.0 * (y - 1.4) / size, -820.0 * far / size };

	memset (body, 0, sizeof *body);
	body->mass = 0.0095;
	body->diameter = 0.00782;
	body->length = 0.029;
	body->curve = LRG_DRAG_CURVE_G7;
	body->coefficient = 0.2;
	lrg_trajectory_init (bullet, body, at, velocity, 0.305);
}

/* Shoots after @steps of a server, by who sees the others @behind s late.  How long it flew, or -1. */
static gdouble
judge (LrgCollisionMesh *wall,
       guint             steps,
       gdouble           behind,
       gdouble           x,
       gdouble           y,
       gdouble           far,
       LrgLagFlight     *becomes,
       LrgLagHit        *hit)
{
	g_autoptr(LrgLagCompensator) lag = make_server (far, steps);
	LrgTrajectory     bullet;
	LrgTrajectoryBody body;
	LrgLagQuery       query;
	guint             t;

	lrg_lag_compensator_set_world (lag, wall);
	begin_bullet (&bullet, &body, x, y, far);
	memset (&query, 0, sizeof query);
	query.now = (gdouble) steps / 60.0;
	query.view_time = query.now - behind;
	query.ignore = 1;
	query.has_ignore = TRUE;
	for (t = 0; t < 60; t++)
	{
		note_all (lag, far, steps + t + 1u);
		query.now += 1.0 / 60.0;
		query.view_time += 1.0 / 60.0;
		*becomes = lrg_lag_compensator_fly (lag, &bullet, &body, NULL, &query, 1.0 / 60.0, hit);
		if (*becomes != LRG_LAG_FLIGHT_FLIES)
			return bullet.time;
	}
	return -1.0;
}

/* Who leads a runner rightly on their own screen hits, however late the server hears of it; the
 * place is that of a slow and simple reckoning. */
static void
test_server (void)
{
	static const gdouble far[3] = { 25.0, 150.0, 300.0 }, behind[4] = { 0.0, 0.05, 0.15, 0.3 };
	guint                i, k;

	for (i = 0; i < 3; i++)
	{
		LrgTrajectory     slow;
		LrgTrajectoryBody body;
		LrgTrajectoryAir  air;
		gdouble           flies, drops, aside;

		/* how long it needs, how far it falls and drifts: to be aimed for */
		lrg_trajectory_air_init (&air);
		begin_bullet (&slow, &body, 0.0, 1.4, far[i]);
		while (slow.position[2] > -far[i])
			(void) lrg_trajectory_step (&slow, &body, &air, 1e-4);
		flies = slow.time;
		drops = 1.4 - slow.position[1];
		aside = slow.position[0];
		for (k = 0; k < 4; k++)
		{
			const gdouble seen = RUNS * (2.0 - behind[k]);
			LrgLagFlight  becomes;
			LrgLagHit     hit;
			gdouble       took;

			took = judge (NULL, 120, behind[k], seen + RUNS * flies - aside, 1.62 + drops, far[i], &becomes, &hit);
			g_assert_cmpint (becomes, ==, LRG_LAG_FLIGHT_HIT);
			g_assert_cmpuint (hit.entity, ==, 7);
			g_assert_cmpuint (hit.tag, ==, 2);
			/* aimed along x as well, the way is longer by a little */
			g_assert_cmpfloat_with_epsilon (took, flies * sqrt (1.0 + (seen + RUNS * flies) * (seen + RUNS * flies) / (far[i] * far[i])), 0.03 * flies + 1e-3);
			g_assert_cmpfloat_with_epsilon (hit.position[2], -far[i], 0.13);

			/* aimed at where the runner is seen, it goes by behind them: 19 cm at 25 m already */
			(void) judge (NULL, 120, behind[k], seen - aside, 1.62 + drops, far[i], &becomes, &hit);
			g_assert_cmpint (becomes, ==, LRG_LAG_FLIGHT_FLIES);
			/* and judged by where they are now, who shot rightly misses */
			if (behind[k] > 0.1)
			{
				(void) judge (NULL, 120, 0.0, seen + RUNS * flies - aside, 1.62 + drops, far[i], &becomes, &hit);
				g_assert_cmpint (becomes, ==, LRG_LAG_FLIGHT_FLIES);
			}
		}
	}
}

/* A wall that is in the way, one behind them, and numbers that cannot be. */
static void
test_server_wall (void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgCollisionMesh) wall = lrg_collision_mesh_new ();
		const gfloat                z = i == 0 ? -30.0f : -50.0f;
		const gfloat                vertices[18] = { -50.0f, -5.0f, z, 50.0f, -5.0f, z, 50.0f, 20.0f, z, -50.0f, -5.0f, z, 50.0f, 20.0f, z, -50.0f, 20.0f, z };
		LrgLagFlight                becomes;
		LrgLagHit                   hit;

		g_assert_true (lrg_collision_mesh_set_triangles (wall, vertices, 18, NULL, NULL));
		(void) judge (wall, 60, 0.1, RUNS * 0.95, 1.0, 40.0, &becomes, &hit);
		g_assert_cmpint (becomes, ==, i == 0 ? LRG_LAG_FLIGHT_STOPPED : LRG_LAG_FLIGHT_HIT);
		g_assert_cmpfloat_with_epsilon (hit.position[2], i == 0 ? -30.0 : -40.0, 0.3);
		(void) judge (wall, 60, 0.1, -20.0, 1.0, 40.0, &becomes, &hit);
		g_assert_cmpint (becomes, ==, LRG_LAG_FLIGHT_STOPPED);
		g_assert_cmpfloat_with_epsilon (hit.position[2], z, 0.01);
	}
	{
		static const gdouble         numbers[] = { NAN, INFINITY, -INFINITY, 1e300, -1.0 };
		g_autoptr(LrgLagCompensator) lag = make_server (40.0, 60);
		LrgTrajectory                bullet;
		LrgTrajectoryBody            body;
		LrgLagQuery                  query;

		memset (&query, 0, sizeof query);
		query.now = 0.9;
		query.view_time = 0.8;
		for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		{
			begin_bullet (&bullet, &body, 0.0, 1.0, 40.0);
			g_assert_cmpint (lrg_lag_compensator_fly (lag, &bullet, &body, NULL, &query, numbers[i], NULL), ==, LRG_LAG_FLIGHT_STOPPED);
			if (!isfinite (numbers[i]))
			{
				LrgLagQuery other = query;

				other.view_time = numbers[i];
				g_assert_cmpint (lrg_lag_compensator_fly (lag, &bullet, &body, NULL, &other, 0.1, NULL), ==, LRG_LAG_FLIGHT_STOPPED);
			}
			if (numbers[i] == -1.0)
				continue;
			bullet.position[1] = numbers[i];
			g_assert_cmpint (lrg_lag_compensator_fly (lag, &bullet, &body, NULL, &query, 0.1, NULL), !=, LRG_LAG_FLIGHT_HIT);
		}
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/boots-net/rollback/clock", test_clock);
	g_test_add_func ("/boots-net/rollback/arena", test_arena);
	g_test_add_func ("/boots-net/rollback/each", test_each);
	g_test_add_func ("/boots-net/rollback/session", test_rollback);
	g_test_add_func ("/boots-net/net/guest", test_guest);
	g_test_add_func ("/boots-net/net/loss", test_loss);
	g_test_add_func ("/boots-net/net/jitter", test_jitter);
	g_test_add_func ("/boots-net/net/hostile", test_hostile);
	g_test_add_func ("/boots-net/net/off", test_off);
	g_test_add_func ("/boots-net/net/strangers", test_strangers);
	g_test_add_func ("/boots-net/server/flight", test_server);
	g_test_add_func ("/boots-net/server/wall", test_server_wall);
	return g_test_run ();
}
