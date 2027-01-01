/* lrg-life-watch.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Fires, blasts, shots, steps, shocks, wounds, bad air and lamps that go out of a level, told
 * to its creatures.
 * What happens is told at once, and is then part of the state of the life; what lasts is
 * looked at four times a second.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-breath.h"
#include "../air/lrg-air-charge-component.h"
#include "../air/lrg-air-component.h"
#include "../air/lrg-air-flow-component.h"
#include "../air/lrg-air-flow.h"
#include "../air/lrg-air-gun-component.h"
#include "../core/lrg-detmath-private.h"
#include "../destruction/lrg-destruction-world.h"
#include "../destruction/lrg-fire-component.h"
#include "../electric/lrg-shock-component.h"
#include "../fight/lrg-trail.h"
#include "../firearm/lrg-shooter-component.h"
#include "../foot/lrg-walker-component-private.h"
#include "../substance/lrg-bleeding.h"
#include "../substance/lrg-substance-parts.h"
#include "../substance/lrg-wound-component.h"
#include "../world3d/components/lrg-light-component.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-creature-component.h"
#include "lrg-life-watch-private.h"

#define EVERY     0.25      /* s */
#define HEARTH    4.0       /* m: all that burns in a cube of that is one fire */
#define MOST_FIRES 64u
#define DEADLY    0.45      /* share of the blood whose loss kills (ATLS: class IV is above 0.4) */
#define CRAMPS    0.02      /* a guess: health lost with each jolt of a cramp, twice a second */
#define DUSK      40.0      /* W/m2 of sun above which nobody misses a lamp */
#define MOST_LAMPS 65536u
#define SMOTHERS  1e-4      /* of a Purser dose each second from which on air is fled */

typedef struct
{
	gint32  cell[3];
	guint32 id;
} Fire;

typedef struct
{
	gint32  cell[3];
	guint   n;
	gdouble at[3];
} Heap;

struct _LrgLifeWatch
{
	LrgLife             *life;         /* not owned: it belongs to who has this */
	LrgDestructionWorld *world;        /* weak */
	gulong               world_handler;
	GHashTable          *heard;        /* guns, charges, wounds and shocks: address to GWeakRef */
	GArray              *fires;        /* Fire */
	GByteArray          *lamps;        /* of each lamp of the level, in its order: 1 when it was on */
	gdouble              waited;
};

/* ==========================================================================
 * What happens
 * ========================================================================== */

/* A blast of a kilogram of TNT, 4.184 MJ, has some 210 dB 1 m away; ten times the energy
 * is ten decibels more. */
static gdouble
find_loudness (gdouble joules)
{
	return CLAMP (210.0 + 4.342944819032518 * lrg_det_log (MAX (joules, 1e-3) / 4.184e6), 40.0, 250.0);
}

static void
on_event (LrgDestructionWorld  *world,
          const LrgDamageEvent *event,
          guint                 changed,
          gpointer              user_data)
{
	LrgLifeWatch *self = user_data;

	(void) world;
	/* fire is looked at; current is felt */
	if (event->type == LRG_DAMAGE_TYPE_THERMAL || event->type == LRG_DAMAGE_TYPE_ELECTRIC)
		return;
	if (event->kind == LRG_DAMAGE_KIND_EXPLOSION)
		lrg_life_make_noise (self->life, "blast", 0, event->position, find_loudness (event->energy));
	else if (changed > 0)
		/* 40 dB less than a blast of that energy: a guess */
		lrg_life_make_noise (self->life, "crash", 0, event->position, CLAMP (find_loudness (MAX (event->energy, event->force)) - 40.0, 40.0, 150.0));
}

static void
get_place (gpointer  component,
           gdouble  *out)
{
	gfloat at[3] = { 0.0f, 0.0f, 0.0f };
	guint  k;

	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (component)), at);
	for (k = 0; k < 3; k++)
		out[k] = (gdouble) at[k];
}

