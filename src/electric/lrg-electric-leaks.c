/* lrg-electric-leaks.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A pool is one node of the circuit.  Each bare piece of metal in it is joined with that by
 * what the water around it leaves through, and the pool with the earth by the ground it
 * stands on.  So what is live in it feeds what is neutral in it, a residual-current device
 * sees what goes into the ground, and between two places in the water there are volts.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../liquid/lrg-liquid-component.h"
#include "../liquid/lrg-liquid-field.h"
#include "../liquid/lrg-liquid-flow-private.h"
#include "../ocean/lrg-ocean-component.h"
#include "../substance/lrg-condition-component.h"
#include "../substance/lrg-condition-kinds.h"
#include "../substance/lrg-condition-private.h"
#include "../core/lrg-detmath-private.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-electric-leaks-private.h"
#include "lrg-electric-part-private.h"
#include "lrg-electrode.h"

#define EVERY       0.1         /* s between two looks */
#define TERMINAL    0.01        /* m: a screw and the end of a wire in it, as half a ball: guess */
#define LEAST_DEPTH 0.005       /* m of a pool; less is a film */
#define CHANGED     0.02        /* of a resistance, before the circuit hears of it */
#define SEA         0x80000000u /* sources from here on are oceans */
#define NO_POOL     G_MAXUINT
#define MOST_OHMS   1e8         /* above this it is no leak */
#define FILM_WIDE   5.0         /* a wet strip five times as wide as it is long: 5 cm of a box
                                 * between terminals 1 cm apart: guess */
#define FILM_LEAST  0.01        /* kg/m2 */
#define FILM_MOST   1.0         /* kg/m2: a millimetre; more runs off */
#define FILM_S      0.05        /* S/m of tap water, and of rain that has washed dust off */
#define MOST_ROWS   65536u

typedef struct
{
	guint32 source;             /* which liquid of the level */
	guint32 mark;               /* its lowest place, only while looking */
	guint   node;
	guint   ground;             /* the resistor to earth */
	gdouble ground_ohms;
	gdouble area;
	gdouble depth;
	gdouble conducts;
} Pool;

typedef struct
{
	gchar  *part;               /* what the wiring calls it */
	guint32 end;                /* 0 what it is joined at, 1 and 2 the bare ends of a cable */
	guint32 which;              /* 0..5 of the nodes there */
	guint   node;
	guint   pool;               /* NO_POOL: over its wet surface, to its own earth */
	guint   other;              /* the node of that */
	guint   resistor;
	gdouble ohms;
	gfloat  at[3];
} Leak;

struct _LrgElectricLeaks
{
	LrgWiring *wiring;          /* not owned: whoever has this has it */
	GArray    *pools;
	GArray    *leaks;
	gdouble    wait;
};

#define POOL(a, i) (&g_array_index (a, Pool, i))
#define LEAK(a, i) (&g_array_index (a, Leak, i))

static void
clear_leak (gpointer data)
{
	g_free (((Leak *) data)->part);
}

LrgElectricLeaks *
_lrg_electric_leaks_new (LrgWiring *wiring)
{
	LrgElectricLeaks *self = g_new0 (LrgElectricLeaks, 1);

	self->wiring = wiring;
	self->pools = g_array_new (FALSE, TRUE, sizeof (Pool));
	self->leaks = g_array_new (FALSE, TRUE, sizeof (Leak));
	g_array_set_clear_func (self->leaks, clear_leak);
	return self;
}

void
_lrg_electric_leaks_free (LrgElectricLeaks *self)
{
	if (self == NULL)
		return;
	g_array_unref (self->pools);
	g_array_unref (self->leaks);
	g_free (self);
}

void
_lrg_electric_leaks_clear (LrgElectricLeaks *self)
{
	LrgCircuit *circuit = lrg_wiring_get_circuit (self->wiring);
	guint       i;

	for (i = 0; i < self->leaks->len; i++)
		(void) lrg_circuit_remove (circuit, LEAK (self->leaks, i)->resistor);
	for (i = 0; i < self->pools->len; i++)
		(void) lrg_circuit_remove_node (circuit, POOL (self->pools, i)->node);
	g_array_set_size (self->leaks, 0);
	g_array_set_size (self->pools, 0);
	self->wait = 0.0;
}