/* The creature that carries it, or 0. */
static guint
find_carrier (LrgLifeWatch *self,
              gpointer      component)
{
	LrgEntity3D *entity;

	for (entity = lrg_component_get_entity (LRG_COMPONENT (component)); entity != NULL; entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent *creature = lrg_entity3d_get_component (entity, LRG_TYPE_CREATURE_COMPONENT);

		if (creature != NULL && lrg_creature_component_get_life (LRG_CREATURE_COMPONENT (creature)) == self->life)
			return lrg_creature_component_get_id (LRG_CREATURE_COMPONENT (creature));
	}
	return 0;
}

/* Who fires it: who carries it, or holds it with a shooter3d beside their creature3d, for that gun is
 * not below them. */
static guint
find_shooter (LrgLifeWatch *self,
              gpointer      gun)
{
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (gun));
	LrgWorld3D          *world = lrg_component_get_world3d (LRG_COMPONENT (gun));
	g_autoptr(GPtrArray) all = NULL;
	guint                who = find_carrier (self, gun);
	guint                i;

	if (who != 0 || world == NULL)
		return who;
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_SHOOTER_COMPONENT);
	for (; entity != NULL; entity = lrg_entity3d_get_parent (entity))
		for (i = 0; i < all->len; i++)
		{
			LrgFirearmComponent *held = lrg_shooter_component_get_gun (g_ptr_array_index (all, i));

			if (held != NULL && lrg_component_get_entity (LRG_COMPONENT (held)) == entity)
				return find_carrier (self, g_ptr_array_index (all, i));
		}
	return 0;
}

static gboolean
is_tracking (gpointer component)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (component));

	return entity != NULL && lrg_substance_part_get_state (G_OBJECT (entity), LRG_FIGHT_SYSTEM_TRACKING) == LRG_SUBSTANCE_SWITCH_ON;
}

/* A step is as loud as it is, and leaves something that others can follow. */
static void
on_stepped (LrgWalkerComponent *walker,
            guint               side,
            gpointer            user_data)
{
	LrgLifeWatch *self = user_data;
	LrgFootstep   step;
	guint         who;
	gdouble       at[3];

	if (!is_tracking (walker) || !lrg_walker_component_get_step (walker, &step))
		return;
	who = find_carrier (self, walker);
	get_place (walker, at);
	lrg_life_make_noise (self->life, "step", who, at, lrg_footstep_get_loudness (&step));
	_lrg_walker_component_leave_print (walker, side, who);
}

static void
on_shot (LrgAirGunComponent *gun,
         guint               number,
         gdouble             time,
         gpointer            user_data)
{
	LrgLifeWatch *self = user_data;
	gdouble       at[3];

	(void) number;
	(void) time;
	get_place (gun, at);
	/* rifles have 155 to 170 dB at the ear */
	lrg_life_make_noise (self->life, "shot", is_tracking (gun) ? find_shooter (self, gun) : 0u, at, 160.0);
}

static void
on_exploded (LrgAirChargeComponent *charge,
             gdouble                tnt,
             gdouble                time,
             gpointer               user_data)
{
	LrgLifeWatch *self = user_data;
	gdouble       at[3];

	(void) time;
	get_place (charge, at);
	lrg_life_make_noise (self->life, "blast", 0, at, find_loudness (tnt * 4.184e6));
}

/* The creature on the same entity, or 0. */
static guint
find_creature (LrgLifeWatch *self,
               gpointer      component)
{
	LrgComponent *creature = lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (component)), LRG_TYPE_CREATURE_COMPONENT);

	if (creature == NULL || lrg_creature_component_get_life (LRG_CREATURE_COMPONENT (creature)) != self->life)
		return 0;
	return lrg_creature_component_get_id (LRG_CREATURE_COMPONENT (creature));
}

/* Where what shocked it is: it walked into that, so it is before it.  With the place of its
 * feet it might as well flee through the fence. */