/* ==========================================================================
 * What is wet
 * ========================================================================== */

/* The pool at a place, as the liquids of the level have it.  The place has to be in it. */
static gboolean
ask_water (GPtrArray    *liquids,
           GPtrArray    *oceans,
           const gfloat *at,
           Pool         *out)
{
	LrgLiquidSample s;
	guint           i;

	memset (out, 0, sizeof *out);
	for (i = 0; i < liquids->len; i++)
	{
		LrgLiquidFlow *flow = lrg_liquid_component_get_flow (g_ptr_array_index (liquids, i));
		gdouble        volume;

		if (flow == NULL || !lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), at, &s) || s.surface <= at[1] || s.surface - s.floor < (gfloat) LEAST_DEPTH ||
		    at[1] < s.floor - 0.1f)
			continue;
		if (!_lrg_liquid_flow_get_pool (flow, at, LEAST_DEPTH, &out->mark, &out->area, &volume))
			continue;
		out->source = i;
		out->depth = volume / out->area;
		out->conducts = lrg_liquid_flow_get_liquid (flow)->electric_conductivity;
		return out->conducts > 0.0;
	}
	for (i = 0; i < oceans->len; i++)
	{
		LrgOcean *ocean = lrg_ocean_component_get_ocean (g_ptr_array_index (oceans, i));

		if (ocean == NULL || !lrg_liquid_field_sample (LRG_LIQUID_FIELD (ocean), at, &s) || s.surface <= at[1])
			continue;
		out->source = SEA + i;
		out->area = 1e6;        /* it is the ground itself */
		out->depth = CLAMP ((gdouble) (s.surface - s.floor), 1.0, 1000.0);
		out->conducts = lrg_ocean_get_liquid (ocean)->electric_conductivity;
		return out->conducts > 0.0;
	}
	return FALSE;
}

/* The oldest pool that @pool is; adds it when there is none. */
static guint
take_pool (GArray     *pools,
           const Pool *pool)
{
	guint i;

	for (i = 0; i < pools->len; i++)
		if (POOL (pools, i)->source == pool->source && POOL (pools, i)->mark == pool->mark)
			return i;
	g_array_append_val (pools, *pool);
	return pools->len - 1;
}

static gdouble
reach_of (const Pool *pool)
{
	return sqrt (pool->area / LRG_DET_PI);
}

static void
add_leak (GArray       *leaks,
          const gchar  *part,
          guint         end,
          guint         which,
          guint         node,
          guint         pool,
          guint         other,
          gdouble       ohms,
          const gfloat *at)
{
	Leak leak = { 0 };

	if (!(ohms < MOST_OHMS) || leaks->len >= MOST_ROWS)
		return;
	leak.part = g_strdup (part);
	leak.end = end;
	leak.which = which;
	leak.node = node;
	leak.pool = pool;
	leak.other = other;
	leak.ohms = MAX (ohms, 1e-3);
	memcpy (leak.at, at, sizeof leak.at);
	g_array_append_val (leaks, leak);
}

/* All bare metal of one part of the wiring at @at. */
static void
look_at_metal (LrgElectricLeaks *self,
               guint             id,
               guint             end,
               const gfloat     *at,
               GPtrArray        *liquids,
               GPtrArray        *oceans,
               GArray           *pools,
               GArray           *leaks)
{
	guint   nodes[6];
	guint   n = 0;
	Pool    pool;
	guint   number;
	gdouble ohms;
	guint   side;
	guint   k;
	guint   i;

	/* a level without water */
	if (liquids->len + oceans->len == 0)
		return;
	for (side = 0; side < 2; side++)
		for (k = 0; k < 3; k++)
		{
			const guint node = end == 0 ? lrg_wiring_get_node (self->wiring, id, side == 1, k)
			                 : side == 0 ? lrg_wiring_get_end (self->wiring, id, end == 2, k) : 0;

			for (i = 0; i < n && nodes[i] != node; i++)
				;
			if (node != 0 && i == n)
				nodes[n++] = node;
		}
	if (n == 0 || !ask_water (liquids, oceans, at, &pool))
		return;
	number = take_pool (pools, &pool);
	ohms = lrg_electrode_get_ohms (pool.conducts, TERMINAL, pool.depth, reach_of (&pool));
	for (i = 0; i < n; i++)
		add_leak (leaks, lrg_wiring_get_name (self->wiring, id), end, i, nodes[i], number, 0, ohms, at);
}