static void
find_before (LrgLifeWatch *self,
             guint         id,
             gdouble      *out)
{
	LrgLifeReading now;
	LrgSpecies    *species;
	guint          k;

	g_return_if_fail (lrg_life_read (self->life, id, &now));
	species = lrg_life_get_species (self->life, now.species);
	for (k = 0; k < 3; k++)
		out[k] = now.position[k] + now.heading[k] * lrg_species_get_number (species, "length");
}

static void
on_shocked (LrgShockComponent *shock,
            guint              zone,
            gpointer           user_data)
{
	LrgLifeWatch *self = user_data;
	const guint   id = find_creature (self, shock);
	gdouble       at[3];

	if (id == 0)
		return;
	/* it does no harm yet, but once is enough to keep away from there */
	find_before (self, id, at);
	(void) lrg_life_hurt (self->life, id, zone > 2 ? CRAMPS : 0.001, "shock", 0, at);
}

static void
on_jolt (LrgShockComponent    *shock,
         const LrgDamageEvent *event,
         gpointer              user_data)
{
	LrgLifeWatch *self = user_data;
	const guint   id = find_creature (self, shock);
	gdouble       at[3];

	(void) event;
	if (id == 0)
		return;
	find_before (self, id, at);
	(void) lrg_life_hurt (self->life, id, CRAMPS, "shock", 0, at);
}

static void
on_fell (LrgShockComponent *shock,
         gpointer           user_data)
{
	LrgLifeWatch *self = user_data;
	const guint   id = find_creature (self, shock);

	if (id != 0)
		(void) lrg_life_hurt (self->life, id, 1.0, "shock", 0, NULL);
}

static void
on_hit (LrgWoundComponent   *wound,
        const LrgWoundTrack *track,
        guint                seed,
        gpointer             user_data)
{
	LrgLifeWatch *self = user_data;
	const guint   id = find_creature (self, wound);
	gdouble       from[3];
	guint         k;

	(void) seed;
	if (id == 0)
		return;
	/* it came from there */
	for (k = 0; k < 3; k++)
		from[k] = (gdouble) track->entry[k] - 20.0 * (gdouble) track->direction[k];
	(void) lrg_life_hurt (self->life, id, 0.02, "shot", 0, from);
}

/* ==========================================================================
 * Listening
 * ========================================================================== */

static void
weak_free (gpointer data)
{
	g_weak_ref_clear (data);
	g_free (data);
}

static void
listen_to (LrgLifeWatch *self,
           gpointer      object,
           const gchar  *signal,
           GCallback     handler)
{
	if (g_signal_handler_find (object, G_SIGNAL_MATCH_FUNC | G_SIGNAL_MATCH_DATA, 0, 0, NULL, (gpointer) handler, self) != 0)
		return;
	(void) g_signal_connect (object, signal, handler, self);
}

static gboolean
is_gone (gpointer key,
         gpointer value,
         gpointer user_data)
{
	g_autoptr(GObject) object = g_weak_ref_get (value);

	(void) key;
	(void) user_data;
	return object == NULL;
}

/* Remembers it, to be let go of; says whether it is new. */
static gboolean
meet (LrgLifeWatch *self,
      gpointer      object)
{
	GWeakRef *ref = g_hash_table_lookup (self->heard, object);

	if (ref != NULL)
	{
		g_autoptr(GObject) had = g_weak_ref_get (ref);

		/* another one can lie where one was that is gone */
		if (had == object)
			return FALSE;
	}
	(void) g_hash_table_foreach_remove (self->heard, is_gone, NULL);
	ref = g_new0 (GWeakRef, 1);
	g_weak_ref_init (ref, object);
	(void) g_hash_table_insert (self->heard, object, ref);
	return TRUE;
}