/* A film of water from the live terminal of a thing to its earth. */
static void
look_at_film (LrgElectricLeaks *self,
              LrgEntity3D      *entity,
              guint             id,
              const gfloat     *at,
              GArray           *leaks)
{
	LrgComponent       *wet = lrg_entity3d_get_component (entity, LRG_TYPE_CONDITION_COMPONENT);
	const LrgCondition *condition = wet != NULL ? lrg_condition_component_get_condition (LRG_CONDITION_COMPONENT (wet)) : NULL;
	guint               live;
	guint               earth;
	gint                channel;
	gdouble             film;

	if (condition == NULL)
		return;
	live = lrg_wiring_get_node (self->wiring, id, FALSE, 0);
	earth = lrg_wiring_get_node (self->wiring, id, FALSE, 2);
	if (live == 0 || earth == 0)
		return;
	channel = lrg_condition_kinds_find_channel (_lrg_condition_get_kinds (condition), LRG_CONDITION_FILM);
	film = channel >= 0 ? MIN (lrg_condition_get (condition, (guint) channel), FILM_MOST) : 0.0;
	if (film < FILM_LEAST)
		return;
	/* 1 kg/m2 is a millimetre */
	add_leak (leaks, lrg_wiring_get_name (self->wiring, id), 0, 0, live, NO_POOL, earth, 1.0 / (FILM_S * FILM_WIDE * 1e-3 * film), at);
}

static void
look (LrgElectricLeaks *self,
      LrgWorld3D       *world,
      GPtrArray        *parts,
      GArray           *pools,
      GArray           *leaks)
{
	g_autoptr(GPtrArray) liquids = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_COMPONENT);
	g_autoptr(GPtrArray) oceans = lrg_world3d_get_components_of_type (world, LRG_TYPE_OCEAN_COMPONENT);
	guint                i;

	for (i = 0; i < parts->len; i++)
	{
		LrgElectricPartComponent *part = g_ptr_array_index (parts, i);
		const guint               id = lrg_electric_part_component_get_id (part);
		LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (part));
		LrgWiringReading          now;
		gfloat                    at[3];

		if (entity == NULL || lrg_electric_part_component_get_watertight (part))
			continue;
		if (LRG_IS_WIRE_COMPONENT (part))
		{
			guint side;

			if (liquids->len + oceans->len == 0 || !lrg_electric_part_component_read (part, &now) ||
			    (now.harm & (LRG_WIRING_HARM_CUT | LRG_WIRING_HARM_SHORT)) == 0)
				continue;
			for (side = 0; side < 2; side++)
			{
				if (!lrg_wire_component_get_end (LRG_WIRE_COMPONENT (part), side == 1, at))
					_lrg_wire_get_at (LRG_WIRE_COMPONENT (part), now.where, at);
				look_at_metal (self, id, side + 1, at, liquids, oceans, pools, leaks);
			}
			continue;
		}
		lrg_entity3d_get_world_position (entity, at);
		if (LRG_IS_CIRCUIT_COMPONENT (part))
		{
			/* a box: all that is in it, but no cables */
			const gchar      *own = _lrg_electric_part_get_name (part);
			g_autofree guint *ids = NULL;
			guint             n;
			guint             k;

			ids = lrg_wiring_list (self->wiring, &n);
			for (k = 0; own != NULL && k < n; k++)
			{
				const gchar   *name = lrg_wiring_get_name (self->wiring, ids[k]);
				LrgWiringPart  what;

				if (g_str_has_prefix (name, own) && name[strlen (own)] == '/' && lrg_wiring_get (self->wiring, ids[k], &what) &&
				    what.kind != LRG_WIRING_KIND_CABLE)
				{
					look_at_metal (self, ids[k], 0, at, liquids, oceans, pools, leaks);
					look_at_film (self, entity, ids[k], at, leaks);
				}
			}
			continue;
		}
		look_at_metal (self, id, 0, at, liquids, oceans, pools, leaks);
		look_at_film (self, entity, id, at, leaks);
	}
}

/* ==========================================================================
 * In the circuit
 * ========================================================================== */