static void
listen (LrgLifeWatch *self,
        LrgWorld3D   *world,
        GPtrArray    *creatures)
{
	g_autoptr(GPtrArray)  guns = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_GUN_COMPONENT);
	g_autoptr(GPtrArray)  walkers = lrg_world3d_get_components_of_type (world, LRG_TYPE_WALKER_COMPONENT);
	g_autoptr(GPtrArray)  charges = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_CHARGE_COMPONENT);
	LrgDestructionWorld  *destruction = lrg_world3d_has_destruction (world) ? lrg_world3d_get_destruction (world) : NULL;
	guint                 i;

	if (destruction != self->world)
	{
		g_clear_signal_handler (&self->world_handler, self->world);
		g_set_weak_pointer (&self->world, destruction);
		if (destruction != NULL)
			self->world_handler = g_signal_connect (destruction, "event-applied", G_CALLBACK (on_event), self);
	}
	for (i = 0; i < guns->len; i++)
		if (meet (self, g_ptr_array_index (guns, i)))
			listen_to (self, g_ptr_array_index (guns, i), "shot", G_CALLBACK (on_shot));
	for (i = 0; i < walkers->len; i++)
		if (meet (self, g_ptr_array_index (walkers, i)))
			listen_to (self, g_ptr_array_index (walkers, i), "stepped", G_CALLBACK (on_stepped));
	for (i = 0; i < charges->len; i++)
		if (meet (self, g_ptr_array_index (charges, i)))
			listen_to (self, g_ptr_array_index (charges, i), "exploded", G_CALLBACK (on_exploded));
	for (i = 0; i < creatures->len; i++)
	{
		LrgEntity3D  *entity = lrg_component_get_entity (g_ptr_array_index (creatures, i));
		LrgComponent *shock = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_SHOCK_COMPONENT) : NULL;
		LrgComponent *wound = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_WOUND_COMPONENT) : NULL;

		if (shock != NULL && meet (self, shock))
		{
			listen_to (self, shock, "shocked", G_CALLBACK (on_shocked));
			listen_to (self, shock, "hurt", G_CALLBACK (on_jolt));
			listen_to (self, shock, "fell", G_CALLBACK (on_fell));
		}
		if (wound != NULL && meet (self, wound))
			listen_to (self, wound, "hit", G_CALLBACK (on_hit));
	}
}

/* ==========================================================================
 * What lasts
 * ========================================================================== */

static void
heap_up (const gdouble *position,
         gdouble        temperature,
         gdouble        fuel,
         gboolean       burning,
         gpointer       user_data)
{
	GArray *heaps = user_data;
	Heap    now;
	guint   i;
	guint   k;

	(void) temperature;
	(void) fuel;
	if (!burning)
		return;
	memset (&now, 0, sizeof now);
	for (k = 0; k < 3; k++)
		now.cell[k] = (gint32) floor (CLAMP (position[k] / HEARTH, -1e9, 1e9));
	for (i = 0; i < heaps->len; i++)
	{
		Heap *heap = &g_array_index (heaps, Heap, i);

		if (memcmp (heap->cell, now.cell, sizeof now.cell) != 0)
			continue;
		heap->n++;
		for (k = 0; k < 3; k++)
			heap->at[k] += position[k];
		return;
	}
	if (heaps->len >= MOST_FIRES)
		return;
	now.n = 1;
	memcpy (now.at, position, sizeof now.at);
	g_array_append_val (heaps, now);
}