/* Whether nothing but numbers differs, and all of it is still there. */
static gboolean
is_same (LrgElectricLeaks *self,
         const GArray     *pools,
         const GArray     *leaks)
{
	LrgCircuit    *circuit = lrg_wiring_get_circuit (self->wiring);
	LrgCircuitPart part;
	guint          i;

	if (pools->len != self->pools->len || leaks->len != self->leaks->len)
		return FALSE;
	for (i = 0; i < pools->len; i++)
		if (POOL (pools, i)->source != POOL (self->pools, i)->source || !lrg_circuit_has_node (circuit, POOL (self->pools, i)->node))
			return FALSE;
	for (i = 0; i < leaks->len; i++)
	{
		const Leak *a = LEAK (leaks, i);
		const Leak *b = LEAK (self->leaks, i);

		if (a->end != b->end || a->which != b->which || a->node != b->node || a->pool != b->pool || a->other != b->other ||
		    strcmp (a->part, b->part) != 0 || !lrg_circuit_get (circuit, b->resistor, &part))
			return FALSE;
	}
	return TRUE;
}

static void
adjust (LrgCircuit *circuit,
        guint       resistor,
        gdouble    *has,
        gdouble     wants)
{
	if (fabs (wants - *has) > CHANGED * *has && lrg_circuit_set_ohms (circuit, resistor, wants))
		*has = wants;
}

gboolean
_lrg_electric_leaks_is_due (LrgElectricLeaks *self,
                            gdouble           step)
{
	return !(self->wait - step > 1e-9);
}

gboolean
_lrg_electric_leaks_step (LrgElectricLeaks *self,
                          LrgWorld3D       *world,
                          GPtrArray        *parts,
                          gdouble           soil,
                          gdouble           step)
{
	LrgCircuit       *circuit = lrg_wiring_get_circuit (self->wiring);
	g_autoptr(GArray) pools = NULL;
	g_autoptr(GArray) leaks = NULL;
	guint             i;

	self->wait -= step;
	if (self->wait > 1e-9)
		return FALSE;
	self->wait = EVERY;
	pools = g_array_new (FALSE, TRUE, sizeof (Pool));
	leaks = g_array_new (FALSE, TRUE, sizeof (Leak));
	g_array_set_clear_func (leaks, clear_leak);
	look (self, world, parts, pools, leaks);
	for (i = 0; i < pools->len; i++)
		POOL (pools, i)->ground_ohms = POOL (pools, i)->source >= SEA ? 0.01 : lrg_electrode_get_ground_ohms (soil, POOL (pools, i)->area);
	if (is_same (self, pools, leaks))
	{
		for (i = 0; i < pools->len; i++)
		{
			Pool *pool = POOL (self->pools, i);

			adjust (circuit, pool->ground, &pool->ground_ohms, POOL (pools, i)->ground_ohms);
			pool->mark = POOL (pools, i)->mark;
			pool->area = POOL (pools, i)->area;
			pool->depth = POOL (pools, i)->depth;
			pool->conducts = POOL (pools, i)->conducts;
		}
		for (i = 0; i < leaks->len; i++)
		{
			adjust (circuit, LEAK (self->leaks, i)->resistor, &LEAK (self->leaks, i)->ohms, LEAK (leaks, i)->ohms);
			memcpy (LEAK (self->leaks, i)->at, LEAK (leaks, i)->at, sizeof LEAK (leaks, i)->at);
		}
		return TRUE;
	}
	_lrg_electric_leaks_clear (self);
	self->wait = EVERY;
	for (i = 0; i < pools->len; i++)
	{
		Pool *pool = POOL (pools, i);

		pool->node = lrg_circuit_add_node (circuit);
		pool->ground = pool->node != 0 ? lrg_circuit_add_resistor (circuit, pool->node, LRG_CIRCUIT_EARTH, pool->ground_ohms) : 0;
	}
	for (i = 0; i < leaks->len; i++)
	{
		Leak       *leak = LEAK (leaks, i);
		const guint other = leak->pool == NO_POOL ? leak->other : POOL (pools, leak->pool)->node;

		leak->resistor = other != 0 ? lrg_circuit_add_resistor (circuit, leak->node, other, leak->ohms) : 0;
	}
	g_array_unref (self->pools);
	g_array_unref (self->leaks);
	self->pools = g_steal_pointer (&pools);
	self->leaks = g_steal_pointer (&leaks);
	return TRUE;
}