static void
look_at_fires (LrgLifeWatch *self,
               LrgWorld3D   *world)
{
	LrgFireSystem     *fire = lrg_fire_component_find (world);
	g_autoptr(GArray)  heaps = g_array_new (FALSE, FALSE, sizeof (Heap));
	g_autoptr(GArray)  now = g_array_new (FALSE, FALSE, sizeof (Fire));
	guint              i;
	guint              j;
	guint              k;

	if (fire != NULL && lrg_fire_system_get_burning_count (fire) > 0)
		lrg_fire_system_foreach_cell (fire, heap_up, heaps);
	for (i = 0; i < heaps->len; i++)
	{
		Heap         *heap = &g_array_index (heaps, Heap, i);
		const gdouble size = CLAMP (0.5 * sqrt ((gdouble) heap->n), 0.5, HEARTH);
		Fire          one;

		memset (&one, 0, sizeof one);
		memcpy (one.cell, heap->cell, sizeof one.cell);
		for (j = 0; j < self->fires->len; j++)
			if (memcmp (g_array_index (self->fires, Fire, j).cell, one.cell, sizeof one.cell) == 0)
			{
				one.id = g_array_index (self->fires, Fire, j).id;
				g_array_remove_index (self->fires, j);
				break;
			}
		for (k = 0; k < 3; k++)
			heap->at[k] /= (gdouble) heap->n;
		/* a campfire crackles with some 60 dB, a burning house roars with 90 */
		one.id = lrg_life_set_thing (self->life, one.id, "fire", heap->at, size, MIN (50.0 + 8.685889638065035 * lrg_det_log (1.0 + (gdouble) heap->n), 95.0), 2.0 * size);
		if (one.id != 0)
			g_array_append_val (now, one);
	}
	/* these went out */
	for (j = 0; j < self->fires->len; j++)
		(void) lrg_life_remove_thing (self->life, g_array_index (self->fires, Fire, j).id);
	g_array_set_size (self->fires, 0);
	if (now->len > 0)
		g_array_append_vals (self->fires, now->data, now->len);
}

static gboolean
is_lit (LrgLightComponent *lamp)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (lamp));

	return entity != NULL && lrg_component_get_enabled (LRG_COMPONENT (lamp)) && lrg_entity3d_is_active_in_hierarchy (entity)
	       && lrg_light_component_get_kind (lamp) != LRG_LIGHT3D_DIRECTIONAL
	       && lrg_light_component_get_intensity (lamp) > 0.01f;
}

/* A lamp that goes out in the dark is seen by who looks there: "lamp-out".  When lamps
 * were added or taken away it only learns which are on. */
static void
look_at_lamps (LrgLifeWatch *self,
               LrgWorld3D   *world)
{
	g_autoptr(GPtrArray) lamps = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIGHT_COMPONENT);
	const guint          n = MIN (lamps->len, MOST_LAMPS);
	const gboolean       known = self->lamps->len == n;
	guint                i;

	g_byte_array_set_size (self->lamps, n);
	for (i = 0; i < n; i++)
	{
		LrgLightComponent *lamp = g_ptr_array_index (lamps, i);
		const guint8       now = is_lit (lamp) ? 1 : 0;
		const gboolean     out = known && self->lamps->data[i] == 1 && now == 0;
		LrgConditions      there;
		gdouble            at[3];

		self->lamps->data[i] = now;
		if (!out || lrg_component_get_entity (LRG_COMPONENT (lamp)) == NULL)
			continue;
		get_place (lamp, at);
		lrg_outdoors_sample (lrg_life_get_outdoors (self->life), at, 0.0, &there);
		/* as large as what it shone on */
		if (there.sun < DUSK)
			lrg_life_show (self->life, "lamp-out", at, CLAMP (2.0 * (gdouble) lrg_light_component_get_range (lamp), 0.1, 100.0));
	}
}

/* As much blood as it has lost, so ill it is. */
static void
look_at_wounds (LrgLifeWatch *self,
                GPtrArray    *creatures)
{
	guint i;

	for (i = 0; i < creatures->len; i++)
	{
		LrgCreatureComponent *creature = g_ptr_array_index (creatures, i);
		LrgEntity3D          *entity = lrg_component_get_entity (LRG_COMPONENT (creature));
		LrgComponent         *wound = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_WOUND_COMPONENT) : NULL;
		LrgBleeding          *blood = wound != NULL ? lrg_wound_component_get_bleeding (LRG_WOUND_COMPONENT (wound)) : NULL;
		LrgLifeReading        reading;
		gdouble               well;

		if (blood == NULL || !lrg_creature_component_read (creature, &reading) || !reading.alive)
			continue;
		well = CLAMP (1.0 - lrg_bleeding_get_loss (blood) / DEADLY, 0.0, 1.0);
		if (well < reading.health)
			(void) lrg_life_hurt (self->life, lrg_creature_component_get_id (creature), reading.health - well, "shot", 0, NULL);
	}
}