/* ==========================================================================
 * For who stands in it
 * ========================================================================== */

guint
_lrg_electric_leaks_find (LrgElectricLeaks *self,
                          LrgWorld3D       *world,
                          const gfloat     *at)
{
	g_autoptr(GPtrArray) liquids = NULL;
	g_autoptr(GPtrArray) oceans = NULL;
	Pool                 pool;
	guint                i;

	if (self->pools->len == 0)
		return NO_POOL;
	liquids = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_COMPONENT);
	oceans = lrg_world3d_get_components_of_type (world, LRG_TYPE_OCEAN_COMPONENT);
	if (!ask_water (liquids, oceans, at, &pool))
		return NO_POOL;
	for (i = 0; i < self->pools->len; i++)
		if (POOL (self->pools, i)->source == pool.source && POOL (self->pools, i)->mark == pool.mark)
			return i;
	return NO_POOL;
}

static gdouble
amps_of (LrgElectricLeaks *self,
         const Leak       *leak)
{
	LrgCircuitReading now;

	return lrg_circuit_read (lrg_wiring_get_circuit (self->wiring), leak->resistor, &now) ? now.amps : 0.0;
}

static gdouble
far_from (const Leak   *leak,
          const gfloat *at)
{
	const gdouble x = (gdouble) at[0] - (gdouble) leak->at[0];
	const gdouble y = (gdouble) at[1] - (gdouble) leak->at[1];
	const gdouble z = (gdouble) at[2] - (gdouble) leak->at[2];

	return sqrt (x * x + y * y + z * z);
}

guint
_lrg_electric_leaks_get_node (LrgElectricLeaks *self,
                              guint             pool)
{
	return pool < self->pools->len ? POOL (self->pools, pool)->node : 0;
}

gdouble
_lrg_electric_leaks_get_volts (LrgElectricLeaks *self,
                               guint             pool,
                               const gfloat     *at)
{
	const Pool *water;
	gdouble     volts = 0.0;
	guint       i;

	if (pool >= self->pools->len)
		return 0.0;
	water = POOL (self->pools, pool);
	for (i = 0; i < self->leaks->len; i++)
	{
		const Leak *leak = LEAK (self->leaks, i);

		if (leak->pool == pool)
			volts += lrg_electrode_get_volts (amps_of (self, leak), water->conducts, water->depth, MAX (far_from (leak, at), TERMINAL),
			                                  MAX (reach_of (water), 2.0 * TERMINAL));
	}
	return volts;
}

gboolean
_lrg_electric_leaks_aim (LrgElectricLeaks *self,
                         guint             pool,
                         const gfloat     *at,
                         gfloat           *out)
{
	gdouble best = 0.0;
	guint   i;

	for (i = 0; i < self->leaks->len; i++)
	{
		const Leak   *leak = LEAK (self->leaks, i);
		const gdouble far = MAX (far_from (leak, at), TERMINAL);
		const gdouble strong = leak->pool == pool ? fabs (amps_of (self, leak)) / (far * far) : 0.0;

		if (strong > best)
		{
			best = strong;
			memcpy (out, leak->at, 3 * sizeof (gfloat));
		}
	}
	return best > 0.0;
}

gdouble
_lrg_electric_leaks_get (LrgElectricLeaks *self,
                         const gchar      *part)
{
	const gsize size = strlen (part);
	gdouble     amps = 0.0;
	guint       i;

	for (i = 0; i < self->leaks->len; i++)
	{
		const Leak *leak = LEAK (self->leaks, i);

		if (strncmp (leak->part, part, size) == 0 && (leak->part[size] == '\0' || leak->part[size] == '/'))
			amps += MAX (amps_of (self, leak), 0.0);
	}
	return amps;
}

/* ==========================================================================
 * State
 * ========================================================================== */