/* Smoke and gas: the air of a level comes from other threads, so this is none for matches. */
static void
look_at_air (LrgLifeWatch *self,
             LrgWorld3D   *world,
             GPtrArray    *creatures,
             gdouble       dt)
{
	static const gdouble  sides[4][2] = { { 3.0, 0.0 }, { -3.0, 0.0 }, { 0.0, 3.0 }, { 0.0, -3.0 } };
	LrgAirComponent      *air = lrg_air_component_find (world);
	LrgAirFlowComponent  *moving = air != NULL ? lrg_air_component_get_flow_component (air) : NULL;
	LrgAirFlow           *flow = moving != NULL ? lrg_air_flow_component_get_flow (moving) : NULL;
	g_autoptr(LrgAirState) state = NULL;
	guint                 i;
	guint                 k;

	if (flow == NULL)
		return;
	state = lrg_air_flow_ref_state (flow);
	for (i = 0; state != NULL && i < creatures->len; i++)
	{
		LrgCreatureComponent *creature = g_ptr_array_index (creatures, i);
		LrgLifeReading        reading;
		LrgSpecies           *species;
		LrgAirSample          sample;
		LrgAirBreath          breath;
		gfloat                nose[3];
		gdouble               from[3];
		gdouble               worst;
		gdouble               dose;

		if (!lrg_creature_component_read (creature, &reading) || !reading.alive)
			continue;
		species = lrg_life_get_species (self->life, reading.species);
		nose[0] = (gfloat) reading.position[0];
		nose[1] = (gfloat) (reading.position[1] + lrg_species_get_number (species, "height"));
		nose[2] = (gfloat) reading.position[2];
		if (!lrg_air_state_sample (state, nose, &sample))
			continue;
		lrg_air_breath_measure (&sample, &breath);
		dose = breath.dose;
		if (breath.good && dose < SMOTHERS)
			continue;
		/* it runs from where it is worst around it */
		memcpy (from, reading.position, sizeof from);
		worst = dose;
		for (k = 0; k < 4; k++)
		{
			const gfloat beside[3] = { nose[0] + (gfloat) sides[k][0], nose[1], nose[2] + (gfloat) sides[k][1] };

			if (!lrg_air_state_sample (state, beside, &sample))
				continue;
			lrg_air_breath_measure (&sample, &breath);
			if (breath.dose <= worst)
				continue;
			worst = breath.dose;
			from[0] = (gdouble) beside[0];
			from[2] = (gdouble) beside[2];
		}
		(void) lrg_life_hurt (self->life, lrg_creature_component_get_id (creature), MAX (dose * dt, 1e-6), "gas", 0, from);
	}
}

void
_lrg_life_watch_step (LrgLifeWatch *self,
                      LrgWorld3D   *world,
                      GPtrArray    *creatures,
                      gdouble       dt,
                      gboolean      deterministic)
{
	gdouble waited;

	listen (self, world, creatures);
	self->waited += dt;
	/* steps of a sixtieth do not add up to a quarter to the last bit */
	if (self->waited < EVERY - 1e-6)
		return;
	waited = self->waited;
	self->waited = 0.0;
	look_at_fires (self, world);
	look_at_lamps (self, world);
	look_at_wounds (self, creatures);
	if (!deterministic)
		look_at_air (self, world, creatures, waited);
}

/* ==========================================================================
 * Its state
 * ========================================================================== */

void
_lrg_life_watch_save (LrgLifeWatch   *self,
                      LrgStateBuffer *buffer)
{
	guint i;
	guint k;

	lrg_state_buffer_write_double (buffer, self->waited);
	lrg_state_buffer_write_uint32 (buffer, self->fires->len);
	for (i = 0; i < self->fires->len; i++)
	{
		const Fire *fire = &g_array_index (self->fires, Fire, i);

		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_int32 (buffer, fire->cell[k]);
		lrg_state_buffer_write_uint32 (buffer, fire->id);
	}
	lrg_state_buffer_write_uint32 (buffer, self->lamps->len);
	for (i = 0; i < self->lamps->len; i++)
		lrg_state_buffer_write_boolean (buffer, self->lamps->data[i] != 0);
}

GArray *
_lrg_life_watch_read (LrgStateBuffer *buffer,
                      gdouble        *waited,
                      GByteArray    **lamps)
{
	g_autoptr(GByteArray) lit = g_byte_array_new ();
	g_autoptr(GArray) fires = g_array_new (FALSE, FALSE, sizeof (Fire));
	guint32           n;
	guint             i;
	guint             k;

	*waited = lrg_state_buffer_read_double (buffer);
	n = lrg_state_buffer_read_uint32 (buffer);
	if (!(*waited >= 0.0 && *waited <= 2.0) || n > MOST_FIRES)
		return NULL;
	for (i = 0; i < n; i++)
	{
		Fire fire;

		memset (&fire, 0, sizeof fire);
		for (k = 0; k < 3; k++)
			fire.cell[k] = lrg_state_buffer_read_int32 (buffer);
		fire.id = lrg_state_buffer_read_uint32 (buffer);
		g_array_append_val (fires, fire);
	}
	n = lrg_state_buffer_read_uint32 (buffer);
	if (n > MOST_LAMPS)
		return NULL;
	for (i = 0; i < n && lrg_state_buffer_check (buffer, NULL); i++)
	{
		const guint8 on = lrg_state_buffer_read_boolean (buffer) ? 1 : 0;

		g_byte_array_append (lit, &on, 1);
	}
	if (!lrg_state_buffer_check (buffer, NULL))
		return NULL;
	*lamps = g_steal_pointer (&lit);
	return g_steal_pointer (&fires);
}

void
_lrg_life_watch_take (LrgLifeWatch *self,
                      GArray       *fires,
                      GByteArray   *lamps,
                      gdouble       waited)
{
	g_byte_array_set_size (self->lamps, 0);
	if (lamps->len > 0)
		g_byte_array_append (self->lamps, lamps->data, lamps->len);
	g_array_set_size (self->fires, 0);
	if (fires->len > 0)
		g_array_append_vals (self->fires, fires->data, fires->len);
	self->waited = waited;
}

/* ==========================================================================
 * Coming and going
 * ========================================================================== */

LrgLifeWatch *
_lrg_life_watch_new (LrgLife *life)
{
	LrgLifeWatch *self = g_new0 (LrgLifeWatch, 1);

	self->life = life;
	self->heard = g_hash_table_new_full (NULL, NULL, NULL, weak_free);
	self->fires = g_array_new (FALSE, FALSE, sizeof (Fire));
	self->lamps = g_byte_array_new ();
	return self;
}

void
_lrg_life_watch_let_go (LrgLifeWatch *self)
{
	GHashTableIter iter;
	gpointer       ref;
	guint          i;

	if (self->world != NULL)
		g_clear_signal_handler (&self->world_handler, self->world);
	self->world_handler = 0;
	g_clear_weak_pointer (&self->world);
	g_hash_table_iter_init (&iter, self->heard);
	while (g_hash_table_iter_next (&iter, NULL, &ref))
	{
		g_autoptr(GObject) object = g_weak_ref_get (ref);

		if (object != NULL)
			(void) g_signal_handlers_disconnect_by_data (object, self);
	}
	g_hash_table_remove_all (self->heard);
	for (i = 0; i < self->fires->len; i++)
		(void) lrg_life_remove_thing (self->life, g_array_index (self->fires, Fire, i).id);
	g_array_set_size (self->fires, 0);
	g_byte_array_set_size (self->lamps, 0);
}

void
_lrg_life_watch_free (LrgLifeWatch *self)
{
	_lrg_life_watch_let_go (self);
	g_hash_table_unref (self->heard);
	g_array_unref (self->fires);
	g_byte_array_unref (self->lamps);
	g_free (self);
}