void
_lrg_electric_leaks_save (LrgElectricLeaks *self,
                          LrgStateBuffer   *buffer)
{
	guint i;
	guint k;

	lrg_state_buffer_write_double (buffer, self->wait);
	lrg_state_buffer_write_uint32 (buffer, self->pools->len);
	for (i = 0; i < self->pools->len; i++)
	{
		const Pool *pool = POOL (self->pools, i);

		lrg_state_buffer_write_uint32 (buffer, pool->source);
		lrg_state_buffer_write_uint32 (buffer, pool->mark);
		lrg_state_buffer_write_uint32 (buffer, pool->node);
		lrg_state_buffer_write_uint32 (buffer, pool->ground);
		lrg_state_buffer_write_double (buffer, pool->ground_ohms);
		lrg_state_buffer_write_double (buffer, pool->area);
		lrg_state_buffer_write_double (buffer, pool->depth);
		lrg_state_buffer_write_double (buffer, pool->conducts);
	}
	lrg_state_buffer_write_uint32 (buffer, self->leaks->len);
	for (i = 0; i < self->leaks->len; i++)
	{
		const Leak *leak = LEAK (self->leaks, i);

		lrg_state_buffer_write_string (buffer, leak->part);
		lrg_state_buffer_write_uint32 (buffer, leak->end);
		lrg_state_buffer_write_uint32 (buffer, leak->which);
		lrg_state_buffer_write_uint32 (buffer, leak->node);
		lrg_state_buffer_write_uint32 (buffer, leak->pool);
		lrg_state_buffer_write_uint32 (buffer, leak->other);
		lrg_state_buffer_write_uint32 (buffer, leak->resistor);
		lrg_state_buffer_write_double (buffer, leak->ohms);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_float (buffer, leak->at[k]);
	}
}

static gboolean
is_above (gdouble value)
{
	return isfinite (value) && value > 0.0;
}

LrgElectricLeaks *
_lrg_electric_leaks_load (LrgWiring      *wiring,
                          LrgStateBuffer *buffer)
{
	LrgElectricLeaks *self = _lrg_electric_leaks_new (wiring);
	gboolean          good;
	guint32           n;
	guint             i;
	guint             k;

	self->wait = lrg_state_buffer_read_double (buffer);
	good = isfinite (self->wait) && self->wait <= EVERY;
	n = lrg_state_buffer_read_uint32 (buffer);
	for (i = 0; good && i < n; i++)
	{
		Pool pool = { 0 };

		pool.source = lrg_state_buffer_read_uint32 (buffer);
		pool.mark = lrg_state_buffer_read_uint32 (buffer);
		pool.node = lrg_state_buffer_read_uint32 (buffer);
		pool.ground = lrg_state_buffer_read_uint32 (buffer);
		pool.ground_ohms = lrg_state_buffer_read_double (buffer);
		pool.area = lrg_state_buffer_read_double (buffer);
		pool.depth = lrg_state_buffer_read_double (buffer);
		pool.conducts = lrg_state_buffer_read_double (buffer);
		good = lrg_state_buffer_check (buffer, NULL) && i < MOST_ROWS && is_above (pool.ground_ohms) && is_above (pool.area) && is_above (pool.depth) &&
		       is_above (pool.conducts);
		if (good)
			g_array_append_val (self->pools, pool);
	}
	n = good ? lrg_state_buffer_read_uint32 (buffer) : 0;
	for (i = 0; good && i < n; i++)
	{
		Leak leak = { 0 };

		leak.part = lrg_state_buffer_read_string (buffer);
		leak.end = lrg_state_buffer_read_uint32 (buffer);
		leak.which = lrg_state_buffer_read_uint32 (buffer);
		leak.node = lrg_state_buffer_read_uint32 (buffer);
		leak.pool = lrg_state_buffer_read_uint32 (buffer);
		leak.other = lrg_state_buffer_read_uint32 (buffer);
		leak.resistor = lrg_state_buffer_read_uint32 (buffer);
		leak.ohms = lrg_state_buffer_read_double (buffer);
		good = TRUE;
		for (k = 0; k < 3; k++)
		{
			leak.at[k] = lrg_state_buffer_read_float (buffer);
			good = good && isfinite (leak.at[k]);
		}
		good = good && lrg_state_buffer_check (buffer, NULL) && i < MOST_ROWS && leak.part != NULL && is_above (leak.ohms) &&
		       (leak.pool == NO_POOL || leak.pool < self->pools->len);
		if (good)
			g_array_append_val (self->leaks, leak);
		else
			g_free (leak.part);
	}
	if (good && lrg_state_buffer_check (buffer, NULL))
		return self;
	_lrg_electric_leaks_free (self);
	return NULL;
}
